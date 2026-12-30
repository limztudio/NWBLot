// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <cerrno>
#include <cstdio>
#include <fstream>

#include "../platform.h"

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include <windows.h>
#else
#include <dirent.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#include "../array.h"
#include "../basic_string.h"
#include "../generic.h"
#include "../expected.h"
#include "../error_code.h"
#include "../scope_exit.h"
#include "../limit.h"
#include "../not_null.h"
#include "../type.h"
#include "path.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
using BasicOutputFileStream = std::basic_ofstream<T>;
using InputFileStream = std::ifstream;
using OutputFileStream = std::ofstream;
using FileStream = std::fstream;
using StreamOffset = std::streamoff;
using StreamSize = std::streamsize;

using FileOpenMode = std::ios_base::openmode;

inline constexpr FileOpenMode s_FileOpenWrite = std::ios::out;
inline constexpr FileOpenMode s_FileOpenAppend = std::ios::app;
inline constexpr FileOpenMode s_FileOpenBinary = std::ios::binary;
inline constexpr FileOpenMode s_FileOpenTruncate = std::ios::trunc;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 CanRepresentStreamSize(const u64 byteCount)noexcept{
    return ::CanRepresentU64<StreamSize>(byteCount);
}

[[nodiscard]] inline ErrorCode LastSystemError()noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return ErrorCode(static_cast<i32>(GetLastError()), SystemCategory());
#else
    return ErrorCode(errno, GenericCategory());
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GlobalFilesystemDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr usize s_InitialPathBufferCapacity = 256u;
inline constexpr usize s_FileSizeHighPartShiftBits = sizeof(u32) * 8u;
inline constexpr u32 s_CreateDirectoryPermissionMask = 0777u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_WINDOWS)
inline void CloseDirectory(const HANDLE findHandle, ErrorCode& inOutError)noexcept{
    if(!FindClose(findHandle) && !inOutError)
        inOutError = LastSystemError();
}

inline void CaptureDirectoryIterationError(ErrorCode& inOutError)noexcept{
    if(GetLastError() != ERROR_NO_MORE_FILES && !inOutError)
        inOutError = LastSystemError();
}
#else
inline void CloseDirectory(const NotNull<DIR*> directory, ErrorCode& inOutError)noexcept{
    if(closedir(directory.get()) != 0 && !inOutError)
        inOutError = LastSystemError();
}

inline void CaptureDirectoryIterationError(ErrorCode& inOutError)noexcept{
    if(errno != 0 && !inOutError)
        inOutError = LastSystemError();
}
#endif

