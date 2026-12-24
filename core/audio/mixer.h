// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "clip.h"
#include "dsp.h"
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
        Volume,
        Pan,
        Pitch,
        Looping,
        Route,
        Graph,
        BusGain,
        MuteBus,
        UnmuteBus,
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioMixer final : NoCopy{
    friend class AudioRenderer;


private:
    struct Command{
        AudioVoiceHandle handle{};
        AudioMixerOperation::Enum operation = AudioMixerOperation::Play;
        AudioVoiceParams params{};
        u64 step = 0u;
    };

    struct Slot{
        AudioClip clip;
        u64 generation = 0u;
        Atomic<AudioVoiceSnapshot> snapshot{ AudioVoiceSnapshot{} };
        Atomic<b8> cancelled{ false };
    };

    static_assert(Atomic<AudioVoiceSnapshot>::is_always_lock_free && Atomic<u64>::is_always_lock_free && Atomic<b8>::is_always_lock_free);


private:
    [[nodiscard]] static usize RequiredBytes(const AudioMixerConfig& config);


private:
    AudioMixer()noexcept = default;


public:
    [[nodiscard]] Expected<AudioVoiceHandle, AudioError::Enum> play(const AudioClip& clip, const AudioVoiceParams& params = {})noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> stop(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> cancel(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> pause(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> resume(AudioVoiceHandle handle)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setVolume(AudioVoiceHandle handle, f32 volume)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setPan(AudioVoiceHandle handle, f32 pan)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setPitch(AudioVoiceHandle handle, f32 pitch)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setLooping(AudioVoiceHandle handle, b8 looping)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBus(AudioVoiceHandle handle, u32 bus)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setGraph(const AudioDspGraph& graph)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusGain(u32 bus, f32 gain)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusMuted(u32 bus, b8 muted)noexcept;
    [[nodiscard]] Expected<AudioVoiceSnapshot, AudioError::Enum> snapshot(AudioVoiceHandle handle)const noexcept;
    [[nodiscard]] Expected<usize, AudioError::Enum> collectFinished()noexcept;


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare(Alloc::PersistentArena& arena, const AudioMixerConfig& config);
    void reset()noexcept;
    void release()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> checkProducer()const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueue(Command command)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueueBus(AudioMixerOperation::Enum operation, u32 bus, f32 gain)noexcept;
    [[nodiscard]] b8 queueFull()const noexcept;
    void publish(const Command& command)noexcept;

    void retire(u32 index)noexcept;
    void apply(const Command& command)noexcept;
    void mix(Span<f32> interleaved)noexcept NWB_AUDIO_NONBLOCKING;


private:
    AudioDsp m_dsp;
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

