// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "../linux_window_backend.h"
#include "../../window_dimensions.h"

#include <core/input/gamepad/linux/linux_gamepad.h>
#include <core/input/platform/linux/x11/x11_keyboard.h>

#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <X11/Xatom.h>
#include <X11/Xutil.h>

#if defined(FOUNDATION_PLATFORM_LINUX)
#include <poll.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#ifdef Button4
#undef Button4
#endif
#ifdef Button5
#undef Button5
#endif

#include <core/common/log.h>
#include <core/input/text/linux/x11/text_input.h>
#include <core/os/clipboard/linux/x11/clipboard.h>

#include <global/scope_exit.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_LINUX)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace WindowDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr u32 s_X11ScrollUpButton = 4u;
static constexpr u32 s_X11ScrollDownButton = 5u;
static constexpr u32 s_X11ScrollLeftButton = 6u;
static constexpr u32 s_X11ScrollRightButton = 7u;
static constexpr u32 s_X11MouseButton4 = 8u;
static constexpr u32 s_X11MouseButton5 = 9u;
static constexpr u32 s_X11MouseButton6 = 10u;
static constexpr u32 s_X11MouseButton7 = 11u;
static constexpr u32 s_X11MouseButton8 = 12u;
static constexpr f64 s_ScrollUnit = 1.0;
static constexpr i32 s_InactivePollSleepMs = 10;
static constexpr int s_X11CardinalPropertyFormatBits = 32;

