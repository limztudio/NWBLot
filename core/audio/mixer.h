// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "clip.h"
#include "dsp.h"
#include "streaming.h"
#include "voice.h"

#include <core/alloc/persistent.h>

#include <global/atomic.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AudioMixerOperation{
    enum Enum : u8{
        Play,
        Stop,
        Pause,
        Resume,
        Mix,
        Automate,
        Seek,
        Looping,
        Route,
        Graph,
        Snapshot,
        BusGain,
        MuteBus,
        UnmuteBus,
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioMixer final : NoCopy{
    friend class AudioRenderer;


private:
    static constexpr u32 s_NoStream = Limit<u32>::s_Max;


private:
    struct MixSettings{
        f32 volume = 1.0f;
        f32 pan = 0.0f;
        f32 pitch = 1.0f;
        AudioSpatialMix spatial{};
    };

    struct Command{
        AudioVoiceHandle handle{};
        u32 frame = 0u;
        u32 bus = s_AudioMasterBus;
        f32 volume = 1.0f;
        f32 pan = 0.0f;
        f32 pitch = 1.0f;
        AudioMixerOperation::Enum operation = AudioMixerOperation::Play;
        b8 looping = false;
        b8 paused = false;
        b8 spatial = false;
    };

    struct Slot{
        AudioClip clip;
        u64 generation = 0u;
        Atomic<AudioVoiceSnapshot> snapshot{ AudioVoiceSnapshot{} };
        Atomic<b8> cancelled{ false };
        u32 stream = s_NoStream;
        MixSettings settings;
    };

    static_assert(Atomic<AudioVoiceSnapshot>::is_always_lock_free && Atomic<u64>::is_always_lock_free && Atomic<b8>::is_always_lock_free);


private:
    [[nodiscard]] static usize RequiredBytes(const AudioMixerConfig& config);
    [[nodiscard]] static Expected<Command, AudioError::Enum> ResolveMix(const MixSettings& settings, u32 sampleRate)noexcept;


public:
    [[nodiscard]] static usize RequiredStreamingBytes(const AudioStreamingConfig& config = {});


private:
    AudioMixer()noexcept = default;


public:
    [[nodiscard]] Expected<AudioVoiceHandle, AudioError::Enum> play(const AudioClip& clip, const AudioVoiceParams& params = {})noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> prepareStreaming(const AudioStreamingConfig& config = {});
    [[nodiscard]] Expected<AudioVoiceHandle, AudioError::Enum> playStream(const IAudioStreamSource& source, const Name& path, const AudioVoiceParams& params = {});
    Expected<AudioVoiceHandle, AudioError::Enum> playStream(const IAudioStreamSource&&, const Name&, const AudioVoiceParams& = {}) = delete;
    [[nodiscard]] Expected<usize, AudioError::Enum> serviceStreams(CpuTaskScheduler& scheduler);
    [[nodiscard]] Expected<AudioStreamSnapshot, AudioError::Enum> streamSnapshot(AudioVoiceHandle handle)const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> detachStreamSource(const IAudioStreamSource& source)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> stop(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> cancel(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> pause(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> resume(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setVolume(AudioVoiceHandle handle, f32 volume)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setPan(AudioVoiceHandle handle, f32 pan)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setPitch(AudioVoiceHandle handle, f32 pitch)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setMix(AudioVoiceHandle handle, const AudioVoiceMix& mix, u32 frames)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setSpatial(AudioVoiceHandle handle, const AudioSpatialMix& spatial)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> seek(AudioVoiceHandle handle, u32 sourceFrame)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setLooping(AudioVoiceHandle handle, b8 looping)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBus(AudioVoiceHandle handle, u32 bus)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setGraph(const AudioDspGraph& graph)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setSnapshot(Span<const AudioBusLevel> levels, u32 frames)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> cancelSnapshot()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusGain(u32 bus, f32 gain)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusMuted(u32 bus, b8 muted)noexcept;
    [[nodiscard]] Expected<AudioVoiceSnapshot, AudioError::Enum> snapshot(AudioVoiceHandle handle)const noexcept;
    [[nodiscard]] Expected<usize, AudioError::Enum> collectFinished()noexcept;


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare(Alloc::PersistentArena& arena, const AudioMixerConfig& config);
    void reset()noexcept;
    void release()noexcept;
    void releaseStream(Slot& slot)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> checkProducer()const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> checkVoice(AudioVoiceHandle handle)const noexcept;
    template<typename T>
    [[nodiscard]] Expected<void, AudioError::Enum> updateMix(AudioVoiceHandle handle, T MixSettings::*field, const T& value)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueueMix(AudioVoiceHandle handle, const MixSettings& settings, AudioMixerOperation::Enum operation, u32 frames)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueue(const Command& command)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueueBus(AudioMixerOperation::Enum operation, u32 bus, f32 gain)noexcept;
    [[nodiscard]] b8 queueFull()const noexcept;
    [[nodiscard]] AudioVoiceHandle publishVoice(u32 index, const AudioVoiceParams& params, Command command)noexcept;
    void publish(const Command& command)noexcept;

    void retire(u32 index)noexcept;
    void apply(const Command& command)noexcept;
    void mix(Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING;


private:
    AudioDsp m_dsp;
    AudioStreamingPool m_streams;
    PersistentUniquePtr<Slot[]> m_slots;
    PersistentUniquePtr<AudioVoice[]> m_voices;
    PersistentUniquePtr<Command[]> m_commands;
    ThreadId m_producer;
    u32 m_capacity = 0u;
    u32 m_commandCapacity = 0u;
    alignas(64) Atomic<u64> m_published{ 0u };
    alignas(64) Atomic<u64> m_consumed{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

