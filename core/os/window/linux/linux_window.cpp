// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "linux_window_backend.h"

#include <core/alloc/scratch.h>
#include <core/common/log.h>
#include <core/input/text/text_input.h>
#include <core/os/accessibility/accessibility.h>
#include <core/os/clipboard/clipboard.h>
#include <core/os/cursor/cursor.h>

#include <global/environment.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_LINUX)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace WindowDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_LinuxEnvironmentArena("core/os/window/linux_environment");
inline constexpr StringView s_X11BackendName = "X11";
inline constexpr StringView s_WaylandBackendName = "Wayland";
inline constexpr StringView s_NoneBackendName = "None";
inline constexpr StringView s_LinuxBackendEnvName = "NWB_LINUX_BACKEND";
inline constexpr StringView s_X11BackendRequest = "x11";
inline constexpr StringView s_WaylandBackendRequest = "wayland";
inline constexpr StringView s_XdgSessionTypeEnvName = "XDG_SESSION_TYPE";
inline constexpr StringView s_WaylandDisplayEnvName = "WAYLAND_DISPLAY";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static StringView BackendName(LinuxWindowBackend::Enum backend)noexcept{
    switch(backend){
    case LinuxWindowBackend::X11: return s_X11BackendName;
    case LinuxWindowBackend::Wayland: return s_WaylandBackendName;
    case LinuxWindowBackend::None:
    default:
        return s_NoneBackendName;
    }
}


inline constexpr usize s_LinuxBackendOrderCapacity = 2u;

