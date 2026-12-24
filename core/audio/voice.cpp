// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "voice.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_voice{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<usize Frames>
FOUNDATION_INLINE void Accumulate(const Span<f32> output, const SIMDVectorSingle stereo, const SIMDVectorSingle gains)noexcept{
    constexpr usize s_Bytes = Frames * s_AudioChannels * sizeof(f32);
    SIMDVectorSingle sum = VectorZero();
    FOUNDATION_MEMCPY(&sum, sizeof(sum), output.data(), s_Bytes);
    sum = VectorMultiplyAdd(stereo, gains, sum);
    FOUNDATION_MEMCPY(output.data(), output.size_bytes(), &sum, s_Bytes);
}

template<usize Channels>
void MixDirect(AudioVoice& voice, Span<f32> output, const SIMDVectorSingle gains)noexcept{
    const usize frames = voice.samples.size() / Channels;
    usize cursor = voice.sourceFrame();
    while(!output.empty()){
        const usize count = Min(frames - cursor, output.size() / s_AudioChannels);
        usize i = 0u;
        for(; i + 1u < count; i += 2u){
            SIMDVectorSingle stereo;
            if constexpr(Channels == 2u)
                FOUNDATION_MEMCPY(&stereo, sizeof(stereo), voice.samples.data() + (cursor + i) * 2u, sizeof(stereo));
            else{
                const f32 first = voice.samples[cursor + i];
                const f32 second = voice.samples[cursor + i + 1u];
                stereo = VectorSet(first, first, second, second);
            }
            Accumulate<2u>(output.subspan(i * 2u), stereo, gains);
        }
        if(i < count){
            const usize last = (cursor + i) * Channels;
            Accumulate<1u>(output.subspan(i * 2u), VectorSet(voice.samples[last], voice.samples[last + Channels - 1u], 0.0f, 0.0f), gains);
        }
        output = output.subspan(count * s_AudioChannels);
        cursor += count;
        if(cursor == frames){
            if(!voice.looping)
                break;
            cursor = 0u;
        }
    }
    voice.position = cursor * AudioVoice::s_FrameUnits;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u64 AudioVoice::PlaybackStep(const u32 sampleRate, const f32 pitch)noexcept{
    if(!IsFinite(pitch) || pitch <= 0.0f)
        return 0u;
    const f64 units = static_cast<f64>(sampleRate) * static_cast<f64>(pitch) * 0x1p16;
    return units >= 1.0 && units < 0x1p64 ? static_cast<u64>(units + 0.5) : 0u;
}

void AudioVoice::advance()noexcept{
    const u64 remaining = length - position;
    if(step < remaining)
        position += step;
    else
        position = looping ? (step - remaining) % length : length;
}

SIMDVectorSingle AudioVoice::sourcePair()const noexcept{
    const usize first = static_cast<usize>(sourceFrame()) * channels;
    const usize second = first + channels < samples.size() ? first + channels : (looping ? 0u : first);
    if(channels == 1u)
        return VectorSet(samples[first], samples[first], samples[second], samples[second]);
    return VectorSet(samples[first], samples[first + 1u], samples[second], samples[second + 1u]);
}

void AudioVoice::mix(const Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING{
    const SIMDVectorSingle balance = VectorMin(s_SIMDOne, VectorSubtract(s_SIMDOne, VectorSet(pan, -pan, pan, -pan)));
    const SIMDVectorSingle gains = VectorMultiply(balance, VectorReplicate(volume));
    if(step == s_FrameUnits && position % s_FrameUnits == 0u){
        if(channels == 1u)
            __hidden_audio_voice::MixDirect<1u>(*this, output, gains);
        else
            __hidden_audio_voice::MixDirect<2u>(*this, output, gains);
        return;
    }

    constexpr f32 s_InverseFrameUnits = 1.0f / static_cast<f32>(s_FrameUnits);
    for(usize i = 0u; i < output.size() && position < length; i += 4u){
        const SIMDVectorSingle first = sourcePair();
        const f32 a = static_cast<f32>(position % s_FrameUnits);
        advance();

        const b8 hasSecond = output.size() - i >= 4u && position < length;
        SIMDVectorSingle second = VectorZero();
        f32 b = 0.0f;
        if(hasSecond){
            second = sourcePair();
            b = static_cast<f32>(position % s_FrameUnits);
            advance();
        }

        const SIMDVectorSingle base = VectorPermute<0, 1, 4, 5>(first, second);
        const SIMDVectorSingle next = VectorPermute<2, 3, 6, 7>(first, second);
        const SIMDVectorSingle fraction = VectorMultiply(VectorSet(a, a, b, b), VectorReplicate(s_InverseFrameUnits));
        const SIMDVectorSingle stereo = VectorMultiplyAdd(VectorSubtract(next, base), fraction, base);
        if(hasSecond)
            __hidden_audio_voice::Accumulate<2u>(output.subspan(i), stereo, gains);
        else
            __hidden_audio_voice::Accumulate<1u>(output.subspan(i), stereo, gains);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

