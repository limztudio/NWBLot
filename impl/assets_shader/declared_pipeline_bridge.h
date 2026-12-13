// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <cstring>
#include <type_traits>

#include <global/name.h>
#include <core/graphics/rhi/framebuffer.h>
#include <core/graphics/rhi/pipeline.h>
#include <core/graphics/rhi/resource.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl::ShaderAssetLoader{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename PipelineT>
[[nodiscard]] inline ::u64 GpuDeclaredStateKey()noexcept{
    return PipelineT::s_StateKey;
}

template<typename PipelineT>
[[nodiscard]] inline ::b8 GpuDeclaredHasFramebufferInfo()noexcept{
    return PipelineT::s_HasDeclaredFramebufferInfo;
}

template<typename PipelineT>
[[nodiscard]] inline ::NWB::Core::FramebufferInfo GpuDeclaredFramebufferInfo()noexcept{
    return PipelineT::template BuildFramebufferInfo<::NWB::Core::FramebufferInfo>();
}

template<typename PipelineT>
[[nodiscard]] inline ::u32 GpuDeclaredVertexAttrCount()noexcept{
    return PipelineT::s_VertexAttributeCount;
}

template<typename PipelineT>
inline void GpuDeclaredGraphicsShaderIds(
    ::Name& outVertexId,
    ::Name& outHullId,
    ::Name& outDomainId,
    ::Name& outGeometryId,
    ::Name& outFragmentId
)noexcept{
    outVertexId = PipelineT::s_VertexShaderAssetId;
    outHullId = PipelineT::s_HullShaderAssetId;
    outDomainId = PipelineT::s_DomainShaderAssetId;
    outGeometryId = PipelineT::s_GeometryShaderAssetId;
    outFragmentId = PipelineT::s_FragmentShaderAssetId;
}

template<typename PipelineT>
inline void GpuDeclaredGraphicsWaveSizes(
    ::u32& outVertexWaveSize,
    ::u32& outHullWaveSize,
    ::u32& outDomainWaveSize,
    ::u32& outGeometryWaveSize,
    ::u32& outFragmentWaveSize
)noexcept{
    outVertexWaveSize = PipelineT::s_VertexWaveSize;
    outHullWaveSize = PipelineT::s_HullWaveSize;
    outDomainWaveSize = PipelineT::s_DomainWaveSize;
    outGeometryWaveSize = PipelineT::s_GeometryWaveSize;
    outFragmentWaveSize = PipelineT::s_FragmentWaveSize;
}

template<typename PipelineT>
[[nodiscard]] inline ::NWB::Core::GraphicsPipelineDesc GpuDeclaredGraphicsPipelineDesc()noexcept{
    return PipelineT::template BuildPipelineDesc<::NWB::Core::GraphicsPipelineDesc>();
}

template<typename PipelineT, typename DeviceT>
[[nodiscard]] inline ::NWB::Core::InputLayoutHandle GpuDeclaredCreateInputLayout(DeviceT& device)noexcept{
    return PipelineT::template CreateInputLayout<::NWB::Core::InputLayoutHandle, ::NWB::Core::VertexAttributeDesc, ::NWB::Core::Format::Enum>(device);
}

template<typename PipelineT>
inline void GpuDeclaredMeshletShaderIds(
    ::Name& outAmplificationId,
    ::Name& outMeshId,
    ::Name& outFragmentId
)noexcept{
    outAmplificationId = PipelineT::s_AmplificationShaderAssetId;
    outMeshId = PipelineT::s_MeshShaderAssetId;
    outFragmentId = PipelineT::s_FragmentShaderAssetId;
}

template<typename PipelineT>
inline void GpuDeclaredMeshletWaveSizes(
    ::u32& outAmplificationWaveSize,
    ::u32& outMeshWaveSize,
    ::u32& outFragmentWaveSize
)noexcept{
    outAmplificationWaveSize = PipelineT::s_AmplificationWaveSize;
    outMeshWaveSize = PipelineT::s_MeshWaveSize;
    outFragmentWaveSize = PipelineT::s_FragmentWaveSize;
}

template<typename PipelineT>
[[nodiscard]] inline ::NWB::Core::MeshletPipelineDesc GpuDeclaredMeshletPipelineDesc()noexcept{
    return PipelineT::template BuildPipelineDesc<::NWB::Core::MeshletPipelineDesc>();
}

