// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "types.h"

#include <core/alloc/general.h>

#include <global/refcount_ptr.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioClip final{
    friend class AudioDecoderSlot;


private:
    struct Data{
        Alloc::GlobalArena arena;
        GlobalUniquePtr<f32[]> samples;
        u32 sampleRate;
        u32 channels;
        u32 frames;


        Data(u32 rate, u32 channelCount, u32 frameCount);
    };


private:
    [[nodiscard]] static b8 ValidSamples(Span<const u8> interleaved)noexcept;
    [[nodiscard]] static Expected<AudioClip, AudioError::Enum> Allocate(u32 sampleRate, u32 channels, u32 frames);


public:
    [[nodiscard]] static Expected<AudioClip, AudioError::Enum> DecodeWave(Span<const u8> file);
    [[nodiscard]] static Expected<AudioClip, AudioError::Enum> FromFloatBytes(Span<const u8> interleaved, u32 sampleRate, u32 channels);
    [[nodiscard]] static Expected<AudioClip, AudioError::Enum> Create(Span<const f32> interleaved, u32 sampleRate, u32 channels);


public:
    [[nodiscard]] b8 valid()const noexcept{ return m_data.get() != nullptr; }
    [[nodiscard]] u32 sampleRate()const noexcept{ return valid() ? m_data->sampleRate : 0u; }
    [[nodiscard]] u32 channels()const noexcept{ return valid() ? m_data->channels : 0u; }
    [[nodiscard]] u32 frameCount()const noexcept{ return valid() ? m_data->frames : 0u; }
    [[nodiscard]] Span<const f32> samples()const noexcept{
        return valid() ? Span<const f32>(m_data->samples.get(), static_cast<usize>(m_data->frames) * m_data->channels) : Span<const f32>{};
    }


private:
    RefCountPtr<RefCounter<Data>> m_data;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

