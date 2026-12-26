// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "runtime.h"

#include <core/common/log.h>

#include <global/arena_c_allocator.h>
#include <global/atomic_identity.h>

#include <miniaudio.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_device{
    inline constexpr Name s_DeviceArena("core/audio/device");
    inline constexpr u32 s_StallMS = 2000u;
    inline constexpr u32 s_InitialRetryMS = 250u;
    inline constexpr u32 s_MaxRetryMS = 4000u;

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


    struct Context final : NoCopy{
        ma_context handle{};
        b8 initialized = false;


        ~Context()noexcept{
            if(initialized){
                const ma_result result = ma_context_uninit(&handle);
                if(result != MA_SUCCESS)
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("Audio backend shutdown failed with result {}"), static_cast<i32>(result));
            }
        }


        [[nodiscard]] Expected<void, AudioError::Enum> open(Alloc::GlobalArena& arena, const ma_backend* const backend)noexcept{
            const ma_context_config config = ContextConfig(arena);
            const ma_result result = ma_context_init(backend, backend ? 1u : 0u, &config, &handle);
            if(result != MA_SUCCESS)
                return MakeUnexpected(result == MA_OUT_OF_MEMORY ? AudioError::OutOfMemory : AudioError::DeviceUnavailable);
            initialized = true;
            return {};
        }
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioRuntime::Endpoint{
    AudioDeviceInfo info;
    ma_backend backend{};
    ma_device_id native{};
};

struct AudioRuntime::Device{
    static constexpr u32 s_Stopped = 1u;
    static constexpr u32 s_Interrupted = 2u;
    static_assert(Atomic<b8>::is_always_lock_free && Atomic<u32>::is_always_lock_free);


    __hidden_audio_device::Context context;
    ma_device handle{};
    AudioStream* stream = nullptr;
    Atomic<b8> accepting{ false };
    Atomic<u32> flags{ 0u };
    Atomic<u32> reroutes{ 0u };
    b8 initialized = false;


