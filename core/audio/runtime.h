// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "stream.h"

#include <core/alloc/general.h>
#include <global/string_view.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AudioDeviceState{
    enum Enum : u8{
        Stopped,
        Playing,
        Suspended,
        Interrupted,
        Recovering,
    };
};

struct AudioDeviceInfo{
    friend class AudioRuntime;


private:
    Array<char, 256u> m_name{};


public:
    u64 id = 0u;
    b8 systemDefault = false;


public:
    [[nodiscard]] AStringView name()const noexcept{ return AStringView(m_name.data()); }
};

struct AudioDeviceStatus{
    AudioDeviceState::Enum state = AudioDeviceState::Stopped;
    AudioError::Enum lastError = AudioError::None;
    u64 requestedDevice = 0u;
    u64 activeDevice = 0u;
    u64 failures = 0u;
    u64 recoveries = 0u;
    u64 reroutes = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioRuntime final : NoCopy{
private:
    struct Endpoint;
    struct Device;


public:
    AudioRuntime();
    ~AudioRuntime()noexcept;


public:
    [[nodiscard]] Expected<void, AudioError::Enum> start(const AudioMixerConfig& config = {});
    [[nodiscard]] Expected<void, AudioError::Enum> startWithRecovery(const AudioMixerConfig& config = {});
    void stop()noexcept;
    [[nodiscard]] b8 active()const noexcept{ return m_status.state != AudioDeviceState::Stopped; }
    [[nodiscard]] Expected<u32, AudioError::Enum> refreshDevices();
    [[nodiscard]] Expected<AudioDeviceInfo, AudioError::Enum> deviceInfo(u32 index)const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> selectDevice(u64 id);
    [[nodiscard]] Expected<void, AudioError::Enum> suspendDevice()noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> resumeDevice();
    [[nodiscard]] Expected<void, AudioError::Enum> reopenDevice();
    [[nodiscard]] Expected<void, AudioError::Enum> serviceDevice();
    [[nodiscard]] AudioDeviceStatus deviceStatus()const noexcept{ return m_status; }
    [[nodiscard]] AudioMixer& mixer()noexcept{ return m_stream.mixer(); }
    [[nodiscard]] b8 running()const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setTestTone(f32 frequencyHz, f32 amplitude)noexcept{
        return m_stream.setTestTone(frequencyHz, amplitude);
    }

    [[nodiscard]] u64 sampleClock()const noexcept{ return m_stream.sampleClock(); }
    [[nodiscard]] u64 underrunFrames()const noexcept{ return m_stream.underrunFrames(); }
    [[nodiscard]] AudioOutputStats outputStats()const noexcept{ return m_stream.outputStats(); }


private:
    [[nodiscard]] Expected<void, AudioError::Enum> checkOwner()const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> initialize(const AudioMixerConfig& config, b8 recover);
    [[nodiscard]] Expected<void, AudioError::Enum> openDevice(const Endpoint* endpoint);
    [[nodiscard]] Expected<void, AudioError::Enum> recoverDevice();
    void closeDevice()noexcept;
    void scheduleRetry(AudioError::Enum reason)noexcept;


private:
    Alloc::GlobalArena m_deviceArena;
    AudioStream m_stream;
    GlobalUniquePtr<Device> m_device;
    GlobalUniquePtr<Endpoint[]> m_devices;
    GlobalUniquePtr<Endpoint> m_preferred;
    u32 m_count = 0u;
    AudioDeviceStatus m_status;
    ThreadId m_owner;
    Timer m_progress{};
    Timer m_retryAt{};
    u64 m_consumed = 0u;
    u32 m_retryDelayMs = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

