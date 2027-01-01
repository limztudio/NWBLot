// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"
#include "samples.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioMixer::retire(const u32 index)noexcept{
    AudioVoice& voice = m_voices[index];
    const u32 frame = voice.sourceFrame();
    voice = {};
    m_live.erase(index);
    m_selectedCount = s_NoSlot;
    m_slots[index].gainAction = s_NoAction;
    m_timeline.stale = true;
    const Retirements previous = m_retirements.load(MemoryOrder::relaxed);
    const u16 slot = static_cast<u16>(index);
    m_retirements.store({ previous.count, previous.latest, slot }, MemoryOrder::relaxed);
    m_slots[index].snapshot.store({ AudioVoiceState::Stopped, frame }, MemoryOrder::release);
    m_retirements.store({ previous.count + 1u, slot }, MemoryOrder::release);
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
        m_live.insert(index);
        m_slots[index].scheduled = false;
        m_slots[index].gainAction = s_NoAction;
        if(command.acoustics)
            m_acousticsActive = true;
        if(m_acousticsActive){
            AcousticVoice& lane = m_acoustics.voices[index];
            lane.set(command.acoustics ? lane.initial : AudioAcousticMix{}, true);
        }
        const AudioClip& clip = m_slots[index].clip;
        const SIMDVectorSingle gains = AudioVoice::ChannelGains(command.volume, command.pan, command.spatial);
        const u32 rate = clip.sampleRate();
        voice = {
            .samples = clip.samples(),
            .generation = command.generation,
            .position = command.argument * AudioVoice::s_FrameUnits,
            .step = AudioVoice::PlaybackStep(rate, command.pitch),
            .length = clip.frameCount() * AudioVoice::s_FrameUnits,
            .sampleRate = rate,
            .channels = static_cast<u8>(clip.channels()),
            .bus = command.bus,
            .priority = command.priority,
            .spatial = command.spatial,
            .looping = command.looping,
            .paused = command.paused,
            .pitch = command.pitch,
            .left = VectorGetX(gains),
            .right = VectorGetY(gains),
        };
        break;
    }
    case AudioMixerOperation::Mix:
    case AudioMixerOperation::Automate:{
        const b8 gainsChanged = voice.setMix(command.volume, command.pan, command.pitch, command.spatial, command.operation == AudioMixerOperation::Automate, command.argument, m_slots[index].scheduled);
        if(!gainsChanged)
            return;
        break;
    }
    case AudioMixerOperation::Start: m_slots[index].scheduled = false; break;
    case AudioMixerOperation::Stop: retire(index); break;
    case AudioMixerOperation::Pause: voice.paused = true; break;
    case AudioMixerOperation::Resume: voice.paused = false; break;
    case AudioMixerOperation::Acoustics:
        m_acousticsActive = true;
        m_acoustics.voices[index].set({ command.volume, command.pan }, m_slots[index].scheduled || voice.paused);
        return;
    case AudioMixerOperation::Seek:
        if(m_acousticsActive)
            m_acoustics.voices[index].filtering = false;
        voice.position = command.argument * AudioVoice::s_FrameUnits;
        if(m_slots[index].stream != s_NoStream)
            m_streams.m_lanes[m_slots[index].stream].seek(command.argument);
        return;
    case AudioMixerOperation::Looping: voice.looping = command.argument != 0u; return;
    case AudioMixerOperation::Priority: voice.priority = static_cast<u8>(command.argument); break;
    case AudioMixerOperation::Route: voice.bus = static_cast<u8>(command.argument); return;
    default: break;
    }
    m_selectedCount = s_NoSlot;
}

