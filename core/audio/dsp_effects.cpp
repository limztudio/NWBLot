// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "dsp.h"
#include "dsp_samples.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_effect{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle Blend(const SIMDVectorSingle source, const SIMDVectorSingle effect, const SIMDVectorSingle wet)noexcept{
    return VectorMultiplyAdd(effect, wet, VectorMultiply(source, VectorSubtract(s_SIMDOne, wet)));
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle Hadamard(const SIMDVectorSingle taps)noexcept{
    const SIMDVectorSingle pairs = VectorMultiplyAdd(VectorSwizzle<1, 1, 3, 3>(taps), VectorSet(1.0f, -1.0f, 1.0f, -1.0f), VectorSwizzle<0, 0, 2, 2>(taps));
    const SIMDVectorSingle sums = VectorMultiplyAdd(VectorSwizzle<2, 3, 2, 3>(pairs), VectorSet(1.0f, 1.0f, -1.0f, -1.0f), VectorSwizzle<0, 1, 0, 1>(pairs));
    return VectorMultiply(sums, VectorReplicate(0.5f));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AudioDsp::Effect::filter(const Span<f32> samples)noexcept NWB_AUDIO_NONBLOCKING{
    const SIMDVectorSingle scale = VectorReplicate(coefficient);
    const SIMDVectorSingle mix = VectorReplicate(wet);
    for(usize i = 0u; i < samples.size(); i += s_AudioChannels){
        const SIMDVectorSingle source = __hidden_audio_samples::Load<2u>(samples.subspan(i));
        const SIMDVectorSingle delta = VectorMultiply(VectorSubtract(source, state), scale);
        const SIMDVectorSingle low = VectorAdd(state, delta);
        state = __hidden_audio_samples::History(VectorAdd(low, delta));

        const SIMDVectorSingle filtered = type == AudioEffectType::LowPass ? low : VectorSubtract(source, low);
        __hidden_audio_samples::Store<2u>(samples.subspan(i), __hidden_audio_effect::Blend(source, filtered, mix));
    }
}

void AudioDsp::Effect::delay(const Span<f32> samples, const Span<f32> history)noexcept NWB_AUDIO_NONBLOCKING{
    const SIMDVectorSingle gain = VectorReplicate(feedback);
    const SIMDVectorSingle mix = VectorReplicate(wet);
    u32& cursor = cursors[0];
    for(usize i = 0u; i < samples.size(); i += s_AudioChannels){
        const SIMDVectorSingle source = __hidden_audio_samples::Load<2u>(samples.subspan(i));
        const Span<f32> frame = history.subspan(cursor * s_AudioChannels, s_AudioChannels);
        const SIMDVectorSingle echo = filled < delayFrames ? VectorZero() : __hidden_audio_samples::Load<2u>(frame);
        __hidden_audio_samples::Store<2u>(frame, __hidden_audio_samples::History(VectorMultiplyAdd(echo, gain, source)));
        __hidden_audio_samples::Store<2u>(samples.subspan(i), __hidden_audio_effect::Blend(source, echo, mix));

        if(++cursor == delayFrames){
            cursor = 0u;
            filled = delayFrames;
        }
    }
}

void AudioDsp::Effect::reverb(const Span<f32> samples, const Span<f32> history)noexcept NWB_AUDIO_NONBLOCKING{
    const SIMDVectorSingle gain = VectorReplicate(feedback);
    const SIMDVectorSingle mix = VectorReplicate(wet);
    const SIMDVectorSingle damping = VectorReplicate(coefficient);
    const SIMDVectorSingle half = VectorReplicate(0.5f);
    for(usize i = 0u; i < samples.size(); i += s_AudioChannels){
        const SIMDVectorSingle source = __hidden_audio_samples::Load<2u>(samples.subspan(i));
        Array<f32, 4u> taps{};
        u32 base = 0u;
        for(u32 line = 0u; line < s_ReverbLengths.size(); ++line){
            if(filled >= s_ReverbLengths[line])
                taps[line] = history[base + cursors[line]];
            base += s_ReverbLengths[line];
        }

        const SIMDVectorSingle delayed = __hidden_audio_samples::Load<4u>(taps);
        state = __hidden_audio_samples::History(__hidden_audio_effect::Blend(delayed, state, damping));
        const SIMDVectorSingle injection = VectorMultiply(VectorSwizzle<0, 1, 1, 0>(source), half);
        const SIMDVectorSingle feedbackSamples = VectorMultiplyAdd(__hidden_audio_effect::Hadamard(state), gain, injection);
        __hidden_audio_samples::Store<4u>(taps, __hidden_audio_samples::History(feedbackSamples));

        base = 0u;
        for(u32 line = 0u; line < s_ReverbLengths.size(); ++line){
            history[base + cursors[line]] = taps[line];
            if(++cursors[line] == s_ReverbLengths[line])
                cursors[line] = 0u;
            base += s_ReverbLengths[line];
        }
        if(filled < s_ReverbLengths.back())
            ++filled;

        const SIMDVectorSingle reflected = VectorMultiply(VectorAdd(delayed, VectorSwizzle<2, 3, 0, 1>(delayed)), half);
        __hidden_audio_samples::Store<2u>(samples.subspan(i), __hidden_audio_effect::Blend(source, reflected, mix));
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

