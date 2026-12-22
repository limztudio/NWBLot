// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "logic_metadata.h"
#include "sema/asset_type_analyzer.h"
#include "sema/type_utils.h"
#include "../script_nickname.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassifiedLogicFieldType{
    LogicMetadataFieldKind::Enum kind = LogicMetadataFieldKind::None;
    MStringView auxTypeName{};
    const EnumDecl* enumDecl = nullptr;
    b8 hasDeclaredAssetType = false;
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
    case LogicMetadataFieldKind::AssetRefList:  return "::NWB::Core::ECS::LogicFieldKind::AssetRefList";
    case LogicMetadataFieldKind::None:
    case LogicMetadataFieldKind::kCount:
        break;
    }
    return "::NWB::Core::ECS::LogicFieldKind::None";
}

[[nodiscard]] inline b8 ResolveAssetRefTargetTypeName(
    const TypeRef& assetRefType,
    const SymbolTable& symbols,
    MStringView& outAssetTypeName,
    b8& outHasDeclaredAssetType
)noexcept{
    if(assetRefType.templateArgs.size() != 1u || !assetRefType.templateArgs[0].type)
        return false;
    const MStringView targetName = symbols.resolveBaseTypeName(assetRefType.templateArgs[0].type->name);
    MStringView assetTypeText = targetName;
    b8 hasDeclaredAssetType = false;
    if(const ClassDecl* const targetCls = symbols.findClass(targetName); targetCls && !targetCls->assetTypeName.empty()){
        assetTypeText = targetCls->assetTypeName;
        hasDeclaredAssetType = true;
    }
    else if(const InterfaceDecl* const targetIface = symbols.findInterface(targetName); targetIface && !targetIface->assetTypeName.empty()){
        assetTypeText = targetIface->assetTypeName;
        hasDeclaredAssetType = true;
    }
    outAssetTypeName = assetTypeText;
    outHasDeclaredAssetType = hasDeclaredAssetType;
    return true;
}

[[nodiscard]] inline b8 ClassifyLogicReflectedFieldType(
    const TypeRef& fieldType,
    const SymbolTable& symbols,
    ClassifiedLogicFieldType& outInfo,
    const b8 allowAssetRefList = false
)noexcept{
    outInfo = {};
    if(symbols.resolveRefMode(&fieldType) != ParamPassingMode::None || fieldType.isFuncType || fieldType.isAuto)
        return false;

    const TypeRef* const unwrapped = symbols.unwrapTypeAlias(&fieldType);
    if(!unwrapped || unwrapped->refMode != ParamPassingMode::None || unwrapped->isFuncType || unwrapped->isAuto)
        return false;

    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped->name);
    if(baseName == "AssetRef"){
        MStringView assetTypeText;
        b8 hasDeclaredAssetType = false;
        if(!ResolveAssetRefTargetTypeName(*unwrapped, symbols, assetTypeText, hasDeclaredAssetType))
            return false;
        outInfo.kind = LogicMetadataFieldKind::AssetRef;
        outInfo.auxTypeName = assetTypeText;
        outInfo.hasDeclaredAssetType = hasDeclaredAssetType;
        return true;
    }

    if(allowAssetRefList && baseName == "Vector" && unwrapped->templateArgs.size() == 1u && unwrapped->templateArgs[0].type){
        const TypeRef* const elemType = symbols.unwrapTypeAlias(unwrapped->templateArgs[0].type);
        if(elemType && elemType->refMode == ParamPassingMode::None && !elemType->isFuncType && !elemType->isAuto){
            const MStringView elemBase = symbols.resolveBaseTypeName(elemType->name);
            if(elemBase == "AssetRef"){
                MStringView assetTypeText;
                b8 hasDeclaredAssetType = false;
                if(!ResolveAssetRefTargetTypeName(*elemType, symbols, assetTypeText, hasDeclaredAssetType))
                    return false;
                outInfo.kind = LogicMetadataFieldKind::AssetRefList;
                outInfo.auxTypeName = assetTypeText;
                outInfo.hasDeclaredAssetType = hasDeclaredAssetType;
                return true;
            }
        }
        return false;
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
    };
    static constexpr Array<Mapping, 26u> s_Mappings = {{
        { "b8",            LogicMetadataFieldKind::Bool          },
        { "i8",            LogicMetadataFieldKind::I8            },
        { "i16",           LogicMetadataFieldKind::I16           },
        { "i32",           LogicMetadataFieldKind::I32           },
        { "i64",           LogicMetadataFieldKind::I64           },
        { "u8",            LogicMetadataFieldKind::U8            },
        { "u16",           LogicMetadataFieldKind::U16           },
        { "u32",           LogicMetadataFieldKind::U32           },
        { "u64",           LogicMetadataFieldKind::U64           },
        { "f32",           LogicMetadataFieldKind::F32           },
        { "f64",           LogicMetadataFieldKind::F64           },
        { "f32x2u",        LogicMetadataFieldKind::F32x2         },
        { "f32x3u",        LogicMetadataFieldKind::F32x3         },
        { "f32x4u",        LogicMetadataFieldKind::F32x4         },
        { "f32x4",         LogicMetadataFieldKind::F32x4         },
        { "i32x2u",        LogicMetadataFieldKind::I32x2         },
        { "i32x3u",        LogicMetadataFieldKind::I32x3         },
        { "i32x4u",        LogicMetadataFieldKind::I32x4         },
        { "i32x4",         LogicMetadataFieldKind::I32x4         },
        { "u32x2u",        LogicMetadataFieldKind::U32x2         },
        { "u32x3u",        LogicMetadataFieldKind::U32x3         },
        { "u32x4u",        LogicMetadataFieldKind::U32x4         },
        { "u32x4",         LogicMetadataFieldKind::U32x4         },
        { "Name",          LogicMetadataFieldKind::Name          },
        { "String",        LogicMetadataFieldKind::String        },
        { "CompactString", LogicMetadataFieldKind::CompactString },
    }};

    for(const Mapping& entry : s_Mappings){
        if(baseName == entry.name){
            outInfo.kind = entry.kind;
            return true;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
