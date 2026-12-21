// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "subsystem_reflection_emitter.h"

#include "script_reflection_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SubsystemReflectionEmitter::emitDeclarations(MString& out, const ClassDecl& decl)const{
    out.append("    static constexpr ::AStringView s_SubsystemTypeText = \"");
    out.append(decl.subsystemTypeName.data(), decl.subsystemTypeName.size());
    out.append("\";\r\n");
    out.append("    inline static constexpr ::Name s_SubsystemTypeName = ::Name(s_SubsystemTypeText);\r\n");
    out.append("    [[nodiscard]] static constexpr const ::Name& SubsystemTypeName()noexcept{ return s_SubsystemTypeName; }\r\n\r\n");

    out.append("    [[nodiscard]] virtual const ::Name& subsystemTypeName()const noexcept override{ return s_SubsystemTypeName; }\r\n");
    out.append("    [[nodiscard]] virtual ::AStringView subsystemClassName()const noexcept override{ return \"");
    out.append(decl.name.data(), decl.name.size());
    out.append("\"; }\r\n");
    out.append("    [[nodiscard]] virtual ::Span<const ::Name> parentSubsystemTypeNames()const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 hasUpdate()const noexcept override{ return ");
    out.append(ScriptReflectionEmitterUtils::ClassDeclaresMethod(decl, "onUpdate") ? "true" : "false");
    out.append("; }\r\n");
    out.append("    [[nodiscard]] virtual ::b8 hasPostUpdate()const noexcept override{ return ");
    out.append(ScriptReflectionEmitterUtils::ClassDeclaresMethod(decl, "onPostUpdate") ? "true" : "false");
    out.append("; }\r\n");
    out.append("    [[nodiscard]] virtual ::usize subsystemFieldCount()const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::NWB::Core::ECS::LogicFieldDescriptor subsystemFieldDescriptor(::usize index)const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 readSubsystemField(::usize index, ::NWB::Core::ECS::LogicFieldValue& outValue)const override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 writeSubsystemField(::usize index, const ::NWB::Core::ECS::LogicFieldValue& value)override;\r\n");
    out.append("    [[nodiscard]] virtual ::usize readSubsystemAssetRefListCount(::usize index)const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::Name readSubsystemAssetRefListItem(::usize index, ::usize elementIndex)const noexcept override;\r\n");
    out.append("    [[nodiscard]] virtual ::b8 writeSubsystemAssetRefList(::usize index, ::Span<const ::Name> values)override;\r\n\r\n");
}

