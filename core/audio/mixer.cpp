// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"

#include <global/atomic_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_mixer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_MaxCommands = 65536u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 ValidVolume(const f32 volume)noexcept{
    return IsFinite(volume) && volume >= 0.0f && volume <= 1.0f;
}

[[nodiscard]] b8 ValidPan(const f32 pan)noexcept{
    return IsFinite(pan) && pan >= -1.0f && pan <= 1.0f;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u32 AudioMixer::SlotCount(const AudioMixerConfig& config)noexcept{
    return config.maxVoices + Min(config.commandCapacity, s_ReplacementSlots);
}

usize AudioMixer::RequiredBytes(const AudioMixerConfig& config){
    if(config.maxVoices == 0u || config.maxVoices > s_AudioMaxVoices || config.maxRenderedVoices > config.maxVoices || config.commandCapacity == 0u || config.commandCapacity > __hidden_audio_mixer::s_MaxCommands)
        return 0u;

    const usize dsp = AudioDsp::RequiredBytes(config);
    if(dsp == 0u)
        return 0u;

    const u32 capacity = SlotCount(config);
    const usize slots = Alloc::PersistentArena::StructureAlignedSize(sizeof(Slot) * capacity, alignof(Slot));
    const usize voices = Alloc::PersistentArena::StructureAlignedSize(sizeof(AudioVoice) * capacity, alignof(AudioVoice));
    const usize commands = Alloc::PersistentArena::StructureAlignedSize(sizeof(Command) * config.commandCapacity, alignof(Command));
    const usize selection = config.maxRenderedVoices && config.maxRenderedVoices < config.maxVoices ? Alloc::PersistentArena::StructureAlignedSize(sizeof(u16) * config.maxRenderedVoices, alignof(u16)) : 0u;
    const usize masks = Alloc::PersistentArena::StructureAlignedSize(3u * sizeof(u64) * VoiceSet::WordCount(capacity), alignof(u64));
    return slots + voices + commands + selection + dsp + masks;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AudioMixer::Command, AudioError::Enum> AudioMixer::ResolveMix(const MixSettings& settings, const u32 sampleRate)noexcept{
    if(!__hidden_audio_mixer::ValidVolume(settings.volume) || !__hidden_audio_mixer::ValidPan(settings.pan) || !IsFinite(settings.pitch) || settings.pitch <= 0.0f)
        return MakeUnexpected(AudioError::InvalidVoiceParameters);

    Command result;
    result.volume = settings.volume;
    result.pan = settings.pan;
    result.pitch = settings.pitch;
    result.spatial = settings.spatial.enabled;
    if(result.spatial){
        const AudioSpatialMix& spatial = settings.spatial;
        if(!__hidden_audio_mixer::ValidVolume(spatial.gain) || !__hidden_audio_mixer::ValidPan(spatial.pan) || !IsFinite(spatial.doppler) || spatial.doppler <= 0.0f)
            return MakeUnexpected(AudioError::InvalidVoiceParameters);
        result.volume *= spatial.gain;
        result.pan = Min(1.0f, Max(-1.0f, settings.pan + spatial.pan));
        result.pitch *= spatial.doppler;
    }
    if(!IsFinite(result.pitch) || result.pitch <= 0.0f || (sampleRate && AudioVoice::PlaybackStep(sampleRate, result.pitch) == 0u))
        return MakeUnexpected(AudioError::InvalidVoiceParameters);
    return result;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioMixer::RequiredStreamingBytes(const AudioStreamingConfig& config){
    return AudioStreamingPool::RequiredBytes(config);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AudioVoiceHandle, AudioError::Enum> AudioMixer::play(const AudioClip& clip, const AudioVoiceParams& params)noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(!clip.valid())
        return MakeUnexpected(AudioError::InvalidClip);
    if(!m_dsp.validBus(params.bus))
        return MakeUnexpected(AudioError::InvalidBus);

    if(params.startFrame >= clip.frameCount())
        return MakeUnexpected(AudioError::InvalidVoiceParameters);

    const auto mix = ResolveMix({ params.volume, params.pan, params.pitch, params.spatial }, clip.sampleRate());
    if(!mix)
        return MakeUnexpected(mix.error());
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    const auto admission = admit(params, false);
    if(!admission)
        return MakeUnexpected(admission.error());
    releaseStream(admission->index);
    m_slots[admission->index].clip = clip;
    return publishVoice(*admission, params, *mix);
}

Expected<void, AudioError::Enum> AudioMixer::prepareStreaming(const AudioStreamingConfig& config){
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    return m_streams.prepare(config);
}

Expected<AudioVoiceHandle, AudioError::Enum> AudioMixer::playStream(const IAudioStreamSource& source, const Name& path, const AudioVoiceParams& params){
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(path == s_NameNone)
        return MakeUnexpected(AudioError::InvalidStream);
    if(!m_dsp.validBus(params.bus))
        return MakeUnexpected(AudioError::InvalidBus);

    const auto mix = ResolveMix({ params.volume, params.pan, params.pitch, params.spatial }, 0u);
    if(!mix)
        return MakeUnexpected(mix.error());
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    const auto admission = admit(params, true);
    if(!admission)
        return MakeUnexpected(admission.error());
    if(m_streams.m_capacity == 0u){
        if(const auto started = m_streams.prepare({}); !started)
            return MakeUnexpected(started.error());
    }

    const u16 index = admission->index;
    Slot& slot = m_slots[index];
    releaseStream(index);
    slot.clip = {};
    slot.stream = admission->stream;
    m_streamed.insert(index);
    AudioStreamLane& lane = m_streams.m_lanes[slot.stream];
    const AudioStreamLane::Reservation reservation{ AddressOf(source), path, params.startFrame, index, params.looping };
    if(admission->transfer)
        lane.m_waiting = reservation;
    else
        lane.assign(reservation);
    return publishVoice(*admission, params, *mix);
}

Expected<usize, AudioError::Enum> AudioMixer::serviceStreams(CpuTaskScheduler& scheduler){
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    usize submitted = 0u;
    for(auto slots = m_streamed.cursor(); slots.advance();){
        const u16 i = slots.index;
        const Slot& slot = m_slots[i];
        if(slot.superseded || slot.retiring() || slot.snapshot.load(MemoryOrder::acquire).state == AudioVoiceState::Stopped)
            continue;
        if(!slot.streamReady.load(MemoryOrder::relaxed) && !acquireStream(i))
            continue;

        const auto result = m_streams.m_lanes[slot.stream].service(scheduler);
        if(!result)
            return MakeUnexpected(result.error());
        if(*result)
            ++submitted;
    }
    return submitted;
}

Expected<AudioStreamSnapshot, AudioError::Enum> AudioMixer::streamSnapshot(const AudioVoiceHandle handle)const noexcept{
    if(const auto result = snapshot(handle); !result)
        return MakeUnexpected(result.error());
    const u32 stream = m_slots[handle.index].stream;
    if(stream == s_NoStream)
        return MakeUnexpected(AudioError::InvalidStream);
    if(!m_slots[handle.index].streamReady.load(MemoryOrder::relaxed))
        return AudioStreamSnapshot{};
    return m_streams.m_lanes[stream].snapshot();
}

Expected<void, AudioError::Enum> AudioMixer::detachStreamSource(const IAudioStreamSource& source)noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());

    for(u32 i = 0u; i < m_streams.m_capacity; ++i){
        AudioStreamLane& stream = m_streams.m_lanes[i];
        if(stream.m_waiting.source == AddressOf(source)){
            m_slots[stream.m_waiting.index].cancelled.store(true, MemoryOrder::release);
            stream.m_waiting = {};
        }
        if(stream.m_source == AddressOf(source)){
            if(stream.m_owner != s_NoSlot)
                m_slots[stream.m_owner].cancelled.store(true, MemoryOrder::release);
            stream.cancelRead(true);
        }
    }
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::stop(const AudioVoiceHandle handle)noexcept{
    return enqueue(handle, AudioMixerOperation::Stop);
}

Expected<void, AudioError::Enum> AudioMixer::cancel(const AudioVoiceHandle handle)noexcept{
    const auto current = snapshot(handle);
    if(!current)
        return MakeUnexpected(current.error());
    if(current->state != AudioVoiceState::Stopped){
        Slot& slot = m_slots[handle.index];
        slot.cancelled.store(true, MemoryOrder::release);
        if(slot.stream != s_NoStream && slot.streamReady.load(MemoryOrder::relaxed))
            m_streams.m_lanes[slot.stream].cancelRead(false);
    }
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::pause(const AudioVoiceHandle handle)noexcept{
    return enqueue(handle, AudioMixerOperation::Pause);
}

Expected<void, AudioError::Enum> AudioMixer::resume(const AudioVoiceHandle handle)noexcept{
    return enqueue(handle, AudioMixerOperation::Resume);
}

Expected<void, AudioError::Enum> AudioMixer::stopAt(const AudioVoiceHandle handle, const u64 time)noexcept{
    return enqueue(handle, AudioMixerOperation::Stop, 0u, time);
}

Expected<void, AudioError::Enum> AudioMixer::pauseAt(const AudioVoiceHandle handle, const u64 time)noexcept{
    return enqueue(handle, AudioMixerOperation::Pause, 0u, time);
}

Expected<void, AudioError::Enum> AudioMixer::resumeAt(const AudioVoiceHandle handle, const u64 time)noexcept{
    return enqueue(handle, AudioMixerOperation::Resume, 0u, time);
}

Expected<void, AudioError::Enum> AudioMixer::seekAt(const AudioVoiceHandle handle, const u32 sourceFrame, const u64 time)noexcept{
    return enqueue(handle, AudioMixerOperation::Seek, sourceFrame, time);
}

Expected<void, AudioError::Enum> AudioMixer::setVolume(const AudioVoiceHandle handle, const f32 volume)noexcept{
    return updateMix(handle, &MixSettings::volume, volume);
}

Expected<void, AudioError::Enum> AudioMixer::setPan(const AudioVoiceHandle handle, const f32 pan)noexcept{
    return updateMix(handle, &MixSettings::pan, pan);
}

Expected<void, AudioError::Enum> AudioMixer::setPitch(const AudioVoiceHandle handle, const f32 pitch)noexcept{
    return updateMix(handle, &MixSettings::pitch, pitch);
}

Expected<void, AudioError::Enum> AudioMixer::setMix(const AudioVoiceHandle handle, const AudioVoiceMix& mix, const u32 frames)noexcept{
    if(const auto result = checkVoice(handle); !result)
        return MakeUnexpected(result.error());

    const MixSettings settings{ mix.volume, mix.pan, mix.pitch, m_slots[handle.index].settings.spatial };
    return enqueueMix(handle, settings, AudioMixerOperation::Automate, frames);
}

Expected<void, AudioError::Enum> AudioMixer::setSpatial(const AudioVoiceHandle handle, const AudioSpatialMix& spatial)noexcept{
    return updateMix(handle, &MixSettings::spatial, spatial);
}

Expected<void, AudioError::Enum> AudioMixer::seek(const AudioVoiceHandle handle, const u32 sourceFrame)noexcept{
    return enqueue(handle, AudioMixerOperation::Seek, sourceFrame);
}

Expected<void, AudioError::Enum> AudioMixer::setLooping(const AudioVoiceHandle handle, const b8 looping)noexcept{
    return enqueue(handle, AudioMixerOperation::Looping, looping);
}

Expected<void, AudioError::Enum> AudioMixer::setPriority(const AudioVoiceHandle handle, const u32 priority)noexcept{
    return enqueue(handle, AudioMixerOperation::Priority, priority);
}

Expected<void, AudioError::Enum> AudioMixer::setBus(const AudioVoiceHandle handle, const u32 bus)noexcept{
    return enqueue(handle, AudioMixerOperation::Route, bus);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void, AudioError::Enum> AudioMixer::setGraph(const AudioDspGraph& graph)noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);
    if(const auto result = m_dsp.stage(graph); !result)
        return MakeUnexpected(result.error());

    publish({ .operation = AudioMixerOperation::Graph });
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::setSnapshot(const Span<const AudioBusLevel> levels, const u32 frames)noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);
    if(const auto result = m_dsp.stageSnapshot(levels); !result)
        return MakeUnexpected(result.error());

    publish({ .argument = frames, .operation = AudioMixerOperation::Snapshot });
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::cancelSnapshot()noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    m_dsp.m_snapshotCancelled.store(true, MemoryOrder::release);
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::setBusGain(const u32 bus, const f32 gain)noexcept{
    return enqueueBus(AudioMixerOperation::BusGain, bus, gain);
}

Expected<void, AudioError::Enum> AudioMixer::setBusMuted(const u32 bus, const b8 muted)noexcept{
    return enqueueBus(muted ? AudioMixerOperation::MuteBus : AudioMixerOperation::UnmuteBus, bus, 1.0f);
}

Expected<void, AudioError::Enum> AudioMixer::setBusGainAt(const u32 bus, const f32 gain, const u64 time)noexcept{
    return enqueueBus(AudioMixerOperation::BusGain, bus, gain, time);
}

Expected<void, AudioError::Enum> AudioMixer::setBusMutedAt(const u32 bus, const b8 muted, const u64 time)noexcept{
    return enqueueBus(muted ? AudioMixerOperation::MuteBus : AudioMixerOperation::UnmuteBus, bus, 1.0f, time);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AudioVoiceSnapshot, AudioError::Enum> AudioMixer::snapshot(const AudioVoiceHandle handle)const noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(!handle.valid() || handle.index >= m_capacity || m_slots[handle.index].generation != handle.generation || m_slots[handle.index].superseded)
        return MakeUnexpected(AudioError::InvalidVoice);
    return m_slots[handle.index].snapshot.load(MemoryOrder::acquire);
}

Expected<AudioMixerStats, AudioError::Enum> AudioMixer::stats()const noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());

    AudioMixerStats result;
    result.replacements = m_replacements;
    for(u32 i = 0u; i < m_timeline.capacity; ++i){
        if(m_timeline.actions[i].order.load(MemoryOrder::acquire))
            ++result.timelineEntries;
    }
    for(auto slots = m_assigned.cursor(); slots.advance();){
        const u16 i = slots.index;
        const Slot& slot = m_slots[i];
        if(slot.superseded)
            continue;
        switch(slot.snapshot.load(MemoryOrder::acquire).state){
        case AudioVoiceState::Pending: ++result.pending; break;
        case AudioVoiceState::Scheduled: ++result.scheduled; break;
        case AudioVoiceState::Playing: ++result.playing; break;
        case AudioVoiceState::Paused: ++result.paused; break;
        case AudioVoiceState::Virtual: ++result.virtualized; break;
        case AudioVoiceState::Stopped: break;
        }
    }
    return result;
}

