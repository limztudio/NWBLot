// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "diagnostics.h"
#include "effect.h"

#include <core/alloc/persistent.h>

#include <global/atomic.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioBusDesc{
    u32 bus = s_AudioMasterBus;
    u32 parent = s_AudioMasterBus;
    f32 gain = 1.0f;
    b8 muted = false;
};

struct AudioBusLevel{
    u32 bus = s_AudioMasterBus;
    f32 gain = 1.0f;
};

struct AudioBusSend{
    u32 source = s_AudioMasterBus;
    u32 destination = s_AudioMasterBus;
    f32 gain = 1.0f;
};

struct AudioDspGraph{
    Span<const AudioBusDesc> buses{};
    Span<const AudioBusSend> sends{};
    Span<const AudioEffectDesc> effects{};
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
        u32 preFaderCount = 0u;
        f32 gain = 1.0f;
        b8 muted = false;
    };

    struct SnapshotLevel{
        f32 start = 1.0f;
        f32 target = 1.0f;
        f32 pending = 1.0f;
    };

    struct Effect : NoCopy{
        AudioEffectDesc::Storage storage;
        IAudioEffect* processor = nullptr;
        u32 offset = 0u;
        u32 samples = 0u;


        ~Effect()noexcept;

        [[nodiscard]] Expected<void, AudioError::Enum> compile(const AudioEffectDesc& desc, u32 capacity, u32& usedSamples)noexcept;
        void release()noexcept;
    };

    struct Plan{
        PersistentUniquePtr<Bus[]> buses;
        PersistentUniquePtr<AudioBusSend[]> sends;
        PersistentUniquePtr<Effect[]> effects;
        PersistentUniquePtr<u64[]> written;
        Array<u32, s_AudioMaxBuses> order{};
        u32 effectCount = 0u;
        u32 historyWords = 0u;


        void clearEffects()noexcept;
        void reset()noexcept;
        [[nodiscard]] b8 sort(u32 busCount)noexcept;
        [[nodiscard]] Expected<void, AudioError::Enum> compile(const AudioDspGraph& graph, const AudioMixerConfig& config)noexcept;
        [[nodiscard]] b8 canSkipSilence(const Bus& bus)const noexcept NWB_AUDIO_NONBLOCKING;
        void process(u32 first, u32 count, Span<f32> samples, Span<f32> history)noexcept NWB_AUDIO_NONBLOCKING;
    };


private:
    [[nodiscard]] static constexpr u32 HistoryWords(const u32 samples)noexcept{
        return (samples + 63u) / 64u;
    }

    template<typename T>
    [[nodiscard]] static usize ArrayBytes(const usize count){
        return count == 0u ? 0u : Alloc::PersistentArena::StructureAlignedSize(sizeof(T) * count, alignof(T));
    }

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
    [[nodiscard]] Expected<void, AudioError::Enum> stageSnapshot(Span<const AudioBusLevel> levels)noexcept;
    void activateSnapshot(u32 frames)noexcept NWB_AUDIO_NONBLOCKING;

    [[nodiscard]] Bus& activeBus(const u32 bus)noexcept{ return m_plans[m_active].buses[bus]; }
    void restoreLevels()noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] b8 silentInput(const u32 bus)const noexcept NWB_AUDIO_NONBLOCKING{
        if(bus == s_AudioMasterBus || (m_touched & (1u << bus)))
            return false;
        const Bus& channel = m_plans[m_active].buses[bus];
        const SnapshotLevel& level = m_levels[bus];
        return !channel.effectCount && (channel.muted || channel.gain == 0.0f || (level.target == 0.0f && (!m_fadeRemaining || level.start == 0.0f)));
    }
    [[nodiscard]] Span<f32> input(u32 bus, Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;
    void process(Span<f32> output, AudioDiagnostics& diagnostics)noexcept NWB_AUDIO_NONBLOCKING;


private:
    AudioMixerConfig m_config;
    Array<Plan, 2u> m_plans;
    PersistentUniquePtr<Buffer[]> m_buffers;
    PersistentUniquePtr<f32[]> m_history;
    PersistentUniquePtr<SnapshotLevel[]> m_levels;
    u32 m_fadeFrames = 0u;
    u32 m_fadeRemaining = 0u;
    Atomic<b8> m_snapshotPending{ false };
    Atomic<b8> m_snapshotCancelled{ false };
    u32 m_touched = 0u;
    u32 m_active = 0u;
    Atomic<b8> m_pending{ false };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

