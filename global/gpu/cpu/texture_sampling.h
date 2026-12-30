// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/sampler.h>
#include <global/simplemath.h>
#include <global/simd/convert_load.h>
#include <global/simd/convert_store.h>
#include <global/simd/vector_arithmetic.h>
#include <global/simd/vector_compare.h>
#include <global/simd/vector_exp_log.h>
#include <global/simd/vector_interp.h>
#include <global/simd/vector_reciprocal.h>
#include <global/simd/vector_rounding.h>
#include <global/simd/vector_select.h>
#include <global/simd/vector3.h>

#include <atomic>
#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuSpanDetail{
    template<typename ValueT>
    inline constexpr b8 s_IsFloatFilterableTexel =
        std::is_same_v<ValueT, f32>
        || std::is_same_v<ValueT, Float2U>
        || std::is_same_v<ValueT, Float3U>
        || std::is_same_v<ValueT, Float4U>
        || std::is_same_v<ValueT, Float4>
        || std::is_same_v<ValueT, Float16>
        || std::is_same_v<ValueT, Half2>
        || std::is_same_v<ValueT, Half3>
        || std::is_same_v<ValueT, Half4>;

    template<typename ValueT>
    [[nodiscard]] inline SIMDVectorSingle LoadFilterFloatVec(const ValueT& v)noexcept{
        if constexpr(std::is_same_v<ValueT, Float16>)
            return VectorReplicate(static_cast<f32>(v));
        else if constexpr(std::is_same_v<ValueT, Half2> || std::is_same_v<ValueT, Half3> || std::is_same_v<ValueT, Half4>)
            return LoadHalf(v);
        else
            return LoadFloat(v);
    }

    template<typename ValueT>
    inline void StoreFilterFloatVec(const SIMDVectorSingle v, ValueT& out)noexcept{
        if constexpr(std::is_same_v<ValueT, Float16>){
            f32 s = 0.0f;
            StoreFloat(v, s);
            out = Float16(s);
        }
        else if constexpr(std::is_same_v<ValueT, Half2>){
            out = Half2::FromFloatVec(v);
        }
        else if constexpr(std::is_same_v<ValueT, Half3>){
            out = Half3::FromFloatVec(v);
        }
        else if constexpr(std::is_same_v<ValueT, Half4>){
            out = Half4::FromFloatVec(v);
        }
        else{
            StoreFloat(v, out);
        }
    }

    template<typename ValueT>
    [[nodiscard]] constexpr ValueT BorderTexelValue(const Float4U& borderColor)noexcept{
        if constexpr(std::is_same_v<ValueT, Float16>)
            return Float16(borderColor.x);
        else if constexpr(std::is_same_v<ValueT, Half2>)
            return Half2(Float16(borderColor.x), Float16(borderColor.y));
        else if constexpr(std::is_same_v<ValueT, Half3>)
            return Half3(Float16(borderColor.x), Float16(borderColor.y), Float16(borderColor.z));
        else if constexpr(std::is_same_v<ValueT, Half4>)
            return Half4(Float16(borderColor.x), Float16(borderColor.y), Float16(borderColor.z), Float16(borderColor.w));
        else if constexpr(std::is_same_v<ValueT, Float2U>)
            return Float2U(borderColor.x, borderColor.y);
        else if constexpr(std::is_same_v<ValueT, Float3U>)
            return Float3U(borderColor.x, borderColor.y, borderColor.z);
        else if constexpr(std::is_same_v<ValueT, Float4U>)
            return borderColor;
        else if constexpr(std::is_same_v<ValueT, Float4>)
            return Float4(borderColor.x, borderColor.y, borderColor.z, borderColor.w);
        else if constexpr(std::is_same_v<ValueT, f32>)
            return borderColor.x;
        else
            return ValueT{};
    }

    [[nodiscard]] constexpr b8 ApplyAddressMode1D(const i32 idx, const u32 dim, const GpuCpuAddressMode::Enum mode, u32& outCoord)noexcept{
        if(dim == 0u){
            outCoord = 0u;
            return false;
        }
        const i32 idim = static_cast<i32>(dim);
        switch(mode){
        case GpuCpuAddressMode::Clamp:
            outCoord = static_cast<u32>(idx < 0 ? 0 : (idx >= idim ? idim - 1 : idx));
            return true;
        case GpuCpuAddressMode::Wrap:{
            i32 m = idx % idim;
            if(m < 0)
                m += idim;
            outCoord = static_cast<u32>(m);
            return true;
        }
        case GpuCpuAddressMode::Mirror:{
            const i32 period = idim * 2;
            i32 m = idx % period;
            if(m < 0)
                m += period;
            if(m >= idim)
                m = period - 1 - m;
            outCoord = static_cast<u32>(m);
            return true;
        }
        case GpuCpuAddressMode::Border:
            if(idx < 0 || idx >= idim){
                outCoord = 0u;
                return false;
            }
            outCoord = static_cast<u32>(idx);
            return true;
        default:
            outCoord = static_cast<u32>(idx < 0 ? 0 : (idx >= idim ? idim - 1 : idx));
            return true;
        }
    }

    inline void ComputeLinearTexelCoords3D(
        const f32 u, const f32 v, const f32 w,
        const u32 width, const u32 height, const u32 depth,
        i32& outX0, i32& outY0, i32& outZ0,
        f32& outTx, f32& outTy, f32& outTz
    )noexcept{
        const SIMDVectorSingle uv = VectorSet(u, v, w, 0.0f);
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 1.0f);
        const SIMDVectorSingle scaled = VectorMultiplyAdd(uv, dims, VectorReplicate(-0.5f));
        const SIMDVectorSingle floored = VectorFloor(scaled);
        const SIMDVectorSingle frac = VectorSubtract(scaled, floored);
        Float3U coords{};
        Float3U fracs{};
        StoreFloat(floored, coords);
        StoreFloat(frac, fracs);
        outX0 = static_cast<i32>(coords.x);
        outY0 = static_cast<i32>(coords.y);
        outZ0 = static_cast<i32>(coords.z);
        outTx = fracs.x;
        outTy = fracs.y;
        outTz = fracs.z;
    }

    inline void ComputeNearestTexelCoords3D(
        const f32 u, const f32 v, const f32 w,
        const u32 width, const u32 height, const u32 depth,
        i32& outX0, i32& outY0, i32& outZ0
    )noexcept{
        const SIMDVectorSingle uv = VectorSet(u, v, w, 0.0f);
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 1.0f);
        const SIMDVectorSingle floored = VectorFloor(VectorMultiply(uv, dims));
        Float3U coords{};
        StoreFloat(floored, coords);
        outX0 = static_cast<i32>(coords.x);
        outY0 = static_cast<i32>(coords.y);
        outZ0 = static_cast<i32>(coords.z);
    }

    [[nodiscard]] inline SIMDVectorSingle ApplyCompareOp4(const GpuCpuCompareOp::Enum op, const SIMDVectorSingle cmpRef, const SIMDVectorSingle samples)noexcept{
        SIMDVectorSingle mask = VectorZero();
        switch(op){
        case GpuCpuCompareOp::Never:        return VectorZero();
        case GpuCpuCompareOp::Less:         mask = VectorLess(cmpRef, samples); break;
        case GpuCpuCompareOp::Equal:        mask = VectorEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::LessEqual:    mask = VectorLessOrEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::Greater:      mask = VectorGreater(cmpRef, samples); break;
        case GpuCpuCompareOp::NotEqual:     mask = VectorNotEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::GreaterEqual: mask = VectorGreaterOrEqual(cmpRef, samples); break;
        case GpuCpuCompareOp::Always:       return VectorSplatOne();
        }
        return VectorSelect(VectorZero(), VectorSplatOne(), mask);
    }

    template<typename ValueT>
    [[nodiscard]] inline ValueT BilinearFilter(const ValueT& c00, const ValueT& c10, const ValueT& c01, const ValueT& c11, const f32 tx, const f32 ty)noexcept{
        const SIMDVectorSingle r0 = VectorLerp(LoadFilterFloatVec(c00), LoadFilterFloatVec(c10), tx);
        const SIMDVectorSingle r1 = VectorLerp(LoadFilterFloatVec(c01), LoadFilterFloatVec(c11), tx);
        ValueT out{};
        StoreFilterFloatVec(VectorLerp(r0, r1, ty), out);
        return out;
    }

    template<typename ValueT>
    [[nodiscard]] inline ValueT TrilinearFilter(
        const ValueT& c000, const ValueT& c100, const ValueT& c010, const ValueT& c110,
        const ValueT& c001, const ValueT& c101, const ValueT& c011, const ValueT& c111,
        const f32 tx, const f32 ty, const f32 tz
    )noexcept{
        const SIMDVectorSingle r00 = VectorLerp(LoadFilterFloatVec(c000), LoadFilterFloatVec(c100), tx);
        const SIMDVectorSingle r10 = VectorLerp(LoadFilterFloatVec(c010), LoadFilterFloatVec(c110), tx);
        const SIMDVectorSingle r01 = VectorLerp(LoadFilterFloatVec(c001), LoadFilterFloatVec(c101), tx);
        const SIMDVectorSingle r11 = VectorLerp(LoadFilterFloatVec(c011), LoadFilterFloatVec(c111), tx);
        const SIMDVectorSingle z0 = VectorLerp(r00, r10, ty);
        const SIMDVectorSingle z1 = VectorLerp(r01, r11, ty);
        ValueT out{};
        StoreFilterFloatVec(VectorLerp(z0, z1, tz), out);
        return out;
    }

    template<typename ValueT>
    [[nodiscard]] constexpr f32 ExtractFloatChannel0(const ValueT& v)noexcept{
        if constexpr(requires{ v.x; })
            return static_cast<f32>(v.x);
        else
            return static_cast<f32>(v);
    }

    template<u32 Channel, typename ValueT>
    [[nodiscard]] constexpr auto ExtractGatherChannel(const ValueT& v)noexcept{
        if constexpr(requires{ v.x; }){
            using ScalarT = std::remove_cvref_t<decltype(v.x)>;
            if constexpr(Channel == 0u)
                return v.x;
            else if constexpr(Channel == 1u){
                if constexpr(requires{ v.y; }) return v.y;
                else return ScalarT{};
            }
            else if constexpr(Channel == 2u){
                if constexpr(requires{ v.z; }) return v.z;
                else return ScalarT{};
            }
            else{
                if constexpr(requires{ v.w; }) return v.w;
                else return ScalarT{};
            }
        }
        else{
            if constexpr(Channel == 0u) return v;
            else return ValueT{};
        }
    }

    template<u32 Channel, typename ValueT>
    [[nodiscard]] constexpr auto PackGatherVec4(const ValueT& c01, const ValueT& c11, const ValueT& c10, const ValueT& c00)noexcept{
        const auto s01 = ExtractGatherChannel<Channel>(c01);
        const auto s11 = ExtractGatherChannel<Channel>(c11);
        const auto s10 = ExtractGatherChannel<Channel>(c10);
        const auto s00 = ExtractGatherChannel<Channel>(c00);
        using ScalarT = std::remove_cvref_t<decltype(s00)>;
        if constexpr(std::is_same_v<ValueT, Half4U>)
            return Half4U(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, Float16>)
            return Half4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, u32>)
            return UInt4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i32>)
            return Int4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, u16>)
            return UShort4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i16>)
            return Short4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, u8>)
            return UChar4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i8>)
            return Char4(s01, s11, s10, s00);
        else
            return Float4(static_cast<f32>(s01), static_cast<f32>(s11), static_cast<f32>(s10), static_cast<f32>(s00));
    }

    template<typename CoordElemT>
    [[nodiscard]] constexpr u32 ClampCoordToU32(const CoordElemT v)noexcept{
        if constexpr(std::is_signed_v<CoordElemT>)
            return v <= CoordElemT{ 0 } ? 0u : static_cast<u32>(v);
        else
            return static_cast<u32>(v);
    }

    [[nodiscard]] constexpr u32 ComputeDefaultSlicePitchTexels(const u32 width, const u32 height, const u32 rowPitchTexels, const u32 slicePitchTexels)noexcept{
        if(slicePitchTexels != 0u)
            return slicePitchTexels;
        const u64 effectiveRowPitch = static_cast<u64>(rowPitchTexels != 0u ? rowPitchTexels : width);
        const u64 required = effectiveRowPitch * static_cast<u64>(height);
        if(required > static_cast<u64>(Limit<u32>::s_Max))
            return 0u;
        return static_cast<u32>(required);
    }

    template<typename ValueT, typename TexT, typename SampleMipFn>
    [[nodiscard]] inline ValueT SampleMipFiltered(
        const TexT& tex,
        const GpuCpuSampler& sampler,
        const f32 lod,
        SampleMipFn&& sampleSingleMip
    )noexcept{
        if(!tex.valid())
            return ValueT{};
        const u32 mCount = tex.mipCount();
        if(mCount <= 1u || lod <= 0.0f)
            return sampleSingleMip(tex.mipView(0u));
        const u32 maxMip = mCount - 1u;
        const f32 clampedLod = Min<f32>(lod, static_cast<f32>(maxMip));
        if constexpr(s_IsFloatFilterableTexel<ValueT>){
            if(sampler.mipFilter == GpuCpuFilterMode::Linear){
                const u32 m0 = static_cast<u32>(VectorGetX(VectorFloor(VectorReplicate(clampedLod))));
                const u32 m1 = Min<u32>(m0 + 1u, maxMip);
                const f32 frac = clampedLod - static_cast<f32>(m0);
                const ValueT v0 = sampleSingleMip(tex.mipView(m0));
                if(m0 == m1 || frac <= 0.0f)
                    return v0;
                const ValueT v1 = sampleSingleMip(tex.mipView(m1));
                ValueT out{};
                StoreFilterFloatVec(VectorLerp(LoadFilterFloatVec(v0), LoadFilterFloatVec(v1), frac), out);
                return out;
            }
        }
        const u32 nearestMip = Min<u32>(
            static_cast<u32>(VectorGetX(VectorFloor(VectorAdd(VectorReplicate(clampedLod), VectorReplicate(0.5f))))),
            maxMip
        );
        return sampleSingleMip(tex.mipView(nearestMip));
    }

    template<typename GradXT, typename GradYT>
    [[nodiscard]] inline f32 ComputeGradLod2D(const GradXT& ddx, const GradYT& ddy, const u32 width, const u32 height, const f32 mipLodBias)noexcept{
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), 0.0f, 0.0f);
        const SIMDVectorSingle gx = VectorMultiply(VectorSet(static_cast<f32>(ddx.x), static_cast<f32>(ddx.y), 0.0f, 0.0f), dims);
        const SIMDVectorSingle gy = VectorMultiply(VectorSet(static_cast<f32>(ddy.x), static_cast<f32>(ddy.y), 0.0f, 0.0f), dims);
        const SIMDVectorSingle dots = VectorSet(VectorGetX(Vector3Dot(gx, gx)), VectorGetX(Vector3Dot(gy, gy)), 0.0f, 0.0f);
        const SIMDVectorSingle roots = VectorSqrt(dots);
        const f32 rho = VectorGetX(VectorMax(roots, VectorSplatY(roots)));
        return (rho > 0.0f) ? (VectorGetX(VectorLog2(VectorReplicate(rho))) + mipLodBias) : mipLodBias;
    }

    template<typename GradXT, typename GradYT>
    [[nodiscard]] inline f32 ComputeGradLod3D(const GradXT& ddx, const GradYT& ddy, const u32 width, const u32 height, const u32 depth, const f32 mipLodBias)noexcept{
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 0.0f);
        const SIMDVectorSingle gx = VectorMultiply(VectorSet(static_cast<f32>(ddx.x), static_cast<f32>(ddx.y), static_cast<f32>(ddx.z), 0.0f), dims);
        const SIMDVectorSingle gy = VectorMultiply(VectorSet(static_cast<f32>(ddy.x), static_cast<f32>(ddy.y), static_cast<f32>(ddy.z), 0.0f), dims);
        const SIMDVectorSingle dots = VectorSet(VectorGetX(Vector3Dot(gx, gx)), VectorGetX(Vector3Dot(gy, gy)), 0.0f, 0.0f);
        const SIMDVectorSingle roots = VectorSqrt(dots);
        const f32 rho = VectorGetX(VectorMax(roots, VectorSplatY(roots)));
        return (rho > 0.0f) ? (VectorGetX(VectorLog2(VectorReplicate(rho))) + mipLodBias) : mipLodBias;
    }

    template<typename Derived, typename T>
    struct GpuCpuTextureOpsBase{
        using ValueT = std::remove_const_t<T>;


    private:
        [[nodiscard]] constexpr const Derived& self()const noexcept{ return *static_cast<const Derived*>(this); }

        template<typename CoordT>
        [[nodiscard]] constexpr T* resolveTexelPtr(const CoordT& coord)const noexcept{
            if(!self().valid())
                return nullptr;
            const usize idx = self().indexOfCoord(coord);
            return (idx < self().texels.size()) ? (self().texels.data() + idx) : nullptr;
        }

        [[nodiscard]] static T& FallbackTexel()noexcept{
            thread_local ValueT s_Fallback{};
            s_Fallback = ValueT{};
            return s_Fallback;
        }


    public:
        template<typename CoordT>
        [[nodiscard]] T& operator[](const CoordT& coord)const noexcept{
            if(T* const p = resolveTexelPtr(coord))
                return *p;
            return FallbackTexel();
        }

        template<typename CoordT>
        [[nodiscard]] constexpr ValueT load(const CoordT& coord)const noexcept{
            if(T* const p = resolveTexelPtr(coord))
                return *p;
            return ValueT{};
        }

        template<typename CoordT>
        [[nodiscard]] constexpr ValueT loadUniform(const CoordT& coord)const noexcept{
            return load(coord);
        }

        template<typename CoordT, typename AssignT>
        constexpr void store(const CoordT& coord, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
            if(T* const p = resolveTexelPtr(coord))
                *p = static_cast<T>(value);
        }

        template<typename CoordT, typename AssignT>
        constexpr void storeUniform(const CoordT& coord, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
            store(coord, value);
        }

        template<typename CoordT> ValueT atomicAdd(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ::std::atomic_ref<T> ref(*p);
            if constexpr(std::is_integral_v<T>)
                return ref.fetch_add(value);
            else{
                ValueT prev = ref.load();
                while(!ref.compare_exchange_weak(prev, prev + value)){}
                return prev;
            }
        }
        template<typename CoordT> ValueT atomicAnd(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).fetch_and(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicOr(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).fetch_or(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicXor(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).fetch_xor(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicExchange(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            return p ? ::std::atomic_ref<T>(*p).exchange(value) : ValueT{};
        }
        template<typename CoordT> ValueT atomicMin(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ::std::atomic_ref<T> ref(*p);
            ValueT prev = ref.load();
            while(value < prev && !ref.compare_exchange_weak(prev, value)){}
            return prev;
        }
        template<typename CoordT> ValueT atomicMax(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<T> || std::is_same_v<T, f32>)){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ::std::atomic_ref<T> ref(*p);
            ValueT prev = ref.load();
            while(value > prev && !ref.compare_exchange_weak(prev, value)){}
            return prev;
        }
        template<typename CoordT> ValueT atomicCompareExchange(const CoordT& coord, const ValueT compareValue, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            T* const p = resolveTexelPtr(coord);
            if(!p)
                return ValueT{};
            ValueT expected = compareValue;
            ::std::atomic_ref<T>(*p).compare_exchange_strong(expected, value);
            return expected;
        }
    };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

