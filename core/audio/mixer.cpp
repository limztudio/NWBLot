// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"

#include <global/atomic_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_mixer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_MaxVoices = 4096u;
inline constexpr u32 s_MaxCommands = 65536u;


[[nodiscard]] b8 ValidVolume(const f32 volume)noexcept{
    return IsFinite(volume) && volume >= 0.0f && volume <= 1.0f;
}

[[nodiscard]] b8 ValidPan(const f32 pan)noexcept{
    return IsFinite(pan) && pan >= -1.0f && pan <= 1.0f;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize AudioMixer::RequiredBytes(const AudioMixerConfig& config){
    if(config.maxVoices == 0u || config.maxVoices > __hidden_audio_mixer::s_MaxVoices || config.commandCapacity == 0u || config.commandCapacity > __hidden_audio_mixer::s_MaxCommands)
        return 0u;

    const usize dsp = AudioDsp::RequiredBytes(config);
    if(dsp == 0u)
        return 0u;

    const usize slots = Alloc::PersistentArena::StructureAlignedSize(sizeof(Slot) * config.maxVoices, alignof(Slot));
    const usize voices = Alloc::PersistentArena::StructureAlignedSize(sizeof(AudioVoice) * config.maxVoices, alignof(AudioVoice));
    const usize commands = Alloc::PersistentArena::StructureAlignedSize(sizeof(Command) * config.commandCapacity, alignof(Command));
    return slots + voices + commands + dsp;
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

    for(u32 index = 0u; index < m_capacity; ++index){
        Slot& slot = m_slots[index];
        if(slot.snapshot.load(MemoryOrder::acquire).state != AudioVoiceState::Stopped)
            continue;

        releaseStream(slot);
        slot.clip = clip;
        return publishVoice(index, params, *mix);
    }
    return MakeUnexpected(AudioError::VoiceLimitReached);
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

    u32 index = m_capacity;
    u32 lane = s_NoStream;
    for(u32 i = 0u; i < m_capacity; ++i){
        const Slot& slot = m_slots[i];
        if(slot.snapshot.load(MemoryOrder::acquire).state != AudioVoiceState::Stopped)
            continue;
        if(slot.stream != s_NoStream && m_streams.m_lanes[slot.stream].idle()){
            index = i;
            lane = slot.stream;
            break;
        }
        if(index == m_capacity)
            index = i;
    }
    if(index == m_capacity)
        return MakeUnexpected(AudioError::VoiceLimitReached);

    if(m_streams.m_capacity == 0u){
        if(const auto started = m_streams.prepare({}); !started)
            return MakeUnexpected(started.error());
    }
    if(lane == s_NoStream){
        for(u32 i = 0u; i < m_streams.m_capacity; ++i){
            const AudioStreamLane& stream = m_streams.m_lanes[i];
            if(!stream.m_assigned && stream.idle()){
                lane = i;
                break;
            }
        }
    }
    if(lane == s_NoStream)
        return MakeUnexpected(AudioError::StreamLimitReached);

    Slot& slot = m_slots[index];
    releaseStream(slot);
    slot.clip = {};
    slot.stream = lane;
    m_streams.m_lanes[lane].assign(source, path, params);
    return publishVoice(index, params, *mix);
}

Expected<usize, AudioError::Enum> AudioMixer::serviceStreams(CpuTaskScheduler& scheduler){
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(!m_streams.m_capacity)
        return 0u;

    usize submitted = 0u;
    for(u32 i = 0u; i < m_capacity; ++i){
        const Slot& slot = m_slots[i];
        if(slot.stream == s_NoStream || slot.cancelled.load(MemoryOrder::relaxed) || slot.snapshot.load(MemoryOrder::acquire).state == AudioVoiceState::Stopped)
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
    return m_streams.m_lanes[stream].snapshot();
}

Expected<void, AudioError::Enum> AudioMixer::detachStreamSource(const IAudioStreamSource& source)noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());

    for(u32 i = 0u; i < m_capacity; ++i){
        Slot& slot = m_slots[i];
        if(slot.stream != s_NoStream && m_streams.m_lanes[slot.stream].m_source == AddressOf(source))
            slot.cancelled.store(true, MemoryOrder::release);
    }
    for(u32 i = 0u; i < m_streams.m_capacity; ++i){
        AudioStreamLane& stream = m_streams.m_lanes[i];
        if(stream.m_source == AddressOf(source))
            stream.cancelRead(true);
    }
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::stop(const AudioVoiceHandle handle)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Stop });
}

