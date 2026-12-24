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
    case Operation::Graph: m_dsp.activate(); return;
    case Operation::BusGain: m_dsp.activeBus(command.params.bus).gain = command.params.volume; return;
    case Operation::MuteBus: m_dsp.activeBus(command.params.bus).muted = true; return;
    case Operation::UnmuteBus: m_dsp.activeBus(command.params.bus).muted = false; return;
    default: break;
    }

    const u32 index = command.handle.index;
    AudioVoice& voice = m_voices[index];
    if(command.operation != Operation::Play && voice.generation != command.handle.generation)
        return;

    switch(command.operation){
    case Operation::Play:{
        const AudioClip& clip = m_slots[index].clip;
        voice = {
            .samples = clip.samples(),
            .generation = command.handle.generation,
            .position = command.params.startFrame * AudioVoice::s_FrameUnits,
            .step = command.step,
            .length = clip.frameCount() * AudioVoice::s_FrameUnits,
            .channels = clip.channels(),
            .bus = command.params.bus,
            .volume = command.params.volume,
            .pan = command.params.pan,
            .looping = command.params.looping,
            .paused = command.params.paused,
        };
        break;
    }
    case Operation::Stop: retire(index); break;
    case Operation::Pause: voice.paused = true; break;
    case Operation::Resume: voice.paused = false; break;
    case Operation::Volume: voice.volume = command.params.volume; break;
    case Operation::Pan: voice.pan = command.params.pan; break;
    case Operation::Pitch: voice.step = command.step; break;
    case Operation::Looping: voice.looping = command.params.looping; break;
    case Operation::Route: voice.bus = command.params.bus; break;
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
        if(!voice.paused){
            voice.mix(m_dsp.input(voice.bus, interleaved));
            if(voice.position == voice.length){
                retire(index);
                continue;
            }
        }
        const auto state = voice.paused ? AudioVoiceState::Paused : AudioVoiceState::Playing;
        m_slots[index].snapshot.store({ state, voice.sourceFrame() }, MemoryOrder::release);
    }

    m_dsp.process(interleaved);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

