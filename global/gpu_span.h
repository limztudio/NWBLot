// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type.h"
#include "span.h"
#include "atomic.h"
#include "simplemath.h"
#include "simd/type.h"
#include "simd/convert_load.h"
#include "simd/convert_store.h"
#include "simd/vector_arithmetic.h"
#include "simd/vector_compare.h"
#include "simd/vector_interp.h"
#include "simd/vector_rounding.h"
#include "simd/vector_select.h"

#include <atomic>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuSlotHandle{
    u32 slot = 0xffffffffu;


    constexpr GpuSlotHandle()noexcept = default;
    constexpr GpuSlotHandle(const u32 inSlot)noexcept
        : slot(inSlot)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};


template<typename T>
struct GpuSpan{
    u32 slot = 0xffffffffu;
    u32 count = 0u;
    u32 byteOffset = 0u;


    constexpr GpuSpan()noexcept = default;
    constexpr GpuSpan(const u32 inSlot, const u32 inCount, const u32 inByteOffset = 0u)noexcept
        : slot(inSlot)
        , count(inCount)
        , byteOffset(inByteOffset)
    {}


    [[nodiscard]] constexpr u32 size()const noexcept{ return count; }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return count == 0u; }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};


template<typename T>
struct GpuDualSpan{
    GpuSpan<T> gpu{};
    Span<T> cpu{};


    constexpr GpuDualSpan()noexcept = default;
    constexpr GpuDualSpan(const GpuSpan<T> inGpu, const Span<T> inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}
    constexpr GpuDualSpan(const GpuSpan<T> inGpu, T* const inCpuData, const usize inCpuSize)noexcept
        : gpu(inGpu)
        , cpu(inCpuData, inCpuSize)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuDualSpan(const GpuSpan<T> inGpu, ContainerT& inCpuContainer)noexcept
        : gpu(inGpu)
        , cpu(inCpuContainer.data(), inCpuContainer.size())
    {}


    [[nodiscard]] constexpr u32 size()const noexcept{
        return gpu.valid() ? gpu.count : static_cast<u32>(cpu.size());
    }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return size() == 0u; }
    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.data() != nullptr; }
};


template<typename T>
struct GpuBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuConstant : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTexture2D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuRWTexture2D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTexture3D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuRWTexture3D : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuSampler : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTexture2DArray : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuRWTexture2DArray : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


template<typename T>
struct GpuTextureCube : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuSamplerComparison : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuRawBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuRWRawBuffer : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuAccelStruct : GpuSlotHandle{
    using GpuSlotHandle::GpuSlotHandle;
};


struct GpuDualRawBuffer{
    GpuRWRawBuffer gpu{};
    Span<u8> cpu{};


    constexpr GpuDualRawBuffer()noexcept = default;
    constexpr GpuDualRawBuffer(const GpuRWRawBuffer inGpu, const Span<u8> inCpu)noexcept
        : gpu(inGpu)
        , cpu(inCpu)
    {}
    constexpr GpuDualRawBuffer(const GpuRWRawBuffer inGpu, u8* const inCpuData, const usize inCpuSize)noexcept
        : gpu(inGpu)
        , cpu(inCpuData, inCpuSize)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && requires(ContainerT& c){ Span<u8>(c.data(), c.size()); }
    constexpr GpuDualRawBuffer(const GpuRWRawBuffer inGpu, ContainerT& inCpuContainer)noexcept
        : gpu(inGpu)
        , cpu(inCpuContainer.data(), inCpuContainer.size())
    {}


    [[nodiscard]] constexpr GpuRawBuffer readOnlyGpu()const noexcept{ return GpuRawBuffer(gpu.slot); }
    [[nodiscard]] constexpr Span<const u8> readOnlyCpu()const noexcept{ return Span<const u8>(cpu.data(), cpu.size()); }
    [[nodiscard]] constexpr u32 sizeBytes()const noexcept{ return static_cast<u32>(cpu.size()); }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return cpu.empty() && !gpu.valid(); }
    [[nodiscard]] constexpr b8 validGpu()const noexcept{ return gpu.valid(); }
    [[nodiscard]] constexpr b8 validCpu()const noexcept{ return cpu.data() != nullptr; }
};


