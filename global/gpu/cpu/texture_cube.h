// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/texture_array.h>
#include <global/gpu/cpu/texture_3d.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct GpuCpuTextureCube{
    using ValueT = RemoveConst_T<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 faceSize = 0u;
    u32 rowPitchTexels = 0u;
    u32 faceStrideTexels = 0u;

    template<typename DirT>
    static void ProjectDirection(const DirT& dir, u32& outFace, Float2U& outUv)noexcept{
        const f32 x = static_cast<f32>(dir.x);
        const f32 y = static_cast<f32>(dir.y);
        const f32 z = static_cast<f32>(dir.z);
        const f32 ax = Abs(x);
        const f32 ay = Abs(y);
        const f32 az = Abs(z);
        f32 ma = 1.0f;
        f32 sc = 0.0f;
        f32 tc = 0.0f;
        if(ax >= ay && ax >= az){
            ma = ax > 0.0f ? ax : 1.0f;
            if(x >= 0.0f){
                outFace = 0u;
                sc = -z;
                tc = -y;
            }
            else{
                outFace = 1u;
                sc =  z;
                tc = -y;
            }
        }
        else if(ay >= az){
            ma = ay > 0.0f ? ay : 1.0f;
            if(y >= 0.0f){
                outFace = 2u;
                sc =  x;
                tc =  z;
            }
            else{
                outFace = 3u;
                sc =  x;
                tc = -z;
            }
        }
        else{
            ma = az > 0.0f ? az : 1.0f;
            if(z >= 0.0f){
                outFace = 4u;
                sc =  x;
                tc = -y;
            }
            else{
                outFace = 5u;
                sc = -x;
                tc = -y;
            }
        }
        const f32 inv2Ma = 0.5f / ma;
        outUv = Float2U(sc * inv2Ma + 0.5f, tc * inv2Ma + 0.5f);
    }

    constexpr GpuCpuTextureCube()noexcept = default;
    constexpr GpuCpuTextureCube(const Span<T> inTexels, const u32 inFaceSize, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    constexpr GpuCpuTextureCube(T* const inData, const u32 inFaceSize, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels)) * 6u)
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}

    template<typename ContainerT>
    requires (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<T>>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, GpuCpuTextureCube<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTextureCube(ContainerT& inContainer, const u32 inFaceSize, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    template<typename U>
    requires (IsConst_V<T> && !IsConst_V<U> && IsSame_V<ValueT, U>)
    constexpr GpuCpuTextureCube(const GpuCpuTextureCube<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , faceSize(mutableTex.faceSize)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , faceStrideTexels(mutableTex.faceStrideTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || faceSize == 0u || rowPitchTexels < faceSize)
            return false;
        const u64 minFaceStride = static_cast<u64>(rowPitchTexels) * static_cast<u64>(faceSize);
        if(static_cast<u64>(faceStrideTexels) < minFaceStride)
            return false;
        const usize required = 5u * static_cast<usize>(faceStrideTexels) + static_cast<usize>(faceSize - 1u) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(faceSize);
        return texels.size() >= required;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt2U getDimensions()const noexcept{
        return UInt2U(faceSize, faceSize);
    }
    [[nodiscard]] constexpr UInt2U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt2U(faceSize, faceSize);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt2U(mipLevels[cm].width, mipLevels[cm].height);
    }
    [[nodiscard]] GpuCpuTextureCube<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTextureCube<T>{};
        if(mipLevels.empty())
            return GpuCpuTextureCube<T>(texels, faceSize, rowPitchTexels, faceStrideTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u)
            return GpuCpuTextureCube<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 stride = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.width, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTextureCube<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, pitch, stride);
    }
    [[nodiscard]] GpuCpuTexture2D<T> faceView(const u32 face)const noexcept{
        if(!valid())
            return GpuCpuTexture2D<T>{};
        const u32 cf = (face < 6u) ? face : 5u;
        const usize offset = static_cast<usize>(cf) * static_cast<usize>(faceStrideTexels);
        if(offset >= texels.size())
            return GpuCpuTexture2D<T>{};
        const usize faceSpanCount = Min<usize>(static_cast<usize>(faceStrideTexels), texels.size() - offset);
        return GpuCpuTexture2D<T>(Span<T>(texels.data() + offset, faceSpanCount), faceSize, faceSize, rowPitchTexels);
    }

    template<typename DirT>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const DirT& dir)const noexcept{
        if(!valid())
            return ValueT{};
        u32 face = 0u;
        Float2U uv{};
        ProjectDirection(dir, face, uv);
        return faceView(face).sampleSingleMip(sampler, uv);
    }

    template<typename DirT>
    [[nodiscard]] ValueT sample(const GpuCpuSampler& sampler, const DirT& dir)const noexcept{
        return mipLevels.empty() ? sampleSingleMip(sampler, dir) : sampleLevel(sampler, dir, sampler.mipLodBias);
    }
    template<typename DirT> [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return sample(s, dir); }
    template<typename DirT>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& s, const DirT& dir, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, s, lod, [&](const GpuCpuTextureCube<T>& mv)noexcept{ return mv.sampleSingleMip(s, dir); });
    }
    template<typename DirT> [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& s, const DirT& dir, const f32 lod)const noexcept{ return sampleLevel(s, dir, lod); }
    template<typename DirT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& s, const DirT& dir, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(s, dir, GpuSpanDetail::ComputeGradLod3D(ddx, ddy, faceSize, faceSize, faceSize, s.mipLodBias));
    }
    template<typename DirT, typename GradXT, typename GradYT> [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& s, const DirT& dir, const GradXT& dx, const GradYT& dy)const noexcept{ return sampleGrad(s, dir, dx, dy); }
    template<typename DirT> [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& s, const DirT& dir, const f32 bias)const noexcept{ return sampleLevel(s, dir, bias + s.mipLodBias); }
    template<typename DirT> [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& s, const DirT& dir, const f32 bias)const noexcept{ return sampleBias(s, dir, bias); }
    template<typename DirT>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const DirT& dir, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        u32 face = 0u;
        Float2U uv{};
        ProjectDirection(dir, face, uv);
        return faceView(face).sampleCmpLevelZero(sampler, uv, cmpValue);
    }
    template<typename DirT> [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& s, const DirT& dir, const f32 cmpValue)const noexcept{ return sampleCmpLevelZero(s, dir, cmpValue); }
    template<u32 Channel, typename DirT>
    [[nodiscard]] auto gatherChannel(const GpuCpuSampler& sampler, const DirT& dir)const noexcept{
        if(!valid())
            return GpuSpanDetail::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        u32 face = 0u;
        Float2U uv{};
        ProjectDirection(dir, face, uv);
        return faceView(face).template gatherChannel<Channel>(sampler, uv);
    }
    template<typename DirT> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<0u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherRed(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<1u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherGreen(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<2u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherBlue(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherChannel<3u>(s, dir); }
    template<typename DirT> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const DirT& dir)const noexcept{ return gatherAlpha(s, dir); }
};


