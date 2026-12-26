// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "entity_id.h"
#include "type_id.h"

#include <core/alloc/scratch.h>

#include <global/expected.h>
#include <global/name.h>
#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#define NWB_DEFINE_COMPONENT_TYPE(componentTypeLiteral) \
    static constexpr ::AStringView s_ComponentTypeText = componentTypeLiteral; \
    inline static constexpr ::Name s_ComponentTypeName = ::Name(componentTypeLiteral); \
    [[nodiscard]] static constexpr const ::Name& ComponentTypeName()noexcept{ \
        return s_ComponentTypeName; \
    }

#define NWB_DEFINE_MULTI_COMPONENT_TYPE(componentTypeLiteral) \
    NWB_DEFINE_COMPONENT_TYPE(componentTypeLiteral) \
    static constexpr ::b8 s_AllowMultipleComponents = true;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ComponentInstanceId{
    u32 slotIndex = Limit<u32>::s_Max;
    u32 generation = 0u;


public:
    [[nodiscard]] inline constexpr b8 valid()const noexcept{
        return generation != 0u && slotIndex != Limit<u32>::s_Max;
    }

    inline constexpr b8 operator==(const ComponentInstanceId& other)const noexcept = default;
    inline constexpr auto operator<=>(const ComponentInstanceId& other)const noexcept = default;
};

inline constexpr ComponentInstanceId s_InvalidComponentInstanceId{};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ECSDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ViewTupleAccess;

inline constexpr u32 s_InvalidDenseIndex = s_EntityIndexMask;

template<typename T>
concept HasMultiComponentFlag = requires{
    T::s_AllowMultipleComponents;
} && IsConvertible_V<decltype(T::s_AllowMultipleComponents), b8>;

template<typename T>
inline constexpr b8 s_IsMultiComponent = false;

template<typename T>
requires HasMultiComponentFlag<T>
inline constexpr b8 s_IsMultiComponent<T> = static_cast<b8>(T::s_AllowMultipleComponents);

template<typename T>
concept HasComponentRemovingHook = requires(T& component, World& world, EntityID entityId, ComponentInstanceId instanceId){
    component.onComponentRemoving(world, entityId, instanceId);
};

[[nodiscard]] FOUNDATION_INLINE constexpr u32 PackSparseEntry(const EntityID entityId, const u32 denseIndex)noexcept{
    return (entityId.id & ~s_EntityIndexMask) | (denseIndex & s_EntityIndexMask);
}

[[nodiscard]] FOUNDATION_INLINE u32 FindPackedSparseDenseIndex(const u32* const sparseData, const usize sparseSize, const EntityID entityId)noexcept{
    const u32 index = entityId.index();
    if(index >= sparseSize)
        return s_InvalidDenseIndex;

    const u32 packed = sparseData[index];
    const u32 denseIndex = packed & s_EntityIndexMask;
    if(denseIndex == s_InvalidDenseIndex || ((packed ^ entityId.id) >> s_EntityIndexBits) != 0u)
        return s_InvalidDenseIndex;

    return denseIndex;
}

struct SparsePoolView{
    const u32* sparseData = nullptr;
    usize sparseSize = 0u;


    [[nodiscard]] FOUNDATION_INLINE u32 findDenseIndex(const EntityID entityId)const noexcept{
        return FindPackedSparseDenseIndex(sparseData, sparseSize, entityId);
    }

    [[nodiscard]] FOUNDATION_INLINE u32 denseIndexUnchecked(const usize entityIndex)const noexcept{
        FOUNDATION_ASSERT(entityIndex < sparseSize);
        const u32 denseIndex = sparseData[entityIndex] & s_EntityIndexMask;
        FOUNDATION_ASSERT(denseIndex != s_InvalidDenseIndex);
        return denseIndex;
    }
};

template<typename T>
struct PoolSlice{
    const u32* sparseData = nullptr;
    usize sparseSize = 0u;
    T* components = nullptr;


    [[nodiscard]] FOUNDATION_INLINE u32 findDenseIndex(const EntityID entityId)const noexcept{
        return FindPackedSparseDenseIndex(sparseData, sparseSize, entityId);
    }

