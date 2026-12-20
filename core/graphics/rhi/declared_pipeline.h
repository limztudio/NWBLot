// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "framebuffer.h"
#include "pipeline.h"
#include "resource.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct DeclaredShaderStage{
    Name id;
    u32 waveSize;
};

template<typename Pipeline>
using DeclaredRayShader = typename Pipeline::RayShaderEntry;

template<typename Pipeline>
using DeclaredHitGroup = typename Pipeline::HitGroupInfo;

template<typename Pipeline>
struct PipelineDeclaration{
    static constexpr u64 stateKey = Pipeline::s_StateKey;
    static constexpr b8 hasFramebuffer = Pipeline::s_HasDeclaredFramebufferInfo;
    static constexpr u32 vertexAttributeCount = Pipeline::s_VertexAttributeCount;
    static constexpr u32 maxPayloadSize = Pipeline::s_MaxPayloadSize;
    static constexpr u32 maxAttributeSize = Pipeline::s_MaxAttributeSize;
    static constexpr u32 maxRecursionDepth = Pipeline::s_MaxRecursionDepth;
    static constexpr b8 allowOpacityMicromaps = Pipeline::s_AllowOpacityMicromaps;
    static constexpr b8 allowClusterAccelerationStructures = Pipeline::s_AllowClusterAccelerationStructures;
    static constexpr b8 allowSpheres = Pipeline::s_AllowSpheres;
    static constexpr b8 allowLinearSweptSpheres = Pipeline::s_AllowLinearSweptSpheres;

    [[nodiscard]] constexpr DeclaredShaderStage vertex()const noexcept{ return { Pipeline::s_VertexShaderAssetId, Pipeline::s_VertexWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage hull()const noexcept{ return { Pipeline::s_HullShaderAssetId, Pipeline::s_HullWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage domain()const noexcept{ return { Pipeline::s_DomainShaderAssetId, Pipeline::s_DomainWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage geometry()const noexcept{ return { Pipeline::s_GeometryShaderAssetId, Pipeline::s_GeometryWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage fragment()const noexcept{ return { Pipeline::s_FragmentShaderAssetId, Pipeline::s_FragmentWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage amplification()const noexcept{ return { Pipeline::s_AmplificationShaderAssetId, Pipeline::s_AmplificationWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage mesh()const noexcept{ return { Pipeline::s_MeshShaderAssetId, Pipeline::s_MeshWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage rayGeneration()const noexcept{ return { Pipeline::s_RaygenerationShaderAssetId, Pipeline::s_RaygenerationWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage miss()const noexcept{ return { Pipeline::s_MissShaderAssetId, Pipeline::s_MissWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage closestHit()const noexcept{ return { Pipeline::s_ClosesthitShaderAssetId, Pipeline::s_ClosesthitWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage anyHit()const noexcept{ return { Pipeline::s_AnyhitShaderAssetId, Pipeline::s_AnyhitWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage intersection()const noexcept{ return { Pipeline::s_IntersectionShaderAssetId, Pipeline::s_IntersectionWaveSize }; }
    [[nodiscard]] constexpr DeclaredShaderStage callable()const noexcept{ return { Pipeline::s_CallableShaderAssetId, Pipeline::s_CallableWaveSize }; }

    [[nodiscard]] FramebufferInfo framebuffer()const{ return Pipeline::template BuildFramebufferInfo<FramebufferInfo>(); }
    [[nodiscard]] GraphicsPipelineDesc graphics()const{ return Pipeline::template BuildPipelineDesc<GraphicsPipelineDesc>(); }
    [[nodiscard]] MeshletPipelineDesc meshlet()const{ return Pipeline::template BuildPipelineDesc<MeshletPipelineDesc>(); }

    template<typename Device>
    [[nodiscard]] InputLayoutHandle createInputLayout(Device& device)const{
        return Pipeline::template CreateInputLayout<InputLayoutHandle, VertexAttributeDesc, Format::Enum>(device);
    }

    [[nodiscard]] constexpr auto missShaders()const noexcept{
        if constexpr(Pipeline::s_MissShaderCount > 0u)
            return Span<const DeclaredRayShader<Pipeline>>(Pipeline::s_MissShaders);
        else
            return Span<const DeclaredRayShader<Pipeline>>{};
    }

    [[nodiscard]] constexpr auto hitGroups()const noexcept{
        if constexpr(Pipeline::s_HitGroupCount > 0u)
            return Span<const DeclaredHitGroup<Pipeline>>(Pipeline::s_HitGroups);
        else
            return Span<const DeclaredHitGroup<Pipeline>>{};
    }

    [[nodiscard]] constexpr auto callableShaders()const noexcept{
        if constexpr(Pipeline::s_CallableShaderCount > 0u)
            return Span<const DeclaredRayShader<Pipeline>>(Pipeline::s_CallableShaders);
        else
            return Span<const DeclaredRayShader<Pipeline>>{};
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

