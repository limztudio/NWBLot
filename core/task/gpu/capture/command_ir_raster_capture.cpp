// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "command_ir_raster.h"
#include "command_ir_internal.h"

#include <core/graphics/backend_selection/backend.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuCommandIrOwnerAnchor::GpuCommandIrOwnerAnchor(IGpuCommandIrRetainedOwner* const owner, AdoptRefT)noexcept
    : m_owner(owner)
{}

GpuCommandIrOwnerAnchor::GpuCommandIrOwnerAnchor(const GpuCommandIrOwnerAnchor& other)noexcept
    : m_owner(other.m_owner)
{
    if(m_owner)
        m_owner->retain();
}

GpuCommandIrOwnerAnchor::GpuCommandIrOwnerAnchor(GpuCommandIrOwnerAnchor&& other)noexcept
    : m_owner(Exchange(other.m_owner, nullptr))
{}

GpuCommandIrOwnerAnchor::~GpuCommandIrOwnerAnchor()noexcept{
    if(m_owner)
        m_owner->release();
}

GpuCommandIrOwnerAnchor& GpuCommandIrOwnerAnchor::operator=(const GpuCommandIrOwnerAnchor& other)noexcept{
    if(this == &other)
        return *this;
    IGpuCommandIrRetainedOwner* const next = other.m_owner;
    if(next)
        next->retain();
    IGpuCommandIrRetainedOwner* const previous = Exchange(m_owner, next);
    if(previous)
        previous->release();
    return *this;
}

GpuCommandIrOwnerAnchor& GpuCommandIrOwnerAnchor::operator=(GpuCommandIrOwnerAnchor&& other)noexcept{
    if(this == &other)
        return *this;
    IGpuCommandIrRetainedOwner* const previous = Exchange(m_owner, Exchange(other.m_owner, nullptr));
    if(previous)
        previous->release();
    return *this;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuCommandIrOwnedStream::~GpuCommandIrOwnedStream()noexcept{
    if(m_owners)
        DestroyArenaObjectNoexcept(m_arena, m_owners);
}

const GpuCommandIrRasterStateOwner* GpuCommandIrOwnedStream::rasterStateOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->stateOwners.size() ? &m_owners->stateOwners[index] : nullptr;
}

const GpuCommandIrRasterHeapOwner* GpuCommandIrOwnedStream::rasterHeapOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->heapOwners.size() ? &m_owners->heapOwners[index] : nullptr;
}

const GpuCommandIrComputeStateOwner* GpuCommandIrOwnedStream::computeStateOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->computeStateOwners.size() ? &m_owners->computeStateOwners[index] : nullptr;
}

const GpuCommandIrComputeHeapOwner* GpuCommandIrOwnedStream::computeHeapOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->computeHeapOwners.size() ? &m_owners->computeHeapOwners[index] : nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuCommandIrCapture::~GpuCommandIrCapture()noexcept{
    if(m_owners)
        DestroyArenaObjectNoexcept(m_arena, m_owners);
}

const GpuCommandIrRasterStateOwner* GpuCommandIrCapture::rasterStateOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->stateOwners.size() ? &m_owners->stateOwners[index] : nullptr;
}

const GpuCommandIrRasterHeapOwner* GpuCommandIrCapture::rasterHeapOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->heapOwners.size() ? &m_owners->heapOwners[index] : nullptr;
}

const GpuCommandIrComputeStateOwner* GpuCommandIrCapture::computeStateOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->computeStateOwners.size() ? &m_owners->computeStateOwners[index] : nullptr;
}

const GpuCommandIrComputeHeapOwner* GpuCommandIrCapture::computeHeapOwner(const u32 index)const noexcept{
    return m_owners && index < m_owners->computeHeapOwners.size() ? &m_owners->computeHeapOwners[index] : nullptr;
}

