// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "logic.h"
#include "script_registry_store.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_ecs_logic{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using LogicRegistryStore = ECSDetail::ScriptRegistryStore<LogicRegistrationInfo, LogicFactoryFunction>;

[[nodiscard]] LogicRegistryStore& GetLogicRegistryStore()noexcept{
    static LogicRegistryStore s_Store(Name("core/ecs/logic_registry"));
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


LogicAutoRegistrar::LogicAutoRegistrar(const Name& typeName, const AStringView typeNameText, const AStringView className, const LogicFactoryFunction factory)noexcept{
    (void)LogicRegistry::Register(typeName, typeNameText, className, factory);
}

b8 LogicRegistry::Register(const Name& typeName, const AStringView typeNameText, const AStringView className, const LogicFactoryFunction factory){
    return __hidden_ecs_logic::GetLogicRegistryStore().registerRecord({ typeName, typeNameText, className }, factory, FOUNDATION_TEXT("LogicRegistry"), FOUNDATION_TEXT("logic"));
}

UniquePtr<ILogic> LogicRegistry::Create(const Name& typeName, ::ArenaBase& arena){
    return __hidden_ecs_logic::GetLogicRegistryStore().create(typeName, arena);
}

b8 LogicRegistry::Contains(const Name& typeName)noexcept{
    return __hidden_ecs_logic::GetLogicRegistryStore().findFactory(typeName) != nullptr;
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

