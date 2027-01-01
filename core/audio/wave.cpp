// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "clip.h"
#include "samples.h"

#include <global/bit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_wave{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_Pcm = 1u;
inline constexpr u32 s_IEEEFloat = 3u;
inline constexpr u32 s_Extensible = 0xfffeu;
inline constexpr Array<u8, 12u> s_WaveFormatGuidTail{ 0u, 0u, 0x10u, 0u, 0x80u, 0u, 0u, 0xaau, 0u, 0x38u, 0x9bu, 0x71u };


struct WaveFormat{
    u32 tag;
    u32 channels;
    u32 rate;
    u32 bytesPerSample;
    u32 paddingBits;
};

struct WaveData{
    WaveFormat format;
    Span<const u8> samples;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr u32 FourCC(const char (&text)[5])noexcept{
    return static_cast<u32>(text[0]) | (static_cast<u32>(text[1]) << 8u) | (static_cast<u32>(text[2]) << 16u) | (static_cast<u32>(text[3]) << 24u);
}

[[nodiscard]] inline u32 Read16(const Span<const u8> bytes, const usize offset)noexcept{
    return static_cast<u32>(bytes[offset]) | (static_cast<u32>(bytes[offset + 1u]) << 8u);
}

[[nodiscard]] inline u32 Read32(const Span<const u8> bytes, const usize offset)noexcept{
    return Read16(bytes, offset) | (Read16(bytes, offset + 2u) << 16u);
}

[[nodiscard]] Expected<WaveFormat, AudioError::Enum> ParseFormat(const Span<const u8> bytes)noexcept{
    if(bytes.size() < 16u || (bytes.size() != 16u && (bytes.size() < 18u || Read16(bytes, 16u) != bytes.size() - 18u)))
        return MakeUnexpected(AudioError::InvalidWave);

    u32 tag = Read16(bytes, 0u);
    const u32 channels = Read16(bytes, 2u);
    const u32 rate = Read32(bytes, 4u);
    const u32 bits = Read16(bytes, 14u);
    u32 validBits = bits;
    if(tag == s_Extensible){
        if(bytes.size() != 40u)
            return MakeUnexpected(AudioError::InvalidWave);
        validBits = Read16(bytes, 18u);
        const u32 channelMask = Read32(bytes, 20u);
        if(!BytesMatch(bytes.subspan(28u), s_WaveFormatGuidTail) || (channelMask != 0u && channelMask != (channels == 1u ? 4u : 3u)))
            return MakeUnexpected(AudioError::UnsupportedWaveFormat);
        tag = Read32(bytes, 24u);
    }
    if((channels != 1u && channels != 2u) || (tag != s_Pcm && tag != s_IEEEFloat))
        return MakeUnexpected(AudioError::UnsupportedWaveFormat);
    if((bits != 8u && bits != 16u && bits != 24u && bits != 32u) || (tag == s_IEEEFloat && (bits != 32u || validBits != bits)))
        return MakeUnexpected(AudioError::UnsupportedWaveFormat);
    const u32 bytesPerSample = bits / 8u;
    const u32 blockBytes = bytesPerSample * channels;
    if(rate == 0u || validBits == 0u || validBits > bits || Read16(bytes, 12u) != blockBytes || Read32(bytes, 8u) != static_cast<u64>(rate) * blockBytes)
        return MakeUnexpected(AudioError::InvalidWave);
    return WaveFormat{ tag, channels, rate, bytesPerSample, bits - validBits };
}

[[nodiscard]] Expected<WaveData, AudioError::Enum> Parse(const Span<const u8> file)noexcept{
    if(file.size() < 12u || Read32(file, 0u) != FourCC("RIFF") || Read32(file, 4u) != file.size() - 8u || Read32(file, 8u) != FourCC("WAVE"))
        return MakeUnexpected(AudioError::InvalidWave);

    Span<const u8> format;
    Span<const u8> samples;
    usize cursor = 12u;
    while(cursor < file.size()){
        if(file.size() - cursor < 8u)
            return MakeUnexpected(AudioError::InvalidWave);
        const u32 id = Read32(file, cursor);
        const usize size = Read32(file, cursor + 4u);
        cursor += 8u;
        if(size > file.size() - cursor)
            return MakeUnexpected(AudioError::InvalidWave);
        if(id == FourCC("fmt ")){
            if(!format.empty() || size == 0u)
                return MakeUnexpected(AudioError::InvalidWave);
            format = file.subspan(cursor, size);
        }
        else if(id == FourCC("data")){
            if(!samples.empty() || size == 0u)
                return MakeUnexpected(AudioError::InvalidWave);
            samples = file.subspan(cursor, size);
        }
        cursor += size;
        if(cursor < file.size())
            cursor += size & 1u;
    }

    const auto decoded = ParseFormat(format);
    if(!decoded)
        return MakeUnexpected(decoded.error());
    if(samples.empty() || samples.size() % (decoded->channels * decoded->bytesPerSample) != 0u)
        return MakeUnexpected(AudioError::InvalidWave);
    return WaveData{ *decoded, samples };
}

template<usize Width>
[[nodiscard]] inline u32 SampleBits(const Span<const u8> bytes, const usize offset)noexcept{
    if constexpr(Width == 1u)
        return bytes[offset];
    else if constexpr(Width == 2u)
        return Read16(bytes, offset);
    else if constexpr(Width == 3u)
        return Read16(bytes, offset) | (static_cast<u32>(bytes[offset + 2u]) << 16u);
    else
        return Read32(bytes, offset);
}

template<usize Width, b8 Padded>
[[nodiscard]] b8 DecodeInteger(const WaveData& source, const Span<f32> destination)noexcept{
    constexpr u32 s_Shift = 32u - Width * 8u;
    constexpr u32 s_Bias = Width == 1u ? 0x80u : 0u;
    const u32 paddingMask = (1u << source.format.paddingBits) - 1u;
    const SIMDVectorSingle scale = VectorReplicate(0x1p-31f);
    return DecodeAudioSamples(destination, [&](const usize index, const usize count, SIMDVectorSingle& decoded)noexcept{
        Array<i32, 4u> lanes{};
        if(Width == 3u && !Padded && count == 4u){
            const usize start = index * Width;
            lanes[0u] = BitCast<i32>(Read32(source.samples, start) << 8u);
            lanes[1u] = BitCast<i32>(Read32(source.samples, start + 3u) << 8u);
            lanes[2u] = BitCast<i32>(Read32(source.samples, start + 6u) << 8u);
            lanes[3u] = BitCast<i32>(Read32(source.samples, start + 8u) & 0xffffff00u);
        }
        else{
            u32 bits = 0u;
            for(usize lane = 0u; lane < count; ++lane){
                const u32 raw = SampleBits<Width>(source.samples, (index + lane) * Width);
                bits |= raw;
                lanes[lane] = BitCast<i32>((raw ^ s_Bias) << s_Shift);
            }
            if(Padded && (bits & paddingMask) != 0u)
                return false;
        }
        const SIMDVectorSingle values = VectorSet(static_cast<f32>(lanes[0]), static_cast<f32>(lanes[1]), static_cast<f32>(lanes[2]), static_cast<f32>(lanes[3]));
        decoded = VectorMultiply(values, scale);
        return true;
    });
}

template<usize Width>
[[nodiscard]] b8 ConvertInteger(const WaveData& source, const Span<f32> destination)noexcept{
    if(source.format.paddingBits)
        return DecodeInteger<Width, true>(source, destination);
    return DecodeInteger<Width, false>(source, destination);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AudioClip, AudioError::Enum> AudioClip::DecodeWave(const Span<const u8> file){
    const auto data = __hidden_wave::Parse(file);
    if(!data)
        return MakeUnexpected(data.error());
    const auto& format = data->format;
    if(format.tag == __hidden_wave::s_IEEEFloat)
        return FromFloatBytes(data->samples, format.rate, format.channels);

    const usize sampleCount = data->samples.size() / format.bytesPerSample;
    auto clip = Allocate(format.rate, format.channels, static_cast<u32>(sampleCount / format.channels));
    if(!clip)
        return MakeUnexpected(clip.error());

    const Span<f32> output(clip->m_data->samples.get(), sampleCount);
    b8 valid = false;
    switch(format.bytesPerSample){
    case 1u: valid = __hidden_wave::ConvertInteger<1u>(*data, output); break;
    case 2u: valid = __hidden_wave::ConvertInteger<2u>(*data, output); break;
    case 3u: valid = __hidden_wave::ConvertInteger<3u>(*data, output); break;
    case 4u: valid = __hidden_wave::ConvertInteger<4u>(*data, output); break;
    default: return MakeUnexpected(AudioError::UnsupportedWaveFormat);
    }
    if(!valid)
        return MakeUnexpected(AudioError::InvalidWave);
    return clip;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

