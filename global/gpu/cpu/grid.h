// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/limit.h>
#include <global/overflow.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuSpanDetail{
    [[nodiscard]] constexpr u64 GridInvocationCount(const u32 x, const u32 y = 1u, const u32 z = 1u)noexcept{
        return TryMultiply<u64>(static_cast<u64>(x) * y, z).value_or(Limit<u64>::s_Max);
    }

    template<typename ParallelForFn, typename InvokeFn>
    inline void ForEachCpuGridIndex(ParallelForFn& forEachIndex, const u32 x, const u32 y, const u32 z, InvokeFn&& invoke){
        if(x == 0u || y == 0u || z == 0u)
            return;
        const u64 rows = static_cast<u64>(y) * z;
        if(rows == 1u){
            forEachIndex(x, [&](const u32 i){ invoke(i, 0u, 0u); });
            return;
        }

        const u32 maxRows = Limit<u32>::s_Max / x;
        if(rows <= maxRows){
            forEachIndex(x * static_cast<u32>(rows), [&](const u32 i){
                const u32 row = i / x;
                invoke(i % x, row % y, row / y);
            });
            return;
        }

        for(u64 first = 0u; first < rows; ){
            const u32 batchRows = rows - first > maxRows ? maxRows : static_cast<u32>(rows - first);
            forEachIndex(x * batchRows, [&, first](const u32 i){
                const u64 row = first + i / x;
                invoke(i % x, static_cast<u32>(row % y), static_cast<u32>(row / y));
            });
            first += batchRows;
        }
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

