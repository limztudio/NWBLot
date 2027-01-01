// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/module.h>
#include <core/graphics/vulkan/backend_forward.h>
#include <core/task/cpu/scheduler.h>
#include <core/graphics/vulkan/descriptors/backend_descriptor_heap.h>
#include <core/graphics/vulkan/diagnostics/amd_breadcrumb_storage.h>
#include <core/graphics/vulkan/diagnostics/device_crash_diagnostics.h>
#include <core/graphics/vulkan/memory/vulkan_allocator.h>
#include <core/graphics/vulkan/pipeline/backend_pipeline_state.h>
#include <core/graphics/vulkan/queue/backend_queue.h>
#include <core/graphics/vulkan/queue/native_queue_state.h>
#include <core/graphics/vulkan/upload/graph_upload_staging_pool.h>
#include <core/graphics/vulkan/upload/upload_manager.h>
#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Device final : public RefCounter<GraphicsResource>{
    friend Expected<DeviceHandle> CreateDevice(const DeviceDesc& desc);
    friend class ::NWB::Core::GpuTaskScheduler;
    friend class BackendContext;
    friend class SwapChainLifecycle;
    friend class FramePresentationCoordinator;
    friend class DeviceCrashDiagnostics;
    friend class Buffer;
    friend class CommandList;
    friend class DescriptorBufferManager;
    friend class Queue;
    friend class Texture;
    friend class UploadManager;
    friend class GraphUploadStagingPool;
    friend class GpuDescriptorHeap;


private:
    struct DeviceLossDiagnosticPolicy{
        enum Enum : u8{
            Capture,
            Defer,
        };
    };

    struct HostSignalSlot{
        VkSemaphore semaphore = VK_NULL_HANDLE;
        u64 signaledValue = 0u;
        u64 targetValue = 0u;
        b8 inUse = false;
        b8 waitedByGpu = false;
        b8 canceled = false;
    };

    struct PendingCompletionEntry{
        u64 value = 0u;
        u16 deviceGeneration = 0u;
        CpuTaskHandle externalHandle;
    };

    struct HostSignalBridgeAnchor : NoCopy{
        Futex mutex;
        Device* device = nullptr;

        explicit HostSignalBridgeAnchor(Device& owner)noexcept
            : device(&owner)
        {}
    };


private:
    class SubmissionWorkspace;
    class PhysicalQueueRegistrar;

    class SubmissionOperationLease final : NoCopy{
    private:
        [[nodiscard]] static const SubmissionOperationLease*& ActiveLease()noexcept;


    public:
        [[nodiscard]] static b8 ActiveFor(const Device& device)noexcept;


    public:
        explicit SubmissionOperationLease(Device& device)noexcept;
        ~SubmissionOperationLease()noexcept;


    public:
        [[nodiscard]] b8 valid()const noexcept{ return m_device != nullptr; }


    private:
        Device* m_device = nullptr;
        const SubmissionOperationLease* m_previousActiveLease = nullptr;
    };


public:
    struct AmdBreadcrumbWrite{
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceSize offset = 0u;
        u32 marker = 0u;
        b8 valid = false;
    };


private:
    struct GraphCommandListBatchEntry{
        CommandList* const* commandLists = nullptr;
        usize numCommandLists = 0u;
        QueueSubmissionDesc submitDesc;
        b8 allowSignalCoalescing = false;
    };
    struct GraphCommandListBatchResult{
        enum Status : u8{
            Accepted,
            ValidationFailed,
            NativeSubmitFailed,
        };
        Status status = Status::ValidationFailed;
    };


private:
    static constexpr u64 s_SubmissionDrainBit = static_cast<u64>(1u) << 63u;
    static constexpr u64 s_SubmissionOperationCountMask = s_SubmissionDrainBit - 1u;
    static constexpr u32 s_CompleteTimestampValidBits = 64u;


public:
    explicit Device(const DeviceDesc& desc);
    virtual ~Device()noexcept override;