Expected<usize, AudioError::Enum> AudioMixer::collectFinished()noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());

    const Retirements retired = m_retirements.load(MemoryOrder::acquire);
    const u32 outstanding = m_admissions - retired.count;
    if(retired.pending == s_NoSlot && m_assigned.count == outstanding)
        return 0u;

    const auto collect = [this](const u16 index)noexcept -> usize{
        Slot& slot = m_slots[index];
        m_assigned.erase(index);
        if(!slot.clip.valid() && slot.stream == s_NoStream)
            return 0u;
        releaseStream(index);
        slot.clip = {};
        return 1u;
    };
    if(retired.pending == s_NoSlot && m_assigned.count == outstanding + 1u && m_assigned.contains(retired.latest) && m_slots[retired.latest].snapshot.load(MemoryOrder::acquire).state == AudioVoiceState::Stopped)
        return collect(retired.latest);

    usize collected = 0u;
    for(auto slots = m_assigned.cursor(); slots.advance();){
        if(m_slots[slots.index].snapshot.load(MemoryOrder::acquire).state == AudioVoiceState::Stopped)
            collected += collect(slots.index);
    }
    return collected;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void, AudioError::Enum> AudioMixer::prepare(Alloc::PersistentArena& arena, const AudioMixerConfig& config){
    const u32 capacity = SlotCount(config);
    auto slots = MakePersistentUnique<Slot[]>(arena, capacity);
    auto voices = MakePersistentUnique<AudioVoice[]>(arena, capacity);
    const u32 words = VoiceSet::WordCount(capacity);
    auto masks = MakePersistentUnique<u64[]>(arena, 3u * words);
    auto commands = MakePersistentUnique<Command[]>(arena, config.commandCapacity);
    if(!slots || !voices || !masks || !commands)
        return MakeUnexpected(AudioError::OutOfMemory);

    PersistentUniquePtr<u16[]> selection;
    if(config.maxRenderedVoices && config.maxRenderedVoices < config.maxVoices){
        selection = MakePersistentUnique<u16[]>(arena, config.maxRenderedVoices);
        if(!selection)
            return MakeUnexpected(AudioError::OutOfMemory);
    }
    if(const auto result = m_dsp.prepare(arena, config); !result)
        return MakeUnexpected(result.error());

    m_slots = Move(slots);
    m_masks = Move(masks);
    m_assigned.words = { m_masks.get(), words };
    m_streamed.words = { m_masks.get() + words, words };
    m_live.words = { m_masks.get() + 2u * words, words };
    m_voices = Move(voices);
    m_commands = Move(commands);
    m_selection = Move(selection);
    m_voiceLimit = config.maxVoices;
    m_renderLimit = config.maxRenderedVoices;
    m_capacity = capacity;
    m_commandCapacity = config.commandCapacity;
    m_producer = QueryCurrentThreadId();
    return {};
}

