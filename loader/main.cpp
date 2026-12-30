// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <loader/callback_shutdown.h>
#include <loader/project_asset_path.h>
#include <loader/runtime_constants.adhd.h>
#include <loader/crash_reporting.adhd.h>
#include <loader/resource_mount_resolver.adhd.h>

#include <impl/assets_scene/asset.adhd.h>
#include <impl/ecs_scene/logic_system.adhd.h>

#include <logger/client/module.adhd.h>
#include <logger/client/standalone.adhd.h>
#include <logger/common/options.adhd.h>

#include <core/alloc/module.h>
#include <core/assets/auto_registration.h>
#include <core/assets/manager.h>
#include <core/assets/registry.h>
#include <core/common/application_entry.h>
#include <core/crash/module.h>
#include <core/crash/package_names.h>
#include <core/ecs/subsystem.h>
#include <core/ecs/world.h>
#include <core/filesystem/factory.h>
#include <core/frame/module.h>
#include <core/frame/runtime_context.h>
#include <core/graphics/rhi/gpu_crash_diagnostics.h>
#include <core/graphics/shader_archive.h>

#include <global/command_line.h>
#include <global/filesystem.h>
#include <global/filesystem/executable_paths.h>
#include <global/terminal_entry.h>

#if !defined(NWB_FINAL)
#include <core/assets/override_binary_source.h>
#endif
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
#include <core/assets/shader_hot_reload.h>

#include <global/filesystem/operations.h>
#include <global/filesystem/operations_file_io.h>
#include <global/filesystem/path_identity.h>
#include <global/text_trim_parse.h>
#endif

#include <CLI.hpp>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_loader{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using namespace NWB::LoaderDetail;
using CrashArena = NWB::Core::Alloc::PersistentArena;

struct LoaderRuntimeFlags{
#if !defined(NWB_FINAL)
    b8 enableGpuDebug = false;
    b8 enableShaderHotReload = false;
#endif
    b8 forceSdrOutput = false;
    b8 disableHardwareRayTracing = false;
    b8 borderlessWindow = false;
    b8 useStandaloneLogger = false;
};

[[nodiscard]] b8 ShouldUseStandaloneLogger(const AStringView address, const u16 port)noexcept{
    return address.empty() || port == s_StandaloneLoggerPort;
}

