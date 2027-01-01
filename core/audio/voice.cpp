// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "voice.h"
#include "streaming.h"
#include "samples.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_voice{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr f32 s_InverseFrameUnits = 1.0f / static_cast<f32>(AudioVoice::s_FrameUnits);
inline constexpr u64 s_MaxBatchStep = Limit<u64>::s_Max / (s_AudioBlockFrames + 1u);


struct GainPairs{
    SIMDVectorSingle first;
    SIMDVectorSingle second;
};


template<usize Frames>
FOUNDATION_INLINE GainPairs RampGains(const SIMDVectorSingle start, const SIMDVectorSingle target, const SIMDVectorSingle weights)noexcept{
    GainPairs result{ target, target };
    result.first = BlendAudioGains(start, target, VectorSwizzle<0, 0, 1, 1>(weights));
    if constexpr(Frames == 4u)
        result.second = BlendAudioGains(start, target, VectorSwizzle<2, 2, 3, 3>(weights));
    return result;
}

template<usize Frames>
FOUNDATION_INLINE GainPairs ScaleGains(GainPairs gains, const SIMDVectorSingle fade)noexcept{
    gains.first = VectorMultiply(gains.first, VectorSwizzle<0, 0, 1, 1>(fade));
    if constexpr(Frames == 4u)
        gains.second = VectorMultiply(gains.second, VectorSwizzle<2, 2, 3, 3>(fade));
    return gains;
}

template<usize Frames>
FOUNDATION_INLINE GainPairs NextGains(AudioVoice& voice, const SIMDVectorSingle gains, AudioGainRamp& envelope)noexcept{
    GainPairs result{ gains, gains };
    if(voice.rampRemaining){
        const SIMDVectorSingle start = VectorSet(voice.startLeft, voice.startRight, voice.startLeft, voice.startRight);
        result = RampGains<Frames>(start, gains, AudioRampWeights<Frames>(voice.rampRemaining, voice.rampFrames));
    }
    if(envelope.remaining || envelope.target != 1.0f){
        SIMDVectorSingle fade = VectorReplicate(envelope.target);
        if(envelope.remaining)
            fade = BlendAudioGains(VectorReplicate(envelope.start), fade, AudioRampWeights<Frames>(envelope.remaining, envelope.frames));
        result = ScaleGains<Frames>(result, fade);
    }
    return result;
}

FOUNDATION_INLINE SIMDVectorSingle Downmix(const SIMDVectorSingle stereo)noexcept{
    return VectorMultiply(VectorAdd(stereo, VectorSwizzle<1, 0, 3, 2>(stereo)), VectorReplicate(0.5f));
}

template<usize Frames>
FOUNDATION_INLINE void AddSamples(const Span<f32> output, const SIMDVectorSingle stereo, const SIMDVectorSingle gains)noexcept{
    constexpr usize s_Samples = Frames * s_AudioChannels;
    const SIMDVectorSingle sum = LoadAudioSamples<s_Samples>(output);
    StoreAudioSamples<s_Samples>(output, VectorMultiplyAdd(stereo, gains, sum));
}

template<usize Frames>
FOUNDATION_INLINE void Accumulate(AudioVoice& voice, const Span<f32> output, SIMDVectorSingle stereo, const SIMDVectorSingle gains, AudioGainRamp& envelope)noexcept{
    if(voice.spatial && voice.channels == 2u)
        stereo = Downmix(stereo);
    AddSamples<Frames>(output, stereo, NextGains<Frames>(voice, gains, envelope).first);
}

FOUNDATION_INLINE b8 Silent(const AudioVoice& voice, const AudioGainRamp& envelope)noexcept{
    return voice.virtualized || (!voice.rampRemaining && voice.left == 0.0f && voice.right == 0.0f) || (!envelope.remaining && envelope.target == 0.0f);
}

template<usize Channels>
FOUNDATION_INLINE SIMDVectorSingle LoadPair(const Span<const f32> source)noexcept{
    if constexpr(Channels == 1u)
        return VectorSwizzle<0, 0, 1, 1>(LoadAudioSamples<2u>(source));
    else
        return LoadAudioSamples<4u>(source);
}

template<usize Channels, b8 Spatial>
FOUNDATION_INLINE void MixFour(const Span<const f32> source, const Span<f32> output, const SIMDVectorSingle firstScale, const SIMDVectorSingle secondScale)noexcept{
    const SIMDVectorSingle a = LoadAudioSamples<4u>(source);
    SIMDVectorSingle first;
    SIMDVectorSingle second;
    if constexpr(Channels == 1u){
        first = VectorSwizzle<0, 0, 1, 1>(a);
        second = VectorSwizzle<2, 2, 3, 3>(a);
    }
    else{
        const SIMDVectorSingle b = LoadAudioSamples<4u>(source.subspan(2u * Channels));
        first = Spatial ? Downmix(a) : a;
        second = Spatial ? Downmix(b) : b;
    }
    AddSamples<2u>(output.first(4u), first, firstScale);
    AddSamples<2u>(output.subspan(4u, 4u), second, secondScale);
}

