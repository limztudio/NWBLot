// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "vorbis_decoder.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Vorbis{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_vorbis_decoder{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize Read(void* output, const usize size, const usize count, void* data){
    if(!size || count > Limit<usize>::s_Max / size)
        return 0u;
    return static_cast<Core::AudioDecoderInput*>(data)->read({ static_cast<u8*>(output), count * size }) / size;
}

int Seek(void* data, const ogg_int64_t offset, const int origin)noexcept{
    auto& input = *static_cast<Core::AudioDecoderInput*>(data);
    switch(origin){
    case SEEK_SET: return input.seek(offset, Core::Filesystem::FileSeekOrigin::Begin) ? 0 : -1;
    case SEEK_CUR: return input.seek(offset, Core::Filesystem::FileSeekOrigin::Current) ? 0 : -1;
    case SEEK_END: return input.seek(offset, Core::Filesystem::FileSeekOrigin::End) ? 0 : -1;
    default: return -1;
    }
}

long Tell(void* data)noexcept{
    const u64 position = static_cast<Core::AudioDecoderInput*>(data)->tell();
    return position <= static_cast<u64>(Limit<long>::s_Max) ? static_cast<long>(position) : -1L;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


VorbisDecoder::VorbisDecoder(const Core::AudioDecoderInput& input)noexcept
    : m_input(input)
{}

VorbisDecoder::~VorbisDecoder()noexcept{
    if(m_open)
        ov_clear(&m_file);
}

Expected<Core::AudioStreamInfo, Core::AudioError::Enum> VorbisDecoder::open(){
    if(m_open)
        return MakeUnexpected(Core::AudioError::AlreadyRunning);
    const ov_callbacks callbacks{ __hidden_vorbis_decoder::Read, __hidden_vorbis_decoder::Seek, nullptr, __hidden_vorbis_decoder::Tell };
    m_open = ov_open_callbacks(AddressOf(m_input), &m_file, nullptr, 0, callbacks) == 0;
    if(m_input.failed())
        return MakeUnexpected(Core::AudioError::StreamReadFailed);
    if(!m_open || ov_streams(&m_file) != 1 || !ov_seekable(&m_file))
        return MakeUnexpected(Core::AudioError::InvalidClip);

    const vorbis_info* format = ov_info(&m_file, 0);
    const ogg_int64_t frames = ov_pcm_total(&m_file, 0);
    if(!format || format->rate <= 0 || static_cast<u64>(format->rate) > Limit<u32>::s_Max || format->channels < 1 || format->channels > 2 || frames <= 0 || frames > Limit<u32>::s_Max)
        return MakeUnexpected(Core::AudioError::InvalidClip);
    m_channels = static_cast<u32>(format->channels);
    return Core::AudioStreamInfo{ static_cast<u32>(format->rate), m_channels, static_cast<u32>(frames) };
}

Expected<usize, Core::AudioError::Enum> VorbisDecoder::readFrames(const u32 firstFrame, const Span<f32> destination){
    if(!m_channels)
        return MakeUnexpected(Core::AudioError::InvalidStream);
    if(ov_pcm_tell(&m_file) != firstFrame && ov_pcm_seek(&m_file, firstFrame) != 0)
        return MakeUnexpected(Core::AudioError::InvalidSeek);

    const usize frames = destination.size() / m_channels;
    usize done = 0u;
    while(done < frames){
        f32** pcm = nullptr;
        const int requested = static_cast<int>(Min<usize>(frames - done, 4096u));
        const long decoded = ov_read_float(&m_file, &pcm, requested, nullptr);
        if(m_input.failed())
            return MakeUnexpected(Core::AudioError::StreamReadFailed);
        if(decoded <= 0 || !pcm)
            return MakeUnexpected(Core::AudioError::DecodeFailed);

        const usize count = static_cast<usize>(decoded);
        if(m_channels == 1u)
            FOUNDATION_MEMCPY(destination.data() + done, (frames - done) * sizeof(f32), pcm[0], count * sizeof(f32));
        else{
            for(usize i = 0u; i < count; ++i){
                destination[2u * (done + i)] = pcm[0][i];
                destination[2u * (done + i) + 1u] = pcm[1][i];
            }
        }
        done += count;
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

