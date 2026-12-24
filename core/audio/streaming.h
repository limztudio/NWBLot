// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "types.h"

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
};

struct AudioStreamInfo{
    u32 sampleRate = 0u;
    u32 channels = 0u;
    u32 frameCount = 0u;
};

struct AudioStreamSnapshot{
    u64 starvedFrames = 0u;
    u32 bufferedFrames = 0u;
    b8 ready = false;
    AudioError::Enum error = AudioError::None;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface IAudioStreamSource{
public:
    virtual ~IAudioStreamSource()noexcept = default;


public:
    [[nodiscard]] virtual Expected<AudioStreamInfo, AudioError::Enum> open(const Name& path)const = 0;
    [[nodiscard]] virtual Expected<usize, AudioError::Enum> readPcm(const Name& path, u64 byteOffset, Span<u8> destination)const = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioStreamLane final : NoCopy{
    friend class AudioMixer;
    friend class AudioStreamingPool;
    friend struct AudioVoice;


private:
    struct Gate{
        Atomic<u64> ticket{ 0u };
        AudioStreamLane* lane = nullptr;
        Atomic<u32> references{ 1u };


        u32 addReference()noexcept{ return references.fetch_add(1u, MemoryOrder::relaxed) + 1u; }
        u32 release()noexcept{ return references.fetch_sub(1u, MemoryOrder::acq_rel) - 1u; }
    };

    using GatePtr = RefCountPtr<Gate>;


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
    static_assert(Atomic<u64>::is_always_lock_free && Atomic<b8>::is_always_lock_free && Atomic<AudioError::Enum>::is_always_lock_free);


private:
    void assign(const IAudioStreamSource& source, const Name& path, const AudioVoiceParams& params)noexcept;
    void cancelRead(b8 wait)noexcept;
    [[nodiscard]] b8 idle()const noexcept;
    [[nodiscard]] AudioStreamSnapshot snapshot()const noexcept;
    [[nodiscard]] Expected<b8, AudioError::Enum> service(CpuTaskScheduler& scheduler);
    void refill();
    [[nodiscard]] Expected<void, AudioError::Enum> readFrames(u64 first, u32 count);


private:
    GatePtr m_gate;
    u64 m_ticket = s_Running;
    const IAudioStreamSource* m_source = nullptr;
    Name m_path;
    b8 m_assigned = false;
    u32 m_capacity = 0u;
    Span<f32> m_samples;
    AudioStreamInfo m_info;
    f32 m_pitch = 1.0f;
    Atomic<b8> m_looping{ false };
    Atomic<b8> m_ready{ false };
    Atomic<AudioError::Enum> m_error{ AudioError::None };
    Atomic<u64> m_published{ 0u };
    Atomic<u64> m_consumed{ 0u };
    Atomic<u64> m_starved{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioStreamingPool final : NoCopy{
    friend class AudioMixer;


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

