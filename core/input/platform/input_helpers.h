// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/input/module.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace InputDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline i32 AdjustModifiersForKey(i32 key, i32 action, i32 mods)noexcept{
    switch(key){
    case Key::LeftShift:
    case Key::RightShift:
        return action == InputAction::Release ? (mods & ~InputModifier::Shift) : (mods | InputModifier::Shift);
    case Key::LeftControl:
    case Key::RightControl:
        return action == InputAction::Release ? (mods & ~InputModifier::Control) : (mods | InputModifier::Control);
    case Key::LeftAlt:
    case Key::RightAlt:
        return action == InputAction::Release ? (mods & ~InputModifier::Alt) : (mods | InputModifier::Alt);
    case Key::LeftSuper:
    case Key::RightSuper:
        return action == InputAction::Release ? (mods & ~InputModifier::Super) : (mods | InputModifier::Super);
    default:
        return mods;
    }
}

#define NWB_DECLARE_LINUX_KEY_SYMBOLS(StructName, ValueType, Prefix) \
struct StructName{ \
    using KeySymbolType = ValueType; \
    static constexpr KeySymbolType s_Key0 = Prefix##_0; \
    static constexpr KeySymbolType s_Key9 = Prefix##_9; \
    static constexpr KeySymbolType s_UppercaseA = Prefix##_A; \
    static constexpr KeySymbolType s_UppercaseZ = Prefix##_Z; \
    static constexpr KeySymbolType s_LowercaseA = Prefix##_a; \
    static constexpr KeySymbolType s_LowercaseZ = Prefix##_z; \
    static constexpr KeySymbolType s_F1 = Prefix##_F1; \
    static constexpr KeySymbolType s_F24 = Prefix##_F24; \
    static constexpr KeySymbolType s_KP0 = Prefix##_KP_0; \
    static constexpr KeySymbolType s_KP9 = Prefix##_KP_9; \
    static constexpr KeySymbolType s_ISOLeftTab = Prefix##_ISO_Left_Tab; \
    static constexpr KeySymbolType s_Grave = Prefix##_grave; \
    static constexpr KeySymbolType s_QuoteLeft = Prefix##_quoteleft; \
    static constexpr KeySymbolType s_Print = Prefix##_Print; \
    static constexpr KeySymbolType s_SysReq = Prefix##_Sys_Req; \
    static constexpr KeySymbolType s_AltL = Prefix##_Alt_L; \
    static constexpr KeySymbolType s_MetaL = Prefix##_Meta_L; \
    static constexpr KeySymbolType s_AltR = Prefix##_Alt_R; \
    static constexpr KeySymbolType s_MetaR = Prefix##_Meta_R; \
    static constexpr KeySymbolType s_SuperL = Prefix##_Super_L; \
    static constexpr KeySymbolType s_HyperL = Prefix##_Hyper_L; \
    static constexpr KeySymbolType s_SuperR = Prefix##_Super_R; \
    static constexpr KeySymbolType s_HyperR = Prefix##_Hyper_R; \
    static constexpr KeySymbolType s_Space = Prefix##_space; \
    static constexpr KeySymbolType s_Apostrophe = Prefix##_apostrophe; \
    static constexpr KeySymbolType s_Comma = Prefix##_comma; \
    static constexpr KeySymbolType s_Minus = Prefix##_minus; \
    static constexpr KeySymbolType s_Period = Prefix##_period; \
    static constexpr KeySymbolType s_Slash = Prefix##_slash; \
    static constexpr KeySymbolType s_Semicolon = Prefix##_semicolon; \
    static constexpr KeySymbolType s_Equal = Prefix##_equal; \
    static constexpr KeySymbolType s_BracketLeft = Prefix##_bracketleft; \
    static constexpr KeySymbolType s_Backslash = Prefix##_backslash; \
    static constexpr KeySymbolType s_BracketRight = Prefix##_bracketright; \
    static constexpr KeySymbolType s_Escape = Prefix##_Escape; \
    static constexpr KeySymbolType s_ReturnKey = Prefix##_Return; \
    static constexpr KeySymbolType s_Tab = Prefix##_Tab; \
    static constexpr KeySymbolType s_Backspace = Prefix##_BackSpace; \
    static constexpr KeySymbolType s_Insert = Prefix##_Insert; \
    static constexpr KeySymbolType s_DeleteKey = Prefix##_Delete; \
    static constexpr KeySymbolType s_Right = Prefix##_Right; \
    static constexpr KeySymbolType s_Left = Prefix##_Left; \
    static constexpr KeySymbolType s_Down = Prefix##_Down; \
    static constexpr KeySymbolType s_Up = Prefix##_Up; \
    static constexpr KeySymbolType s_Prior = Prefix##_Prior; \
    static constexpr KeySymbolType s_Next = Prefix##_Next; \
    static constexpr KeySymbolType s_Home = Prefix##_Home; \
    static constexpr KeySymbolType s_End = Prefix##_End; \
    static constexpr KeySymbolType s_CapsLock = Prefix##_Caps_Lock; \
    static constexpr KeySymbolType s_ScrollLock = Prefix##_Scroll_Lock; \
    static constexpr KeySymbolType s_NumLock = Prefix##_Num_Lock; \
    static constexpr KeySymbolType s_Pause = Prefix##_Pause; \
    static constexpr KeySymbolType s_F25 = Prefix##_F25; \
    static constexpr KeySymbolType s_KPInsert = Prefix##_KP_Insert; \
    static constexpr KeySymbolType s_KPEnd = Prefix##_KP_End; \
    static constexpr KeySymbolType s_KPDown = Prefix##_KP_Down; \
    static constexpr KeySymbolType s_KPNext = Prefix##_KP_Next; \
    static constexpr KeySymbolType s_KPLeft = Prefix##_KP_Left; \
    static constexpr KeySymbolType s_KPBegin = Prefix##_KP_Begin; \
    static constexpr KeySymbolType s_KPRight = Prefix##_KP_Right; \
    static constexpr KeySymbolType s_KPHome = Prefix##_KP_Home; \
    static constexpr KeySymbolType s_KPUp = Prefix##_KP_Up; \
    static constexpr KeySymbolType s_KPPrior = Prefix##_KP_Prior; \
    static constexpr KeySymbolType s_KPDelete = Prefix##_KP_Delete; \
    static constexpr KeySymbolType s_KPDecimal = Prefix##_KP_Decimal; \
    static constexpr KeySymbolType s_KPDivide = Prefix##_KP_Divide; \
    static constexpr KeySymbolType s_KPMultiply = Prefix##_KP_Multiply; \
    static constexpr KeySymbolType s_KPSubtract = Prefix##_KP_Subtract; \
    static constexpr KeySymbolType s_KPAdd = Prefix##_KP_Add; \
    static constexpr KeySymbolType s_KPEnter = Prefix##_KP_Enter; \
    static constexpr KeySymbolType s_KPEqual = Prefix##_KP_Equal; \
    static constexpr KeySymbolType s_ShiftL = Prefix##_Shift_L; \
    static constexpr KeySymbolType s_ControlL = Prefix##_Control_L; \
    static constexpr KeySymbolType s_ShiftR = Prefix##_Shift_R; \
    static constexpr KeySymbolType s_ControlR = Prefix##_Control_R; \
    static constexpr KeySymbolType s_Menu = Prefix##_Menu; \
}