b8 GpuCommandIrCapture::captureSetGraphicsState(const GpuTaskId task, const GpuSubmissionPacketId packet, const GpuPhysicalQueueId queue, const GpuCommandIrRasterStateDesc& state){
    if(
        !state.pipeline.valid() || state.pipeline.generation != task.generation
        || !state.colorAttachment.valid() || state.colorAttachment.generation != task.generation
        || !GpuCommandIrDetail::IsRasterViewportValid(state.viewport)
        || (state.hasScissor && (state.scissor.maxX <= state.scissor.minX || state.scissor.maxY <= state.scissor.minY))
        || state.vertexBuffers.size() > s_MaxVertexAttributes
        || (state.indexResource.valid() && state.indexResource.generation != task.generation)
        || (state.indexResource.valid() && state.indexFormat != Format::R16_UINT && state.indexFormat != Format::R32_UINT)
        || (!state.indexResource.valid() && (state.indexOffset != 0u || state.indexFormat != Format::UNKNOWN))
        || !GpuCommandIrDetail::IsBlendConstantColorFinite(state.blendConstantColor)
    )
        return false;
    if(state.framebufferOwner){
        const FramebufferDesc& framebuffer = state.framebufferOwner->getDescription();
        if(framebuffer.colorAttachments.size() != 1u || framebuffer.depthAttachment.valid())
            return false;
    }
    Array<GpuCommandIrRasterVertexWire, s_MaxVertexAttributes> wires{};
    GpuCommandIrRasterStateOwner owner;
    owner.pipeline = state.pipelineOwner;
    owner.framebuffer = state.framebufferOwner;
    owner.indexBuffer = state.indexBuffer;
    owner.colorAttachment = state.colorAttachment;
    for(usize index = 0u; index < state.vertexBuffers.size(); ++index){
        const GpuCommandIrRasterVertexOwner& binding = state.vertexBuffers[index];
        if(!binding.resource.valid() || binding.resource.generation != task.generation)
            return false;
        for(usize prior = 0u; prior < index; ++prior){
            if(state.vertexBuffers[prior].slot == binding.slot)
                return false;
        }
        wires[index] = { binding.resource.index, binding.slot, binding.offset };
        owner.vertexBuffers.push_back(binding.buffer);
    }
    GpuCommandIrSetGraphicsStateRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::SetGraphicsState, task, packet, queue);
    record.pipelineIndex = state.pipeline.index;
    record.colorAttachmentIndex = state.colorAttachment.index;
    record.framebufferOwnerIndex = m_owners ? static_cast<u32>(m_owners->stateOwners.size()) : 0u;
    record.indexResourceIndex = state.indexResource.index;
    record.indexOffset = state.indexOffset;
    record.blobOffsetBytes = static_cast<u64>(m_blobBytes.size());
    record.blobSizeBytes = static_cast<u64>(state.vertexBuffers.size() * sizeof(GpuCommandIrRasterVertexWire));
    record.blendConstantColor = GpuCommandIrDetail::EncodeColor(state.blendConstantColor);
    record.viewportMinX = state.viewport.minX;
    record.viewportMaxX = state.viewport.maxX;
    record.viewportMinY = state.viewport.minY;
    record.viewportMaxY = state.viewport.maxY;
    record.viewportMinZ = state.viewport.minZ;
    record.viewportMaxZ = state.viewport.maxZ;
    record.scissor = state.hasScissor ? GpuCommandIrDetail::EncodeRect(state.scissor) : GpuCommandIrRect{};
    record.vertexBindingCount = static_cast<u8>(state.vertexBuffers.size());
    record.hasScissor = state.hasScissor ? 1u : 0u;
    record.indexFormat = static_cast<u8>(state.indexFormat);
    record.stencilRef = state.dynamicStencilRefValue;
    return appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, BinaryByteView{ reinterpret_cast<const u8*>(wires.data()), static_cast<usize>(record.blobSizeBytes) }, &owner, nullptr);
}

GpuCommandIrOwnerAnchor GpuCommandIrCapture::retainDescriptorHeapLease(GpuDescriptorHeap& heap, GraphicsArena& ownerArena){
    if(m_owners && m_owners->cachedLeaseHeap == &heap && m_owners->cachedLeaseArena == &ownerArena && m_owners->cachedLease.valid())
        return m_owners->cachedLease;
    auto* const lease = NewArenaObject<GpuCommandIrRetainedOwnerBox<GpuDescriptorHeap::PendingRecordingLease>>(ownerArena, ownerArena, [&heap](){ return heap.acquirePendingRecordingLease(); });
    if(!lease)
        return {};
    GpuCommandIrOwnerAnchor leaseAnchor(lease, s_AdoptRef);
    if(!lease->value().valid())
        return {};
    return leaseAnchor;
}

