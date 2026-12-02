// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "text_input_service.h"
#include "text_input_text.h"

#include <global/atomic_identity.h>
#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_text_input_service{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static TextInputAdmission::Enum ValidateSurrounding(const AStringView text, const usize anchorByte, const usize caretByte)noexcept{
    const TextInputAdmission::Enum status = ValidateTextInputUtf8(text, s_TextInputMaxSurroundingBytes);
    if(status != TextInputAdmission::Accepted)
        return status;
    if(!IsUtf8ScalarBoundary(text, anchorByte) || !IsUtf8ScalarBoundary(text, caretByte))
        return TextInputAdmission::InvalidRange;
    return TextInputAdmission::Accepted;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


QueuedTextInputService::QueuedTextInputService(Alloc::GlobalArena& arena)
    : m_arena(arena)
    , m_surrounding(arena)
    , m_events(arena)
    , m_serviceIdentity(AllocateServiceIdentity())
    , m_ownerThread(QueryCurrentThreadId())
{
    m_events.reserve(s_TextInputMaxEvents);
}

QueuedTextInputService::~QueuedTextInputService()noexcept{
    FOUNDATION_ASSERT(isOwnerThread());
}

TextInputSessionToken QueuedTextInputService::activeSession()const noexcept{
    return isOwnerThread() ? m_activeToken : TextInputSessionToken{};
}

u64 QueuedTextInputService::surroundingRevision(const TextInputSessionToken token)const noexcept{
    return isOwnerThread() && token.valid() && token == m_activeToken ? m_surroundingRevision : 0u;
}

Expected<TextInputSessionToken, TextInputAdmission::Enum> QueuedTextInputService::begin(const TextInputSessionDesc& desc){
    if(!isOwnerThread())
        return MakeUnexpected(TextInputAdmission::WrongThread);
    if(m_transitioning || m_activeToken.valid())
        return MakeUnexpected(TextInputAdmission::Busy);
    if(!capabilities().commit)
        return MakeUnexpected(TextInputAdmission::Unsupported);
    if(!m_focused)
        return MakeUnexpected(TextInputAdmission::Unavailable);
    if(!IsTextInputCaretRectValid(desc.caret))
        return MakeUnexpected(TextInputAdmission::InvalidRange);
    const TextInputAdmission::Enum validation = __hidden_text_input_service::ValidateSurrounding(desc.surrounding, desc.anchorByte, desc.caretByte);
    if(validation != TextInputAdmission::Accepted)
        return MakeUnexpected(validation);
    m_surrounding.assign(desc.surrounding.data(), desc.surrounding.size());
    const u64 generation = m_nextGeneration;
    AdvanceNonWrappingRevision(m_nextGeneration);

    m_transitioning = true;
    ScopeExit finishTransition([this]()noexcept{ m_transitioning = false; });
    clearEvents();
    m_cancelledToken = {};
    m_activeToken = { .service = m_serviceIdentity, .generation = generation };
    m_caret = desc.caret;
    m_anchorByte = desc.anchorByte;
    m_caretByte = desc.caretByte;
    m_surroundingRevision = 1u;
    const TextInputSessionToken token = m_activeToken;
    const TextInputSessionDesc copiedDesc{ m_caret, m_surrounding, m_anchorByte, m_caretByte };
    const TextInputAdmission::Enum admission = startNativeSession(token, copiedDesc);
    if(admission != TextInputAdmission::Accepted){
        invalidateSession();
        clearEvents();
        endNativeSession(token);
        return MakeUnexpected(admission);
    }
    if(m_activeToken != token)
        return MakeUnexpected(TextInputAdmission::Unavailable);
    return token;
}

b8 QueuedTextInputService::end(const TextInputSessionToken token){
    if(!isOwnerThread() || m_transitioning || !token.valid())
        return false;
    if(token != m_activeToken && token != m_cancelledToken)
        return false;
    const b8 active = token == m_activeToken;
    m_transitioning = true;
    ScopeExit finishTransition([this]()noexcept{ m_transitioning = false; });
    invalidateSession();
    m_cancelledToken = {};
    clearEvents();
    if(active)
        endNativeSession(token);
    return true;
}

