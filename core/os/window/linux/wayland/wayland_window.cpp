// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "../linux_window_backend.h"
#include "../../window_dimensions.h"

#include <core/common/log.h>
#include <core/input/gamepad/linux/linux_gamepad.h>
#include <core/input/platform/linux/wayland/wayland_input.h>
#include <core/input/text/linux/wayland/text_input.h>
#include <core/os/clipboard/linux/wayland/clipboard.h>
#include <core/os/cursor/linux/wayland/cursor.h>

#include <global/scope_exit.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_LINUX) && defined(NWB_WITH_WAYLAND)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <poll.h>
#pragma push_macro("interface")
#undef interface
#include <wayland-client.h>
#include <xdg-shell-client-protocol.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace WindowDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr i32 s_InactivePollTimeoutMs = 10;
static constexpr u32 s_WaylandCompositorBindVersion = 4u;
static constexpr u32 s_WaylandOutputBindVersion = 2u;
static constexpr u32 s_WaylandWmBaseBindVersion = 1u;
static constexpr u32 s_InitialConfigureRoundtripLimit = 2u;
static constexpr TStringView s_PosixNativeDomain = FOUNDATION_TEXT("POSIX");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct WaylandContext{
    NativeWindow& window;

    wl_display* display = nullptr;
    wl_registry* registry = nullptr;
    wl_compositor* compositor = nullptr;
    wl_output* output = nullptr;
    wl_surface* surface = nullptr;
    xdg_wm_base* wmBase = nullptr;
    xdg_surface* xdgSurface = nullptr;
    xdg_toplevel* toplevel = nullptr;

    InputDetail::WaylandSeatInput input;

    i32 bufferScale = 1;

    b8 configured = false;
    b8 visible = false;
    b8 shouldClose = false;
    b8 initialSizeConstrained = false;


public:
    static void OnSeatChanged(void* data, wl_seat* seat, u32 seatGlobalName){
        auto& owner = *MakeNotNull(static_cast<NativeWindow*>(data));
        if(IClipboardService* const clipboard = owner.host().clipboard)
            AttachWaylandClipboardSeat(*clipboard, seat, seatGlobalName);
    }

    static void OnKeyboardFocusChanged(void* data, b8 focused){
        auto& owner = *MakeNotNull(static_cast<NativeWindow*>(data));
        if(IClipboardService* const clipboard = owner.host().clipboard)
            SetWaylandClipboardKeyboardFocus(*clipboard, focused);
    }

    static void OnInputSerial(void* data, u32 serial)noexcept{
        auto& owner = *MakeNotNull(static_cast<NativeWindow*>(data));
        if(IClipboardService* const clipboard = owner.host().clipboard)
            ObserveWaylandClipboardInputSerial(*clipboard, serial);
    }

    static void OnPointerEnter(void* data, wl_pointer* pointer, u32 serial)noexcept{
        auto& owner = *MakeNotNull(static_cast<NativeWindow*>(data));
        if(ICursorService* const cursor = owner.host().cursor)
            ObserveWaylandCursorPointerEnter(*cursor, pointer, serial);
    }

    static void OnWindowActiveChanged(void* data, b8 active)noexcept{
        auto& owner = *MakeNotNull(static_cast<NativeWindow*>(data));
        owner.surface<LinuxWindowSurface>().setActive(active);
    }

    static InputDetail::WaylandSeatObserver MakeObserver(NativeWindow& owner)noexcept{
        return InputDetail::WaylandSeatObserver{
            .userData = &owner,
            .onSeatChanged = &OnSeatChanged,
            .onKeyboardFocusChanged = &OnKeyboardFocusChanged,
            .onInputSerial = &OnInputSerial,
            .onPointerEnter = &OnPointerEnter,
            .onWindowActiveChanged = &OnWindowActiveChanged,
        };
    }

    explicit WaylandContext(NativeWindow& owner)noexcept
        : window(owner)
        , input(*owner.host().input, MakeObserver(owner))
    {}
};


