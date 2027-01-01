// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "types.h"

#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioStreamLane;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioGainRamp{
    f32 start = 1.0f;
    f32 target = 1.0f;
    u32 frames = 0u;
    u32 remaining = 0u;

    [[nodiscard]] f32 current()const noexcept{
        if(!remaining)
            return target;
        const f32 weight = static_cast<f32>(remaining) / static_cast<f32>(frames);
        return start * weight + target * (1.0f - weight);
    }
};

struct AudioResampleCache{
    struct Pair{
        u32 first;
        u32 second;
    };


    Array<Pair, s_AudioBlockFrames / 2u> pairs;
    Array<SIMDVectorSingle, s_AudioBlockFrames / 2u> weights;
    u64 step = 0u;
    u64 phase = 0u;
    u32 count = 0u;


    [[nodiscard]] b8 match(u64 increment, u64 start, u32 frames)noexcept NWB_AUDIO_NONBLOCKING;
};

struct AudioVoice{
    static constexpr u64 s_FrameUnits = static_cast<u64>(s_AudioSampleRate) << 16u;


    Span<const f32> samples;
    u64 generation = 0u;
    u64 position = 0u;
    u64 step = 0u;
    u64 length = 0u;
    u32 sampleRate = 0u;
    u8 channels = 0u;
    u8 bus = s_AudioMasterBus;
    u8 priority = s_AudioDefaultPriority;
    b8 virtualized : 1 = false;
    b8 automatedGains : 1 = false;
    b8 spatial : 1 = false;
    b8 looping : 1 = false;
    b8 paused : 1 = false;
    f32 gain = 1.0f;
    f32 pitch = 1.0f;
    f32 left = 1.0f;
    f32 right = 1.0f;
    f32 startLeft = 1.0f;
    f32 startRight = 1.0f;
    u32 rampFrames = 0u;
    u32 rampRemaining = 0u;
    f32 startPitch = 1.0f;
    u32 pitchFrames = 0u;
    u32 pitchRemaining = 0u;
    u32 streamFrames = 0u;


    [[nodiscard]] static u64 PlaybackStep(u32 sampleRate, f32 pitch)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u32 sourceFrame()const noexcept{ return static_cast<u32>(position / s_FrameUnits); }
    void setMix(f32 volume, f32 pan, f32 nextPitch, b8 pointSource, b8 automate, u32 frames, b8 scheduled)noexcept NWB_AUDIO_NONBLOCKING;
    void skip(u32 frames)noexcept NWB_AUDIO_NONBLOCKING;
    void mix(Span<f32> output, AudioGainRamp envelope, AudioResampleCache& cache)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] AudioVoiceState::Enum mix(AudioStreamLane& stream, Span<f32> output, AudioGainRamp envelope, AudioResampleCache& cache, AudioMixerReport* report)noexcept NWB_AUDIO_NONBLOCKING;


private:
    [[nodiscard]] f32 currentPitch()const noexcept;
    [[nodiscard]] u64 nextStep()noexcept;
    void advance(u64 increment)noexcept;
    void mixLoop(Span<f32> output, AudioGainRamp envelope, b8 direct, AudioResampleCache& cache)noexcept NWB_AUDIO_NONBLOCKING;

    template<b8 Streaming>
    [[nodiscard]] Conditional_T<Streaming, u32, void> resample(Span<f32> output, AudioGainRamp envelope, Span<const f32> source, u32 capacity, u64& read, AudioResampleCache& cache)noexcept NWB_AUDIO_NONBLOCKING;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