template<usize Channels, b8 Spatial, b8 Envelope>
FOUNDATION_INLINE usize MixRamp(AudioVoice& voice, const Span<const f32> source, const Span<f32> output, const SIMDVectorSingle gains, AudioGainRamp& envelope)noexcept{
    const SIMDVectorSingle start = Envelope ? VectorReplicate(envelope.start) : VectorSet(voice.startLeft, voice.startRight, voice.startLeft, voice.startRight);
    const SIMDVectorSingle target = Envelope ? VectorReplicate(envelope.target) : gains;
    const u32 duration = Envelope ? envelope.frames : voice.rampFrames;
    u32& remaining = Envelope ? envelope.remaining : voice.rampRemaining;
    const usize count = 4u * Min<usize>(output.size() / (4u * s_AudioChannels), (remaining + 3u) / 4u);
    const SIMDVectorSingle scale = VectorReplicate(static_cast<f32>(duration));
    SIMDVectorSingle times = VectorSubtract(VectorReplicate(static_cast<f32>(remaining)), VectorSet(1.0f, 2.0f, 3.0f, 4.0f));
    for(usize i = 0u; i < count; i += 4u){
        const SIMDVectorSingle frames = VectorMax(times, VectorZero());
        const SIMDVectorSingle weights = VectorDivide(frames, scale);
        GainPairs next;
        if constexpr(Envelope)
            next = ScaleGains<4u>({ gains, gains }, BlendAudioGains(start, target, weights));
        else
            next = RampGains<4u>(start, target, weights);
        MixFour<Channels, Spatial>(source.subspan(i * Channels), output.subspan(i * s_AudioChannels, 8u), next.first, next.second);
        times = VectorSubtract(times, VectorReplicate(4.0f));
    }
    remaining -= Min(remaining, static_cast<u32>(count));
    return count;
}

template<usize Channels, b8 Spatial>
FOUNDATION_INLINE void MixSpan(AudioVoice& voice, const Span<const f32> source, const Span<f32> output, AudioGainRamp& envelope)noexcept{
    const usize frames = output.size() / s_AudioChannels;
    const SIMDVectorSingle gains = VectorSet(voice.left, voice.right, voice.left, voice.right);
    const SIMDVectorSingle scale = VectorMultiply(gains, VectorReplicate(envelope.target));
    constexpr u32 s_LastExactFrame = 1u << 24u;
    usize i = 0u;
    if(voice.rampRemaining >= 4u && voice.rampRemaining <= s_LastExactFrame && !envelope.remaining && envelope.target == 1.0f)
        i = MixRamp<Channels, Spatial, false>(voice, source, output, gains, envelope);
    else if(!voice.rampRemaining && envelope.remaining >= 4u && envelope.remaining <= s_LastExactFrame)
        i = MixRamp<Channels, Spatial, true>(voice, source, output, gains, envelope);
    else{
        for(; i + 3u < frames && (voice.rampRemaining || envelope.remaining); i += 4u){
            const GainPairs next = NextGains<4u>(voice, gains, envelope);
            MixFour<Channels, Spatial>(source.subspan(i * Channels), output.subspan(i * s_AudioChannels, 8u), next.first, next.second);
        }
    }
    for(; i + 3u < frames; i += 4u)
        MixFour<Channels, Spatial>(source.subspan(i * Channels), output.subspan(i * s_AudioChannels, 8u), scale, scale);
    if(i + 1u < frames){
        const SIMDVectorSingle pair = LoadPair<Channels>(source.subspan(i * Channels));
        Accumulate<2u>(voice, output.subspan(i * s_AudioChannels, 4u), pair, gains, envelope);
        i += 2u;
    }
    if(i < frames){
        const usize last = i * Channels;
        Accumulate<1u>(voice, output.subspan(i * s_AudioChannels, s_AudioChannels), VectorSet(source[last], source[last + Channels - 1u], 0.0f, 0.0f), gains, envelope);
    }
}

