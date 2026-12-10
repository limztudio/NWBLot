// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "command_ir_raster.h"
#include "command_ir_internal.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_command_ir_raster_reader{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static GpuCommandIrWireOpcode::Enum BuiltinWireOpcode(const GpuCommandIrOpcode::Enum opcode)noexcept{
    switch(opcode){
    case GpuCommandIrOpcode::CopyBuffer: return GpuCommandIrWireOpcode::CopyBuffer;
    case GpuCommandIrOpcode::CopyTexture: return GpuCommandIrWireOpcode::CopyTexture;
    case GpuCommandIrOpcode::ClearBuffer: return GpuCommandIrWireOpcode::ClearBuffer;
    case GpuCommandIrOpcode::ClearTexture: return GpuCommandIrWireOpcode::ClearTexture;
    case GpuCommandIrOpcode::ClearTextureRectUInt: return GpuCommandIrWireOpcode::ClearTextureRectUInt;
    case GpuCommandIrOpcode::UploadBuffer: return GpuCommandIrWireOpcode::UploadBuffer;
    case GpuCommandIrOpcode::UploadTexture: return GpuCommandIrWireOpcode::UploadTexture;
    default: return GpuCommandIrWireOpcode::kCount;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuCommandIrDecodedRecord, GpuCommandIrStreamReadStatus::Enum> GpuCommandIrStreamReader::next()noexcept{
    if(m_state.validation.failed())
        return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
    if(m_state.nextRecordIndex == m_state.recordCount || m_state.payloadEnd - m_state.cursor < sizeof(GpuCommandIrHeader)){
        const auto builtin = nextBuiltinTask();
        if(!builtin)
            return MakeUnexpected(builtin.error());
        return GpuCommandIrDecodedRecord{ .opcode = __hidden_gpu_command_ir_raster_reader::BuiltinWireOpcode(builtin->opcode), .builtin = *builtin };
    }

    const usize recordOffset = m_state.cursor;
    GpuCommandIrHeader header;
    FOUNDATION_MEMCPY(&header, sizeof(header), m_state.commandBytes.data() + recordOffset, sizeof(header));
    if(!GpuCommandIrDetail::IsSidecarOpcode(header.opcode)){
        const auto builtin = nextBuiltinTask();
        if(!builtin)
            return MakeUnexpected(builtin.error());
        return GpuCommandIrDecodedRecord{ .opcode = __hidden_gpu_command_ir_raster_reader::BuiltinWireOpcode(builtin->opcode), .builtin = *builtin };
    }

    const usize expectedByteSize = GpuCommandIrDetail::SidecarRecordWireByteSize(header.opcode);
    if(header.byteSize != expectedByteSize){
        fail(GpuCommandIrStreamValidationError::InvalidRecordSize, recordOffset, m_state.nextRecordIndex);
        return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
    }
    if(expectedByteSize > m_state.payloadEnd - recordOffset){
        fail(GpuCommandIrStreamValidationError::TruncatedRecord, recordOffset, m_state.nextRecordIndex);
        return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
    }

    GpuCommandIrDetail::WireRecordStorage wireStorage;
    FOUNDATION_MEMCPY(&wireStorage, sizeof(wireStorage), m_state.commandBytes.data() + recordOffset, expectedByteSize);
    const auto decodedContext = GpuCommandIrDetail::DecodeRecordContext(wireStorage.endRenderPass.context, m_state.graphGeneration, m_state.planGeneration);
    if(!decodedContext){
        fail(GpuCommandIrStreamValidationError::InvalidRecord, recordOffset, m_state.nextRecordIndex);
        return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
    }

    if(GpuCommandIrDetail::IsComputeOpcode(header.opcode)){
        GpuCommandIrComputeTaskRecord compute;
        compute.opcode = header.opcode;
        compute.task = decodedContext->task;
        compute.packet = decodedContext->packet;
        compute.queue = decodedContext->queue;
        b8 valid = true;
        switch(header.opcode){
        case GpuCommandIrWireOpcode::SetComputeState:{
            const GpuCommandIrSetComputeStateRecord& record = wireStorage.setComputeState;
            valid = record.pipelineIndex != Limit<u32>::s_Max && record.stateOwnerIndex != Limit<u32>::s_Max;
            compute.pipeline = { m_state.graphGeneration, record.pipelineIndex };
            if(record.indirectResourceIndex != Limit<u32>::s_Max)
                compute.indirectResource = { m_state.graphGeneration, record.indirectResourceIndex };
            compute.stateOwnerIndex = record.stateOwnerIndex;
            break;
        }
        case GpuCommandIrWireOpcode::BindComputeHeap:{
            const GpuCommandIrBindComputeHeapRecord& record = wireStorage.bindComputeHeap;
            valid = record.pipelineIndex != Limit<u32>::s_Max && record.heapOwnerIndex != Limit<u32>::s_Max;
            compute.pipeline = { m_state.graphGeneration, record.pipelineIndex };
            compute.heapOwnerIndex = record.heapOwnerIndex;
            compute.accelStructCount = record.accelStructCount;
            compute.accelStructHash = record.accelStructHash;
            break;
        }
        case GpuCommandIrWireOpcode::Dispatch:{
            const GpuCommandIrDispatchRecord& record = wireStorage.dispatch;
            valid = record.groupsX != 0u && record.groupsY != 0u && record.groupsZ != 0u;
            compute.groupsX = record.groupsX;
            compute.groupsY = record.groupsY;
            compute.groupsZ = record.groupsZ;
            break;
        }
        case GpuCommandIrWireOpcode::DispatchIndirect:{
            const GpuCommandIrDispatchIndirectRecord& record = wireStorage.dispatchIndirect;
            valid = (record.offsetBytes & 3u) == 0u;
            compute.indirectOffsetBytes = record.offsetBytes;
            break;
        }
        default:
            valid = false;
            break;
        }
        if(!valid){
            fail(GpuCommandIrStreamValidationError::InvalidRecord, recordOffset, m_state.nextRecordIndex);
            return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
        }
        m_state.cursor = recordOffset + expectedByteSize;
        ++m_state.nextRecordIndex;
        return GpuCommandIrDecodedRecord{ .opcode = header.opcode, .compute = compute };
    }

    GpuCommandIrRasterTaskRecord raster;
    raster.opcode = header.opcode;
    raster.task = decodedContext->task;
    raster.packet = decodedContext->packet;
    raster.queue = decodedContext->queue;
    usize nextBlobOffset = m_state.nextBlobOffset;
    b8 valid = true;
    switch(header.opcode){
    case GpuCommandIrWireOpcode::SetGraphicsState:{
        const GpuCommandIrSetGraphicsStateRecord& record = wireStorage.setGraphicsState;
        GpuCommandIrStreamValidationError::Enum fieldError = GpuCommandIrStreamValidationError::None;
        if(!GpuCommandIrDetail::ValidateSetGraphicsStateWireFields(record, m_state.blobBytes, m_state.nextBlobOffset, fieldError)){
            fail(fieldError, recordOffset, m_state.nextRecordIndex);
            return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
        }
        raster.pipeline = { m_state.graphGeneration, record.pipelineIndex };
        raster.colorAttachment = { m_state.graphGeneration, record.colorAttachmentIndex };
        raster.framebufferOwnerIndex = record.framebufferOwnerIndex;
        raster.indexOffset = record.indexOffset;
        raster.indexFormat = static_cast<Format::Enum>(record.indexFormat);
        raster.dynamicStencilRefValue = record.stencilRef;
        raster.hasScissor = record.hasScissor != 0u;
        raster.scissor = { record.scissor.minX, record.scissor.maxX, record.scissor.minY, record.scissor.maxY };
        raster.blendConstantColor = { record.blendConstantColor.r, record.blendConstantColor.g, record.blendConstantColor.b, record.blendConstantColor.a };
        raster.viewport = { record.viewportMinX, record.viewportMaxX, record.viewportMinY, record.viewportMaxY, record.viewportMinZ, record.viewportMaxZ };
        raster.blobOffsetBytes = record.blobOffsetBytes;
        raster.blobSizeBytes = record.blobSizeBytes;
        if(record.indexResourceIndex != Limit<u32>::s_Max)
            raster.indexResource = { m_state.graphGeneration, record.indexResourceIndex };
        if(record.vertexBindingCount != 0u){
            const u8* const vertexPtr = m_state.blobBytes.data() + static_cast<usize>(record.blobOffsetBytes);
            for(u32 index = 0u; index < record.vertexBindingCount; ++index){
                GpuCommandIrRasterVertexWire binding;
                FOUNDATION_MEMCPY(&binding, sizeof(binding), vertexPtr + index * sizeof(GpuCommandIrRasterVertexWire), sizeof(GpuCommandIrRasterVertexWire));
                raster.vertexBuffers.push_back({ { m_state.graphGeneration, binding.resourceIndex }, binding.slot, binding.offset });
            }
        }
        nextBlobOffset += static_cast<usize>(record.blobSizeBytes);
        break;
    }
    case GpuCommandIrWireOpcode::BindGraphicsHeap:{
        const GpuCommandIrBindGraphicsHeapRecord& record = wireStorage.bindGraphicsHeap;
        valid = record.pipelineIndex != Limit<u32>::s_Max && record.heapOwnerIndex != Limit<u32>::s_Max;
        raster.pipeline = { m_state.graphGeneration, record.pipelineIndex };
        raster.heapOwnerIndex = record.heapOwnerIndex;
        break;
    }
    case GpuCommandIrWireOpcode::SetPushConstants:{
        const GpuCommandIrSetPushConstantsRecord& record = wireStorage.setPushConstants;
        valid = record.blobSizeBytes != 0u && record.blobSizeBytes <= Limit<u32>::s_Max && (record.blobSizeBytes & (s_PushConstantSizeAlignment - 1u)) == 0u;
        if(valid && (record.blobOffsetBytes != m_state.nextBlobOffset || record.blobSizeBytes > m_state.blobBytes.size() - m_state.nextBlobOffset)){
            fail(GpuCommandIrStreamValidationError::InvalidBlobRange, recordOffset, m_state.nextRecordIndex);
            return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
        }
        raster.blobOffsetBytes = record.blobOffsetBytes;
        raster.blobSizeBytes = record.blobSizeBytes;
        if(valid)
            nextBlobOffset += static_cast<usize>(record.blobSizeBytes);
        break;
    }
    case GpuCommandIrWireOpcode::Draw:
    case GpuCommandIrWireOpcode::DrawIndexed:{
        const GpuCommandIrDrawRecord& record = wireStorage.draw;
        raster.drawArguments = { record.vertexCount, record.instanceCount, record.startIndexLocation, record.startVertexLocation, record.startInstanceLocation };
        break;
    }
    case GpuCommandIrWireOpcode::EndRenderPass:
        break;
    default:
        valid = false;
        break;
    }
    if(!valid){
        fail(GpuCommandIrStreamValidationError::InvalidRecord, recordOffset, m_state.nextRecordIndex);
        return MakeUnexpected(GpuCommandIrStreamReadStatus::Error);
    }
    m_state.cursor = recordOffset + expectedByteSize;
    m_state.nextBlobOffset = nextBlobOffset;
    ++m_state.nextRecordIndex;
    return GpuCommandIrDecodedRecord{ .opcode = header.opcode, .raster = raster };
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

