// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include "buffer_resource_detail.h"

#include <core/common/log.h>

#include <global/overflow.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace VulkanDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 IsBufferRangeInBounds(const BufferDesc& desc, u64 offsetBytes, u64 sizeBytes)noexcept{
    return offsetBytes <= desc.byteSize && sizeBytes <= desc.byteSize - offsetBytes;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_buffer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr TStringView s_DestinationRangeOutsideBufferReason = FOUNDATION_TEXT("destination range is outside the buffer");

};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Buffer::Buffer(const VulkanContext& context, const BufferDesc& creationDesc, const VkBufferCreateInfo& bufferInfo, const b8 initialStateKnown, VulkanAllocator& allocator)
    : RefCounter<GraphicsResource>(context.cpuScheduler)
    , m_desc(creationDesc)
    , m_creationDesc(creationDesc)
    , m_bufferQueueFamilyIndices(VulkanDetail::CopyResourceQueueFamilyIndices(context.objectArena, bufferInfo))
    , m_bufferInfo(VulkanDetail::RetainResourceCreateInfo(bufferInfo, m_bufferQueueFamilyIndices))
    , m_retainedStateKnown(creationDesc.keepInitialState && initialStateKnown)
    , m_creationInitialStateKnown(initialStateKnown)
    , m_resourceInstanceId(allocator.allocateResourceInstanceId())
    , m_context(context)
    , m_allocator(allocator)
{}

Buffer::~Buffer()noexcept{
    const VkBuffer registeredNativeBuffer = m_buffer;
    m_allocator.unregisterBufferDeviceAddress(*this);

    {
        NothrowScopedLock bindingLock(m_memoryBindingMutex);
        m_gpuReady.store(false, MemoryOrder::release);
        if(m_boundHeap){
            auto& boundHeap = *MakeNotNull(m_boundHeap.get());
            {
                NothrowScopedLock heapLock(boundHeap.m_bindingMutex);
                if(m_buffer != VK_NULL_HANDLE){
                    m_context.deviceDispatch.vkDestroyBuffer(m_context.device, m_buffer, m_context.allocationCallbacks);
                    m_buffer = VK_NULL_HANDLE;
                }
                boundHeap.eraseBindingReservationLocked(MakeNotNull<const void*>(this));
            }
            m_heapBindingRange = {};
            m_mappedMemory = nullptr;
            m_persistentlyMapped = false;
            m_requiresInvalidate = false;
            m_boundHeap.reset();
        }
        else if(m_managed){
            if(m_creationDesc.isVirtual){
                if(m_buffer != VK_NULL_HANDLE){
                    m_context.deviceDispatch.vkDestroyBuffer(m_context.device, m_buffer, m_context.allocationCallbacks);
                    m_buffer = VK_NULL_HANDLE;
                }
            }
            else
                m_allocator.destroyBuffer(*this);
        }
    }

    m_allocator.unregisterBufferNativeIdentity(registeredNativeBuffer, *this);
    m_allocator.notifyResourceDestroyed(m_resourceInstanceId);
}

b8 Buffer::descriptionMatchesCreation()const noexcept{
    return VulkanBufferDetail::BufferDescriptionsEqual(m_desc, m_creationDesc);
}

ResourceStates::Mask Buffer::resolveTaskGraphImportInitialState()const noexcept{
    if(!m_creationDesc.keepInitialState){
        return m_managed || m_creationInitialStateKnown ? m_creationDesc.initialState : ResourceStates::Unknown;
    }
    return isRetainedStateKnown() ? m_creationDesc.initialState : ResourceStates::Unknown;
}

Object Buffer::getNativeHandle(ObjectType objectType)noexcept{
    if(objectType != ObjectTypes::s_Buffer)
        return nullptr;

    return Object(m_buffer);
}