public:
    [[nodiscard]] Expected<HeapHandle> createHeap(const HeapDesc& d);
    [[nodiscard]] Expected<TextureHandle> createTexture(const TextureDesc& d);
    [[nodiscard]] Expected<MemoryRequirements> getTextureMemoryRequirements(Texture& texture);
    b8 bindTextureMemory(Texture& texture, Heap& heap, u64 offset);
    [[nodiscard]] b8 isTextureReadyForGpuUse(Texture* textureResource, VkImageUsageFlags requiredUsage = 0u)const noexcept;
    [[nodiscard]] b8 isTextureReadyForGpuUse(Texture& textureResource, VkImageUsageFlags requiredUsage = 0u)const noexcept{
        return isTextureReadyForGpuUse(&textureResource, requiredUsage);
    }
    [[nodiscard]] Expected<TextureHandle> createHandleForNativeTexture(ObjectType objectType, Object nativeTextureHandle, const TextureDesc& desc, const NativeTextureProvenance& nativeProvenance);
    [[nodiscard]] Expected<StagingTextureHandle> createStagingTexture(const TextureDesc& d, CpuAccessMode::Enum cpuAccess);
    Expected<StagingTextureMapping> mapStagingTexture(StagingTexture& staging, const TextureSlice& slice, CpuAccessMode::Enum requestedAccess);
    void unmapStagingTexture(StagingTexture& staging);
    template<GpuMutableContiguousPodContainer OutContainer>
    [[nodiscard]] b8 readStagingTexture(OutContainer&& outValues, StagingTexture& staging, const TextureSlice& slice, const usize dstRowPitch = 0u, const usize dstRowCount = 0u){
        return readStagingTextureBytes(staging, outValues.data(), slice, ContiguousContainerByteSize(outValues), dstRowPitch, dstRowCount);
    }
    [[nodiscard]] Expected<BufferHandle> createBuffer(const BufferDesc& d);
    [[nodiscard]] Expected<void*> mapBuffer(Buffer& buffer, CpuAccessMode::Enum requestedAccess);
    void unmapBuffer(Buffer& buffer);
    template<GpuPodValue T>
    [[nodiscard]] b8 readMappedBuffer(Buffer& buffer, T& outValue, u64 srcOffsetBytes = 0){
        return readMappedBufferBytes(buffer, &outValue, sizeof(T), srcOffsetBytes);
    }
    template<GpuMutableContiguousPodContainer OutContainer>
    [[nodiscard]] b8 readMappedBuffer(Buffer& buffer, OutContainer&& outValues, u64 srcOffsetBytes = 0){
        return readMappedBufferBytes(buffer, outValues.data(), ContiguousContainerByteSize(outValues), srcOffsetBytes);
    }
    template<GpuPodValue T>
    [[nodiscard]] b8 writeMappedBuffer(Buffer& buffer, const T& value, u64 dstOffsetBytes = 0){
        return writeMappedBufferBytes(buffer, &value, sizeof(T), dstOffsetBytes);
    }
    template<GpuContiguousPodContainer Container>
    [[nodiscard]] b8 writeMappedBuffer(Buffer& buffer, const Container& values, u64 dstOffsetBytes = 0){
        return writeMappedBufferBytes(buffer, values.data(), ContiguousContainerByteSize(values), dstOffsetBytes);
    }
    [[nodiscard]] Expected<MemoryRequirements> getBufferMemoryRequirements(Buffer& buffer);
    b8 bindBufferMemory(Buffer& buffer, Heap& heap, u64 offset);
    [[nodiscard]] b8 isBufferReadyForGpuUse(Buffer* bufferResource, VkBufferUsageFlags requiredUsage = 0u)const noexcept;
    [[nodiscard]] b8 isBufferReadyForGpuUse(Buffer& bufferResource, VkBufferUsageFlags requiredUsage = 0u)const noexcept{
        return isBufferReadyForGpuUse(&bufferResource, requiredUsage);
    }
    [[nodiscard]] Expected<BufferHandle> createHandleForNativeBuffer(ObjectType objectType, Object nativeBufferHandle, const BufferDesc& desc, const NativeBufferProvenance& nativeProvenance);
    [[nodiscard]] b8 resolveBufferDeviceAddress(u64 deviceAddress, BufferHandle& outBuffer, u64& outByteOffset)const noexcept{
        return m_allocator.resolveBufferDeviceAddress(deviceAddress, outBuffer, outByteOffset);
    }
    [[nodiscard]] Expected<ShaderHandle> createShader(const ShaderDesc& d, const void* binary, usize binarySize);
    template<GpuContiguousPodContainer Container>
    [[nodiscard]] Expected<ShaderHandle> createShader(const ShaderDesc& d, const Container& binary){
        return createShader(d, binary.data(), ContiguousContainerByteSize(binary));
    }
    [[nodiscard]] Expected<ShaderHandle> createShaderSpecialization(Shader& baseShader, const ShaderSpecialization* constants, u32 numConstants);
    template<GpuContiguousTypedContainer<ShaderSpecialization> Container>
    [[nodiscard]] Expected<ShaderHandle> createShaderSpecialization(Shader& baseShader, const Container& constants){
        if(constants.size() > Limit<u32>::s_Max)
            return MakeUnexpected(Failure{});
        return createShaderSpecialization(baseShader, constants.data(), static_cast<u32>(constants.size()));
    }
    [[nodiscard]] Expected<SamplerHandle> createSampler(const SamplerDesc& d);
    [[nodiscard]] Expected<InputLayoutHandle> createInputLayout(const VertexAttributeDesc* d, u32 attributeCount);
    template<GpuContiguousTypedContainer<VertexAttributeDesc> Container>
    [[nodiscard]] Expected<InputLayoutHandle> createInputLayout(const Container& attributes){
        if(attributes.size() > Limit<u32>::s_Max)
            return MakeUnexpected(Failure{});
        return createInputLayout(attributes.data(), static_cast<u32>(attributes.size()));
    }
    [[nodiscard]] Expected<TimerQueryHandle> createTimerQuery();
    [[nodiscard]] Expected<b8> pollTimerQuery(TimerQuery& query);
    [[nodiscard]] Expected<TimerQueryResult> getTimerQueryResult(TimerQuery& query);
    b8 resetTimerQuery(TimerQuery& query);
    [[nodiscard]] Expected<FramebufferHandle> createFramebuffer(const FramebufferDesc& desc);
    [[nodiscard]] Expected<GraphicsPipelineHandle> createGraphicsPipeline(const GraphicsPipelineDesc& desc, FramebufferInfo const& fbinfo);
    [[nodiscard]] Expected<ComputePipelineHandle> createComputePipeline(const ComputePipelineDesc& desc);
    [[nodiscard]] Expected<MeshletPipelineHandle> createMeshletPipeline(const MeshletPipelineDesc& desc, FramebufferInfo const& fbinfo);
    [[nodiscard]] RayTracingPipelineDesc makeRayTracingPipelineDesc()const noexcept;
    [[nodiscard]] Expected<RayTracingPipelineHandle> createRayTracingPipeline(const RayTracingPipelineDesc& desc);
    [[nodiscard]] Expected<BindingLayoutHandle> createBindingLayout(const BindingLayoutDesc& desc);
    [[nodiscard]] Expected<BindingLayoutHandle> createBindlessLayout(const BindlessLayoutDesc& desc);
    [[nodiscard]] Expected<RayTracingOpacityMicromapHandle> createOpacityMicromap(const RayTracingOpacityMicromapDesc& desc);
    [[nodiscard]] RayTracingAccelStructDesc makeAccelStructDesc()const noexcept;
    [[nodiscard]] Expected<RayTracingAccelStructHandle> createAccelStruct(const RayTracingAccelStructDesc& desc);
    [[nodiscard]] Expected<MemoryRequirements> getAccelStructMemoryRequirements(RayTracingAccelStruct& accelerationStructure);
    [[nodiscard]] Expected<RayTracingClusterOperationSizeInfo> getClusterOperationSizeInfo(const RayTracingClusterOperationParams& params);
    b8 bindAccelStructMemory(RayTracingAccelStruct& accelerationStructure, Heap& heap, u64 offset);
    [[nodiscard]] b8 isAccelStructReadyForGpuUse(RayTracingAccelStruct* accelStructResource)const noexcept;
    [[nodiscard]] b8 isAccelStructReadyForGpuUse(RayTracingAccelStruct& accelStructResource)const noexcept{
        return isAccelStructReadyForGpuUse(&accelStructResource);
    }
    [[nodiscard]] Expected<CommandListHandle> createCommandList(const CommandListParameters& params = CommandListParameters());
    [[nodiscard]] Expected<QueueSubmissionReceipt> executeCommandLists(CommandList* const* commandLists, usize numCommandLists, const GpuPhysicalQueueId& executionQueue, const QueueSubmissionDesc& submitDesc);
    [[nodiscard]] Expected<QueueSubmissionReceipt> executeCommandLists(CommandList& commandList, const GpuPhysicalQueueId& executionQueue, const QueueSubmissionDesc& submitDesc){
        CommandList* commandListPtr = &commandList;
        return executeCommandLists(&commandListPtr, 1u, executionQueue, submitDesc);
    }
    [[nodiscard]] Expected<GpuUploadStagingSlice> allocateUploadStagingSlice(u64 byteSize, u32 alignment = s_DefaultUploadSuballocationAlignment);
    [[nodiscard]] GpuUploadStagingPoolStatistics getGraphUploadStagingStatistics()const noexcept;
    [[nodiscard]] Expected<GpuHostSignalToken> allocateHostSignal();
    [[nodiscard]] b8 signalHostSignal(const GpuHostSignalToken& token)noexcept;
    void cancelHostSignal(const GpuHostSignalToken& token)noexcept;
    [[nodiscard]] b8 isHostSignalSignaled(const GpuHostSignalToken& token)const noexcept;
    [[nodiscard]] CpuTaskScheduler& getCpuScheduler()const noexcept{ return m_context.cpuScheduler; }
    [[nodiscard]] Expected<Optional<GpuHostSignalToken>> createHostSignalForCpuTask(CpuTaskHandle cpuTask);
    [[nodiscard]] b8 attachSubmissionCompletionTask(const QueueSubmissionToken& token, CpuTaskHandle externalHandle);
    [[nodiscard]] Expected<CpuTaskHandle, CpuTaskAdmissionError::Enum> createSubmissionCompletionTask(const QueueSubmissionToken& token, CpuTaskScope* scope = nullptr);
    void setResourceDestructionObserver(void* context, GpuResourceDestructionCallback callback)noexcept{
        m_allocator.setResourceDestructionObserver(context, callback);
    }

    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_deviceGeneration; }

    [[nodiscard]] b8 prefersDirectBufferReadback()const noexcept{ return m_context.physicalDeviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU; }
    [[nodiscard]] const VkPhysicalDeviceLimits& getPhysicalDeviceLimits()const noexcept{ return m_context.physicalDeviceProperties.limits; }
    [[nodiscard]] GpuPhysicalQueueId getPrimaryPhysicalQueue(CommandQueue::Enum queue)const noexcept;
    [[nodiscard]] GpuPhysicalQueueTopology getPhysicalQueueTopology()const noexcept;
    [[nodiscard]] const GpuPhysicalQueueInfo* getPhysicalQueueInfo(const GpuPhysicalQueueId& queue)const noexcept;
    [[nodiscard]] b8 tryGetPhysicalQueueInfo(const GpuPhysicalQueueId& queue, GpuPhysicalQueueInfo& outInfo)const noexcept{
        if(const GpuPhysicalQueueInfo* const info = getPhysicalQueueInfo(queue)){
            outInfo = *info;
            return true;
        }
        return false;
    }
    [[nodiscard]] Expected<GpuQueueTimelineSnapshot> getQueueTimelineSnapshot(const GpuPhysicalQueueId& queue);
    [[nodiscard]] b8 supportsHostTimerQueryReset()const noexcept{ return m_context.hostQueryResetFeatureEnabled && m_context.deviceDispatch.vkResetQueryPool != nullptr; }
    [[nodiscard]] b8 isQueueSubmissionObservedComplete(const QueueSubmissionToken& token)const noexcept;
    [[nodiscard]] b8 isSubmissionTokenComplete(const QueueSubmissionToken& token);
    [[nodiscard]] b8 supportsComparableGpuTimestamps()const noexcept{ return m_context.comparableGpuTimestamps; }
    [[nodiscard]] b8 supportsComparableGpuTimestamps(const GpuPhysicalQueueId& queue)const noexcept;
    [[nodiscard]] GpuCommandArenaStatistics getCommandArenaStatistics(const GpuPhysicalQueueId& queue)const noexcept;
    [[nodiscard]] GpuCommandArenaWorkerStatistics getCommandArenaWorkerStatistics(const GpuPhysicalQueueId& queue, u64 recordingWorkerDomain, u32 recordingWorkerIndex)const noexcept;
    [[nodiscard]] b8 matchesPhysicalQueueIdentity(CommandQueue::Enum queue, u16 physicalQueueIndex, u16 deviceGeneration)const noexcept;
    [[nodiscard]] b8 matchesPhysicalQueueIdentity(const GpuPhysicalQueueId& queue)const noexcept;
    [[nodiscard]] b8 validateSubmissionWaitToken(const QueueSubmissionToken& token)const noexcept;
    [[nodiscard]] b8 waitForSubmissionToken(const QueueSubmissionToken& token);
    [[nodiscard]] b8 isDeviceLost()const noexcept{ return m_deviceLost.load(MemoryOrder::acquire); }

    [[nodiscard]] b8 requiresRecreation()const noexcept{
        return isDeviceLost() || m_deviceQuarantined.load(MemoryOrder::acquire);
    }

    void quarantineDevice()noexcept{ m_deviceQuarantined.store(true, MemoryOrder::release); }
    [[nodiscard]] u32 getQueueFamilyIndex(CommandQueue::Enum queueType)const noexcept;
    [[nodiscard]] u32 getQueueFamilyIndex(const GpuPhysicalQueueId& queue)const noexcept;
    [[nodiscard]] b8 usesConcurrentQueueSharing(ResourceQueueSharing::Mask sharing)const noexcept{
        return UsesConcurrentQueueSharing(sharing, m_context);
    }
    b8 waitForIdle();
    void runGarbageCollection();
    [[nodiscard]] b8 queryFeatureSupport(Feature::Enum feature)const noexcept;
    [[nodiscard]] b8 supportsShaderFloat64()const noexcept{ return queryFeatureSupport(Feature::ShaderFloat64); }
    [[nodiscard]] b8 supportsShaderInt8()const noexcept{ return queryFeatureSupport(Feature::ShaderInt8); }
    [[nodiscard]] b8 supportsStorageBuffer8BitAccess()const noexcept{ return queryFeatureSupport(Feature::StorageBuffer8BitAccess); }
    [[nodiscard]] b8 supportsUniformAndStorageBuffer8BitAccess()const noexcept{ return queryFeatureSupport(Feature::UniformAndStorageBuffer8BitAccess); }
    [[nodiscard]] b8 supportsUniformAndStorageBuffer16BitAccess()const noexcept{ return queryFeatureSupport(Feature::UniformAndStorageBuffer16BitAccess); }
    [[nodiscard]] WaveLaneCountRange getWaveLaneCounts()const noexcept;
    [[nodiscard]] u64 getMaxStorageBufferRange()const noexcept;
    [[nodiscard]] FormatSupport::Mask queryFormatSupport(Format::Enum format)noexcept;
    [[nodiscard]] Expected<CooperativeVectorDeviceFeatures> queryCoopVecFeatures();
    [[nodiscard]] Expected<usize> getCoopVecMatrixSize(CooperativeVectorDataType::Enum type, CooperativeVectorMatrixLayout::Enum layout, i32 rows, i32 columns);
    b8 isGpuCrashDiagnosticsEnabled()const noexcept{ return m_gpuCrashDiagnostics.enabled() && m_context.extensions.nvDeviceDiagnosticCheckpoints; }

    b8 isAmdBreadcrumbEnabled()const noexcept{ return m_gpuCrashDiagnostics.enabled() && m_context.extensions.amdBufferMarker && m_amdBreadcrumb.metadata && m_amdBreadcrumb.buffer != VK_NULL_HANDLE; }

    [[nodiscard]] GpuCrashTracker& getGpuCrashTracker()noexcept{ return m_gpuCrashDiagnostics.tracker(); }
    void captureDeviceLoss(AStringView context);

    [[nodiscard]] AmdBreadcrumbWrite reserveAmdBreadcrumb(const GpuPhysicalQueueId& queue, usize markerHash)noexcept;

    [[nodiscard]] Expected<u64> queueGetCompletedInstance(const GpuPhysicalQueueId& queue);

    [[nodiscard]] Queue* getQueue(CommandQueue::Enum queueType)noexcept;
    [[nodiscard]] Queue* getQueue(const GpuPhysicalQueueId& queue)noexcept;
    [[nodiscard]] GpuDescriptorHeap& getDescriptorHeap()noexcept{ return m_gpuDescriptorHeap; }


