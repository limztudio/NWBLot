// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/buffer.h>
#include <global/gpu/cpu/mapped_span.h>
#include <global/gpu/cpu/texture_1d.h>
#include <global/gpu/cpu/texture_cube.h>
#include <global/gpu/cpu/ray_query.h>
#include <global/overflow.h>
#include <global/termination.h>

#include <atomic>
#include <cstring>
#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
struct GpuCpuPtr{
    using ValueT = std::remove_const_t<T>;

    u64 address = 0u;
    bool isParallel = false;


    constexpr GpuCpuPtr()noexcept = default;
    explicit constexpr GpuCpuPtr(const u64 deviceAddress, const bool inParallel = false)noexcept
        : address(deviceAddress)
        , isParallel(inParallel)
        , m_origin(deviceAddress)
    {}
    explicit constexpr GpuCpuPtr(const GpuPtr<ValueT> inPtr, const bool inParallel = false)noexcept
        : GpuCpuPtr(inPtr.address, inParallel)
    {}
    template<typename U>
    requires (std::is_same_v<T, U> || (std::is_const_v<T> && std::is_same_v<ValueT, U>))
    constexpr GpuCpuPtr(const GpuCpuPtr<U>& inPtr, const bool inParallel)noexcept
        : address(inPtr.address)
        , isParallel(inParallel)
        , m_origin(inPtr.m_origin)
        , m_hostCount(inPtr.m_hostCount)
    {}
    template<typename P>
    requires (std::is_pointer_v<std::remove_reference_t<P>> && std::is_convertible_v<P, T*>)
    GpuCpuPtr(P&& inPtr, const bool inParallel = false)noexcept
        : address(reinterpret_cast<uintptr_t>(static_cast<T*>(inPtr)))
        , isParallel(inParallel)
        , m_origin(address)
        , m_hostCount(Limit<usize>::s_Max)
    {}
    GpuCpuPtr(const Span<T> inSpan, const bool inParallel = false)noexcept
        : address(inSpan.empty() ? 0u : reinterpret_cast<uintptr_t>(inSpan.data()))
        , isParallel(inParallel)
        , m_origin(address)
        , m_hostCount(inSpan.size())
    {}
    template<typename U, usize N>
    requires (std::is_convertible_v<U(*)[], T(*)[]>)
    GpuCpuPtr(U (&inArray)[N], const bool inParallel = false)noexcept
        : GpuCpuPtr(Span<T>(inArray, N), inParallel)
    {}
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<T>>)
        && requires(ContainerT& c){ Span<T>(c.data(), c.size()); }
    GpuCpuPtr(ContainerT& inContainer, const bool inParallel = false)noexcept
        : GpuCpuPtr(Span<T>(inContainer.data(), inContainer.size()), inParallel)
    {}
    template<typename U>
    requires (std::is_const_v<T> && !std::is_const_v<U> && std::is_same_v<ValueT, U>)
    constexpr GpuCpuPtr(const GpuCpuPtr<U>& mutablePtr)noexcept
        : GpuCpuPtr(mutablePtr, mutablePtr.isParallel)
    {}


    [[nodiscard]] b8 valid()const noexcept{ return rawPointer() != nullptr; }
    [[nodiscard]] constexpr u64 raw()const noexcept{ return address; }
    [[nodiscard]] constexpr GpuCpuPtr<T> rawPtr()const noexcept{ return *this; }
    [[nodiscard]] constexpr GpuCpuPtr<T> byteOffset(const u64 bytes)const noexcept{
        if(!address || bytes > Limit<u64>::s_Max - address)
            return {};
        GpuCpuPtr result = *this;
        result.address += bytes;
        if(m_hostCount){
            if(address != m_origin || bytes % sizeof(ValueT) != 0u || bytes / sizeof(ValueT) >= m_hostCount)
                return {};
            result.m_origin = result.address;
            result.m_hostCount -= static_cast<usize>(bytes / sizeof(ValueT));
        }
        return result;
    }
    [[nodiscard]] constexpr GpuCpuPtr<T> offset(const usize elements)const noexcept{
        return elements <= Limit<u64>::s_Max / sizeof(ValueT) ? byteOffset(elements * sizeof(ValueT)) : GpuCpuPtr{};
    }
    [[nodiscard]] T* rawPointer(usize idx = 0u)const noexcept;
    [[nodiscard]] T& operator[](const usize idx)const noexcept{
        T* const p = rawPointer(idx);
        if(!p)
            TerminateInvariant();
        return *p;
    }
    [[nodiscard]] ValueT load(const usize idx = 0u)const noexcept{
        const T* const p = rawPointer(idx);
        return p ? *p : ValueT{};
    }
    [[nodiscard]] ValueT loadUniform(const usize idx = 0u)const noexcept{ return load(idx); }
    template<typename AssignT>
    void store(const AssignT& value)const noexcept requires (!std::is_const_v<T>){ store(0u, value); }
    template<typename AssignT>
    void store(const usize idx, const AssignT& value)const noexcept requires (!std::is_const_v<T>){
        if(T* const p = rawPointer(idx))
            *p = static_cast<ValueT>(value);
    }
    template<typename AssignT>
    void storeUniform(const AssignT& value)const noexcept requires (!std::is_const_v<T>){ store(value); }
    template<typename AssignT>
    void storeUniform(const usize idx, const AssignT& value)const noexcept requires (!std::is_const_v<T>){ store(idx, value); }

    template<typename ParallelFn, typename SeqFn>
    [[nodiscard]] ValueT applyAtomicOp(const usize idx, ParallelFn&& parallelFn, SeqFn&& seqFn)const noexcept
        requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>))
    {
        ValueT* const p = rawPointer(idx);
        if(!p)
            return ValueT{};
        if((reinterpret_cast<uintptr_t>(p) % ::std::atomic_ref<ValueT>::required_alignment) != 0u)
            TerminateInvariant();
        if(isParallel)
            return parallelFn(*p);
        const ValueT prev = *p;
        seqFn(*p);
        return prev;
    }

    ValueT atomicAdd(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            if constexpr(std::is_integral_v<ValueT>)
                return ar.fetch_add(value);
            else{
                ValueT prev = ar.load();
                while(!ar.compare_exchange_weak(prev, prev + value)){}
                return prev;
            }
        }, [&](ValueT& r){ r += value; });
    }
    ValueT atomicMul(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            ValueT prev = ar.load();
            while(!ar.compare_exchange_weak(prev, static_cast<ValueT>(prev * value))){}
            return prev;
        }, [&](ValueT& r){ r = static_cast<ValueT>(r * value); });
    }
    ValueT atomicMin(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            ValueT prev = ar.load();
            while(value < prev && !ar.compare_exchange_weak(prev, value)){}
            return prev;
        }, [&](ValueT& r){ if(value < r) r = value; });
    }
    ValueT atomicMax(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ::std::atomic_ref<ValueT> ar(r);
            ValueT prev = ar.load();
            while(value > prev && !ar.compare_exchange_weak(prev, value)){}
            return prev;
        }, [&](ValueT& r){ if(value > r) r = value; });
    }
    ValueT atomicAnd(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<ValueT>){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).fetch_and(value); }, [&](ValueT& r){ r &= value; });
    }
    ValueT atomicOr(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<ValueT>){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).fetch_or(value); }, [&](ValueT& r){ r |= value; });
    }
    ValueT atomicXor(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && std::is_integral_v<ValueT>){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).fetch_xor(value); }, [&](ValueT& r){ r ^= value; });
    }
    ValueT atomicExchange(const usize idx, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){ return ::std::atomic_ref<ValueT>(r).exchange(value); }, [&](ValueT& r){ r = value; });
    }
    ValueT atomicCompareExchange(const usize idx, const ValueT compareValue, const ValueT value)const noexcept requires (!std::is_const_v<T> && (std::is_integral_v<ValueT> || std::is_same_v<ValueT, f32>)){
        return applyAtomicOp(idx, [&](ValueT& r){
            ValueT expected = compareValue;
            ::std::atomic_ref<ValueT>(r).compare_exchange_strong(expected, value);
            return expected;
        }, [&](ValueT& r){
            if constexpr(std::is_same_v<ValueT, f32>){
                if(::std::bit_cast<u32>(r) == ::std::bit_cast<u32>(compareValue))
                    r = value;
            }
            else{
                if(r == compareValue)
                    r = value;
            }
        });
    }


