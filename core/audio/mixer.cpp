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

    const u64 step = AudioVoice::PlaybackStep(clip.sampleRate(), params.pitch);
    if(!__hidden_audio_mixer::ValidVolume(params.volume) || !__hidden_audio_mixer::ValidPan(params.pan) || step == 0u || params.startFrame >= clip.frameCount())
        return MakeUnexpected(AudioError::InvalidVoiceParameters);
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    for(u32 index = 0u; index < m_capacity; ++index){
        Slot& slot = m_slots[index];
        if(slot.snapshot.load(MemoryOrder::acquire).state != AudioVoiceState::Stopped)
            continue;

        releaseStream(slot);
        slot.clip = clip;
        return publishVoice(index, params, step);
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
    if(!__hidden_audio_mixer::ValidVolume(params.volume) || !__hidden_audio_mixer::ValidPan(params.pan) || !IsFinite(params.pitch) || params.pitch <= 0.0f)
        return MakeUnexpected(AudioError::InvalidVoiceParameters);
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
    return publishVoice(index, params, 0u);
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
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Volume, .params = { .volume = volume } });
}

Expected<void, AudioError::Enum> AudioMixer::setPan(const AudioVoiceHandle handle, const f32 pan)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Pan, .params = { .pan = pan } });
}

Expected<void, AudioError::Enum> AudioMixer::setPitch(const AudioVoiceHandle handle, const f32 pitch)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Pitch, .params = { .pitch = pitch } });
}

Expected<void, AudioError::Enum> AudioMixer::seek(const AudioVoiceHandle handle, const u32 sourceFrame)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Seek, .params = { .startFrame = sourceFrame } });
}

Expected<void, AudioError::Enum> AudioMixer::setLooping(const AudioVoiceHandle handle, const b8 looping)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Looping, .params = { .looping = looping } });
}

Expected<void, AudioError::Enum> AudioMixer::setBus(const AudioVoiceHandle handle, const u32 bus)noexcept{
    return enqueue({ .handle = handle, .operation = AudioMixerOperation::Route, .params = { .bus = bus } });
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

Expected<void, AudioError::Enum> AudioMixer::enqueue(Command command)noexcept{
    const auto current = snapshot(command.handle);
    if(!current)
        return MakeUnexpected(current.error());
    if(current->state == AudioVoiceState::Stopped || m_slots[command.handle.index].cancelled.load(MemoryOrder::relaxed))
        return MakeUnexpected(AudioError::InvalidVoice);

    if(command.operation == AudioMixerOperation::Route && !m_dsp.validBus(command.params.bus))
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
        if(command.params.startFrame >= frames)
            return MakeUnexpected(AudioError::InvalidSeek);
    }
    if(command.operation == AudioMixerOperation::Pitch){
        u32 rate = slot.clip.sampleRate();
        if(slot.stream != s_NoStream){
            const AudioStreamLane& stream = m_streams.m_lanes[slot.stream];
            if(stream.m_opened.load(MemoryOrder::acquire))
                rate = stream.m_info.sampleRate;
        }
        command.step = AudioVoice::PlaybackStep(rate, command.params.pitch);
        if(!IsFinite(command.params.pitch) || command.params.pitch <= 0.0f || (rate != 0u && command.step == 0u))
            return MakeUnexpected(AudioError::InvalidVoiceParameters);
    }
    if(!__hidden_audio_mixer::ValidVolume(command.params.volume) || !__hidden_audio_mixer::ValidPan(command.params.pan))
        return MakeUnexpected(AudioError::InvalidVoiceParameters);
    if(queueFull())
        return MakeUnexpected(AudioError::CommandQueueFull);

    if(command.operation == AudioMixerOperation::Looping && slot.stream != s_NoStream)
        m_streams.m_lanes[slot.stream].m_looping.store(command.params.looping, MemoryOrder::release);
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

    publish({ .operation = operation, .params = { .volume = gain, .bus = bus } });
    return {};
}

b8 AudioMixer::queueFull()const noexcept{
    return m_published.load(MemoryOrder::relaxed) - m_consumed.load(MemoryOrder::acquire) >= m_commandCapacity;
}

AudioVoiceHandle AudioMixer::publishVoice(const u32 index, const AudioVoiceParams& params, const u64 step)noexcept{
    const AudioVoiceHandle handle{ AllocateServiceIdentity(), index };
    Slot& slot = m_slots[index];
    slot.generation = handle.generation;
    slot.cancelled.store(false, MemoryOrder::relaxed);
    slot.snapshot.store({ AudioVoiceState::Pending, params.startFrame }, MemoryOrder::release);
    publish({ .handle = handle, .operation = AudioMixerOperation::Play, .params = params, .step = step });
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

