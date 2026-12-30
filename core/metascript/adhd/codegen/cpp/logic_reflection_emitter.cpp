// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "logic_reflection_emitter.h"

#include "script_reflection_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void LogicReflectionEmitter::emitDeclarations(MString& out, const ClassDecl& decl)const{
    out.append("    static constexpr ::AStringView s_LogicTypeText = \"");
    out.append(decl.logicTypeName.data(), decl.logicTypeName.size());
    out.append("\";\r\n");
    out.append("    inline static constexpr ::Name s_LogicTypeName = ::Name(s_LogicTypeText);\r\n");
    out.append("    [[nodiscard]] static constexpr const ::Name& LogicTypeName()noexcept{ return s_LogicTypeName; }\r\n\r\n");

    out.append("    [[nodiscard]] virtual const ::Name& logicTypeName()const noexcept override{ return s_LogicTypeName; }\r\n");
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
    const MVector<ScriptReflectionEmitterUtils::ReflectedScriptFieldItem> reflectedFields =
        ScriptReflectionEmitterUtils::CollectReflectedScriptFields(decl, m_symbols, arena, false);
    const Span<const ScriptReflectionEmitterUtils::ReflectedScriptFieldItem> fieldSpan(reflectedFields.data(), reflectedFields.size());

    ScriptReflectionEmitterUtils::EmitReflectedEnumEntryArrays(out, s_EnumPrefix, decl, fieldSpan, m_typeEmitter);
    ScriptReflectionEmitterUtils::EmitReflectedFieldAccessors(out, s_EnumPrefix, "logic", decl, fieldSpan, m_typeEmitter);

    out.append("static ::NWB::Core::ECS::LogicAutoRegistrar s_NwbLogicReg_");
    out.append(decl.name);
    out.append("(\r\n    ");
    out.append(decl.name).append("::LogicTypeName(),\r\n    ");
    out.append(decl.name).append("::s_LogicTypeText,\r\n    \"");
    out.append(decl.name);
    out.append("\",\r\n    [](::ArenaBase& __adhd_logic_arena) -> ::UniquePtr<::NWB::Core::ECS::ILogic>{\r\n        return ::MakeUnique<");
    out.append(decl.name);
    out.append(">(__adhd_logic_arena);\r\n    }\r\n);\r\n\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

