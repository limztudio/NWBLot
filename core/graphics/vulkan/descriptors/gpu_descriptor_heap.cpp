// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "descriptor_buffer_writer.h"

#include <core/graphics/vulkan/backend.h>
#include <core/graphics/vulkan/arena_names.h>
#include <core/common/log.h>
#include <core/graphics/rhi/queue_sharing.h>

#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_vulkan_descriptor_heap{
    inline constexpr u32 s_DefaultResourceCapacity = 16384u;
    inline constexpr u32 s_DefaultSamplerCapacity = 2048u;

    inline constexpr u32 s_ResourceClassCount = 12u;
    inline constexpr u32 s_SampledImageOrTexelClassCount = 9u;

    inline constexpr u32 s_AccelStructCapacity = 64u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


    b8 IsBindlessHeapAbiValid(const GpuDescriptorHeapAbi& abi)noexcept{
        if(!abi.valid())
            return false;
        if(abi.resourceSetIndex != 0u || abi.samplerSetIndex != abi.resourceSetIndex + 1u || abi.accelStructSetIndex != abi.samplerSetIndex + 1u)
            return false;

        const Array<u32, s_ResourceClassCount> resourceBindings = {{
            abi.sampledImageBinding,
            abi.storageImageBinding,
            abi.sampledBufferBinding,
            abi.storageBufferBinding,
            abi.uniformBufferBinding,
            abi.sampledImage2DArrayBinding,
            abi.sampledImage3DBinding,
            abi.sampledImage2DArrayUintBinding,
            abi.sampledImageCubeBinding,
            abi.sampledImage1DBinding,
            abi.sampledImage2DMSBinding,
            abi.sampledImageCubeArrayBinding,
        }};
        for(u32 bindingIndex = 0u; bindingIndex < s_ResourceClassCount; ++bindingIndex){
            const u32 binding = resourceBindings[bindingIndex];
            if(binding >= s_MaxBindlessRegisterSpaces || (bindingIndex > 0u && resourceBindings[bindingIndex - 1u] >= binding))
                return false;
        }
        return abi.samplerBinding < s_MaxBindlessRegisterSpaces && abi.accelStructBinding < s_MaxBindlessRegisterSpaces;
    }

    void RemoveDescriptorHandle(Vector<GpuDescriptorHandle, Alloc::GlobalArena>& handles, const GpuDescriptorHandle handle)noexcept{
        for(usize i = 0u; i < handles.size(); ++i){
            if(handles[i].value != handle.value)
                continue;

            handles[i] = handles.back();
            handles.pop_back();
            return;
        }
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuDescriptorHeap::PendingRecordingLease::PendingRecordingLease(GpuDescriptorHeap& heap){
    ScopedLock lock(heap.m_mutex);
    if(!heap.m_initialized){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap cannot acquire a pending-recording lease before initialize."));
        return;
    }
    if(heap.m_activePendingRecordingLeaseCount == Limit<usize>::s_Max){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap pending-recording lease count overflowed."));
        return;
    }
    if(heap.m_descriptorBufferGeneration == 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap cannot lease an invalid descriptor-buffer generation."));
        return;
    }

    ++heap.m_activePendingRecordingLeaseCount;
    m_heap = &heap;
    m_descriptorBufferGeneration = heap.m_descriptorBufferGeneration;
}

GpuDescriptorHeap::PendingRecordingLease::~PendingRecordingLease()noexcept{
    if(m_heap)
        m_heap->releasePendingRecordingLease(m_descriptorBufferGeneration);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuDescriptorHeap::GpuDescriptorHeap(Device& device)noexcept
    : m_device(device)
    , m_context(device.m_context)
    , m_heapUses(device.m_context.objectArena)
    , m_dynamicReadinessSlots(device.m_context.objectArena)
    , m_concurrentAdmissionSlots(device.m_context.objectArena)
{}

GpuDescriptorHeap::~GpuDescriptorHeap()noexcept{
    shutdownForDeviceTeardown();
}

GpuDescriptorHeap::PendingRecordingLease GpuDescriptorHeap::acquirePendingRecordingLease(){
    return PendingRecordingLease(*this);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuDescriptorHeap::initialize(const GpuDescriptorHeapDesc& desc){
    using namespace __hidden_vulkan_descriptor_heap;
    ScopedLock lock(m_mutex);

    if(m_activePendingRecordingLeaseCount != 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap initialization rejected while pending-recording leases are active."));
        return false;
    }
    if(m_initialized.load(MemoryOrder::relaxed)){
        DescriptorBufferManager* const manager = m_context.descriptorBufferManager;
        if(!manager || manager != &m_device.m_descriptorBufferManager){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap reinitialization rejected an unavailable manager."));
            return false;
        }
        {
            ScopedLock lifecycleLock(manager->m_lifecycleMutex);
            if(manager->m_lifecycleTransitioning){
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap reinitialization rejected during manager shutdown."));
                return false;
            }
            if(manager->m_enabled && manager->m_bindingGeneration != 0u && manager->m_bindingGeneration == m_descriptorBufferGeneration)
                return true;
            if((manager->m_enabled && manager->m_bindingGeneration == 0u) || (!manager->m_enabled && manager->m_bindingGeneration != 0u)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap reinitialization rejected inconsistent manager state."));
                return false;
            }
        }
    }

    shutdownLocked();
    m_desc = desc;
    const auto failInitialization = [this](){
        shutdownLocked();
        return false;
    };
    if(!IsBindlessHeapAbiValid(m_desc.bindlessHeapAbi)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap requires dense sets 0/1/2 and ascending resource bindings."));
        return failInitialization();
    }

    if(!m_context.extensions.extDescriptorBuffer || !m_context.descriptorBufferManager || !m_context.descriptorBufferManager->isEnabled()){
        NWB_LOGGER_CRITICAL_WARNING(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap requires VK_EXT_descriptor_buffer and an initialized DescriptorBufferManager."));
        return failInitialization();
    }
    b8 managerGenerationCaptured = false;
    {
        DescriptorBufferManager& manager = *m_context.descriptorBufferManager;
        ScopedLock lifecycleLock(manager.m_lifecycleMutex);
        managerGenerationCaptured = manager.m_enabled && !manager.m_lifecycleTransitioning && manager.m_bindingGeneration != 0u;
        if(managerGenerationCaptured)
            m_descriptorBufferGeneration = manager.m_bindingGeneration;
    }
    if(!managerGenerationCaptured)
        return failInitialization();
    u32 resourceCapacity = desc.resourceCapacity > 0 ? desc.resourceCapacity : s_DefaultResourceCapacity;
    u32 samplerCapacity = desc.samplerCapacity > 0 ? desc.samplerCapacity : s_DefaultSamplerCapacity;

    const VkPhysicalDeviceLimits& limits = m_context.physicalDeviceProperties.limits;
    if(m_desc.bindlessHeapAbi.accelStructSetIndex >= limits.maxBoundDescriptorSets){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap set ABI ends at {}, exceeding maxBoundDescriptorSets {}."), m_desc.bindlessHeapAbi.accelStructSetIndex, limits.maxBoundDescriptorSets);
        return failInitialization();
    }
    const u32 accelStructCapacity = m_context.extensions.khrAccelerationStructure ? s_AccelStructCapacity : 0u;
    const u32 addressTableBindings = accelStructCapacity != 0u ? 1u : 0u;
    const u32 storageBufferLimit = Min(limits.maxDescriptorSetStorageBuffers, limits.maxPerStageDescriptorStorageBuffers);
    if(storageBufferLimit <= addressTableBindings || limits.maxPerStageResources <= addressTableBindings || static_cast<u64>(accelStructCapacity) * sizeof(u64) > limits.maxStorageBufferRange){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Insufficient storage buffer capacity for the global descriptor heap."));
        return failInitialization();
    }
    u32 resourceLimit = limits.maxDescriptorSetSampledImages / s_SampledImageOrTexelClassCount;
    resourceLimit = Min(resourceLimit, limits.maxDescriptorSetStorageImages);
    resourceLimit = Min(resourceLimit, storageBufferLimit - addressTableBindings);
    resourceLimit = Min(resourceLimit, limits.maxDescriptorSetUniformBuffers);
    resourceLimit = Min(resourceLimit, limits.maxPerStageDescriptorSampledImages / s_SampledImageOrTexelClassCount);
    resourceLimit = Min(resourceLimit, limits.maxPerStageDescriptorStorageImages);
    resourceLimit = Min(resourceLimit, limits.maxPerStageDescriptorUniformBuffers);
    resourceLimit = Min(resourceLimit, (limits.maxPerStageResources - addressTableBindings) / s_ResourceClassCount);

    const u32 samplerLimit = Min(limits.maxDescriptorSetSamplers, limits.maxPerStageDescriptorSamplers);

    if(resourceCapacity > resourceLimit){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap resource capacity {} exceeds device descriptor-layout limit {}; clamping."), resourceCapacity, resourceLimit);
        resourceCapacity = resourceLimit;
    }
    if(samplerCapacity > samplerLimit){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap sampler capacity {} exceeds device descriptor-layout limit {}; clamping."), samplerCapacity, samplerLimit);
        samplerCapacity = samplerLimit;
    }
    if(resourceCapacity == 0u || samplerCapacity == 0u){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap cannot initialize: effective capacity is zero (resource={}, sampler={})"), resourceCapacity, samplerCapacity);
        return failInitialization();
    }

    if(!initializeStorage(resourceCapacity, samplerCapacity, accelStructCapacity)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap failed to initialize persistent metadata storage."));
        return failInitialization();
    }

    BindlessLayoutDesc resourceLayoutDesc;
    resourceLayoutDesc
        .setLayoutType(BindlessLayoutType::MutableSrvUavCbv)
        .setMaxCapacity(resourceCapacity)
        .setVisibility(ShaderType::All)
        .setDescriptorSetIndex(m_desc.bindlessHeapAbi.resourceSetIndex)
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImage), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureUav(getRegisterSlot(GpuDescriptorClass::StorageImage), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TypedBufferSrv(getRegisterSlot(GpuDescriptorClass::SampledBuffer), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::StructuredBufferUav(getRegisterSlot(GpuDescriptorClass::StorageBuffer), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::ConstantBuffer(getRegisterSlot(GpuDescriptorClass::UniformBuffer), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImage2DArray), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImage3D), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImage2DArrayUint), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImageCube), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImage1D), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImage2DMS), resourceCapacity))
        .addRegisterSpace(BindingLayoutItem::TextureSrv(getRegisterSlot(GpuDescriptorClass::SampledImageCubeArray), resourceCapacity))
    ;

    auto resourceLayout = m_device.createBindlessLayout(resourceLayoutDesc);
    if(resourceLayout)
        m_resourceLayout = Move(*resourceLayout);
    else
        m_resourceLayout.reset();
    if(!resourceLayout){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap failed to create resource bindless layout."));
        return failInitialization();
    }
    BindlessLayoutDesc samplerLayoutDesc;
    samplerLayoutDesc
        .setLayoutType(BindlessLayoutType::MutableSampler)
        .setMaxCapacity(samplerCapacity)
        .setVisibility(ShaderType::All)
        .setDescriptorSetIndex(m_desc.bindlessHeapAbi.samplerSetIndex)
        .addRegisterSpace(BindingLayoutItem::Sampler(getRegisterSlot(GpuDescriptorClass::Sampler), samplerCapacity))
    ;

    auto samplerLayout = m_device.createBindlessLayout(samplerLayoutDesc);
    if(samplerLayout)
        m_samplerLayout = Move(*samplerLayout);
    else
        m_samplerLayout.reset();
    if(!samplerLayout){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap failed to create sampler bindless layout."));
        return failInitialization();
    }
    if(accelStructCapacity != 0u){
        BufferDesc tableDesc;
        tableDesc.setByteSize(static_cast<u64>(accelStructCapacity) * sizeof(u64))
            .setStructStride(sizeof(u64))
            .setCpuAccess(CpuAccessMode::Write)
            .setQueueSharing(ResourceQueueSharing::GraphicsAndAsyncCompute)
            .enableAutomaticStateTracking(ResourceStates::ShaderResource)
        ;
        auto table = m_device.createBuffer(tableDesc);
        if(!table){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: Failed to create the TLAS address table."));
            return failInitialization();
        }
        m_accelStructAddressTable = Move(*table);
        BindlessLayoutDesc accelStructLayoutDesc;
        accelStructLayoutDesc
            .setLayoutType(BindlessLayoutType::Immutable)
            .setMaxCapacity(1u)
            .setVisibility(ShaderType::All)
            .setDescriptorSetIndex(m_desc.bindlessHeapAbi.accelStructSetIndex)
            .addRegisterSpace(BindingLayoutItem::StructuredBufferSrv(getRegisterSlot(GpuDescriptorClass::AccelStruct), 1u))
        ;
        auto accelStructLayout = m_device.createBindlessLayout(accelStructLayoutDesc);
        if(accelStructLayout)
            m_accelStructLayout = Move(*accelStructLayout);
        else
            m_accelStructLayout.reset();
        if(!accelStructLayout){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap failed to create the TLAS descriptor-buffer layout."));
            return failInitialization();
        }
    }

    const u32 offsetAlignmentBytes = m_context.descriptorBufferManager->getOffsetAlignmentBytes();
    const auto resourceLayoutBytes = AlignUpChecked<u32>(m_resourceLayout->getDescriptorBufferSetSizeBytes(), offsetAlignmentBytes);
    const auto accelStructLayoutBytes = AlignUpChecked<u32>(m_accelStructLayout ? m_accelStructLayout->getDescriptorBufferSetSizeBytes() : 0u, offsetAlignmentBytes);
    if(!resourceLayoutBytes || !accelStructLayoutBytes){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap initial descriptor layouts overflow aligned 32-bit storage."));
        return failInitialization();
    }
    const u64 requiredResourceBytes = static_cast<u64>(*resourceLayoutBytes) + static_cast<u64>(*accelStructLayoutBytes);
    if(requiredResourceBytes > UINT32_MAX){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap initial descriptor layouts exceed 32-bit storage."));
        return failInitialization();
    }
    if(!m_context.descriptorBufferManager->reserveInitialCapacityForBindingGeneration(static_cast<u32>(requiredResourceBytes), m_samplerLayout->getDescriptorBufferSetSizeBytes(), m_descriptorBufferGeneration))
        return failInitialization();

    if(!DescriptorBufferWriter(*this).initialize(offsetAlignmentBytes))
        return failInitialization();

    auto& manager = *MakeNotNull(m_context.descriptorBufferManager);
    b8 managerGenerationReady = false;
    {
        ScopedLock lifecycleLock(manager.m_lifecycleMutex);
        managerGenerationReady = manager.m_enabled && !manager.m_lifecycleTransitioning && manager.m_bindingGeneration == m_descriptorBufferGeneration;
    }
    if(!managerGenerationReady)
        return failInitialization();
    m_pendingRecordingCount = 0u;
    m_retiredCount = 0u;
    m_lastHeapUseID = 0u;
    const GpuDescriptorHeapAbi& abi = m_desc.bindlessHeapAbi;
    const u32 maxBoundDescriptorSets = limits.maxBoundDescriptorSets;
    const BindingLayout* const resLayout = m_resourceLayout.get();
    const BindingLayout* const sampLayout = m_samplerLayout.get();
    const BindingLayout* const asLayout = m_accelStructLayout.get();
    const BindlessLayoutDesc* const resDesc = resLayout ? resLayout->getBindlessDesc() : nullptr;
    const BindlessLayoutDesc* const sampDesc = sampLayout ? sampLayout->getBindlessDesc() : nullptr;
    const BindlessLayoutDesc* const asDesc = asLayout ? asLayout->getBindlessDesc() : nullptr;
    m_staticBindingContractValid =
        abi.valid()
        && abi.resourceSetIndex == 0u
        && abi.samplerSetIndex == abi.resourceSetIndex + 1u
        && abi.accelStructSetIndex == abi.samplerSetIndex + 1u
        && abi.resourceSetIndex < maxBoundDescriptorSets
        && abi.samplerSetIndex < maxBoundDescriptorSets
        && abi.accelStructSetIndex < maxBoundDescriptorSets
        && m_descriptorBufferGeneration != 0u
        && resLayout != nullptr
        && sampLayout != nullptr
        && &resLayout->m_context == &m_context
        && &sampLayout->m_context == &m_context
        && (!asLayout || &asLayout->m_context == &m_context)
        && resLayout->m_descriptorBufferSegmentKind == DescriptorBufferSegmentKind::Resource
        && sampLayout->m_descriptorBufferSegmentKind == DescriptorBufferSegmentKind::Sampler
        && (!asLayout || asLayout->m_descriptorBufferSegmentKind == DescriptorBufferSegmentKind::Resource)
        && resDesc != nullptr
        && sampDesc != nullptr
        && resDesc->descriptorSetIndex == abi.resourceSetIndex
        && sampDesc->descriptorSetIndex == abi.samplerSetIndex
        && resDesc->maxCapacity == m_resourceSlots.capacity
        && sampDesc->maxCapacity == m_samplerSlots.capacity
        && (!asLayout || (asDesc != nullptr && asDesc->descriptorSetIndex == abi.accelStructSetIndex && asDesc->maxCapacity == 1u && m_accelStructAddressTable && m_accelStructAddressTable->getCreationDescription().byteSize == static_cast<u64>(m_accelStructSlots.capacity) * sizeof(u64) && m_accelStructBufferBlock.sizeBytes == asLayout->m_descriptorBufferSetSizeBytes && offsetAlignmentBytes != 0u && (m_accelStructBufferBlock.offsetBytes % offsetAlignmentBytes) == 0u))
        && m_resourceBufferBlock.sizeBytes == resLayout->m_descriptorBufferSetSizeBytes
        && m_samplerBufferBlock.sizeBytes == sampLayout->m_descriptorBufferSetSizeBytes
        && offsetAlignmentBytes != 0u
        && (m_resourceBufferBlock.offsetBytes % offsetAlignmentBytes) == 0u
        && (m_samplerBufferBlock.offsetBytes % offsetAlignmentBytes) == 0u
    ;
    m_initialized.store(true, MemoryOrder::release);
    syncDynamicReadinessFlagLocked();
    publishBindingFastVersionLocked();

    NWB_LOGGER_INFO(
        FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap initialized (descriptor buffer): resource capacity {}, sampler capacity {} (sets {}/{}).")
        , resourceCapacity
        , samplerCapacity
        , m_desc.bindlessHeapAbi.resourceSetIndex
        , m_desc.bindlessHeapAbi.samplerSetIndex
    );
    return true;
}

