// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/global.h>

#include <global/atomic.h>
#include <global/generic.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if __has_cpp_attribute(clang::nonblocking)
#define NWB_AUDIO_NONBLOCKING [[clang::nonblocking]]
#else
#define NWB_AUDIO_NONBLOCKING
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_AudioSampleRate = 48000u;
inline constexpr u32 s_AudioChannels = 2u;
inline constexpr u32 s_AudioBlockFrames = 256u;

namespace AudioError{
    enum Enum : u8{
        InvalidTone,
        IncompleteFrame,
        AlreadyRunning,
        NotRunning,
        ConcurrentRead,
        MixerBudgetExceeded,
        OutOfMemory,
        DeviceUnavailable,
        DeviceStartFailed,
    };
};


class AudioRenderer final : NoCopy{
private:
    struct Tone{
        f32 frequencyHz = 440.0f;
        f32 amplitude = 0.0f;
    };
    static_assert(Atomic<Tone>::is_always_lock_free);


public:
    [[nodiscard]] Expected<void, AudioError::Enum> setTestTone(f32 frequencyHz, f32 amplitude)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> render(Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u64 sampleClock()const noexcept{ return m_sampleClock; }
    void reset()noexcept;


private:
    Atomic<Tone> m_tone{ Tone{} };
    u64 m_sampleClock = 0u;
    u64 m_phase = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

