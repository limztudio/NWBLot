// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/global.h>
#include <core/graphics/shader_archive.h>
#include <core/perf/session.h>
#include <core/telemetry/event.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GraphicsRuntime;
class AudioRuntime;
class InputDispatcher;
interface IAccessibilityService;
interface IClipboardService;
interface ICursorService;
interface ITextInputService;

class CpuTaskScheduler;
class GpuTaskScheduler;
class CpuTaskScope;

namespace Alloc{
    class GlobalArena;
};

namespace Assets{
    class AssetManager;
};

namespace Filesystem{
    interface IFilesystem;
};

namespace Telemetry{
    class FrameGraphRegistry;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u16 s_DefaultProjectFrameClientWidth = 1280u;
inline constexpr u16 s_DefaultProjectFrameClientHeight = 720u;

struct ProjectFrameClientSize{
    u16 width = s_DefaultProjectFrameClientWidth;
    u16 height = s_DefaultProjectFrameClientHeight;

    constexpr ProjectFrameClientSize()noexcept = default;
    constexpr ProjectFrameClientSize(const u16 inWidth, const u16 inHeight)noexcept
        : width(inWidth)
        , height(inHeight)
    {}
};

struct RuntimeContext{
    using ShaderPathResolveCallback = ShaderArchive::PathResolver;
    using TelemetryCaptureCallback = Function<void(const Telemetry::CaptureOptions& options)>;
    using TelemetryUploadFlushCallback = Function<b8(b8 clearAfterUpload)>;
    using PerfCaptureCallback = Function<void(const Perf::CaptureOptions& options)>;
    using RequestQuitCallback = Function<void()>;


public:
    GraphicsRuntime& graphics;
    AudioRuntime& audio;
    InputDispatcher& input;
    IClipboardService& clipboard;
    ITextInputService& textInput;
    ICursorService& cursor;
    IAccessibilityService& accessibility;
    Alloc::GlobalArena& objectArena;
    CpuTaskScheduler& cpuTasks;
    GpuTaskScheduler& gpuTasks;
    CpuTaskScope& tasks;
    Assets::AssetManager& assetManager;
    Filesystem::IFilesystem& filesystem;
    Telemetry::FrameGraphRegistry& frameGraphRegistry;
    const Perf::Session& perfSession;
    ShaderPathResolveCallback shaderPathResolver;
    TelemetryCaptureCallback telemetryCapture;
    TelemetryUploadFlushCallback telemetryUploadFlush;
    PerfCaptureCallback perfCapture;
    RequestQuitCallback requestQuit;
    TStringView windowTitle{};
    u16 windowWidth = s_DefaultProjectFrameClientWidth;
    u16 windowHeight = s_DefaultProjectFrameClientHeight;


public:
    void setTelemetryCapture(const Telemetry::CaptureOptions& options){
        if(telemetryCapture)
            telemetryCapture(options);
    }
    [[nodiscard]] b8 flushTelemetryUpload(const b8 clearAfterUpload = false){
        return telemetryUploadFlush ? telemetryUploadFlush(clearAfterUpload) : true;
    }
    void setPerfCapture(const Perf::CaptureOptions& options){
        if(perfCapture)
            perfCapture(options);
    }
    [[nodiscard]] Perf::TimingView gpuTimingView()const noexcept{ return perfSession.gpuTimingView(); }
    [[nodiscard]] ProjectFrameClientSize frameClientSize()const noexcept{ return ProjectFrameClientSize(windowWidth, windowHeight); }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

