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
    // An output must read at least once per ring duration to avoid underruns.
    inline constexpr u32 s_CheckMS = (s_AudioBufferFrames * s_MillisecondsInSecond + s_AudioSampleRate - 1u) / s_AudioSampleRate;
    inline constexpr u32 s_ScanMS = 500u;
    inline constexpr u32 s_StallMS = 500u;
    inline constexpr u32 s_InitialRetryMS = 250u;
    inline constexpr u32 s_MaxRetryMS = 4000u;

    namespace Operation{
        enum Enum : u8{
            Start,
            StartWithRecovery,
            Select,
            Suspend,
            Resume,
            Reopen,
            Stop,
        };
    };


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

        [[nodiscard]] Expected<Span<const ma_device_info>, AudioError::Enum> playbackDevices()noexcept{
            ma_device_info* list = nullptr;
            ma_uint32 count = 0u;
            const ma_result result = ma_context_get_devices(&handle, &list, &count, nullptr, nullptr);
            if(result != MA_SUCCESS)
                return MakeUnexpected(result == MA_OUT_OF_MEMORY ? AudioError::OutOfMemory : AudioError::DeviceUnavailable);
            return Span<const ma_device_info>(list, count);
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

    struct Routes{
        ma_device_id primary{};
        b8 hasPrimary = false;
        b8 hasPreferred = false;
        b8 any = false;
    };


    __hidden_audio_device::Context context;
    ma_device handle{};
    Routes routes;
    AudioStream* stream = nullptr;
    Atomic<b8> accepting{ false };
    Atomic<u32> flags{ 0u };
    Atomic<u32> reroutes{ 0u };
    b8 initialized = false;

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

    [[nodiscard]] Expected<Routes, AudioError::Enum> scan(const Endpoint* const preferred)noexcept{
        const auto devices = context.playbackDevices();
        if(!devices)
            return MakeUnexpected(devices.error());

        Routes result;
        result.any = !devices->empty();
        for(const ma_device_info& info : *devices){
            if(info.isDefault){
                result.primary = info.id;
                result.hasPrimary = true;
            }
            if(preferred && preferred->backend == context.handle.backend && ma_device_id_equal(&preferred->native, &info.id))
                result.hasPreferred = true;
        }
        return result;
    }

    [[nodiscard]] b8 playing()const noexcept{ return !flags.load(MemoryOrder::acquire) && ma_device_is_started(&handle); }

    ~Device()noexcept{
        if(initialized){
            accepting.store(false, MemoryOrder::release);
            if(handle.pContext->backend == ma_backend_pulseaudio && ma_device_is_started(&handle)){
                const ma_result result = ma_device_stop(&handle);
                if(result != MA_SUCCESS)
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("PulseAudio stop failed with device result {}"), static_cast<i32>(result));
            }
            ma_device_uninit(&handle);
        }
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


// The output thread owns every live backend handle. Explicit controls wait for
// their result, while polling, recovery and teardown run outside the frame loop.
struct AudioRuntime::Output final : NoCopy{
    using Operation = __hidden_audio_device::Operation::Enum;


    AudioRuntime& runtime;
    Thread thread;
    Semaphore<1> wake{ 0 };
    Semaphore<1> done{ 0 };
    Operation operation = __hidden_audio_device::Operation::Stop;
    GlobalUniquePtr<Endpoint> selection;
    Expected<void, AudioError::Enum> result;
    mutable Futex lock;
    AudioDeviceStatus published;
    Atomic<AudioError::Enum> failure{ AudioError::None };


    explicit Output(AudioRuntime& owner)
        : runtime(owner)
    {
        thread = Thread([this](){ run(); });
    }

    ~Output()noexcept{
        operation = __hidden_audio_device::Operation::Stop;
        wake.release();
        thread.join();
    }

    [[nodiscard]] Expected<void, AudioError::Enum> submit(const Operation action)noexcept{
        operation = action;
        wake.release();
        done.acquire();
        return result;
    }

    void run(){
        for(;;){
            const auto state = runtime.m_status.state;
            if(state == AudioDeviceState::Stopped || state == AudioDeviceState::Suspended)
                wake.acquire();
            else{
                const Timer check = state == AudioDeviceState::Recovering ? runtime.m_retryAt : TimerAddMS(TimerNow(), __hidden_audio_device::s_CheckMS);
                if(!wake.try_acquire_until(check)){
                    const auto updated = runtime.updateDevice();
                    publish(!updated && state != AudioDeviceState::Recovering);
                    continue;
                }
            }
            if(operation == __hidden_audio_device::Operation::Stop){
                runtime.closeDevice();
                return;
            }
            result = execute();
            publish(false);
            done.release();
        }
    }

    void publish(const b8 reportFailure)noexcept{
        // The lock only protects this snapshot. No backend call or wait holds it.
        NothrowScopedLock guard(lock);
        published = runtime.m_status;
        if(published.state != AudioDeviceState::Recovering)
            failure.store(AudioError::None, MemoryOrder::release);
        else if(reportFailure)
            failure.store(published.lastError, MemoryOrder::release);
    }

    [[nodiscard]] Expected<void, AudioError::Enum> execute(){
        AudioDeviceStatus& status = runtime.m_status;
        switch(operation){
        case Operation::Start: return runtime.openDevice(runtime.m_preferred.get());
        case Operation::StartWithRecovery:{
            const auto opened = runtime.recoverDevice();
            if(!opened && opened.error() == AudioError::OutOfMemory)
                return MakeUnexpected(opened.error());
            return {};
        }
        case Operation::Select:{
            const u64 id = selection ? selection->info.id : 0u;
            if(runtime.m_device && (id != status.activeDevice || !runtime.m_device->playing())){
                const auto opened = runtime.openDevice(selection.get());
                if(!opened){
                    status.lastError = opened.error();
                    ++status.failures;
                    selection.reset();
                    return MakeUnexpected(opened.error());
                }
            }
            runtime.m_preferred = Move(selection);
            status.requestedDevice = id;
            status.lastError = AudioError::None;
            runtime.m_retryAt = TimerNow();
            return {};
        }
        case Operation::Suspend:
            runtime.closeDevice();
            runtime.m_stream.setSilent(false);
            status.state = AudioDeviceState::Suspended;
            return {};
        case Operation::Resume:
            if(status.state != AudioDeviceState::Suspended && status.state != AudioDeviceState::Recovering)
                return MakeUnexpected(AudioError::AlreadyRunning);
            return runtime.recoverDevice();
        case Operation::Reopen:
            if(status.state == AudioDeviceState::Suspended)
                return MakeUnexpected(AudioError::NotRunning);
            runtime.closeDevice();
            return runtime.recoverDevice();
        default: return MakeUnexpected(AudioError::NotRunning);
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
    m_output.reset();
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

    const auto list = context->playbackDevices();
    if(!list)
        return MakeUnexpected(list.error());
    const u32 count = static_cast<u32>(list->size());
    GlobalUniquePtr<Endpoint[]> devices;
    if(count){
        devices = MakeGlobalUnique<Endpoint[]>(m_deviceArena, count);
        if(!devices)
            return MakeUnexpected(AudioError::OutOfMemory);
    }
    for(u32 i = 0u; i < count; ++i){
        Endpoint& endpoint = devices[i];
        const ma_device_info& source = (*list)[i];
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
    if(active()){
        m_output->selection = Move(selected);
        return m_output->submit(__hidden_audio_device::Operation::Select);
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
    return m_output->submit(__hidden_audio_device::Operation::Suspend);
}

Expected<void, AudioError::Enum> AudioRuntime::resumeDevice(){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(!active())
        return MakeUnexpected(AudioError::NotRunning);
    return m_output->submit(__hidden_audio_device::Operation::Resume);
}

Expected<void, AudioError::Enum> AudioRuntime::reopenDevice(){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(!active())
        return MakeUnexpected(AudioError::NotRunning);
    return m_output->submit(__hidden_audio_device::Operation::Reopen);
}

Expected<void, AudioError::Enum> AudioRuntime::serviceDevice(){
    if(const auto owner = checkOwner(); !owner)
        return MakeUnexpected(owner.error());
    if(!active())
        return MakeUnexpected(AudioError::NotRunning);
    if(m_output->failure.load(MemoryOrder::acquire) == AudioError::None)
        return {};
    const AudioError::Enum failure = m_output->failure.exchange(AudioError::None, MemoryOrder::acq_rel);
    if(failure != AudioError::None)
        return MakeUnexpected(failure);
    return {};
}

AudioDeviceStatus AudioRuntime::deviceStatus()const noexcept{
    if(!m_output)
        return m_status;
    NothrowScopedLock guard(m_output->lock);
    return m_output->published;
}

b8 AudioRuntime::running()const noexcept{
    return deviceStatus().state == AudioDeviceState::Playing;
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

    m_output = MakeGlobalUnique<Output>(m_deviceArena, *this);
    if(m_output){
        const auto result = m_output->submit(recover ? __hidden_audio_device::Operation::StartWithRecovery : __hidden_audio_device::Operation::Start);
        if(result)
            return {};
        m_output.reset();
        m_status.lastError = result.error();
    }
    else
        m_status.lastError = AudioError::OutOfMemory;
    m_status.state = AudioDeviceState::Stopped;
    m_stream.stop();
    m_owner = {};
    return MakeUnexpected(m_status.lastError);
}

Expected<void, AudioError::Enum> AudioRuntime::openDevice(const Endpoint* const endpoint){
    auto candidate = MakeGlobalUnique<Device>(m_deviceArena);
    if(!candidate)
        return MakeUnexpected(AudioError::OutOfMemory);
    candidate->stream = &m_stream;
    if(const auto opened = candidate->context.open(m_deviceArena, endpoint ? &endpoint->backend : nullptr); !opened)
        return MakeUnexpected(opened.error());
    const auto routes = candidate->scan(endpoint);
    if(routes){
        if(!routes->any || (endpoint && !routes->hasPreferred))
            return MakeUnexpected(AudioError::DeviceUnavailable);
        candidate->routes = *routes;
    }
    else if(routes.error() == AudioError::OutOfMemory)
        return MakeUnexpected(routes.error());

    ma_device_config config = ma_device_config_init(ma_device_type_playback);
    config.sampleRate = s_AudioSampleRate;
    config.playback.format = ma_format_f32;
    config.playback.channels = s_AudioChannels;
    // Bind the actual primary when known. A backend can announce a reroute
    // without moving the stream, so follow changes by comparing endpoint IDs.
    if(endpoint)
        config.playback.pDeviceID = &endpoint->native;
    else if(candidate->routes.hasPrimary)
        config.playback.pDeviceID = &candidate->routes.primary;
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

    closeDevice();
    m_stream.setSilent(false);
    m_device = Move(candidate);
    m_consumed = m_stream.outputStats().consumedFrames;
    m_progress = TimerNow();
    m_retryAt = m_progress;
    m_lastScan = m_progress;
    m_retryDelayMs = 0u;
    m_status.activeDevice = endpoint ? endpoint->info.id : 0u;
    m_status.state = AudioDeviceState::Playing;
    m_status.lastError = AudioError::None;
    m_device->accepting.store(true, MemoryOrder::release);
    return {};
}

Expected<void, AudioError::Enum> AudioRuntime::recoverDevice(){
    const b8 lost = m_status.state != AudioDeviceState::Suspended && m_status.state != AudioDeviceState::Stopped;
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

Expected<void, AudioError::Enum> AudioRuntime::updateDevice(){
    if(!m_device)
        return recoverDevice();

    const Timer now = TimerNow();
    const u32 flags = m_device->flags.load(MemoryOrder::acquire);
    const u32 reroutes = m_device->reroutes.exchange(0u, MemoryOrder::relaxed);
    m_status.reroutes += reroutes;
    if((flags & Device::s_Interrupted) && !(flags & Device::s_Stopped)){
        m_status.state = AudioDeviceState::Interrupted;
        m_progress = now;
        return {};
    }

    const u64 consumed = m_stream.outputStats().consumedFrames;
    const b8 advanced = m_status.state == AudioDeviceState::Interrupted || consumed != m_consumed;
    if(advanced){
        m_progress = now;
        m_consumed = consumed;
    }
    m_status.state = AudioDeviceState::Playing;
    const b8 stopped = (flags & Device::s_Stopped) || !ma_device_is_started(&m_device->handle);
    const b8 stalled = DurationInMS<u64>(now, m_progress) >= __hidden_audio_device::s_StallMS;
    if(stopped || stalled)
        return replaceLostDevice();

    // Some backends stop consuming without announcing an unplug. Check once
    // on the first missed interval, then keep the normal scan cadence.
    const b8 firstMiss = !advanced && m_lastScan <= m_progress;
    if(!reroutes && !firstMiss && DurationInMS<u64>(now, m_lastScan) < __hidden_audio_device::s_ScanMS)
        return {};
    m_lastScan = now;
    const auto routes = m_device->scan(m_preferred.get());
    if(!routes){
        if(!advanced && m_device->routes.any && routes.error() == AudioError::DeviceUnavailable)
            return replaceLostDevice();
        return {};
    }

    if((m_device->routes.any && !routes->any) || (m_status.activeDevice && !routes->hasPreferred))
        return replaceLostDevice();
    if(m_status.activeDevice || now < m_retryAt)
        return {};

    const Device::Routes& current = m_device->routes;
    const b8 changed = routes->hasPrimary && (!current.hasPrimary || !ma_device_id_equal(&routes->primary, &current.primary));
    const b8 restore = m_preferred && (routes->hasPreferred || m_device->context.handle.backend != m_preferred->backend);
    if(!restore && !changed)
        return {};

    auto opened = openDevice(restore ? m_preferred.get() : nullptr);
    if(!opened && restore && changed && opened.error() != AudioError::OutOfMemory)
        opened = openDevice(nullptr);
    if(opened){
        if(!reroutes)
            ++m_status.reroutes;
    }
    else{
        m_retryAt = TimerAddMS(now, __hidden_audio_device::s_MaxRetryMS);
        m_status.lastError = opened.error();
        ++m_status.failures;
    }
    return {};
}

Expected<void, AudioError::Enum> AudioRuntime::replaceLostDevice(){
    closeDevice();
    m_stream.setSilent(true);
    return recoverDevice();
}

void AudioRuntime::closeDevice()noexcept{
    m_device.reset();
    m_status.activeDevice = 0u;
}

void AudioRuntime::scheduleRetry(const AudioError::Enum reason)noexcept{
    m_stream.setSilent(true);
    m_status.state = AudioDeviceState::Recovering;
    m_status.lastError = reason;
    ++m_status.failures;
    m_retryDelayMs = m_retryDelayMs ? Min(m_retryDelayMs * 2u, __hidden_audio_device::s_MaxRetryMS) : __hidden_audio_device::s_InitialRetryMS;
    m_retryAt = TimerAddMS(TimerNow(), m_retryDelayMs);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