static void ApplyBufferScale(WaylandContext& context, i32 value){
    context.bufferScale = Max(value, 1);
    if(context.surface)
        wl_surface_set_buffer_scale(context.surface, context.bufferScale);
    context.input.observeSurface(context.surface, context.bufferScale);
    if(ITextInputService* const textInput = context.window.host().textInput)
        SetWaylandTextInputBufferScale(*textInput, context.bufferScale);
}

static u16 PixelDimensionForLogical(i32 logicalDimension, i32 bufferScale)noexcept{
    if(logicalDimension <= 0)
        return 0;

    const u64 pixels = static_cast<u64>(logicalDimension) * static_cast<u64>(Max(bufferScale, 1));
    if(pixels > static_cast<u64>(s_MaxU16))
        return static_cast<u16>(s_MaxU16);

    return static_cast<u16>(pixels);
}

static void OnOutputGeometry(
    [[maybe_unused]] void* data,
    [[maybe_unused]] wl_output* output,
    [[maybe_unused]] i32 x,
    [[maybe_unused]] i32 y,
    [[maybe_unused]] i32 physicalWidth,
    [[maybe_unused]] i32 physicalHeight,
    [[maybe_unused]] i32 subpixel,
    [[maybe_unused]] const char* make,
    [[maybe_unused]] const char* model,
    [[maybe_unused]] i32 transform
)noexcept{}

static void OnOutputMode([[maybe_unused]] void* data, [[maybe_unused]] wl_output* output, [[maybe_unused]] u32 flags, [[maybe_unused]] i32 width, [[maybe_unused]] i32 height, [[maybe_unused]] i32 refresh)noexcept{}

static void OnOutputDone([[maybe_unused]] void* data, [[maybe_unused]] wl_output* output)noexcept{}

static void OnOutputScale(void* data, [[maybe_unused]] wl_output* output, i32 factor){
    auto& context = *MakeNotNull(static_cast<WaylandContext*>(data));
    ApplyBufferScale(context, factor);
}

