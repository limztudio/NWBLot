// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "dsp.h"
#include "samples.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_bus{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle Bound(const SIMDVectorSingle values)noexcept{
    return VectorMin(VectorReplicate(0x1p32f), VectorMax(VectorReplicate(-0x1p32f), values));
}

template<usize Samples>
FOUNDATION_INLINE void Add(const Span<const f32> source, const SIMDVectorSingle gain, const Span<f32> destination)noexcept{
    const SIMDVectorSingle values = LoadAudioSamples<Samples>(source);
    const SIMDVectorSingle sum = LoadAudioSamples<Samples>(destination);
    StoreAudioSamples<Samples>(destination, Bound(VectorMultiplyAdd(values, gain, sum)));
}

void Route(const Span<const f32> source, const f32 gain, const Span<f32> destination)noexcept{
    const SIMDVectorSingle scale = VectorReplicate(gain);
    usize i = 0u;
    for(; i + 16u <= source.size(); i += 16u){
        for(usize j = 0u; j < 16u; j += 4u)
            Add<4u>(source.subspan(i + j, 4u), scale, destination.subspan(i + j, 4u));
    }
    for(; i + 4u <= source.size(); i += 4u)
        Add<4u>(source.subspan(i, 4u), scale, destination.subspan(i, 4u));
    if(i < source.size())
        Add<2u>(source.subspan(i, 2u), scale, destination.subspan(i, 2u));
}

template<usize Samples, b8 Final>
FOUNDATION_INLINE void Scale(const Span<f32> samples, const SIMDVectorSingle gain)noexcept{
    const SIMDVectorSingle values = VectorMultiply(LoadAudioSamples<Samples>(samples), gain);
    if constexpr(Final)
        StoreAudioSamples<Samples>(samples, ClampAudioSamples(values));
    else{
        const SIMDVectorSingle finite = VectorLessOrEqual(VectorAbs(values), VectorReplicate(Limit<f32>::s_Max));
        StoreAudioSamples<Samples>(samples, VectorSelect(VectorZero(), Bound(values), finite));
    }
}

template<b8 Final>
void Scale(const Span<f32> samples, const f32 gain)noexcept{
    const SIMDVectorSingle scale = VectorReplicate(gain);
    usize i = 0u;
    for(; i + 16u <= samples.size(); i += 16u){
        for(usize j = 0u; j < 16u; j += 4u)
            Scale<4u, Final>(samples.subspan(i + j, 4u), scale);
    }
    for(; i + 4u <= samples.size(); i += 4u)
        Scale<4u, Final>(samples.subspan(i, 4u), scale);
    if(i < samples.size())
        Scale<2u, Final>(samples.subspan(i, 2u), scale);
}