    [[nodiscard]] FOUNDATION_INLINE u32 denseIndexUnchecked(const usize entityIndex)const noexcept{
        FOUNDATION_ASSERT(entityIndex < sparseSize);
        const u32 denseIndex = sparseData[entityIndex] & s_EntityIndexMask;
        FOUNDATION_ASSERT(denseIndex != s_InvalidDenseIndex);
        return denseIndex;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class IComponentPool{
public:
    virtual ~IComponentPool()noexcept = default;


public:
    [[nodiscard]] virtual b8 allowsMultiple()const noexcept{ return false; }
    virtual void notifyRemoving([[maybe_unused]] World& world, [[maybe_unused]] EntityID entityId){}
    virtual void notifyClearing([[maybe_unused]] World& world){}
    virtual b8 has(EntityID entityId)const = 0;
    virtual b8 remove(EntityID entityId) = 0;
    virtual void clear() = 0;
    virtual usize size()const = 0;
    virtual u64 mutationVersion()const = 0;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename T>
class ComponentPool;

template<typename T>
requires (!ECSDetail::s_IsMultiComponent<T>)
class ComponentPool<T> final : public IComponentPool{
    friend class World;
    friend struct ECSDetail::ViewTupleAccess;


public:
    using ComponentType = T;

    explicit ComponentPool(Alloc::GlobalArena& arena)noexcept
        : m_sparse(arena)
        , m_dense(arena)
        , m_components(arena)
        , m_mutationVersion(0u)
    {}


public:
    template<typename... Args>
    T& add(EntityID entityId, Args&&... args){
        const u32 existingDenseIndex = findDenseIndexRaw(entityId);
        if(existingDenseIndex != ECSDetail::s_InvalidDenseIndex)
            return m_components[existingDenseIndex];

        return addUnchecked(entityId, Forward<Args>(args)...);
    }

    inline T& get(EntityID entityId)noexcept{
        return m_components[requireDenseIndex(entityId)];
    }

    inline const T& get(EntityID entityId)const noexcept{
        return m_components[requireDenseIndex(entityId)];
    }

    inline T* tryGet(EntityID entityId)noexcept{
        const u32 denseIndex = findDenseIndexRaw(entityId);
        if(denseIndex == ECSDetail::s_InvalidDenseIndex)
            return nullptr;
        return AddressOf(m_components[denseIndex]);
    }

    inline const T* tryGet(EntityID entityId)const noexcept{
        const u32 denseIndex = findDenseIndexRaw(entityId);
        if(denseIndex == ECSDetail::s_InvalidDenseIndex)
            return nullptr;
        return AddressOf(m_components[denseIndex]);
    }

    virtual void notifyRemoving([[maybe_unused]] World& world, [[maybe_unused]] EntityID entityId)override{
        if constexpr(ECSDetail::HasComponentRemovingHook<T>){
            if(T* component = tryGet(entityId))
                component->onComponentRemoving(world, entityId, s_InvalidComponentInstanceId);
        }
    }

    virtual void notifyClearing([[maybe_unused]] World& world)override{
        if constexpr(ECSDetail::HasComponentRemovingHook<T>){
            Alloc::ScratchArena scratch;
            Vector<EntityID, Alloc::ScratchArena> snapshot(scratch);
            snapshot.reserve(m_dense.size());
            for(const EntityID entityId : m_dense)
                snapshot.push_back(entityId);
            for(const EntityID entityId : snapshot){
                if(T* component = tryGet(entityId))
                    component->onComponentRemoving(world, entityId, s_InvalidComponentInstanceId);
            }
        }
    }

    inline virtual b8 has(EntityID entityId)const noexcept override{
        return findDenseIndexRaw(entityId) != ECSDetail::s_InvalidDenseIndex;
    }

    virtual b8 remove(EntityID entityId)noexcept(noexcept(DeclVal<T&>() = DeclVal<T&&>()))override{
        const u32 denseIndex = findDenseIndexRaw(entityId);
        if(denseIndex == ECSDetail::s_InvalidDenseIndex)
            return false;

        const u32 index = entityId.index();
        const u32 lastDense = static_cast<u32>(m_dense.size()) - 1;

        if(denseIndex != lastDense){
            const EntityID lastEntityId = m_dense[lastDense];
            m_components[denseIndex] = Move(m_components[lastDense]);
            m_dense[denseIndex] = lastEntityId;
            m_sparse[lastEntityId.index()] = ECSDetail::PackSparseEntry(lastEntityId, denseIndex);
        }

        m_dense.pop_back();
        m_components.pop_back();
        m_sparse[index] = ~0u;
        ++m_mutationVersion;
        return true;
    }

    inline virtual void clear()noexcept override{
        if(!m_dense.empty())
            ++m_mutationVersion;
        m_sparse.clear();
        m_dense.clear();
        m_components.clear();
    }

    inline virtual usize size()const noexcept override{ return m_dense.size(); }

    inline virtual u64 mutationVersion()const noexcept override{ return m_mutationVersion; }


private:
    template<typename... Args>
    T& addUnchecked(EntityID entityId, Args&&... args){
        FOUNDATION_ASSERT(findDenseIndexRaw(entityId) == ECSDetail::s_InvalidDenseIndex);

        const u32 index = entityId.index();
        if(index >= static_cast<u32>(m_sparse.size()))
            m_sparse.resize(static_cast<usize>(index) + 1, ~0u);

        const u32 denseIndex = static_cast<u32>(m_dense.size());
        FOUNDATION_ASSERT(denseIndex < ECSDetail::s_EntityIndexMask);
        m_dense.push_back(entityId);
        ScopeExit rollbackDense([this]()noexcept{ m_dense.pop_back(); });
        m_components.emplace_back(Forward<Args>(args)...);
        m_sparse[index] = ECSDetail::PackSparseEntry(entityId, denseIndex);
        ++m_mutationVersion;
        rollbackDense.release();

        return m_components[denseIndex];
    }

    [[nodiscard]] FOUNDATION_INLINE u32 findDenseIndexRaw(EntityID entityId)const noexcept{
        return ECSDetail::FindPackedSparseDenseIndex(m_sparse.data(), m_sparse.size(), entityId);
    }

    [[nodiscard]] inline u32 requireDenseIndex(EntityID entityId)const noexcept{
        const u32 index = entityId.index();
        FOUNDATION_ASSERT(index < static_cast<u32>(m_sparse.size()));

        const u32 packed = m_sparse[index];
        const u32 denseIndex = packed & ECSDetail::s_EntityIndexMask;
        FOUNDATION_ASSERT(denseIndex != ECSDetail::s_InvalidDenseIndex);
        FOUNDATION_ASSERT(((packed ^ entityId.id) >> ECSDetail::s_EntityIndexBits) == 0u);
        FOUNDATION_ASSERT(denseIndex < static_cast<u32>(m_dense.size()));
        FOUNDATION_ASSERT(m_dense[denseIndex] == entityId);
        return denseIndex;
    }


private:
    Vector<u32, Alloc::GlobalArena> m_sparse;
    Vector<EntityID, Alloc::GlobalArena> m_dense;
    Vector<T, Alloc::GlobalArena> m_components;
    u64 m_mutationVersion;
};


template<typename T>
requires (ECSDetail::s_IsMultiComponent<T>)
class ComponentPool<T> final : public IComponentPool{
    friend class World;
    friend struct ECSDetail::ViewTupleAccess;


public:
    using ComponentType = T;


private:
    static constexpr u32 s_InvalidSlot = Limit<u32>::s_Max;

    struct HandleSlot{
        u32 denseIndex = ECSDetail::s_InvalidDenseIndex;
        u32 generation = 1u;
        u32 prevSlot = s_InvalidSlot;
        u32 nextSlot = s_InvalidSlot;
        u32 nextFreeSlot = s_InvalidSlot;
        b8 alive = false;
    };

    struct EntityList{
        u32 headSlot = s_InvalidSlot;
        u32 tailSlot = s_InvalidSlot;
        u32 count = 0u;
        u32 entityGeneration = 0u;
    };


public:
    explicit ComponentPool(Alloc::GlobalArena& arena)noexcept
        : m_dense(arena)
        , m_components(arena)
        , m_denseToSlot(arena)
        , m_slots(arena)
        , m_entityLists(arena)
        , m_freeSlotHead(s_InvalidSlot)
        , m_mutationVersion(0u)
    {}


public:
    [[nodiscard]] virtual b8 allowsMultiple()const noexcept override{ return true; }

    template<typename... Args>
    Pair<ComponentInstanceId, T&> emplaceWithId(EntityID entityId, Args&&... args){
        const u32 entityIndex = entityId.index();
        if(entityIndex >= static_cast<u32>(m_entityLists.size()))
            m_entityLists.resize(static_cast<usize>(entityIndex) + 1u);

        EntityList& list = m_entityLists[entityIndex];
        if(list.entityGeneration != entityId.generation()){
            list.headSlot = s_InvalidSlot;
            list.tailSlot = s_InvalidSlot;
            list.count = 0u;
            list.entityGeneration = entityId.generation();
        }

        const b8 reusedSlot = (m_freeSlotHead != s_InvalidSlot);
        u32 slotIndex = s_InvalidSlot;
        if(reusedSlot){
            slotIndex = m_freeSlotHead;
        }
        else{
            slotIndex = static_cast<u32>(m_slots.size());
            FOUNDATION_ASSERT(slotIndex < s_InvalidSlot);
            m_slots.push_back(HandleSlot{});
        }
        ScopeExit rollbackSlotPush([this, reusedSlot]()noexcept{
            if(!reusedSlot)
                m_slots.pop_back();
        });

        const u32 denseIndex = static_cast<u32>(m_dense.size());
        FOUNDATION_ASSERT(denseIndex < ECSDetail::s_EntityIndexMask);
        m_dense.push_back(entityId);
        ScopeExit rollbackDense([this]()noexcept{ m_dense.pop_back(); });
        m_denseToSlot.push_back(slotIndex);
        ScopeExit rollbackDenseToSlot([this]()noexcept{ m_denseToSlot.pop_back(); });
        m_components.emplace_back(Forward<Args>(args)...);

        if(reusedSlot)
            m_freeSlotHead = m_slots[slotIndex].nextFreeSlot;

        HandleSlot& slot = m_slots[slotIndex];
        slot.denseIndex = denseIndex;
        slot.prevSlot = list.tailSlot;
        slot.nextSlot = s_InvalidSlot;
        slot.nextFreeSlot = s_InvalidSlot;
        slot.alive = true;

        if(list.tailSlot != s_InvalidSlot)
            m_slots[list.tailSlot].nextSlot = slotIndex;
        else
            list.headSlot = slotIndex;
        list.tailSlot = slotIndex;
        ++list.count;
        ++m_mutationVersion;

        rollbackDenseToSlot.release();
        rollbackDense.release();
        rollbackSlotPush.release();

        return Pair<ComponentInstanceId, T&>(ComponentInstanceId{ slotIndex, slot.generation }, m_components[denseIndex]);
    }

    template<typename... Args>
    T& add(EntityID entityId, Args&&... args){
        return emplaceWithId(entityId, Forward<Args>(args)...).second();
    }

    [[nodiscard]] inline virtual b8 has(EntityID entityId)const noexcept override{
        return count(entityId) != 0u;
    }

    [[nodiscard]] inline usize count(EntityID entityId)const noexcept{
        const EntityList* const list = findEntityList(entityId);
        return list ? static_cast<usize>(list->count) : 0u;
    }

    [[nodiscard]] inline ComponentInstanceId instanceIdAt(EntityID entityId, usize index)const noexcept{
        const u32 slotIndex = findSlotAt(entityId, index);
        if(slotIndex == s_InvalidSlot)
            return s_InvalidComponentInstanceId;
        return ComponentInstanceId{ slotIndex, m_slots[slotIndex].generation };
    }

    [[nodiscard]] inline ComponentInstanceId instanceIdAtDense(usize denseIndex)const noexcept{
        if(denseIndex >= m_denseToSlot.size())
            return s_InvalidComponentInstanceId;
        const u32 slotIndex = m_denseToSlot[denseIndex];
        return ComponentInstanceId{ slotIndex, m_slots[slotIndex].generation };
    }

    [[nodiscard]] inline EntityID entityOf(ComponentInstanceId id)const noexcept{
        const HandleSlot* const slot = findLiveSlot(id);
        if(!slot)
            return s_InvalidEntityId;
        return m_dense[slot->denseIndex];
    }

    [[nodiscard]] inline T* tryGetById(ComponentInstanceId id)noexcept{
        const HandleSlot* const slot = findLiveSlot(id);
        if(!slot)
            return nullptr;
        return AddressOf(m_components[slot->denseIndex]);
    }

    [[nodiscard]] inline const T* tryGetById(ComponentInstanceId id)const noexcept{
        const HandleSlot* const slot = findLiveSlot(id);
        if(!slot)
            return nullptr;
        return AddressOf(m_components[slot->denseIndex]);
    }

    [[nodiscard]] inline T& getById(ComponentInstanceId id)noexcept{
        T* const component = tryGetById(id);
        FOUNDATION_ASSERT(component != nullptr);
        return *component;
    }

    [[nodiscard]] inline const T& getById(ComponentInstanceId id)const noexcept{
        const T* const component = tryGetById(id);
        FOUNDATION_ASSERT(component != nullptr);
        return *component;
    }

    [[nodiscard]] inline T* tryGetAt(EntityID entityId, usize index)noexcept{
        const u32 slotIndex = findSlotAt(entityId, index);
        if(slotIndex == s_InvalidSlot)
            return nullptr;
        return AddressOf(m_components[m_slots[slotIndex].denseIndex]);
    }

    [[nodiscard]] inline const T* tryGetAt(EntityID entityId, usize index)const noexcept{
        const u32 slotIndex = findSlotAt(entityId, index);
        if(slotIndex == s_InvalidSlot)
            return nullptr;
        return AddressOf(m_components[m_slots[slotIndex].denseIndex]);
    }

    [[nodiscard]] inline T& get(EntityID entityId)noexcept{
        T* const component = tryGet(entityId);
        FOUNDATION_ASSERT(component != nullptr);
        return *component;
    }

    [[nodiscard]] inline const T& get(EntityID entityId)const noexcept{
        const T* const component = tryGet(entityId);
        FOUNDATION_ASSERT(component != nullptr);
        return *component;
    }

    [[nodiscard]] inline T* tryGet(EntityID entityId)noexcept{
        const EntityList* const list = findEntityList(entityId);
        if(!list || list->headSlot == s_InvalidSlot)
            return nullptr;
        return AddressOf(m_components[m_slots[list->headSlot].denseIndex]);
    }

    [[nodiscard]] inline const T* tryGet(EntityID entityId)const noexcept{
        const EntityList* const list = findEntityList(entityId);
        if(!list || list->headSlot == s_InvalidSlot)
            return nullptr;
        return AddressOf(m_components[m_slots[list->headSlot].denseIndex]);
    }

    b8 removeById(ComponentInstanceId id, b8& outEntityNowEmpty)noexcept(noexcept(DeclVal<T&>() = DeclVal<T&&>())){
        outEntityNowEmpty = false;
        HandleSlot* const slot = findLiveSlot(id);
        if(!slot)
            return false;

        const u32 denseIndex = slot->denseIndex;
        const EntityID ownerEntity = m_dense[denseIndex];
        const u32 prevSlot = slot->prevSlot;
        const u32 nextSlot = slot->nextSlot;

        EntityList& list = m_entityLists[ownerEntity.index()];
        if(prevSlot != s_InvalidSlot)
            m_slots[prevSlot].nextSlot = nextSlot;
        else
            list.headSlot = nextSlot;

        if(nextSlot != s_InvalidSlot)
            m_slots[nextSlot].prevSlot = prevSlot;
        else
            list.tailSlot = prevSlot;

        FOUNDATION_ASSERT(list.count > 0u);
        --list.count;
        outEntityNowEmpty = (list.count == 0u);

        const u32 lastDense = static_cast<u32>(m_dense.size()) - 1u;
        if(denseIndex != lastDense){
            const u32 movedSlotIndex = m_denseToSlot[lastDense];
            m_components[denseIndex] = Move(m_components[lastDense]);
            m_dense[denseIndex] = m_dense[lastDense];
            m_denseToSlot[denseIndex] = movedSlotIndex;
            m_slots[movedSlotIndex].denseIndex = denseIndex;
        }

        m_dense.pop_back();
        m_denseToSlot.pop_back();
        m_components.pop_back();

        slot->denseIndex = ECSDetail::s_InvalidDenseIndex;
        slot->prevSlot = s_InvalidSlot;
        slot->nextSlot = s_InvalidSlot;
        slot->alive = false;
        u32 nextGen = slot->generation + 1u;
        if(nextGen == 0u)
            nextGen = 1u;
        slot->generation = nextGen;
        slot->nextFreeSlot = m_freeSlotHead;
        m_freeSlotHead = id.slotIndex;

        ++m_mutationVersion;
        return true;
    }

    virtual void notifyRemoving([[maybe_unused]] World& world, [[maybe_unused]] EntityID entityId)override{
        if constexpr(ECSDetail::HasComponentRemovingHook<T>){
            const EntityList* const list = findEntityList(entityId);
            if(!list || list->count == 0u)
                return;

            Alloc::ScratchArena scratch;
            Vector<ComponentInstanceId, Alloc::ScratchArena> snapshot(scratch);
            snapshot.reserve(list->count);
            for(u32 slotIndex = list->headSlot; slotIndex != s_InvalidSlot; slotIndex = m_slots[slotIndex].nextSlot)
                snapshot.push_back(ComponentInstanceId{ slotIndex, m_slots[slotIndex].generation });

            for(const ComponentInstanceId id : snapshot){
                if(entityOf(id) == entityId){
                    if(T* component = tryGetById(id))
                        component->onComponentRemoving(world, entityId, id);
                }
            }
        }
    }

    virtual void notifyClearing([[maybe_unused]] World& world)override{
        if constexpr(ECSDetail::HasComponentRemovingHook<T>){
            Alloc::ScratchArena scratch;
            struct InstanceRef{
                EntityID entityId;
                ComponentInstanceId instanceId;
            };
            Vector<InstanceRef, Alloc::ScratchArena> snapshot(scratch);
            snapshot.reserve(m_dense.size());
            for(usize denseIndex = 0u; denseIndex < m_dense.size(); ++denseIndex){
                const u32 slotIndex = m_denseToSlot[denseIndex];
                snapshot.push_back(InstanceRef{ m_dense[denseIndex], ComponentInstanceId{ slotIndex, m_slots[slotIndex].generation } });
            }

            for(const InstanceRef& ref : snapshot){
                if(entityOf(ref.instanceId) == ref.entityId){
                    if(T* component = tryGetById(ref.instanceId))
                        component->onComponentRemoving(world, ref.entityId, ref.instanceId);
                }
            }
        }
    }

    virtual b8 remove(EntityID entityId)noexcept(noexcept(DeclVal<T&>() = DeclVal<T&&>()))override{
        b8 removedAny = false;
        while(true){
            const EntityList* const list = findEntityList(entityId);
            if(!list || list->headSlot == s_InvalidSlot)
                break;
            const u32 slotIndex = list->headSlot;
            const ComponentInstanceId id{ slotIndex, m_slots[slotIndex].generation };
            b8 entityNowEmpty = false;
            if(!removeById(id, entityNowEmpty))
                break;
            removedAny = true;
            if(entityNowEmpty)
                break;
        }
        return removedAny;
    }

    template<typename Func>
    void forEachForEntity(EntityID entityId, Func&& func){
        const EntityList* const list = findEntityList(entityId);
        if(!list)
            return;
        u32 slotIndex = list->headSlot;
        while(slotIndex != s_InvalidSlot){
            const HandleSlot& slot = m_slots[slotIndex];
            const u32 nextSlot = slot.nextSlot;
            const ComponentInstanceId id{ slotIndex, slot.generation };
            func(id, m_components[slot.denseIndex]);
            slotIndex = nextSlot;
        }
    }

    template<typename Func>
    void forEachForEntity(EntityID entityId, Func&& func)const{
        const EntityList* const list = findEntityList(entityId);
        if(!list)
            return;
        u32 slotIndex = list->headSlot;
        while(slotIndex != s_InvalidSlot){
            const HandleSlot& slot = m_slots[slotIndex];
            const u32 nextSlot = slot.nextSlot;
            const ComponentInstanceId id{ slotIndex, slot.generation };
            func(id, m_components[slot.denseIndex]);
            slotIndex = nextSlot;
        }
    }

    inline virtual void clear()noexcept override{
        if(!m_dense.empty())
            ++m_mutationVersion;
        m_dense.clear();
        m_components.clear();
        m_denseToSlot.clear();
        m_slots.clear();
        m_entityLists.clear();
        m_freeSlotHead = s_InvalidSlot;
    }

    [[nodiscard]] Span<const EntityID> entities()const noexcept{ return m_dense; }
    [[nodiscard]] T* data()noexcept{ return m_components.data(); }
    [[nodiscard]] const T* data()const noexcept{ return m_components.data(); }
    inline virtual usize size()const noexcept override{ return m_dense.size(); }
    inline virtual u64 mutationVersion()const noexcept override{ return m_mutationVersion; }


private:
    template<typename... Args>
    T& addUnchecked(EntityID entityId, Args&&... args){
        return emplaceWithId(entityId, Forward<Args>(args)...).second();
    }

    [[nodiscard]] inline const EntityList* findEntityList(EntityID entityId)const noexcept{
        const u32 entityIndex = entityId.index();
        if(entityIndex >= static_cast<u32>(m_entityLists.size()))
            return nullptr;
        const EntityList& list = m_entityLists[entityIndex];
        if(list.entityGeneration != entityId.generation() || list.count == 0u)
            return nullptr;
        return AddressOf(list);
    }

    [[nodiscard]] inline u32 findSlotAt(EntityID entityId, usize index)const noexcept{
        const EntityList* const list = findEntityList(entityId);
        if(!list || index >= static_cast<usize>(list->count))
            return s_InvalidSlot;
        u32 slotIndex = list->headSlot;
        for(usize step = 0u; step < index; ++step){
            FOUNDATION_ASSERT(slotIndex != s_InvalidSlot);
            slotIndex = m_slots[slotIndex].nextSlot;
        }
        return slotIndex;
    }

    [[nodiscard]] inline HandleSlot* findLiveSlot(ComponentInstanceId id)noexcept{
        if(!id.valid() || id.slotIndex >= static_cast<u32>(m_slots.size()))
            return nullptr;
        HandleSlot& slot = m_slots[id.slotIndex];
        if(!slot.alive || slot.generation != id.generation)
            return nullptr;
        return AddressOf(slot);
    }

    [[nodiscard]] inline const HandleSlot* findLiveSlot(ComponentInstanceId id)const noexcept{
        if(!id.valid() || id.slotIndex >= static_cast<u32>(m_slots.size()))
            return nullptr;
        const HandleSlot& slot = m_slots[id.slotIndex];
        if(!slot.alive || slot.generation != id.generation)
            return nullptr;
        return AddressOf(slot);
    }


private:
    Vector<EntityID, Alloc::GlobalArena> m_dense;
    Vector<T, Alloc::GlobalArena> m_components;
    Vector<u32, Alloc::GlobalArena> m_denseToSlot;
    Vector<HandleSlot, Alloc::GlobalArena> m_slots;
    Vector<EntityList, Alloc::GlobalArena> m_entityLists;
    u32 m_freeSlotHead;
    u64 m_mutationVersion;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace std{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<>
struct hash<NWB::Core::ECS::ComponentInstanceId>{
    usize operator()(const NWB::Core::ECS::ComponentInstanceId& id)const noexcept{
        const u64 packed = (static_cast<u64>(id.generation) << 32u) | static_cast<u64>(id.slotIndex);
        return hash<u64>{}(packed);
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

