// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "renderer.h"

#include <core/alloc/persistent.h>

#include <global/array.h>
#include <global/optional.h>
#include <global/sync.h>
#include <global/thread.h>
#include <global/timer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_AudioBufferFrames = 4u * s_AudioBlockFrames;

struct AudioMixerConfig{
    usize memoryBudgetBytes = 64u * 1024u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioStream final : NoCopy{
private:
    struct alignas(64) OutputBuffer{
        Array<f32, s_AudioBufferFrames * s_AudioChannels> samples;
    };

    struct MixerStorage{
        Alloc::PersistentArena arena;
        PersistentUniquePtr<OutputBuffer> output;

        explicit MixerStorage(usize arenaBytes);
    };


private:
    static constexpr u32 s_Running = 1u;
    static constexpr u32 s_Reading = 2u;
    static constexpr u64 s_RefillIntervalMS = s_MillisecondsInSecond * s_AudioBlockFrames / (2u * s_AudioSampleRate);
    static_assert(s_RefillIntervalMS > 0u);
    static_assert(Atomic<u32>::is_always_lock_free && Atomic<u64>::is_always_lock_free);


public:
    [[nodiscard]] static usize RequiredMixerBytes();


public:
    ~AudioStream()noexcept;


public:
    [[nodiscard]] Expected<void, AudioError::Enum> start(const AudioMixerConfig& config = {});
    void stop()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setTestTone(f32 frequencyHz, f32 amplitude)noexcept{
        return m_renderer.setTestTone(frequencyHz, amplitude);
    }

    [[nodiscard]] Expected<usize, AudioError::Enum> read(Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u64 sampleClock()const noexcept{ return m_written.load(MemoryOrder::acquire); }
    [[nodiscard]] u64 underrunFrames()const noexcept{ return m_underruns.load(MemoryOrder::relaxed); }


private:
    void process()noexcept;
    void renderAhead()noexcept NWB_AUDIO_NONBLOCKING;


private:
    Optional<MixerStorage> m_mixer;
    AudioRenderer m_renderer;
    Thread m_worker;
    Semaphore<1> m_stop{ 0 };
    Atomic<u32> m_readState{ 0u };
    alignas(64) Atomic<u64> m_written{ 0u };
    alignas(64) Atomic<u64> m_read{ 0u };
    Atomic<u64> m_underruns{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

