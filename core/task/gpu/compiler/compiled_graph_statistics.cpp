// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "compiled_graph.h"
#include "compiler_internal.h"

#include <core/task/gpu/graph/task_graph.h>

#include <global/bit.h>
#include <global/hash_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_compiled_graph_statistics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_ConcurrentSharingAdviceSignatureThreshold = 2u;

using OwnershipTransferKey = NotNull<const GpuCompiledOwnershipTransfer*>;

struct OwnershipTransferSignatureHasher{
    usize operator()(const OwnershipTransferKey& key)const noexcept{
        const GpuCompiledOwnershipTransfer& transfer = *key;
        usize hash = GpuGraphResourceIdHasher{}(transfer.resource);
        HashCombine(hash, transfer.route);
        HashCombine(hash, transfer.sourceTask.generation);
        HashCombine(hash, transfer.sourceTask.index);
        HashCombine(hash, transfer.destinationTask.generation);
        HashCombine(hash, transfer.destinationTask.index);
        HashCombine(hash, transfer.sourceQueue.index);
        HashCombine(hash, transfer.sourceQueue.deviceGeneration);
        HashCombine(hash, transfer.destinationQueue.index);
        HashCombine(hash, transfer.destinationQueue.deviceGeneration);
        return hash;
    }
};

struct OwnershipTransferSignatureEqual{
    b8 operator()(const OwnershipTransferKey& lhs, const OwnershipTransferKey& rhs)const noexcept{
        return lhs->resource == rhs->resource && lhs->route == rhs->route && lhs->sourceTask == rhs->sourceTask && lhs->destinationTask == rhs->destinationTask && lhs->sourceQueue == rhs->sourceQueue && lhs->destinationQueue == rhs->destinationQueue;
    }
};

