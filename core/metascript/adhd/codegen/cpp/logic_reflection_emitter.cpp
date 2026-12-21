// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "logic_reflection_emitter.h"

#include "script_reflection_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void LogicReflectionEmitter::emitDeclarations(MString& out, const ClassDecl& decl, const MStringView logicVirtualPath)const{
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
    out.append(ScriptReflectionEmitterUtils::ClassDeclaresMethod(decl, "onUpdate") ? "true" : "false");
    out.append("; }\r\n");
    out.append("    [[nodiscard]] virtual ::b8 hasFixedUpdate()const noexcept override{ return ");
    out.append(ScriptReflectionEmitterUtils::ClassDeclaresMethod(decl, "onFixedUpdate") ? "true" : "false");
    out.append("; }\r\n");
    out.append("    [[nodiscard]] virtual ::usize logicFieldCount()const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::NWB::Core::ECS::LogicFieldDescriptor logicFieldDescriptor(::usize index)const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 readLogicField(::usize index, ::NWB::Core::ECS::LogicFieldValue& outValue)const override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 writeLogicField(::usize index, const ::NWB::Core::ECS::LogicFieldValue& value)override;\r\n\r\n");
}

void LogicReflectionEmitter::emitDefinitions(MString& out, const ClassDecl& decl, MetaArena& arena)const{
    static constexpr MStringView s_EnumPrefix = "s_NwbLogicEnum_";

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
        ScriptReflectionEmitterUtils::EmitEnumEntryArrayName(out, s_EnumPrefix, decl.name, item.field->name);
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
                ScriptReflectionEmitterUtils::EmitEnumEntryArrayName(out, s_EnumPrefix, decl.name, item.field->name);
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
            ScriptReflectionEmitterUtils::EmitReflectedFieldReadCase(out, *reflectedFields[i].field, reflectedFields[i].info, i);
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return false;\r\n}\r\n\r\n");

    out.append("::b8 ").append(decl.name).append("::writeLogicField([[maybe_unused]] const ::usize index, [[maybe_unused]] const ::NWB::Core::ECS::LogicFieldValue& value){\r\n");
    if(!reflectedFields.empty()){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i)
            ScriptReflectionEmitterUtils::EmitReflectedFieldWriteCase(out, s_EnumPrefix, decl, *reflectedFields[i].field, reflectedFields[i].info, i, m_typeEmitter);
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
