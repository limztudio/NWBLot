// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ECSDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u32 s_EntityIndexBits = 22;
inline constexpr u32 s_EntityGenerationBits = 10;
inline constexpr u32 s_EntityIndexMask = (1u << s_EntityIndexBits) - 1u;
inline constexpr u32 s_EntityGenerationMask = (1u << s_EntityGenerationBits) - 1u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class World;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct EntityID{
    u32 id;


public:
    inline constexpr EntityID()noexcept
        : id(~0u)
    {}
    inline constexpr explicit EntityID(u32 idValue)noexcept
        : id(idValue)
    {}
    inline constexpr EntityID(u32 index, u32 generation)noexcept
        : id(((generation & ECSDetail::s_EntityGenerationMask) << ECSDetail::s_EntityIndexBits) | (index & ECSDetail::s_EntityIndexMask))
    {}


public:
    inline constexpr u32 index()const noexcept{ return id & ECSDetail::s_EntityIndexMask; }

    inline constexpr u32 generation()const noexcept{ return (id >> ECSDetail::s_EntityIndexBits) & ECSDetail::s_EntityGenerationMask; }

    inline constexpr b8 valid()const noexcept{ return index() != ECSDetail::s_EntityIndexMask; }
};
inline constexpr b8 operator==(const EntityID& lhs, const EntityID& rhs)noexcept{ return lhs.id == rhs.id; }

inline constexpr b8 operator!=(const EntityID& lhs, const EntityID& rhs)noexcept{ return lhs.id != rhs.id; }

inline constexpr b8 operator<(const EntityID& lhs, const EntityID& rhs)noexcept{ return lhs.id < rhs.id; }

inline constexpr EntityID s_InvalidEntityId = EntityID{};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class EntityManager{
    friend class World;


public:
    explicit EntityManager(Alloc::GlobalArena& arena)noexcept
        : m_generations(arena)
        , m_freeIndices(arena)
        , m_nextEntityIndex(0u)
        , m_aliveCount(0)
    {}


public:
    EntityID create();
    void destroy(EntityID entityId);
    [[nodiscard]] FOUNDATION_INLINE b8 alive(const EntityID entityId)const noexcept{
        const u32 index = entityId.index();
        if(index >= static_cast<u32>(m_generations.size()))
            return false;
        return static_cast<u32>(m_generations[index]) == entityId.generation();
    }
    usize count()const noexcept{ return m_aliveCount; }
    void clear()noexcept;


private:
    void destroyAlive(EntityID entityId);


private:
    Vector<u16, Alloc::GlobalArena> m_generations;
    Vector<u32, Alloc::GlobalArena> m_freeIndices;
    u32 m_nextEntityIndex;
    usize m_aliveCount;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace std{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<>
struct hash<NWB::Core::ECS::EntityID>{
    usize operator()(const NWB::Core::ECS::EntityID& e)const noexcept{
        return hash<u32>{}(e.id);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

