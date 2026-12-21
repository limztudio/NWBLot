// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "logic.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Core{
    struct RuntimeContext;
};

namespace NWB::Core::Assets{
    class AssetManager;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ISubsystem;
interface ISceneContext;


template<typename T>
[[nodiscard]] inline Optional<NotNull<T*>> TryCastSubsystem(ISubsystem& subsystem)noexcept;

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> TryCastSubsystem(const ISubsystem& subsystem)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface ISceneContext{
public:
    virtual ~ISceneContext()noexcept = default;


public:
    [[nodiscard]] virtual Name scenePath()const noexcept = 0;
    [[nodiscard]] virtual Name findSceneAssetPath(const Name& nickname)const noexcept = 0;
    [[nodiscard]] virtual Span<const UniquePtr<ISubsystem>> loadedSubsystems()const noexcept = 0;
    [[nodiscard]] virtual b8 instantiateStartupEntities(World& world) = 0;
    virtual void destroyStartupEntities(World& world) = 0;
    [[nodiscard]] virtual Span<const EntityID> startupEntities()const noexcept = 0;
    [[nodiscard]] virtual EntityID findStartupEntityByName(const Name& name)const noexcept = 0;

    [[nodiscard]] const ISubsystem* findSubsystemRaw(const Name& typeName)const noexcept;
    [[nodiscard]] ISubsystem* findSubsystemRawMut(const Name& typeName)noexcept;
    [[nodiscard]] b8 hasSubsystemByName(const Name& typeName)const noexcept{
        return findSubsystemRaw(typeName) != nullptr;
    }

    template<typename T>
    [[nodiscard]] Optional<NotNull<const T*>> findSubsystem()const noexcept;

    template<typename T>
    [[nodiscard]] Optional<NotNull<T*>> findSubsystemMut()noexcept;

    template<typename T>
    [[nodiscard]] b8 hasSubsystem()const noexcept{
        return hasSubsystemByName(T::SubsystemTypeName());
    }
};


class SubsystemContext final : NoCopy{
public:
    SubsystemContext(
        World& world,
        Core::Assets::AssetManager& assetManager,
        const Name scenePath = s_NameNone,
        const Span<const UniquePtr<ISubsystem>> activeSubsystems = {},
        Core::RuntimeContext* const runtime = nullptr,
        ISceneContext* const scene = nullptr
    )noexcept
        : m_world(world)
        , m_assetManager(assetManager)
        , m_scenePath(scenePath)
        , m_activeSubsystems(activeSubsystems)
        , m_runtime(runtime)
        , m_scene(scene)
    {}

    SubsystemContext(
        World& world,
        Core::Assets::AssetManager& assetManager,
        const Name scenePath,
        const Span<const UniquePtr<ISubsystem>> activeSubsystems,
        Core::RuntimeContext& runtime,
        ISceneContext& scene
    )noexcept
        : SubsystemContext(world, assetManager, scenePath, activeSubsystems, &runtime, &scene)
    {}


public:
    [[nodiscard]] World& world()noexcept{ return m_world; }
    [[nodiscard]] const World& world()const noexcept{ return m_world; }
    [[nodiscard]] Core::Assets::AssetManager& assetManager()noexcept{ return m_assetManager; }
    [[nodiscard]] const Core::Assets::AssetManager& assetManager()const noexcept{ return m_assetManager; }
    [[nodiscard]] Name scenePath()const noexcept{ return m_scenePath; }

    [[nodiscard]] b8 hasRuntime()const noexcept{ return m_runtime != nullptr; }
    [[nodiscard]] Optional<NotNull<Core::RuntimeContext*>> runtime()noexcept{
        if(m_runtime)
            return MakeNotNull(m_runtime);
        return {};
    }
    [[nodiscard]] Optional<NotNull<const Core::RuntimeContext*>> runtime()const noexcept{
        if(m_runtime)
            return MakeNotNull(static_cast<const Core::RuntimeContext*>(m_runtime));
        return {};
    }

    [[nodiscard]] Optional<NotNull<ISceneContext*>> scene()noexcept{
        if(m_scene)
            return MakeNotNull(m_scene);
        return {};
    }
    [[nodiscard]] Optional<NotNull<const ISceneContext*>> scene()const noexcept{
        if(m_scene)
            return MakeNotNull(static_cast<const ISceneContext*>(m_scene));
        return {};
    }

    [[nodiscard]] f32 worldTickDelta()const noexcept{ return m_worldTickDelta; }
    void setWorldTickDelta(const f32 delta)noexcept{ m_worldTickDelta = delta; }
    [[nodiscard]] b8 skipWorldTick()const noexcept{ return m_skipWorldTick; }
    void setSkipWorldTick(const b8 skip)noexcept{ m_skipWorldTick = skip; }

    [[nodiscard]] const ISubsystem* findSubsystemRaw(const Name& typeName)const noexcept;
    [[nodiscard]] ISubsystem* findSubsystemRawMut(const Name& typeName)noexcept;

    [[nodiscard]] b8 hasSubsystemByName(const Name& typeName)const noexcept{
        return findSubsystemRaw(typeName) != nullptr;
    }

    template<typename T>
    [[nodiscard]] Optional<NotNull<const T*>> findSubsystem()const noexcept;

    template<typename T>
    [[nodiscard]] Optional<NotNull<T*>> findSubsystemMut()noexcept;

