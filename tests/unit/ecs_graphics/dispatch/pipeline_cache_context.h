// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/backend_selection/backend.h>
#include <core/graphics/runtime/runtime.h>
#include <core/perf/timing.h>
#include <core/task/cpu/scheduler.h>
#include <core/task/gpu/scheduler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Tests::EcsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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

    [[nodiscard]] Core::RayTracingShaderTableHandle makeRayTracingShaderTableHandle(Core::Device& device){
        return Core::RayTracingShaderTableHandle(
            NewArenaObject<Core::GraphicsBackend::ShaderTable>(m_vulkanContext.objectArena, m_vulkanContext, device),
            Core::RayTracingShaderTableHandle::deleter_type(&m_vulkanContext.objectArena),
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


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

