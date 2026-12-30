// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "state_tracking_detail.h"

#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include <core/graphics/vulkan/queue/queue_barrier_scope_policy.h>
#include <core/graphics/vulkan/buffer/buffer_ownership_transfer.h>

#include <global/algorithm.h>
#include <global/containers.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_state_tracking_buffers{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] VkBufferMemoryBarrier2 BuildCopyDestBufferBarrier(const VkBuffer buffer, const BufferRange range, const ResourceStates::Mask oldState, const b8 rayTracingStageAvailable, const b8 srcComputeOnly)noexcept{
    auto barrier = VulkanDetail::MakeVkStruct<VkBufferMemoryBarrier2>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2);
    if(oldState == ResourceStates::Unknown || oldState == ResourceStates::Common){
        barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        barrier.srcAccessMask = 0;
    }
    else{
        barrier.srcStageMask = VulkanDetail::GetVkPipelineStageFlags(oldState, rayTracingStageAvailable, srcComputeOnly);
        barrier.srcAccessMask = VulkanDetail::GetVkAccessFlags(oldState);
    }
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.offset = range.byteOffset;
    barrier.size = range.byteSize;
    return barrier;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanStateTrackingDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 IsBufferStateRangeValid(const BufferRange range, const BufferDesc& description)noexcept{
    return range.hasExtent() && range.byteOffset < description.byteSize && (range.byteSize == BufferRange::s_AllBytes || range.byteSize <= description.byteSize - range.byteOffset);
}

VkBufferMemoryBarrier2 BuildBufferStateBarrier(
    const VkBuffer buffer,
    const BufferRange range,
    const ResourceStates::Mask oldState,
    const ResourceStates::Mask stateBits,
    const b8 rayTracingStageAvailable,
    const b8 srcComputeOnly,
    const b8 dstComputeOnly
)noexcept{
    const ResourceStates::Mask sourceState = oldState != ResourceStates::Unknown ? oldState : ResourceStates::Common;
    auto barrier = VulkanDetail::MakeVkStruct<VkBufferMemoryBarrier2>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2);
    barrier.srcStageMask = VulkanDetail::GetVkPipelineStageFlags(sourceState, rayTracingStageAvailable, srcComputeOnly);
    barrier.srcAccessMask = VulkanDetail::GetVkAccessFlags(sourceState);
    barrier.dstStageMask = VulkanDetail::GetVkPipelineStageFlags(stateBits, rayTracingStageAvailable, dstComputeOnly);
    barrier.dstAccessMask = VulkanDetail::GetVkAccessFlags(stateBits);
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.buffer = buffer;
    barrier.offset = range.byteOffset;
    barrier.size = range.byteSize;
    return barrier;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


const StateTracker::BufferRangeState* StateTracker::FindFirstPotentiallyOverlappingRange(const BufferRangeStates& ranges, const u64 byteOffset)noexcept{
    const BufferRangeState* const begin = ranges.begin();
    const BufferRangeState* const end = ranges.end();
    if(ranges.size() <= 4u){
        for(const BufferRangeState* it = begin; it != end; ++it){
            if(it->range.end() > byteOffset)
                return it;
        }
        return end;
    }
    return LowerBound(begin, end, byteOffset, [](const BufferRangeState& entry, const u64 offset)noexcept{ return entry.range.end() <= offset; });
}

ResourceStates::Mask StateTracker::getBufferState(Buffer* buffer, const BufferRange range)const noexcept{
    if(!buffer || !VulkanStateTrackingDetail::IsBufferStateRangeValid(range, buffer->m_creationDesc))
        return ResourceStates::Unknown;

    if(!m_permanentBufferStates.empty()){
        const auto permanent = m_permanentBufferStates.find(MakeNotNull(buffer));
        if(permanent != m_permanentBufferStates.end())
            return permanent.value().state;
    }

    const BufferRange resolvedRange = range.resolve(buffer->m_creationDesc);
    return getBufferStateFromRanges(*buffer, findBufferRangesCached(*buffer), resolvedRange);
}

b8 StateTracker::hasExplicitBufferState(Buffer* buffer, const BufferRange range, const b8 requireKnown)const noexcept{
    if(!buffer || !VulkanStateTrackingDetail::IsBufferStateRangeValid(range, buffer->m_creationDesc))
        return false;
    const BufferRange resolvedRange = range.resolve(buffer->m_creationDesc);
    if(!resolvedRange.hasExtent())
        return false;
    if(!m_permanentBufferStates.empty() && m_permanentBufferStates.find(MakeNotNull(buffer)) != m_permanentBufferStates.end())
        return true;
    return hasExplicitBufferStateFromRanges(findBufferRangesCached(*buffer), resolvedRange, requireKnown);
}

void StateTracker::beginTrackingBuffer(Buffer* buffer, ResourceStates::Mask state, const BufferRange range){
    if(!buffer || isPermanentBuffer(*buffer))
        return;
    beginTrackingTransientBuffer(*buffer, state, range);
}

