// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "command.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


class GpuBufferStateFanIn final{
public:
    [[nodiscard]] static b8 Merge(
        CommandListResourceStateHandoff& result,
        Alloc::ScratchArena& scratchArena,
        const CommandListResourceStateHandoff& base,
        const CommandListResourceStateHandoff* const* branches,
        usize branchCount,
        usize bufferStateCapacity
    );
    [[nodiscard]] static b8 MergePermanent(
        CommandListResourceStateHandoff& result,
        Alloc::ScratchArena& scratchArena,
        const CommandListResourceStateHandoff& base,
        const CommandListResourceStateHandoff* const* branches,
        usize branchCount,
        usize permanentBufferStateCapacity
    );
};


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