template<typename PipelineT>
inline void GpuDeclaredRayTracingShaderIds(
    ::Name& outRayGenId,
    ::Name& outMissId,
    ::Name& outClosestHitId,
    ::Name& outAnyHitId,
    ::Name& outIntersectionId,
    ::Name& outCallableId
)noexcept{
    outRayGenId = PipelineT::s_RaygenerationShaderAssetId;
    outMissId = PipelineT::s_MissShaderAssetId;
    outClosestHitId = PipelineT::s_ClosesthitShaderAssetId;
    outAnyHitId = PipelineT::s_AnyhitShaderAssetId;
    outIntersectionId = PipelineT::s_IntersectionShaderAssetId;
    outCallableId = PipelineT::s_CallableShaderAssetId;
}

template<typename PipelineT>
inline void GpuDeclaredRayTracingWaveSizes(
    ::u32& outRayGenWaveSize,
    ::u32& outMissWaveSize,
    ::u32& outClosestHitWaveSize,
    ::u32& outAnyHitWaveSize,
    ::u32& outIntersectionWaveSize,
    ::u32& outCallableWaveSize
)noexcept{
    outRayGenWaveSize = PipelineT::s_RaygenerationWaveSize;
    outMissWaveSize = PipelineT::s_MissWaveSize;
    outClosestHitWaveSize = PipelineT::s_ClosesthitWaveSize;
    outAnyHitWaveSize = PipelineT::s_AnyhitWaveSize;
    outIntersectionWaveSize = PipelineT::s_IntersectionWaveSize;
    outCallableWaveSize = PipelineT::s_CallableWaveSize;
}

template<typename RecordT, typename BytesVecT>
inline void GpuWriteTrivialRecordBytes(const RecordT& record, BytesVecT& outBytes){
    static_assert(std::is_trivially_copyable_v<RecordT>, "Ray-tracing SBT record payload must be trivially copyable");
    outBytes.resize(sizeof(RecordT));
    if constexpr (sizeof(RecordT) > 0u)
        FOUNDATION_MEMCPY(outBytes.data(), outBytes.size(), &record, sizeof(RecordT));
}

template<typename BytesVecT>
inline void GpuAssignByteSpanToVector(::Span<const ::u8> bytes, BytesVecT& outBytes){
    outBytes.resize(bytes.size());
    if(!bytes.empty())
        FOUNDATION_MEMCPY(outBytes.data(), outBytes.size(), bytes.data(), bytes.size());
}

template<typename ShaderTableT, typename BytesVecT>
[[nodiscard]] inline ::b8 GpuTableSetRayGenerationShader(
    ShaderTableT& table,
    const ::StringView exportName,
    const BytesVecT& recordBytes
){
    return table.setRayGenerationShader(
        ::AStringView(exportName.data(), exportName.size()),
        ::Span<const ::u8>(recordBytes.data(), recordBytes.size())
    );
}

template<typename ShaderTableT, typename BytesVecT>
[[nodiscard]] inline ::b8 GpuTableAddMissShader(
    ShaderTableT& table,
    const ::StringView exportName,
    const BytesVecT& recordBytes
){
    return table.addMissShader(
        ::AStringView(exportName.data(), exportName.size()),
        ::Span<const ::u8>(recordBytes.data(), recordBytes.size())
    ).has_value();
}

template<typename ShaderTableT, typename BytesVecT>
[[nodiscard]] inline ::b8 GpuTableAddHitGroup(
    ShaderTableT& table,
    const ::StringView exportName,
    const BytesVecT& recordBytes
){
    return table.addHitGroup(
        ::AStringView(exportName.data(), exportName.size()),
        ::Span<const ::u8>(recordBytes.data(), recordBytes.size())
    ).has_value();
}

template<typename ShaderTableT, typename BytesVecT>
[[nodiscard]] inline ::b8 GpuTableAddCallableShader(
    ShaderTableT& table,
    const ::StringView exportName,
    const BytesVecT& recordBytes
){
    return table.addCallableShader(
        ::AStringView(exportName.data(), exportName.size()),
        ::Span<const ::u8>(recordBytes.data(), recordBytes.size())
    ).has_value();
}

