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
    b8 virtualized = false;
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
    b8 automatedGains = false;
    b8 spatial = false;
    b8 looping = false;
    b8 paused = false;
    u32 streamFrames = 0u;


    [[nodiscard]] static u64 PlaybackStep(u32 sampleRate, f32 pitch)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u32 sourceFrame()const noexcept{ return static_cast<u32>(position / s_FrameUnits); }
    void setMix(f32 volume, f32 pan, f32 nextPitch, b8 pointSource, b8 automate, u32 frames, b8 scheduled)noexcept NWB_AUDIO_NONBLOCKING;
    void mix(Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] AudioVoiceState::Enum mix(AudioStreamLane& stream, Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;


private:
    [[nodiscard]] f32 currentPitch()const noexcept;
    [[nodiscard]] u64 nextStep()noexcept;
    void advance(u64 increment)noexcept;
    [[nodiscard]] SIMDVectorSingle sourcePair()const noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

