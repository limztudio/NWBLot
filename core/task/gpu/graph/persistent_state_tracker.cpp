// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "persistent_state_tracker.h"
#include "task_graph.h"

#include <core/task/gpu/compiler/compiler_internal.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/backend_selection/resource_validation.h>

#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_persistent_state_tracker{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr Name s_PersistentStateScratchArena("core/task/gpu/persistent_state_tracker");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 SubresourceKeyLess(const u32 lhsArraySlice, const u32 lhsMipLevel, const u32 rhsArraySlice, const u32 rhsMipLevel)noexcept{
    return lhsArraySlice < rhsArraySlice || (lhsArraySlice == rhsArraySlice && lhsMipLevel < rhsMipLevel);
}

template<typename StateA, typename StateB>
[[nodiscard]] b8 SameCoalesceableState(const StateA& a, const StateB& b)noexcept{
    return !a.releaseDestinationQueue.valid() && !b.releaseDestinationQueue.valid() && a.state == b.state && a.queueSharing == b.queueSharing && a.ownerQueue == b.ownerQueue;
}

[[nodiscard]] b8 IsOwnershipCompatibleWithQueue(const Device& device, const u32 destinationDomain, const b8 usesConcurrentSharing, const GpuPhysicalQueueId ownerQueue, const GpuPhysicalQueueId releaseDestinationQueue)noexcept{
    if(usesConcurrentSharing)
        return !ownerQueue.valid() && !releaseDestinationQueue.valid();
    if(destinationDomain == GraphicsBackend::s_InvalidQueueOwnershipDomain)
        return false;
    if((ownerQueue.valid() && !device.matchesPhysicalQueueIdentity(ownerQueue)) || (releaseDestinationQueue.valid() && !device.matchesPhysicalQueueIdentity(releaseDestinationQueue)))
        return false;
    if(!releaseDestinationQueue.valid())
        return !ownerQueue.valid() || GraphicsBackend::GetQueueOwnershipDomain(device, ownerQueue) == destinationDomain;
    return ownerQueue.valid() && GraphicsBackend::GetQueueOwnershipDomain(device, releaseDestinationQueue) == destinationDomain;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuPersistentStateTracker::ResourceDestructionCallback(void* const context, const u64 resourceInstanceId)noexcept{
    if(!context)
        return;
    static_cast<GpuPersistentStateTracker*>(context)->onResourceDestroyed(resourceInstanceId);
}

GpuPersistentStateTracker::GpuPersistentStateTracker(GraphicsArena& arena, const u16 deviceGeneration)noexcept
    : m_arena(arena)
    , m_textures(0u, Hasher<u64>{}, EqualTo<u64>{}, arena)
    , m_buffers(0u, Hasher<u64>{}, EqualTo<u64>{}, arena)
    , m_deviceGeneration(deviceGeneration)
{}

void GpuPersistentStateTracker::onResourceDestroyed(const u64 resourceInstanceId)noexcept{
    if(resourceInstanceId == 0u)
        return;
    NothrowScopedLock lock(m_mutex);
    m_textures.erase(resourceInstanceId);
    m_buffers.erase(resourceInstanceId);
}

void GpuPersistentStateTracker::clear()noexcept{
    NothrowScopedLock lock(m_mutex);
    m_textures.clear();
    m_buffers.clear();
}

void GpuPersistentStateTracker::commitAcceptedHandoff(const CommandListResourceStateHandoff& handoff){
    if(!handoff.valid() || m_deviceGeneration == 0u || handoff.m_deviceGeneration != m_deviceGeneration || handoff.empty())
        return;

    ScopedLock lock(m_mutex);

    for(const CommandListResourceStateHandoff::PermanentTextureState& state : handoff.m_permanentTextureStates){
        if(!state.texture)
            continue;
        const u64 id = state.texture->getResourceInstanceId();
        if(id == 0u)
            continue;
        auto it = m_textures.find(id);
        if(it == m_textures.end()){
            auto inserted = m_textures.try_emplace(id, m_arena);
            it = inserted.first;
        }
        TextureEntry& entry = it.value();
        entry.permanentState = PermanentState{
            .ownerQueue = state.ownerQueue,
            .releaseDestinationQueue = state.releaseDestinationQueue,
            .state = state.state,
            .queueSharing = state.queueSharing,
            .valid = true,
        };
        entry.subresources.clear();
    }

    for(const CommandListResourceStateHandoff::TextureState& state : handoff.m_textureStates){
        if(!state.texture)
            continue;
        const u64 id = state.texture->getResourceInstanceId();
        if(id == 0u)
            continue;
        auto it = m_textures.find(id);
        if(it == m_textures.end()){
            auto inserted = m_textures.try_emplace(id, m_arena);
            it = inserted.first;
        }
        TextureEntry& entry = it.value();
        if(entry.permanentState.valid)
            continue;
        upsertTextureSubresource(entry, state);
    }

    for(const CommandListResourceStateHandoff::BufferState& state : handoff.m_permanentBufferStates){
        if(!state.buffer)
            continue;
        const u64 id = state.buffer->getResourceInstanceId();
        if(id == 0u)
            continue;
        auto it = m_buffers.find(id);
        if(it == m_buffers.end()){
            auto inserted = m_buffers.try_emplace(id, m_arena);
            it = inserted.first;
        }
        BufferEntry& entry = it.value();
        entry.permanentState = PermanentState{
            .ownerQueue = state.ownerQueue,
            .releaseDestinationQueue = state.releaseDestinationQueue,
            .state = state.state,
            .queueSharing = state.queueSharing,
            .valid = true,
        };
        entry.ranges.clear();
    }

    for(const CommandListResourceStateHandoff::BufferState& state : handoff.m_bufferStates){
        if(!state.buffer)
            continue;
        const u64 id = state.buffer->getResourceInstanceId();
        if(id == 0u)
            continue;
        const BufferRange resolvedRange = state.range.resolve(state.buffer->getCreationDescription());
        if(!resolvedRange.hasExtent())
            continue;
        auto it = m_buffers.find(id);
        if(it == m_buffers.end()){
            auto inserted = m_buffers.try_emplace(id, m_arena);
            it = inserted.first;
        }
        BufferEntry& entry = it.value();
        if(entry.permanentState.valid)
            continue;
        upsertBufferRange(entry, BufferRangeState{
            .range = resolvedRange,
            .ownerQueue = state.ownerQueue,
            .releaseDestinationQueue = state.releaseDestinationQueue,
            .state = state.state,
            .queueSharing = state.queueSharing,
        });
    }
}

b8 GpuPersistentStateTracker::accumulateInitialOwnershipFamily(
    const GpuTaskGraph::DeclarationReadView& declarations,
    const GpuTaskGraphResourceView& resource,
    const GpuTaskResourceRange& resolvedRange,
    const GpuPhysicalQueueTopology& topology,
    u32& inOutFamily
)const{
    const auto accumulate = [&](const auto& state)noexcept{
        if(!state.ownerQueue.valid())
            return !state.releaseDestinationQueue.valid();
        const GpuPhysicalQueueInfo* owner = GpuTaskGraphCompilerDetail::FindPhysicalQueueInfo(topology, state.ownerQueue);
        if(!owner || owner->id.deviceGeneration != m_deviceGeneration)
            return false;
        if(state.releaseDestinationQueue.valid())
            owner = GpuTaskGraphCompilerDetail::FindPhysicalQueueInfo(topology, state.releaseDestinationQueue);
        if(!owner || (inOutFamily != Limit<u32>::s_Max && inOutFamily != owner->familyIndex))
            return false;
        inOutFamily = owner->familyIndex;
        return true;
    };

    ScopedLock lock(m_mutex);
    if(resource.type == GpuGraphResourceType::Texture){
        const Texture* const texture = declarations.textureForResource(resource.id);
        if(!texture)
            return false;
        const auto it = m_textures.find(texture->getResourceInstanceId());
        if(it == m_textures.end())
            return true;
        const TextureEntry& entry = it.value();
        if(entry.permanentState.valid)
            return accumulate(entry.permanentState);
        for(const SubresourceState& sub : entry.subresources){
            if(resolvedRange.textureSubresources.contains(TextureSubresourceSet(sub.mipLevel, 1u, sub.arraySlice, 1u)) && !accumulate(sub))
                return false;
        }
        return true;
    }

    const Buffer* buffer = nullptr;
    BufferRange range = resolvedRange.bufferRange;
    if(resource.type == GpuGraphResourceType::Buffer)
        buffer = declarations.bufferForResource(resource.id);
    else if(resource.type == GpuGraphResourceType::AccelStruct){
        RayTracingAccelStruct* const accelStruct = declarations.accelStructForResource(resource.id);
        buffer = accelStruct ? accelStruct->getBackingBuffer() : nullptr;
        range = s_EntireBuffer;
    }
    if(!buffer)
        return false;
    const auto it = m_buffers.find(buffer->getResourceInstanceId());
    if(it == m_buffers.end())
        return true;
    const BufferEntry& entry = it.value();
    if(entry.permanentState.valid)
        return accumulate(entry.permanentState);
    for(const BufferRangeState& sub : entry.ranges){
        if(!range.overlaps(sub.range))
            continue;
        if((sub.releaseDestinationQueue.valid() && !range.contains(sub.range)) || !accumulate(sub))
            return false;
    }
    return true;
}

b8 GpuPersistentStateTracker::buildPacketPersistentStateSeed(
    const Device& device,
    const GpuTaskGraph::DeclarationReadView& declarationAccess,
    const GpuCompiledGraph::ReadView& planAccess,
    const GpuSubmissionPacketId& packetID,
    CommandListResourceStateHandoff& outSeed
)const{
    outSeed.reset();
    if(m_deviceGeneration == 0u || planAccess.deviceGeneration() != m_deviceGeneration)
        return false;

    const GpuCompiledPacketView packetView = planAccess.packetWithTasks(packetID);
    if(!packetView.valid())
        return false;
    const GpuSubmissionPacket& packet = *packetView.plan;
    const GpuTaskId* const tasks = packetView.tasks;
    const u32 destinationDomain = GraphicsBackend::GetQueueOwnershipDomain(device, packet.queue);

    ScopedLock lock(m_mutex);

    const auto appendPermanentTexture = [&](Texture* const texture, const PermanentState& perm){
        for(const auto& existing : outSeed.m_permanentTextureStates){
            if(existing.texture == texture)
                return;
        }
        outSeed.m_permanentTextureStates.push_back(CommandListResourceStateHandoff::PermanentTextureState{
            .texture = texture,
            .ownerQueue = perm.ownerQueue,
            .releaseDestinationQueue = perm.releaseDestinationQueue,
            .state = perm.state,
            .queueSharing = perm.queueSharing,
        });
    };

    const auto appendSubresourceTexture = [&](Texture* const texture, const SubresourceState& sub){
        for(const auto& existing : outSeed.m_textureStates){
            if(existing.texture == texture && existing.mipLevel == sub.mipLevel && existing.arraySlice == sub.arraySlice)
                return;
        }
        outSeed.m_textureStates.push_back(CommandListResourceStateHandoff::TextureState{
            .texture = texture,
            .ownerQueue = sub.ownerQueue,
            .releaseDestinationQueue = sub.releaseDestinationQueue,
            .state = sub.state,
            .queueSharing = sub.queueSharing,
            .mipLevel = sub.mipLevel,
            .arraySlice = sub.arraySlice,
        });
    };

    const auto appendPermanentBuffer = [&](Buffer* const buffer, const PermanentState& perm){
        for(const auto& existing : outSeed.m_permanentBufferStates){
            if(existing.buffer == buffer)
                return;
        }
        outSeed.m_permanentBufferStates.push_back(CommandListResourceStateHandoff::BufferState{
            .buffer = buffer,
            .range = s_EntireBuffer,
            .ownerQueue = perm.ownerQueue,
            .releaseDestinationQueue = perm.releaseDestinationQueue,
            .state = perm.state,
            .queueSharing = perm.queueSharing,
        });
    };

    const auto appendBufferSubRange = [&](Buffer* const buffer, const BufferRange& clippedRange, const BufferRangeState& source) -> b8{
        Alloc::ScratchArena subrangeScratch(__hidden_gpu_persistent_state_tracker::s_PersistentStateScratchArena);
        Vector<BufferRange, Alloc::ScratchArena> pending(subrangeScratch);
        pending.push_back(clippedRange);
        while(!pending.empty()){
            const BufferRange current = pending.back();
            pending.pop_back();
            if(!current.hasExtent())
                continue;
            const u64 start = current.byteOffset;
            const u64 end = current.end();
            b8 overlapped = false;
            for(const auto& existing : outSeed.m_bufferStates){
                if(existing.buffer != buffer || !existing.range.overlaps(current))
                    continue;
                overlapped = true;
                const u64 existingStart = existing.range.byteOffset;
                const u64 existingEnd = existing.range.end();
                if(start < existingStart)
                    pending.push_back(BufferRange(start, existingStart - start));
                if(end > existingEnd)
                    pending.push_back(BufferRange(existingEnd, end - existingEnd));
                break;
            }
            if(!overlapped){
                outSeed.m_bufferStates.push_back(CommandListResourceStateHandoff::BufferState{
                    .buffer = buffer,
                    .range = current,
                    .ownerQueue = source.ownerQueue,
                    .releaseDestinationQueue = source.releaseDestinationQueue,
                    .state = source.state,
                    .queueSharing = source.queueSharing,
                });
            }
        }
        return true;
    };

    for(u32 taskIndex = 0u; taskIndex < packet.taskCount; ++taskIndex){
        const GpuCompiledTaskView compiledTaskView = planAccess.findTask(tasks[taskIndex]);
        if(!compiledTaskView.valid())
            return false;
        const GpuCompiledTask& compiledTask = *compiledTaskView.plan;
        const GpuPacketPersistentStateQuery* const queries = compiledTaskView.persistentStateQueries;
        for(u32 queryIndex = 0u; queryIndex < compiledTask.persistentStateQueryCount; ++queryIndex){
            const GpuPacketPersistentStateQuery& query = queries[queryIndex];
            const GpuTaskGraphResourceView resource = declarationAccess.resourceAt(query.resource.index);
            const b8 isDiscardWrite = (resource.initialState == ResourceStates::Unknown && query.access == GpuTaskResourceAccess::Write);

            if(resource.type == GpuGraphResourceType::Texture){
                Texture* const texture = declarationAccess.textureForResource(query.resource);
                if(!texture)
                    return false;
                const u64 id = texture->getResourceInstanceId();
                const auto it = m_textures.find(id);
                if(it == m_textures.end())
                    continue;

                const TextureEntry& entry = it.value();
                const b8 usesConcurrent = texture->getQueueAdmissionSnapshot().usesConcurrentSharing;
                if(entry.permanentState.valid){
                    if(isDiscardWrite && !__hidden_gpu_persistent_state_tracker::IsOwnershipCompatibleWithQueue(device, destinationDomain, usesConcurrent, entry.permanentState.ownerQueue, entry.permanentState.releaseDestinationQueue))
                        continue;
                    appendPermanentTexture(texture, entry.permanentState);
                    continue;
                }

                const TextureSubresourceSet resolved = query.range.textureSubresources.resolve(texture->getCreationDescription(), TextureSubresourceMipResolve::Range);
                if(resolved.numMipLevels == 0u || resolved.numArraySlices == 0u)
                    return false;
                const MipLevel mipEnd = resolved.baseMipLevel + resolved.numMipLevels;
                const ArraySlice arrayEnd = resolved.baseArraySlice + resolved.numArraySlices;
                for(const SubresourceState& sub : entry.subresources){
                    if(sub.arraySlice < resolved.baseArraySlice || sub.arraySlice >= arrayEnd)
                        continue;
                    if(sub.mipLevel < resolved.baseMipLevel || sub.mipLevel >= mipEnd)
                        continue;
                    if(isDiscardWrite && !__hidden_gpu_persistent_state_tracker::IsOwnershipCompatibleWithQueue(device, destinationDomain, usesConcurrent, sub.ownerQueue, sub.releaseDestinationQueue))
                        continue;
                    appendSubresourceTexture(texture, sub);
                }
            }
            else if(resource.type == GpuGraphResourceType::Buffer || resource.type == GpuGraphResourceType::AccelStruct){
                Buffer* buffer = nullptr;
                BufferRange rawRange = s_EntireBuffer;
                if(resource.type == GpuGraphResourceType::Buffer){
                    buffer = declarationAccess.bufferForResource(query.resource);
                    rawRange = query.range.bufferRange;
                }
                else{
                    RayTracingAccelStruct* const accelStruct = declarationAccess.accelStructForResource(query.resource);
                    buffer = accelStruct ? accelStruct->getBackingBuffer() : nullptr;
                }
                if(!buffer)
                    return false;

                const u64 id = buffer->getResourceInstanceId();
                const auto it = m_buffers.find(id);
                if(it == m_buffers.end())
                    continue;

                const BufferEntry& entry = it.value();
                const b8 usesConcurrent = buffer->getQueueAdmissionSnapshot().usesConcurrentSharing;
                if(entry.permanentState.valid){
                    if(isDiscardWrite && !__hidden_gpu_persistent_state_tracker::IsOwnershipCompatibleWithQueue(device, destinationDomain, usesConcurrent, entry.permanentState.ownerQueue, entry.permanentState.releaseDestinationQueue))
                        continue;
                    appendPermanentBuffer(buffer, entry.permanentState);
                    continue;
                }

                const BufferRange resolvedRange = rawRange.resolve(buffer->getCreationDescription());
                if(!resolvedRange.hasExtent())
                    return false;
                for(const BufferRangeState& rangeState : entry.ranges){
                    if(!rangeState.range.overlaps(resolvedRange))
                        continue;
                    if(isDiscardWrite && !__hidden_gpu_persistent_state_tracker::IsOwnershipCompatibleWithQueue(device, destinationDomain, usesConcurrent, rangeState.ownerQueue, rangeState.releaseDestinationQueue))
                        continue;
                    if(rangeState.releaseDestinationQueue.valid() && !resolvedRange.contains(rangeState.range))
                        return false;
                    const BufferRange clippedRange = rangeState.range.intersect(resolvedRange);
                    if(clippedRange.hasExtent() && !appendBufferSubRange(buffer, clippedRange, rangeState))
                        return false;
                }
            }
        }
    }

    if(!outSeed.empty()){
        if(outSeed.m_bufferStates.size() > 1u){
            Sort(outSeed.m_bufferStates.begin(), outSeed.m_bufferStates.end(), [](const CommandListResourceStateHandoff::BufferState& a, const CommandListResourceStateHandoff::BufferState& b)noexcept{
                if(a.buffer != b.buffer)
                    return a.buffer < b.buffer;
                return a.range.byteOffset < b.range.byteOffset;
            });
        }
        outSeed.m_deviceGeneration = m_deviceGeneration;
        outSeed.m_valid = true;
    }
    return true;
}

void GpuPersistentStateTracker::upsertTextureSubresource(TextureEntry& entry, const CommandListResourceStateHandoff::TextureState& incoming){
    const SubresourceState subresourceState{
        .ownerQueue = incoming.ownerQueue,
        .releaseDestinationQueue = incoming.releaseDestinationQueue,
        .state = incoming.state,
        .queueSharing = incoming.queueSharing,
        .mipLevel = incoming.mipLevel,
        .arraySlice = incoming.arraySlice,
    };

    usize low = 0u;
    usize high = entry.subresources.size();
    while(low < high){
        const usize mid = low + ((high - low) >> 1u);
        const SubresourceState& candidate = entry.subresources[mid];
        if(__hidden_gpu_persistent_state_tracker::SubresourceKeyLess(candidate.arraySlice, candidate.mipLevel, incoming.arraySlice, incoming.mipLevel))
            low = mid + 1u;
        else
            high = mid;
    }

    if(low < entry.subresources.size()){
        SubresourceState& existing = entry.subresources[low];
        if(existing.arraySlice == incoming.arraySlice && existing.mipLevel == incoming.mipLevel){
            existing = subresourceState;
            return;
        }
    }
    entry.subresources.insert(entry.subresources.begin() + static_cast<isize>(low), subresourceState);
}

void GpuPersistentStateTracker::upsertBufferRange(BufferEntry& entry, const BufferRangeState& incoming){
    if(!incoming.range.hasExtent())
        return;

    const u64 incomingStart = incoming.range.byteOffset;
    const u64 incomingEnd = incoming.range.end();
    if(entry.ranges.empty()){
        entry.ranges.push_back(incoming);
        return;
    }

    GraphicsVector<BufferRangeState> updated(m_arena);
    updated.reserve(entry.ranges.size() + 2u);

    const auto appendCoalesced = [&](const BufferRangeState& segment){
        if(!segment.range.hasExtent())
            return;
        if(!updated.empty()){
            BufferRangeState& prev = updated.back();
            if(prev.range.end() == segment.range.byteOffset && __hidden_gpu_persistent_state_tracker::SameCoalesceableState(prev, segment)){
                prev.range.byteSize += segment.range.byteSize;
                return;
            }
        }
        updated.push_back(segment);
    };

    b8 inserted = false;
    for(const BufferRangeState& existing : entry.ranges){
        const u64 existingStart = existing.range.byteOffset;
        const u64 existingEnd = existing.range.end();
        if(existingEnd <= incomingStart){
            appendCoalesced(existing);
            continue;
        }
        if(existingStart >= incomingEnd){
            if(!inserted){
                appendCoalesced(incoming);
                inserted = true;
            }
            appendCoalesced(existing);
            continue;
        }

        if(existingStart < incomingStart){
            BufferRangeState left = existing;
            left.range.byteOffset = existingStart;
            left.range.byteSize = incomingStart - existingStart;
            appendCoalesced(left);
        }
        if(!inserted){
            appendCoalesced(incoming);
            inserted = true;
        }
        if(existingEnd > incomingEnd){
            BufferRangeState right = existing;
            right.range.byteOffset = incomingEnd;
            right.range.byteSize = existingEnd - incomingEnd;
            appendCoalesced(right);
        }
    }
    if(!inserted)
        appendCoalesced(incoming);

    entry.ranges.swap(updated);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