const StateTracker::BufferRangeStates* StateTracker::findBufferRangesCached(Buffer& buffer)const noexcept{
    for(const RecentBufferCacheEntry& entry : m_recentBufferCache){
        if(entry.key == &buffer)
            return entry.ranges;
    }
    if(m_bufferStates.empty())
        return nullptr;
    const auto found = m_bufferStates.find(MakeNotNull(&buffer));
    if(found == m_bufferStates.end())
        return nullptr;
    return &found.value();
}

StateTracker::BufferRangeStates* StateTracker::findBufferRangesCachedMutable(Buffer& buffer)noexcept{
    for(const RecentBufferCacheEntry& entry : m_recentBufferCache){
        if(entry.key == &buffer)
            return entry.ranges;
    }
    if(m_bufferStates.empty())
        return nullptr;
    const auto found = m_bufferStates.find(MakeNotNull(&buffer));
    if(found == m_bufferStates.end())
        return nullptr;
    BufferRangeStates& ranges = found.value();
    recordRecentBufferRanges(buffer, ranges);
    return &ranges;
}

ResourceStates::Mask StateTracker::getBufferStateFromRanges(Buffer& buffer, const BufferRangeStates* const ranges, const BufferRange& resolvedRange)const noexcept{
    const ResourceStates::Mask fallbackState = buffer.isRetainedStateKnown() ? buffer.m_creationDesc.initialState : ResourceStates::Unknown;
    if(!ranges || ranges->empty())
        return fallbackState;

    ResourceStates::Mask resolvedState = ResourceStates::Unknown;
    b8 first = true;
    const auto accumulate = [&](const ResourceStates::Mask state)noexcept{
        if(first){
            resolvedState = state;
            first = false;
            return true;
        }
        return state == resolvedState;
    };
    u64 cursor = resolvedRange.byteOffset;
    for(const BufferRangeState* it = FindFirstPotentiallyOverlappingRange(*ranges, resolvedRange.byteOffset); it != ranges->end(); ++it){
        if(it->range.byteOffset >= resolvedRange.end())
            break;
        const BufferRange overlap = it->range.intersect(resolvedRange);
        if(!overlap.hasExtent())
            continue;
        if(overlap.byteOffset > cursor && !accumulate(fallbackState))
            return ResourceStates::Unknown;
        if(!accumulate(it->state))
            return ResourceStates::Unknown;
        cursor = overlap.end();
    }
    if(cursor < resolvedRange.end() && !accumulate(fallbackState))
        return ResourceStates::Unknown;
    return resolvedState;
}

b8 StateTracker::hasExplicitBufferStateFromRanges(const BufferRangeStates* const ranges, const BufferRange& resolvedRange, const b8 requireKnown)const noexcept{
    if(!ranges || ranges->empty())
        return false;

    u64 cursor = resolvedRange.byteOffset;
    for(const BufferRangeState* it = FindFirstPotentiallyOverlappingRange(*ranges, cursor); it != ranges->end(); ++it){
        if(it->range.end() <= cursor)
            continue;
        if(it->range.byteOffset > cursor || (requireKnown && it->state == ResourceStates::Unknown))
            return false;
        cursor = it->range.end();
        if(cursor >= resolvedRange.end())
            return true;
    }
    return false;
}

void StateTracker::beginTrackingTransientBuffer(Buffer& buffer, ResourceStates::Mask state, const BufferRange range, const b8 seedOnly, const b8 dirtyWrite, const b8 computeOnlyAccess){
    if(!VulkanStateTrackingDetail::IsBufferStateRangeValid(range, buffer.m_creationDesc))
        return;
    const BufferRange resolvedRange = range.resolve(buffer.m_creationDesc);
    if(!resolvedRange.hasExtent())
        return;
    beginTrackingTransientBufferWithRanges(buffer, findBufferRangesCachedMutable(buffer), state, resolvedRange, seedOnly, dirtyWrite, computeOnlyAccess);
}