template<b8 Final>
void Fade(const Span<f32> samples, const f32 initial, const f32 gain, const Span<const SIMDVectorSingle> weights)noexcept{
    const SIMDVectorSingle start = VectorReplicate(initial);
    const SIMDVectorSingle target = VectorReplicate(gain);
    usize i = 0u;
    const usize ramp = Min(samples.size(), weights.size() * 8u);
    for(; i + 8u <= ramp; i += 8u){
        const SIMDVectorSingle gains = BlendAudioGains(start, target, weights[i / 8u]);
        Scale<4u, Final>(samples.subspan(i, 4u), VectorSwizzle<0, 0, 1, 1>(gains));
        Scale<4u, Final>(samples.subspan(i + 4u, 4u), VectorSwizzle<2, 2, 3, 3>(gains));
    }
    if(i == samples.size())
        return;
    if(i / 8u == weights.size()){
        Scale<Final>(samples.subspan(i), gain);
        return;
    }
    const SIMDVectorSingle gains = BlendAudioGains(start, target, weights[i / 8u]);
    if(i + 4u <= samples.size()){
        Scale<4u, Final>(samples.subspan(i, 4u), VectorSwizzle<0, 0, 1, 1>(gains));
        i += 4u;
    }
    if(i < samples.size()){
        const SIMDVectorSingle last = i % 8u ? VectorSplatZ(gains) : VectorSplatX(gains);
        Scale<2u, Final>(samples.subspan(i, 2u), last);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 AudioDsp::Plan::canSkipSilence(const Bus& bus)const noexcept NWB_AUDIO_NONBLOCKING{
    for(u32 i = 0u; i < bus.effectCount; ++i){
        if(!effects[bus.firstEffect + i].processor->canSkipSilence())
            return false;
    }
    return true;
}

void AudioDsp::Plan::process(const u32 first, const u32 count, const Span<f32> samples, const Span<f32> history)noexcept NWB_AUDIO_NONBLOCKING{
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

void AudioDsp::restoreLevels()noexcept NWB_AUDIO_NONBLOCKING{
    m_fadeRemaining = 0u;
    for(u32 i = 0u; i < m_config.busCount; ++i)
        m_levels[i].target = 1.0f;
    if(!m_snapshotPending.load(MemoryOrder::acquire))
        m_snapshotCancelled.store(false, MemoryOrder::release);
}

void AudioDsp::process(const Span<f32> output, AudioDiagnostics& diagnostics)noexcept NWB_AUDIO_NONBLOCKING{
    Plan& plan = m_plans[m_active];
    const Span<f32> history(m_history.get(), m_config.delayFrameCapacity * s_AudioChannels);
    Array<SIMDVectorSingle, s_AudioBlockFrames / 4u> weights;
    usize groups = 0u;
    const b8 masterOnly = m_touched <= 1u && plan.effectCount == plan.buses[s_AudioMasterBus].effectCount;
    for(u32 step = masterOnly ? m_config.busCount - 1u : 0u; step < m_config.busCount; ++step){
        const u32 index = plan.order[step];
        const Bus& bus = plan.buses[index];
        const SnapshotLevel& level = m_levels[index];
        const b8 fading = m_fadeRemaining && level.start != level.target;
        if((m_touched & (1u << index)) == 0u && plan.canSkipSilence(bus))
            continue;

        const Span<f32> samples = input(index, output);
        if(bus.preFaderCount != 0u)
            plan.process(bus.firstEffect, bus.preFaderCount, samples, history);

        f32 gain = bus.gain * level.target;
        if(fading){
            if(!groups){
                u32 remaining = m_fadeRemaining;
                while(remaining && groups * 8u < output.size()){
                    weights[groups] = AudioRampWeights<4u>(remaining, m_fadeFrames);
                    ++groups;
                }
            }
            const f32 start = level.start * bus.gain;
            const Span<const SIMDVectorSingle> curve(weights.data(), groups);
            if(index == s_AudioMasterBus && !diagnostics.m_active && !bus.muted && bus.preFaderCount == bus.effectCount){
                __hidden_audio_bus::Fade<true>(samples, start, gain, curve);
                break;
            }
            __hidden_audio_bus::Fade<false>(samples, start, gain, curve);
            gain = 1.0f;
        }
        if(bus.effectCount > bus.preFaderCount){
            if(!fading && (gain != 1.0f || bus.preFaderCount == 0u))
                __hidden_audio_bus::Scale<false>(samples, gain);
            gain = 1.0f;
            plan.process(bus.firstEffect + bus.preFaderCount, bus.effectCount - bus.preFaderCount, samples, history);
        }

        if(index == s_AudioMasterBus){
            if(diagnostics.m_active && !bus.muted && gain != 0.0f)
                diagnostics.measure(index, samples, gain, samples);
            else
                __hidden_audio_bus::Scale<true>(samples, bus.muted ? 0.0f : gain);
            break;
        }
        if(bus.muted || gain == 0.0f)
            continue;
        if(diagnostics.m_active)
            diagnostics.measure(index, samples, gain);

        __hidden_audio_bus::Route(samples, gain, input(bus.parent, output));
        for(u32 i = 0u; i < bus.sendCount; ++i){
            const AudioBusSend& send = plan.sends[bus.firstSend + i];
            __hidden_audio_bus::Route(samples, gain * send.gain, input(send.destination, output));
        }
    }
    m_fadeRemaining -= Min(m_fadeRemaining, static_cast<u32>(output.size() / s_AudioChannels));
    m_touched = 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

