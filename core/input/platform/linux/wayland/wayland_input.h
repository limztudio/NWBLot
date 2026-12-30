// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "wayland_pointer.h"

#include <core/input/module.h>
#include <core/input/text/text_input.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_LINUX) && defined(NWB_WITH_WAYLAND)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <global/timer.h>

#pragma push_macro("interface")
#undef interface
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace InputDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class WaylandSeatInput{
private:
    static constexpr i32 s_DefaultKeyRepeatRate = 25;
    static constexpr i32 s_DefaultKeyRepeatDelayMs = 600;


private:
    static void OnSeatCapabilities(void* data, wl_seat* seat, u32 capabilities);
    static void OnSeatName(void* data, wl_seat* seat, const char* name)noexcept;
    static void OnKeyboardKeymap(void* data, wl_keyboard* keyboard, u32 format, i32 fd, u32 size);
    static void OnKeyboardEnter(void* data, wl_keyboard* keyboard, u32 serial, wl_surface* surface, wl_array* keys);
    static void OnKeyboardLeave(void* data, wl_keyboard* keyboard, u32 serial, wl_surface* surface);
    static void OnKeyboardKey(void* data, wl_keyboard* keyboard, u32 serial, u32 time, u32 key, u32 state);
    static void OnKeyboardModifiers(void* data, wl_keyboard* keyboard, u32 serial, u32 depressed, u32 latched, u32 locked, u32 group)noexcept;
    static void OnKeyboardRepeatInfo(void* data, wl_keyboard* keyboard, i32 rate, i32 delay)noexcept;


public:
    explicit WaylandSeatInput(InputDispatcher& input, WaylandSeatObserver observer = {})noexcept
        : m_input(input)
        , m_observer(observer)
        , m_pointerInput(input, m_observer, m_seatVersion, m_bufferScale, m_inputSerial, m_xkbState)
    {}
    ~WaylandSeatInput()noexcept;


public:
    [[nodiscard]] b8 createKeymapContext()noexcept;
    void bindSeat(wl_registry& registry, u32 name, u32 version);
    void removeSeat(u32 name);
    void observeSurface(wl_surface* surface, i32 bufferScale)noexcept;
    void attachTextInput(ITextInputService* textInput);
    void stopKeyRepeat()noexcept;
    [[nodiscard]] i32 pollTimeoutForKeyRepeat(i32 timeoutMs)const noexcept;
    void processKeyRepeat();
    void destroy()noexcept;

    [[nodiscard]] wl_seat* seat()const noexcept{ return m_seat; }
    [[nodiscard]] u32 seatGlobalName()const noexcept{ return m_seatGlobalName; }
    [[nodiscard]] b8 keyboardFocused()const noexcept{ return m_keyboardFocused; }
    [[nodiscard]] u32 inputSerial()const noexcept{ return m_inputSerial; }


private:
    void clearKeyboardFocus(b8 destroyKeyboardDevice);
    void dispatchTextInput(u32 keycode, i32 scancode, i32 mods);
    void destroyKeyboard()noexcept;


private:
    InputDispatcher& m_input;
    WaylandSeatObserver m_observer;
    ITextInputService* m_textInput = nullptr;

    wl_seat* m_seat = nullptr;
    wl_keyboard* m_keyboard = nullptr;
    wl_surface* m_surface = nullptr;
    xkb_context* m_xkbContext = nullptr;
    xkb_keymap* m_xkbKeymap = nullptr;
    xkb_state* m_xkbState = nullptr;

    Timer m_nextRepeatTime = {};

    i32 m_bufferScale = 1;
    i32 m_repeatRate = s_DefaultKeyRepeatRate;
    i32 m_repeatDelayMs = s_DefaultKeyRepeatDelayMs;
    i32 m_repeatKey = Key::Unknown;
    i32 m_repeatScancode = 0;
    u32 m_seatVersion = 0u;
    u32 m_seatGlobalName = 0u;
    u32 m_inputSerial = 0u;
    u32 m_repeatKeycode = 0u;

    b8 m_keyboardFocused = false;
    b8 m_repeatPending = false;

    WaylandPointerInput m_pointerInput;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

