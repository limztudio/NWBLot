// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"

#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/rhi/resource_range_partition.h>

#include <global/allocation_size.h>
#include <global/hash_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_imports{


[[nodiscard]] static b8 CombineResourceUse(
    GpuTaskResourceUse& dst,
    const GpuTaskResourceUse& incoming,
    const b8 isTexture
)noexcept{
    if(isTexture){
        ResourceStates::Mask combinedState = ResourceStates::Unknown;
        if(!TryCombineTextureResourceStates(dst.requiredState, incoming.requiredState, combinedState))
            return false;
        dst.requiredState = combinedState;
    }
    else{
        dst.requiredState = dst.requiredState | incoming.requiredState;
    }
    if(dst.access != incoming.access)
        dst.access = GpuTaskResourceAccess::ReadWrite;
    return true;
}

[[nodiscard]] static b8 InsertMergedGraphResourceUse(
    Vector<GpuTaskResourceUse, Alloc::ScratchArena>& outUses,
    Alloc::ScratchArena& scratchArena,
    const GpuTaskGraphDeclarationReadView& declarations,
    const GpuTaskResourceUse& incoming
){
    if(!declarations.validResource(incoming.resource)){
        outUses.push_back(incoming);
        return true;
    }
    const GpuGraphResourceType::Enum resType = declarations.resourceTypeAt(incoming.resource.index);
    const b8 isTexture = (resType == GpuGraphResourceType::Texture);
    if(resType == GpuGraphResourceType::Buffer){
        const Buffer* const buf = declarations.bufferForResource(incoming.resource);
        const u64 wholeByteSize = buf ? buf->getCreationDescription().byteSize : 0u;
        const auto resolveRange = [&](const BufferRange& r)noexcept -> BufferRange{
            if(wholeByteSize != 0u)
                return r.resolve(buf->getCreationDescription());
            return r;
        };
        const BufferRange incResolved = resolveRange(incoming.range.bufferRange);
        b8 anyOverlap = false;
        for(GpuTaskResourceUse& existing : outUses){
            if(existing.resource != incoming.resource)
                continue;
            const BufferRange exResolved = resolveRange(existing.range.bufferRange);
            if(exResolved == incResolved)
                return CombineResourceUse(existing, incoming, false);
            if(exResolved.intersect(incResolved).hasExtent())
                anyOverlap = true;
        }
        if(!anyOverlap){
            outUses.push_back(incoming);
            return true;
        }

        Vector<GpuTaskResourceUse, Alloc::ScratchArena> localUses(scratchArena);
        for(usize i = outUses.size(); i > 0u; --i){
            if(outUses[i - 1u].resource == incoming.resource){
                GpuTaskResourceUse copy = outUses[i - 1u];
                copy.range.bufferRange = resolveRange(copy.range.bufferRange);
                localUses.push_back(copy);
                outUses.erase(outUses.begin() + (i - 1u));
            }
        }
        GpuTaskResourceUse incCopy = incoming;
        incCopy.range.bufferRange = incResolved;
        localUses.push_back(incCopy);

        b8 hasPendingEmit = false;
        u64 pendingBegin = 0u;
        u64 pendingEnd = 0u;
        GpuTaskResourceUse pendingUse{};
        const auto flushPending = [&]()noexcept{
            if(!hasPendingEmit)
                return;
            const u64 segLen = pendingEnd - pendingBegin;
            if(pendingBegin == 0u && wholeByteSize != 0u && segLen == wholeByteSize)
                pendingUse.range.bufferRange = BufferRange{};
            else
                pendingUse.range.bufferRange = BufferRange(pendingBegin, segLen);
            outUses.push_back(pendingUse);
            hasPendingEmit = false;
        };

        if(!PartitionBufferIntervals(
            scratchArena,
            localUses.size(),
            [&localUses](const usize idx)noexcept{ return localUses[idx].range.bufferRange; },
            [&](const u64 segBegin, const u64 segEnd, const Span<const u32> activeIndices) -> b8{
                GpuTaskResourceUse mergedUse = localUses[activeIndices[0u]];
                for(usize ai = 1u; ai < activeIndices.size(); ++ai){
                    if(!CombineResourceUse(mergedUse, localUses[activeIndices[ai]], false))
                        return false;
                }
                if(
                    hasPendingEmit
                    && pendingEnd == segBegin
                    && pendingUse.access == mergedUse.access
                    && pendingUse.requiredState == mergedUse.requiredState
                ){
                    pendingEnd = segEnd;
                    return true;
                }
                flushPending();
                pendingBegin = segBegin;
                pendingEnd = segEnd;
                pendingUse = mergedUse;
                hasPendingEmit = true;
                return true;
            }
        ))
            return false;

        flushPending();
        return true;
    }

    if(isTexture){
        const Texture* const tex = declarations.textureForResource(incoming.resource);
        const auto resolveSub = [&](const TextureSubresourceSet& s)noexcept -> TextureSubresourceSet{
            return tex ? s.resolve(tex->getCreationDescription(), TextureSubresourceMipResolve::Range) : s;
        };
        const TextureSubresourceSet incSub = resolveSub(incoming.range.textureSubresources);
        b8 anyOverlap = false;
        for(GpuTaskResourceUse& existing : outUses){
            if(existing.resource != incoming.resource)
                continue;
            const TextureSubresourceSet exSub = resolveSub(existing.range.textureSubresources);
            if(exSub == incSub)
                return CombineResourceUse(existing, incoming, true);
            if(
                exSub.hasExtent()
                && incSub.hasExtent()
                && static_cast<u64>(exSub.baseMipLevel) < incSub.mipEnd()
                && static_cast<u64>(incSub.baseMipLevel) < exSub.mipEnd()
                && static_cast<u64>(exSub.baseArraySlice) < incSub.arrayEnd()
                && static_cast<u64>(incSub.baseArraySlice) < exSub.arrayEnd()
            )
                anyOverlap = true;
        }
        if(!anyOverlap){
            outUses.push_back(incoming);
            return true;
        }

        Vector<GpuTaskResourceUse, Alloc::ScratchArena> localUses(scratchArena);
        for(usize i = outUses.size(); i > 0u; --i){
            if(outUses[i - 1u].resource == incoming.resource){
                GpuTaskResourceUse copy = outUses[i - 1u];
                copy.range.textureSubresources = resolveSub(copy.range.textureSubresources);
                localUses.push_back(copy);
                outUses.erase(outUses.begin() + (i - 1u));
            }
        }
        GpuTaskResourceUse incCopy = incoming;
        incCopy.range.textureSubresources = incSub;
        localUses.push_back(incCopy);

        return PartitionTextureSubresourceRects(
            scratchArena,
            localUses.size(),
            [&localUses](const usize idx)noexcept{ return localUses[idx].range.textureSubresources; },
            [&](const u64 m0, const u64 m1, const u64 s0, const u64 s1, const Span<const u32> activeIndices) -> b8{
                GpuTaskResourceUse mergedUse = localUses[activeIndices[0u]];
                for(usize ai = 1u; ai < activeIndices.size(); ++ai){
                    if(!CombineResourceUse(mergedUse, localUses[activeIndices[ai]], true))
                        return false;
                }
                const MipLevel numMips = (m1 == Limit<u64>::s_Max)
                    ? TextureSubresourceSet::s_AllMipLevels
                    : static_cast<MipLevel>(Min<u64>(m1 - m0, static_cast<u64>(Limit<u32>::s_Max - 1u)));
                const ArraySlice numSlices = (s1 == Limit<u64>::s_Max)
                    ? TextureSubresourceSet::s_AllArraySlices
                    : static_cast<ArraySlice>(Min<u64>(s1 - s0, static_cast<u64>(Limit<u32>::s_Max - 1u)));
                mergedUse.range.textureSubresources = TextureSubresourceSet(
                    static_cast<MipLevel>(m0),
                    numMips,
                    static_cast<ArraySlice>(s0),
                    numSlices
                );
                outUses.push_back(mergedUse);
                return true;
            });
    }

    for(GpuTaskResourceUse& existing : outUses){
        if(existing.resource == incoming.resource)
            return CombineResourceUse(existing, incoming, false);
    }
    outUses.push_back(incoming);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 CompatibleResourceMetadata(const GpuTaskGraphResourceView& resource, const GpuGraphResourceDesc& desc)noexcept{
    if(resource.initialOwnerHandoffSourceCount != 0u || desc.initialOwnerHandoffSources || desc.initialOwnerHandoffSourceCount != 0u)
        return false;
    return
        resource.identity == desc.identity
        && resource.type == desc.type
        && resource.initialState == desc.initialState
        && resource.externalFinalState == desc.externalFinalState
        && resource.externalFinalReleaseDestinationQueue == desc.externalFinalReleaseDestinationQueue
        && resource.initialOwnerQueue == desc.initialOwnerQueue
        && resource.queueSharing == desc.queueSharing
        && resource.initialAvailabilityCompletion == desc.initialAvailabilityCompletion
        && resource.directConsumerQueue == desc.directConsumerQueue
    ;
}

[[nodiscard]] static b8 CompatibleRetainedExternalFinalState(const b8 keepInitialState, const ResourceStates::Mask nativeInitialState, const ResourceStates::Mask externalFinalState)noexcept{
    return !keepInitialState || externalFinalState == ResourceStates::Unknown || externalFinalState == nativeInitialState;
}

[[nodiscard]] static b8 CompatibleQueueAdmission(const ResourceQueueAdmissionSnapshot& admission, const ResourceQueueSharing::Mask logicalSharing, const usize retainedQueueFamilyIndexCount)noexcept{
    if(!admission.valid() || admission.admittedQueueClasses != logicalSharing || retainedQueueFamilyIndexCount > static_cast<usize>(Limit<u32>::s_Max))
        return false;
    return admission.queueFamilyIndexCount <= static_cast<usize>(Limit<u32>::s_Max) - retainedQueueFamilyIndexCount;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuGraphResourceId> GpuTaskGraph::importResource(const GpuGraphResourceDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!desc.identity || desc.markerLabel.empty() || desc.type >= GpuGraphResourceType::kCount)
        return MakeUnexpected(Failure{});

    GpuGraphResourceImportIndex::ResourceLookupHint lookupHint;
    const u32 resourceIndex = m_resourceImportIndexes.findResourceIdentity(m_resources, desc.identity, &lookupHint);
    if(resourceIndex != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        if(!__hidden_gpu_task_graph_imports::CompatibleResourceMetadata(resourceAt(resourceIndex), desc))
            return MakeUnexpected(Failure{});
        return GpuGraphResourceId{ .generation = m_generation, .index = resourceIndex };
    }

    return appendResourceWithinMutation(desc, nullptr, {}, mutation, &lookupHint);
}

Expected<GpuGraphResourceId> GpuTaskGraph::importTextureWithinMutation(
    const TextureHandle& texture,
    const GpuGraphResourceDesc& desc,
    const DeclarationMutationScope& mutation
){
    if(!texture || !desc.identity || desc.markerLabel.empty() || desc.type != GpuGraphResourceType::Texture)
        return MakeUnexpected(Failure{});
    if(!texture->descriptionMatchesCreation())
        return MakeUnexpected(Failure{});

    const TextureDesc& textureDesc = texture->getCreationDescription();
    const ResourceQueueAdmissionSnapshot queueAdmission = texture->getQueueAdmissionSnapshot();
    if(!__hidden_gpu_task_graph_imports::CompatibleQueueAdmission(queueAdmission, textureDesc.queueSharing, m_queueFamilyIndices.size()))
        return MakeUnexpected(Failure{});
    if(!__hidden_gpu_task_graph_imports::CompatibleRetainedExternalFinalState(textureDesc.keepInitialState, textureDesc.initialState, desc.externalFinalState))
        return MakeUnexpected(Failure{});

    GpuGraphResourceDesc resolvedDesc = desc;
    if(!resolvedDesc.hasExplicitInitialState && resolvedDesc.initialState == ResourceStates::Unknown){
        resolvedDesc.initialState = texture->resolveTaskGraphImportInitialState();
    }
    if(resolvedDesc.queueSharing != ResourceQueueSharing::Exclusive && resolvedDesc.queueSharing != textureDesc.queueSharing)
        return MakeUnexpected(Failure{});
    resolvedDesc.queueSharing = textureDesc.queueSharing;

    GpuGraphResourceImportIndex::ResourceLookupHint lookupHint;
    const ResourceImportMatch match = m_resourceImportIndexes.findResourceImportMatch(m_resources, &resolvedDesc.identity.identityHash(), { texture.get(), GpuGraphResourceType::Texture }, &lookupHint);
    if(match.index != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        if(!match.samePointer || !__hidden_gpu_task_graph_imports::CompatibleResourceMetadata(resourceAt(match.index), resolvedDesc))
            return MakeUnexpected(Failure{});
        return GpuGraphResourceId{ .generation = m_generation, .index = match.index };
    }

    return appendResourceWithinMutation(resolvedDesc, &queueAdmission, ResourceBinding{ .texture = &texture, .deviceGeneration = texture->getDeviceGeneration() }, mutation, &lookupHint);
}

Expected<GpuGraphResourceId> GpuTaskGraph::importTexture(const TextureHandle& texture, const GpuGraphResourceDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});
    return importTextureWithinMutation(texture, desc, mutation);
}

