// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "module.h"
#include "arena_names.h"

#include <core/common/log.h>
#include <core/perf/cpu_task_profile.h>

#include <global/exception.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_frame{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_ProjectUpdateCpuTimingScope("frame.project_update");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Frame::Frame(void* inst, u16 width, u16 height, const CpuTaskSchedulerConfig& cpuTaskConfig)
    : m_cpuTasks(cpuTaskConfig)
    , m_graphicsObjectArena(FrameArenaScope::s_GraphicsObjectArena)
    , m_appliedWindowTitle(m_graphicsObjectArena)
    , m_graphicsAllocator(m_graphicsObjectArena)
    , m_projectObjectArena(FrameArenaScope::s_ProjectObjectArena)
    , m_window(m_projectObjectArena, inst, width, height, makeWindowHost())
    , m_perfSession(m_projectObjectArena)
    , m_telemetrySession(m_projectObjectArena)
    , m_frameGraphRegistry(m_projectObjectArena)
    , m_telemetryUploadBytes(m_projectObjectArena)
    , m_graphics(m_graphicsAllocator, m_cpuTasks, m_gpuTasks, m_perfSession.gpuTimingSink(), &m_perfSession.cpuTimingSink())
{
    m_graphics.setPointerScaleChangedCallback([](void* const userData, const f32 scaleX, const f32 scaleY)noexcept{
        MakeNotNull(static_cast<Frame*>(userData))->input().setMousePositionScale(scaleX, scaleY);
    }, this);
}

Frame::~Frame()noexcept(false){
    if(UncaughtExceptionCount() > 0){
        m_cpuTasks.drain();
        m_window.detachServices();
        m_accessibility.reset();
        m_cursor.reset();
        m_textInput.reset();
        m_clipboard.reset();
        return;
    }

    ScopeExit drainOnFailure([this]()noexcept{
        m_cpuTasks.drain();
        m_window.detachServices();
        m_accessibility.reset();
        m_cursor.reset();
        m_textInput.reset();
        m_clipboard.reset();
    });

    m_cpuTasks.wait();
    cleanup();
    m_cpuTasks.drain();
    m_window.detachServices();
    m_accessibility.reset();
    m_cursor.reset();
    m_textInput.reset();
    m_clipboard.reset();
    drainOnFailure.release();
}

b8 Frame::init(){
    if(!m_window.init())
        return false;
    if(!startup())
        return false;
    return true;
}

b8 Frame::showFrame(){
    return m_window.show();
}

b8 Frame::mainLoop(){
    if(quitRequested())
        return true;
    return m_window.runLoop();
}

b8 Frame::startup(){
    const auto updateTimingScope = m_perfSession.cpuTimingSink().registerScope(__hidden_frame::s_ProjectUpdateCpuTimingScope);
    if(!updateTimingScope){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: project-update CPU timing scope registration failed"));
        return false;
    }
    m_projectUpdateTimingScope = *updateTimingScope;
    auto clipboardResult = m_window.createClipboardService();
    if(!clipboardResult){
        m_clipboard.reset();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: native clipboard initialization failed"));
        return false;
    }
    m_clipboard = Move(*clipboardResult);
    auto textInputResult = m_window.createTextInputService();
    if(!textInputResult){
        m_textInput.reset();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: native text-input initialization failed"));
        return false;
    }
    m_textInput = Move(*textInputResult);
    auto cursorResult = m_window.createCursorService();
    if(!cursorResult){
        m_cursor.reset();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: native cursor initialization failed"));
        return false;
    }
    m_cursor = Move(*cursorResult);
    auto accessibilityResult = m_window.createAccessibilityService();
    if(!accessibilityResult){
        m_accessibility.reset();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: native accessibility initialization failed"));
        return false;
    }
    m_accessibility = Move(*accessibilityResult);
    m_window.attachServices(m_clipboard.get(), m_textInput.get(), m_cursor.get(), m_accessibility.get());
    if(!m_graphics.init(m_window.surface())){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Frame: graphics initialization failed"));
        return false;
    }

    return true;
}