void AudioMixer::resetCounters()noexcept{
    m_replacements = 0u;
    m_admissions = 0u;
    m_observedRetirements = 0u;
    m_firstCandidate = 0u;
    m_selectedCount = s_NoSlot;
    m_retirements.store({}, MemoryOrder::relaxed);
    m_renderHead.store(0u, MemoryOrder::relaxed);
    m_published.store(0u, MemoryOrder::relaxed);
    m_consumed.store(0u, MemoryOrder::relaxed);
}

void AudioMixer::reset()noexcept{
    m_dsp.reset();
    if(m_diagnostics.m_session.load(MemoryOrder::relaxed))
        m_diagnostics.reset();
    m_streams.reset();
    m_timeline.reset();
    m_acousticsActive = false;
    m_acoustics.reset();
    m_assigned.clear();
    m_streamed.clear();
    m_live.clear();
    for(u32 index = 0u; index < m_capacity; ++index){
        m_voices[index] = {};
        m_slots[index].clip = {};
        m_slots[index].generation = 0u;
        m_slots[index].group = 0u;
        m_slots[index].replaces = s_NoSlot;
        m_slots[index].superseded = false;
        m_slots[index].stopping = false;
        m_slots[index].scheduled = false;
        m_slots[index].gainAction = s_NoAction;
        m_slots[index].streamReady.store(true, MemoryOrder::relaxed);
        m_slots[index].stream = s_NoStream;
        m_slots[index].settings = {};
        m_slots[index].cancelled.store(false, MemoryOrder::relaxed);
        m_slots[index].snapshot.store({}, MemoryOrder::relaxed);
    }
    resetCounters();
}