Expected<GpuGraphResourceId> GpuTaskGraph::importBufferWithinMutation(
    const BufferHandle& buffer,
    const GpuGraphResourceDesc& desc,
    const DeclarationMutationScope& mutation
){
    if(!buffer || !buffer->descriptionMatchesCreation() || !desc.identity || desc.markerLabel.empty() || desc.type != GpuGraphResourceType::Buffer)
        return MakeUnexpected(Failure{});

    const BufferDesc& bufferDesc = buffer->getCreationDescription();
    const ResourceQueueAdmissionSnapshot queueAdmission = buffer->getQueueAdmissionSnapshot();
    if(!__hidden_gpu_task_graph_imports::CompatibleQueueAdmission(queueAdmission, bufferDesc.queueSharing, m_queueFamilyIndices.size()))
        return MakeUnexpected(Failure{});
    if(!__hidden_gpu_task_graph_imports::CompatibleRetainedExternalFinalState(bufferDesc.keepInitialState, bufferDesc.initialState, desc.externalFinalState))
        return MakeUnexpected(Failure{});

    GpuGraphResourceDesc resolvedDesc = desc;
    if(!resolvedDesc.hasExplicitInitialState && resolvedDesc.initialState == ResourceStates::Unknown)
        resolvedDesc.initialState = buffer->resolveTaskGraphImportInitialState();
    if(resolvedDesc.queueSharing != ResourceQueueSharing::Exclusive && resolvedDesc.queueSharing != bufferDesc.queueSharing)
        return MakeUnexpected(Failure{});
    resolvedDesc.queueSharing = bufferDesc.queueSharing;

    GpuGraphResourceImportIndex::ResourceLookupHint lookupHint;
    const ResourceImportMatch match = m_resourceImportIndexes.findResourceImportMatch(m_resources, &resolvedDesc.identity.identityHash(), { buffer.get(), GpuGraphResourceType::Buffer }, &lookupHint);
    if(match.index != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        if(!match.samePointer || !__hidden_gpu_task_graph_imports::CompatibleResourceMetadata(resourceAt(match.index), resolvedDesc))
            return MakeUnexpected(Failure{});
        return GpuGraphResourceId{ .generation = m_generation, .index = match.index };
    }

    return appendResourceWithinMutation(resolvedDesc, &queueAdmission, ResourceBinding{ .buffer = &buffer, .deviceGeneration = buffer->getDeviceGeneration() }, mutation, &lookupHint);
}