void Frame::cleanup(){
    m_audio.stop();
    if(m_telemetryUploadCallback){
        if(!flushTelemetryUpload(true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: telemetry upload flush failed during cleanup"));
    }
    FOUNDATION_FATAL_ASSERT_MSG(m_graphics.destroy(), FOUNDATION_TEXT("Frame cleanup requires either a completed graphics join or terminal device loss"));
}

b8 Frame::update(f32 delta){
    const u64 frameIndex = m_graphics.getFrameIndex();
    m_perfSession.beginFrame(frameIndex);
    m_telemetrySession.setFrameIndex(frameIndex);
    m_cpuTasks.setProfiling(m_perfSession.captureOptions().cpuTimingActive(), frameIndex);

    if(m_telemetrySession.enabled()){
        Telemetry::CaptureSessionCaptureScope telemetryScope(m_telemetrySession);
        return updateFrame(delta);
    }

    return updateFrame(delta);
}

void Frame::setProjectUpdateCallback(const ProjectUpdateCallback callback, void* const userData)noexcept{
    m_projectUpdateCallback = callback;
    m_projectUpdateUserData = userData;
}

void Frame::setTelemetryCapture(const Telemetry::CaptureOptions& options){
    m_telemetrySession.setCaptureOptions(options);
    if(options.perfEnabled())
        setPerfCapture(Perf::CaptureOptions::All());
}

void Frame::setTelemetryUploadCallback(const TelemetryUploadCallback callback, void* const userData)noexcept{
    m_telemetryUploadCallback = callback;
    m_telemetryUploadUserData = userData;
}

b8 Frame::flushTelemetryUpload(const b8 clearAfterUpload){
    if(m_telemetrySession.eventCount() == 0u)
        return true;
    if(!m_telemetryUploadCallback)
        return false;

    if(!Telemetry::EncodeEventStream(m_telemetrySession.view(), m_telemetryUploadBytes))
        return false;

    if(!m_telemetryUploadCallback(m_telemetryUploadUserData, m_telemetryUploadBytes.data(), m_telemetryUploadBytes.size()))
        return false;

    if(clearAfterUpload)
        m_telemetrySession.clear();
    return true;
}

void Frame::setPerfCapture(const Perf::CaptureOptions& options){
    m_perfSession.setCaptureOptions(options);
    m_cpuTasks.setProfiling(options.cpuTimingActive(), m_perfSession.frameIndex());
    m_graphics.gpuTiming().setQueryCollectionEnabled(options.gpuTimingActive());
}

IClipboardService& Frame::clipboard()noexcept{
    FOUNDATION_FATAL_ASSERT_MSG(m_clipboard, FOUNDATION_TEXT("Frame clipboard service requires completed startup"));
    return *m_clipboard;
}

ITextInputService& Frame::textInput()noexcept{
    FOUNDATION_FATAL_ASSERT_MSG(m_textInput, FOUNDATION_TEXT("Frame text-input service requires completed startup"));
    return *m_textInput;
}

ICursorService& Frame::cursor()noexcept{
    FOUNDATION_FATAL_ASSERT_MSG(m_cursor, FOUNDATION_TEXT("Frame cursor service requires completed startup"));
    return *m_cursor;
}

IAccessibilityService& Frame::accessibility()noexcept{
    FOUNDATION_FATAL_ASSERT_MSG(m_accessibility, FOUNDATION_TEXT("Frame accessibility service requires completed startup"));
    return *m_accessibility;
}

TStringView Frame::windowTitleOrDefault()const noexcept{
    const TStringView title = m_graphics.getWindowTitle();
    return !title.empty() ? title : TStringView(FOUNDATION_TEXT("NWB"));
}

Optional<TStringView> Frame::syncGraphicsWindowState(u32 width, u32 height, b8 windowVisible, b8 windowIsInFocus){
    if(!m_graphics.updateWindowState(width, height, windowVisible, windowIsInFocus))
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: graphics window-state update requires device recreation"));

    const TStringView title = m_graphics.getWindowTitle();
    if(TStringView(m_appliedWindowTitle) == title)
        return {};

    m_appliedWindowTitle = title;
    return TStringView(m_appliedWindowTitle);
}

WindowHost Frame::makeWindowHost()noexcept{
    return WindowHost{
        .userData = this,
        .input = &m_input,
        .clipboard = nullptr,
        .textInput = nullptr,
        .cursor = nullptr,
        .accessibility = nullptr,
        .windowTitle = [](void* const userData)noexcept -> TStringView {
            return MakeNotNull(static_cast<const Frame*>(userData))->windowTitleOrDefault();
        },
        .quitRequested = [](void* const userData)noexcept -> b8 {
            return MakeNotNull(static_cast<const Frame*>(userData))->quitRequested();
        },
        .shouldRenderUnfocused = [](void* const userData)noexcept -> b8 {
            return MakeNotNull(static_cast<const Frame*>(userData))->graphics().shouldRenderUnfocused();
        },
        .isBorderless = [](void* const userData)noexcept -> b8 {
            return MakeNotNull(static_cast<const Frame*>(userData))->isBorderless();
        },
        .syncWindowState = [](void* const userData, const u32 width, const u32 height, const b8 visible, const b8 focused) -> Optional<TStringView> {
            return MakeNotNull(static_cast<Frame*>(userData))->syncGraphicsWindowState(width, height, visible, focused);
        },
        .onTick = [](void* const userData, const f32 delta) -> b8 {
            return MakeNotNull(static_cast<Frame*>(userData))->update(delta);
        },
    };
}

b8 Frame::updateFrame(f32 delta){
    ScopeExit discardUnpublishedProfile([this]()noexcept{ m_cpuTasks.setProfiling(false, m_perfSession.frameIndex()); });

    if(!clipboard().pump()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: clipboard service could not pump on the event thread"));
        return false;
    }
    if(m_audio.active()){
        const auto serviced = m_audio.serviceDevice();
        if(!serviced && serviced.error() != AudioError::WrongThread)
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame audio device unavailable, retrying playback"));
        const auto collected = m_audio.mixer().collectFinished();
        if(collected){
            if(!m_audio.mixer().serviceStreams(m_cpuTasks))
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: failed to schedule audio stream refills"));
        }
        else if(collected.error() != AudioError::WrongThread)
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: failed to release finished audio voices"));
    }
    m_cpuTasks.pumpMainThread();
    Perf::TimingSink& cpuTiming = m_perfSession.cpuTimingSink();
    f64 projectUpdateSeconds;
    b8 recordProjectUpdateTiming = false;
    const u64 sampleFrameIndex = m_perfSession.frameIndex();

    if(m_projectUpdateCallback){
        Timer projectUpdateBegin;
        if(cpuTiming.enabled() && m_projectUpdateTimingScope.valid()){
            projectUpdateBegin = TimerNow();
            recordProjectUpdateTiming = true;
        }

        if(!m_projectUpdateCallback(m_projectUpdateUserData, delta)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: project update callback returned false"));
            return false;
        }
        if(recordProjectUpdateTiming)
            projectUpdateSeconds = DurationInSeconds<f64>(TimerNow(), projectUpdateBegin);
    }

    if(quitRequested())
        return true;

    if(!m_graphics.runFrame()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: graphics frame update failed"));
        return false;
    }

    if(recordProjectUpdateTiming)
        cpuTiming.recordSample(m_projectUpdateTimingScope, projectUpdateSeconds, sampleFrameIndex);

    if(m_telemetrySession.captureOptions().frameGraphEnabled()){
        if(!m_frameGraphRegistry.record(m_telemetrySession))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: frame graph telemetry record failed"));
    }

    if(cpuTiming.enabled())
        Perf::CollectCpuTaskProfile(m_cpuTasks, cpuTiming);
    m_perfSession.publishFrame();
    discardUnpublishedProfile.release();
    if(m_telemetrySession.captureOptions().perfEnabled()){
        const Telemetry::PerfSessionRecordResult perfRecordResult = m_telemetrySession.recordPerfReport(m_perfSession.report());
        if(!perfRecordResult.ok())
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: one or more perf telemetry records failed"));
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

