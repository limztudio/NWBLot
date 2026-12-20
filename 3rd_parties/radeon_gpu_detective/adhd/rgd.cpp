// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "rgd.h"

#include <global/sync.h>

#include <rgd_data_types.h>
#include <rgd_parsing_utils.h>
#include <rgd_serializer.h>
#include <rgd_marker_data_serializer.h>
#include <rgd_resource_info_serializer.h>
#include <dev_driver/include/rgdevents.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Rgd{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct RgdSession::State{
    inline static Futex s_Mutex;
    ScopedLock<Futex> lock{ s_Mutex };
    Config config;
    RgdCrashDumpContents contents;
    rdfStream* stream = nullptr;
    rdfChunkFile* chunks = nullptr;
    ExecMarkerDataSerializer markers{ {} };
    Optional<RgdResourceInfoSerializer> history;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


RgdSession::RgdSession(Core::Alloc::GlobalArena& storage)
    : m_state(Core::MakeGlobalUnique<State>(storage))
{}

RgdSession::~RgdSession()noexcept{
    if(m_state->chunks)
        (void)closeChunks();
    if(m_state->stream)
        (void)closeStream();
}

b8 RgdSession::open(const AStringView path){
    m_state->config.crash_dump_file.assign(path);
    return rdfStreamOpenFile(m_state->config.crash_dump_file.c_str(), &m_state->stream) == rdfResultOk;
}

b8 RgdSession::openChunks(){ return rdfChunkFileOpenStream(m_state->stream, &m_state->chunks) == rdfResultOk; }
b8 RgdSession::closeChunks()noexcept{ return !m_state->chunks || rdfChunkFileClose(&m_state->chunks) == rdfResultOk; }
b8 RgdSession::closeStream()noexcept{ return !m_state->stream || rdfStreamClose(&m_state->stream) == rdfResultOk; }
b8 RgdSession::parse(){ return RgdParsingUtils::ParseCrashDump(m_state->config, m_state->contents); }

b8 RgdSession::systemInfo(AInteropString& text){
    return RgdSerializer::ToString(m_state->config, m_state->contents.system_info, m_state->contents.driver_experiments_json, text);
}

b8 RgdSession::markerSummary(AInteropString& text){
    return m_state->markers.GenerateExecutionMarkerSummaryList(m_state->config, m_state->contents.umd_crash_data, m_state->contents.cmd_buffer_mapping, text);
}

b8 RgdSession::markerTree(AInteropString& text){
    return m_state->markers.GenerateExecutionMarkerTree(m_state->config, m_state->contents.umd_crash_data, m_state->contents.cmd_buffer_mapping, text);
}

usize RgdSession::kernelEventCount()const noexcept{ return m_state->contents.kmd_crash_data.events.size(); }

Optional<u64> RgdSession::pageFaultAddress(const usize index)const noexcept{
    const auto& events = m_state->contents.kmd_crash_data.events;
    if(index >= events.size())
        return {};
    const auto* event = events[index].rgd_event;
    if(!event || event->header.eventId != static_cast<u8>(KmdEventId::RgdEventVmPageFault))
        return {};
    return static_cast<const VmPageFaultEvent&>(*event).faultVmAddress;
}

b8 RgdSession::openHistory(){
    return m_state->history.emplace().InitializeWithTraceFile(m_state->config.crash_dump_file);
}

b8 RgdSession::resourceHistory(const u64 address, AInteropString& text){
    return m_state->history && m_state->history->GetVirtualAddressHistoryInfo(m_state->config, address, text);
}

void RgdSession::inputInfo(AInteropString& text){
    RgdSerializer::InputInfoToString(m_state->config, m_state->contents, InteropVector<AInteropString>{}, text);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