static const wl_output_listener s_OutputListener = {
    &OnOutputGeometry,
    &OnOutputMode,
    &OnOutputDone,
    &OnOutputScale,
#if defined(WL_OUTPUT_NAME_SINCE_VERSION)
    nullptr,
#endif
#if defined(WL_OUTPUT_DESCRIPTION_SINCE_VERSION)
    nullptr,
#endif
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static void OnRegistryGlobal(void* data, wl_registry* registry, u32 name, const char* interfaceName, u32 version){
    auto& context = *MakeNotNull(static_cast<WaylandContext*>(data));
    const AStringView interfaceView(interfaceName);

    if(interfaceView == wl_compositor_interface.name){
        const u32 bindVersion = version < s_WaylandCompositorBindVersion ? version : s_WaylandCompositorBindVersion;
        context.compositor = static_cast<wl_compositor*>(wl_registry_bind(registry, name, &wl_compositor_interface, bindVersion));
    }
    else if(interfaceView == wl_output_interface.name && !context.output){
        const u32 bindVersion = version < s_WaylandOutputBindVersion ? version : s_WaylandOutputBindVersion;
        context.output = static_cast<wl_output*>(wl_registry_bind(registry, name, &wl_output_interface, bindVersion));
        if(!context.output || wl_output_add_listener(context.output, &s_OutputListener, &context) != 0){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland output listener registration failed"));
            return;
        }
    }
    else if(interfaceView == wl_seat_interface.name)
        context.input.bindSeat(*registry, name, version);
    else if(interfaceView == xdg_wm_base_interface.name){
        const u32 bindVersion = version < s_WaylandWmBaseBindVersion ? version : s_WaylandWmBaseBindVersion;
        context.wmBase = static_cast<xdg_wm_base*>(wl_registry_bind(registry, name, &xdg_wm_base_interface, bindVersion));
    }
}

static void OnRegistryGlobalRemove(void* data, [[maybe_unused]] wl_registry* registry, u32 name){
    MakeNotNull(static_cast<WaylandContext*>(data))->input.removeSeat(name);
}

static void OnWmBasePing([[maybe_unused]] void* data, xdg_wm_base* wmBase, u32 serial)noexcept{
    xdg_wm_base_pong(wmBase, serial);
}

static void OnXdgSurfaceConfigure(void* data, xdg_surface* xdgSurface, u32 serial)noexcept{
    auto& context = *MakeNotNull(static_cast<WaylandContext*>(data));
    xdg_surface_ack_configure(xdgSurface, serial);

    context.configured = true;
    context.visible = !context.shouldClose;

    if(context.initialSizeConstrained && context.toplevel){
        xdg_toplevel_set_min_size(context.toplevel, 0, 0);
        xdg_toplevel_set_max_size(context.toplevel, 0, 0);
        context.initialSizeConstrained = false;
    }

    if(context.surface)
        wl_surface_commit(context.surface);
}

static void OnToplevelConfigure(void* data, [[maybe_unused]] xdg_toplevel* toplevel, i32 width, i32 height, wl_array* states)noexcept{
    auto& context = *MakeNotNull(static_cast<WaylandContext*>(data));
    auto& surface = context.window.surface<LinuxWindowSurface>();

    if(width > 0)
        surface.width() = PixelDimensionForLogical(width, context.bufferScale);
    if(height > 0)
        surface.height() = PixelDimensionForLogical(height, context.bufferScale);

    b8 activated = false;
    if(states && states->data && states->size >= sizeof(u32)){
        const auto* state = static_cast<const u32*>(states->data);
        const usize stateCount = states->size / sizeof(u32);
        for(usize i = 0u; i < stateCount; ++i){
            if(state[i] == XDG_TOPLEVEL_STATE_ACTIVATED){
                activated = true;
                break;
            }
        }
    }

    surface.setActive(activated);
}

static void OnToplevelClose(void* data, [[maybe_unused]] xdg_toplevel* toplevel){
    auto& context = *MakeNotNull(static_cast<WaylandContext*>(data));
    WindowHost& host = context.window.host();
    if(host.input){
        host.input->pointerCaptureLost();
        host.input->pointerLeave();
    }
    if(ITextInputService* const textInput = host.textInput){
        if(!SetWaylandTextInputKeyboardFocus(*textInput, false))
            FOUNDATION_FATAL_ASSERT(false);
    }
    context.shouldClose = true;
    context.visible = false;
    context.input.stopKeyRepeat();
}

#if defined(XDG_TOPLEVEL_CONFIGURE_BOUNDS_SINCE_VERSION)
static void OnToplevelConfigureBounds([[maybe_unused]] void* data, [[maybe_unused]] xdg_toplevel* toplevel, [[maybe_unused]] i32 width, [[maybe_unused]] i32 height)noexcept{}
#endif

#if defined(XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION)
static void OnToplevelWmCapabilities([[maybe_unused]] void* data, [[maybe_unused]] xdg_toplevel* toplevel, [[maybe_unused]] wl_array* capabilities)noexcept{}
#endif

static const wl_registry_listener s_RegistryListener = { &OnRegistryGlobal, &OnRegistryGlobalRemove, };

static const xdg_wm_base_listener s_WmBaseListener = { &OnWmBasePing, };

static const xdg_surface_listener s_XdgSurfaceListener = { &OnXdgSurfaceConfigure, };

static const xdg_toplevel_listener s_ToplevelListener = {
    &OnToplevelConfigure,
    &OnToplevelClose,
#if defined(XDG_TOPLEVEL_CONFIGURE_BOUNDS_SINCE_VERSION)
    &OnToplevelConfigureBounds,
#endif
#if defined(XDG_TOPLEVEL_WM_CAPABILITIES_SINCE_VERSION)
    &OnToplevelWmCapabilities,
#endif
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct WaylandEventFailure{
    TStringView operation{};
    TStringView nativeDomain{};
    i32 nativeCode = 0;
};

[[nodiscard]] static Expected<void, i32> FlushDisplay(wl_display& display)noexcept{
    i32 result;
    i32 nativeError = 0;
    do{
        result = wl_display_flush(&display);
        if(result < 0)
            nativeError = errno;
    }while(result < 0 && nativeError == EINTR);
    if(result < 0 && nativeError != EAGAIN && nativeError != EWOULDBLOCK)
        return MakeUnexpected(nativeError);
    return {};
}

[[nodiscard]] static Expected<void, i32> RoundtripDisplay(wl_display& display){
    if(wl_display_roundtrip(&display) == -1)
        return MakeUnexpected(errno);
    return {};
}

[[nodiscard]] static Expected<void, WaylandEventFailure> PumpEvents(WaylandContext& context, const i32 timeoutMs){
    if(wl_display_dispatch_pending(context.display) == -1)
        return MakeUnexpected(WaylandEventFailure{ .operation = FOUNDATION_TEXT("dispatch pending"), .nativeDomain = s_PosixNativeDomain, .nativeCode = errno, });

    while(wl_display_prepare_read(context.display) != 0){
        if(wl_display_dispatch_pending(context.display) == -1)
            return MakeUnexpected(WaylandEventFailure{ .operation = FOUNDATION_TEXT("dispatch pending during prepare_read"), .nativeDomain = s_PosixNativeDomain, .nativeCode = errno, });
    }

    const auto flushed = FlushDisplay(*context.display);
    if(!flushed){
        wl_display_cancel_read(context.display);
        return MakeUnexpected(WaylandEventFailure{ .operation = FOUNDATION_TEXT("display flush"), .nativeDomain = s_PosixNativeDomain, .nativeCode = flushed.error(), });
    }

    pollfd fd;
    fd.fd = wl_display_get_fd(context.display);
    fd.events = POLLIN;

    const i32 pollResult = poll(&fd, 1, timeoutMs);
    if(pollResult < 0){
        const i32 nativeError = errno;
        wl_display_cancel_read(context.display);
        if(nativeError == EINTR)
            return {};
        return MakeUnexpected(WaylandEventFailure{ .operation = FOUNDATION_TEXT("poll"), .nativeDomain = s_PosixNativeDomain, .nativeCode = nativeError, });
    }

    if(pollResult == 0){
        wl_display_cancel_read(context.display);
        return {};
    }

    if((fd.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0){
        wl_display_cancel_read(context.display);
        return MakeUnexpected(WaylandEventFailure{ .operation = FOUNDATION_TEXT("display connection"), .nativeDomain = FOUNDATION_TEXT("poll.revents"), .nativeCode = fd.revents, });
    }

    if((fd.revents & POLLIN) != 0){
        if(wl_display_read_events(context.display) == -1)
            return MakeUnexpected(WaylandEventFailure{ .operation = FOUNDATION_TEXT("read events"), .nativeDomain = s_PosixNativeDomain, .nativeCode = errno, });
    }
    else
        wl_display_cancel_read(context.display);

    if(wl_display_dispatch_pending(context.display) == -1)
        return MakeUnexpected(WaylandEventFailure{ .operation = FOUNDATION_TEXT("dispatch pending after poll"), .nativeDomain = s_PosixNativeDomain, .nativeCode = errno, });
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 InitWaylandWindow(NativeWindow& window){
    const WindowHost& host = window.host();
    FOUNDATION_FATAL_ASSERT(host.input);
    const TStringView windowTitle = host.windowTitle ? host.windowTitle(host.userData) : TStringView(FOUNDATION_TEXT("NWB"));

    auto& surface = window.surface<LinuxWindowSurface>();

    ScopeExit cleanupOnFailure([&window]()noexcept{ CleanupWaylandWindow(window); });
    auto contextOwner = MakeGlobalUnique<WaylandContext>(window.arena(), window);
    if(!contextOwner){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland context allocation failed"));
        return false;
    }
    auto& context = *contextOwner;
    window.backendState() = &context;
    contextOwner.release();

    context.display = wl_display_connect(nullptr);
    if(!context.display){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland display connection failed"));
        return false;
    }
    surface.nativeDisplay() = context.display;

    if(!context.input.createKeymapContext()){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland xkb context creation failed"));
        return false;
    }

    context.registry = wl_display_get_registry(context.display);
    if(!context.registry){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland registry acquisition failed"));
        return false;
    }
    if(wl_registry_add_listener(context.registry, &s_RegistryListener, &context) != 0){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland registry listener registration failed"));
        return false;
    }

    if(const auto roundtrip = RoundtripDisplay(*context.display); !roundtrip){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland registry roundtrip failed; native_domain=POSIX native_code={}"), roundtrip.error());
        return false;
    }

    if(!context.compositor || !context.wmBase){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland compositor/xdg-shell globals are unavailable"));
        return false;
    }

    if(xdg_wm_base_add_listener(context.wmBase, &s_WmBaseListener, &context) != 0){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland xdg-shell listener registration failed"));
        return false;
    }

    context.surface = wl_compositor_create_surface(context.compositor);
    if(!context.surface){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland surface creation failed"));
        return false;
    }
    ApplyBufferScale(context, context.bufferScale);
    surface.nativeWindowHandle() = static_cast<u64>(reinterpret_cast<usize>(context.surface));

    context.xdgSurface = xdg_wm_base_get_xdg_surface(context.wmBase, context.surface);
    if(!context.xdgSurface){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland xdg_surface creation failed"));
        return false;
    }
    if(xdg_surface_add_listener(context.xdgSurface, &s_XdgSurfaceListener, &context) != 0){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland xdg_surface listener registration failed"));
        return false;
    }

    context.toplevel = xdg_surface_get_toplevel(context.xdgSurface);
    if(!context.toplevel){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland toplevel creation failed"));
        return false;
    }
    if(xdg_toplevel_add_listener(context.toplevel, &s_ToplevelListener, &context) != 0){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland toplevel listener registration failed"));
        return false;
    }
    xdg_toplevel_set_title(context.toplevel, windowTitle.data());
    xdg_toplevel_set_app_id(context.toplevel, windowTitle.data());
    xdg_toplevel_set_min_size(context.toplevel, LogicalDimensionForPixels(surface.width(), context.bufferScale), LogicalDimensionForPixels(surface.height(), context.bufferScale));
    xdg_toplevel_set_max_size(context.toplevel, LogicalDimensionForPixels(surface.width(), context.bufferScale), LogicalDimensionForPixels(surface.height(), context.bufferScale));
    context.initialSizeConstrained = true;

    wl_surface_commit(context.surface);
    if(const auto flushed = FlushDisplay(*context.display); !flushed){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland initial display flush failed; native_domain=POSIX native_code={}"), flushed.error());
        return false;
    }

    for(u32 i = 0u; i < s_InitialConfigureRoundtripLimit && !context.configured; ++i){
        if(const auto roundtrip = RoundtripDisplay(*context.display); !roundtrip){
            CleanupWaylandWindow(window);
            cleanupOnFailure.release();
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland initial configure roundtrip failed; native_domain=POSIX native_code={}"), roundtrip.error());
            return false;
        }
    }

    if(!context.configured){
        CleanupWaylandWindow(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland compositor did not send an initial configure"));
        return false;
    }

    context.visible = true;
    cleanupOnFailure.release();
    return true;
}

void AttachWaylandWindowServices(NativeWindow& window){
    auto* const context = static_cast<WaylandContext*>(window.backendState());
    if(!context)
        return;

    if(IClipboardService* const clipboard = window.host().clipboard){
        AttachWaylandClipboardSeat(*clipboard, context->input.seat(), context->input.seatGlobalName());
        SetWaylandClipboardKeyboardFocus(*clipboard, context->input.keyboardFocused());
        if(context->input.inputSerial())
            ObserveWaylandClipboardInputSerial(*clipboard, context->input.inputSerial());
    }
    context->input.attachTextInput(window.host().textInput);
}

void DetachWaylandWindowServices(NativeWindow& window)noexcept{
    auto* const context = static_cast<WaylandContext*>(window.backendState());
    if(!context)
        return;

    context->input.attachTextInput(nullptr);
}

b8 ShowWaylandWindow(NativeWindow& window){
    auto& surface = window.surface<LinuxWindowSurface>();
    if(auto* const display = static_cast<wl_display*>(surface.nativeDisplay())){
        if(const auto flushed = FlushDisplay(*display); !flushed){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland show display flush failed; native_domain=POSIX native_code={}"), flushed.error());
            return false;
        }
    }
    return true;
}

b8 RunWaylandWindow(NativeWindow& window){
    auto& surface = window.surface<LinuxWindowSurface>();
    WindowHost& host = window.host();
    auto* context = static_cast<WaylandContext*>(window.backendState());
    if(!context || !context->display){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland backend is not initialized"));
        return false;
    }

    InputDetail::LinuxGamepadPoller gamepadPoller;
    Timer lateTime(TimerNow());

    for(;;){
        if(host.quitRequested && host.quitRequested(host.userData))
            return true;

        b8 windowVisible = context->visible && surface.width() > 0 && surface.height() > 0;
        b8 windowIsInFocus = surface.isActive();

        const i32 timeoutMs = context->input.pollTimeoutForKeyRepeat((!windowVisible || !windowIsInFocus) ? s_InactivePollTimeoutMs : 0);
        if(const auto pumped = PumpEvents(*context, timeoutMs); !pumped){
            const WaylandEventFailure& error = pumped.error();
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland {} failed; native_domain={} native_code={}"), error.operation, error.nativeDomain, error.nativeCode);
            return false;
        }

        if(context->shouldClose)
            return true;

        context->input.processKeyRepeat();

        windowVisible = context->visible && surface.width() > 0 && surface.height() > 0;
        windowIsInFocus = surface.isActive();

        if(host.syncWindowState){
            if(const Optional<TStringView> title = host.syncWindowState(host.userData, surface.width(), surface.height(), windowVisible, windowIsInFocus)){
                xdg_toplevel_set_title(context->toplevel, title->data());
                if(const auto flushed = FlushDisplay(*context->display); !flushed){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland title display flush failed; native_domain=POSIX native_code={}"), flushed.error());
                    return false;
                }
            }
        }

        Timer currentTime(TimerNow());
        const f32 delta = DurationInSeconds<f32>(currentTime, lateTime);
        lateTime = currentTime;

        if(host.input)
            gamepadPoller.poll(*host.input, delta, windowIsInFocus);
        if(host.onTick && !host.onTick(host.userData, delta))
            return false;
        if(host.quitRequested && host.quitRequested(host.userData))
            return true;
    }

    return false;
}

void CleanupWaylandWindow(NativeWindow& window)noexcept{
    auto& surface = window.surface<LinuxWindowSurface>();
    auto* context = static_cast<WaylandContext*>(window.backendState());
    if(!context){
        surface.nativeDisplay() = nullptr;
        surface.nativeWindowHandle() = 0u;
        surface.setActive(false);
        return;
    }

    GlobalUniquePtr<WaylandContext> contextOwner(context, ArenaDeleter<WaylandContext, Alloc::GlobalArena>(window.arena()));

    context->input.destroy();

    if(context->output){
        wl_output_destroy(context->output);
        context->output = nullptr;
    }
    if(context->toplevel){
        xdg_toplevel_destroy(context->toplevel);
        context->toplevel = nullptr;
    }
    if(context->xdgSurface){
        xdg_surface_destroy(context->xdgSurface);
        context->xdgSurface = nullptr;
    }
    if(context->surface){
        wl_surface_destroy(context->surface);
        context->surface = nullptr;
    }
    if(context->wmBase){
        xdg_wm_base_destroy(context->wmBase);
        context->wmBase = nullptr;
    }
    if(context->compositor){
        wl_compositor_destroy(context->compositor);
        context->compositor = nullptr;
    }
    if(context->registry){
        wl_registry_destroy(context->registry);
        context->registry = nullptr;
    }
    if(context->display){
        wl_display_disconnect(context->display);
        context->display = nullptr;
    }

    window.backendState() = nullptr;
    surface.nativeDisplay() = nullptr;
    surface.nativeWindowHandle() = 0u;
    surface.setActive(false);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