void Buffer::setRetainedStateKnown(const b8 known)noexcept{
    if(m_creationDesc.keepInitialState)
        m_retainedStateKnown.store(known, MemoryOrder::release);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<BufferHandle> Device::createBuffer(const BufferDesc& d){
    VkResult res = VK_SUCCESS;

    if(!ResourceQueueSharing::IsValid(d.queueSharing)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: queue sharing contains unknown bits"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create buffer: queue sharing contains unknown bits"));
        return MakeUnexpected(Failure{});
    }
    if(d.byteSize == 0){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: byte size is zero"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create buffer: byte size is zero"));
        return MakeUnexpected(Failure{});
    }
    if(!VulkanBufferDetail::IsBufferCreationStateMaskValid(d.initialState)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: initial state is invalid for a buffer"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create buffer: invalid initial state"));
        return MakeUnexpected(Failure{});
    }
    if(!VulkanDetail::TryResolveBufferCpuAccess(d.cpuAccess)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: invalid CPU access mode"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create buffer: invalid CPU access mode"));
        return MakeUnexpected(Failure{});
    }

    const VkBufferUsageFlags usageFlags = VulkanBufferDetail::PickManagedBufferUsage(m_context, d);
    if(!VulkanBufferDetail::IsBufferUsageCompatibleWithResourceStates(d, usageFlags, d.initialState)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: initial state requires an undeclared buffer usage"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create buffer: initial state is incompatible with its description"));
        return MakeUnexpected(Failure{});
    }
    if(!VulkanBufferDetail::IsBufferUsageSupportedByDevice(m_context, usageFlags)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: required usage is unsupported by the device"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create buffer: required usage is unsupported by the device"));
        return MakeUnexpected(Failure{});
    }

    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = d.byteSize;
    bufferInfo.usage = usageFlags;
    const QueueFamilySharingInfo sharingInfo = ResolveQueueFamilySharing(d.queueSharing, m_context);
    bufferInfo.sharingMode = sharingInfo.mode;
    bufferInfo.queueFamilyIndexCount = sharingInfo.familyIndexCount;
    bufferInfo.pQueueFamilyIndices = sharingInfo.data();

    BufferHandle buffer(NewArenaObject<Buffer>(m_context.objectArena, m_context, d, bufferInfo, true, m_allocator), BufferHandle::deleter_type(&m_context.objectArena), s_AdoptRef);
    if(!buffer)
        return MakeUnexpected(Failure{});

    if(d.isVirtual)
        res = m_context.deviceDispatch.vkCreateBuffer(m_context.device, &bufferInfo, m_context.allocationCallbacks, &buffer->m_buffer);
    else
        res = m_allocator.createBuffer(*buffer, bufferInfo);
    if(res != VK_SUCCESS){
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to create buffer"));
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: {}"), ResultToString(res));
        return MakeUnexpected(Failure{});
    }
    if(!m_allocator.tryRegisterBufferNativeIdentity(*buffer)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create buffer: native buffer identity is already registered"));
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: A newly created buffer duplicated a live native buffer identity"));
        return MakeUnexpected(Failure{});
    }

    if(!d.isVirtual){
        if(usageFlags & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT){
            VkBufferDeviceAddressInfo addressInfo{};
            addressInfo.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO;
            addressInfo.buffer = buffer->m_buffer;
            buffer->m_deviceAddress = m_context.deviceDispatch.vkGetBufferDeviceAddress(m_context.device, &addressInfo);
        }
        buffer->m_gpuReady.store(true, MemoryOrder::release);
        if(buffer->m_deviceAddress != 0u)
            m_allocator.registerBufferDeviceAddress(*buffer);
    }

    return buffer;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CommandList::validateWriteBufferDestination(const u64 destOffsetBytes, const u64 dataSize, Buffer& buffer, ResourceStates::Mask& outPermanentState){
    outPermanentState = ResourceStates::Unknown;
    const BufferDesc& desc = buffer.m_creationDesc;
    if(!VulkanDetail::IsBufferRangeInBounds(desc, destOffsetBytes, dataSize)){
        rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, __hidden_buffer::s_DestinationRangeOutsideBufferReason);
        return false;
    }
    if((destOffsetBytes & s_BufferAlignmentMask) != 0u || (dataSize & s_BufferAlignmentMask) != 0u){
        rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, FOUNDATION_TEXT("copy offset and size must be 4-byte aligned"));
        return false;
    }
    if(m_lastValidatedWriteBuffer != &buffer){
        if(!isBufferReadyForCommandQueue(&buffer, VK_BUFFER_USAGE_TRANSFER_DST_BIT)){
            rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, s_BufferNotReadyForQueueReason);
            return false;
        }
        outPermanentState = m_stateTracker.getPermanentBufferState(&buffer);
        if(outPermanentState != ResourceStates::Unknown && outPermanentState != ResourceStates::CopyDest){
            rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, FOUNDATION_TEXT("state conflicts with the permanent buffer state"));
            return false;
        }
    }
    else
        outPermanentState = m_lastValidatedWriteBufferPermanentState;
    return true;
}

