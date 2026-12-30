// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/dual_resources.h>
#include <global/atomic.h>
#include <global/bit.h>
#include <global/span.h>
#include <global/assert.h>
#include <global/simd/type.h>

#include <concepts>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuSpanDetail{
    [[nodiscard]] inline Span<u8> ResolveCpuRawSpan(const Span<u8> s)noexcept{ return s; }
    [[nodiscard]] inline Span<const u8> ResolveCpuRawSpan(const Span<const u8> s)noexcept{ return s; }
    [[nodiscard]] inline Span<const u8> ResolveCpuRawSpan(const GpuDualRawBuffer& b){ return b.acquireCpuRead(); }
    [[nodiscard]] inline Span<u8> ResolveCpuRawSpan(GpuDualRawBuffer& b){ return b.acquireCpuWrite(false); }
    template<typename ContainerT>
    requires (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<u8>>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<const u8>>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, GpuDualRawBuffer>)
    [[nodiscard]] inline auto ResolveCpuRawSpan(ContainerT& v)noexcept{
        if constexpr(requires{ v.acquireCpuWrite(false); }){
            auto& cpu = v.acquireCpuWrite(false);
            return Span<u8>(cpu.data(), cpu.size());
        }
        else if constexpr(requires{ v.data(); v.size(); }){
            using ElemT = RemovePointer_T<decltype(v.data())>;
            if constexpr(IsConst_V<ElemT>)
                return Span<const u8>(reinterpret_cast<const u8*>(v.data()), v.size() * sizeof(RemoveCV_T<ElemT>));
            else
                return Span<u8>(reinterpret_cast<u8*>(v.data()), v.size() * sizeof(RemoveCV_T<ElemT>));
        }
        else if constexpr(requires{ v.data.data(); v.data.size(); }){
            using ElemT = RemovePointer_T<decltype(v.data.data())>;
            return Span<ElemT>(v.data.data(), v.data.size());
        }
    }
    template<typename ContainerT>
    requires (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<u8>>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<const u8>>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, GpuDualRawBuffer>)
    [[nodiscard]] inline auto ResolveCpuRawSpan(const ContainerT& v)noexcept{
        if constexpr(requires{ v.acquireCpuRead(); }){
            const auto& cpu = v.acquireCpuRead();
            return Span<const u8>(cpu.data(), cpu.size());
        }
        else if constexpr(requires{ v.data(); v.size(); }){
            using ElemT = RemoveCV_T<RemovePointer_T<decltype(v.data())>>;
            return Span<const u8>(reinterpret_cast<const u8*>(v.data()), v.size() * sizeof(ElemT));
        }
        else if constexpr(requires{ v.data.data(); v.data.size(); }){
            using ElemT = RemovePointer_T<decltype(v.data.data())>;
            return Span<ElemT>(v.data.data(), v.data.size());
        }
    }
};


template<typename T>
struct GpuCpuConstant{
    const T* value = nullptr;


    constexpr GpuCpuConstant()noexcept = default;
    constexpr GpuCpuConstant(const T& inVal)noexcept
        : value(&inVal)
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return value != nullptr; }
    [[nodiscard]] constexpr T load()const noexcept{ return value ? *value : T{}; }
    [[nodiscard]] constexpr T loadUniform()const noexcept{ return load(); }
};


struct GpuCpuRawBuffer{
    Span<const u8> data{};


