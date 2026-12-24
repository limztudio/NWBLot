// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "dsp.h"
#include "dsp_samples.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_bus{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<usize Samples>
FOUNDATION_INLINE void Add(const Span<const f32> source, const SIMDVectorSingle gain, const Span<f32> destination)noexcept{
    const SIMDVectorSingle values = __hidden_audio_samples::Load<Samples>(source);
    const SIMDVectorSingle sum = __hidden_audio_samples::Load<Samples>(destination);
    __hidden_audio_samples::Store<Samples>(destination, __hidden_audio_samples::Bound(VectorMultiplyAdd(values, gain, sum)));
}

void Route(const Span<const f32> source, const f32 gain, const Span<f32> destination)noexcept{
    const SIMDVectorSingle scale = VectorReplicate(gain);
    usize i = 0u;
    for(; i + 4u <= source.size(); i += 4u)
        Add<4u>(source.subspan(i), scale, destination.subspan(i));
    if(i < source.size())
        Add<2u>(source.subspan(i), scale, destination.subspan(i));
}

template<usize Samples>
FOUNDATION_INLINE void Output(const Span<f32> samples, const SIMDVectorSingle gain)noexcept{
    const SIMDVectorSingle values = VectorMultiply(__hidden_audio_samples::Load<Samples>(samples), gain);
    __hidden_audio_samples::Store<Samples>(samples, VectorMin(s_SIMDOne, VectorMax(s_SIMDNegativeOne, values)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioDsp::Plan::master(const Span<f32> output)noexcept{
    const Bus& bus = buses[s_AudioMasterBus];
    const SIMDVectorSingle gain = VectorReplicate(bus.muted ? 0.0f : bus.gain);
    if(!limiting){
        usize i = 0u;
        for(; i + 4u <= output.size(); i += 4u)
            __hidden_audio_bus::Output<4u>(output.subspan(i), gain);
        if(i < output.size())
            __hidden_audio_bus::Output<2u>(output.subspan(i), gain);
        return;
    }

    const SIMDVectorSingle positive = VectorReplicate(ceiling);
    const SIMDVectorSingle negative = VectorReplicate(-ceiling);
    for(usize i = 0u; i < output.size(); i += s_AudioChannels){
        const SIMDVectorSingle frame = VectorMultiply(__hidden_audio_samples::Load<2u>(output.subspan(i)), gain);
        const SIMDVectorSingle levels = VectorAbs(frame);
        const f32 peak = Max(VectorGetX(levels), VectorGetY(levels));
        const f64 target = peak > ceiling ? static_cast<f64>(ceiling) / peak : 1.0;
        limiterGain = Min(target, limiterGain + (1.0 - limiterGain) * release);

        const SIMDVectorSingle limited = VectorMultiply(frame, VectorReplicate(static_cast<f32>(limiterGain)));
        __hidden_audio_samples::Store<2u>(output.subspan(i), VectorMin(positive, VectorMax(negative, limited)));
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Span<f32> AudioDsp::input(const u32 bus, const Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING{
    if(bus == s_AudioMasterBus){
        m_touched |= 1u;
        return output;
    }

    const Span<f32> samples(m_buffers[bus - 1u].samples.data(), output.size());
    const u32 mask = 1u << bus;
    if((m_touched & mask) == 0u){
        FOUNDATION_MEMSET(samples.data(), 0, samples.size_bytes());
        m_touched |= mask;
    }
    return samples;
}

void AudioDsp::process(const Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING{
    Plan& plan = m_plans[m_active];
    for(u32 step = 0u; step < m_config.busCount; ++step){
        const u32 index = plan.order[step];
        const Bus& bus = plan.buses[index];
        if((m_touched & (1u << index)) == 0u && bus.effectCount == 0u){
            if(index != s_AudioMasterBus || (!plan.limiting && !bus.muted && bus.gain == 1.0f))
                continue;
        }

        const Span<f32> samples = input(index, output);
        for(u32 i = 0u; i < bus.effectCount; ++i){
            Effect& effect = plan.effects[bus.firstEffect + i];
            switch(effect.type){
            case AudioEffectType::LowPass:
            case AudioEffectType::HighPass: effect.filter(samples); break;
            case AudioEffectType::Delay: effect.delay(samples, { m_history.get() + effect.offset, effect.delayFrames * s_AudioChannels }); break;
            case AudioEffectType::Reverb: effect.reverb(samples, { m_history.get() + effect.offset, Effect::s_ReverbSamples }); break;
            }
        }

        if(index == s_AudioMasterBus){
            plan.master(output);
            break;
        }
        if(bus.muted || bus.gain == 0.0f)
            continue;

        __hidden_audio_bus::Route(samples, bus.gain, input(bus.parent, output));
        for(u32 i = 0u; i < bus.sendCount; ++i){
            const AudioBusSend& send = plan.sends[bus.firstSend + i];
            __hidden_audio_bus::Route(samples, bus.gain * send.gain, input(send.destination, output));
        }
    }
    m_touched = 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

