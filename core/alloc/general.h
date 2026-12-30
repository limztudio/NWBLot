// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "core.h"

#include <global/arena_base.h>
#include <global/arena_object.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ALLOC_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GlobalArena final : public ::ArenaBaseT<GlobalArena>{
public:
    using Base = ::ArenaBaseT<GlobalArena>;


public:
    using Base::allocate;
    using Base::deallocate;


public:
    static inline constexpr Name s_DefaultAllocationLog{ "core/alloc/global" };


public:
    explicit GlobalArena(const Name& allocationLog = s_DefaultAllocationLog)
        : Base(allocationLog, ArenaMemoryReservation::FollowsUsage)
    {}
    virtual ~GlobalArena()noexcept override = default;


public:
    [[nodiscard]] virtual FOUNDATION_INLINE void* allocate(usize align, usize size)override{
        size = Alignment(align, size);

        return (align <= 1) ? CoreAlloc(size, &m_memoryStats) : CoreAllocAligned(size, align, &m_memoryStats);
    }

    [[nodiscard]] virtual FOUNDATION_INLINE void* reallocate(void* p, usize align, usize size)override{
        size = Alignment(align, size);

        if(!p && size == 0u)
            return nullptr;

        return (align <= 1) ? CoreRealloc(size, p, &m_memoryStats) : CoreReallocAligned(size, align, p, &m_memoryStats);
    }

    virtual FOUNDATION_INLINE void deallocate(void* p, usize align, [[maybe_unused]] usize size)noexcept override{
        if(align <= 1)
            CoreFree(p, &m_memoryStats);
        else
            CoreFreeAligned(p, &m_memoryStats);
    }

    template<typename T>
    inline void deallocateObject(T* const p)noexcept{
        constexpr usize s_AllocationSize = Alignment(alignof(T), sizeof(T));

        if constexpr(alignof(T) <= 1u)
            CoreFreeSize(s_AllocationSize, p, &m_memoryStats);
        else
            CoreFreeSizeAligned(s_AllocationSize, p, &m_memoryStats);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ALLOC_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
using GlobalUniquePtr = ::ArenaUniquePtr<T, Alloc::GlobalArena>;

template<typename T, typename... Args>
inline typename EnableIf<!IsArray<T>::value, GlobalUniquePtr<T>>::type MakeGlobalUnique(NWB::Core::Alloc::GlobalArena& arena, Args&&... args)noexcept(ArenaObjectDetail::IsNothrowArenaObjectConstruction<T, Args...>()){
    return ::MakeArenaUnique<T>(arena, Forward<Args>(args)...);
}

template<typename T>
inline typename EnableIf<IsUnboundedArray<T>::value, GlobalUniquePtr<T>>::type MakeGlobalUnique(NWB::Core::Alloc::GlobalArena& arena, usize n)noexcept(sizeof(RemoveExtent_T<T>) == 1u && ArenaObjectDetail::IsNothrowArenaArrayConstruction<RemoveExtent_T<T>>()){
    return ::MakeArenaUnique<T>(arena, n);
}
template<typename T, typename... Args>
typename EnableIf<IsBoundedArray<T>::value>::type MakeGlobalUnique(Args&&...) = delete;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

