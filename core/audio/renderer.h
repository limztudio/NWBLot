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


public:
    [[nodiscard]] static usize RequiredMixerBytes(const AudioMixerConfig& config = {});


public:
    [[nodiscard]] Expected<void, AudioError::Enum> start(const AudioMixerConfig& config = {});
    void stop()noexcept;
    [[nodiscard]] AudioMixer& mixer()noexcept{ return m_mixer; }
    [[nodiscard]] Expected<void, AudioError::Enum> render(Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u64 sampleClock()const noexcept{ return m_mixer.sampleClock(); }
    void reset()noexcept;


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare(const AudioMixerConfig& config, usize required);
    void renderBlock(const Span<f32> samples, const b8 discard)noexcept NWB_AUDIO_NONBLOCKING{ m_mixer.mix(samples, discard); }


private:
    Optional<Alloc::PersistentArena> m_arena;
    AudioMixer m_mixer;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

