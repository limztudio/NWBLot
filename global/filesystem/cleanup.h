// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "operations.h"
#include "../not_null.h"

#if !defined(FOUNDATION_PLATFORM_WINDOWS)
#include <fcntl.h>
#include <limits.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GlobalFilesystemCleanupDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename CharT>
[[nodiscard]] inline usize NamedPathEnd(const BasicStringView<CharT> path)noexcept(IsArithmetic_V<CharT>){
    usize end = path.size();
    while(end != 0u && GlobalFilesystemPathDetail::IsSeparator(path[end - 1u]))
        --end;
    return end;
}

template<typename CharT>
[[nodiscard]] inline b8 HasNamedLeaf(const BasicStringView<CharT> path, const usize end)noexcept(IsArithmetic_V<CharT>){
    usize begin = end;
    while(begin != 0u && !GlobalFilesystemPathDetail::IsSeparator(path[begin - 1u]))
        --begin;
    const usize rootNameEnd = GlobalFilesystemPathDetail::RootNameLength(path);
    if(begin < rootNameEnd)
        begin = rootNameEnd;
    const BasicStringView<CharT> leaf(path.data() + begin, end - begin);
    return !leaf.empty() && !IsDot(leaf) && !IsDotDot(leaf);
}

#if defined(FOUNDATION_PLATFORM_WINDOWS)
inline constexpr usize s_PathCapacity = 32768u;
inline constexpr WStringView s_DevicePrefix = LR"(\\?\)";
inline constexpr WStringView s_DosDevicePrefix = LR"(\\.\)";
inline constexpr WStringView s_UncPrefix = LR"(\\)";
inline constexpr WStringView s_DeviceUncPrefix = LR"(\\?\UNC\)";
inline constexpr usize s_DeviceUncInsertLength = s_DeviceUncPrefix.size() - s_UncPrefix.size();
inline constexpr usize s_DeviceDrivePrefixLength = s_DevicePrefix.size() + GlobalFilesystemPathDetail::s_DriveRootNameLength;
inline constexpr usize s_DeviceDriveRootLength = s_DeviceDrivePrefixLength + 1u;
inline constexpr usize s_UncRootComponentCount = 2u;
inline constexpr WStringView s_WildcardSuffix = LR"(\*)";
inline constexpr usize s_ChildNameOverhead = 2u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline ErrorCode WindowsError(const DWORD error)noexcept{
    return ErrorCode(static_cast<i32>(error), SystemCategory());
}

[[nodiscard]] inline b8 IsMissing(const DWORD error)noexcept{
    return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
}

[[nodiscard]] inline usize WindowsRootLength(const WStringView path)noexcept{
    usize begin = 0u;
    if(path.starts_with(s_DevicePrefix) || path.starts_with(s_DosDevicePrefix)){
        const WStringView tail = path.substr(s_DevicePrefix.size());
        constexpr WStringView s_UncTail = s_DeviceUncPrefix.substr(s_DevicePrefix.size());
        if(tail.size() >= s_UncTail.size() && (tail[0] == L'U' || tail[0] == L'u') && (tail[1] == L'N' || tail[1] == L'n') && (tail[2] == L'C' || tail[2] == L'c') && tail[s_UncTail.size() - 1u] == L'\\')
            begin = s_DeviceUncPrefix.size();
        else if(path.size() >= s_DeviceDrivePrefixLength && path[s_DeviceDrivePrefixLength - 1u] == L':')
            return path.size() >= s_DeviceDriveRootLength && GlobalFilesystemPathDetail::IsSeparator(path[s_DeviceDrivePrefixLength]) ? s_DeviceDriveRootLength : s_DeviceDrivePrefixLength;
        else
            return path.size();
    }
    else if(path.size() >= s_UncPrefix.size() && GlobalFilesystemPathDetail::IsSeparator(path[0]) && GlobalFilesystemPathDetail::IsSeparator(path[1]))
        begin = s_UncPrefix.size();
    else
        return GlobalFilesystemPathDetail::RootDirectoryLength(path);

    usize component = 0u;
    for(usize cursor = begin; cursor < path.size(); ++cursor){
        if(GlobalFilesystemPathDetail::IsSeparator(path[cursor])){
            if(++component == s_UncRootComponentCount)
                return cursor + 1u;
        }
    }
    return path.size();
}

