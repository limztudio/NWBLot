// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "compiler_internal.h"

#include <core/graphics/rhi/queue_sharing.h>

#include <global/atomic.h>
#include <global/atomic_identity.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuTaskGraphCompilerDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u8 s_ValidQueueCapabilityMask = static_cast<u8>(GpuQueueCapability::Transfer) | static_cast<u8>(GpuQueueCapability::Compute) | static_cast<u8>(GpuQueueCapability::Graphics);

static Atomic<u64> s_NextCompiledPlanGeneration{ 1u };


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] u64 AllocateCompiledPlanGeneration()noexcept{
    const u64 identity = TryNextAtomicIdentity(s_NextCompiledPlanGeneration);
    if(identity == 0u)
        FOUNDATION_FATAL_ASSERT_MSG(false, "GPU compiled plan generation identity space is exhausted");
    return identity;
}

[[nodiscard]] static b8 LogicalSharingIncludesQueueFamily(const ResourceQueueSharing::Mask sharing, const GpuPhysicalQueueTopology& topology, const u32 familyIndex)noexcept{
    for(usize queueIndex = 0u; queueIndex < topology.queueCount; ++queueIndex){
        const GpuPhysicalQueueInfo& queue = topology.queues[queueIndex];
        if(queue.familyIndex == familyIndex && ResourceQueueSharing::IncludesQueueClass(sharing, queue.queueClass))
            return true;
    }
    return false;
}

[[nodiscard]] static b8 LogicalSharingUsesConcurrentQueueSharing(const ResourceQueueSharing::Mask sharing, const GpuPhysicalQueueTopology& topology)noexcept{
    if(sharing == ResourceQueueSharing::Exclusive)
        return false;

    const GpuPhysicalQueueInfo* firstSelectedQueue = nullptr;
    for(usize queueIndex = 0u; queueIndex < topology.queueCount; ++queueIndex){
        const GpuPhysicalQueueInfo& queue = topology.queues[queueIndex];
        if(!ResourceQueueSharing::IncludesQueueClass(sharing, queue.queueClass))
            continue;

        if(!firstSelectedQueue)
            firstSelectedQueue = &queue;
        else if(queue.familyIndex != firstSelectedQueue->familyIndex)
            return true;
    }
    return false;
}

TopologySharingLut TopologySharingLut::Build(const GpuPhysicalQueueTopology& topology)noexcept{
    TopologySharingLut lut{};
    lut.validBitmask = topology.queueCount > 0u && topology.queueCount <= s_BitsPerWord;
    const u64 allMask = lut.validBitmask
        ? (topology.queueCount == s_BitsPerWord ? ~static_cast<u64>(0u) : ((static_cast<u64>(1u) << topology.queueCount) - 1u))
        : 0u
    ;
    lut.admittedQueueMasks[0u] = allMask;
    for(u8 s = 1u; s < 8u; ++s){
        const auto mask = static_cast<ResourceQueueSharing::Mask>(s);
        if(LogicalSharingUsesConcurrentQueueSharing(mask, topology)){
            lut.concurrentSharingBits |= static_cast<u8>(1u << s);
            if(lut.validBitmask){
                u64 admitted = 0u;
                for(usize queueIndex = 0u; queueIndex < topology.queueCount; ++queueIndex){
                    if(LogicalSharingIncludesQueueFamily(mask, topology, topology.queues[queueIndex].familyIndex))
                        admitted |= BitMask<u64>(static_cast<u32>(queueIndex));
                }
                lut.admittedQueueMasks[s] = admitted;
            }
        }
        else{
            lut.admittedQueueMasks[s] = allMask;
        }
    }
    return lut;
}

[[nodiscard]] b8 ResourceSharingAdmitsQueue(const GpuTaskGraphResourceView& resource, const GpuPhysicalQueueTopology& topology, const GpuPhysicalQueueInfo& queue)noexcept{
    if(resource.hasQueueAdmission){
        const ResourceQueueAdmissionSnapshot& admission = resource.queueAdmission;
        return ResourceQueueAdmissionAdmitsQueue(admission, queue);
    }

    return !LogicalSharingUsesConcurrentQueueSharing(resource.queueSharing, topology) || LogicalSharingIncludesQueueFamily(resource.queueSharing, topology, queue.familyIndex);
}

[[nodiscard]] b8 ResourceUsesConcurrentQueueSharing(const GpuTaskGraphResourceView& resource, const GpuPhysicalQueueTopology& topology)noexcept{
    if(resource.hasQueueAdmission)
        return resource.queueAdmission.usesConcurrentSharing;
    return LogicalSharingUsesConcurrentQueueSharing(resource.queueSharing, topology);
}

[[nodiscard]] b8 ResourceSharesQueuePairConcurrently(const GpuTaskGraphResourceView& resource, const GpuPhysicalQueueTopology& topology, const GpuPhysicalQueueInfo& sourceQueue, const GpuPhysicalQueueInfo& destinationQueue)noexcept{
    return sourceQueue.familyIndex != destinationQueue.familyIndex && ResourceUsesConcurrentQueueSharing(resource, topology) && ResourceSharingAdmitsQueue(resource, topology, sourceQueue) && ResourceSharingAdmitsQueue(resource, topology, destinationQueue);
}

