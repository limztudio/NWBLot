// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "logic_metadata.h"
#include "sema/asset_type_analyzer.h"
#include "sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassifiedLogicFieldType{
    LogicMetadataFieldKind::Enum kind = LogicMetadataFieldKind::None;
    MStringView auxTypeName{};
    const EnumDecl* enumDecl = nullptr;
    b8 isUnalignedVec = false;
    b8 isFloat4Aligned = false;
};

[[nodiscard]] inline MStringView LogicFieldKindEnumLiteral(const LogicMetadataFieldKind::Enum kind)noexcept{
    switch(kind){
    case LogicMetadataFieldKind::Bool:          return "::NWB::Core::ECS::LogicFieldKind::Bool";
    case LogicMetadataFieldKind::I8:            return "::NWB::Core::ECS::LogicFieldKind::I8";
    case LogicMetadataFieldKind::I16:           return "::NWB::Core::ECS::LogicFieldKind::I16";
    case LogicMetadataFieldKind::I32:           return "::NWB::Core::ECS::LogicFieldKind::I32";
    case LogicMetadataFieldKind::I64:           return "::NWB::Core::ECS::LogicFieldKind::I64";
    case LogicMetadataFieldKind::U8:            return "::NWB::Core::ECS::LogicFieldKind::U8";
    case LogicMetadataFieldKind::U16:           return "::NWB::Core::ECS::LogicFieldKind::U16";
    case LogicMetadataFieldKind::U32:           return "::NWB::Core::ECS::LogicFieldKind::U32";
    case LogicMetadataFieldKind::U64:           return "::NWB::Core::ECS::LogicFieldKind::U64";
    case LogicMetadataFieldKind::F32:           return "::NWB::Core::ECS::LogicFieldKind::F32";
    case LogicMetadataFieldKind::F64:           return "::NWB::Core::ECS::LogicFieldKind::F64";
    case LogicMetadataFieldKind::F32x2:         return "::NWB::Core::ECS::LogicFieldKind::F32x2";
    case LogicMetadataFieldKind::F32x3:         return "::NWB::Core::ECS::LogicFieldKind::F32x3";
    case LogicMetadataFieldKind::F32x4:         return "::NWB::Core::ECS::LogicFieldKind::F32x4";
    case LogicMetadataFieldKind::I32x2:         return "::NWB::Core::ECS::LogicFieldKind::I32x2";
    case LogicMetadataFieldKind::I32x3:         return "::NWB::Core::ECS::LogicFieldKind::I32x3";
    case LogicMetadataFieldKind::I32x4:         return "::NWB::Core::ECS::LogicFieldKind::I32x4";
    case LogicMetadataFieldKind::U32x2:         return "::NWB::Core::ECS::LogicFieldKind::U32x2";
    case LogicMetadataFieldKind::U32x3:         return "::NWB::Core::ECS::LogicFieldKind::U32x3";
    case LogicMetadataFieldKind::U32x4:         return "::NWB::Core::ECS::LogicFieldKind::U32x4";
    case LogicMetadataFieldKind::Name:          return "::NWB::Core::ECS::LogicFieldKind::Name";
    case LogicMetadataFieldKind::String:        return "::NWB::Core::ECS::LogicFieldKind::String";
    case LogicMetadataFieldKind::CompactString: return "::NWB::Core::ECS::LogicFieldKind::CompactString";
    case LogicMetadataFieldKind::AssetRef:      return "::NWB::Core::ECS::LogicFieldKind::AssetRef";
    case LogicMetadataFieldKind::EnumValue:     return "::NWB::Core::ECS::LogicFieldKind::EnumValue";
    case LogicMetadataFieldKind::None:
    case LogicMetadataFieldKind::kCount:
        break;
    }
    return "::NWB::Core::ECS::LogicFieldKind::None";
}

