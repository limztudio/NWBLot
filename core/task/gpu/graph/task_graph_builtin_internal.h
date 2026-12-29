// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "task_graph.h"

#include <global/range_traits.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuTaskGraphBuiltinDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ResourceDesc>
[[nodiscard]] inline b8 BuiltInTaskCanMaterializeRetainedState(const ResourceDesc& resourceDesc, const ResourceStates::Mask graphInitialState, const ResourceStates::Mask externalFinalState)noexcept{
    if(!resourceDesc.keepInitialState)
        return true;
    return resourceDesc.initialState != ResourceStates::Unknown && graphInitialState == resourceDesc.initialState && (externalFinalState == ResourceStates::Unknown || externalFinalState == resourceDesc.initialState);
}

inline void PublishAcceptedToken(QueueSubmissionToken* acceptedToken, const QueueSubmissionToken& token)noexcept{
    if(acceptedToken)
        *acceptedToken = token;
}

inline void ClearAcceptedToken(QueueSubmissionToken* acceptedToken)noexcept{
    if(acceptedToken)
        *acceptedToken = {};
}

template<typename Copy>
struct CopiesPayloadBase{
    GraphicsVector<Copy> copies;
    QueueSubmissionToken* acceptedToken = nullptr;


public:
    explicit CopiesPayloadBase(GraphicsArena& arena)noexcept
        : copies(arena)
    {}
};

template<typename Payload>
[[nodiscard]] inline b8 CopiesPayloadHasWork(const Payload& payload)noexcept(noexcept(static_cast<b8>(!payload.copies.empty()))){
    return !payload.copies.empty();
}

template<typename PayloadT>
struct SingletonTokenTaskBase{
    using Payload = PayloadT;


public:
    static void Accepted(Payload& payload, const QueueSubmissionToken& token)noexcept(noexcept(PublishAcceptedToken(payload.acceptedToken, token))){
        PublishAcceptedToken(payload.acceptedToken, token);
    }

    static void Discarded(Payload& payload)noexcept(noexcept(ClearAcceptedToken(payload.acceptedToken))){
        ClearAcceptedToken(payload.acceptedToken);
    }
};

template<typename PayloadT>
struct HookedSingletonTokenTaskBase : public SingletonTokenTaskBase<PayloadT>{
    static void Accepted(PayloadT& payload, const QueueSubmissionToken& token){
        SingletonTokenTaskBase<PayloadT>::Accepted(payload, token);
        if(payload.hooks.accepted)
            payload.hooks.accepted(token);
    }

    static void Discarded(PayloadT& payload){
        SingletonTokenTaskBase<PayloadT>::Discarded(payload);
        if(payload.hooks.discarded)
            payload.hooks.discarded();
    }
};

[[nodiscard]] inline b8 IsValidBufferSubrange(const BufferDesc& bufDesc, const u64 offsetBytes, const u64 sizeBytes)noexcept{
    return sizeBytes != 0u && offsetBytes <= bufDesc.byteSize && sizeBytes <= bufDesc.byteSize - offsetBytes;
}

template<typename Copy>
struct CopiesTaskBase : public SingletonTokenTaskBase<CopiesPayloadBase<Copy>>{
    struct Payload : public CopiesPayloadBase<Copy>{
        explicit Payload(GraphicsArena& arena)noexcept
            : CopiesPayloadBase<Copy>(arena)
        {}
    };
};

template<typename Payload, typename CaptureCopyFn, typename EmitCopyFn>
[[nodiscard]] inline b8 RecordCopies(const Payload& payload, CommandList& commandList, const GpuTaskRecordContext& context, CaptureCopyFn&& captureCopy, EmitCopyFn&& emitCopy)noexcept(
    noexcept(CopiesPayloadHasWork(payload))
    && []()constexpr noexcept{
        using Range = RemoveReference_T<decltype((DeclVal<const Payload&>().copies))>;
        if constexpr(requires(Range& values){ values.begin(); values.end(); }){
            using Traits = RangeTraits<Range>;
            using Item = typename Traits::Item;
            return
                Traits::IsNothrowTraversal(false)
                && noexcept(static_cast<b8>(!DeclVal<CaptureCopyFn&>()(DeclVal<const GpuTaskRecordContext&>(), DeclVal<Item>())))
                && noexcept(static_cast<b8>(!DeclVal<EmitCopyFn&>()(DeclVal<CommandList&>(), DeclVal<Item>())))
            ;
        }
        else
            return false;
    }()
){
    FOUNDATION_ASSERT(CopiesPayloadHasWork(payload));
    for(const auto& copy : payload.copies){
        if(context.commandIrCapture && !captureCopy(context, copy))
            return false;
        if(!emitCopy(commandList, copy))
            return false;
    }
    return true;
}

