// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "logic_reflection_emitter.h"

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_logic_reflection_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 ClassDeclaresMethod(const ClassDecl& decl, const MStringView methodName)noexcept{
    for(const MethodDecl* method : decl.methods){
        if(method && !method->isConstructor && !method->isDestructor && method->name == methodName)
            return true;
    }
    return false;
}

void EmitEnumEntryArrayName(MString& out, const MStringView className, const MStringView fieldName){
    out.append("s_NwbLogicEnum_");
    out.append(className.data(), className.size());
    out.push_back('_');
    out.append(fieldName.data(), fieldName.size());
}

void EmitLogicFieldReadCase(
    MString& out,
    const FieldDecl& field,
    const ClassifiedLogicFieldType& info,
    const usize fieldIndex
){
    out.append("    case ");
    AppendUnsignedDecimal(out, fieldIndex);
    out.append("u:\r\n");

    const MStringView kindLit = LogicFieldKindEnumLiteral(info.kind);
    switch(info.kind){
    case LogicMetadataFieldKind::Bool:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromBool(this->").append(field.name).append(");\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::I8:
    case LogicMetadataFieldKind::I16:
    case LogicMetadataFieldKind::I32:
    case LogicMetadataFieldKind::I64:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromSigned(").append(kindLit).append(", static_cast<::i64>(this->").append(field.name).append("));\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::U8:
    case LogicMetadataFieldKind::U16:
    case LogicMetadataFieldKind::U32:
    case LogicMetadataFieldKind::U64:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromUnsigned(").append(kindLit).append(", static_cast<::u64>(this->").append(field.name).append("));\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::F32:
    case LogicMetadataFieldKind::F64:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromFloat(").append(kindLit).append(", static_cast<::f64>(this->").append(field.name).append("));\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::F32x2:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromFloatVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::F32x3:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromFloatVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y, this->").append(field.name).append(".z);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::F32x4:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromFloatVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y, this->").append(field.name).append(".z, this->").append(field.name).append(".w);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::I32x2:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromIntVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::I32x3:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromIntVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y, this->").append(field.name).append(".z);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::I32x4:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromIntVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y, this->").append(field.name).append(".z, this->").append(field.name).append(".w);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::U32x2:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromUintVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::U32x3:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromUintVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y, this->").append(field.name).append(".z);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::U32x4:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromUintVec(").append(kindLit)
            .append(", this->").append(field.name).append(".x, this->").append(field.name).append(".y, this->").append(field.name).append(".z, this->").append(field.name).append(".w);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::Name:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromName(this->").append(field.name).append(");\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::AssetRef:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromAssetRef(this->").append(field.name).append(".virtualPath);\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::String:
        out.append("        return ::NWB::Core::ECS::LogicFieldValue::TryFromText(").append(kindLit).append(", ::AStringView(this->").append(field.name).append("), outValue);\r\n");
        return;
    case LogicMetadataFieldKind::CompactString:
        out.append("        return ::NWB::Core::ECS::LogicFieldValue::TryFromText(").append(kindLit).append(", this->").append(field.name).append(".view(), outValue);\r\n");
        return;
    case LogicMetadataFieldKind::EnumValue:
        out.append("        outValue = ::NWB::Core::ECS::LogicFieldValue::FromEnum(static_cast<::i64>(this->").append(field.name).append("));\r\n        return true;\r\n");
        return;
    case LogicMetadataFieldKind::None:
    case LogicMetadataFieldKind::kCount:
        out.append("        return false;\r\n");
        return;
    }
}