[[nodiscard]] inline Expected<void, ErrorCode> RemoveWindowsTree(Array<wchar, s_PathCapacity>& path, const usize rootEnd)noexcept{
    usize end = rootEnd;
    for(;;){
        const DWORD attributes = GetFileAttributesW(path.data());
        if(attributes == INVALID_FILE_ATTRIBUTES){
            const DWORD error = GetLastError();
            if(!IsMissing(error))
                return MakeUnexpected(WindowsError(error));
        }
        else if((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0u || (attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u){
            const BOOL removed = (attributes & FILE_ATTRIBUTE_DIRECTORY) != 0u ? RemoveDirectoryW(path.data()) : DeleteFileW(path.data());
            if(!removed){
                const DWORD error = GetLastError();
                if(!IsMissing(error))
                    return MakeUnexpected(WindowsError(error));
            }
        }
        else{
            if(end >= s_PathCapacity - s_WildcardSuffix.size())
                return MakeUnexpected(WindowsError(ERROR_FILENAME_EXCED_RANGE));
            for(usize index = 0u; index < s_WildcardSuffix.size(); ++index)
                path[end + index] = s_WildcardSuffix[index];
            path[end + s_WildcardSuffix.size()] = 0;
            WIN32_FIND_DATAW data = {};
            const HANDLE findHandle = FindFirstFileW(path.data(), &data);
            path[end] = 0;
            b8 hasChild = false;
            ErrorCode iterationError;
            if(findHandle != INVALID_HANDLE_VALUE){
                for(;;){
                    const WStringView name(data.cFileName);
                    if(!IsDot(name) && !IsDotDot(name)){
                        if(name.size() > s_PathCapacity - end - s_ChildNameOverhead)
                            iterationError = WindowsError(ERROR_FILENAME_EXCED_RANGE);
                        else{
                            path[end] = L'\\';
                            for(usize index = 0u; index < name.size(); ++index)
                                path[end + 1u + index] = name[index];
                            end += name.size() + 1u;
                            path[end] = 0;
                            hasChild = true;
                        }
                        break;
                    }
                    if(FindNextFileW(findHandle, &data))
                        continue;
                    const DWORD error = GetLastError();
                    if(error != ERROR_NO_MORE_FILES)
                        iterationError = WindowsError(error);
                    break;
                }
                if(!FindClose(findHandle) && !iterationError)
                    iterationError = LastSystemError();
            }
            else{
                const DWORD error = GetLastError();
                if(!IsMissing(error) && error != ERROR_NO_MORE_FILES)
                    iterationError = WindowsError(error);
            }
            if(iterationError)
                return MakeUnexpected(iterationError);
            if(hasChild)
                continue;
            if(!RemoveDirectoryW(path.data())){
                const DWORD error = GetLastError();
                if(!IsMissing(error))
                    return MakeUnexpected(WindowsError(error));
            }
        }
        if(end == rootEnd)
            return {};
        while(end > rootEnd && path[end - 1u] != L'\\')
            --end;
        path[--end] = 0;
    }
}
#else


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 IsMissing(const int error)noexcept{
    return error == ENOENT || error == ENOTDIR;
}

[[nodiscard]] inline ErrorCode RemoveAt(const int parent, const NotNull<const char*> name)noexcept{
    struct stat status = {};
    if(fstatat(parent, name.get(), &status, AT_SYMLINK_NOFOLLOW) != 0){
        const int error = errno;
        return IsMissing(error) ? ErrorCode{} : ErrorCode(error, GenericCategory());
    }
    if(!S_ISDIR(status.st_mode)){
        if(unlinkat(parent, name.get(), 0) == 0 || errno == ENOENT)
            return {};
        return LastSystemError();
    }
    const int descriptor = openat(parent, name.get(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if(descriptor < 0){
        const int error = errno;
        return error == ENOENT ? ErrorCode{} : ErrorCode(error, GenericCategory());
    }
    DIR* const directory = fdopendir(descriptor);
    if(directory == nullptr){
        ErrorCode error = LastSystemError();
        if(close(descriptor) != 0 && !error)
            error = LastSystemError();
        return error;
    }
    ErrorCode error;
    for(;;){
        errno = 0;
        const dirent* const entry = readdir(directory);
        if(entry == nullptr){
            if(errno != 0)
                error = LastSystemError();
            break;
        }
        const AStringView child(entry->d_name);
        if(IsDot(child) || IsDotDot(child))
            continue;
        error = RemoveAt(descriptor, MakeNotNull<const char*>(entry->d_name));
        if(error)
            break;
    }
    if(closedir(directory) != 0 && !error)
        error = LastSystemError();
    if(error)
        return error;
    if(unlinkat(parent, name.get(), AT_REMOVEDIR) == 0 || errno == ENOENT)
        return {};
    return LastSystemError();
}
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] FOUNDATION_INLINE Expected<void, ErrorCode> RemoveAllForCleanupText(const BasicStringView<typename Path<::ArenaBase>::value_type> text, [[maybe_unused]] const typename Path<::ArenaBase>::value_type* const cstr)noexcept{
    if(text.empty())
        return {};
    const usize namedEnd = GlobalFilesystemCleanupDetail::NamedPathEnd(text);
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(text.find(L'\0') != decltype(text)::npos || !GlobalFilesystemCleanupDetail::HasNamedLeaf(text, namedEnd) || namedEnd <= GlobalFilesystemCleanupDetail::WindowsRootLength(text))
        return MakeUnexpected(GlobalFilesystemCleanupDetail::WindowsError(ERROR_INVALID_NAME));
    Array<wchar, GlobalFilesystemCleanupDetail::s_PathCapacity> buffer = {};
    const DWORD absoluteSize = GetFullPathNameW(cstr, static_cast<DWORD>(GlobalFilesystemCleanupDetail::s_PathCapacity), buffer.data(), nullptr);
    if(absoluteSize == 0u)
        return MakeUnexpected(LastSystemError());
    if(absoluteSize >= GlobalFilesystemCleanupDetail::s_PathCapacity)
        return MakeUnexpected(GlobalFilesystemCleanupDetail::WindowsError(ERROR_FILENAME_EXCED_RANGE));
    usize end = GlobalFilesystemCleanupDetail::NamedPathEnd(WStringView(buffer.data(), absoluteSize));
    if(end <= GlobalFilesystemCleanupDetail::WindowsRootLength(WStringView(buffer.data(), absoluteSize)))
        return MakeUnexpected(GlobalFilesystemCleanupDetail::WindowsError(ERROR_INVALID_NAME));
    buffer[end] = 0;
    const WStringView absolutePath(buffer.data(), end);
    if(absolutePath.starts_with(GlobalFilesystemCleanupDetail::s_DosDevicePrefix)){
        const WStringView prefix = GlobalFilesystemCleanupDetail::s_DevicePrefix;
        for(usize index = 0u; index < prefix.size(); ++index)
            buffer[index] = prefix[index];
    }
    else if(!absolutePath.starts_with(GlobalFilesystemCleanupDetail::s_DevicePrefix)){
        const WStringView uncPrefix = GlobalFilesystemCleanupDetail::s_UncPrefix;
        const b8 unc = absolutePath.starts_with(uncPrefix);
        const WStringView prefix = unc ? GlobalFilesystemCleanupDetail::s_DeviceUncPrefix : GlobalFilesystemCleanupDetail::s_DevicePrefix;
        const usize insertCount = unc ? GlobalFilesystemCleanupDetail::s_DeviceUncInsertLength : prefix.size();
        if(end > GlobalFilesystemCleanupDetail::s_PathCapacity - insertCount - 1u)
            return MakeUnexpected(GlobalFilesystemCleanupDetail::WindowsError(ERROR_FILENAME_EXCED_RANGE));
        const usize preservedBegin = unc ? uncPrefix.size() : 0u;
        for(usize index = end + 1u; index > preservedBegin; --index)
            buffer[index - 1u + insertCount] = buffer[index - 1u];
        for(usize index = 0u; index < prefix.size(); ++index)
            buffer[index] = prefix[index];
        end += insertCount;
    }
    return GlobalFilesystemCleanupDetail::RemoveWindowsTree(buffer, end);
#else
    if(text.find('\0') != decltype(text)::npos || !GlobalFilesystemCleanupDetail::HasNamedLeaf(text, namedEnd))
        return MakeUnexpected(ErrorCode(EINVAL, GenericCategory()));
    int parent = open(text[0] == '/' ? "/" : ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if(parent < 0)
        return MakeUnexpected(LastSystemError());
    ErrorCode error;
    usize begin = text[0] == '/' ? 1u : 0u;
    while(begin < namedEnd){
        while(begin < namedEnd && text[begin] == '/')
            ++begin;
        usize end = begin;
        while(end < namedEnd && text[end] != '/')
            ++end;
        if(end - begin > NAME_MAX){
            error = ErrorCode(ENAMETOOLONG, GenericCategory());
            break;
        }
        Array<char, NAME_MAX + 1u> component = {};
        for(usize index = begin; index < end; ++index)
            component[index - begin] = text[index];
        component[end - begin] = 0;
        if(end == namedEnd){
            error = GlobalFilesystemCleanupDetail::RemoveAt(parent, MakeNotNull<const char*>(component.data()));
            break;
        }
        const int next = openat(parent, component.data(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
        if(next < 0){
            const int nativeError = errno;
            if(!GlobalFilesystemCleanupDetail::IsMissing(nativeError))
                error = ErrorCode(nativeError, GenericCategory());
            break;
        }
        if(close(parent) != 0){
            error = LastSystemError();
            if(close(next) != 0 && !error)
                error = LastSystemError();
            parent = -1;
            break;
        }
        parent = next;
        begin = end + 1u;
    }
    if(parent >= 0 && close(parent) != 0 && !error)
        error = LastSystemError();
    if(error)
        return MakeUnexpected(error);
    return {};
#endif
}

template<typename ArenaT>
[[nodiscard]] FOUNDATION_INLINE Expected<void, ErrorCode> RemoveAllForCleanup(const Path<ArenaT>& path)noexcept{
    return RemoveAllForCleanupText(path.native(), path.c_str());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