b8 CommandList::retainGraphUploadStagingLease(UploadStagingLease& lease){
    if(m_lastRetainedUploadLease == &lease)
        return true;

    UploadStagingLeaseHandle callbackRef(&lease, UploadStagingLeaseHandle::deleter_type(&lease.m_objectArena));
    if(!addSubmissionCallback({
        .context = &lease,
        .onAccepted = &GraphUploadStagingPool::OnCommandListAccepted,
        .onDiscarded = &GraphUploadStagingPool::OnCommandListDiscarded,
    }))
        return false;

    m_lastRetainedUploadLease = callbackRef.release();
    return true;
}

b8 CommandList::tryWriteBuffer(Buffer& buffer, const void* data, usize dataSize, u64 destOffsetBytes){
    if(dataSize == 0)
        return false;

    if(!recordAndValidateCommandCapability(GpuQueueCapability::Transfer, VulkanArenaScope::s_WriteBufferCommandLabel, false))
        return false;
    if(!data){
        rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, s_DataIsNullReason);
        return false;
    }

    ResourceStates::Mask permanentState = ResourceStates::Unknown;
    if(!validateWriteBufferDestination(destOffsetBytes, static_cast<u64>(dataSize), buffer, permanentState))
        return false;

    const auto staging = prepareUploadStaging(data, dataSize, FOUNDATION_TEXT("writeBuffer"), 4u);
    if(!staging){
        rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, s_StagingAllocationFailedReason);
        return false;
    }

    endActiveRenderPass();
    queueWriteBufferCopyAndBarrier(buffer, staging->buffer->m_buffer, staging->offset, destOffsetBytes, dataSize, permanentState);
    if(m_commandRecordingFailed)
        return false;

    if(buffer.m_managed && !buffer.m_creationDesc.isVirtual && &buffer.m_context == &m_context){
        m_lastValidatedWriteBuffer = &buffer;
        m_lastValidatedWriteBufferPermanentState = permanentState;
    }

    retainStagingBuffer(*staging->buffer);
    return true;
}

b8 CommandList::tryCopyBufferFromStaging(Buffer& buffer, const GpuUploadStagingSlice& slice, u64 destOffsetBytes){
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Transfer, VulkanArenaScope::s_WriteBufferCommandLabel, false))
        return false;

    if(
        !slice.valid()
        || slice.deviceGeneration != m_context.deviceGeneration
        || &slice.buffer->m_context != &m_context
        || slice.lease->m_buffer.get() != slice.buffer
        || !VulkanDetail::IsBufferRangeInBounds(slice.buffer->m_creationDesc, slice.offsetBytes, slice.sizeBytes)
        || (slice.offsetBytes & s_BufferAlignmentMask) != 0u
        || (slice.sizeBytes & s_BufferAlignmentMask) != 0u
        || slice.buffer->m_buffer == buffer.m_buffer
        || !isBufferReadyForCommandQueue(slice.buffer, VK_BUFFER_USAGE_TRANSFER_SRC_BIT)
    ){
        rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, s_StagingAllocationFailedReason);
        return false;
    }

    ResourceStates::Mask permanentState = ResourceStates::Unknown;
    if(!validateWriteBufferDestination(destOffsetBytes, slice.sizeBytes, buffer, permanentState))
        return false;

    if(!retainGraphUploadStagingLease(*slice.lease)){
        rejectCommandRecording(VulkanArenaScope::s_WriteBufferCommandLabel, s_StagingAllocationFailedReason);
        return false;
    }

    endActiveRenderPass();
    queueWriteBufferCopyAndBarrier(buffer, slice.buffer->m_buffer, slice.offsetBytes, destOffsetBytes, slice.sizeBytes, permanentState);
    if(m_commandRecordingFailed)
        return false;

    if(buffer.m_managed && !buffer.m_creationDesc.isVirtual && &buffer.m_context == &m_context){
        m_lastValidatedWriteBuffer = &buffer;
        m_lastValidatedWriteBufferPermanentState = permanentState;
    }

    retainStagingBuffer(*slice.buffer);
    return true;
}

