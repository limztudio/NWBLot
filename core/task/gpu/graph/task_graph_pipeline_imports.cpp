// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"

#include <core/graphics/backend_selection/backend.h>

#include <global/allocation_size.h>
#include <global/hash_utils.h>
#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_pipeline_imports{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 CompatiblePipelineMetadata(const GpuTaskGraphPipelineView& pipeline, const GpuGraphPipelineDesc& desc)noexcept{
    return pipeline.identity == desc.identity && pipeline.type == desc.type;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuTaskGraph::PipelinePointerKey GpuTaskGraph::MakePipelinePointerKey(const GpuGraphPipelineNode& pipeline)noexcept{
    switch(pipeline.type){
    case GpuGraphPipelineType::Graphics:
        return { pipeline.graphicsPipeline.get(), pipeline.type };
    case GpuGraphPipelineType::Compute:
        return { pipeline.computePipeline.get(), pipeline.type };
    case GpuGraphPipelineType::Meshlet:
        return { pipeline.meshletPipeline.get(), pipeline.type };
    case GpuGraphPipelineType::RayTracing:
        return { pipeline.rayTracingPipeline.get(), pipeline.type };
    default:
        return {};
    }
}

Expected<GpuGraphPipelineId> GpuTaskGraph::importPipeline(const GpuGraphPipelineDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!desc.identity || desc.markerLabel.empty() || desc.type >= GpuGraphPipelineType::kCount)
        return MakeUnexpected(Failure{});

    const u32 pipelineIndex = findPipelineIdentity(desc.identity);
    if(pipelineIndex != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        if(!__hidden_gpu_task_graph_pipeline_imports::CompatiblePipelineMetadata(pipelineAt(pipelineIndex), desc))
            return MakeUnexpected(Failure{});
        return GpuGraphPipelineId{ .generation = m_generation, .index = pipelineIndex };
    }

    return appendPipeline(desc, {});
}

Expected<GpuGraphPipelineId> GpuTaskGraph::importTypedPipeline(const GpuGraphPipelineDesc& desc, const GpuGraphPipelineType::Enum expectedType, const void* const pipelinePointer, const PipelineBinding& binding){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!pipelinePointer || !desc.identity || desc.markerLabel.empty() || desc.type != expectedType)
        return MakeUnexpected(Failure{});

    const PipelineImportMatch match = findPipelineImportMatch(desc.identity, { pipelinePointer, desc.type });
    if(match.index != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        if(!match.samePointer || !__hidden_gpu_task_graph_pipeline_imports::CompatiblePipelineMetadata(pipelineAt(match.index), desc))
            return MakeUnexpected(Failure{});
        return GpuGraphPipelineId{ .generation = m_generation, .index = match.index };
    }

    return appendPipeline(desc, binding);
}

Expected<GpuGraphPipelineId> GpuTaskGraph::importGraphicsPipeline(const GraphicsPipelineHandle& pipeline, const GpuGraphPipelineDesc& desc){
    return importTypedPipeline(desc, GpuGraphPipelineType::Graphics, pipeline.get(), { .graphicsPipeline = &pipeline, .deviceGeneration = pipeline ? pipeline->getDeviceGeneration() : static_cast<u16>(0u) });
}

Expected<GpuGraphPipelineId> GpuTaskGraph::importComputePipeline(const ComputePipelineHandle& pipeline, const GpuGraphPipelineDesc& desc){
    return importTypedPipeline(desc, GpuGraphPipelineType::Compute, pipeline.get(), { .computePipeline = &pipeline, .deviceGeneration = pipeline ? pipeline->getDeviceGeneration() : static_cast<u16>(0u) });
}

Expected<GpuGraphPipelineId> GpuTaskGraph::importMeshletPipeline(const MeshletPipelineHandle& pipeline, const GpuGraphPipelineDesc& desc){
    return importTypedPipeline(desc, GpuGraphPipelineType::Meshlet, pipeline.get(), { .meshletPipeline = &pipeline, .deviceGeneration = pipeline ? pipeline->getDeviceGeneration() : static_cast<u16>(0u) });
}

