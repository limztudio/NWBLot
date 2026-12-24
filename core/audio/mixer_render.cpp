// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "mixer.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_mix_output{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<usize Samples>
FOUNDATION_INLINE void Clamp(const Span<f32> output)noexcept{
    constexpr usize s_Bytes = Samples * sizeof(f32);
    SIMDVectorSingle sum = VectorZero();
    FOUNDATION_MEMCPY(&sum, sizeof(sum), output.data(), s_Bytes);
    sum = VectorMin(s_SIMDOne, VectorMax(s_SIMDNegativeOne, sum));
    FOUNDATION_MEMCPY(output.data(), output.size_bytes(), &sum, s_Bytes);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioMixer::retire(const u32 index)noexcept{
    AudioVoice& voice = m_voices[index];
    const u32 frame = voice.sourceFrame();
    voice = {};
    m_slots[index].snapshot.store({ AudioVoiceState::Stopped, frame }, MemoryOrder::release);
}

void AudioMixer::apply(const Command& command)noexcept{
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
    }
}

void AudioMixer::mix(const Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 end = m_published.load(MemoryOrder::acquire);
    const u64 begin = m_consumed.load(MemoryOrder::relaxed);
    for(u64 i = begin; i != end; ++i)
        apply(m_commands[i % m_commandCapacity]);
    if(begin != end)
        m_consumed.store(end, MemoryOrder::release);

    b8 mixed = false;
    for(u32 index = 0u; index < m_capacity; ++index){
        AudioVoice& voice = m_voices[index];
        if(voice.generation == 0u)
            continue;
        if(m_slots[index].cancelled.load(MemoryOrder::acquire)){
            retire(index);
            continue;
        }
        if(!voice.paused){
            voice.mix(interleaved);
            mixed = true;
            if(voice.position == voice.length){
                retire(index);
                continue;
            }
        }
        const auto state = voice.paused ? AudioVoiceState::Paused : AudioVoiceState::Playing;
        m_slots[index].snapshot.store({ state, voice.sourceFrame() }, MemoryOrder::release);
    }

    if(!mixed)
        return;
    usize i = 0u;
    for(; i + 4u <= interleaved.size(); i += 4u)
        __hidden_audio_mix_output::Clamp<4u>(interleaved.subspan(i));
    if(i < interleaved.size())
        __hidden_audio_mix_output::Clamp<2u>(interleaved.subspan(i));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

