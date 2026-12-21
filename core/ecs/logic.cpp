// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "logic.h"

#include <core/common/log.h>
#include <global/algorithm.h>
#include <global/auto_registration.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_ecs_logic{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct LogicRegistrationRecord{
    Name scriptPath = s_NameNone;
    AStringView scriptPathText{};
    AStringView className{};
    LogicFactoryFunction factory = nullptr;
};

class LogicRegistryStore final : NoCopy{
public:
    LogicRegistryStore()noexcept
        : m_arena(Name("core/ecs/logic_registry"))
        , m_records(m_arena)
    {}

    [[nodiscard]] b8 registerRecord(const Name& scriptPath, const AStringView scriptPathText, const AStringView className, const LogicFactoryFunction factory){
        if(!scriptPath || scriptPathText.empty() || className.empty() || !factory){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("LogicRegistry: invalid registration for script '{}'"), ConvertString(scriptPathText));
            return false;
        }

        ScopedLock lock(m_mutex);
        for(const LogicRegistrationRecord& existing : m_records){
            if(existing.scriptPath == scriptPath){
                if(existing.factory == factory && existing.className == className)
                    return true;
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("LogicRegistry: conflicting registration for script '{}' (existing '{}', incoming '{}')"),
                    ConvertString(scriptPathText),
                    ConvertString(existing.className),
                    ConvertString(className)
                );
                return false;
            }
        }

        m_records.push_back(LogicRegistrationRecord{ scriptPath, scriptPathText, className, factory });
        Sort(m_records.begin(), m_records.end(), [](const LogicRegistrationRecord& lhs, const LogicRegistrationRecord& rhs)noexcept{
            return lhs.scriptPathText < rhs.scriptPathText;
        });
        return true;
    }

    [[nodiscard]] LogicFactoryFunction findFactory(const Name& scriptPath)const noexcept{
        if(!scriptPath)
            return nullptr;
        NothrowScopedLock lock(m_mutex);
        for(const LogicRegistrationRecord& record : m_records){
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

    [[nodiscard]] LogicRegistrationInfo at(const usize index)const noexcept{
        NothrowScopedLock lock(m_mutex);
        if(index >= m_records.size())
            return {};
        const LogicRegistrationRecord& record = m_records[index];
        return LogicRegistrationInfo{ record.scriptPath, record.scriptPathText, record.className };
    }


private:
    mutable Futex m_mutex;
    Alloc::GlobalArena m_arena;
    Vector<LogicRegistrationRecord, Alloc::GlobalArena> m_records;
};

[[nodiscard]] LogicRegistryStore& GetLogicRegistryStore()noexcept{
    static LogicRegistryStore s_Store;
    return s_Store;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 LogicFieldValue::operator==(const LogicFieldValue& other)const noexcept{
    if(kind != other.kind)
        return false;

    switch(kind){
    case LogicFieldKind::None:
        return true;
    case LogicFieldKind::Bool:
        return boolValue == other.boolValue;
    case LogicFieldKind::I8:
    case LogicFieldKind::I16:
    case LogicFieldKind::I32:
    case LogicFieldKind::I64:
    case LogicFieldKind::EnumValue:
        return intValue == other.intValue;
    case LogicFieldKind::U8:
    case LogicFieldKind::U16:
    case LogicFieldKind::U32:
    case LogicFieldKind::U64:
        return uintValue == other.uintValue;
    case LogicFieldKind::F32:
    case LogicFieldKind::F64:
        return floatValue == other.floatValue;
    case LogicFieldKind::F32x2:
        return floatVec.x == other.floatVec.x && floatVec.y == other.floatVec.y;
    case LogicFieldKind::F32x3:
        return floatVec.x == other.floatVec.x && floatVec.y == other.floatVec.y && floatVec.z == other.floatVec.z;
    case LogicFieldKind::F32x4:
        return floatVec.x == other.floatVec.x && floatVec.y == other.floatVec.y && floatVec.z == other.floatVec.z && floatVec.w == other.floatVec.w;
    case LogicFieldKind::I32x2:
        return intVec.x == other.intVec.x && intVec.y == other.intVec.y;
    case LogicFieldKind::I32x3:
        return intVec.x == other.intVec.x && intVec.y == other.intVec.y && intVec.z == other.intVec.z;
    case LogicFieldKind::I32x4:
        return intVec.x == other.intVec.x && intVec.y == other.intVec.y && intVec.z == other.intVec.z && intVec.w == other.intVec.w;
    case LogicFieldKind::U32x2:
        return uintVec.x == other.uintVec.x && uintVec.y == other.uintVec.y;
    case LogicFieldKind::U32x3:
        return uintVec.x == other.uintVec.x && uintVec.y == other.uintVec.y && uintVec.z == other.uintVec.z;
    case LogicFieldKind::U32x4:
        return uintVec.x == other.uintVec.x && uintVec.y == other.uintVec.y && uintVec.z == other.uintVec.z && uintVec.w == other.uintVec.w;
    case LogicFieldKind::Name:
    case LogicFieldKind::AssetRef:
        return nameValue == other.nameValue;
    case LogicFieldKind::String:
    case LogicFieldKind::CompactString:
        return textValue.view() == other.textValue.view();
    case LogicFieldKind::AssetRefList:
        return true;
    case LogicFieldKind::kCount:
        break;
    }
    return false;
}


b8 ILogic::findLogicFieldIndex(const AStringView fieldName, usize& outIndex)const noexcept{
    const usize count = logicFieldCount();
    for(usize index = 0u; index < count; ++index){
        if(logicFieldDescriptor(index).name == fieldName){
            outIndex = index;
            return true;
        }
    }
    outIndex = count;
    return false;
}

b8 ILogic::readLogicFieldByName(const AStringView fieldName, LogicFieldValue& outValue)const{
    usize index = 0u;
    if(!findLogicFieldIndex(fieldName, index))
        return false;
    return readLogicField(index, outValue);
}

b8 ILogic::writeLogicFieldByName(const AStringView fieldName, const LogicFieldValue& value){
    usize index = 0u;
    if(!findLogicFieldIndex(fieldName, index))
        return false;
    return writeLogicField(index, value);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


LogicAutoRegistrar::LogicAutoRegistrar(const Name& scriptPath, const AStringView scriptPathText, const AStringView className, const LogicFactoryFunction factory)noexcept{
    (void)LogicRegistry::Register(scriptPath, scriptPathText, className, factory);
}

b8 LogicRegistry::Register(const Name& scriptPath, const AStringView scriptPathText, const AStringView className, const LogicFactoryFunction factory){
    return __hidden_ecs_logic::GetLogicRegistryStore().registerRecord(scriptPath, scriptPathText, className, factory);
}

UniquePtr<ILogic> LogicRegistry::Create(const Name& scriptPath, ::ArenaBase& arena){
    const LogicFactoryFunction factory = __hidden_ecs_logic::GetLogicRegistryStore().findFactory(scriptPath);
    if(!factory)
        return {};
    return factory(arena);
}

b8 LogicRegistry::Contains(const Name& scriptPath)noexcept{
    return __hidden_ecs_logic::GetLogicRegistryStore().contains(scriptPath);
}

usize LogicRegistry::RegisteredCount()noexcept{
    return __hidden_ecs_logic::GetLogicRegistryStore().count();
}

LogicRegistrationInfo LogicRegistry::RegisteredAt(const usize index)noexcept{
    return __hidden_ecs_logic::GetLogicRegistryStore().at(index);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
