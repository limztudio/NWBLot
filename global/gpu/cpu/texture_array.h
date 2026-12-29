// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/texture_2d.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct GpuCpuTexture2DArray : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture2DArray<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 arraySize = 0u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;


    constexpr GpuCpuTexture2DArray()noexcept = default;
    constexpr GpuCpuTexture2DArray(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture2DArray(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inArraySize))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2DArray<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2DArray(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2DArray(const GpuCpuTexture2DArray<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
        , height(mutableTex.height)
        , arraySize(mutableTex.arraySize)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , slicePitchTexels(mutableTex.slicePitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || arraySize == 0u || rowPitchTexels < width)
            return false;
        const u64 minSlicePitch = static_cast<u64>(rowPitchTexels) * static_cast<u64>(height);
        if(static_cast<u64>(slicePitchTexels) < minSlicePitch)
            return false;
        const usize required = static_cast<usize>(arraySize - 1u) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(height - 1u) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(width);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, arraySize);
    }
    [[nodiscard]] constexpr UInt3U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt3U(width, height, arraySize);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt3U(mipLevels[cm].width, mipLevels[cm].height, mipLevels[cm].depthOrSlices != 0u ? mipLevels[cm].depthOrSlices : arraySize);
    }
    [[nodiscard]] GpuCpuTexture2DArray<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture2DArray<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture2DArray<T>(texels, width, height, arraySize, rowPitchTexels, slicePitchTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        const u32 slices = lvl.depthOrSlices != 0u ? lvl.depthOrSlices : arraySize;
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || lvl.height == 0u || slices == 0u)
            return GpuCpuTexture2DArray<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 slice = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.height, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture2DArray<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, slices, pitch, slice);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.w; }){
            const GpuCpuTexture2DArray<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.w));
            return mv.valid() ? mv.texels[mv.indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y), GpuSpanDetail::ClampCoordToU32(coord.z))] : ValueT{};
        }
        else{
            return texels[indexOfCoord(coord)];
        }
    }
    template<typename CoordT>
    [[nodiscard]] ValueT loadUniform(const CoordT& coord)const noexcept{
        return load(coord);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y, const u32 slice)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        const u32 cs = (arraySize > 0u && slice < arraySize) ? slice : (arraySize > 0u ? arraySize - 1u : 0u);
        return static_cast<usize>(cs) * static_cast<usize>(slicePitchTexels) + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y), GpuSpanDetail::ClampCoordToU32(coord.z));
    }
    [[nodiscard]] GpuCpuTexture2D<T> sliceView(const u32 slice)const noexcept{
        if(!valid())
            return GpuCpuTexture2D<T>{};
        const u32 cs = (slice < arraySize) ? slice : (arraySize - 1u);
        const usize offset = static_cast<usize>(cs) * static_cast<usize>(slicePitchTexels);
        if(offset >= texels.size())
            return GpuCpuTexture2D<T>{};
        const usize sliceSpanCount = Min<usize>(static_cast<usize>(slicePitchTexels), texels.size() - offset);
        return GpuCpuTexture2D<T>(Span<T>(texels.data() + offset, sliceSpanCount), width, height, rowPitchTexels);
    }
    [[nodiscard]] u32 clampSliceIndex(const f32 z)const noexcept{
        if(arraySize <= 1u || z <= 0.0f)
            return 0u;
        const SIMDVectorSingle zVec = VectorAdd(VectorReplicate(z), VectorReplicate(0.5f));
        const SIMDVectorSingle clampedVec = VectorClamp(zVec, VectorZero(), VectorReplicate(static_cast<f32>(arraySize - 1u)));
        return static_cast<u32>(VectorGetX(VectorFloor(clampedVec)));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        return sliceView(clampSliceIndex(static_cast<f32>(uv.z))).sampleSingleMip(sampler, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y)));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return mipLevels.empty()
            ? sampleSingleMip(sampler, uv)
            : sampleLevel(sampler, uv, sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture2DArray<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 lod)const noexcept{
        return sampleLevel(sampler, uv, lod);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, GpuSpanDetail::ComputeGradLod2D(ddx, ddy, width, height, sampler.mipLodBias));
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& dx, const GradYT& dy)const noexcept{
        return sampleGrad(sampler, uv, dx, dy);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleLevel(sampler, uv, bias + sampler.mipLodBias);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleBias(sampler, uv, bias);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        return sliceView(clampSliceIndex(static_cast<f32>(uv.z))).sampleCmpLevelZero(sampler, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y)), cmpValue);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        return sampleCmpLevelZero(sampler, uv, cmpValue);
    }

    template<typename UvT> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherRed(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<0u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherRed(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherGreen(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<1u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherGreen(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherBlue(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<2u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherBlue(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherAlpha(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : GpuSpanDetail::PackGatherVec4<3u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherAlpha(s, uv); }
};


template<typename T>
using GpuConstCpuTexture2DArray = GpuCpuTexture2DArray<const std::remove_const_t<T>>;


template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTexture2DArray<T> MakeGpuConstCpuTexture2DArray(const ContainerT& container, const u32 width, const u32 height, const u32 arraySize)noexcept{
    return GpuConstCpuTexture2DArray<T>(Span<const std::remove_const_t<T>>(container.data(), container.size()), width, height, arraySize);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

