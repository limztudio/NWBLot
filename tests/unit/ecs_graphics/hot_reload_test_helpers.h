// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/assets/manager.h>
#include <core/graphics/runtime/runtime.h>
#include <core/graphics/vulkan/backend_core_context.h>
#include <core/graphics/vulkan/backend_pipeline_state.h>
#include <core/perf/timing.h>
#include <core/task/cpu/scheduler.h>
#include <core/task/gpu/scheduler.h>
#include <global/gpu_span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Tests::EcsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TestFallbackBinarySource final : public Core::Assets::IAssetBinarySource{
private:
    using EntryMap = HashMap<Name, Core::Assets::AssetBytes, Core::Assets::AssetArena, Hasher<Name>, EqualTo<Name>>;


public:
    explicit TestFallbackBinarySource(Core::Assets::AssetArena& arena)noexcept
        : m_arena(arena)
        , m_entries(0u, Hasher<Name>(), EqualTo<Name>(), arena)
    {}


public:
    void put(const Name& virtualPath, const Span<const u8> bytes){
        Core::Assets::AssetBytes copy(m_arena);
        copy.assign(bytes.data(), bytes.data() + bytes.size());
        m_entries.insert_or_assign(virtualPath, Move(copy));
    }

    virtual b8 readAssetBinary(const Name& virtualPath, Core::Assets::AssetBytes& outBinary)const override{
        outBinary.clear();
        const auto found = m_entries.find(virtualPath);
        if(found == m_entries.end())
            return false;
        outBinary.assign(found->second.begin(), found->second.end());
        return true;
    }


private:
    Core::Assets::AssetArena& m_arena;
    EntryMap m_entries;
};

[[nodiscard]] inline b8 VisitAssetBinaryCopy(
    const Core::Assets::IAssetBinarySource& source,
    Core::Assets::AssetArena& arena,
    const Name& virtualPath,
    Core::Assets::AssetBytes& outBinary
){
    outBinary.clear();
    return source.visitAssetBinary(virtualPath, arena, &outBinary, [](void* const userData, const Span<const u8> bytes) -> b8{
        auto& dst = *static_cast<Core::Assets::AssetBytes*>(userData);
        dst.assign(bytes.data(), bytes.data() + bytes.size());
        return true;
    });
}

class PipelineCacheTestContext final : NoCopy{
public:
    explicit PipelineCacheTestContext(Core::Alloc::GlobalArena& arena)
        : m_allocator(arena)
        , m_timingRecorder(arena)
        , m_graphics(m_allocator, Core::SharedCpuTaskScheduler(), m_gpuTasks, m_timingRecorder)
        , m_vulkanContext(m_allocator, Core::SharedCpuTaskScheduler())
    {}


public:
    [[nodiscard]] Core::GraphicsRuntime& graphics()noexcept{ return m_graphics; }

    [[nodiscard]] Core::ComputePipelineHandle makeComputePipelineHandle(){
        return Core::ComputePipelineHandle(
            NewArenaObject<Core::GraphicsBackend::ComputePipeline>(m_vulkanContext.objectArena, m_vulkanContext),
            Core::ComputePipelineHandle::deleter_type(&m_vulkanContext.objectArena),
            s_AdoptRef
        );
    }

    [[nodiscard]] Core::GraphicsPipelineHandle makeGraphicsPipelineHandle(){
        return Core::GraphicsPipelineHandle(
            NewArenaObject<Core::GraphicsBackend::GraphicsPipeline>(m_vulkanContext.objectArena, m_vulkanContext),
            Core::GraphicsPipelineHandle::deleter_type(&m_vulkanContext.objectArena),
            s_AdoptRef
        );
    }

    [[nodiscard]] Core::MeshletPipelineHandle makeMeshletPipelineHandle(){
        return Core::MeshletPipelineHandle(
            NewArenaObject<Core::GraphicsBackend::MeshletPipeline>(m_vulkanContext.objectArena, m_vulkanContext),
            Core::MeshletPipelineHandle::deleter_type(&m_vulkanContext.objectArena),
            s_AdoptRef
        );
    }


private:
    Core::GraphicsAllocator m_allocator;
    Core::Perf::TimingRecorder m_timingRecorder;
    Core::GpuTaskScheduler m_gpuTasks;
    Core::GraphicsRuntime m_graphics;
    Core::GraphicsBackend::VulkanContext m_vulkanContext;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TwoMipTex2DFixture final{
public:
    TwoMipTex2DFixture()noexcept{
        for(usize i = 0u; i < 16u; ++i)
            m_texels[i] = Float4(1.0f, 0.0f, 0.0f, 1.0f);
        for(usize i = 16u; i < 20u; ++i)
            m_texels[i] = Float4(0.0f, 1.0f, 0.0f, 1.0f);
        m_mips[0] = GpuCpuTextureMipLevel{ 0u, 4u, 4u, 1u, 4u, 16u };
        m_mips[1] = GpuCpuTextureMipLevel{ 16u, 2u, 2u, 1u, 2u, 4u };
    }


public:
    [[nodiscard]] GpuCpuTexture2D<Float4> texture()const noexcept{
        return GpuCpuTexture2D<Float4>(
            Span<Float4>(const_cast<Float4*>(m_texels.data()), m_texels.size()),
            4u,
            4u,
            4u,
            Span<const GpuCpuTextureMipLevel>(m_mips.data(), m_mips.size())
        );
    }

    [[nodiscard]] GpuCpuSampler trilinearSampler()const noexcept{
        return GpuCpuSampler(
            GpuCpuFilterMode::Linear,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            Float4U(0.0f, 0.0f, 0.0f, 0.0f),
            0.0f,
            0xffffffffu,
            GpuCpuFilterMode::Linear
        );
    }

    [[nodiscard]] GpuCpuSampler pointMipSampler()const noexcept{
        return GpuCpuSampler(
            GpuCpuFilterMode::Point,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            GpuCpuAddressMode::Clamp,
            Float4U(0.0f, 0.0f, 0.0f, 0.0f),
            0.0f,
            0xffffffffu,
            GpuCpuFilterMode::Point
        );
    }


private:
    Array<Float4, 20u> m_texels{};
    Array<GpuCpuTextureMipLevel, 2u> m_mips{};
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
