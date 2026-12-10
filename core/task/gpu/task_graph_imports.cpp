// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"

#include <core/graphics/backend_selection/backend.h>

#include <global/allocation_size.h>
#include <global/hash_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_imports{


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

Expected<GpuGraphResourceId> GpuTaskGraph::importTexture(const TextureHandle& texture, const GpuGraphResourceDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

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

Expected<GpuGraphResourceId> GpuTaskGraph::importBuffer(const BufferHandle& buffer, const GpuGraphResourceDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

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
    void(*const mergeFn)(void* userData, const GpuTaskResourceUse& use),
    void* const userData
)const{
    if(!mergeFn)
        return false;
    if(bindings.empty())
        return true;

    usize expectedResolvedCount = 0u;
    for(const GpuResourceBinding& binding : bindings){
        if(binding.kind == GpuResourceKind::Sampler || binding.kind == GpuResourceKind::SamplerComparison)
            continue;
        if(binding.slot == Limit<u32>::s_Max)
            continue;
        ++expectedResolvedCount;
    }
    if(expectedResolvedCount == 0u)
        return true;

    const GpuTaskGraphDeclarationReadView declarations(*this);
    if(!declarations.valid())
        return false;

    Alloc::ScratchArena scratchArena(s_DeclarationScratchArena);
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
        mergeFn(userData, use);
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

