// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/common/log.h>
#include <core/task/cpu/scheduler.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::EcsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename BindFnT, typename CompleteFnT, typename FlushFnT>
[[nodiscard]] inline b8 ExecuteAsyncExternalCompletionTest(
    const BindFnT& bindFn,
    const CompleteFnT& onCompleteFn,
    const FlushFnT& flushFn
){
    auto& sched = Core::SharedCpuTaskScheduler();
    const auto extRes = sched.createExternalTask();
    if(!extRes.has_value())
        return false;
    const Core::CpuTaskHandle extHandle = extRes.value();
    if(!bindFn(extHandle, sched)){
        if(!sched.completeExternalTask(extHandle, true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("EcsGraphics: Failed to cancel external task after bind failure"));
        return false;
    }

    const Array<Core::CpuTaskHandle, 1u> deps = { extHandle };
    const auto contRes = sched.submit(
        [&onCompleteFn]() -> void{
            onCompleteFn();
        },
        Core::CpuTaskOptions{},
        deps.data(),
        deps.size()
    );
    if(!contRes.has_value()){
        if(!sched.completeExternalTask(extHandle, true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("EcsGraphics: Failed to cancel external task after continuation submit failure"));
        return false;
    }

    if(!flushFn()){
        if(!sched.completeExternalTask(extHandle, true))
            NWB_LOGGER_WARNING(FOUNDATION_TEXT("EcsGraphics: Failed to cancel external task after flush failure"));
        sched.wait(contRes.value());
        return false;
    }

    sched.wait(contRes.value());
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

