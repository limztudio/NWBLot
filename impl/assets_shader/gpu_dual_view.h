// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/generic.h>
#include <global/gpu_span.h>
#include <global/type_properties.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl::ShaderAssetLoader{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ResourceT, typename HeapT>
class GpuDualAllocation final : public MoveOnly{
public:
    ResourceT resource{};


public:
    GpuDualAllocation()noexcept = default;
    GpuDualAllocation(GpuDualAllocation&& rhs)noexcept
        : resource(Exchange(rhs.resource, ResourceT{}))
        , m_heap(Exchange(rhs.m_heap, nullptr))
    {}
    ~GpuDualAllocation()noexcept{ reset(); }


public:
    GpuDualAllocation& operator=(GpuDualAllocation&& rhs)noexcept{
        if(this != AddressOf(rhs)){
            reset();
            resource = Exchange(rhs.resource, ResourceT{});
            m_heap = Exchange(rhs.m_heap, nullptr);
        }
        return *this;
    }


public:
    void adopt(HeapT& heap, ResourceT& value)noexcept{
        reset();
        resource = Exchange(value, ResourceT{});
        m_heap = AddressOf(heap);
    }

    void release(HeapT& heap)noexcept{
        if(m_heap && m_heap != AddressOf(heap))
            TerminateInvariant();
        reset();
    }


private:
    void reset()noexcept{
        if(m_heap){
            resource.release(*m_heap);
            m_heap = nullptr;
        }
    }


private:
    HeapT* m_heap = nullptr;
};


template<typename T>
class GpuOwnedDualBuffer;
class GpuOwnedDualRawBuffer;
class IGpuCommandListProvider;
class IGpuGraphPass;


template<typename T, typename OwnerT>
[[nodiscard]] inline GpuDualSpan<T> BorrowGpuDualSpan(OwnerT& owner)noexcept{
    return GpuDualSpan<T>(owner.gpuSpan(), owner);
}

template<typename T, typename OwnerT>
[[nodiscard]] inline GpuDualBuffer<T> BorrowGpuDualBuffer(OwnerT& owner)noexcept{
    return GpuDualBuffer<T>(owner.gpuBufferHandle(), owner);
}

template<typename OwnerT>
[[nodiscard]] inline GpuDualRawBuffer BorrowGpuDualRawBuffer(OwnerT& owner)noexcept{
    return GpuDualRawBuffer(owner.gpuRaw(), owner);
}

template<typename CmdT, typename HandleT, typename T, typename ReadHandleT>
requires (std::is_base_of_v<IGpuCommandListProvider, CmdT> || std::is_base_of_v<IGpuGraphPass, CmdT>)
[[nodiscard]] inline auto& AdhdDualOwner(CmdT&, const GpuDualResourceBase<HandleT, T, ReadHandleT>& view)noexcept{
    if constexpr(std::is_same_v<HandleT, GpuRWRawBuffer>)
        return view.template ownerAs<GpuOwnedDualRawBuffer>();
    else
        return view.template ownerAs<GpuOwnedDualBuffer<T>>();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

