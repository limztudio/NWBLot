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
    case AudioMixerOperation::Snapshot: m_dsp.activateSnapshot(command.frame); return;
    case AudioMixerOperation::BusGain: m_dsp.activeBus(command.bus).gain = command.volume; return;
    case AudioMixerOperation::MuteBus: m_dsp.activeBus(command.bus).muted = true; return;
    case AudioMixerOperation::UnmuteBus: m_dsp.activeBus(command.bus).muted = false; return;
    default: break;
    }

    const u32 index = command.handle.index;
    AudioVoice& voice = m_voices[index];
    if(command.operation != AudioMixerOperation::Play && voice.generation != command.handle.generation)
        return;

    switch(command.operation){
    case AudioMixerOperation::Play:{
        const AudioClip& clip = m_slots[index].clip;
        voice = {
            .samples = clip.samples(),
            .generation = command.handle.generation,
            .position = command.frame * AudioVoice::s_FrameUnits,
            .length = clip.frameCount() * AudioVoice::s_FrameUnits,
            .sampleRate = clip.sampleRate(),
            .channels = clip.channels(),
            .bus = command.bus,
            .looping = command.looping,
            .paused = command.paused,
        };
        [[fallthrough]];
    }
    case AudioMixerOperation::Mix:
    case AudioMixerOperation::Automate:
        voice.setMix(command.volume, command.pan, command.pitch, command.spatial, command.operation == AudioMixerOperation::Automate, command.frame);
        break;
    case AudioMixerOperation::Stop: retire(index); break;
    case AudioMixerOperation::Pause: voice.paused = true; break;
    case AudioMixerOperation::Resume: voice.paused = false; break;
    case AudioMixerOperation::Seek:
        voice.position = command.frame * AudioVoice::s_FrameUnits;
        if(m_slots[index].stream != s_NoStream)
            m_streams.m_lanes[m_slots[index].stream].seek(command.frame);
        break;
    case AudioMixerOperation::Looping: voice.looping = command.looping; break;
    case AudioMixerOperation::Route: voice.bus = command.bus; break;
    default: break;
    }
}

void AudioMixer::mix(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 end = m_published.load(MemoryOrder::acquire);
    const u64 begin = m_consumed.load(MemoryOrder::relaxed);
    for(u64 i = begin; i != end; ++i)
        apply(m_commands[i % m_commandCapacity]);
    if(begin != end)
        m_consumed.store(end, MemoryOrder::release);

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
        if(stream != s_NoStream)
            state = voice.mix(m_streams.m_lanes[stream], m_dsp.input(voice.bus, interleaved));
        else if(!voice.paused){
            voice.mix(m_dsp.input(voice.bus, interleaved));
            state = voice.position == voice.length ? AudioVoiceState::Stopped : AudioVoiceState::Playing;
        }
        if(state == AudioVoiceState::Stopped){
            retire(index);
            continue;
        }
        m_slots[index].snapshot.store({ state, voice.sourceFrame() }, MemoryOrder::release);
    }

    m_dsp.process(interleaved);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