struct OwnershipResourceStatistics{
    usize lastAdviceQueueIndex = Limit<usize>::s_Max;
    u64 adviceQueueMask = 0u;
    u8 avoidableSignatureCount = 0u;
    b8 seen = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuCompiledGraph::buildPlanStatistics(const GpuTaskGraphDeclarationReadView& graph, Alloc::ScratchArena& scratchArena){
    using namespace __hidden_gpu_compiled_graph_statistics;

    GpuTaskGraphCompileStatistics& statistics = m_compileStatistics;
    m_physicalQueueCompileStatistics.reserve(m_queueTopology.size());
    for(const GpuPhysicalQueueInfo& queue : m_queueTopology){
        m_physicalQueueCompileStatistics.push_back({ .graphGeneration = m_generation, .planGeneration = m_planGeneration, .queue = queue.id, .queueClass = queue.queueClass, .deviceGeneration = m_deviceGeneration, });
    }
    const auto countOwnershipBarriers = [](GpuTaskGraphPhysicalQueueCompileStatistics& physical, const Span<const GpuCompiledBarrier> barriers, const u32 barrierOffset, const u32 barrierCount)noexcept{
        if(barrierCount == 0u)
            return;
        FOUNDATION_ASSERT(barrierOffset <= barriers.size() && barrierCount <= barriers.size() - barrierOffset);

        const GpuCompiledBarrier* const taskBarriers = barriers.data() + barrierOffset;
        for(u32 barrierIndex = 0u; barrierIndex < barrierCount; ++barrierIndex){
            switch(taskBarriers[barrierIndex].type){
            case GpuCompiledBarrierType::TextureOwnershipRelease:
            case GpuCompiledBarrierType::BufferOwnershipRelease:
            case GpuCompiledBarrierType::AccelStructOwnershipRelease:
                ++physical.ownershipReleaseBarrierCount;
                break;
            case GpuCompiledBarrierType::TextureOwnershipAcquire:
            case GpuCompiledBarrierType::BufferOwnershipAcquire:
            case GpuCompiledBarrierType::AccelStructOwnershipAcquire:
                ++physical.ownershipAcquireBarrierCount;
                break;
            default:
                break;
            }
        }
    };
    for(const GpuCompiledTask& compiledTask : m_tasks){
        const GpuTaskGraphDetail::GpuTaskNode& task = GpuTaskGraphCompilerDetail::CompilerGraphAccess::TaskNode(graph, compiledTask.task.index);
        statistics.resourceUseCount += task.resourceUseCount;
        statistics.directResourceUseCount += task.directResourceUseCount;
        statistics.declaredResourceSetUseCount += task.declaredResourceSetUseCount;
        statistics.expandedResourceSetMemberUseCount += task.expandedResourceSetMemberUseCount;
        if(task.payload != nullptr){
            ++statistics.payloadObjectCount;
            statistics.payloadObjectBytes += task.payloadObjectSize;
        }
        FOUNDATION_ASSERT(compiledTask.packetizationDecision < GpuTaskPacketizationDecision::kCount);
        ++statistics.packetizationDecisionCounts[compiledTask.packetizationDecision];

        auto& queue = *MakeNotNull(queueInfo(compiledTask.queue));
        FOUNDATION_ASSERT(queue.queueClass < CommandQueue::kCount);
        ++statistics.taskCountByQueueClass[queue.queueClass];
        auto& physical = m_physicalQueueCompileStatistics[static_cast<usize>(&queue - m_queueTopology.data())];
        ++physical.taskCount;
        physical.prologueBarrierCount += compiledTask.prologueBarrierCount;
        physical.epilogueBarrierCount += compiledTask.epilogueBarrierCount;
        countOwnershipBarriers(physical, m_prologueBarriers, compiledTask.prologueBarrierOffset, compiledTask.prologueBarrierCount);
        countOwnershipBarriers(physical, m_epilogueBarriers, compiledTask.epilogueBarrierOffset, compiledTask.epilogueBarrierCount);
    }
    for(usize packetIndex = 0u; packetIndex < m_packets.size(); ++packetIndex){
        const GpuSubmissionPacket& packet = m_packets[packetIndex];
        if(packet.taskCount > 1u)
            statistics.mergedTaskCount += packet.taskCount - 1u;
        FOUNDATION_ASSERT(packet.recordingFrontier <= packetIndex);
        statistics.recordingFrontierCount = Max(statistics.recordingFrontierCount, static_cast<usize>(packet.recordingFrontier) + 1u);

        auto& queue = *MakeNotNull(queueInfo(packet.queue));
        FOUNDATION_ASSERT(queue.queueClass < CommandQueue::kCount);
        ++statistics.packetCountByQueueClass[queue.queueClass];
        auto& physical = m_physicalQueueCompileStatistics[static_cast<usize>(&queue - m_queueTopology.data())];
        ++physical.packetCount;
        if(packet.taskCount > 1u)
            physical.mergedTaskCount += packet.taskCount - 1u;

        const GpuPacketDependency* const dependencies = packet.dependencyCount > 0u ? m_packetDependencies.data() + packet.dependencyOffset : nullptr;
        for(u32 dependencyIndex = 0u; dependencyIndex < packet.dependencyCount; ++dependencyIndex){
            const GpuPacketDependency& dependency = dependencies[dependencyIndex];
            FOUNDATION_ASSERT(dependency.producer.valid() && dependency.producer.generation == m_planGeneration && dependency.producer.index < m_packets.size());
            const GpuSubmissionPacket& producer = m_packets[dependency.producer.index];
            if(producer.queue == packet.queue)
                continue;

            ++statistics.crossQueuePacketDependencyCount;
            auto& producerQueue = *MakeNotNull(queueInfo(producer.queue));
            if(producerQueue.familyIndex != queue.familyIndex)
                ++statistics.crossFamilyPacketDependencyCount;
        }
    }
    const auto countBarriers = [&](const Span<const GpuCompiledBarrier> barriers)noexcept{
        for(const GpuCompiledBarrier& barrier : barriers){
            switch(barrier.type){
            case GpuCompiledBarrierType::TextureTransition:
            case GpuCompiledBarrierType::BufferTransition:
            case GpuCompiledBarrierType::AccelStructTransition:
                ++statistics.transitionBarrierCount;
                break;
            case GpuCompiledBarrierType::TextureUav:
            case GpuCompiledBarrierType::BufferUav:
            case GpuCompiledBarrierType::AccelStructUav:
                ++statistics.uavBarrierCount;
                break;
            case GpuCompiledBarrierType::TextureOwnershipRelease:
            case GpuCompiledBarrierType::BufferOwnershipRelease:
            case GpuCompiledBarrierType::AccelStructOwnershipRelease:
                ++statistics.ownershipReleaseBarrierCount;
                break;
            case GpuCompiledBarrierType::TextureOwnershipAcquire:
            case GpuCompiledBarrierType::BufferOwnershipAcquire:
            case GpuCompiledBarrierType::AccelStructOwnershipAcquire:
                ++statistics.ownershipAcquireBarrierCount;
                break;
            case GpuCompiledBarrierType::TextureStateExport:
            case GpuCompiledBarrierType::BufferStateExport:
            case GpuCompiledBarrierType::AccelStructStateExport:
                ++statistics.stateExportBarrierCount;
                break;
            default:
                break;
            }
        }
    };
    countBarriers(m_prologueBarriers);
    countBarriers(m_epilogueBarriers);
    if(m_ownershipTransfers.empty())
        return;

    Alloc::ScratchArena::Scope scratchScope(scratchArena);
    Vector<OwnershipResourceStatistics, Alloc::ScratchArena> resources(graph.resourceCount(), scratchArena);
    Vector<u32, Alloc::ScratchArena> adviceResources(scratchArena);
    HashSet<OwnershipTransferKey, Alloc::ScratchArena, OwnershipTransferSignatureHasher, OwnershipTransferSignatureEqual> signatures(0u, OwnershipTransferSignatureHasher(), OwnershipTransferSignatureEqual(), scratchArena);
    signatures.reserve(m_ownershipTransfers.size());
    const auto queueStatisticsIndex = [&](const GpuPhysicalQueueId& id)noexcept -> usize{
        auto& queue = *MakeNotNull(queueInfo(id));
        FOUNDATION_ASSERT(queue.queueClass < CommandQueue::kCount);
        return static_cast<usize>(&queue - m_queueTopology.data());
    };
    const b8 useAdviceMask = m_physicalQueueCompileStatistics.size() <= GpuTaskGraphCompilerDetail::s_BitsPerWord;
    if(useAdviceMask)
        adviceResources.reserve(graph.resourceCount());
    statistics.logicalOwnershipTransferCount = m_ownershipTransfers.size();
    for(const GpuCompiledOwnershipTransfer& transfer : m_ownershipTransfers){
        FOUNDATION_ASSERT(transfer.route < GpuOwnershipTransferRoute::kCount);
        ++statistics.logicalOwnershipTransferCountByRoute[transfer.route];
        if(transfer.concurrentSharingCouldAvoid)
            ++statistics.concurrentSharingCouldAvoidTransferCount;

        const usize sourceIndex = queueStatisticsIndex(transfer.sourceQueue);
        const usize destinationIndex = queueStatisticsIndex(transfer.destinationQueue);
        GpuTaskGraphPhysicalQueueCompileStatistics& source = m_physicalQueueCompileStatistics[sourceIndex];
        GpuTaskGraphPhysicalQueueCompileStatistics& destination = m_physicalQueueCompileStatistics[destinationIndex];
        ++source.outgoingLogicalOwnershipTransferCount;
        ++destination.incomingLogicalOwnershipTransferCount;

        FOUNDATION_ASSERT(transfer.resource.generation == graph.generation() && transfer.resource.index < resources.size());
        OwnershipResourceStatistics& resource = resources[transfer.resource.index];
        if(useAdviceMask && transfer.concurrentSharingCouldAvoid)
            resource.adviceQueueMask |= (u64{ 1u } << sourceIndex) | (u64{ 1u } << destinationIndex);
        const b8 firstForResource = !resource.seen;
        resource.seen = true;
        if(!signatures.insert(OwnershipTransferKey{ &transfer }).second)
            continue;

        ++statistics.logicalOwnershipTransferSignatureCount;
        const b8 repeatedSignature = !firstForResource;
        if(repeatedSignature)
            ++statistics.repeatedOwnershipTransferSignatureCount;
        ++source.outgoingLogicalOwnershipTransferSignatureCount;
        if(repeatedSignature)
            ++source.outgoingRepeatedOwnershipTransferSignatureCount;
        ++destination.incomingLogicalOwnershipTransferSignatureCount;
        if(repeatedSignature)
            ++destination.incomingRepeatedOwnershipTransferSignatureCount;

        if(transfer.concurrentSharingCouldAvoid && resource.avoidableSignatureCount < s_ConcurrentSharingAdviceSignatureThreshold){
            ++resource.avoidableSignatureCount;
            if(resource.avoidableSignatureCount == s_ConcurrentSharingAdviceSignatureThreshold){
                FOUNDATION_ASSERT(transfer.resource.generation == graph.generation() && transfer.resource.index < graph.resourceCount() && graph.resourceAt(transfer.resource.index).id == transfer.resource);
                ++statistics.concurrentSharingAdviceResourceCount;
                if(useAdviceMask)
                    adviceResources.push_back(transfer.resource.index);
            }
        }
    }
    if(useAdviceMask){
        for(const u32 resourceIndex : adviceResources){
            for(u64 remaining = resources[resourceIndex].adviceQueueMask; remaining != 0u; remaining &= remaining - 1u)
                ++m_physicalQueueCompileStatistics[static_cast<usize>(CountTrailingZeros(remaining))].concurrentSharingAdviceResourceCount;
        }
    }
    else{
        for(usize queueIndex = 0u; queueIndex < m_physicalQueueCompileStatistics.size(); ++queueIndex){
            GpuTaskGraphPhysicalQueueCompileStatistics& physical = m_physicalQueueCompileStatistics[queueIndex];
            FOUNDATION_ASSERT(physical.queueClass < CommandQueue::kCount);
            for(const GpuCompiledOwnershipTransfer& transfer : m_ownershipTransfers){
                if(!transfer.concurrentSharingCouldAvoid || (transfer.sourceQueue != physical.queue && transfer.destinationQueue != physical.queue))
                    continue;

                OwnershipResourceStatistics& resourceStatistics = resources[transfer.resource.index];
                FOUNDATION_ASSERT(resourceStatistics.seen);
                if(resourceStatistics.avoidableSignatureCount < s_ConcurrentSharingAdviceSignatureThreshold || resourceStatistics.lastAdviceQueueIndex == queueIndex)
                    continue;
                resourceStatistics.lastAdviceQueueIndex = queueIndex;
                ++physical.concurrentSharingAdviceResourceCount;
            }
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