template<typename Symbols>
inline constexpr b8 s_LinuxKeySymbolsUseIntegralOperands =
    IsIntegral_V<typename Symbols::KeySymbolType>
    && IsIntegral_V<decltype(Symbols::s_AltL)>
    && IsIntegral_V<decltype(Symbols::s_AltR)>
    && IsIntegral_V<decltype(Symbols::s_Apostrophe)>
    && IsIntegral_V<decltype(Symbols::s_Backspace)>
    && IsIntegral_V<decltype(Symbols::s_Backslash)>
    && IsIntegral_V<decltype(Symbols::s_BracketLeft)>
    && IsIntegral_V<decltype(Symbols::s_BracketRight)>
    && IsIntegral_V<decltype(Symbols::s_CapsLock)>
    && IsIntegral_V<decltype(Symbols::s_Comma)>
    && IsIntegral_V<decltype(Symbols::s_ControlL)>
    && IsIntegral_V<decltype(Symbols::s_ControlR)>
    && IsIntegral_V<decltype(Symbols::s_DeleteKey)>
    && IsIntegral_V<decltype(Symbols::s_Down)>
    && IsIntegral_V<decltype(Symbols::s_End)>
    && IsIntegral_V<decltype(Symbols::s_Equal)>
    && IsIntegral_V<decltype(Symbols::s_Escape)>
    && IsIntegral_V<decltype(Symbols::s_F1)>
    && IsIntegral_V<decltype(Symbols::s_F24)>
    && IsIntegral_V<decltype(Symbols::s_F25)>
    && IsIntegral_V<decltype(Symbols::s_Grave)>
    && IsIntegral_V<decltype(Symbols::s_Home)>
    && IsIntegral_V<decltype(Symbols::s_HyperL)>
    && IsIntegral_V<decltype(Symbols::s_HyperR)>
    && IsIntegral_V<decltype(Symbols::s_ISOLeftTab)>
    && IsIntegral_V<decltype(Symbols::s_Insert)>
    && IsIntegral_V<decltype(Symbols::s_KP0)>
    && IsIntegral_V<decltype(Symbols::s_KP9)>
    && IsIntegral_V<decltype(Symbols::s_KPAdd)>
    && IsIntegral_V<decltype(Symbols::s_KPBegin)>
    && IsIntegral_V<decltype(Symbols::s_KPDecimal)>
    && IsIntegral_V<decltype(Symbols::s_KPDelete)>
    && IsIntegral_V<decltype(Symbols::s_KPDivide)>
    && IsIntegral_V<decltype(Symbols::s_KPDown)>
    && IsIntegral_V<decltype(Symbols::s_KPEnd)>
    && IsIntegral_V<decltype(Symbols::s_KPEnter)>
    && IsIntegral_V<decltype(Symbols::s_KPEqual)>
    && IsIntegral_V<decltype(Symbols::s_KPHome)>
    && IsIntegral_V<decltype(Symbols::s_KPInsert)>
    && IsIntegral_V<decltype(Symbols::s_KPLeft)>
    && IsIntegral_V<decltype(Symbols::s_KPMultiply)>
    && IsIntegral_V<decltype(Symbols::s_KPNext)>
    && IsIntegral_V<decltype(Symbols::s_KPPrior)>
    && IsIntegral_V<decltype(Symbols::s_KPRight)>
    && IsIntegral_V<decltype(Symbols::s_KPSubtract)>
    && IsIntegral_V<decltype(Symbols::s_KPUp)>
    && IsIntegral_V<decltype(Symbols::s_Key0)>
    && IsIntegral_V<decltype(Symbols::s_Key9)>
    && IsIntegral_V<decltype(Symbols::s_UppercaseA)>
    && IsIntegral_V<decltype(Symbols::s_UppercaseZ)>
    && IsIntegral_V<decltype(Symbols::s_LowercaseA)>
    && IsIntegral_V<decltype(Symbols::s_LowercaseZ)>
    && IsIntegral_V<decltype(Symbols::s_Left)>
    && IsIntegral_V<decltype(Symbols::s_Menu)>
    && IsIntegral_V<decltype(Symbols::s_MetaL)>
    && IsIntegral_V<decltype(Symbols::s_MetaR)>
    && IsIntegral_V<decltype(Symbols::s_Minus)>
    && IsIntegral_V<decltype(Symbols::s_Next)>
    && IsIntegral_V<decltype(Symbols::s_NumLock)>
    && IsIntegral_V<decltype(Symbols::s_Pause)>
    && IsIntegral_V<decltype(Symbols::s_Period)>
    && IsIntegral_V<decltype(Symbols::s_Print)>
    && IsIntegral_V<decltype(Symbols::s_Prior)>
    && IsIntegral_V<decltype(Symbols::s_QuoteLeft)>
    && IsIntegral_V<decltype(Symbols::s_ReturnKey)>
    && IsIntegral_V<decltype(Symbols::s_Right)>
    && IsIntegral_V<decltype(Symbols::s_ScrollLock)>
    && IsIntegral_V<decltype(Symbols::s_Semicolon)>
    && IsIntegral_V<decltype(Symbols::s_ShiftL)>
    && IsIntegral_V<decltype(Symbols::s_ShiftR)>
    && IsIntegral_V<decltype(Symbols::s_Slash)>
    && IsIntegral_V<decltype(Symbols::s_Space)>
    && IsIntegral_V<decltype(Symbols::s_SuperL)>
    && IsIntegral_V<decltype(Symbols::s_SuperR)>
    && IsIntegral_V<decltype(Symbols::s_SysReq)>
    && IsIntegral_V<decltype(Symbols::s_Tab)>
    && IsIntegral_V<decltype(Symbols::s_Up)>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename Symbols>
