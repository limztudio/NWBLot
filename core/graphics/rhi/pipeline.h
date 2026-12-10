// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "binding.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace PrimitiveType{
    enum Enum : u8{
        PointList,
        LineList,
        LineStrip,
        TriangleList,
        TriangleStrip,
        TriangleFan,
        TriangleListWithAdjacency,
        TriangleStripWithAdjacency,
        PatchList,
    };
};

struct RenderState{
    RasterState rasterState;
    BlendState blendState;
    DepthStencilState depthStencilState;
};

typedef FixedVector<BindingLayoutHandle, s_MaxBindingLayouts> BindingLayoutVector;

struct GraphicsPipelineDesc{
    InputLayoutHandle inputLayout;

    ShaderHandle vertexShader;
    ShaderHandle hullShader;
    ShaderHandle domainShader;
    ShaderHandle geometryShader;
    ShaderHandle pixelShader;

    RenderState renderState;
    BindingLayoutVector bindingLayouts;

    PrimitiveType::Enum primType = PrimitiveType::TriangleList;
    u32 patchControlPoints = 0;


public:
    ~GraphicsPipelineDesc()noexcept;


public:

    GraphicsPipelineDesc& setInputLayout(const InputLayoutHandle& value)noexcept;
    GraphicsPipelineDesc& setVertexShader(const ShaderHandle& value)noexcept;
    GraphicsPipelineDesc& setHullShader(const ShaderHandle& value)noexcept;
    GraphicsPipelineDesc& setDomainShader(const ShaderHandle& value)noexcept;
    GraphicsPipelineDesc& setGeometryShader(const ShaderHandle& value)noexcept;
    GraphicsPipelineDesc& setPixelShader(const ShaderHandle& value)noexcept;
    constexpr GraphicsPipelineDesc& setRenderState(const RenderState& value)noexcept{ renderState = value; return *this; }

    GraphicsPipelineDesc& addBindingLayout(const BindingLayoutHandle& layout);
};

typedef GraphicsBackend::Handle<GraphicsPipeline> GraphicsPipelineHandle;

struct ComputePipelineDesc{
    ShaderHandle computeShader;

    BindingLayoutVector bindingLayouts;


public:
    ~ComputePipelineDesc()noexcept;


public:
    ComputePipelineDesc& setComputeShader(const ShaderHandle& value)noexcept;
    ComputePipelineDesc& addBindingLayout(const BindingLayoutHandle& layout);
};

typedef GraphicsBackend::Handle<ComputePipeline> ComputePipelineHandle;

struct MeshletPipelineDesc{
    BindingLayoutVector bindingLayouts;

    ShaderHandle amplificationShader;
    ShaderHandle meshShader;
    ShaderHandle pixelShader;

    RenderState renderState;

    PrimitiveType::Enum primType = PrimitiveType::TriangleList;


public:
    ~MeshletPipelineDesc()noexcept;


public:
    MeshletPipelineDesc& setAmplificationShader(const ShaderHandle& value)noexcept;
    MeshletPipelineDesc& setMeshShader(const ShaderHandle& value)noexcept;
    MeshletPipelineDesc& setPixelShader(const ShaderHandle& value)noexcept;
    constexpr MeshletPipelineDesc& setRenderState(const RenderState& value)noexcept{ renderState = value; return *this; }
    MeshletPipelineDesc& addBindingLayout(const BindingLayoutHandle& layout);
};

typedef GraphicsBackend::Handle<MeshletPipeline> MeshletPipelineHandle;

struct RayTracingPipelineShaderDesc{
    ShaderHandle shader;
    AStringView exportName;


public:
    ~RayTracingPipelineShaderDesc()noexcept;


public:
    RayTracingPipelineShaderDesc& setShader(const ShaderHandle& value)noexcept;
    RayTracingPipelineShaderDesc& setExportName(AStringView value)noexcept{ exportName = value; return *this; }
};

struct RayTracingPipelineHitGroupDesc{
    ShaderHandle closestHitShader;
    ShaderHandle anyHitShader;
    ShaderHandle intersectionShader;
    AStringView exportName;
    b8 isProceduralPrimitive = false;


public:
    ~RayTracingPipelineHitGroupDesc()noexcept;


public:
    RayTracingPipelineHitGroupDesc& setClosestHitShader(const ShaderHandle& value)noexcept;
    RayTracingPipelineHitGroupDesc& setAnyHitShader(const ShaderHandle& value)noexcept;
    RayTracingPipelineHitGroupDesc& setIntersectionShader(const ShaderHandle& value)noexcept;
    RayTracingPipelineHitGroupDesc& setExportName(AStringView value)noexcept{ exportName = value; return *this; }
    constexpr RayTracingPipelineHitGroupDesc& setIsProceduralPrimitive(const b8 value)noexcept{ isProceduralPrimitive = value; return *this; }

};

struct RayTracingPipelineDesc{
    Vector<RayTracingPipelineShaderDesc, ::ArenaBase> shaders;
    Vector<RayTracingPipelineHitGroupDesc, ::ArenaBase> hitGroups;
    BindingLayoutVector globalBindingLayouts;
    u32 maxPayloadSize = 0;
    u32 maxAttributeSize = sizeof(f32) * 2;
    u32 maxRecursionDepth = 1;
    b8 allowOpacityMicromaps = false;
    b8 allowClusterAccelerationStructures = false;
    b8 allowSpheres = false;
    b8 allowLinearSweptSpheres = false;


public:
    explicit RayTracingPipelineDesc(::ArenaBase& arena)noexcept
        : shaders(arena)
        , hitGroups(arena)
    {}
    ~RayTracingPipelineDesc()noexcept;


public:
    RayTracingPipelineDesc& addShader(const RayTracingPipelineShaderDesc& value);
    RayTracingPipelineDesc& addHitGroup(const RayTracingPipelineHitGroupDesc& value);
    RayTracingPipelineDesc& addBindingLayout(const BindingLayoutHandle& value);
    constexpr RayTracingPipelineDesc& setMaxPayloadSize(u32 value)noexcept{ maxPayloadSize = value; return *this; }

    constexpr RayTracingPipelineDesc& setMaxRecursionDepth(u32 value)noexcept{ maxRecursionDepth = value; return *this; }

};

typedef GraphicsBackend::Handle<RayTracingPipeline> RayTracingPipelineHandle;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

