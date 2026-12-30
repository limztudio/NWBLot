// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "packet_runtime_internal.h"
#include "packet_runtime.h"
#include <core/task/gpu/scheduler.h>
#include <core/task/gpu/graph/task_graph.h>

#include <core/common/log.h>
#include <core/graphics/timing/gpu_timing.h>

#include <global/atomic_identity.h>
#include <global/exception.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_gpu_packet_runtime_submission_gate{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline Atomic<u64> g_NextAcceptanceRevision{ 1u };
inline constexpr u32 s_WriterBit = 1u << 31u;
inline constexpr u32 s_ReaderMask = s_WriterBit - 1u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuPacketRuntimeDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


u64 AllocateAcceptanceRevision()noexcept{
    const u64 identity = TryNextAtomicIdentity(__hidden_gpu_packet_runtime_submission_gate::g_NextAcceptanceRevision);
    if(identity == 0u)
        FOUNDATION_FATAL_ASSERT_MSG(false, "GPU task graph acceptance revision identity exhausted");
    return identity;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuGraphSubmissionTransaction::SubmissionWriterReservation::~SubmissionWriterReservation()noexcept{
    reset();
}


b8 GpuGraphSubmissionTransaction::SubmissionWriterReservation::acquire(const GpuGraphSubmissionTransaction& transaction, const b8 tryOnly)noexcept{
    if(m_transaction)
        TerminateInvariant();
    if(tryOnly){
        u32 expectedWriterCount = 0u;
        if(!transaction.m_submissionGateWriterCount.compare_exchange_strong(expectedWriterCount, 1u, MemoryOrder::acq_rel, MemoryOrder::acquire))
            return false;
    }
    else{
        u32 writerCount = transaction.m_submissionGateWriterCount.load(MemoryOrder::acquire);
        for(;;){
            if(writerCount == Limit<u32>::s_Max)
                FOUNDATION_FATAL_ASSERT_MSG(false, "GPU graph submission writer ownership overflowed");
            if(transaction.m_submissionGateWriterCount.compare_exchange_weak(writerCount, writerCount + 1u, MemoryOrder::acq_rel, MemoryOrder::acquire))
                break;
        }
    }
    m_transaction = &transaction;
    return true;
}

void GpuGraphSubmissionTransaction::SubmissionWriterReservation::reset()noexcept{
    if(!m_transaction)
        return;
    const u32 previousWriterCount = m_transaction->m_submissionGateWriterCount.fetch_sub(1u, MemoryOrder::release);
    if(previousWriterCount == 0u)
        FOUNDATION_FATAL_ASSERT_MSG(false, "GPU graph submission writer ownership underflowed");
    if(previousWriterCount == 1u)
        GpuPacketRuntimeDetail::NotifyAllIfWaiting(m_transaction->m_submissionGateWriterCount, m_transaction->m_submissionGateWriterWaiters);
    m_transaction = nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


thread_local GpuGraphSubmissionTransaction::SubmissionOperation* GpuGraphSubmissionTransaction::SubmissionOperation::s_ActiveOperation = nullptr;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


GpuGraphSubmissionTransaction::SubmissionOperation::SubmissionOperation(const GpuGraphSubmissionTransaction& transaction, const SubmissionOperationMode::Enum mode, const GpuRecordedGraph::ArtifactOperation* const borrowedArtifact)noexcept{
    if(s_ActiveOperation)
        return;
    if(GpuRecordedGraph::ArtifactOperation::Active() && !borrowedArtifact)
        return;
    if(borrowedArtifact && !GpuRecordedGraph::ArtifactOperation::ActiveScopeIs(*borrowedArtifact))
        return;
    if(transaction.m_compositeOperationActive.test(MemoryOrder::acquire))
        return;

    const b8 composite = mode == SubmissionOperationMode::CompositeBarrier;
    const b8 tryExclusive = mode == SubmissionOperationMode::TryExclusiveBarrier;
    const b8 exceptionFinalizer = mode == SubmissionOperationMode::ExceptionFinalizer;
    const b8 exceptionClosing = transaction.m_submissionExceptionClosing.test(MemoryOrder::acquire);
    if(exceptionClosing != exceptionFinalizer)
        return;
    const b8 exclusive = mode != SubmissionOperationMode::OrdinaryPacket;
    const b8 tryWriter = tryExclusive;
    if(exclusive){
        if(!m_writerReservation.acquire(transaction, tryWriter))
            return;

        u32 expectedState = 0u;
        while(!transaction.m_submissionGateState.compare_exchange_strong(expectedState, __hidden_gpu_packet_runtime_submission_gate::s_WriterBit, MemoryOrder::acq_rel, MemoryOrder::acquire)){
            if(tryWriter){
                m_writerReservation.reset();
                return;
            }
            GpuPacketRuntimeDetail::WaitAtomicStateValue(transaction.m_submissionGateState, expectedState, transaction.m_submissionGateStateWaiters);
            expectedState = 0u;
        }
    }
    else{
        for(;;){
            const u32 writerCount = transaction.m_submissionGateWriterCount.load(MemoryOrder::acquire);
            if(writerCount != 0u){
                GpuPacketRuntimeDetail::WaitAtomicStateValue(transaction.m_submissionGateWriterCount, writerCount, transaction.m_submissionGateWriterWaiters);
                continue;
            }
            u32 operationState = transaction.m_submissionGateState.load(MemoryOrder::acquire);
            if((operationState & __hidden_gpu_packet_runtime_submission_gate::s_WriterBit) != 0u){
                GpuPacketRuntimeDetail::WaitAtomicStateValue(transaction.m_submissionGateState, operationState, transaction.m_submissionGateStateWaiters);
                continue;
            }
            if((operationState & __hidden_gpu_packet_runtime_submission_gate::s_ReaderMask) == __hidden_gpu_packet_runtime_submission_gate::s_ReaderMask)
                FOUNDATION_FATAL_ASSERT_MSG(false, "GPU graph submission reader ownership overflowed");
            if(!transaction.m_submissionGateState.compare_exchange_weak(operationState, operationState + 1u, MemoryOrder::acq_rel, MemoryOrder::acquire))
                continue;
            if(transaction.m_submissionGateWriterCount.load(MemoryOrder::acquire) == 0u)
                break;
            const u32 previousState = transaction.m_submissionGateState.fetch_sub(1u, MemoryOrder::release);
            if((previousState & __hidden_gpu_packet_runtime_submission_gate::s_ReaderMask) == 1u)
                GpuPacketRuntimeDetail::NotifyAllIfWaiting(transaction.m_submissionGateState, transaction.m_submissionGateStateWaiters);
        }
    }
    const b8 closingAfterAdmission = transaction.m_submissionExceptionClosing.test(MemoryOrder::acquire);
    if(closingAfterAdmission != exceptionFinalizer){
        if(exclusive){
            transaction.m_submissionGateState.store(0u, MemoryOrder::release);
            GpuPacketRuntimeDetail::NotifyAllIfWaiting(transaction.m_submissionGateState, transaction.m_submissionGateStateWaiters);
            m_writerReservation.reset();
        }
        else{
            const u32 previousState = transaction.m_submissionGateState.fetch_sub(1u, MemoryOrder::release);
            if((previousState & __hidden_gpu_packet_runtime_submission_gate::s_ReaderMask) == 0u)
                TerminateInvariant();
            if((previousState & __hidden_gpu_packet_runtime_submission_gate::s_ReaderMask) == 1u)
                GpuPacketRuntimeDetail::NotifyAllIfWaiting(transaction.m_submissionGateState, transaction.m_submissionGateStateWaiters);
        }
        return;
    }
    if(composite && transaction.m_compositeOperationActive.testAndSet(MemoryOrder::acq_rel)){
        if(exclusive){
            transaction.m_submissionGateState.store(0u, MemoryOrder::release);
            GpuPacketRuntimeDetail::NotifyAllIfWaiting(transaction.m_submissionGateState, transaction.m_submissionGateStateWaiters);
            m_writerReservation.reset();
        }
        return;
    }
    m_transaction = &transaction;
    m_previousOperation = s_ActiveOperation;
    m_exclusive = exclusive;
    m_composite = composite;
    s_ActiveOperation = this;
}

GpuGraphSubmissionTransaction::SubmissionOperation::~SubmissionOperation()noexcept{
    if(!m_transaction)
        return;

    if(s_ActiveOperation != this)
        FOUNDATION_FATAL_ASSERT_MSG(false, "GPU graph submission operations must unwind in lexical order");
    s_ActiveOperation = m_previousOperation;
    if(m_composite)
        m_transaction->m_compositeOperationActive.clear(MemoryOrder::release);
    if(m_exclusive){
        if(m_transaction->m_submissionGateState.load(MemoryOrder::acquire) != __hidden_gpu_packet_runtime_submission_gate::s_WriterBit)
            FOUNDATION_FATAL_ASSERT_MSG(false, "GPU graph submission writer operation lost its exact gate claim");
        m_transaction->m_submissionGateState.store(0u, MemoryOrder::release);
        GpuPacketRuntimeDetail::NotifyAllIfWaiting(m_transaction->m_submissionGateState, m_transaction->m_submissionGateStateWaiters);
        m_writerReservation.reset();
    }
    else{
        const u32 previousState = m_transaction->m_submissionGateState.fetch_sub(1u, MemoryOrder::release);
        if((previousState & __hidden_gpu_packet_runtime_submission_gate::s_ReaderMask) == 0u)
            FOUNDATION_FATAL_ASSERT_MSG(false, "GPU graph submission reader ownership underflowed");
        if((previousState & __hidden_gpu_packet_runtime_submission_gate::s_ReaderMask) == 1u)
            GpuPacketRuntimeDetail::NotifyAllIfWaiting(m_transaction->m_submissionGateState, m_transaction->m_submissionGateStateWaiters);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

