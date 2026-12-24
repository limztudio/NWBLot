// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "clip.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_audio_clip{
    inline constexpr Name s_ClipArena("core/audio/clip");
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


Expected<AudioClip, AudioError::Enum> AudioClip::Create(const Span<const f32> interleaved, const u32 sampleRate, const u32 channels){
    if(sampleRate == 0u || (channels != 1u && channels != 2u) || interleaved.empty() || interleaved.size() % channels != 0u || interleaved.size() / channels > Limit<u32>::s_Max)
        return MakeUnexpected(AudioError::InvalidClip);

    for(const f32 sample : interleaved){
        if(!IsFinite(sample) || sample < -1.0f || sample > 1.0f)
            return MakeUnexpected(AudioError::InvalidClip);
    }

    AudioClip result;
    result.m_data = MakeRefCount<RefCounter<Data>>(sampleRate, channels, static_cast<u32>(interleaved.size() / channels));
    if(!result.m_data || !result.m_data->samples)
        return MakeUnexpected(AudioError::OutOfMemory);

    FOUNDATION_MEMCPY(result.m_data->samples.get(), interleaved.size_bytes(), interleaved.data(), interleaved.size_bytes());
    return result;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