void GpuDescriptorHeap::shutdown(){
    collectRetired();

    ScopedLock lock(m_mutex);
    if(m_activePendingRecordingLeaseCount != 0u || !m_heapUses.empty()){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap shutdown rejected while pending recordings or command buffers still reference the heap."));
        return;
    }

    shutdownLocked();
}

GpuDescriptorHeapLifecycleStatistics GpuDescriptorHeap::lifecycleStatistics()const noexcept{
    NothrowScopedLock lock(m_mutex);

    GpuDescriptorHeapLifecycleStatistics statistics;
    statistics.initialized = m_initialized.load(MemoryOrder::relaxed);
    statistics.resourceCapacity = m_resourceSlots.capacity;
    statistics.samplerCapacity = m_samplerSlots.capacity;
    statistics.accelStructCapacity = m_accelStructSlots.capacity;
    statistics.pendingRetiredSlotCount = m_pendingRecordingCount + m_retiredCount;

    for(const SlotState::Enum slotState : m_resourceSlots.slotStates){
        if(slotState == SlotState::Live)
            ++statistics.resourceLiveSlotCount;
    }
    for(const SlotState::Enum slotState : m_samplerSlots.slotStates){
        if(slotState == SlotState::Live)
            ++statistics.samplerLiveSlotCount;
    }
    for(const SlotState::Enum slotState : m_accelStructSlots.slotStates){
        if(slotState == SlotState::Live)
            ++statistics.accelStructLiveSlotCount;
    }

    for(const HeapUse& heapUse : m_heapUses){
        if(heapUse.submissionToken.valid())
            ++statistics.acceptedHeapUseCount;
        else if(heapUse.commandBuffer)
            ++statistics.unsubmittedHeapUseCount;
        else
            ++statistics.abandonedHeapUseCount;
    }
    return statistics;
}