void CommandList::writeBuffer(Buffer& buffer, const void* data, usize dataSize, u64 destOffsetBytes){
    if(!tryWriteBuffer(buffer, data, dataSize, destOffsetBytes))
        return;
}

void CommandList::clearBufferUInt(Buffer& buffer, u32 clearValue){
    constexpr TStringView s_OperationName = FOUNDATION_TEXT("clear buffer");
    if(!recordAndValidateCommandCapability(GpuQueueCapability::Transfer, s_OperationName))
        return;
    if((buffer.m_creationDesc.byteSize & s_BufferAlignmentMask) != 0u){
        rejectCommandRecording(s_OperationName, FOUNDATION_TEXT("buffer size is not 4-byte aligned"));
        return;
    }
    if(!validateBufferForGpuStateValidated(&buffer, ResourceStates::CopyDest, s_OperationName, VK_BUFFER_USAGE_TRANSFER_DST_BIT))
        return;

    endActiveRenderPass();
    setCopyDestBufferState(buffer, BufferRange(0u, buffer.m_creationDesc.byteSize));
    if(m_commandRecordingFailed)
        return;

    m_context.deviceDispatch.vkCmdFillBuffer(m_currentCmdBuf->m_cmdBuf, buffer.m_buffer, 0, VK_WHOLE_SIZE, clearValue);
    retainResource(&buffer);
}

void CommandList::copyBuffer(Buffer& dest, Buffer& src, u64 destOffsetBytes, u64 srcOffsetBytes, u64 dataSizeBytes){
    if(dataSizeBytes == 0)
        return;

    if(!recordAndValidateCommandCapability(GpuQueueCapability::Transfer, s_CopyBufferOperation))
        return;
    const BufferDesc& destDesc = dest.m_creationDesc;
    const BufferDesc& srcDesc = src.m_creationDesc;

    if(!VulkanDetail::IsBufferRangeInBounds(destDesc, destOffsetBytes, dataSizeBytes)){
        rejectCommandRecording(s_CopyBufferOperation, __hidden_buffer::s_DestinationRangeOutsideBufferReason);
        return;
    }

    if(!VulkanDetail::IsBufferRangeInBounds(srcDesc, srcOffsetBytes, dataSizeBytes)){
        rejectCommandRecording(s_CopyBufferOperation, FOUNDATION_TEXT("source range is outside the buffer"));
        return;
    }

    if(dest.m_buffer == src.m_buffer && UnsignedRangesOverlap(destOffsetBytes, dataSizeBytes, srcOffsetBytes, dataSizeBytes)){
        rejectCommandRecording(s_CopyBufferOperation, FOUNDATION_TEXT("source and destination ranges overlap in the same buffer"));
        return;
    }
    if(&dest != &src && dest.m_buffer != VK_NULL_HANDLE && dest.m_buffer == src.m_buffer){
        rejectCommandRecording(s_CopyBufferOperation, s_NativeBufferAliasReason);
        return;
    }

    const b8 sameNativeBuffer = dest.m_buffer == src.m_buffer;
    const ResourceStates::Mask sourceState = sameNativeBuffer ? ResourceStates::CopySource | ResourceStates::CopyDest : ResourceStates::CopySource;
    const ResourceStates::Mask destinationState = sameNativeBuffer ? ResourceStates::CopySource | ResourceStates::CopyDest : ResourceStates::CopyDest;
    const VkBufferUsageFlags sourceUsage = sameNativeBuffer ? VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT : VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    if(!validateBufferForGpuStateValidated(&src, sourceState, s_CopyBufferOperation, sourceUsage))
        return;
    if(&dest != &src && !validateBufferForGpuStateValidated(&dest, destinationState, s_CopyBufferOperation, VK_BUFFER_USAGE_TRANSFER_DST_BIT))
        return;

    endActiveRenderPass();
    if(sameNativeBuffer){
        setCopyDestBufferState(dest, BufferRange(srcOffsetBytes, dataSizeBytes), sourceState);
        if(!m_commandRecordingFailed)
            setCopyDestBufferState(dest, BufferRange(destOffsetBytes, dataSizeBytes), destinationState);
    }
    else{
        setBufferStateValidated(src, sourceState, false, BufferRange(srcOffsetBytes, dataSizeBytes));
        if(!m_commandRecordingFailed)
            setCopyDestBufferState(dest, BufferRange(destOffsetBytes, dataSizeBytes), destinationState);
    }
    if(m_commandRecordingFailed)
        return;

    VkBufferCopy region{};
    region.srcOffset = srcOffsetBytes;
    region.dstOffset = destOffsetBytes;
    region.size = dataSizeBytes;

    m_context.deviceDispatch.vkCmdCopyBuffer(m_currentCmdBuf->m_cmdBuf, src.m_buffer, dest.m_buffer, 1, &region);

    retainResource(&src);
    retainResource(&dest);
}

