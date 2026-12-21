// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/general.h>
#include <core/os/window/surface.h>

#include <global/expected.h>
#include <global/optional.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class InputDispatcher;
interface IAccessibilityService;
interface IClipboardService;
interface ICursorService;
interface ITextInputService;

#if defined(FOUNDATION_PLATFORM_WINDOWS)
namespace InputDetail{
    class Win32GamepadPoller;
};
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct WindowHost{
    void* userData = nullptr;
    InputDispatcher* input = nullptr;
    IClipboardService* clipboard = nullptr;
    ITextInputService* textInput = nullptr;
    ICursorService* cursor = nullptr;
    IAccessibilityService* accessibility = nullptr;
    TStringView (*windowTitle)(void* userData)noexcept = nullptr;
    b8 (*quitRequested)(void* userData)noexcept = nullptr;
    b8 (*shouldRenderUnfocused)(void* userData)noexcept = nullptr;
    Optional<TStringView> (*syncWindowState)(void* userData, u32 width, u32 height, b8 visible, b8 focused) = nullptr;
    b8 (*onTick)(void* userData, f32 delta) = nullptr;
};


class NativeWindow final : NoCopy{
private:
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    using NativeSurface = Win32WindowSurface;
#elif defined(FOUNDATION_PLATFORM_LINUX)
    using NativeSurface = LinuxWindowSurface;
#else
    using NativeSurface = WindowSurfaceData;
#endif


public:
    NativeWindow(Alloc::GlobalArena& arena, void* nativeInstance, u16 width, u16 height, WindowHost host)noexcept;
    ~NativeWindow()noexcept;


public:
    [[nodiscard]] b8 init();
    [[nodiscard]] b8 show();
    [[nodiscard]] b8 runLoop();
    void cleanup()noexcept;

    void attachServices(IClipboardService* clipboard, ITextInputService* textInput, ICursorService* cursor, IAccessibilityService* accessibility);
    void detachServices()noexcept;

    [[nodiscard]] Expected<GlobalUniquePtr<IClipboardService>> createClipboardService();
    [[nodiscard]] Expected<GlobalUniquePtr<ITextInputService>> createTextInputService();
    [[nodiscard]] Expected<GlobalUniquePtr<ICursorService>> createCursorService();
    [[nodiscard]] Expected<GlobalUniquePtr<IAccessibilityService>> createAccessibilityService();

    [[nodiscard]] inline WindowSurfaceData& surface()noexcept{ return m_surface; }

    [[nodiscard]] inline const WindowSurfaceData& surface()const noexcept{ return m_surface; }

    template<typename T>
    [[nodiscard]] inline T& surface()noexcept{ return static_cast<T&>(m_surface); }

    template<typename T>
    [[nodiscard]] inline const T& surface()const noexcept{ return static_cast<const T&>(m_surface); }

    [[nodiscard]] inline Alloc::GlobalArena& arena()noexcept{ return m_arena; }

    [[nodiscard]] inline const Alloc::GlobalArena& arena()const noexcept{ return m_arena; }

    [[nodiscard]] inline WindowHost& host()noexcept{ return m_host; }

    [[nodiscard]] inline const WindowHost& host()const noexcept{ return m_host; }

#if defined(FOUNDATION_PLATFORM_WINDOWS)
    [[nodiscard]] inline ATOM windowClass()const noexcept{ return m_windowClass; }
    inline void setWindowClass(ATOM value)noexcept{ m_windowClass = value; }
    [[nodiscard]] inline b8& mouseLeaveTracked()noexcept{ return m_mouseLeaveTracked; }
    [[nodiscard]] inline InputDetail::Win32GamepadPoller* activeGamepadPoller()const noexcept{ return m_activeGamepadPoller; }
    inline void setActiveGamepadPoller(InputDetail::Win32GamepadPoller* value)noexcept{ m_activeGamepadPoller = value; }
#elif defined(FOUNDATION_PLATFORM_LINUX)
    [[nodiscard]] inline void*& backendState()noexcept{ return m_backendState; }
    [[nodiscard]] inline void* const& backendState()const noexcept{ return m_backendState; }
#endif


private:
    Alloc::GlobalArena& m_arena;
    WindowHost m_host;
    NativeSurface m_surface;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    ATOM m_windowClass = 0u;
    b8 m_mouseLeaveTracked = false;
    InputDetail::Win32GamepadPoller* m_activeGamepadPoller = nullptr;
#elif defined(FOUNDATION_PLATFORM_LINUX)
    void* m_backendState = nullptr;
#endif
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
