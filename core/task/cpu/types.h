// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/global.h>

#include <global/cpu_topology.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace CpuTaskAdmissionError{
    enum Enum : u8{
        InvalidFunction,
        InvalidDependencies,
        InvalidOptions,
        Aborting,
        ScopeCanceled,
        ForeignDependency,
        CapacityExhausted,
        DependencyCycle,
    };
};

namespace CpuTaskCost{
    enum Enum : u8{
        Any,
        Heavy,
        Light
    };
};

namespace CpuTaskPriority{
    enum Enum : u8{
        Critical,
        Normal,
        Background
    };
};

namespace CpuTaskTarget{
    enum Enum : u8{
        Worker,
        MainThread
    };
};

namespace CpuTaskStatus{
    enum Enum : u8{
        Pending,
        Completed,
        Canceled,
        Invalid,
    };
};


struct CpuTaskProfileLabel{
    u64 value = 0u;


public:
    [[nodiscard]] b8 valid()const noexcept{ return value != 0u; }
};

struct CpuTaskOptions{
    CpuTaskProfileLabel profileLabel = {};
    CpuTaskCost::Enum cost = CpuTaskCost::Heavy;
    CpuTaskPriority::Enum priority = CpuTaskPriority::Normal;
    CpuTaskTarget::Enum target = CpuTaskTarget::Worker;
};

struct CpuTaskSchedulerConfig{
    static constexpr u32 s_AutomaticWorkerCount = Limit<u32>::s_Max;
    static constexpr usize s_DefaultProfileEventCapacity = 4096u;


public:
    usize profileEventCapacity = s_DefaultProfileEventCapacity;
    u32 workerCount = s_AutomaticWorkerCount;
    u32 reservedThreadCount = 1u;
    b8 heterogeneous = true;
};

struct CpuTaskHandle{
    static constexpr u32 s_InvalidIndex = Limit<u32>::s_Max;

    u64 domainIdentity = 0u;
    u32 index = s_InvalidIndex;
    u32 generation = 0u;


public:
    explicit operator b8()const noexcept{ return valid(); }


public:
    [[nodiscard]] b8 valid()const noexcept{ return domainIdentity != 0u && index != s_InvalidIndex && generation != 0u; }

};
inline constexpr b8 operator==(const CpuTaskHandle& lhs, const CpuTaskHandle& rhs)noexcept{
    return lhs.domainIdentity == rhs.domainIdentity && lhs.index == rhs.index && lhs.generation == rhs.generation;
}
inline constexpr b8 operator!=(const CpuTaskHandle& lhs, const CpuTaskHandle& rhs)noexcept{ return !(lhs == rhs); }

struct CpuTaskSchedulerStatistics{
    u64 completedTasks = 0u;
    u64 canceledTasks = 0u;
    u64 performanceTasks = 0u;
    u64 efficiencyTasks = 0u;
    u64 unclassifiedTasks = 0u;
    u64 cooperativeTasks = 0u;
    usize outstandingTasks = 0u;
    usize peakOutstandingTasks = 0u;
    u32 performanceWorkers = 0u;
    u32 efficiencyWorkers = 0u;
    u32 unclassifiedWorkers = 0u;
    u32 placementFailures = 0u;
    u64 profileRecordedEvents = 0u;
    u64 profileDroppedEvents = 0u;
    usize profilePendingEvents = 0u;
    b8 profileEnabled = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

