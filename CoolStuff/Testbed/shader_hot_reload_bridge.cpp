// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "shader_hot_reload_bridge.h"

#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
#include <core/common/log.h>
#include <global/filesystem/operations.h>
#include <impl/assets_shader/shader_hot_reloader.adhd.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Testbed{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)

namespace __hidden_shader_hot_reload{

inline constexpr Name s_HotReloadBridgeArenaName("testbed/shader_hot_reload");

void AppendDirectoryIfExists(
    ::ArenaBase& arena,
    const ::Path<::ArenaBase>& dir,
    Vector<::Path<::ArenaBase>, Core::Alloc::GlobalArena>& outDirs
){
    const auto isDir = IsDirectory(dir);
    if(isDir && *isDir)
        outDirs.emplace_back(arena, dir);
}

};

TestbedShaderHotReloadBridge::TestbedShaderHotReloadBridge()noexcept
    : m_arena(__hidden_shader_hot_reload::s_HotReloadBridgeArenaName)
{}

TestbedShaderHotReloadBridge::~TestbedShaderHotReloadBridge()noexcept = default;

b8 TestbedShaderHotReloadBridge::init(ProjectRuntimeContext& context){
    this->shutdown();
    if(!context.isShaderHotReloadEnabled())
        return false;
    Core::Assets::OverrideAssetBinarySource* const overrides = context.assetBinaryOverrideSource();
    if(!overrides)
        return false;

    const TString repoRootNative = ConvertString(m_arena, AStringView(NWB_SHADER_HOT_RELOAD_REPO_ROOT));
    const TString listPathNative = ConvertString(m_arena, AStringView(NWB_SHADER_HOT_RELOAD_LIST_PATH));
    const TString cfgNative = ConvertString(m_arena, AStringView(NWB_SHADER_HOT_RELOAD_CFG));

    const ::Path<::ArenaBase> repoRoot(m_arena, TStringView(repoRootNative));
    const ::Path<::ArenaBase> shaderListPath(m_arena, TStringView(listPathNative));
    const ::Path<::ArenaBase> workDir = (repoRoot / FOUNDATION_TEXT("__asset_cache")) / FOUNDATION_TEXT("hot_reload");
    const ::Path<::ArenaBase> cacheDir = (repoRoot / FOUNDATION_TEXT("__asset_cache")) / TStringView(cfgNative);

    Vector<::Path<::ArenaBase>, Core::Alloc::GlobalArena> includeDirs(m_arena);
    includeDirs.reserve(7u);

    const ::Path<::ArenaBase> bindDir = cacheDir / FOUNDATION_TEXT("material_bind_includes");
    const ::Path<::ArenaBase> deferredDir = cacheDir / FOUNDATION_TEXT("deferred_modules");
    const ::Path<::ArenaBase> shadowDir = cacheDir / FOUNDATION_TEXT("shadow_modules");
    const ::Path<::ArenaBase> csgDir = cacheDir / FOUNDATION_TEXT("csg_modules");
    const ::Path<::ArenaBase> implAssetsDir = (repoRoot / FOUNDATION_TEXT("impl")) / FOUNDATION_TEXT("assets");
    const ::Path<::ArenaBase> testbedAssetsDir = ((repoRoot / FOUNDATION_TEXT("CoolStuff")) / FOUNDATION_TEXT("Testbed")) / FOUNDATION_TEXT("assets");

    __hidden_shader_hot_reload::AppendDirectoryIfExists(m_arena, bindDir, includeDirs);
    __hidden_shader_hot_reload::AppendDirectoryIfExists(m_arena, deferredDir, includeDirs);
    __hidden_shader_hot_reload::AppendDirectoryIfExists(m_arena, shadowDir, includeDirs);
    __hidden_shader_hot_reload::AppendDirectoryIfExists(m_arena, csgDir, includeDirs);
    includeDirs.emplace_back(m_arena, repoRoot);
    __hidden_shader_hot_reload::AppendDirectoryIfExists(m_arena, implAssetsDir, includeDirs);
    __hidden_shader_hot_reload::AppendDirectoryIfExists(m_arena, testbedAssetsDir, includeDirs);

    const AStringView plannedMacroInclude("NWB_CSG_PROJECT_EVALUATOR_MODULE");
    m_reloader = MakeUnique<Impl::ShaderHotReloader>(m_arena);
    if(!m_reloader->initFromShaderListFile(
        repoRoot,
        workDir,
        Span<const ::Path<::ArenaBase>>(includeDirs.data(), includeDirs.size()),
        Span<const AStringView>(&plannedMacroInclude, 1u),
        shaderListPath
    )){
        m_reloader.reset();
        return false;
    }

    NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("ProjectTestbed: shader hot-reload watching {} shader sources"), m_reloader->watchedSourceCount());
    return true;
}

void TestbedShaderHotReloadBridge::shutdown()noexcept{
    m_reloader.reset();
}

u32 TestbedShaderHotReloadBridge::poll(ProjectRuntimeContext& context, Vector<Name, ::ArenaBase>& outReloadedShaderIds){
    outReloadedShaderIds.clear();
    if(!m_reloader || !context.isShaderHotReloadEnabled())
        return 0u;
    Core::Assets::OverrideAssetBinarySource* const overrides = context.assetBinaryOverrideSource();
    if(!overrides)
        return 0u;
    return m_reloader->poll(*overrides, outReloadedShaderIds);
}

#else

TestbedShaderHotReloadBridge::TestbedShaderHotReloadBridge()noexcept = default;
TestbedShaderHotReloadBridge::~TestbedShaderHotReloadBridge()noexcept = default;

b8 TestbedShaderHotReloadBridge::init(ProjectRuntimeContext&){
    return false;
}

void TestbedShaderHotReloadBridge::shutdown()noexcept{
}

u32 TestbedShaderHotReloadBridge::poll(ProjectRuntimeContext&, Vector<Name, ::ArenaBase>& outReloadedShaderIds){
    outReloadedShaderIds.clear();
    return 0u;
}

#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