[[nodiscard]] b8 ValidateProjectFrameClientSize(const u16 width, const u16 height){
    if(width == s_EmptyFrameClientExtent || height == s_EmptyFrameClientExtent){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Invalid project frame client size: {}x{}"), width, height);
        return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 InstallCrashReporting(CrashArena& crashArena){
    auto executableDirectory = ExecutablePaths(crashArena).directory();
    if(!executableDirectory)
        executableDirectory = ::Path<CrashArena>(crashArena, s_FallbackExecutableDirectory);

    auto executableName = ExecutablePaths(crashArena).name();
    if(!executableName)
        executableName = ::Path<CrashArena>(crashArena, s_FallbackExecutableName);

#if defined(FOUNDATION_UNICODE)
    const AString<CrashArena> applicationName = PathToString<char>(crashArena, *executableName);
#else
    const AStringView applicationName = executableName->native();
#endif

    NWB::Core::Crash::CrashConfig crashConfig(crashArena);
    crashConfig.applicationName = AStringView(applicationName);
    crashConfig.buildId = s_UnknownBuildLabel;
    crashConfig.version = s_UnknownBuildLabel;
    crashConfig.spoolDirectory = *executableDirectory / NWB::Core::Crash::PackageNames::s_DefaultRootDirectoryName;
    crashConfig.dumpDetailMode = NWB::Core::Crash::DumpDetailMode::Small;

    if(!NWB::Core::Crash::InstallCrashHandler(crashConfig))
        return false;

    NWB::Core::RegisterGpuCrashSink([](void*, const NWB::Core::GpuCrashReport& report){
        const AStringView binaryDump = report.binaryDump ? AStringView(reinterpret_cast<const char*>(report.binaryDump), report.binaryDumpSize) : AStringView();
        const auto dumpKind = report.binaryDumpKind == NWB::Core::GpuCrashDumpKind::RadeonGpuDetective ? NWB::Core::Crash::GpuCrashDumpKind::RadeonGpuDetective : NWB::Core::Crash::GpuCrashDumpKind::Aftermath;
        const NWB::Core::Crash::CrashDumpResult dumpResult = NWB::Core::Crash::CaptureGpuCrashDump(AStringView(report.details), binaryDump, dumpKind);
        if(ShouldWarnOnGpuCrashDumpCapture(dumpResult.requestAccepted(), dumpResult.status == NWB::Core::Crash::CrashDumpStatus::PackageWriteFailed))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Loader: GPU crash dump capture failed (status {})"), static_cast<u32>(dumpResult.status));
    }, nullptr);
    return true;
}

struct LoaderShutdownHandler final : IShutdownCallback{
    NWB::Core::ECS::World& world;
    NWB::Impl::ActiveSceneSubsystems& activeSceneSubsystems;
    NWB::Core::Assets::AssetManager& assetManager;
    NWB::Core::RuntimeContext& runtimeContext;
    NWB::Core::GraphicsRuntime& graphics;

    LoaderShutdownHandler(
        NWB::Core::ECS::World& inWorld,
        NWB::Impl::ActiveSceneSubsystems& inSubsystems,
        NWB::Core::Assets::AssetManager& inAssetManager,
        NWB::Core::RuntimeContext& inRuntimeContext,
        NWB::Core::GraphicsRuntime& inGraphics
    )noexcept
        : world(inWorld)
        , activeSceneSubsystems(inSubsystems)
        , assetManager(inAssetManager)
        , runtimeContext(inRuntimeContext)
        , graphics(inGraphics)
    {}

    virtual void onShutdown()override{
        world.taskScope().wait();
        activeSceneSubsystems.deinitializeSubsystems(world, assetManager, Optional<NotNull<NWB::Core::RuntimeContext*>>(MakeNotNull(&runtimeContext)));
        const b8 deviceIdle = graphics.waitForIdle();
        FOUNDATION_FATAL_ASSERT_MSG(deviceIdle || graphics.isDeviceLost(), FOUNDATION_TEXT("Loader: shutdown requires either a completed device join or terminal device loss"));
        world.clear();
        activeSceneSubsystems.unloadScene();
    }
};

struct UpdateCallbackContext{
    NWB::Core::Frame& frame;
    NWB::Core::ECS::World& world;
    NWB::Impl::ActiveSceneSubsystems& activeSceneSubsystems;
    NWB::Core::Assets::AssetManager& assetManager;
    NWB::Core::RuntimeContext& runtimeContext;
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
    NWB::Core::GraphicsRuntime* graphics = nullptr;
    NWB::Core::Assets::OverrideAssetBinarySource* assetBinaryOverrides = nullptr;
    NWB::Core::Assets::IShaderHotReloader* shaderHotReloader = nullptr;
    f32 shaderHotReloadTimer = 0.0f;
    Vector<Name, ::ArenaBase> reloadedShaderIds;

    UpdateCallbackContext(
        NWB::Core::Frame& inFrame,
        NWB::Core::ECS::World& inWorld,
        NWB::Impl::ActiveSceneSubsystems& inSubsystems,
        NWB::Core::Assets::AssetManager& inAssetManager,
        NWB::Core::RuntimeContext& inRuntimeContext,
        NWB::Core::GraphicsArena& arena
    )noexcept
        : frame(inFrame)
        , world(inWorld)
        , activeSceneSubsystems(inSubsystems)
        , assetManager(inAssetManager)
        , runtimeContext(inRuntimeContext)
        , reloadedShaderIds(arena)
    {}
#else
    UpdateCallbackContext(
        NWB::Core::Frame& inFrame,
        NWB::Core::ECS::World& inWorld,
        NWB::Impl::ActiveSceneSubsystems& inSubsystems,
        NWB::Core::Assets::AssetManager& inAssetManager,
        NWB::Core::RuntimeContext& inRuntimeContext
    )noexcept
        : frame(inFrame)
        , world(inWorld)
        , activeSceneSubsystems(inSubsystems)
        , assetManager(inAssetManager)
        , runtimeContext(inRuntimeContext)
    {}
#endif
};

struct LoaderOptions{
    AString<NWB::Core::Alloc::ScratchArena> logAddress;
    AString<NWB::Core::Alloc::ScratchArena> crashUploadToken;
    AString<NWB::Core::Alloc::ScratchArena> projectAssetPath;
    AString<NWB::Core::Alloc::ScratchArena> sceneAssetPath;
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
    AString<NWB::Core::Alloc::ScratchArena> shaderHotReloadListPath;
    Vector<AString<NWB::Core::Alloc::ScratchArena>, NWB::Core::Alloc::ScratchArena> shaderHotReloadIncludeDirs;
#endif
    LoaderRuntimeFlags flags;
    u16 windowWidth = 0u;
    u16 windowHeight = 0u;


public:
    explicit LoaderOptions(NWB::Core::Alloc::ScratchArena& arena)noexcept(noexcept(AString<NWB::Core::Alloc::ScratchArena>(arena)))
        : logAddress(arena)
        , crashUploadToken(arena)
        , projectAssetPath(arena)
        , sceneAssetPath(arena)
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
        , shaderHotReloadListPath(arena)
        , shaderHotReloadIncludeDirs(arena)
#endif
    {}
};

#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
inline constexpr f32 s_ShaderHotReloadPollIntervalSeconds = 0.25f;

void AppendShaderHotReloadDirectory(
    const ::Path<::ArenaBase>& dir,
    const b8 requireExists,
    NWB::Core::Alloc::GlobalArena& arena,
    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena>& outDirs,
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena>& seenGenericKeys
){
    if(dir.empty())
        return;

    const auto resolved = ResolveComparisonPath(::Path<::ArenaBase>(arena, dir));
    const ::Path<::ArenaBase> normalized = resolved ? resolved->lexicallyNormal() : dir.lexicallyNormal();
    if(requireExists){
        const auto isDir = IsDirectory(normalized);
        if(!isDir || !*isDir)
            return;
    }

    const AString<NWB::Core::Alloc::GlobalArena> key = PathToGenericString<char>(arena, normalized);
    for(const AString<NWB::Core::Alloc::GlobalArena>& existing : seenGenericKeys){
        if(SameGenericPrefixText(AStringView(existing), AStringView(key)))
            return;
    }
    seenGenericKeys.push_back(key);
    outDirs.emplace_back(arena, normalized);
}

b8 ReadShaderHotReloadLinesFromFile(
    const ::Path<::ArenaBase>& listPath,
    NWB::Core::Alloc::GlobalArena& arena,
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena>& outLines
){
    AString<NWB::Core::Alloc::GlobalArena> content(arena);
    if(!ReadTextFile(listPath, content))
        return false;
    StripUtf8Bom(content);

    const AStringView text(content.data(), content.size());
    usize cursor = 0u;
    while(cursor < text.size()){
        const auto line = NextTextLine(text, cursor);
        if(!line)
            break;
        const AStringView trimmed = TrimView(*line);
        if(trimmed.empty())
            continue;
        outLines.emplace_back(trimmed.data(), trimmed.size(), arena);
    }
    return true;
}

b8 ReadShaderHotReloadPathsFromFile(
    const ::Path<::ArenaBase>& listPath,
    NWB::Core::Alloc::GlobalArena& arena,
    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena>& outPaths
){
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena> lines(arena);
    if(!ReadShaderHotReloadLinesFromFile(listPath, arena, lines))
        return false;
    outPaths.reserve(outPaths.size() + lines.size());
    for(const auto& line : lines){
        const TString nativePath = ConvertString(arena, AStringView(line.data(), line.size()));
        outPaths.emplace_back(arena, TStringView(nativePath));
    }
    return true;
}

void AppendShaderHotReloadIncludeDirsFromFile(
    const ::Path<::ArenaBase>& includesListPath,
    NWB::Core::Alloc::GlobalArena& arena,
    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena>& outDirs,
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena>& seenGenericKeys
){
    const auto regular = IsRegularFile(includesListPath);
    if(!regular || !*regular)
        return;

    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena> parsedDirs(arena);
    if(!ReadShaderHotReloadPathsFromFile(includesListPath, arena, parsedDirs))
        return;
    for(const ::Path<::ArenaBase>& dir : parsedDirs)
        AppendShaderHotReloadDirectory(dir, true, arena, outDirs, seenGenericKeys);
}

UniquePtr<NWB::Core::Assets::IShaderHotReloader> InitLoaderShaderHotReloader(
    NWB::Core::Alloc::GlobalArena& arena,
    const LoaderOptions& options,
    const ::Path<NWB::Core::Alloc::GlobalArena>& resourceMountDirectory
){
    auto created = NWB::Core::Assets::CreateRegisteredShaderHotReloader(arena);
    if(!created)
        return nullptr;
    auto reloader = Move(*created);
    const TString repoRootNative = ConvertString(arena, AStringView(NWB_SHADER_HOT_RELOAD_REPO_ROOT));
    const AStringView listPathView = options.shaderHotReloadListPath.empty()
        ? AStringView(NWB_SHADER_HOT_RELOAD_LIST_PATH)
        : AStringView(options.shaderHotReloadListPath.data(), options.shaderHotReloadListPath.size());
    const TString listPathNative = ConvertString(arena, listPathView);
    const TString includesListPathNative = ConvertString(arena, AStringView(NWB_SHADER_HOT_RELOAD_INCLUDES_PATH));

    const ::Path<::ArenaBase> repoRoot(arena, TStringView(repoRootNative));
    const ::Path<::ArenaBase> shaderListPath(arena, TStringView(listPathNative));
    const ::Path<::ArenaBase> includesListPath(arena, TStringView(includesListPathNative));
    const ::Path<::ArenaBase> compositionManifestPath = resourceMountDirectory.empty()
        ? ::Path<::ArenaBase>(arena)
        : (::Path<::ArenaBase>(arena, resourceMountDirectory.native()) / FOUNDATION_TEXT("shader_composition.manifest"));

    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena> includeDirs(arena);
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena> seenGenericKeys(arena);
    includeDirs.reserve(4u + options.shaderHotReloadIncludeDirs.size());
    seenGenericKeys.reserve(4u + options.shaderHotReloadIncludeDirs.size());

    AppendShaderHotReloadDirectory(repoRoot, false, arena, includeDirs, seenGenericKeys);

    for(const auto& rawInclude : options.shaderHotReloadIncludeDirs){
        const AStringView includeView(rawInclude.data(), rawInclude.size());
        if(includeView.empty())
            continue;
        const TString nativeInclude = ConvertString(arena, includeView);
        AppendShaderHotReloadDirectory(::Path<::ArenaBase>(arena, TStringView(nativeInclude)), true, arena, includeDirs, seenGenericKeys);
    }

    AppendShaderHotReloadIncludeDirsFromFile(includesListPath, arena, includeDirs, seenGenericKeys);

    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena> shaderFiles(arena);
    if(!ReadShaderHotReloadPathsFromFile(shaderListPath, arena, shaderFiles)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: failed to read shader hot-reload list '{}'"), PathToString<tchar>(shaderListPath));
        return nullptr;
    }

    const b8 emitDebugInfo = true;
    if(!reloader->init(
        repoRoot,
        Span<const ::Path<::ArenaBase>>(includeDirs.data(), includeDirs.size()),
        compositionManifestPath,
        Span<const ::Path<::ArenaBase>>(shaderFiles.data(), shaderFiles.size()),
        emitDebugInfo
    ))
        return nullptr;

    NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: shader hot-reload watching {} shader sources"), reloader->watchedSourceCount());
    return reloader;
}
#endif

b8 ProjectTickCallback(void* userData, const f32 delta){
    FOUNDATION_FATAL_ASSERT_MSG(userData, FOUNDATION_TEXT("ProjectTickCallback received null user data"));
    auto& updateContext = *MakeNotNull(static_cast<UpdateCallbackContext*>(userData));
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
    if(updateContext.shaderHotReloader && updateContext.assetBinaryOverrides && updateContext.graphics){
        const f32 finiteClampedDelta = (delta > 0.0f && delta < 1.0f)
            ? delta
            : ((delta - delta == 0.0f && delta >= 1.0f) ? s_ShaderHotReloadPollIntervalSeconds : 0.0f);
        updateContext.shaderHotReloadTimer += finiteClampedDelta;
        if(updateContext.shaderHotReloadTimer >= s_ShaderHotReloadPollIntervalSeconds){
            updateContext.shaderHotReloadTimer = 0.0f;
            if(updateContext.shaderHotReloader->poll(*updateContext.assetBinaryOverrides, updateContext.reloadedShaderIds) > 0u){
                if(!updateContext.graphics->waitForIdle())
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("Loader: waitForIdle failed during shader hot-reload invalidation"));
                else{
                    for(const Name& shaderId : updateContext.reloadedShaderIds){
                        const u32 invalidatedCount = updateContext.graphics->notifyShaderInvalidated(shaderId);
                        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: hot-reloaded shader '{}' ({} cache entries invalidated)"), ConvertString(shaderId.resolvedText()), invalidatedCount);
                    }
                }
            }
        }
    }
#endif

    NWB::Core::ECS::SubsystemContext subsystemContext(
        updateContext.world,
        updateContext.assetManager,
        updateContext.activeSceneSubsystems.scenePath(),
        updateContext.activeSceneSubsystems.loadedSubsystems(),
        &updateContext.runtimeContext,
        &updateContext.activeSceneSubsystems
    );
    subsystemContext.setWorldTickDelta(delta);
    subsystemContext.setSkipWorldTick(false);

    if(!updateContext.activeSceneSubsystems.updateSubsystems(subsystemContext, delta))
        return false;

    if(!subsystemContext.skipWorldTick() && !updateContext.frame.quitRequested()){
        const auto tickResult = updateContext.world.tick(subsystemContext.worldTickDelta());
        if(!tickResult){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: ECS world tick failed"));
            return false;
        }
    }

    if(!updateContext.frame.quitRequested()){
        if(!updateContext.activeSceneSubsystems.postUpdateSubsystems(subsystemContext, delta))
            return false;
    }
    return true;
}

class FilesystemAssetBinarySource final : public NWB::Core::Assets::IAssetBinarySource{
public:
    explicit FilesystemAssetBinarySource(NWB::Core::Filesystem::IFilesystem& filesystem)noexcept
        : m_filesystem(filesystem)
    {}


public:
    virtual b8 readAssetBinary(const Name& virtualPath, NWB::Core::Assets::AssetBytes& outBinary)const override{
        return m_filesystem.readFile(virtualPath, outBinary);
    }

    [[nodiscard]] virtual b8 visitAssetBinary(const Name& virtualPath, NWB::Core::Assets::AssetArena& fallbackArena, void* const context, b8 (* const visitor)(void* context, Span<const u8> bytes))const override{
        if(const auto visited = m_filesystem.visitWholeFile(virtualPath, { context, visitor }); visited.has_value())
            return *visited;
        return IAssetBinarySource::visitAssetBinary(virtualPath, fallbackArena, context, visitor);
    }


private:
    NWB::Core::Filesystem::IFilesystem& m_filesystem;
};

Expected<NWB::Core::GraphicsVector<NWB::Core::ShaderArchive::Record>> LoadShaderArchiveRecords(NWB::Core::GraphicsArena& arena, const NWB::Core::Assets::IAssetBinarySource& assetBinarySource){
    NWB::Core::Assets::AssetBytes indexBinary{arena};
    if(!assetBinarySource.readAssetBinary(NWB::Core::ShaderArchive::s_IndexVirtualPathName, indexBinary))
        return MakeUnexpected(Failure{});
    return NWB::Core::ShaderArchive::DeserializeIndex(arena, { indexBinary.data(), indexBinary.size() });
}

b8 ApplyGraphicsOptions(NWB::Core::GraphicsRuntime& graphics, const LoaderRuntimeFlags& flags){
    if(flags.disableHardwareRayTracing){
        if(!graphics.setHardwareRayTracingPolicy(NWB::Core::HardwareRayTracingPolicy::Disabled)){
            NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: hardware ray tracing policy must be selected before graphics initialization"));
            return false;
        }
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: hardware ray tracing disabled before device creation"));
    }

    if(flags.forceSdrOutput){
        if(!graphics.setHDR10OutputEnabled(false)){
            NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: SDR output must be selected before graphics initialization"));
            return false;
        }
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: forcing SDR presentation"));
    }

#if !defined(NWB_FINAL)
    if(flags.enableGpuDebug){
        if(!graphics.setDebugRuntimeEnabled(true)){
            NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: GPU debug runtime must be enabled before graphics initialization"));
            return false;
        }
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: GPU debug validation enabled"));
    }
#endif

    return true;
}

b8 UploadTelemetry(void* userData, const void* bytes, const usize byteCount){
    auto* logger = static_cast<NWB::Log::Client*>(userData);
    return logger && logger->enqueueTelemetry(BinaryByteView{ static_cast<const u8*>(bytes), byteCount });
}

int RunProjectRuntime(const LoaderOptions& options, NWB::Core::Alloc::ScratchArena& scratchArena, void* nativeInstance, NWB::Log::Client* telemetryClient){
    {
        NWB::Core::Filesystem::FilesystemProviderCallbacks provider{};
        if(!NWB::Core::Filesystem::FilesystemProviderRegistry::TryAcquire(provider) || !provider.filesystemFactory){
            NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Loader: the project must supply an asset filesystem factory before device initialization"));
            return s_LoaderExitFailure;
        }

        const b8 useDirectoryHint = !provider.filesystemExists;
        if(useDirectoryHint)
            provider.filesystemExists = [](const ::Path<::ArenaBase>& directory, AStringView){ return IsDirectory(directory); };

        const auto resourceDirectoryResult = ResolveResourceMountDirectory(scratchArena, provider.filesystemExists);
        if(!resourceDirectoryResult){
            const auto& error = resourceDirectoryResult.error();
            if(!useDirectoryHint){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: failed to inspect {} '{}': {}"), ConvertString(error.stage), PathToString<tchar>(error.path), ConvertString(error.code.message()));
                return s_LoaderExitFailure;
            }
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Loader: failed to inspect {} '{}': {}; continuing with custom filesystem factory"), ConvertString(error.stage), PathToString<tchar>(error.path), ConvertString(error.code.message()));
        }

        NWB::Core::Alloc::GlobalArena bootArena(Name("loader/boot"));
        const NWB::Path resourceMountDirectory = resourceDirectoryResult ? NWB::Path(bootArena, *resourceDirectoryResult) : NWB::Path(bootArena, s_ResourceDirectoryName);

        NWB::Core::Filesystem::VolumeMountDesc graphicsMount(bootArena);
        if(!graphicsMount.volumeName.assign(s_GraphicsVolumeName))
            return s_LoaderExitFailure;
        graphicsMount.mountDirectory = resourceMountDirectory;
        auto graphicsFilesystemResult = NWB::Core::Filesystem::CreateFilesystem(bootArena, graphicsMount, provider.filesystemFactory);
        if(!graphicsFilesystemResult)
            return s_LoaderExitFailure;
        UniquePtr<NWB::Core::Filesystem::IFilesystem> graphicsFilesystem = Move(*graphicsFilesystemResult);
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: mounted graphics volume from '{}'"), PathToString<tchar>(resourceMountDirectory));

        {
            FilesystemAssetBinarySource bootBinarySource(*graphicsFilesystem);
            NWB::Core::Assets::AssetRegistry bootAssetRegistry(bootArena);
            NWB::Core::Assets::RegisterAutoCollectedAssetCodecs(bootAssetRegistry);
            NWB::Core::Assets::AssetManager bootAssetManager(bootArena, bootAssetRegistry, bootBinarySource);

            const AStringView projectPathText = options.projectAssetPath.empty()
                ? ProjectAssetPathRegistry::DefaultPath()
                : AStringView(options.projectAssetPath.data(), options.projectAssetPath.size());
            const auto projectPathName = Name::FromText(projectPathText);
            if(!projectPathName){
                NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: invalid project asset virtual path '{}'"), ConvertString(projectPathText));
                return s_LoaderExitFailure;
            }

            auto loadedProject = bootAssetManager.loadSync(NWB::Impl::ProjectAsset::AssetTypeName(), *projectPathName);
            if(!loadedProject){
                NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: failed to load project asset '{}'"), ConvertString(projectPathText));
                return s_LoaderExitFailure;
            }
            const NWB::Impl::ProjectAsset* const projectAsset = NWB::Core::Assets::CastAsset<NWB::Impl::ProjectAsset>(loadedProject->get());
            if(!projectAsset){
                NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: asset '{}' is not a ProjectAsset"), ConvertString(projectPathText));
                return s_LoaderExitFailure;
            }

            const u16 frameClientWidth = options.windowWidth != 0u ? options.windowWidth : projectAsset->windowWidth();
            const u16 frameClientHeight = options.windowHeight != 0u ? options.windowHeight : projectAsset->windowHeight();
            if(!ValidateProjectFrameClientSize(frameClientWidth, frameClientHeight))
                return s_LoaderExitFailure;

            const AStringView titleUtf8 = projectAsset->windowTitle();
            if(titleUtf8.empty()){
                NWB_LOGGER_FATAL(FOUNDATION_TEXT("Invalid project window title"));
                return s_LoaderExitFailure;
            }
            const TString projectWindowTitleOwned = ConvertString(bootArena, titleUtf8);
            const TStringView projectWindowTitle(projectWindowTitleOwned);

            NWB::Impl::SceneRef effectiveStartScene = projectAsset->startScene();
            if(!options.sceneAssetPath.empty()){
                const AStringView scenePathText(options.sceneAssetPath.data(), options.sceneAssetPath.size());
                const auto scenePathName = Name::FromText(scenePathText);
                if(!scenePathName){
                    NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: invalid --scene virtual path '{}'"), ConvertString(scenePathText));
                    return s_LoaderExitFailure;
                }
                effectiveStartScene = NWB::Impl::SceneRef(*scenePathName);
            }

            const b8 projectHdr10 = projectAsset->hdr10();
            const b8 projectSwapChainReadback = projectAsset->swapChainReadback();
            const b8 projectAsyncCompute = projectAsset->asyncCompute();

            NWB::Core::Frame frame(nativeInstance, frameClientWidth, frameClientHeight);
            frame.setBorderless(options.flags.borderlessWindow);
            if(telemetryClient)
                frame.setTelemetryUploadCallback(&UploadTelemetry, telemetryClient);
            frame.graphics().setWindowTitle(projectWindowTitle);
            if(resourceDirectoryResult && !frame.graphics().hasPipelineCacheDirectory())
                frame.graphics().setPipelineCacheDirectory(NWB::Path(frame.projectObjectArena(), *resourceDirectoryResult));
            const auto& cacheFactory = provider.pipelineCacheFilesystemFactory ? provider.pipelineCacheFilesystemFactory : provider.filesystemFactory;
            if(!frame.graphics().setFilesystemFactory(cacheFactory))
                return s_LoaderExitFailure;
            if(!frame.graphics().setBindlessHeapAbi(NWB::Core::s_DefaultBindlessHeapAbi))
                return s_LoaderExitFailure;
            if(!frame.graphics().setHDR10OutputEnabled(projectHdr10))
                return s_LoaderExitFailure;
            if(!frame.graphics().setSwapChainReadbackEnabled(projectSwapChainReadback))
                return s_LoaderExitFailure;
            if(!frame.graphics().setAsyncComputeLaneEnabled(projectAsyncCompute))
                return s_LoaderExitFailure;
            if(!ApplyGraphicsOptions(frame.graphics(), options.flags))
                return s_LoaderExitFailure;

            if(!frame.init())
                return s_LoaderExitFailure;
            i32 initializedFrameWidth = s_UninitializedFrameExtent;
            i32 initializedFrameHeight = s_UninitializedFrameExtent;
            frame.graphics().getWindowDimensions(initializedFrameWidth, initializedFrameHeight);
            NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: frame initialized ({}x{})"), initializedFrameWidth, initializedFrameHeight);

            {
                FilesystemAssetBinarySource filesystemBinarySource(*graphicsFilesystem);
#if !defined(NWB_FINAL)
                UniquePtr<NWB::Core::Assets::OverrideAssetBinarySource> assetBinaryOverrides;
#if defined(NWB_SHADER_HOT_RELOAD_ENABLED)
                UniquePtr<NWB::Core::Assets::IShaderHotReloader> shaderHotReloader;
                if(options.flags.enableShaderHotReload){
                    shaderHotReloader = InitLoaderShaderHotReloader(frame.projectObjectArena(), options, resourceMountDirectory);
                    if(shaderHotReloader)
                        assetBinaryOverrides = MakeUnique<NWB::Core::Assets::OverrideAssetBinarySource>(frame.projectObjectArena(), filesystemBinarySource);
                    else
                        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Loader: shader hot-reload initialization failed, disabling hot-reload"));
                }
#else
                if(options.flags.enableShaderHotReload)
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("Loader: --shader-hot-reload requires NWB_BUILD_PIPELINE=ON"));
#endif
                const NWB::Core::Assets::IAssetBinarySource& activeBinarySource = assetBinaryOverrides
                    ? static_cast<const NWB::Core::Assets::IAssetBinarySource&>(*assetBinaryOverrides)
                    : static_cast<const NWB::Core::Assets::IAssetBinarySource&>(filesystemBinarySource);
#else
                const NWB::Core::Assets::IAssetBinarySource& activeBinarySource = filesystemBinarySource;
#endif

                NWB::Core::Assets::AssetRegistry assetRegistry(frame.projectObjectArena());
                NWB::Core::Assets::RegisterAutoCollectedAssetCodecs(assetRegistry);
                NWB::Core::Assets::AssetManager assetManager(frame.projectObjectArena(), assetRegistry, activeBinarySource);

                auto archiveRecords = LoadShaderArchiveRecords(frame.projectObjectArena(), activeBinarySource);
                if(!archiveRecords){
                    NWB_LOGGER_FATAL(FOUNDATION_TEXT("Failed to load shader archive index '{}'"), ConvertString(NWB::Core::ShaderArchive::s_IndexVirtualPath));
                    return s_LoaderExitFailure;
                }

                const NWB::Core::GraphicsVector<NWB::Core::ShaderArchive::Record>& shaderArchiveRecords = *archiveRecords;
                NWB::Core::CpuTaskScope projectTasks(frame.cpuTasks(), frame.cpuTasks().registerProfileLabel(s_ProjectTaskProfileName));
                NWB::Core::RuntimeContext runtimeContext = {
                    frame.graphics(),
                    frame.audio(),
                    frame.input(),
                    frame.clipboard(),
                    frame.textInput(),
                    frame.cursor(),
                    frame.accessibility(),
                    frame.projectObjectArena(),
                    frame.cpuTasks(),
                    frame.gpuTasks(),
                    projectTasks,
                    assetManager,
                    *graphicsFilesystem,
                    frame.frameGraphRegistry(),
                    frame.perfSession(),
                    {},
                    {},
                    {},
                    {},
                    {},
                    projectWindowTitle,
                    frameClientWidth,
                    frameClientHeight,
                };
                runtimeContext.shaderPathResolver = [&shaderArchiveRecords](const Name& shaderName, const AStringView variantName, const Name& stageName){
                    return NWB::Core::ShaderArchive::FindVirtualPath(shaderArchiveRecords, shaderName, variantName, stageName);
                };
                runtimeContext.telemetryCapture = [&frame](const NWB::Core::Telemetry::CaptureOptions& captureOptions){
                    frame.setTelemetryCapture(captureOptions);
                };
                runtimeContext.telemetryUploadFlush = [&frame](const b8 clearAfterUpload){
                    return frame.flushTelemetryUpload(clearAfterUpload);
                };
                runtimeContext.perfCapture = [&frame](const NWB::Core::Perf::CaptureOptions& captureOptions){
                    frame.setPerfCapture(captureOptions);
                };
                runtimeContext.requestQuit = [&frame]()noexcept{
                    frame.requestQuit();
                };

                NWB::Core::ECS::World world(frame.projectObjectArena(), frame.cpuTasks());
                NWB::Impl::Scene::LogicSystem& logicSystem = world.addSystem<NWB::Impl::Scene::LogicSystem>();
                NWB::Impl::ActiveSceneSubsystems activeSceneSubsystems(frame.projectObjectArena());
                if(!activeSceneSubsystems.loadScene(effectiveStartScene, assetManager)){
                    NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: failed to load start scene '{}'"), ConvertString(effectiveStartScene.name().resolvedText()));
                    return s_LoaderExitFailure;
                }

                LoaderShutdownHandler shutdownHandler{ world, activeSceneSubsystems, assetManager, runtimeContext, frame.graphics() };
                CallbackShutdownGuard callbackShutdownGuard{ shutdownHandler, projectTasks };
                callbackShutdownGuard.activate();

                if(!activeSceneSubsystems.initializeSubsystems(world, assetManager, Optional<NotNull<NWB::Core::RuntimeContext*>>(MakeNotNull(&runtimeContext)))){
                    NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: scene subsystem initialization failed"));
                    return s_LoaderExitFailure;
                }
                if(activeSceneSubsystems.hasAuthoredEntities() && activeSceneSubsystems.startupEntities().empty()){
                    if(!activeSceneSubsystems.instantiateStartupEntities(world)){
                        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: failed to instantiate start scene entities"));
                        return s_LoaderExitFailure;
                    }
                }
                logicSystem.syncInstances(world);

#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
                UpdateCallbackContext updateCallbackContext{ frame, world, activeSceneSubsystems, assetManager, runtimeContext, frame.projectObjectArena() };
                updateCallbackContext.graphics = &frame.graphics();
                updateCallbackContext.assetBinaryOverrides = assetBinaryOverrides.get();
                updateCallbackContext.shaderHotReloader = shaderHotReloader.get();
#else
                UpdateCallbackContext updateCallbackContext{ frame, world, activeSceneSubsystems, assetManager, runtimeContext };
#endif
                NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: project startup complete"));
                frame.setProjectUpdateCallback(&ProjectTickCallback, &updateCallbackContext);

                if(!frame.showFrame()){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: frame show failed"));
                    return s_LoaderExitFailure;
                }

                if(!frame.mainLoop()){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: frame main loop failed"));
                    return s_LoaderExitFailure;
                }
            }
        }
        if(!graphicsFilesystem->unmount()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: failed to unmount project filesystem"));
            return s_LoaderExitFailure;
        }
    }

    return s_LoaderExitSuccess;
}