void AudioMixer::receive(const Command& command, const u64 frame)noexcept{
    if(command.operation == AudioMixerOperation::ClearTimeline){
        m_selectedCount = s_NoSlot;
        while(m_timeline.count){
            const u16 index = m_timeline.heap[--m_timeline.count];
            TimedAction& action = m_timeline.actions[index];
            const Command& target = action.command;
            if(target.index != s_NoSlot && m_slots[target.index].gainAction == index){
                m_voices[target.index].gain = gainRamp(target.index, frame).current();
                m_slots[target.index].gainAction = s_NoAction;
            }
            const b8 futureStart = target.operation == AudioMixerOperation::Start || (target.operation == AudioMixerOperation::FadeIn && m_voices[target.index].paused);
            if(futureStart && m_voices[target.index].generation == target.generation)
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
    if(m_diagnostics.m_active){
        AudioMixerReport& report = *m_diagnostics.m_active;
        report.peakTimeline = Max(report.peakTimeline, m_timeline.count);
        if(action.frame && action.frame < frame)
            ++report.lateActions;
    }
    if(action.frame <= frame)
        dispatch(frame);
}

AudioGainRamp AudioMixer::gainRamp(const u32 index, const u64 frame)const noexcept{
    const f32 gain = m_voices[index].gain;
    const u16 id = m_slots[index].gainAction;
    if(id == s_NoAction)
        return { gain, gain };
    const TimedAction& action = m_timeline.actions[id];
    const u32 remaining = action.frame > frame ? static_cast<u32>(action.frame - frame) : 0u;
    return { gain, action.command.volume, action.command.argument, remaining };
}

b8 AudioMixer::applyGain(const u16 index, const u64 frame)noexcept{
    TimedAction& action = m_timeline.actions[index];
    Command& command = action.command;
    AudioVoice& voice = m_voices[command.index];
    if(voice.generation != command.generation)
        return false;
    Slot& slot = m_slots[command.index];
    const b8 ending = command.operation == AudioMixerOperation::EndGain || command.operation == AudioMixerOperation::EndFadeOut;
    if(ending && slot.gainAction != index)
        return false;

    m_selectedCount = s_NoSlot;
    const b8 stop = command.operation == AudioMixerOperation::FadeOut || command.operation == AudioMixerOperation::EndFadeOut;
    const b8 start = command.operation == AudioMixerOperation::FadeIn;
    if(start){
        voice.paused = false;
        if(!slot.scheduled)
            slot.snapshot.store({ AudioVoiceState::Pending, voice.sourceFrame() }, MemoryOrder::release);
    }
    if(!ending && slot.gainAction != s_NoAction)
        m_timeline.stale = true;
    if(!ending && command.argument && frame <= Limit<u64>::s_Max - command.argument){
        voice.gain = start ? 0.0f : gainRamp(command.index, frame).current();
        slot.gainAction = index;
        action.frame = frame + command.argument;
        command.operation = stop ? AudioMixerOperation::EndFadeOut : AudioMixerOperation::EndGain;
        m_timeline.push(index);
        return true;
    }
    slot.gainAction = s_NoAction;
    voice.gain = command.volume;
    if(stop)
        retire(command.index);
    return false;
}

void AudioMixer::dispatch(const u64 frame)noexcept{
    while(m_timeline.count && m_timeline.actions[m_timeline.heap[0u]].frame <= frame){
        const u16 index = m_timeline.pop();
        TimedAction& action = m_timeline.actions[index];
        Command& command = action.command;
        if(command.operation >= AudioMixerOperation::Gain && command.operation <= AudioMixerOperation::EndFadeOut){
            if(!applyGain(index, frame))
                action.order.store(0u, MemoryOrder::release);
            continue;
        }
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
    const f32 gainA = Max(first.left, first.right) * (m_slots[a].gainAction == s_NoAction ? first.gain : Max(first.gain, m_timeline.actions[m_slots[a].gainAction].command.volume));
    const f32 gainB = Max(second.left, second.right) * (m_slots[b].gainAction == s_NoAction ? second.gain : Max(second.gain, m_timeline.actions[m_slots[b].gainAction].command.volume));
    if(gainA != gainB)
        return gainA > gainB;
    return first.generation < second.generation;
}

b8 AudioMixer::refreshStream(const u16 index, const AudioStreamLane& lane)noexcept NWB_AUDIO_NONBLOCKING{
    AudioVoice& voice = m_voices[index];
    voice.streamFrames = m_slots[index].streamReady.load(MemoryOrder::acquire) ? lane.availableFrames() : AudioStreamLane::s_PendingBuffer;
    if(voice.streamFrames == AudioStreamLane::s_PendingBuffer || !voice.streamFrames || lane.m_error.load(MemoryOrder::acquire) != AudioError::None)
        return false;
    if(voice.streamFrames < 2u && voice.position % AudioVoice::s_FrameUnits && (voice.looping || voice.length - voice.position > AudioVoice::s_FrameUnits))
        return false;
    return true;
}

void AudioMixer::selectVoices()noexcept NWB_AUDIO_NONBLOCKING{
    static_assert(AudioStreamingPool::s_MaxStreams <= sizeof(m_rankedStreams) * 8u);
    if(m_selectedCount != s_NoSlot){
        u32 i = 0u;
        while(i < m_selectedCount && !m_slots[m_selection[i]].cancelled.load(MemoryOrder::acquire))
            ++i;
        if(i == m_selectedCount){
            u64 pending = m_rankedStreams;
            while(pending){
                const AudioStreamLane& lane = m_streams.m_lanes[CountTrailingZeros(pending)];
                if(refreshStream(lane.m_rankedVoice, lane) != lane.m_rankedReady)
                    break;
                pending &= pending - 1u;
            }
            if(!pending)
                return;
        }
    }

    m_rankedStreams = 0u;
    b8 stable = true;
    u32 count = 0u;
    for(auto voices = m_live.cursor(); voices.advance();){
        const u16 i = voices.index;
        AudioVoice& voice = m_voices[i];
        voice.virtualized = true;
        const Slot& slot = m_slots[i];
        if(slot.scheduled || slot.cancelled.load(MemoryOrder::acquire))
            continue;
        if(slot.stream != s_NoStream){
            const u64 bit = 1ull << slot.stream;
            if(m_rankedStreams & bit)
                stable = false;
            m_rankedStreams |= bit;
            AudioStreamLane& lane = m_streams.m_lanes[slot.stream];
            lane.m_rankedVoice = i;
            lane.m_rankedReady = refreshStream(i, lane);
            if(!lane.m_rankedReady)
                continue;
        }
        if(voice.paused || (voice.gain == 0.0f && slot.gainAction == s_NoAction))
            continue;
        if(voice.left == 0.0f && voice.right == 0.0f){
            if(!voice.rampRemaining)
                continue;
            stable = false;
        }
        if(m_live.count <= m_renderLimit){
            m_selection[count++] = i;
            continue;
        }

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
    m_selectedCount = stable ? static_cast<u16>(count) : s_NoSlot;
}

FOUNDATION_NOINLINE b8 AudioMixer::mixPair(VoiceSet::Cursor& voices, const Span<f32> output, const u64 duration)noexcept NWB_AUDIO_NONBLOCKING{
    const u16 index = voices.index;
    auto next = voices;
    if(m_slots[index].gainAction != s_NoAction || !next.advance())
        return false;
    AudioVoice& first = m_voices[index];
    AudioVoice& second = m_voices[next.index];
    const Slot& slot = m_slots[next.index];
    if(
        first.bus != second.bus || first.channels != second.channels || slot.stream != s_NoStream
        || slot.scheduled || slot.gainAction != s_NoAction || !second.steadyPcm(duration)
        || (m_acousticsActive && m_acoustics.voices[next.index].enabled()) || slot.cancelled.load(MemoryOrder::acquire)
    )
        return false;

    const u32 a = first.sourceFrame();
    const u32 b = second.sourceFrame();
    const Span<const f32> sourceA = first.samples.subspan(static_cast<usize>(a) * first.channels);
    const Span<const f32> sourceB = second.samples.subspan(static_cast<usize>(b) * second.channels);
    const SIMDVectorSingle gainA = first.heldGains();
    const SIMDVectorSingle gainB = second.heldGains();
    const auto add = [&](const usize offset, const SIMDVectorSingle x, const SIMDVectorSingle y)noexcept{
        const Span<f32> destination = output.subspan(offset, 4u);
        const SIMDVectorSingle sum = VectorMultiplyAdd(x, gainA, LoadAudioSamples<4u>(destination));
        StoreAudioSamples<4u>(destination, VectorMultiplyAdd(y, gainB, sum));
    };
    if(first.channels == 1u){
        for(usize i = 0u; i < output.size(); i += 8u){
            const SIMDVectorSingle x = LoadAudioSamples<4u>(sourceA.subspan(i / s_AudioChannels));
            const SIMDVectorSingle y = LoadAudioSamples<4u>(sourceB.subspan(i / s_AudioChannels));
            add(i, VectorSwizzle<0, 0, 1, 1>(x), VectorSwizzle<0, 0, 1, 1>(y));
            add(i + 4u, VectorSwizzle<2, 2, 3, 3>(x), VectorSwizzle<2, 2, 3, 3>(y));
        }
    }
    else{
        for(usize i = 0u; i < output.size(); i += 4u)
            add(i, LoadAudioSamples<4u>(sourceA.subspan(i)), LoadAudioSamples<4u>(sourceB.subspan(i)));
    }

    first.position += duration;
    second.position += duration;
    const u32 frames = static_cast<u32>(output.size() / s_AudioChannels);
    m_slots[index].snapshot.store({ AudioVoiceState::Playing, a + frames }, MemoryOrder::release);
    m_slots[next.index].snapshot.store({ AudioVoiceState::Playing, b + frames }, MemoryOrder::release);
    voices = next;
    return true;
}

void AudioMixer::mixRange(const Span<f32> interleaved, const u64 frame, const b8 discard)noexcept NWB_AUDIO_NONBLOCKING{
    if(m_dsp.m_snapshotCancelled.load(MemoryOrder::acquire))
        m_dsp.restoreLevels();
    const b8 skipDry = discard && !m_diagnostics.m_active && !m_dsp.m_plans[m_dsp.m_active].effectCount;
    const usize frames = interleaved.size() / s_AudioChannels;
    const b8 pairable = !m_selection && m_live.count > 1u && frames >= 32u && frames % 4u == 0u;
    const u64 duration = frames * AudioVoice::s_FrameUnits;
    AudioResampleCache cache;
    if(m_selection)
        selectVoices();
    for(auto voices = m_live.cursor(); voices.advance();){
        const u16 index = voices.index;
        AudioVoice& voice = m_voices[index];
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
        const b8 acoustic = m_acousticsActive && m_acoustics.voices[index].enabled();
        const b8 bypass = voice.virtualized || voice.paused || (!acoustic && (skipDry || voice.muted() || m_dsp.silentInput(voice.bus)));
        const Span<f32> output = bypass ? interleaved : m_dsp.input(voice.bus, interleaved);
        const b8 process = acoustic && !bypass;
        const Span<f32> samples = process ? m_acoustics.scratch(output.size()) : output;
        u32 rendered = 0u;
        if(stream != s_NoStream){
            AudioStreamLane& lane = m_streams.m_lanes[stream];
            if(!m_selection)
                voice.streamFrames = m_slots[index].streamReady.load(MemoryOrder::acquire) ? lane.availableFrames() : AudioStreamLane::s_PendingBuffer;
            const AudioGainRamp envelope = bypass ? AudioGainRamp{ .target = 0.0f } : gainRamp(index, frame);
            const auto mixed = voice.mix(lane, samples, envelope, cache, m_diagnostics.m_active);
            state = mixed.state;
            rendered = mixed.frames;
            if(m_diagnostics.m_active && state == AudioVoiceState::Stopped && lane.m_error.load(MemoryOrder::acquire) != AudioError::None)
                ++m_diagnostics.m_active->streamErrors;
        }
        else if(!voice.paused){
            if(bypass || (!process && voice.gain == 0.0f && m_slots[index].gainAction == s_NoAction))
                voice.skip(static_cast<u32>(samples.size() / s_AudioChannels));
            else{
                if(pairable && !process && voice.steadyPcm(duration) && mixPair(voices, samples, duration))
                    continue;
                rendered = voice.mix(samples, gainRamp(index, frame), cache);
            }
            state = voice.position == voice.length ? AudioVoiceState::Stopped : AudioVoiceState::Playing;
        }
        if(process){
            const usize count = state == AudioVoiceState::Stopped ? rendered * s_AudioChannels : output.size();
            if(count)
                m_acoustics.route(index, output.first(count));
        }
        else if(acoustic && voice.virtualized){
            AcousticVoice& lane = m_acoustics.voices[index];
            lane.set(lane.target, true);
        }
        if(state == AudioVoiceState::Stopped){
            retire(index);
            continue;
        }
        if(state == AudioVoiceState::Playing && voice.virtualized)
            state = AudioVoiceState::Virtual;
        m_slots[index].snapshot.store({ state, voice.sourceFrame() }, MemoryOrder::release);
    }

    if(m_acousticsActive && m_acoustics.tail)
        m_acoustics.process(m_dsp.input(m_acoustics.bus, interleaved));
    m_dsp.process(interleaved, m_diagnostics);
}

void AudioMixer::mix(const Span<f32> interleaved, const b8 discard)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 firstFrame = m_renderHead.load(MemoryOrder::relaxed);
    const u64 lastFrame = firstFrame + interleaved.size() / s_AudioChannels;
    const u64 end = m_published.load(MemoryOrder::acquire);
    m_renderHead.store(lastFrame, MemoryOrder::release);
    const u64 begin = m_consumed.load(MemoryOrder::relaxed);
    m_diagnostics.begin(firstFrame, static_cast<u32>(lastFrame - firstFrame), m_dsp.m_config.busCount, static_cast<u32>(end - begin));
    if(m_diagnostics.m_active)
        m_diagnostics.m_active->peakTimeline = Max(m_diagnostics.m_active->peakTimeline, m_timeline.count);
    for(u64 i = begin; i != end; ++i)
        receive(m_commands[commandIndex(i)], firstFrame);
    if(begin != end)
        m_consumed.store(end, MemoryOrder::release);

    FOUNDATION_MEMSET(interleaved.data(), 0, interleaved.size_bytes());
    const Span<const AudioVoice> voices(m_voices.get(), m_capacity);
    m_timeline.prune(voices, { m_slots.get(), m_capacity });
    u64 cursor = firstFrame;
    while(cursor < lastFrame){
        u64 boundary = lastFrame;
        if(m_timeline.count)
            boundary = Min(boundary, m_timeline.actions[m_timeline.heap[0u]].frame);
        const usize offset = static_cast<usize>(cursor - firstFrame) * s_AudioChannels;
        const usize count = static_cast<usize>(boundary - cursor) * s_AudioChannels;
        mixRange(interleaved.subspan(offset, count), cursor, discard);
        cursor = boundary;
        dispatch(cursor);
        m_timeline.prune(voices, { m_slots.get(), m_capacity });
    }
    m_diagnostics.finish();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

