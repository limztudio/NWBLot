// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "flac_decoder.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::DrFlac{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_flac_decoder{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize Read(void* data, void* output, const usize count){
    return static_cast<Core::AudioDecoderInput*>(data)->read({ static_cast<u8*>(output), count });
}

drflac_bool32 Seek(void* data, const int offset, const drflac_seek_origin origin)noexcept{
    auto& input = *static_cast<Core::AudioDecoderInput*>(data);
    switch(origin){
    case DRFLAC_SEEK_SET: return input.seek(offset, Core::Filesystem::FileSeekOrigin::Begin);
    case DRFLAC_SEEK_CUR: return input.seek(offset, Core::Filesystem::FileSeekOrigin::Current);
    case DRFLAC_SEEK_END: return input.seek(offset, Core::Filesystem::FileSeekOrigin::End);
    default: return DRFLAC_FALSE;
    }
}

drflac_bool32 Tell(void* data, drflac_int64* cursor)noexcept{
    *cursor = static_cast<drflac_int64>(static_cast<Core::AudioDecoderInput*>(data)->tell());
    return DRFLAC_TRUE;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


FlacDecoder::FlacDecoder(const Core::AudioDecoderInput& input)noexcept
    : m_input(input)
{}

FlacDecoder::~FlacDecoder()noexcept{
    if(m_file)
        drflac_close(m_file);
}

Expected<Core::AudioStreamInfo, Core::AudioError::Enum> FlacDecoder::open(){
    if(m_file)
        return MakeUnexpected(Core::AudioError::AlreadyRunning);
    m_file = drflac_open(__hidden_flac_decoder::Read, __hidden_flac_decoder::Seek, __hidden_flac_decoder::Tell, AddressOf(m_input), nullptr);
    if(m_input.failed())
        return MakeUnexpected(Core::AudioError::StreamReadFailed);
    if(!m_file || m_file->totalPCMFrameCount == 0u || m_file->totalPCMFrameCount > Limit<u32>::s_Max || m_file->channels == 0u || m_file->channels > Core::s_AudioChannels)
        return MakeUnexpected(Core::AudioError::InvalidClip);
    return Core::AudioStreamInfo{ m_file->sampleRate, m_file->channels, static_cast<u32>(m_file->totalPCMFrameCount) };
}

Expected<usize, Core::AudioError::Enum> FlacDecoder::readFrames(const u32 firstFrame, const Span<f32> destination){
    if(!m_file)
        return MakeUnexpected(Core::AudioError::InvalidStream);
    if(m_file->currentPCMFrame != firstFrame && !drflac_seek_to_pcm_frame(m_file, firstFrame))
        return MakeUnexpected(Core::AudioError::InvalidSeek);
    const usize frames = destination.size() / m_file->channels;
    const auto decoded = drflac_read_pcm_frames_f32(m_file, frames, destination.data());
    if(m_input.failed())
        return MakeUnexpected(Core::AudioError::StreamReadFailed);
    if(decoded != frames)
        return MakeUnexpected(Core::AudioError::DecodeFailed);
    if(m_file->currentPCMFrame == m_file->totalPCMFrameCount){
        Array<f32, Core::s_AudioChannels> extra;
        if(drflac_read_pcm_frames_f32(m_file, 1u, extra.data()) != 0u)
            return MakeUnexpected(Core::AudioError::InvalidClip);
        if(m_input.failed())
            return MakeUnexpected(Core::AudioError::StreamReadFailed);
    }
    return frames;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

