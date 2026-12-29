// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/task/gpu/compiler/compiler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuGraphSubmissionTransaction;

namespace GpuTaskQueueAssignmentAcceptance{
    enum Enum : u8{
        NotAccepted,
        First,
        Unchanged,
        Changed,

        kCount,
    };
};

struct GpuTaskQueueAssignmentTelemetry{
    GpuTaskQueueAssignment assignment;
    GpuPhysicalQueueId acceptedQueue;
    GpuPhysicalQueueId previousAcceptedQueue;
    GpuTaskQueueAssignmentAcceptance::Enum acceptance = GpuTaskQueueAssignmentAcceptance::NotAccepted;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuTaskGraphQueueAssignmentTelemetryTracker final : NoCopy{
private:
    using AcceptedQueueHistory = HashMap<Name, GpuPhysicalQueueId, GraphicsArena, Hasher<Name>, EqualTo<Name>>;


public:
    explicit GpuTaskGraphQueueAssignmentTelemetryTracker(GraphicsArena& arena)
        : m_current(arena)
        , m_history(0, Hasher<Name>(), EqualTo<Name>(), arena)
    {}


public:
    void reset()noexcept;
    [[nodiscard]] b8 update(
        const GpuTaskGraph::DeclarationReadView& declarations,
        const GpuTaskGraphQueueAssignments& assignments,
        const GpuCompiledGraph::ReadView& compiledPlan,
        const GpuGraphSubmissionTransaction& transaction,
        Alloc::ScratchArena& scratchArena
    );

    [[nodiscard]] b8 update(
        const GpuTaskGraph::DeclarationReadView& declarations, const GpuTaskGraphQueueAssignments& assignments,
        const GpuCompiledGraph::ReadView& compiledPlan, const GpuGraphSubmissionTransaction& transaction, const Name& allocationLog
    ){
        Alloc::ScratchArena scratch(allocationLog);
        return update(declarations, assignments, compiledPlan, transaction, scratch);
    }

    [[nodiscard]] b8 updateWithScratch(
        const GpuTaskGraph::DeclarationReadView& declarations,
        const GpuTaskGraphQueueAssignments& assignments,
        const GpuCompiledGraph::ReadView& compiledPlan,
        const GpuGraphSubmissionTransaction& transaction,
        Alloc::ScratchArena& scratch
    ){
        return update(declarations, assignments, compiledPlan, transaction, scratch);
    }
    [[nodiscard]] b8 updateForFrameGraph(
        const GpuTaskGraph::DeclarationReadView& declarations, const GpuTaskGraphQueueAssignments& assignments,
        const GpuCompiledGraph::ReadView& compiledPlan, const GpuGraphSubmissionTransaction& transaction, Telemetry::FrameGraphBuilder& builder
    );

    [[nodiscard]] b8 validFor(const GpuTaskGraph::DeclarationReadView& declarations, const GpuTaskGraphQueueAssignments& assignments, const GpuCompiledGraph::ReadView& compiledPlan)const noexcept;
    [[nodiscard]] const GpuTaskQueueAssignmentTelemetry* find(GpuTaskId task)const noexcept;


private:
    GraphicsVector<GpuTaskQueueAssignmentTelemetry> m_current;
    AcceptedQueueHistory m_history;
    u64 m_generation = 0u;
    u64 m_declarationRevision = 0u;
    u64 m_planGeneration = 0u;
    u64 m_assignmentRevision = 0u;
    u64 m_recordingAttemptGeneration = 0u;
    u64 m_acceptanceRevision = 0u;
    u16 m_deviceGeneration = 0u;
    b8 m_valid = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

