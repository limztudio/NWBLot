// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <global/array.h>
#include <global/span.h>

#pragma push_macro("interface")
#undef interface
#include <basisu_transcoder.h>
#pragma pop_macro("interface")


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Basis{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void Initialize(){
    struct Runtime{
        Runtime(){ basist::basisu_transcoder_init(); }
    };
    static const Runtime s_Runtime;
}

[[nodiscard]] inline b8 TranscodeAstc(const basist::uastc_block& block, const Span<u8> output){
    return output.size() == sizeof(block) && basist::transcode_uastc_to_astc(block, output.data());
}

[[nodiscard]] inline b8 Unpack(const basist::uastc_block& block, Array<basist::color32, 16u>& colors){
    static_assert(sizeof(basist::color32) == 4u && offsetof(basist::color32, r) == 0 && offsetof(basist::color32, g) == 1 && offsetof(basist::color32, b) == 2 && offsetof(basist::color32, a) == 3);
    return basist::unpack_uastc(block, colors.data(), false);
}

template<typename Decoder>
[[nodiscard]] inline b8 Transcode(
    Decoder& decoder, const basist::transcoder_texture_format format, const Span<const u8> source, const Span<u8> output, const u32 elements,
    const u32 columns, const u32 rows, const u32 width, const u32 height, const u32 level, const u32 pitch, const b8 alpha
){
    const u32 length = static_cast<u32>(source.size());
    return decoder.transcode_image(format, output.data(), elements, source.data(), length, columns, rows, width, height, level, 0u, length, 0u, alpha, false, pitch, nullptr, height);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