template<typename ArenaT>
[[nodiscard]] inline b8 IsRootComponent(const Path<ArenaT>& path)noexcept{
    const usize pathSize = path.size();
    return pathSize != 0u && pathSize == GlobalFilesystemPathDetail::RootDirectoryLength(path.native());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
[[nodiscard]] inline Expected<Path<ArenaT>, ErrorCode> ReadSymlink([[maybe_unused]] const Path<ArenaT>& path){
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return MakeUnexpected(MakeErrorCode(ErrorCondition::function_not_supported));
#else
    TString<ArenaT> buffer(path.arena());
    usize capacity = GlobalFilesystemDetail::s_InitialPathBufferCapacity;
    for(;;){
        buffer.resize(capacity);
        const ssize_t copiedBytes = readlink(path.c_str(), buffer.data(), buffer.size());
        if(copiedBytes < 0)
            return MakeUnexpected(LastSystemError());
        if(static_cast<usize>(copiedBytes) < buffer.size())
            return Path<ArenaT>(path.arena(), TStringView(buffer.data(), static_cast<usize>(copiedBytes)));
        if(capacity > Limit<usize>::s_Max / 2u)
            return MakeUnexpected(MakeErrorCode(ErrorCondition::value_too_large));
        capacity *= 2u;
    }
#endif
}

template<typename ArenaT>
[[nodiscard]] inline Expected<Path<ArenaT>, ErrorCode> GetCurrentPath(ArenaT& arena){
    TString<ArenaT> buffer(arena);
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    DWORD capacity = MAX_PATH;
    for(;;){
        buffer.resize(static_cast<usize>(capacity));
        const DWORD copiedLength = GetCurrentDirectory(capacity, buffer.data());
        if(copiedLength == 0u)
            return MakeUnexpected(LastSystemError());
        if(copiedLength < capacity)
            return Path<ArenaT>(arena, TStringView(buffer.data(), static_cast<usize>(copiedLength)));
        if(copiedLength == Limit<DWORD>::s_Max)
            return MakeUnexpected(MakeErrorCode(ErrorCondition::value_too_large));
        capacity = copiedLength + 1u;
    }
#else
    usize capacity = GlobalFilesystemDetail::s_InitialPathBufferCapacity;
    for(;;){
        buffer.resize(capacity);
        if(getcwd(buffer.data(), buffer.size()) != nullptr)
            return Path<ArenaT>(arena, TStringView(buffer.data(), CharTraits<tchar>::length(buffer.data())));
        if(errno != ERANGE)
            return MakeUnexpected(LastSystemError());
        if(capacity > Limit<usize>::s_Max / 2u)
            return MakeUnexpected(MakeErrorCode(ErrorCondition::value_too_large));
        capacity *= 2u;
    }
#endif
}

template<typename ArenaT>
[[nodiscard]] inline Path<ArenaT> LexicallyNormal(const Path<ArenaT>& path){
    return path.lexicallyNormal();
}

template<typename ArenaT>
[[nodiscard]] inline b8 PathHasDirectoryAncestor(const Path<ArenaT>& normalizedPath, const Path<ArenaT>& normalizedDirectory){
    if(normalizedPath.empty() || normalizedDirectory.empty())
        return false;

    for(Path<ArenaT> parent = normalizedPath.parentPath(); !parent.empty();){
        if(parent == normalizedDirectory)
            return true;

        if(parent.parentPathView() == parent.native())
            break;
        parent = Move(parent).parentPath();
    }

    return false;
}

template<typename ArenaT>
[[nodiscard]] inline usize PathDepth(const Path<ArenaT>& path)noexcept{
    usize depth = 0u;
    for(auto it = path.begin(); it != path.end(); ++it)
        ++depth;
    return depth;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GlobalFilesystemDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_WINDOWS)
template<typename ArenaT>
[[nodiscard]] inline Expected<DWORD, ErrorCode> FileAttributes(const Path<ArenaT>& path)noexcept{
    const DWORD attributes = GetFileAttributes(path.c_str());
    if(attributes != INVALID_FILE_ATTRIBUTES)
        return attributes;
    const DWORD error = GetLastError();
    if(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return INVALID_FILE_ATTRIBUTES;
    return MakeUnexpected(ErrorCode(static_cast<i32>(error), SystemCategory()));
}
#else
template<typename ArenaT>
[[nodiscard]] inline Expected<struct stat, ErrorCode> StatPath(const Path<ArenaT>& path)noexcept{
    struct stat value = {};
    if(stat(path.c_str(), &value) == 0)
        return value;
    return MakeUnexpected(LastSystemError());
}

template<typename ArenaT>
[[nodiscard]] inline Expected<struct stat, ErrorCode> LStatPath(const Path<ArenaT>& path)noexcept{
    struct stat value = {};
    if(lstat(path.c_str(), &value) == 0)
        return value;
    return MakeUnexpected(LastSystemError());
}
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> FileExists(const Path<ArenaT>& path)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const auto attributes = GlobalFilesystemDetail::FileAttributes(path);
    if(!attributes)
        return MakeUnexpected(attributes.error());
    return *attributes != INVALID_FILE_ATTRIBUTES;
#else
    const auto pathStat = GlobalFilesystemDetail::StatPath(path);
    if(!pathStat){
        if(pathStat.error() == ErrorCondition::no_such_file_or_directory || pathStat.error() == ErrorCondition::not_a_directory)
            return false;
        return MakeUnexpected(pathStat.error());
    }
    return true;
#endif
}

template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> FileExistsNoFollow(const Path<ArenaT>& path)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const auto attributes = GlobalFilesystemDetail::FileAttributes(path);
    if(!attributes)
        return MakeUnexpected(attributes.error());
    return *attributes != INVALID_FILE_ATTRIBUTES;
#else
    const auto pathStat = GlobalFilesystemDetail::LStatPath(path);
    if(!pathStat){
        if(pathStat.error() == ErrorCondition::no_such_file_or_directory || pathStat.error() == ErrorCondition::not_a_directory)
            return false;
        return MakeUnexpected(pathStat.error());
    }
    return true;
#endif
}