Expected<GpuGraphResourceId> GpuTaskGraph::importBuffer(const BufferHandle& buffer, const GpuGraphResourceDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});
    return importBufferWithinMutation(buffer, desc, mutation);
}

Expected<GpuGraphResourceId> GpuTaskGraph::ensureTextureImported(const TextureHandle& texture, const GpuGraphResourceDesc& fallbackDesc){
    if(!texture)
        return MakeUnexpected(Failure{});

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    const ResourceImportMatch match = m_resourceImportIndexes.findResourceImportMatch(
        m_resources,
        nullptr,
        { texture.get(), GpuGraphResourceType::Texture }
    );
    if(match.index != GpuGraphResourceImportIndex::s_InvalidImportIndex)
        return GpuGraphResourceId{ .generation = m_generation, .index = match.index };

    return importTextureWithinMutation(texture, fallbackDesc, mutation);
}

Expected<GpuGraphResourceId> GpuTaskGraph::ensureBufferImported(const BufferHandle& buffer, const GpuGraphResourceDesc& fallbackDesc){
    if(!buffer)
        return MakeUnexpected(Failure{});

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    const ResourceImportMatch match = m_resourceImportIndexes.findResourceImportMatch(
        m_resources,
        nullptr,
        { buffer.get(), GpuGraphResourceType::Buffer }
    );
    if(match.index != GpuGraphResourceImportIndex::s_InvalidImportIndex)
        return GpuGraphResourceId{ .generation = m_generation, .index = match.index };

    return importBufferWithinMutation(buffer, fallbackDesc, mutation);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuGraphResourceId GpuTaskGraph::findImportedTextureResource(const Texture* const texture)const noexcept{
    if(!texture)
        return {};
    const auto match = m_resourceImportIndexes.findResourceImportMatch(m_resources, nullptr, { texture, GpuGraphResourceType::Texture });
    return match.index == GpuGraphResourceImportIndex::s_InvalidImportIndex ? GpuGraphResourceId{} : GpuGraphResourceId{ .generation = m_generation, .index = match.index };
}

GpuGraphResourceId GpuTaskGraph::findImportedBufferResource(const Buffer* const buffer)const noexcept{
    if(!buffer)
        return {};
    const auto match = m_resourceImportIndexes.findResourceImportMatch(m_resources, nullptr, { buffer, GpuGraphResourceType::Buffer });
    return match.index == GpuGraphResourceImportIndex::s_InvalidImportIndex ? GpuGraphResourceId{} : GpuGraphResourceId{ .generation = m_generation, .index = match.index };
}

GpuGraphResourceId GpuTaskGraph::findImportedAccelStructResource(const RayTracingAccelStruct* const accelStruct)const noexcept{
    if(!accelStruct)
        return {};
    const auto match = m_resourceImportIndexes.findResourceImportMatch(m_resources, nullptr, { accelStruct, GpuGraphResourceType::AccelStruct });
    return match.index == GpuGraphResourceImportIndex::s_InvalidImportIndex ? GpuGraphResourceId{} : GpuGraphResourceId{ .generation = m_generation, .index = match.index };
}

GpuGraphResourceId GpuTaskGraphDeclarationReadView::findImportedTexture(const TextureHandle& texture)const noexcept{
    if(!m_graph || !texture)
        return {};
    const auto match = m_graph->m_resourceImportIndexes.findResourceImportMatch(m_graph->m_resources, nullptr, { texture.get(), GpuGraphResourceType::Texture });
    return match.index == GpuGraphResourceImportIndex::s_InvalidImportIndex ? GpuGraphResourceId{} : GpuGraphResourceId{ .generation = m_graph->m_generation, .index = match.index };
}

GpuGraphResourceId GpuTaskGraphDeclarationReadView::findImportedBuffer(const BufferHandle& buffer)const noexcept{
    return m_graph ? m_graph->findImportedBufferResource(buffer.get()) : GpuGraphResourceId{};
}

GpuGraphResourceId GpuTaskGraphDeclarationReadView::findImportedAccelStruct(const RayTracingAccelStructHandle& accelStruct)const noexcept{
    return m_graph ? m_graph->findImportedAccelStructResource(accelStruct.get()) : GpuGraphResourceId{};
}

const GpuPresentEndpoint* GpuTaskGraphDeclarationReadView::presentEndpoint()const & noexcept{
    return m_graph && m_graph->m_hasPresentEndpoint ? &m_graph->m_presentEndpoint : nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuGraphResourceId> GpuTaskGraph::importAccelStruct(const RayTracingAccelStructHandle& accelStruct, const GpuGraphResourceDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!accelStruct || !desc.identity || desc.markerLabel.empty() || desc.type != GpuGraphResourceType::AccelStruct)
        return MakeUnexpected(Failure{});

    const ResourceQueueSharing::Mask creationQueueSharing = accelStruct->getCreationQueueSharing();
    if(!accelStruct->queueSharingMatchesCreation())
        return MakeUnexpected(Failure{});
    const Buffer* const backingBuffer = accelStruct->getBackingBuffer();
    ResourceQueueAdmissionSnapshot queueAdmission;
    if(backingBuffer){
        const BufferDesc& backingBufferDesc = backingBuffer->getCreationDescription();
        queueAdmission = backingBuffer->getQueueAdmissionSnapshot();
        if(
            !backingBuffer->descriptionMatchesCreation()
            || backingBufferDesc.queueSharing != creationQueueSharing
            || !__hidden_gpu_task_graph_imports::CompatibleQueueAdmission(queueAdmission, creationQueueSharing, m_queueFamilyIndices.size())
            || !__hidden_gpu_task_graph_imports::CompatibleRetainedExternalFinalState(backingBufferDesc.keepInitialState, backingBufferDesc.initialState, desc.externalFinalState)
        )
            return MakeUnexpected(Failure{});
    }

    GpuGraphResourceDesc resolvedDesc = desc;
    if(backingBuffer && !resolvedDesc.hasExplicitInitialState && resolvedDesc.initialState == ResourceStates::Unknown)
        resolvedDesc.initialState = backingBuffer->resolveTaskGraphImportInitialState();
    if(resolvedDesc.queueSharing != ResourceQueueSharing::Exclusive && resolvedDesc.queueSharing != creationQueueSharing)
        return MakeUnexpected(Failure{});
    resolvedDesc.queueSharing = creationQueueSharing;

    GpuGraphResourceImportIndex::ResourceLookupHint lookupHint;
    const ResourceImportMatch match = m_resourceImportIndexes.findResourceImportMatch(m_resources, &resolvedDesc.identity.identityHash(), { accelStruct.get(), GpuGraphResourceType::AccelStruct }, &lookupHint);
    if(match.index != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        if(!match.samePointer || !__hidden_gpu_task_graph_imports::CompatibleResourceMetadata(resourceAt(match.index), resolvedDesc))
            return MakeUnexpected(Failure{});
        return GpuGraphResourceId{ .generation = m_generation, .index = match.index };
    }

    return appendResourceWithinMutation(resolvedDesc, backingBuffer ? &queueAdmission : nullptr, ResourceBinding{ .accelStruct = &accelStruct, .deviceGeneration = accelStruct->getDeviceGeneration() }, mutation, &lookupHint);
}

Expected<GpuGraphResourceId> GpuTaskGraph::importHazardDomain(const GpuGraphResourceDesc& desc){
    if(desc.type != GpuGraphResourceType::HazardDomain)
        return MakeUnexpected(Failure{});
    return importResource(desc);
}

Expected<GpuGraphResourceSetId> GpuTaskGraph::importResourceSet(const GpuGraphResourceSetDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!desc.identity || desc.markerLabel.empty() || (desc.memberCount != 0u && !desc.members))
        return MakeUnexpected(Failure{});

    GpuGraphResourceImportIndex::ResourceSetLookupHint lookupHint;
    const u32 resourceSetIndex = m_resourceImportIndexes.findResourceSetIdentity(m_resourceSets, desc.identity, &lookupHint);
    if(resourceSetIndex != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        const GpuTaskGraphResourceSetView existing = resourceSetAt(resourceSetIndex);
        if(existing.memberCount != desc.memberCount)
            return MakeUnexpected(Failure{});
        for(usize memberIndex = 0u; memberIndex < desc.memberCount; ++memberIndex){
            if(existing.members[memberIndex] != desc.members[memberIndex])
                return MakeUnexpected(Failure{});
        }
        return existing.id;
    }

    return appendResourceSet(desc, &lookupHint);
}

