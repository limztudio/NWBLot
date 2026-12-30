// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "subsystem.h"
#include "script_registry_store.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_ecs_subsystem{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SubsystemRegistryStore{
    ECSDetail::ScriptRegistryStore<SubsystemRegistrationInfo, SubsystemFactoryFunction> registry{ Name("core/ecs/subsystem_registry") };
    Alloc::GlobalArena instanceArena{ Name("core/ecs/subsystem_instances") };
};

[[nodiscard]] SubsystemRegistryStore& GetSubsystemRegistryStore()noexcept{
    static SubsystemRegistryStore s_Store;
    return s_Store;
}

[[nodiscard]] ISubsystem* FindLoadedSubsystem(const Span<const UniquePtr<ISubsystem>> subsystems, const Name& typeName)noexcept{
    for(const UniquePtr<ISubsystem>& loaded : subsystems){
        if(loaded && loaded->subsystemTypeName() == typeName)
            return loaded.get();
    }
    return nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


const ISubsystem* ISceneContext::findSubsystemRaw(const Name& typeName)const noexcept{
    return typeName ? __hidden_ecs_subsystem::FindLoadedSubsystem(loadedSubsystems(), typeName) : nullptr;
}

ISubsystem* ISceneContext::findSubsystemRawMut(const Name& typeName)noexcept{
    return typeName ? __hidden_ecs_subsystem::FindLoadedSubsystem(loadedSubsystems(), typeName) : nullptr;
}

const ISubsystem* SubsystemContext::findSubsystemRaw(const Name& typeName)const noexcept{
    return typeName ? __hidden_ecs_subsystem::FindLoadedSubsystem(m_activeSubsystems, typeName) : nullptr;
}

ISubsystem* SubsystemContext::findSubsystemRawMut(const Name& typeName)noexcept{
    return typeName ? __hidden_ecs_subsystem::FindLoadedSubsystem(m_activeSubsystems, typeName) : nullptr;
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
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().registry.registerRecord({ typeName, typeNameText, className }, factory, FOUNDATION_TEXT("SubsystemRegistry"), FOUNDATION_TEXT("subsystem"));
}

UniquePtr<ISubsystem> SubsystemRegistry::Create(const Name& typeName, ::ArenaBase& arena){
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().registry.create(typeName, arena);
}

UniquePtr<ISubsystem> SubsystemRegistry::Create(const Name& typeName){
    __hidden_ecs_subsystem::SubsystemRegistryStore& store = __hidden_ecs_subsystem::GetSubsystemRegistryStore();
    return store.registry.create(typeName, store.instanceArena);
}

b8 SubsystemRegistry::Contains(const Name& typeName)noexcept{
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().registry.findFactory(typeName) != nullptr;
}

usize SubsystemRegistry::RegisteredCount()noexcept{
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().registry.count();
}

SubsystemRegistrationInfo SubsystemRegistry::RegisteredAt(const usize index)noexcept{
    return __hidden_ecs_subsystem::GetSubsystemRegistryStore().registry.at(index);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ECS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

