// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "clip.h"

#include <core/filesystem/filesystem.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AudioStreamInfo{
    u32 sampleRate = 0u;
    u32 channels = 0u;
    u32 frameCount = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioDecoderInput final{
public:
    explicit AudioDecoderInput(Span<const u8> bytes)noexcept;
    AudioDecoderInput(const Filesystem::IFilesystem& filesystem, const Name& path, u64 offset, u64 bytes)noexcept;


public:
    [[nodiscard]] u64 size()const noexcept{ return m_size; }
    [[nodiscard]] u64 tell()const noexcept{ return m_position; }
    [[nodiscard]] b8 failed()const noexcept{ return m_failed; }
    [[nodiscard]] b8 seek(i64 offset, Filesystem::FileSeekOrigin::Enum origin)noexcept;
    [[nodiscard]] usize read(Span<u8> destination);
    [[nodiscard]] Expected<usize, AudioError::Enum> readPcm(u32 firstFrame, u32 channels, Span<f32> destination);


private:
    const Filesystem::IFilesystem* m_filesystem = nullptr;
    Name m_path;
    Span<const u8> m_bytes;
    u64 m_offset = 0u;
    u64 m_size = 0u;
    u64 m_position = 0u;
    b8 m_failed = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface IAudioDecoder{
protected:
    [[nodiscard]] static b8 Normalize(Span<f32> samples)noexcept;


public:
    virtual ~IAudioDecoder()noexcept = default;


public:
    [[nodiscard]] virtual Expected<AudioStreamInfo, AudioError::Enum> open() = 0;
    [[nodiscard]] virtual Expected<usize, AudioError::Enum> readFrames(u32 firstFrame, Span<f32> destination) = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AudioDecoderSlot final : NoCopy{
private:
    struct alignas(16) Storage{
        Array<u8, 2048u> bytes;
    };


public:
    AudioDecoderSlot()noexcept = default;
    ~AudioDecoderSlot()noexcept;


public:
    template<typename Decoder, typename... Args>
    [[nodiscard]] Expected<void, AudioError::Enum> open(Args&&... args){
        static_assert(IsBaseOf_V<IAudioDecoder, Decoder>, "An audio decoder must implement IAudioDecoder");
        static_assert(sizeof(Decoder) <= sizeof(Storage) && alignof(Decoder) <= alignof(Storage), "Audio decoder exceeds the slot size or alignment");
        reset();
        m_decoder = ::new(static_cast<void*>(m_storage.bytes.data())) Decoder(Forward<Args>(args)...);
        return prepare();
    }

    void reset()noexcept;
    [[nodiscard]] AudioStreamInfo format()const noexcept{ return m_format; }
    [[nodiscard]] Expected<void, AudioError::Enum> readFrames(u32 firstFrame, Span<f32> destination);
    [[nodiscard]] Expected<void, AudioError::Enum> validate();
    [[nodiscard]] Expected<AudioClip, AudioError::Enum> decodeClip();


private:
    [[nodiscard]] Expected<void, AudioError::Enum> prepare();


private:
    Storage m_storage;
    IAudioDecoder* m_decoder = nullptr;
    AudioStreamInfo m_format;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

