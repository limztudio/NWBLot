// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "text_input.h"
#include "text_input_service.h"

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include "win32/text_input_service.h"
#elif defined(FOUNDATION_PLATFORM_LINUX)
#include "linux/x11/text_input.h"
#if defined(NWB_WITH_WAYLAND)
#include "linux/wayland/text_input.h"
#endif
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_text_input_factory{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class UnsupportedTextInputService final : public QueuedTextInputService{
public:
    using QueuedTextInputService::QueuedTextInputService;


public:
    [[nodiscard]] virtual TextInputCapabilities capabilities()const noexcept override{ return {}; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GlobalUniquePtr<ITextInputService>> CreateTextInputService(Alloc::GlobalArena& arena, [[maybe_unused]] void* const nativeWindowHandle){
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(nativeWindowHandle){
        auto service = MakeGlobalUnique<Win32TextInputService>(arena, arena, MakeNotNull(nativeWindowHandle));
        if(!service)
            return MakeUnexpected(Failure{});
        return service;
    }
#endif
    auto service = MakeGlobalUnique<__hidden_text_input_factory::UnsupportedTextInputService>(arena, arena);
    if(!service)
        return MakeUnexpected(Failure{});
    return service;
}

Expected<GlobalUniquePtr<ITextInputService>> CreateTextInputService(Alloc::GlobalArena& arena, const TextInputNativeTarget& target){
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(target.kind == TextInputNativeTarget::Kind::Win32)
        return CreateTextInputService(arena, target.nativeHandle);
#elif defined(FOUNDATION_PLATFORM_LINUX)
    if(target.kind == TextInputNativeTarget::Kind::X11 && target.display && target.window){
        return CreateX11TextInputService(arena, *static_cast<_XDisplay*>(target.display), target.window);
    }
#if defined(NWB_WITH_WAYLAND)
    if(target.kind == TextInputNativeTarget::Kind::Wayland && target.display && target.nativeHandle){
        return CreateWaylandTextInputService(arena, *static_cast<wl_display*>(target.display), *static_cast<wl_surface*>(target.nativeHandle));
    }
#endif
#endif
    auto service = MakeGlobalUnique<__hidden_text_input_factory::UnsupportedTextInputService>(arena, arena);
    if(!service)
        return MakeUnexpected(Failure{});
    return service;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

