// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "clipboard_service.h"

#include <core/common/log.h>

#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


WaylandClipboardService::Offer::~Offer()noexcept{
    if(!handle)
        return;
#if defined(NWB_OS_WITH_PRIMARY_SELECTION)
    if(channel == ClipboardChannel::PrimarySelection)
        zwp_primary_selection_offer_v1_destroy(static_cast<zwp_primary_selection_offer_v1*>(handle));
    else
#endif
        wl_data_offer_destroy(static_cast<wl_data_offer*>(handle));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


WaylandClipboardService::Source::~Source()noexcept{
    if(!handle)
        return;
#if defined(NWB_OS_WITH_PRIMARY_SELECTION)
    if(channel == ClipboardChannel::PrimarySelection)
        zwp_primary_selection_source_v1_destroy(static_cast<zwp_primary_selection_source_v1*>(handle));
    else
#endif
        wl_data_source_destroy(static_cast<wl_data_source*>(handle));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


WaylandClipboardService::WaylandClipboardService(Alloc::GlobalArena& arena, wl_display& display)
    : QueuedClipboardService(arena)
    , m_arena(arena)
    , m_display(display)
    , m_offers(arena)
    , m_writers(arena)
    , m_received(arena)
{
    m_offers.reserve(s_MaxOffers);
    m_writers.reserve(s_MaxWriters);
}

WaylandClipboardService::~WaylandClipboardService()noexcept{
    releaseDevices();
#if defined(NWB_OS_WITH_PRIMARY_SELECTION)
    if(m_primaryManager)
        zwp_primary_selection_device_manager_v1_destroy(m_primaryManager);
#endif
    if(m_manager)
        wl_data_device_manager_destroy(m_manager);
    if(m_registry)
        wl_registry_destroy(m_registry);
}

b8 WaylandClipboardService::initialize(){
    m_registry = wl_display_get_registry(&m_display);
    if(!m_registry)
        return false;
    static const wl_registry_listener s_Listener{ OnRegistryGlobal, OnRegistryRemove };
    if(wl_registry_add_listener(m_registry, &s_Listener, this) != 0 || wl_display_roundtrip(&m_display) < 0)
        return false;
    return true;
}

void WaylandClipboardService::observeSerial(const u32 serial)noexcept{
    FOUNDATION_ASSERT(isOwnerThread());
    if(m_seat && serial)
        m_serial = serial;
}

void WaylandClipboardService::setKeyboardFocus(const b8 focused)noexcept{
    FOUNDATION_ASSERT(isOwnerThread());
    m_focused = focused && m_seat;
    if(!m_focused){
        m_serial = 0u;
        m_selected = {};
        m_offers.clear();
        if(m_readToken.valid())
            finishRead(ClipboardStatus::Unavailable);
    }
}

ClipboardCapabilities WaylandClipboardService::capabilities(const ClipboardChannel::Enum channel)const noexcept{
    b8 available = channel == ClipboardChannel::Clipboard && m_device;
#if defined(NWB_OS_WITH_PRIMARY_SELECTION)
    if(channel == ClipboardChannel::PrimarySelection)
        available = m_primaryDevice;
#endif
    return { available, available };
}

void WaylandClipboardService::startNativeRequest(const ClipboardRequestToken token, const ClipboardOperation::Enum operation, const ClipboardChannel::Enum channel, const AStringView text){
    if(operation == ClipboardOperation::WriteText){
        const ClipboardStatus::Enum status = writeSelection(channel, text);
        if(!completeNativeRequest(token, status))
            FOUNDATION_FATAL_ASSERT(false);
        return;
    }
    Offer* const offer = m_selected[channel == ClipboardChannel::Clipboard ? 0u : 1u];
    if(!m_focused || !offer || offer->rank == 0u){
        if(!completeNativeRequest(token, ClipboardStatus::Unavailable))
            FOUNDATION_FATAL_ASSERT(false);
        return;
    }
    const auto pipe = OpenClipboardPipe();
    if(!pipe){
        if(!completeNativeRequest(token, ClipboardStatus::NativeFailure))
            FOUNDATION_FATAL_ASSERT(false);
        return;
    }
    m_readFd = pipe->readFd;
    int writeFd = pipe->writeFd;
    m_readToken = token;
    m_readDeadline = TimerAddMS(TimerNow(), s_TimeoutMs);
    m_received.clear();
    const NotNull<const char*> mime = NativeMimeForRank(offer->rank);
#if defined(NWB_OS_WITH_PRIMARY_SELECTION)
    if(channel == ClipboardChannel::PrimarySelection)
        zwp_primary_selection_offer_v1_receive(static_cast<zwp_primary_selection_offer_v1*>(offer->handle), mime.get(), writeFd);
    else
#endif
        wl_data_offer_receive(static_cast<wl_data_offer*>(offer->handle), mime.get(), writeFd);
    CloseClipboardPipe(writeFd);
    if(wl_display_flush(&m_display) < 0 && errno != EAGAIN)
        finishRead(ClipboardStatus::NativeFailure);
}

void WaylandClipboardService::cancelNativeRequest(const ClipboardRequestToken token)noexcept{
    if(m_readToken != token)
        return;
    m_readToken = {};
    CloseClipboardPipe(m_readFd);
    m_received.clear();
}

void WaylandClipboardService::pumpNativeRequests(){
    const Timer now = TimerNow();
    if(m_readToken.valid()){
        const auto read = now >= m_readDeadline ? Expected<b8, ClipboardPipeReadFailure>(MakeUnexpected(ClipboardPipeReadFailure{ .status = ClipboardStatus::Unavailable })) : ReadClipboardPipe(m_readFd, m_received);
        if(!read || *read)
            finishRead(read ? ClipboardStatus::Success : read.error().status);
    }
    for(usize index = m_writers.size(); index > 0u; --index){
        ClipboardPipeWriter& writer = *m_writers[index - 1u];
        const ClipboardStatus::Enum status = writer.advance();
        if(writer.finished() || status != ClipboardStatus::Success)
            m_writers.erase(m_writers.begin() + static_cast<isize>(index - 1u));
    }
    for(usize index = m_offers.size(); index > 0u; --index){
        const Offer& offer = *m_offers[index - 1u];
        if(&offer != m_selected[0] && &offer != m_selected[1] && now >= TimerAddMS(offer.created, s_TimeoutMs))
            m_offers.erase(m_offers.begin() + static_cast<isize>(index - 1u));
    }
    if(wl_display_flush(&m_display) < 0 && errno != EAGAIN && m_readToken.valid())
        finishRead(ClipboardStatus::NativeFailure);
}

void WaylandClipboardService::releaseDevices(){
    if(m_readToken.valid())
        finishRead(ClipboardStatus::Unavailable);
    m_selected = {};
    m_offers.clear();
    m_sources[0].reset();
    m_sources[1].reset();
    m_writers.clear();
#if defined(NWB_OS_WITH_PRIMARY_SELECTION)
    if(m_primaryDevice){
        zwp_primary_selection_device_v1_destroy(m_primaryDevice);
        m_primaryDevice = nullptr;
    }
#endif
    if(m_device){
        if(wl_data_device_get_version(m_device) >= s_DataDeviceReleaseVersion)
            wl_data_device_release(m_device);
        else
            wl_data_device_destroy(m_device);
        m_device = nullptr;
    }
    m_focused = false;
    m_serial = 0u;
}

void WaylandClipboardService::finishRead(const ClipboardStatus::Enum status){
    const ClipboardRequestToken token = m_readToken;
    m_readToken = {};
    CloseClipboardPipe(m_readFd);
    if(token.valid() && !completeNativeRequest(token, status, m_received.text()))
        FOUNDATION_FATAL_ASSERT(false);
    m_received.clear();
}

WaylandClipboardService::Offer* WaylandClipboardService::findOffer(void* const handle, const ClipboardChannel::Enum channel)noexcept{
    for(const auto& offer : m_offers){
        if(offer->handle == handle && offer->channel == channel)
            return offer.get();
    }
    return nullptr;
}

void WaylandClipboardService::selectOffer(void* const handle, const ClipboardChannel::Enum channel)noexcept{
    const usize index = channel == ClipboardChannel::Clipboard ? 0u : 1u;
    Offer* const previous = m_selected[index];
    m_selected[index] = handle ? findOffer(handle, channel) : nullptr;
    if(previous && previous != m_selected[index]){
        for(usize offerIndex = 0u; offerIndex < m_offers.size(); ++offerIndex){
            if(m_offers[offerIndex].get() == previous){
                m_offers.erase(m_offers.begin() + static_cast<isize>(offerIndex));
                return;
            }
        }
    }
}

void WaylandClipboardService::sendSource(Source& source, const int fd){
    if(m_writers.size() == s_MaxWriters){
        int rejectedFd = fd;
        CloseClipboardPipe(rejectedFd);
        return;
    }
    int ownedFd = fd;
    ScopeExit closeFd([&ownedFd]()noexcept{ CloseClipboardPipe(ownedFd); });
    auto writer = MakeGlobalUnique<ClipboardPipeWriter>(m_arena, m_arena);
    if(!writer)
        return;
    ownedFd = -1;
    if(writer->begin(fd, source.text))
        m_writers.push_back(Move(writer));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GlobalUniquePtr<IClipboardService>> CreateWaylandClipboardService(Alloc::GlobalArena& arena, wl_display& display){
    auto service = MakeGlobalUnique<WaylandClipboardService>(arena, arena, display);
    if(!service || !service->initialize()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Wayland clipboard initialization failed"));
        return MakeUnexpected(Failure{});
    }
    return service;
}

void AttachWaylandClipboardSeat(IClipboardService& service, wl_seat* const seat, const u32 seatGlobalName){
    MakeNotNull(checked_cast<WaylandClipboardService*>(&service))->attachSeat(seat, seatGlobalName);
}

void ObserveWaylandClipboardInputSerial(IClipboardService& service, const u32 serial)noexcept{
    MakeNotNull(checked_cast<WaylandClipboardService*>(&service))->observeSerial(serial);
}

void SetWaylandClipboardKeyboardFocus(IClipboardService& service, const b8 focused)noexcept{
    MakeNotNull(checked_cast<WaylandClipboardService*>(&service))->setKeyboardFocus(focused);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