private:
    [[nodiscard]] b8 readStagingTextureBytes(StagingTexture& staging, void* outBytes, const TextureSlice& slice, usize byteSize, usize dstRowPitch = 0u, usize dstRowCount = 0u);
    [[nodiscard]] b8 readMappedBufferBytes(Buffer& buffer, void* outData, usize byteSize, u64 srcOffsetBytes = 0);
    [[nodiscard]] b8 writeMappedBufferBytes(Buffer& buffer, const void* data, usize byteSize, u64 dstOffsetBytes = 0);
    [[nodiscard]] Expected<QueueSubmissionReceipt> executeGraphCommandLists(CommandList* const* commandLists, usize numCommandLists, const GpuPhysicalQueueId& executionQueue, const QueueSubmissionDesc& submitDesc);
    [[nodiscard]] GraphCommandListBatchResult executeGraphCommandListsBatch(Span<const GraphCommandListBatchEntry> entries, const GpuPhysicalQueueId& executionQueue, Span<QueueSubmissionReceipt> outReceipts);
    [[nodiscard]] Expected<QueueSubmissionReceipt> executeCommandListsInternal(
        CommandList* const* commandLists,
        usize numCommandLists,
        const GpuPhysicalQueueId& executionQueue,
        const QueueSubmissionDesc& submitDesc,
        b8 graphSubmissionAuthorized,
        DeviceLossDiagnosticPolicy::Enum deviceLossDiagnosticPolicy = DeviceLossDiagnosticPolicy::Capture
    );
    void markDeviceLost()noexcept{ m_deviceLost.store(true, MemoryOrder::release); }
    [[nodiscard]] VkResult waitForNativeIdle()noexcept;
    [[nodiscard]] b8 waitForSubmissionTokenInternal(const QueueSubmissionToken& token, DeviceLossDiagnosticPolicy::Enum deviceLossDiagnosticPolicy);
    void prepareForDestructionAfterIdleOrLoss();
    [[nodiscard]] b8 beginSubmissionOperation()noexcept;
    void endSubmissionOperation()noexcept;
    [[nodiscard]] b8 submissionOperationActiveOnCurrentThread()const noexcept{
        return SubmissionOperationLease::ActiveFor(*this);
    }
    [[nodiscard]] b8 beginLifecycleDrain()noexcept;
    void endLifecycleDrain()noexcept;
    [[nodiscard]] b8 sealLifecycleDrainForDestruction()noexcept;
    [[nodiscard]] b8 submissionsBlocked()const noexcept{
        return requiresRecreation() || (m_submissionOperationState.load(MemoryOrder::acquire) & s_SubmissionDrainBit) != 0u;
    }
    [[nodiscard]] b8 hasRayTracingPipeline()const noexcept{ return m_hasRayTracingPipeline.load(MemoryOrder::acquire); }
    [[nodiscard]] Expected<void*> mapBufferInternal(Buffer& buffer, CpuAccessMode::Enum requestedAccess, u64 invalidateOffsetBytes, u64 invalidateSizeBytes);
    [[nodiscard]] Expected<QueueSubmissionToken> deferAcquiredImageSemaphore(VkSemaphore semaphore);
    [[nodiscard]] Optional<QueueSubmissionToken> tryResolveDeferredAcquireSemaphore(VkSemaphore semaphore)noexcept;
    [[nodiscard]] Expected<QueueSubmissionToken> flushDeferredAcquireSemaphore(VkSemaphore semaphore);
    [[nodiscard]] Expected<VkResult> presentNativeQueue(u32 nativeQueueIndex, const VkPresentInfoKHR& presentInfo);
    void releaseOwnedResources()noexcept;
    void probeCompressedTextureFormats();
    [[nodiscard]] FormatSupport::Mask queryFormatSupportUncached(Format::Enum format)const noexcept;
    [[nodiscard]] b8 canCreateSampledTextureFormat(Format::Enum format)const;
    [[nodiscard]] Expected<GraphicsBytes> loadPipelineCacheData();
    void savePipelineCacheData(Alloc::ScratchArena& scratchArena);
    [[nodiscard]] Expected<CreatedPipelineLayout> createPipelineLayoutForBindingLayouts(Span<const BindingLayoutHandle> bindingLayouts, TStringView operationName, Alloc::ScratchArena& scratchArena)const;
    [[nodiscard]] Expected<VulkanDetail::HeapBindingRange> validateHeapMemoryBinding(
        const Heap& heap,
        const VkMemoryRequirements& memoryRequirements,
        const VkMemoryDedicatedRequirements& dedicatedRequirements,
        u64 offset,
        VulkanDetail::HeapBindingResourceClass::Enum resourceClass,
        TStringView operationName,
        TStringView resourceName
    )const;
    [[nodiscard]] Expected<PipelineBindingState> buildPipelineBindings(Span<const BindingLayoutHandle> bindingLayouts, TStringView operationName, Alloc::ScratchArena& scratchArena)const;
    template<typename PipelineT>
    [[nodiscard]] b8 configurePipelineBindings(Span<const BindingLayoutHandle> bindingLayouts, TStringView operationName, Alloc::ScratchArena& scratchArena, PipelineT& pipeline)const{
        auto bindings = buildPipelineBindings(bindingLayouts, operationName, scratchArena);
        if(bindings){
            static_cast<PipelineBindingState&>(pipeline) = Move(*bindings);
            return true;
        }
        return false;
    }

    template<typename PipelineT>
    [[nodiscard]] b8 createPipeline(TStringView operationName, const VkComputePipelineCreateInfo& pipelineInfo, PipelineT& pipeline)const{
        const VkResult res = m_context.deviceDispatch.vkCreateComputePipelines(m_context.device, m_context.pipelineCache, 1, &pipelineInfo, m_context.allocationCallbacks, &pipeline.m_pipeline);
        if(res == VK_SUCCESS)
            return true;

        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create {}: {}"), operationName, ResultToString(res));
        return false;
    }

    template<typename PipelineT>
    [[nodiscard]] b8 createPipeline(TStringView operationName, const VkGraphicsPipelineCreateInfo& pipelineInfo, PipelineT& pipeline)const{
        const VkResult res = m_context.deviceDispatch.vkCreateGraphicsPipelines(m_context.device, m_context.pipelineCache, 1, &pipelineInfo, m_context.allocationCallbacks, &pipeline.m_pipeline);
        if(res == VK_SUCCESS)
            return true;

        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create {}: {}"), operationName, ResultToString(res));
        return false;
    }
    [[nodiscard]] b8 appendPipelineShaderStage(
        const Shader& shader,
        VkShaderStageFlagBits stage,
        TStringView operationName,
        PipelineSpecializationInfoVector& specializationInfos,
        PipelineRequiredSubgroupSizeInfoVector& subgroupSizeInfos,
        PipelineShaderStageVector& shaderStages
    )const;
    [[nodiscard]] b8 appendHostSignalWaits(Span<const GpuHostSignalToken> hostSignals, usize waitOffset, GraphicsVector<Queue::SubmissionWait>& localWaits);
    void detachHostSignalBridgeAnchor()noexcept;
    void destroyHostSignalSlots()noexcept;
    [[nodiscard]] b8 ensureCompletionWatcherStartedLocked();
    void drainCompletionWatcherForQueue(u16 physicalQueueIndex, u64 completedValue)noexcept;
    void completionWatcherLoop()noexcept;
    void shutdownCompletionWatcher()noexcept;


