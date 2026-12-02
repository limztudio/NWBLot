// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "linux_platform.h"
#include "arena_names.h"

#include <core/common/log.h>
#include <core/alloc/scratch.h>

#include <global/environment.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_LINUX)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace FrameDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr StringView s_X11BackendName = "X11";
inline constexpr StringView s_WaylandBackendName = "Wayland";
inline constexpr StringView s_NoneBackendName = "None";
inline constexpr StringView s_LinuxBackendEnvName = "NWB_LINUX_BACKEND";
inline constexpr StringView s_X11BackendRequest = "x11";
inline constexpr StringView s_WaylandBackendRequest = "wayland";
inline constexpr StringView s_XdgSessionTypeEnvName = "XDG_SESSION_TYPE";
inline constexpr StringView s_WaylandDisplayEnvName = "WAYLAND_DISPLAY";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static StringView BackendName(Common::LinuxFrameBackend::Enum backend)noexcept{
    switch(backend){
    case Common::LinuxFrameBackend::X11: return s_X11BackendName;
    case Common::LinuxFrameBackend::Wayland: return s_WaylandBackendName;
    case Common::LinuxFrameBackend::None:
    default:
        return s_NoneBackendName;
    }
}


inline constexpr usize s_LinuxBackendOrderCapacity = 2u;

