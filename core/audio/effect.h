// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "types.h"

#include <global/inplace_function.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioEffectHistory final : NoCopy{
    friend class AudioDsp;


private:
    AudioEffectHistory(Span<f32> samples, Span<u64> written, u32 offset)noexcept NWB_AUDIO_NONBLOCKING;


public:
    [[nodiscard]] u32 size()const noexcept{ return static_cast<u32>(m_samples.size()); }
    [[nodiscard]] f32 read(u32 index)const noexcept NWB_AUDIO_NONBLOCKING;
    void write(u32 index, f32 value)noexcept NWB_AUDIO_NONBLOCKING;


private:
    Span<f32> m_samples;
    Span<u64> m_written;
    u32 m_offset;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface IAudioEffect{
public:
    virtual ~IAudioEffect()noexcept = default;


public:
    [[nodiscard]] virtual Expected<u32, AudioError::Enum> prepare()noexcept{ return 0u; }
    virtual void reset()noexcept NWB_AUDIO_NONBLOCKING{}
    virtual void process(Span<f32> samples, AudioEffectHistory& history)noexcept NWB_AUDIO_NONBLOCKING = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioEffectDesc{
    friend class AudioDsp;


private:
    struct alignas(16) Storage{
        Array<u8, 128u> bytes;
    };


private:
    InplaceFunction<128u, IAudioEffect&(Storage&)> m_create;


public:
    u32 bus = s_AudioMasterBus;
    b8 postFader = false;
    b8 bypass = false;


public:
    template<typename Processor, typename... Args>
    void set(const Args&... args)noexcept{
        static_assert(IsBaseOf_V<IAudioEffect, Processor>, "An audio processor must implement IAudioEffect");
        static_assert(sizeof(Processor) <= sizeof(Storage) && alignof(Processor) <= alignof(Storage), "Audio processor exceeds the slot size or alignment");
        static_assert(IsNothrowConstructible_V<Processor, const Args&...>, "Audio processor construction must be non-throwing");
        static_assert((IsTriviallyCopyable_V<Args> && ...), "Audio settings must be self-contained value types");

        m_create = [...settings = args](Storage& storage)noexcept -> IAudioEffect&{
            return *::new(static_cast<void*>(storage.bytes.data())) Processor(settings...);
        };
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

