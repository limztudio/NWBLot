// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "world.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Entity{
    friend class World;


private:
    Entity(World& world, EntityID entityId)noexcept
        : m_world(world)
        , m_entity(entityId)
    {}


public:
    [[nodiscard]] EntityID id()const noexcept{ return m_entity; }

    [[nodiscard]] b8 alive()const noexcept{ return m_world.alive(m_entity); }

    void destroy(){ m_world.destroyEntity(m_entity); }


public:
    template<typename T, typename... Args>
    T& addComponent(Args&&... args){
        return m_world.addComponent<T>(m_entity, Forward<Args>(args)...);
    }

    template<typename T, typename... Args>
    requires (ECSDetail::s_IsMultiComponent<T>)
    ComponentInstanceId addComponentWithId(Args&&... args){
        return m_world.addComponentWithId<T>(m_entity, Forward<Args>(args)...);
    }

    template<typename T>
    requires (ECSDetail::s_IsMultiComponent<T>)
    [[nodiscard]] usize componentCount()const noexcept{
        return m_world.componentCount<T>(m_entity);
    }

    template<typename T>
    requires (ECSDetail::s_IsMultiComponent<T>)
    [[nodiscard]] ComponentInstanceId componentInstanceIdAt(usize index)const noexcept{
        return m_world.componentInstanceIdAt<T>(m_entity, index);
    }

    template<typename T>
    requires (ECSDetail::s_IsMultiComponent<T>)
    [[nodiscard]] Optional<NotNull<T*>> borrowComponentAt(usize index)noexcept{
        return m_world.borrowComponentAt<T>(m_entity, index);
    }

    template<typename T>
    requires (ECSDetail::s_IsMultiComponent<T>)
    [[nodiscard]] Optional<NotNull<const T*>> borrowComponentAt(usize index)const noexcept{
        return m_world.borrowComponentAt<T>(m_entity, index);
    }

    template<typename T>
    requires (ECSDetail::s_IsMultiComponent<T>)
    [[nodiscard]] Optional<NotNull<T*>> borrowComponentById(ComponentInstanceId id)noexcept{
        return m_world.borrowComponentById<T>(m_entity, id);
    }

    template<typename T>
    requires (ECSDetail::s_IsMultiComponent<T>)
    [[nodiscard]] Optional<NotNull<const T*>> borrowComponentById(ComponentInstanceId id)const noexcept{
        return m_world.borrowComponentById<T>(m_entity, id);
    }

    template<typename T>
    requires (ECSDetail::s_IsMultiComponent<T>)
    b8 removeComponentById(ComponentInstanceId id){
        return m_world.removeComponentById<T>(m_entity, id);
    }

    template<typename T, typename Func>
    requires (ECSDetail::s_IsMultiComponent<T>)
    void forEachComponent(Func&& func){
        m_world.forEachComponent<T>(m_entity, Forward<Func>(func));
    }

    template<typename T, typename Func>
    requires (ECSDetail::s_IsMultiComponent<T>)
    void forEachComponent(Func&& func)const{
        m_world.forEachComponent<T>(m_entity, Forward<Func>(func));
    }

    template<typename T>
    void removeComponent(){
        m_world.removeComponent<T>(m_entity);
    }

    template<typename T>
    T& getComponent()noexcept{
        return m_world.getComponent<T>(m_entity);
    }

    template<typename T>
    const T& getComponent()const noexcept{
        return m_world.getComponent<T>(m_entity);
    }

    template<typename T>
    b8 hasComponent()const noexcept{
        return m_world.hasComponent<T>(m_entity);
    }


private:
    World& m_world;
    EntityID m_entity;
};


inline Entity World::createEntity(){ return Entity(*this, m_entityManager.create()); }

inline Entity World::entity(const EntityID entityId)noexcept{ return Entity(*this, entityId); }


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

