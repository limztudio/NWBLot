// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "mixer.h"

#include <global/optional.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioRenderer final : NoCopy{
    friend class AudioStream;


private:
    struct Tone{
        f32 frequencyHz = 440.0f;
        f32 amplitude = 0.0f;
    };
    static_assert(Atomic<Tone>::is_always_lock_free);


public:
    [[nodiscard]] static usize RequiredMixerBytes(const AudioMixerConfig& config = {});


public:
    [[nodiscard]] Expected<void, AudioError::Enum> start(const AudioMixerConfig& config = {});
    void stop()noexcept;
    [[nodiscard]] AudioMixer& mixer()noexcept{ return m_mixer; }
    [[nodiscard]] Expected<void, AudioError::Enum> setTestTone(f32 frequencyHz, f32 amplitude)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> render(Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u64 sampleClock()const noexcept{ return m_sampleClock; }
    void reset()noexcept;


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare(const AudioMixerConfig& config, usize required);


private:
    Optional<Alloc::PersistentArena> m_arena;
    AudioMixer m_mixer;
    Atomic<Tone> m_tone{ Tone{} };
    u64 m_sampleClock = 0u;
    u64 m_phase = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