    template<typename T>
    [[nodiscard]] b8 hasSubsystem()const noexcept{
        return findSubsystem<T>().has_value();
    }


private:
    World& m_world;
    Core::Assets::AssetManager& m_assetManager;
    Name m_scenePath = s_NameNone;
    Span<const UniquePtr<ISubsystem>> m_activeSubsystems{};
    Core::RuntimeContext* m_runtime = nullptr;
    ISceneContext* m_scene = nullptr;
    f32 m_worldTickDelta = 0.0f;
    b8 m_skipWorldTick = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ISubsystem : NoCopy{
public:
    virtual ~ISubsystem()noexcept = default;


public:
    [[nodiscard]] virtual const Name& subsystemTypeName()const noexcept = 0;
    [[nodiscard]] virtual AStringView subsystemClassName()const noexcept = 0;
    [[nodiscard]] virtual Span<const Name> parentSubsystemTypeNames()const noexcept{ return {}; }

    [[nodiscard]] virtual b8 initialize([[maybe_unused]] SubsystemContext& context){ return true; }
    virtual void deinitialize([[maybe_unused]] SubsystemContext& context){}
    [[nodiscard]] virtual b8 onUpdate([[maybe_unused]] SubsystemContext& context, [[maybe_unused]] f32 delta){ return true; }
    [[nodiscard]] virtual b8 onPostUpdate([[maybe_unused]] SubsystemContext& context, [[maybe_unused]] f32 delta){ return true; }
    [[nodiscard]] virtual b8 hasUpdate()const noexcept{ return false; }
    [[nodiscard]] virtual b8 hasPostUpdate()const noexcept{ return false; }

    [[nodiscard]] virtual usize subsystemFieldCount()const noexcept{ return 0u; }
    [[nodiscard]] virtual LogicFieldDescriptor subsystemFieldDescriptor([[maybe_unused]] usize index)const noexcept{ return {}; }
    [[nodiscard]] virtual b8 readSubsystemField([[maybe_unused]] usize index, [[maybe_unused]] LogicFieldValue& outValue)const{ return false; }
    [[nodiscard]] virtual b8 writeSubsystemField([[maybe_unused]] usize index, [[maybe_unused]] const LogicFieldValue& value){ return false; }
    [[nodiscard]] virtual usize readSubsystemAssetRefListCount([[maybe_unused]] usize index)const noexcept{ return 0u; }
    [[nodiscard]] virtual Name readSubsystemAssetRefListItem([[maybe_unused]] usize index, [[maybe_unused]] usize elementIndex)const noexcept{ return s_NameNone; }
    [[nodiscard]] virtual b8 writeSubsystemAssetRefList([[maybe_unused]] usize index, [[maybe_unused]] Span<const Name> values){ return false; }

    [[nodiscard]] b8 findSubsystemFieldIndex(AStringView fieldName, usize& outIndex)const noexcept;
    [[nodiscard]] b8 readSubsystemFieldByName(AStringView fieldName, LogicFieldValue& outValue)const;
    [[nodiscard]] b8 writeSubsystemFieldByName(AStringView fieldName, const LogicFieldValue& value);
    [[nodiscard]] b8 writeSubsystemAssetRefListByName(AStringView fieldName, Span<const Name> values);
};


template<typename T>
[[nodiscard]] inline Optional<NotNull<T*>> TryCastSubsystem(ISubsystem& subsystem)noexcept{
    if(subsystem.subsystemTypeName() != T::SubsystemTypeName())
        return {};
    return MakeNotNull(static_cast<T*>(&subsystem));
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> TryCastSubsystem(const ISubsystem& subsystem)noexcept{
    if(subsystem.subsystemTypeName() != T::SubsystemTypeName())
        return {};
    return MakeNotNull(static_cast<const T*>(&subsystem));
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> ISceneContext::findSubsystem()const noexcept{
    const ISubsystem* const raw = findSubsystemRaw(T::SubsystemTypeName());
    if(!raw)
        return {};
    return TryCastSubsystem<T>(*raw);
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<T*>> ISceneContext::findSubsystemMut()noexcept{
    ISubsystem* const raw = findSubsystemRawMut(T::SubsystemTypeName());
    if(!raw)
        return {};
    return TryCastSubsystem<T>(*raw);
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> SubsystemContext::findSubsystem()const noexcept{
    const ISubsystem* const raw = findSubsystemRaw(T::SubsystemTypeName());
    if(!raw)
        return {};
    return TryCastSubsystem<T>(*raw);
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<T*>> SubsystemContext::findSubsystemMut()noexcept{
    ISubsystem* const raw = findSubsystemRawMut(T::SubsystemTypeName());
    if(!raw)
        return {};
    return TryCastSubsystem<T>(*raw);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using SubsystemFactoryFunction = UniquePtr<ISubsystem> (*)(::ArenaBase&);

struct SubsystemRegistrationInfo{
    Name typeName = s_NameNone;
    AStringView typeNameText{};
    AStringView className{};
};

class SubsystemAutoRegistrar final : NoCopy{
public:
    SubsystemAutoRegistrar(const Name& typeName, AStringView typeNameText, AStringView className, SubsystemFactoryFunction factory)noexcept;
};

class SubsystemRegistry final{
public:
    [[nodiscard]] static b8 Register(const Name& typeName, AStringView typeNameText, AStringView className, SubsystemFactoryFunction factory);
    [[nodiscard]] static UniquePtr<ISubsystem> Create(const Name& typeName, ::ArenaBase& arena);
    [[nodiscard]] static UniquePtr<ISubsystem> Create(const Name& typeName);
    [[nodiscard]] static b8 Contains(const Name& typeName)noexcept;
    [[nodiscard]] static usize RegisteredCount()noexcept;
    [[nodiscard]] static SubsystemRegistrationInfo RegisteredAt(usize index)noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
