// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "decoder.h"
#include "samples.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioDecoderInput::AudioDecoderInput(const Span<const u8> bytes)noexcept
    : m_bytes(bytes)
    , m_size(bytes.size())
{}

AudioDecoderInput::AudioDecoderInput(const Filesystem::IFilesystem& filesystem, const Name& path, const u64 offset, const u64 bytes)noexcept
    : m_filesystem(AddressOf(filesystem))
    , m_path(path)
    , m_offset(offset)
    , m_size(bytes)
    , m_failed(offset > Limit<u64>::s_Max - bytes || bytes > static_cast<u64>(Limit<i64>::s_Max))
{}

b8 AudioDecoderInput::seek(const i64 offset, const Filesystem::FileSeekOrigin::Enum origin)noexcept{
    u64 base;
    switch(origin){
    case Filesystem::FileSeekOrigin::Begin: base = 0u; break;
    case Filesystem::FileSeekOrigin::Current: base = m_position; break;
    case Filesystem::FileSeekOrigin::End: base = m_size; break;
    default: return false;
    }

    if(m_failed || (offset < 0 ? 0u - static_cast<u64>(offset) > base : static_cast<u64>(offset) > m_size - base))
        return false;
    m_position = base + static_cast<u64>(offset);
    return true;
}

usize AudioDecoderInput::read(const Span<u8> destination){
    if(m_failed)
        return 0u;
    const usize bytes = static_cast<usize>(Min<u64>(m_size - m_position, destination.size()));
    if(bytes == 0u)
        return 0u;
    if(m_filesystem){
        const auto result = m_filesystem->readRange(m_path, m_offset + m_position, WritableBytes(destination.first(bytes)));
        if(!result || *result != bytes){
            m_failed = true;
            return 0u;
        }
    }
    else
        FOUNDATION_MEMCPY(destination.data(), destination.size(), m_bytes.data() + m_position, bytes);
    m_position += bytes;
    return bytes;
}

Expected<usize, AudioError::Enum> AudioDecoderInput::readPcm(const u32 firstFrame, const u32 channels, const Span<f32> destination){
    if((channels != 1u && channels != s_AudioChannels) || destination.size() % channels != 0u)
        return MakeUnexpected(AudioError::InvalidStream);
    const i64 offset = static_cast<i64>(firstFrame) * channels * static_cast<i64>(sizeof(f32));
    if(!seek(offset, Filesystem::FileSeekOrigin::Begin))
        return MakeUnexpected(AudioError::InvalidSeek);
    const Span<u8> bytes(reinterpret_cast<u8*>(destination.data()), destination.size_bytes());
    if(read(bytes) != bytes.size())
        return MakeUnexpected(AudioError::StreamReadFailed);
    return destination.size() / channels;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 IAudioDecoder::Normalize(const Span<f32> samples)noexcept{
    if(ValidAudioSamples(PodArrayBytes(Span<const f32>(samples))))
        return true;
    return DecodeAudioSamples(samples, [samples](const usize offset, const usize count, SIMDVectorSingle& values)noexcept{
        values = VectorZero();
        FOUNDATION_MEMCPY(&values, sizeof(values), samples.data() + offset, count * sizeof(f32));
        if(!VectorIsFinite(values, VectorComponentMask::s_XYZW))
            return false;
        values = VectorMin(s_SIMDOne, VectorMax(s_SIMDNegativeOne, values));
        return true;
    });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AudioDecoderSlot::~AudioDecoderSlot()noexcept{
    reset();
}

void AudioDecoderSlot::reset()noexcept{
    if(m_decoder){
        DestroyAt(m_decoder);
        m_decoder = nullptr;
    }
    m_format = {};
}

Expected<void, AudioError::Enum> AudioDecoderSlot::readFrames(const u32 firstFrame, const Span<f32> destination){
    if(!m_decoder || m_format.channels == 0u || destination.size() % m_format.channels != 0u)
        return MakeUnexpected(AudioError::InvalidStream);
    const usize frames = destination.size() / m_format.channels;
    if(firstFrame > m_format.frameCount || frames > m_format.frameCount - firstFrame)
        return MakeUnexpected(AudioError::InvalidSeek);
    if(frames == 0u)
        return {};

    const auto read = m_decoder->readFrames(firstFrame, destination);
    if(!read)
        return MakeUnexpected(read.error());
    if(*read != frames)
        return MakeUnexpected(AudioError::StreamReadFailed);
    if(!ValidAudioSamples(PodArrayBytes(Span<const f32>(destination))))
        return MakeUnexpected(AudioError::InvalidClip);
    return {};
}

Expected<void, AudioError::Enum> AudioDecoderSlot::validate(){
    if(!m_decoder || m_format.frameCount == 0u)
        return MakeUnexpected(AudioError::InvalidStream);

    Array<f32, 4096u> samples;
    u32 frame = 0u;
    while(frame < m_format.frameCount){
        const u32 count = Min(static_cast<u32>(samples.size()) / m_format.channels, m_format.frameCount - frame);
        if(const auto result = readFrames(frame, { samples.data(), count * m_format.channels }); !result)
            return MakeUnexpected(result.error());
        frame += count;
    }
    return {};
}

Expected<AudioClip, AudioError::Enum> AudioDecoderSlot::decodeClip(){
    if(!m_decoder || m_format.frameCount == 0u)
        return MakeUnexpected(AudioError::InvalidStream);

    auto result = AudioClip::Allocate(m_format.sampleRate, m_format.channels, m_format.frameCount);
    if(!result)
        return MakeUnexpected(result.error());
    const Span<f32> samples(result->m_data->samples.get(), static_cast<usize>(m_format.frameCount) * m_format.channels);
    if(const auto read = readFrames(0u, samples); !read)
        return MakeUnexpected(read.error());
    return result;
}

Expected<void, AudioError::Enum> AudioDecoderSlot::prepare(){
    const auto opened = m_decoder->open();
    if(!opened){
        reset();
        return MakeUnexpected(opened.error());
    }
    if(opened->sampleRate == 0u || opened->frameCount == 0u || (opened->channels != 1u && opened->channels != s_AudioChannels)){
        reset();
        return MakeUnexpected(AudioError::InvalidClip);
    }
    m_format = *opened;
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

