// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/texture_sampling.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct GpuCpuTexture1D : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture1D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;


    constexpr GpuCpuTexture1D()noexcept = default;
    constexpr GpuCpuTexture1D(const Span<T> inTexels, const u32 inWidth, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
    {}
    constexpr GpuCpuTexture1D(T* const inData, const u32 inWidth, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(inWidth))
        , mipLevels(inMips)
        , width(inWidth)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture1D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture1D(ContainerT& inContainer, const u32 inWidth, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture1D(const GpuCpuTexture1D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        return texels.data() != nullptr && width > 0u && texels.size() >= static_cast<usize>(width);
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr u32 getDimensions()const noexcept{ return width; }
    [[nodiscard]] constexpr u32 getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return width;
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return mipLevels[cm].width;
    }
    [[nodiscard]] GpuCpuTexture1D<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture1D<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture1D<T>(texels, width);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u)
            return GpuCpuTexture1D<T>{};
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture1D<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x)const noexcept{
        return (width > 0u && x < width) ? static_cast<usize>(x) : (width > 0u ? static_cast<usize>(width - 1u) : 0u);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        if constexpr(requires{ coord.x; })
            return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x));
        else
            return indexOf(GpuSpanDetail::ClampCoordToU32(coord));
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.y; }){
            const GpuCpuTexture1D<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.y));
            return mv.valid() ? mv.texels[mv.indexOf(GpuSpanDetail::ClampCoordToU32(coord.x))] : ValueT{};
        }
        else{
            return texels[indexOfCoord(coord)];
        }
    }
    template<typename CoordT>
    [[nodiscard]] ValueT loadUniform(const CoordT& coord)const noexcept{ return load(coord); }

    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const f32 u)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix)noexcept -> ValueT{
            u32 cx = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx)];
        };
        i32 x0 = 0;
        i32 yUnused = 0;
        i32 zUnused = 0;
        if constexpr(GpuSpanDetail::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 tyUnused = 0.0f;
                f32 tzUnused = 0.0f;
                GpuSpanDetail::ComputeLinearTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused, tx, tyUnused, tzUnused);
                ValueT out{};
                GpuSpanDetail::StoreFilterFloatVec(VectorLerp(GpuSpanDetail::LoadFilterFloatVec(fetchTexel(x0)), GpuSpanDetail::LoadFilterFloatVec(fetchTexel(x0 + 1)), tx), out);
                return out;
            }
        }
        GpuSpanDetail::ComputeNearestTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused);
        return fetchTexel(x0);
    }

    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const f32 u)const noexcept{
        return mipLevels.empty() ? sampleSingleMip(sampler, u) : sampleLevel(sampler, u, sampler.mipLodBias);
    }
    [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& s, const f32 u)const noexcept{ return sample(s, u); }
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& sampler, const f32 u, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture1D<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, u);
        });
    }
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& s, const f32 u, const f32 lod)const noexcept{ return sampleLevel(s, u, lod); }
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const f32 u, const f32 ddx, const f32 ddy)const noexcept{
        const SIMDVectorSingle ddxv = VectorAbs(VectorSet(ddx, ddy, 0.0f, 0.0f));
        const SIMDVectorSingle scaled = VectorMultiply(ddxv, VectorReplicate(static_cast<f32>(width)));
        const SIMDVectorSingle rhoVec = VectorMax(scaled, VectorSplatY(scaled));
        const f32 rho = VectorGetX(rhoVec);
        const f32 lod = (rho > 0.0f) ? (VectorGetX(VectorLog2(rhoVec)) + sampler.mipLodBias) : sampler.mipLodBias;
        return sampleLevel(sampler, u, lod);
    }
    [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& s, const f32 u, const f32 ddx, const f32 ddy)const noexcept{ return sampleGrad(s, u, ddx, ddy); }
    [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& s, const f32 u, const f32 bias)const noexcept{ return sampleLevel(s, u, bias + s.mipLodBias); }
    [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& s, const f32 u, const f32 bias)const noexcept{ return sampleBias(s, u, bias); }
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const f32 u, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        const auto fetchScalar = [&](const i32 ix)noexcept -> f32{
            u32 cx = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx))
                return sampler.borderColor.x;
            return GpuSpanDetail::ExtractFloatChannel0(texels[indexOf(cx)]);
        };
        i32 x0 = 0;
        i32 yUnused = 0;
        i32 zUnused = 0;
        if(sampler.filter == GpuCpuFilterMode::Point){
            GpuSpanDetail::ComputeNearestTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused);
            const f32 s = fetchScalar(x0);
            const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), VectorSet(s, s, s, s));
            return VectorGetX(passBits);
        }
        f32 tx = 0.0f;
        f32 tyUnused = 0.0f;
        f32 tzUnused = 0.0f;
        GpuSpanDetail::ComputeLinearTexelCoords3D(u, 0.0f, 0.0f, width, 1u, 1u, x0, yUnused, zUnused, tx, tyUnused, tzUnused);
        const SIMDVectorSingle samples = VectorSet(fetchScalar(x0), fetchScalar(x0 + 1), 0.0f, 0.0f);
        const SIMDVectorSingle passBits = GpuSpanDetail::ApplyCompareOp4(sampler.compareOp, VectorReplicate(cmpValue), samples);
        return VectorGetX(VectorLerp(passBits, VectorSplatY(passBits), tx));
    }
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& s, const f32 u, const f32 cmpValue)const noexcept{ return sampleCmpLevelZero(s, u, cmpValue); }
};


template<typename T>
using GpuConstCpuTexture1D = GpuCpuTexture1D<const std::remove_const_t<T>>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

