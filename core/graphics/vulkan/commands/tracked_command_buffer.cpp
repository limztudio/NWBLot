// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include <core/common/log.h>

#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


TrackedCommandBuffer::~TrackedCommandBuffer()noexcept{
    abandonPendingAccelStructBuildCommits();

    if(m_cmdBuf && m_cmdPool){
        if(m_sharedCommandPoolMutex){
            NothrowScopedLock lock(*m_sharedCommandPoolMutex);

            m_context.deviceDispatch.vkFreeCommandBuffers(m_context.device, m_cmdPool, 1, &m_cmdBuf);
        }
        else
            m_context.deviceDispatch.vkFreeCommandBuffers(m_context.device, m_cmdPool, 1, &m_cmdBuf);
        m_cmdBuf = VK_NULL_HANDLE;
    }

    if(m_ownsCmdPool && m_cmdPool){
        m_context.deviceDispatch.vkDestroyCommandPool(m_context.device, m_cmdPool, m_context.allocationCallbacks);
    }
    m_cmdPool = VK_NULL_HANDLE;
    m_ownsCmdPool = false;

    clearTrackedReferences();
    m_queue.unregisterCommandBuffer(*this);
}

Expected<void, VkResult> TrackedCommandBuffer::initialize(const u32 queueFamilyIndex){
    if(m_ownsCmdPool){
        auto poolInfo = VulkanDetail::MakeVkStruct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
        poolInfo.queueFamilyIndex = queueFamilyIndex;
        poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT | VK_COMMAND_POOL_CREATE_TRANSIENT_BIT;

        const VkResult createResult = m_context.deviceDispatch.vkCreateCommandPool(m_context.device, &poolInfo, m_context.allocationCallbacks, &m_cmdPool);
        if(createResult != VK_SUCCESS){
            m_cmdPool = VK_NULL_HANDLE;
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create private command pool: {}"), ResultToString(createResult));
            return MakeUnexpected(createResult);
        }
    }
    else if(m_cmdPool == VK_NULL_HANDLE){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Cannot allocate a command buffer without a worker command pool."));
        return MakeUnexpected(VK_ERROR_INITIALIZATION_FAILED);
    }

    auto allocInfo = VulkanDetail::MakeVkStruct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    allocInfo.commandPool = m_cmdPool;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = 1;

    const VkResult allocateResult = m_context.deviceDispatch.vkAllocateCommandBuffers(m_context.device, &allocInfo, &m_cmdBuf);
    if(allocateResult != VK_SUCCESS){
        m_cmdBuf = VK_NULL_HANDLE;
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to allocate command buffer: {}"), ResultToString(allocateResult));
        if(m_ownsCmdPool)
            m_context.deviceDispatch.vkDestroyCommandPool(m_context.device, m_cmdPool, m_context.allocationCallbacks);
        m_cmdPool = VK_NULL_HANDLE;
        m_ownsCmdPool = false;
        return MakeUnexpected(allocateResult);
    }
    return {};
}

TrackedCommandBuffer::TimerQueryRecordingClaim& TrackedCommandBuffer::findOrAppendTimerQueryRecordingClaim(TimerQuery& query){
    m_pendingCommitFlags |= s_CommitTimerQueries;
    return m_timerQueryClaims.findOrAppendTimerQueryRecordingClaim(query);
}

TrackedCommandBuffer::TimerQueryRecordingClaim* TrackedCommandBuffer::findTimerQueryRecordingClaim(TimerQuery& query, const u64 generation)noexcept{
    return m_timerQueryClaims.findTimerQueryRecordingClaim(query, generation);
}

b8 TrackedCommandBuffer::validateTimerQueryRecordingClaims(const Queue& submissionQueue, const Span<const QueueSubmissionWait> localWaits, const Span<const NotNull<TrackedCommandBuffer*>> precedingCommandBuffers)const noexcept{
    return m_timerQueryClaims.validateTimerQueryRecordingClaims(submissionQueue, localWaits, precedingCommandBuffers);
}

void TrackedCommandBuffer::commitTimerQueryRecordingClaims(const QueueSubmissionToken& submissionToken)noexcept{
    m_timerQueryClaims.commitTimerQueryRecordingClaims(submissionToken);
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitTimerQueries);
}

void TrackedCommandBuffer::discardTimerQueryRecordingClaims()noexcept{
    m_timerQueryClaims.discardTimerQueryRecordingClaims();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitTimerQueries);
}

