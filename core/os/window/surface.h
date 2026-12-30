// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/global.h>

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include <windows.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct WindowSurfaceParam{
    u16 width = 0u;
    u16 height = 0u;
    b8 active = false;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    HINSTANCE instance = nullptr;
    HWND window = nullptr;
#elif defined(FOUNDATION_PLATFORM_LINUX)
    u8 backend = 0u;
    void* nativeDisplay = nullptr;
    u64 nativeWindowHandle = 0u;
#endif
};

class WindowSurfaceData{
public:
    inline WindowSurfaceParam& surfaceParam()noexcept{ return m_data; }

    inline const WindowSurfaceParam& surfaceParam()const noexcept{ return m_data; }


public:
    inline u16& width()noexcept{ return m_data.width; }

    inline const u16& width()const noexcept{ return m_data.width; }

    inline u16& height()noexcept{ return m_data.height; }

    inline const u16& height()const noexcept{ return m_data.height; }


protected:
    WindowSurfaceParam m_data{};
};

#if defined(FOUNDATION_PLATFORM_WINDOWS)
class Win32WindowSurface : public WindowSurfaceData{
public:
    inline b8 isActive()const noexcept{ return m_data.active; }

    inline void setActive(b8 value)noexcept{ m_data.active = value; }

    inline HINSTANCE instance()const noexcept{ return m_data.instance; }

    inline void setInstance(HINSTANCE value)noexcept{ m_data.instance = value; }

    inline HWND hwnd()const noexcept{ return m_data.window; }

    inline void setHwnd(HWND value)noexcept{ m_data.window = value; }
};
#elif defined(FOUNDATION_PLATFORM_LINUX)
namespace LinuxWindowBackend{
    static constexpr u8 s_LinuxWindowBackendNoneBase = 0;
    enum Enum : u8{
        None = s_LinuxWindowBackendNoneBase,
        X11,
        Wayland,
    };
};

class LinuxWindowSurface : public WindowSurfaceData{
public:
    inline b8 isActive()const noexcept{ return m_data.active; }

    inline void setActive(b8 value)noexcept{ m_data.active = value; }

    inline LinuxWindowBackend::Enum backend()const noexcept{ return static_cast<LinuxWindowBackend::Enum>(m_data.backend); }

    inline void setBackend(LinuxWindowBackend::Enum value)noexcept{ m_data.backend = static_cast<u8>(value); }

    inline void*& nativeDisplay()noexcept{ return m_data.nativeDisplay; }

    inline void* const& nativeDisplay()const noexcept{ return m_data.nativeDisplay; }

    inline u64& nativeWindowHandle()noexcept{ return m_data.nativeWindowHandle; }

    inline const u64& nativeWindowHandle()const noexcept{ return m_data.nativeWindowHandle; }
};
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