struct GpuDualCoherenceState{
    enum State : u8{
        Synced = 0u,
        CpuAhead = 1u,
        GpuAhead = 2u,
    };


private:
    mutable Atomic<u8> m_state{ static_cast<u8>(Synced) };


public:
    constexpr GpuDualCoherenceState()noexcept = default;
    GpuDualCoherenceState(const GpuDualCoherenceState& other)noexcept
        : m_state(other.m_state.load(MemoryOrder::acquire))
    {}
    GpuDualCoherenceState& operator=(const GpuDualCoherenceState& other)noexcept{
        m_state.store(other.m_state.load(MemoryOrder::acquire), MemoryOrder::release);
        return *this;
    }
    GpuDualCoherenceState(GpuDualCoherenceState&& other)noexcept
        : m_state(other.m_state.load(MemoryOrder::acquire))
    {}
    GpuDualCoherenceState& operator=(GpuDualCoherenceState&& other)noexcept{
        m_state.store(other.m_state.load(MemoryOrder::acquire), MemoryOrder::release);
        return *this;
    }


    [[nodiscard]] b8 isSynced()const noexcept{
        return m_state.load(MemoryOrder::acquire) == static_cast<u8>(Synced);
    }
    [[nodiscard]] b8 isCpuAhead()const noexcept{
        return m_state.load(MemoryOrder::acquire) == static_cast<u8>(CpuAhead);
    }
    [[nodiscard]] b8 isGpuAhead()const noexcept{
        return m_state.load(MemoryOrder::acquire) == static_cast<u8>(GpuAhead);
    }
    void markSynced()const noexcept{
        m_state.store(static_cast<u8>(Synced), MemoryOrder::release);
    }
    void markCpuAhead()const noexcept{
        m_state.store(static_cast<u8>(CpuAhead), MemoryOrder::release);
    }
    void markGpuAhead()const noexcept{
        m_state.store(static_cast<u8>(GpuAhead), MemoryOrder::release);
    }
    [[nodiscard]] b8 consumeCpuAheadToSynced()const noexcept{
        u8 expected = static_cast<u8>(CpuAhead);
        return m_state.compare_exchange_strong(expected, static_cast<u8>(Synced), MemoryOrder::acq_rel, MemoryOrder::acquire);
    }
};


namespace __hidden_gpu_span{
    template<typename ValueT>
    inline constexpr b8 s_IsFloatFilterableTexel =
        std::is_same_v<ValueT, f32>
        || std::is_same_v<ValueT, Float2U>
        || std::is_same_v<ValueT, Float3U>
        || std::is_same_v<ValueT, Float4U>
        || std::is_same_v<ValueT, Float4>;