template<usize Channels, b8 Spatial>
void MixDirect(AudioVoice& voice, const Span<const f32> samples, const usize frames, usize cursor, Span<f32> output, AudioGainRamp envelope)noexcept{
    if(output.size() == 4u * s_AudioChannels && frames - cursor >= 4u){
        const SIMDVectorSingle gains = VectorSet(voice.left, voice.right, voice.left, voice.right);
        const GainPairs next = NextGains<4u>(voice, gains, envelope);
        MixFour<Channels, Spatial>(samples.subspan(cursor * Channels), output, next.first, next.second);
        return;
    }
    if(output.size() == 2u * s_AudioChannels && frames - cursor >= 2u){
        const SIMDVectorSingle gains = VectorSet(voice.left, voice.right, voice.left, voice.right);
        Accumulate<2u>(voice, output, LoadPair<Channels>(samples.subspan(cursor * Channels)), gains, envelope);
        return;
    }
    while(!output.empty()){
        const usize count = Min(frames - cursor, output.size() / s_AudioChannels);
        const Span<const f32> source = samples.subspan(cursor * Channels);
        const Span<f32> destination = output.first(count * s_AudioChannels);
        MixSpan<Channels, Spatial>(voice, source, destination, envelope);
        output = output.subspan(destination.size());
        cursor = 0u;
    }
}

FOUNDATION_INLINE void MixDirect(AudioVoice& voice, const Span<const f32> samples, const usize frames, const usize cursor, const Span<f32> output, const AudioGainRamp envelope)noexcept{
    if(voice.channels == 1u)
        MixDirect<1u, false>(voice, samples, frames, cursor, output, envelope);
    else if(voice.spatial)
        MixDirect<2u, true>(voice, samples, frames, cursor, output, envelope);
    else
        MixDirect<2u, false>(voice, samples, frames, cursor, output, envelope);
}

FOUNDATION_INLINE u64 MaximumStep(const AudioVoice& voice)noexcept{
    return Max(voice.step, AudioVoice::PlaybackStep(voice.sampleRate, voice.startPitch));
}

template<b8 Skip>
Conditional_T<Skip, u64, void> PitchSteps(AudioVoice& voice, const u32 count, const Span<u64> steps = {})noexcept{
    const SIMDVectorDouble start = VectorDoubleReplicate(voice.startPitch);
    const SIMDVectorDouble target = VectorDoubleReplicate(voice.pitch);
    const b8 binaryDuration = (voice.pitchFrames & (voice.pitchFrames - 1u)) == 0u;
    const SIMDVectorDouble duration = VectorDoubleReplicate(voice.pitchFrames);
    const SIMDVectorDouble scale = binaryDuration ? VectorDoubleDivide(VectorDoubleReplicate(1.0), duration) : duration;
    const SIMDVectorDouble rate = VectorDoubleReplicate(static_cast<f64>(voice.sampleRate) * 0x1p16);
    const f64 first = static_cast<f64>(voice.pitchRemaining) - 1.0;
    SIMDVectorDouble remaining = VectorDoubleSet(first, first - 1.0, first - 2.0, first - 3.0);
    u64 distance = 0u;
    for(u32 i = 0u; i < count; i += 4u){
        const SIMDVectorDouble time = VectorDoubleMax(remaining, VectorDoubleZero());
        const SIMDVectorDouble weight = binaryDuration ? VectorDoubleMultiply(time, scale) : VectorDoubleDivide(time, scale);
        const SIMDVectorDouble ramp = VectorDoubleMultiplyAdd(start, weight, VectorDoubleMultiply(target, VectorDoubleSubtract(VectorDoubleReplicate(1.0), weight)));
        const SIMDVectorDouble pitches = ConvertVectorSingleToDouble(ConvertVectorDoubleToSingle(ramp));
        const SIMDVectorDouble units = VectorDoubleAdd(VectorDoubleMultiply(rate, pitches), VectorDoubleReplicate(0.5));
        const i64 a = static_cast<i64>(VectorDoubleGetX(units));
        const i64 b = static_cast<i64>(VectorDoubleGetY(units));
        if constexpr(Skip)
            distance += static_cast<u64>(a + b);
        else{
            steps[i] = a;
            steps[i + 1u] = b;
        }
        if(i + 2u < count){
            const i64 c = static_cast<i64>(VectorDoubleGetZ(units));
            const i64 d = static_cast<i64>(VectorDoubleGetW(units));
            if constexpr(Skip)
                distance += static_cast<u64>(c + d);
            else{
                steps[i + 2u] = c;
                steps[i + 3u] = d;
            }
        }
        remaining = VectorDoubleSubtract(remaining, VectorDoubleReplicate(4.0));
    }
    voice.pitchRemaining -= count;
    if constexpr(Skip)
        return distance;
}

