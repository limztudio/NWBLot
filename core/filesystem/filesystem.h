// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "mount.h"

#include <global/binary.h>
#include <global/compile.h>
#include <global/expected.h>
#include <global/limit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr usize s_ByteElementSize = 1;

interface IFilesystem;

namespace FileSeekOrigin{
    static constexpr u8 s_FileSeekOriginBeginBase = 0;
    enum Enum : u8{
        Begin = s_FileSeekOriginBeginBase,
        Current,
        End
    };
};

struct FileCursor{
    const IFilesystem* filesystem = nullptr;
    Name virtualPath;
    u64 offset = 0;

    [[nodiscard]] b8 belongsTo(const IFilesystem& owner)const noexcept{ return filesystem == AddressOf(owner); }
};

struct DeferredWriteItem{
    Name virtualPath;
    Span<const u8> bytes;
};

struct FileReadBuffer{
    void* context = nullptr;
    u8* (*prepareBuffer)(void*, usize) = nullptr;

    [[nodiscard]] Expected<MutableByteView> prepare(const usize size)const{
        if(!prepareBuffer)
            return MakeUnexpected(Failure{});
        u8* const data = prepareBuffer(context, size);
        if(size && !data)
            return MakeUnexpected(Failure{});
        return WritableBytes(Span<u8>(data, size));
    }
};

struct FileVisitor{
    void* context = nullptr;
    b8 (*visitor)(void*, Span<const u8>) = nullptr;

    [[nodiscard]] b8 visit(const Span<const u8> bytes)const{ return visitor && visitor(context, bytes); }
};


interface IFilesystem{
public:
    IFilesystem()noexcept = default;
    virtual ~IFilesystem()noexcept = default;


public:
    virtual b8 mount(const VolumeMountDesc& desc) = 0;
    virtual b8 unmount() = 0;
    [[nodiscard]] virtual b8 mounted()const = 0;
    [[nodiscard]] virtual b8 writable()const = 0;


public:
    [[nodiscard]] virtual Expected<usize> readRange(const Name& virtualPath, u64 offset, const MutableByteView& output)const = 0;
    [[nodiscard]] virtual Expected<usize> readWholeFile(const Name& virtualPath, const FileReadBuffer& buffer)const;
    [[nodiscard]] virtual Optional<b8> visitWholeFile(const Name& virtualPath, const FileVisitor& visitor)const;
    virtual b8 seekFile(FileCursor& cursor, i64 offset, FileSeekOrigin::Enum origin)const = 0;
    virtual b8 writeBytes(const Name& virtualPath, Span<const u8> data, b8 deferred) = 0;
    virtual b8 writeFilesDeferred(Span<const DeferredWriteItem> items);
    virtual b8 flush() = 0;
    virtual b8 removeFile(const Name& virtualPath) = 0;
    [[nodiscard]] virtual b8 fileExists(const Name& virtualPath)const = 0;
    [[nodiscard]] virtual Expected<u64> fileSize(const Name& virtualPath)const = 0;
    [[nodiscard]] virtual u64 fileCount()const = 0;
    virtual void reserveFileCapacity(usize fileCount) = 0;


public:
    [[nodiscard]] Expected<FileCursor> openFile(const Name& virtualPath)const;
    [[nodiscard]] Expected<usize> readFile(FileCursor& cursor, void* data, usize bytes)const;
    void closeFile(FileCursor& cursor)const noexcept;

    [[nodiscard]] Expected<usize> readFile(const Name& virtualPath, const u64 offset, const usize bytes, void* data)const{
        if(bytes && !data)
            return MakeUnexpected(Failure{});
        return readRange(virtualPath, offset, WritableBytes(Span<u8>(static_cast<u8*>(data), bytes)));
    }

    b8 writeFile(const Name& virtualPath, const void* data, const usize bytes){
        return (!bytes || data) && writeBytes(virtualPath, Span<const u8>(static_cast<const u8*>(data), bytes), false);
    }

    b8 writeFileDeferred(const Name& virtualPath, const void* data, const usize bytes){
        return (!bytes || data) && writeBytes(virtualPath, Span<const u8>(static_cast<const u8*>(data), bytes), true);
    }

    template<typename ByteContainer>
    b8 readFile(const Name& virtualPath, ByteContainer& outData)const;

    template<typename ByteContainer>
    b8 writeFile(const Name& virtualPath, const ByteContainer& data){
        static_assert(sizeof(typename ByteContainer::value_type) == s_ByteElementSize, "Filesystem buffers must contain bytes");
        return writeFile(virtualPath, data.empty() ? nullptr : data.data(), data.size());
    }

    template<typename ByteContainer>
    b8 writeFileDeferred(const Name& virtualPath, const ByteContainer& data){
        static_assert(sizeof(typename ByteContainer::value_type) == s_ByteElementSize, "Filesystem buffers must contain bytes");
        return writeFileDeferred(virtualPath, data.empty() ? nullptr : data.data(), data.size());
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ByteContainer>
b8 IFilesystem::readFile(const Name& virtualPath, ByteContainer& outData)const{
    static_assert(sizeof(typename ByteContainer::value_type) == s_ByteElementSize, "Filesystem buffers must contain bytes");
    outData.clear();

    const auto bytesRead = readWholeFile(virtualPath, FileReadBuffer{ AddressOf(outData), [](void* const context, const usize size) -> u8*{
        auto& buffer = *static_cast<ByteContainer*>(context);
        buffer.clear();
        buffer.resize(size);
        return buffer.empty() ? nullptr : reinterpret_cast<u8*>(buffer.data());
    } });
    if(!bytesRead || *bytesRead != outData.size()){
        outData.clear();
        return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