int RunLoader(const LoaderOptions& options, const b8 crashReportingInstalled, NWB::Core::Alloc::ScratchArena& scratchArena, void* nativeInstance){
    const AStringView logAddressView(options.logAddress.data(), options.logAddress.size());
    const AStringView crashTokenView(options.crashUploadToken.data(), options.crashUploadToken.size());
    const auto setUploadDestination = [](const AStringView url, const AStringView token) -> b8{
        return NWB::Core::Crash::SetCrashUploadDestination(url, token);
    };
    const auto setCrashMetadata = [](const AStringView key, const AStringView value) -> b8{
        return NWB::Core::Crash::SetCrashMetadata(key, value);
    };
#if !defined(NWB_FINAL)
    const b8 enableGpuDebug = options.flags.enableGpuDebug;
#else
    const b8 enableGpuDebug = false;
#endif
    const auto configureAndRunProject = [&](NWB::Log::Client* const logClient) -> int{
        ConfigureCrashReporting(crashReportingInstalled, options.flags.useStandaloneLogger, logAddressView, crashTokenView, enableGpuDebug, setUploadDestination, setCrashMetadata);
        return RunProjectRuntime(options, scratchArena, nativeInstance, logClient);
    };
    if(options.flags.useStandaloneLogger){
        NWB::Log::ClientStandalone logger;
        if(!logger.init())
            return s_LoaderExitFailure;
        NWB::Core::Common::LoggerRegistrationGuard loggerRegistrationGuard(logger);
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: using standalone log output"));
        return configureAndRunProject(nullptr);
    }

    NWB::Log::Client logger;
    if(!logger.init(logAddressView))
        return s_LoaderExitFailure;
    NWB::Core::Common::LoggerRegistrationGuard loggerRegistrationGuard(logger);
    NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: connected to log server '{}'"), ConvertString(options.logAddress));
    return configureAndRunProject(&logger);
}