[[nodiscard]] inline b8 ClassifyLogicReflectedFieldType(
    const TypeRef& fieldType,
    const SymbolTable& symbols,
    ClassifiedLogicFieldType& outInfo
)noexcept{
    outInfo = {};
    if(symbols.resolveRefMode(&fieldType) != ParamPassingMode::None || fieldType.isFuncType || fieldType.isAuto)
        return false;

    const TypeRef* const unwrapped = symbols.unwrapTypeAlias(&fieldType);
    if(!unwrapped || unwrapped->refMode != ParamPassingMode::None || unwrapped->isFuncType || unwrapped->isAuto)
        return false;

    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped->name);
    if(baseName == "AssetRef"){
        if(unwrapped->templateArgs.size() != 1u || !unwrapped->templateArgs[0].type)
            return false;
        const MStringView targetName = symbols.resolveBaseTypeName(unwrapped->templateArgs[0].type->name);
        MStringView assetTypeText = targetName;
        if(const ClassDecl* const targetCls = symbols.findClass(targetName); targetCls && !targetCls->assetTypeName.empty())
            assetTypeText = targetCls->assetTypeName;
        else if(const InterfaceDecl* const targetIface = symbols.findInterface(targetName); targetIface && !targetIface->assetTypeName.empty())
            assetTypeText = targetIface->assetTypeName;
        outInfo.kind = LogicMetadataFieldKind::AssetRef;
        outInfo.auxTypeName = assetTypeText;
        return true;
    }

    if(!unwrapped->templateArgs.empty())
        return false;

    if(const EnumDecl* const enumDecl = symbols.findEnum(baseName)){
        if(enumDecl->isFlag)
            return false;
        outInfo.kind = LogicMetadataFieldKind::EnumValue;
        outInfo.auxTypeName = enumDecl->name;
        outInfo.enumDecl = enumDecl;
        return true;
    }

    struct Mapping{
        MStringView name;
        LogicMetadataFieldKind::Enum kind;
        b8 isUnalignedVec;
        b8 isFloat4Aligned;
    };
    static constexpr Array<Mapping, 26u> s_Mappings = {{
        { "b8",            LogicMetadataFieldKind::Bool,          false, false },
        { "i8",            LogicMetadataFieldKind::I8,            false, false },
        { "i16",           LogicMetadataFieldKind::I16,           false, false },
        { "i32",           LogicMetadataFieldKind::I32,           false, false },
        { "i64",           LogicMetadataFieldKind::I64,           false, false },
        { "u8",            LogicMetadataFieldKind::U8,            false, false },
        { "u16",           LogicMetadataFieldKind::U16,           false, false },
        { "u32",           LogicMetadataFieldKind::U32,           false, false },
        { "u64",           LogicMetadataFieldKind::U64,           false, false },
        { "f32",           LogicMetadataFieldKind::F32,           false, false },
        { "f64",           LogicMetadataFieldKind::F64,           false, false },
        { "f32x2u",        LogicMetadataFieldKind::F32x2,         true,  false },
        { "f32x3u",        LogicMetadataFieldKind::F32x3,         true,  false },
        { "f32x4u",        LogicMetadataFieldKind::F32x4,         true,  false },
        { "f32x4",         LogicMetadataFieldKind::F32x4,         false, true  },
        { "i32x2u",        LogicMetadataFieldKind::I32x2,         true,  false },
        { "i32x3u",        LogicMetadataFieldKind::I32x3,         true,  false },
        { "i32x4u",        LogicMetadataFieldKind::I32x4,         true,  false },
        { "i32x4",         LogicMetadataFieldKind::I32x4,         false, true  },
        { "u32x2u",        LogicMetadataFieldKind::U32x2,         true,  false },
        { "u32x3u",        LogicMetadataFieldKind::U32x3,         true,  false },
        { "u32x4u",        LogicMetadataFieldKind::U32x4,         true,  false },
        { "u32x4",         LogicMetadataFieldKind::U32x4,         false, true  },
        { "Name",          LogicMetadataFieldKind::Name,          false, false },
        { "String",        LogicMetadataFieldKind::String,        false, false },
        { "CompactString", LogicMetadataFieldKind::CompactString, false, false },
    }};

    for(const Mapping& entry : s_Mappings){
        if(baseName == entry.name){
            outInfo.kind = entry.kind;
            outInfo.isUnalignedVec = entry.isUnalignedVec;
            outInfo.isFloat4Aligned = entry.isFloat4Aligned;
            return true;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
