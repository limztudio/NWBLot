// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "filesystem.h"

#include <global/inplace_function.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using FilesystemFactory = Function<Expected<UniquePtr<IFilesystem>>(Alloc::GlobalArena& arena, const VolumeMountDesc& desc)>;
using FilesystemExistsProbe = InplaceFunction<0u, Expected<b8, ErrorCode>(const ::Path<::ArenaBase>&, AStringView)>;

struct FilesystemProviderCallbacks{
    FilesystemFactory filesystemFactory;
    FilesystemFactory pipelineCacheFilesystemFactory;
    FilesystemExistsProbe filesystemExists;
};

class FilesystemProviderRegistry final{
public:
    [[nodiscard]] static b8 Register(FilesystemProviderCallbacks callbacks);
    [[nodiscard]] static b8 HasProvider()noexcept;
    [[nodiscard]] static b8 TryAcquire(FilesystemProviderCallbacks& outCallbacks);
};

class FilesystemProviderAutoRegistrar final : NoCopy{
public:
    explicit FilesystemProviderAutoRegistrar(FilesystemProviderCallbacks callbacks)noexcept;
};

#define NWB_FILESYSTEM_UNIQUE_NAME_JOIN2(a, b) a##b
#define NWB_FILESYSTEM_UNIQUE_NAME_JOIN(a, b) NWB_FILESYSTEM_UNIQUE_NAME_JOIN2(a, b)
#define NWB_FILESYSTEM_UNIQUE_NAME(base) NWB_FILESYSTEM_UNIQUE_NAME_JOIN(base, __LINE__)

#define NWB_REGISTER_FILESYSTEM_PROVIDER(fsFactory, cacheFactory, existsProbe) \
    static const ::NWB::Core::Filesystem::FilesystemProviderAutoRegistrar NWB_FILESYSTEM_UNIQUE_NAME(s_NwbFilesystemProvider_)( \
        ::NWB::Core::Filesystem::FilesystemProviderCallbacks{ fsFactory(), cacheFactory(), existsProbe() } \
    );

[[nodiscard]] Expected<UniquePtr<IFilesystem>> CreateFilesystem(Alloc::GlobalArena& arena, const VolumeMountDesc& desc, const FilesystemFactory& factory);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

