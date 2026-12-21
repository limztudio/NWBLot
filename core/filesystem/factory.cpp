// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "factory.h"

#include <core/common/log.h>

#include <global/sync.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_filesystem_factory{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class FilesystemProviderStore final : NoCopy{
public:
    [[nodiscard]] b8 registerCallbacks(FilesystemProviderCallbacks callbacks){
        if(!callbacks.filesystemFactory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("FilesystemProviderRegistry: filesystem factory must not be null"));
            return false;
        }
        ScopedLock lock(m_mutex);
        m_callbacks = Move(callbacks);
        m_registered = true;
        return true;
    }

    [[nodiscard]] b8 hasProvider()const noexcept{
        NothrowScopedLock lock(m_mutex);
        return m_registered;
    }

    [[nodiscard]] b8 tryAcquire(FilesystemProviderCallbacks& outCallbacks){
        NothrowScopedLock lock(m_mutex);
        if(!m_registered)
            return false;
        outCallbacks = m_callbacks;
        return true;
    }


private:
    mutable Futex m_mutex;
    FilesystemProviderCallbacks m_callbacks;
    b8 m_registered = false;
};

[[nodiscard]] FilesystemProviderStore& GetFilesystemProviderStore()noexcept{
    static FilesystemProviderStore s_Store;
    return s_Store;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 FilesystemProviderRegistry::Register(FilesystemProviderCallbacks callbacks){
    return __hidden_filesystem_factory::GetFilesystemProviderStore().registerCallbacks(Move(callbacks));
}

b8 FilesystemProviderRegistry::HasProvider()noexcept{
    return __hidden_filesystem_factory::GetFilesystemProviderStore().hasProvider();
}

b8 FilesystemProviderRegistry::TryAcquire(FilesystemProviderCallbacks& outCallbacks){
    return __hidden_filesystem_factory::GetFilesystemProviderStore().tryAcquire(outCallbacks);
}

FilesystemProviderAutoRegistrar::FilesystemProviderAutoRegistrar(FilesystemProviderCallbacks callbacks)noexcept{
    (void)FilesystemProviderRegistry::Register(Move(callbacks));
}

Expected<UniquePtr<IFilesystem>> CreateFilesystem(Alloc::GlobalArena& arena, const VolumeMountDesc& desc, const FilesystemFactory& factory){
    if(!factory){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Filesystem: a filesystem factory is required"));
        return MakeUnexpected(Failure{});
    }

    auto created = factory(arena, desc);
    if(!created)
        return MakeUnexpected(created.error());
    UniquePtr<IFilesystem> filesystem = Move(*created);
    if(!filesystem){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Filesystem: factory did not create a filesystem"));
        return MakeUnexpected(Failure{});
    }
    if(!filesystem->mount(desc))
        return MakeUnexpected(Failure{});
    return filesystem;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FILESYSTEM_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

