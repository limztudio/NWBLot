// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/os/window/window.h>
#include <core/os/window/window_dimensions.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_WINDOWS)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <windows.h>

#include <core/common/log.h>
#include <core/input/gamepad/win32/win32_gamepad.h>
#include <core/input/platform/win32/win32_input.h>
#include <core/input/text/text_input.h>
#include <core/os/accessibility/accessibility.h>
#include <core/os/accessibility/win32/accessibility.h>
#include <core/os/clipboard/clipboard.h>
#include <core/os/cursor/cursor.h>
#include <core/os/cursor/win32/cursor.h>

#include <global/compile.h>
#include <global/diagnostics.h>
#include <global/scope_exit.h>
#include <global/timer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_window_win32{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr WPARAM s_SysCommandTypeMask = 0xFFF0u;
static constexpr WPARAM s_DbtDevNodesChanged = 0x0007u;


namespace Win32MessagePumpResult{
    enum Enum : u8{
        Continue,
        SkipUpdate,
        Quit,
        Failed
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static Win32MessagePumpResult::Enum HandleWin32QuitMessage(const WPARAM exitCode){
    if(exitCode != 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 quit signaled failure; exit_domain=application exit_code={}"), static_cast<i32>(exitCode));
        return Win32MessagePumpResult::Failed;
    }
    return Win32MessagePumpResult::Quit;
}

template<typename IsActiveFunc>
[[nodiscard]] static Win32MessagePumpResult::Enum PumpWin32Messages(IsActiveFunc&& isActive){
    MSG message = {};

    if(isActive()){
        while(PeekMessage(&message, nullptr, 0, 0, PM_REMOVE)){
            if(message.message == WM_QUIT)
                return HandleWin32QuitMessage(message.wParam);

            TranslateMessage(&message);
            DispatchMessage(&message);
        }
        return Win32MessagePumpResult::Continue;
    }

    const int received = GetMessage(&message, nullptr, 0, 0);
    if(received == -1){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 message retrieval failed; native_domain=Win32 native_code={}"), nativeError);
        return Win32MessagePumpResult::Failed;
    }
    if(received == 0)
        return HandleWin32QuitMessage(message.wParam);

    TranslateMessage(&message);
    DispatchMessage(&message);
    return Win32MessagePumpResult::SkipUpdate;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace WindowDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr TStringView s_ClassName = FOUNDATION_TEXT("NWB_FRAME");
static constexpr i32 s_PaintFailureExitCode = 1;

static constexpr StringView s_WindowLifecycleCategory = "frame_window_lifecycle";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static b8 EnableProcessDpiAwareness(){
    if(AreDpiAwarenessContextsEqual(GetThreadDpiAwarenessContext(), DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2))
        return true;

    if(!SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)){
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame Win32 per-monitor DPI awareness setup failed: {}"), GetLastError());
        return false;
    }
    return true;
}

static RECT QueryPrimaryMonitorWorkArea()noexcept{
    RECT workArea = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    const POINT origin = { 0, 0 };
    MONITORINFO monitorInfo = {};
    monitorInfo.cbSize = sizeof(MONITORINFO);
    const HMONITOR monitor = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    if(monitor && GetMonitorInfo(monitor, &monitorInfo))
        workArea = monitorInfo.rcWork;
    return workArea;
}

static RECT QueryPrimaryMonitorBounds()noexcept{
    RECT bounds = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    const POINT origin = { 0, 0 };
    MONITORINFO monitorInfo = {};
    monitorInfo.cbSize = sizeof(MONITORINFO);
    const HMONITOR monitor = MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
    if(monitor && GetMonitorInfo(monitor, &monitorInfo))
        bounds = monitorInfo.rcMonitor;
    return bounds;
}

static void ResizeWindowForClientExtentOnPrimaryWorkArea(HWND hwnd, const u16 clientWidth, const u16 clientHeight, const UINT dpi, const b8 borderless){
    if(!hwnd || dpi == 0u || clientWidth == 0u || clientHeight == 0u)
        return;

    RECT rc = { 0, 0, static_cast<i32>(clientWidth), static_cast<i32>(clientHeight) };
    const DWORD style = static_cast<DWORD>(GetWindowLongPtr(hwnd, GWL_STYLE));
    const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtr(hwnd, GWL_EXSTYLE));
    if(!AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, dpi)){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 DPI window adjustment failed; native_domain=Win32 native_code={}"), nativeError);
        return;
    }