template<usize Channels>
FOUNDATION_INLINE SIMDVectorSingle Interpolate(const Span<const f32> source, const usize first, const usize second, const SIMDVectorSingle fraction)noexcept{
    const SIMDVectorSingle firstPair = LoadPair<Channels>(source.subspan(first * Channels));
    const SIMDVectorSingle secondPair = LoadPair<Channels>(source.subspan(second * Channels));
    const SIMDVectorSingle base = VectorPermute<0, 1, 4, 5>(firstPair, secondPair);
    const SIMDVectorSingle next = VectorPermute<2, 3, 6, 7>(firstPair, secondPair);
    return VectorMultiplyAdd(VectorSubtract(next, base), fraction, base);
}

FOUNDATION_INLINE SIMDVectorSingle InterpolationWeights(const u64 first, const u64 second)noexcept{
    const f32 a = static_cast<f32>(first % AudioVoice::s_FrameUnits);
    const f32 b = static_cast<f32>(second % AudioVoice::s_FrameUnits);
    return VectorMultiply(VectorSet(a, a, b, b), VectorReplicate(s_InverseFrameUnits));
}

template<usize Channels>
FOUNDATION_INLINE SIMDVectorSingle Interpolate(const Span<const f32> source, const u64 first, const u64 second)noexcept{
    constexpr u64 s_Units = AudioVoice::s_FrameUnits;
    return Interpolate<Channels>(source, first / s_Units, second / s_Units, InterpolationWeights(first, second));
}

template<usize Channels>
FOUNDATION_INLINE SIMDVectorSingle Gather(const Span<const f32> source, const usize first, const usize second)noexcept{
    return VectorSet(source[first], source[first + Channels - 1u], source[second], source[second + Channels - 1u]);
}

template<usize Channels>
FOUNDATION_INLINE SIMDVectorSingle InterpolateLoop(const Span<const f32> source, const u64 first, const u64 second)noexcept{
    const usize a = first / AudioVoice::s_FrameUnits * Channels;
    const usize b = second / AudioVoice::s_FrameUnits * Channels;
    const usize nextA = a + Channels == source.size() ? 0u : a + Channels;
    const usize nextB = b + Channels == source.size() ? 0u : b + Channels;
    const SIMDVectorSingle base = Gather<Channels>(source, a, b);
    const SIMDVectorSingle next = Gather<Channels>(source, nextA, nextB);
    return VectorMultiplyAdd(VectorSubtract(next, base), InterpolationWeights(first, second), base);
}

template<usize Channels>
void MixStrided(const Span<const f32> source, const Span<f32> output, const usize stride, const SIMDVectorSingle scale, const b8 spatial)noexcept{
    usize first = 0u;
    for(usize i = 0u; i < output.size(); i += 4u){
        const SIMDVectorSingle stereo = Gather<Channels>(source, first, first + stride);
        AddSamples<2u>(output.subspan(i, 4u), spatial ? Downmix(stereo) : stereo, scale);
        first += 2u * stride;
    }
}

template<usize Channels, b8 Varying>
u64 ResamplePairs(AudioVoice& voice, const Span<const f32> source, const Span<f32> output, const u64 phase, AudioGainRamp& envelope, const Span<const u64> steps, AudioResampleCache& cache)noexcept{
    constexpr u64 s_Units = AudioVoice::s_FrameUnits;
    const u64 step = voice.step;
    u64 position = phase;
    const SIMDVectorSingle gains = VectorSet(voice.left, voice.right, voice.left, voice.right);
    const SIMDVectorSingle scale = VectorMultiply(gains, VectorReplicate(envelope.target));
    const b8 spatial = Channels == 2u && voice.spatial;
    const b8 steady = !voice.rampRemaining && !envelope.remaining;
    if(!Varying && steady && phase == 0u && step % s_Units == 0u){
        MixStrided<Channels>(source, output, step / s_Units * Channels, scale, spatial);
        return step * (output.size() / s_AudioChannels);
    }

    if(!Varying && steady){
        const u32 frames = static_cast<u32>(output.size() / s_AudioChannels);
        if(frames >= 16u && cache.match(step, phase, frames)){
            for(usize i = 0u; i < output.size(); i += 4u){
                const auto& pair = cache.pairs[i / 4u];
                const SIMDVectorSingle fraction = cache.weights[i / 4u];
                const SIMDVectorSingle stereo = Interpolate<Channels>(source, pair.first, pair.second, fraction);
                AddSamples<2u>(output.subspan(i, 4u), spatial ? Downmix(stereo) : stereo, scale);
            }
            return step * frames;
        }
        for(usize i = 0u; i < output.size(); i += 4u){
            const u64 second = position + step;
            const SIMDVectorSingle stereo = Interpolate<Channels>(source, position, second);
            AddSamples<2u>(output.subspan(i, 4u), spatial ? Downmix(stereo) : stereo, scale);
            position = second + step;
        }
        return position - phase;
    }

    usize i = 0u;
    for(; i + 8u <= output.size(); i += 8u){
        const GainPairs next = NextGains<4u>(voice, gains, envelope);
        const u64 b = position + (Varying ? steps[i / 2u] : step);
        const u64 c = b + (Varying ? steps[i / 2u + 1u] : step);
        const u64 d = c + (Varying ? steps[i / 2u + 2u] : step);
        const SIMDVectorSingle first = Interpolate<Channels>(source, position, b);
        const SIMDVectorSingle second = Interpolate<Channels>(source, c, d);
        AddSamples<2u>(output.subspan(i, 4u), spatial ? Downmix(first) : first, next.first);
        AddSamples<2u>(output.subspan(i + 4u, 4u), spatial ? Downmix(second) : second, next.second);
        position = d + (Varying ? steps[i / 2u + 3u] : step);
    }
    if(i < output.size()){
        const u64 second = position + (Varying ? steps[i / 2u] : step);
        const SIMDVectorSingle stereo = Interpolate<Channels>(source, position, second);
        const SIMDVectorSingle mix = NextGains<2u>(voice, gains, envelope).first;
        AddSamples<2u>(output.subspan(i, 4u), spatial ? Downmix(stereo) : stereo, mix);
        position = second + (Varying ? steps[i / 2u + 1u] : step);
    }
    return position - phase;
}

