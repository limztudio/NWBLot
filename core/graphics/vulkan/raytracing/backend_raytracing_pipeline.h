// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/pipeline/backend_pipeline_state.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ShaderTableRecordKind{
    enum Enum : u8{
        RayGeneration,
        Miss,
        HitGroup,
        Callable,

        kCount,
        Invalid = kCount,
    };
};

struct ShaderTableGroupMetadata{
    GraphicsString exportName;
    ShaderTableRecordKind::Enum kind = ShaderTableRecordKind::Invalid;
    u32 groupIndex = 0u;


public:
    explicit ShaderTableGroupMetadata(GraphicsArena& arena)noexcept
        : exportName(arena)
    {}
};

class RayTracingPipeline final : public RefCounter<GraphicsResource>, public PipelineBindingState{
    friend class Device;
    friend class CommandList;
    friend class ShaderTable;


public:
    RayTracingPipeline(const VulkanContext& context, b8 allowClusterAccelerationStructures, Device& device)noexcept;
    virtual ~RayTracingPipeline()noexcept override;


public:
    [[nodiscard]] const RayTracingPipelineDesc& getDescription()const noexcept{ return m_desc; }

    [[nodiscard]] u16 getDeviceGeneration()const noexcept{ return m_context.deviceGeneration; }

    [[nodiscard]] b8 allowsClusterAccelerationStructures()const noexcept{ return m_allowClusterAccelerationStructuresAtCreation; }
    [[nodiscard]] Expected<RayTracingShaderTableHandle> createShaderTable();
    [[nodiscard]] virtual Object getNativeHandle(ObjectType objectType)noexcept override;


private:
    RayTracingPipelineDesc m_desc;
    VkPipeline m_pipeline = VK_NULL_HANDLE;
    Vector<u8, Alloc::GlobalArena> m_shaderGroupHandles;
    GraphicsVector<ShaderTableGroupMetadata> m_shaderGroups;

    const b8 m_allowClusterAccelerationStructuresAtCreation;
    const VulkanContext& m_context;
    Device& m_device;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ShaderTable final : public RefCounter<GraphicsResource>{
    friend class CommandList;
    friend class RayTracingPipeline;


private:
    struct ShaderTableRecordEntry{
        u32 groupIndex = 0u;
        GraphicsVector<u8> inlineData;

        explicit ShaderTableRecordEntry(GraphicsArena& arena)noexcept
            : inlineData(arena)
        {}
    };

    struct DispatchRegionSnapshot{
        BufferHandle buffer;
        u64 offset = 0u;
        u32 recordCount = 0u;
        u32 recordStride = 0u;
        usize selectedGroupCount = 0u;
    };

    struct DispatchSnapshot{
        Handle<RayTracingPipeline> pipeline;
        DispatchRegionSnapshot rayGeneration;
        DispatchRegionSnapshot miss;
        DispatchRegionSnapshot hit;
        DispatchRegionSnapshot callable;
    };

    struct ShaderTableAllocation{
        BufferHandle buffer;
        u64 offset = 0u;
    };

    struct ShaderRecordPreflight{
        usize handleOffset = 0u;
        u64 recordByteSize = 0u;
        u64 allocationByteSize = 0u;
        u32 groupIndex = 0u;
        u32 handleSize = 0u;
        u32 handleSizeAligned = 0u;
        u32 recordStride = 0u;
        u32 baseAlignment = 0u;
    };


public:
    ShaderTable(const VulkanContext& context, Device& device)noexcept;
    virtual ~ShaderTable()noexcept override;


public:
    [[nodiscard]] b8 setRayGenerationShader(AStringView exportName, Span<const u8> recordData = {});
    [[nodiscard]] Expected<u32> addMissShader(AStringView exportName, Span<const u8> recordData = {});
    [[nodiscard]] Expected<u32> addHitGroup(AStringView exportName, Span<const u8> recordData = {});
    [[nodiscard]] Expected<u32> addCallableShader(AStringView exportName, Span<const u8> recordData = {});
    void clearMissShaders()noexcept;
    void clearHitShaders()noexcept;
    void clearCallableShaders()noexcept;
    [[nodiscard]] RayTracingPipeline& getPipeline()noexcept{ return *m_pipeline; }
    [[nodiscard]] virtual Object getNativeHandle(ObjectType objectType)noexcept override;


private:
    [[nodiscard]] DispatchSnapshot captureDispatchSnapshot()const noexcept;
    [[nodiscard]] Expected<u32> findGroupIndex(AStringView exportName, ShaderTableRecordKind::Enum expectedKind, TStringView operationName, TStringView exportKind)const;
    [[nodiscard]] Expected<ShaderRecordPreflight> preflightShaderRecord(AStringView exportName, ShaderTableRecordKind::Enum expectedKind, u32 recordCount, u32 maxInlineDataBytes, TStringView operationName, TStringView exportKind)const;
    [[nodiscard]] Expected<ShaderTableAllocation> allocateSBTBuffer(const ShaderRecordPreflight& preflight, TStringView operationName, TStringView recordName);
    [[nodiscard]] Expected<u32> appendShaderRecord(
        AStringView exportName,
        Span<const u8> recordData,
        ShaderTableRecordKind::Enum expectedKind,
        TStringView operationName,
        TStringView recordName,
        TStringView exportKind,
        GraphicsVector<ShaderTableRecordEntry>& records,
        BufferHandle& buffer,
        u64& offset,
        u32& stride,
        u32& count
    );


private:
    Handle<RayTracingPipeline> m_pipeline;

    BufferHandle m_raygenBuffer;
    BufferHandle m_missBuffer;
    BufferHandle m_hitBuffer;
    BufferHandle m_callableBuffer;

    GraphicsVector<ShaderTableRecordEntry> m_missRecords;
    GraphicsVector<ShaderTableRecordEntry> m_hitRecords;
    GraphicsVector<ShaderTableRecordEntry> m_callableRecords;

    u64 m_raygenOffset = 0;
    u64 m_missOffset = 0;
    u64 m_hitOffset = 0;
    u64 m_callableOffset = 0;

    u32 m_raygenStride = 0;
    u32 m_missStride = 0;
    u32 m_hitStride = 0;
    u32 m_callableStride = 0;

    mutable Futex m_mutex;

    u32 m_missCount = 0;
    u32 m_hitCount = 0;
    u32 m_callableCount = 0;

    const VulkanContext& m_context;
    Device& m_device;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

