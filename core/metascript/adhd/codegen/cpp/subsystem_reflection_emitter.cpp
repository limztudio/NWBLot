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
    const MVector<ScriptReflectionEmitterUtils::ReflectedScriptFieldItem> reflectedFields =
        ScriptReflectionEmitterUtils::CollectReflectedScriptFields(decl, m_symbols, arena, true);
    const Span<const ScriptReflectionEmitterUtils::ReflectedScriptFieldItem> fieldSpan(reflectedFields.data(), reflectedFields.size());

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

    ScriptReflectionEmitterUtils::EmitReflectedEnumEntryArrays(out, s_EnumPrefix, decl, fieldSpan, m_typeEmitter);
    ScriptReflectionEmitterUtils::EmitReflectedFieldAccessors(out, s_EnumPrefix, "subsystem", decl, fieldSpan, m_typeEmitter);

    b8 hasAssetRefList = false;
    for(const ScriptReflectionEmitterUtils::ReflectedScriptFieldItem& item : reflectedFields){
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
            const ScriptReflectionEmitterUtils::ReflectedScriptFieldItem& item = reflectedFields[i];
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
