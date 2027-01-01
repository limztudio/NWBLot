// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "types.h"

#include <core/alloc/persistent.h>

#include <global/atomic.h>
#include <global/optional.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioDiagnostics final : NoCopy{
    friend class AudioMixer;
    friend class AudioDsp;


private:
    static constexpr u32 s_Fresh = 4u;
    static_assert(Atomic<u32>::is_always_lock_free && Atomic<u64>::is_always_lock_free);


private:
    struct Level{
        SIMDVectorSingle peak = VectorZero();
        SIMDVectorSingle squares = VectorZero();
        f64 energyLeft = 0.0;
        f64 energyRight = 0.0;
        f32 heldLeft = 0.0f;
        f32 heldRight = 0.0f;
        u64 overFrames = 0u;
    };

    struct Reading{
        AudioMixerReport report;
        u64 session = 0u;
    };

    struct Storage{
        Array<Level, s_AudioMaxBuses> levels;
        Array<Reading, 3u> buffers;
        Atomic<u32> middle{ 2u };
        u32 front = 0u;
        u32 back = 1u;
        u32 measured = 0u;
        u32 last = 0u;
    };


private:
    void reset()noexcept;
    void release()noexcept;
    [[nodiscard]] AudioMixerReport read()noexcept;
    void begin(u64 frame, u32 frames, u32 buses, u32 commands)noexcept NWB_AUDIO_NONBLOCKING;
    void measure(u32 bus, Span<const f32> samples, f32 gain, Span<f32> clipped = {})noexcept NWB_AUDIO_NONBLOCKING;
    void finish()noexcept NWB_AUDIO_NONBLOCKING;


private:
    Optional<Alloc::PersistentArena> m_arena;
    PersistentUniquePtr<Storage> m_storage;
    Atomic<u64> m_session{ 0u };
    u64 m_commandOverflows = 0u;
    u64 m_timelineOverflows = 0u;
    AudioMixerReport* m_active = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

