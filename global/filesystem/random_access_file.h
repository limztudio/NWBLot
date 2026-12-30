// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "operations_file_io.h"

#include <global/diagnostics.h>

#if !defined(FOUNDATION_PLATFORM_WINDOWS)
#include <sys/mman.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class RandomAccessFile final : MoveOnly{
public:
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    using Handle = HANDLE;
    using Offset = LONGLONG;
#else
    using Handle = int;
    using Offset = off_t;
#endif


public:
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    static inline const Handle s_InvalidHandle = INVALID_HANDLE_VALUE;
#else
    static constexpr Handle s_InvalidHandle = -1;
#endif


public:
    RandomAccessFile()noexcept = default;
    RandomAccessFile(RandomAccessFile&& other)noexcept
        : m_handle(Exchange(other.m_handle, s_InvalidHandle))
    {}
    ~RandomAccessFile()noexcept{ closeForCleanup(); }


public:
    RandomAccessFile& operator=(RandomAccessFile&& other)noexcept{
        if(this != &other){
            closeForCleanup();
            m_handle = Exchange(other.m_handle, s_InvalidHandle);
        }
        return *this;
    }


public:
    [[nodiscard]] b8 isOpen()const noexcept{ return m_handle != s_InvalidHandle; }
    [[nodiscard]] Handle nativeHandle()const noexcept{ return m_handle; }

    template<typename ArenaT>
    [[nodiscard]] Expected<void, ErrorCode> open(const Path<ArenaT>& path, const b8 writable)noexcept{
        if(isOpen())
            return MakeUnexpected(MakeErrorCode(ErrorCondition::device_or_resource_busy));
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        m_handle = CreateFile(path.c_str(), writable ? (GENERIC_READ | GENERIC_WRITE) : GENERIC_READ, writable ? FILE_SHARE_READ : (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE), nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
#else
        do{
            m_handle = ::open(path.c_str(), (writable ? O_RDWR : O_RDONLY) | O_CLOEXEC);
        }while(!isOpen() && errno == EINTR);
#endif
        if(!isOpen())
            return MakeUnexpected(LastSystemError());
        return {};
    }

    [[nodiscard]] Expected<void, ErrorCode> close()noexcept{
        if(!isOpen())
            return {};
        const Handle handle = Exchange(m_handle, s_InvalidHandle);
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        if(!CloseHandle(handle))
#else
        if(::close(handle) != 0)
#endif
            return MakeUnexpected(LastSystemError());
        return {};
    }

    [[nodiscard]] Expected<u64, ErrorCode> size()const noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        LARGE_INTEGER length{};
        if(!GetFileSizeEx(m_handle, &length))
            return MakeUnexpected(LastSystemError());
        if(length.QuadPart < 0)
            return MakeUnexpected(MakeErrorCode(ErrorCondition::io_error));
        return static_cast<u64>(length.QuadPart);
#else
        struct stat status{};
        if(fstat(m_handle, &status) != 0)
            return MakeUnexpected(LastSystemError());
        if(!S_ISREG(status.st_mode) || status.st_size < 0)
            return MakeUnexpected(MakeErrorCode(ErrorCondition::io_error));
        return static_cast<u64>(status.st_size);
#endif
    }

    [[nodiscard]] Expected<void, ErrorCode> resize(const u64 length)noexcept{
        if(length > static_cast<u64>(Limit<Offset>::s_Max))
            return MakeUnexpected(MakeErrorCode(ErrorCondition::value_too_large));
        if(const auto error = FileIoDetail::SetNativeFileSize(m_handle, length))
            return MakeUnexpected(error);
        return {};
    }

    [[nodiscard]] Expected<usize, ErrorCode> readAt(const u64 offset, const MutableByteView destination)const noexcept{
        return transfer(offset, destination.bytes);
    }

    [[nodiscard]] Expected<usize, ErrorCode> writeAt(const u64 offset, const Span<const u8> source)noexcept{
        return transfer(offset, source);
    }


