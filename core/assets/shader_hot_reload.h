// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"

#include <global/expected.h>
#include <global/span.h>
#include <global/unique_ptr.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class OverrideAssetBinarySource;

interface IShaderHotReloader{
public:
    virtual ~IShaderHotReloader()noexcept = default;

    virtual b8 init(const ::Path<::ArenaBase>& repoRoot, Span<const ::Path<::ArenaBase>> includeDirectories, const ::Path<::ArenaBase>& compositionManifestPath, Span<const ::Path<::ArenaBase>> shaderFiles, b8 emitDebugInfo) = 0;
    [[nodiscard]] virtual usize watchedSourceCount()const = 0;
    virtual u32 poll(OverrideAssetBinarySource& overrides, Vector<Name, ::ArenaBase>& reloadedShaderIds) = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using ShaderHotReloadFactory = UniquePtr<IShaderHotReloader>(*)(AssetArena& arena);

class ShaderHotReloadAutoRegistrar final{
public:
    explicit ShaderHotReloadAutoRegistrar(ShaderHotReloadFactory factory);
};

[[nodiscard]] Expected<UniquePtr<IShaderHotReloader>> CreateRegisteredShaderHotReloader(AssetArena& arena);

#define NWB_REGISTER_SHADER_HOT_RELOAD(factory) \
    static const ::NWB::Core::Assets::ShaderHotReloadAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbShaderHotReloadRegistrar_)(&factory);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

