// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/texture_sampling.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct GpuCpuTexture2D : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture2D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 rowPitchTexels = 0u;


    constexpr GpuCpuTexture2D()noexcept = default;
    constexpr GpuCpuTexture2D(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    constexpr GpuCpuTexture2D(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth) * static_cast<usize>(inHeight))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2D(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2D(const GpuCpuTexture2D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
        , height(mutableTex.height)
        , rowPitchTexels(mutableTex.rowPitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || rowPitchTexels < width)
            return false;
        const usize required = static_cast<usize>(height - 1u) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(width);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt2U getDimensions()const noexcept{
        return UInt2U(width, height);
    }
    [[nodiscard]] constexpr UInt2U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt2U(width, height);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt2U(mipLevels[cm].width, mipLevels[cm].height);
    }
    [[nodiscard]] GpuCpuTexture2D<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture2D<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture2D<T>(texels, width, height, rowPitchTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || lvl.height == 0u)
            return GpuCpuTexture2D<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture2D<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, pitch);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.z; }){
            const GpuCpuTexture2D<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.z));
            return mv.valid() ? mv.texels[mv.indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y))] : ValueT{};
        }
        else{
            return texels[indexOfCoord(coord)];
        }
    }
    template<typename CoordT>
    [[nodiscard]] ValueT loadUniform(const CoordT& coord)const noexcept{
        return load(coord);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        return static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix, const i32 iy)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        if constexpr(GpuSpanDetail::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 ty = 0.0f;
                f32 tzUnused = 0.0f;
                GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
                return GpuSpanDetail::BilinearFilter(fetchTexel(x0, y0), fetchTexel(x0 + 1, y0), fetchTexel(x0, y0 + 1), fetchTexel(x0 + 1, y0 + 1), tx, ty);
            }
        }
        GpuSpanDetail::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused);
        return fetchTexel(x0, y0);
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
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture2D<T>& mv)noexcept{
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
        const auto fetchScalar = [&](const i32 ix, const i32 iy)noexcept -> f32{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return sampler.borderColor.x;
            return GpuSpanDetail::ExtractFloatChannel0(texels[indexOf(cx, cy)]);
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        if(sampler.filter == GpuCpuFilterMode::Point){
            GpuSpanDetail::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused);
            const f32 s = fetchScalar(x0, y0);
            const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), VectorSet(s, s, s, s));
            return VectorGetX(passBits);
        }
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        const SIMDVectorSingle samples = VectorSet(
            fetchScalar(x0, y0),
            fetchScalar(x0 + 1, y0),
            fetchScalar(x0, y0 + 1),
            fetchScalar(x0 + 1, y0 + 1)
        );
        const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), samples);
        const SIMDVectorSingle col0 = VectorSwizzle<0u, 2u, 0u, 2u>(passBits);
        const SIMDVectorSingle col1 = VectorSwizzle<1u, 3u, 1u, 3u>(passBits);
        const SIMDVectorSingle rows = VectorLerp(col0, col1, tx);
        return VectorGetX(VectorLerp(rows, VectorSplatY(rows), ty));
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        return sampleCmpLevelZero(sampler, uv, cmpValue);
    }

    template<u32 Channel, typename UvT>
    [[nodiscard]] auto gatherChannel(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return GpuSpanDetail::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        const auto fetchTexel = [&](const i32 ix, const i32 iy)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 zUnused = 0;
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        return GpuSpanDetail::PackGatherVec4<Channel>(fetchTexel(x0, y0 + 1), fetchTexel(x0 + 1, y0 + 1), fetchTexel(x0 + 1, y0), fetchTexel(x0, y0));
    }

    template<typename UvT> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<0u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<0u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<1u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<1u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<2u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<2u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<3u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<3u>(s, uv); }
};


template<typename T>
struct GpuCpuTexture2DMS{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 sampleCount = 1u;
    u32 rowPitchTexels = 0u;