    [[nodiscard]] inline Span<u8> ResolveCpuRawSpan(const Span<u8> s)noexcept{ return s; }
    [[nodiscard]] inline Span<const u8> ResolveCpuRawSpan(const Span<const u8> s)noexcept{ return s; }
    [[nodiscard]] inline Span<u8> ResolveCpuRawSpan(const GpuDualRawBuffer& b)noexcept{ return b.cpu; }
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuDualRawBuffer>)
    [[nodiscard]] inline auto ResolveCpuRawSpan(ContainerT& v)noexcept{
        if constexpr(requires{ v.acquireCpuWrite(false); }){
            auto& cpu = v.acquireCpuWrite(false);
            return Span<u8>(cpu.data(), cpu.size());
        }
        else if constexpr(requires{ v.data(); v.size(); }){
            using ElemT = std::remove_pointer_t<decltype(v.data())>;
            if constexpr(std::is_const_v<ElemT>)
                return Span<const u8>(reinterpret_cast<const u8*>(v.data()), v.size() * sizeof(std::remove_cv_t<ElemT>));
            else
                return Span<u8>(reinterpret_cast<u8*>(v.data()), v.size() * sizeof(std::remove_cv_t<ElemT>));
        }
    }
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<const u8>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuDualRawBuffer>)
    [[nodiscard]] inline Span<const u8> ResolveCpuRawSpan(const ContainerT& v)noexcept{
        if constexpr(requires{ v.acquireCpuRead(); }){
            const auto& cpu = v.acquireCpuRead();
            return Span<const u8>(cpu.data(), cpu.size());
        }
        else if constexpr(requires{ v.data(); v.size(); }){
            using ElemT = std::remove_cv_t<std::remove_pointer_t<decltype(v.data())>>;
            return Span<const u8>(reinterpret_cast<const u8*>(v.data()), v.size() * sizeof(ElemT));
        }
    }

    template<typename ValueT>
    [[nodiscard]] inline ValueT BilinearFilter(const ValueT& c00, const ValueT& c10, const ValueT& c01, const ValueT& c11, const f32 tx, const f32 ty)noexcept{
        const SIMDVectorSingle r0 = VectorLerp(LoadFloat(c00), LoadFloat(c10), tx);
        const SIMDVectorSingle r1 = VectorLerp(LoadFloat(c01), LoadFloat(c11), tx);
        ValueT out{};
        StoreFloat(VectorLerp(r0, r1, ty), out);
        return out;
    }

    template<typename ValueT>
    [[nodiscard]] inline ValueT TrilinearFilter(
        const ValueT& c000, const ValueT& c100, const ValueT& c010, const ValueT& c110,
        const ValueT& c001, const ValueT& c101, const ValueT& c011, const ValueT& c111,
        const f32 tx, const f32 ty, const f32 tz
    )noexcept{
        const SIMDVectorSingle r00 = VectorLerp(LoadFloat(c000), LoadFloat(c100), tx);
        const SIMDVectorSingle r10 = VectorLerp(LoadFloat(c010), LoadFloat(c110), tx);
        const SIMDVectorSingle r01 = VectorLerp(LoadFloat(c001), LoadFloat(c101), tx);
        const SIMDVectorSingle r11 = VectorLerp(LoadFloat(c011), LoadFloat(c111), tx);
        const SIMDVectorSingle z0 = VectorLerp(r00, r10, ty);
        const SIMDVectorSingle z1 = VectorLerp(r01, r11, ty);
        ValueT out{};
        StoreFloat(VectorLerp(z0, z1, tz), out);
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
        if constexpr(std::is_same_v<ScalarT, u32>)
            return UInt4(s01, s11, s10, s00);
        else if constexpr(std::is_same_v<ScalarT, i32>)
            return Int4(s01, s11, s10, s00);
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

    inline void ClampFloorTexelCoords3D(
        const f32 u, const f32 v, const f32 w,
        const u32 width, const u32 height, const u32 depth,
        u32& outX0, u32& outY0, u32& outZ0,
        f32& outTx, f32& outTy, f32& outTz
    )noexcept{
        const SIMDVectorSingle uv = VectorSet(u, v, w, 0.0f);
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 1.0f);
        const SIMDVectorSingle maxIdx = VectorSet(static_cast<f32>(width - 1u), static_cast<f32>(height - 1u), static_cast<f32>(depth - 1u), 0.0f);
        const SIMDVectorSingle normUv = VectorMin(VectorSplatOne(), VectorMax(VectorZero(), uv));
        const SIMDVectorSingle scaled = VectorMultiplyAdd(normUv, dims, VectorReplicate(-0.5f));
        const SIMDVectorSingle clamped = VectorMin(maxIdx, VectorMax(VectorZero(), scaled));
        const SIMDVectorSingle floored = VectorFloor(clamped);
        const SIMDVectorSingle frac = VectorSubtract(clamped, floored);
        Float3U coords{};
        Float3U fracs{};
        StoreFloat(floored, coords);
        StoreFloat(frac, fracs);
        outX0 = static_cast<u32>(coords.x);
        outY0 = static_cast<u32>(coords.y);
        outZ0 = static_cast<u32>(coords.z);
        outTx = fracs.x;
        outTy = fracs.y;
        outTz = fracs.z;
    }

    inline void ClampNearestTexelCoords3D(
        const f32 u, const f32 v, const f32 w,
        const u32 width, const u32 height, const u32 depth,
        u32& outX0, u32& outY0, u32& outZ0
    )noexcept{
        const SIMDVectorSingle uv = VectorSet(u, v, w, 0.0f);
        const SIMDVectorSingle dims = VectorSet(static_cast<f32>(width), static_cast<f32>(height), static_cast<f32>(depth), 1.0f);
        const SIMDVectorSingle maxIdx = VectorSet(static_cast<f32>(width - 1u), static_cast<f32>(height - 1u), static_cast<f32>(depth - 1u), 0.0f);
        const SIMDVectorSingle normUv = VectorMin(VectorSplatOne(), VectorMax(VectorZero(), uv));
        const SIMDVectorSingle floored = VectorFloor(VectorMultiply(normUv, dims));
        const SIMDVectorSingle clamped = VectorMin(maxIdx, VectorMax(VectorZero(), floored));
        Float3U coords{};
        StoreFloat(clamped, coords);
        outX0 = static_cast<u32>(coords.x);
        outY0 = static_cast<u32>(coords.y);
        outZ0 = static_cast<u32>(coords.z);
    }

    template<typename Derived, typename T>
    struct GpuCpuTextureOpsBase{
        using ValueT = std::remove_const_t<T>;


    private:
        [[nodiscard]] constexpr const Derived& self()const noexcept{ return *static_cast<const Derived*>(this); }


    public:
        template<typename CoordT>
        [[nodiscard]] constexpr T& operator[](const CoordT& coord)const noexcept{
            return self().texels[self().indexOfCoord(coord)];
        }

        template<typename CoordT>
        [[nodiscard]] constexpr ValueT load(const CoordT& coord)const noexcept{
            return self().texels[self().indexOfCoord(coord)];
        }

        template<typename CoordT>
        [[nodiscard]] constexpr ValueT loadUniform(const CoordT& coord)const noexcept{
            return load(coord);
        }

        template<typename CoordT, typename AssignT>
        constexpr void store(const CoordT& coord, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
            self().texels[self().indexOfCoord(coord)] = static_cast<T>(value);
        }

        template<typename CoordT, typename AssignT>
        constexpr void storeUniform(const CoordT& coord, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
            store(coord, value);
        }

        template<typename CoordT> ValueT atomicAdd(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){ return ::std::atomic_ref<T>(self().texels[self().indexOfCoord(coord)]).fetch_add(value); }
        template<typename CoordT> ValueT atomicAnd(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){ return ::std::atomic_ref<T>(self().texels[self().indexOfCoord(coord)]).fetch_and(value); }
        template<typename CoordT> ValueT atomicOr(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){ return ::std::atomic_ref<T>(self().texels[self().indexOfCoord(coord)]).fetch_or(value); }
        template<typename CoordT> ValueT atomicXor(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){ return ::std::atomic_ref<T>(self().texels[self().indexOfCoord(coord)]).fetch_xor(value); }
        template<typename CoordT> ValueT atomicExchange(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){ return ::std::atomic_ref<T>(self().texels[self().indexOfCoord(coord)]).exchange(value); }
        template<typename CoordT> ValueT atomicMin(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            ::std::atomic_ref<T> ref(self().texels[self().indexOfCoord(coord)]);
            ValueT prev = ref.load();
            while(value < prev && !ref.compare_exchange_weak(prev, value)){}
            return prev;
        }
        template<typename CoordT> ValueT atomicMax(const CoordT& coord, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            ::std::atomic_ref<T> ref(self().texels[self().indexOfCoord(coord)]);
            ValueT prev = ref.load();
            while(value > prev && !ref.compare_exchange_weak(prev, value)){}
            return prev;
        }
        template<typename CoordT> ValueT atomicCompareExchange(const CoordT& coord, const ValueT compareValue, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<T>){
            ValueT expected = compareValue;
            ::std::atomic_ref<T>(self().texels[self().indexOfCoord(coord)]).compare_exchange_strong(expected, value);
            return expected;
        }
    };
}


