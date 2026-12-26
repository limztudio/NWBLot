// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "stream.h"

#include <core/alloc/general.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioRuntime final : NoCopy{
private:
    struct Device;


public:
    AudioRuntime();
    ~AudioRuntime()noexcept;


public:
    [[nodiscard]] Expected<void, AudioError::Enum> start(const AudioMixerConfig& config = {});
    void stop()noexcept;
    [[nodiscard]] AudioMixer& mixer()noexcept{ return m_stream.mixer(); }
    [[nodiscard]] b8 running()const noexcept;
    [[nodiscard]] Expected<void, AudioError::Enum> setTestTone(f32 frequencyHz, f32 amplitude)noexcept{
        return m_stream.setTestTone(frequencyHz, amplitude);
    }

    [[nodiscard]] u64 sampleClock()const noexcept{ return m_stream.sampleClock(); }
    [[nodiscard]] u64 underrunFrames()const noexcept{ return m_stream.underrunFrames(); }
    [[nodiscard]] AudioOutputStats outputStats()const noexcept{ return m_stream.outputStats(); }


private:
    Alloc::GlobalArena m_deviceArena;
    AudioStream m_stream;
    GlobalUniquePtr<Device> m_device;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

