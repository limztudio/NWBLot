// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <loader/callback_shutdown.h>
#include <loader/project_entry.h>
#include <loader/runtime_constants.adhd.h>
#include <loader/crash_reporting.adhd.h>
#include <loader/resource_mount_resolver.adhd.h>

#include <logger/client/module.h>

#include <core/alloc/module.h>
#include <core/common/application_entry.h>
#include <core/crash/module.h>
#include <core/crash/package_names.h>
#include <core/frame/module.h>
#include <core/assets/registry.h>
#include <core/assets/manager.h>
#include <core/assets/auto_registration.h>
#include <core/graphics/rhi/gpu_crash_diagnostics.h>
#include <core/graphics/shader_archive.h>
#include <core/filesystem/volume_naming.h>

#include <global/filesystem/executable_paths.h>
#include <global/command_line.h>
#include <global/terminal_entry.h>
#include <global/filesystem.h>

#if !defined(NWB_FINAL)
#include <core/assets/override_binary_source.h>
#endif
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
#include <impl/assets_shader/shader_hot_reloader.adhd.h>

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
    b8 useStandaloneLogger = false;
};

[[nodiscard]] b8 ShouldUseStandaloneLogger(const AStringView address, const u16 port)noexcept{
    return address.empty() || port == s_StandaloneLoggerPort;
}