void StateTracker::beginTrackingTransientBufferWithRanges(Buffer& buffer, BufferRangeStates* const existingRanges, ResourceStates::Mask state, const BufferRange& resolvedRange, const b8 seedOnly, const b8 dirtyWrite, const b8 computeOnlyAccess){
    if(!existingRanges){
        invalidateBufferCache();
        const auto it = m_bufferStates.emplace(MakeNotNull(&buffer), BufferRangeStates(m_context.objectArena)).first;
        it.value().pushBack(BufferRangeState{ resolvedRange, state, dirtyWrite, computeOnlyAccess });
        if(buffer.m_creationDesc.cpuAccess == CpuAccessMode::Read)
            m_hasReadbackBuffers = true;
        if(buffer.m_creationDesc.keepInitialState)
            m_hasKeepInitialStateBuffers = true;
        recordRecentBufferRanges(buffer, it.value());
        return;
    }

    if(!existingRanges->empty()){
        if(!seedOnly && resolvedRange.isEntireBuffer(buffer.m_creationDesc)){
            existingRanges->resize(1u);
            (*existingRanges)[0u] = BufferRangeState{ resolvedRange, state, dirtyWrite, computeOnlyAccess };
            return;
        }
        if(resolvedRange.byteOffset >= existingRanges->back().range.end()){
            if(resolvedRange.byteOffset == existingRanges->back().range.end() && existingRanges->back().state == state && existingRanges->back().dirtyWrite == dirtyWrite && existingRanges->back().computeOnlyAccess == computeOnlyAccess){
                existingRanges->back().range.byteSize += resolvedRange.byteSize;
                return;
            }
            existingRanges->pushBack(BufferRangeState{ resolvedRange, state, dirtyWrite, computeOnlyAccess });
            return;
        }
        if(hasExplicitBufferStateFromRanges(existingRanges, resolvedRange)){
            if(seedOnly)
                return;
            if(state != ResourceStates::Unknown && getBufferStateFromRanges(buffer, existingRanges, resolvedRange) == state){
                b8 metadataMatches = true;
                for(const BufferRangeState* it = FindFirstPotentiallyOverlappingRange(*existingRanges, resolvedRange.byteOffset); it != existingRanges->end(); ++it){
                    if(it->range.byteOffset >= resolvedRange.end())
                        break;
                    if(it->range.intersect(resolvedRange).hasExtent() && (it->dirtyWrite != dirtyWrite || it->computeOnlyAccess != computeOnlyAccess)){
                        metadataMatches = false;
                        break;
                    }
                }
                if(metadataMatches)
                    return;
            }
        }
    }

    constexpr usize s_InlineMergedCapacity = 8u;
    Array<BufferRangeState, s_InlineMergedCapacity> inlineMerged{};
    usize inlineMergedCount = 0u;
    BufferRangeStates overflowMerged{ m_context.objectArena };
    b8 usingOverflow = false;
    if(existingRanges->size() * 2u + 1u > s_InlineMergedCapacity){
        usingOverflow = true;
        overflowMerged.reserve(existingRanges->size() * 2u + 1u);
    }
    const auto append = [&](const BufferRange piece, const ResourceStates::Mask pieceState, const b8 pieceDirtyWrite, const b8 pieceComputeOnly){
        if(!piece.hasExtent())
            return;
        if(usingOverflow){
            if(!overflowMerged.empty() && overflowMerged.back().range.end() == piece.byteOffset && overflowMerged.back().state == pieceState && overflowMerged.back().dirtyWrite == pieceDirtyWrite && overflowMerged.back().computeOnlyAccess == pieceComputeOnly)
                overflowMerged.back().range.byteSize += piece.byteSize;
            else
                overflowMerged.pushBack(BufferRangeState{ piece, pieceState, pieceDirtyWrite, pieceComputeOnly });
            return;
        }
        if(
            inlineMergedCount != 0u
            && inlineMerged[inlineMergedCount - 1u].range.end() == piece.byteOffset
            && inlineMerged[inlineMergedCount - 1u].state == pieceState
            && inlineMerged[inlineMergedCount - 1u].dirtyWrite == pieceDirtyWrite
            && inlineMerged[inlineMergedCount - 1u].computeOnlyAccess == pieceComputeOnly
        ){
            inlineMerged[inlineMergedCount - 1u].range.byteSize += piece.byteSize;
            return;
        }
        if(inlineMergedCount < s_InlineMergedCapacity){
            inlineMerged[inlineMergedCount++] = BufferRangeState{ piece, pieceState, pieceDirtyWrite, pieceComputeOnly };
            return;
        }
        usingOverflow = true;
        overflowMerged.reserve(existingRanges->size() * 2u + 1u);
        overflowMerged.assign(inlineMerged.data(), inlineMergedCount);
        overflowMerged.pushBack(BufferRangeState{ piece, pieceState, pieceDirtyWrite, pieceComputeOnly });
    };

    u64 cursor = resolvedRange.byteOffset;
    for(const BufferRangeState& entry : *existingRanges){
        if(entry.range.end() <= resolvedRange.byteOffset){
            append(entry.range, entry.state, entry.dirtyWrite, entry.computeOnlyAccess);
            continue;
        }
        if(entry.range.byteOffset >= resolvedRange.end()){
            if(cursor < resolvedRange.end()){
                append(BufferRange(cursor, resolvedRange.end() - cursor), state, dirtyWrite, computeOnlyAccess);
                cursor = resolvedRange.end();
            }
            append(entry.range, entry.state, entry.dirtyWrite, entry.computeOnlyAccess);
            continue;
        }

        if(entry.range.byteOffset < resolvedRange.byteOffset)
            append(BufferRange(entry.range.byteOffset, resolvedRange.byteOffset - entry.range.byteOffset), entry.state, entry.dirtyWrite, entry.computeOnlyAccess);
        const BufferRange overlap = entry.range.intersect(resolvedRange);
        if(cursor < overlap.byteOffset)
            append(BufferRange(cursor, overlap.byteOffset - cursor), state, dirtyWrite, computeOnlyAccess);
        ResourceStates::Mask overlapState = state;
        b8 overlapDirtyWrite = dirtyWrite;
        b8 overlapComputeOnly = computeOnlyAccess;
        if(seedOnly){
            overlapState = entry.state;
            overlapDirtyWrite = entry.dirtyWrite;
            overlapComputeOnly = entry.computeOnlyAccess;
        }
        append(overlap, overlapState, overlapDirtyWrite, overlapComputeOnly);
        cursor = overlap.end();
        if(entry.range.end() > resolvedRange.end())
            append(BufferRange(resolvedRange.end(), entry.range.end() - resolvedRange.end()), entry.state, entry.dirtyWrite, entry.computeOnlyAccess);
    }
    if(cursor < resolvedRange.end())
        append(BufferRange(cursor, resolvedRange.end() - cursor), state, dirtyWrite, computeOnlyAccess);

    if(usingOverflow)
        existingRanges->assign(overflowMerged.data(), overflowMerged.size());
    else
        existingRanges->assign(inlineMerged.data(), inlineMergedCount);
}

