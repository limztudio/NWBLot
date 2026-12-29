// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/texture_sampling.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct GpuCpuTexture3D : GpuSpanDetail::GpuCpuTextureOpsBase<GpuCpuTexture3D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 depth = 0u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;


    constexpr GpuCpuTexture3D()noexcept = default;
    constexpr GpuCpuTexture3D(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture3D(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inDepth))
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture3D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture3D(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture3D(const GpuCpuTexture3D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , width(mutableTex.width)
        , height(mutableTex.height)
        , depth(mutableTex.depth)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , slicePitchTexels(mutableTex.slicePitchTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || width == 0u || height == 0u || depth == 0u || rowPitchTexels < width)
            return false;
        const u64 minSlicePitch = static_cast<u64>(rowPitchTexels) * static_cast<u64>(height);
        if(static_cast<u64>(slicePitchTexels) < minSlicePitch)
            return false;
        const usize required = static_cast<usize>(depth - 1u) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(height - 1u) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(width);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, depth);
    }
    [[nodiscard]] constexpr UInt3U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt3U(width, height, depth);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt3U(mipLevels[cm].width, mipLevels[cm].height, mipLevels[cm].depthOrSlices);
    }
    [[nodiscard]] GpuCpuTexture3D<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTexture3D<T>{};
        if(mipLevels.empty())
            return GpuCpuTexture3D<T>(texels, width, height, depth, rowPitchTexels, slicePitchTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || lvl.height == 0u || lvl.depthOrSlices == 0u)
            return GpuCpuTexture3D<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 slice = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.height, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTexture3D<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, lvl.height, lvl.depthOrSlices, pitch, slice);
    }
    template<typename CoordT>
    [[nodiscard]] ValueT load(const CoordT& coord)const noexcept{
        if(!valid())
            return ValueT{};
        if constexpr(requires{ coord.w; }){
            const GpuCpuTexture3D<T> mv = mipView(GpuSpanDetail::ClampCoordToU32(coord.w));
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
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y, const u32 z)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        const u32 cz = (depth > 0u && z < depth) ? z : (depth > 0u ? depth - 1u : 0u);
        return static_cast<usize>(cz) * static_cast<usize>(slicePitchTexels) + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(GpuSpanDetail::ClampCoordToU32(coord.x), GpuSpanDetail::ClampCoordToU32(coord.y), GpuSpanDetail::ClampCoordToU32(coord.z));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        const auto fetchTexel = [&](const i32 ix, const i32 iy, const i32 iz)noexcept -> ValueT{
            u32 cx = 0u;
            u32 cy = 0u;
            u32 cz = 0u;
            if(!GpuSpanDetail::ApplyAddressMode1D(ix, width, sampler.addressU, cx)
                || !GpuSpanDetail::ApplyAddressMode1D(iy, height, sampler.addressV, cy)
                || !GpuSpanDetail::ApplyAddressMode1D(iz, depth, sampler.addressW, cz))
                return GpuSpanDetail::BorderTexelValue<ValueT>(sampler.borderColor);
            return texels[indexOf(cx, cy, cz)];
        };
        i32 x0 = 0;
        i32 y0 = 0;
        i32 z0 = 0;
        if constexpr(GpuSpanDetail::s_IsFloatFilterableTexel<ValueT>){
            if(sampler.filter == GpuCpuFilterMode::Linear){
                f32 tx = 0.0f;
                f32 ty = 0.0f;
                f32 tz = 0.0f;
                GpuSpanDetail::ComputeLinearTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0, tx, ty, tz);
                return GpuSpanDetail::TrilinearFilter(
                    fetchTexel(x0, y0, z0),     fetchTexel(x0 + 1, y0, z0),     fetchTexel(x0, y0 + 1, z0),     fetchTexel(x0 + 1, y0 + 1, z0),
                    fetchTexel(x0, y0, z0 + 1), fetchTexel(x0 + 1, y0, z0 + 1), fetchTexel(x0, y0 + 1, z0 + 1), fetchTexel(x0 + 1, y0 + 1, z0 + 1),
                    tx, ty, tz
                );
            }
        }
        GpuSpanDetail::ComputeNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0);
        return fetchTexel(x0, y0, z0);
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
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, sampler, lod, [&](const GpuCpuTexture3D<T>& mv)noexcept{
            return mv.sampleSingleMip(sampler, uv);
        });
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& sampler, const UvT& uv, const f32 level)const noexcept{
        return sampleLevel(sampler, uv, level);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& sampler, const UvT& uv, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(sampler, uv, GpuSpanDetail::ComputeGradLod3D(ddx, ddy, width, height, depth, sampler.mipLodBias));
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
};


template<typename T>
using GpuConstCpuTexture3D = GpuCpuTexture3D<const std::remove_const_t<T>>;


template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTexture3D<T> MakeGpuConstCpuTexture3D(const ContainerT& container, const u32 width, const u32 height, const u32 depth)noexcept{
    return GpuConstCpuTexture3D<T>(Span<const std::remove_const_t<T>>(container.data(), container.size()), width, height, depth);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

