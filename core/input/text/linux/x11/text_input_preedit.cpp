// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "text_input_preedit.h"
#include "text_input_service.h"

#include <core/common/log.h>

#include <global/text_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Bool X11TextInputService::OnPreeditStart(XIC context, const XPointer data, XPointer){
    auto& service = *MakeNotNull(reinterpret_cast<X11TextInputService*>(data));
    if(service.m_resetting || context != service.m_context || service.m_nativeToken != service.activeSession())
        return 0;
    service.m_preedit.clear();
    service.m_caretVisible = true;
    service.publishPreedit();
    return static_cast<int>(s_TextInputMaxEventTextBytes);
}

Bool X11TextInputService::OnPreeditDone(XIC context, const XPointer data, XPointer){
    auto& service = *MakeNotNull(reinterpret_cast<X11TextInputService*>(data));
    if(service.m_resetting || context != service.m_context || service.m_nativeToken != service.activeSession())
        return 0;
    service.m_preedit.clear();
    service.publishPreedit();
    return 0;
}

Bool X11TextInputService::OnPreeditDraw(XIC context, const XPointer data, const XPointer callData){
    auto& service = *MakeNotNull(reinterpret_cast<X11TextInputService*>(data));
    if(service.m_resetting || context != service.m_context || service.m_nativeToken != service.activeSession() || !callData)
        return 0;
    const auto& draw = *MakeNotNull(reinterpret_cast<const XIMPreeditDrawCallbackStruct*>(callData));
    if(draw.chg_first < 0 || draw.chg_length < 0 || draw.caret < 0){
        service.nativeFailure();
        return 0;
    }
    service.m_insertion.clear();
    service.m_insertionStyles.clear();
    const b8 feedbackOnly = draw.text && !draw.text->string.multi_byte;
    b8 valid = true;
    if(feedbackOnly){
        if(draw.text->feedback && draw.chg_length > 0){
            if(draw.text->length < static_cast<unsigned short>(draw.chg_length))
                valid = false;
            else{
                service.m_insertionStyles.reserve(static_cast<usize>(draw.chg_length));
                for(usize index = 0u; index < static_cast<usize>(draw.chg_length); ++index){
                    const XIMFeedback fb = draw.text->feedback[index];
                    TextInputPreeditClauseStyle::Enum style = TextInputPreeditClauseStyle::Raw;
                    if((fb & (XIMReverse | XIMHighlight)) != 0)
                        style = TextInputPreeditClauseStyle::Target;
                    else if((fb & (XIMPrimary | XIMSecondary | XIMTertiary)) != 0)
                        style = TextInputPreeditClauseStyle::Converted;
                    service.m_insertionStyles.push_back(style);
                }
                valid = service.m_preedit.updateFeedback(static_cast<usize>(draw.chg_first), static_cast<usize>(draw.chg_length), service.m_insertionStyles, static_cast<usize>(draw.caret));
            }
        }
        else
            valid = service.m_preedit.moveCaret(static_cast<usize>(draw.caret));
    }
    else{
        if(draw.text)
            valid = service.convertPreeditText(*draw.text);
        if(valid){
            valid = service.m_preedit.replace(static_cast<usize>(draw.chg_first), static_cast<usize>(draw.chg_length), service.m_insertion, static_cast<usize>(draw.caret), service.m_insertionStyles);
        }
    }
    if(!valid)
        service.nativeFailure();
    else
        service.publishPreedit();
    return 0;
}

Bool X11TextInputService::OnPreeditCaret(XIC context, const XPointer data, const XPointer callData){
    auto& service = *MakeNotNull(reinterpret_cast<X11TextInputService*>(data));
    if(service.m_resetting || context != service.m_context || service.m_nativeToken != service.activeSession() || !callData)
        return 0;
    auto& caret = *MakeNotNull(reinterpret_cast<XIMPreeditCaretCallbackStruct*>(callData));
    const AStringView text = service.m_preedit.text();
    usize position = 0u;
    usize current = 0u;
    while(position < service.m_preedit.caretByte()){
        const auto decoded = DecodeUtf8CodePoint(text.substr(position));
        if(!decoded)
            return 0;
        position += static_cast<usize>(decoded->byteCount);
        ++current;
    }
    switch(caret.direction){
    case XIMForwardChar:
        if(service.m_preedit.caretByte() < text.size())
            ++current;
        break;
    case XIMBackwardChar:
        if(current > 0u)
            --current;
        break;
    case XIMLineStart:
        current = 0u;
        break;
    case XIMLineEnd:
        current = service.m_preedit.moveCaretToEnd();
        break;
    case XIMAbsolutePosition:
        if(caret.position < 0){
            service.nativeFailure();
            return 0;
        }
        current = static_cast<usize>(caret.position);
        break;
    default:
        break;
    }
    if(!service.m_preedit.moveCaret(current)){
        service.nativeFailure();
        return 0;
    }
    service.m_caretVisible = caret.style != XIMIsInvisible;
    caret.position = static_cast<int>(current);
    service.publishPreedit();
    return 0;
}

b8 X11TextInputService::convertPreeditText(const XIMText& text){
    constexpr usize s_InvalidSequence = static_cast<usize>(-1);
    constexpr usize s_IncompleteSequence = static_cast<usize>(-2);
    m_insertion.clear();
    m_insertionStyles.clear();
    if(text.feedback)
        m_insertionStyles.reserve(text.length);
    mbstate_t state{};
    const char* next = text.string.multi_byte;
    for(usize index = 0u; index < text.length; ++index){
        u32 codePoint = 0u;
        if(text.encoding_is_wchar)
            codePoint = static_cast<u32>(text.string.wide_char[index]);
        else{
            wchar_t wide = 0;
            const usize bytes = ::mbrtowc(&wide, next, MB_CUR_MAX, &state);
            if(bytes == s_InvalidSequence || bytes == s_IncompleteSequence || bytes == 0u)
                return false;
            next += bytes;
            codePoint = static_cast<u32>(wide);
        }
        Array<char, s_Utf8MaxSequenceBytes> bytes;
        const auto encoded = EncodeTextInputCodePoint(codePoint, bytes);
        if(!encoded)
            return false;
        const usize count = *encoded;
        if(count > s_TextInputMaxEventTextBytes - m_insertion.size())
            return false;
        m_insertion.append(bytes.data(), count);
        if(text.feedback){
            const XIMFeedback fb = text.feedback[index];
            TextInputPreeditClauseStyle::Enum style = TextInputPreeditClauseStyle::Raw;
            if((fb & (XIMReverse | XIMHighlight)) != 0)
                style = TextInputPreeditClauseStyle::Target;
            else if((fb & (XIMPrimary | XIMSecondary | XIMTertiary)) != 0)
                style = TextInputPreeditClauseStyle::Converted;
            m_insertionStyles.push_back(style);
        }
    }
    return true;
}

void X11TextInputService::publishPreedit(){
    const TextInputAdmission::Enum status = emitPreedit(m_nativeToken, m_preedit.text(), m_preedit.caretByte(), m_preedit.caretByte(), m_caretVisible, m_preedit.clauses());
    if(status != TextInputAdmission::Accepted && status != TextInputAdmission::InvalidSession)
        nativeFailure();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