void StateTracker::markBufferRangeDirtyWrite(Buffer& buffer, const BufferRange& resolvedRange, const b8 dirtyWrite){
    if(isPermanentBuffer(buffer) || !resolvedRange.hasExtent())
        return;
    BufferRangeStates* const existingRanges = findBufferRangesCachedMutable(buffer);
    if(!existingRanges){
        const ResourceStates::Mask fallbackState = buffer.isRetainedStateKnown() ? buffer.m_creationDesc.initialState : ResourceStates::Unknown;
        beginTrackingTransientBufferWithRanges(buffer, nullptr, fallbackState, resolvedRange, false, dirtyWrite);
        return;
    }
    const ResourceStates::Mask wholeState = getBufferStateFromRanges(buffer, existingRanges, resolvedRange);
    if(wholeState != ResourceStates::Unknown){
        beginTrackingTransientBufferWithRanges(buffer, existingRanges, wholeState, resolvedRange, false, dirtyWrite);
        return;
    }
    u64 cursor = resolvedRange.byteOffset;
    for(usize index = 0u; index < existingRanges->size() && cursor < resolvedRange.end(); ){
        const BufferRangeState entry = (*existingRanges)[index];
        if(entry.range.end() <= cursor){
            ++index;
            continue;
        }
        if(entry.range.byteOffset >= resolvedRange.end())
            break;
        const BufferRange overlap = entry.range.intersect(resolvedRange);
        if(!overlap.hasExtent()){
            ++index;
            continue;
        }
        if(entry.dirtyWrite != dirtyWrite){
            beginTrackingTransientBufferWithRanges(buffer, existingRanges, entry.state, overlap, false, dirtyWrite);
            cursor = overlap.end();
            index = 0u;
            continue;
        }
        cursor = overlap.end();
        ++index;
    }
}

