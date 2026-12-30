// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "resource.h"

#include <core/alloc/scratch.h>

#include <global/algorithm.h>
#include <global/containers.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ResourceRangePartitionDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SweepEvent{
    u64 coord = 0u;
    u32 itemIndex = 0u;
    b8 isEnd = false;
};

[[nodiscard]] inline b8 SweepEventLess(const SweepEvent& lhs, const SweepEvent& rhs)noexcept{
    if(lhs.coord != rhs.coord)
        return lhs.coord < rhs.coord;
    if(lhs.isEnd != rhs.isEnd)
        return lhs.isEnd;
    return lhs.itemIndex < rhs.itemIndex;
}

inline void ActivateSweepItem(
    const u32 itemIndex,
    Vector<u32, Alloc::ScratchArena>& activeItems,
    Vector<u32, Alloc::ScratchArena>& activeSlots
){
    u32& slot = activeSlots[itemIndex];
    if(slot == Limit<u32>::s_Max){
        slot = static_cast<u32>(activeItems.size());
        activeItems.push_back(itemIndex);
    }
}

inline void DeactivateSweepItem(
    const u32 itemIndex,
    Vector<u32, Alloc::ScratchArena>& activeItems,
    Vector<u32, Alloc::ScratchArena>& activeSlots
)noexcept{
    u32& slot = activeSlots[itemIndex];
    if(slot == Limit<u32>::s_Max)
        return;

    const u32 removedSlot = slot;
    const u32 lastItem = activeItems.back();
    activeItems[removedSlot] = lastItem;
    activeSlots[lastItem] = removedSlot;
    activeItems.pop_back();
    slot = Limit<u32>::s_Max;
}