[[nodiscard]] b8 ResourceNodeSharingAdmitsQueue(const GpuTaskGraph::DeclarationReadView& graph, const GpuTaskGraphDetail::GpuGraphResourceNode& resource, const GpuPhysicalQueueTopology& topology, const GpuPhysicalQueueInfo& queue)noexcept{
    if(resource.hasQueueAdmission){
        const ResourceQueueAdmissionSnapshot admission = CompilerGraphAccess::ResourceQueueAdmission(graph, resource);
        return ResourceQueueAdmissionAdmitsQueue(admission, queue);
    }
    return !LogicalSharingUsesConcurrentQueueSharing(resource.queueSharing, topology) || LogicalSharingIncludesQueueFamily(resource.queueSharing, topology, queue.familyIndex);
}

[[nodiscard]] b8 ResourceNodeUsesConcurrentQueueSharing(const GpuTaskGraph::DeclarationReadView&, const GpuTaskGraphDetail::GpuGraphResourceNode& resource, const GpuPhysicalQueueTopology& topology)noexcept{
    if(resource.hasQueueAdmission)
        return resource.usesConcurrentSharing;
    return LogicalSharingUsesConcurrentQueueSharing(resource.queueSharing, topology);
}

[[nodiscard]] b8 ResourceNodeSharesQueuePairConcurrently(const GpuTaskGraph::DeclarationReadView& graph, const GpuTaskGraphDetail::GpuGraphResourceNode& resource, const GpuPhysicalQueueTopology& topology, const GpuPhysicalQueueInfo& sourceQueue, const GpuPhysicalQueueInfo& destinationQueue)noexcept{
    return
        sourceQueue.familyIndex != destinationQueue.familyIndex
        && ResourceNodeUsesConcurrentQueueSharing(graph, resource, topology)
        && ResourceNodeSharingAdmitsQueue(graph, resource, topology, sourceQueue)
        && ResourceNodeSharingAdmitsQueue(graph, resource, topology, destinationQueue)
    ;
}

[[nodiscard]] b8 IsValidQueueTopology(const GpuPhysicalQueueTopology& topology)noexcept{
    if(!topology.queues || topology.queueCount == 0u)
        return false;

    u16 deviceGeneration = 0u;
    for(usize queueIndex = 0u; queueIndex < topology.queueCount; ++queueIndex){
        const GpuPhysicalQueueInfo& queue = topology.queues[queueIndex];
        const u8 capabilityMask = static_cast<u8>(queue.capabilities);
        if(!queue.id.valid() || queue.familyIndex == Limit<u32>::s_Max || capabilityMask == 0u || (capabilityMask & ~s_ValidQueueCapabilityMask) != 0u)
            return false;

        switch(queue.queueClass){
        case CommandQueue::Graphics:
            if(!HasCapabilities(queue.capabilities, GpuQueueCapability::Graphics))
                return false;
            break;
        case CommandQueue::Compute:
            if(!HasCapabilities(queue.capabilities, GpuQueueCapability::Compute))
                return false;
            break;
        case CommandQueue::Transfer:
            if(!HasCapabilities(queue.capabilities, GpuQueueCapability::Transfer))
                return false;
            break;
        default:
            return false;
        }

        if(queueIndex == 0u)
            deviceGeneration = queue.id.deviceGeneration;
        else if(queue.id.deviceGeneration != deviceGeneration)
            return false;

        for(usize previousIndex = 0u; previousIndex < queueIndex; ++previousIndex){
            const GpuPhysicalQueueInfo& previous = topology.queues[previousIndex];
            if(
                previous.id == queue.id
                || (previous.familyIndex == queue.familyIndex && previous.queueIndex == queue.queueIndex)
            )
                return false;
        }
    }
    return true;
}

[[nodiscard]] const GpuPhysicalQueueInfo* FindDefaultGraphicsQueue(const GpuPhysicalQueueTopology& topology)noexcept{
    const GpuPhysicalQueueInfo* result = nullptr;
    for(usize queueIndex = 0u; queueIndex < topology.queueCount; ++queueIndex){
        const GpuPhysicalQueueInfo& queue = topology.queues[queueIndex];
        if(queue.queueClass != CommandQueue::Graphics || !HasCapabilities(queue.capabilities, GpuQueueCapability::Graphics) || !IsBetterQueue(queue, result))
            continue;
        result = &queue;
    }
    return result;
}


[[nodiscard]] b8 IsValidCommandRequirements(const GpuTaskCommandRequirements& commands)noexcept{
    return
        (static_cast<u8>(commands.requiredCapabilities) & ~s_ValidQueueCapabilityMask) == 0u
        && (static_cast<u8>(commands.alternativeCapabilities) & ~s_ValidQueueCapabilityMask) == 0u
        && (static_cast<u8>(commands.additionalAlternativeCapabilities) & ~s_ValidQueueCapabilityMask) == 0u
    ;
}

[[nodiscard]] b8 IsValidSchedulingHint(const GpuTaskSchedulingHint& hint)noexcept{
    return hint.cost < GpuTaskCostHint::kCount;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

