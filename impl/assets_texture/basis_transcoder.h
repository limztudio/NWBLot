// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <impl/assets_texture/basis_transcode_types.adhd.h>

#include <global/array.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace TextureBasis{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void InitializeBasisTranscoder();
[[nodiscard]] b8 TranscodeBasisAstcSlice(Span<const u8> source, usize outputOffset, Span<u8> destination);
[[nodiscard]] b8 TranscodeBasisAstcSliceRange(Span<const u8> source, usize outputOffset, usize blockBegin, usize blockEnd, Span<u8> destination);
[[nodiscard]] b8 UnpackBasisRgbaSlice(u32 width, u32 height, u32 blockCountX, u32 blockCountY, Span<const u8> source, b8 alphaOnly, usize outputOffset, Span<u8> destination);
[[nodiscard]] b8 UnpackBasisRgbaSliceRange(u32 width, u32 height, u32 blockCountX, u32 blockCountY, Span<const u8> source, b8 alphaOnly, usize outputOffset, u32 blockRowBegin, u32 blockRowEnd, Span<u8> destination);
[[nodiscard]] b8 TranscodeBasisImage(Impl::BasisTranscodeFormat::Enum format, const Impl::BasisTranscodeLayout& layout, Span<const u8> source, usize offset, usize count, Span<u8> bytes);
[[nodiscard]] b8 TranscodeBasisImageRowRange(Impl::BasisTranscodeFormat::Enum format, const Impl::BasisTranscodeLayout& layout, Span<const u8> source, usize offset, usize count, u32 blockRowBegin, u32 blockRowEnd, Span<u8> bytes);
[[nodiscard]] u16 BasisFloatToHalf(f32 value)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

