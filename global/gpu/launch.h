// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/dispatch.h>
#include <global/assert.h>
#include <global/termination.h>

#include <initializer_list>
#include <utility>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AdhdSerialFor{
    template<typename Fn>
    void operator()(const u32 count, Fn&& fn)const{
        for(u32 i = 0u; i < count; ++i)
            fn(i);
    }
};

template<typename Kernel>
class AdhdComputeLaunch final{
private:
    template<typename Command>
    [[nodiscard]] static u32 WaveSize(Command& cmd)noexcept{
        if constexpr(requires{ cmd.shaderLoadOptions().requiredWaveSize; }){
            if(const u32 width = cmd.shaderLoadOptions().requiredWaveSize)
                return width;
        }
        else if constexpr(requires{ cmd.shaderLoadOptions().value().requiredWaveSize; }){
            const auto& options = cmd.shaderLoadOptions();
            if(options.has_value() && options.value().requiredWaveSize)
                return options.value().requiredWaveSize;
        }
        if constexpr(requires{ cmd.graphics().getDevice().getWaveLaneCounts(); }){
            const auto lanes = cmd.graphics().getDevice().getWaveLaneCounts();
            if(lanes.minWaveLaneCount == lanes.maxWaveLaneCount)
                return lanes.minWaveLaneCount;
        }
        return 0u;
    }


public:
    template<typename Command>
    explicit AdhdComputeLaunch(Command& cmd)noexcept{
        if constexpr(Kernel::s_NeedsFloat64 && requires{ cmd.graphics().getDevice().supportsShaderFloat64(); })
            m_requiresCpu = !cmd.graphics().getDevice().supportsShaderFloat64();
        if constexpr(Kernel::s_NeedsInt8 && requires{ cmd.graphics().getDevice().supportsShaderInt8(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsShaderInt8();
        if constexpr(Kernel::s_NeedsStorageBuffer8BitAccess && requires{ cmd.graphics().getDevice().supportsStorageBuffer8BitAccess(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsStorageBuffer8BitAccess();
        if constexpr(Kernel::s_NeedsUniformAndStorageBuffer8BitAccess && requires{ cmd.graphics().getDevice().supportsUniformAndStorageBuffer8BitAccess(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsUniformAndStorageBuffer8BitAccess();
        if constexpr(Kernel::s_NeedsUniformAndStorageBuffer16BitAccess && requires{ cmd.graphics().getDevice().supportsUniformAndStorageBuffer16BitAccess(); })
            m_requiresCpu |= !cmd.graphics().getDevice().supportsUniformAndStorageBuffer16BitAccess();
        if constexpr(Kernel::s_NeedsNativeWaveSize){
            m_waveSize = WaveSize(cmd);
            m_cpuAllowed = m_waveSize == 4u || m_waveSize == 8u || m_waveSize == 16u || m_waveSize == 32u || m_waveSize == 64u;
        }
    }

    [[nodiscard]] b8 cpuAllowed()const noexcept{ return m_cpuAllowed; }
    [[nodiscard]] b8 requiresCpu()const noexcept{ return m_requiresCpu; }

    template<typename Command>
    [[nodiscard]] AdhdDispatchCost cost(Command& cmd, const b8 graph)const{
        AdhdDispatchCost result = AdhdDispatchCost::For(cmd, graph);
        result.requiresCpu = m_requiresCpu;
        return result;
    }

    template<b8 Parallel, b8 HasSpecs, typename ForEach, typename... Args>
    void run(ForEach&& forEach, Args&&... args)const{
        if constexpr(!Kernel::s_NeedsNativeWaveSize){
            if constexpr(Parallel)
                Kernel::RunCpuWith(forEach, static_cast<Args&&>(args)...);
            else
                Kernel::RunCpu(static_cast<Args&&>(args)...);
        }
        else{
            const auto execute = [&]<u32 Width>(){
                if constexpr(Kernel::s_HasCpuSpecConstants && !HasSpecs)
                    Kernel::template RunCpuImpl<Parallel, Width>(forEach, typename Kernel::SpecConstants{}, static_cast<Args&&>(args)...);
                else
                    Kernel::template RunCpuImpl<Parallel, Width>(forEach, static_cast<Args&&>(args)...);
            };
            switch(m_waveSize){
            case 4u: execute.template operator()<4u>(); break;
            case 8u: execute.template operator()<8u>(); break;
            case 16u: execute.template operator()<16u>(); break;
            case 32u: execute.template operator()<32u>(); break;
            case 64u: execute.template operator()<64u>(); break;
            default: TerminateInvariant();
            }
        }
    }


private:
    u32 m_waveSize = 0u;
    b8 m_cpuAllowed = true;
    b8 m_requiresCpu = false;
};

template<typename Command>
inline void AdhdRejectLaunch(Command& cmd){
    if constexpr(requires{ cmd.rejectDispatch().has_value(); }){
        if(cmd.rejectDispatch().has_value())
            TerminateInvariant();
    }
    else if constexpr(requires{ static_cast<b8>(cmd.rejectDispatch()); }){
        if(cmd.rejectDispatch())
            TerminateInvariant();
    }
    else if constexpr(requires{ cmd.rejectDispatch(); })
        cmd.rejectDispatch();
    else
        TerminateInvariant();
}

template<typename Command>
[[nodiscard]] inline auto AdhdRejectGraphLaunch(Command& cmd) -> decltype(cmd.submitCpuCompletedBarrier()){
    if constexpr(requires{ cmd.rejectDispatch(); })
        return cmd.rejectDispatch();
    else
        TerminateInvariant();
}

template<typename Command>
[[nodiscard]] inline b8 AdhdBeginLaunch(Command& cmd){
    if constexpr(requires{ cmd.beginDispatch(); })
        return cmd.beginDispatch();
    if constexpr(requires{ cmd.canSubmit(); }){
        if(!cmd.canSubmit())
            return false;
    }
    if constexpr(requires{ cmd.hasCommandRecordingFailed(); })
        return !cmd.hasCommandRecordingFailed();
    return true;
}

template<typename Command, typename Result>
inline b8 AdhdCheckLaunch(Command& cmd, const Result& result){
    if constexpr(requires{ result.has_value(); }){
        if(result.has_value())
            return true;
    }
    else if(result)
        return true;
    AdhdRejectLaunch(cmd);
    return false;
}

template<typename ScopeT>
class AdhdGpuComputeScopeAutoFlushGuard final{
public:
    explicit AdhdGpuComputeScopeAutoFlushGuard(ScopeT& scope)noexcept
        : m_scope(scope)
    {}
    AdhdGpuComputeScopeAutoFlushGuard(const AdhdGpuComputeScopeAutoFlushGuard&) = delete;
    ~AdhdGpuComputeScopeAutoFlushGuard()noexcept{
        if(m_scope.hasUnsubmittedTasks() && !m_scope.flushAsync()){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("AdhdGpuComputeScopeAutoFlushGuard: flushAsync failed"));
        }
    }


public:
    AdhdGpuComputeScopeAutoFlushGuard& operator=(const AdhdGpuComputeScopeAutoFlushGuard&) = delete;


private:
    ScopeT& m_scope;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