private:
    void closeForCleanup()noexcept{
        if(const auto result = close(); !result){
            const DiagnosticEventText diagnostic = MakeDiagnosticEventText("Random-access file close failed with error {}", result.error().value());
            CaptureDiagnosticEvent("file_cleanup", diagnostic.view(), __FILE__, __LINE__);
        }
    }

    template<typename Byte>
    [[nodiscard]] Expected<usize, ErrorCode> transfer(const u64 offset, const Span<Byte> bytes)const noexcept{
        if(offset > static_cast<u64>(Limit<Offset>::s_Max))
            return MakeUnexpected(MakeErrorCode(ErrorCondition::value_too_large));
        if(bytes.empty())
            return 0u;

#if defined(FOUNDATION_PLATFORM_WINDOWS)
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<Offset>(offset);
        if(!SetFilePointerEx(m_handle, position, nullptr, FILE_BEGIN))
            return MakeUnexpected(LastSystemError());
        constexpr usize s_MaxRequest = 0x40000000u;
        const DWORD count = static_cast<DWORD>(bytes.size() < s_MaxRequest ? bytes.size() : s_MaxRequest);
        DWORD transferred = 0;
        if constexpr(IsSame_V<Byte, u8>){
            if(!::ReadFile(m_handle, bytes.data(), count, &transferred, nullptr))
                return MakeUnexpected(LastSystemError());
        }
        else if(!::WriteFile(m_handle, bytes.data(), count, &transferred, nullptr))
            return MakeUnexpected(LastSystemError());
#else
        constexpr usize s_MaxRequest = static_cast<usize>(Limit<ssize_t>::s_Max);
        const usize count = bytes.size() < s_MaxRequest ? bytes.size() : s_MaxRequest;
        ssize_t transferred;
        do{
            if constexpr(IsSame_V<Byte, u8>)
                transferred = ::pread(m_handle, bytes.data(), count, static_cast<Offset>(offset));
            else
                transferred = ::pwrite(m_handle, bytes.data(), count, static_cast<Offset>(offset));
        }while(transferred < 0 && errno == EINTR);
        if(transferred < 0)
            return MakeUnexpected(LastSystemError());
#endif
        return static_cast<usize>(transferred);
    }


private:
    Handle m_handle = s_InvalidHandle;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ReadOnlyFileMapping final : MoveOnly{
public:
    ReadOnlyFileMapping()noexcept = default;
    ReadOnlyFileMapping(ReadOnlyFileMapping&& other)noexcept
        : m_bytes(Exchange(other.m_bytes, Span<const u8>{}))
    {}
    ~ReadOnlyFileMapping()noexcept{ close(); }


public:
    ReadOnlyFileMapping& operator=(ReadOnlyFileMapping&& other)noexcept{
        if(this != &other){
            close();
            m_bytes = Exchange(other.m_bytes, Span<const u8>{});
        }
        return *this;
    }


public:
    [[nodiscard]] Span<const u8> bytes()const noexcept{ return m_bytes; }

    template<typename ArenaT>
    [[nodiscard]] b8 open(const Path<ArenaT>& path)noexcept{
        close();
        RandomAccessFile file;
        if(!file.open(path, false))
            return false;
        const auto length = file.size();
        if(!length || !*length || *length > static_cast<u64>(Limit<usize>::s_Max))
            return false;
        const usize count = static_cast<usize>(*length);
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        const HANDLE mapping = CreateFileMappingW(file.nativeHandle(), nullptr, PAGE_READONLY, 0u, 0u, nullptr);
        if(!mapping)
            return false;
        const void* const view = MapViewOfFile(mapping, FILE_MAP_READ, 0u, 0u, count);
        CloseHandle(mapping);
        if(!view)
            return false;
#else
        const void* const view = ::mmap(nullptr, count, PROT_READ, MAP_PRIVATE, file.nativeHandle(), 0);
        if(view == MAP_FAILED)
            return false;
#endif
        m_bytes = Span<const u8>(static_cast<const u8*>(view), count);
        return true;
    }

    void close()noexcept{
        if(m_bytes.empty())
            return;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        UnmapViewOfFile(m_bytes.data());
#else
        ::munmap(const_cast<u8*>(m_bytes.data()), m_bytes.size());
#endif
        m_bytes = {};
    }


private:
    Span<const u8> m_bytes;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