Expected<GpuDescriptorHandle> GpuDescriptorHeap::allocate(const GpuDescriptorClass::Enum descriptorClass){
    b8 hasRetiredSlots = false;
    {
        ScopedLock lock(m_mutex);
        hasRetiredSlots = m_initialized.load(MemoryOrder::relaxed) && descriptorClass < GpuDescriptorClass::kCount && (descriptorClass != GpuDescriptorClass::AccelStruct || m_accelStructLayout) && m_retiredCount != 0u;
    }
    if(hasRetiredSlots)
        collectRetired();

    ScopedLock lock(m_mutex);

    if(!m_initialized.load(MemoryOrder::relaxed)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::allocate called before initialize."));
        return MakeUnexpected(Failure{});
    }
    if(descriptorClass >= GpuDescriptorClass::kCount){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::allocate called with invalid class {}."), static_cast<u32>(descriptorClass));
        return MakeUnexpected(Failure{});
    }
    if(descriptorClass == GpuDescriptorClass::AccelStruct && !m_accelStructLayout){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::allocate: AccelStruct requires the descriptor-buffer TLAS layout."));
        return MakeUnexpected(Failure{});
    }

    DescriptorBufferManager* const manager = m_context.descriptorBufferManager;
    if(!manager || manager != &m_device.m_descriptorBufferManager){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::allocate rejected an unavailable manager."));
        return MakeUnexpected(Failure{});
    }
    ScopedLock lifecycleLock(manager->m_lifecycleMutex);
    if(!manager->m_enabled || manager->m_lifecycleTransitioning || m_descriptorBufferGeneration == 0u || manager->m_bindingGeneration != m_descriptorBufferGeneration){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::allocate rejected a stale descriptor generation."));
        return MakeUnexpected(Failure{});
    }

    SlotAllocator& allocator = allocatorForClass(descriptorClass);
    if(allocator.freeCount > allocator.freeList.size())
        TerminateInvariant();
    u32 slot = Limit<u32>::s_Max;
    b8 recycled = false;
    if(allocator.freeCount != 0u){
        slot = allocator.freeList[allocator.freeCount - 1u];
        recycled = true;
    }
    else if(allocator.nextFresh < allocator.capacity)
        slot = allocator.nextFresh;
    else{
        const TStringView namespaceName = descriptorClass == GpuDescriptorClass::Sampler ? FOUNDATION_TEXT("sampler") : (descriptorClass == GpuDescriptorClass::AccelStruct ? FOUNDATION_TEXT("accel-struct") : FOUNDATION_TEXT("resource"));
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::allocate: {} namespace exhausted (capacity {})."), namespaceName, allocator.capacity);
        return MakeUnexpected(Failure{});
    }

    if(slot >= allocator.slotStates.size() || slot >= allocator.allocatedClasses.size() || allocator.slotStates[slot] != SlotState::Free || allocator.allocatedClasses[slot] != static_cast<u8>(GpuDescriptorClass::kCount)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::allocate: slot allocator state is invalid for class {} slot {}."), static_cast<u32>(descriptorClass), slot);
        return MakeUnexpected(Failure{});
    }
    if(recycled)
        --allocator.freeCount;
    else
        ++allocator.nextFresh;
    allocator.slotStates[slot] = SlotState::Live;
    allocator.allocatedClasses[slot] = static_cast<u8>(descriptorClass);

    return GpuDescriptorHandle::Make(descriptorClass, slot);
}

