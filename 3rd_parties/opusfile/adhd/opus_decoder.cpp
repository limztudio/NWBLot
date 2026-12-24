// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "opus_decoder.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::OpusFile{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_opus_decoder{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


int Read(void* data, unsigned char* output, const int count){
    if(count <= 0)
        return 0;
    auto& input = *static_cast<Core::AudioDecoderInput*>(data);
    const usize read = input.read({ output, static_cast<usize>(count) });
    return input.failed() ? -1 : static_cast<int>(read);
}

int Seek(void* data, const opus_int64 offset, const int origin)noexcept{
    auto& input = *static_cast<Core::AudioDecoderInput*>(data);
    switch(origin){
    case SEEK_SET: return input.seek(offset, Core::Filesystem::FileSeekOrigin::Begin) ? 0 : -1;
    case SEEK_CUR: return input.seek(offset, Core::Filesystem::FileSeekOrigin::Current) ? 0 : -1;
    case SEEK_END: return input.seek(offset, Core::Filesystem::FileSeekOrigin::End) ? 0 : -1;
    default: return -1;
    }
}

opus_int64 Tell(void* data)noexcept{
    return static_cast<opus_int64>(static_cast<Core::AudioDecoderInput*>(data)->tell());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


OggOpusDecoder::OggOpusDecoder(const Core::AudioDecoderInput& input)noexcept
    : m_input(input)
{}

OggOpusDecoder::~OggOpusDecoder()noexcept{
    if(m_file)
        op_free(m_file);
}

Expected<Core::AudioStreamInfo, Core::AudioError::Enum> OggOpusDecoder::open(){
    if(m_file)
        return MakeUnexpected(Core::AudioError::AlreadyRunning);
    const OpusFileCallbacks callbacks{ __hidden_opus_decoder::Read, __hidden_opus_decoder::Seek, __hidden_opus_decoder::Tell, nullptr };
    m_file = op_open_callbacks(AddressOf(m_input), &callbacks, nullptr, 0u, nullptr);
    if(m_input.failed())
        return MakeUnexpected(Core::AudioError::StreamReadFailed);
    if(!m_file || op_link_count(m_file) != 1 || !op_seekable(m_file))
        return MakeUnexpected(Core::AudioError::InvalidClip);

    const int channels = op_channel_count(m_file, 0);
    const ogg_int64_t frames = op_pcm_total(m_file, 0);
    if(channels < 1 || channels > 2 || frames <= 0 || frames > Limit<u32>::s_Max)
        return MakeUnexpected(Core::AudioError::InvalidClip);
    m_channels = static_cast<u32>(channels);
    return Core::AudioStreamInfo{ 48000u, m_channels, static_cast<u32>(frames) };
}

Expected<usize, Core::AudioError::Enum> OggOpusDecoder::readFrames(const u32 firstFrame, const Span<f32> destination){
    if(!m_channels)
        return MakeUnexpected(Core::AudioError::InvalidStream);
    if(op_pcm_tell(m_file) != firstFrame && op_pcm_seek(m_file, firstFrame) != 0)
        return MakeUnexpected(Core::AudioError::InvalidSeek);

    const usize frames = destination.size() / m_channels;
    usize done = 0u;
    while(done < frames){
        const int requested = static_cast<int>(Min<usize>(frames - done, 5760u) * m_channels);
        const int decoded = op_read_float(m_file, destination.data() + done * m_channels, requested, nullptr);
        if(m_input.failed())
            return MakeUnexpected(Core::AudioError::StreamReadFailed);
        if(decoded <= 0)
            return MakeUnexpected(Core::AudioError::DecodeFailed);
        done += static_cast<usize>(decoded);
    }
    if(!Normalize(destination))
        return MakeUnexpected(Core::AudioError::DecodeFailed);
    return done;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