[[nodiscard]] inline b8 CopyOrClearTextureDestinationCanMaterializeRetainedState(const TextureDesc& resourceDesc, const ResourceStates::Mask graphInitialState, const ResourceStates::Mask externalFinalState)noexcept{
    if(!resourceDesc.keepInitialState)
        return true;
    if(resourceDesc.initialState == ResourceStates::Unknown || (externalFinalState != ResourceStates::Unknown && externalFinalState != resourceDesc.initialState))
        return false;
    return graphInitialState == ResourceStates::Unknown || graphInitialState == resourceDesc.initialState;
}

[[nodiscard]] b8 UploadTextureTaskCanMaterializeRetainedState(const TextureDesc& resourceDesc, ResourceStates::Mask graphInitialState, ResourceStates::Mask externalFinalState, ResourceStates::Mask uploadFinalState)noexcept;

[[nodiscard]] inline b8 BuiltinDeclarationHasNoCallerResourceUses(const GpuTaskDesc& desc)noexcept{
    return !desc.resourceUses && desc.resourceUseCount == 0u && !desc.resourceSetUses && desc.resourceSetUseCount == 0u;
}

template<typename VectorT>
[[nodiscard]] inline b8 MergeBuiltinResourceUse(VectorT& outUses, const GpuTaskResourceUse& use){
    for(GpuTaskResourceUse& existing : outUses){
        if(
            existing.resource == use.resource
            && existing.range.bufferRange.byteOffset == use.range.bufferRange.byteOffset
            && existing.range.bufferRange.byteSize == use.range.bufferRange.byteSize
            && existing.range.textureSubresources.baseMipLevel == use.range.textureSubresources.baseMipLevel
            && existing.range.textureSubresources.numMipLevels == use.range.textureSubresources.numMipLevels
            && existing.range.textureSubresources.baseArraySlice == use.range.textureSubresources.baseArraySlice
            && existing.range.textureSubresources.numArraySlices == use.range.textureSubresources.numArraySlices
        ){
            if(existing.requiredState == use.requiredState && existing.access == use.access)
                return true;
            if(existing.access == GpuTaskResourceAccess::Read && use.access == GpuTaskResourceAccess::Read){
                existing.requiredState = existing.requiredState | use.requiredState;
                return true;
            }
            return false;
        }
    }
    outUses.push_back(use);
    return true;
}

template<typename VectorT>
[[nodiscard]] inline b8 AppendTextureTransferResourceUse(
    VectorT& resourceUses,
    const GpuGraphResourceId resource,
    const TextureSubresourceSet& subresources,
    const ResourceStates::Mask state,
    const GpuTaskResourceAccess::Enum access
)noexcept{
    for(const GpuTaskResourceUse& existing : resourceUses){
        if(existing.resource != resource)
            continue;
        if(existing.requiredState != state || existing.access != access)
            return false;
    }
    resourceUses.push_back(GpuTaskResourceUse{ .resource = resource, .range = { .textureSubresources = subresources }, .requiredState = state, .access = access, });
    return true;
}

template<typename VectorT>
[[nodiscard]] inline b8 MergeCallerTaskResourceUses(VectorT& outUses, const GpuTaskDesc& desc, const usize extraUseCount = 0u){
    if(desc.resourceUseCount != 0u && !desc.resourceUses)
        return false;
    outUses.reserve(desc.resourceUseCount + extraUseCount);
    for(const GpuTaskResourceUse& use : desc.resourceUsesSpan()){
        if(!MergeBuiltinResourceUse(outUses, use))
            return false;
    }
    return true;
}

[[nodiscard]] inline b8 ValidateAndCopyPushConstants(
    const void* const data,
    const usize sizeBytes,
    Array<u8, s_MaxPushConstantSize>& outBytes,
    u32& outSizeBytes
)noexcept{
    outSizeBytes = 0u;
    if(sizeBytes == 0u)
        return data == nullptr;
    if(!data || sizeBytes > s_MaxPushConstantSize || (sizeBytes & (s_PushConstantSizeAlignment - 1u)) != 0u)
        return false;
    FOUNDATION_MEMCPY(outBytes.data(), sizeBytes, data, sizeBytes);
    outSizeBytes = static_cast<u32>(sizeBytes);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