template<typename T>
struct GpuCpuTexture2D : __hidden_gpu_span::GpuCpuTextureOpsBase<GpuCpuTexture2D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 rowPitchTexels = 0u;


    constexpr GpuCpuTexture2D()noexcept = default;
    constexpr GpuCpuTexture2D(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inTexels)
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    constexpr GpuCpuTexture2D(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inData, static_cast<usize>(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth) * static_cast<usize>(inHeight))
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2D(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inRowPitchTexels = 0u)noexcept
        : texels(inContainer.data(), inContainer.size())
        , width(inWidth)
        , height(inHeight)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2D(const GpuCpuTexture2D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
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
    [[nodiscard]] constexpr UInt2U getDimensions()const noexcept{
        return UInt2U(width, height);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        return static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels) + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sample(const GpuSampler&, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        u32 x0 = 0u;
        u32 y0 = 0u;
        u32 zUnused = 0u;
        if constexpr(__hidden_gpu_span::s_IsFloatFilterableTexel<ValueT>){
            f32 tx = 0.0f;
            f32 ty = 0.0f;
            f32 tzUnused = 0.0f;
            __hidden_gpu_span::ClampFloorTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
            const u32 x1 = (x0 + 1u < width) ? (x0 + 1u) : x0;
            const u32 y1 = (y0 + 1u < height) ? (y0 + 1u) : y0;
            return __hidden_gpu_span::BilinearFilter(texels[indexOf(x0, y0)], texels[indexOf(x1, y0)], texels[indexOf(x0, y1)], texels[indexOf(x1, y1)], tx, ty);
        }
        else{
            __hidden_gpu_span::ClampNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused);
            return texels[indexOf(x0, y0)];
        }
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleUniform(const GpuSampler& sampler, const UvT& uv)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevel(const GpuSampler& sampler, const UvT& uv, const f32)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuSampler& sampler, const UvT& uv, const f32)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuSampler& sampler, const UvT& uv, const GradXT&, const GradYT&)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGradUniform(const GpuSampler& sampler, const UvT& uv, const GradXT& dx, const GradYT& dy)const noexcept{
        return sampleGrad(sampler, uv, dx, dy);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBias(const GpuSampler& sampler, const UvT& uv, const f32)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBiasUniform(const GpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleBias(sampler, uv, bias);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuSamplerComparison&, const UvT& uv, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        u32 x0 = 0u;
        u32 y0 = 0u;
        u32 zUnused = 0u;
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        __hidden_gpu_span::ClampFloorTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        const u32 x1 = (x0 + 1u < width) ? (x0 + 1u) : x0;
        const u32 y1 = (y0 + 1u < height) ? (y0 + 1u) : y0;
        const SIMDVectorSingle samples = VectorSet(
            __hidden_gpu_span::ExtractFloatChannel0(texels[indexOf(x0, y0)]),
            __hidden_gpu_span::ExtractFloatChannel0(texels[indexOf(x1, y0)]),
            __hidden_gpu_span::ExtractFloatChannel0(texels[indexOf(x0, y1)]),
            __hidden_gpu_span::ExtractFloatChannel0(texels[indexOf(x1, y1)])
        );
        const SIMDVectorSingle passBits = VectorSelect(VectorZero(), VectorSplatOne(), VectorLessOrEqual(VectorReplicate(cmpValue), samples));
        Float4U taps{};
        StoreFloat(passBits, taps);
        return __hidden_gpu_span::BilinearFilter(taps.x, taps.y, taps.z, taps.w, tx, ty);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        return sampleCmpLevelZero(sampler, uv, cmpValue);
    }

    template<u32 Channel, typename UvT>
    [[nodiscard]] auto gatherChannel(const GpuSampler&, const UvT& uv)const noexcept{
        if(!valid())
            return __hidden_gpu_span::PackGatherVec4<Channel>(ValueT{}, ValueT{}, ValueT{}, ValueT{});
        u32 x0 = 0u;
        u32 y0 = 0u;
        u32 zUnused = 0u;
        f32 tx = 0.0f;
        f32 ty = 0.0f;
        f32 tzUnused = 0.0f;
        __hidden_gpu_span::ClampFloorTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), 0.0f, width, height, 1u, x0, y0, zUnused, tx, ty, tzUnused);
        const u32 x1 = (x0 + 1u < width) ? (x0 + 1u) : x0;
        const u32 y1 = (y0 + 1u < height) ? (y0 + 1u) : y0;
        return __hidden_gpu_span::PackGatherVec4<Channel>(texels[indexOf(x0, y1)], texels[indexOf(x1, y1)], texels[indexOf(x1, y0)], texels[indexOf(x0, y0)]);
    }

    template<typename UvT> [[nodiscard]] auto gatherRed(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<0u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherRedUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<0u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreen(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<1u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreenUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<1u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlue(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<2u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlueUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<2u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlpha(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<3u>(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlphaUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherChannel<3u>(s, uv); }
};


template<typename T>
struct GpuCpuTexture3D : __hidden_gpu_span::GpuCpuTextureOpsBase<GpuCpuTexture3D<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 depth = 0u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;


    constexpr GpuCpuTexture3D()noexcept = default;
    constexpr GpuCpuTexture3D(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u)noexcept
        : texels(inTexels)
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture3D(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u)noexcept
        : texels(inData, static_cast<usize>(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inDepth))
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture3D<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture3D(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inDepth, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u)noexcept
        : texels(inContainer.data(), inContainer.size())
        , width(inWidth)
        , height(inHeight)
        , depth(inDepth)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture3D(const GpuCpuTexture3D<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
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
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, depth);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y, const u32 z)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        const u32 cz = (depth > 0u && z < depth) ? z : (depth > 0u ? depth - 1u : 0u);
        return static_cast<usize>(cz) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y), __hidden_gpu_span::ClampCoordToU32(coord.z));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevel(const GpuSampler&, const UvT& uv, const f32)const noexcept{
        if(!valid())
            return ValueT{};
        u32 x0 = 0u;
        u32 y0 = 0u;
        u32 z0 = 0u;
        if constexpr(__hidden_gpu_span::s_IsFloatFilterableTexel<ValueT>){
            f32 tx = 0.0f;
            f32 ty = 0.0f;
            f32 tz = 0.0f;
            __hidden_gpu_span::ClampFloorTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0, tx, ty, tz);
            const u32 x1 = (x0 + 1u < width) ? (x0 + 1u) : x0;
            const u32 y1 = (y0 + 1u < height) ? (y0 + 1u) : y0;
            const u32 z1 = (z0 + 1u < depth) ? (z0 + 1u) : z0;
            return __hidden_gpu_span::TrilinearFilter(
                texels[indexOf(x0, y0, z0)], texels[indexOf(x1, y0, z0)], texels[indexOf(x0, y1, z0)], texels[indexOf(x1, y1, z0)],
                texels[indexOf(x0, y0, z1)], texels[indexOf(x1, y0, z1)], texels[indexOf(x0, y1, z1)], texels[indexOf(x1, y1, z1)],
                tx, ty, tz
            );
        }
        else{
            __hidden_gpu_span::ClampNearestTexelCoords3D(static_cast<f32>(uv.x), static_cast<f32>(uv.y), static_cast<f32>(uv.z), width, height, depth, x0, y0, z0);
            return texels[indexOf(x0, y0, z0)];
        }
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuSampler& sampler, const UvT& uv, const f32 level)const noexcept{
        return sampleLevel(sampler, uv, level);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuSampler& sampler, const UvT& uv, const GradXT&, const GradYT&)const noexcept{
        return sampleLevel(sampler, uv, 0.0f);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGradUniform(const GpuSampler& sampler, const UvT& uv, const GradXT& dx, const GradYT& dy)const noexcept{
        return sampleGrad(sampler, uv, dx, dy);
    }
};


