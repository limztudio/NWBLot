// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "logic.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Core::Assets{
    class AssetManager;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ISubsystem;


template<typename T>
[[nodiscard]] inline Optional<NotNull<T*>> TryCastSubsystem(ISubsystem& subsystem)noexcept;

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> TryCastSubsystem(const ISubsystem& subsystem)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SubsystemContext final : NoCopy{
public:
    SubsystemContext(
        World& world,
        const Core::Assets::AssetManager& assetManager,
        const Name scenePath = s_NameNone,
        const Span<const UniquePtr<ISubsystem>> activeSubsystems = {}
    )noexcept
        : m_world(world)
        , m_assetManager(assetManager)
        , m_scenePath(scenePath)
        , m_activeSubsystems(activeSubsystems)
    {}


public:
    [[nodiscard]] World& world()noexcept{ return m_world; }
    [[nodiscard]] const World& world()const noexcept{ return m_world; }
    [[nodiscard]] const Core::Assets::AssetManager& assetManager()const noexcept{ return m_assetManager; }
    [[nodiscard]] Name scenePath()const noexcept{ return m_scenePath; }

    [[nodiscard]] const ISubsystem* findSubsystemRaw(const Name& scriptPath)const noexcept;

    template<typename T>
    [[nodiscard]] Optional<NotNull<const T*>> findSubsystem()const noexcept;

    template<typename T>
    [[nodiscard]] b8 hasSubsystem()const noexcept{
        return findSubsystem<T>().has_value();
    }


private:
    World& m_world;
    const Core::Assets::AssetManager& m_assetManager;
    Name m_scenePath = s_NameNone;
    Span<const UniquePtr<ISubsystem>> m_activeSubsystems{};
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ISubsystem : NoCopy{
public:
    virtual ~ISubsystem()noexcept = default;


public:
    [[nodiscard]] virtual const Name& subsystemScriptPath()const noexcept = 0;
    [[nodiscard]] virtual AStringView subsystemClassName()const noexcept = 0;
    [[nodiscard]] virtual Span<const Name> parentSubsystemPaths()const noexcept{ return {}; }

    [[nodiscard]] virtual b8 initialize([[maybe_unused]] SubsystemContext& context){ return true; }
    virtual void deinitialize([[maybe_unused]] SubsystemContext& context){}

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
    if(subsystem.subsystemScriptPath() != T::SubsystemScriptPath())
        return {};
    return MakeNotNull(static_cast<T*>(&subsystem));
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> TryCastSubsystem(const ISubsystem& subsystem)noexcept{
    if(subsystem.subsystemScriptPath() != T::SubsystemScriptPath())
        return {};
    return MakeNotNull(static_cast<const T*>(&subsystem));
}

template<typename T>
[[nodiscard]] inline Optional<NotNull<const T*>> SubsystemContext::findSubsystem()const noexcept{
    const ISubsystem* const raw = findSubsystemRaw(T::SubsystemScriptPath());
    if(!raw)
        return {};
    return TryCastSubsystem<T>(*raw);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using SubsystemFactoryFunction = UniquePtr<ISubsystem> (*)(::ArenaBase&);

struct SubsystemRegistrationInfo{
    Name scriptPath = s_NameNone;
    AStringView scriptPathText{};
    AStringView className{};
};

class SubsystemAutoRegistrar final : NoCopy{
public:
    SubsystemAutoRegistrar(const Name& scriptPath, AStringView scriptPathText, AStringView className, SubsystemFactoryFunction factory)noexcept;
};

class SubsystemRegistry final{
public:
    [[nodiscard]] static b8 Register(const Name& scriptPath, AStringView scriptPathText, AStringView className, SubsystemFactoryFunction factory);
    [[nodiscard]] static UniquePtr<ISubsystem> Create(const Name& scriptPath, ::ArenaBase& arena);
    [[nodiscard]] static UniquePtr<ISubsystem> Create(const Name& scriptPath);
    [[nodiscard]] static b8 Contains(const Name& scriptPath)noexcept;
    [[nodiscard]] static usize RegisteredCount()noexcept;
    [[nodiscard]] static SubsystemRegistrationInfo RegisteredAt(usize index)noexcept;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
