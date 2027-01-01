// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "types.h"

#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<usize Samples>
[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle LoadAudioSamples(const Span<const f32> samples)noexcept NWB_AUDIO_NONBLOCKING{
    static_assert(Samples == s_AudioChannels || Samples == 2u * s_AudioChannels);
    SIMDVectorSingle values = VectorZero();
    FOUNDATION_MEMCPY(&values, sizeof(values), samples.data(), Samples * sizeof(f32));
    return values;
}

template<usize Samples>
FOUNDATION_INLINE void StoreAudioSamples(const Span<f32> samples, const SIMDVectorSingle values)noexcept NWB_AUDIO_NONBLOCKING{
    static_assert(Samples == s_AudioChannels || Samples == 2u * s_AudioChannels);
    FOUNDATION_MEMCPY(samples.data(), samples.size_bytes(), &values, Samples * sizeof(f32));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 ValidAudioSamples(Span<const u8> interleaved)noexcept;

template<typename Decode>
[[nodiscard]] FOUNDATION_INLINE b8 DecodeAudioSamples(const Span<f32> output, const Decode& decode)noexcept{
    usize offset = 0u;
    for(; output.size() - offset >= 4u; offset += 4u){
        SIMDVectorSingle values;
        if(!decode(offset, 4u, values))
            return false;
        StoreAudioSamples<4u>(output.subspan(offset, 4u), values);
    }
    if(offset < output.size()){
        SIMDVectorSingle values;
        const Span<f32> tail = output.subspan(offset);
        if(!decode(offset, tail.size(), values))
            return false;
        FOUNDATION_MEMCPY(tail.data(), tail.size_bytes(), &values, tail.size_bytes());
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle ClampAudioSamples(const SIMDVectorSingle samples)noexcept NWB_AUDIO_NONBLOCKING{
    return VectorMin(s_SIMDOne, VectorMax(s_SIMDNegativeOne, samples));
}

[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle BlendAudioGains(const SIMDVectorSingle start, const SIMDVectorSingle target, const SIMDVectorSingle weight)noexcept NWB_AUDIO_NONBLOCKING{
    return VectorMultiplyAdd(start, weight, VectorMultiply(target, VectorSubtract(s_SIMDOne, weight)));
}

template<usize Frames>
[[nodiscard]] FOUNDATION_INLINE SIMDVectorSingle AudioRampWeights(u32& remaining, const u32 frames)noexcept NWB_AUDIO_NONBLOCKING{
    const SIMDVectorDouble times = VectorDoubleSubtract(VectorDoubleReplicate(remaining), VectorDoubleSet(1.0, 2.0, 3.0, 4.0));
    remaining -= Min<u32>(remaining, Frames);
    return VectorDivide(VectorMax(ConvertVectorDoubleToSingle(times), VectorZero()), VectorReplicate(static_cast<f32>(frames)));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