private:
    template<typename> friend struct GpuCpuPtr;
    u64 m_origin = 0u;
    usize m_hostCount = 0u;
};


static_assert(sizeof(GpuCpuPtr<u32>) == 32u && alignof(GpuCpuPtr<u32>) == 8u, "GpuCpuPtr<T> ABI mismatch");


template<typename T>
using GpuConstCpuPtr = GpuCpuPtr<const std::remove_const_t<T>>;

template<typename SrcT, typename DstT>
struct GpuCpuMappedPtr{
    using ConvertFn = DstT(*)(const SrcT&, b8)noexcept;

    GpuCpuPtr<const SrcT> source{};
    ConvertFn convert = nullptr;


    [[nodiscard]] b8 valid()const noexcept{ return source.valid() && convert != nullptr; }
    [[nodiscard]] constexpr u64 raw()const noexcept{ return source.raw(); }
    [[nodiscard]] constexpr GpuCpuMappedPtr rawPtr()const noexcept{ return *this; }
    [[nodiscard]] constexpr GpuCpuMappedPtr byteOffset(const u64 bytes)const noexcept{
        return { source.byteOffset(bytes), convert };
    }
    [[nodiscard]] constexpr GpuCpuMappedPtr offset(const usize elements)const noexcept{
        return { source.offset(elements), convert };
    }
    [[nodiscard]] DstT operator[](const usize index)const noexcept{
        const SrcT* const ptr = source.rawPointer(index);
        return (ptr && convert) ? convert(*ptr, source.isParallel) : DstT{};
    }
    [[nodiscard]] DstT load(const usize index = 0u)const noexcept{ return (*this)[index]; }
    [[nodiscard]] DstT loadUniform(const usize index = 0u)const noexcept{ return (*this)[index]; }
};