void TrackedCommandBuffer::commitRetainedBufferStateCommits()noexcept{
    static_assert(noexcept(m_resourceReferences.m_bufferStateCommits.clear()), "accepted buffer-state commit release must be non-throwing");
    for(const RetainedBufferStateCommit& commit : m_resourceReferences.m_bufferStateCommits){
        commit.buffer->setRetainedStateKnown(true);
    }
    m_resourceReferences.discardBufferStateCommits();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitBufferStates);
}

void TrackedCommandBuffer::appendRetainedTextureStateCommit(Texture& texture, const MipLevel mipLevel, const ArraySlice arraySlice){
    m_resourceReferences.retainTexture(texture);

    m_retainedTextureStateCommits.push_back(RetainedTextureStateCommit{ .texture = MakeNotNull(&texture), .mipLevel = mipLevel, .arraySlice = arraySlice, });
    m_pendingCommitFlags |= s_CommitTextureStates;
}

void TrackedCommandBuffer::commitRetainedTextureStateCommits()noexcept{
    static_assert(noexcept(m_retainedTextureStateCommits.clear()), "accepted texture-state commit release must be non-throwing");
    for(const RetainedTextureStateCommit& commit : m_retainedTextureStateCommits){
        commit.texture->setRetainedSubresourceStateKnown(commit.arraySlice, commit.mipLevel, true);
    }
    m_retainedTextureStateCommits.clear();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitTextureStates);
}

b8 TrackedCommandBuffer::appendPendingAccelStructBuildCommit(
    AccelStruct& accelStruct,
    const VkAccelerationStructureTypeKHR accelStructType,
    const VkBuildAccelerationStructureFlagsKHR buildFlags,
    const Span<const AccelStructGeometryBuildSignature> geometrySignatures,
    const TlasBuildReferences& buildReferences
){
    if(!m_accelStructJournal.appendPendingAccelStructBuildCommit(accelStruct, accelStructType, buildFlags, geometrySignatures, buildReferences))
        return false;
    m_pendingCommitFlags |= s_CommitAccelStructBuilds;
    return true;
}

Expected<NotNull<const AccelStructBuildSignatureRole*>> TrackedCommandBuffer::getPendingAccelStructBuildSignature(const AccelStruct& accelStruct)const noexcept{
    return m_accelStructJournal.getPendingAccelStructBuildSignature(accelStruct);
}

b8 TrackedCommandBuffer::validatePendingAccelStructBuildCommits()const noexcept{
    return m_accelStructJournal.validatePendingAccelStructBuildCommits();
}

void TrackedCommandBuffer::commitPendingAccelStructBuildCommits()noexcept{
    m_accelStructJournal.commitPendingAccelStructBuildCommits();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitAccelStructBuilds);
}

void TrackedCommandBuffer::retainTopLevelAccelStruct(AccelStruct& accelStruct){
    m_accelStructJournal.retainTopLevelAccelStruct(accelStruct);
}

void TrackedCommandBuffer::retainAcceptedTopLevelAccelStructReferences(){
    m_accelStructJournal.retainAcceptedTopLevelAccelStructReferences();
}

void TrackedCommandBuffer::retainPendingTopLevelAccelStructReferences(const TrackedCommandBuffer& buildCommandBuffer){
    m_accelStructJournal.retainPendingTopLevelAccelStructReferences(buildCommandBuffer.m_accelStructJournal);
}

void TrackedCommandBuffer::abandonPendingAccelStructBuildCommits()noexcept{
    m_accelStructJournal.abandonPendingAccelStructBuildCommits();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitAccelStructBuilds);
}

void TrackedCommandBuffer::appendPendingOpacityMicromapBuildCommit(OpacityMicromap& opacityMicromap){
    m_resourceReferences.retainResource(opacityMicromap);
    m_pendingOpacityMicromapBuildCommits.push_back(PendingOpacityMicromapBuildCommit{ .opacityMicromap = MakeNotNull(&opacityMicromap), });
    m_pendingCommitFlags |= s_CommitOpacityMicromapBuilds;
}

b8 TrackedCommandBuffer::hasPendingOpacityMicromapBuild(const OpacityMicromap& opacityMicromap)const noexcept{
    for(usize commitIndex = m_pendingOpacityMicromapBuildCommits.size(); commitIndex > 0u; --commitIndex){
        if(m_pendingOpacityMicromapBuildCommits[commitIndex - 1u].opacityMicromap.get() == &opacityMicromap)
            return true;
    }

    return false;
}