Expected<void, AudioError::Enum> AudioMixer::cancel(const AudioVoiceHandle handle)noexcept{
    const auto current = snapshot(handle);
    if(!current)
        return MakeUnexpected(current.error());
    if(current->state != AudioVoiceState::Stopped){
        Slot& slot = m_slots[handle.index];
        slot.cancelled.store(true, MemoryOrder::release);
        if(slot.stream != s_NoStream)
            m_streams.m_lanes[slot.stream].cancelRead(false);
    }
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::pause(const AudioVoiceHandle handle)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Pause });
}

Expected<void, AudioError::Enum> AudioMixer::resume(const AudioVoiceHandle handle)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Resume });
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
    return enqueue({ .handle = handle, .frame = sourceFrame, .operation = AudioMixerOperation::Seek });
}

Expected<void, AudioError::Enum> AudioMixer::setLooping(const AudioVoiceHandle handle, const b8 looping)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Looping, .looping = looping });
}

Expected<void, AudioError::Enum> AudioMixer::setBus(const AudioVoiceHandle handle, const u32 bus)noexcept{
    return enqueue({ .handle = handle, .bus = bus, .operation = AudioMixerOperation::Route });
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

    publish({ .frame = frames, .operation = AudioMixerOperation::Snapshot });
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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AudioVoiceSnapshot, AudioError::Enum> AudioMixer::snapshot(const AudioVoiceHandle handle)const noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(!handle.valid() || handle.index >= m_capacity || m_slots[handle.index].generation != handle.generation)
        return MakeUnexpected(AudioError::InvalidVoice);
    return m_slots[handle.index].snapshot.load(MemoryOrder::acquire);
}

Expected<usize, AudioError::Enum> AudioMixer::collectFinished()noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());

    usize collected = 0u;
    for(u32 index = 0u; index < m_capacity; ++index){
        Slot& slot = m_slots[index];
        if((slot.clip.valid() || slot.stream != s_NoStream) && slot.snapshot.load(MemoryOrder::acquire).state == AudioVoiceState::Stopped){
            releaseStream(slot);
            slot.clip = {};
            ++collected;
        }
    }
    return collected;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void, AudioError::Enum> AudioMixer::prepare(Alloc::PersistentArena& arena, const AudioMixerConfig& config){
    auto slots = MakePersistentUnique<Slot[]>(arena, config.maxVoices);
    auto voices = MakePersistentUnique<AudioVoice[]>(arena, config.maxVoices);
    auto commands = MakePersistentUnique<Command[]>(arena, config.commandCapacity);
    if(!slots || !voices || !commands)
        return MakeUnexpected(AudioError::OutOfMemory);

    if(const auto result = m_dsp.prepare(arena, config); !result)
        return MakeUnexpected(result.error());

    m_slots = Move(slots);
    m_voices = Move(voices);
    m_commands = Move(commands);
    m_capacity = config.maxVoices;
    m_commandCapacity = config.commandCapacity;
    m_producer = QueryCurrentThreadId();
    return {};
}