class GpuCpuBindlessTable final{
public:
    static constexpr usize s_InlineSlots = 64u;


    struct BufferEntry{
        u32 slot = 0xffffffffu;
        b8 isWritable = false;
        const void* typeTag = nullptr;
        usize elemAlign = 1u;
        void* data = nullptr;
        usize byteSize = 0u;
    };

    struct ConstantEntry{
        u32 slot = 0xffffffffu;
        const void* typeTag = nullptr;
        usize valueAlign = 1u;
        const void* data = nullptr;
        usize byteSize = 0u;
    };

    struct TextureEntry{
        u32 slot = 0xffffffffu;
        u8 dimKind = 0u;
        b8 isWritable = false;
        const void* typeTag = nullptr;
        usize elemAlign = 1u;
        void* data = nullptr;
        usize texelCount = 0u;
        usize elemByteSize = 0u;
        const GpuCpuTextureMipLevel* mipLevels = nullptr;
        usize mipCount = 0u;
        u32 width = 0u;
        u32 height = 0u;
        u32 depthOrArray = 0u;
        u32 rowPitchTexels = 0u;
        u32 slicePitchTexels = 0u;
    };

    struct SamplerEntry{
        u32 slot = 0xffffffffu;
        GpuCpuSampler sampler{};
    };

    struct SamplerComparisonEntry{
        u32 slot = 0xffffffffu;
        GpuCpuSamplerComparison sampler{};
    };

    struct AccelStructEntry{
        u32 slot = 0xffffffffu;
        GpuCpuAccelStruct accel{};
    };

    struct DeviceAddressEntry{
        u64 baseAddress = 0u;
        u64 byteSize = 0u;
        b8 isWritable = false;
        const void* typeTag = nullptr;
        void* data = nullptr;
    };


public:
    constexpr GpuCpuBindlessTable()noexcept = default;
    GpuCpuBindlessTable(const GpuCpuBindlessTable&) = delete;
    GpuCpuBindlessTable& operator=(const GpuCpuBindlessTable&) = delete;

    [[nodiscard]] static const GpuCpuBindlessTable*& CurrentStorage()noexcept{
        static thread_local const GpuCpuBindlessTable* s_Current = nullptr;
        return s_Current;
    }

    [[nodiscard]] static const GpuCpuBindlessTable* Current()noexcept{
        return CurrentStorage();
    }