void GpuDescriptorHeap::free(const GpuDescriptorHandle handle){
    {
        ScopedLock lock(m_mutex);
        if(!m_initialized.load(MemoryOrder::relaxed))
            return;
        if(!handle.valid())
            return;
        if(handle.descriptorClass() >= GpuDescriptorClass::kCount)
            return;
        if(handle.descriptorClass() == GpuDescriptorClass::AccelStruct && !m_accelStructLayout)
            return;

        SlotAllocator& allocator = allocatorForClass(handle.descriptorClass());
        if(handle.slot() >= allocator.slotStates.size() || handle.slot() >= allocator.allocatedClasses.size() || allocator.slotStates[handle.slot()] != SlotState::Live || allocator.allocatedClasses[handle.slot()] != static_cast<u8>(handle.descriptorClass())){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::free rejected stale, retagged, or already-retired handle {}."), handle.value);
            return;
        }
        if(m_activePendingRecordingLeaseCount != 0u){
            if(m_pendingRecordingCount >= m_pendingRecording.size()){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap pending-recording journal is exhausted."));
                return;
            }
            allocator.slotStates[handle.slot()] = SlotState::PendingRecording;
            m_pendingRecording[m_pendingRecordingCount] = handle;
            ++m_pendingRecordingCount;
        }
        else{
            if(m_retiredCount >= m_retired.size()){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap retirement journal is exhausted."));
                return;
            }
            allocator.slotStates[handle.slot()] = SlotState::Retired;
            m_retired[m_retiredCount] = RetiredSlot{ m_lastHeapUseID, handle };
            ++m_retiredCount;
            m_hasPendingRetirementWork.store(true, MemoryOrder::release);
        }
        if(handle.descriptorClass() == GpuDescriptorClass::AccelStruct)
            publishBindingFastVersionLocked();
    }
}