void AudioMixer::reset()noexcept{
    m_dsp.reset();
    m_streams.reset();
    for(u32 index = 0u; index < m_capacity; ++index){
        m_voices[index] = {};
        m_slots[index].clip = {};
        m_slots[index].generation = 0u;
        m_slots[index].stream = s_NoStream;
        m_slots[index].settings = {};
        m_slots[index].cancelled.store(false, MemoryOrder::relaxed);
        m_slots[index].snapshot.store({}, MemoryOrder::relaxed);
    }
    m_published.store(0u, MemoryOrder::relaxed);
    m_consumed.store(0u, MemoryOrder::relaxed);
}

void AudioMixer::release()noexcept{
    m_streams.release();
    m_dsp.release();
    m_commands.reset();
    m_voices.reset();
    m_slots.reset();
    m_capacity = 0u;
    m_commandCapacity = 0u;
    m_producer = {};
    m_published.store(0u, MemoryOrder::relaxed);
    m_consumed.store(0u, MemoryOrder::relaxed);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioMixer::releaseStream(Slot& slot)noexcept{
    if(slot.stream == s_NoStream)
        return;
    AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
    stream.m_assigned = false;
    stream.cancelRead(false);
    slot.stream = s_NoStream;
}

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
    if(slot.stream != s_NoStream){
        const AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
        if(stream.m_opened.load(MemoryOrder::acquire))
            rate = stream.m_info.sampleRate;
    }

    auto command = ResolveMix(settings, rate);
    if(!command)
        return MakeUnexpected(command.error());
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    command->handle = handle;
    command->operation = operation;
    command->frame = frames;
    slot.settings = settings;
    publish(*command);
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::enqueue(const Command& command)noexcept{
    if(const auto result = checkVoice(command.handle); !result)
        return MakeUnexpected(result.error());
    if(command.operation == AudioMixerOperation::Route && !m_dsp.validBus(command.bus))
        return MakeUnexpected(AudioError::InvalidBus);
    const Slot& slot = m_slots[command.handle.index];
    if(command.operation == AudioMixerOperation::Seek){
        u32 frames = slot.clip.frameCount();
        if(slot.stream != s_NoStream){
            const AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
            if(!stream.m_opened.load(MemoryOrder::acquire))
                return MakeUnexpected(AudioError::StreamNotReady);
            frames = stream.m_info.frameCount;
        }
        if(command.frame >= frames)
            return MakeUnexpected(AudioError::InvalidSeek);
    }
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    if(command.operation == AudioMixerOperation::Looping && slot.stream != s_NoStream)
        m_streams.m_lanes[slot.stream].m_looping.store(command.looping, MemoryOrder::release);
    publish(command);
    return {};
}

Expected<void, AudioError::Enum> AudioMixer::enqueueBus(const AudioMixerOperation::Enum operation, const u32 bus, const f32 gain)noexcept{
    if(const auto owner = checkProducer(); !owner)
        return MakeUnexpected(owner.error());
    if(!m_dsp.validBus(bus))
        return MakeUnexpected(AudioError::InvalidBus);
    if(!AudioDsp::ValidGain(gain))
        return MakeUnexpected(AudioError::InvalidDspGraph);
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    publish({ .bus = bus, .volume = gain, .operation = operation });
    return {};
}

b8 AudioMixer::queueFull()const noexcept{
    return m_published.load(MemoryOrder::relaxed) - m_consumed.load(MemoryOrder::acquire) >= m_commandCapacity;
}

AudioVoiceHandle AudioMixer::publishVoice(const u32 index, const AudioVoiceParams& params, Command command)noexcept{
    const AudioVoiceHandle handle{ AllocateServiceIdentity(), index };
    Slot& slot = m_slots[index];
    slot.settings = { params.volume, params.pan, params.pitch, params.spatial };
    slot.generation = handle.generation;
    slot.cancelled.store(false, MemoryOrder::relaxed);
    slot.snapshot.store({ AudioVoiceState::Pending, params.startFrame }, MemoryOrder::release);
    command.handle = handle;
    command.frame = params.startFrame;
    command.bus = params.bus;
    command.looping = params.looping;
    command.paused = params.paused;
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