TextInputAdmission::Enum QueuedTextInputService::updateCaret(const TextInputSessionToken token, const TextInputRect caret){
    if(!isOwnerThread())
        return TextInputAdmission::WrongThread;
    if(m_transitioning || !token.valid() || token != m_activeToken)
        return TextInputAdmission::InvalidSession;
    if(!IsTextInputCaretRectValid(caret))
        return TextInputAdmission::InvalidRange;
    m_transitioning = true;
    ScopeExit finishTransition([this]()noexcept{ m_transitioning = false; });
    const TextInputAdmission::Enum admission = updateNativeCaret(caret);
    if(admission != TextInputAdmission::Accepted)
        return admission;
    if(token != m_activeToken)
        return TextInputAdmission::NativeFailure;
    m_caret = caret;
    return TextInputAdmission::Accepted;
}

TextInputAdmission::Enum QueuedTextInputService::updateSurrounding(const TextInputSessionToken token, const AStringView text, const usize anchorByte, const usize caretByte, const TextInputChangeCause::Enum cause){
    if(!isOwnerThread())
        return TextInputAdmission::WrongThread;
    if(m_transitioning || !token.valid() || token != m_activeToken)
        return TextInputAdmission::InvalidSession;
    if(cause != TextInputChangeCause::InputMethod && cause != TextInputChangeCause::Other)
        return TextInputAdmission::InvalidRange;
    const TextInputAdmission::Enum validation = __hidden_text_input_service::ValidateSurrounding(text, anchorByte, caretByte);
    if(validation != TextInputAdmission::Accepted)
        return validation;
    m_transitioning = true;
    ScopeExit finishTransition([this]()noexcept{ m_transitioning = false; });
    m_surrounding.assign(text.data(), text.size());
    m_anchorByte = anchorByte;
    m_caretByte = caretByte;
    AdvanceNonWrappingRevision(m_surroundingRevision);
    updateNativeSurrounding(m_surrounding, m_anchorByte, m_caretByte, m_surroundingRevision, cause);
    return token == m_activeToken ? TextInputAdmission::Accepted : TextInputAdmission::NativeFailure;
}

TextInputPollResult::Enum QueuedTextInputService::poll(const TextInputSessionToken token, TextInputEvent& event){
    if(!isOwnerThread())
        return TextInputPollResult::WrongThread;
    if(!token.valid() || (token != m_activeToken && token != m_cancelledToken))
        return TextInputPollResult::InvalidSession;
    if(m_eventCount == 0u)
        return TextInputPollResult::Pending;
    TextInputEvent& next = m_events[m_eventHead];
    event.preeditClauses.reserve(next.preeditClauses.size());
    event.text.assign(next.text.data(), next.text.size());
    event.preeditClauses.assign(next.preeditClauses.begin(), next.preeditClauses.end());
    event.token = next.token;
    event.sequence = next.sequence;
    event.surroundingRevision = next.surroundingRevision;
    event.kind = next.kind;
    event.anchorByte = next.anchorByte;
    event.caretByte = next.caretByte;
    event.deleteBeforeBytes = next.deleteBeforeBytes;
    event.deleteAfterBytes = next.deleteAfterBytes;
    event.caretVisible = next.caretVisible;
    event.cancelReason = next.cancelReason;
    event.deletionBasis = next.deletionBasis;
    m_queuedTextBytes -= next.text.size();
    const b8 cancelled = next.kind == TextInputEventKind::Cancelled;
    next.text.clear();
    next.preeditClauses.clear();
    --m_eventCount;
    m_eventHead = m_eventCount == 0u ? 0u : (m_eventHead + 1u) % s_TextInputMaxEvents;
    if(cancelled)
        m_cancelledToken = {};
    return TextInputPollResult::Event;
}

b8 QueuedTextInputService::setFocused(const b8 focused){
    if(!isOwnerThread())
        return false;
    m_focused = focused;
    if(!focused && m_activeToken.valid())
        return cancelSession(m_activeToken, TextInputCancelReason::FocusLost);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void QueuedTextInputService::endNativeSession(TextInputSessionToken){}

void QueuedTextInputService::updateNativeSurrounding(AStringView, usize, usize, u64, TextInputChangeCause::Enum){}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

