// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "command.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


class GpuTextureStateFanIn final{
public:
    [[nodiscard]] static b8 MergeTransient(
        CommandListResourceStateHandoff& result,
        Alloc::ScratchArena& scratchArena,
        const CommandListResourceStateHandoff& base,
        const CommandListResourceStateHandoff* const* branches,
        usize branchCount,
        usize textureStateCapacity
    );
    [[nodiscard]] static b8 MergePermanent(
        CommandListResourceStateHandoff& result,
        Alloc::ScratchArena& scratchArena,
        const CommandListResourceStateHandoff& base,
        const CommandListResourceStateHandoff* const* branches,
        usize branchCount,
        usize permanentTextureStateCapacity
    );
};


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