template<b8 Varying>
u64 ResampleSpan(AudioVoice& voice, const Span<const f32> source, const Span<f32> output, const u64 phase, AudioGainRamp& envelope, AudioResampleCache& cache)noexcept{
    Array<u64, s_AudioBlockFrames> storage;
    Span<u64> steps;
    if constexpr(Varying){
        steps = { storage.data(), output.size() / s_AudioChannels };
        PitchSteps<false>(voice, static_cast<u32>(steps.size()), steps);
    }
    if(voice.channels == 1u)
        return ResamplePairs<1u, Varying>(voice, source, output, phase, envelope, steps, cache);
    return ResamplePairs<2u, Varying>(voice, source, output, phase, envelope, steps, cache);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 AudioResampleCache::match(const u64 increment, const u64 start, const u32 frames)noexcept NWB_AUDIO_NONBLOCKING{
    constexpr u64 s_Units = AudioVoice::s_FrameUnits;
    if(step != increment || phase != start){
        if(!count){
            step = increment;
            phase = start;
        }
        return false;
    }
    u64 first = start + count * step;
    for(; count < frames; count += 2u){
        const u64 second = first + step;
        pairs[count / 2u] = { static_cast<u32>(first / s_Units), static_cast<u32>(second / s_Units) };
        weights[count / 2u] = __hidden_audio_voice::InterpolationWeights(first, second);
        first = second + step;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u64 AudioVoice::PlaybackStep(const u32 sampleRate, const f32 pitch)noexcept NWB_AUDIO_NONBLOCKING{
    if(!IsFinite(pitch) || pitch <= 0.0f)
        return 0u;
    const f64 units = static_cast<f64>(sampleRate) * static_cast<f64>(pitch) * 0x1p16;
    return units >= 1.0 && units < 0x1p64 ? static_cast<u64>(units + 0.5) : 0u;
}

void AudioVoice::setMix(const f32 volume, const f32 pan, const f32 nextPitch, const b8 pointSource, const b8 automate, const u32 frames, const b8 scheduled)noexcept NWB_AUDIO_NONBLOCKING{
    const b8 immediate = automate && frames == 0u;
    if(immediate || pitch != nextPitch){
        startPitch = currentPitch();
        pitch = nextPitch;
        pitchFrames = startPitch == pitch ? 0u : (automate ? frames : pitchRemaining);
        pitchRemaining = pitchFrames;
        step = PlaybackStep(sampleRate, pitch);
    }
    else if(step == 0u && sampleRate)
        step = PlaybackStep(sampleRate, pitch);

    SIMDVectorSingle balance = VectorSubtract(s_SIMDOne, VectorSet(pan, -pan, pan, -pan));
    if(pointSource)
        balance = VectorSqrt(VectorMultiply(balance, VectorReplicate(0.5f)));
    else
        balance = VectorMin(s_SIMDOne, balance);
    const SIMDVectorSingle gains = VectorMultiply(balance, VectorReplicate(volume));
    const f32 nextLeft = VectorGetX(gains);
    const f32 nextRight = VectorGetY(gains);
    if(!immediate && spatial == pointSource && left == nextLeft && right == nextRight)
        return;
    u32 duration = 0u;
    if(automate)
        duration = frames;
    else if(automatedGains && rampRemaining)
        duration = rampRemaining;
    else if(spatial && pointSource && !paused && !scheduled)
        duration = s_AudioSpatialRampFrames;

    if(duration){
        SIMDVectorSingle current = VectorSet(left, right, left, right);
        if(rampRemaining){
            const SIMDVectorSingle start = VectorSet(startLeft, startRight, startLeft, startRight);
            const SIMDVectorSingle weight = VectorDivide(VectorReplicate(static_cast<f32>(rampRemaining)), VectorReplicate(static_cast<f32>(rampFrames)));
            current = BlendAudioGains(start, current, weight);
        }
        startLeft = VectorGetX(current);
        startRight = VectorGetY(current);
        if(startLeft == nextLeft && startRight == nextRight)
            duration = 0u;
    }
    automatedGains = automate || (automatedGains && rampRemaining);
    rampFrames = duration;
    rampRemaining = duration;
    left = nextLeft;
    right = nextRight;
    spatial = pointSource;
}

void AudioVoice::skip(u32 frames)noexcept NWB_AUDIO_NONBLOCKING{
    rampRemaining -= Min(rampRemaining, frames);
    while(pitchRemaining && frames && position < length){
        if(pitchRemaining > 1u && frames > 1u && __hidden_audio_voice::MaximumStep(*this) <= __hidden_audio_voice::s_MaxBatchStep){
            const u32 count = Min(Min(frames, pitchRemaining), s_AudioBlockFrames) & ~1u;
            advance(__hidden_audio_voice::PitchSteps<true>(*this, count));
            frames -= count;
            continue;
        }
        advance(nextStep());
        --frames;
    }
    while(frames && position < length){
        if(step <= Limit<u64>::s_Max / frames){
            advance(step * frames);
            break;
        }
        advance(step);
        --frames;
    }
}

void AudioVoice::mix(const Span<f32> output, AudioGainRamp envelope, AudioResampleCache& cache)noexcept NWB_AUDIO_NONBLOCKING{
    if(__hidden_audio_voice::Silent(*this, envelope)){
        skip(static_cast<u32>(output.size() / s_AudioChannels));
        return;
    }
    const usize frames = output.size() / s_AudioChannels;
    const u32 capacity = static_cast<u32>(length / s_FrameUnits);
    const b8 direct = !pitchRemaining && step == s_FrameUnits && position % s_FrameUnits == 0u;
    if(looping && !direct && !pitchRemaining && frames >= 2u && frames <= 8u){
        const SIMDVectorSingle gains = VectorSet(left, right, left, right);
        Span<f32> tail = output;
        while(tail.size() >= 4u){
            const u64 first = position;
            advance(step);
            const u64 second = position;
            advance(step);
            const SIMDVectorSingle pair = channels == 1u
                ? __hidden_audio_voice::InterpolateLoop<1u>(samples, first, second)
                : __hidden_audio_voice::InterpolateLoop<2u>(samples, first, second);
            __hidden_audio_voice::Accumulate<2u>(*this, tail.first(4u), pair, gains, envelope);
            tail = tail.subspan(4u);
        }
        if(!tail.empty()){
            u64 read = 0u;
            resample<false>(tail, envelope, samples, capacity, read, cache);
        }
        return;
    }
    const usize loopLimit = direct ? frames / 16u : frames / 4u;
    if(looping && frames <= s_AudioBlockFrames && capacity <= loopLimit){
        mixLoop(output, envelope, direct, cache);
        return;
    }
    if(direct){
        const usize count = looping ? frames : Min<usize>(frames, capacity - sourceFrame());
        __hidden_audio_voice::MixDirect(*this, samples, capacity, sourceFrame(), output.first(count * s_AudioChannels), envelope);
        advance(count * s_FrameUnits);
        return;
    }

    if(
        !pitchRemaining && !rampRemaining && !envelope.remaining
        && step <= __hidden_audio_voice::s_MaxBatchStep && step % s_FrameUnits == 0u && position % s_FrameUnits == 0u
        && frames >= 2u && frames <= s_AudioBlockFrames && frames % 2u == 0u && (frames - 1u) * step < length - position
    ){
        const SIMDVectorSingle gains = VectorSet(left, right, left, right);
        const SIMDVectorSingle scale = VectorMultiply(gains, VectorReplicate(envelope.target));
        const Span<const f32> input = samples.subspan(static_cast<usize>(sourceFrame()) * channels);
        const usize stride = step / s_FrameUnits * channels;
        if(channels == 1u)
            __hidden_audio_voice::MixStrided<1u>(input, output, stride, scale, false);
        else
            __hidden_audio_voice::MixStrided<2u>(input, output, stride, scale, spatial);
        advance(frames * step);
        return;
    }
    u64 read = 0u;
    resample<false>(output, envelope, samples, capacity, read, cache);
}

AudioVoiceState::Enum AudioVoice::mix(AudioStreamLane& stream, const Span<f32> output, AudioGainRamp envelope, AudioResampleCache& cache, AudioMixerReport* const report)noexcept NWB_AUDIO_NONBLOCKING{
    if(streamFrames == AudioStreamLane::s_PendingBuffer)
        return AudioVoiceState::Pending;
    if(stream.m_error.load(MemoryOrder::acquire) != AudioError::None)
        return AudioVoiceState::Stopped;

    if(length == 0u){
        sampleRate = stream.m_info.sampleRate;
        channels = static_cast<u8>(stream.m_info.channels);
        length = stream.m_info.frameCount * s_FrameUnits;
    }
    if(step == 0u){
        step = PlaybackStep(sampleRate, pitch);
        if(step == 0u || (pitchRemaining && PlaybackStep(sampleRate, startPitch) == 0u)){
            stream.m_error.store(AudioError::InvalidVoiceParameters, MemoryOrder::release);
            return AudioVoiceState::Stopped;
        }
    }
    if(paused)
        return AudioVoiceState::Paused;

    u64 read = stream.m_consumed.load(MemoryOrder::relaxed);
    const u32 requested = static_cast<u32>(output.size() / s_AudioChannels);
    u32 frames;
    if(!pitchRemaining && step == s_FrameUnits && position % s_FrameUnits == 0u){
        frames = Min(requested, streamFrames);
        if(!looping)
            frames = Min(frames, static_cast<u32>((length - position) / s_FrameUnits));
        if(__hidden_audio_voice::Silent(*this, envelope))
            rampRemaining -= Min(rampRemaining, frames);
        else
            __hidden_audio_voice::MixDirect(*this, stream.m_samples, stream.m_capacity, read % stream.m_capacity, output.first(frames * s_AudioChannels), envelope);
        advance(frames * s_FrameUnits);
        read += frames;
    }
    else
        frames = resample<true>(output, envelope, stream.m_samples, stream.m_capacity, read, cache);
    if(frames < requested && position != length){
        stream.m_starved.fetch_add(requested - frames, MemoryOrder::relaxed);
        if(report)
            report->starvedFrames += requested - frames;
    }
    stream.m_consumed.store(read, MemoryOrder::release);
    return position == length ? AudioVoiceState::Stopped : AudioVoiceState::Playing;
}

f32 AudioVoice::currentPitch()const noexcept{
    if(!pitchRemaining)
        return pitch;
    const f64 weight = static_cast<f64>(pitchRemaining) / static_cast<f64>(pitchFrames);
    return static_cast<f32>(startPitch * weight + pitch * (1.0 - weight));
}

u64 AudioVoice::nextStep()noexcept{
    if(!pitchRemaining || --pitchRemaining == 0u)
        return step;
    return PlaybackStep(sampleRate, currentPitch());
}

void AudioVoice::advance(const u64 increment)noexcept{
    const u64 remaining = length - position;
    if(increment < remaining)
        position += increment;
    else if(!looping)
        position = length;
    else{
        position = increment - remaining;
        if(position >= length)
            position %= length;
    }
}

FOUNDATION_NOINLINE void AudioVoice::mixLoop(const Span<f32> output, AudioGainRamp envelope, const b8 direct, AudioResampleCache& cache)noexcept NWB_AUDIO_NONBLOCKING{
    const u32 frames = static_cast<u32>(output.size() / s_AudioChannels);
    Array<f32, 2u * s_AudioBlockFrames * s_AudioChannels> scratch;
    u32 window = 2u * frames;
    if(direct)
        window = sourceFrame() + frames;
    else if(!pitchRemaining && step < s_FrameUnits){
        const u64 last = position + (frames - 1u) * step;
        window = Max(static_cast<u32>(length / s_FrameUnits) + 1u, static_cast<u32>(last / s_FrameUnits) + 2u);
    }
    const Span<const f32> input(scratch.data(), window * channels);
    Span<const f32> pattern = samples;
    usize filled = 0u;
    while(filled < input.size()){
        const usize count = Min(pattern.size(), input.size() - filled);
        FOUNDATION_MEMCPY(scratch.data() + filled, (input.size() - filled) * sizeof(f32), pattern.data(), count * sizeof(f32));
        filled += count;
        pattern = input.first(filled);
    }
    if(direct){
        __hidden_audio_voice::MixDirect(*this, input, window, sourceFrame(), output, envelope);
        advance(frames * s_FrameUnits);
    }
    else{
        u64 read = 0u;
        resample<false>(output, envelope, input, window, read, cache);
    }
}

template<b8 Streaming>
Conditional_T<Streaming, u32, void> AudioVoice::resample(Span<f32> output, AudioGainRamp envelope, const Span<const f32> source, const u32 capacity, u64& read, AudioResampleCache& cache)noexcept NWB_AUDIO_NONBLOCKING{
    const u64 end = read + streamFrames;
    const b8 silent = Streaming && __hidden_audio_voice::Silent(*this, envelope);
    const SIMDVectorSingle gains = VectorSet(left, right, left, right);
    u32 rendered = 0u;
    const u64 rampLimit = pitchRemaining ? __hidden_audio_voice::MaximumStep(*this) : step;
    while(!output.empty() && position < length){
        const u64 fraction = position % s_FrameUnits;
        const u64 remaining = length - position;
        const b8 interpolate = fraction && (looping || remaining > s_FrameUnits);
        if(Streaming && (read >= end || (interpolate && end - read < 2u)))
            break;

        const usize index = Streaming ? read % capacity : sourceFrame();
        usize contiguous = capacity - index;
        if constexpr(Streaming){
            contiguous = Min<usize>(contiguous, end - read);
            if(!looping)
                contiguous = Min<usize>(contiguous, (remaining + fraction) / s_FrameUnits);
        }

        u32 count = 0u;
        const u64 largestStep = pitchRemaining ? rampLimit : step;
        if(contiguous > 1u && output.size() >= 4u && largestStep <= __hidden_audio_voice::s_MaxBatchStep){
            const u64 available = (contiguous - 1u) * s_FrameUnits - fraction;
            if(available > largestStep){
                u32 span = s_AudioBlockFrames;
                if(pitchRemaining)
                    span = Min(span, pitchRemaining);
                else if(!silent && (rampRemaining || envelope.remaining))
                    span = Min(span, Max(rampRemaining, envelope.remaining));
                const u64 limit = Min<usize>(output.size() / s_AudioChannels, span);
                const u64 frames = (limit - 1u) * largestStep < available ? limit : 1u + (available - 1u) / largestStep;
                count = static_cast<u32>(frames) & ~1u;
            }
        }

        u64 increment;
        if(silent){
            count = Max(count, 1u);
            if(count == 1u)
                increment = nextStep();
            else
                increment = pitchRemaining ? __hidden_audio_voice::PitchSteps<true>(*this, count) : count * step;
            rampRemaining -= Min(rampRemaining, count);
        }
        else if(count){
            const Span<const f32> input = source.subspan(index * channels);
            const Span<f32> destination = output.first(count * s_AudioChannels);
            if(pitchRemaining)
                increment = __hidden_audio_voice::ResampleSpan<true>(*this, input, destination, fraction, envelope, cache);
            else if(count == 2u){
                const u64 second = fraction + step;
                const SIMDVectorSingle pair = channels == 1u
                    ? __hidden_audio_voice::Interpolate<1u>(input, fraction, second)
                    : __hidden_audio_voice::Interpolate<2u>(input, fraction, second);
                __hidden_audio_voice::Accumulate<2u>(*this, destination, pair, gains, envelope);
                increment = 2u * step;
            }
            else
                increment = __hidden_audio_voice::ResampleSpan<false>(*this, input, destination, fraction, envelope, cache);
        }
        else{
            const usize first = index * channels;
            SIMDVectorSingle stereo = VectorSet(source[first], source[first + channels - 1u], 0.0f, 0.0f);
            if(interpolate){
                const usize second = index + 1u < capacity ? first + channels : 0u;
                const SIMDVectorSingle next = VectorSet(source[second], source[second + channels - 1u], 0.0f, 0.0f);
                stereo = VectorMultiplyAdd(VectorSubtract(next, stereo), VectorReplicate(static_cast<f32>(fraction) * __hidden_audio_voice::s_InverseFrameUnits), stereo);
            }
            __hidden_audio_voice::Accumulate<1u>(*this, output.first(s_AudioChannels), stereo, gains, envelope);
            count = 1u;
            increment = nextStep();
        }

        if constexpr(Streaming){
            if(!looping && increment >= remaining)
                read += (remaining + fraction) / s_FrameUnits;
            else
                read += increment / s_FrameUnits + (fraction + increment % s_FrameUnits) / s_FrameUnits;
            rendered += count;
        }
        advance(increment);
        output = output.subspan(count * s_AudioChannels);
    }
    if constexpr(Streaming)
        return rendered;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