Expected<BufferSuballocation> CommandList::prepareUploadStaging(const usize dataSize, TStringView operationName, const u32 alignment){
    UploadManager& uploadMgr = m_device.m_uploadManager;

    const auto staging = uploadMgr.suballocateBuffer(m_currentCmdBuf.get(), static_cast<u64>(dataSize), m_nativeRecordingID, m_creationDesc.physicalQueue, alignment);
    if(!staging){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to suballocate staging buffer for {}"), operationName);
        FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("Vulkan: Failed to suballocate staging buffer"));
        return MakeUnexpected(staging.error());
    }

    return staging;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_vulkan_buffer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr usize s_CopyHostMemoryParallelThreshold = 1024u * 1024u;
inline constexpr usize s_CopyHostMemoryChunkSize = 256u * 1024u;

[[nodiscard]] Expected<void, CpuTaskAdmissionError::Enum> CopyHostMemory(const void* const src, const usize size, CpuTaskScheduler& cpuScheduler, void* const outDst){
    if(!outDst || !src || size == 0)
        return {};

    if(size >= s_CopyHostMemoryParallelThreshold && cpuScheduler.isParallelEnabled()){
        const auto dstBytes = MakeNotNull(static_cast<u8*>(outDst));
        const auto srcBytes = MakeNotNull(static_cast<const u8*>(src));
        const usize chunkCount = DivideUp(size, s_CopyHostMemoryChunkSize);
        return cpuScheduler.parallelFor(static_cast<usize>(0), chunkCount, [&](usize chunkIndex)noexcept{
            const usize chunkOffset = chunkIndex * s_CopyHostMemoryChunkSize;
            const usize chunkBytes = Min(s_CopyHostMemoryChunkSize, size - chunkOffset);
            FOUNDATION_MEMCPY(dstBytes.get() + chunkOffset, chunkBytes, srcBytes.get() + chunkOffset, chunkBytes);
        });
    }

    FOUNDATION_MEMCPY(outDst, size, src, size);
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<BufferSuballocation> CommandList::prepareUploadStaging(const void* data, const usize dataSize, TStringView operationName, const u32 alignment){
    const auto staging = prepareUploadStaging(dataSize, operationName, alignment);
    if(!staging)
        return MakeUnexpected(staging.error());

    const auto copied = __hidden_vulkan_buffer::CopyHostMemory(data, dataSize, taskScheduler(), staging->cpuAddress);
    if(!copied){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: staging copy for {} rejected CPU work: {}"), operationName, static_cast<u32>(copied.error()));
        return MakeUnexpected(Failure{});
    }
    return staging;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