[[nodiscard]] b8 ValidateProjectFrameClientSize(const ProjectFrameClientSize& size){
    if(size.width == s_EmptyFrameClientExtent || size.height == s_EmptyFrameClientExtent){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Invalid project frame client size: {}x{}"), size.width, size.height);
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

struct UpdateCallbackContext{
    NWB::IProjectEntryCallbacks& callbacks;
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
    NWB::Core::GraphicsRuntime* graphics = nullptr;
    NWB::Core::Assets::OverrideAssetBinarySource* assetBinaryOverrides = nullptr;
    NWB::Impl::ShaderHotReloader* shaderHotReloader = nullptr;
    f32 shaderHotReloadTimer = 0.0f;
    NWB::Core::GraphicsVector<Name> reloadedShaderIds;

    UpdateCallbackContext(NWB::IProjectEntryCallbacks& inCallbacks, NWB::Core::GraphicsArena& arena)noexcept
        : callbacks(inCallbacks)
        , reloadedShaderIds(arena)
    {}
#endif
};

struct LoaderOptions{
    AString<NWB::Core::Alloc::ScratchArena> logAddress;
    AString<NWB::Core::Alloc::ScratchArena> crashUploadToken;
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
    AString<NWB::Core::Alloc::ScratchArena> shaderHotReloadListPath;
    Vector<AString<NWB::Core::Alloc::ScratchArena>, NWB::Core::Alloc::ScratchArena> shaderHotReloadIncludeDirs;
#endif
    LoaderRuntimeFlags flags;


public:
    explicit LoaderOptions(NWB::Core::Alloc::ScratchArena& arena)noexcept(noexcept(AString<NWB::Core::Alloc::ScratchArena>(arena)))
        : logAddress(arena)
        , crashUploadToken(arena)
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
        , shaderHotReloadListPath(arena)
        , shaderHotReloadIncludeDirs(arena)
#endif
    {}
};

#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
inline constexpr f32 s_ShaderHotReloadPollIntervalSeconds = 0.25f;

void AppendShaderHotReloadDirectory(
    NWB::Core::Alloc::GlobalArena& arena,
    const ::Path<::ArenaBase>& dir,
    const b8 requireExists,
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
    NWB::Core::Alloc::GlobalArena& arena,
    const ::Path<::ArenaBase>& listPath,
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
    NWB::Core::Alloc::GlobalArena& arena,
    const ::Path<::ArenaBase>& listPath,
    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena>& outPaths
){
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena> lines(arena);
    if(!ReadShaderHotReloadLinesFromFile(arena, listPath, lines))
        return false;
    outPaths.reserve(outPaths.size() + lines.size());
    for(const auto& line : lines){
        const TString nativePath = ConvertString(arena, AStringView(line.data(), line.size()));
        outPaths.emplace_back(arena, TStringView(nativePath));
    }
    return true;
}

void AppendShaderHotReloadIncludeDirsFromFile(
    NWB::Core::Alloc::GlobalArena& arena,
    const ::Path<::ArenaBase>& includesListPath,
    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena>& outDirs,
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena>& seenGenericKeys
){
    const auto regular = IsRegularFile(includesListPath);
    if(!regular || !*regular)
        return;

    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena> parsedDirs(arena);
    if(!ReadShaderHotReloadPathsFromFile(arena, includesListPath, parsedDirs))
        return;
    for(const ::Path<::ArenaBase>& dir : parsedDirs)
        AppendShaderHotReloadDirectory(arena, dir, true, outDirs, seenGenericKeys);
}

UniquePtr<NWB::Impl::ShaderHotReloader> InitLoaderShaderHotReloader(
    NWB::Core::Alloc::GlobalArena& arena,
    const LoaderOptions& options
){
    const TString repoRootNative = ConvertString(arena, AStringView(NWB_SHADER_HOT_RELOAD_REPO_ROOT));
    const AStringView listPathView = options.shaderHotReloadListPath.empty()
        ? AStringView(NWB_SHADER_HOT_RELOAD_LIST_PATH)
        : AStringView(options.shaderHotReloadListPath.data(), options.shaderHotReloadListPath.size());
    const TString listPathNative = ConvertString(arena, listPathView);
    const TString includesListPathNative = ConvertString(arena, AStringView(NWB_SHADER_HOT_RELOAD_INCLUDES_PATH));
    const TString plannedMacrosListPathNative = ConvertString(arena, AStringView(NWB_SHADER_HOT_RELOAD_PLANNED_MACROS_PATH));

    const ::Path<::ArenaBase> repoRoot(arena, TStringView(repoRootNative));
    const ::Path<::ArenaBase> shaderListPath(arena, TStringView(listPathNative));
    const ::Path<::ArenaBase> includesListPath(arena, TStringView(includesListPathNative));
    const ::Path<::ArenaBase> plannedMacrosListPath(arena, TStringView(plannedMacrosListPathNative));

    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena> includeDirs(arena);
    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena> seenGenericKeys(arena);
    includeDirs.reserve(4u + options.shaderHotReloadIncludeDirs.size());
    seenGenericKeys.reserve(4u + options.shaderHotReloadIncludeDirs.size());

    // 1. Repository root
    AppendShaderHotReloadDirectory(arena, repoRoot, false, includeDirs, seenGenericKeys);

    // 2. Explicit CLI --shader-hot-reload-include roots
    for(const auto& rawInclude : options.shaderHotReloadIncludeDirs){
        const AStringView includeView(rawInclude.data(), rawInclude.size());
        if(includeView.empty())
            continue;
        const TString nativeInclude = ConvertString(arena, includeView);
        AppendShaderHotReloadDirectory(arena, ::Path<::ArenaBase>(arena, TStringView(nativeInclude)), true, includeDirs, seenGenericKeys);
    }

    // 3. Auto-collected project target, module & asset roots from CMake
    AppendShaderHotReloadIncludeDirsFromFile(arena, includesListPath, includeDirs, seenGenericKeys);

    Vector<::Path<::ArenaBase>, NWB::Core::Alloc::GlobalArena> shaderFiles(arena);
    if(!ReadShaderHotReloadPathsFromFile(arena, shaderListPath, shaderFiles)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: failed to read shader hot-reload list '{}'"), PathToString<tchar>(shaderListPath));
        return nullptr;
    }

    Vector<AString<NWB::Core::Alloc::GlobalArena>, NWB::Core::Alloc::GlobalArena> plannedMacroStrings(arena);
    if(const auto regularMacros = IsRegularFile(plannedMacrosListPath); regularMacros && *regularMacros){
        if(!ReadShaderHotReloadLinesFromFile(arena, plannedMacrosListPath, plannedMacroStrings)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: failed to read shader hot-reload planned macros list '{}'"), PathToString<tchar>(plannedMacrosListPath));
            return nullptr;
        }
    }
    Vector<AStringView, NWB::Core::Alloc::GlobalArena> plannedMacroViews(arena);
    plannedMacroViews.reserve(plannedMacroStrings.size());
    for(const auto& macroStr : plannedMacroStrings)
        plannedMacroViews.emplace_back(macroStr.data(), macroStr.size());

    const b8 emitDebugInfo = true;
    auto reloader = MakeUnique<NWB::Impl::ShaderHotReloader>(arena);
    if(!reloader->init(
        repoRoot,
        Span<const ::Path<::ArenaBase>>(includeDirs.data(), includeDirs.size()),
        Span<const AStringView>(plannedMacroViews.data(), plannedMacroViews.size()),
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
                        (void)updateContext.graphics->notifyShaderInvalidated(shaderId);
                        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: hot-reloaded shader '{}'"), ConvertString(shaderId.resolvedText()));
                    }
                }
            }
        }
    }
#endif
    return updateContext.callbacks.onUpdate(delta);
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
        if(const auto visited = m_filesystem.visitWholeFile(virtualPath, context, visitor); visited.has_value())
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
    return logger && logger->enqueueTelemetry(bytes, byteCount);
}

