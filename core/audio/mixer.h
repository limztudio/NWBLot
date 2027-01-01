// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "clip.h"
#include "diagnostics.h"
#include "dsp.h"
#include "streaming.h"
#include "voice.h"

#include <core/alloc/persistent.h>

#include <global/atomic.h>
#include <global/bit.h>
#include <global/optional.h>
#include <global/thread.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AudioMixerOperation{
    enum Enum : u8{
        Play,
        Schedule,
        Start,
        ClearTimeline,
        Gain,
        FadeIn,
        FadeOut,
        EndGain,
        EndFadeOut,
        Stop,
        Pause,
        Resume,
        Mix,
        Automate,
        Acoustics,
        Seek,
        Looping,
        Priority,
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
    static constexpr u16 s_NoStream = Limit<u16>::s_Max;
    static constexpr u16 s_NoSlot = Limit<u16>::s_Max;
    static constexpr u16 s_NoAction = Limit<u16>::s_Max;
    static constexpr u32 s_ReplacementSlots = 8u;
    static_assert(s_AudioMaxVoices + s_ReplacementSlots < s_NoSlot && s_AudioMaxBuses <= 256u);


private:
    struct MixSettings{
        f32 volume = 1.0f;
        f32 pan = 0.0f;
        f32 pitch = 1.0f;
        AudioSpatialMix spatial{};
    };

    struct Command{
        u64 generation = 0u;
        u32 argument = 0u;
        u16 index = s_NoSlot;
        u8 bus = s_AudioMasterBus;
        AudioMixerOperation::Enum operation = AudioMixerOperation::Play;
        f32 volume = 1.0f;
        f32 pan = 0.0f;
        f32 pitch = 1.0f;
        u8 priority = s_AudioDefaultPriority;
        b8 looping : 1 = false;
        b8 paused : 1 = false;
        b8 spatial : 1 = false;
        b8 acoustics : 1 = false;
    };

    static_assert(sizeof(Command) == 32u);

    struct Slot;

    struct TimedAction{
        Atomic<u64> order{ 0u };
        u64 frame = 0u;
        u64 stopTime = 0u;
        Command command;
    };

    struct Timeline{
        Optional<Alloc::PersistentArena> arena;
        PersistentUniquePtr<TimedAction[]> actions;
        PersistentUniquePtr<u16[]> heap;
        u32 capacity = 0u;
        u32 next = 0u;
        u32 count = 0u;
        b8 stale = false;


        void reset()noexcept;
        void release()noexcept;
        [[nodiscard]] b8 earlier(u16 a, u16 b)const noexcept;
        void push(u16 index)noexcept NWB_AUDIO_NONBLOCKING;
        void siftDown(u32 position)noexcept;
        [[nodiscard]] u16 pop()noexcept NWB_AUDIO_NONBLOCKING;
        void prune(Span<const AudioVoice> voices, Span<const Slot> slots)noexcept NWB_AUDIO_NONBLOCKING;
    };

    struct AcousticVoice{
        AudioAcousticMix initial;
        AudioAcousticMix current;
        AudioAcousticMix target;
        u32 remaining = 0u;
        b8 filtering = false;


        [[nodiscard]] b8 enabled()const noexcept{ return remaining || current.enabled(); }
        void set(const AudioAcousticMix& mix, b8 immediate)noexcept NWB_AUDIO_NONBLOCKING;
    };

    struct Acoustics{
        Optional<Alloc::PersistentArena> arena;
        AudioDsp::Plan plan;
        PersistentUniquePtr<AcousticVoice[]> voices;
        PersistentUniquePtr<AudioDsp::Buffer[]> buffers;
        PersistentUniquePtr<f32[]> history;
        u32 capacity = 0u;
        u32 bus = 0u;
        u32 samples = 0u;
        b8 tail = false;


        void reset()noexcept;
        void release()noexcept;
        [[nodiscard]] Span<f32> scratch(usize size)noexcept NWB_AUDIO_NONBLOCKING;
        void route(u32 index, Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;
        void process(Span<f32> output)noexcept NWB_AUDIO_NONBLOCKING;
    };

    struct Admission{
        u16 index = s_NoSlot;
        u16 victim = s_NoSlot;
        u16 stream = s_NoStream;
        b8 transfer = false;
        u16 action = s_NoAction;
    };

    struct Retirements{
        u32 count = 0u;
        u16 latest = s_NoSlot;
        u16 pending = s_NoSlot;
    };

    static_assert(Atomic<Retirements>::is_always_lock_free);

    struct VoiceSet{
        static constexpr u32 s_WordBits = sizeof(u64) * 8u;

        struct Cursor{
            Span<const u64> words;
            u64 pending = 0u;
            u32 next = 0u;
            u16 index = 0u;


            [[nodiscard]] b8 advance()noexcept{
                while(!pending){
                    if(next == words.size())
                        return false;
                    pending = words[next++];
                }
                index = static_cast<u16>((next - 1u) * s_WordBits + CountTrailingZeros(pending));
                pending &= pending - 1u;
                return true;
            }
        };


        Span<u64> words;
        u32 used = 0u;
        u32 count = 0u;


        [[nodiscard]] static constexpr u32 WordCount(const u32 capacity)noexcept{ return (capacity + s_WordBits - 1u) / s_WordBits; }
        [[nodiscard]] Cursor cursor()const noexcept{ return { words.first(used) }; }
        [[nodiscard]] b8 contains(const u32 index)const noexcept{
            const u32 word = index / s_WordBits;
            return word < used && (words[word] & (1ull << (index % s_WordBits))) != 0u;
        }
        void insert(const u32 index)noexcept{
            const u32 word = index / s_WordBits;
            const u64 mask = 1ull << (index % s_WordBits);
            while(used <= word)
                words[used++] = 0u;
            if(!(words[word] & mask)){
                words[word] |= mask;
                ++count;
            }
        }
        void erase(const u32 index)noexcept{
            words[index / s_WordBits] &= ~(1ull << (index % s_WordBits));
            --count;
            while(used && !words[used - 1u])
                --used;
        }
        void clear()noexcept{
            used = 0u;
            count = 0u;
        }
    };

    struct Slot{
        AudioClip clip;
        u64 generation = 0u;
        u64 group = 0u;
        Atomic<AudioVoiceSnapshot> snapshot{ AudioVoiceSnapshot{} };
        MixSettings settings;
        u16 stream = s_NoStream;
        u16 replaces = s_NoSlot;
        u16 gainAction = s_NoAction;
        u8 priority = s_AudioDefaultPriority;
        b8 superseded = false;
        b8 stopping = false;
        b8 scheduled = false;
        Atomic<b8> cancelled{ false };
        Atomic<b8> streamReady{ true };


        [[nodiscard]] b8 retiring()const noexcept{ return stopping || cancelled.load(MemoryOrder::relaxed); }
    };

    static_assert(Atomic<AudioVoiceSnapshot>::is_always_lock_free && Atomic<u64>::is_always_lock_free && Atomic<u32>::is_always_lock_free && Atomic<b8>::is_always_lock_free);


private:
    [[nodiscard]] static u32 SlotCount(const AudioMixerConfig& config)noexcept;
    [[nodiscard]] static usize RequiredBytes(const AudioMixerConfig& config);
    [[nodiscard]] static Expected<Command, AudioError::Enum> ResolveMix(const MixSettings& settings, u32 sampleRate)noexcept;


public:
    [[nodiscard]] static usize RequiredTimelineBytes(const AudioTimelineConfig& config = {});
    [[nodiscard]] static usize RequiredDiagnosticsBytes();
    [[nodiscard]] static usize RequiredStreamingBytes(const AudioStreamingConfig& config = {});


private:
    AudioMixer()noexcept = default;


public:
    [[nodiscard]] u64 sampleClock()const noexcept{ return m_renderHead.load(MemoryOrder::acquire); }
    [[nodiscard]] Expected<void, AudioError::Enum> prepareTimeline(const AudioTimelineConfig& config = {});
    [[nodiscard]] Expected<void, AudioError::Enum> clearTimeline()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> scheduleGains(Span<const AudioGainChange> changes)noexcept;
    [[nodiscard]] usize requiredAcousticsBytes(const AudioAcousticsConfig& config)const;
    [[nodiscard]] b8 acousticsPrepared()const noexcept{ return m_acoustics.arena.has_value(); }
    [[nodiscard]] Expected<void, AudioError::Enum> prepareAcoustics(const AudioEffectDesc& occlusion, const AudioEffectDesc& reverb, const AudioAcousticsConfig& config);
    [[nodiscard]] Expected<void, AudioError::Enum> setAcoustics(AudioVoiceHandle handle, const AudioAcousticMix& mix)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enableDiagnostics(usize memoryBudgetBytes = 16u * 1024u);
    [[nodiscard]] Expected<void, AudioError::Enum> resetDiagnostics()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> disableDiagnostics()noexcept;
    [[nodiscard]] Expected<AudioMixerReport, AudioError::Enum> diagnostics()noexcept;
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
    [[nodiscard]] Expected<void, AudioError::Enum> stopAt(AudioVoiceHandle handle, u64 time)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> pauseAt(AudioVoiceHandle handle, u64 time)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> resumeAt(AudioVoiceHandle handle, u64 time)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> seekAt(AudioVoiceHandle handle, u32 sourceFrame, u64 time)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setVolume(AudioVoiceHandle handle, f32 volume)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setPan(AudioVoiceHandle handle, f32 pan)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setPitch(AudioVoiceHandle handle, f32 pitch)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setMix(AudioVoiceHandle handle, const AudioVoiceMix& mix, u32 frames)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setSpatial(AudioVoiceHandle handle, const AudioSpatialMix& spatial)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> seek(AudioVoiceHandle handle, u32 sourceFrame)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setLooping(AudioVoiceHandle handle, b8 looping)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setPriority(AudioVoiceHandle handle, u32 priority)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBus(AudioVoiceHandle handle, u32 bus)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setGraph(const AudioDspGraph& graph)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setSnapshot(Span<const AudioBusLevel> levels, u32 frames)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> cancelSnapshot()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusGain(u32 bus, f32 gain)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusMuted(u32 bus, b8 muted)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusGainAt(u32 bus, f32 gain, u64 time)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setBusMutedAt(u32 bus, b8 muted, u64 time)noexcept;
    [[nodiscard]] Expected<AudioVoiceSnapshot, AudioError::Enum> snapshot(AudioVoiceHandle handle)const noexcept;
    [[nodiscard]] Expected<AudioMixerStats, AudioError::Enum> stats()const noexcept;
    [[nodiscard]] Expected<usize, AudioError::Enum> collectFinished()noexcept;


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare(Alloc::PersistentArena& arena, const AudioMixerConfig& config);
    void resetCounters()noexcept;
    void reset()noexcept;
    void release()noexcept;
    void releaseStream(u32 index)noexcept;
    [[nodiscard]] b8 acquireStream(u32 index)noexcept;
    [[nodiscard]] b8 validAcoustics(const AudioAcousticMix& mix)const noexcept;
    [[nodiscard]] Expected<Admission, AudioError::Enum> admit(const AudioVoiceParams& params, b8 streaming)noexcept;
    [[nodiscard]] Expected<u16, AudioError::Enum> reserveAction()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> checkProducer()const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> checkVoice(AudioVoiceHandle handle)const noexcept;
    template<typename T>
    [[nodiscard]] Expected<void, AudioError::Enum> updateMix(AudioVoiceHandle handle, T MixSettings::*field, const T& value)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueueMix(AudioVoiceHandle handle, const MixSettings& settings, AudioMixerOperation::Enum operation, u32 frames)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueue(AudioVoiceHandle handle, AudioMixerOperation::Enum operation, u32 argument = 0u, u64 time = 0u)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> enqueueBus(AudioMixerOperation::Enum operation, u32 bus, f32 gain, u64 time = 0u)noexcept;
    [[nodiscard]] u32 commandIndex(const u64 position)const noexcept{
        const u32 mask = m_commandCapacity - 1u;
        return (m_commandCapacity & mask) == 0u ? static_cast<u32>(position) & mask : static_cast<u32>(position % m_commandCapacity);
    }
    [[nodiscard]] b8 queueFull(u32 count = 1u)noexcept;
    [[nodiscard]] AudioVoiceHandle publishVoice(const Admission& admission, const AudioVoiceParams& params, Command command)noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> submit(const Command& command, u64 time)noexcept;
    void schedule(u16 index, const Command& command, u64 frame, u64 stopTime)noexcept;
    void publish(const Command& command)noexcept;

    void retire(u32 index)noexcept;
    void apply(const Command& command)noexcept;
    void receive(const Command& command, u64 frame)noexcept;
    [[nodiscard]] AudioGainRamp gainRamp(u32 index, u64 frame)const noexcept;
    [[nodiscard]] b8 applyGain(u16 action, u64 frame)noexcept;
    void dispatch(u64 frame)noexcept;
    [[nodiscard]] b8 outranks(u16 a, u16 b)const noexcept;
    [[nodiscard]] b8 refreshStream(u16 index, const AudioStreamLane& lane)noexcept NWB_AUDIO_NONBLOCKING;
    void selectVoices()noexcept NWB_AUDIO_NONBLOCKING;
    [[nodiscard]] b8 mixPair(VoiceSet::Cursor& voices, Span<f32> output, u64 duration)noexcept NWB_AUDIO_NONBLOCKING;
    void mixRange(Span<f32> interleaved, u64 frame, b8 discard)noexcept NWB_AUDIO_NONBLOCKING;
    void mix(Span<f32> interleaved, b8 discard)noexcept NWB_AUDIO_NONBLOCKING;


private:
    AudioDsp m_dsp;
    AudioDiagnostics m_diagnostics;
    AudioStreamingPool m_streams;
    Timeline m_timeline;
    Acoustics m_acoustics;
    b8 m_acousticsActive = false;
    PersistentUniquePtr<Slot[]> m_slots;
    PersistentUniquePtr<AudioVoice[]> m_voices;
    PersistentUniquePtr<Command[]> m_commands;
    PersistentUniquePtr<u16[]> m_selection;
    ThreadId m_producer;
    u64 m_replacements = 0u;
    u32 m_voiceLimit = 0u;
    u32 m_renderLimit = 0u;
    u32 m_capacity = 0u;
    u32 m_commandCapacity = 0u;
    PersistentUniquePtr<u64[]> m_masks;
    VoiceSet m_assigned;
    VoiceSet m_streamed;
    u32 m_admissions = 0u;
    u32 m_observedRetirements = 0u;
    u16 m_firstCandidate = 0u;
    alignas(64) Atomic<u64> m_renderHead{ 0u };
    Atomic<Retirements> m_retirements{ Retirements{} };
    VoiceSet m_live;
    u64 m_rankedStreams = 0u;
    u16 m_selectedCount = s_NoSlot;
    alignas(64) Atomic<u64> m_published{ 0u };
    alignas(64) Atomic<u64> m_consumed{ 0u };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

