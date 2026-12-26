// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioMixer::retire(const u32 index)noexcept{
    AudioVoice& voice = m_voices[index];
    const u32 frame = voice.sourceFrame();
    voice = {};
    m_slots[index].snapshot.store({ AudioVoiceState::Stopped, frame }, MemoryOrder::release);
}

void AudioMixer::apply(const Command& command)noexcept{
    switch(command.operation){
    case AudioMixerOperation::Graph: m_dsp.activate(); return;
    case AudioMixerOperation::Snapshot: m_dsp.activateSnapshot(command.argument); return;
    case AudioMixerOperation::BusGain: m_dsp.activeBus(command.bus).gain = command.volume; return;
    case AudioMixerOperation::MuteBus: m_dsp.activeBus(command.bus).muted = true; return;
    case AudioMixerOperation::UnmuteBus: m_dsp.activeBus(command.bus).muted = false; return;
    default: break;
    }

    const u32 index = command.index;
    AudioVoice& voice = m_voices[index];
    if(command.operation != AudioMixerOperation::Play && voice.generation != command.generation)
        return;

    switch(command.operation){
    case AudioMixerOperation::Play:{
        const u16 victim = m_slots[index].replaces;
        if(victim != s_NoSlot && m_voices[victim].generation != 0u)
            retire(victim);
        const AudioClip& clip = m_slots[index].clip;
        voice = {
            .samples = clip.samples(),
            .generation = command.generation,
            .position = command.argument * AudioVoice::s_FrameUnits,
            .length = clip.frameCount() * AudioVoice::s_FrameUnits,
            .sampleRate = clip.sampleRate(),
            .channels = static_cast<u8>(clip.channels()),
            .bus = command.bus,
            .priority = command.priority,
            .looping = command.looping,
            .paused = command.paused,
        };
        [[fallthrough]];
    }
    case AudioMixerOperation::Mix:
    case AudioMixerOperation::Automate:
        voice.setMix(command.volume, command.pan, command.pitch, command.spatial, command.operation == AudioMixerOperation::Automate, command.argument);
        break;
    case AudioMixerOperation::Stop: retire(index); break;
    case AudioMixerOperation::Pause: voice.paused = true; break;
    case AudioMixerOperation::Resume: voice.paused = false; break;
    case AudioMixerOperation::Seek:
        voice.position = command.argument * AudioVoice::s_FrameUnits;
        if(m_slots[index].stream != s_NoStream)
            m_streams.m_lanes[m_slots[index].stream].seek(command.argument);
        break;
    case AudioMixerOperation::Looping: voice.looping = command.argument != 0u; break;
    case AudioMixerOperation::Priority: voice.priority = static_cast<u8>(command.argument); break;
    case AudioMixerOperation::Route: voice.bus = static_cast<u8>(command.argument); break;
    default: break;
    }
}

b8 AudioMixer::outranks(const u16 a, const u16 b)const noexcept{
    const AudioVoice& first = m_voices[a];
    const AudioVoice& second = m_voices[b];
    if(first.priority != second.priority)
        return first.priority > second.priority;
    const f32 gainA = Max(first.left, first.right);
    const f32 gainB = Max(second.left, second.right);
    if(gainA != gainB)
        return gainA > gainB;
    return first.generation < second.generation;
}

void AudioMixer::selectVoices()noexcept NWB_AUDIO_NONBLOCKING{
    u32 count = 0u;
    for(u16 i = 0u; i < m_capacity; ++i){
        AudioVoice& voice = m_voices[i];
        if(!voice.generation)
            continue;
        voice.virtualized = true;
        const Slot& slot = m_slots[i];
        if(slot.cancelled.load(MemoryOrder::acquire))
            continue;
        if(slot.stream != s_NoStream){
            const AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
            voice.streamFrames = slot.streamReady.load(MemoryOrder::acquire) ? stream.availableFrames() : AudioStreamLane::s_PendingBuffer;
            if(voice.streamFrames == AudioStreamLane::s_PendingBuffer || !voice.streamFrames || stream.m_error.load(MemoryOrder::acquire) != AudioError::None)
                continue;
            if(voice.streamFrames < 2u && voice.position % AudioVoice::s_FrameUnits && (voice.looping || voice.length - voice.position > AudioVoice::s_FrameUnits))
                continue;
        }
        if(voice.paused || (!voice.rampRemaining && voice.left == 0.0f && voice.right == 0.0f))
            continue;

        u32 at = 0u;
        if(count < m_renderLimit){
            at = count;
            ++count;
            while(at){
                const u32 parent = (at - 1u) / 2u;
                if(!outranks(m_selection[parent], i))
                    break;
                m_selection[at] = m_selection[parent];
                at = parent;
            }
        }
        else{
            if(!outranks(i, m_selection[0u]))
                continue;
            while(2u * at + 1u < count){
                u32 child = 2u * at + 1u;
                if(child + 1u < count && outranks(m_selection[child], m_selection[child + 1u]))
                    ++child;
                if(!outranks(i, m_selection[child]))
                    break;
                m_selection[at] = m_selection[child];
                at = child;
            }
        }
        m_selection[at] = i;
    }
    for(u32 i = 0u; i < count; ++i)
        m_voices[m_selection[i]].virtualized = false;
}

void AudioMixer::mix(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 end = m_published.load(MemoryOrder::acquire);
    const u64 begin = m_consumed.load(MemoryOrder::relaxed);
    for(u64 i = begin; i != end; ++i)
        apply(m_commands[i % m_commandCapacity]);
    if(begin != end)
        m_consumed.store(end, MemoryOrder::release);

    if(m_selection)
        selectVoices();
    for(u32 index = 0u; index < m_capacity; ++index){
        AudioVoice& voice = m_voices[index];
        if(voice.generation == 0u)
            continue;
        if(m_slots[index].cancelled.load(MemoryOrder::acquire)){
            retire(index);
            continue;
        }
        AudioVoiceState::Enum state = AudioVoiceState::Paused;
        const u32 stream = m_slots[index].stream;
        if(stream != s_NoStream){
            AudioStreamLane& lane = m_streams.m_lanes[stream];
            if(!m_selection)
                voice.streamFrames = m_slots[index].streamReady.load(MemoryOrder::acquire) ? lane.availableFrames() : AudioStreamLane::s_PendingBuffer;
            state = voice.mix(lane, voice.virtualized ? interleaved : m_dsp.input(voice.bus, interleaved));
        }
        else if(!voice.paused){
            voice.mix(voice.virtualized ? interleaved : m_dsp.input(voice.bus, interleaved));
            state = voice.position == voice.length ? AudioVoiceState::Stopped : AudioVoiceState::Playing;
        }
        if(state == AudioVoiceState::Stopped){
            retire(index);
            continue;
        }
        if(state == AudioVoiceState::Playing && voice.virtualized)
            state = AudioVoiceState::Virtual;
        m_slots[index].snapshot.store({ state, voice.sourceFrame() }, MemoryOrder::release);
    }

    m_dsp.process(interleaved);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