void StateTracker::clearBufferRangeComputeOnlyAccess(BufferRangeStates* const existingRanges, const BufferRange& resolvedRange)noexcept{
    if(!existingRanges || existingRanges->empty() || !resolvedRange.hasExtent())
        return;
    for(BufferRangeState* it = const_cast<BufferRangeState*>(FindFirstPotentiallyOverlappingRange(*existingRanges, resolvedRange.byteOffset)); it != existingRanges->end(); ++it){
        if(it->range.byteOffset >= resolvedRange.end())
            break;
        if(it->range.intersect(resolvedRange).hasExtent())
            it->computeOnlyAccess = false;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CommandList::setBufferState(Buffer* bufferResource, ResourceStates::Mask stateBits, const b8 forceMemoryDependency, const BufferRange range){
    if(!bufferResource)
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("set buffer state");
    if(!validateCommandRecordingScope(s_OperationName))
        return;
    if(!validateBufferForGpuStateValidated(bufferResource, stateBits, s_OperationName))
        return;

    Buffer& buffer = *bufferResource;
    const BufferRange resolvedRange = range.resolve(buffer.m_creationDesc);
    if(!VulkanStateTrackingDetail::IsBufferStateRangeValid(range, buffer.m_creationDesc)){
        rejectCommandRecording(s_OperationName, VulkanStateTrackingDetail::s_ByteRangeOutsideBufferReason);
        return;
    }
    setBufferStateValidated(buffer, stateBits, forceMemoryDependency, resolvedRange);
}

void CommandList::releaseBufferOwnership(Buffer* bufferResource, const GpuPhysicalQueueId destinationQueue, const BufferRange range){
    BufferOwnershipTransfer(*this).release(bufferResource, destinationQueue, range);
}

void CommandList::beginTrackingBufferState(Buffer* buffer, ResourceStates::Mask stateBits, const BufferRange range){
    if(!buffer)
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("begin tracking buffer state");
    if(!validateBufferStateInit(buffer, stateBits, range, s_OperationName))
        return;
    const ResourceStates::Mask permanentState = m_stateTracker.getPermanentBufferState(buffer);
    if(permanentState != ResourceStates::Unknown && permanentState != stateBits){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("initial state conflicts with the permanent buffer state"));
        return;
    }
    m_stateTracker.beginTrackingBuffer(buffer, stateBits, range);
    retainResource(buffer);
}

void CommandList::seedBufferState(Buffer* buffer, ResourceStates::Mask stateBits, const BufferRange range){
    if(!buffer)
        return;
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("seed buffer state");
    if(!validateBufferStateInit(buffer, stateBits, range, s_OperationName))
        return;
    if(!m_stateTracker.isPermanentBuffer(*buffer))
        m_stateTracker.beginTrackingTransientBuffer(*buffer, stateBits, range, true);
    retainResource(buffer);
}

ResourceStates::Mask CommandList::getBufferState(Buffer* buffer, const BufferRange range)noexcept{
    const GraphPublicationReadOwnership ownership(*this);
    if(!ownership.m_readable)
        return ResourceStates::Unknown;
    return m_stateTracker.getBufferState(buffer, range);
}

b8 CommandList::hasExplicitBufferState(Buffer* buffer, const BufferRange range, const b8 requireKnown)const noexcept{
    const GraphPublicationReadOwnership ownership(*this);
    if(!ownership.m_readable)
        return false;
    return m_stateTracker.hasExplicitBufferState(buffer, range, requireKnown);
}

b8 CommandList::validateBufferStateInit(Buffer* const buffer, const ResourceStates::Mask stateBits, const BufferRange range, const TStringView operationName){
    if(!validateCommandRecordingScope(operationName))
        return false;
    if(stateBits == ResourceStates::Unknown){
        rejectCommandRecording(operationName, VulkanStateTrackingDetail::s_InitialStateUnknownReason);
        return false;
    }
    if(!validateBufferForGpuStateValidated(buffer, stateBits, operationName))
        return false;
    if(!VulkanStateTrackingDetail::IsBufferStateRangeValid(range, buffer->m_creationDesc)){
        rejectCommandRecording(operationName, VulkanStateTrackingDetail::s_ByteRangeOutsideBufferReason);
        return false;
    }
    return true;
}

void CommandList::setBufferStateValidated(Buffer& buffer, const ResourceStates::Mask stateBits, const b8 forceMemoryDependency, const BufferRange& resolvedRange){
    if(m_hasPendingBufferCopies)
        flushPendingBufferCopies();
    m_graphicsBuffersValidatedInPass = false;

    const ResourceStates::Mask permanentState = m_stateTracker.getPermanentBufferState(&buffer);
    const ResourceStates::Mask fallbackState = buffer.isRetainedStateKnown() ? buffer.m_creationDesc.initialState : ResourceStates::Unknown;
    const b8 uavBarrierEnabled = ResourceStates::HasUnorderedAccess(stateBits);
    const usize firstBarrierIndex = m_pendingBufferBarriers.size();
    const b8 rayTracingStageAvailable = m_device.hasRayTracingPipeline();
    const b8 dstComputeOnly = m_taskComputeOnlyBarriers;
    const auto append = [&](const BufferRange piece, const ResourceStates::Mask oldState, const b8 oldComputeOnly){
        if(!piece.hasExtent())
            return;
        if(VulkanDetail::HasBufferDeviceWriteState(oldState) || VulkanDetail::HasBufferDeviceWriteState(stateBits))
            registerHostReadbackBuffer(buffer);
        if(VulkanStateTrackingDetail::NeedsResourceStateBarrier(oldState, stateBits, uavBarrierEnabled, forceMemoryDependency)){
            m_pendingBufferBarriers.push_back(VulkanStateTrackingDetail::BuildBufferStateBarrier(buffer.m_buffer, piece, oldState, stateBits, rayTracingStageAvailable, oldComputeOnly, dstComputeOnly));
        }
    };

    if(permanentState != ResourceStates::Unknown)
        append(resolvedRange, permanentState, false);
    else{
        StateTracker::BufferRangeStates* const existingRanges = m_stateTracker.findBufferRangesCachedMutable(buffer);
        if(!uavBarrierEnabled && !forceMemoryDependency && existingRanges && existingRanges->size() == 1u && (*existingRanges)[0u].range == resolvedRange && (*existingRanges)[0u].state == stateBits){
            if(!dstComputeOnly && (*existingRanges)[0u].computeOnlyAccess)
                (*existingRanges)[0u].computeOnlyAccess = false;
            if(VulkanDetail::HasBufferDeviceWriteState(stateBits))
                registerHostReadbackBuffer(buffer);
            retainResource(&buffer);
            return;
        }
        b8 anyBarrierEmitted = false;
        b8 nextComputeOnly = dstComputeOnly;
        u64 cursor = resolvedRange.byteOffset;
        if(existingRanges && !existingRanges->empty() && resolvedRange.byteOffset < existingRanges->back().range.end()){
            for(const StateTracker::BufferRangeState* it = StateTracker::FindFirstPotentiallyOverlappingRange(*existingRanges, resolvedRange.byteOffset); it != existingRanges->end(); ++it){
                if(it->range.byteOffset >= resolvedRange.end())
                    break;
                const BufferRange overlap = it->range.intersect(resolvedRange);
                if(!overlap.hasExtent())
                    continue;
                if(cursor < overlap.byteOffset){
                    if(VulkanStateTrackingDetail::NeedsResourceStateBarrier(fallbackState, stateBits, uavBarrierEnabled, forceMemoryDependency))
                        anyBarrierEmitted = true;
                    append(BufferRange(cursor, overlap.byteOffset - cursor), fallbackState, false);
                }
                const b8 pieceBarrier = VulkanStateTrackingDetail::NeedsResourceStateBarrier(it->state, stateBits, uavBarrierEnabled, forceMemoryDependency);
                if(pieceBarrier)
                    anyBarrierEmitted = true;
                else if(!it->computeOnlyAccess)
                    nextComputeOnly = false;
                append(overlap, it->state, it->computeOnlyAccess);
                cursor = overlap.end();
            }
        }
        if(cursor < resolvedRange.end()){
            const b8 pieceBarrier = VulkanStateTrackingDetail::NeedsResourceStateBarrier(fallbackState, stateBits, uavBarrierEnabled, forceMemoryDependency);
            if(pieceBarrier)
                anyBarrierEmitted = true;
            append(BufferRange(cursor, resolvedRange.end() - cursor), fallbackState, false);
        }
        b8 trackedComputeOnly = nextComputeOnly;
        if(anyBarrierEmitted)
            trackedComputeOnly = dstComputeOnly;
        m_stateTracker.beginTrackingTransientBufferWithRanges(buffer, existingRanges, stateBits, resolvedRange, false, false, trackedComputeOnly);
    }
    retainResource(&buffer);

    const usize newBarrierCount = m_pendingBufferBarriers.size() - firstBarrierIndex;
    if(m_barrierBatchDepth > 0u || newBarrierCount == 0u)
        return;
    executePipelineBarrierValidated({}, {}, { m_pendingBufferBarriers.data() + firstBarrierIndex, newBarrierCount }, FOUNDATION_TEXT("set buffer state"));
    m_pendingBufferBarriers.resize(firstBarrierIndex);
}

void CommandList::queueWriteBufferCopyAndBarrier(Buffer& buffer, const VkBuffer srcVkBuf, const u64 stagingOffset, const u64 destOffsetBytes, const u64 dataSize, const ResourceStates::Mask permanentState){
    const VkBuffer dstVkBuf = buffer.m_buffer;
    const BufferRange resolvedRange(destOffsetBytes, dataSize);
    if(m_hasPendingBufferCopies){
        b8 needFlush = m_pendingCopySrc != srcVkBuf || m_pendingCopyDst != dstVkBuf || m_pendingBufferCopyCount >= s_MaxPendingBufferCopies;
        if(!needFlush && destOffsetBytes < m_pendingCopyMaxDstEnd){
            for(u32 copyIndex = 0u; copyIndex < m_pendingBufferCopyCount; ++copyIndex){
                if(UnsignedRangesOverlap(destOffsetBytes, dataSize, m_pendingBufferCopies[copyIndex].dstOffset, m_pendingBufferCopies[copyIndex].size)){
                    needFlush = true;
                    break;
                }
            }
        }
        if(needFlush)
            flushPendingBufferCopies();
    }

    m_graphicsBuffersValidatedInPass = false;
    registerHostReadbackBuffer(buffer);

    const ResourceStates::Mask fallbackState = buffer.isRetainedStateKnown() ? buffer.m_creationDesc.initialState : ResourceStates::Unknown;
    const GpuQueueCapability::Mask exactQueueCapabilities = m_hasCachedPhysicalQueueInfo ? m_cachedPhysicalQueueInfo.capabilities : GpuQueueCapability::None;
    const usize firstManualBarrierIndex = m_pendingBufferBarriers.size();
    b8 overflowedCopyBarriers = false;

    const b8 rayTracingStageAvailable = m_device.hasRayTracingPipeline();
    const auto appendBarrier = [&](const BufferRange piece, const ResourceStates::Mask oldState, const b8 oldDirtyWrite, const b8 oldComputeOnly){
        if(!piece.hasExtent())
            return;
        const b8 wawHazard = oldDirtyWrite && (oldState & ResourceStates::CopyDest) != ResourceStates::Unknown;
        if(!VulkanStateTrackingDetail::NeedsResourceStateBarrier(oldState, ResourceStates::CopyDest, false, wawHazard))
            return;

        VkBufferMemoryBarrier2 barrier = __hidden_state_tracking_buffers::BuildCopyDestBufferBarrier(dstVkBuf, piece, oldState, rayTracingStageAvailable, oldComputeOnly);

        if(!m_universalGraphicsCompute){
            QueueBarrierScopePolicy::Normalize(exactQueueCapabilities, barrier.srcStageMask, barrier.srcAccessMask);
            QueueBarrierScopePolicy::Normalize(exactQueueCapabilities, barrier.dstStageMask, barrier.dstAccessMask);
        }
        if(m_pendingCopyBarrierCount != 0u){
            VkBufferMemoryBarrier2& last = m_pendingCopyBarriers[m_pendingCopyBarrierCount - 1u];
            if(
                last.buffer == barrier.buffer
                && last.offset + last.size == barrier.offset
                && last.srcStageMask == barrier.srcStageMask
                && last.srcAccessMask == barrier.srcAccessMask
                && last.dstStageMask == barrier.dstStageMask
                && last.dstAccessMask == barrier.dstAccessMask
            ){
                last.size += barrier.size;
                return;
            }
        }
        if(m_pendingCopyBarrierCount < s_MaxPendingBufferCopies && !overflowedCopyBarriers){
            m_pendingCopyBarriers[m_pendingCopyBarrierCount++] = barrier;
            return;
        }
        overflowedCopyBarriers = true;
        m_pendingBufferBarriers.push_back(barrier);
    };

    if(permanentState != ResourceStates::Unknown)
        appendBarrier(resolvedRange, permanentState, false, false);
    else{
        StateTracker::BufferRangeStates* const existingRanges = m_stateTracker.findBufferRangesCachedMutable(buffer);
        u64 cursor = resolvedRange.byteOffset;
        if(existingRanges && !existingRanges->empty() && resolvedRange.byteOffset < existingRanges->back().range.end()){
            for(const StateTracker::BufferRangeState* it = StateTracker::FindFirstPotentiallyOverlappingRange(*existingRanges, resolvedRange.byteOffset); it != existingRanges->end(); ++it){
                if(it->range.byteOffset >= resolvedRange.end())
                    break;
                const BufferRange overlap = it->range.intersect(resolvedRange);
                if(!overlap.hasExtent())
                    continue;
                if(cursor < overlap.byteOffset)
                    appendBarrier(BufferRange(cursor, overlap.byteOffset - cursor), fallbackState, false, false);
                appendBarrier(overlap, it->state, it->dirtyWrite, it->computeOnlyAccess);
                cursor = overlap.end();
            }
        }
        if(cursor < resolvedRange.end())
            appendBarrier(BufferRange(cursor, resolvedRange.end() - cursor), fallbackState, false, false);
        m_stateTracker.beginTrackingTransientBufferWithRanges(buffer, existingRanges, ResourceStates::CopyDest, resolvedRange, false, true, false);
    }

    retainResource(&buffer);

    if(overflowedCopyBarriers){
        if(m_hasPendingBufferCopies || m_pendingCopyBarrierCount != 0u)
            flushPendingBufferCopies();
        if(m_pendingBufferBarriers.size() > firstManualBarrierIndex){
            executePipelineBarrierValidated({}, {}, { m_pendingBufferBarriers.data() + firstManualBarrierIndex, m_pendingBufferBarriers.size() - firstManualBarrierIndex }, FOUNDATION_TEXT("write buffer"));
            m_pendingBufferBarriers.resize(firstManualBarrierIndex);
        }
        const VkBufferCopy region{ stagingOffset, destOffsetBytes, dataSize };
        m_context.deviceDispatch.vkCmdCopyBuffer(m_currentCmdBuf->m_cmdBuf, srcVkBuf, dstVkBuf, 1u, &region);
        return;
    }

    const u64 dstEnd = destOffsetBytes + dataSize;
    if(m_hasPendingBufferCopies){
        m_pendingCopyMaxDstEnd = Max(m_pendingCopyMaxDstEnd, dstEnd);
        VkBufferCopy& last = m_pendingBufferCopies[m_pendingBufferCopyCount - 1u];
        if(last.srcOffset + last.size == stagingOffset && last.dstOffset + last.size == destOffsetBytes){
            last.size += dataSize;
            return;
        }
        m_pendingBufferCopies[m_pendingBufferCopyCount++] = VkBufferCopy{ stagingOffset, destOffsetBytes, dataSize };
        return;
    }

    m_pendingCopySrc = srcVkBuf;
    m_pendingCopyDst = dstVkBuf;
    m_pendingCopyMaxDstEnd = dstEnd;
    m_pendingBufferCopies[0u] = VkBufferCopy{ stagingOffset, destOffsetBytes, dataSize };
    m_pendingBufferCopyCount = 1u;
    m_hasPendingBufferCopies = true;
}

void CommandList::ensureReadOnlyBufferState(Buffer& buffer, const ResourceStates::Mask requiredReadBit, const BufferRange& range){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("set buffer state");
    if(!validateCommandRecordingScope(s_OperationName))
        return;
    if(!validateBufferForGpuStateValidated(&buffer, requiredReadBit, s_OperationName))
        return;
    if(!VulkanStateTrackingDetail::IsBufferStateRangeValid(range, buffer.m_creationDesc)){
        rejectCommandRecording(s_OperationName, VulkanStateTrackingDetail::s_ByteRangeOutsideBufferReason);
        return;
    }

    const BufferRange resolvedRange = range.resolve(buffer.m_creationDesc);
    if(!resolvedRange.hasExtent()){
        retainResource(&buffer);
        return;
    }

    if(m_hasPendingBufferCopies)
        flushPendingBufferCopies();

    const auto pieceAlreadySatisfies = [requiredReadBit](const ResourceStates::Mask oldState)noexcept -> b8{
        return oldState != ResourceStates::Unknown && (oldState & requiredReadBit) == requiredReadBit && !VulkanDetail::HasBufferDeviceWriteState(oldState);
    };
    const auto computeTargetState = [requiredReadBit](const ResourceStates::Mask oldState)noexcept -> ResourceStates::Mask{
        return (oldState != ResourceStates::Unknown && !VulkanDetail::HasBufferDeviceWriteState(oldState)) ? (oldState | requiredReadBit) : requiredReadBit;
    };

    const ResourceStates::Mask permanentState = m_stateTracker.getPermanentBufferState(&buffer);
    if(permanentState != ResourceStates::Unknown){
        if(pieceAlreadySatisfies(permanentState)){
            retainResource(&buffer);
            return;
        }
        setBufferStateValidated(buffer, computeTargetState(permanentState), false, resolvedRange);
        return;
    }

    const ResourceStates::Mask fallbackState = buffer.isRetainedStateKnown() ? buffer.m_creationDesc.initialState : ResourceStates::Unknown;
    const StateTracker::BufferRangeStates* const existingRanges = m_stateTracker.findBufferRangesCached(buffer);
    if(!existingRanges || existingRanges->empty()){
        if(pieceAlreadySatisfies(fallbackState)){
            retainResource(&buffer);
            return;
        }
        setBufferStateValidated(buffer, computeTargetState(fallbackState), false, resolvedRange);
        return;
    }

    struct PieceTransition{
        BufferRange piece{};
        ResourceStates::Mask targetState = ResourceStates::Unknown;
    };
    Alloc::ScratchArena scratchArena(VulkanArenaScope::s_DescriptorBindingArena);
    Vector<PieceTransition, Alloc::ScratchArena> transitions(scratchArena);
    const auto collectPiece = [&](const BufferRange piece, const ResourceStates::Mask oldState){
        if(!piece.hasExtent() || pieceAlreadySatisfies(oldState))
            return;
        transitions.push_back(PieceTransition{ piece, computeTargetState(oldState) });
    };

    u64 cursor = resolvedRange.byteOffset;
    if(resolvedRange.byteOffset < existingRanges->back().range.end()){
        for(const StateTracker::BufferRangeState* it = StateTracker::FindFirstPotentiallyOverlappingRange(*existingRanges, resolvedRange.byteOffset); it != existingRanges->end(); ++it){
            if(it->range.byteOffset >= resolvedRange.end())
                break;
            const BufferRange overlap = it->range.intersect(resolvedRange);
            if(!overlap.hasExtent())
                continue;
            if(cursor < overlap.byteOffset)
                collectPiece(BufferRange(cursor, overlap.byteOffset - cursor), fallbackState);
            collectPiece(overlap, it->state);
            cursor = overlap.end();
        }
    }
    if(cursor < resolvedRange.end())
        collectPiece(BufferRange(cursor, resolvedRange.end() - cursor), fallbackState);

    if(transitions.empty()){
        if(!m_taskComputeOnlyBarriers)
            m_stateTracker.clearBufferRangeComputeOnlyAccess(const_cast<StateTracker::BufferRangeStates*>(existingRanges), resolvedRange);
        retainResource(&buffer);
        return;
    }
    for(const PieceTransition& entry : transitions){
        setBufferStateValidated(buffer, entry.targetState, false, entry.piece);
        if(m_commandRecordingFailed)
            return;
    }
}

void CommandList::flushPendingBufferCopies()noexcept{
    if(!m_hasPendingBufferCopies && m_pendingCopyBarrierCount == 0u)
        return;

    const u32 copyCount = m_pendingBufferCopyCount;
    const u32 barrierCount = m_pendingCopyBarrierCount;
    const VkBuffer srcBuffer = m_pendingCopySrc;
    const VkBuffer dstBuffer = m_pendingCopyDst;
    resetPendingBufferCopies();

    if(m_commandRecordingFailed || !m_currentCmdBuf || m_currentCmdBuf->m_cmdBuf == VK_NULL_HANDLE)
        return;
    if(barrierCount != 0u){
        auto depInfo = VulkanDetail::MakeVkStruct<VkDependencyInfo>(VK_STRUCTURE_TYPE_DEPENDENCY_INFO);
        depInfo.bufferMemoryBarrierCount = barrierCount;
        depInfo.pBufferMemoryBarriers = m_pendingCopyBarriers.data();
        m_context.deviceDispatch.vkCmdPipelineBarrier2(m_currentCmdBuf->m_cmdBuf, &depInfo);
    }
    if(copyCount != 0u)
        m_context.deviceDispatch.vkCmdCopyBuffer(m_currentCmdBuf->m_cmdBuf, srcBuffer, dstBuffer, copyCount, m_pendingBufferCopies.data());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

