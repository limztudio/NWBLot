// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "clip.h"
#include "samples.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_clip{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr Name s_ClipArena("core/audio/clip");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioClip::Data::Data(const u32 rate, const u32 channelCount, const u32 frameCount)
    : arena(__hidden_audio_clip::s_ClipArena)
    , samples(MakeGlobalUnique<f32[]>(arena, static_cast<usize>(frameCount) * channelCount))
    , sampleRate(rate)
    , channels(channelCount)
    , frames(frameCount)
{}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ValidAudioSamples(const Span<const u8> interleaved)noexcept{
    if(interleaved.size() % sizeof(f32) != 0u)
        return false;
    constexpr usize s_Bytes = sizeof(SIMDVectorSingle);
    const auto valid = [interleaved](const usize offset, const usize bytes = sizeof(SIMDVectorSingle))noexcept{
        SIMDVectorSingle values = VectorZero();
        FOUNDATION_MEMCPY(&values, sizeof(values), interleaved.data() + offset, bytes);
        return VectorInBounds(values, s_SIMDOne);
    };

    usize offset = 0u;
    for(; interleaved.size() - offset >= 4u * s_Bytes; offset += 4u * s_Bytes){
        const SIMDVectorSingle a = VectorAndInt(valid(offset), valid(offset + s_Bytes));
        const SIMDVectorSingle b = VectorAndInt(valid(offset + 2u * s_Bytes), valid(offset + 3u * s_Bytes));
        if(VectorMoveMask(VectorAndInt(a, b)) != VectorComponentMask::s_XYZW)
            return false;
    }
    for(; interleaved.size() - offset >= s_Bytes; offset += s_Bytes){
        if(VectorMoveMask(valid(offset)) != VectorComponentMask::s_XYZW)
            return false;
    }
    return offset == interleaved.size() || VectorMoveMask(valid(offset, interleaved.size() - offset)) == VectorComponentMask::s_XYZW;
}

Expected<AudioClip, AudioError::Enum> AudioClip::Allocate(const u32 sampleRate, const u32 channels, const u32 frames){
    AudioClip result;
    result.m_data = MakeRefCount<RefCounter<Data>>(sampleRate, channels, frames);
    if(!result.m_data || !result.m_data->samples)
        return MakeUnexpected(AudioError::OutOfMemory);
    return result;
}

Expected<AudioClip, AudioError::Enum> AudioClip::FromFloatBytes(const Span<const u8> interleaved, const u32 sampleRate, const u32 channels){
    if(sampleRate == 0u || (channels != 1u && channels != 2u) || interleaved.empty())
        return MakeUnexpected(AudioError::InvalidClip);
    const usize stride = channels * sizeof(f32);
    if(interleaved.size() % stride != 0u || interleaved.size() / stride > Limit<u32>::s_Max)
        return MakeUnexpected(AudioError::InvalidClip);

    if(!ValidAudioSamples(interleaved))
        return MakeUnexpected(AudioError::InvalidClip);

    auto result = Allocate(sampleRate, channels, static_cast<u32>(interleaved.size() / stride));
    if(!result)
        return MakeUnexpected(result.error());
    FOUNDATION_MEMCPY(result->m_data->samples.get(), interleaved.size(), interleaved.data(), interleaved.size());
    return result;
}

Expected<AudioClip, AudioError::Enum> AudioClip::Create(const Span<const f32> interleaved, const u32 sampleRate, const u32 channels){
    return FromFloatBytes(PodArrayBytes(interleaved), sampleRate, channels);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

