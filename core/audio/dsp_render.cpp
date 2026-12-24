// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "dsp.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_bus{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<usize Samples>
[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle Load(const Span<const f32> samples)noexcept{
    constexpr usize s_Bytes = Samples * sizeof(f32);
    SIMDVectorSingle values = VectorZero();
    FOUNDATION_MEMCPY(&values, sizeof(values), samples.data(), s_Bytes);
    return values;
}

template<usize Samples>
FOUNDATION_INLINE void Store(const Span<f32> samples, const SIMDVectorSingle values)noexcept{
    constexpr usize s_Bytes = Samples * sizeof(f32);
    FOUNDATION_MEMCPY(samples.data(), samples.size_bytes(), &values, s_Bytes);
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle Bound(const SIMDVectorSingle values)noexcept{
    return VectorMin(VectorReplicate(0x1p32f), VectorMax(VectorReplicate(-0x1p32f), values));
}

template<usize Samples>
FOUNDATION_INLINE void Add(const Span<const f32> source, const SIMDVectorSingle gain, const Span<f32> destination)noexcept{
    const SIMDVectorSingle values = Load<Samples>(source);
    const SIMDVectorSingle sum = Load<Samples>(destination);
    Store<Samples>(destination, Bound(VectorMultiplyAdd(values, gain, sum)));
}

void Route(const Span<const f32> source, const f32 gain, const Span<f32> destination)noexcept{
    const SIMDVectorSingle scale = VectorReplicate(gain);
    usize i = 0u;
    for(; i + 4u <= source.size(); i += 4u)
        Add<4u>(source.subspan(i), scale, destination.subspan(i));
    if(i < source.size())
        Add<2u>(source.subspan(i), scale, destination.subspan(i));
}

template<usize Samples, b8 Final>
FOUNDATION_INLINE void Scale(const Span<f32> samples, const SIMDVectorSingle gain)noexcept{
    const SIMDVectorSingle values = VectorMultiply(Load<Samples>(samples), gain);
    if constexpr(Final)
        Store<Samples>(samples, VectorMin(s_SIMDOne, VectorMax(s_SIMDNegativeOne, values)));
    else{
        const SIMDVectorSingle finite = VectorLessOrEqual(VectorAbs(values), VectorReplicate(Limit<f32>::s_Max));
        Store<Samples>(samples, VectorSelect(VectorZero(), Bound(values), finite));
    }
}

template<b8 Final>
void Scale(const Span<f32> samples, const f32 gain)noexcept{
    const SIMDVectorSingle scale = VectorReplicate(gain);
    usize i = 0u;
    for(; i + 4u <= samples.size(); i += 4u)
        Scale<4u, Final>(samples.subspan(i), scale);
    if(i < samples.size())
        Scale<2u, Final>(samples.subspan(i), scale);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioDsp::Plan::process(const u32 first, const u32 count, const Span<f32> samples, const Span<f32> history)noexcept{
    const Span<u64> bits(written.get(), historyWords);
    for(u32 i = 0u; i < count; ++i){
        Effect& effect = effects[first + i];
        AudioEffectHistory data(history.subspan(effect.offset, effect.samples), bits, effect.offset);
        effect.processor->process(samples, data);
        __hidden_audio_bus::Scale<false>(samples, 1.0f);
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
    const Span<f32> history(m_history.get(), m_config.delayFrameCapacity * s_AudioChannels);
    for(u32 step = 0u; step < m_config.busCount; ++step){
        const u32 index = plan.order[step];
        const Bus& bus = plan.buses[index];
        if((m_touched & (1u << index)) == 0u && bus.effectCount == 0u){
            if(index != s_AudioMasterBus || (!bus.muted && bus.gain == 1.0f))
                continue;
        }

        const Span<f32> samples = input(index, output);
        if(bus.preFaderCount != 0u)
            plan.process(bus.firstEffect, bus.preFaderCount, samples, history);

        f32 gain = bus.gain;
        if(bus.effectCount > bus.preFaderCount){
            __hidden_audio_bus::Scale<false>(samples, gain);
            gain = 1.0f;
            plan.process(bus.firstEffect + bus.preFaderCount, bus.effectCount - bus.preFaderCount, samples, history);
        }

        if(index == s_AudioMasterBus){
            __hidden_audio_bus::Scale<true>(samples, bus.muted ? 0.0f : gain);
            break;
        }
        if(bus.muted || gain == 0.0f)
            continue;

        __hidden_audio_bus::Route(samples, gain, input(bus.parent, output));
        for(u32 i = 0u; i < bus.sendCount; ++i){
            const AudioBusSend& send = plan.sends[bus.firstSend + i];
            __hidden_audio_bus::Route(samples, gain * send.gain, input(send.destination, output));
        }
    }
    m_touched = 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

