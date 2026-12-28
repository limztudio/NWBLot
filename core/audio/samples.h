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


// Only the final group can contain fewer than four samples.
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


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