void EmitLogicFieldWriteCase(
    MString& out,
    const ClassDecl& decl,
    const FieldDecl& field,
    const ClassifiedLogicFieldType& info,
    const usize fieldIndex,
    const CppTypeEmitter& typeEmitter
){
    out.append("    case ");
    AppendUnsignedDecimal(out, fieldIndex);
    out.append("u:{\r\n");

    const MStringView kindLit = LogicFieldKindEnumLiteral(info.kind);
    out.append("        if(value.kind != ").append(kindLit).append(") return false;\r\n");

    switch(info.kind){
    case LogicMetadataFieldKind::Bool:
        out.append("        this->").append(field.name).append(" = value.boolValue;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::I8:
    case LogicMetadataFieldKind::I16:
    case LogicMetadataFieldKind::I32:
    case LogicMetadataFieldKind::I64:{
        MStringView cppScalar = "::i64";
        if(info.kind == LogicMetadataFieldKind::I8) cppScalar = "::i8";
        else if(info.kind == LogicMetadataFieldKind::I16) cppScalar = "::i16";
        else if(info.kind == LogicMetadataFieldKind::I32) cppScalar = "::i32";
        out.append("        if(value.intValue < static_cast<::i64>(::Limit<").append(cppScalar).append(">::s_Min) || value.intValue > static_cast<::i64>(::Limit<").append(cppScalar).append(">::s_Max)) return false;\r\n");
        out.append("        this->").append(field.name).append(" = static_cast<").append(cppScalar).append(">(value.intValue);\r\n        return true;\r\n");
        break;
    }
    case LogicMetadataFieldKind::U8:
    case LogicMetadataFieldKind::U16:
    case LogicMetadataFieldKind::U32:
    case LogicMetadataFieldKind::U64:{
        MStringView cppScalar = "::u64";
        if(info.kind == LogicMetadataFieldKind::U8) cppScalar = "::u8";
        else if(info.kind == LogicMetadataFieldKind::U16) cppScalar = "::u16";
        else if(info.kind == LogicMetadataFieldKind::U32) cppScalar = "::u32";
        out.append("        if(value.uintValue > static_cast<::u64>(::Limit<").append(cppScalar).append(">::s_Max)) return false;\r\n");
        out.append("        this->").append(field.name).append(" = static_cast<").append(cppScalar).append(">(value.uintValue);\r\n        return true;\r\n");
        break;
    }
    case LogicMetadataFieldKind::F32:
        out.append("        if(!::VectorDoubleIsFinite(::VectorDoubleReplicate(value.floatValue), ::VectorDoubleComponentMask::s_DoubleXYZW)) return false;\r\n");
        out.append("        const ::f32 __narrow = static_cast<::f32>(value.floatValue);\r\n");
        out.append("        if(!::VectorIsFinite(::VectorReplicate(__narrow), ::VectorComponentMask::s_XYZW)) return false;\r\n");
        out.append("        this->").append(field.name).append(" = __narrow;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::F64:
        out.append("        if(!::VectorDoubleIsFinite(::VectorDoubleReplicate(value.floatValue), ::VectorDoubleComponentMask::s_DoubleXYZW)) return false;\r\n");
        out.append("        this->").append(field.name).append(" = value.floatValue;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::F32x2:
        out.append("        if(!::VectorIsFinite(::VectorSet(value.floatVec.x, value.floatVec.y, 0.0f, 0.0f), ::VectorComponentMask::s_XYZW)) return false;\r\n");
        out.append("        this->").append(field.name).append(".x = value.floatVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.floatVec.y;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::F32x3:
        out.append("        if(!::VectorIsFinite(::VectorSet(value.floatVec.x, value.floatVec.y, value.floatVec.z, 0.0f), ::VectorComponentMask::s_XYZW)) return false;\r\n");
        out.append("        this->").append(field.name).append(".x = value.floatVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.floatVec.y;\r\n");
        out.append("        this->").append(field.name).append(".z = value.floatVec.z;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::F32x4:
        out.append("        if(!::VectorIsFinite(::VectorSet(value.floatVec.x, value.floatVec.y, value.floatVec.z, value.floatVec.w), ::VectorComponentMask::s_XYZW)) return false;\r\n");
        out.append("        this->").append(field.name).append(".x = value.floatVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.floatVec.y;\r\n");
        out.append("        this->").append(field.name).append(".z = value.floatVec.z;\r\n");
        out.append("        this->").append(field.name).append(".w = value.floatVec.w;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::I32x2:
        out.append("        this->").append(field.name).append(".x = value.intVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.intVec.y;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::I32x3:
        out.append("        this->").append(field.name).append(".x = value.intVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.intVec.y;\r\n");
        out.append("        this->").append(field.name).append(".z = value.intVec.z;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::I32x4:
        out.append("        this->").append(field.name).append(".x = value.intVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.intVec.y;\r\n");
        out.append("        this->").append(field.name).append(".z = value.intVec.z;\r\n");
        out.append("        this->").append(field.name).append(".w = value.intVec.w;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::U32x2:
        out.append("        this->").append(field.name).append(".x = value.uintVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.uintVec.y;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::U32x3:
        out.append("        this->").append(field.name).append(".x = value.uintVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.uintVec.y;\r\n");
        out.append("        this->").append(field.name).append(".z = value.uintVec.z;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::U32x4:
        out.append("        this->").append(field.name).append(".x = value.uintVec.x;\r\n");
        out.append("        this->").append(field.name).append(".y = value.uintVec.y;\r\n");
        out.append("        this->").append(field.name).append(".z = value.uintVec.z;\r\n");
        out.append("        this->").append(field.name).append(".w = value.uintVec.w;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::Name:
        out.append("        this->").append(field.name).append(" = value.nameValue;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::AssetRef:
        out.append("        this->").append(field.name).append(".virtualPath = value.nameValue;\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::String:
        out.append("        this->").append(field.name).append(".assign(value.textValue.view());\r\n        return true;\r\n");
        break;
    case LogicMetadataFieldKind::CompactString:
        out.append("        return this->").append(field.name).append(".assign(value.textValue.view());\r\n");
        break;
    case LogicMetadataFieldKind::EnumValue:
        out.append("        for(const ::NWB::Core::ECS::LogicEnumEntryDescriptor& __entry : ");
        EmitEnumEntryArrayName(out, decl.name, field.name);
        out.append("){\r\n");
        out.append("            if(__entry.value == value.intValue){\r\n");
        out.append("                this->").append(field.name).append(" = static_cast<");
        if(field.type)
            typeEmitter.emitTypeCpp(out, *field.type);
        out.append(">(value.intValue);\r\n");
        out.append("                return true;\r\n");
        out.append("            }\r\n");
        out.append("        }\r\n");
        out.append("        return false;\r\n");
        break;
    case LogicMetadataFieldKind::None:
    case LogicMetadataFieldKind::kCount:
        out.append("        return false;\r\n");
        break;
    }

    out.append("    }\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void LogicReflectionEmitter::emitDeclarations(MString& out, const ClassDecl& decl, const MStringView logicVirtualPath)const{
    using namespace __hidden_adhd_logic_reflection_emitter;

    out.append("    static constexpr ::AStringView s_LogicScriptPathText = \"");
    out.append(logicVirtualPath.data(), logicVirtualPath.size());
    out.append("\";\r\n");
    out.append("    inline static constexpr ::Name s_LogicScriptPath = ::Name(s_LogicScriptPathText);\r\n");
    out.append("    [[nodiscard]] static constexpr const ::Name& LogicScriptPath()noexcept{ return s_LogicScriptPath; }\r\n\r\n");

    out.append("    [[nodiscard]] virtual const ::Name& logicScriptPath()const noexcept override{ return s_LogicScriptPath; }\r\n");
    out.append("    [[nodiscard]] virtual ::AStringView logicClassName()const noexcept override{ return \"");
    out.append(decl.name.data(), decl.name.size());
    out.append("\"; }\r\n");
    out.append("    [[nodiscard]] virtual ::b8 hasUpdate()const noexcept override{ return ");
    out.append(ClassDeclaresMethod(decl, "onUpdate") ? "true" : "false");
    out.append("; }\r\n");
    out.append("    [[nodiscard]] virtual ::b8 hasFixedUpdate()const noexcept override{ return ");
    out.append(ClassDeclaresMethod(decl, "onFixedUpdate") ? "true" : "false");
    out.append("; }\r\n");
    out.append("    [[nodiscard]] virtual ::usize logicFieldCount()const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::NWB::Core::ECS::LogicFieldDescriptor logicFieldDescriptor(::usize index)const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 readLogicField(::usize index, ::NWB::Core::ECS::LogicFieldValue& outValue)const override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 writeLogicField(::usize index, const ::NWB::Core::ECS::LogicFieldValue& value)override;\r\n\r\n");
}

void LogicReflectionEmitter::emitDefinitions(MString& out, const ClassDecl& decl, MetaArena& arena)const{
    using namespace __hidden_adhd_logic_reflection_emitter;

    struct LogicFieldItem{
        const FieldDecl* field = nullptr;
        ClassifiedLogicFieldType info;
    };
    MVector<LogicFieldItem> reflectedFields(arena);
    for(const FieldDecl* field : decl.orderedFields){
        if(!field || field->isStatic || !IsFieldReflected(*field) || !field->type)
            continue;
        ClassifiedLogicFieldType info;
        if(!ClassifyLogicReflectedFieldType(*field->type, m_symbols, info))
            continue;
        reflectedFields.push_back(LogicFieldItem{ field, info });
    }

    for(const LogicFieldItem& item : reflectedFields){
        if(item.info.kind != LogicMetadataFieldKind::EnumValue || !item.info.enumDecl)
            continue;
        out.append("static constexpr ::NWB::Core::ECS::LogicEnumEntryDescriptor ");
        EmitEnumEntryArrayName(out, decl.name, item.field->name);
        out.append("[] = {\r\n");
        for(const EnumEntry& entry : item.info.enumDecl->entries){
            if(!IsEnumEntryReflected(entry))
                continue;
            out.append("    { \"").append(entry.name).append("\", static_cast<::i64>(");
            m_typeEmitter.emitTypeCpp(out, *item.field->type);
            out.append("::").append(entry.name).append(") },\r\n");
        }
        out.append("};\r\n\r\n");
    }

    out.append("::usize ").append(decl.name).append("::logicFieldCount()const noexcept{\r\n    return ");
    AppendUnsignedDecimal(out, reflectedFields.size());
    out.append("u;\r\n}\r\n\r\n");

    out.append("::NWB::Core::ECS::LogicFieldDescriptor ").append(decl.name).append("::logicFieldDescriptor([[maybe_unused]] const ::usize index)const noexcept{\r\n");
    if(!reflectedFields.empty()){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i){
            const LogicFieldItem& item = reflectedFields[i];
            out.append("    case ");
            AppendUnsignedDecimal(out, i);
            out.append("u: return ::NWB::Core::ECS::LogicFieldDescriptor{ \"");
            out.append(item.field->name);
            out.append("\", ");
            out.append(LogicFieldKindEnumLiteral(item.info.kind));
            out.append(", \"");
            out.append(item.info.auxTypeName);
            out.append("\", ");
            if(item.info.kind == LogicMetadataFieldKind::EnumValue && item.info.enumDecl){
                out.append("::Span<const ::NWB::Core::ECS::LogicEnumEntryDescriptor>(");
                EmitEnumEntryArrayName(out, decl.name, item.field->name);
                out.append(")");
            }
            else{
                out.append("{}");
            }
            out.append(" };\r\n");
        }
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return {};\r\n}\r\n\r\n");

    out.append("::b8 ").append(decl.name).append("::readLogicField([[maybe_unused]] const ::usize index, [[maybe_unused]] ::NWB::Core::ECS::LogicFieldValue& outValue)const{\r\n");
    if(!reflectedFields.empty()){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i)
            EmitLogicFieldReadCase(out, *reflectedFields[i].field, reflectedFields[i].info, i);
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return false;\r\n}\r\n\r\n");

    out.append("::b8 ").append(decl.name).append("::writeLogicField([[maybe_unused]] const ::usize index, [[maybe_unused]] const ::NWB::Core::ECS::LogicFieldValue& value){\r\n");
    if(!reflectedFields.empty()){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i)
            EmitLogicFieldWriteCase(out, decl, *reflectedFields[i].field, reflectedFields[i].info, i, m_typeEmitter);
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return false;\r\n}\r\n\r\n");

    out.append("static ::NWB::Core::ECS::LogicAutoRegistrar s_NwbLogicReg_");
    out.append(decl.name);
    out.append("(\r\n    ");
    out.append(decl.name).append("::LogicScriptPath(),\r\n    ");
    out.append(decl.name).append("::s_LogicScriptPathText,\r\n    \"");
    out.append(decl.name);
    out.append("\",\r\n    [](::ArenaBase& __adhd_logic_arena) -> ::UniquePtr<::NWB::Core::ECS::ILogic>{\r\n        return ::MakeUnique<");
    out.append(decl.name);
    out.append(">(__adhd_logic_arena);\r\n    }\r\n);\r\n\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
