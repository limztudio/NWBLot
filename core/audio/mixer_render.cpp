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
    m_timeline.stale = true;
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
        m_slots[index].scheduled = false;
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
        voice.setMix(command.volume, command.pan, command.pitch, command.spatial, command.operation == AudioMixerOperation::Automate, command.argument, m_slots[index].scheduled);
        break;
    case AudioMixerOperation::Start: m_slots[index].scheduled = false; break;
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

void AudioMixer::receive(const Command& command, const u64 frame)noexcept{
    if(command.operation == AudioMixerOperation::ClearTimeline){
        while(m_timeline.count){
            TimedAction& action = m_timeline.actions[m_timeline.heap[--m_timeline.count]];
            const Command& target = action.command;
            if(target.operation == AudioMixerOperation::Start && m_voices[target.index].generation == target.generation)
                retire(target.index);
            action.order.store(0u, MemoryOrder::release);
        }
        return;
    }
    if(command.operation != AudioMixerOperation::Schedule){
        apply(command);
        return;
    }

    const u16 index = static_cast<u16>(command.argument);
    TimedAction& action = m_timeline.actions[index];
    Command& target = action.command;
    if(target.operation == AudioMixerOperation::Play){
        apply(target);
        m_slots[target.index].scheduled = true;
        target.operation = AudioMixerOperation::Start;
    }
    else if(target.index != s_NoSlot && m_voices[target.index].generation != target.generation){
        action.order.store(0u, MemoryOrder::release);
        return;
    }
    m_timeline.push(index);
    if(action.frame <= frame)
        dispatch(frame);
}

void AudioMixer::dispatch(const u64 frame)noexcept{
    while(m_timeline.count && m_timeline.actions[m_timeline.heap[0u]].frame <= frame){
        const u16 index = m_timeline.pop();
        TimedAction& action = m_timeline.actions[index];
        Command& command = action.command;
        apply(command);
        if(command.index != s_NoSlot && m_voices[command.index].generation == command.generation){
            const AudioVoice& voice = m_voices[command.index];
            Slot& slot = m_slots[command.index];
            AudioVoiceState::Enum state = slot.snapshot.load(MemoryOrder::relaxed).state;
            if(slot.scheduled)
                state = AudioVoiceState::Scheduled;
            else if(voice.paused)
                state = AudioVoiceState::Paused;
            else if(state == AudioVoiceState::Paused || state == AudioVoiceState::Scheduled || (command.operation == AudioMixerOperation::Seek && slot.stream != s_NoStream))
                state = AudioVoiceState::Pending;
            slot.snapshot.store({ state, voice.sourceFrame() }, MemoryOrder::release);

            if(action.stopTime){
                command.operation = AudioMixerOperation::Stop;
                action.frame = action.stopTime;
                action.stopTime = 0u;
                m_timeline.push(index);
                continue;
            }
        }
        action.order.store(0u, MemoryOrder::release);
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
        if(slot.scheduled || slot.cancelled.load(MemoryOrder::acquire))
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

void AudioMixer::mixRange(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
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
        if(m_slots[index].scheduled){
            m_slots[index].snapshot.store({ AudioVoiceState::Scheduled, voice.sourceFrame() }, MemoryOrder::release);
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

void AudioMixer::mix(const Span<f32> interleaved, const u64 firstFrame)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 lastFrame = firstFrame + interleaved.size() / s_AudioChannels;
    const u64 end = m_published.load(MemoryOrder::acquire);
    m_renderHead.store(lastFrame, MemoryOrder::release);
    const u64 begin = m_consumed.load(MemoryOrder::relaxed);
    for(u64 i = begin; i != end; ++i)
        receive(m_commands[i % m_commandCapacity], firstFrame);
    if(begin != end)
        m_consumed.store(end, MemoryOrder::release);

    const Span<const AudioVoice> voices(m_voices.get(), m_capacity);
    m_timeline.prune(voices);
    u64 cursor = firstFrame;
    while(cursor < lastFrame){
        u64 boundary = lastFrame;
        if(m_timeline.count)
            boundary = Min(boundary, m_timeline.actions[m_timeline.heap[0u]].frame);
        const usize offset = static_cast<usize>(cursor - firstFrame) * s_AudioChannels;
        const usize count = static_cast<usize>(boundary - cursor) * s_AudioChannels;
        mixRange(interleaved.subspan(offset, count));
        cursor = boundary;
        dispatch(cursor);
        m_timeline.prune(voices);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