    const RECT workArea = borderless ? QueryPrimaryMonitorBounds() : QueryPrimaryMonitorWorkArea();

    const i32 workAreaWidth = workArea.right - workArea.left;
    const i32 workAreaHeight = workArea.bottom - workArea.top;
    const i32 actualWidth = rc.right - rc.left;
    const i32 actualHeight = rc.bottom - rc.top;
    const i32 x = workArea.left + (workAreaWidth > actualWidth ? ((workAreaWidth - actualWidth) >> 1) : 0);
    const i32 y = workArea.top + (workAreaHeight > actualHeight ? ((workAreaHeight - actualHeight) >> 1) : 0);
    if(!SetWindowPos(hwnd, nullptr, x, y, actualWidth, actualHeight, SWP_NOZORDER | SWP_NOACTIVATE)){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 DPI window resize failed; native_domain=Win32 native_code={}"), nativeError);
    }
}

static LRESULT CALLBACK WinProc(HWND hwnd, UINT uMsg, WPARAM wParam, LPARAM lParam){
    if(uMsg == WM_NCCREATE){
        const auto* const createStruct = reinterpret_cast<const CREATESTRUCT*>(lParam);
        if(createStruct && createStruct->lpCreateParams)
            SetWindowLongPtr(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(createStruct->lpCreateParams));
    }
    if(auto* window = reinterpret_cast<NativeWindow*>(GetWindowLongPtr(hwnd, GWLP_USERDATA))){
        auto& winSurface = window->surface<Win32WindowSurface>();
        WindowHost& host = window->host();
        if(uMsg == WM_NCDESTROY){
            if(winSurface.hwnd() == hwnd){
                winSurface.setHwnd(nullptr);
                window->mouseLeaveTracked() = false;
            }
            SetWindowLongPtr(hwnd, GWLP_USERDATA, 0);
            return DefWindowProc(hwnd, uMsg, wParam, lParam);
        }

        if(uMsg == WM_SETFOCUS || uMsg == WM_KILLFOCUS){
            const b8 focused = uMsg == WM_SETFOCUS;
            if(host.input){
                InputDetail::Win32Input input(*host.input, host.textInput, hwnd, winSurface.isActive(), window->mouseLeaveTracked());
                input.dispatchTextInputFocus(focused);
                host.input->windowFocusUpdate(focused);
            }
            return 0;
        }
        switch(uMsg){
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        case WM_CLOSE:
            if(!DestroyWindow(hwnd)){
                const DWORD nativeError = GetLastError();
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 close failed; native_domain=Win32 native_code={}"), nativeError);
            }
            return 0;
        case WM_ACTIVATE: {
            const b8 isActive = LOWORD(wParam) != WA_INACTIVE;
            winSurface.setActive(isActive);
            if(host.input){
                InputDetail::Win32Input input(*host.input, host.textInput, hwnd, isActive, window->mouseLeaveTracked());
                input.dispatchTextInputFocus(isActive && GetFocus() == hwnd);
                host.input->windowFocusUpdate(isActive);
            }
            return 0;
        }
        default:
            break;
        }

        if(host.input){
            InputDetail::Win32Input input(*host.input, host.textInput, hwnd, winSurface.isActive(), window->mouseLeaveTracked());
            if(const Optional<LRESULT> inputResult = input.handleMessage(uMsg, wParam, lParam))
                return *inputResult;
        }

        if(uMsg == WM_SETCURSOR){
            if(ICursorService* const cursorService = host.cursor){
                if(const Optional<isize> cursorResult = DispatchWin32CursorMessage(*cursorService, uMsg, wParam, lParam))
                    return static_cast<LRESULT>(*cursorResult);
            }
        }

        if(uMsg == WM_GETOBJECT){
            if(IAccessibilityService* const accessibilityService = host.accessibility){
                if(const Optional<isize> a11yResult = DispatchWin32AccessibilityMessage(*accessibilityService, uMsg, wParam, lParam))
                    return static_cast<LRESULT>(*a11yResult);
            }
        }

        if(uMsg == WM_DEVICECHANGE && wParam == __hidden_window_win32::s_DbtDevNodesChanged){
            if(InputDetail::Win32GamepadPoller* const gamepadPoller = window->activeGamepadPoller())
                gamepadPoller->notifyDeviceChange();
        }

        const b8 renderUnfocused = host.shouldRenderUnfocused && host.shouldRenderUnfocused(host.userData);
        if(uMsg == WM_SYSCOMMAND && (wParam & __hidden_window_win32::s_SysCommandTypeMask) == SC_MINIMIZE && renderUnfocused)
            return 0;

        if(uMsg == WM_DPICHANGED || uMsg == WM_DISPLAYCHANGE){
            if(renderUnfocused && IsIconic(hwnd))
                ShowWindow(hwnd, SW_RESTORE);
            const UINT targetDpi = uMsg == WM_DPICHANGED ? HIWORD(wParam) : GetDpiForWindow(hwnd);
            const b8 borderless = host.isBorderless && host.isBorderless(host.userData);
            ResizeWindowForClientExtentOnPrimaryWorkArea(hwnd, winSurface.width(), winSurface.height(), targetDpi, borderless);
            return 0;
        }

        if(uMsg == WM_PAINT){
            PAINTSTRUCT ps;
            if(BeginPaint(hwnd, &ps)){
                EndPaint(hwnd, &ps);
            }
            else{
                PostQuitMessage(s_PaintFailureExitCode);
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 paint preparation failed; exit_domain=application exit_code={}"), s_PaintFailureExitCode);
            }
            return 0;
        }
    }
    return DefWindowProc(hwnd, uMsg, wParam, lParam);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NativeWindow::NativeWindow(Alloc::GlobalArena& arena, void* nativeInstance, u16 width, u16 height, WindowHost host)noexcept
    : m_arena(arena)
    , m_host(host)
{
    m_surface.width() = width;
    m_surface.height() = height;
    m_surface.setActive(false);
    m_surface.setInstance(static_cast<HINSTANCE>(nativeInstance));
    m_surface.setHwnd(nullptr);
    m_windowClass = 0u;
    m_mouseLeaveTracked = false;
    m_activeGamepadPoller = nullptr;
}

NativeWindow::~NativeWindow()noexcept{
    cleanup();
}

b8 NativeWindow::init(){
    if(!WindowDetail::EnableProcessDpiAwareness())
        return false;

    const UINT initialDpi = GetDpiForSystem();
    if(initialDpi == 0u){
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame Win32 system DPI query failed"));
        return false;
    }

    const TStringView windowTitle = m_host.windowTitle ? m_host.windowTitle(m_host.userData) : TStringView(FOUNDATION_TEXT("NWB"));
    constexpr DWORD s_WindowExtendedStyle = 0;
    constexpr DWORD s_WindowStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX;
    const b8 borderless = m_host.isBorderless && m_host.isBorderless(m_host.userData);
    const DWORD windowStyle = borderless ? WS_POPUP : s_WindowStyle;

    WNDCLASSEX wc = {};
    {
        wc.cbSize = sizeof(WNDCLASSEX);
        wc.style = CS_HREDRAW | CS_VREDRAW;
        wc.lpfnWndProc = WindowDetail::WinProc;
        wc.hInstance = m_surface.instance();
        wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        wc.lpszClassName = WindowDetail::s_ClassName.data();
    }
    const ATOM windowClass = RegisterClassEx(&wc);
    if(!windowClass){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame window registration failed; native_domain=Win32 native_code={}"), nativeError);
        return false;
    }
    m_windowClass = windowClass;

    const RECT workArea = borderless ? WindowDetail::QueryPrimaryMonitorBounds() : WindowDetail::QueryPrimaryMonitorWorkArea();

    RECT decorationRect = { 0, 0, 0, 0 };
    if(!AdjustWindowRectExForDpi(&decorationRect, windowStyle, FALSE, s_WindowExtendedStyle, initialDpi)){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame window adjustment failed; native_domain=Win32 native_code={}"), nativeError);
        return false;
    }

    const i32 workAreaWidth = workArea.right - workArea.left;
    const i32 workAreaHeight = workArea.bottom - workArea.top;
    const i32 decorationWidth = decorationRect.right - decorationRect.left;
    const i32 decorationHeight = decorationRect.bottom - decorationRect.top;
    const i32 maxClientWidth = workAreaWidth - decorationWidth;
    const i32 maxClientHeight = workAreaHeight - decorationHeight;
    const u16 requestedWidth = m_surface.width();
    const u16 requestedHeight = m_surface.height();
    const u16 windowWidth = WindowDetail::ClampInitialWindowDimension(requestedWidth, maxClientWidth);
    const u16 windowHeight = WindowDetail::ClampInitialWindowDimension(requestedHeight, maxClientHeight);
    if(windowWidth == 0u || windowHeight == 0u){
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame Win32 work area dimensions are invalid: {}x{}"), workAreaWidth, workAreaHeight);
        return false;
    }
    if(windowWidth != requestedWidth || windowHeight != requestedHeight){
        NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Frame Win32 client size clamped from {}x{} to {}x{} for work area {}x{}"), requestedWidth, requestedHeight, windowWidth, windowHeight, workAreaWidth, workAreaHeight);
    }
    m_surface.width() = windowWidth;
    m_surface.height() = windowHeight;

    RECT rc = { 0, 0, static_cast<i32>(windowWidth), static_cast<i32>(windowHeight) };
    if(!AdjustWindowRectExForDpi(&rc, windowStyle, FALSE, s_WindowExtendedStyle, initialDpi)){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame window adjustment failed; native_domain=Win32 native_code={}"), nativeError);
        return false;
    }

    const auto actualWidth = rc.right - rc.left;
    const auto actualHeight = rc.bottom - rc.top;
    const auto x = workArea.left + (workAreaWidth > actualWidth ? ((workAreaWidth - actualWidth) >> 1) : 0);
    const auto y = workArea.top + (workAreaHeight > actualHeight ? ((workAreaHeight - actualHeight) >> 1) : 0);

    HWND hwnd = CreateWindowEx(s_WindowExtendedStyle, wc.lpszClassName, windowTitle.data(), windowStyle, x, y, actualWidth, actualHeight, nullptr, nullptr, wc.hInstance, this);
    m_surface.setHwnd(hwnd);
    if(!m_surface.hwnd()){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame window creation failed; native_domain=Win32 native_code={}"), nativeError);
        return false;
    }

    const UINT windowDpi = GetDpiForWindow(hwnd);
    if(windowDpi != 0u && windowDpi != initialDpi){
        RECT windowRect = { 0, 0, static_cast<i32>(windowWidth), static_cast<i32>(windowHeight) };
        if(!AdjustWindowRectExForDpi(&windowRect, windowStyle, FALSE, s_WindowExtendedStyle, windowDpi)){
            const DWORD nativeError = GetLastError();
            NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame window adjustment failed; native_domain=Win32 native_code={}"), nativeError);
            return false;
        }
        if(!SetWindowPos(hwnd, nullptr, x, y, windowRect.right - windowRect.left, windowRect.bottom - windowRect.top, SWP_NOZORDER | SWP_NOACTIVATE)){
            const DWORD nativeError = GetLastError();
            NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame window DPI resize failed; native_domain=Win32 native_code={}"), nativeError);
            return false;
        }
    }

    RECT clientRect = {};
    if(!GetClientRect(hwnd, &clientRect)){
        const DWORD nativeError = GetLastError();
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame Win32 client rectangle query failed; native_domain=Win32 native_code={}"), nativeError);
        return false;
    }
    const i32 clientWidth = clientRect.right - clientRect.left;
    const i32 clientHeight = clientRect.bottom - clientRect.top;
    if(clientWidth <= 0 || clientHeight <= 0){
        NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame Win32 client rectangle dimensions are invalid: {}x{}"), clientWidth, clientHeight);
        return false;
    }
    m_surface.width() = static_cast<u16>(Min<u32>(static_cast<u32>(clientWidth), s_MaxU16));
    m_surface.height() = static_cast<u16>(Min<u32>(static_cast<u32>(clientHeight), s_MaxU16));

    NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Frame: Using Windows backend."));
    return true;
}

b8 NativeWindow::show(){
    ShowWindow(m_surface.hwnd(), SW_SHOW);
    return true;
}

b8 NativeWindow::runLoop(){
    if(m_host.quitRequested && m_host.quitRequested(m_host.userData))
        return true;

    InputDetail::Win32GamepadPoller gamepadPoller;
    m_activeGamepadPoller = &gamepadPoller;
    ScopeExit clearGamepadPoller([this]()noexcept{ m_activeGamepadPoller = nullptr; });
    Timer lateTime(TimerNow());
    for(;;){
        b8 checkedRenderUnfocused = false;
        b8 renderUnfocused = false;
        const auto queryRenderUnfocused = [&]()noexcept -> b8 {
            if(!checkedRenderUnfocused){
                renderUnfocused = m_host.shouldRenderUnfocused && m_host.shouldRenderUnfocused(m_host.userData);
                checkedRenderUnfocused = true;
            }
            return renderUnfocused;
        };
        switch(__hidden_window_win32::PumpWin32Messages([&]()noexcept{ return m_surface.isActive() || queryRenderUnfocused(); })){
        case __hidden_window_win32::Win32MessagePumpResult::Quit:
            return true;
        case __hidden_window_win32::Win32MessagePumpResult::Failed:
            return false;
        case __hidden_window_win32::Win32MessagePumpResult::SkipUpdate:
            continue;
        case __hidden_window_win32::Win32MessagePumpResult::Continue:
            break;
        }

        const HWND hwnd = m_surface.hwnd();
        if(IsIconic(hwnd) && queryRenderUnfocused()){
            ShowWindow(hwnd, SW_RESTORE);
            const b8 borderless = m_host.isBorderless && m_host.isBorderless(m_host.userData);
            WindowDetail::ResizeWindowForClientExtentOnPrimaryWorkArea(hwnd, m_surface.width(), m_surface.height(), GetDpiForWindow(hwnd), borderless);
        }
        RECT rect = {};
        if(!GetClientRect(hwnd, &rect)){
            const DWORD nativeError = GetLastError();
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 client rectangle query failed; native_domain=Win32 native_code={}"), nativeError);
            return false;
        }
        const b8 windowVisible = (rect.right > rect.left) && (rect.bottom > rect.top);
        const u32 width = windowVisible ? static_cast<u32>(rect.right - rect.left) : 0;
        const u32 height = windowVisible ? static_cast<u32>(rect.bottom - rect.top) : 0;
        if(windowVisible){
            m_surface.width() = static_cast<u16>(Min<u32>(width, s_MaxU16));
            m_surface.height() = static_cast<u16>(Min<u32>(height, s_MaxU16));
        }
        const b8 windowIsInFocus = GetForegroundWindow() == hwnd;
        if(m_host.syncWindowState){
            if(const Optional<TStringView> title = m_host.syncWindowState(m_host.userData, width, height, windowVisible, windowIsInFocus)){
#ifdef FOUNDATION_UNICODE
                const b8 titleChanged = SetWindowTextW(hwnd, title->data()) != FALSE;
#else
                const b8 titleChanged = SetWindowTextA(hwnd, title->data()) != FALSE;
#endif
                if(!titleChanged){
                    const DWORD nativeError = GetLastError();
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Win32 window title update failed; native_domain=Win32 native_code={}"), nativeError);
                    return false;
                }
            }
        }

        const f32 timeDifference = ConsumeTimerDeltaSeconds<f32>(lateTime);
        if(m_host.input)
            gamepadPoller.poll(*m_host.input, timeDifference, m_surface.isActive() && GetFocus() == hwnd);
        if(m_host.onTick && !m_host.onTick(m_host.userData, timeDifference))
            return false;
        if(m_host.quitRequested && m_host.quitRequested(m_host.userData))
            return true;
    }
}

void NativeWindow::attachServices(IClipboardService* clipboard, ITextInputService* textInput, ICursorService* cursor, IAccessibilityService* accessibility){
    m_host.clipboard = clipboard;
    m_host.textInput = textInput;
    m_host.cursor = cursor;
    m_host.accessibility = accessibility;
}

void NativeWindow::detachServices()noexcept{
    m_host.clipboard = nullptr;
    m_host.textInput = nullptr;
    m_host.cursor = nullptr;
    m_host.accessibility = nullptr;
}

Expected<GlobalUniquePtr<IClipboardService>> NativeWindow::createClipboardService(){
    return CreateClipboardService(m_arena, m_surface);
}

Expected<GlobalUniquePtr<ITextInputService>> NativeWindow::createTextInputService(){
    const auto hwnd = m_surface.hwnd();
    auto service = CreateTextInputService(m_arena, hwnd);
    if(!service)
        return MakeUnexpected(service.error());
    if(!(*service)->setFocused(GetFocus() == hwnd))
        return MakeUnexpected(Failure{});
    return service;
}

Expected<GlobalUniquePtr<ICursorService>> NativeWindow::createCursorService(){
    return CreateCursorService(m_arena, m_surface);
}

Expected<GlobalUniquePtr<IAccessibilityService>> NativeWindow::createAccessibilityService(){
    return CreateAccessibilityService(m_arena, m_surface);
}

void NativeWindow::cleanup()noexcept{
    const HWND hwnd = m_surface.hwnd();
    const ATOM windowClass = m_windowClass;
    m_surface.setHwnd(nullptr);
    m_windowClass = 0u;
    m_surface.setActive(false);
    m_mouseLeaveTracked = false;
    m_activeGamepadPoller = nullptr;

    const b8 windowFailed = hwnd && !DestroyWindow(hwnd);
    const DWORD windowError = windowFailed ? GetLastError() : ERROR_SUCCESS;
    const b8 classFailed = windowClass && !UnregisterClass(MAKEINTATOM(windowClass), m_surface.instance());
    const DWORD classError = classFailed ? GetLastError() : ERROR_SUCCESS;

    if(windowFailed){
        const DiagnosticEventText message = MakeDiagnosticEventText("Frame window destruction failed; native_domain=Win32 native_code={}", windowError);
        CaptureDiagnosticEvent(DiagnosticEventRecord{ .event = DiagnosticEventName::s_Warning, .category = WindowDetail::s_WindowLifecycleCategory, .message = message.view(), .file = __FILE__, .line = __LINE__, });
    }
    if(classFailed){
        const DiagnosticEventText message = MakeDiagnosticEventText("Frame window class release failed; native_domain=Win32 native_code={}", classError);
        CaptureDiagnosticEvent(DiagnosticEventRecord{ .event = DiagnosticEventName::s_Warning, .category = WindowDetail::s_WindowLifecycleCategory, .message = message.view(), .file = __FILE__, .line = __LINE__, });
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

