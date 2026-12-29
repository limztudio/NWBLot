// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/graphics/vulkan/backend.h>
#include "descriptor_class_policy.h"
#include "descriptor_buffer_writer.h"
#include "descriptor_image_policy.h"

#include <core/common/log.h>
#include <core/graphics/rhi/queue_sharing.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_vulkan_descriptor_buffer{
    void EnsureDescriptorSlotCapacity(Vector<GpuDescriptorHandle, Alloc::GlobalArena>& slots){
        if(slots.size() == slots.capacity())
            slots.reserve(slots.capacity() == 0u ? 16u : slots.capacity() * 2u);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename HandleT, typename ResourceT>
b8 GpuDescriptorHeap::commitDescriptorWriteLocked(
    const GpuDescriptorHandle handle,
    const DescriptorWriteItem& writeItem,
    const GpuDescriptorClass::Enum descriptorClass,
    const b8 needsDynamicReadiness,
    const b8 needsConcurrentAdmission,
    const b8 alwaysPublishFastVersion,
    ResourceT* const resource,
    HandleT& retained
){
    const b8 hadRetained = static_cast<b8>(retained != nullptr);
    HandleT candidate(nullptr, typename HandleT::deleter_type(&m_context.objectArena));
    if(!hadRetained){
        candidate = HandleT(resource, typename HandleT::deleter_type(&m_context.objectArena));
        if(needsDynamicReadiness)
            __hidden_vulkan_descriptor_buffer::EnsureDescriptorSlotCapacity(m_dynamicReadinessSlots);
        if(needsConcurrentAdmission)
            __hidden_vulkan_descriptor_buffer::EnsureDescriptorSlotCapacity(m_concurrentAdmissionSlots);
    }
    if(!DescriptorBufferWriter(*this).write(writeItem, descriptorClass))
        return false;
    if(!hadRetained){
        retained = Move(candidate);
        if(needsDynamicReadiness){
            m_dynamicReadinessSlots.push_back(handle);
            syncDynamicReadinessFlagLocked();
        }
        if(needsConcurrentAdmission){
            m_concurrentAdmissionSlots.push_back(handle);
            m_verifiedConcurrentQueueMask.store(0u, MemoryOrder::release);
        }
    }
    if(alwaysPublishFastVersion || (!hadRetained && (needsDynamicReadiness || needsConcurrentAdmission)))
        publishBindingFastVersionLocked();
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuDescriptorHeap::write(const GpuDescriptorHandle handle, const DescriptorWriteItem& item){
    ScopedLock lock(m_mutex);

    if(!m_initialized.load(MemoryOrder::relaxed)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write called before initialize."));
        return false;
    }
    if(!handle.valid()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write called with an invalid handle."));
        return false;
    }

    const GpuDescriptorClass::Enum descriptorClass = handle.descriptorClass();
    if(descriptorClass >= GpuDescriptorClass::kCount){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: handle has invalid class {}."), static_cast<u32>(descriptorClass));
        return false;
    }
    if(descriptorClass == GpuDescriptorClass::AccelStruct && !m_accelStructLayout){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: AccelStruct requires the descriptor-buffer TLAS layout."));
        return false;
    }
    DescriptorBufferManager* const manager = m_context.descriptorBufferManager;
    if(!manager || manager != &m_device.m_descriptorBufferManager){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected an unavailable manager."));
        return false;
    }
    {
        ScopedLock lifecycleLock(manager->m_lifecycleMutex);
        if(!manager->m_enabled || manager->m_lifecycleTransitioning || m_descriptorBufferGeneration == 0u || manager->m_bindingGeneration != m_descriptorBufferGeneration){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a stale descriptor generation."));
            return false;
        }
    }

    SlotAllocator& allocator = allocatorForClass(descriptorClass);
    if(handle.slot() >= allocator.slotStates.size() || handle.slot() >= allocator.allocatedClasses.size() || allocator.slotStates[handle.slot()] != SlotState::Live || allocator.allocatedClasses[handle.slot()] != static_cast<u8>(descriptorClass)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected stale, retagged, or retired handle {}."), handle.value);
        return false;
    }
    if(!DescriptorClassPolicy::IsResourceTypeCompatible(descriptorClass, item.type)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected resource type {} for descriptor class {}."), static_cast<u32>(item.type), static_cast<u32>(descriptorClass));
        return false;
    }

    DescriptorWriteItem writeItem = item;
    writeItem.slot = getRegisterSlot(descriptorClass);
    writeItem.arrayElement = handle.slot();

    if(descriptorClass == GpuDescriptorClass::AccelStruct){
        if(handle.slot() >= m_accelStructResources.size()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: AccelStruct handle slot {} is out of range."), handle.slot());
            return false;
        }
        auto* const accelStruct = static_cast<AccelStruct*>(writeItem.resourceHandle);
        if(!m_device.isAccelStructReadyForGpuUse(accelStruct)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a foreign or unready AccelStruct."));
            return false;
        }
        Buffer* const backingBuffer = accelStruct->getBackingBuffer();
        if(!backingBuffer || !isResourceAdmittedToActiveUsesLocked(backingBuffer->getQueueAdmissionSnapshot())){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected an AccelStruct unavailable to an active exact queue."));
            return false;
        }
        if(!accelStruct->m_isTopLevelAtCreation){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a bottom-level AccelStruct."));
            return false;
        }
        RayTracingAccelStructHandle& retained = m_accelStructResources[handle.slot()];
        if(retained && retained.get() != accelStruct){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: cannot replace a live AccelStruct descriptor slot; allocate a fresh handle."));
            return false;
        }
        if(retained)
            return true;
        const ResourceQueueAdmissionSnapshot& admission = backingBuffer->getQueueAdmissionSnapshot();
        const b8 needsDynamicReadiness = accelStruct->m_desc.isVirtual || !backingBuffer->m_managed || backingBuffer->m_creationDesc.isVirtual;
        const b8 needsConcurrentAdmission = !admission.valid() || admission.usesConcurrentSharing;
        return commitDescriptorWriteLocked(handle, writeItem, descriptorClass, needsDynamicReadiness, needsConcurrentAdmission, true, accelStruct, retained);
    }

    if(descriptorClass == GpuDescriptorClass::Sampler){
        if(handle.slot() >= m_samplerDescriptorResources.size()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: sampler slot {} is outside the retained table."), handle.slot());
            return false;
        }
        auto* const sampler = static_cast<Sampler*>(writeItem.resourceHandle);
        if(!sampler || &sampler->m_context != &m_context || sampler->m_sampler == VK_NULL_HANDLE){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a foreign or unready Sampler."));
            return false;
        }
        SamplerHandle& retained = m_samplerDescriptorResources[handle.slot()];
        if(retained && retained.get() != sampler){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: live Sampler replacement requires a fresh handle."));
            return false;
        }
        return commitDescriptorWriteLocked(handle, writeItem, descriptorClass, false, false, false, sampler, retained);
    }

    if(handle.slot() >= m_resourceDescriptorBuffers.size() || handle.slot() >= m_resourceDescriptorTextures.size()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: resource slot {} is outside the retained tables."), handle.slot());
        return false;
    }

    if(item.type == ResourceType::TextureSrv || item.type == ResourceType::TextureUav){
        auto* const texture = static_cast<Texture*>(writeItem.resourceHandle);
        if(!m_device.isTextureReadyForGpuUse(texture)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a foreign or unready Texture."));
            return false;
        }
        if(!isResourceAdmittedToActiveUsesLocked(texture->getQueueAdmissionSnapshot())){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a Texture unavailable to an active exact queue."));
            return false;
        }

        if(!DescriptorImagePolicy::Validate(descriptorClass, writeItem, texture->getCreationDescription()))
            return false;

        TextureHandle& retained = m_resourceDescriptorTextures[handle.slot()];
        if(m_resourceDescriptorBuffers[handle.slot()] || (retained && retained.get() != texture)){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: live Texture replacement requires a fresh handle."));
            return false;
        }
        const ResourceQueueAdmissionSnapshot& admission = texture->getQueueAdmissionSnapshot();
        const b8 needsDynamicReadiness = !texture->m_managed || texture->m_creationDesc.isVirtual;
        const b8 needsConcurrentAdmission = !admission.valid() || admission.usesConcurrentSharing;
        if(!commitDescriptorWriteLocked(handle, writeItem, descriptorClass, needsDynamicReadiness, needsConcurrentAdmission, true, texture, retained))
            return false;
        m_resourceDescriptorTextureSubresources[handle.slot()] = writeItem.subresources.resolve(texture->getCreationDescription(), TextureSubresourceMipResolve::Range);
        return true;
    }

    auto* const buffer = static_cast<Buffer*>(writeItem.resourceHandle);
    VkBufferUsageFlags requiredUsage = VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
    if(descriptorClass == GpuDescriptorClass::SampledBuffer)
        requiredUsage |= VK_BUFFER_USAGE_UNIFORM_TEXEL_BUFFER_BIT;
    else if(descriptorClass == GpuDescriptorClass::StorageBuffer)
        requiredUsage |= VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    else if(descriptorClass == GpuDescriptorClass::UniformBuffer)
        requiredUsage |= VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    else{
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected an invalid Buffer descriptor class."));
        return false;
    }
    if(!m_device.isBufferReadyForGpuUse(buffer, requiredUsage)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a foreign or unready Buffer."));
        return false;
    }
    if(!isResourceAdmittedToActiveUsesLocked(buffer->getQueueAdmissionSnapshot())){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected a Buffer unavailable to an active exact queue."));
        return false;
    }
    if(descriptorClass == GpuDescriptorClass::SampledBuffer){
        const BufferDesc& bufferDesc = buffer->getCreationDescription();
        const Format::Enum format = writeItem.format != Format::UNKNOWN ? writeItem.format : bufferDesc.format;
        if(format == Format::UNKNOWN || format >= Format::kCount){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write rejected an invalid sampled-buffer format."));
            return false;
        }
        const FormatInfo& formatInfo = GetFormatInfo(format);
        if(formatInfo.kind != FormatKind::Integer || formatInfo.isSigned){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write requires an unsigned-integer sampled-buffer format."));
            return false;
        }
    }

    BufferHandle& retained = m_resourceDescriptorBuffers[handle.slot()];
    if(m_resourceDescriptorTextures[handle.slot()] || (retained && retained.get() != buffer)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Vulkan: GpuDescriptorHeap::write: live Buffer replacement requires a fresh handle."));
        return false;
    }
    const ResourceQueueAdmissionSnapshot& admission = buffer->getQueueAdmissionSnapshot();
    const b8 needsDynamicReadiness = !buffer->m_managed || buffer->m_creationDesc.isVirtual;
    const b8 needsConcurrentAdmission = !admission.valid() || admission.usesConcurrentSharing;
    if(!commitDescriptorWriteLocked(handle, writeItem, descriptorClass, needsDynamicReadiness, needsConcurrentAdmission, false, buffer, retained))
        return false;
    m_resourceDescriptorBufferRanges[handle.slot()] = writeItem.range.resolve(buffer->getCreationDescription());
    return true;
}

b8 GpuDescriptorHeap::resolveBdaBinding(
    const GpuResourceBinding& binding,
    const ResourceStates::Mask targetState,
    const GpuResourceAccess::Enum access,
    const b8 isWrite,
    ResolvedBindlessResource& outEntry
)const noexcept{
    BufferHandle bdaBuffer;
    u64 bdaOffset = 0u;
    if(!m_device.resolveBufferDeviceAddress(binding.deviceAddress, bdaBuffer, bdaOffset) || !bdaBuffer)
        return false;
    const u64 fullSize = bdaBuffer->m_creationDesc.byteSize;
    if(bdaOffset > fullSize || binding.byteOffset > fullSize - bdaOffset)
        return false;
    const u64 effectiveOffset = bdaOffset + binding.byteOffset;
    const u64 remainingBytes = fullSize - effectiveOffset;
    if(binding.byteSize > remainingBytes)
        return false;
    const u64 resolvedSize = binding.byteSize != 0u ? binding.byteSize : remainingBytes;
    if(resolvedSize == 0u)
        return false;

    outEntry = ResolvedBindlessResource{};
    outEntry.kind = ResolvedBindlessResource::Kind::Buffer;
    outEntry.buffer = Move(bdaBuffer);
    outEntry.bufferRange = BufferRange(effectiveOffset, resolvedSize);
    outEntry.targetState = targetState;
    outEntry.access = access;
    outEntry.isWrite = isWrite;
    return true;
}

b8 GpuDescriptorHeap::resolveBufferSlotLocked(
    const u32 slot,
    const b8 allowStorage,
    const b8 allowSampled,
    const b8 allowUniform,
    const u64 extraByteOffset,
    const u64 extraByteSize,
    BufferHandle& outBuffer,
    BufferRange& outRange
)const noexcept{
    if(
        slot >= m_resourceSlots.slotStates.size()
        || slot >= m_resourceSlots.allocatedClasses.size()
        || slot >= m_resourceDescriptorBuffers.size()
        || slot >= m_resourceDescriptorBufferRanges.size()
        || m_resourceSlots.slotStates[slot] != SlotState::Live
    )
        return false;

    const GpuDescriptorClass::Enum allocatedClass = static_cast<GpuDescriptorClass::Enum>(m_resourceSlots.allocatedClasses[slot]);
    const b8 classMatches = (allowStorage && allocatedClass == GpuDescriptorClass::StorageBuffer)
        || (allowSampled && allocatedClass == GpuDescriptorClass::SampledBuffer)
        || (allowUniform && allocatedClass == GpuDescriptorClass::UniformBuffer);
    if(!classMatches)
        return false;

    const BufferHandle& buffer = m_resourceDescriptorBuffers[slot];
    if(!buffer)
        return false;

    BufferRange effectiveRange = m_resourceDescriptorBufferRanges[slot];
    if(extraByteOffset != 0u || extraByteSize != 0u){
        const BufferRange baseRange = effectiveRange.resolve(buffer->m_creationDesc);
        if(extraByteOffset > baseRange.byteSize || extraByteSize > baseRange.byteSize - extraByteOffset)
            return false;
        const u64 resolvedSize = extraByteSize != 0u ? extraByteSize : (baseRange.byteSize - extraByteOffset);
        if(resolvedSize == 0u)
            return false;
        effectiveRange = BufferRange(baseRange.byteOffset + extraByteOffset, resolvedSize);
    }

    outBuffer = buffer;
    outRange = effectiveRange;
    return true;
}

b8 GpuDescriptorHeap::resolveBindlessResources(
    const Span<const GpuResourceBinding> bindings,
    Vector<ResolvedBindlessResource, Alloc::ScratchArena>& outResolved
)const{
    if(bindings.empty())
        return true;

    ScopedLock lock(m_mutex);
    if(!m_initialized.load(MemoryOrder::relaxed))
        return false;

    outResolved.reserve(outResolved.size() + bindings.size());
    for(const GpuResourceBinding& binding : bindings){
        if(binding.kind == GpuResourceKind::Sampler || binding.kind == GpuResourceKind::SamplerComparison)
            continue;

        if(binding.kind == GpuResourceKind::DeviceAddress){
            if(binding.deviceAddress == 0u)
                continue;
            const b8 isWrite = (binding.access == GpuResourceAccess::Write || binding.access == GpuResourceAccess::ReadWrite);
            ResolvedBindlessResource entry{};
            if(!resolveBdaBinding(
                binding,
                isWrite ? ResourceStates::UnorderedAccess : ResourceStates::ShaderResource,
                binding.access,
                isWrite,
                entry
            ))
                return false;
            outResolved.push_back(Move(entry));
            continue;
        }

        if(binding.kind == GpuResourceKind::IndirectBuffer){
            if(binding.deviceAddress != 0u){
                ResolvedBindlessResource entry{};
                if(!resolveBdaBinding(binding, ResourceStates::IndirectArgument, GpuResourceAccess::Read, false, entry))
                    return false;
                outResolved.push_back(Move(entry));
                continue;
            }
            if(binding.slot == Limit<u32>::s_Max)
                continue;
            ResolvedBindlessResource entry{};
            if(!resolveBufferSlotLocked(
                binding.slot,
                true,
                true,
                true,
                binding.byteOffset,
                binding.byteSize,
                entry.buffer,
                entry.bufferRange
            ))
                return false;
            entry.kind = ResolvedBindlessResource::Kind::Buffer;
            entry.targetState = ResourceStates::IndirectArgument;
            entry.access = GpuResourceAccess::Read;
            entry.isWrite = false;
            outResolved.push_back(Move(entry));
            continue;
        }

        if(binding.slot == Limit<u32>::s_Max)
            continue;

        if(binding.kind == GpuResourceKind::AccelStruct){
            if(
                binding.slot >= m_accelStructSlots.slotStates.size()
                || binding.slot >= m_accelStructSlots.allocatedClasses.size()
                || binding.slot >= m_accelStructResources.size()
                || m_accelStructSlots.slotStates[binding.slot] != SlotState::Live
                || m_accelStructSlots.allocatedClasses[binding.slot] != static_cast<u8>(GpuDescriptorClass::AccelStruct)
            )
                return false;
            const RayTracingAccelStructHandle& accelStruct = m_accelStructResources[binding.slot];
            if(!accelStruct)
                return false;
            ResolvedBindlessResource entry{};
            entry.kind = ResolvedBindlessResource::Kind::AccelStruct;
            entry.accelStruct = accelStruct;
            entry.targetState = ResourceStates::AccelStructRead;
            entry.access = GpuResourceAccess::Read;
            entry.isWrite = false;
            outResolved.push_back(Move(entry));
            continue;
        }

        if(
            binding.slot >= m_resourceSlots.slotStates.size()
            || binding.slot >= m_resourceSlots.allocatedClasses.size()
            || m_resourceSlots.slotStates[binding.slot] != SlotState::Live
        )
            return false;

        b8 isTextureKind = false;
        b8 isRWTextureKind = false;
        switch(binding.kind){
        case GpuResourceKind::RWTexture1D:
        case GpuResourceKind::RWTexture2D:
        case GpuResourceKind::RWTexture3D:
        case GpuResourceKind::RWTexture2DArray:
            isTextureKind = true;
            isRWTextureKind = true;
            break;
        case GpuResourceKind::Texture1D:
        case GpuResourceKind::Texture2D:
        case GpuResourceKind::Texture2DMS:
        case GpuResourceKind::Texture3D:
        case GpuResourceKind::Texture2DArray:
        case GpuResourceKind::TextureCube:
        case GpuResourceKind::TextureCubeArray:
            isTextureKind = true;
            break;
        default:
            break;
        }

        const GpuDescriptorClass::Enum allocatedClass = static_cast<GpuDescriptorClass::Enum>(m_resourceSlots.allocatedClasses[binding.slot]);
        const GpuResourceAccess::Enum access = binding.kind == GpuResourceKind::ConstantBuffer
            ? GpuResourceAccess::Read
            : binding.access;
        const b8 isWrite = (access == GpuResourceAccess::Write || access == GpuResourceAccess::ReadWrite);
        const ResourceStates::Mask targetState = binding.kind == GpuResourceKind::ConstantBuffer
            ? ResourceStates::ConstantBuffer
            : (isWrite ? ResourceStates::UnorderedAccess : ResourceStates::ShaderResource);

        if(isTextureKind){
            if(binding.slot >= m_resourceDescriptorTextures.size() || binding.slot >= m_resourceDescriptorTextureSubresources.size())
                return false;
            const b8 classMatches = isRWTextureKind
                ? (allocatedClass == GpuDescriptorClass::StorageImage)
                : DescriptorClassPolicy::IsSampledImageClass(allocatedClass);
            if(!classMatches)
                return false;
            const TextureHandle& texture = m_resourceDescriptorTextures[binding.slot];
            if(!texture)
                return false;
            ResolvedBindlessResource entry{};
            entry.kind = ResolvedBindlessResource::Kind::Texture;
            entry.texture = texture;
            entry.textureSubresources = m_resourceDescriptorTextureSubresources[binding.slot];
            entry.targetState = targetState;
            entry.access = access;
            entry.isWrite = isWrite;
            outResolved.push_back(Move(entry));
            continue;
        }

        const b8 isUniform = (binding.kind == GpuResourceKind::ConstantBuffer);
        ResolvedBindlessResource entry{};
        if(!resolveBufferSlotLocked(
            binding.slot,
            !isUniform,
            !isUniform,
            isUniform,
            binding.byteOffset,
            binding.byteSize,
            entry.buffer,
            entry.bufferRange
        ))
            return false;
        entry.kind = ResolvedBindlessResource::Kind::Buffer;
        entry.targetState = targetState;
        entry.access = access;
        entry.isWrite = isWrite;
        outResolved.push_back(Move(entry));
    }
    return true;
}

b8 GpuDescriptorHeap::resourceViewsOverlap(
    const u32 a, const u64 aOffset, const u64 aSize,
    const u32 b, const u64 bOffset, const u64 bSize
)const noexcept{
    if(!aSize || !bSize || a == Limit<u32>::s_Max || b == Limit<u32>::s_Max)
        return false;

    ScopedLock lock(m_mutex);
    if(!m_initialized.load(MemoryOrder::relaxed))
        return false;
    const auto live = [&](const u32 slot){
        return slot < m_resourceSlots.slotStates.size() && m_resourceSlots.slotStates[slot] == SlotState::Live;
    };
    if(!live(a) || !live(b))
        return false;

    const BufferHandle& buffer = m_resourceDescriptorBuffers[a];
    if(buffer){
        if(buffer.get() != m_resourceDescriptorBuffers[b].get())
            return false;
        const auto view = [&](const u32 slot, const u64 offset, const u64 size){
            const BufferRange& base = m_resourceDescriptorBufferRanges[slot];
            if(offset >= base.byteSize)
                return BufferRange{};
            return BufferRange(base.byteOffset + offset, Min(size, base.byteSize - offset));
        };
        return view(a, aOffset, aSize).overlaps(view(b, bOffset, bSize));
    }

    const TextureHandle& texture = m_resourceDescriptorTextures[a];
    return
        texture && texture.get() == m_resourceDescriptorTextures[b].get()
        && m_resourceDescriptorTextureSubresources[a].overlaps(m_resourceDescriptorTextureSubresources[b])
    ;
}

b8 GpuDescriptorHeap::resolveBufferSlot(const u32 slot, BufferHandle& outBuffer, BufferRange& outRange)const noexcept{
    outBuffer.reset();
    outRange = s_EntireBuffer;
    if(slot == Limit<u32>::s_Max)
        return false;

    ScopedLock lock(m_mutex);
    if(!m_initialized.load(MemoryOrder::relaxed))
        return false;
    return resolveBufferSlotLocked(slot, true, true, true, 0u, 0u, outBuffer, outRange);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuDescriptorHeap::bindCompute(CommandList& commandList, const ComputePipeline& pipeline, const Span<const GpuDescriptorHandle> accelStructHandles){
    commandList.bindDescriptorBufferHeap(*this, pipeline, accelStructHandles);
}

void GpuDescriptorHeap::bindGraphics(CommandList& commandList, const GraphicsPipeline& pipeline, const Span<const GpuDescriptorHandle> accelStructHandles){
    commandList.bindDescriptorBufferHeap(*this, pipeline, accelStructHandles);
}

void GpuDescriptorHeap::bindGraphics(CommandList& commandList, const MeshletPipeline& pipeline, const Span<const GpuDescriptorHandle> accelStructHandles){
    commandList.bindDescriptorBufferHeap(*this, pipeline, accelStructHandles);
}

void GpuDescriptorHeap::bindRayTracing(CommandList& commandList, const RayTracingPipeline& pipeline, const Span<const GpuDescriptorHandle> accelStructHandles){
    commandList.bindDescriptorBufferHeap(*this, pipeline, accelStructHandles);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