template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> IsDirectory(const Path<ArenaT>& path)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const auto attributes = GlobalFilesystemDetail::FileAttributes(path);
    if(!attributes)
        return MakeUnexpected(attributes.error());
    return *attributes != INVALID_FILE_ATTRIBUTES && (*attributes & FILE_ATTRIBUTE_DIRECTORY) != 0u;
#else
    const auto pathStat = GlobalFilesystemDetail::StatPath(path);
    if(!pathStat){
        if(pathStat.error() == ErrorCondition::no_such_file_or_directory || pathStat.error() == ErrorCondition::not_a_directory)
            return false;
        return MakeUnexpected(pathStat.error());
    }
    return S_ISDIR(pathStat->st_mode);
#endif
}

template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> IsDirectoryNoFollow(const Path<ArenaT>& path)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const auto attributes = GlobalFilesystemDetail::FileAttributes(path);
    if(!attributes)
        return MakeUnexpected(attributes.error());
    return *attributes != INVALID_FILE_ATTRIBUTES && (*attributes & FILE_ATTRIBUTE_DIRECTORY) != 0u && (*attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0u;
#else
    const auto pathStat = GlobalFilesystemDetail::LStatPath(path);
    if(!pathStat){
        if(pathStat.error() == ErrorCondition::no_such_file_or_directory || pathStat.error() == ErrorCondition::not_a_directory)
            return false;
        return MakeUnexpected(pathStat.error());
    }
    return S_ISDIR(pathStat->st_mode);
#endif
}

template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> IsRegularFile(const Path<ArenaT>& path)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    const auto attributes = GlobalFilesystemDetail::FileAttributes(path);
    if(!attributes)
        return MakeUnexpected(attributes.error());
    return *attributes != INVALID_FILE_ATTRIBUTES && (*attributes & FILE_ATTRIBUTE_DIRECTORY) == 0u;
#else
    const auto pathStat = GlobalFilesystemDetail::StatPath(path);
    if(!pathStat){
        if(pathStat.error() == ErrorCondition::no_such_file_or_directory || pathStat.error() == ErrorCondition::not_a_directory)
            return false;
        return MakeUnexpected(pathStat.error());
    }
    return S_ISREG(pathStat->st_mode);
#endif
}

[[nodiscard]] inline b8 IsMissingPathError(const ErrorCode& error)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return error.category() == SystemCategory() && (error.value() == ERROR_FILE_NOT_FOUND || error.value() == ERROR_PATH_NOT_FOUND || error.value() == ERROR_DIRECTORY);
#else
    return error == ErrorCondition::no_such_file_or_directory || error == ErrorCondition::not_a_directory;
#endif
}

