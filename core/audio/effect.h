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
    AudioEffectHistory(const Span<f32> samples, const Span<u64> written, const u32 offset)noexcept NWB_AUDIO_NONBLOCKING
        : m_samples(samples)
        , m_written(written)
        , m_offset(offset)
    {}


public:
    [[nodiscard]] u32 size()const noexcept{ return static_cast<u32>(m_samples.size()); }

    [[nodiscard]] f32 read(const u32 index)const noexcept NWB_AUDIO_NONBLOCKING{
        if(index >= m_samples.size())
            return 0.0f;
        const u32 bit = m_offset + index;
        return (m_written[bit / 64u] & (1ull << (bit % 64u))) != 0u ? m_samples[index] : 0.0f;
    }

    void write(const u32 index, const f32 value)noexcept NWB_AUDIO_NONBLOCKING{
        if(index >= m_samples.size())
            return;
        const u32 bit = m_offset + index;
        m_samples[index] = value;
        m_written[bit / 64u] |= 1ull << (bit % 64u);
    }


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

