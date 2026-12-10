// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "task_graph.h"

#include <global/allocation_size.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_task_graph_external_completion_imports{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 HasExternalCompletionTokenValue(const QueueSubmissionToken& token)noexcept{
    return token.queue != CommandQueue::kCount || token.value != 0u || token.physicalQueueIndex != Limit<u16>::s_Max || token.deviceGeneration != 0u;
}

[[nodiscard]] static b8 HasExternalCompletionHostSignalValue(const GpuHostSignalToken& hostSignal)noexcept{
    return hostSignal.value != 0u || hostSignal.slotIndex != Limit<u32>::s_Max || hostSignal.deviceGeneration != 0u;
}

[[nodiscard]] static b8 HasExternalCompletionCpuTaskValue(const CpuTaskHandle& cpuTask)noexcept{
    return cpuTask.domainIdentity != 0u || cpuTask.index != CpuTaskHandle::s_InvalidIndex || cpuTask.generation != 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<GpuExternalCompletionId> GpuTaskGraph::importExternalCompletion(const GpuExternalCompletionDesc& desc){
    DeclarationMutationScope mutation(*this);
    if(!mutation.valid())
        return MakeUnexpected(Failure{});

    using namespace __hidden_gpu_task_graph_external_completion_imports;
    const b8 hasToken = HasExternalCompletionTokenValue(desc.token);
    const b8 hasHostSignal = HasExternalCompletionHostSignalValue(desc.hostSignal);
    const b8 hasCpuTask = HasExternalCompletionCpuTaskValue(desc.cpuTask);
    const u32 kindCount = (hasToken ? 1u : 0u) + (hasHostSignal ? 1u : 0u) + (hasCpuTask ? 1u : 0u);
    if(!desc.identity || desc.markerLabel.empty() || kindCount > 1u)
        return MakeUnexpected(Failure{});
    if(hasToken && (!desc.token.valid() || !desc.token.hasPhysicalQueueIdentity() || !validForDeviceGeneration(desc.token.deviceGeneration)))
        return MakeUnexpected(Failure{});
    if(hasHostSignal && (!desc.hostSignal.valid() || !validForDeviceGeneration(desc.hostSignal.deviceGeneration)))
        return MakeUnexpected(Failure{});
    if(hasCpuTask && (!desc.cpuTask.valid() || desc.cpuDependencyStage >= GpuCpuDependencyStage::kCount))
        return MakeUnexpected(Failure{});

    GpuExternalCompletionKind::Enum incomingKind = GpuExternalCompletionKind::None;
    if(hasToken)
        incomingKind = GpuExternalCompletionKind::GpuSubmissionToken;
    else if(hasHostSignal)
        incomingKind = GpuExternalCompletionKind::HostSignal;
    else if(hasCpuTask)
        incomingKind = GpuExternalCompletionKind::CpuTask;

    const u32 completionIndex = findExternalCompletionIdentity(desc.identity);
    if(completionIndex != GpuGraphResourceImportIndex::s_InvalidImportIndex){
        GpuExternalCompletionNode& existing = m_externalCompletions[completionIndex];
        if(incomingKind != GpuExternalCompletionKind::None){
            if(existing.kind != GpuExternalCompletionKind::None){
                if(existing.kind != incomingKind)
                    return MakeUnexpected(Failure{});
                if(incomingKind == GpuExternalCompletionKind::GpuSubmissionToken && existing.token != desc.token)
                    return MakeUnexpected(Failure{});
                if(incomingKind == GpuExternalCompletionKind::HostSignal && existing.hostSignal != desc.hostSignal)
                    return MakeUnexpected(Failure{});
                if(incomingKind == GpuExternalCompletionKind::CpuTask && (existing.cpuTask != desc.cpuTask || existing.cpuDependencyStage != desc.cpuDependencyStage))
                    return MakeUnexpected(Failure{});
            }
            else{
                existing.kind = incomingKind;
                if(incomingKind == GpuExternalCompletionKind::GpuSubmissionToken){
                    existing.token = desc.token;
                    m_externalCompletionDeviceGeneration = desc.token.deviceGeneration;
                }
                else if(incomingKind == GpuExternalCompletionKind::HostSignal){
                    existing.hostSignal = desc.hostSignal;
                    m_externalCompletionDeviceGeneration = desc.hostSignal.deviceGeneration;
                }
                else if(incomingKind == GpuExternalCompletionKind::CpuTask){
                    existing.cpuTask = desc.cpuTask;
                    existing.cpuDependencyStage = desc.cpuDependencyStage;
                }
                bumpDeclarationRevision();
            }
        }
        return GpuExternalCompletionId{ .generation = m_generation, .index = completionIndex };
    }

    return appendExternalCompletion(desc);
}

Expected<GpuExternalCompletionId> GpuTaskGraph::importHostSignalCompletion(const Name& identity, const AStringView markerLabel, const GpuHostSignalToken& hostSignal){
    GpuExternalCompletionDesc desc;
    desc.setIdentity(identity).setMarkerLabel(markerLabel).setHostSignal(hostSignal);
    return importExternalCompletion(desc);
}

Expected<GpuExternalCompletionId> GpuTaskGraph::importCpuTaskCompletion(const Name& identity, const AStringView markerLabel, const CpuTaskHandle cpuTask, const GpuCpuDependencyStage::Enum stage){
    GpuExternalCompletionDesc desc;
    desc.setIdentity(identity).setMarkerLabel(markerLabel).setCpuTask(cpuTask, stage);
    return importExternalCompletion(desc);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u32 GpuTaskGraph::findExternalCompletionIdentity(const Name& identity)const noexcept{
    const NameHash& key = identity.identityHash();
    if(m_externalCompletionIdentityIndex){
        const auto found = m_externalCompletionIdentityIndex->find(key);
        return found == m_externalCompletionIdentityIndex->end() ? GpuGraphResourceImportIndex::s_InvalidImportIndex : found.value();
    }
    for(usize index = 0u; index < m_externalCompletions.size(); ++index){
        if(m_externalCompletions[index].identity.identityHash() == key)
            return static_cast<u32>(index);
    }
    return GpuGraphResourceImportIndex::s_InvalidImportIndex;
}

void GpuTaskGraph::prepareExternalCompletionIndex(){
    if(m_externalCompletionIdentityIndex || m_externalCompletions.size() < GpuGraphResourceImportIndex::s_InlineImportIndexCount)
        return;
    const usize identityCount = AddSize(m_externalCompletions.size(), 1u);
    ImportIdentityIndex identities(AddSize(identityCount, identityCount), m_arena);
    for(usize index = 0u; index < m_externalCompletions.size(); ++index){
        if(!identities.emplace(m_externalCompletions[index].identity.identityHash(), static_cast<u32>(index)).second)
            FOUNDATION_FATAL_ASSERT_MSG(false, "Completion import index requires unique retained identities");
    }
    static_assert(IsNothrowMoveConstructible_V<ImportIdentityIndex>);
    m_externalCompletionIdentityIndex.emplace(Move(identities));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