void TrackedCommandBuffer::commitPendingOpacityMicromapBuildCommits()noexcept{
    static_assert(noexcept(m_pendingOpacityMicromapBuildCommits.clear()), "accepted opacity-micromap commit release must be non-throwing");
    for(const PendingOpacityMicromapBuildCommit& commit : m_pendingOpacityMicromapBuildCommits){
        commit.opacityMicromap->m_acceptedConstructed.store(true, MemoryOrder::release);
    }
    m_pendingOpacityMicromapBuildCommits.clear();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitOpacityMicromapBuilds);
}

void TrackedCommandBuffer::appendSubmissionCallback(const CommandListSubmissionCallback& callback){
    if(!callback.valid())
        return;
    m_submissionCallbacks.push_back(callback);
    m_pendingCommitFlags |= s_CommitSubmissionCallbacks;
}

void TrackedCommandBuffer::extractSubmissionCallbacks(const QueueSubmissionToken& submissionToken, GraphicsVector<CommandListSubmissionCallback>& outCallbacks, GraphicsVector<QueueSubmissionToken>& outTokens)noexcept{
    for(const CommandListSubmissionCallback& callback : m_submissionCallbacks){
        if(!callback.onAccepted)
            continue;
        FOUNDATION_ASSERT(outCallbacks.size() < outCallbacks.capacity());
        FOUNDATION_ASSERT(outTokens.size() < outTokens.capacity());
        outCallbacks.push_back(callback);
        outTokens.push_back(submissionToken);
    }
    m_submissionCallbacks.clear();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitSubmissionCallbacks);
}

void TrackedCommandBuffer::discardSubmissionCallbacks()noexcept{
    if(m_submissionCallbacks.empty()){
        m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitSubmissionCallbacks);
        return;
    }

    for(usize idx = 0u; idx < m_submissionCallbacks.size(); ++idx){
        const CommandListSubmissionCallback callback = m_submissionCallbacks[idx];
        m_submissionCallbacks[idx] = {};
        if(callback.onDiscarded)
            callback.onDiscarded(callback.context);
    }
    m_submissionCallbacks.clear();
    m_pendingCommitFlags = static_cast<u8>(m_pendingCommitFlags & ~s_CommitSubmissionCallbacks);
}

void TrackedCommandBuffer::discardPendingRecordingCommits()noexcept{
    if((m_pendingCommitFlags & s_CommitTimerQueries) != 0u || !m_timerQueryClaims.claims().empty())
        discardTimerQueryRecordingClaims();
    if((m_pendingCommitFlags & s_CommitBufferStates) != 0u || !m_resourceReferences.m_bufferStateCommits.empty())
        m_resourceReferences.discardBufferStateCommits();
    if(!m_retainedTextureStateCommits.empty())
        m_retainedTextureStateCommits.clear();
    if((m_pendingCommitFlags & s_CommitAccelStructBuilds) != 0u || !m_accelStructJournal.pendingEmpty())
        abandonPendingAccelStructBuildCommits();
    if(!m_pendingOpacityMicromapBuildCommits.empty())
        m_pendingOpacityMicromapBuildCommits.clear();
    if((m_pendingCommitFlags & s_CommitSubmissionCallbacks) != 0u || !m_submissionCallbacks.empty())
        discardSubmissionCallbacks();
    m_pendingCommitFlags = 0u;
}

void TrackedCommandBuffer::clearTrackedReferences()noexcept{
    discardPendingRecordingCommits();

    if(!m_referencedDescriptorHeaps.empty()){
        for(const auto heap : m_referencedDescriptorHeaps){
            heap->discardCommandBufferUse(*this);
        }
        m_referencedDescriptorHeaps.clear();
    }
    m_trackedDescriptorHeapQueue = {};
    m_trackedDescriptorHeapUseID = 0u;
    m_trackedDescriptorHeapUseIndexHint = 0u;
    m_usedUploadChunkMask = 0u;
    m_pendingCommitFlags = 0u;
    m_activeUploadChunks = {};
    m_descriptorBufferManager = nullptr;
    m_descriptorBufferGeneration = 0u;

    m_accelStructJournal.clearTrackedReferences();
    m_resourceReferences.clear();
    if(!m_referencedStagingBuffers.empty())
        m_referencedStagingBuffers.clear();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