template<typename PipelineT, typename TableDescT, typename EntryDescT, typename HgEntryDescT, typename LoadOptsT>
inline void GpuDeclaredPopulateRayTracingShaderTableDesc(
    const ::StringView rgenVariant,
    const ::StringView missVariant,
    const ::StringView chitVariant,
    const ::StringView ahitVariant,
    const ::StringView isectVariant,
    const ::StringView callVariant,
    const ::u64 stateKey,
    const LoadOptsT& loadOptions,
    TableDescT& outDesc
){
    outDesc.stateKey = stateKey;
    outDesc.maxPayloadSize = PipelineT::s_MaxPayloadSize;
    outDesc.maxAttributeSize = PipelineT::s_MaxAttributeSize;
    outDesc.maxRecursionDepth = PipelineT::s_MaxRecursionDepth;
    outDesc.allowOpacityMicromaps = PipelineT::s_AllowOpacityMicromaps;
    outDesc.allowClusterAccelerationStructures = PipelineT::s_AllowClusterAccelerationStructures;
    outDesc.allowSpheres = PipelineT::s_AllowSpheres;
    outDesc.allowLinearSweptSpheres = PipelineT::s_AllowLinearSweptSpheres;

    outDesc.rayGeneration.shaderId = PipelineT::s_RaygenerationShaderAssetId;
    outDesc.rayGeneration.exportName.assign("raygen", 6u);
    outDesc.rayGeneration.variantName.assign(rgenVariant.data(), rgenVariant.size());
    outDesc.rayGeneration.loadOptions = loadOptions.rayGeneration;
    if(outDesc.rayGeneration.loadOptions.requiredWaveSize == 0u && PipelineT::s_RaygenerationWaveSize != 0u)
        outDesc.rayGeneration.loadOptions.requiredWaveSize = PipelineT::s_RaygenerationWaveSize;

    outDesc.missShaders.clear();
    if constexpr (PipelineT::s_MissShaderCount > 0u){
        outDesc.missShaders.reserve(PipelineT::s_MissShaderCount);
        for(::u32 i = 0u; i < PipelineT::s_MissShaderCount; ++i){
            const auto& src = PipelineT::s_MissShaders[i];
            EntryDescT& dst = outDesc.missShaders.emplace_back();
            dst.shaderId = src.assetId;
            const ::StringView exp(src.exportName);
            dst.exportName.assign(exp.data(), exp.size());
            dst.variantName.assign(missVariant.data(), missVariant.size());
            dst.loadOptions = loadOptions.miss;
            if(dst.loadOptions.requiredWaveSize == 0u && src.waveSize != 0u)
                dst.loadOptions.requiredWaveSize = src.waveSize;
        }
    }

    outDesc.hitGroups.clear();
    if constexpr (PipelineT::s_HitGroupCount > 0u){
        outDesc.hitGroups.reserve(PipelineT::s_HitGroupCount);
        for(::u32 i = 0u; i < PipelineT::s_HitGroupCount; ++i){
            const auto& hg = PipelineT::s_HitGroups[i];
            HgEntryDescT& dst = outDesc.hitGroups.emplace_back();
            const ::StringView exp(hg.exportName);
            dst.exportName.assign(exp.data(), exp.size());
            dst.isProcedural = hg.isProcedural;
            dst.closestHitShaderId = hg.closestHitShaderId;
            dst.anyHitShaderId = hg.anyHitShaderId;
            dst.intersectionShaderId = hg.intersectionShaderId;
            dst.closestHitVariantName.assign(chitVariant.data(), chitVariant.size());
            dst.anyHitVariantName.assign(ahitVariant.data(), ahitVariant.size());
            dst.intersectionVariantName.assign(isectVariant.data(), isectVariant.size());
            dst.closestHitLoadOptions = loadOptions.closestHit;
            if(dst.closestHitLoadOptions.requiredWaveSize == 0u && hg.closestHitWaveSize != 0u)
                dst.closestHitLoadOptions.requiredWaveSize = hg.closestHitWaveSize;
            dst.anyHitLoadOptions = loadOptions.anyHit;
            if(dst.anyHitLoadOptions.requiredWaveSize == 0u && hg.anyHitWaveSize != 0u)
                dst.anyHitLoadOptions.requiredWaveSize = hg.anyHitWaveSize;
            dst.intersectionLoadOptions = loadOptions.intersection;
            if(dst.intersectionLoadOptions.requiredWaveSize == 0u && hg.intersectionWaveSize != 0u)
                dst.intersectionLoadOptions.requiredWaveSize = hg.intersectionWaveSize;
        }
    }

    outDesc.callableShaders.clear();
    if constexpr (PipelineT::s_CallableShaderCount > 0u){
        outDesc.callableShaders.reserve(PipelineT::s_CallableShaderCount);
        for(::u32 i = 0u; i < PipelineT::s_CallableShaderCount; ++i){
            const auto& src = PipelineT::s_CallableShaders[i];
            EntryDescT& dst = outDesc.callableShaders.emplace_back();
            dst.shaderId = src.assetId;
            const ::StringView exp(src.exportName);
            dst.exportName.assign(exp.data(), exp.size());
            dst.variantName.assign(callVariant.data(), callVariant.size());
            dst.loadOptions = loadOptions.callable;
            if(dst.loadOptions.requiredWaveSize == 0u && src.waveSize != 0u)
                dst.loadOptions.requiredWaveSize = src.waveSize;
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