b8 GpuCommandIrCapture::captureBindGraphicsHeap(
    GpuDescriptorHeap& heap,
    GraphicsArena& ownerArena,
    const GpuTaskId task,
    const GpuSubmissionPacketId packet,
    const GpuPhysicalQueueId queue,
    const GpuGraphPipelineId pipeline,
    const GraphicsPipelineHandle& pipelineOwner,
    const GpuCommandIrOwnerAnchor& descriptorOwner
){
    if(!pipeline.valid() || pipeline.generation != task.generation || !pipelineOwner || !descriptorOwner.valid() || !heap.isInitialized())
        return false;
    GpuCommandIrOwnerAnchor leaseAnchor = retainDescriptorHeapLease(heap, ownerArena);
    if(!leaseAnchor.valid())
        return false;
    GpuCommandIrRasterHeapOwner owner;
    owner.pipeline = pipelineOwner;
    owner.heap = &heap;
    owner.lease = Move(leaseAnchor);
    owner.descriptors = descriptorOwner;
    GpuCommandIrBindGraphicsHeapRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::BindGraphicsHeap, task, packet, queue);
    record.pipelineIndex = pipeline.index;
    record.heapOwnerIndex = m_owners ? static_cast<u32>(m_owners->heapOwners.size()) : 0u;
    if(!appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, {}, nullptr, &owner))
        return false;
    if(m_owners && !m_owners->heapOwners.empty() && (m_owners->cachedLeaseHeap != &heap || m_owners->cachedLeaseArena != &ownerArena)){
        m_owners->cachedLeaseHeap = &heap;
        m_owners->cachedLeaseArena = &ownerArena;
        m_owners->cachedLease = m_owners->heapOwners.back().lease;
    }
    return true;
}

b8 GpuCommandIrCapture::capturePushConstants(const GpuTaskId task, const GpuSubmissionPacketId packet, const GpuPhysicalQueueId queue, const BinaryByteView bytes){
    if(bytes.empty() || !bytes.data() || bytes.size() > Limit<u32>::s_Max || (bytes.size() & (s_PushConstantSizeAlignment - 1u)) != 0u)
        return false;
    GpuCommandIrSetPushConstantsRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::SetPushConstants, task, packet, queue);
    record.blobOffsetBytes = static_cast<u64>(m_blobBytes.size());
    record.blobSizeBytes = static_cast<u64>(bytes.size());
    return appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, bytes, nullptr, nullptr);
}

b8 GpuCommandIrCapture::captureDraw(const GpuTaskId task, const GpuSubmissionPacketId packet, const GpuPhysicalQueueId queue, const DrawArguments& arguments, const b8 indexed){
    GpuCommandIrDrawRecord record;
    GpuCommandIrDetail::InitializeRecord(record, indexed ? GpuCommandIrWireOpcode::DrawIndexed : GpuCommandIrWireOpcode::Draw, task, packet, queue);
    record.vertexCount = arguments.vertexCount;
    record.instanceCount = arguments.instanceCount;
    record.startIndexLocation = arguments.startIndexLocation;
    record.startVertexLocation = arguments.startVertexLocation;
    record.startInstanceLocation = arguments.startInstanceLocation;
    return appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, {}, nullptr, nullptr);
}

b8 GpuCommandIrCapture::captureEndRenderPass(const GpuTaskId task, const GpuSubmissionPacketId packet, const GpuPhysicalQueueId queue){
    GpuCommandIrEndRenderPassRecord record;
    GpuCommandIrDetail::InitializeRecord(record, GpuCommandIrWireOpcode::EndRenderPass, task, packet, queue);
    return appendRasterBytes(task, packet, queue, BinaryByteView{ reinterpret_cast<const u8*>(&record), sizeof(record) }, {}, nullptr, nullptr);
}

