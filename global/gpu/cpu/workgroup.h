// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/cpu/wave.h>

#include <coroutine>
#include <new>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuSpanDetail{
    template<typename WaveMask, u32 GroupLanes>
    struct CpuLaneTaskStorage final{
        static constexpr u32 s_InlineCap = 1024u;

        CpuLaneTask<WaveMask> inlineTasks[(GroupLanes <= s_InlineCap) ? GroupLanes : 1u]{};
        CpuLaneTask<WaveMask>* heapTasks = nullptr;

        CpuLaneTaskStorage()noexcept{
            if constexpr(GroupLanes > s_InlineCap)
                heapTasks = new(std::nothrow) CpuLaneTask<WaveMask>[GroupLanes]{};
        }
        ~CpuLaneTaskStorage()noexcept{ delete[] heapTasks; }
        CpuLaneTaskStorage(const CpuLaneTaskStorage&) = delete;

        CpuLaneTaskStorage& operator=(const CpuLaneTaskStorage&) = delete;

        [[nodiscard]] CpuLaneTask<WaveMask>& operator[](const u32 idx)noexcept{
            return data()[idx];
        }

        [[nodiscard]] CpuLaneTask<WaveMask>* data()noexcept{
            if constexpr(GroupLanes > s_InlineCap)
                return heapTasks;
            else
                return inlineTasks;
        }
    };

    template<u32 WaveSize, typename WaveMask>
    inline void RunCpuCoroutineWorkgroup(
        const u32 groupLanes,
        const bool usesWaveSync,
        CpuLaneTask<WaveMask>* const laneTasks,
        CpuWaveState<WaveMask>* const waves = nullptr
    )noexcept{
        struct ActiveCoroBuffer final{
            CpuActiveCoro<WaveMask> inlineStorage[1024u]{};
            CpuActiveCoro<WaveMask>* heapStorage = nullptr;
            CpuActiveCoro<WaveMask>* ptr = nullptr;

            explicit ActiveCoroBuffer(const u32 count)noexcept{
                if(count <= 1024u){
                    ptr = inlineStorage;
                }
                else{
                    heapStorage = new(std::nothrow) CpuActiveCoro<WaveMask>[count]{};
                    ptr = heapStorage;
                }
            }
            ~ActiveCoroBuffer()noexcept{ delete[] heapStorage; }
            ActiveCoroBuffer(const ActiveCoroBuffer&) = delete;
            ActiveCoroBuffer& operator=(const ActiveCoroBuffer&) = delete;
        };

        ActiveCoroBuffer activeBuf(groupLanes);
        CpuActiveCoro<WaveMask>* const active = activeBuf.ptr;
        if(!active || !laneTasks)
            return;
        for(u32 li = 0u; li < groupLanes; ++li){
            active[li] = laneTasks[li].activeCoro();
            if(active[li].promiseState)
                active[li].promiseState->activeSlot = &active[li];
        }
        if(usesWaveSync && waves){
            const u32 waveCount = (groupLanes + WaveSize - 1u) / WaveSize;
            while(true){
                b8 progressed = true;
                while(progressed){
                    progressed = false;
                    for(u32 li = 0u; li < groupLanes; ++li){
                        if(active[li].isRunnable()){
                            active[li].resume();
                            progressed = true;
                        }
                    }
                }
                b8 resolvedWave = false;
                for(u32 wi = 0u; wi < waveCount; ++wi){
                    const u32 base = wi * WaveSize;
                    const u32 end = (base + WaveSize < groupLanes) ? (base + WaveSize) : groupLanes;
                    b8 hasTargetKey = false;
                    CpuWaveKey targetKey{};
                    for(u32 li = base; li < end; ++li){
                        if(active[li].isWaiting(1u)){
                            const auto* s = active[li].promiseState;
                            if(!hasTargetKey || s->waitKey < targetKey){
                                targetKey = s->waitKey;
                                hasTargetKey = true;
                            }
                        }
                    }
                    if(hasTargetKey){
                        WaveMask mask = 0u;
                        void* waiters[WaveSize]{};
                        void (*resolveFn)(void* const*, WaveMask)noexcept = nullptr;
                        for(u32 li = base; li < end; ++li){
                            if(active[li].isWaiting(1u)){
                                auto* s = active[li].promiseState;
                                if(s->waitKey == targetKey){
                                    const u32 wl = li - base;
                                    mask |= (static_cast<WaveMask>(1u) << wl);
                                    waiters[wl] = s->waitAwaiter;
                                    if(!resolveFn)
                                        resolveFn = s->resolveWave;
                                    s->waitKind = 0u;
                                    s->waitKey.reset();
                                    s->waitAwaiter = nullptr;
                                    s->resolveWave = nullptr;
                                }
                            }
                        }
                        waves[wi].readyMask = mask;
                        if(resolveFn)
                            resolveFn(waiters, mask);
                        resolvedWave = true;
                    }
                }
                if(resolvedWave)
                    continue;
                b8 releasedBarrier = false;
                for(u32 li = 0u; li < groupLanes; ++li){
                    if(active[li].isWaiting(2u)){
                        active[li].promiseState->waitKind = 0u;
                        releasedBarrier = true;
                    }
                }
                if(!releasedBarrier)
                    break;
            }
        }
        else{
            b8 anyRunning = true;
            while(anyRunning){
                anyRunning = false;
                for(u32 li = 0u; li < groupLanes; ++li){
                    if(active[li].rawHandle && !active[li].doneFn(active[li].rawHandle)){
                        active[li].resume();
                        if(!active[li].doneFn(active[li].rawHandle))
                            anyRunning = true;
                    }
                }
            }
        }
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