void AudioMixer::release()noexcept{
    m_acousticsActive = false;
    m_acoustics.release();
    m_timeline.release();
    m_streams.release();
    m_diagnostics.release();
    m_dsp.release();
    m_selection.reset();
    m_commands.reset();
    m_voices.reset();
    m_slots.reset();
    m_assigned = {};
    m_streamed = {};
    m_live = {};
    m_masks.reset();
    m_voiceLimit = 0u;
    m_renderLimit = 0u;
    m_capacity = 0u;
    m_commandCapacity = 0u;
    m_producer = {};
    resetCounters();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void, AudioError::Enum> AudioMixer::checkProducer()const noexcept{
    if(m_capacity == 0u)
        return MakeUnexpected(AudioError::NotRunning);
    if(QueryCurrentThreadId() != m_producer)
        return MakeUnexpected(AudioError::WrongThread);
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::checkVoice(const AudioVoiceHandle handle)const noexcept{
    const auto current = snapshot(handle);
    if(!current)
        return MakeUnexpected(current.error());
    if(current->state == AudioVoiceState::Stopped || m_slots[handle.index].cancelled.load(MemoryOrder::relaxed))
        return MakeUnexpected(AudioError::InvalidVoice);
    return {};
}

template<typename T>
Expected<void, AudioError::Enum> AudioMixer::updateMix(const AudioVoiceHandle handle, T MixSettings::*field, const T& value)noexcept{
    if(const auto result = checkVoice(handle); !result)
        return MakeUnexpected(result.error());

    MixSettings settings = m_slots[handle.index].settings;
    settings.*field = value;
    return enqueueMix(handle, settings, AudioMixerOperation::Mix, 0u);
}

Expected<void, AudioError::Enum> AudioMixer::enqueueMix(const AudioVoiceHandle handle, const MixSettings& settings, const AudioMixerOperation::Enum operation, const u32 frames)noexcept{
    Slot& slot = m_slots[handle.index];
    u32 rate = slot.clip.sampleRate();
    if(slot.stream != s_NoStream && slot.streamReady.load(MemoryOrder::relaxed)){
        const AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
        if(stream.m_opened.load(MemoryOrder::acquire))
            rate = stream.m_info.sampleRate;
    }

    auto command = ResolveMix(settings, rate);
    if(!command)
        return MakeUnexpected(command.error());
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    command->generation = handle.generation;
    command->index = static_cast<u16>(handle.index);
    command->operation = operation;
    command->argument = frames;
    slot.settings = settings;
    publish(*command);
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::enqueue(const AudioVoiceHandle handle, const AudioMixerOperation::Enum operation, const u32 argument, const u64 time)noexcept{
    if(const auto result = checkVoice(handle); !result)
        return MakeUnexpected(result.error());
    if(operation == AudioMixerOperation::Route && !m_dsp.validBus(argument))
        return MakeUnexpected(AudioError::InvalidBus);
    if(operation == AudioMixerOperation::Priority && argument > s_AudioMaxPriority)
        return MakeUnexpected(AudioError::InvalidVoiceParameters);

    Slot& slot = m_slots[handle.index];
    if(operation == AudioMixerOperation::Seek){
        u32 frames = slot.clip.frameCount();
        if(slot.stream != s_NoStream){
            const AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
            if(!slot.streamReady.load(MemoryOrder::relaxed) || !stream.m_opened.load(MemoryOrder::acquire))
                return MakeUnexpected(AudioError::StreamNotReady);
            frames = stream.m_info.frameCount;
        }
        if(argument >= frames)
            return MakeUnexpected(AudioError::InvalidSeek);
    }
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    const Command command{ .generation = handle.generation, .argument = argument, .index = static_cast<u16>(handle.index), .operation = operation };
    if(time && time > sampleClock())
        return submit(command, time);
    if(operation == AudioMixerOperation::Stop)
        slot.stopping = true;
    if(operation == AudioMixerOperation::Priority)
        slot.priority = static_cast<u8>(argument);
    if(operation == AudioMixerOperation::Looping && slot.stream != s_NoStream){
        AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
        if(slot.streamReady.load(MemoryOrder::relaxed))
            stream.m_looping.store(argument != 0u, MemoryOrder::release);
        else
            stream.m_waiting.looping = argument != 0u;
    }
    publish(command);
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::enqueueBus(const AudioMixerOperation::Enum operation, const u32 bus, const f32 gain, const u64 time)noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(!m_dsp.validBus(bus))
        return MakeUnexpected(AudioError::InvalidBus);
    if(!AudioDsp::ValidGain(gain))
        return MakeUnexpected(AudioError::InvalidDspGraph);
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    return submit({ .bus = static_cast<u8>(bus), .operation = operation, .volume = gain }, time && time > sampleClock() ? time : 0u);
}

b8 AudioMixer::queueFull(const u32 count)noexcept{
    if(m_published.load(MemoryOrder::relaxed) - m_consumed.load(MemoryOrder::acquire) + count <= m_commandCapacity)
        return false;
    ++m_diagnostics.m_commandOverflows;
    return true;
}

AudioVoiceHandle AudioMixer::publishVoice(const Admission& admission, const AudioVoiceParams& params, Command command)noexcept{
    const AudioVoiceHandle handle{ AllocateServiceIdentity(), admission.index };
    m_assigned.insert(admission.index);
    ++m_admissions;
    if(admission.victim != s_NoSlot){
        Slot& previous = m_slots[admission.victim];
        previous.superseded = true;
        if(!previous.retiring())
            ++m_replacements;
    }
    Slot& slot = m_slots[admission.index];
    slot.settings = { params.volume, params.pan, params.pitch, params.spatial };
    slot.generation = handle.generation;
    slot.group = params.group;
    slot.priority = static_cast<u8>(params.priority == s_AudioInheritPriority ? s_AudioDefaultPriority : params.priority);
    slot.replaces = admission.victim;
    slot.superseded = false;
    slot.stopping = false;
    slot.streamReady.store(!admission.transfer, MemoryOrder::relaxed);
    slot.cancelled.store(false, MemoryOrder::relaxed);
    const AudioVoiceState::Enum state = admission.action != s_NoAction && params.startTime > sampleClock() ? AudioVoiceState::Scheduled : AudioVoiceState::Pending;
    slot.snapshot.store({ state, params.startFrame }, MemoryOrder::release);
    command.generation = handle.generation;
    command.index = admission.index;
    command.argument = params.startFrame;
    command.bus = static_cast<u8>(params.bus);
    command.priority = slot.priority;
    command.looping = params.looping;
    command.paused = params.paused;
    command.acoustics = params.acoustics.enabled();
    if(command.acoustics)
        m_acoustics.voices[admission.index].initial = params.acoustics;
    if(admission.action != s_NoAction)
        schedule(admission.action, command, params.startTime, params.stopTime);
    else
        publish(command);
    return handle;
}

void AudioMixer::publish(const Command& command)noexcept{
    const u64 write = m_published.load(MemoryOrder::relaxed);
    m_commands[write % m_commandCapacity] = command;
    m_published.store(write + 1u, MemoryOrder::release);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

