// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cursor.h"
#include "cursor_service.h"

#include <core/os/window/surface.h>

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include "win32/cursor_service.h"
#elif defined(FOUNDATION_PLATFORM_LINUX)
#include "linux/x11/cursor.h"
#if defined(NWB_WITH_WAYLAND)
#include "linux/wayland/cursor.h"
#endif
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_cursor_factory{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class UnsupportedCursorService final : public TrackedCursorService{
public:
    using TrackedCursorService::TrackedCursorService;


public:
    [[nodiscard]] virtual CursorCapabilities capabilities()const noexcept override{ return {}; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GlobalUniquePtr<ICursorService>> CreateCursorService(Alloc::GlobalArena& arena, [[maybe_unused]] void* const nativeWindowHandle){
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(nativeWindowHandle){
        auto service = MakeGlobalUnique<Win32CursorService>(arena, arena, MakeNotNull(nativeWindowHandle));
        if(!service)
            return MakeUnexpected(Failure{});
        return service;
    }
#endif
    auto service = MakeGlobalUnique<__hidden_cursor_factory::UnsupportedCursorService>(arena, arena);
    if(!service)
        return MakeUnexpected(Failure{});
    return service;
}

Expected<GlobalUniquePtr<ICursorService>> CreateCursorService(Alloc::GlobalArena& arena, const WindowSurfaceData& surface){
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return CreateCursorService(arena, static_cast<const Win32WindowSurface&>(surface).hwnd());
#elif defined(FOUNDATION_PLATFORM_LINUX)
    const auto& linuxSurface = static_cast<const LinuxWindowSurface&>(surface);
    switch(linuxSurface.backend()){
    case LinuxWindowBackend::X11:
        if(linuxSurface.nativeDisplay() && linuxSurface.nativeWindowHandle())
            return CreateX11CursorService(arena, *static_cast<_XDisplay*>(linuxSurface.nativeDisplay()), linuxSurface.nativeWindowHandle());
        break;
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        return CreateWaylandCursorService(arena);
#endif
    case LinuxWindowBackend::None:
    default:
        break;
    }
#endif
    auto service = MakeGlobalUnique<__hidden_cursor_factory::UnsupportedCursorService>(arena, arena);
    if(!service)
        return MakeUnexpected(Failure{});
    return service;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

