// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "voice.h"
#include "streaming.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_voice{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FOUNDATION_INLINE SIMDVectorSingle RampGains(const AudioVoice& voice, const SIMDVectorSingle target, const u32 first, const u32 second)noexcept{
    const f32 a = static_cast<f32>(first);
    const f32 b = static_cast<f32>(second);
    const SIMDVectorSingle weight = VectorDivide(VectorSet(a, a, b, b), VectorReplicate(static_cast<f32>(voice.rampFrames)));
    const SIMDVectorSingle start = VectorSet(voice.startLeft, voice.startRight, voice.startLeft, voice.startRight);
    return VectorMultiplyAdd(start, weight, VectorMultiply(target, VectorSubtract(s_SIMDOne, weight)));
}

template<usize Frames>
FOUNDATION_INLINE void Accumulate(AudioVoice& voice, const Span<f32> output, SIMDVectorSingle stereo, SIMDVectorSingle gains, AudioGainRamp& envelope)noexcept{
    constexpr usize s_Bytes = Frames * s_AudioChannels * sizeof(f32);
    if(voice.spatial && voice.channels == 2u)
        stereo = VectorMultiply(VectorAdd(stereo, VectorSwizzle<1, 0, 3, 2>(stereo)), VectorReplicate(0.5f));
    if(voice.rampRemaining != 0u){
        const u32 first = voice.rampRemaining - 1u;
        voice.rampRemaining -= Min<u32>(voice.rampRemaining, Frames);
        gains = RampGains(voice, gains, first, voice.rampRemaining);
    }
    if(envelope.remaining){
        const f32 a = static_cast<f32>(envelope.remaining - 1u);
        envelope.remaining -= Min<u32>(envelope.remaining, Frames);
        const f32 b = static_cast<f32>(envelope.remaining);
        const SIMDVectorSingle weight = VectorDivide(VectorSet(a, a, b, b), VectorReplicate(static_cast<f32>(envelope.frames)));
        const SIMDVectorSingle fade = VectorMultiplyAdd(VectorReplicate(envelope.start), weight, VectorMultiply(VectorReplicate(envelope.target), VectorSubtract(s_SIMDOne, weight)));
        gains = VectorMultiply(gains, fade);
    }
    else if(envelope.target != 1.0f)
        gains = VectorMultiply(gains, VectorReplicate(envelope.target));
    SIMDVectorSingle sum = VectorZero();
    FOUNDATION_MEMCPY(&sum, sizeof(sum), output.data(), s_Bytes);
    sum = VectorMultiplyAdd(stereo, gains, sum);
    FOUNDATION_MEMCPY(output.data(), output.size_bytes(), &sum, s_Bytes);
}