struct LinuxBackendOrder final{
    Array<Common::LinuxFrameBackend::Enum, s_LinuxBackendOrderCapacity> backends = {};
    usize count = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static void AppendBackend(LinuxBackendOrder& inOutOrder, const Common::LinuxFrameBackend::Enum backend)noexcept{
    FOUNDATION_ASSERT(inOutOrder.count < LengthOf(inOutOrder.backends));
    inOutOrder.backends[inOutOrder.count] = backend;
    ++inOutOrder.count;
}

static Expected<LinuxBackendOrder> BuildBackendOrder(Alloc::ScratchArena& scratchArena){
    LinuxBackendOrder order;

    const auto requestedBackend = ReadEnvironmentVariable(scratchArena, s_LinuxBackendEnvName);
    if(!requestedBackend){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: Failed to read Linux backend environment: {}"), ConvertString(requestedBackend.error().message()));
        return MakeUnexpected(Failure{});
    }
    if(*requestedBackend){
        if(**requestedBackend == s_X11BackendRequest){
            AppendBackend(order, Common::LinuxFrameBackend::X11);
#if defined(NWB_WITH_WAYLAND)
            AppendBackend(order, Common::LinuxFrameBackend::Wayland);
#endif
            return order;
        }

#if defined(NWB_WITH_WAYLAND)
        if(**requestedBackend == s_WaylandBackendRequest){
            AppendBackend(order, Common::LinuxFrameBackend::Wayland);
            AppendBackend(order, Common::LinuxFrameBackend::X11);
            return order;
        }
#endif

        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: Unsupported NWB_LINUX_BACKEND='{}'."), ConvertString(**requestedBackend));
        return MakeUnexpected(Failure{});
    }

#if defined(NWB_WITH_WAYLAND)
    const auto sessionIsWayland = EnvironmentVariableEquals(scratchArena, s_XdgSessionTypeEnvName, s_WaylandBackendRequest);
    if(!sessionIsWayland){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: Failed to read session environment: {}"), ConvertString(sessionIsWayland.error().message()));
        return MakeUnexpected(Failure{});
    }
    b8 preferWayland = *sessionIsWayland;
    if(!preferWayland){
        const auto hasWaylandDisplay = HasEnvironmentValue(scratchArena, s_WaylandDisplayEnvName);
        if(!hasWaylandDisplay){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: Failed to read Wayland display environment: {}"), ConvertString(hasWaylandDisplay.error().message()));
            return MakeUnexpected(Failure{});
        }
        preferWayland = *hasWaylandDisplay;
    }
    if(preferWayland){
        AppendBackend(order, Common::LinuxFrameBackend::Wayland);
        AppendBackend(order, Common::LinuxFrameBackend::X11);
        return order;
    }
#endif

    AppendBackend(order, Common::LinuxFrameBackend::X11);
#if defined(NWB_WITH_WAYLAND)
    AppendBackend(order, Common::LinuxFrameBackend::Wayland);
#endif
    return order;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 Frame::init(){
    auto& frameData = data<Common::LinuxFrame>();

    Alloc::ScratchArena scratchArena(FrameArenaScope::s_LinuxEnvironmentArena);
    const auto backendOrder = FrameDetail::BuildBackendOrder(scratchArena);
    if(!backendOrder)
        return false;

    for(usize i = 0u; i < backendOrder->count; ++i){
        const Common::LinuxFrameBackend::Enum backend = backendOrder->backends[i];
        b8 initialized = false;
        switch(backend){
        case Common::LinuxFrameBackend::X11:
            initialized = FrameDetail::InitX11Frame(*this);
            break;
#if defined(NWB_WITH_WAYLAND)
        case Common::LinuxFrameBackend::Wayland:
            initialized = FrameDetail::InitWaylandFrame(*this);
            break;
#endif
        case Common::LinuxFrameBackend::None:
        default:
            break;
        }
        if(initialized){
            frameData.setBackend(backend);
            NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Frame: Using Linux {} backend."), ConvertString(FrameDetail::BackendName(backend)));

            if(!startup())
                return false;

            return true;
        }

        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: Failed to initialize Linux {} backend."), ConvertString(FrameDetail::BackendName(backend)));
    }

    NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame: Failed to initialize any Linux window backend."));
    return false;
}

b8 Frame::showFrame(){
    switch(data<Common::LinuxFrame>().backend()){
    case Common::LinuxFrameBackend::X11:
        FrameDetail::ShowX11Frame(*this);
        return true;
#if defined(NWB_WITH_WAYLAND)
    case Common::LinuxFrameBackend::Wayland:
        return FrameDetail::ShowWaylandFrame(*this);
#endif
    case Common::LinuxFrameBackend::None:
    default:
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: No Linux window backend has been initialized."));
        return false;
    }
}

b8 Frame::mainLoop(){
    switch(data<Common::LinuxFrame>().backend()){
    case Common::LinuxFrameBackend::X11:
        return FrameDetail::RunX11Frame(*this);
#if defined(NWB_WITH_WAYLAND)
    case Common::LinuxFrameBackend::Wayland:
        return FrameDetail::RunWaylandFrame(*this);
#endif
    case Common::LinuxFrameBackend::None:
    default:
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: No Linux window backend is available for the main loop."));
        return false;
    }
}

Expected<GlobalUniquePtr<IClipboardService>> Frame::createPlatformClipboardService(){
    switch(data<Common::LinuxFrame>().backend()){
    case Common::LinuxFrameBackend::X11:
        return FrameDetail::CreateX11FrameClipboard(*this);
#if defined(NWB_WITH_WAYLAND)
    case Common::LinuxFrameBackend::Wayland:
        return FrameDetail::CreateWaylandFrameClipboard(*this);
#endif
    case Common::LinuxFrameBackend::None:
    default:
        return MakeUnexpected(Failure{});
    }
}

Expected<GlobalUniquePtr<ITextInputService>> Frame::createPlatformTextInputService(){
    switch(data<Common::LinuxFrame>().backend()){
    case Common::LinuxFrameBackend::X11:
        return FrameDetail::CreateX11FrameTextInput(*this);
#if defined(NWB_WITH_WAYLAND)
    case Common::LinuxFrameBackend::Wayland:
        return FrameDetail::CreateWaylandFrameTextInput(*this);
#endif
    case Common::LinuxFrameBackend::None:
    default:
        return MakeUnexpected(Failure{});
    }
}

Expected<GlobalUniquePtr<ICursorService>> Frame::createPlatformCursorService(){
    switch(data<Common::LinuxFrame>().backend()){
    case Common::LinuxFrameBackend::X11:
        return FrameDetail::CreateX11FrameCursor(*this);
#if defined(NWB_WITH_WAYLAND)
    case Common::LinuxFrameBackend::Wayland:
        return FrameDetail::CreateWaylandFrameCursor(*this);
#endif
    case Common::LinuxFrameBackend::None:
    default:
        return MakeUnexpected(Failure{});
    }
}

Expected<GlobalUniquePtr<IAccessibilityService>> Frame::createPlatformAccessibilityService(){
    switch(data<Common::LinuxFrame>().backend()){
    case Common::LinuxFrameBackend::X11:
        return FrameDetail::CreateX11FrameAccessibility(*this);
#if defined(NWB_WITH_WAYLAND)
    case Common::LinuxFrameBackend::Wayland:
        return FrameDetail::CreateWaylandFrameAccessibility(*this);
#endif
    case Common::LinuxFrameBackend::None:
    default:
        return MakeUnexpected(Failure{});
    }
}

void Frame::setupPlatform([[maybe_unused]] void* inst)noexcept{
    auto& frameData = data<Common::LinuxFrame>();
    frameData.setActive(false);
    frameData.setBackend(Common::LinuxFrameBackend::None);
    frameData.nativeDisplay() = nullptr;
    frameData.nativeWindowHandle() = 0;
    frameData.nativeState() = nullptr;
    frameData.nativeAuxValue() = 0;
}

void Frame::cleanupPlatform()noexcept{
    auto& frameData = data<Common::LinuxFrame>();
    switch(frameData.backend()){
    case Common::LinuxFrameBackend::X11:
        FrameDetail::CleanupX11Frame(*this);
        break;
#if defined(NWB_WITH_WAYLAND)
    case Common::LinuxFrameBackend::Wayland:
        FrameDetail::CleanupWaylandFrame(*this);
        break;
#endif
    case Common::LinuxFrameBackend::None:
    default:
        break;
    }

    frameData.setActive(false);
    frameData.setBackend(Common::LinuxFrameBackend::None);
    frameData.nativeDisplay() = nullptr;
    frameData.nativeWindowHandle() = 0;
    frameData.nativeState() = nullptr;
    frameData.nativeAuxValue() = 0;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

