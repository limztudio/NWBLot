// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "decoder.h"

#include <core/alloc/persistent.h>

#include <global/atomic.h>
#include <global/optional.h>
#include <global/refcount_ptr.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CpuTaskScheduler;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioStreamingConfig{
    usize memoryBudgetBytes = 272u * 1024u;
    u32 maxStreams = 4u;
    u32 bufferFrames = 8192u;
    u32 prebufferFrames = 0u;
};

struct AudioStreamSnapshot{
    u64 starvedFrames = 0u;
    u32 bufferedFrames = 0u;
    u32 sampleRate = 0u;
    u32 frameCount = 0u;
    b8 ready = false;
    AudioError::Enum error = AudioError::None;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface IAudioStreamSource{
public:
    virtual ~IAudioStreamSource()noexcept = default;


public:
    [[nodiscard]] virtual Expected<void, AudioError::Enum> open(const Name& path, AudioDecoderSlot& decoder)const = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioStreamLane final : NoCopy{
    friend class AudioMixer;
    friend class AudioStreamingPool;
    friend struct AudioVoice;


private:
    struct Reservation{
        const IAudioStreamSource* source = nullptr;
        Name path;
        u32 startFrame = 0u;
        u16 index = Limit<u16>::s_Max;
        b8 looping = false;
    };

    struct Gate{
        Atomic<u64> ticket{ 0u };
        AudioStreamLane* lane = nullptr;
        Atomic<u32> references{ 1u };


        u32 addReference()noexcept{ return references.fetch_add(1u, MemoryOrder::relaxed) + 1u; }
        u32 release()noexcept{ return references.fetch_sub(1u, MemoryOrder::acq_rel) - 1u; }
    };


private:
    using GatePtr = RefCountPtr<Gate>;


private:
    class Request final : NoCopy{
    public:
        Request(const GatePtr& gate, u64 ticket)noexcept;
        Request(Request&&)noexcept = default;
        ~Request()noexcept;


    public:
        void operator()();


    private:
        GatePtr m_gate;
        u64 m_ticket;
    };


private:
    static constexpr u64 s_Running = 1u;
    static constexpr u32 s_PendingBuffer = Limit<u32>::s_Max;
    static_assert(Atomic<u64>::is_always_lock_free && Atomic<b8>::is_always_lock_free && Atomic<AudioError::Enum>::is_always_lock_free);


private:
    void assign(const Reservation& reservation)noexcept;
    void cancelRead(b8 wait)noexcept;
    [[nodiscard]] b8 idle()const noexcept;
    [[nodiscard]] AudioStreamSnapshot snapshot()const noexcept;
    [[nodiscard]] Expected<b8, AudioError::Enum> service(CpuTaskScheduler& scheduler);
    void refill();
    [[nodiscard]] Expected<void, AudioError::Enum> fill(u64 request);
    [[nodiscard]] u32 availableFrames()const noexcept NWB_AUDIO_NONBLOCKING;
    void seek(u32 frame)noexcept NWB_AUDIO_NONBLOCKING;


private:
    GatePtr m_gate;
    u64 m_ticket = s_Running;
    const IAudioStreamSource* m_source = nullptr;
    Name m_path;
    u16 m_owner = Limit<u16>::s_Max;
    u16 m_rankedVoice = Limit<u16>::s_Max;
    b8 m_rankedReady = false;
    Reservation m_waiting;
    u32 m_capacity = 0u;
    u32 m_prebuffer = 0u;
    u32 m_cachedFrames = 0u;
    Span<f32> m_samples;
    AudioDecoderSlot m_decoder;
    AudioStreamInfo m_info;
    Atomic<b8> m_looping{ false };
    Atomic<b8> m_opened{ false };
    Atomic<u64> m_seekGeneration{ 1u };
    Atomic<u64> m_bufferGeneration{ 0u };
    Atomic<AudioError::Enum> m_error{ AudioError::None };
    Atomic<u64> m_published{ 0u };
    Atomic<u64> m_consumed{ 0u };
    Atomic<u64> m_starved{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioStreamingPool final : NoCopy{
    friend class AudioMixer;


private:
    static constexpr u32 s_MaxStreams = 64u;


private:
    [[nodiscard]] static usize RequiredBytes(const AudioStreamingConfig& config);


public:
    ~AudioStreamingPool()noexcept;


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare(const AudioStreamingConfig& config);
    void reset()noexcept;
    void release()noexcept;


private:
    Optional<Alloc::PersistentArena> m_arena;
    PersistentUniquePtr<AudioStreamLane[]> m_lanes;
    PersistentUniquePtr<f32[]> m_samples;
    u32 m_capacity = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