template<usize Channels>
void MixDirect(AudioVoice& voice, Span<f32> output, const SIMDVectorSingle gains, AudioGainRamp& envelope)noexcept{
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
            Accumulate<2u>(voice, output.subspan(i * 2u), stereo, gains, envelope);
        }
        if(i < count){
            const usize last = (cursor + i) * Channels;
            Accumulate<1u>(voice, output.subspan(i * 2u), VectorSet(voice.samples[last], voice.samples[last + Channels - 1u], 0.0f, 0.0f), gains, envelope);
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
        if(rampRemaining)
            current = __hidden_audio_voice::RampGains(*this, current, rampRemaining, rampRemaining);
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

void AudioVoice::mix(const Span<f32> output, AudioGainRamp envelope)noexcept NWB_AUDIO_NONBLOCKING{
    if(virtualized){
        u32 frames = static_cast<u32>(output.size() / s_AudioChannels);
        rampRemaining -= Min(rampRemaining, frames);
        while(frames && position < length){
            if(!pitchRemaining && step <= Limit<u64>::s_Max / frames){
                advance(step * frames);
                break;
            }
            advance(nextStep());
            --frames;
        }
        return;
    }
    const SIMDVectorSingle gains = VectorSet(left, right, left, right);
    if(!pitchRemaining && step == s_FrameUnits && position % s_FrameUnits == 0u){
        if(channels == 1u)
            __hidden_audio_voice::MixDirect<1u>(*this, output, gains, envelope);
        else
            __hidden_audio_voice::MixDirect<2u>(*this, output, gains, envelope);
        return;
    }

    constexpr f32 s_InverseFrameUnits = 1.0f / static_cast<f32>(s_FrameUnits);
    for(usize i = 0u; i < output.size() && position < length; i += 4u){
        const SIMDVectorSingle first = sourcePair();
        const f32 a = static_cast<f32>(position % s_FrameUnits);
        advance(nextStep());

        const b8 hasSecond = output.size() - i >= 4u && position < length;
        SIMDVectorSingle second = VectorZero();
        f32 b = 0.0f;
        if(hasSecond){
            second = sourcePair();
            b = static_cast<f32>(position % s_FrameUnits);
            advance(nextStep());
        }

        const SIMDVectorSingle base = VectorPermute<0, 1, 4, 5>(first, second);
        const SIMDVectorSingle next = VectorPermute<2, 3, 6, 7>(first, second);
        const SIMDVectorSingle fraction = VectorMultiply(VectorSet(a, a, b, b), VectorReplicate(s_InverseFrameUnits));
        const SIMDVectorSingle stereo = VectorMultiplyAdd(VectorSubtract(next, base), fraction, base);
        if(hasSecond)
            __hidden_audio_voice::Accumulate<2u>(*this, output.subspan(i), stereo, gains, envelope);
        else
            __hidden_audio_voice::Accumulate<1u>(*this, output.subspan(i), stereo, gains, envelope);
    }
}

AudioVoiceState::Enum AudioVoice::mix(AudioStreamLane& stream, const Span<f32> output, AudioGainRamp envelope, AudioMixerReport* const report)noexcept NWB_AUDIO_NONBLOCKING{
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

    const SIMDVectorSingle gains = VectorSet(left, right, left, right);
    constexpr f32 s_InverseFrameUnits = 1.0f / static_cast<f32>(s_FrameUnits);
    u64 read = stream.m_consumed.load(MemoryOrder::relaxed);
    const u64 end = read + streamFrames;
    const Span<const f32> samples = stream.m_samples;
    for(usize i = 0u; i < output.size(); i += s_AudioChannels){
        const u64 fraction = position % s_FrameUnits;
        const b8 interpolate = fraction != 0u && (looping || length - position > s_FrameUnits);
        if(read >= end || (interpolate && end - read < 2u)){
            const usize missing = (output.size() - i) / s_AudioChannels;
            stream.m_starved.fetch_add(missing, MemoryOrder::relaxed);
            if(report)
                report->starvedFrames += missing;
            break;
        }

        if(virtualized){
            if(rampRemaining)
                --rampRemaining;
        }
        else{
            const usize first = read % stream.m_capacity * channels;
            SIMDVectorSingle stereo = VectorSet(samples[first], samples[first + channels - 1u], 0.0f, 0.0f);
            if(interpolate){
                const usize second = (read + 1u) % stream.m_capacity * channels;
                const SIMDVectorSingle next = VectorSet(samples[second], samples[second + channels - 1u], 0.0f, 0.0f);
                stereo = VectorMultiplyAdd(VectorSubtract(next, stereo), VectorReplicate(static_cast<f32>(fraction) * s_InverseFrameUnits), stereo);
            }
            __hidden_audio_voice::Accumulate<1u>(*this, output.subspan(i), stereo, gains, envelope);
        }

        const u64 remaining = length - position;
        const u64 increment = nextStep();
        if(!looping && increment >= remaining){
            read += (remaining + fraction) / s_FrameUnits;
            position = length;
            break;
        }
        read += increment / s_FrameUnits + (fraction + increment % s_FrameUnits) / s_FrameUnits;
        advance(increment);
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
    else
        position = looping ? (increment - remaining) % length : length;
}

SIMDVectorSingle AudioVoice::sourcePair()const noexcept{
    const usize first = static_cast<usize>(sourceFrame()) * channels;
    const usize second = first + channels < samples.size() ? first + channels : (looping ? 0u : first);
    if(channels == 1u)
        return VectorSet(samples[first], samples[first], samples[second], samples[second]);
    return VectorSet(samples[first], samples[first + 1u], samples[second], samples[second + 1u]);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

