// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "clipboard.h"
#include "clipboard_service.h"

#include <core/os/window/surface.h>

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include "win32/clipboard_service.h"
#elif defined(FOUNDATION_PLATFORM_LINUX)
#include "linux/x11/clipboard.h"
#if defined(NWB_WITH_WAYLAND)
#include "linux/wayland/clipboard.h"
#endif
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_clipboard_factory{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class UnsupportedClipboardService final : public QueuedClipboardService{
public:
    using QueuedClipboardService::QueuedClipboardService;


public:
    [[nodiscard]] virtual ClipboardCapabilities capabilities(ClipboardChannel::Enum)const noexcept override{ return {}; }


protected:
    virtual void startNativeRequest(const ClipboardRequestToken token, const ClipboardOperation::Enum, const ClipboardChannel::Enum, const AStringView)noexcept override{
        if(!completeNativeRequest(token, ClipboardStatus::Unsupported))
            FOUNDATION_FATAL_ASSERT(false);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GlobalUniquePtr<IClipboardService>> CreateClipboardService(Alloc::GlobalArena& arena, [[maybe_unused]] void* const nativeWindowHandle){
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(nativeWindowHandle){
        auto service = MakeGlobalUnique<Win32ClipboardService>(arena, arena, MakeNotNull(nativeWindowHandle));
        if(!service)
            return MakeUnexpected(Failure{});
        return service;
    }
#endif
    auto service = MakeGlobalUnique<__hidden_clipboard_factory::UnsupportedClipboardService>(arena, arena);
    if(!service)
        return MakeUnexpected(Failure{});
    return service;
}

Expected<GlobalUniquePtr<IClipboardService>> CreateClipboardService(Alloc::GlobalArena& arena, const WindowSurfaceData& surface){
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    return CreateClipboardService(arena, static_cast<const Win32WindowSurface&>(surface).hwnd());
#elif defined(FOUNDATION_PLATFORM_LINUX)
    const auto& linuxSurface = static_cast<const LinuxWindowSurface&>(surface);
    switch(linuxSurface.backend()){
    case LinuxWindowBackend::X11:
        if(linuxSurface.nativeDisplay())
            return CreateX11ClipboardService(arena, *static_cast<_XDisplay*>(linuxSurface.nativeDisplay()));
        break;
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        if(linuxSurface.nativeDisplay())
            return CreateWaylandClipboardService(arena, *static_cast<wl_display*>(linuxSurface.nativeDisplay()));
        break;
#endif
    case LinuxWindowBackend::None:
    default:
        break;
    }
#endif
    auto service = MakeGlobalUnique<__hidden_clipboard_factory::UnsupportedClipboardService>(arena, arena);
    if(!service)
        return MakeUnexpected(Failure{});
    return service;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

