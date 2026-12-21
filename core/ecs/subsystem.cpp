// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "subsystem.h"

#include <core/common/log.h>
#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_ecs_subsystem{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SubsystemRegistrationRecord{
    Name typeName = s_NameNone;
    AStringView typeNameText{};
    AStringView className{};
    SubsystemFactoryFunction factory = nullptr;
};

class SubsystemRegistryStore final : NoCopy{
public:
    SubsystemRegistryStore()noexcept
        : m_arena(Name("core/ecs/subsystem_registry"))
        , m_instanceArena(Name("core/ecs/subsystem_instances"))
        , m_records(m_arena)
    {}

    [[nodiscard]] b8 registerRecord(const Name& typeName, const AStringView typeNameText, const AStringView className, const SubsystemFactoryFunction factory){
        if(!typeName || typeNameText.empty() || className.empty() || !factory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("SubsystemRegistry: invalid registration for subsystem '{}'"), ConvertString(typeNameText));
            return false;
        }

        ScopedLock lock(m_mutex);
        for(const SubsystemRegistrationRecord& existing : m_records){
            if(existing.typeName == typeName){
                if(existing.factory == factory && existing.className == className)
                    return true;
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("SubsystemRegistry: conflicting registration for subsystem '{}' (existing '{}', incoming '{}')"),
                    ConvertString(typeNameText),
                    ConvertString(existing.className),
                    ConvertString(className)
                );
                return false;
            }
        }

        m_records.push_back(SubsystemRegistrationRecord{ typeName, typeNameText, className, factory });
        Sort(m_records.begin(), m_records.end(), [](const SubsystemRegistrationRecord& lhs, const SubsystemRegistrationRecord& rhs)noexcept{
            return lhs.typeNameText < rhs.typeNameText;
        });
        return true;
    }

    [[nodiscard]] Alloc::GlobalArena& instanceArena()noexcept{
        return m_instanceArena;
    }

    [[nodiscard]] SubsystemFactoryFunction findFactory(const Name& typeName)const noexcept{
        if(!typeName)
            return nullptr;
        NothrowScopedLock lock(m_mutex);
        for(const SubsystemRegistrationRecord& record : m_records){
            if(record.typeName == typeName)
                return record.factory;
        }
        return nullptr;
    }

    [[nodiscard]] b8 contains(const Name& typeName)const noexcept{
        return findFactory(typeName) != nullptr;
    }

    [[nodiscard]] usize count()const noexcept{
        NothrowScopedLock lock(m_mutex);
        return m_records.size();
    }

    [[nodiscard]] SubsystemRegistrationInfo at(const usize index)const noexcept{
        NothrowScopedLock lock(m_mutex);
        if(index >= m_records.size())
            return {};
        const SubsystemRegistrationRecord& record = m_records[index];
        return SubsystemRegistrationInfo{ record.typeName, record.typeNameText, record.className };
    }


private:
    mutable Futex m_mutex;
    Alloc::GlobalArena m_arena;
    Alloc::GlobalArena m_instanceArena;
    Vector<SubsystemRegistrationRecord, Alloc::GlobalArena> m_records;
};

[[nodiscard]] SubsystemRegistryStore& GetSubsystemRegistryStore()noexcept{
    static SubsystemRegistryStore s_Store;
    return s_Store;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


const ISubsystem* ISceneContext::findSubsystemRaw(const Name& typeName)const noexcept{
    if(!typeName)
        return nullptr;
    const Span<const UniquePtr<ISubsystem>> subs = loadedSubsystems();
    for(const UniquePtr<ISubsystem>& loaded : subs){
        if(loaded && loaded->subsystemTypeName() == typeName)
            return loaded.get();
    }
    return nullptr;
}

ISubsystem* ISceneContext::findSubsystemRawMut(const Name& typeName)noexcept{
    if(!typeName)
        return nullptr;
    const Span<const UniquePtr<ISubsystem>> subs = loadedSubsystems();
    for(const UniquePtr<ISubsystem>& loaded : subs){
        if(loaded && loaded->subsystemTypeName() == typeName)
            return loaded.get();
    }
    return nullptr;
}

const ISubsystem* SubsystemContext::findSubsystemRaw(const Name& typeName)const noexcept{
    if(!typeName)
        return nullptr;
    for(const UniquePtr<ISubsystem>& loaded : m_activeSubsystems){
        if(loaded && loaded->subsystemTypeName() == typeName)
            return loaded.get();
    }
    return nullptr;
}

ISubsystem* SubsystemContext::findSubsystemRawMut(const Name& typeName)noexcept{
    if(!typeName)
        return nullptr;
    for(const UniquePtr<ISubsystem>& loaded : m_activeSubsystems){
        if(loaded && loaded->subsystemTypeName() == typeName)
            return loaded.get();
    }
    return nullptr;
}


b8 ISubsystem::findSubsystemFieldIndex(const AStringView fieldName, usize& outIndex)const noexcept{
    const usize count = subsystemFieldCount();
    for(usize index = 0u; index < count; ++index){
        if(subsystemFieldDescriptor(index).name == fieldName){
            outIndex = index;
            return true;
        }
    }
    outIndex = count;
    return false;
}

b8 ISubsystem::readSubsystemFieldByName(const AStringView fieldName, LogicFieldValue& outValue)const{
    usize index = 0u;
    if(!findSubsystemFieldIndex(fieldName, index))
        return false;
    return readSubsystemField(index, outValue);
}

b8 ISubsystem::writeSubsystemFieldByName(const AStringView fieldName, const LogicFieldValue& value){
    usize index = 0u;
    if(!findSubsystemFieldIndex(fieldName, index))
        return false;
    return writeSubsystemField(index, value);
}

b8 ISubsystem::writeSubsystemAssetRefListByName(const AStringView fieldName, const Span<const Name> values){
    usize index = 0u;
    if(!findSubsystemFieldIndex(fieldName, index))
        return false;
    return writeSubsystemAssetRefList(index, values);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


SubsystemAutoRegistrar::SubsystemAutoRegistrar(const Name& typeName, const AStringView typeNameText, const AStringView className, const SubsystemFactoryFunction factory)noexcept{
    (void)SubsystemRegistry::Register(typeName, typeNameText, className, factory);
}

b8 SubsystemRegistry::Register(const Name& typeName, const AStringView typeNameText, const AStringView className, const SubsystemFactoryFunction factory){
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().registerRecord(typeName, typeNameText, className, factory);
}

UniquePtr<ISubsystem> SubsystemRegistry::Create(const Name& typeName, ::ArenaBase& arena){
    const SubsystemFactoryFunction factory = __hidden_ecs_subsystem::GetSubsystemRegistryStore().findFactory(typeName);
    if(!factory)
        return {};
    return factory(arena);
}

UniquePtr<ISubsystem> SubsystemRegistry::Create(const Name& typeName){
    __hidden_ecs_subsystem::SubsystemRegistryStore& store = __hidden_ecs_subsystem::GetSubsystemRegistryStore();
    const SubsystemFactoryFunction factory = store.findFactory(typeName);
    if(!factory)
        return {};
    return factory(store.instanceArena());
}

b8 SubsystemRegistry::Contains(const Name& typeName)noexcept{
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().contains(typeName);
}

usize SubsystemRegistry::RegisteredCount()noexcept{
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().count();
}

SubsystemRegistrationInfo SubsystemRegistry::RegisteredAt(const usize index)noexcept{
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().at(index);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