u32 GpuDescriptorHeap::getRegisterSlot(const GpuDescriptorClass::Enum descriptorClass)const noexcept{
    const GpuDescriptorHeapAbi& abi = m_desc.bindlessHeapAbi;
    switch(descriptorClass){
    case GpuDescriptorClass::SampledImage:  return abi.sampledImageBinding;
    case GpuDescriptorClass::StorageImage:  return abi.storageImageBinding;
    case GpuDescriptorClass::SampledBuffer: return abi.sampledBufferBinding;
    case GpuDescriptorClass::StorageBuffer: return abi.storageBufferBinding;
    case GpuDescriptorClass::UniformBuffer: return abi.uniformBufferBinding;
    case GpuDescriptorClass::AccelStruct:   return abi.accelStructBinding;
    case GpuDescriptorClass::Sampler:       return abi.samplerBinding;
    case GpuDescriptorClass::SampledImage2DArray: return abi.sampledImage2DArrayBinding;
    case GpuDescriptorClass::SampledImage3D: return abi.sampledImage3DBinding;
    case GpuDescriptorClass::SampledImage2DArrayUint: return abi.sampledImage2DArrayUintBinding;
    case GpuDescriptorClass::SampledImageCube: return abi.sampledImageCubeBinding;
    case GpuDescriptorClass::SampledImage1D: return abi.sampledImage1DBinding;
    case GpuDescriptorClass::SampledImage2DMS: return abi.sampledImage2DMSBinding;
    case GpuDescriptorClass::SampledImageCubeArray: return abi.sampledImageCubeArrayBinding;
    default:                                return 0u;
    }
}