b8 GpuCommandIrCapture::appendRasterBytes(
    const GpuTaskId task,
    const GpuSubmissionPacketId packet,
    const GpuPhysicalQueueId queue,
    const BinaryByteView encoded,
    const BinaryByteView blob,
    GpuCommandIrRasterStateOwner* const stateOwner,
    GpuCommandIrRasterHeapOwner* const heapOwner,
    GpuCommandIrComputeStateOwner* const computeStateOwner,
    GpuCommandIrComputeHeapOwner* const computeHeapOwner
){
    FOUNDATION_ASSERT(encoded.size() >= sizeof(GpuCommandIrHeader) && encoded.data());
    FOUNDATION_ASSERT(blob.empty() || blob.data());
    const u32 ownerCount = (stateOwner ? 1u : 0u) + (heapOwner ? 1u : 0u) + (computeStateOwner ? 1u : 0u) + (computeHeapOwner ? 1u : 0u);
    FOUNDATION_ASSERT(ownerCount <= 1u);
    if(
        !task.valid() || !packet.valid() || !queue.valid()
        || (m_graphGeneration != 0u && m_graphGeneration != task.generation)
        || (m_planGeneration != 0u && m_planGeneration != packet.generation)
        || m_nextSerial == Limit<u64>::s_Max
        || m_recordEndOffsets.size() == Limit<usize>::s_Max
        || !CanAppendBytes(m_commandBytes, encoded.size())
        || !CanAppendBytes(m_blobBytes, blob.size())
        || m_commandBytes.size() - sizeof(GpuCommandIrStreamHeader) > Limit<u64>::s_Max - encoded.size()
        || m_blobBytes.size() > Limit<u64>::s_Max - blob.size()
    )
        return false;

    const usize nextCount = m_recordEndOffsets.size() + 1u;
    if(!CanStoreValueCount(m_recordEndOffsets, nextCount) || !CanStoreValueCount(m_blobEndOffsets, nextCount) || !CanStoreValueCount(m_recordSerials, nextCount))
        return false;
    const auto sourceOffset = ContainerDetail::SourceAliasesDestination(m_commandBytes, Span<const u8>(blob.data(), blob.size()));
    if(sourceOffset && blob.size() > m_commandBytes.size() - *sourceOffset)
        return false;
    if(ownerCount != 0u && !m_owners){
        m_owners = NewArenaObject<GpuCommandIrOwnerTable>(m_arena, m_arena);
        if(!m_owners)
            return false;
    }
    if(stateOwner && m_owners->stateOwners.size() >= Limit<u32>::s_Max)
        return false;
    if(heapOwner && m_owners->heapOwners.size() >= Limit<u32>::s_Max)
        return false;
    if(computeStateOwner && m_owners->computeStateOwners.size() >= Limit<u32>::s_Max)
        return false;
    if(computeHeapOwner && m_owners->computeHeapOwners.size() >= Limit<u32>::s_Max)
        return false;

    ContainerDetail::ReserveGrowingCapacity(m_recordEndOffsets, nextCount);
    ContainerDetail::ReserveGrowingCapacity(m_blobEndOffsets, nextCount);
    ContainerDetail::ReserveGrowingCapacity(m_recordSerials, nextCount);
    ContainerDetail::ReserveGrowingCapacity(m_commandBytes, m_commandBytes.size() + encoded.size());
    if(!blob.empty())
        ContainerDetail::ReserveGrowingCapacity(m_blobBytes, m_blobBytes.size() + blob.size());
    if(stateOwner)
        ContainerDetail::ReserveGrowingCapacity(m_owners->stateOwners, m_owners->stateOwners.size() + 1u);
    if(heapOwner)
        ContainerDetail::ReserveGrowingCapacity(m_owners->heapOwners, m_owners->heapOwners.size() + 1u);
    if(computeStateOwner)
        ContainerDetail::ReserveGrowingCapacity(m_owners->computeStateOwners, m_owners->computeStateOwners.size() + 1u);
    if(computeHeapOwner)
        ContainerDetail::ReserveGrowingCapacity(m_owners->computeHeapOwners, m_owners->computeHeapOwners.size() + 1u);

    const usize oldCommandSize = m_commandBytes.size();
    m_commandBytes.resize(oldCommandSize + encoded.size());
    FOUNDATION_MEMCPY(m_commandBytes.data() + oldCommandSize, encoded.size(), encoded.data(), encoded.size());
    if(!blob.empty()){
        const usize oldBlobSize = m_blobBytes.size();
        m_blobBytes.resize(oldBlobSize + blob.size());
        const u8* const source = sourceOffset ? m_commandBytes.data() + *sourceOffset : blob.data();
        FOUNDATION_MEMCPY(m_blobBytes.data() + oldBlobSize, blob.size(), source, blob.size());
    }
    if(stateOwner){
        stateOwner->recordIndex = m_recordEndOffsets.size();
        m_owners->stateOwners.push_back(Move(*stateOwner));
    }
    if(heapOwner){
        heapOwner->recordIndex = m_recordEndOffsets.size();
        m_owners->heapOwners.push_back(Move(*heapOwner));
    }
    if(computeStateOwner){
        computeStateOwner->recordIndex = m_recordEndOffsets.size();
        m_owners->computeStateOwners.push_back(Move(*computeStateOwner));
    }
    if(computeHeapOwner){
        computeHeapOwner->recordIndex = m_recordEndOffsets.size();
        m_owners->computeHeapOwners.push_back(Move(*computeHeapOwner));
    }
    m_recordEndOffsets.push_back(m_commandBytes.size());
    m_blobEndOffsets.push_back(m_blobBytes.size());
    m_recordSerials.push_back(m_nextSerial++);
    if(m_graphGeneration == 0u)
        m_graphGeneration = task.generation;
    if(m_planGeneration == 0u)
        m_planGeneration = packet.generation;
    writeStreamHeader();
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

