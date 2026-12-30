// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/span.h>
#include <global/overflow.h>

#include <type_traits>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename DstT>
struct GpuCpuMappedConstant{
    DstT value{};
    b8 isValid = false;


    [[nodiscard]] constexpr b8 valid()const noexcept{ return isValid; }
    [[nodiscard]] constexpr DstT load()const noexcept{ return isValid ? value : DstT{}; }
    [[nodiscard]] constexpr DstT loadUniform()const noexcept{ return load(); }
};


template<typename SrcT, typename DstT>
struct GpuCpuMappedSpan{
    using ConvertFn = DstT (*)(const SrcT&, b8)noexcept;

    Span<const SrcT> source{};
    ConvertFn convert = nullptr;
    b8 isParallel = false;

    [[nodiscard]] static constexpr usize ElementSize()noexcept{
        if constexpr(requires{ typename DstT::__AdhdSlotType; })
            return sizeof(typename DstT::__AdhdSlotType);
        else
            return sizeof(SrcT);
    }

    [[nodiscard]] DstT operator[](const usize idx)const noexcept{
        return (idx < source.size() && convert != nullptr) ? convert(source[idx], isParallel) : DstT{};
    }

    [[nodiscard]] constexpr b8 valid()const noexcept{ return source.data() != nullptr && convert != nullptr; }
    [[nodiscard]] constexpr usize size()const noexcept{ return source.size(); }

    [[nodiscard]] constexpr usize size_bytes()const noexcept{ return size() * ElementSize(); }
    [[nodiscard]] constexpr b8 empty()const noexcept{ return source.empty(); }
    [[nodiscard]] DstT loadUniform(const usize idx)const noexcept{ return (*this)[idx]; }
};


template<typename DstT, typename SrcT>
[[nodiscard]] inline GpuCpuMappedSpan<SrcT, DstT> MakeGpuCpuMappedSpan(
    const Span<const SrcT> inSource,
    DstT (*inConvert)(const SrcT&, b8)noexcept,
    const b8 inParallel
)noexcept{
    return GpuCpuMappedSpan<SrcT, DstT>{ inSource, inConvert, inParallel };
}


template<typename T>
[[nodiscard]] constexpr b8 AdhdCpuSpanValid(const Span<T> base)noexcept{
    return base.data() != nullptr;
}

template<typename SrcT, typename DstT>
[[nodiscard]] constexpr b8 AdhdCpuSpanValid(const GpuCpuMappedSpan<SrcT, DstT> base)noexcept{
    return base.valid();
}


template<typename T>
[[nodiscard]] constexpr Span<T> AdhdCpuElementSubspan(const Span<T> base, const u64 first, const u64 count = Limit<u32>::s_Max, const usize elementSize = sizeof(T))noexcept{
    if(!base.data() || !elementSize || first > Limit<u32>::s_Max / elementSize || first > base.size() || count > Limit<u32>::s_Max)
        return {};
    const usize start = static_cast<usize>(first);
    return base.subspan(start, Min<usize>(static_cast<usize>(count), base.size() - start));
}

template<typename SrcT, typename DstT>
[[nodiscard]] constexpr GpuCpuMappedSpan<SrcT, DstT> AdhdCpuElementSubspan(const GpuCpuMappedSpan<SrcT, DstT> base, const u64 first, const u64 count = Limit<u32>::s_Max)noexcept{
    return { AdhdCpuElementSubspan(base.source, first, count, GpuCpuMappedSpan<SrcT, DstT>::ElementSize()), base.convert, base.isParallel };
}


template<typename T>
[[nodiscard]] constexpr Span<T> AdhdCpuByteSubspan(const Span<T> base, const u64 count, const u64 relativeByteOffset = 0u)noexcept{
    if(relativeByteOffset % sizeof(T) != 0u)
        return {};
    return AdhdCpuElementSubspan(base, relativeByteOffset / sizeof(T), count);
}

template<typename SrcT, typename DstT>
[[nodiscard]] constexpr GpuCpuMappedSpan<SrcT, DstT> AdhdCpuByteSubspan(const GpuCpuMappedSpan<SrcT, DstT> base, const u64 count, const u64 relativeByteOffset = 0u)noexcept{
    if(relativeByteOffset % GpuCpuMappedSpan<SrcT, DstT>::ElementSize() != 0u)
        return {};
    return AdhdCpuElementSubspan(base, relativeByteOffset / GpuCpuMappedSpan<SrcT, DstT>::ElementSize(), count);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