    constexpr GpuCpuRawBuffer()noexcept = default;
    constexpr GpuCpuRawBuffer(const Span<const u8> inData)noexcept
        : data(inData)
    {}
    template<typename ContainerT>
    requires (!IsSame_V<RemoveCVRef_T<ContainerT>, GpuCpuRawBuffer>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<const u8>>)
        && requires(const ContainerT& c){ GpuSpanDetail::ResolveCpuRawSpan(c); }
    constexpr GpuCpuRawBuffer(const ContainerT& c)noexcept
        : data(GpuSpanDetail::ResolveCpuRawSpan(c))
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return data.data() != nullptr; }
    [[nodiscard]] constexpr u32 sizeBytes()const noexcept{ return static_cast<u32>(data.size()); }

    template<typename ElemT>
    [[nodiscard]] ElemT load(const u32 byteOffset)const noexcept{
        ElemT v{};
        if(data.data() != nullptr && static_cast<usize>(byteOffset) + sizeof(ElemT) <= data.size())
            FOUNDATION_MEMCPY(&v, sizeof(v), data.data() + byteOffset, sizeof(ElemT));
        return v;
    }
    template<typename ElemT>
    [[nodiscard]] ElemT loadUniform(const u32 byteOffset)const noexcept{ return load<ElemT>(byteOffset); }
    [[nodiscard]] u32 loadU32(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] u32 loadU32Uniform(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2(const u32 byteOffset)const noexcept{ return load<UInt2U>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2Uniform(const u32 byteOffset)const noexcept{ return loadU32x2(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3(const u32 byteOffset)const noexcept{ return load<UInt3U>(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3Uniform(const u32 byteOffset)const noexcept{ return loadU32x3(byteOffset); }
    [[nodiscard]] UInt4 loadU32x4(const u32 byteOffset)const noexcept{
        const UInt4U u = load<UInt4U>(byteOffset);
        return UInt4(u.x, u.y, u.z, u.w);
    }
    [[nodiscard]] UInt4 loadU32x4Uniform(const u32 byteOffset)const noexcept{ return loadU32x4(byteOffset); }
};


struct GpuCpuRWRawBuffer{
    Span<u8> data{};
    bool isParallel = false;


    constexpr GpuCpuRWRawBuffer()noexcept = default;
    constexpr GpuCpuRWRawBuffer(const Span<u8> inData, const bool inParallel = false)noexcept
        : data(inData)
        , isParallel(inParallel)
    {}
    template<typename ContainerT>
    requires (!IsSame_V<RemoveCVRef_T<ContainerT>, GpuCpuRWRawBuffer>)
        && (!IsSame_V<RemoveCVRef_T<ContainerT>, Span<u8>>)
        && requires(ContainerT& c){
            { GpuSpanDetail::ResolveCpuRawSpan(c) } -> std::convertible_to<Span<u8>>;
        }
    constexpr GpuCpuRWRawBuffer(ContainerT& c, const bool inParallel = false)noexcept
        : data(GpuSpanDetail::ResolveCpuRawSpan(c))
        , isParallel(inParallel)
    {}


    [[nodiscard]] constexpr operator GpuCpuRawBuffer()const noexcept{
        return GpuCpuRawBuffer(Span<const u8>(data.data(), data.size()));
    }
    [[nodiscard]] constexpr b8 valid()const noexcept{ return data.data() != nullptr; }
    [[nodiscard]] constexpr u32 sizeBytes()const noexcept{ return static_cast<u32>(data.size()); }

    template<typename ElemT>
    [[nodiscard]] ElemT load(const u32 byteOffset)const noexcept{
        ElemT v{};
        if(data.data() != nullptr && static_cast<usize>(byteOffset) + sizeof(ElemT) <= data.size())
            FOUNDATION_MEMCPY(&v, sizeof(v), data.data() + byteOffset, sizeof(ElemT));
        return v;
    }
    template<typename ElemT> [[nodiscard]] ElemT loadUniform(const u32 byteOffset)const noexcept{ return load<ElemT>(byteOffset); }
    [[nodiscard]] u32 loadU32(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] u32 loadU32Uniform(const u32 byteOffset)const noexcept{ return load<u32>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2(const u32 byteOffset)const noexcept{ return load<UInt2U>(byteOffset); }
    [[nodiscard]] UInt2U loadU32x2Uniform(const u32 byteOffset)const noexcept{ return loadU32x2(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3(const u32 byteOffset)const noexcept{ return load<UInt3U>(byteOffset); }
    [[nodiscard]] UInt3U loadU32x3Uniform(const u32 byteOffset)const noexcept{ return loadU32x3(byteOffset); }
    [[nodiscard]] UInt4 loadU32x4(const u32 byteOffset)const noexcept{
        const UInt4U u = load<UInt4U>(byteOffset);
        return UInt4(u.x, u.y, u.z, u.w);
    }
    [[nodiscard]] UInt4 loadU32x4Uniform(const u32 byteOffset)const noexcept{ return loadU32x4(byteOffset); }

    template<typename ElemT>
    void store(const u32 byteOffset, const ElemT& v)const noexcept{
        if(data.data() != nullptr && static_cast<usize>(byteOffset) + sizeof(ElemT) <= data.size())
            FOUNDATION_MEMCPY(data.data() + byteOffset, data.size() - byteOffset, &v, sizeof(ElemT));
    }
    template<typename ElemT> void storeUniform(const u32 byteOffset, const ElemT& v)const noexcept{ store<ElemT>(byteOffset, v); }
    void storeU32(const u32 byteOffset, const u32 v)const noexcept{ store<u32>(byteOffset, v); }
    void storeU32Uniform(const u32 byteOffset, const u32 v)const noexcept{ storeU32(byteOffset, v); }
    void storeU32x2(const u32 byteOffset, const UInt2U& v)const noexcept{ store<UInt2U>(byteOffset, v); }
    void storeU32x2Uniform(const u32 byteOffset, const UInt2U& v)const noexcept{ storeU32x2(byteOffset, v); }
    void storeU32x3(const u32 byteOffset, const UInt3U& v)const noexcept{ store<UInt3U>(byteOffset, v); }
    void storeU32x3Uniform(const u32 byteOffset, const UInt3U& v)const noexcept{ storeU32x3(byteOffset, v); }
    void storeU32x4(const u32 byteOffset, const UInt4& v)const noexcept{
        store<UInt4U>(byteOffset, UInt4U(v.x, v.y, v.z, v.w));
    }
    void storeU32x4Uniform(const u32 byteOffset, const UInt4& v)const noexcept{ storeU32x4(byteOffset, v); }
    void storeU32x4(const u32 byteOffset, const UInt4U& v)const noexcept{ store<UInt4U>(byteOffset, v); }
    void storeU32x4Uniform(const u32 byteOffset, const UInt4U& v)const noexcept{ storeU32x4(byteOffset, v); }

    template<typename WordT>
    [[nodiscard]] u8* alignedBytePtr(const u32 byteOffset)const noexcept{
        constexpr usize s_ReqAlign = (alignof(WordT) > ::AtomicRef<WordT>::required_alignment) ? alignof(WordT) : ::AtomicRef<WordT>::required_alignment;
        if(data.data() == nullptr || static_cast<usize>(byteOffset) + sizeof(WordT) > data.size() || (reinterpret_cast<usize>(data.data() + byteOffset) & (s_ReqAlign - 1u)) != 0u)
            return nullptr;
        return data.data() + byteOffset;
    }

    template<typename WordT, typename ParallelFn, typename SeqFn>
    [[nodiscard]] WordT applyAtomicOp(const u32 byteOffset, ParallelFn&& parallelFn, SeqFn&& seqFn)const noexcept{
        u8* const bytes = alignedBytePtr<WordT>(byteOffset);
        if(!bytes)
            return WordT{};
        if(isParallel)
            return parallelFn(*reinterpret_cast<WordT*>(bytes));
        WordT value{};
        FOUNDATION_MEMCPY(&value, sizeof(value), bytes, sizeof(WordT));
        const WordT prev = value;
        seqFn(value);
        FOUNDATION_MEMCPY(bytes, data.size() - byteOffset, &value, sizeof(WordT));
        return prev;
    }

    u32 atomicAdd(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::AtomicRef<u32>(r).fetch_add(v); }, [&](u32& r){ r += v; }); }
    u32 atomicMin(const u32 off, const u32 v)const noexcept{
        return applyAtomicOp<u32>(
            off,
            [&](u32& r){
                ::AtomicRef<u32> ar(r);
                u32 p = ar.load();
                while(v < p && !ar.compare_exchange_weak(p, v)){}
                return p;
            },
            [&](u32& r){
                if(v < r)
                    r = v;
            });
    }
    u32 atomicMax(const u32 off, const u32 v)const noexcept{
        return applyAtomicOp<u32>(
            off,
            [&](u32& r){
                ::AtomicRef<u32> ar(r);
                u32 p = ar.load();
                while(v > p && !ar.compare_exchange_weak(p, v)){}
                return p;
            },
            [&](u32& r){
                if(v > r)
                    r = v;
            });
    }
    u32 atomicAnd(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::AtomicRef<u32>(r).fetch_and(v); }, [&](u32& r){ r &= v; }); }
    u32 atomicOr(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::AtomicRef<u32>(r).fetch_or(v); }, [&](u32& r){ r |= v; }); }
    u32 atomicXor(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::AtomicRef<u32>(r).fetch_xor(v); }, [&](u32& r){ r ^= v; }); }
    u32 atomicExchange(const u32 off, const u32 v)const noexcept{ return applyAtomicOp<u32>(off, [&](u32& r){ return ::AtomicRef<u32>(r).exchange(v); }, [&](u32& r){ r = v; }); }
    u32 atomicCompareExchange(const u32 off, const u32 cmp, const u32 v)const noexcept{
        return applyAtomicOp<u32>(
            off,
            [&](u32& r){
                u32 e = cmp;
                ::AtomicRef<u32>(r).compare_exchange_strong(e, v);
                return e;
            },
            [&](u32& r){
                if(r == cmp)
                    r = v;
            });
    }

    u64 atomicAdd64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::AtomicRef<u64>(r).fetch_add(v); }, [&](u64& r){ r += v; }); }
    u64 atomicMin64(const u32 off, const u64 v)const noexcept{
        return applyAtomicOp<u64>(
            off,
            [&](u64& r){
                ::AtomicRef<u64> ar(r);
                u64 p = ar.load();
                while(v < p && !ar.compare_exchange_weak(p, v)){}
                return p;
            },
            [&](u64& r){
                if(v < r)
                    r = v;
            });
    }
    u64 atomicMax64(const u32 off, const u64 v)const noexcept{
        return applyAtomicOp<u64>(
            off,
            [&](u64& r){
                ::AtomicRef<u64> ar(r);
                u64 p = ar.load();
                while(v > p && !ar.compare_exchange_weak(p, v)){}
                return p;
            },
            [&](u64& r){
                if(v > r)
                    r = v;
            });
    }
    u64 atomicAnd64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::AtomicRef<u64>(r).fetch_and(v); }, [&](u64& r){ r &= v; }); }
    u64 atomicOr64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::AtomicRef<u64>(r).fetch_or(v); }, [&](u64& r){ r |= v; }); }
    u64 atomicXor64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::AtomicRef<u64>(r).fetch_xor(v); }, [&](u64& r){ r ^= v; }); }
    u64 atomicExchange64(const u32 off, const u64 v)const noexcept{ return applyAtomicOp<u64>(off, [&](u64& r){ return ::AtomicRef<u64>(r).exchange(v); }, [&](u64& r){ r = v; }); }
    u64 atomicCompareExchange64(const u32 off, const u64 cmp, const u64 v)const noexcept{
        return applyAtomicOp<u64>(
            off,
            [&](u64& r){
                u64 e = cmp;
                ::AtomicRef<u64>(r).compare_exchange_strong(e, v);
                return e;
            },
            [&](u64& r){
                if(r == cmp)
                    r = v;
            });
    }

    f32 atomicAddF32(const u32 off, const f32 v)const noexcept{ return applyAtomicOp<f32>(off, [&](f32& r){ ::AtomicRef<f32> ar(r); f32 p = ar.load(); while(!ar.compare_exchange_weak(p, p + v)){} return p; }, [&](f32& r){ r += v; }); }
    f32 atomicMinF32(const u32 off, const f32 v)const noexcept{
        return applyAtomicOp<f32>(
            off,
            [&](f32& r){
                ::AtomicRef<f32> ar(r);
                f32 p = ar.load();
                while(v < p && !ar.compare_exchange_weak(p, v)){}
                return p;
            },
            [&](f32& r){
                if(v < r)
                    r = v;
            });
    }
    f32 atomicMaxF32(const u32 off, const f32 v)const noexcept{
        return applyAtomicOp<f32>(
            off,
            [&](f32& r){
                ::AtomicRef<f32> ar(r);
                f32 p = ar.load();
                while(v > p && !ar.compare_exchange_weak(p, v)){}
                return p;
            },
            [&](f32& r){
                if(v > r)
                    r = v;
            });
    }
    f32 atomicCompareExchangeF32(const u32 off, const f32 cmp, const f32 v)const noexcept{
        return applyAtomicOp<f32>(
            off,
            [&](f32& r){
                f32 e = cmp;
                ::AtomicRef<f32>(r).compare_exchange_strong(e, v);
                return e;
            },
            [&](f32& r){
                if(::BitCast<u32>(r) == ::BitCast<u32>(cmp))
                    r = v;
            });
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

