// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/global.h>

#include <global/array.h>
#include <global/expected.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if __has_cpp_attribute(clang::nonblocking)
#define NWB_AUDIO_NONBLOCKING [[clang::nonblocking]]
#else
#define NWB_AUDIO_NONBLOCKING
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_AudioSampleRate = 48000u;
inline constexpr u32 s_AudioChannels = 2u;
inline constexpr u32 s_AudioBlockFrames = 256u;
inline constexpr u32 s_AudioBufferFrames = 4u * s_AudioBlockFrames;
inline constexpr u32 s_AudioMasterBus = 0u;
inline constexpr u32 s_AudioMaxVoices = 4096u;
inline constexpr u32 s_AudioMaxPriority = 255u;
inline constexpr u32 s_AudioDefaultPriority = 128u;
inline constexpr u32 s_AudioInheritPriority = Limit<u32>::s_Max;
inline constexpr u32 s_AudioMaxBuses = 32u;
inline constexpr u32 s_AudioSpatialRampFrames = 64u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AudioError{
    enum Enum : u8{
        IncompleteFrame,
        AlreadyRunning,
        NotRunning,
        ConcurrentRead,
        MixerBudgetExceeded,
        OutOfMemory,
        DeviceUnavailable,
        DeviceStartFailed,
        InvalidDevice,
        InvalidClip,
        InvalidWave,
        UnsupportedWaveFormat,
        InvalidMixerConfig,
        InvalidVoiceParameters,
        InvalidVoice,
        VoiceLimitReached,
        InstanceLimitReached,
        CommandQueueFull,
        WrongThread,
        InvalidBus,
        InvalidDspGraph,
        DspCapacityExceeded,
        InvalidAcoustics,
        AcousticsBudgetExceeded,
        DiagnosticsBudgetExceeded,
        DiagnosticsDisabled,
        GraphPending,
        SnapshotPending,
        InvalidSnapshot,
        InvalidEvent,
        InvalidMusic,
        TransitionPending,
        InvalidParameter,
        InvalidTimelineConfig,
        TimelineBudgetExceeded,
        InvalidSchedule,
        TimelineFull,
        InvalidGainBatch,
        InvalidStreamingConfig,
        StreamingBudgetExceeded,
        StreamLimitReached,
        StreamReadFailed,
        StreamTaskRejected,
        InvalidStream,
        InvalidSeek,
        StreamNotReady,
        DecodeFailed,
        None,
    };
};

namespace AudioVoiceState{
    enum Enum : u32{
        Stopped,
        Pending,
        Scheduled,
        Playing,
        Paused,
        Virtual,
    };
};

namespace AudioVoiceOverflow{
    enum Enum : u8{
        Reject,
        ReplaceOldest,
        ReplaceQuietest,
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioMixerConfig{
    usize memoryBudgetBytes = 64u * 1024u;
    u32 maxVoices = 64u;
    u32 maxRenderedVoices = 0u;
    u32 commandCapacity = 256u;
    u32 busCount = 8u;
    u32 sendCapacity = 16u;
    u32 effectCapacity = 8u;
    u32 delayFrameCapacity = 2048u;
};

struct AudioTimelineConfig{
    usize memoryBudgetBytes = 16u * 1024u;
    u32 capacity = 256u;
};

struct AudioMixerStats{
    u32 pending = 0u;
    u32 scheduled = 0u;
    u32 timelineEntries = 0u;
    u32 playing = 0u;
    u32 paused = 0u;
    u32 virtualized = 0u;
    u64 replacements = 0u;
};

struct AudioBusMeter{
    f32 peakLeft = 0.0f;
    f32 peakRight = 0.0f;
    f32 rmsLeft = 0.0f;
    f32 rmsRight = 0.0f;
    f32 heldLeft = 0.0f;
    f32 heldRight = 0.0f;
    f32 integratedRmsLeft = 0.0f;
    f32 integratedRmsRight = 0.0f;
    u64 overFrames = 0u;
};

struct AudioMixerReport{
    u64 firstFrame = 0u;
    u64 measuredFrames = 0u;
    u64 blocks = 0u;
    u64 commands = 0u;
    u64 lateActions = 0u;
    u64 starvedFrames = 0u;
    u64 streamErrors = 0u;
    u64 commandOverflows = 0u;
    u64 timelineOverflows = 0u;
    u32 blockFrames = 0u;
    u32 peakCommands = 0u;
    u32 peakTimeline = 0u;
    u32 queuedCommands = 0u;
    u32 busCount = 0u;
    AudioMixerStats voices{};

    Array<AudioBusMeter, s_AudioMaxBuses> buses{};


    [[nodiscard]] Expected<AudioBusMeter, AudioError::Enum> meter(const u32 bus)const noexcept{
        if(bus >= busCount)
            return MakeUnexpected(AudioError::InvalidBus);
        return buses[bus];
    }
};

struct AudioOutputStats{
    u64 writtenFrames = 0u;
    u64 consumedFrames = 0u;
    u64 discardedFrames = 0u;
    u64 underrunFrames = 0u;
    u64 underruns = 0u;
    u64 refills = 0u;
    u64 busyNs = 0u;
    u64 lastRefillNs = 0u;
    u64 peakRefillNs = 0u;
    u64 missedDeadlines = 0u;
    u32 queuedFrames = 0u;
};

struct AudioVoiceMix{
    f32 volume = 1.0f;
    f32 pan = 0.0f;
    f32 pitch = 1.0f;
};

struct AudioSpatialMix{
    f32 gain = 1.0f;
    f32 pan = 0.0f;
    f32 doppler = 1.0f;
    b8 enabled = false;
};

struct AudioAcousticsConfig{
    usize memoryBudgetBytes = 64u * 1024u;
    u32 historySamples = 4096u;
};

struct AudioAcousticMix{
    f32 occlusion = 0.0f;
    f32 reverb = 0.0f;


    [[nodiscard]] b8 enabled()const noexcept{ return occlusion != 0.0f || reverb != 0.0f; }
};

struct AudioVoiceParams{
    f32 volume = 1.0f;
    f32 pan = 0.0f;
    f32 pitch = 1.0f;
    u32 startFrame = 0u;
    u64 startTime = 0u;
    u64 stopTime = 0u;
    u32 bus = s_AudioMasterBus;
    b8 looping = false;
    b8 paused = false;
    b8 allowReplacement = true;
    AudioSpatialMix spatial{};
    AudioAcousticMix acoustics{};
    u32 priority = s_AudioInheritPriority;
    u64 group = 0u;
    u32 maxInstances = 0u;
    AudioVoiceOverflow::Enum overflow = AudioVoiceOverflow::Reject;
};

struct AudioVoiceHandle{
    u64 generation = 0u;
    u32 index = Limit<u32>::s_Max;

    [[nodiscard]] b8 operator==(const AudioVoiceHandle&)const noexcept = default;

    [[nodiscard]] b8 valid()const noexcept{ return generation != 0u && index != Limit<u32>::s_Max; }
};

struct AudioGainChange{
    AudioVoiceHandle voice{};
    u64 time = 0u;
    u32 frames = 0u;
    f32 gain = 1.0f;
    b8 fadeIn = false;
    b8 stopAfter = false;
};

struct AudioVoiceSnapshot{
    AudioVoiceState::Enum state = AudioVoiceState::Stopped;
    u32 sourceFrame = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

