// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/global.h>
#include <core/audio/runtime.h>
#include <core/task/cpu/scheduler.h>
#include <core/task/gpu/scheduler.h>
#include <core/input/module.h>
#include <core/input/text/text_input.h>
#include <core/os/accessibility/accessibility.h>
#include <core/os/clipboard/clipboard.h>
#include <core/os/cursor/cursor.h>
#include <core/os/window/window.h>
#include <core/graphics/runtime/runtime.h>
#include <core/perf/session.h>
#include <core/telemetry/codec.h>
#include <core/telemetry/frame_graph/frame_graph_registry.h>
#include <core/telemetry/session.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Frame{
private:
    using FrameString = TString<Alloc::GlobalArena>;


public:
    using ProjectUpdateCallback = b8(*)(void* userData, f32 delta);
    using TelemetryUploadCallback = b8(*)(void* userData, const void* bytes, usize byteCount);


public:
    Frame(void* inst, u16 width, u16 height, const CpuTaskSchedulerConfig& cpuTaskConfig = {});
    ~Frame()noexcept(false);


public:
    b8 init();
    b8 showFrame();
    b8 mainLoop();
    void requestQuit()noexcept{ m_quitRequested = true; }
    void setBorderless(b8 borderless)noexcept{ m_borderless = borderless; }

    [[nodiscard]] inline b8 isBorderless()const noexcept{ return m_borderless; }

    [[nodiscard]] inline WindowSurfaceData& surface()noexcept{ return m_window.surface(); }

    [[nodiscard]] inline const WindowSurfaceData& surface()const noexcept{ return m_window.surface(); }

    template<typename T>
    [[nodiscard]] inline T& surface()noexcept{ return m_window.surface<T>(); }

    template<typename T>
    [[nodiscard]] inline const T& surface()const noexcept{ return m_window.surface<T>(); }

    b8 startup();
    void cleanup();
    b8 update(f32 delta);

    void setProjectUpdateCallback(ProjectUpdateCallback callback, void* userData)noexcept;

    [[nodiscard]] inline GraphicsRuntime& graphics()noexcept{ return m_graphics; }

    [[nodiscard]] inline const GraphicsRuntime& graphics()const noexcept{ return m_graphics; }

    [[nodiscard]] inline AudioRuntime& audio()noexcept{ return m_audio; }

    [[nodiscard]] inline const AudioRuntime& audio()const noexcept{ return m_audio; }

    [[nodiscard]] inline InputDispatcher& input()noexcept{ return m_input; }

    [[nodiscard]] inline const InputDispatcher& input()const noexcept{ return m_input; }

    [[nodiscard]] inline Alloc::GlobalArena& projectObjectArena()noexcept{ return m_projectObjectArena; }

    [[nodiscard]] inline const Alloc::GlobalArena& projectObjectArena()const noexcept{ return m_projectObjectArena; }

    [[nodiscard]] inline CpuTaskScheduler& cpuTasks()noexcept{ return m_cpuTasks; }

    [[nodiscard]] inline GpuTaskScheduler& gpuTasks()noexcept{ return m_gpuTasks; }

    void setTelemetryCapture(const Telemetry::CaptureOptions& options);
    void setTelemetryUploadCallback(TelemetryUploadCallback callback, void* userData)noexcept;
    [[nodiscard]] b8 flushTelemetryUpload(b8 clearAfterUpload = false);
    void setPerfCapture(const Perf::CaptureOptions& options);
    [[nodiscard]] IClipboardService& clipboard()noexcept;

    [[nodiscard]] ITextInputService& textInput()noexcept;

    [[nodiscard]] ICursorService& cursor()noexcept;

    [[nodiscard]] IAccessibilityService& accessibility()noexcept;

    [[nodiscard]] inline const Perf::Session& perfSession()const noexcept{ return m_perfSession; }

    [[nodiscard]] inline Telemetry::FrameGraphRegistry& frameGraphRegistry()noexcept{ return m_frameGraphRegistry; }

    [[nodiscard]] inline const Telemetry::FrameGraphRegistry& frameGraphRegistry()const noexcept{ return m_frameGraphRegistry; }

    [[nodiscard]] TStringView windowTitleOrDefault()const noexcept;

    [[nodiscard]] inline b8 quitRequested()const noexcept{ return m_quitRequested; }

    [[nodiscard]] Optional<TStringView> syncGraphicsWindowState(u32 width, u32 height, b8 windowVisible, b8 windowIsInFocus);


private:
    WindowHost makeWindowHost()noexcept;
    b8 updateFrame(f32 delta);


private:
    CpuTaskScheduler m_cpuTasks;
    GpuTaskScheduler m_gpuTasks;
    Alloc::GlobalArena m_graphicsObjectArena;
    FrameString m_appliedWindowTitle;
    GraphicsAllocator m_graphicsAllocator;
    InputDispatcher m_input;
    Alloc::GlobalArena m_projectObjectArena;
    NativeWindow m_window;
    GlobalUniquePtr<IClipboardService> m_clipboard;
    GlobalUniquePtr<ITextInputService> m_textInput;
    GlobalUniquePtr<ICursorService> m_cursor;
    GlobalUniquePtr<IAccessibilityService> m_accessibility;
    Perf::Session m_perfSession;
    Telemetry::CaptureSession m_telemetrySession;
    Telemetry::FrameGraphRegistry m_frameGraphRegistry;
    Telemetry::TelemetryBytes m_telemetryUploadBytes;
    GraphicsRuntime m_graphics;
    AudioRuntime m_audio;
    ProjectUpdateCallback m_projectUpdateCallback = nullptr;
    void* m_projectUpdateUserData = nullptr;
    TelemetryUploadCallback m_telemetryUploadCallback = nullptr;
    void* m_telemetryUploadUserData = nullptr;
    b8 m_quitRequested = false;
    b8 m_borderless = false;
    Perf::TimingScopeId m_projectUpdateTimingScope;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