int RunProjectRuntime(NWB::Core::Alloc::ScratchArena& scratchArena, const LoaderOptions& options, void* nativeInstance, NWB::Log::Client* telemetryClient){
    {
        const NWB::ProjectFrameClientSize frameClientSize = NWB::QueryProjectFrameClientSize();
        if(!ValidateProjectFrameClientSize(frameClientSize))
            return s_LoaderExitFailure;

        const TStringView projectWindowTitle = NWB::QueryProjectWindowTitle();
        if(projectWindowTitle.empty()){
            NWB_LOGGER_FATAL(FOUNDATION_TEXT("Invalid project window title"));
            return s_LoaderExitFailure;
        }

        NWB::Core::Frame frame(nativeInstance, frameClientSize.width, frameClientSize.height);
        if(telemetryClient)
            frame.setTelemetryUploadCallback(&UploadTelemetry, telemetryClient);
        frame.graphics().setWindowTitle(projectWindowTitle);
        auto resourceDirectoryResult = ResolveResourceMountDirectory(scratchArena, [](const ::Path<::ArenaBase>& directory, const AStringView volumeName) -> Expected<b8, ErrorCode>{
            return NWB::Core::Filesystem::VolumeSegmentExists(directory, volumeName);
        });
        if(resourceDirectoryResult)
            frame.graphics().setPipelineCacheDirectory(*resourceDirectoryResult);
        NWB::ProjectStartupContext startupContext{ frame.graphics(), frame.projectObjectArena(), {} };
        if(!NWB::ConfigureProjectRuntime(startupContext)){
            NWB_LOGGER_FATAL(FOUNDATION_TEXT("Loader: project runtime configuration failed before device initialization"));
            return s_LoaderExitFailure;
        }
        if(!resourceDirectoryResult){
            const auto& error = resourceDirectoryResult.error();
            if(!startupContext.filesystemFactory){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: failed to inspect {} '{}': {}"), ConvertString(error.stage), PathToString<tchar>(error.path), ConvertString(error.code.message()));
                return s_LoaderExitFailure;
            }
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Loader: failed to inspect {} '{}': {}; continuing with custom filesystem factory"), ConvertString(error.stage), PathToString<tchar>(error.path), ConvertString(error.code.message()));
        }
        const NWB::Path resourceMountDirectory = resourceDirectoryResult ? NWB::Path(frame.projectObjectArena(), *resourceDirectoryResult) : NWB::Path(frame.projectObjectArena(), s_ResourceDirectoryName);
        if(!frame.graphics().setFilesystemFactory(startupContext.filesystemFactory))
            return s_LoaderExitFailure;
        if(!ApplyGraphicsOptions(frame.graphics(), options.flags))
            return s_LoaderExitFailure;

        if(!frame.init())
            return s_LoaderExitFailure;
        i32 initializedFrameWidth = s_UninitializedFrameExtent;
        i32 initializedFrameHeight = s_UninitializedFrameExtent;
        frame.graphics().getWindowDimensions(initializedFrameWidth, initializedFrameHeight);
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: frame initialized ({}x{})"), initializedFrameWidth, initializedFrameHeight);

        NWB::Core::Filesystem::VolumeMountDesc graphicsMount(frame.projectObjectArena());
        if(!graphicsMount.volumeName.assign(s_GraphicsVolumeName))
            return s_LoaderExitFailure;
        graphicsMount.mountDirectory = resourceMountDirectory;
        auto graphicsFilesystemResult = NWB::Core::Filesystem::CreateFilesystem(frame.projectObjectArena(), graphicsMount, startupContext.filesystemFactory);
        if(!graphicsFilesystemResult)
            return s_LoaderExitFailure;
        UniquePtr<NWB::Core::Filesystem::IFilesystem> graphicsFilesystem = Move(*graphicsFilesystemResult);
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Loader: mounted graphics volume from '{}'"), PathToString<tchar>(resourceMountDirectory));

        {
            FilesystemAssetBinarySource filesystemBinarySource(*graphicsFilesystem);
#if !defined(NWB_FINAL)
            UniquePtr<NWB::Core::Assets::OverrideAssetBinarySource> assetBinaryOverrides;
#if defined(NWB_SHADER_HOT_RELOAD_ENABLED)
            UniquePtr<NWB::Impl::ShaderHotReloader> shaderHotReloader;
            if(options.flags.enableShaderHotReload){
                assetBinaryOverrides = MakeUnique<NWB::Core::Assets::OverrideAssetBinarySource>(frame.projectObjectArena(), filesystemBinarySource);
                shaderHotReloader = InitLoaderShaderHotReloader(frame.projectObjectArena(), options);
                if(!shaderHotReloader){
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("Loader: shader hot-reload initialization failed; disabling hot-reload"));
                    assetBinaryOverrides.reset();
                }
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
            NWB::ProjectRuntimeContext context = {
                frame.graphics(),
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
            };
            context.shaderPathResolver = [&shaderArchiveRecords](const Name& shaderName, const AStringView variantName, const Name& stageName){
                return NWB::Core::ShaderArchive::FindVirtualPath(shaderArchiveRecords, shaderName, variantName, stageName);
            };
            context.telemetryCapture = [&frame](const NWB::Core::Telemetry::CaptureOptions& captureOptions){
                frame.setTelemetryCapture(captureOptions);
            };
            context.telemetryUploadFlush = [&frame](const b8 clearAfterUpload){
                return frame.flushTelemetryUpload(clearAfterUpload);
            };
            context.perfCapture = [&frame](const NWB::Core::Perf::CaptureOptions& captureOptions){
                frame.setPerfCapture(captureOptions);
            };
            context.requestQuit = [&frame]()noexcept{
                frame.requestQuit();
            };

            auto callbacks = NWB::CreateProjectEntryCallbacks(context);
            if(!callbacks){
                NWB_LOGGER_FATAL(FOUNDATION_TEXT("CreateProjectEntryCallbacks failed: callback instance is null"));
                return s_LoaderExitFailure;
            }
            CallbackShutdownGuard callbackShutdownGuard{ *callbacks, projectTasks };
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
            UpdateCallbackContext updateCallbackContext{ *callbacks, frame.projectObjectArena() };
            updateCallbackContext.graphics = &frame.graphics();
            updateCallbackContext.assetBinaryOverrides = assetBinaryOverrides.get();
            updateCallbackContext.shaderHotReloader = shaderHotReloader.get();
#else
            UpdateCallbackContext updateCallbackContext{ *callbacks };
#endif

            callbackShutdownGuard.activate();
            if(!callbacks->onStartup()){
                NWB_LOGGER_FATAL(FOUNDATION_TEXT("Project startup callback returned false"));
                return s_LoaderExitFailure;
            }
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
        if(!graphicsFilesystem->unmount()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Loader: failed to unmount project filesystem"));
            return s_LoaderExitFailure;
        }
    }

    return s_LoaderExitSuccess;
}

int RunLoader(NWB::Core::Alloc::ScratchArena& scratchArena, const LoaderOptions& options, void* nativeInstance, const b8 crashReportingInstalled){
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
        return RunProjectRuntime(scratchArena, options, nativeInstance, logClient);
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

    AInteropString address(Get<static_cast<usize>(NWB::Log::ArgCommand::LogAddress)>(NWB::Log::s_ArgDefault));
    u16 port = Get<static_cast<usize>(NWB::Log::ArgCommand::LogPort)>(NWB::Log::s_ArgDefault);
    NWB::Log::ArgAddOption<NWB::Log::ArgCommand::LogAddress>(app, address);
    NWB::Log::ArgAddOption<NWB::Log::ArgCommand::LogPort>(app, port);
    app.add_option(NWB::Log::s_CrashUploadTokenOption.data(), options.crashUploadToken, "Bearer token sent with crash uploads");
    app.add_flag(s_ForceSdrOutputFlag.data(), options.flags.forceSdrOutput, "Force SDR presentation even when the project requests HDR10");
    app.add_flag(s_DisableHardwareRayTracingFlag.data(), options.flags.disableHardwareRayTracing, "Create the graphics device without hardware ray tracing capabilities");
#if !defined(NWB_FINAL)
    app.add_flag("--gpudbg", options.flags.enableGpuDebug, "Enable graphics backend validation layer (dbg/opt builds only)");
    app.add_flag("--shader-hot-reload", options.flags.enableShaderHotReload, "Enable dev-mode shader hot-reload polling (dbg/opt builds only)");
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
#if !defined(NWB_FINAL) && defined(NWB_SHADER_HOT_RELOAD_ENABLED)
        if(!shaderHotReloadList.empty())
            options.shaderHotReloadListPath = shaderHotReloadList;
        options.shaderHotReloadIncludeDirs.reserve(shaderHotReloadIncludes.size());
        for(const AInteropString& dirText : shaderHotReloadIncludes){
            if(!dirText.empty())
                options.shaderHotReloadIncludeDirs.emplace_back(dirText.data(), dirText.size(), commandLineArena);
        }
#endif

        return RunLoader(commandLineArena, options, nativeInstance, crashReportingInstalled);
    }, [&](const CLI::ParseError& parseError){ return app.exit(parseError, FOUNDATION_COUT, FOUNDATION_CERR); }, []()noexcept{ return s_LoaderExitFailure; });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_DEFINE_APPLICATION_ENTRY_POINT(__hidden_loader::EntryPoint)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

