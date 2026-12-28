// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioMixer::releaseStream(const u32 index)noexcept{
    Slot& slot = m_slots[index];
    if(slot.stream == s_NoStream)
        return;
    AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
    if(stream.m_owner == index){
        stream.m_owner = s_NoSlot;
        stream.cancelRead(false);
    }
    if(stream.m_waiting.index == index)
        stream.m_waiting = {};
    slot.stream = s_NoStream;
}

b8 AudioMixer::acquireStream(const u32 index)noexcept{
    Slot& slot = m_slots[index];
    AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
    if(stream.m_waiting.index != index)
        return false;
    if(stream.m_owner != s_NoSlot){
        if(m_slots[stream.m_owner].snapshot.load(MemoryOrder::acquire).state != AudioVoiceState::Stopped)
            return false;
        releaseStream(stream.m_owner);
    }
    if(!stream.idle())
        return false;

    stream.assign(stream.m_waiting);
    slot.streamReady.store(true, MemoryOrder::release);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AudioMixer::Admission, AudioError::Enum> AudioMixer::admit(const AudioVoiceParams& params, const b8 streaming)noexcept{
    if(!validAcoustics(params.acoustics))
        return MakeUnexpected(AudioError::InvalidAcoustics);
    const u64 now = sampleClock();
    if(params.stopTime && (params.stopTime <= params.startTime || params.stopTime <= now))
        return MakeUnexpected(AudioError::InvalidSchedule);
    const b8 future = params.startTime > now;
    if(
        (params.priority != s_AudioInheritPriority && params.priority > s_AudioMaxPriority)
        || params.maxInstances > s_AudioMaxVoices
        || (params.group == 0u) != (params.maxInstances == 0u)
        || params.overflow > AudioVoiceOverflow::ReplaceQuietest
        || (params.maxInstances == 0u && params.overflow != AudioVoiceOverflow::Reject)
    )
        return MakeUnexpected(AudioError::InvalidVoiceParameters);

    Admission result;
    if(streaming){
        if(m_streams.m_capacity == 0u)
            result.stream = 0u;
        else{
            for(u16 lane = 0u; lane < m_streams.m_capacity; ++lane){
                const AudioStreamLane& stream = m_streams.m_lanes[lane];
                if(!stream.idle())
                    continue;
                const u16 waiting = stream.m_waiting.index;
                if(waiting != s_NoSlot && m_slots[waiting].snapshot.load(MemoryOrder::acquire).state != AudioVoiceState::Stopped)
                    continue;
                if(stream.m_owner != s_NoSlot && m_slots[stream.m_owner].snapshot.load(MemoryOrder::acquire).state != AudioVoiceState::Stopped)
                    continue;
                result.stream = lane;
                result.index = stream.m_owner != s_NoSlot ? stream.m_owner : waiting;
                break;
            }
        }
        result.transfer = result.stream == s_NoStream;
    }

    const u32 priority = params.priority == s_AudioInheritPriority ? s_AudioDefaultPriority : params.priority;
    const auto gain = [](const Slot& slot)noexcept{
        return slot.settings.volume * (slot.settings.spatial.enabled ? slot.settings.spatial.gain : 1.0f);
    };
    const auto prefer = [this, &gain](const u16 index, const u16 current, const b8 byGain)noexcept{
        if(current == s_NoSlot)
            return true;
        const Slot& candidate = m_slots[index];
        const Slot& previous = m_slots[current];
        if(candidate.priority != previous.priority)
            return candidate.priority < previous.priority;
        if(byGain){
            const f32 a = gain(candidate);
            const f32 b = gain(previous);
            if(a != b)
                return a < b;
        }
        return candidate.generation < previous.generation;
    };

    u32 active = 0u;
    u32 instances = 0u;
    u16 retiring = s_NoSlot;
    u16 global = s_NoSlot;
    u16 local = s_NoSlot;

    // Between retirements, the first reusable slot can only move forward.
    // A failed admission leaves its candidate available for the next call.
    const u32 retired = m_retirements.load(MemoryOrder::acquire);
    if(retired != m_observedRetirements){
        m_firstCandidate = 0u;
        m_observedRetirements = retired;
    }
    if(result.index == s_NoSlot){
        while(m_firstCandidate < m_capacity && m_slots[m_firstCandidate].snapshot.load(MemoryOrder::acquire).state != AudioVoiceState::Stopped)
            ++m_firstCandidate;
        if(m_firstCandidate < m_capacity)
            result.index = m_firstCandidate;
    }

    // The unsigned distance includes queued and superseded voices and is
    // bounded by the slot pool. Only a possible limit or transfer needs ranking.
    const u32 outstanding = m_admissions - retired;
    const b8 needsCounts = result.transfer || outstanding >= m_voiceLimit || (params.maxInstances && outstanding >= params.maxInstances);
    for(auto slots = m_assigned.cursor(); needsCounts && slots.advance();){
        const u16 i = slots.index;
        const Slot& slot = m_slots[i];
        if(slot.superseded || slot.snapshot.load(MemoryOrder::acquire).state == AudioVoiceState::Stopped)
            continue;
        ++active;
        if(slot.retiring()){
            if(retiring == s_NoSlot && (!result.transfer || slot.stream != s_NoStream))
                retiring = i;
            continue;
        }
        const b8 sameGroup = params.group && slot.group == params.group;
        if(sameGroup)
            ++instances;
        if(future || !params.allowReplacement || slot.priority > priority || (result.transfer && slot.stream == s_NoStream))
            continue;
        if(slot.priority < priority && prefer(i, global, false))
            global = i;
        if(sameGroup && prefer(i, local, params.overflow == AudioVoiceOverflow::ReplaceQuietest))
            local = i;
    }

    if(params.maxInstances && instances >= params.maxInstances){
        if(params.overflow == AudioVoiceOverflow::Reject || instances > params.maxInstances || local == s_NoSlot)
            return MakeUnexpected(AudioError::InstanceLimitReached);
        result.victim = local;
    }
    else if(active >= m_voiceLimit || result.transfer){
        result.victim = retiring != s_NoSlot ? retiring : global;
        if(result.victim == s_NoSlot)
            return MakeUnexpected(active >= m_voiceLimit ? AudioError::VoiceLimitReached : AudioError::StreamLimitReached);
    }
    if(result.index == s_NoSlot)
        return MakeUnexpected(AudioError::CommandQueueFull);
    if(result.transfer)
        result.stream = m_slots[result.victim].stream;
    if(future || params.stopTime){
        const auto action = reserveAction();
        if(!action)
            return MakeUnexpected(action.error());
        result.action = *action;
    }
    return result;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