[[nodiscard]] inline i32 TranslateLinuxKeySymbol(typename Symbols::KeySymbolType keySym)noexcept(s_LinuxKeySymbolsUseIntegralOperands<Symbols>){
    if(keySym >= Symbols::s_Key0 && keySym <= Symbols::s_Key9)
        return static_cast<i32>(keySym);

    if(keySym >= Symbols::s_UppercaseA && keySym <= Symbols::s_UppercaseZ)
        return static_cast<i32>(keySym);

    if(keySym >= Symbols::s_LowercaseA && keySym <= Symbols::s_LowercaseZ)
        return static_cast<i32>(Key::A + (keySym - Symbols::s_LowercaseA));

    if(keySym >= Symbols::s_F1 && keySym <= Symbols::s_F24)
        return static_cast<i32>(Key::F1 + (keySym - Symbols::s_F1));

    if(keySym >= Symbols::s_KP0 && keySym <= Symbols::s_KP9)
        return static_cast<i32>(Key::Keypad0 + (keySym - Symbols::s_KP0));

    if(keySym == Symbols::s_ISOLeftTab)
        return Key::Tab;
    if(keySym == Symbols::s_Grave || keySym == Symbols::s_QuoteLeft)
        return Key::GraveAccent;
    if(keySym == Symbols::s_Print || keySym == Symbols::s_SysReq)
        return Key::PrintScreen;
    if(keySym == Symbols::s_AltL || keySym == Symbols::s_MetaL)
        return Key::LeftAlt;
    if(keySym == Symbols::s_AltR || keySym == Symbols::s_MetaR)
        return Key::RightAlt;
    if(keySym == Symbols::s_SuperL || keySym == Symbols::s_HyperL)
        return Key::LeftSuper;
    if(keySym == Symbols::s_SuperR || keySym == Symbols::s_HyperR)
        return Key::RightSuper;

    switch(keySym){
    case Symbols::s_Space: return Key::Space;
    case Symbols::s_Apostrophe: return Key::Apostrophe;
    case Symbols::s_Comma: return Key::Comma;
    case Symbols::s_Minus: return Key::Minus;
    case Symbols::s_Period: return Key::Period;
    case Symbols::s_Slash: return Key::Slash;
    case Symbols::s_Semicolon: return Key::Semicolon;
    case Symbols::s_Equal: return Key::Equal;
    case Symbols::s_BracketLeft: return Key::LeftBracket;
    case Symbols::s_Backslash: return Key::Backslash;
    case Symbols::s_BracketRight: return Key::RightBracket;

    case Symbols::s_Escape: return Key::Escape;
    case Symbols::s_ReturnKey: return Key::Enter;
    case Symbols::s_Tab: return Key::Tab;
    case Symbols::s_Backspace: return Key::Backspace;
    case Symbols::s_Insert: return Key::Insert;
    case Symbols::s_DeleteKey: return Key::Delete;
    case Symbols::s_Right: return Key::Right;
    case Symbols::s_Left: return Key::Left;
    case Symbols::s_Down: return Key::Down;
    case Symbols::s_Up: return Key::Up;
    case Symbols::s_Prior: return Key::PageUp;
    case Symbols::s_Next: return Key::PageDown;
    case Symbols::s_Home: return Key::Home;
    case Symbols::s_End: return Key::End;
    case Symbols::s_CapsLock: return Key::CapsLock;
    case Symbols::s_ScrollLock: return Key::ScrollLock;
    case Symbols::s_NumLock: return Key::NumLock;
    case Symbols::s_Pause: return Key::Pause;
    case Symbols::s_F25: return Key::F25;

    case Symbols::s_KPInsert: return Key::Keypad0;
    case Symbols::s_KPEnd: return Key::Keypad1;
    case Symbols::s_KPDown: return Key::Keypad2;
    case Symbols::s_KPNext: return Key::Keypad3;
    case Symbols::s_KPLeft: return Key::Keypad4;
    case Symbols::s_KPBegin: return Key::Keypad5;
    case Symbols::s_KPRight: return Key::Keypad6;
    case Symbols::s_KPHome: return Key::Keypad7;
    case Symbols::s_KPUp: return Key::Keypad8;
    case Symbols::s_KPPrior: return Key::Keypad9;
    case Symbols::s_KPDelete: return Key::KeypadDecimal;
    case Symbols::s_KPDecimal: return Key::KeypadDecimal;
    case Symbols::s_KPDivide: return Key::KeypadDivide;
    case Symbols::s_KPMultiply: return Key::KeypadMultiply;
    case Symbols::s_KPSubtract: return Key::KeypadSubtract;
    case Symbols::s_KPAdd: return Key::KeypadAdd;
    case Symbols::s_KPEnter: return Key::KeypadEnter;
    case Symbols::s_KPEqual: return Key::KeypadEqual;

    case Symbols::s_ShiftL: return Key::LeftShift;
    case Symbols::s_ControlL: return Key::LeftControl;
    case Symbols::s_ShiftR: return Key::RightShift;
    case Symbols::s_ControlR: return Key::RightControl;
    case Symbols::s_Menu: return Key::Menu;
    default:
        return Key::Unknown;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

