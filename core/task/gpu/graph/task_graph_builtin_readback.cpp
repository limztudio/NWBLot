// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"
#include "task_graph_builtin_internal.h"

#include <core/task/gpu/compiler/compiled_graph.h>
#include <core/task/gpu/capture/command_ir.h>
#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/backend_selection/texture_copy_contract.h>
#include <core/graphics/rhi/command.h>
#include <core/graphics/rhi/queue_sharing.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_builtin_readback{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ReadbackBufferPayload{
    GpuGraphResourceId sourceResource;
    BufferHandle source;
    u64 sourceOffsetBytes = 0u;
    GpuGraphResourceId destinationResource;
    BufferHandle stagingBuffer;
    u64 destinationOffsetBytes = 0u;
    u64 dataSizeBytes = 0u;
    GpuTaskLifecycleHooks hooks;
    QueueSubmissionToken* acceptedToken = nullptr;
};

struct ReadbackBufferTask : public GpuTaskGraphBuiltinDetail::HookedSingletonTokenTaskBase<ReadbackBufferPayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.source && payload.stagingBuffer && payload.dataSizeBytes != 0u);
        if(payload.hooks.record && !payload.hooks.record(commandList, context))
            return false;
        if(context.commandIrCapture){
            if(!payload.destinationResource.valid())
                return false;
            if(!context.commandIrCapture->captureCopyBuffer(context.task, context.packet, context.queue, payload.sourceResource, payload.sourceOffsetBytes, payload.destinationResource, payload.destinationOffsetBytes, payload.dataSizeBytes))
                return false;
        }
        commandList.endRenderPass();
        commandList.copyBuffer(*payload.stagingBuffer, *payload.source, payload.destinationOffsetBytes, payload.sourceOffsetBytes, payload.dataSizeBytes);
        return !commandList.commandRecordingFailed();
    }
};

struct ReadbackTexturePayload{
    TextureHandle source;
    TextureSlice sourceSlice;
    StagingTextureHandle stagingTexture;
    TextureSlice destinationSlice;
    QueueSubmissionToken* acceptedToken = nullptr;
};

struct ReadbackTextureTask : public GpuTaskGraphBuiltinDetail::SingletonTokenTaskBase<ReadbackTexturePayload>{
    [[nodiscard]] static b8 Record(const Payload& payload, const GpuTaskRecordContext& context, CommandList& commandList){
        FOUNDATION_ASSERT(payload.source && payload.stagingTexture);
        if(context.commandIrCapture)
            return false;
        commandList.endRenderPass();
        commandList.copyTexture(*payload.stagingTexture, *payload.source, payload.destinationSlice, payload.sourceSlice);
        return !commandList.commandRecordingFailed();
    }
};