template<typename CharT>
int EntryPoint(const isize argc, CharT** argv, void* nativeInstance){
    const usize crashArenaReserveSize = CrashArena::StructureAlignedSize(s_CrashArenaPayloadSize);
    CrashArena crashArena(s_CrashReportingArena, crashArenaReserveSize);
    const b8 crashReportingInstalled = InstallCrashReporting(crashArena);
    ScopeExit crashCaptureGuard([crashReportingInstalled]()noexcept{
        if(crashReportingInstalled){
            NWB::Core::RegisterGpuCrashSink(nullptr, nullptr);
            NWB::Core::Crash::UninstallCrashHandler();
        }
    });

    NWB::Core::Alloc::ScratchArena commandLineArena(s_CommandLineArena);
    LoaderOptions options(commandLineArena);
    CLI::App app{ s_LoaderAppName.data() };

    AInteropString address(NWB::Log::s_DefaultLogAddress);
    u16 port = NWB::Log::s_DefaultLogPort;
    AInteropString projectAssetPath;
    AInteropString sceneAssetPath;
    app.add_option(NWB::Log::s_LogAddressOption.data(), address, NWB::Log::s_LogAddressDescription.data())->default_val(NWB::Log::s_DefaultLogAddress);
    app.add_option(NWB::Log::s_LogPortOption.data(), port, NWB::Log::s_LogPortDescription.data())->default_val(NWB::Log::s_DefaultLogPort);
    app.add_option(NWB::Log::s_CrashUploadTokenOption.data(), options.crashUploadToken, "Bearer token sent with crash uploads");
    app.add_option("--project", projectAssetPath, "Virtual path to the ProjectAsset manifest (defaults to project/project)");
    app.add_option("--scene", sceneAssetPath, "Override virtual path to the start SceneAsset");
    app.add_option("--width", options.windowWidth, "Override project window client width");
    app.add_option("--height", options.windowHeight, "Override project window client height");
    app.add_flag(s_BorderlessWindowFlag.data(), options.flags.borderlessWindow, "Create a borderless window sized against full monitor bounds");
    app.add_flag(s_ForceSdrOutputFlag.data(), options.flags.forceSdrOutput, "Force SDR presentation even when the project requests HDR10");
    app.add_flag(s_DisableHardwareRayTracingFlag.data(), options.flags.disableHardwareRayTracing, "Create the graphics device without hardware ray tracing capabilities");
#if !defined(NWB_FINAL)
    app.add_flag("--gpudbg", options.flags.enableGpuDebug, "Enable graphics backend validation layer (non-fin builds only)");
    app.add_flag("--shader-hot-reload", options.flags.enableShaderHotReload, "Enable dev-mode shader hot-reload polling (non-fin builds only)");
#endif
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
    AInteropString shaderHotReloadList;
    InteropVector<AInteropString> shaderHotReloadIncludes;
    app.add_option("--shader-hot-reload-list", shaderHotReloadList, "Override path to adhd_shaders.list for dev-mode shader hot-reload");
    app.add_option("--shader-hot-reload-include", shaderHotReloadIncludes, "Additional include directory for dev-mode shader hot-reload");
#endif

    return ::InvokeTerminalEntry<CLI::ParseError>([&](){
        CommandLineParseApp(app, argc, argv);

        const AStringView addressView(address.data(), address.size());
        options.flags.useStandaloneLogger = ShouldUseStandaloneLogger(addressView, port);
        if(!options.flags.useStandaloneLogger)
            options.logAddress = StringFormat(commandLineArena, "{}:{}", addressView, port);
        if(!projectAssetPath.empty())
            options.projectAssetPath.assign(projectAssetPath.data(), projectAssetPath.size());
        if(!sceneAssetPath.empty())
            options.sceneAssetPath.assign(sceneAssetPath.data(), sceneAssetPath.size());
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
        if(!shaderHotReloadList.empty())
            options.shaderHotReloadListPath = shaderHotReloadList;
        options.shaderHotReloadIncludeDirs.reserve(shaderHotReloadIncludes.size());
        for(const AInteropString& dirText : shaderHotReloadIncludes){
            if(!dirText.empty())
                options.shaderHotReloadIncludeDirs.emplace_back(dirText.data(), dirText.size(), commandLineArena);
        }
#endif

        return RunLoader(options, crashReportingInstalled, commandLineArena, nativeInstance);
    }, [&](const CLI::ParseError& parseError){ return app.exit(parseError, FOUNDATION_COUT, FOUNDATION_CERR); }, []()noexcept{ return s_LoaderExitFailure; });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_DEFINE_APPLICATION_ENTRY_POINT(__hidden_loader::EntryPoint)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