    template<auto Resolver, typename... Args>
    [[nodiscard]] static auto ResolveCurrent(const Args... args)noexcept{
        const GpuCpuBindlessTable* const table = Current();
        using Resource = decltype((table->*Resolver)(args...));
        return table ? (table->*Resolver)(args...) : Resource{};
    }

    void clear()noexcept{
        m_buffers.clear();
        m_rawBuffers.clear();
        m_constants.clear();
        m_textures.clear();
        m_samplers.clear();
        m_samplerComparisons.clear();
        m_accels.clear();
        m_deviceAddresses.clear();
    }

    template<typename T>
    b8 bindBuffer(const u64 slot, const Span<T> span)noexcept{
        using ValueT = std::remove_const_t<T>;
        const auto byteSizeRes = TryMultiply<usize>(span.size(), sizeof(ValueT));
        if(!byteSizeRes.has_value())
            return false;
        BufferEntry* const e = m_buffers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->isWritable = !std::is_const_v<T>;
        e->typeTag = TypeTag<ValueT>();
        e->elemAlign = alignof(ValueT);
        e->data = const_cast<void*>(static_cast<const void*>(span.data()));
        e->byteSize = byteSizeRes.value();
        return true;
    }
    template<typename ContainerT>
    requires (!std::is_same_v<std::remove_cvref_t<ContainerT>, Span<std::remove_pointer_t<decltype(std::declval<ContainerT&>().data())>>>)
        && requires(ContainerT& c){ c.data(); c.size(); }
    b8 bindBuffer(const u64 slot, ContainerT& container)noexcept{
        using ElemT = std::remove_pointer_t<decltype(container.data())>;
        return bindBuffer<ElemT>(slot, Span<ElemT>(container.data(), container.size()));
    }

    b8 bindRawBuffer(const u64 slot, const Span<u8> bytes)noexcept{
        BufferEntry* const e = m_rawBuffers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->isWritable = true;
        e->typeTag = TypeTag<u8>();
        e->elemAlign = 1u;
        e->data = bytes.data();
        e->byteSize = bytes.size();
        return true;
    }
    b8 bindRawBuffer(const u64 slot, const Span<const u8> bytes)noexcept{
        BufferEntry* const e = m_rawBuffers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->isWritable = false;
        e->typeTag = TypeTag<u8>();
        e->elemAlign = 1u;
        e->data = const_cast<u8*>(bytes.data());
        e->byteSize = bytes.size();
        return true;
    }

    template<typename T>
    b8 bindConstant(const u64 slot, const T& value)noexcept{
        using ValueT = std::remove_const_t<T>;
        ConstantEntry* const e = m_constants.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->typeTag = TypeTag<ValueT>();
        e->valueAlign = alignof(ValueT);
        e->data = &value;
        e->byteSize = sizeof(ValueT);
        return true;
    }
    template<typename T>
    b8 bindConstant(const u64, const T&&) = delete;

