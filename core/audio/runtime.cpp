// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "runtime.h"

#include <global/arena_c_allocator.h>
#include <global/scope_exit.h>

#include <miniaudio.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_device{
    inline constexpr Name s_DeviceArena("core/audio/device");

    void Playback(ma_device* const device, void* const output, const void*, const ma_uint32 frameCount)noexcept NWB_AUDIO_NONBLOCKING{
        auto& stream = *static_cast<AudioStream*>(device->pUserData);
        const Span<f32> samples(static_cast<f32*>(output), static_cast<usize>(frameCount) * s_AudioChannels);
        if(!stream.read(samples))
            FOUNDATION_MEMSET(output, 0, samples.size_bytes());
    }

    ma_context_config ContextConfig(Alloc::GlobalArena& arena)noexcept{
        ma_context_config config = ma_context_config_init();
        config.allocationCallbacks.pUserData = &arena;
        config.allocationCallbacks.onMalloc = [](const usize size, void* const context)noexcept -> void*{
            return AllocateArenaCMemory(*static_cast<Alloc::GlobalArena*>(context), size);
        };
        config.allocationCallbacks.onRealloc = [](void* const pointer, const usize size, void* const context)noexcept -> void*{
            return ReallocateArenaCMemory(*static_cast<Alloc::GlobalArena*>(context), pointer, size);
        };
        config.allocationCallbacks.onFree = [](void* const pointer, void* const context)noexcept{
            DeallocateArenaCMemory(*static_cast<Alloc::GlobalArena*>(context), pointer);
        };
        return config;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioRuntime::Device{
    ma_device handle;
};

AudioRuntime::AudioRuntime()
    : m_deviceArena(__hidden_audio_device::s_DeviceArena)
{}

AudioRuntime::~AudioRuntime()noexcept{
    stop();
}

Expected<void, AudioError::Enum> AudioRuntime::start(const AudioMixerConfig& mixerConfig){
    if(m_device)
        return MakeUnexpected(AudioError::AlreadyRunning);

    const usize required = AudioStream::RequiredMixerBytes(mixerConfig);
    if(required == 0u)
        return MakeUnexpected(AudioError::InvalidMixerConfig);
    if(mixerConfig.memoryBudgetBytes < required)
        return MakeUnexpected(AudioError::MixerBudgetExceeded);

    auto device = MakeGlobalUnique<Device>(m_deviceArena);
    if(!device)
        return MakeUnexpected(AudioError::OutOfMemory);

    const ma_context_config context = __hidden_audio_device::ContextConfig(m_deviceArena);
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.sampleRate = s_AudioSampleRate;
    config.playback.format = ma_format_f32;
    config.playback.channels = s_AudioChannels;
    config.periodSizeInFrames = s_AudioBlockFrames;
    config.noPreSilencedOutputBuffer = MA_TRUE;
    config.noFixedSizedCallback = MA_TRUE;
    config.noClip = MA_TRUE;
    config.dataCallback = __hidden_audio_device::Playback;
    config.pUserData = &m_stream;

    const ma_result result = ma_device_init_ex(nullptr, 0u, &context, &config, &device->handle);
    if(result != MA_SUCCESS)
        return MakeUnexpected(result == MA_OUT_OF_MEMORY ? AudioError::OutOfMemory : AudioError::DeviceUnavailable);

    ScopeExit rollback([&]()noexcept{
        ma_device_uninit(&device->handle);
        m_stream.stop();
    });
    if(const auto started = m_stream.start(mixerConfig); !started)
        return MakeUnexpected(started.error());
    if(ma_device_start(&device->handle) != MA_SUCCESS)
        return MakeUnexpected(AudioError::DeviceStartFailed);

    rollback.release();
    m_device = Move(device);
    return {};
}

void AudioRuntime::stop()noexcept{
    if(!m_device)
        return;

    ma_device_uninit(&m_device->handle);
    m_stream.stop();
    m_device.reset();
}

b8 AudioRuntime::running()const noexcept{
    return m_device && ma_device_is_started(&m_device->handle);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

