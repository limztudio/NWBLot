// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/global.h>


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
inline constexpr u32 s_AudioMaxBuses = 32u;
inline constexpr u32 s_AudioSpatialRampFrames = 64u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AudioError{
    enum Enum : u8{
        InvalidTone,
        IncompleteFrame,
        AlreadyRunning,
        NotRunning,
        ConcurrentRead,
        MixerBudgetExceeded,
        OutOfMemory,
        DeviceUnavailable,
        DeviceStartFailed,
        InvalidClip,
        InvalidWave,
        UnsupportedWaveFormat,
        InvalidMixerConfig,
        InvalidVoiceParameters,
        InvalidVoice,
        VoiceLimitReached,
        CommandQueueFull,
        WrongThread,
        InvalidBus,
        InvalidDspGraph,
        DspCapacityExceeded,
        GraphPending,
    SnapshotPending,
    InvalidSnapshot,
    InvalidEvent,
    InvalidParameter,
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
        Playing,
        Paused,
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioMixerConfig{
    usize memoryBudgetBytes = 64u * 1024u;
    u32 maxVoices = 64u;
    u32 commandCapacity = 256u;
    u32 busCount = 8u;
    u32 sendCapacity = 16u;
    u32 effectCapacity = 8u;
    u32 delayFrameCapacity = 2048u;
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

struct AudioVoiceParams{
    f32 volume = 1.0f;
    f32 pan = 0.0f;
    f32 pitch = 1.0f;
    u32 startFrame = 0u;
    u32 bus = s_AudioMasterBus;
    b8 looping = false;
    b8 paused = false;
    AudioSpatialMix spatial{};
};

struct AudioVoiceHandle{
    u64 generation = 0u;
    u32 index = Limit<u32>::s_Max;


    [[nodiscard]] b8 valid()const noexcept{ return generation != 0u && index != Limit<u32>::s_Max; }
    [[nodiscard]] b8 operator==(const AudioVoiceHandle&)const noexcept = default;
};

struct AudioVoiceSnapshot{
    AudioVoiceState::Enum state = AudioVoiceState::Stopped;
    u32 sourceFrame = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