    template<typename T>
    b8 bindTexture1D(const u64 slot, const GpuCpuTexture1D<T>& tex)noexcept{
        return storeTexture(slot, 1u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, 1u, 1u, tex.width, 0u, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture2D(const u64 slot, const GpuCpuTexture2D<T>& tex)noexcept{
        return storeTexture(slot, 2u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, tex.height, 1u, tex.rowPitchTexels, 0u, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture3D(const u64 slot, const GpuCpuTexture3D<T>& tex)noexcept{
        return storeTexture(slot, 3u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, tex.height, tex.depth, tex.rowPitchTexels, tex.slicePitchTexels, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture2DArray(const u64 slot, const GpuCpuTexture2DArray<T>& tex)noexcept{
        return storeTexture(slot, 4u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.width, tex.height, tex.arraySize, tex.rowPitchTexels, tex.slicePitchTexels, !std::is_const_v<T>, tex.texels);
    }
    template<typename T>
    b8 bindTexture2DMS(const u64 slot, const GpuCpuTexture2DMS<T>& tex)noexcept{
        return storeTexture(slot, 5u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), {}, tex.width, tex.height, tex.sampleCount, tex.rowPitchTexels, 0u, false, tex.texels);
    }
    template<typename T>
    b8 bindTextureCube(const u64 slot, const GpuCpuTextureCube<T>& tex)noexcept{
        return storeTexture(slot, 6u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.faceSize, tex.faceSize, 1u, tex.rowPitchTexels, tex.faceStrideTexels, false, tex.texels);
    }
    template<typename T>
    b8 bindTextureCubeArray(const u64 slot, const GpuCpuTextureCubeArray<T>& tex)noexcept{
        return storeTexture(slot, 7u, sizeof(std::remove_const_t<T>), TypeTag<std::remove_const_t<T>>(), alignof(std::remove_const_t<T>), tex.mipLevels, tex.faceSize, tex.faceSize, tex.cubeCount, tex.rowPitchTexels, tex.faceStrideTexels, false, tex.texels);
    }

    b8 bindSampler(const u64 slot, const GpuCpuSampler& sampler)noexcept{
        SamplerEntry* const e = m_samplers.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->sampler = sampler;
        return true;
    }
    b8 bindSamplerComparison(const u64 slot, const GpuCpuSamplerComparison& sampler)noexcept{
        SamplerComparisonEntry* const e = m_samplerComparisons.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->sampler = sampler;
        return true;
    }
    b8 bindAccelStruct(const u64 slot, const GpuCpuAccelStruct& accel)noexcept{
        AccelStructEntry* const e = m_accels.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->accel = accel;
        return true;
    }

    template<typename T>
    b8 bindBufferDeviceAddress(const u64 gpuAddress, const Span<T> span)noexcept{
        using ValueT = std::remove_const_t<T>;
        if(gpuAddress % alignof(ValueT) != 0u || reinterpret_cast<uintptr_t>(span.data()) % alignof(ValueT) != 0u)
            return false;
        const auto bytes = TryMultiply<u64>(static_cast<u64>(span.size()), sizeof(ValueT));
        return bytes.has_value() && bindDeviceAddress(gpuAddress, bytes.value(), !std::is_const_v<T>, TypeTag<ValueT>(), const_cast<ValueT*>(span.data()));
    }
    b8 bindRawBufferDeviceAddress(const u64 gpuAddress, const Span<u8> bytes)noexcept{
        return bindDeviceAddress(gpuAddress, static_cast<u64>(bytes.size()), true, nullptr, bytes.data());
    }
    b8 bindRawBufferDeviceAddress(const u64 gpuAddress, const Span<const u8> bytes)noexcept{
        return bindDeviceAddress(gpuAddress, static_cast<u64>(bytes.size()), false, nullptr, const_cast<u8*>(bytes.data()));
    }

    template<typename T>
    [[nodiscard]] Span<T> resolveBuffer(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const BufferEntry* const e = m_buffers.findBySlot(slot);
        if(!e || !e->data || (!std::is_const_v<T> && !e->isWritable)
            || e->typeTag != TypeTag<ValueT>()
            || (reinterpret_cast<uintptr_t>(e->data) % alignof(ValueT)) != 0u)
            return Span<T>{};
        const usize count = e->byteSize / sizeof(ValueT);
        if constexpr(std::is_const_v<T>)
            return Span<T>(static_cast<const ValueT*>(e->data), count);
        else
            return Span<T>(static_cast<ValueT*>(e->data), count);
    }

    template<typename T>
    [[nodiscard]] Span<T> resolveSpan(const u64 slot, const u64 count, const u64 byteOffset = 0u)const noexcept{
        return AdhdCpuByteSubspan(resolveBuffer<T>(slot), count, byteOffset);
    }

    template<typename T>
    [[nodiscard]] GpuCpuPtr<T> resolveBufferDeviceAddress(const u64 gpuAddress, const b8 isParallel = false)const noexcept{
        using ValueT = std::remove_const_t<T>;
        if(!gpuAddress || gpuAddress % alignof(ValueT) != 0u)
            return {};
        for(usize i = 0u; i < m_deviceAddresses.count; ++i){
            const DeviceAddressEntry& e = m_deviceAddresses.data()[i];
            if(gpuAddress < e.baseAddress || gpuAddress - e.baseAddress >= e.byteSize)
                continue;
            const u64 rel = gpuAddress - e.baseAddress;
            if((!std::is_const_v<T> && !e.isWritable)
                || (e.typeTag && (e.typeTag != TypeTag<ValueT>() || rel % sizeof(ValueT) != 0u)))
                return {};
            u8* const raw = static_cast<u8*>(e.data) + static_cast<usize>(rel);
            if(reinterpret_cast<uintptr_t>(raw) % alignof(ValueT) != 0u)
                return {};
            const usize count = static_cast<usize>((e.byteSize - rel) / sizeof(ValueT));
            return GpuCpuPtr<T>(Span<T>(reinterpret_cast<T*>(raw), count), isParallel);
        }
        return {};
    }

    [[nodiscard]] GpuCpuRawBuffer resolveRawBuffer(const u64 slot)const noexcept{
        const BufferEntry* const e = m_rawBuffers.findBySlot(slot);
        if(!e || !e->data)
            return GpuCpuRawBuffer{};
        return GpuCpuRawBuffer(Span<const u8>(static_cast<const u8*>(e->data), e->byteSize));
    }

    [[nodiscard]] GpuCpuRWRawBuffer resolveRWRawBuffer(const u64 slot, const bool isParallel = false)const noexcept{
        const BufferEntry* const e = m_rawBuffers.findBySlot(slot);
        if(!e || !e->data || !e->isWritable)
            return GpuCpuRWRawBuffer{};
        return GpuCpuRWRawBuffer(Span<u8>(static_cast<u8*>(e->data), e->byteSize), isParallel);
    }

    template<typename T>
    [[nodiscard]] GpuCpuConstant<T> resolveConstant(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const ConstantEntry* const e = m_constants.findBySlot(slot);
        if(!e || !e->data || e->byteSize < sizeof(ValueT)
            || e->typeTag != TypeTag<ValueT>()
            || (reinterpret_cast<uintptr_t>(e->data) % alignof(ValueT)) != 0u)
            return GpuCpuConstant<T>{};
        return GpuCpuConstant<T>(*static_cast<const ValueT*>(e->data));
    }

    template<typename T>
    [[nodiscard]] GpuCpuTexture1D<T> resolveTexture1D(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 1u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture1D<T>{};
        return GpuCpuTexture1D<T>(MakeTextureSpan<T>(*e), e->width, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture2D<T> resolveTexture2D(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 2u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture2D<T>{};
        return GpuCpuTexture2D<T>(MakeTextureSpan<T>(*e), e->width, e->height, e->rowPitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture3D<T> resolveTexture3D(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 3u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture3D<T>{};
        return GpuCpuTexture3D<T>(MakeTextureSpan<T>(*e), e->width, e->height, e->depthOrArray, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture2DArray<T> resolveTexture2DArray(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 4u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture2DArray<T>{};
        return GpuCpuTexture2DArray<T>(MakeTextureSpan<T>(*e), e->width, e->height, e->depthOrArray, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTexture2DMS<T> resolveTexture2DMS(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 5u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTexture2DMS<T>{};
        return GpuCpuTexture2DMS<T>(MakeTextureSpan<T>(*e), e->width, e->height, e->depthOrArray, e->rowPitchTexels);
    }
    template<typename T>
    [[nodiscard]] GpuCpuTextureCube<T> resolveTextureCube(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 6u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTextureCube<T>{};
        return GpuCpuTextureCube<T>(MakeTextureSpan<T>(*e), e->width, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    template<typename T>
    [[nodiscard]] GpuCpuTextureCubeArray<T> resolveTextureCubeArray(const u64 slot)const noexcept{
        using ValueT = std::remove_const_t<T>;
        const TextureEntry* const e = findTexture(slot, 7u, sizeof(ValueT), TypeTag<ValueT>(), alignof(ValueT), !std::is_const_v<T>);
        if(!e)
            return GpuCpuTextureCubeArray<T>{};
        return GpuCpuTextureCubeArray<T>(MakeTextureSpan<T>(*e), e->width, e->depthOrArray, e->rowPitchTexels, e->slicePitchTexels, Span<const GpuCpuTextureMipLevel>(e->mipLevels, e->mipCount));
    }
    [[nodiscard]] GpuCpuSampler resolveSampler(const u64 slot)const noexcept{
        const SamplerEntry* const e = m_samplers.findBySlot(slot);
        return e ? e->sampler : GpuCpuSampler{};
    }
    [[nodiscard]] GpuCpuSamplerComparison resolveSamplerComparison(const u64 slot)const noexcept{
        const SamplerComparisonEntry* const e = m_samplerComparisons.findBySlot(slot);
        return e ? e->sampler : GpuCpuSamplerComparison{};
    }
    [[nodiscard]] GpuCpuAccelStruct resolveAccelStruct(const u64 slot)const noexcept{
        const AccelStructEntry* const e = m_accels.findBySlot(slot);
        return e ? e->accel : GpuCpuAccelStruct{};
    }


private:
    template<typename EntryT, usize InlineCap = s_InlineSlots>
    struct EntryArray final{
        EntryT inlineEntries[InlineCap]{};
        EntryT* heapEntries = nullptr;
        usize count = 0u;
        usize capacity = InlineCap;

        constexpr EntryArray()noexcept = default;
        ~EntryArray()noexcept{
            delete[] heapEntries;
        }
        EntryArray(const EntryArray&) = delete;
        EntryArray& operator=(const EntryArray&) = delete;

        [[nodiscard]] constexpr const EntryT* data()const noexcept{ return heapEntries ? heapEntries : inlineEntries; }
        [[nodiscard]] constexpr EntryT* data()noexcept{ return heapEntries ? heapEntries : inlineEntries; }
        void clear()noexcept{ count = 0u; }

        [[nodiscard]] EntryT* allocNext()noexcept{
            if(count == capacity){
                if(capacity > Limit<usize>::s_Max / 2u)
                    return nullptr;
                const usize nextCap = capacity * 2u;
                EntryT* const nextHeap = new (std::nothrow) EntryT[nextCap];
                if(!nextHeap)
                    return nullptr;
                const EntryT* const src = data();
                for(usize i = 0u; i < count; ++i)
                    nextHeap[i] = src[i];
                delete[] heapEntries;
                heapEntries = nextHeap;
                capacity = nextCap;
            }
            return &data()[count++];
        }

        [[nodiscard]] EntryT* allocOrFindBySlot(const u64 slot)noexcept{
            const u32 checkedSlot = GpuSlotHandle::CheckedSlot(slot);
            if(checkedSlot == Limit<u32>::s_Max)
                return nullptr;
            EntryT* const arr = data();
            for(usize i = 0u; i < count; ++i){
                if(arr[i].slot == checkedSlot)
                    return &arr[i];
            }
            EntryT* const entry = allocNext();
            if(entry)
                entry->slot = checkedSlot;
            return entry;
        }

        [[nodiscard]] const EntryT* findBySlot(const u64 slot)const noexcept{
            if(slot >= Limit<u32>::s_Max)
                return nullptr;
            const EntryT* const arr = data();
            for(usize i = 0u; i < count; ++i){
                if(arr[i].slot == slot)
                    return &arr[i];
            }
            return nullptr;
        }
    };

    template<typename ValueT>
    [[nodiscard]] static const void* TypeTag()noexcept{
        static constexpr u8 s_Tag = 0u;
        return &s_Tag;
    }

    b8 bindDeviceAddress(const u64 gpuAddress, const u64 byteSize, const b8 isWritable, const void* const typeTag, void* const data)noexcept{
        if(!gpuAddress || !data || !byteSize || byteSize - 1u > Limit<u64>::s_Max - gpuAddress)
            return false;
        DeviceAddressEntry* entry = nullptr;
        for(usize i = 0u; i < m_deviceAddresses.count; ++i){
            DeviceAddressEntry& other = m_deviceAddresses.data()[i];
            if(other.baseAddress == gpuAddress)
                entry = &other;
            else if(other.baseAddress < gpuAddress ? gpuAddress - other.baseAddress < other.byteSize : other.baseAddress - gpuAddress < byteSize)
                return false;
        }
        if(!entry)
            entry = m_deviceAddresses.allocNext();
        if(!entry)
            return false;
        *entry = DeviceAddressEntry{ gpuAddress, byteSize, isWritable, typeTag, data };
        return true;
    }

    template<typename ElemT>
    b8 storeTexture(
        const u64 slot,
        const u8 dimKind,
        const usize elemByteSize,
        const void* const typeTag,
        const usize elemAlign,
        const Span<const GpuCpuTextureMipLevel> mips,
        const u32 width,
        const u32 height,
        const u32 depthOrArray,
        const u32 rowPitchTexels,
        const u32 slicePitchTexels,
        const b8 isWritable,
        const Span<ElemT> texels
    )noexcept{
        TextureEntry* const e = m_textures.allocOrFindBySlot(slot);
        if(!e)
            return false;
        e->dimKind = dimKind;
        e->isWritable = isWritable;
        e->typeTag = typeTag;
        e->elemAlign = elemAlign;
        e->data = const_cast<void*>(static_cast<const void*>(texels.data()));
        e->texelCount = texels.size();
        e->elemByteSize = elemByteSize;
        e->mipLevels = mips.data();
        e->mipCount = mips.size();
        e->width = width;
        e->height = height;
        e->depthOrArray = depthOrArray;
        e->rowPitchTexels = rowPitchTexels;
        e->slicePitchTexels = slicePitchTexels;
        return true;
    }

    [[nodiscard]] const TextureEntry* findTexture(
        const u64 slot,
        const u8 dimKind,
        const usize elemByteSize,
        const void* const typeTag,
        const usize elemAlign,
        const b8 requireWritable
    )const noexcept{
        const TextureEntry* const e = m_textures.findBySlot(slot);
        if(!e || !e->data || e->dimKind != dimKind || e->elemByteSize != elemByteSize
            || e->typeTag != typeTag
            || (reinterpret_cast<uintptr_t>(e->data) % elemAlign) != 0u
            || (requireWritable && !e->isWritable))
            return nullptr;
        return e;
    }

    template<typename T>
    [[nodiscard]] static Span<T> MakeTextureSpan(const TextureEntry& e)noexcept{
        using ValueT = std::remove_const_t<T>;
        if constexpr(std::is_const_v<T>)
            return Span<T>(static_cast<const ValueT*>(e.data), e.texelCount);
        else
            return Span<T>(static_cast<ValueT*>(e.data), e.texelCount);
    }


private:
    EntryArray<BufferEntry> m_buffers{};
    EntryArray<BufferEntry> m_rawBuffers{};
    EntryArray<ConstantEntry> m_constants{};
    EntryArray<TextureEntry> m_textures{};
    EntryArray<SamplerEntry> m_samplers{};
    EntryArray<SamplerComparisonEntry> m_samplerComparisons{};
    EntryArray<AccelStructEntry> m_accels{};
    EntryArray<DeviceAddressEntry, 16u> m_deviceAddresses{};
};


template<typename T>
T* GpuCpuPtr<T>::rawPointer(const usize idx)const noexcept{
    if(!m_origin || address < m_origin || m_origin % alignof(ValueT) != 0u || (address - m_origin) % sizeof(ValueT) != 0u)
        return nullptr;
    const u64 candidate = offset(idx).raw();
    if(!candidate)
        return nullptr;
    const usize index = static_cast<usize>((candidate - m_origin) / sizeof(ValueT));
    if(m_hostCount)
        return reinterpret_cast<T*>(static_cast<uintptr_t>(candidate));
    const auto resolved = GpuCpuBindlessTable::ResolveCurrent<&GpuCpuBindlessTable::resolveBufferDeviceAddress<T>>(m_origin, isParallel);
    return index < resolved.m_hostCount ? reinterpret_cast<T*>(static_cast<uintptr_t>(resolved.m_origin)) + index : nullptr;
}


class GpuCpuBindlessScope final{
public:
    explicit GpuCpuBindlessScope(const GpuCpuBindlessTable* const table)noexcept
        : m_previous(GpuCpuBindlessTable::CurrentStorage())
    {
        GpuCpuBindlessTable::CurrentStorage() = table;
    }
    explicit GpuCpuBindlessScope(const GpuCpuBindlessTable& table)noexcept
        : GpuCpuBindlessScope(&table)
    {}
    GpuCpuBindlessScope(const GpuCpuBindlessScope&) = delete;
    GpuCpuBindlessScope& operator=(const GpuCpuBindlessScope&) = delete;
    ~GpuCpuBindlessScope()noexcept{
        GpuCpuBindlessTable::CurrentStorage() = m_previous;
    }

private:
    const GpuCpuBindlessTable* m_previous = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