static_assert(sizeof(GpuCpuTexture2D<u32>) == 48u);
static_assert(sizeof(GpuCpuTexture3D<u32>) == 56u);
static_assert(sizeof(GpuCpuTexture2DArray<u32>) == 56u);
static_assert(sizeof(GpuCpuTextureCube<u32>) == 48u);


template<typename T>
struct GpuCpuTextureCubeArray{
    using ValueT = RemoveConst_T<T>;

    Span<T> texels{};
    Span<const GpuCpuTextureMipLevel> mipLevels{};
    u32 faceSize = 0u;
    u32 cubeCount = 0u;
    u32 rowPitchTexels = 0u;
    u32 faceStrideTexels = 0u;


    constexpr GpuCpuTextureCubeArray()noexcept = default;
    constexpr GpuCpuTextureCubeArray(const Span<T> inTexels, const u32 inFaceSize, const u32 inCubeCount, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inTexels)
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , cubeCount(inCubeCount)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    constexpr GpuCpuTextureCubeArray(T* const inData, const u32 inFaceSize, const u32 inCubeCount, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inData, static_cast<usize>(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels)) * 6u * static_cast<usize>(inCubeCount))
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , cubeCount(inCubeCount)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    template<typename ContainerT>
    requires (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<T>>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, GpuCpuTextureCubeArray<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTextureCubeArray(ContainerT& inContainer, const u32 inFaceSize, const u32 inCubeCount, const u32 inRowPitchTexels = 0u, const u32 inFaceStrideTexels = 0u, const Span<const GpuCpuTextureMipLevel> inMips = {})noexcept
        : texels(inContainer.data(), inContainer.size())
        , mipLevels(inMips)
        , faceSize(inFaceSize)
        , cubeCount(inCubeCount)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inFaceSize)
        , faceStrideTexels(GpuSpanDetail::ComputeDefaultSlicePitchTexels(inFaceSize, inFaceSize, inRowPitchTexels, inFaceStrideTexels))
    {}
    template<typename U>
    requires (IsConst_V<T> && !IsConst_V<U> && IsSame_V<ValueT, U>)
    constexpr GpuCpuTextureCubeArray(const GpuCpuTextureCubeArray<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
        , mipLevels(mutableTex.mipLevels)
        , faceSize(mutableTex.faceSize)
        , cubeCount(mutableTex.cubeCount)
        , rowPitchTexels(mutableTex.rowPitchTexels)
        , faceStrideTexels(mutableTex.faceStrideTexels)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{
        if(texels.data() == nullptr || faceSize == 0u || cubeCount == 0u || rowPitchTexels < faceSize)
            return false;
        const auto minFaceStrideRes = TryMultiply<usize>(static_cast<usize>(rowPitchTexels), static_cast<usize>(faceSize));
        if(!minFaceStrideRes.has_value() || static_cast<usize>(faceStrideTexels) < minFaceStrideRes.value())
            return false;
        const auto totalFacesRes = TryMultiply<usize>(static_cast<usize>(cubeCount), static_cast<usize>(6u));
        if(!totalFacesRes.has_value() || totalFacesRes.value() == 0u)
            return false;
        const auto faceBaseRes = TryMultiply<usize>(totalFacesRes.value() - 1u, static_cast<usize>(faceStrideTexels));
        if(!faceBaseRes.has_value())
            return false;
        const auto rowOffRes = TryMultiply<usize>(static_cast<usize>(faceSize - 1u), static_cast<usize>(rowPitchTexels));
        if(!rowOffRes.has_value() || rowOffRes.value() > Limit<usize>::s_Max - static_cast<usize>(faceSize))
            return false;
        const usize lastFaceTexel = rowOffRes.value() + static_cast<usize>(faceSize);
        if(faceBaseRes.value() > Limit<usize>::s_Max - lastFaceTexel)
            return false;
        return texels.size() >= faceBaseRes.value() + lastFaceTexel;
    }
    [[nodiscard]] constexpr u32 mipCount()const noexcept{
        return mipLevels.empty() ? (valid() ? 1u : 0u) : static_cast<u32>(mipLevels.size());
    }
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(faceSize, faceSize, cubeCount);
    }
    [[nodiscard]] constexpr UInt3U getDimensions(const u32 mip)const noexcept{
        if(mipLevels.empty())
            return UInt3U(faceSize, faceSize, cubeCount);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        return UInt3U(mipLevels[cm].width, mipLevels[cm].height, mipLevels[cm].depthOrSlices != 0u ? mipLevels[cm].depthOrSlices : cubeCount);
    }
    [[nodiscard]] GpuCpuTextureCubeArray<T> mipView(const u32 mip)const noexcept{
        if(!valid())
            return GpuCpuTextureCubeArray<T>{};
        if(mipLevels.empty())
            return GpuCpuTextureCubeArray<T>(texels, faceSize, cubeCount, rowPitchTexels, faceStrideTexels);
        const u32 cm = (mip < static_cast<u32>(mipLevels.size())) ? mip : (static_cast<u32>(mipLevels.size()) - 1u);
        const GpuCpuTextureMipLevel& lvl = mipLevels[cm];
        const u32 cubes = lvl.depthOrSlices != 0u ? lvl.depthOrSlices : cubeCount;
        if(static_cast<usize>(lvl.offsetTexels) >= texels.size() || lvl.width == 0u || cubes == 0u)
            return GpuCpuTextureCubeArray<T>{};
        const u32 pitch = lvl.rowPitchTexels != 0u ? lvl.rowPitchTexels : lvl.width;
        const u32 stride = lvl.slicePitchTexels != 0u ? lvl.slicePitchTexels : GpuSpanDetail::ComputeDefaultSlicePitchTexels(lvl.width, lvl.width, pitch, 0u);
        const usize avail = texels.size() - static_cast<usize>(lvl.offsetTexels);
        return GpuCpuTextureCubeArray<T>(Span<T>(texels.data() + lvl.offsetTexels, avail), lvl.width, cubes, pitch, stride);
    }
    [[nodiscard]] GpuCpuTextureCube<T> cubeSliceView(const f32 arrayCoord)const noexcept{
        if(!valid())
            return GpuCpuTextureCube<T>{};
        const f32 rounded = VectorGetX(VectorFloor(VectorAdd(VectorReplicate(arrayCoord), VectorReplicate(0.5f))));
        const u32 ci = rounded <= 0.0f ? 0u : Min<u32>(static_cast<u32>(rounded), cubeCount - 1u);
        const usize cubeStride = static_cast<usize>(faceStrideTexels) * 6u;
        const usize off = static_cast<usize>(ci) * cubeStride;
        if(off >= texels.size())
            return GpuCpuTextureCube<T>{};
        const usize avail = Min<usize>(cubeStride, texels.size() - off);
        return GpuCpuTextureCube<T>(Span<T>(texels.data() + off, avail), faceSize, rowPitchTexels, faceStrideTexels);
    }

    template<typename Coord4T>
    [[nodiscard]] ValueT sampleSingleMip(const GpuCpuSampler& sampler, const Coord4T& coord)const noexcept{
        if(!valid())
            return ValueT{};
        return cubeSliceView(static_cast<f32>(coord.w)).sampleSingleMip(sampler, Float3U(static_cast<f32>(coord.x), static_cast<f32>(coord.y), static_cast<f32>(coord.z)));
    }
    template<typename Coord4T> [[nodiscard]] ValueT sample(const GpuCpuSampler& s, const Coord4T& c)const noexcept{
        return mipLevels.empty() ? sampleSingleMip(s, c) : sampleLevel(s, c, s.mipLodBias);
    }
    template<typename Coord4T> [[nodiscard]] ValueT sampleUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return sample(s, c); }
    template<typename Coord4T>
    [[nodiscard]] ValueT sampleLevel(const GpuCpuSampler& s, const Coord4T& c, const f32 lod)const noexcept{
        return GpuSpanDetail::SampleMipFiltered<ValueT>(*this, s, lod, [&](const GpuCpuTextureCubeArray<T>& mv)noexcept{ return mv.sampleSingleMip(s, c); });
    }
    template<typename Coord4T> [[nodiscard]] ValueT sampleLevelUniform(const GpuCpuSampler& s, const Coord4T& c, const f32 lod)const noexcept{ return sampleLevel(s, c, lod); }
    template<typename Coord4T, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuCpuSampler& s, const Coord4T& c, const GradXT& ddx, const GradYT& ddy)const noexcept{
        return sampleLevel(s, c, GpuSpanDetail::ComputeGradLod3D(ddx, ddy, faceSize, faceSize, faceSize, s.mipLodBias));
    }
    template<typename Coord4T, typename GradXT, typename GradYT> [[nodiscard]] ValueT sampleGradUniform(const GpuCpuSampler& s, const Coord4T& c, const GradXT& dx, const GradYT& dy)const noexcept{ return sampleGrad(s, c, dx, dy); }
    template<typename Coord4T> [[nodiscard]] ValueT sampleBias(const GpuCpuSampler& s, const Coord4T& c, const f32 bias)const noexcept{ return sampleLevel(s, c, bias + s.mipLodBias); }
    template<typename Coord4T> [[nodiscard]] ValueT sampleBiasUniform(const GpuCpuSampler& s, const Coord4T& c, const f32 bias)const noexcept{ return sampleBias(s, c, bias); }
    template<typename Coord4T>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuCpuSamplerComparison& sampler, const Coord4T& c, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        return cubeSliceView(static_cast<f32>(c.w)).sampleCmpLevelZero(sampler, Float3U(static_cast<f32>(c.x), static_cast<f32>(c.y), static_cast<f32>(c.z)), cmpValue);
    }
    template<typename Coord4T> [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuCpuSamplerComparison& s, const Coord4T& c, const f32 cmpValue)const noexcept{ return sampleCmpLevelZero(s, c, cmpValue); }
    template<u32 Channel, typename Coord4T>
    [[nodiscard]] auto gatherChannel(const GpuCpuSampler& sampler, const Coord4T& c)const noexcept{
        if(!valid())
            return GpuSpanDetail::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        return cubeSliceView(static_cast<f32>(c.w)).template gatherChannel<Channel>(sampler, Float3U(static_cast<f32>(c.x), static_cast<f32>(c.y), static_cast<f32>(c.z)));
    }
    template<typename Coord4T> [[nodiscard]] auto gatherRed(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<0u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherRedUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherRed(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherGreen(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<1u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherGreenUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherGreen(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherBlue(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<2u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherBlueUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherBlue(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherAlpha(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherChannel<3u>(s, c); }
    template<typename Coord4T> [[nodiscard]] auto gatherAlphaUniform(const GpuCpuSampler& s, const Coord4T& c)const noexcept{ return gatherAlpha(s, c); }
};


template<typename T>
using GpuConstCpuTextureCube = GpuCpuTextureCube<const RemoveConst_T<T>>;


template<typename T>
using GpuConstCpuTextureCubeArray = GpuCpuTextureCubeArray<const RemoveConst_T<T>>;


template<typename T, typename ContainerT>
[[nodiscard]] constexpr GpuConstCpuTextureCube<T> MakeGpuConstCpuTextureCube(const ContainerT& container, const u32 faceSize)noexcept{
    return GpuConstCpuTextureCube<T>(Span<const RemoveConst_T<T>>(container.data(), container.size()), faceSize);
}


template<typename T>
struct GpuDualTextureCube{
    GpuTextureCube<T> gpu{};
    GpuCpuTextureCube<T> cpu{};


    constexpr GpuDualTextureCube()noexcept = default;
    constexpr GpuDualTextureCube(const GpuTextureCube<T> inGpu, const GpuCpuTextureCube<T>& inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}


    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.valid(); }
    [[nodiscard]] constexpr b8 canRunCpu()const noexcept{ return validCpu(); }
    [[nodiscard]] constexpr u64 pendingUploadBytes()const noexcept{ return 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return gpu.valid() || cpu.valid(); }
    [[nodiscard]] constexpr GpuConstCpuTextureCube<T> readOnlyCpu()const noexcept{
        return GpuConstCpuTextureCube<T>(cpu);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