void SubsystemReflectionEmitter::emitDefinitions(MString& out, const ClassDecl& decl, MetaArena& arena)const{
    static constexpr MStringView s_EnumPrefix = "s_NwbSubsystemEnum_";

    struct SubsystemFieldItem{
        const FieldDecl* field = nullptr;
        ClassifiedLogicFieldType info;
    };
    MVector<SubsystemFieldItem> reflectedFields(arena);
    for(const FieldDecl* field : decl.orderedFields){
        if(!field || field->isStatic || !IsFieldReflected(*field) || !field->type)
            continue;
        ClassifiedLogicFieldType info;
        if(!ClassifyLogicReflectedFieldType(*field->type, m_symbols, info, true))
            continue;
        reflectedFields.push_back(SubsystemFieldItem{ field, info });
    }

    if(!decl.subsystemParentTypeNames.empty()){
        out.append("static constexpr ::Name s_NwbSubsystemParents_").append(decl.name).append("[] = {\r\n");
        for(const MStringView parentTypeName : decl.subsystemParentTypeNames)
            out.append("    ::Name(\"").append(parentTypeName.data(), parentTypeName.size()).append("\"),\r\n");
        out.append("};\r\n\r\n");
    }

    out.append("::Span<const ::Name> ").append(decl.name).append("::parentSubsystemTypeNames()const noexcept{\r\n");
    if(decl.subsystemParentTypeNames.empty())
        out.append("    return {};\r\n");
    else
        out.append("    return ::Span<const ::Name>(s_NwbSubsystemParents_").append(decl.name).append(");\r\n");
    out.append("}\r\n\r\n");

    for(const SubsystemFieldItem& item : reflectedFields){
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

    out.append("::usize ").append(decl.name).append("::subsystemFieldCount()const noexcept{\r\n    return ");
    AppendUnsignedDecimal(out, reflectedFields.size());
    out.append("u;\r\n}\r\n\r\n");

    out.append("::NWB::Core::ECS::LogicFieldDescriptor ").append(decl.name).append("::subsystemFieldDescriptor([[maybe_unused]] const ::usize index)const noexcept{\r\n");
    if(!reflectedFields.empty()){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i){
            const SubsystemFieldItem& item = reflectedFields[i];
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

    out.append("::b8 ").append(decl.name).append("::readSubsystemField([[maybe_unused]] const ::usize index, [[maybe_unused]] ::NWB::Core::ECS::LogicFieldValue& outValue)const{\r\n");
    if(!reflectedFields.empty()){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i)
            ScriptReflectionEmitterUtils::EmitReflectedFieldReadCase(out, *reflectedFields[i].field, reflectedFields[i].info, i);
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return false;\r\n}\r\n\r\n");

    out.append("::b8 ").append(decl.name).append("::writeSubsystemField([[maybe_unused]] const ::usize index, [[maybe_unused]] const ::NWB::Core::ECS::LogicFieldValue& value){\r\n");
    if(!reflectedFields.empty()){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i)
            ScriptReflectionEmitterUtils::EmitReflectedFieldWriteCase(out, s_EnumPrefix, decl, *reflectedFields[i].field, reflectedFields[i].info, i, m_typeEmitter);
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return false;\r\n}\r\n\r\n");

    b8 hasAssetRefList = false;
    for(const SubsystemFieldItem& item : reflectedFields){
        if(item.info.kind == LogicMetadataFieldKind::AssetRefList){
            hasAssetRefList = true;
            break;
        }
    }

    out.append("::usize ").append(decl.name).append("::readSubsystemAssetRefListCount([[maybe_unused]] const ::usize index)const noexcept{\r\n");
    if(hasAssetRefList){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i){
            if(reflectedFields[i].info.kind != LogicMetadataFieldKind::AssetRefList)
                continue;
            out.append("    case ");
            AppendUnsignedDecimal(out, i);
            out.append("u: return this->").append(reflectedFields[i].field->name).append(".size();\r\n");
        }
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return 0u;\r\n}\r\n\r\n");

    out.append("::Name ").append(decl.name).append("::readSubsystemAssetRefListItem([[maybe_unused]] const ::usize index, [[maybe_unused]] const ::usize elementIndex)const noexcept{\r\n");
    if(hasAssetRefList){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i){
            if(reflectedFields[i].info.kind != LogicMetadataFieldKind::AssetRefList)
                continue;
            const MStringView fieldName = reflectedFields[i].field->name;
            out.append("    case ");
            AppendUnsignedDecimal(out, i);
            out.append("u: return elementIndex < this->").append(fieldName).append(".size() ? this->").append(fieldName).append("[elementIndex].virtualPath : ::s_NameNone;\r\n");
        }
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return ::s_NameNone;\r\n}\r\n\r\n");

    out.append("::b8 ").append(decl.name).append("::writeSubsystemAssetRefList([[maybe_unused]] const ::usize index, [[maybe_unused]] const ::Span<const ::Name> values){\r\n");
    if(hasAssetRefList){
        out.append("    switch(index){\r\n");
        for(usize i = 0u; i < reflectedFields.size(); ++i){
            const SubsystemFieldItem& item = reflectedFields[i];
            if(item.info.kind != LogicMetadataFieldKind::AssetRefList)
                continue;
            const TypeRef* const unwrappedVec = m_symbols.unwrapTypeAlias(item.field->type);
            const TypeRef* const elemType = (unwrappedVec && unwrappedVec->templateArgs.size() == 1u) ? unwrappedVec->templateArgs[0].type : nullptr;
            out.append("    case ");
            AppendUnsignedDecimal(out, i);
            out.append("u:{\r\n");
            out.append("        for(::usize __i = 0u; __i < values.size(); ++__i){\r\n");
            out.append("            if(!values[__i]) return false;\r\n");
            out.append("            for(::usize __j = 0u; __j < __i; ++__j){\r\n");
            out.append("                if(values[__j] == values[__i]) return false;\r\n");
            out.append("            }\r\n");
            out.append("        }\r\n");
            out.append("        this->").append(item.field->name).append(".clear();\r\n");
            out.append("        this->").append(item.field->name).append(".reserve(values.size());\r\n");
            out.append("        for(::usize __i = 0u; __i < values.size(); ++__i){\r\n");
            out.append("            this->").append(item.field->name).append(".push_back(");
            if(elemType)
                m_typeEmitter.emitTypeCpp(out, *elemType);
            out.append("(values[__i]));\r\n");
            out.append("        }\r\n");
            out.append("        return true;\r\n");
            out.append("    }\r\n");
        }
        out.append("    default: break;\r\n");
        out.append("    }\r\n");
    }
    out.append("    return false;\r\n}\r\n\r\n");

    out.append("static ::NWB::Core::ECS::SubsystemAutoRegistrar s_NwbSubsystemReg_");
    out.append(decl.name);
    out.append("(\r\n    ");
    out.append(decl.name).append("::SubsystemTypeName(),\r\n    ");
    out.append(decl.name).append("::s_SubsystemTypeText,\r\n    \"");
    out.append(decl.name);
    out.append("\",\r\n    [](::ArenaBase& __adhd_subsystem_arena) -> ::UniquePtr<::NWB::Core::ECS::ISubsystem>{\r\n        return ::MakeUnique<");
    out.append(decl.name);
    out.append(">(__adhd_subsystem_arena);\r\n    }\r\n);\r\n\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