struct X11Context{
    InputDetail::X11KeyboardInput keyboard;
    Atom deleteWindowMessage = None;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static X11Context* GetX11Context(NativeWindow& window)noexcept{
    return static_cast<X11Context*>(window.backendState());
}

static void SetX11Display(LinuxWindowSurface& surface, ::Display* display)noexcept{
    surface.nativeDisplay() = display;
}

static ::Window GetX11Window(const LinuxWindowSurface& surface)noexcept{
    return static_cast<::Window>(surface.nativeWindowHandle());
}

static void SetX11Window(LinuxWindowSurface& surface, ::Window window)noexcept{
    surface.nativeWindowHandle() = static_cast<u64>(window);
}

static i32 TranslateMouseButton(u32 button)noexcept{
    switch(button){
    case Button1: return MouseButton::Left;
    case Button2: return MouseButton::Middle;
    case Button3: return MouseButton::Right;
    case s_X11MouseButton4: return MouseButton::Button4;
    case s_X11MouseButton5: return MouseButton::Button5;
    case s_X11MouseButton6: return MouseButton::Button6;
    case s_X11MouseButton7: return MouseButton::Button7;
    case s_X11MouseButton8: return MouseButton::Button8;
    default:
        return -1;
    }
}

struct ScrollOffset{
    f64 x = 0.0;
    f64 y = 0.0;
};

[[nodiscard]] static Optional<ScrollOffset> TranslateScroll(const u32 button)noexcept{
    switch(button){
    case s_X11ScrollUpButton: return ScrollOffset{ .y = s_ScrollUnit, };
    case s_X11ScrollDownButton: return ScrollOffset{ .y = -s_ScrollUnit, };
    case s_X11ScrollLeftButton: return ScrollOffset{ .x = -s_ScrollUnit, };
    case s_X11ScrollRightButton: return ScrollOffset{ .x = s_ScrollUnit, };
    default:
        return {};
    }
}

static b8 ProcessEvent(NativeWindow& window, const XEvent& event){
    auto& surface = window.surface<LinuxWindowSurface>();
    WindowHost& host = window.host();
    if(event.xany.window != GetX11Window(surface))
        return true;

    X11Context* const ctx = GetX11Context(window);
    ::Display* const display = static_cast<::Display*>(surface.nativeDisplay());

    switch(event.type){
    case ClientMessage: {
        const Atom message = static_cast<Atom>(event.xclient.data.l[0]);
        if(ctx && message == ctx->deleteWindowMessage)
            return false;
    }
    break;

    case DestroyNotify:
        if(ITextInputService* const textInput = host.textInput){
            if(!textInput->setFocused(false))
                FOUNDATION_FATAL_ASSERT(false);
        }
        if(host.input){
            host.input->pointerCaptureLost();
            host.input->pointerLeave();
        }
        SetX11Window(surface, 0);
        return false;

    case UnmapNotify:
        if(ITextInputService* const textInput = host.textInput){
            if(!textInput->setFocused(false))
                FOUNDATION_FATAL_ASSERT(false);
        }
        if(host.input){
            host.input->pointerCaptureLost();
            host.input->pointerLeave();
        }
        break;

    case FocusIn:
        if(ctx)
            ctx->keyboard.synchronize(display);
        if(ITextInputService* const textInput = host.textInput){
            if(!textInput->setFocused(true))
                FOUNDATION_FATAL_ASSERT(false);
        }
        surface.setActive(true);
        if(host.input)
            host.input->windowFocusUpdate(true);
        break;

    case FocusOut:
        if(ITextInputService* const textInput = host.textInput){
            if(!textInput->setFocused(false))
                FOUNDATION_FATAL_ASSERT(false);
        }
        surface.setActive(false);
        if(ctx)
            ctx->keyboard.focusLost();
        if(host.input)
            host.input->windowFocusUpdate(false);
        break;

    case KeyPress:
    case KeyRelease:
        if(ctx && host.input && display)
            ctx->keyboard.process(*host.input, host.textInput, *display, event.xkey, true);
        break;

    case ButtonPress: {
        if(!host.input)
            break;
        if(const auto scroll = TranslateScroll(event.xbutton.button)){
            host.input->mousePosUpdate(static_cast<f64>(event.xbutton.x), static_cast<f64>(event.xbutton.y));
            host.input->mouseScrollUpdate(scroll->x, scroll->y);
            break;
        }

        const i32 button = TranslateMouseButton(event.xbutton.button);
        if(button != -1){
            host.input->mousePosUpdate(static_cast<f64>(event.xbutton.x), static_cast<f64>(event.xbutton.y));
            host.input->mouseButtonUpdate(button, InputAction::Press, InputDetail::X11KeyboardInput::TranslateModifiers(event.xbutton.state));
        }
    }
    break;

    case ButtonRelease: {
        if(!host.input || TranslateScroll(event.xbutton.button))
            break;

        const i32 button = TranslateMouseButton(event.xbutton.button);
        if(button != -1){
            host.input->mousePosUpdate(static_cast<f64>(event.xbutton.x), static_cast<f64>(event.xbutton.y));
            host.input->mouseButtonUpdate(button, InputAction::Release, InputDetail::X11KeyboardInput::TranslateModifiers(event.xbutton.state));
        }
    }
    break;

    case MotionNotify:
        if(host.input)
            host.input->mousePosUpdate(static_cast<f64>(event.xmotion.x), static_cast<f64>(event.xmotion.y));
        break;

    case EnterNotify:
        if(host.input)
            host.input->mousePosUpdate(static_cast<f64>(event.xcrossing.x), static_cast<f64>(event.xcrossing.y));
        break;

    case LeaveNotify:
        if(host.input)
            host.input->pointerLeave();
        break;

    case MappingNotify: {
        XMappingEvent mappingEvent = event.xmapping;
        XRefreshKeyboardMapping(&mappingEvent);
    }
    break;
    }

    return true;
}

struct X11WindowState final{
    u32 width;
    u32 height;
    b8 windowVisible;
    b8 windowIsInFocus;
};

static Expected<X11WindowState> QueryWindowState(NativeWindow& window){
    auto& surface = window.surface<LinuxWindowSurface>();

    XWindowAttributes attributes = {};
    if(XGetWindowAttributes(static_cast<::Display*>(surface.nativeDisplay()), GetX11Window(surface), &attributes) == 0){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame window attribute query failed"));
        return MakeUnexpected(Failure{});
    }

    const b8 windowVisible = attributes.map_state == IsViewable && attributes.width > 0 && attributes.height > 0;
    return X11WindowState{ .width = windowVisible ? static_cast<u32>(attributes.width) : 0u, .height = windowVisible ? static_cast<u32>(attributes.height) : 0u, .windowVisible = windowVisible, .windowIsInFocus = surface.isActive() };
}

static void ResetWindowState(NativeWindow& window)noexcept{
    auto& surface = window.surface<LinuxWindowSurface>();
    surface.setActive(false);
    SetX11Display(surface, nullptr);
    SetX11Window(surface, 0);
    if(X11Context* const ctx = GetX11Context(window)){
        ctx->deleteWindowMessage = None;
        ctx->keyboard.reset();
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 InitX11Window(NativeWindow& window){
    const WindowHost& host = window.host();
    const TStringView windowTitle = host.windowTitle ? host.windowTitle(host.userData) : TStringView(FOUNDATION_TEXT("NWB"));
    constexpr long s_WindowEventMask = ExposureMask | FocusChangeMask | StructureNotifyMask | KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | EnterWindowMask | LeaveWindowMask;

    auto& surface = window.surface<LinuxWindowSurface>();
    ResetWindowState(window);
    X11Context* const x11Context = NewArenaObject<X11Context>(window.arena());
    if(!x11Context){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame X11 context allocation failed"));
        return false;
    }
    window.backendState() = x11Context;
    ScopeExit cleanupOnFailure([&window]()noexcept{ CleanupX11Window(window); });

    ::Display* const display = XOpenDisplay(nullptr);
    SetX11Display(surface, display);
    if(!display){
        CleanupX11Window(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame X11 display connection failed"));
        return false;
    }

    const i32 screen = DefaultScreen(display);
    const i32 displayWidth = DisplayWidth(display, screen);
    const i32 displayHeight = DisplayHeight(display, screen);
    const u16 requestedWidth = surface.width();
    const u16 requestedHeight = surface.height();
    const u16 windowWidth = ClampInitialWindowDimension(requestedWidth, displayWidth);
    const u16 windowHeight = ClampInitialWindowDimension(requestedHeight, displayHeight);
    if(windowWidth == 0u || windowHeight == 0u){
        CleanupX11Window(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame X11 display dimensions are invalid: {}x{}"), displayWidth, displayHeight);
        return false;
    }
    if(windowWidth != requestedWidth || windowHeight != requestedHeight){
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Frame X11 client size clamped from {}x{} to {}x{} for display {}x{}"), requestedWidth, requestedHeight, windowWidth, windowHeight, displayWidth, displayHeight);
    }
    surface.width() = windowWidth;
    surface.height() = windowHeight;

    const i32 centeredX = (displayWidth - static_cast<i32>(windowWidth)) >> 1;
    const i32 centeredY = (displayHeight - static_cast<i32>(windowHeight)) >> 1;
    const i32 x = centeredX > 0 ? centeredX : 0;
    const i32 y = centeredY > 0 ? centeredY : 0;

    SetX11Window(surface, XCreateSimpleWindow(display, RootWindow(display, screen), x, y, windowWidth, windowHeight, 0, BlackPixel(display, screen), WhitePixel(display, screen)));
    if(GetX11Window(surface) == 0){
        CleanupX11Window(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame X11 window creation failed"));
        return false;
    }

    x11Context->keyboard.configure(*display);

    XSelectInput(display, GetX11Window(surface), s_WindowEventMask);
    XStoreName(display, GetX11Window(surface), windowTitle.data());

    {
        const Atom pidAtom = XInternAtom(display, "_NET_WM_PID", False);
        if(pidAtom != None){
            const long pidValue = static_cast<long>(::getpid());
            XChangeProperty(display, GetX11Window(surface), pidAtom, XA_CARDINAL, s_X11CardinalPropertyFormatBits, PropModeReplace, reinterpret_cast<const unsigned char*>(&pidValue), 1);
        }
    }

    x11Context->deleteWindowMessage = XInternAtom(display, "WM_DELETE_WINDOW", False);
    if(x11Context->deleteWindowMessage == None){
        CleanupX11Window(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame X11 window close protocol registration failed"));
        return false;
    }
    Atom deleteWindowMessage = x11Context->deleteWindowMessage;
    if(XSetWMProtocols(display, GetX11Window(surface), &deleteWindowMessage, 1) == 0){
        CleanupX11Window(window);
        cleanupOnFailure.release();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame X11 window close protocol installation failed"));
        return false;
    }

    cleanupOnFailure.release();
    return true;
}

void ShowX11Window(NativeWindow& window){
    auto& surface = window.surface<LinuxWindowSurface>();
    ::Display* const display = static_cast<::Display*>(surface.nativeDisplay());

    XMapRaised(display, GetX11Window(surface));
    XFlush(display);
}

b8 RunX11Window(NativeWindow& window){
    auto& surface = window.surface<LinuxWindowSurface>();
    WindowHost& host = window.host();

    InputDetail::LinuxGamepadPoller gamepadPoller;
    Timer lateTime(TimerNow());

    for(;;){
        if(host.quitRequested && host.quitRequested(host.userData))
            return true;

        ::Display* const display = static_cast<::Display*>(surface.nativeDisplay());
        while(XPending(display) > 0){
            XEvent event = {};
            XNextEvent(display, &event);
            if(IClipboardService* const clipboard = host.clipboard){
                if(DispatchX11ClipboardEvent(*clipboard, event))
                    continue;
            }
            if(ITextInputService* const textInput = host.textInput){
                if(X11Context* const ctx = GetX11Context(window)){
                    ctx->keyboard.synchronizeSession(textInput->activeSession());
                    if(
                        event.xany.window == GetX11Window(surface) && (event.type == KeyPress || event.type == KeyRelease)
                        && ctx->keyboard.isRetiredDuplicate(event.xkey)
                    ){
                        continue;
                    }
                }
                const XEvent physical = event;
                if(FilterX11TextInputEvent(*textInput, event)){
                    if(physical.xany.window == GetX11Window(surface) && (physical.type == KeyPress || physical.type == KeyRelease) && physical.xkey.keycode != 0u){
                        if(X11Context* const ctx = GetX11Context(window); ctx && host.input)
                            ctx->keyboard.process(*host.input, textInput, *display, physical.xkey, false);
                    }
                    else if(physical.type == FocusIn || physical.type == FocusOut || physical.type == UnmapNotify || physical.type == DestroyNotify){
                        if(!ProcessEvent(window, physical))
                            return true;
                    }
                    continue;
                }
            }
            if(!ProcessEvent(window, event))
                return true;
        }

        const auto windowState = QueryWindowState(window);
        if(!windowState)
            return false;

        if(host.syncWindowState){
            if(const Optional<TStringView> title = host.syncWindowState(host.userData, windowState->width, windowState->height, windowState->windowVisible, windowState->windowIsInFocus)){
                XStoreName(display, GetX11Window(surface), title->data());
                XFlush(display);
            }
        }

        Timer currentTime(TimerNow());
        const f32 delta = DurationInSeconds<f32>(currentTime, lateTime);
        lateTime = currentTime;

        if(host.input)
            gamepadPoller.poll(*host.input, delta, windowState->windowIsInFocus);
        if(host.onTick && !host.onTick(host.userData, delta))
            return false;
        if(host.quitRequested && host.quitRequested(host.userData))
            return true;

        if(!windowState->windowVisible || !windowState->windowIsInFocus){
            if(XPending(display) == 0){
                pollfd fd{};
                fd.fd = ConnectionNumber(display);
                fd.events = POLLIN;
                poll(&fd, 1, WindowDetail::s_InactivePollSleepMs);
            }
        }
    }

    return false;
}

void AttachX11WindowServices(NativeWindow&){}

void DetachX11WindowServices(NativeWindow&)noexcept{}

void CleanupX11Window(NativeWindow& window)noexcept{
    auto& surface = window.surface<LinuxWindowSurface>();

    if(::Display* const display = static_cast<::Display*>(surface.nativeDisplay())){
        if(GetX11Window(surface)){
            XDestroyWindow(display, GetX11Window(surface));
            SetX11Window(surface, 0);
        }

        XCloseDisplay(display);
        SetX11Display(surface, nullptr);
    }

    if(X11Context* const ctx = GetX11Context(window)){
        ctx->deleteWindowMessage = None;
        ctx->keyboard.reset();
        DestroyArenaObjectNoexcept(window.arena(), ctx);
        window.backendState() = nullptr;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