private:
    template<typename Fn>
    void forEachUploadManager(const u8 mask, Fn&& fn)noexcept(noexcept(fn(m_uploadManager))){
        if((mask & UploadManager::s_UploadBit) != 0u)
            fn(m_uploadManager);
        if((mask & UploadManager::s_ScratchBit) != 0u)
            fn(m_scratchManager);
        if((mask & UploadManager::s_AccelInputBit) != 0u)
            fn(m_accelStructInputManager);
    }


private:
    Atomic<u64> m_submissionOperationState = 0u;
    Atomic<u64> m_nextTimerQueryIncarnation = 0u;
    u16 m_deviceGeneration = 0u;
    Atomic<b8> m_deviceLost = false;
    Atomic<b8> m_deviceQuarantined = false;
    Atomic<b8> m_hasRayTracingPipeline = false;
    Atomic<b8> m_lifecycleDestructionPrepared = false;
    DeviceCrashDiagnostics m_gpuCrashDiagnostics;
    b8 m_queueRegistryReady = false;

    AmdBreadcrumbStorage m_amdBreadcrumb;

    VulkanContext m_context;
    VulkanAllocator m_allocator;
    DescriptorBufferManager m_descriptorBufferManager;
    GpuDescriptorHeap m_gpuDescriptorHeap;
    Path m_pipelineCacheDirectory;
    Filesystem::FilesystemFactory m_filesystemFactory;
    AStringView m_pipelineCacheVolumeName;
    GraphicsVector<NotNull<NativeQueueState*>> m_nativeQueueStates;
    GraphicsVector<NotNull<Queue*>> m_physicalQueues;
    GraphicsVector<GpuPhysicalQueueInfo> m_physicalQueueInfos;
    Array<Queue*, static_cast<u32>(CommandQueue::kCount)> m_primaryQueues = {};
    Array<b8, static_cast<u32>(CommandQueue::kCount)> m_explicitPrimaryQueues = {};
    Array<FormatSupport::Mask, static_cast<usize>(Format::kCount)> m_compressedFormatSupport = {};

    UploadManager m_uploadManager;
    UploadManager m_scratchManager;
    UploadManager m_accelStructInputManager;
    GraphUploadStagingPool m_graphUploadStagingPool;

    mutable Futex m_hostSignalMutex;
    GraphicsVector<HostSignalSlot> m_hostSignalSlots;
    RefCountPtr<RefCounter<HostSignalBridgeAnchor>> m_hostSignalBridgeAnchor;
    Futex m_completionWatcherMutex;
    VkSemaphore m_completionWatcherWakeSemaphore = VK_NULL_HANDLE;
    u64 m_completionWatcherWakeSignalValue = 0u;
    GraphicsVector<GraphicsVector<PendingCompletionEntry>> m_completionWatcherEntries;
    GraphicsVector<VkSemaphore> m_completionWatcherWaitSemaphores;
    GraphicsVector<u64> m_completionWatcherWaitValues;
    GraphicsVector<u16> m_completionWatcherWaitQueues;
    b8 m_completionWatcherStarted = false;
    b8 m_completionWatcherStopping = false;
    b8 m_completionWatcherFaulted = false;
    JoiningThread m_completionWatcherThread;
};


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

