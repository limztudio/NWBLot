// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "shader_hot_reload.h"

#include "arena_names.h"

#include <core/common/log.h>

#include <global/auto_registration.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ShaderHotReloadAutoRegistrar::ShaderHotReloadAutoRegistrar(const ShaderHotReloadFactory factory){
    ::RegisterAutoFactory(QueryAssetAutoRegistrationQueue<NotNull<ShaderHotReloadFactory>, AssetsArenaScope::s_ShaderHotReloadQueueArena>(), factory);
}

Expected<UniquePtr<IShaderHotReloader>> CreateRegisteredShaderHotReloader(AssetArena& arena){
    Alloc::ScratchArena scratch(AssetsArenaScope::s_ShaderHotReloadQueueArena);
    Vector<NotNull<ShaderHotReloadFactory>, Alloc::ScratchArena> factories(scratch);
    QueryAssetAutoRegistrationQueue<NotNull<ShaderHotReloadFactory>, AssetsArenaScope::s_ShaderHotReloadQueueArena>().copyTo(factories);
    if(factories.size() != 1u){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Shader hot reload requires one registered provider, found {}"), factories.size());
        return MakeUnexpected(Failure{});
    }
    auto reloader = (*factories.front())(arena);
    if(!reloader){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Shader hot-reload provider did not create a reloader"));
        return MakeUnexpected(Failure{});
    }
    return reloader;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