struct LinuxBackendOrder final{
    Array<LinuxWindowBackend::Enum, s_LinuxBackendOrderCapacity> backends = {};
    usize count = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static void AppendBackend(LinuxBackendOrder& inOutOrder, const LinuxWindowBackend::Enum backend)noexcept{
    FOUNDATION_ASSERT(inOutOrder.count < LengthOf(inOutOrder.backends));
    inOutOrder.backends[inOutOrder.count] = backend;
    ++inOutOrder.count;
}

static Expected<LinuxBackendOrder> BuildBackendOrder(Alloc::ScratchArena& scratchArena){
    LinuxBackendOrder order;

    const auto requestedBackend = ReadEnvironmentVariable(scratchArena, s_LinuxBackendEnvName);
    if(!requestedBackend){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Window: Failed to read Linux backend environment: {}"), ConvertString(requestedBackend.error().message()));
        return MakeUnexpected(Failure{});
    }
    if(*requestedBackend){
        if(**requestedBackend == s_X11BackendRequest){
            AppendBackend(order, LinuxWindowBackend::X11);
#if defined(NWB_WITH_WAYLAND)
            AppendBackend(order, LinuxWindowBackend::Wayland);
#endif
            return order;
        }

#if defined(NWB_WITH_WAYLAND)
        if(**requestedBackend == s_WaylandBackendRequest){
            AppendBackend(order, LinuxWindowBackend::Wayland);
            AppendBackend(order, LinuxWindowBackend::X11);
            return order;
        }
#endif

        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Window: Unsupported NWB_LINUX_BACKEND='{}'."), ConvertString(**requestedBackend));
        return MakeUnexpected(Failure{});
    }

#if defined(NWB_WITH_WAYLAND)
    const auto sessionIsWayland = EnvironmentVariableEquals(scratchArena, s_XdgSessionTypeEnvName, s_WaylandBackendRequest);
    if(!sessionIsWayland){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Window: Failed to read session environment: {}"), ConvertString(sessionIsWayland.error().message()));
        return MakeUnexpected(Failure{});
    }
    b8 preferWayland = *sessionIsWayland;
    if(!preferWayland){
        const auto hasWaylandDisplay = HasEnvironmentValue(scratchArena, s_WaylandDisplayEnvName);
        if(!hasWaylandDisplay){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Window: Failed to read Wayland display environment: {}"), ConvertString(hasWaylandDisplay.error().message()));
            return MakeUnexpected(Failure{});
        }
        preferWayland = *hasWaylandDisplay;
    }
    if(preferWayland){
        AppendBackend(order, LinuxWindowBackend::Wayland);
        AppendBackend(order, LinuxWindowBackend::X11);
        return order;
    }
#endif

    AppendBackend(order, LinuxWindowBackend::X11);
#if defined(NWB_WITH_WAYLAND)
    AppendBackend(order, LinuxWindowBackend::Wayland);
#endif
    return order;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NativeWindow::NativeWindow(Alloc::GlobalArena& arena, [[maybe_unused]] void* nativeInstance, u16 width, u16 height, WindowHost host)noexcept
    : m_arena(arena)
    , m_host(host)
{
    m_surface.width() = width;
    m_surface.height() = height;
    m_surface.setActive(false);
    m_surface.setBackend(LinuxWindowBackend::None);
    m_surface.nativeDisplay() = nullptr;
    m_surface.nativeWindowHandle() = 0u;
    m_backendState = nullptr;
}

NativeWindow::~NativeWindow()noexcept{
    cleanup();
}

b8 NativeWindow::init(){
    Alloc::ScratchArena scratchArena(WindowDetail::s_LinuxEnvironmentArena);
    const auto backendOrder = WindowDetail::BuildBackendOrder(scratchArena);
    if(!backendOrder)
        return false;

    for(usize i = 0u; i < backendOrder->count; ++i){
        const LinuxWindowBackend::Enum backend = backendOrder->backends[i];
        b8 initialized = false;
        switch(backend){
        case LinuxWindowBackend::X11:
            initialized = WindowDetail::InitX11Window(*this);
            break;
#if defined(NWB_WITH_WAYLAND)
        case LinuxWindowBackend::Wayland:
            initialized = WindowDetail::InitWaylandWindow(*this);
            break;
#endif
        case LinuxWindowBackend::None:
        default:
            break;
        }
        if(initialized){
            m_surface.setBackend(backend);
            NWB_LOGGER_ESSENTIAL_INFO(FOUNDATION_TEXT("Frame: Using Linux {} backend."), ConvertString(WindowDetail::BackendName(backend)));
            return true;
        }

        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Frame: Failed to initialize Linux {} backend."), ConvertString(WindowDetail::BackendName(backend)));
    }

    NWB_LOGGER_FATAL(FOUNDATION_TEXT("Frame: Failed to initialize any Linux window backend."));
    return false;
}

b8 NativeWindow::show(){
    switch(m_surface.backend()){
    case LinuxWindowBackend::X11:
        WindowDetail::ShowX11Window(*this);
        return true;
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        return WindowDetail::ShowWaylandWindow(*this);
#endif
    case LinuxWindowBackend::None:
    default:
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: No Linux window backend has been initialized."));
        return false;
    }
}

b8 NativeWindow::runLoop(){
    switch(m_surface.backend()){
    case LinuxWindowBackend::X11:
        return WindowDetail::RunX11Window(*this);
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        return WindowDetail::RunWaylandWindow(*this);
#endif
    case LinuxWindowBackend::None:
    default:
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame: No Linux window backend is available for the main loop."));
        return false;
    }
}

void NativeWindow::attachServices(IClipboardService* clipboard, ITextInputService* textInput, ICursorService* cursor, IAccessibilityService* accessibility){
    m_host.clipboard = clipboard;
    m_host.textInput = textInput;
    m_host.cursor = cursor;
    m_host.accessibility = accessibility;

    switch(m_surface.backend()){
    case LinuxWindowBackend::X11:
        WindowDetail::AttachX11WindowServices(*this);
        break;
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        WindowDetail::AttachWaylandWindowServices(*this);
        break;
#endif
    case LinuxWindowBackend::None:
    default:
        break;
    }
}

void NativeWindow::detachServices()noexcept{
    switch(m_surface.backend()){
    case LinuxWindowBackend::X11:
        WindowDetail::DetachX11WindowServices(*this);
        break;
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        WindowDetail::DetachWaylandWindowServices(*this);
        break;
#endif
    case LinuxWindowBackend::None:
    default:
        break;
    }

    m_host.clipboard = nullptr;
    m_host.textInput = nullptr;
    m_host.cursor = nullptr;
    m_host.accessibility = nullptr;
}

Expected<GlobalUniquePtr<IClipboardService>> NativeWindow::createClipboardService(){
    return CreateClipboardService(m_arena, m_surface);
}

Expected<GlobalUniquePtr<ITextInputService>> NativeWindow::createTextInputService(){
    TextInputNativeTarget target;
    target.display = m_surface.nativeDisplay();
    switch(m_surface.backend()){
    case LinuxWindowBackend::X11:
        target.kind = TextInputNativeTarget::Kind::X11;
        target.window = m_surface.nativeWindowHandle();
        break;
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        target.kind = TextInputNativeTarget::Kind::Wayland;
        target.nativeHandle = reinterpret_cast<void*>(static_cast<usize>(m_surface.nativeWindowHandle()));
        break;
#endif
    case LinuxWindowBackend::None:
    default:
        return MakeUnexpected(Failure{});
    }

    auto service = CreateTextInputService(m_arena, target);
    if(service && m_surface.backend() == LinuxWindowBackend::X11 && !(*service)->setFocused(m_surface.isActive()))
        FOUNDATION_FATAL_ASSERT(false);
    return service;
}

Expected<GlobalUniquePtr<ICursorService>> NativeWindow::createCursorService(){
    return CreateCursorService(m_arena, m_surface);
}

Expected<GlobalUniquePtr<IAccessibilityService>> NativeWindow::createAccessibilityService(){
    return CreateAccessibilityService(m_arena, m_surface);
}

void NativeWindow::cleanup()noexcept{
    switch(m_surface.backend()){
    case LinuxWindowBackend::X11:
        WindowDetail::CleanupX11Window(*this);
        break;
#if defined(NWB_WITH_WAYLAND)
    case LinuxWindowBackend::Wayland:
        WindowDetail::CleanupWaylandWindow(*this);
        break;
#endif
    case LinuxWindowBackend::None:
    default:
        break;
    }

    m_surface.setActive(false);
    m_surface.setBackend(LinuxWindowBackend::None);
    m_surface.nativeDisplay() = nullptr;
    m_surface.nativeWindowHandle() = 0u;
    m_backendState = nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