template<typename T>
struct GpuCpuTexture2DArray : __hidden_gpu_span::GpuCpuTextureOpsBase<GpuCpuTexture2DArray<T>, T>{
    using ValueT = std::remove_const_t<T>;

    Span<T> texels{};
    u32 width = 0u;
    u32 height = 0u;
    u32 arraySize = 0u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;


    constexpr GpuCpuTexture2DArray()noexcept = default;
    constexpr GpuCpuTexture2DArray(const Span<T> inTexels, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u)noexcept
        : texels(inTexels)
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    constexpr GpuCpuTexture2DArray(T* const inData, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u)noexcept
        : texels(inData, static_cast<usize>(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels)) * static_cast<usize>(inArraySize))
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && (!std::is_same_v<std::remove_cvref_t<ContainerT>, GpuCpuTexture2DArray<ValueT>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    constexpr GpuCpuTexture2DArray(ContainerT& inContainer, const u32 inWidth, const u32 inHeight, const u32 inArraySize, const u32 inRowPitchTexels = 0u, const u32 inSlicePitchTexels = 0u)noexcept
        : texels(inContainer.data(), inContainer.size())
        , width(inWidth)
        , height(inHeight)
        , arraySize(inArraySize)
        , rowPitchTexels(inRowPitchTexels != 0u ? inRowPitchTexels : inWidth)
        , slicePitchTexels(__hidden_gpu_span::ComputeDefaultSlicePitchTexels(inWidth, inHeight, inRowPitchTexels, inSlicePitchTexels))
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuTexture2DArray(const GpuCpuTexture2DArray<U>& mutableTex)noexcept
        : texels(mutableTex.texels.data(), mutableTex.texels.size())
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
    [[nodiscard]] constexpr UInt3U getDimensions()const noexcept{
        return UInt3U(width, height, arraySize);
    }
    [[nodiscard]] constexpr usize indexOf(const u32 x, const u32 y, const u32 slice)const noexcept{
        const u32 cx = (width > 0u && x < width) ? x : (width > 0u ? width - 1u : 0u);
        const u32 cy = (height > 0u && y < height) ? y : (height > 0u ? height - 1u : 0u);
        const u32 cs = (arraySize > 0u && slice < arraySize) ? slice : (arraySize > 0u ? arraySize - 1u : 0u);
        return static_cast<usize>(cs) * static_cast<usize>(slicePitchTexels)
            + static_cast<usize>(cy) * static_cast<usize>(rowPitchTexels)
            + static_cast<usize>(cx);
    }
    template<typename CoordT>
    [[nodiscard]] constexpr usize indexOfCoord(const CoordT& coord)const noexcept{
        return indexOf(__hidden_gpu_span::ClampCoordToU32(coord.x), __hidden_gpu_span::ClampCoordToU32(coord.y), __hidden_gpu_span::ClampCoordToU32(coord.z));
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
        const f32 maxS = static_cast<f32>(arraySize - 1u);
        return static_cast<u32>(Floor(Clamp(z + 0.5f, 0.0f, maxS)));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sample(const GpuSampler& sampler, const UvT& uv)const noexcept{
        if(!valid())
            return ValueT{};
        return sliceView(clampSliceIndex(static_cast<f32>(uv.z))).sample(sampler, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y)));
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleUniform(const GpuSampler& sampler, const UvT& uv)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevel(const GpuSampler& sampler, const UvT& uv, const f32)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleLevelUniform(const GpuSampler& sampler, const UvT& uv, const f32)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGrad(const GpuSampler& sampler, const UvT& uv, const GradXT&, const GradYT&)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT, typename GradXT, typename GradYT>
    [[nodiscard]] ValueT sampleGradUniform(const GpuSampler& sampler, const UvT& uv, const GradXT& dx, const GradYT& dy)const noexcept{
        return sampleGrad(sampler, uv, dx, dy);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBias(const GpuSampler& sampler, const UvT& uv, const f32)const noexcept{
        return sample(sampler, uv);
    }

    template<typename UvT>
    [[nodiscard]] ValueT sampleBiasUniform(const GpuSampler& sampler, const UvT& uv, const f32 bias)const noexcept{
        return sampleBias(sampler, uv, bias);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZero(const GpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        if(!valid())
            return 0.0f;
        return sliceView(clampSliceIndex(static_cast<f32>(uv.z))).sampleCmpLevelZero(sampler, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y)), cmpValue);
    }

    template<typename UvT>
    [[nodiscard]] f32 sampleCmpLevelZeroUniform(const GpuSamplerComparison& sampler, const UvT& uv, const f32 cmpValue)const noexcept{
        return sampleCmpLevelZero(sampler, uv, cmpValue);
    }

    template<typename UvT> [[nodiscard]] auto gatherRed(const GpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherRed(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<0u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherRedUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherRed(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherGreen(const GpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherGreen(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<1u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherGreenUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherGreen(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherBlue(const GpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherBlue(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<2u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherBlueUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherBlue(s, uv); }
    template<typename UvT> [[nodiscard]] auto gatherAlpha(const GpuSampler& s, const UvT& uv)const noexcept{ return valid() ? sliceView(clampSliceIndex(static_cast<f32>(uv.z))).gatherAlpha(s, Float2U(static_cast<f32>(uv.x), static_cast<f32>(uv.y))) : __hidden_gpu_span::PackGatherVec4<3u>(ValueT{}, ValueT{}, ValueT{}, ValueT{}); }
    template<typename UvT> [[nodiscard]] auto gatherAlphaUniform(const GpuSampler& s, const UvT& uv)const noexcept{ return gatherAlpha(s, uv); }
};


static_assert(sizeof(GpuCpuTexture2D<u32>) == 32u);
static_assert(sizeof(GpuCpuTexture3D<u32>) == 40u);
static_assert(sizeof(GpuCpuTexture2DArray<u32>) == 40u);


template<typename T>
[[nodiscard]] constexpr b8 IsGpuUintTextureElement()noexcept{
    using BaseT = std::remove_cv_t<T>;
    if constexpr(std::is_same_v<BaseT, u32>)
        return true;
    else if constexpr(requires(const BaseT& v){ v.x; })
        return std::is_same_v<std::remove_cv_t<decltype(BaseT::x)>, u32>;
    else
        return false;
}


template<typename T>
[[nodiscard]] constexpr b8 IsGpuAccelStructHandle()noexcept{
    return std::is_same_v<std::remove_cv_t<T>, GpuAccelStruct>;
}


namespace GpuResourceKind{
    enum Enum : u8{
        Buffer,
        ConstantBuffer,
        Texture2D,
        RWTexture2D,
        Texture3D,
        RWTexture3D,
        Sampler,
        Texture2DArray,
        RWTexture2DArray,
        TextureCube,
        SamplerComparison,
        RawBuffer,
        RWRawBuffer,
        AccelStruct,
    };
};

namespace GpuResourceAccess{
    enum Enum : u8{
        Read,
        Write,
        ReadWrite,
    };
};

struct GpuResourceBinding{
    u32 slot = 0xffffffffu;
    GpuResourceKind::Enum kind = GpuResourceKind::Buffer;
    GpuResourceAccess::Enum access = GpuResourceAccess::Read;
};

template<usize N>
struct GpuResourceBindings{
    static constexpr usize s_Count = N;
    GpuResourceBinding entries[N > 0u ? N : 1u]{};


    [[nodiscard]] constexpr usize size()const noexcept{ return N; }
    [[nodiscard]] constexpr const GpuResourceBinding* data()const noexcept{ return entries; }
    [[nodiscard]] constexpr GpuResourceBinding* data()noexcept{ return entries; }
    [[nodiscard]] constexpr const GpuResourceBinding* begin()const noexcept{ return entries; }
    [[nodiscard]] constexpr const GpuResourceBinding* end()const noexcept{ return entries + N; }
    [[nodiscard]] constexpr const GpuResourceBinding& operator[](const usize idx)const noexcept{ return entries[idx]; }
    [[nodiscard]] constexpr GpuResourceBinding& operator[](const usize idx)noexcept{ return entries[idx]; }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

