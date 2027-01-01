// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "renderer.h"

#include <global/array.h>
#include <global/sync.h>
#include <global/thread.h>
#include <global/timer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioStream final : NoCopy{
    friend class AudioRuntime;


private:
    enum WorkerMode : u8{
        Playback,
        Silent,
        Suspended,
        Stopped,
    };

    struct alignas(64) OutputBuffer{
        Array<f32, s_AudioBufferFrames * s_AudioChannels> samples;
    };


private:
    static constexpr u32 s_Running = 1u;
    static constexpr u32 s_Reading = 2u;
    static constexpr u64 s_RefillIntervalMS = s_MillisecondsInSecond * s_AudioBlockFrames / (2u * s_AudioSampleRate);
    static_assert(s_RefillIntervalMS > 0u);
    static_assert(Atomic<u32>::is_always_lock_free && Atomic<u64>::is_always_lock_free);


public:
    [[nodiscard]] static usize RequiredMixerBytes(const AudioMixerConfig& config = {});


public:
    ~AudioStream()noexcept;


public:
    [[nodiscard]] Expected<void, AudioError::Enum> start(const AudioMixerConfig& config = {});
    void stop()noexcept;
    [[nodiscard]] AudioMixer& mixer()noexcept{ return m_renderer.mixer(); }

    [[nodiscard]] Expected<usize, AudioError::Enum> read(Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] u64 sampleClock()const noexcept{ return m_written.load(MemoryOrder::acquire); }
    [[nodiscard]] AudioOutputStats outputStats()const noexcept;


private:
    [[nodiscard]] u64 consumedFrames()const noexcept{ return m_read.load(MemoryOrder::acquire); }
    void setMode(WorkerMode mode)noexcept;
    void process()noexcept;
    void refill(b8 discard)noexcept;
    void renderAhead(u64 blocks, b8 discard)noexcept NWB_AUDIO_NONBLOCKING;


private:
    AudioRenderer m_renderer;
    PersistentUniquePtr<OutputBuffer> m_output;
    Thread m_worker;
    Semaphore<1> m_wake{ 0 };
    Semaphore<1> m_applied{ 0 };
    WorkerMode m_request = Stopped;
    Atomic<u32> m_readState{ 0u };
    alignas(64) Atomic<u64> m_written{ 0u };
    Atomic<u64> m_discarded{ 0u };
    Atomic<u64> m_refills{ 0u };
    Atomic<u64> m_busyNs{ 0u };
    Atomic<u64> m_lastRefillNs{ 0u };
    Atomic<u64> m_peakRefillNs{ 0u };
    Atomic<u64> m_missedDeadlines{ 0u };
    alignas(64) Atomic<u64> m_read{ 0u };
    Atomic<u64> m_underrunFrames{ 0u };
    Atomic<u64> m_underruns{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