b8 GpuTaskGraph::declarePresentEndpoint(const GpuPresentEndpoint& endpoint){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return false;

    if(m_hasPresentEndpoint || !validTask(endpoint.producer) || !validResource(endpoint.backBuffer))
        return false;

    m_presentEndpoint = endpoint;
    bumpDeclarationRevision();
    m_hasPresentEndpoint = true;
    return true;
}

b8 GpuTaskGraph::collectBindlessResourceUsesImpl(
    const GpuDescriptorHeap& heap,
    const Span<const GpuResourceBinding> bindings,
    const Buffer* const indirectBuffer,
    const BufferRange indirectRange,
    const Span<const GpuTaskResourceUse> existingUses,
    Vector<GpuTaskResourceUse, Alloc::ScratchArena>& outUses
)const{
    const GpuTaskGraphDeclarationReadView declarations(*this);
    if(!declarations.valid())
        return false;

    Alloc::ScratchArena scratchArena(s_DeclarationScratchArena);
    outUses.clear();
    outUses.reserve(existingUses.size() + bindings.size() + (indirectBuffer ? 1u : 0u));
    for(const GpuTaskResourceUse& existing : existingUses){
        if(!__hidden_gpu_task_graph_imports::InsertMergedGraphResourceUse(outUses, scratchArena, declarations, existing))
            return false;
    }

    if(indirectBuffer){
        const ResourcePointerKey indirectKey{ indirectBuffer, GpuGraphResourceType::Buffer };
        const ResourceImportMatch indirectMatch = m_resourceImportIndexes.findResourceImportMatch(m_resources, nullptr, indirectKey);
        if(indirectMatch.index == GpuGraphResourceImportIndex::s_InvalidImportIndex)
            return false;
        const BufferDesc& indirectDesc = indirectBuffer->getCreationDescription();
        if(
            !indirectRange.hasExtent()
            || indirectRange.byteOffset >= indirectDesc.byteSize
            || (indirectRange.byteSize != BufferRange::s_AllBytes && indirectRange.byteSize > indirectDesc.byteSize - indirectRange.byteOffset)
        )
            return false;
        const BufferRange resolvedIndirect = indirectRange.resolve(indirectDesc);
        if(!resolvedIndirect.hasExtent())
            return false;
        GpuTaskResourceRange indirectResourceRange{};
        if(resolvedIndirect.byteOffset != 0u || resolvedIndirect.byteSize != indirectDesc.byteSize)
            indirectResourceRange.bufferRange = resolvedIndirect;
        const GpuTaskResourceUse indirectUse{
            .resource = GpuGraphResourceId{ .generation = m_generation, .index = indirectMatch.index },
            .range = indirectResourceRange,
            .requiredState = ResourceStates::IndirectArgument,
            .access = GpuTaskResourceAccess::Read,
        };
        if(!__hidden_gpu_task_graph_imports::InsertMergedGraphResourceUse(outUses, scratchArena, declarations, indirectUse))
            return false;
    }

    if(bindings.empty())
        return true;

    usize expectedResolvedCount = 0u;
    for(const GpuResourceBinding& binding : bindings){
        if(binding.kind == GpuResourceKind::Sampler || binding.kind == GpuResourceKind::SamplerComparison)
            continue;
        if(binding.kind == GpuResourceKind::DeviceAddress){
            if(binding.deviceAddress == 0u)
                continue;
        }
        else if(binding.kind == GpuResourceKind::IndirectBuffer){
            if(binding.slot == Limit<u32>::s_Max && binding.deviceAddress == 0u)
                continue;
        }
        else if(binding.slot == Limit<u32>::s_Max){
            continue;
        }
        ++expectedResolvedCount;
    }
    if(expectedResolvedCount == 0u)
        return true;

    Vector<GpuDescriptorHeap::ResolvedBindlessResource, Alloc::ScratchArena> resolved(scratchArena);
    if(!heap.resolveBindlessResources(bindings, resolved))
        return false;
    if(resolved.size() != expectedResolvedCount)
        return false;

    for(const GpuDescriptorHeap::ResolvedBindlessResource& entry : resolved){
        ResourcePointerKey pointerKey{};
        if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Buffer){
            if(!entry.buffer)
                return false;
            pointerKey = ResourcePointerKey{ entry.buffer.get(), GpuGraphResourceType::Buffer };
        }
        else if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Texture){
            if(!entry.texture)
                return false;
            pointerKey = ResourcePointerKey{ entry.texture.get(), GpuGraphResourceType::Texture };
        }
        else if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::AccelStruct){
            if(!entry.accelStruct)
                return false;
            pointerKey = ResourcePointerKey{ entry.accelStruct.get(), GpuGraphResourceType::AccelStruct };
        }
        else{
            return false;
        }

        const ResourceImportMatch match = m_resourceImportIndexes.findResourceImportMatch(m_resources, nullptr, pointerKey);
        if(match.index == GpuGraphResourceImportIndex::s_InvalidImportIndex)
            return false;

        GpuTaskResourceRange range{};
        if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Buffer){
            const BufferRange resolvedRange = entry.bufferRange.resolve(entry.buffer->getCreationDescription());
            const u64 wholeByteSize = entry.buffer->getCreationDescription().byteSize;
            if(resolvedRange.byteOffset != 0u || (resolvedRange.byteSize != BufferRange::s_AllBytes && resolvedRange.byteSize != wholeByteSize))
                range.bufferRange = resolvedRange;
        }
        else if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Texture){
            range.textureSubresources = entry.textureSubresources;
        }

        GpuTaskResourceAccess::Enum access = GpuTaskResourceAccess::Read;
        if(entry.kind != GpuDescriptorHeap::ResolvedBindlessResource::Kind::AccelStruct){
            if(entry.access == GpuResourceAccess::Write)
                access = GpuTaskResourceAccess::Write;
            else if(entry.access == GpuResourceAccess::ReadWrite)
                access = GpuTaskResourceAccess::ReadWrite;
        }

        const GpuTaskResourceUse use{
            .resource = GpuGraphResourceId{ .generation = m_generation, .index = match.index },
            .range = range,
            .requiredState = entry.targetState,
            .access = access,
        };
        if(!__hidden_gpu_task_graph_imports::InsertMergedGraphResourceUse(outUses, scratchArena, declarations, use))
            return false;
    }
    return true;
}

