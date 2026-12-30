// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <global/atomic.h>
#include <global/scope_exit.h>
#include <global/sync.h>
#include <global/timer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::Metascript{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ParallelUnwindTracker final{
    mutable Atomic<u32> workerRuns{ 0u };
    mutable Atomic<u32> workerValueSum{ 0u };
    mutable Atomic<b8> workerStarted{ false };
    mutable Atomic<b8> workerMayFinish{ false };
    mutable Atomic<b8> workerFinished{ false };
    mutable Atomic<u32> nextDestroyOrder{ 1u };
    mutable Atomic<u32> postDestroyOrder{ 0u };
    mutable Atomic<u32> preDestroyOrder{ 0u };
    mutable Atomic<b8> postSawFinished{ false };
    mutable Atomic<b8> preSawFinished{ false };

private:
    mutable Futex m_mutex;
    mutable ConditionVariableAny m_cv;

    [[nodiscard]] b8 waitForSignal(const Atomic<b8>& signal)const noexcept{
        UniqueLock<Futex> lock(m_mutex);
        return m_cv.wait_until(lock, TimerAddMS(TimerNow(), 2000), [&signal]()noexcept{
            return signal.load(MemoryOrder::acquire);
        });
    }


public:
    template<typename Callback>
    void invokeAfterWorkerStarts(Callback& callback)const{
        const ScopeExit release([this]()noexcept{
            {
                UniqueLock<Futex> lock(m_mutex);
                workerMayFinish.store(true, MemoryOrder::release);
            }
            m_cv.notify_all();
        });
        if(waitForSignal(workerStarted))
            callback();
    }

    void completeWork(const u32 seed)const noexcept{
        {
            UniqueLock<Futex> lock(m_mutex);
            workerStarted.store(true, MemoryOrder::release);
        }
        m_cv.notify_all();
        if(!waitForSignal(workerMayFinish))
            return;
        workerRuns.fetch_add(1u, MemoryOrder::relaxed);
        workerValueSum.fetch_add(seed, MemoryOrder::relaxed);
        workerFinished.store(true, MemoryOrder::release);
    }

    [[nodiscard]] u32 runs()const noexcept{ return workerRuns.load(MemoryOrder::acquire); }
    [[nodiscard]] u32 valueSum()const noexcept{ return workerValueSum.load(MemoryOrder::acquire); }
    [[nodiscard]] b8 finished()const noexcept{ return workerFinished.load(MemoryOrder::acquire); }
    [[nodiscard]] b8 postObservedFinished()const noexcept{ return postSawFinished.load(MemoryOrder::acquire); }
    [[nodiscard]] b8 preObservedFinished()const noexcept{ return preSawFinished.load(MemoryOrder::acquire); }
    [[nodiscard]] u32 postOrder()const noexcept{ return postDestroyOrder.load(MemoryOrder::acquire); }
    [[nodiscard]] u32 preOrder()const noexcept{ return preDestroyOrder.load(MemoryOrder::acquire); }
};

class ParallelLifetimeProbe final : NoCopy{
public:
    ParallelLifetimeProbe(const ParallelUnwindTracker& tracker, const b8 isPost)noexcept
        : m_tracker(tracker)
        , m_isPost(isPost)
    {}
    ~ParallelLifetimeProbe()noexcept{
        const b8 done = m_tracker.workerFinished.load(MemoryOrder::acquire);
        const u32 seq = m_tracker.nextDestroyOrder.fetch_add(1u, MemoryOrder::relaxed);
        if(m_isPost){
            m_tracker.postSawFinished.store(done, MemoryOrder::release);
            m_tracker.postDestroyOrder.store(seq, MemoryOrder::release);
        }
        else{
            m_tracker.preSawFinished.store(done, MemoryOrder::release);
            m_tracker.preDestroyOrder.store(seq, MemoryOrder::release);
        }
    }


private:
    const ParallelUnwindTracker& m_tracker;
    b8 m_isPost = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