[[nodiscard]] static b8 RestrictCommandsToStagingQueueSharing(const ResourceQueueSharing::Mask queueSharing, GpuTaskCommandRequirements& commands)noexcept{
    if(queueSharing == ResourceQueueSharing::Exclusive){
        commands.requiredCapabilities |= GpuQueueCapability::Graphics;
        commands.alternativeCapabilities = GpuQueueCapability::None;
        commands.requiresPrimaryGraphicsQueue = true;
        return true;
    }

    const b8 admitsGraphics = ResourceQueueSharing::IncludesQueueClass(queueSharing, CommandQueue::Graphics);
    const b8 admitsCompute = ResourceQueueSharing::IncludesQueueClass(queueSharing, CommandQueue::Compute);
    const b8 admitsTransfer = ResourceQueueSharing::IncludesQueueClass(queueSharing, CommandQueue::Transfer);

    if((commands.requiredCapabilities & GpuQueueCapability::Graphics) != GpuQueueCapability::None)
        return admitsGraphics;

    if(commands.alternativeCapabilities == (GpuQueueCapability::Compute | GpuQueueCapability::Graphics)){
        if(!admitsGraphics && !admitsCompute)
            return false;
        if(!admitsCompute){
            commands.requiredCapabilities |= GpuQueueCapability::Graphics;
            commands.alternativeCapabilities = GpuQueueCapability::None;
        }
        else if(!admitsGraphics){
            commands.requiredCapabilities |= GpuQueueCapability::Compute;
            commands.alternativeCapabilities = GpuQueueCapability::None;
        }
        return true;
    }

    if(!admitsTransfer){
        if(admitsGraphics && admitsCompute)
            commands.alternativeCapabilities = GpuQueueCapability::Compute | GpuQueueCapability::Graphics;
        else if(admitsGraphics)
            commands.requiredCapabilities |= GpuQueueCapability::Graphics;
        else if(admitsCompute)
            commands.requiredCapabilities |= GpuQueueCapability::Compute;
        else
            return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuReadbackBufferTaskDesc::GpuReadbackBufferTaskDesc(const GpuReadbackBufferTaskDesc&) = default;
GpuReadbackBufferTaskDesc::GpuReadbackBufferTaskDesc(GpuReadbackBufferTaskDesc&&)noexcept = default;
GpuReadbackBufferTaskDesc::~GpuReadbackBufferTaskDesc()noexcept = default;
GpuReadbackBufferTaskDesc& GpuReadbackBufferTaskDesc::operator=(const GpuReadbackBufferTaskDesc&) = default;
GpuReadbackBufferTaskDesc& GpuReadbackBufferTaskDesc::operator=(GpuReadbackBufferTaskDesc&&)noexcept = default;

GpuReadbackBufferTaskDesc& GpuReadbackBufferTaskDesc::setStagingBuffer(const BufferHandle& value)noexcept{
    stagingBuffer = value;
    return *this;
}

GpuReadbackTextureTaskDesc::GpuReadbackTextureTaskDesc(const GpuReadbackTextureTaskDesc&) = default;
GpuReadbackTextureTaskDesc::GpuReadbackTextureTaskDesc(GpuReadbackTextureTaskDesc&&)noexcept = default;
GpuReadbackTextureTaskDesc::~GpuReadbackTextureTaskDesc()noexcept = default;
GpuReadbackTextureTaskDesc& GpuReadbackTextureTaskDesc::operator=(const GpuReadbackTextureTaskDesc&) = default;
GpuReadbackTextureTaskDesc& GpuReadbackTextureTaskDesc::operator=(GpuReadbackTextureTaskDesc&&)noexcept = default;

GpuReadbackTextureTaskDesc& GpuReadbackTextureTaskDesc::setStagingTexture(const StagingTextureHandle& value)noexcept{
    stagingTexture = value;
    return *this;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuTaskId> GpuTaskGraph::addReadbackBufferTask(const GpuTaskDesc& desc, const GpuReadbackBufferTaskDesc& readbackDesc){
    if(readbackDesc.acceptedToken)
        *readbackDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!GpuTaskGraphBuiltinDetail::BuiltinDeclarationHasNoCallerResourceUses(desc) || !validResource(readbackDesc.source) || !readbackDesc.stagingBuffer || readbackDesc.dataSizeBytes == 0u)
        return MakeUnexpected(Failure{});

    const GpuGraphResourceNode& sourceResource = m_resources[readbackDesc.source.index];
    if(sourceResource.type != GpuGraphResourceType::Buffer || !sourceResource.buffer)
        return MakeUnexpected(Failure{});

    const BufferDesc& sourceDesc = sourceResource.buffer->getCreationDescription();
    const BufferDesc& stagingDesc = readbackDesc.stagingBuffer->getCreationDescription();
    if(
        stagingDesc.cpuAccess != CpuAccessMode::Read
        || readbackDesc.stagingBuffer.get() == sourceResource.buffer.get()
        || readbackDesc.stagingBuffer->getDeviceGeneration() != sourceResource.deviceGeneration
        || !GpuTaskGraphBuiltinDetail::BuiltInTaskCanMaterializeRetainedState(sourceDesc, sourceResource.initialState, sourceResource.externalFinalState)
        || !GpuTaskGraphBuiltinDetail::IsValidBufferSubrange(sourceDesc, readbackDesc.sourceOffsetBytes, readbackDesc.dataSizeBytes)
        || !GpuTaskGraphBuiltinDetail::IsValidBufferSubrange(stagingDesc, readbackDesc.destinationOffsetBytes, readbackDesc.dataSizeBytes)
    )
        return MakeUnexpected(Failure{});

    const BufferHandle sourceBuffer = sourceResource.buffer;
    GpuTaskCommandRequirements commands = readbackDesc.commands;
    commands.requiredCapabilities |= GpuQueueCapability::Transfer;

    GpuGraphResourceId destinationResource = findImportedBufferResource(readbackDesc.stagingBuffer.get());
    if(destinationResource.valid()){
        if(destinationResource == readbackDesc.source)
            return MakeUnexpected(Failure{});
        const GpuGraphResourceNode& destNode = m_resources[destinationResource.index];
        if(!GpuTaskGraphBuiltinDetail::BuiltInTaskCanMaterializeRetainedState(stagingDesc, destNode.initialState, destNode.externalFinalState))
            return MakeUnexpected(Failure{});
    }
    else{
        if(!desc.identity || !readbackDesc.stagingBuffer->descriptionMatchesCreation())
            return MakeUnexpected(Failure{});
        if(!__hidden_gpu_task_graph_builtin_readback::RestrictCommandsToStagingQueueSharing(stagingDesc.queueSharing, commands))
            return MakeUnexpected(Failure{});
        const ResourceQueueAdmissionSnapshot stagingQueueAdmission = readbackDesc.stagingBuffer->getQueueAdmissionSnapshot();
        if(!stagingQueueAdmission.valid() || stagingQueueAdmission.admittedQueueClasses != stagingDesc.queueSharing || stagingQueueAdmission.queueFamilyIndexCount > static_cast<usize>(Limit<u32>::s_Max) - m_queueFamilyIndices.size())
            return MakeUnexpected(Failure{});
        const Expected<Name> stagingIdentity = DeriveName(desc.identity, AStringView(".staging"));
        if(!stagingIdentity || m_resourceImportIndexes.findResourceIdentity(m_resources, *stagingIdentity) != GpuGraphResourceImportIndex::s_InvalidImportIndex)
            return MakeUnexpected(Failure{});
        GpuGraphResourceDesc autoDesc;
        autoDesc.setIdentity(*stagingIdentity)
            .setMarkerLabel(AStringView("ReadbackStaging"))
            .setType(GpuGraphResourceType::Buffer)
            .setInitialState(readbackDesc.stagingBuffer->resolveTaskGraphImportInitialState())
            .setExternalFinalState(stagingDesc.keepInitialState ? stagingDesc.initialState : ResourceStates::Unknown)
            .setQueueSharing(stagingDesc.queueSharing)
        ;
        const Expected<GpuGraphResourceId> importedStaging = appendResourceWithinMutation(
            autoDesc,
            &stagingQueueAdmission,
            ResourceBinding{ .buffer = &readbackDesc.stagingBuffer, .deviceGeneration = readbackDesc.stagingBuffer->getDeviceGeneration() },
            mutation,
            nullptr
        );
        if(!importedStaging)
            return MakeUnexpected(Failure{});
        destinationResource = *importedStaging;
    }

    using ReadbackTask = __hidden_gpu_task_graph_builtin_readback::ReadbackBufferTask;
    ReadbackTask::Payload* const payloadObject = NewArenaObject<ReadbackTask::Payload>(m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<ReadbackTask::Payload> payload(m_arena, payloadObject);
    payload->sourceResource = readbackDesc.source;
    payload->source = sourceBuffer;
    payload->sourceOffsetBytes = readbackDesc.sourceOffsetBytes;
    payload->destinationResource = destinationResource;
    payload->stagingBuffer = readbackDesc.stagingBuffer;
    payload->destinationOffsetBytes = readbackDesc.destinationOffsetBytes;
    payload->dataSizeBytes = readbackDesc.dataSizeBytes;
    payload->hooks = readbackDesc.hooks;
    payload->acceptedToken = readbackDesc.acceptedToken;

    GraphicsVector<GpuTaskResourceUse> resourceUses(m_arena);
    resourceUses.reserve(2u);
    resourceUses.push_back(GpuTaskResourceUse{
        .resource = readbackDesc.source,
        .range = GpuTaskResourceRange{ .bufferRange = BufferRange(readbackDesc.sourceOffsetBytes, readbackDesc.dataSizeBytes) },
        .requiredState = ResourceStates::CopySource,
        .access = GpuTaskResourceAccess::Read,
    });
    resourceUses.push_back(GpuTaskResourceUse{
        .resource = destinationResource,
        .range = GpuTaskResourceRange{ .bufferRange = BufferRange(readbackDesc.destinationOffsetBytes, readbackDesc.dataSizeBytes) },
        .requiredState = ResourceStates::CopyDest,
        .access = GpuTaskResourceAccess::Write,
    });

    GpuTaskDesc resolvedDesc = desc;
    resolvedDesc.setResourceUses(resourceUses);
    return appendBuiltinTaskWithinMutation<ReadbackTask>(payload, resolvedDesc, mutation, commands);
}

Expected<GpuTaskId> GpuTaskGraph::addReadbackTextureTask(const GpuTaskDesc& desc, const GpuReadbackTextureTaskDesc& readbackDesc){
    if(readbackDesc.acceptedToken)
        *readbackDesc.acceptedToken = {};

    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!GpuTaskGraphBuiltinDetail::BuiltinDeclarationHasNoCallerResourceUses(desc) || !validResource(readbackDesc.source) || !readbackDesc.stagingTexture)
        return MakeUnexpected(Failure{});

    const GpuGraphResourceNode& sourceResource = m_resources[readbackDesc.source.index];
    if(sourceResource.type != GpuGraphResourceType::Texture || !sourceResource.texture)
        return MakeUnexpected(Failure{});

    const TextureDesc& sourceDesc = sourceResource.texture->getCreationDescription();
    const TextureDesc& stagingDesc = readbackDesc.stagingTexture->getDescription();
    if(
        readbackDesc.stagingTexture->getCpuAccess() != CpuAccessMode::Read
        || readbackDesc.stagingTexture->getDeviceGeneration() != sourceResource.deviceGeneration
        || sourceDesc.sampleCount != 1u
        || !GpuTaskGraphBuiltinDetail::BuiltInTaskCanMaterializeRetainedState(sourceDesc, sourceResource.initialState, sourceResource.externalFinalState)
    )
        return MakeUnexpected(Failure{});

    const auto contract = GraphicsBackend::ResolveTextureCopyContract(sourceDesc, readbackDesc.sourceSlice, stagingDesc, readbackDesc.destinationSlice);
    if(!contract)
        return MakeUnexpected(Failure{});

    using ReadbackTask = __hidden_gpu_task_graph_builtin_readback::ReadbackTextureTask;
    ReadbackTask::Payload* const payloadObject = NewArenaObject<ReadbackTask::Payload>(m_arena);
    if(!payloadObject)
        return MakeUnexpected(Failure{});
    ProvisionalPayloadOwner<ReadbackTask::Payload> payload(m_arena, payloadObject);
    payload->source = sourceResource.texture;
    payload->sourceSlice = contract->sourceSlice;
    payload->stagingTexture = readbackDesc.stagingTexture;
    payload->destinationSlice = contract->destinationSlice;
    payload->acceptedToken = readbackDesc.acceptedToken;

    GpuTaskResourceUse sourceUse{
        .resource = readbackDesc.source,
        .range = GpuTaskResourceRange{ .textureSubresources = TextureSubresourceSet(contract->sourceSlice.mipLevel, 1u, contract->sourceSlice.arraySlice, 1u) },
        .requiredState = ResourceStates::CopySource,
        .access = GpuTaskResourceAccess::Read,
    };

    GpuTaskCommandRequirements commands;
    const FormatInfo& formatInfo = GetFormatInfo(sourceDesc.format);
    if(formatInfo.hasDepth || formatInfo.hasStencil || contract->queueRequirement == GraphicsBackend::TextureQueueRequirement::Graphics)
        commands.requiredCapabilities = GpuQueueCapability::Graphics;
    else if(contract->queueRequirement == GraphicsBackend::TextureQueueRequirement::ComputeOrGraphics)
        commands.alternativeCapabilities = GpuQueueCapability::Compute | GpuQueueCapability::Graphics;
    else
        commands.requiredCapabilities = GpuQueueCapability::Transfer;

    if(!__hidden_gpu_task_graph_builtin_readback::RestrictCommandsToStagingQueueSharing(stagingDesc.queueSharing, commands))
        return rejectInvalidBuiltinPayload<ReadbackTask>(payload);

    GpuTaskDesc resolvedDesc = desc;
    resolvedDesc.setResourceUses(Span<const GpuTaskResourceUse>(&sourceUse, 1u));
    return appendBuiltinTaskWithinMutation<ReadbackTask>(payload, resolvedDesc, mutation, commands);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