    constexpr GpuCpuTexture2DMS()noexcept = default;
    constexpr GpuCpuTexture2DMS(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inSampleCount = 1u, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inTexels)
        , width(inWidth)
        , height(inHeight)
        , sampleCount(inSampleCount != 0u ? inSampleCount : 1u)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    constexpr GpuCpuTexture2DMS(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inSampleCount = 1u, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inData, static_cast<usize>(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth) * static_cast<usize>(inHeight) * static_cast<usize>(inSampleCount != 0u ? inSampleCount : 1u))
        , width(inWidth)
        , height(inHeight)
        , sampleCount(inSampleCount != 0u ? inSampleCount : 1u)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2DMS<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2DMS(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inSampleCount = 1u, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inContainer.data(), inContainer.size())
        , width(inWidth)
        , height(inHeight)
        , sampleCount(inSampleCount != 0u ? inSampleCount : 1u)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2DMS(const GpuCpuTexture2DMS<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , width(mutableTex.width)
        , height(mutableTex.height)
        , sampleCount(mutableTex.sampleCount)
        , rowPitchTexels(mutableTex.rowPitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || sampleCount == 0u || rowPitchTexels < width)
            return false;
        const auto rowOffsetRes = TryMultiply<usize>(static_cast<usize>(height - 1u), static_cast<usize>(rowPitchTexels));
        if(!rowOffsetRes.has_value() || rowOffsetRes.value() > Limit<usize>::s_Max - static_cast<usize>(width))
            return false;
        const usize sliceTexels = rowOffsetRes.value() + static_cast<usize>(width);
        const auto requiredRes = TryMultiply<usize>(sliceTexels, static_cast<usize>(sampleCount));
        return requiredRes.has_value() && texels.size() >= requiredRes.value();
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, sampleCount);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr ValueT load(const CoordT& coord, const i32 sampleIndex = 0)const noexcept{
        if(!valid())
            return ValueT{};
        const u32 cx = Min<u32>(GpuSpanDetail::ClampCoordToU32(coord.x), width - 1u);
        const u32 cy = Min<u32>(GpuSpanDetail::ClampCoordToU32(coord.y), height - 1u);
        const u32 cs = Min<u32>(GpuSpanDetail::ClampCoordToU32(sampleIndex), sampleCount - 1u);
        const usize idx = (static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx)) * static_cast<usize>(sampleCount) + static_cast<usize>(cs);
        return (idx < texels.size()) ? texels[idx] : ValueT{};
    }
    template<typename CoordT>
    [[nodiscard]] constexpr ValueT loadUniform(const CoordT& coord, const i32 sampleIndex = 0)const noexcept{
        return load(coord, sampleIndex);
    }
    [[nodiscard]] constexpr Float2U getSamplePosition(const i32 sampleIndex)const noexcept{
        if(sampleCount == 1u)
            return Float2U(0.0f, 0.0f);
        if(sampleCount == 2u){
            static constexpr Float2U s_SamplePositions2[2] = { { 0.25f, 0.25f }, { -0.25f, -0.25f } };
            return s_SamplePositions2[static_cast<u32>(sampleIndex) & 1u];
        }
        if(sampleCount == 4u){
            static constexpr Float2U s_SamplePositions4[4] = { { -0.125f, -0.375f }, { 0.375f, -0.125f }, { -0.375f, 0.125f }, { 0.125f, 0.375f } };
            return s_SamplePositions4[static_cast<u32>(sampleIndex) & 3u];
        }
        if(sampleCount == 8u){
            static constexpr Float2U s_SamplePositions8[8] = {
                {  0.0625f, -0.1875f }, { -0.0625f,  0.1875f }, {  0.3125f,  0.0625f }, { -0.1875f, -0.3125f },
                { -0.3125f,  0.3125f }, { -0.4375f, -0.0625f }, {  0.1875f,  0.4375f }, {  0.4375f, -0.4375f },
            };
            return s_SamplePositions8[static_cast<u32>(sampleIndex) & 7u];
        }
        if(sampleCount == 16u){
            static constexpr Float2U s_SamplePositions16[16] = {
                {  0.0625f,  0.0625f }, { -0.0625f, -0.1875f }, { -0.1875f,  0.1250f }, {  0.2500f, -0.0625f },
                { -0.3125f, -0.1250f }, {  0.1250f,  0.3125f }, {  0.3125f,  0.1875f }, {  0.1875f, -0.3125f },
                { -0.1250f,  0.3750f }, {  0.0000f, -0.4375f }, { -0.2500f, -0.3750f }, { -0.3750f,  0.2500f },
                { -0.5000f,  0.0000f }, {  0.4375f, -0.2500f }, {  0.3750f,  0.4375f }, { -0.4375f, -0.5000f },
            };
            return s_SamplePositions16[static_cast<u32>(sampleIndex) & 15u];
        }
        FOUNDATION_ASSERT(false && "Unsupported MSAA sample count");
        return Float2U(0.0f, 0.0f);
    }
};


template<typename T>
using GpuConstCpuTexture2D = GpuCpuTexture2D<const std::remove_const_t<T>>;


template<typename T>
using GpuConstCpuTexture2DMS = GpuCpuTexture2DMS<const std::remove_const_t<T>>;


template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTexture2D<T> MakeGpuConstCpuTexture2D(const ContainerT& container, const u32 width, const u32 height)noexcept{
    return GpuConstCpuTexture2D<T>(Span<const std::remove_const_t<T>>(container.data(), container.size()), width, height);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