GpuDescriptorHeap::SlotAllocator& GpuDescriptorHeap::allocatorForClass(const GpuDescriptorClass::Enum descriptorClass)noexcept{
    if(descriptorClass == GpuDescriptorClass::Sampler)
        return m_samplerSlots;
    if(descriptorClass == GpuDescriptorClass::AccelStruct)
        return m_accelStructSlots;
    return m_resourceSlots;
}

void GpuDescriptorHeap::releaseRetainedDescriptorResource(const GpuDescriptorHandle handle)noexcept{
    if(handle.descriptorClass() == GpuDescriptorClass::Sampler){
        if(handle.slot() < m_samplerDescriptorResources.size())
            m_samplerDescriptorResources[handle.slot()].reset();
        return;
    }

    __hidden_vulkan_descriptor_heap::RemoveDescriptorHandle(m_dynamicReadinessSlots, handle);
    __hidden_vulkan_descriptor_heap::RemoveDescriptorHandle(m_concurrentAdmissionSlots, handle);
    syncDynamicReadinessFlagLocked();

    if(handle.descriptorClass() == GpuDescriptorClass::AccelStruct){
        if(handle.slot() < m_accelStructResources.size())
            m_accelStructResources[handle.slot()].reset();
        publishBindingFastVersionLocked();
        return;
    }

    if(handle.slot() < m_resourceDescriptorBuffers.size())
        m_resourceDescriptorBuffers[handle.slot()].reset();
    if(handle.slot() < m_resourceDescriptorBufferRanges.size())
        m_resourceDescriptorBufferRanges[handle.slot()] = s_EntireBuffer;
    if(handle.slot() < m_resourceDescriptorTextures.size())
        m_resourceDescriptorTextures[handle.slot()].reset();
    if(handle.slot() < m_resourceDescriptorTextureSubresources.size())
        m_resourceDescriptorTextureSubresources[handle.slot()] = s_AllSubresources;
}