template<typename EmitFn, typename... Args>
[[nodiscard]] inline b8 InvokePartitionCallback(EmitFn&& emit, Args&&... args){
    using ResultT = decltype(emit(Forward<Args>(args)...));
    if constexpr(IsSame_V<ResultT, void>){
        emit(Forward<Args>(args)...);
        return true;
    }
    else{
        return emit(Forward<Args>(args)...);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline b8 TryCombineTextureResourceStates(
    const ResourceStates::Mask lhs,
    const ResourceStates::Mask rhs,
    ResourceStates::Mask& outState
)noexcept{
    if(lhs == rhs){
        outState = lhs;
        return true;
    }

    constexpr u32 s_ReadOnlyMask = static_cast<u32>(ResourceStates::ShaderResource) | static_cast<u32>(ResourceStates::DepthRead);
    constexpr u32 s_GeneralMask = static_cast<u32>(ResourceStates::UnorderedAccess) | static_cast<u32>(ResourceStates::ShaderResource);
    constexpr u32 s_TransferDstMask = static_cast<u32>(ResourceStates::CopyDest) | static_cast<u32>(ResourceStates::ResolveDest);
    constexpr u32 s_TransferSrcMask = static_cast<u32>(ResourceStates::CopySource) | static_cast<u32>(ResourceStates::ResolveSource);

    const u32 lhsBits = static_cast<u32>(lhs);
    const u32 rhsBits = static_cast<u32>(rhs);
    if(lhsBits == 0u || rhsBits == 0u)
        return false;

    if((lhsBits & ~s_ReadOnlyMask) == 0u && (rhsBits & ~s_ReadOnlyMask) == 0u){
        outState = static_cast<ResourceStates::Mask>(lhsBits | rhsBits);
        return true;
    }
    if((lhsBits & ~s_GeneralMask) == 0u && (rhsBits & ~s_GeneralMask) == 0u){
        outState = ResourceStates::UnorderedAccess;
        return true;
    }
    if((lhsBits & ~s_TransferDstMask) == 0u && (rhsBits & ~s_TransferDstMask) == 0u){
        outState = static_cast<ResourceStates::Mask>(lhsBits | rhsBits);
        return true;
    }
    if((lhsBits & ~s_TransferSrcMask) == 0u && (rhsBits & ~s_TransferSrcMask) == 0u){
        outState = static_cast<ResourceStates::Mask>(lhsBits | rhsBits);
        return true;
    }
    return false;
}

template<typename GetRangeFn, typename EmitSegmentFn>
[[nodiscard]] inline b8 PartitionBufferIntervals(
    Alloc::ScratchArena& scratchArena,
    const usize itemCount,
    GetRangeFn&& getRange,
    EmitSegmentFn&& emitSegment
){
    if(itemCount == 0u)
        return true;

    Vector<ResourceRangePartitionDetail::SweepEvent, Alloc::ScratchArena> events(scratchArena);
    events.reserve(itemCount * 2u);
    for(usize i = 0u; i < itemCount; ++i){
        const BufferRange range = getRange(i);
        if(!range.hasExtent())
            continue;
        const u64 begin = range.byteOffset;
        const u64 end = range.end();
        if(begin >= end)
            continue;
        events.push_back(ResourceRangePartitionDetail::SweepEvent{ begin, static_cast<u32>(i), false });
        events.push_back(ResourceRangePartitionDetail::SweepEvent{ end, static_cast<u32>(i), true });
    }
    if(events.empty())
        return true;

    Sort(events.begin(), events.end(), ResourceRangePartitionDetail::SweepEventLess);

    Vector<u32, Alloc::ScratchArena> activeItems(scratchArena);
    Vector<u32, Alloc::ScratchArena> activeSlots(scratchArena);
    activeItems.reserve(itemCount);
    activeSlots.resize(itemCount, Limit<u32>::s_Max);

    usize ei = 0u;
    while(ei < events.size()){
        const u64 coord = events[ei].coord;
        while(ei < events.size() && events[ei].coord == coord){
            const ResourceRangePartitionDetail::SweepEvent& ev = events[ei];
            if(ev.isEnd)
                ResourceRangePartitionDetail::DeactivateSweepItem(ev.itemIndex, activeItems, activeSlots);
            else
                ResourceRangePartitionDetail::ActivateSweepItem(ev.itemIndex, activeItems, activeSlots);
            ++ei;
        }
        if(ei < events.size() && !activeItems.empty()){
            const u64 nextCoord = events[ei].coord;
            if(!ResourceRangePartitionDetail::InvokePartitionCallback(
                emitSegment,
                coord,
                nextCoord,
                Span<const u32>(activeItems.data(), activeItems.size())
            ))
                return false;
        }
    }
    return true;
}

template<typename GetSubresourcesFn, typename EmitRectFn>
[[nodiscard]] inline b8 PartitionTextureSubresourceRects(
    Alloc::ScratchArena& scratchArena,
    const usize itemCount,
    GetSubresourcesFn&& getSubresources,
    EmitRectFn&& emitRect
){
    if(itemCount == 0u)
        return true;

    Vector<ResourceRangePartitionDetail::SweepEvent, Alloc::ScratchArena> sliceEvents(scratchArena);
    sliceEvents.reserve(itemCount * 2u);
    for(usize i = 0u; i < itemCount; ++i){
        const TextureSubresourceSet sub = getSubresources(i);
        if(!sub.hasExtent())
            continue;
        const u64 m0 = static_cast<u64>(sub.baseMipLevel);
        const u64 m1 = sub.mipEnd();
        const u64 s0 = static_cast<u64>(sub.baseArraySlice);
        const u64 s1 = sub.arrayEnd();
        if(m0 >= m1 || s0 >= s1)
            continue;
        sliceEvents.push_back(ResourceRangePartitionDetail::SweepEvent{ s0, static_cast<u32>(i), false });
        sliceEvents.push_back(ResourceRangePartitionDetail::SweepEvent{ s1, static_cast<u32>(i), true });
    }
    if(sliceEvents.empty())
        return true;

    Sort(sliceEvents.begin(), sliceEvents.end(), ResourceRangePartitionDetail::SweepEventLess);

    Vector<u32, Alloc::ScratchArena> activeSlices(scratchArena);
    Vector<u32, Alloc::ScratchArena> sliceSlots(scratchArena);
    Vector<ResourceRangePartitionDetail::SweepEvent, Alloc::ScratchArena> mipEvents(scratchArena);
    Vector<u32, Alloc::ScratchArena> activeMips(scratchArena);
    Vector<u32, Alloc::ScratchArena> mipSlots(scratchArena);

    activeSlices.reserve(itemCount);
    sliceSlots.resize(itemCount, Limit<u32>::s_Max);
    mipSlots.resize(itemCount, Limit<u32>::s_Max);

    usize si = 0u;
    while(si < sliceEvents.size()){
        const u64 sBegin = sliceEvents[si].coord;
        while(si < sliceEvents.size() && sliceEvents[si].coord == sBegin){
            const ResourceRangePartitionDetail::SweepEvent& ev = sliceEvents[si];
            if(ev.isEnd)
                ResourceRangePartitionDetail::DeactivateSweepItem(ev.itemIndex, activeSlices, sliceSlots);
            else
                ResourceRangePartitionDetail::ActivateSweepItem(ev.itemIndex, activeSlices, sliceSlots);
            ++si;
        }
        if(si >= sliceEvents.size() || activeSlices.empty())
            continue;

        const u64 sEnd = sliceEvents[si].coord;
        mipEvents.clear();
        activeMips.clear();
        mipEvents.reserve(activeSlices.size() * 2u);
        for(const u32 idx : activeSlices){
            const TextureSubresourceSet sub = getSubresources(idx);
            const u64 m0 = static_cast<u64>(sub.baseMipLevel);
            const u64 m1 = sub.mipEnd();
            mipEvents.push_back(ResourceRangePartitionDetail::SweepEvent{ m0, idx, false });
            mipEvents.push_back(ResourceRangePartitionDetail::SweepEvent{ m1, idx, true });
        }
        Sort(mipEvents.begin(), mipEvents.end(), ResourceRangePartitionDetail::SweepEventLess);

        usize mi = 0u;
        while(mi < mipEvents.size()){
            const u64 mBegin = mipEvents[mi].coord;
            while(mi < mipEvents.size() && mipEvents[mi].coord == mBegin){
                const ResourceRangePartitionDetail::SweepEvent& ev = mipEvents[mi];
                if(ev.isEnd)
                    ResourceRangePartitionDetail::DeactivateSweepItem(ev.itemIndex, activeMips, mipSlots);
                else
                    ResourceRangePartitionDetail::ActivateSweepItem(ev.itemIndex, activeMips, mipSlots);
                ++mi;
            }
            if(mi < mipEvents.size() && !activeMips.empty()){
                const u64 mEnd = mipEvents[mi].coord;
                if(!ResourceRangePartitionDetail::InvokePartitionCallback(
                    emitRect,
                    mBegin,
                    mEnd,
                    sBegin,
                    sEnd,
                    Span<const u32>(activeMips.data(), activeMips.size())
                ))
                    return false;
            }
        }
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