Expected<b8> GpuTaskGraph::hasPendingResourceHazard(
    const GpuDescriptorHeap& heap,
    const Span<const GpuResourceBinding> bindings,
    const Span<const GpuTaskResourceUse> pendingUses
)const{
    const GpuTaskGraphDeclarationReadView declarations(*this);
    if(!declarations.valid())
        return MakeUnexpected(Failure{});
    const usize taskCount = declarations.taskCount();
    if((taskCount == 0u && pendingUses.empty()) || bindings.empty())
        return false;

    Alloc::ScratchArena scratchArena(s_DeclarationScratchArena);
    Vector<GpuDescriptorHeap::ResolvedBindlessResource, Alloc::ScratchArena> resolved(scratchArena);
    if(!heap.resolveBindlessResources(bindings, resolved))
        return MakeUnexpected(Failure{});

    struct CandidateUse{
        GpuGraphResourceId resource;
        GpuGraphResourceType::Enum type = GpuGraphResourceType::Buffer;
        BufferRange bufferRange{};
        TextureSubresourceSet textureSubresources{};
        b8 isWrite = false;
    };
    Vector<CandidateUse, Alloc::ScratchArena> candidateUses(scratchArena);
    candidateUses.reserve(resolved.size());
    for(const GpuDescriptorHeap::ResolvedBindlessResource& entry : resolved){
        ResourcePointerKey pointerKey{};
        CandidateUse candidate{};
        if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Buffer && entry.buffer){
            pointerKey = ResourcePointerKey{ entry.buffer.get(), GpuGraphResourceType::Buffer };
            candidate.type = GpuGraphResourceType::Buffer;
            candidate.bufferRange = entry.bufferRange.resolve(entry.buffer->getCreationDescription());
            candidate.isWrite = entry.isWrite;
        }
        else if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::Texture && entry.texture){
            pointerKey = ResourcePointerKey{ entry.texture.get(), GpuGraphResourceType::Texture };
            candidate.type = GpuGraphResourceType::Texture;
            candidate.textureSubresources = entry.textureSubresources.resolve(entry.texture->getCreationDescription(), TextureSubresourceMipResolve::Range);
            candidate.isWrite = entry.isWrite;
        }
        else if(entry.kind == GpuDescriptorHeap::ResolvedBindlessResource::Kind::AccelStruct && entry.accelStruct){
            pointerKey = ResourcePointerKey{ entry.accelStruct.get(), GpuGraphResourceType::AccelStruct };
            candidate.type = GpuGraphResourceType::AccelStruct;
            candidate.isWrite = false;
        }
        else{
            continue;
        }

        const ResourceImportMatch match = m_resourceImportIndexes.findResourceImportMatch(m_resources, nullptr, pointerKey);
        if(match.index == GpuGraphResourceImportIndex::s_InvalidImportIndex)
            continue;
        candidate.resource = GpuGraphResourceId{ .generation = m_generation, .index = match.index };
        candidateUses.push_back(candidate);
    }
    if(candidateUses.empty())
        return false;

    const auto conflicts = [&](const Span<const GpuTaskResourceUse> priorUses){
        for(const GpuTaskResourceUse& prior : priorUses){
            for(const CandidateUse& candidate : candidateUses){
                if(candidate.resource != prior.resource)
                    continue;
                if(prior.access == GpuTaskResourceAccess::Read && !candidate.isWrite)
                    continue;
                if(candidate.type == GpuGraphResourceType::Buffer){
                    const Buffer* const buf = declarations.bufferForResource(candidate.resource);
                    const BufferRange priorRange = buf ? prior.range.bufferRange.resolve(buf->getCreationDescription()) : prior.range.bufferRange;
                    if(!priorRange.overlaps(candidate.bufferRange))
                        continue;
                }
                else if(candidate.type == GpuGraphResourceType::Texture){
                    const Texture* const tex = declarations.textureForResource(candidate.resource);
                    const TextureSubresourceSet priorSub = tex ? prior.range.textureSubresources.resolve(tex->getCreationDescription(), TextureSubresourceMipResolve::Range) : prior.range.textureSubresources;
                    if(
                        !priorSub.hasExtent()
                        || !candidate.textureSubresources.hasExtent()
                        || static_cast<u64>(priorSub.baseMipLevel) >= candidate.textureSubresources.mipEnd()
                        || static_cast<u64>(candidate.textureSubresources.baseMipLevel) >= priorSub.mipEnd()
                        || static_cast<u64>(priorSub.baseArraySlice) >= candidate.textureSubresources.arrayEnd()
                        || static_cast<u64>(candidate.textureSubresources.baseArraySlice) >= priorSub.arrayEnd()
                    )
                        continue;
                }
                return true;
            }
        }
        return false;
    };
    if(conflicts(pendingUses))
        return true;
    for(usize ti = 0u; ti < taskCount; ++ti){
        const GpuTaskGraphTaskView task = declarations.taskAt(ti);
        if(conflicts(Span<const GpuTaskResourceUse>(task.resourceUses, task.resourceUseCount)))
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

