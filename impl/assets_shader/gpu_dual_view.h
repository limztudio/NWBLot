// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu_span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl::ShaderAssetLoader{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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

