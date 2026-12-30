// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "script_metadata.h"
#include "sema/asset_type_analyzer.h"
#include "sema/type_utils.h"
#include "../script_nickname.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ClassifiedLogicFieldType{
    ECS::LogicFieldKind::Enum kind = ECS::LogicFieldKind::None;
    MStringView auxTypeName{};
    const EnumDecl* enumDecl = nullptr;
    b8 hasDeclaredAssetType = false;
};

[[nodiscard]] inline MStringView LogicFieldKindEnumLiteral(const ECS::LogicFieldKind::Enum kind)noexcept{
    switch(kind){
    case ECS::LogicFieldKind::Bool:          return "::NWB::Core::ECS::LogicFieldKind::Bool";
    case ECS::LogicFieldKind::I8:            return "::NWB::Core::ECS::LogicFieldKind::I8";
    case ECS::LogicFieldKind::I16:           return "::NWB::Core::ECS::LogicFieldKind::I16";
    case ECS::LogicFieldKind::I32:           return "::NWB::Core::ECS::LogicFieldKind::I32";
    case ECS::LogicFieldKind::I64:           return "::NWB::Core::ECS::LogicFieldKind::I64";
    case ECS::LogicFieldKind::U8:            return "::NWB::Core::ECS::LogicFieldKind::U8";
    case ECS::LogicFieldKind::U16:           return "::NWB::Core::ECS::LogicFieldKind::U16";
    case ECS::LogicFieldKind::U32:           return "::NWB::Core::ECS::LogicFieldKind::U32";
    case ECS::LogicFieldKind::U64:           return "::NWB::Core::ECS::LogicFieldKind::U64";
    case ECS::LogicFieldKind::F32:           return "::NWB::Core::ECS::LogicFieldKind::F32";
    case ECS::LogicFieldKind::F64:           return "::NWB::Core::ECS::LogicFieldKind::F64";
    case ECS::LogicFieldKind::F32x2:         return "::NWB::Core::ECS::LogicFieldKind::F32x2";
    case ECS::LogicFieldKind::F32x3:         return "::NWB::Core::ECS::LogicFieldKind::F32x3";
    case ECS::LogicFieldKind::F32x4:         return "::NWB::Core::ECS::LogicFieldKind::F32x4";
    case ECS::LogicFieldKind::I32x2:         return "::NWB::Core::ECS::LogicFieldKind::I32x2";
    case ECS::LogicFieldKind::I32x3:         return "::NWB::Core::ECS::LogicFieldKind::I32x3";
    case ECS::LogicFieldKind::I32x4:         return "::NWB::Core::ECS::LogicFieldKind::I32x4";
    case ECS::LogicFieldKind::U32x2:         return "::NWB::Core::ECS::LogicFieldKind::U32x2";
    case ECS::LogicFieldKind::U32x3:         return "::NWB::Core::ECS::LogicFieldKind::U32x3";
    case ECS::LogicFieldKind::U32x4:         return "::NWB::Core::ECS::LogicFieldKind::U32x4";
    case ECS::LogicFieldKind::Name:          return "::NWB::Core::ECS::LogicFieldKind::Name";
    case ECS::LogicFieldKind::String:        return "::NWB::Core::ECS::LogicFieldKind::String";
    case ECS::LogicFieldKind::CompactString: return "::NWB::Core::ECS::LogicFieldKind::CompactString";
    case ECS::LogicFieldKind::AssetRef:      return "::NWB::Core::ECS::LogicFieldKind::AssetRef";
    case ECS::LogicFieldKind::EnumValue:     return "::NWB::Core::ECS::LogicFieldKind::EnumValue";
    case ECS::LogicFieldKind::AssetRefList:  return "::NWB::Core::ECS::LogicFieldKind::AssetRefList";
    case ECS::LogicFieldKind::None:
    case ECS::LogicFieldKind::kCount:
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
        outInfo.kind = ECS::LogicFieldKind::AssetRef;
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
                outInfo.kind = ECS::LogicFieldKind::AssetRefList;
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
        outInfo.kind = ECS::LogicFieldKind::EnumValue;
        outInfo.auxTypeName = enumDecl->name;
        outInfo.enumDecl = enumDecl;
        return true;
    }

    struct Mapping{
        MStringView name;
        ECS::LogicFieldKind::Enum kind;
    };
    static constexpr Array<Mapping, 26u> s_Mappings = {{
        { "b8",            ECS::LogicFieldKind::Bool          },
        { "i8",            ECS::LogicFieldKind::I8            },
        { "i16",           ECS::LogicFieldKind::I16           },
        { "i32",           ECS::LogicFieldKind::I32           },
        { "i64",           ECS::LogicFieldKind::I64           },
        { "u8",            ECS::LogicFieldKind::U8            },
        { "u16",           ECS::LogicFieldKind::U16           },
        { "u32",           ECS::LogicFieldKind::U32           },
        { "u64",           ECS::LogicFieldKind::U64           },
        { "f32",           ECS::LogicFieldKind::F32           },
        { "f64",           ECS::LogicFieldKind::F64           },
        { "f32x2u",        ECS::LogicFieldKind::F32x2         },
        { "f32x3u",        ECS::LogicFieldKind::F32x3         },
        { "f32x4u",        ECS::LogicFieldKind::F32x4         },
        { "f32x4",         ECS::LogicFieldKind::F32x4         },
        { "i32x2u",        ECS::LogicFieldKind::I32x2         },
        { "i32x3u",        ECS::LogicFieldKind::I32x3         },
        { "i32x4u",        ECS::LogicFieldKind::I32x4         },
        { "i32x4",         ECS::LogicFieldKind::I32x4         },
        { "u32x2u",        ECS::LogicFieldKind::U32x2         },
        { "u32x3u",        ECS::LogicFieldKind::U32x3         },
        { "u32x4u",        ECS::LogicFieldKind::U32x4         },
        { "u32x4",         ECS::LogicFieldKind::U32x4         },
        { "Name",          ECS::LogicFieldKind::Name          },
        { "String",        ECS::LogicFieldKind::String        },
        { "CompactString", ECS::LogicFieldKind::CompactString },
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

