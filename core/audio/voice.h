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
    u32 channels = 0u;
    u32 bus = s_AudioMasterBus;
    f32 pitch = 1.0f;
    f32 left = 1.0f;
    f32 right = 1.0f;
    f32 startLeft = 1.0f;
    f32 startRight = 1.0f;
    u32 rampRemaining = 0u;
    b8 spatial = false;
    b8 looping = false;
    b8 paused = false;


    [[nodiscard]] static u64 PlaybackStep(u32 sampleRate, f32 pitch)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u32 sourceFrame()const noexcept{ return static_cast<u32>(position / s_FrameUnits); }
    void setGains(f32 volume, f32 pan, b8 pointSource)noexcept NWB_AUDIO_NONBLOCKING;
    void mix(Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] AudioVoiceState::Enum mix(AudioStreamLane& stream, Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;


private:
    void advance()noexcept;
    [[nodiscard]] SIMDVectorSingle sourcePair()const noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