    ~Device()noexcept{
        if(initialized){
            accepting.store(false, MemoryOrder::release);
            // PulseAudio can remain asleep in its mainloop after the server disappears.
            // The stop operation wakes that loop before uninitialization joins the device thread.
            if(handle.pContext->backend == ma_backend_pulseaudio && ma_device_is_started(&handle)){
                const ma_result result = ma_device_stop(&handle);
                if(result != MA_SUCCESS)
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("PulseAudio stop failed with device result {}"), static_cast<i32>(result));
            }
            ma_device_uninit(&handle);
        }
    }


    static void Playback(ma_device* const device, void* const output, const void*, const ma_uint32 frameCount)noexcept NWB_AUDIO_NONBLOCKING{
        Device& self = *static_cast<Device*>(device->pUserData);
        const Span<f32> samples(static_cast<f32*>(output), static_cast<usize>(frameCount) * s_AudioChannels);
        if(!self.accepting.load(MemoryOrder::acquire) || !self.stream->read(samples))
            FOUNDATION_MEMSET(output, 0, samples.size_bytes());
    }

    static void Notification(const ma_device_notification* const notification)noexcept NWB_AUDIO_NONBLOCKING{
        Device& self = *static_cast<Device*>(notification->pDevice->pUserData);
        switch(notification->type){
        case ma_device_notification_type_started: self.flags.fetch_and(~s_Stopped, MemoryOrder::release); break;
        case ma_device_notification_type_stopped: self.flags.fetch_or(s_Stopped, MemoryOrder::release); break;
        case ma_device_notification_type_interruption_began: self.flags.fetch_or(s_Interrupted, MemoryOrder::release); break;
        case ma_device_notification_type_interruption_ended: self.flags.fetch_and(~s_Interrupted, MemoryOrder::release); break;
        case ma_device_notification_type_rerouted: self.reroutes.fetch_add(1u, MemoryOrder::relaxed); break;
        default: break;
        }
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioRuntime::AudioRuntime()
    : m_deviceArena(__hidden_audio_device::s_DeviceArena)
{}

AudioRuntime::~AudioRuntime()noexcept{
    stop();
}

Expected<void, AudioError::Enum> AudioRuntime::start(const AudioMixerConfig& config){
    return initialize(config, false);
}

Expected<void, AudioError::Enum> AudioRuntime::startWithRecovery(const AudioMixerConfig& config){
    return initialize(config, true);
}

void AudioRuntime::stop()noexcept{
    closeDevice();
    m_stream.stop();
    m_devices.reset();
    m_preferred.reset();
    m_count = 0u;
    m_status = {};
    m_owner = {};
    m_retryDelayMs = 0u;
}

Expected<u32, AudioError::Enum> AudioRuntime::refreshDevices(){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    auto context = MakeGlobalUnique<__hidden_audio_device::Context>(m_deviceArena);
    if(!context)
        return MakeUnexpected(AudioError::OutOfMemory);
    if(const auto opened = context->open(m_deviceArena, nullptr); !opened)
        return MakeUnexpected(opened.error());

    ma_device_info* list = nullptr;
    ma_uint32 count = 0u;
    const ma_result result = ma_context_get_devices(&context->handle, &list, &count, nullptr, nullptr);
    if(result != MA_SUCCESS)
        return MakeUnexpected(result == MA_OUT_OF_MEMORY ? AudioError::OutOfMemory : AudioError::DeviceUnavailable);
    GlobalUniquePtr<Endpoint[]> devices;
    if(count){
        devices = MakeGlobalUnique<Endpoint[]>(m_deviceArena, count);
        if(!devices)
            return MakeUnexpected(AudioError::OutOfMemory);
    }
    for(u32 i = 0u; i < count; ++i){
        Endpoint& endpoint = devices[i];
        const ma_device_info& source = list[i];
        endpoint.backend = context->handle.backend;
        endpoint.native = source.id;
        endpoint.info.systemDefault = source.isDefault != MA_FALSE;
        static_assert(sizeof(source.name) == sizeof(endpoint.info.m_name));
        FOUNDATION_MEMCPY(endpoint.info.m_name.data(), endpoint.info.m_name.size(), source.name, sizeof(source.name));
        endpoint.info.m_name.back() = '\0';
        for(u32 j = 0u; j < m_count; ++j){
            if(endpoint.backend == m_devices[j].backend && ma_device_id_equal(&endpoint.native, &m_devices[j].native)){
                endpoint.info.id = m_devices[j].info.id;
                break;
            }
        }
        if(!endpoint.info.id && m_preferred && endpoint.backend == m_preferred->backend && ma_device_id_equal(&endpoint.native, &m_preferred->native))
            endpoint.info.id = m_preferred->info.id;
        if(!endpoint.info.id)
            endpoint.info.id = AllocateServiceIdentity();
    }
    m_devices = Move(devices);
    m_count = count;
    return count;
}

Expected<AudioDeviceInfo, AudioError::Enum> AudioRuntime::deviceInfo(const u32 index)const noexcept{
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(index >= m_count)
        return MakeUnexpected(AudioError::InvalidDevice);
    return m_devices[index].info;
}

Expected<void, AudioError::Enum> AudioRuntime::selectDevice(const u64 id){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    GlobalUniquePtr<Endpoint> selected;
    if(id){
        for(u32 i = 0u; i < m_count; ++i){
            if(m_devices[i].info.id != id)
                continue;
            selected = MakeGlobalUnique<Endpoint>(m_deviceArena, m_devices[i]);
            if(!selected)
                return MakeUnexpected(AudioError::OutOfMemory);
            break;
        }
        if(!selected)
            return MakeUnexpected(AudioError::InvalidDevice);
    }
    if(active() && m_status.state != AudioDeviceState::Suspended && (!running() || id != m_status.activeDevice)){
        const auto opened = openDevice(selected.get());
        if(!opened){
            m_status.lastError = opened.error();
            ++m_status.failures;
            return MakeUnexpected(opened.error());
        }
    }
    m_preferred = Move(selected);
    m_status.requestedDevice = id;
    m_status.lastError = AudioError::None;
    return {};
}

Expected<void, AudioError::Enum> AudioRuntime::suspendDevice()noexcept{
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(!active())
        return MakeUnexpected(AudioError::NotRunning);
    closeDevice();
    m_status.state = AudioDeviceState::Suspended;
    return {};
}

Expected<void, AudioError::Enum> AudioRuntime::resumeDevice(){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(!active())
        return MakeUnexpected(AudioError::NotRunning);
    if(m_status.state != AudioDeviceState::Suspended && m_status.state != AudioDeviceState::Recovering)
        return MakeUnexpected(AudioError::AlreadyRunning);
    return recoverDevice();
}

Expected<void, AudioError::Enum> AudioRuntime::reopenDevice(){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(!active() || m_status.state == AudioDeviceState::Suspended)
        return MakeUnexpected(AudioError::NotRunning);
    closeDevice();
    return recoverDevice();
}

Expected<void, AudioError::Enum> AudioRuntime::serviceDevice(){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(!active())
        return MakeUnexpected(AudioError::NotRunning);
    if(m_status.state == AudioDeviceState::Suspended)
        return {};

    const Timer now = TimerNow();
    if(!m_device){
        if(now < m_retryAt)
            return {};
        return recoverDevice();
    }

    const u32 flags = m_device->flags.load(MemoryOrder::acquire);
    m_status.reroutes += m_device->reroutes.exchange(0u, MemoryOrder::relaxed);
    if(flags & Device::s_Interrupted){
        m_status.state = AudioDeviceState::Interrupted;
        m_progress = now;
        return {};
    }
    if(!(flags & Device::s_Stopped) && ma_device_is_started(&m_device->handle)){
        const u64 consumed = m_stream.outputStats().consumedFrames;
        if(m_status.state == AudioDeviceState::Interrupted || consumed != m_consumed){
            m_progress = now;
            m_consumed = consumed;
        }
        m_status.state = AudioDeviceState::Playing;
        if(DurationInMS<u64>(now, m_progress) < __hidden_audio_device::s_StallMS)
            return {};
    }
    closeDevice();
    return recoverDevice();
}

b8 AudioRuntime::running()const noexcept{
    return m_device && !m_device->flags.load(MemoryOrder::acquire) && ma_device_is_started(&m_device->handle);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<void, AudioError::Enum> AudioRuntime::checkOwner()const noexcept{
    if(m_owner != ThreadId{} && QueryCurrentThreadId() != m_owner)
        return MakeUnexpected(AudioError::WrongThread);
    return {};
}

Expected<void, AudioError::Enum> AudioRuntime::initialize(const AudioMixerConfig& config, const b8 recover){
    if(active())
        return MakeUnexpected(AudioError::AlreadyRunning);
    if(const auto started = m_stream.start(config); !started)
        return MakeUnexpected(started.error());
    m_owner = QueryCurrentThreadId();
    m_status = {};
    if(m_preferred)
        m_status.requestedDevice = m_preferred->info.id;

    const auto opened = openDevice(m_preferred.get());
    if(opened)
        return {};
    if(recover && opened.error() != AudioError::OutOfMemory){
        scheduleRetry(opened.error());
        return {};
    }
    m_stream.stop();
    m_owner = {};
    m_status.lastError = opened.error();
    return MakeUnexpected(opened.error());
}

Expected<void, AudioError::Enum> AudioRuntime::openDevice(const Endpoint* const endpoint){
    auto candidate = MakeGlobalUnique<Device>(m_deviceArena);
    if(!candidate)
        return MakeUnexpected(AudioError::OutOfMemory);
    candidate->stream = &m_stream;
    if(const auto opened = candidate->context.open(m_deviceArena, endpoint ? &endpoint->backend : nullptr); !opened)
        return MakeUnexpected(opened.error());
    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.sampleRate = s_AudioSampleRate;
    config.playback.format = ma_format_f32;
    config.playback.channels = s_AudioChannels;
    config.playback.pDeviceID = endpoint ? &endpoint->native : nullptr;
    config.periodSizeInFrames = s_AudioBlockFrames;
    config.noPreSilencedOutputBuffer = MA_TRUE;
    config.noFixedSizedCallback = MA_TRUE;
    config.noClip = MA_TRUE;
    config.dataCallback = Device::Playback;
    config.notificationCallback = Device::Notification;
    config.pUserData = candidate.get();
    const ma_result result = ma_device_init(&candidate->context.handle, &config, &candidate->handle);
    if(result != MA_SUCCESS)
        return MakeUnexpected(result == MA_OUT_OF_MEMORY ? AudioError::OutOfMemory : AudioError::DeviceUnavailable);
    candidate->initialized = true;
    if(ma_device_start(&candidate->handle) != MA_SUCCESS)
        return MakeUnexpected(AudioError::DeviceStartFailed);

    // A candidate emits silence until the former device's last callback has returned.
    closeDevice();
    m_device = Move(candidate);
    m_consumed = m_stream.outputStats().consumedFrames;
    m_progress = TimerNow();
    m_retryDelayMs = 0u;
    m_status.activeDevice = endpoint ? endpoint->info.id : 0u;
    m_status.state = AudioDeviceState::Playing;
    m_status.lastError = AudioError::None;
    m_device->accepting.store(true, MemoryOrder::release);
    return {};
}

Expected<void, AudioError::Enum> AudioRuntime::recoverDevice(){
    const b8 lost = m_status.state != AudioDeviceState::Suspended;
    auto result = openDevice(m_preferred.get());
    if(!result && m_preferred && result.error() != AudioError::OutOfMemory)
        result = openDevice(nullptr);
    if(!result){
        scheduleRetry(result.error());
        return MakeUnexpected(result.error());
    }
    if(lost)
        ++m_status.recoveries;
    return {};
}

void AudioRuntime::closeDevice()noexcept{
    m_device.reset();
    m_status.activeDevice = 0u;
}

void AudioRuntime::scheduleRetry(const AudioError::Enum reason)noexcept{
    m_status.state = AudioDeviceState::Recovering;
    m_status.lastError = reason;
    ++m_status.failures;
    m_retryDelayMs = m_retryDelayMs ? Min(m_retryDelayMs * 2u, __hidden_audio_device::s_MaxRetryMS) : __hidden_audio_device::s_InitialRetryMS;
    m_retryAt = TimerAddMS(TimerNow(), m_retryDelayMs);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

