// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "wayland_input.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_LINUX) && defined(NWB_WITH_WAYLAND)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/input/platform/input_helpers.h>

#include <core/common/log.h>
#include <core/input/text/linux/wayland/text_input.h>

#include <global/diagnostics.h>
#include <global/simd/vector_arithmetic.h>
#include <global/simd/vector_rounding.h>

#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>
#pragma push_macro("interface")
#undef interface
#include <xkbcommon/xkbcommon-keysyms.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_frame_linux_wayland_input{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr u32 s_EvdevToXkbKeycodeOffset = 8u;
static constexpr i32 s_MinKeyRepeatStepMs = 1;
static constexpr u32 s_WaylandSeatBindVersion = 5u;
static constexpr u32 s_WaylandSeatReleaseVersion = 5u;
static constexpr StringView s_KeymapLifecycleCategory = "frame_keymap_lifecycle";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_DECLARE_LINUX_KEY_SYMBOLS(WaylandKeySymbols, xkb_keysym_t, XKB_KEY);

static void ReleaseKeymapResources(const i32 fd, const u32 size, void* const map)noexcept{
    const b8 unmapFailed = map && munmap(map, size) != 0;
    const i32 unmapError = unmapFailed ? errno : 0;
    const b8 closeFailed = close(fd) != 0;
    const i32 closeError = closeFailed ? errno : 0;
    if(unmapFailed){
        const DiagnosticEventText message = MakeDiagnosticEventText("Frame Wayland keymap unmap failed; native_domain=POSIX native_code={}", unmapError);
        CaptureDiagnosticEvent(DiagnosticEventRecord{ .event = DiagnosticEventName::s_Warning, .category = s_KeymapLifecycleCategory, .message = message.view(), .file = __FILE__, .line = __LINE__, });
    }
    if(closeFailed){
        const DiagnosticEventText message = MakeDiagnosticEventText("Frame Wayland keymap descriptor release failed; native_domain=POSIX native_code={}", closeError);
        CaptureDiagnosticEvent(DiagnosticEventRecord{ .event = DiagnosticEventName::s_Warning, .category = s_KeymapLifecycleCategory, .message = message.view(), .file = __FILE__, .line = __LINE__, });
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace InputDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void WaylandSeatInput::OnSeatCapabilities(void* data, wl_seat* seat, u32 capabilities){
    static const wl_keyboard_listener s_KeyboardListener = { &OnKeyboardKeymap, &OnKeyboardEnter, &OnKeyboardLeave, &OnKeyboardKey, &OnKeyboardModifiers, &OnKeyboardRepeatInfo, };

    auto& seatInput = *MakeNotNull(static_cast<WaylandSeatInput*>(data));

    if((capabilities & WL_SEAT_CAPABILITY_POINTER) != 0u){
        if(!seatInput.m_pointerInput.acquire(*seat))
            return;
    }
    else{
        if(seatInput.m_pointerInput.hasPointer()){
            seatInput.m_input.pointerCaptureLost();
            seatInput.m_input.pointerLeave();
        }
        seatInput.m_pointerInput.destroy();
    }

    if((capabilities & WL_SEAT_CAPABILITY_KEYBOARD) != 0u){
        if(!seatInput.m_keyboard){
            seatInput.m_keyboard = wl_seat_get_keyboard(seat);
            if(!seatInput.m_keyboard || wl_keyboard_add_listener(seatInput.m_keyboard, &s_KeyboardListener, &seatInput) != 0){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland keyboard listener registration failed"));
                return;
            }
        }
    }
    else{
        seatInput.clearKeyboardFocus(true);
    }
}

void WaylandSeatInput::OnSeatName([[maybe_unused]] void* data, [[maybe_unused]] wl_seat* seat, [[maybe_unused]] const char* name)noexcept{}

void WaylandSeatInput::OnKeyboardKeymap(void* data, [[maybe_unused]] wl_keyboard* keyboard, u32 format, i32 fd, u32 size){
    using namespace __hidden_frame_linux_wayland_input;

    auto& seatInput = *MakeNotNull(static_cast<WaylandSeatInput*>(data));

    if(format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1){
        ReleaseKeymapResources(fd, 0u, nullptr);
        return;
    }

    char* map = static_cast<char*>(mmap(nullptr, size, PROT_READ, MAP_PRIVATE, fd, 0));
    if(map == MAP_FAILED){
        const i32 nativeError = errno;
        ReleaseKeymapResources(fd, 0u, nullptr);
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland keymap mmap failed; native_domain=POSIX native_code={}"), nativeError);
        return;
    }

    xkb_keymap* keymap = xkb_keymap_new_from_string(seatInput.m_xkbContext, map, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    ReleaseKeymapResources(fd, size, map);

    if(!keymap){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland keymap creation failed"));
        return;
    }

    xkb_state* state = xkb_state_new(keymap);
    if(!state){
        xkb_keymap_unref(keymap);
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland keyboard state creation failed"));
        return;
    }

    if(seatInput.m_xkbState)
        xkb_state_unref(seatInput.m_xkbState);
    if(seatInput.m_xkbKeymap)
        xkb_keymap_unref(seatInput.m_xkbKeymap);

    seatInput.m_xkbKeymap = keymap;
    seatInput.m_xkbState = state;
}

void WaylandSeatInput::OnKeyboardEnter(void* data, [[maybe_unused]] wl_keyboard* keyboard, [[maybe_unused]] u32 serial, wl_surface* surface, [[maybe_unused]] wl_array* keys){
    auto& seatInput = *MakeNotNull(static_cast<WaylandSeatInput*>(data));
    if(surface != seatInput.m_surface)
        return;
    seatInput.m_keyboardFocused = true;
    if(seatInput.m_textInput){
        if(!SetWaylandTextInputKeyboardFocus(*seatInput.m_textInput, true))
            FOUNDATION_FATAL_ASSERT(false);
    }
    if(seatInput.m_observer.onKeyboardFocusChanged)
        seatInput.m_observer.onKeyboardFocusChanged(seatInput.m_observer.userData, true);
    if(seatInput.m_observer.onWindowActiveChanged)
        seatInput.m_observer.onWindowActiveChanged(seatInput.m_observer.userData, true);
    seatInput.m_input.windowFocusUpdate(true);
}

void WaylandSeatInput::OnKeyboardLeave(void* data, [[maybe_unused]] wl_keyboard* keyboard, [[maybe_unused]] u32 serial, wl_surface* surface){
    auto& seatInput = *MakeNotNull(static_cast<WaylandSeatInput*>(data));
    if(surface != seatInput.m_surface)
        return;
    seatInput.clearKeyboardFocus(false);
}

void WaylandSeatInput::OnKeyboardKey(void* data, [[maybe_unused]] wl_keyboard* keyboard, u32 serial, [[maybe_unused]] u32 time, u32 key, u32 state){
    using namespace __hidden_frame_linux_wayland_input;

    auto& seatInput = *MakeNotNull(static_cast<WaylandSeatInput*>(data));
    seatInput.m_inputSerial = serial;
    if(seatInput.m_observer.onInputSerial)
        seatInput.m_observer.onInputSerial(seatInput.m_observer.userData, serial);
    if(!seatInput.m_xkbState)
        return;

    const u32 keycode = key + s_EvdevToXkbKeycodeOffset;
    const xkb_keysym_t keySym = xkb_state_key_get_one_sym(seatInput.m_xkbState, keycode);
    const i32 translatedKey = InputDetail::TranslateLinuxKeySymbol<WaylandKeySymbols>(keySym);

    if(state == WL_KEYBOARD_KEY_STATE_PRESSED){
        xkb_state_update_key(seatInput.m_xkbState, keycode, XKB_KEY_DOWN);

        const i32 mods = GetWaylandKeyboardModifiers(seatInput.m_xkbState);
        seatInput.m_input.keyboardUpdate(translatedKey, static_cast<i32>(key), InputAction::Press, mods);
        seatInput.dispatchTextInput(keycode, static_cast<i32>(key), mods);

        if(seatInput.m_repeatRate > 0 && seatInput.m_xkbKeymap && xkb_keymap_key_repeats(seatInput.m_xkbKeymap, keycode) > 0){
            seatInput.m_repeatPending = true;
            seatInput.m_repeatKeycode = keycode;
            seatInput.m_repeatKey = translatedKey;
            seatInput.m_repeatScancode = static_cast<i32>(key);
            seatInput.m_nextRepeatTime = TimerAddMS(TimerNow(), seatInput.m_repeatDelayMs);
        }
    }
    else{
        xkb_state_update_key(seatInput.m_xkbState, keycode, XKB_KEY_UP);

        const i32 mods = GetWaylandKeyboardModifiers(seatInput.m_xkbState);
        seatInput.m_input.keyboardUpdate(translatedKey, static_cast<i32>(key), InputAction::Release, mods);

        if(seatInput.m_repeatPending && seatInput.m_repeatKeycode == keycode)
            seatInput.stopKeyRepeat();
    }
}

void WaylandSeatInput::OnKeyboardModifiers(void* data, [[maybe_unused]] wl_keyboard* keyboard, [[maybe_unused]] u32 serial, u32 depressed, u32 latched, u32 locked, u32 group)noexcept{
    auto& seatInput = *MakeNotNull(static_cast<WaylandSeatInput*>(data));
    if(seatInput.m_xkbState)
        xkb_state_update_mask(seatInput.m_xkbState, depressed, latched, locked, 0, 0, group);
}

void WaylandSeatInput::OnKeyboardRepeatInfo(void* data, [[maybe_unused]] wl_keyboard* keyboard, i32 rate, i32 delay)noexcept{
    auto& seatInput = *MakeNotNull(static_cast<WaylandSeatInput*>(data));
    seatInput.m_repeatRate = rate;
    seatInput.m_repeatDelayMs = delay;

    if(rate <= 0)
        seatInput.stopKeyRepeat();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


WaylandSeatInput::~WaylandSeatInput()noexcept{
    if(m_xkbState)
        xkb_state_unref(m_xkbState);
    if(m_xkbKeymap)
        xkb_keymap_unref(m_xkbKeymap);
    if(m_xkbContext)
        xkb_context_unref(m_xkbContext);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 WaylandSeatInput::createKeymapContext()noexcept{
    m_xkbContext = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    return m_xkbContext != nullptr;
}

void WaylandSeatInput::bindSeat(wl_registry& registry, const u32 name, const u32 version){
    using namespace __hidden_frame_linux_wayland_input;

    static const wl_seat_listener s_SeatListener = { &OnSeatCapabilities, &OnSeatName, };

    if(m_seat)
        return;

    const u32 bindVersion = version < s_WaylandSeatBindVersion ? version : s_WaylandSeatBindVersion;
    m_seat = static_cast<wl_seat*>(wl_registry_bind(&registry, name, &wl_seat_interface, bindVersion));
    if(!m_seat){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Frame Wayland seat acquisition failed"));
        return;
    }
    m_seatVersion = bindVersion;
    m_seatGlobalName = name;
    if(wl_seat_add_listener(m_seat, &s_SeatListener, this) != 0)
        FOUNDATION_FATAL_ASSERT(false);
    if(m_observer.onSeatChanged)
        m_observer.onSeatChanged(m_observer.userData, m_seat, name);
    if(m_textInput)
        AttachWaylandTextInputSeat(*m_textInput, m_seat, name);
}

void WaylandSeatInput::removeSeat(const u32 name){
    using namespace __hidden_frame_linux_wayland_input;

    if(name != m_seatGlobalName)
        return;
    m_keyboardFocused = false;
    m_inputSerial = 0u;
    if(m_textInput){
        if(!SetWaylandTextInputKeyboardFocus(*m_textInput, false))
            FOUNDATION_FATAL_ASSERT(false);
        AttachWaylandTextInputSeat(*m_textInput, nullptr, 0u);
    }
    m_input.windowFocusUpdate(false);
    if(m_observer.onSeatChanged)
        m_observer.onSeatChanged(m_observer.userData, nullptr, 0u);
    m_input.pointerCaptureLost();
    m_input.pointerLeave();
    destroyKeyboard();
    m_pointerInput.destroy();
    if(m_seatVersion >= s_WaylandSeatReleaseVersion)
        wl_seat_release(m_seat);
    else
        wl_seat_destroy(m_seat);
    m_seat = nullptr;
    m_seatGlobalName = 0u;
    m_seatVersion = 0u;
    if(m_observer.onWindowActiveChanged)
        m_observer.onWindowActiveChanged(m_observer.userData, false);
}

void WaylandSeatInput::observeSurface(wl_surface* const surface, const i32 bufferScale)noexcept{
    m_surface = surface;
    m_bufferScale = bufferScale;
}

void WaylandSeatInput::attachTextInput(ITextInputService* const textInput){
    m_textInput = textInput;
    if(!m_textInput)
        return;
    AttachWaylandTextInputSeat(*m_textInput, m_seat, m_seatGlobalName);
    SetWaylandTextInputBufferScale(*m_textInput, m_bufferScale);
    if(!SetWaylandTextInputKeyboardFocus(*m_textInput, m_keyboardFocused))
        FOUNDATION_FATAL_ASSERT(false);
}

void WaylandSeatInput::stopKeyRepeat()noexcept{
    m_repeatPending = false;
    m_repeatKeycode = 0;
    m_repeatKey = Key::Unknown;
    m_repeatScancode = 0;
}

i32 WaylandSeatInput::pollTimeoutForKeyRepeat(const i32 timeoutMs)const noexcept{
    using namespace __hidden_frame_linux_wayland_input;

    if(!m_repeatPending || timeoutMs <= 0)
        return timeoutMs;

    const f64 secondsUntilRepeat = DurationInSeconds<f64>(m_nextRepeatTime, TimerNow());
    const i32 repeatTimeoutMs = secondsUntilRepeat <= 0.0 ? 0 : static_cast<i32>(VectorDoubleGetX(VectorDoubleCeiling(VectorDoubleMultiply(VectorDoubleReplicate(secondsUntilRepeat), VectorDoubleReplicate(static_cast<f64>(s_MillisecondsInSecond))))));
    return timeoutMs < repeatTimeoutMs ? timeoutMs : repeatTimeoutMs;
}

void WaylandSeatInput::processKeyRepeat(){
    using namespace __hidden_frame_linux_wayland_input;

    if(!m_repeatPending || !m_xkbState)
        return;

    const Timer now = TimerNow();
    if(now < m_nextRepeatTime)
        return;

    const i32 candidateStepMs = m_repeatRate > 0 ? (static_cast<i32>(s_MillisecondsInSecond) / m_repeatRate) : 0;
    const i32 stepMs = m_repeatRate > 0 ? (candidateStepMs > 0 ? candidateStepMs : s_MinKeyRepeatStepMs) : 0;
    do{
        const i32 mods = GetWaylandKeyboardModifiers(m_xkbState);
        m_input.keyboardUpdate(m_repeatKey, m_repeatScancode, InputAction::Repeat, mods);
        dispatchTextInput(m_repeatKeycode, m_repeatScancode, mods);

        if(stepMs <= 0){
            stopKeyRepeat();
            break;
        }

        m_nextRepeatTime = TimerAddMS(m_nextRepeatTime, stepMs);
    } while(m_repeatPending && m_nextRepeatTime <= now);
}

void WaylandSeatInput::destroy()noexcept{
    destroyKeyboard();
    m_pointerInput.destroy();

    if(m_seat){
        wl_seat_destroy(m_seat);
        m_seat = nullptr;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


i32 GetWaylandKeyboardModifiers(xkb_state* const state)noexcept{
    if(!state)
        return 0;

    i32 mods = 0;

    if(xkb_state_mod_name_is_active(state, XKB_MOD_NAME_SHIFT, XKB_STATE_MODS_EFFECTIVE) > 0)
        mods |= InputModifier::Shift;
    if(xkb_state_mod_name_is_active(state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0)
        mods |= InputModifier::Control;
    if(xkb_state_mod_name_is_active(state, XKB_MOD_NAME_ALT, XKB_STATE_MODS_EFFECTIVE) > 0)
        mods |= InputModifier::Alt;
    if(xkb_state_mod_name_is_active(state, XKB_MOD_NAME_LOGO, XKB_STATE_MODS_EFFECTIVE) > 0)
        mods |= InputModifier::Super;
    if(xkb_state_mod_name_is_active(state, XKB_MOD_NAME_CAPS, XKB_STATE_MODS_LOCKED) > 0)
        mods |= InputModifier::CapsLock;
    if(xkb_state_mod_name_is_active(state, XKB_MOD_NAME_NUM, XKB_STATE_MODS_LOCKED) > 0)
        mods |= InputModifier::NumLock;

    return mods;
}

void WaylandSeatInput::clearKeyboardFocus(const b8 destroyKeyboardDevice){
    m_keyboardFocused = false;
    m_inputSerial = 0u;
    if(m_textInput){
        if(!SetWaylandTextInputKeyboardFocus(*m_textInput, false))
            FOUNDATION_FATAL_ASSERT(false);
    }
    if(m_observer.onKeyboardFocusChanged)
        m_observer.onKeyboardFocusChanged(m_observer.userData, false);
    if(destroyKeyboardDevice)
        destroyKeyboard();
    else
        stopKeyRepeat();
    if(m_observer.onWindowActiveChanged)
        m_observer.onWindowActiveChanged(m_observer.userData, false);
    m_input.windowFocusUpdate(false);
}

void WaylandSeatInput::dispatchTextInput(const u32 keycode, const i32 scancode, const i32 mods){
    using namespace __hidden_frame_linux_wayland_input;

    if(m_input.keyboardTextBlocked(scancode) || !m_xkbState)
        return;

    const u32 unicode = xkb_state_key_get_utf32(m_xkbState, keycode);
    if(unicode < s_UnicodeSpace || unicode == s_UnicodeDelete)
        return;

    if(m_textInput){
        if(DispatchWaylandDirectTextInput(*m_textInput, unicode))
            return;
    }
    m_input.keyboardCharInput(unicode, mods);
}

void WaylandSeatInput::destroyKeyboard()noexcept{
    if(m_keyboard){
        wl_keyboard_destroy(m_keyboard);
        m_keyboard = nullptr;
    }

    if(m_xkbState){
        xkb_state_unref(m_xkbState);
        m_xkbState = nullptr;
    }
    if(m_xkbKeymap){
        xkb_keymap_unref(m_xkbKeymap);
        m_xkbKeymap = nullptr;
    }

    stopKeyRepeat();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