[[nodiscard]] inline b8 IsMissingOrInvalidPathLookupError(const ErrorCode& error)noexcept{
    if(IsMissingPathError(error))
        return true;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(error.category() != SystemCategory())
        return false;
    switch(error.value()){
    case ERROR_INVALID_NAME:
    case ERROR_BAD_NETPATH:
    case ERROR_BAD_PATHNAME:
    case ERROR_CANT_RESOLVE_FILENAME:
        return true;
    default:
        return false;
    }
#else
    return error == ErrorCondition::too_many_symbolic_link_levels;
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
[[nodiscard]] inline Expected<Path<ArenaT>, ErrorCode> AbsolutePath(const Path<ArenaT>& path){
    if(path.isAbsolute())
        return path.lexicallyNormal();
    const auto currentPath = GetCurrentPath(path.arena());
    if(!currentPath)
        return MakeUnexpected(currentPath.error());
    return (*currentPath / path).lexicallyNormal();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GlobalFilesystemDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> CreateDirectorySingle(const Path<ArenaT>& path)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(CreateDirectory(path.c_str(), nullptr))
        return true;
    const ErrorCode createError = LastSystemError();
    if(createError.value() != ERROR_ALREADY_EXISTS)
        return MakeUnexpected(createError);
#else
    if(mkdir(path.c_str(), static_cast<mode_t>(s_CreateDirectoryPermissionMask)) == 0)
        return true;
    const ErrorCode createError = LastSystemError();
    if(createError != ErrorCondition::file_exists)
        return MakeUnexpected(createError);
#endif
    const auto directory = IsDirectory(path);
    if(!directory)
        return MakeUnexpected(directory.error());
    if(!*directory)
        return MakeUnexpected(createError);
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> CreateDirectories(const Path<ArenaT>& path){
    if(path.empty())
        return false;
    b8 createdAny = false;
    Path<ArenaT> current(path.arena());
    const Path<ArenaT> normalized = path.lexicallyNormal();
    for(const Path<ArenaT> component : normalized){
        if(GlobalFilesystemDetail::IsRootComponent(component)){
            current = component;
            continue;
        }
        current = current.empty() ? component : current / component;
        const auto directory = IsDirectory(current);
        if(!directory)
            return MakeUnexpected(directory.error());
        if(*directory)
            continue;
        const auto created = GlobalFilesystemDetail::CreateDirectorySingle(current);
        if(!created)
            return MakeUnexpected(created.error());
        createdAny = createdAny || *created;
    }
    return createdAny;
}

template<typename ArenaT>
[[nodiscard]] inline Expected<void, ErrorCode> EnsureDirectories(const Path<ArenaT>& path){
    const auto created = CreateDirectories(path);
    if(!created)
        return MakeUnexpected(created.error());
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
[[nodiscard]] inline Expected<b8, ErrorCode> RemoveFile(const Path<ArenaT>& path)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(DeleteFile(path.c_str()))
        return true;
    const DWORD error = GetLastError();
    if(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND)
        return false;
#else
    if(std::remove(path.c_str()) == 0)
        return true;
    if(errno == ENOENT || errno == ENOTDIR)
        return false;
#endif
    return MakeUnexpected(LastSystemError());
}

template<typename FromArenaT, typename ToArenaT>
[[nodiscard]] inline Expected<void, ErrorCode> RenamePath(const Path<FromArenaT>& from, const Path<ToArenaT>& to)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(MoveFileEx(from.c_str(), to.c_str(), MOVEFILE_REPLACE_EXISTING))
#else
    if(std::rename(from.c_str(), to.c_str()) == 0)
#endif
        return {};
    return MakeUnexpected(LastSystemError());
}

struct DiskFileStamp{
    u64 sizeBytes = 0u;
    u64 mtimeLow = 0u;
    u64 mtimeHigh = 0u;
};

template<typename ArenaT>
[[nodiscard]] inline Expected<DiskFileStamp> QueryDiskFileStamp(const Path<ArenaT>& diskPath)noexcept{
    DiskFileStamp stamp;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    WIN32_FILE_ATTRIBUTE_DATA attrData{};
    if(!::GetFileAttributesExW(diskPath.c_str(), GetFileExInfoStandard, &attrData))
        return MakeUnexpected(Failure{});
    if((attrData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u)
        return MakeUnexpected(Failure{});
    stamp.sizeBytes = (static_cast<u64>(attrData.nFileSizeHigh) << 32u) | static_cast<u64>(attrData.nFileSizeLow);
    stamp.mtimeLow = static_cast<u64>(attrData.ftLastWriteTime.dwLowDateTime);
    stamp.mtimeHigh = static_cast<u64>(attrData.ftLastWriteTime.dwHighDateTime);
    return stamp;
#else
    struct stat status{};
    if(::stat(diskPath.c_str(), &status) != 0 || S_ISDIR(status.st_mode))
        return MakeUnexpected(Failure{});
    stamp.sizeBytes = static_cast<u64>(status.st_size);
    stamp.mtimeLow = static_cast<u64>(status.st_mtime);
#if defined(__APPLE__)
    stamp.mtimeHigh = static_cast<u64>(status.st_mtimespec.tv_nsec);
#elif defined(_POSIX_C_SOURCE) && _POSIX_C_SOURCE >= 200809L
    stamp.mtimeHigh = static_cast<u64>(status.st_mtim.tv_nsec);
#else
    stamp.mtimeHigh = 0u;
#endif
    return stamp;
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