void GpuDescriptorHeap::shutdownForDeviceTeardown()noexcept{
    NothrowScopedLock lock(m_mutex);
    resetStateForShutdownLocked();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuDescriptorHeap::shutdownLocked(){
    if(m_context.descriptorBufferManager){
        if(m_resourceBufferBlock.valid())
            m_context.descriptorBufferManager->freeForBindingGeneration(m_resourceBufferBlock, m_descriptorBufferGeneration);
        if(m_samplerBufferBlock.valid())
            m_context.descriptorBufferManager->freeForBindingGeneration(m_samplerBufferBlock, m_descriptorBufferGeneration);
        if(m_accelStructBufferBlock.valid())
            m_context.descriptorBufferManager->freeForBindingGeneration(m_accelStructBufferBlock, m_descriptorBufferGeneration);
    }

    resetStateForShutdownLocked();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuDescriptorHeap::resetStateForShutdownLocked()noexcept{
    for(HeapUse& heapUse : m_heapUses){
        if(!heapUse.commandBuffer)
            continue;

        auto& referencedHeaps = heapUse.commandBuffer->m_referencedDescriptorHeaps;
        for(usize heapIndex = 0u; heapIndex < referencedHeaps.size(); ++heapIndex){
            if(referencedHeaps[heapIndex].get() != this)
                continue;

            referencedHeaps.erase(referencedHeaps.begin() + heapIndex);
            break;
        }
        heapUse.commandBuffer->m_trackedDescriptorHeapQueue = {};
        heapUse.commandBuffer->m_trackedDescriptorHeapUseID = 0u;
        heapUse.commandBuffer->m_trackedDescriptorHeapUseIndexHint = 0u;
        heapUse.commandBuffer = nullptr;
    }

    m_resourceBufferBlock = {};
    m_samplerBufferBlock = {};
    m_accelStructBufferBlock = {};
    m_accelStructAddressTable.reset();
    m_accelStructResources.clear();
    m_resourceDescriptorBuffers.clear();
    m_resourceDescriptorBufferRanges.clear();
    m_resourceDescriptorTextures.clear();
    m_resourceDescriptorTextureSubresources.clear();
    m_samplerDescriptorResources.clear();
    for(u32 i = 0u; i < GpuDescriptorClass::kCount; ++i)
        m_classBufferOffset[i] = 0u;

    m_resourceLayout = nullptr;
    m_samplerLayout = nullptr;
    m_accelStructLayout = nullptr;

    m_resourceSlots.clear();
    m_samplerSlots.clear();
    m_accelStructSlots.clear();
    m_pendingRecording.clear();
    m_retired.clear();
    m_storageArena.reset();
    m_heapUses.clear();
    m_dynamicReadinessSlots.clear();
    m_concurrentAdmissionSlots.clear();
    m_verifiedConcurrentQueueMask.store(0u, MemoryOrder::release);
    m_pendingRecordingCount = 0u;
    m_retiredCount = 0u;
    m_activePendingRecordingLeaseCount = 0u;
    m_lastHeapUseID = 0u;
    m_descriptorBufferGeneration = 0u;
    m_hasPendingRetirementWork.store(false, MemoryOrder::release);
    m_desc = {};

    m_initialized.store(false, MemoryOrder::release);
    m_staticBindingContractValid = false;
    m_hasDynamicReadinessSlots.store(false, MemoryOrder::release);
    m_bindingFastVersion.store(0u, MemoryOrder::release);
}

b8 GpuDescriptorHeap::initializeStorage(const u32 resourceCapacity, const u32 samplerCapacity, const u32 accelStructCapacity){
    const usize retirementJournalCapacity = AddSize(AddSize(resourceCapacity, samplerCapacity), accelStructCapacity);
    const Array<usize, 11> tableBytes = {{
        SlotAllocator::RequiredBytes(resourceCapacity),
        SlotAllocator::RequiredBytes(samplerCapacity),
        SlotAllocator::RequiredBytes(accelStructCapacity),
        FixedTable<RayTracingAccelStructHandle>::RequiredBytes(accelStructCapacity),
        FixedTable<BufferHandle>::RequiredBytes(resourceCapacity),
        FixedTable<BufferRange>::RequiredBytes(resourceCapacity),
        FixedTable<TextureHandle>::RequiredBytes(resourceCapacity),
        FixedTable<TextureSubresourceSet>::RequiredBytes(resourceCapacity),
        FixedTable<SamplerHandle>::RequiredBytes(samplerCapacity),
        FixedTable<GpuDescriptorHandle>::RequiredBytes(retirementJournalCapacity),
        FixedTable<RetiredSlot>::RequiredBytes(retirementJournalCapacity),
    }};
    usize arenaBytes = 0u;
    for(const usize bytes : tableBytes)
        arenaBytes = AddSize(arenaBytes, bytes);
    m_storageArena.emplace(VulkanArenaScope::s_DescriptorHeapStorageArena, arenaBytes);
    Alloc::PersistentArena& arena = *m_storageArena;
    if(
        !m_resourceSlots.initialize(arena, resourceCapacity)
        || !m_samplerSlots.initialize(arena, samplerCapacity)
        || !m_accelStructSlots.initialize(arena, accelStructCapacity)
        || !m_accelStructResources.initialize(arena, accelStructCapacity)
        || !m_resourceDescriptorBuffers.initialize(arena, resourceCapacity)
        || !m_resourceDescriptorBufferRanges.initialize(arena, resourceCapacity)
        || !m_resourceDescriptorTextures.initialize(arena, resourceCapacity)
        || !m_resourceDescriptorTextureSubresources.initialize(arena, resourceCapacity)
        || !m_samplerDescriptorResources.initialize(arena, samplerCapacity)
        || !m_pendingRecording.initialize(arena, retirementJournalCapacity)
        || !m_retired.initialize(arena, retirementJournalCapacity)
    )
        return false;

    for(auto& resource : m_accelStructResources)
        resource = RayTracingAccelStructHandle(nullptr, RayTracingAccelStructHandle::deleter_type(&m_context.objectArena));
    for(auto& resource : m_resourceDescriptorBuffers)
        resource = BufferHandle(nullptr, BufferHandle::deleter_type(&m_context.objectArena));
    for(auto& range : m_resourceDescriptorBufferRanges)
        range = s_EntireBuffer;
    for(auto& resource : m_resourceDescriptorTextures)
        resource = TextureHandle(nullptr, TextureHandle::deleter_type(&m_context.objectArena));
    for(auto& subresources : m_resourceDescriptorTextureSubresources)
        subresources = s_AllSubresources;
    for(auto& resource : m_samplerDescriptorResources)
        resource = SamplerHandle(nullptr, SamplerHandle::deleter_type(&m_context.objectArena));
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

