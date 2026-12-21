// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "subsystem.h"

#include <core/common/log.h>
#include <global/algorithm.h>
#include <global/auto_registration.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_ecs_subsystem{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SubsystemRegistrationRecord{
    Name scriptPath = s_NameNone;
    AStringView scriptPathText{};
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

    [[nodiscard]] b8 registerRecord(const Name& scriptPath, const AStringView scriptPathText, const AStringView className, const SubsystemFactoryFunction factory){
        if(!scriptPath || scriptPathText.empty() || className.empty() || !factory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("SubsystemRegistry: invalid registration for script '{}'"), ConvertString(scriptPathText));
            return false;
        }

        ScopedLock lock(m_mutex);
        for(const SubsystemRegistrationRecord& existing : m_records){
            if(existing.scriptPath == scriptPath){
                if(existing.factory == factory && existing.className == className)
                    return true;
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("SubsystemRegistry: conflicting registration for script '{}' (existing '{}', incoming '{}')"),
                    ConvertString(scriptPathText),
                    ConvertString(existing.className),
                    ConvertString(className)
                );
                return false;
            }
        }

        m_records.push_back(SubsystemRegistrationRecord{ scriptPath, scriptPathText, className, factory });
        Sort(m_records.begin(), m_records.end(), [](const SubsystemRegistrationRecord& lhs, const SubsystemRegistrationRecord& rhs)noexcept{
            return lhs.scriptPathText < rhs.scriptPathText;
        });
        return true;
    }

    [[nodiscard]] Alloc::GlobalArena& instanceArena()noexcept{
        return m_instanceArena;
    }

    [[nodiscard]] SubsystemFactoryFunction findFactory(const Name& scriptPath)const noexcept{
        if(!scriptPath)
            return nullptr;
        NothrowScopedLock lock(m_mutex);
        for(const SubsystemRegistrationRecord& record : m_records){
            if(record.scriptPath == scriptPath)
                return record.factory;
        }
        return nullptr;
    }

    [[nodiscard]] b8 contains(const Name& scriptPath)const noexcept{
        return findFactory(scriptPath) != nullptr;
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
        return SubsystemRegistrationInfo{ record.scriptPath, record.scriptPathText, record.className };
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


const ISubsystem* SubsystemContext::findSubsystemRaw(const Name& scriptPath)const noexcept{
    if(!scriptPath)
        return nullptr;
    for(const UniquePtr<ISubsystem>& loaded : m_activeSubsystems){
        if(loaded && loaded->subsystemScriptPath() == scriptPath)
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


SubsystemAutoRegistrar::SubsystemAutoRegistrar(const Name& scriptPath, const AStringView scriptPathText, const AStringView className, const SubsystemFactoryFunction factory)noexcept{
    (void)SubsystemRegistry::Register(scriptPath, scriptPathText, className, factory);
}

b8 SubsystemRegistry::Register(const Name& scriptPath, const AStringView scriptPathText, const AStringView className, const SubsystemFactoryFunction factory){
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().registerRecord(scriptPath, scriptPathText, className, factory);
}

UniquePtr<ISubsystem> SubsystemRegistry::Create(const Name& scriptPath, ::ArenaBase& arena){
    const SubsystemFactoryFunction factory = __hidden_ecs_subsystem::GetSubsystemRegistryStore().findFactory(scriptPath);
    if(!factory)
        return {};
    return factory(arena);
}

UniquePtr<ISubsystem> SubsystemRegistry::Create(const Name& scriptPath){
    __hidden_ecs_subsystem::SubsystemRegistryStore& store = __hidden_ecs_subsystem::GetSubsystemRegistryStore();
    const SubsystemFactoryFunction factory = store.findFactory(scriptPath);
    if(!factory)
        return {};
    return factory(store.instanceArena());
}

b8 SubsystemRegistry::Contains(const Name& scriptPath)noexcept{
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().contains(scriptPath);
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