Expected<GpuGraphPipelineId> GpuTaskGraph::importRayTracingPipeline(const RayTracingPipelineHandle& pipeline, const GpuGraphPipelineDesc& desc){
    return importTypedPipeline(desc, GpuGraphPipelineType::RayTracing, pipeline.get(), { .rayTracingPipeline = &pipeline, .deviceGeneration = pipeline ? pipeline->getDeviceGeneration() : static_cast<u16>(0u) });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u32 GpuTaskGraph::findPipelineIdentity(const Name& identity)const noexcept{
    const NameHash& key = identity.identityHash();
    if(m_pipelineIdentityIndex){
        const auto found = m_pipelineIdentityIndex->find(key);
        return found == m_pipelineIdentityIndex->end() ? GpuGraphResourceImportIndex::s_InvalidImportIndex : found.value();
    }
    for(usize index = 0u; index < m_pipelines.size(); ++index){
        if(m_pipelines[index].identity.identityHash() == key)
            return static_cast<u32>(index);
    }
    return GpuGraphResourceImportIndex::s_InvalidImportIndex;
}

GpuTaskGraph::PipelineImportMatch GpuTaskGraph::findPipelineImportMatch(const Name& identity, const PipelinePointerKey& pointer)const noexcept{
    if(!pointer.pointer)
        return {};
    if(m_pipelineIdentityIndex){
        PipelineImportMatch match;
        if(m_pipelinePointerIndex){
            const auto found = m_pipelinePointerIndex->find(pointer);
            if(found != m_pipelinePointerIndex->end())
                match = { found.value(), true };
        }
        const auto found = m_pipelineIdentityIndex->find(identity.identityHash());
        if(found != m_pipelineIdentityIndex->end() && found.value() < match.index)
            return { found.value(), false };
        return match;
    }
    for(usize index = 0u; index < m_pipelines.size(); ++index){
        const GpuGraphPipelineNode& existing = m_pipelines[index];
        if(existing.type == pointer.type && MakePipelinePointerKey(existing).pointer == pointer.pointer)
            return { static_cast<u32>(index), true };
        if(existing.identity == identity)
            return { static_cast<u32>(index), false };
    }
    return {};
}

void GpuTaskGraph::preparePipelineIndexes(const PipelinePointerKey& pendingPointer){
    if(!m_pipelineIdentityIndex){
        if(m_pipelines.size() < GpuGraphResourceImportIndex::s_InlineImportIndexCount)
            return;

        const usize identityCount = AddSize(m_pipelines.size(), 1u);
        ImportIdentityIndex identities(AddSize(identityCount, identityCount), m_arena);
        usize pointerCount = pendingPointer.pointer ? 1u : 0u;
        for(usize index = 0u; index < m_pipelines.size(); ++index){
            const GpuGraphPipelineNode& pipeline = m_pipelines[index];
            if(!identities.emplace(pipeline.identity.identityHash(), static_cast<u32>(index)).second)
                FOUNDATION_FATAL_ASSERT_MSG(false, "Pipeline import index requires unique retained identities");
            if(MakePipelinePointerKey(pipeline).pointer)
                ++pointerCount;
        }
        Optional<PipelinePointerIndex> pointers;
        if(pointerCount != 0u){
            pointers.emplace(AddSize(pointerCount, pointerCount), m_arena);
            for(usize index = 0u; index < m_pipelines.size(); ++index){
                const PipelinePointerKey key = MakePipelinePointerKey(m_pipelines[index]);
                if(key.pointer && !pointers->emplace(key, static_cast<u32>(index)).second)
                    FOUNDATION_FATAL_ASSERT_MSG(false, "Pipeline import index requires unique retained typed pointers");
            }
        }

        static_assert(IsNothrowMoveConstructible_V<ImportIdentityIndex>);
        static_assert(IsNothrowMoveConstructible_V<PipelinePointerIndex>);
        m_pipelineIdentityIndex.emplace(Move(identities));
        if(pointers)
            m_pipelinePointerIndex.emplace(Move(*pointers));
    }
    else if(pendingPointer.pointer && !m_pipelinePointerIndex)
        m_pipelinePointerIndex.emplace(s_InitialPointerIndexBucketCount, m_arena);
}

Expected<GpuGraphPipelineId> GpuTaskGraph::appendPipeline(const GpuGraphPipelineDesc& desc, const PipelineBinding& binding){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    if(!desc.identity || desc.markerLabel.empty() || desc.markerLabel.size() > Limit<u32>::s_Max || desc.markerLabel.size() > Limit<u32>::s_Max - m_markerText.size() || desc.type >= GpuGraphPipelineType::kCount || m_pipelines.size() >= Limit<u32>::s_Max)
        return MakeUnexpected(Failure{});

    GpuGraphPipelineNode pipeline;
    pipeline.identity = desc.identity;
    pipeline.type = desc.type;
    pipeline.deviceGeneration = binding.deviceGeneration;
    if(binding.graphicsPipeline)
        pipeline.graphicsPipeline = *binding.graphicsPipeline;
    if(binding.computePipeline)
        pipeline.computePipeline = *binding.computePipeline;
    if(binding.meshletPipeline)
        pipeline.meshletPipeline = *binding.meshletPipeline;
    if(binding.rayTracingPipeline)
        pipeline.rayTracingPipeline = *binding.rayTracingPipeline;
    const PipelinePointerKey pointerKey = MakePipelinePointerKey(pipeline);
    const NameHash& identityKey = desc.identity.identityHash();

    ContainerDetail::ReserveGrowingCapacity(m_markerText, m_markerText.size() + desc.markerLabel.size());
    ContainerDetail::ReserveGrowingCapacity(m_pipelines, m_pipelines.size() + 1u);
    preparePipelineIndexes(pointerKey);

    const usize markerCount = m_markerText.size();
    const usize pipelineCount = m_pipelines.size();
    b8 identityInserted = false;
    b8 pointerInserted = false;
    ScopeExit appendRollback([&]()noexcept{
        if(pointerInserted)
            m_pipelinePointerIndex->erase(pointerKey);
        if(identityInserted)
            m_pipelineIdentityIndex->erase(identityKey);
        while(m_pipelines.size() > pipelineCount)
            m_pipelines.pop_back();
        while(m_markerText.size() > markerCount)
            m_markerText.pop_back();
    });
    const MarkerLabelRange markerLabelRange = appendMarkerLabel(desc.markerLabel);
    pipeline.markerLabelOffset = markerLabelRange.offset;
    pipeline.markerLabelSize = markerLabelRange.size;

    const u32 index = static_cast<u32>(m_pipelines.size());
    m_pipelines.emplace_back(Move(pipeline));
    if(m_pipelineIdentityIndex){
        identityInserted = m_pipelineIdentityIndex->emplace(identityKey, index).second;
        if(!identityInserted)
            return MakeUnexpected(Failure{});
        if(pointerKey.pointer){
            pointerInserted = m_pipelinePointerIndex->emplace(pointerKey, index).second;
            if(!pointerInserted)
                return MakeUnexpected(Failure{});
        }
    }
    appendRollback.release();
    bumpDeclarationRevision();
    return GpuGraphPipelineId{ .generation = m_generation, .index = index };
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

