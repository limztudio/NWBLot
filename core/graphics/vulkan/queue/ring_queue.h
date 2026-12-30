// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/graphics/vulkan/module.h>

#include <global/containers.h>
#include <global/exception.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T, usize InitialCapacity = 8u>
class RingQueue final : NoCopy{
    static_assert(InitialCapacity != 0u && (InitialCapacity & (InitialCapacity - 1u)) == 0u, "RingQueue initial capacity must be a power of two");


public:
    explicit RingQueue(Alloc::GlobalArena& arena)noexcept
        : m_storage(arena)
        , m_arena(arena)
    {}


public:
    [[nodiscard]] const T& operator[](const usize index)const noexcept{
        FOUNDATION_ASSERT(index < m_count);
        return m_storage[(m_head + index) & m_mask];
    }
    [[nodiscard]] T& operator[](const usize index)noexcept{
        FOUNDATION_ASSERT(index < m_count);
        return m_storage[(m_head + index) & m_mask];
    }


public:
    [[nodiscard]] b8 empty()const noexcept{ return m_count == 0u; }
    [[nodiscard]] usize size()const noexcept{ return m_count; }
    [[nodiscard]] const T& front()const noexcept{
        FOUNDATION_ASSERT(m_count != 0u);
        return m_storage[m_head];
    }
    [[nodiscard]] T& front()noexcept{
        FOUNDATION_ASSERT(m_count != 0u);
        return m_storage[m_head];
    }
    [[nodiscard]] const T& back()const noexcept{
        FOUNDATION_ASSERT(m_count != 0u);
        return m_storage[(m_head + m_count - 1u) & m_mask];
    }
    [[nodiscard]] T& back()noexcept{
        FOUNDATION_ASSERT(m_count != 0u);
        return m_storage[(m_head + m_count - 1u) & m_mask];
    }

    void reserve(const usize requiredCapacity){
        if(requiredCapacity <= m_storage.size())
            return;
        usize nextCapacity = m_storage.empty() ? InitialCapacity : m_storage.size();
        while(nextCapacity < requiredCapacity){
            if(nextCapacity > Limit<usize>::s_Max / 2u)
                throw AllocationSizeException{};
            nextCapacity *= 2u;
        }
        Vector<T, Alloc::GlobalArena> nextStorage(m_arena);
        nextStorage.resize(nextCapacity);
        for(usize i = 0u; i < m_count; ++i)
            nextStorage[i] = Move(m_storage[(m_head + i) & m_mask]);
        m_storage.swap(nextStorage);
        m_head = 0u;
        m_mask = nextCapacity - 1u;
    }

    void pushBack(const T& value){
        if(m_count == m_storage.size())
            reserve(m_count + 1u);
        pushBackReserved(value);
    }
    void pushBack(T&& value){
        if(m_count == m_storage.size())
            reserve(m_count + 1u);
        pushBackReserved(Move(value));
    }
    void pushBackReserved(const T& value)noexcept{
        FOUNDATION_ASSERT(m_count < m_storage.size());
        m_storage[(m_head + m_count) & m_mask] = value;
        ++m_count;
    }
    void pushBackReserved(T&& value)noexcept{
        FOUNDATION_ASSERT(m_count < m_storage.size());
        m_storage[(m_head + m_count) & m_mask] = Move(value);
        ++m_count;
    }
    void popFront()noexcept{
        FOUNDATION_ASSERT(m_count != 0u);
        m_storage[m_head] = T{};
        m_head = (m_head + 1u) & m_mask;
        --m_count;
        if(m_count == 0u)
            m_head = 0u;
    }
    void popBack()noexcept{
        FOUNDATION_ASSERT(m_count != 0u);
        --m_count;
        m_storage[(m_head + m_count) & m_mask] = T{};
        if(m_count == 0u)
            m_head = 0u;
    }
    void clear()noexcept{
        for(usize i = 0u; i < m_count; ++i)
            m_storage[(m_head + i) & m_mask] = T{};
        m_head = 0u;
        m_count = 0u;
    }


private:
    Vector<T, Alloc::GlobalArena> m_storage;
    Alloc::GlobalArena& m_arena;
    usize m_head = 0u;
    usize m_count = 0u;
    usize m_mask = 0u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_VULKAN_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

