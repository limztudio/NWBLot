// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "types.h"

#include <core/alloc/persistent.h>

#include <global/atomic.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AudioEffectType{
    enum Enum : u8{
        LowPass,
        HighPass,
        Delay,
        Reverb,
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioBusDesc{
    u32 bus = s_AudioMasterBus;
    u32 parent = s_AudioMasterBus;
    f32 gain = 1.0f;
    b8 muted = false;
};

struct AudioBusSend{
    u32 source = s_AudioMasterBus;
    u32 destination = s_AudioMasterBus;
    f32 gain = 1.0f;
};

struct AudioEffectDesc{
    u32 bus = s_AudioMasterBus;
    AudioEffectType::Enum type = AudioEffectType::LowPass;
    f32 cutoffHz = 1000.0f;
    u32 delayFrames = 1024u;
    f32 feedback = 0.5f;
    f32 damping = 0.25f;
    f32 wet = 1.0f;
    b8 bypass = false;
};

struct AudioLimiterParams{
    b8 enabled = false;
    f32 ceiling = 1.0f;
    f32 releaseMs = 50.0f;
};

struct AudioDspGraph{
    Span<const AudioBusDesc> buses{};
    Span<const AudioBusSend> sends{};
    Span<const AudioEffectDesc> effects{};
    AudioLimiterParams limiter{};
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioDsp final : NoCopy{
    friend class AudioMixer;


private:
    static_assert(s_AudioMaxBuses <= sizeof(u32) * 8u);


private:
    struct alignas(64) Buffer{
        Array<f32, s_AudioBlockFrames * s_AudioChannels> samples;
    };

    struct Bus{
        u32 parent = s_AudioMasterBus;
        u32 firstSend = 0u;
        u32 sendCount = 0u;
        u32 firstEffect = 0u;
        u32 effectCount = 0u;
        f32 gain = 1.0f;
        b8 muted = false;
    };

    struct Effect{
        static constexpr Array<u32, 4u> s_ReverbLengths = { 701u, 809u, 947u, 1151u };
        static constexpr u32 s_ReverbSamples = s_ReverbLengths[0] + s_ReverbLengths[1] + s_ReverbLengths[2] + s_ReverbLengths[3];

        AudioEffectType::Enum type = AudioEffectType::LowPass;
        f32 wet = 1.0f;
        f32 coefficient = 0.0f;
        f32 feedback = 0.0f;
        u32 offset = 0u;
        u32 delayFrames = 0u;
        u32 filled = 0u;
        Array<u32, 4u> cursors{};
        SIMDVectorSingle state = VectorZero();


        [[nodiscard]] Expected<void, AudioError::Enum> compile(const AudioEffectDesc& desc, u32 capacity, u32& usedSamples)noexcept;
        void reset()noexcept;
        void filter(Span<f32> samples)noexcept NWB_AUDIO_NONBLOCKING;
        void delay(Span<f32> samples, Span<f32> history)noexcept NWB_AUDIO_NONBLOCKING;
        void reverb(Span<f32> samples, Span<f32> history)noexcept NWB_AUDIO_NONBLOCKING;
    };

    struct Plan{
        PersistentUniquePtr<Bus[]> buses;
        PersistentUniquePtr<AudioBusSend[]> sends;
        PersistentUniquePtr<Effect[]> effects;
        Array<u32, s_AudioMaxBuses> order{};
        u32 effectCount = 0u;
        b8 limiting = false;
        f32 ceiling = 1.0f;
        f64 release = 1.0;
        f64 limiterGain = 1.0;


        [[nodiscard]] b8 sort(u32 busCount)noexcept;
        [[nodiscard]] Expected<void, AudioError::Enum> compile(const AudioDspGraph& graph, const AudioMixerConfig& config)noexcept;
        void master(Span<f32> output)noexcept;
    };


private:
    [[nodiscard]] static usize RequiredBytes(const AudioMixerConfig& config);
    [[nodiscard]] static b8 ValidGain(f32 gain)noexcept;


private:
    AudioDsp()noexcept = default;


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare(Alloc::PersistentArena& arena, const AudioMixerConfig& config);
    void reset()noexcept;
    void release()noexcept;

    [[nodiscard]] b8 validBus(const u32 bus)const noexcept{ return bus < m_config.busCount; }
    [[nodiscard]] Expected<void, AudioError::Enum> stage(const AudioDspGraph& graph)noexcept;
    void activate()noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] Bus& activeBus(const u32 bus)noexcept{ return m_plans[m_active].buses[bus]; }
    [[nodiscard]] Span<f32> input(u32 bus, Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;
    void process(Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;


private:
    AudioMixerConfig m_config;
    Array<Plan, 2u> m_plans;
    PersistentUniquePtr<Buffer[]> m_buffers;
    PersistentUniquePtr<f32[]> m_history;
    u32 m_touched = 0u;
    u32 m_active = 0u;
    Atomic<b8> m_pending{ false };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

