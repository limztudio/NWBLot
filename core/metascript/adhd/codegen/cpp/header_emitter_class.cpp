// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "header_emitter.h"
#include "constructor_argument_emitter.h"
#include "logic_reflection_emitter.h"
#include "subsystem_reflection_emitter.h"
#include "reflection_emitter.h"
#include "simd_constructor_emitter.h"

#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/material_metadata.h>
#include <core/metascript/adhd/sema/asset_type_analyzer.h>
#include <core/metascript/adhd/sema/type_comparator.h>
#include <core/metascript/adhd/sema/type_layout_analyzer.h>

#include <global/hash_utils.h>
#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_header_emitter_class{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void EmitRecordAlignment(MString& out, const ClassDecl& decl){
    if(decl.recordAlignment){
        out.append("alignas(");
        AppendUnsignedDecimal(out, decl.recordAlignment);
        out.append(") ");
    }
}

void EmitAccessSpecifier(MString& out, const AccessSpecifier::Enum access, const b8 maybeUnusedPrivate){
    if(const AccessSpecifierInfo* info = KeywordSemantics::FindAccessSpecifierInfo(access)){
        out.append(info->cppLabelPrefix.data(), info->cppLabelPrefix.size());
        if(info->maybeUnusedOnField && maybeUnusedPrivate)
            out.append("[[maybe_unused]] ");
        return;
    }
    out.append(maybeUnusedPrivate ? "private:\r\n    [[maybe_unused]] " : "private:\r\n    ");
}

void EmitTypedAssetBaseType(MString& out, const ClassDecl& decl, const SymbolTable& symbols, const CppTypeEmitter& typeEmitter){
    const ClassRoleContractInfo* assetContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Asset);
    if(assetContract){
        out.append(assetContract->cppBaseTypeOrTemplate.data(), assetContract->cppBaseTypeOrTemplate.size());
        out.push_back('<');
    }
    out.append(decl.name.data(), decl.name.size());
    if(const TypeRef* assetIface = AssetTypeAnalyzer(symbols).findImplementedAssetInterface(decl)){
        out.append(", ");
        typeEmitter.emitTypeCpp(out, *assetIface);
    }
    out.push_back('>');
}

void EmitClassRoleDefineMacro(MString& out, const ClassRoleKind::Enum role, const MStringView typeName, const b8 trailingBlankLine, const b8 multiComponent = false){
    if(const ClassRoleContractInfo* contract = ContractSemantics::FindClassRoleContract(role); contract && !contract->defineMacroName.empty()){
        out.append("    ");
        if(role == ClassRoleKind::Component && multiComponent)
            out.append("NWB_DEFINE_MULTI_COMPONENT_TYPE");
        else
            out.append(contract->defineMacroName.data(), contract->defineMacroName.size());
        out.append("(\"");
        out.append(typeName.data(), typeName.size());
        out.append(trailingBlankLine ? "\")\r\n\r\n" : "\")\r\n");
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void HeaderEmitter::emitClassDecl(MString& out, const ClassDecl& decl)const{
    ReflectionEmitter reflectionEmitter(m_symbols, m_typeEmitter);
    const b8 packClass = decl.isSerialize && !decl.recordAlignment && TypeLayoutAnalyzer(m_symbols).shouldPackSerializeClass(decl.orderedFields);

    if(packClass)
        out.append("#pragma pack(push, 1)\r\n");

    m_typeEmitter.emitTemplateHeaderCpp(out, decl.templateParams);
    out.append("class ");
    __hidden_adhd_header_emitter_class::EmitRecordAlignment(out, decl);
    out.append(decl.name.data(), decl.name.size());
    if(!decl.isExtensible)
        out.append(" final");

    const b8 isAssetClass = !decl.assetTypeName.empty();
    const b8 isSystemClass = !decl.systemTypeName.empty();
    const b8 isComponentClass = !decl.componentTypeName.empty();
    const b8 isLogicClass = decl.isLogic;
    const b8 isSubsystemClass = decl.isSubsystem;
    const ClassRoleContractInfo* sysContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::System);
    const ClassRoleContractInfo* logicContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Logic);
    const ClassRoleContractInfo* subsystemContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Subsystem);
    const TypeRef* const assetInterfaceBase = AssetTypeAnalyzer(m_symbols).findImplementedAssetInterface(decl);
    if(isAssetClass || isSystemClass || isLogicClass || isSubsystemClass || !decl.implementedInterfaces.empty()){
        out.append(" : ");
        b8 firstBase = true;
        if(isAssetClass){
            out.append("public ");
            __hidden_adhd_header_emitter_class::EmitTypedAssetBaseType(out, decl, m_symbols, m_typeEmitter);
            firstBase = false;
        }
        if(isSystemClass && sysContract){
            if(!firstBase)
                out.append(", ");
            out.append("public ");
            out.append(sysContract->cppBaseTypeOrTemplate.data(), sysContract->cppBaseTypeOrTemplate.size());
            firstBase = false;
        }
        if(isLogicClass && logicContract){
            if(!firstBase)
                out.append(", ");
            out.append("public ");
            out.append(logicContract->cppBaseTypeOrTemplate.data(), logicContract->cppBaseTypeOrTemplate.size());
            firstBase = false;
        }
        if(isSubsystemClass && subsystemContract){
            if(!firstBase)
                out.append(", ");
            out.append("public ");
            out.append(subsystemContract->cppBaseTypeOrTemplate.data(), subsystemContract->cppBaseTypeOrTemplate.size());
            firstBase = false;
        }
        for(usize i = 0u; i < decl.implementedInterfaces.size(); ++i){
            if(decl.implementedInterfaces[i] == assetInterfaceBase)
                continue;
            if(isSystemClass && sysContract && decl.implementedInterfaces[i] && m_symbols.resolveBaseTypeName(decl.implementedInterfaces[i]->name) == sysContract->implicitInterfaceAdhdName)
                continue;
            if(isLogicClass && logicContract && decl.implementedInterfaces[i] && m_symbols.resolveBaseTypeName(decl.implementedInterfaces[i]->name) == logicContract->implicitInterfaceAdhdName)
                continue;
            if(isSubsystemClass && subsystemContract && decl.implementedInterfaces[i] && m_symbols.resolveBaseTypeName(decl.implementedInterfaces[i]->name) == subsystemContract->implicitInterfaceAdhdName)
                continue;
            if(!firstBase)
                out.append(", ");
            firstBase = false;
            out.append("public ");
            if(decl.implementedInterfaces[i])
                m_typeEmitter.emitTypeCpp(out, *decl.implementedInterfaces[i]);
        }
    }
    out.append("{\r\n");
    for(const MStringView peer : decl.friendClasses){
        out.append("    friend class ").append(peer).append(";\r\n");
    }
    if(isAssetClass){
        out.append("public:\r\n");
        MVector<MStringView> emittedAliases(m_arena);
        const auto emitAlias = [&](const TypeRef& aliasRef){
            for(const MStringView existing : emittedAliases){
                if(existing == aliasRef.name)
                    return;
            }
            emittedAliases.push_back(aliasRef.name);
            out.append("    using ");
            out.append(aliasRef.name.data(), aliasRef.name.size());
            out.append(" = ");
            m_typeEmitter.emitTypeCpp(out, aliasRef);
            out.append(";\r\n");
        };
        for(usize i = 0u; i < decl.fields.size(); ++i){
            const FieldDecl* field = decl.fields[i];
            if(!field || !field->type)
                continue;
            const TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(field->type->name);
            if(!aliasDecl)
                continue;
            if(aliasDecl->aliasedType){
                for(const TypeArg& targ : aliasDecl->aliasedType->templateArgs){
                    if(targ.type && m_symbols.findTypeAlias(targ.type->name))
                        emitAlias(*targ.type);
                }
            }
            emitAlias(*field->type);
        }
        __hidden_adhd_header_emitter_class::EmitClassRoleDefineMacro(out, ClassRoleKind::Asset, decl.assetTypeName, true);
    }
    if(isSystemClass){
        out.append("public:\r\n");
        if(sysContract && !sysContract->defineMacroName.empty()){
            const MStringView nameCpp = BuiltinTypeSemantics::NameCppName();
            __hidden_adhd_header_emitter_class::EmitClassRoleDefineMacro(out, ClassRoleKind::System, decl.systemTypeName, false);
            out.append("    [[nodiscard]] virtual const ");
            out.append(nameCpp.data(), nameCpp.size());
            out.append("& systemType()const noexcept override{ return ");
            out.append(sysContract->typeNameStaticField.data(), sysContract->typeNameStaticField.size());
            out.append("; }\r\n\r\n");
        }
    }
    if(isComponentClass){
        out.append("public:\r\n");
        __hidden_adhd_header_emitter_class::EmitClassRoleDefineMacro(out, ClassRoleKind::Component, decl.componentTypeName, true, decl.componentAllowsMultiple);
    }
    if(isLogicClass){
        out.append("public:\r\n");
        LogicReflectionEmitter(m_symbols, m_typeEmitter).emitDeclarations(out, decl, m_logicVirtualPath);
    }
    if(isSubsystemClass){
        out.append("public:\r\n");
        SubsystemReflectionEmitter(m_symbols, m_typeEmitter).emitDeclarations(out, decl, m_subsystemVirtualPath);
    }

    const ClassDecl* prevOwnerClass = m_sourceEmitter.activeOwnerClass();
    const b8 prevOwnerNeedsArena = m_sourceEmitter.activeOwnerNeedsArena();
    m_sourceEmitter.setActiveOwnerClassContext(&decl, decl.needsClassArena);

    emitClassMethodsCpp(out, decl, decl.orderedFields, !decl.templateParams.empty(), decl.needsClassArena);

    if(!decl.orderedFields.empty())
        out.append("\r\n");

    emitClassFieldsCpp(out, decl, decl.orderedFields);

    if(!decl.isExtern && !decl.isGpuOnly && (decl.isMaterialBlock() || decl.isMaterialInterface || decl.isMaterialPatch()))
        emitMaterialHostHelpersCpp(out, decl);

    emitInterfaceStateHelpersCpp(out, decl);

    if(decl.isSerialize || decl.isReflect || !decl.assetTypeName.empty()){
        out.append("\r\n");
        if(decl.templateParams.empty() && decl.assetTypeName.empty())
            reflectionEmitter.emitClassReflectionDeclarations(out, decl);
        else
            reflectionEmitter.emitInlineClassReflection(out, decl, decl.orderedFields, decl.needsClassArena);
    }

    m_sourceEmitter.setActiveOwnerClassContext(prevOwnerClass, prevOwnerNeedsArena);

    out.append("};\r\n");

    if(packClass)
        out.append("#pragma pack(pop)\r\n");

    if(isAssetClass && !assetInterfaceBase){
        if(AssetTypeAnalyzer(m_symbols).findAssetLoadBinaryMethod(decl, false) != nullptr){
            const AssetCodecContractInfo& codec = ContractSemantics::s_AssetCodec;
            const MStringView codecSuffix = ContractSemantics::ResolveAssetCodecSuffix(decl.name);
            out.append("\r\n");
            out.append(codec.defineCodecMacro.data(), codec.defineCodecMacro.size());
            out.push_back('(');
            out.append(decl.name.data(), decl.name.size());
            out.append(codecSuffix.data(), codecSuffix.size());
            out.append(", ");
            out.append(decl.name.data(), decl.name.size());
            out.append(");\r\n");
        }
    }

    out.append("\r\n");
}

void HeaderEmitter::emitClassTemplateSpecialization(MString& out, const ClassTemplateInstantiation& inst, const MStringView localNamespace)const{
    if(!inst.templateDecl || inst.templateDecl->isExtern)
        return;

    const ClassDecl& decl = *inst.templateDecl;
    const MStringView ownerNamespace = decl.cppNamespace.empty() ? localNamespace : decl.cppNamespace;
    CppTypeEmitter canonical(m_symbols);
    canonical.setLocalNamespace(localNamespace);
    canonical.useCanonicalTemplateArguments();
    MString identity(m_arena);
    canonical.appendQualifiedName(identity, ownerNamespace, decl.name);
    canonical.emitTypeArgListCpp(identity, inst.templateArgs);
    MString guard(m_arena);
    guard.append("NWB_ADHD_CLASS_SPECIALIZATION_").append(decl.name).append("_");
    AppendUnsignedDecimal(guard, ComputeFnv64Text(identity));
    out.append("#ifndef ").append(guard).append("\r\n#define ").append(guard).append("\r\n");

    if(ownerNamespace != localNamespace){
        if(!localNamespace.empty())
            out.append("}\r\n");
        if(!ownerNamespace.empty())
            out.append("namespace ").append(ownerNamespace).append("{\r\n");
        m_typeEmitter.setLocalNamespace(localNamespace);
        m_sourceEmitter.setLocalNamespace(localNamespace);
        m_typeEmitter.setCurrentNamespace(ownerNamespace);
        m_sourceEmitter.setCurrentNamespace(ownerNamespace);
    }

    ReflectionEmitter reflectionEmitter(m_symbols, m_typeEmitter);
    const b8 packClass = decl.isSerialize && !decl.recordAlignment && TypeLayoutAnalyzer(m_symbols).shouldPackSerializeClass(inst.orderedFields);

    if(packClass)
        out.append("#pragma pack(push, 1)\r\n");

    out.append("template<>\r\nclass ");
    __hidden_adhd_header_emitter_class::EmitRecordAlignment(out, decl);
    out.append(decl.name.data(), decl.name.size());
    m_typeEmitter.emitTypeArgListCpp(out, inst.templateArgs);
    if(!decl.isExtensible)
        out.append(" final");

    if(!decl.implementedInterfaces.empty()){
        out.append(" : ");
        for(usize i = 0u; i < decl.implementedInterfaces.size(); ++i){
            if(i > 0u)
                out.append(", ");
            out.append("public ");
            if(decl.implementedInterfaces[i]){
                const TypeRef* resolvedIface = m_symbols.substituteTypeParams(*decl.implementedInterfaces[i], decl.templateParams, inst.templateArgs);
                m_typeEmitter.emitTypeCpp(out, *resolvedIface);
            }
        }
    }
    out.append("{\r\n");
    for(const MStringView peer : decl.friendClasses){
        out.append("    friend class ").append(peer).append(";\r\n");
    }
    if(!decl.componentTypeName.empty()){
        out.append("public:\r\n");
        __hidden_adhd_header_emitter_class::EmitClassRoleDefineMacro(out, ClassRoleKind::Component, decl.componentTypeName, true, decl.componentAllowsMultiple);
    }

    emitTemplateSpecializationBindings(out, decl.templateParams, inst.templateArgs, "\r\n");

    const ClassDecl* prevOwnerClass = m_sourceEmitter.activeOwnerClass();
    const b8 prevOwnerNeedsArena = m_sourceEmitter.activeOwnerNeedsArena();
    const Span<const TemplateParamDecl> prevTemplateParams = m_sourceEmitter.activeTemplateParams();
    const Span<const TypeArg> prevTemplateArgs = m_sourceEmitter.activeTemplateArgs();
    const Span<const FieldDecl* const> prevOrderedFields = m_sourceEmitter.activeOrderedFields();
    m_sourceEmitter.setActiveOwnerClassContext(&decl, inst.needsClassArena);
    m_sourceEmitter.setActiveTemplateContext(decl.templateParams, inst.templateArgs, inst.orderedFields);

    emitClassMethodsCpp(out, decl, inst.orderedFields, true, inst.needsClassArena);

    if(!inst.orderedFields.empty() && !decl.methods.empty())
        out.append("\r\n");

    emitClassFieldsCpp(out, decl, inst.orderedFields);

    if(decl.isSerialize || decl.isReflect || !decl.assetTypeName.empty()){
        out.append("\r\n");
        reflectionEmitter.emitInlineClassReflection(out, decl, inst.orderedFields, inst.needsClassArena);
    }

    m_sourceEmitter.setActiveTemplateContext(prevTemplateParams, prevTemplateArgs, prevOrderedFields);
    m_sourceEmitter.setActiveOwnerClassContext(prevOwnerClass, prevOwnerNeedsArena);

    out.append("};\r\n");
    if(packClass)
        out.append("#pragma pack(pop)\r\n");
    if(ownerNamespace != localNamespace){
        if(!ownerNamespace.empty())
            out.append("}\r\n");
        if(!localNamespace.empty())
            out.append("namespace ").append(localNamespace).append("{\r\n");
        m_typeEmitter.setLocalNamespace({});
        m_sourceEmitter.setLocalNamespace({});
        m_typeEmitter.setCurrentNamespace(localNamespace);
        m_sourceEmitter.setCurrentNamespace(localNamespace);
    }
    out.append("#endif\r\n\r\n");
}

void HeaderEmitter::emitClassMethodsCpp(MString& out, const ClassDecl& decl, const Span<const FieldDecl* const> orderedFields, const b8 forceInlineBody, const b8 classNeedsArena)const{
    const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
    b8 hasNoCopyBase = decl.isExtensible || decl.concreteBase;
    for(const TypeRef* implIface : decl.implementedInterfaces){
        if(implIface && layoutAnalyzer.interfaceInheritsNoCopy(*implIface)){
            hasNoCopyBase = true;
            break;
        }
    }
    const b8 hasMoveOnlyBase = layoutAnalyzer.classInheritsMoveOnly(decl);

    b8 hasUserConstructor = false;
    b8 hasUserDestructor = false;
    b8 hasUserArenaCopyCtor = false;
    b8 hasUserAssignOp = false;
    for(const MethodDecl* m : decl.methods){
        if(!m)
            continue;
        hasUserDestructor |= m->isDestructor;
        if(m->isConstructor){
            hasUserConstructor = true;
            if(m->params.size() == 1u && m->params[0].type && m->params[0].mode == ParamPassingMode::Const && m_symbols.resolveBaseTypeName(m->params[0].type->name) == decl.name)
                hasUserArenaCopyCtor = true;
        }
        if(m->isOperator && OperatorSemantics::MapOperatorSymbolToTokenType(m->name) == TokenType::Equal)
            hasUserAssignOp = true;
    }

    if(!hasUserDestructor){
        const b8 hasPolymorphicBase = m_symbols.hasPolymorphicBase(decl);
        b8 hasUnwindingMemberDtor = false;
        if(decl.isExtensible || hasPolymorphicBase){
            for(const FieldDecl* field : orderedFields){
                if(!field || field->isStatic || !field->type)
                    continue;
                const TypeRef* unwrappedFieldType = m_symbols.unwrapTypeAlias(field->type);
                const MStringView fieldBase = unwrappedFieldType ? m_symbols.resolveBaseTypeName(unwrappedFieldType->name) : MStringView{};
                if(const ClassDecl* fieldCls = m_symbols.findClass(fieldBase); fieldCls && !fieldCls->isExtern){
                    for(const MethodDecl* fm : fieldCls->methods){
                        if(fm && fm->isDestructor && fm->allowsCppUnwind){
                            hasUnwindingMemberDtor = true;
                            break;
                        }
                    }
                }
                if(hasUnwindingMemberDtor)
                    break;
            }
        }
        if(decl.isExtensible){
            out.append("public:\r\n    virtual ~").append(decl.name).append("()noexcept");
            if(hasPolymorphicBase)
                out.append(" override");
            out.append(hasUnwindingMemberDtor ? "{}\r\n" : " = default;\r\n");
        }
        else if(hasPolymorphicBase && hasUnwindingMemberDtor){
            out.append("public:\r\n    virtual ~").append(decl.name).append("()noexcept override{}\r\n");
        }
    }

    const auto emitDeletedSpecialMembers = [&](const b8 emitCopy, const b8 emitMove, const b8 isAssign){
        const MStringView opPrefix = isAssign ? "& operator=(" : "(";
        if(emitCopy){
            out.append("    ");
            out.append(decl.name.data(), decl.name.size());
            out.append(opPrefix.data(), opPrefix.size());
            out.append("const ");
            out.append(decl.name.data(), decl.name.size());
            out.append("&) = delete;\r\n");
        }
        if(emitMove){
            out.append("    ");
            out.append(decl.name.data(), decl.name.size());
            out.append(opPrefix.data(), opPrefix.size());
            out.append(decl.name.data(), decl.name.size());
            out.append("&&) = delete;\r\n");
        }
    };

    const b8 hasMotherArenaMember = decl.canBorrowMotherArena() && classNeedsArena;
    if(decl.usesStaticClassArena()){
        out.append("private:\r\n");
        out.append("    inline static ::NWB::Core::Alloc::GlobalArena s_ClassArena{::Name(\"");
        out.append(decl.name.data(), decl.name.size());
        out.append("\")};\r\n\r\n");
        out.append("public:\r\n");
        out.append("    [[nodiscard]] ::ArenaBase& __adhdOwnerArena()const noexcept{ return static_cast<::ArenaBase&>(s_ClassArena); }\r\n\r\n");
    }

    if(hasMotherArenaMember){
        out.append("public:\r\n");
        out.append("    using uses_leading_arena_t = ::ArenaBase;\r\n");
        out.append("    [[nodiscard]] ::ArenaBase& __adhdOwnerArena()const noexcept{ return (*this->__adhd_arena); }\r\n\r\n");
        out.append("private:\r\n");
        out.append("    ::NotNull<::ArenaBase*> __adhd_arena;\r\n\r\n");

        const b8 canCopy = layoutAnalyzer.isClassCopyConstructible(decl, orderedFields);
        const b8 canMove = layoutAnalyzer.isClassMoveConstructible(decl, orderedFields);
        const b8 canCopyAssign = canCopy && layoutAnalyzer.isClassCopyAssignable(decl, orderedFields);
        const b8 canMoveAssign = canMove && layoutAnalyzer.isClassMoveAssignable(decl, orderedFields);

        const b8 nothrowDefaultCtor = layoutAnalyzer.isClassNothrowDefaultConstructible(decl, orderedFields);

        if(!hasUserConstructor || canCopy || canMove || hasNoCopyBase || hasMoveOnlyBase || ((canCopyAssign || canMoveAssign) && !hasUserAssignOp)){
            out.append("public:\r\n");
            if(!hasUserConstructor){
                out.append("    explicit ");
                out.append(decl.name.data(), decl.name.size());
                out.append("(::ArenaBase& ");
                out.append(CodegenSymbols::s_MotherArenaVar.data(), CodegenSymbols::s_MotherArenaVar.size());
                out.append(nothrowDefaultCtor ? ")noexcept : " : ") : ");
                if(decl.concreteBase && decl.concreteBase->canBorrowMotherArena() && decl.concreteBase->needsClassArena)
                    out.append(decl.concreteBase->name).append("(").append(CodegenSymbols::s_MotherArenaVar).append("), ");
                if(!decl.systemTypeName.empty()){
                    if(const ClassRoleContractInfo* sysContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::System)){
                        out.append(sysContract->cppBaseTypeOrTemplate.data(), sysContract->cppBaseTypeOrTemplate.size());
                        out.push_back('(');
                        out.append(CodegenSymbols::s_MotherArenaVar.data(), CodegenSymbols::s_MotherArenaVar.size());
                        out.append("), ");
                    }
                }
                out.append(CodegenSymbols::s_MemberArenaVar.data(), CodegenSymbols::s_MemberArenaVar.size());
                out.push_back('(');
                out.append(CodegenSymbols::s_MakeNotNullFunc.data(), CodegenSymbols::s_MakeNotNullFunc.size());
                out.append("(&");
                out.append(CodegenSymbols::s_MotherArenaVar.data(), CodegenSymbols::s_MotherArenaVar.size());
                out.append(")){}\r\n");
                if(!decl.assetTypeName.empty()){
                    out.append("    ");
                    out.append(decl.name.data(), decl.name.size());
                    out.append("(::ArenaBase& __adhd_mother_arena, const ::Name& __adhd_virtual_path)noexcept : ");
                    __hidden_adhd_header_emitter_class::EmitTypedAssetBaseType(out, decl, m_symbols, m_typeEmitter);
                    out.append("(__adhd_virtual_path), __adhd_arena(::MakeNotNull(&__adhd_mother_arena)){}\r\n");
                }
            }
            if(canCopy || canMove){
                out.append("    ");
                out.append(decl.name.data(), decl.name.size());
                out.append("(const ");
                out.append(decl.name.data(), decl.name.size());
                out.append(canCopy ? "&) = default;\r\n" : "&) = delete;\r\n");

                if(canMove){
                    out.append("    ");
                    out.append(decl.name.data(), decl.name.size());
                    out.append("(");
                    out.append(decl.name.data(), decl.name.size());
                    out.append("&&)noexcept = default;\r\n");
                }
                else{
                    emitDeletedSpecialMembers(false, true, false);
                }

                const auto emitRebindCtor = [&](const b8 isMove){
                    out.append("    ");
                    out.append(decl.name.data(), decl.name.size());
                    out.append("(::ArenaBase& __adhd_mother_arena, ");
                    if(orderedFields.empty() && decl.assetTypeName.empty())
                        out.append("[[maybe_unused]] ");
                    if(!isMove)
                        out.append("const ");
                    out.append(decl.name.data(), decl.name.size());
                    out.append(isMove ? "&& __adhd_rhs) : " : "& __adhd_rhs) : ");
                    if(!decl.assetTypeName.empty()){
                        __hidden_adhd_header_emitter_class::EmitTypedAssetBaseType(out, decl, m_symbols, m_typeEmitter);
                        out.append("(__adhd_rhs.virtualPath()), ");
                    }
                    out.append("__adhd_arena(::MakeNotNull(&__adhd_mother_arena))");
                    for(const FieldDecl* field : orderedFields){
                        if(!field || !field->type)
                            continue;
                        out.append(", ");
                        out.append(field->name.data(), field->name.size());
                        if(m_symbols.resolveRefMode(field->type) != ParamPassingMode::None){
                            out.append("(__adhd_rhs.");
                            out.append(field->name.data(), field->name.size());
                            out.push_back(')');
                        }
                        else{
                            out.append("(::AdhdRebindConstruct<");
                            m_typeEmitter.emitTypeCpp(out, *field->type);
                            out.append(">(__adhd_mother_arena, ");
                            if(isMove)
                                out.append("::Move(");
                            out.append("__adhd_rhs.");
                            out.append(field->name.data(), field->name.size());
                            if(isMove)
                                out.push_back(')');
                            out.append("))");
                        }
                    }
                    out.append("{}\r\n");
                };

                if(canCopy && !hasUserArenaCopyCtor)
                    emitRebindCtor(false);
                if(canMove)
                    emitRebindCtor(true);
            }
            else if(hasNoCopyBase || hasMoveOnlyBase){
                emitDeletedSpecialMembers(true, true, false);
            }
            if((canCopyAssign || canMoveAssign) && !hasUserAssignOp){
                const auto emitAssignOp = [&](const b8 isMove){
                    out.append("    ");
                    out.append(decl.name.data(), decl.name.size());
                    out.append("& operator=(");
                    if(!isMove)
                        out.append("const ");
                    out.append(decl.name.data(), decl.name.size());
                    out.append(isMove ? "&& __adhd_rhs){\r\n" : "& __adhd_rhs){\r\n");
                    if(!orderedFields.empty() || !decl.assetTypeName.empty()){
                        out.append("        if(this != &__adhd_rhs){\r\n");
                        if(!decl.assetTypeName.empty()){
                            const ClassRoleContractInfo* assetContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Asset);
                            const MStringView assetBaseCpp = assetContract ? CppTypeEmitter::MapBuiltinCppType(assetContract->implicitInterfaceAdhdName) : MStringView{};
                            out.append("            static_cast<");
                            out.append(assetBaseCpp.data(), assetBaseCpp.size());
                            out.append("&>(*this) = __adhd_rhs;\r\n");
                        }
                        for(const FieldDecl* field : orderedFields){
                            if(!field || !field->type)
                                continue;
                            if(m_symbols.resolveRefMode(field->type) != ParamPassingMode::None){
                                out.append("            this->");
                                out.append(field->name.data(), field->name.size());
                                out.append(" = __adhd_rhs.");
                                out.append(field->name.data(), field->name.size());
                                out.append(";\r\n");
                                continue;
                            }
                            if(layoutAnalyzer.isArenaBackedValueWrapper(*field->type))
                                out.append("            ::AdhdAssignWrapped((*this->__adhd_arena), this->");
                            else
                                out.append("            ::AdhdAssign(this->");
                            out.append(field->name.data(), field->name.size());
                            out.append(", ");
                            if(isMove)
                                out.append("::Move(");
                            out.append("__adhd_rhs.");
                            out.append(field->name.data(), field->name.size());
                            if(isMove)
                                out.push_back(')');
                            out.append(");\r\n");
                        }
                        out.append("        }\r\n");
                    }
                    else{
                        out.append("        (void)__adhd_rhs;\r\n");
                    }
                    out.append("        return *this;\r\n    }\r\n");
                };
                if(canCopyAssign)
                    emitAssignOp(false);
                else
                    emitDeletedSpecialMembers(true, false, true);
                if(canMoveAssign)
                    emitAssignOp(true);
                else
                    emitDeletedSpecialMembers(false, true, true);
            }
            else if((hasNoCopyBase || hasMoveOnlyBase) && !hasUserAssignOp){
                emitDeletedSpecialMembers(true, true, true);
            }
            if(!decl.methods.empty())
                out.append("\r\n");
        }
    }
    else if(!decl.assetTypeName.empty()){
        if(!hasUserConstructor){
            out.append("public:\r\n");
            out.append("    ");
            out.append(decl.name.data(), decl.name.size());
            out.append("()noexcept = default;\r\n");
            out.append("    explicit ");
            out.append(decl.name.data(), decl.name.size());
            out.append("(const ::Name& __adhd_virtual_path)noexcept : ");
            __hidden_adhd_header_emitter_class::EmitTypedAssetBaseType(out, decl, m_symbols, m_typeEmitter);
            out.append("(__adhd_virtual_path){}\r\n");
            out.append("    explicit ");
            out.append(decl.name.data(), decl.name.size());
            out.append("(::ArenaBase& __adhd_mother_arena)noexcept{ (void)__adhd_mother_arena; }\r\n");
            out.append("    ");
            out.append(decl.name.data(), decl.name.size());
            out.append("(::ArenaBase& __adhd_mother_arena, const ::Name& __adhd_virtual_path)noexcept : ");
            __hidden_adhd_header_emitter_class::EmitTypedAssetBaseType(out, decl, m_symbols, m_typeEmitter);
            out.append("(__adhd_virtual_path){ (void)__adhd_mother_arena; }\r\n");
            if(!decl.methods.empty())
                out.append("\r\n");
        }
    }
    else if(hasNoCopyBase || hasMoveOnlyBase){
        out.append("public:\r\n");
        if(!hasUserConstructor && decl.systemTypeName.empty() && !decl.isLogic && !decl.isSubsystem){
            out.append("    ");
            out.append(decl.name.data(), decl.name.size());
            out.append("() = default;\r\n");
        }
        const b8 canMove = hasMoveOnlyBase && layoutAnalyzer.isClassMoveConstructible(decl, orderedFields);
        emitDeletedSpecialMembers(true, !canMove, false);
        if(canMove)
            out.append("    ").append(decl.name).append("(").append(decl.name).append("&&)noexcept = default;\r\n");
        if(!hasUserAssignOp){
            const b8 canMoveAssign = canMove && layoutAnalyzer.isClassMoveAssignable(decl, orderedFields);
            emitDeletedSpecialMembers(true, !canMoveAssign, true);
            if(canMoveAssign)
                out.append("    ").append(decl.name).append("& operator=(").append(decl.name).append("&&)noexcept = default;\r\n");
        }
        if(!decl.methods.empty())
            out.append("\r\n");
    }

    for(const MethodDecl* method : decl.methods){
        if(!method || method->isGpuOnly || method->isSynthesizedMaterialMethod || method->numericSpecialization)
            continue;
        __hidden_adhd_header_emitter_class::EmitAccessSpecifier(out, method->access, false);

        if(!method->templateParams.empty() || method->hasSynthesizedArenaParams){
            m_typeEmitter.emitCallableTemplateHeaderCpp(out, *method, true);
            out.append("    ");
        }
        const b8 deferBody = (decl.templateParams.empty() && !forceInlineBody && ShouldDeferMethodBody(*method))
            || (!m_sourceEmitter.activeTemplateArgs().empty() && method->containsGpuFor());
        const b8 emitInlineBody = !deferBody && (forceInlineBody || method->isInline || !method->templateParams.empty());
        m_typeEmitter.emitMethodSignature(out, &decl, *method, true, classNeedsArena);
        if(emitInlineBody && method->hasBody){
            if(method->isConstructor)
                m_sourceEmitter.emitConstructorNotNullInitializers(out, orderedFields, *method);
            out.append("{\r\n");
            const MethodDecl* body = method;
            if(method->templateParams.empty() && !m_sourceEmitter.activeTemplateArgs().empty()){
                for(const MethodDecl* candidate : decl.methods){
                    const NumericMethodSpecialization* spec = candidate ? candidate->numericSpecialization : nullptr;
                    if(spec && spec->origin == method && TypeComparator(m_symbols).areTemplateArgListsEqual(spec->owner.templateArgs, m_sourceEmitter.activeTemplateArgs())){
                        body = candidate;
                        break;
                    }
                }
            }
            m_sourceEmitter.emitMethodBodyBlock(out, *body, 2u);
            out.append("    }\r\n");
        }
        else{
            out.append(";\r\n");
        }
    }
}

void HeaderEmitter::emitClassFieldsCpp(MString& out, const ClassDecl& decl, const Span<const FieldDecl* const> orderedFields)const{
    const b8 prevInFieldInit = m_sourceEmitter.inFieldInitializer();
    m_sourceEmitter.setInFieldInitializer(true);
    const MStringView arenaExpr = decl.usesStaticClassArena()
        ? MStringView("static_cast<::ArenaBase&>(s_ClassArena)")
        : MStringView("(*this->__adhd_arena)");
    const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
    for(const FieldDecl* field : orderedFields){
        if(!field || !field->type)
            continue;
        __hidden_adhd_header_emitter_class::EmitAccessSpecifier(out, field->access, true);

        m_typeEmitter.emitTypeCpp(out, *field->type);
        out.push_back(' ');
        out.append(field->name.data(), field->name.size());
        const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(field->type);
        if(field->defaultExpr){
            if(fieldRefMode != ParamPassingMode::None){
                out.append(" = ::MakeNotNull(::AddressOf(");
                m_sourceEmitter.emitExpr(out, *field->defaultExpr);
                out.append("))");
            }
            else if(field->usesClassArena && field->defaultExpr->kind == ExprKind::StringLiteral){
                if(field->arenaFirstDefaultInit){
                    out.push_back('{');
                    out.append(arenaExpr.data(), arenaExpr.size());
                    out.append(", ");
                    m_sourceEmitter.emitExpr(out, *field->defaultExpr);
                    out.push_back('}');
                }
                else{
                    out.push_back('{');
                    m_sourceEmitter.emitExpr(out, *field->defaultExpr);
                    out.append(", ");
                    out.append(arenaExpr.data(), arenaExpr.size());
                    out.push_back('}');
                }
            }
            else{
                out.append(" = ");
                m_sourceEmitter.emitExpr(out, *field->defaultExpr);
            }
        }
        else if(field->hasCtorInit){
            const MStringView baseFieldType = m_symbols.resolveBaseTypeName(field->type->name);
            if(SymbolTable::IsSimdRegisterType(baseFieldType)){
                out.append(" = ");
                SimdConstructorEmitter(m_sourceEmitter, out, baseFieldType, field->ctorArgs).emit();
            }
            else{
                ConstructorArgumentEmitter(m_sourceEmitter).emit(out, baseFieldType, field->ctorArgs, field->usesClassArena ? arenaExpr : MStringView{}, true, true);
            }
        }
        else if(field->usesClassArena && m_symbols.isSelfDefaultedType(*field->type, &decl)){
            if(layoutAnalyzer.isFixedArrayNeedingArenaDefaultInit(*field->type)){
                out.append(" = ::AdhdDefaultConstructInArena<");
                m_typeEmitter.emitTypeCpp(out, *field->type);
                out.append(">(");
                out.append(arenaExpr.data(), arenaExpr.size());
                out.push_back(')');
            }
            else{
                out.push_back('{');
                out.append(arenaExpr.data(), arenaExpr.size());
                out.push_back('}');
            }
        }
        else if(fieldRefMode == ParamPassingMode::None){
            const MStringView baseFieldType = m_symbols.resolveBaseTypeName(field->type->name);
            if(
                decl.isMaterialStruct()
                || NeedsBraceDefaultFieldInit(baseFieldType)
                || SymbolTable::IsSimdType(baseFieldType)
                || SymbolTable::IsUnalignedVectorType(baseFieldType)
                || m_symbols.isEnumType(baseFieldType)
                || ((field->type->nestedMemberName.empty() ? m_symbols.findClass(baseFieldType) : m_symbols.findClassForTypeRef(*field->type)) != nullptr && m_symbols.isSelfDefaultedType(*field->type))
            )
                out.append("{}");
        }
        out.append(";\r\n");
    }
    m_sourceEmitter.setInFieldInitializer(prevInFieldInit);
}

void HeaderEmitter::emitMaterialHostHelpersCpp(MString& out, const ClassDecl& decl)const{
    auto emitFieldPackStmt = [&](
        const ExtractedMaterialField& field,
        const MStringView valExpr,
        const MStringView indentStr
    ){
        out.append(indentStr.data(), indentStr.size());
        switch(field.fieldType){
        case MaterialFieldType::b8:
            out.append("outBytes.data()[");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u] = (").append(valExpr).append(") ? 1u : 0u;\r\n");
            break;
        case MaterialFieldType::b8x2:
        case MaterialFieldType::b8x3:
        case MaterialFieldType::b8x4:{
            const u32 comps = MaterialMetadataExtractor::FieldComponentCount(field.fieldType);
            out.append("for(::u32 __adhd_bi = 0u; __adhd_bi < ");
            AppendUnsignedDecimal(out, comps);
            out.append("u; ++__adhd_bi){ outBytes.data()[");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u + __adhd_bi] = (").append(valExpr).append(").raw[__adhd_bi] ? 1u : 0u; }\r\n");
            break;
        }
        case MaterialFieldType::SampledImage2D:
        case MaterialFieldType::Sampler:
            out.append("::std::memcpy(outBytes.data() + ");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u, &(").append(valExpr).append(").slot, 4u);\r\n");
            break;
        case MaterialFieldType::f32x4:
            if(field.typeName == "VectorSingle"){
                out.append("{ ::Float4 __adhd_mat_v; ::StoreFloat(").append(valExpr).append(", __adhd_mat_v); ::std::memcpy(outBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, __adhd_mat_v.raw, 16u); }\r\n");
            }
            else{
                out.append("::std::memcpy(outBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, &(").append(valExpr).append("), 16u);\r\n");
            }
            break;
        case MaterialFieldType::f16x4:
            if(field.typeName == "VectorHalf"){
                out.append("{ const ::Half4 __adhd_mat_h = ::Half4::FromFloatVec(").append(valExpr).append("); ::std::memcpy(outBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, __adhd_mat_h.raw, 8u); }\r\n");
            }
            else{
                out.append("::std::memcpy(outBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, &(").append(valExpr).append("), 8u);\r\n");
            }
            break;
        default:
            out.append("::std::memcpy(outBytes.data() + ");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u, &(").append(valExpr).append("), ");
            AppendUnsignedDecimal(out, field.byteSize);
            out.append("u);\r\n");
            break;
        }
    };

    auto emitFieldUnpackStmt = [&](
        const ExtractedMaterialField& field,
        const MStringView fieldExpr,
        const MStringView indentStr
    ){
        out.append(indentStr.data(), indentStr.size());
        switch(field.fieldType){
        case MaterialFieldType::b8:
            out.append(fieldExpr).append(" = (inBytes.data()[");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u] != 0u);\r\n");
            break;
        case MaterialFieldType::b8x2:
        case MaterialFieldType::b8x3:
        case MaterialFieldType::b8x4:{
            const u32 comps = MaterialMetadataExtractor::FieldComponentCount(field.fieldType);
            out.append("for(::u32 __adhd_bi = 0u; __adhd_bi < ");
            AppendUnsignedDecimal(out, comps);
            out.append("u; ++__adhd_bi){ ").append(fieldExpr).append(".raw[__adhd_bi] = (inBytes.data()[");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u + __adhd_bi] != 0u); }\r\n");
            break;
        }
        case MaterialFieldType::SampledImage2D:
        case MaterialFieldType::Sampler:
            out.append("::std::memcpy(&(").append(fieldExpr).append(").slot, inBytes.data() + ");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u, 4u);\r\n");
            break;
        case MaterialFieldType::f32x4:
            if(field.typeName == "VectorSingle"){
                out.append("{ ::Float4 __adhd_mat_v{}; ::std::memcpy(__adhd_mat_v.raw, inBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, 16u); ").append(fieldExpr).append(" = ::LoadFloat(__adhd_mat_v); }\r\n");
            }
            else{
                out.append("::std::memcpy(&(").append(fieldExpr).append("), inBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, 16u);\r\n");
            }
            break;
        case MaterialFieldType::f16x4:
            if(field.typeName == "VectorHalf"){
                out.append("{ ::Half4 __adhd_mat_h{}; ::std::memcpy(__adhd_mat_h.raw, inBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, 8u); ").append(fieldExpr).append(" = __adhd_mat_h.toFloatVec(); }\r\n");
            }
            else{
                out.append("::std::memcpy(&(").append(fieldExpr).append("), inBytes.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, 8u);\r\n");
            }
            break;
        default:
            out.append("::std::memcpy(&(").append(fieldExpr).append("), inBytes.data() + ");
            AppendUnsignedDecimal(out, field.offset);
            out.append("u, ");
            AppendUnsignedDecimal(out, field.byteSize);
            out.append("u);\r\n");
            break;
        }
    };

    MVector<ParseError> unusedErrors(m_arena);
    if(decl.isMaterialBlock()){
        ExtractedMaterialBlock blk(m_arena);
        if(!MaterialMetadataExtractor::ExtractBlock(decl, decl.name, 0u, m_symbols, m_arena, blk, unusedErrors))
            return;

        out.append("\r\npublic:\r\n");
        out.append("    static constexpr ::u32 s_MaterialBlockByteSize = ");
        AppendUnsignedDecimal(out, blk.byteSize);
        out.append("u;\r\n");
        out.append("    [[nodiscard]] constexpr ::u32 materialBlockByteSize()const noexcept{ return s_MaterialBlockByteSize; }\r\n");
        out.append("    [[nodiscard]] ::b8 packMaterialBytes(const ::Span<::u8> outBytes)const noexcept{\r\n");
        out.append("        if(outBytes.size() < s_MaterialBlockByteSize)\r\n            return false;\r\n");
        if(blk.byteSize > 0u){
            out.append("        ::std::memset(outBytes.data(), 0, s_MaterialBlockByteSize);\r\n");
            for(const ExtractedMaterialField& field : blk.fields){
                MString valExpr("this->", m_arena);
                valExpr.append(field.name.data(), field.name.size());
                emitFieldPackStmt(field, MStringView(valExpr.data(), valExpr.size()), "        ");
            }
        }
        else{
            out.append("        (void)outBytes;\r\n");
        }
        out.append("        return true;\r\n    }\r\n");
        out.append("    [[nodiscard]] ::b8 unpackMaterialBytes(const ::Span<const ::u8> inBytes)noexcept{\r\n");
        out.append("        if(inBytes.size() < s_MaterialBlockByteSize)\r\n            return false;\r\n");
        if(blk.byteSize > 0u){
            for(const ExtractedMaterialField& field : blk.fields){
                MString fieldExpr("this->", m_arena);
                fieldExpr.append(field.name.data(), field.name.size());
                emitFieldUnpackStmt(field, MStringView(fieldExpr.data(), fieldExpr.size()), "        ");
            }
        }
        else{
            out.append("        (void)inBytes;\r\n");
        }
        out.append("        return true;\r\n    }\r\n");
        return;
    }

    if(decl.isMaterialMutablePatch){
        if(!decl.materialSourceClass)
            return;
        ExtractedMaterialBlock blk(m_arena);
        if(!MaterialMetadataExtractor::ExtractBlock(*decl.materialSourceClass, decl.materialSourceClass->name, 0u, m_symbols, m_arena, blk, unusedErrors))
            return;

        out.append("\r\npublic:\r\n");
        out.append("    static constexpr ::u32 s_MaterialBlockByteSize = ");
        AppendUnsignedDecimal(out, blk.byteSize);
        out.append("u;\r\n");
        out.append("    [[nodiscard]] constexpr ::u32 materialBlockByteSize()const noexcept{ return s_MaterialBlockByteSize; }\r\n");
        out.append("    [[nodiscard]] ::b8 hasAnyOverride()const noexcept{\r\n        return false");
        for(const ExtractedMaterialField& field : blk.fields){
            out.append("\r\n            || this->");
            out.append(field.name.data(), field.name.size());
            out.append(".has_value()");
        }
        out.append(";\r\n    }\r\n");
        out.append("    [[nodiscard]] ::b8 packPatchBytes(const ::Span<::u8> outBytes, const ::Span<::u8> outMask)const noexcept{\r\n");
        out.append("        if(outBytes.size() < s_MaterialBlockByteSize || outMask.size() < s_MaterialBlockByteSize)\r\n            return false;\r\n");
        if(blk.fields.empty()){
            out.append("        (void)outBytes;\r\n        (void)outMask;\r\n");
        }
        else{
            for(const ExtractedMaterialField& field : blk.fields){
                out.append("        if(this->");
                out.append(field.name.data(), field.name.size());
                out.append(".has_value()){\r\n");
                MString valExpr(m_arena);
                if(field.typeName == "VectorSingle"){
                    valExpr.append("this->");
                    valExpr.append(field.name.data(), field.name.size());
                    valExpr.append("->value");
                }
                else{
                    valExpr.append("*this->");
                    valExpr.append(field.name.data(), field.name.size());
                }
                emitFieldPackStmt(field, MStringView(valExpr.data(), valExpr.size()), "            ");
                out.append("            ::std::memset(outMask.data() + ");
                AppendUnsignedDecimal(out, field.offset);
                out.append("u, 0xff, ");
                AppendUnsignedDecimal(out, field.byteSize);
                out.append("u);\r\n        }\r\n");
            }
        }
        out.append("        return true;\r\n    }\r\n");
        return;
    }

    if(decl.isMaterialInterface){
        ExtractedMaterialInterface extracted(m_arena);
        if(!MaterialMetadataExtractor::ExtractInterface(decl, m_symbols, m_arena, extracted, unusedErrors))
            return;

        out.append("\r\npublic:\r\n");
        out.append("    static constexpr ::u64 s_MaterialTypedLayoutHash = ");
        AppendUnsignedDecimal(out, extracted.typedLayoutHash);
        out.append("ull;\r\n");
        out.append("    static constexpr ::u32 s_MaterialConstantByteSize = ");
        AppendUnsignedDecimal(out, extracted.constantByteSize);
        out.append("u;\r\n");
        out.append("    static constexpr ::u32 s_MaterialMutableByteSize = ");
        AppendUnsignedDecimal(out, extracted.mutableByteSize);
        out.append("u;\r\n");
        out.append("    static constexpr ::b8 s_HasMutableBlocks = ");
        out.append(extracted.hasMutableBlocks ? "true;\r\n" : "false;\r\n");
        out.append("    [[nodiscard]] constexpr ::u64 materialTypedLayoutHash()const noexcept{ return s_MaterialTypedLayoutHash; }\r\n");
        out.append("    [[nodiscard]] constexpr ::u32 materialConstantByteSize()const noexcept{ return s_MaterialConstantByteSize; }\r\n");
        out.append("    [[nodiscard]] constexpr ::u32 materialMutableByteSize()const noexcept{ return s_MaterialMutableByteSize; }\r\n");

        auto emitRegionPack = [&](const MStringView fnName, const MaterialBlockClassKind::Enum kind, const MStringView sizeConstName, const u32 regionBytes){
            out.append("    [[nodiscard]] ::b8 ").append(fnName).append("(const ::Span<::u8> outBytes)const noexcept{\r\n");
            out.append("        if(outBytes.size() < ").append(sizeConstName).append(")\r\n            return false;\r\n");
            if(regionBytes == 0u){
                out.append("        (void)outBytes;\r\n");
            }
            else{
                for(const ExtractedMaterialBlock& blk : extracted.blocks){
                    if(blk.blockClass != kind)
                        continue;
                    out.append("        if(!this->").append(blk.name).append(".packMaterialBytes(::Span<::u8>(outBytes.data() + ");
                    AppendUnsignedDecimal(out, blk.storageByteBegin);
                    out.append("u, ");
                    AppendUnsignedDecimal(out, blk.byteSize);
                    out.append("u)))\r\n            return false;\r\n");
                }
            }
            out.append("        return true;\r\n    }\r\n");
        };
        auto emitRegionUnpack = [&](const MStringView fnName, const MaterialBlockClassKind::Enum kind, const MStringView sizeConstName, const u32 regionBytes){
            out.append("    [[nodiscard]] ::b8 ").append(fnName).append("(const ::Span<const ::u8> inBytes)noexcept{\r\n");
            out.append("        if(inBytes.size() < ").append(sizeConstName).append(")\r\n            return false;\r\n");
            if(regionBytes == 0u){
                out.append("        (void)inBytes;\r\n");
            }
            else{
                for(const ExtractedMaterialBlock& blk : extracted.blocks){
                    if(blk.blockClass != kind)
                        continue;
                    out.append("        if(!this->").append(blk.name).append(".unpackMaterialBytes(::Span<const ::u8>(inBytes.data() + ");
                    AppendUnsignedDecimal(out, blk.storageByteBegin);
                    out.append("u, ");
                    AppendUnsignedDecimal(out, blk.byteSize);
                    out.append("u)))\r\n            return false;\r\n");
                }
            }
            out.append("        return true;\r\n    }\r\n");
        };

        emitRegionPack("packConstantBytes", MaterialBlockClassKind::MaterialConstant, "s_MaterialConstantByteSize", extracted.constantByteSize);
        emitRegionUnpack("unpackConstantBytes", MaterialBlockClassKind::MaterialConstant, "s_MaterialConstantByteSize", extracted.constantByteSize);
        emitRegionPack("packMutableBytes", MaterialBlockClassKind::MaterialMutable, "s_MaterialMutableByteSize", extracted.mutableByteSize);
        emitRegionUnpack("unpackMutableBytes", MaterialBlockClassKind::MaterialMutable, "s_MaterialMutableByteSize", extracted.mutableByteSize);
        return;
    }

    if(decl.isMaterialInterfacePatch){
        if(!decl.materialSourceClass)
            return;
        ExtractedMaterialInterface extracted(m_arena);
        if(!MaterialMetadataExtractor::ExtractInterface(*decl.materialSourceClass, m_symbols, m_arena, extracted, unusedErrors))
            return;

        out.append("\r\npublic:\r\n");
        out.append("    using InterfaceType = ");
        out.append(decl.materialSourceClass->name.data(), decl.materialSourceClass->name.size());
        out.append(";\r\n");
        out.append("    static constexpr ::u64 s_MaterialTypedLayoutHash = ");
        AppendUnsignedDecimal(out, extracted.typedLayoutHash);
        out.append("ull;\r\n");
        out.append("    static constexpr ::u32 s_MaterialMutableByteSize = ");
        AppendUnsignedDecimal(out, extracted.mutableByteSize);
        out.append("u;\r\n");
        out.append("    [[nodiscard]] constexpr ::u64 materialTypedLayoutHash()const noexcept{ return s_MaterialTypedLayoutHash; }\r\n");
        out.append("    [[nodiscard]] constexpr ::u32 materialMutableByteSize()const noexcept{ return s_MaterialMutableByteSize; }\r\n");
        out.append("    [[nodiscard]] ::b8 hasAnyOverride()const noexcept{\r\n        return false");
        for(const ExtractedMaterialBlock& blk : extracted.blocks){
            if(blk.blockClass != MaterialBlockClassKind::MaterialMutable)
                continue;
            out.append("\r\n            || this->");
            out.append(blk.name.data(), blk.name.size());
            out.append(".hasAnyOverride()");
        }
        out.append(";\r\n    }\r\n");
        out.append("    [[nodiscard]] ::b8 packMutablePatch(const ::Span<::u8> outBytes, const ::Span<::u8> outMask)const noexcept{\r\n");
        out.append("        if(outBytes.size() < s_MaterialMutableByteSize || outMask.size() < s_MaterialMutableByteSize)\r\n            return false;\r\n");
        if(extracted.mutableByteSize == 0u){
            out.append("        (void)outBytes;\r\n        (void)outMask;\r\n");
        }
        else{
            for(const ExtractedMaterialBlock& blk : extracted.blocks){
                if(blk.blockClass != MaterialBlockClassKind::MaterialMutable)
                    continue;
                out.append("        if(!this->").append(blk.name).append(".packPatchBytes(::Span<::u8>(outBytes.data() + ");
                AppendUnsignedDecimal(out, blk.storageByteBegin);
                out.append("u, ");
                AppendUnsignedDecimal(out, blk.byteSize);
                out.append("u), ::Span<::u8>(outMask.data() + ");
                AppendUnsignedDecimal(out, blk.storageByteBegin);
                out.append("u, ");
                AppendUnsignedDecimal(out, blk.byteSize);
                out.append("u)))\r\n            return false;\r\n");
            }
        }
        out.append("        return true;\r\n    }\r\n");
    }
}

b8 HeaderEmitter::TryResolveGpuPushConstantSimdStorage(
    const MStringView baseName,
    MString& ownedTypeBuf,
    GpuPushConstantSimdStorage& out
){
    if(baseName == "VectorSingle"){
        out = GpuPushConstantSimdStorage{ "::Float4U", {}, "::StoreFloat" };
        return true;
    }
    if(baseName == "VectorDouble"){
        out = GpuPushConstantSimdStorage{ "::Double4U", {}, "::StoreDouble" };
        return true;
    }
    if(baseName == "MatrixSingle"){
        out = GpuPushConstantSimdStorage{ "::Float44U", {}, "::StoreFloat" };
        return true;
    }
    if(baseName == "MatrixDouble"){
        out = GpuPushConstantSimdStorage{ "::Double44U", {}, "::StoreDouble" };
        return true;
    }
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(baseName); vecInfo && !vecInfo->isMixed && !vecInfo->loadCppFunc.empty() && !vecInfo->storeCppFunc.empty()){
        ownedTypeBuf.assign("::");
        ownedTypeBuf.append(vecInfo->cppExportName.data(), vecInfo->cppExportName.size());
        ownedTypeBuf.push_back('U');
        out = GpuPushConstantSimdStorage{ MStringView(ownedTypeBuf.data(), ownedTypeBuf.size()), vecInfo->loadCppFunc, vecInfo->storeCppFunc };
        return true;
    }
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseName); matInfo && matInfo->byteAlign > 8u && !matInfo->loadCppFunc.empty() && !matInfo->storeCppFunc.empty()){
        ownedTypeBuf.assign("::");
        ownedTypeBuf.append(matInfo->cppExportName.data(), matInfo->cppExportName.size());
        ownedTypeBuf.push_back('U');
        out = GpuPushConstantSimdStorage{ MStringView(ownedTypeBuf.data(), ownedTypeBuf.size()), matInfo->loadCppFunc, matInfo->storeCppFunc };
        return true;
    }
    return false;
}

b8 HeaderEmitter::EmitGpuScalarFieldTransferCpp(
    const SymbolTable& symbols,
    const TypeRef& typeRef,
    const usize constOff,
    const MStringView dynOffExpr,
    const MStringView fieldExpr,
    const MStringView indentStr,
    const b8 isPack,
    const u32 depth,
    MString& out,
    MetaArena& arena
){
    if(depth > 16u)
        return false;
    const TypeRef* unw = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& eff = unw ? *unw : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);

    auto appendOffsetExpr = [&](MString& dst){
        if(dynOffExpr.empty()){
            AppendUnsignedDecimal(dst, static_cast<u32>(constOff));
            dst.push_back('u');
            return;
        }
        if(constOff == 0u){
            dst.append(dynOffExpr.data(), dynOffExpr.size());
            return;
        }
        dst.append("(");
        AppendUnsignedDecimal(dst, static_cast<u32>(constOff));
        dst.append("u + ");
        dst.append(dynOffExpr.data(), dynOffExpr.size());
        dst.push_back(')');
    };

    MString offStr(arena);
    appendOffsetExpr(offStr);
    const MStringView offView(offStr.data(), offStr.size());

    if(baseName == "b8"){
        out.append(indentStr.data(), indentStr.size());
        if(isPack)
            out.append("{ const ::u32 __adhd_sb = (").append(fieldExpr).append(") ? 1u : 0u; ::std::memcpy(__adhd_base + ").append(offView).append(", &__adhd_sb, 4u); }\r\n");
        else
            out.append("{ ::u32 __adhd_sb = 0u; ::std::memcpy(&__adhd_sb, __adhd_base + ").append(offView).append(", 4u); ").append(fieldExpr).append(" = (__adhd_sb != 0u); }\r\n");
        return true;
    }
    if(baseName == "b8x2" || baseName == "b8x3" || baseName == "b8x4"){
        const u32 comps = (baseName == "b8x2") ? 2u : (baseName == "b8x3" ? 3u : 4u);
        out.append(indentStr.data(), indentStr.size());
        out.append("for(::u32 __adhd_bi = 0u; __adhd_bi < ");
        AppendUnsignedDecimal(out, comps);
        if(isPack)
            out.append("u; ++__adhd_bi){ const ::u32 __adhd_sb = (").append(fieldExpr).append(").raw[__adhd_bi] ? 1u : 0u; ::std::memcpy(__adhd_base + ").append(offView).append(" + __adhd_bi * 4u, &__adhd_sb, 4u); }\r\n");
        else
            out.append("u; ++__adhd_bi){ ::u32 __adhd_sb = 0u; ::std::memcpy(&__adhd_sb, __adhd_base + ").append(offView).append(" + __adhd_bi * 4u, 4u); (").append(fieldExpr).append(").raw[__adhd_bi] = (__adhd_sb != 0u); }\r\n");
        return true;
    }
    if(baseName == "VectorHalf"){
        out.append(indentStr.data(), indentStr.size());
        if(isPack)
            out.append("{ const ::Half4 __adhd_hv = ::Half4::FromFloatVec(").append(fieldExpr).append("); ::std::memcpy(__adhd_base + ").append(offView).append(", __adhd_hv.raw, 8u); }\r\n");
        else
            out.append("{ ::Half4 __adhd_hv{}; ::std::memcpy(__adhd_hv.raw, __adhd_base + ").append(offView).append(", 8u); ").append(fieldExpr).append(" = __adhd_hv.toFloatVec(); }\r\n");
        return true;
    }
    {
        MString ownedTypeBuf(arena);
        GpuPushConstantSimdStorage simdStorage{};
        if(TryResolveGpuPushConstantSimdStorage(baseName, ownedTypeBuf, simdStorage)){
            usize fSize = 0u;
            usize fAlign = 1u;
            if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(fSize, fAlign, eff, symbols, GpuDataLayoutKind::Scalar, depth + 1u) || fSize == 0u)
                return false;
            out.append(indentStr.data(), indentStr.size());
            if(isPack){
                out.append("{ ").append(simdStorage.unalignedType).append(" __adhd_sv{}; ").append(simdStorage.storeFn).push_back('(');
                if(!simdStorage.loadFn.empty())
                    out.append(simdStorage.loadFn).append("(").append(fieldExpr).append(")");
                else
                    out.append(fieldExpr.data(), fieldExpr.size());
                out.append(", __adhd_sv); ::std::memcpy(__adhd_base + ").append(offView).append(", &__adhd_sv, ");
                AppendUnsignedDecimal(out, static_cast<u32>(fSize));
                out.append("u); }\r\n");
            }
            else{
                out.append("{ ").append(simdStorage.unalignedType).append(" __adhd_sv{}; ::std::memcpy(&__adhd_sv, __adhd_base + ").append(offView).append(", ");
                AppendUnsignedDecimal(out, static_cast<u32>(fSize));
                out.append("u); ");
                if(simdStorage.loadFn.empty()){
                    const MStringView regLoadFn = (baseName == "VectorDouble" || baseName == "MatrixDouble")
                        ? MStringView("::LoadDouble")
                        : MStringView("::LoadFloat");
                    out.append(fieldExpr).append(" = ").append(regLoadFn).append("(__adhd_sv); }\r\n");
                }
                else{
                    out.append(simdStorage.storeFn).append("(").append(simdStorage.loadFn).append("(__adhd_sv), ").append(fieldExpr).append("); }\r\n");
                }
            }
            return true;
        }
    }
    if(hk == GpuHandleKind::Span){
        out.append(indentStr.data(), indentStr.size());
        if(isPack){
            out.append("::std::memcpy(__adhd_base + ").append(offView).append(", &(").append(fieldExpr).append(").slot, 4u); ");
            out.append("::std::memcpy(__adhd_base + ").append(offView).append(" + 4u, &(").append(fieldExpr).append(").count, 4u); ");
            out.append("::std::memcpy(__adhd_base + ").append(offView).append(" + 8u, &(").append(fieldExpr).append(").byteOffset, 4u);\r\n");
        }
        else{
            out.append("::std::memcpy(&(").append(fieldExpr).append(").slot, __adhd_base + ").append(offView).append(", 4u); ");
            out.append("::std::memcpy(&(").append(fieldExpr).append(").count, __adhd_base + ").append(offView).append(" + 4u, 4u); ");
            out.append("::std::memcpy(&(").append(fieldExpr).append(").byteOffset, __adhd_base + ").append(offView).append(" + 8u, 4u);\r\n");
        }
        return true;
    }
    if(hk == GpuHandleKind::Ptr){
        out.append(indentStr.data(), indentStr.size());
        if(isPack)
            out.append("::std::memcpy(__adhd_base + ").append(offView).append(", &(").append(fieldExpr).append(").address, 8u);\r\n");
        else
            out.append("::std::memcpy(&(").append(fieldExpr).append(").address, __adhd_base + ").append(offView).append(", 8u);\r\n");
        return true;
    }
    if(hk != GpuHandleKind::None){
        out.append(indentStr.data(), indentStr.size());
        if(isPack)
            out.append("::std::memcpy(__adhd_base + ").append(offView).append(", &(").append(fieldExpr).append(").slot, 4u);\r\n");
        else
            out.append("::std::memcpy(&(").append(fieldExpr).append(").slot, __adhd_base + ").append(offView).append(", 4u);\r\n");
        return true;
    }
    if(baseName == "Array" && eff.templateArgs.size() >= 2u && eff.templateArgs[0].type){
        u64 count = 0u;
        usize elemSize = 0u;
        usize elemAlign = 1u;
        if(!TryEvaluateGpuHandleArrayExtent(eff.templateArgs[1], symbols, count)
            || !GpuPartitionAnalyzer::ComputeGpuTypeLayout(elemSize, elemAlign, *eff.templateArgs[0].type, symbols, GpuDataLayoutKind::Scalar, depth + 1u))
            return false;
        const usize stride = ::AlignUp(elemSize, elemAlign);
        MString loopVar(arena);
        loopVar.append("__adhd_ai_");
        AppendUnsignedDecimal(loopVar, depth);
        out.append(indentStr.data(), indentStr.size());
        out.append("for(::u32 ").append(loopVar).append(" = 0u; ").append(loopVar).append(" < ");
        AppendUnsignedDecimal(out, static_cast<u32>(count));
        out.append("u; ++").append(loopVar).append("){\r\n");
        MString nextDyn(arena);
        if(!dynOffExpr.empty())
            nextDyn.append(dynOffExpr.data(), dynOffExpr.size()).append(" + ");
        nextDyn.append(loopVar).append(" * ");
        AppendUnsignedDecimal(nextDyn, static_cast<u32>(stride));
        nextDyn.push_back('u');
        MString elemExpr(arena);
        elemExpr.append(fieldExpr.data(), fieldExpr.size()).push_back('[');
        elemExpr.append(loopVar).push_back(']');
        MString nextIndent(indentStr.data(), indentStr.size(), arena);
        nextIndent.append("    ");
        if(!EmitGpuScalarFieldTransferCpp(symbols, *eff.templateArgs[0].type, constOff, MStringView(nextDyn.data(), nextDyn.size()), MStringView(elemExpr.data(), elemExpr.size()), MStringView(nextIndent.data(), nextIndent.size()), isPack, depth + 1u, out, arena))
            return false;
        out.append(indentStr.data(), indentStr.size()).append("}\r\n");
        return true;
    }
    if(const ClassDecl* subCls = symbols.findClass(baseName)){
        const auto& subFields = !subCls->orderedFields.empty() ? subCls->orderedFields : subCls->fields;
        if(!subCls->isExtern || !subFields.empty()){
            usize subOff = 0u;
            for(const FieldDecl* sf : subFields){
                if(!sf || sf->isStatic || !sf->type)
                    continue;
                const TypeRef* resolvedSf = !subCls->templateParams.empty()
                    ? symbols.substituteTypeParams(sf->type, subCls->templateParams, &eff)
                    : sf->type;
                if(!resolvedSf)
                    return false;
                usize sfSize = 0u;
                usize sfAlign = 1u;
                if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(sfSize, sfAlign, *resolvedSf, symbols, GpuDataLayoutKind::Scalar, depth + 1u))
                    return false;
                subOff = ::AlignUp(subOff, sfAlign);
                MString subExpr(arena);
                subExpr.append(fieldExpr.data(), fieldExpr.size());
                subExpr.push_back('.');
                subExpr.append(sf->name.data(), sf->name.size());
                if(!EmitGpuScalarFieldTransferCpp(symbols, *resolvedSf, constOff + subOff, dynOffExpr, MStringView(subExpr.data(), subExpr.size()), indentStr, isPack, depth + 1u, out, arena))
                    return false;
                subOff += sfSize;
            }
            return true;
        }
    }

    usize fSize = 0u;
    usize fAlign = 1u;
    if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(fSize, fAlign, eff, symbols, GpuDataLayoutKind::Scalar, depth + 1u))
        return false;
    if(fSize == 0u)
        return true;
    out.append(indentStr.data(), indentStr.size());
    if(isPack)
        out.append("::std::memcpy(__adhd_base + ").append(offView).append(", &(").append(fieldExpr).append("), static_cast<::usize>(");
    else
        out.append("::std::memcpy(&(").append(fieldExpr).append("), __adhd_base + ").append(offView).append(", static_cast<::usize>(");
    AppendUnsignedDecimal(out, static_cast<u32>(fSize));
    out.append("u));\r\n");
    return true;
}

void HeaderEmitter::emitInterfaceStateHelpersCpp(MString& out, const ClassDecl& decl)const{
    if(!GpuPartitionAnalyzer::CanEmitInterfaceStateHelpers(decl, m_symbols))
        return;

    TypeRef selfRef(m_arena);
    selfRef.name = decl.name;
    usize totalStateSize = 0u;
    usize totalStateAlign = 1u;
    if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(totalStateSize, totalStateAlign, selfRef, m_symbols, GpuDataLayoutKind::Scalar))
        return;

    const auto emitTopLevelFieldsTransfer = [&](const MStringView exprPrefix, const b8 isPack){
        usize off = 0u;
        const auto& packFields = !decl.orderedFields.empty() ? decl.orderedFields : decl.fields;
        for(const FieldDecl* field : packFields){
            if(!field || field->isStatic || !field->type)
                continue;
            usize fSize = 0u;
            usize fAlign = 1u;
            const b8 layoutOk = GpuPartitionAnalyzer::ComputeGpuTypeLayout(fSize, fAlign, *field->type, m_symbols, GpuDataLayoutKind::Scalar, 0u);
            FOUNDATION_ASSERT(layoutOk);
            if(!layoutOk)
                return;
            off = ::AlignUp(off, fAlign);
            MString fExpr(exprPrefix.data(), exprPrefix.size(), m_arena);
            fExpr.append(field->name.data(), field->name.size());
            const b8 transferOk = EmitGpuScalarFieldTransferCpp(m_symbols, *field->type, off, {}, MStringView(fExpr.data(), fExpr.size()), "        ", isPack, 0u, out, m_arena);
            FOUNDATION_ASSERT(transferOk);
            if(!transferOk)
                return;
            off += fSize;
        }
    };

    out.append("\r\npublic:\r\n");
    out.append("    static constexpr ::u32 s_InterfaceStateByteSize = ");
    AppendUnsignedDecimal(out, static_cast<u32>(totalStateSize));
    out.append("u;\r\n");
    out.append("    [[nodiscard]] ::b8 packInterfaceState(const ::Span<::u8> dstBytes, const ::u32 byteOffset = 0u)const noexcept{\r\n");
    out.append("        if(static_cast<::u64>(byteOffset) + static_cast<::u64>(s_InterfaceStateByteSize) > static_cast<::u64>(dstBytes.size()))\r\n");
    out.append("            return false;\r\n");
    if(totalStateSize > 0u){
        out.append("        ::u8* const __adhd_base = dstBytes.data() + byteOffset;\r\n");
        out.append("        ::std::memset(__adhd_base, 0, s_InterfaceStateByteSize);\r\n");
        emitTopLevelFieldsTransfer("this->", true);
    }
    else{
        out.append("        (void)dstBytes;\r\n        (void)byteOffset;\r\n");
    }
    out.append("        return true;\r\n    }\r\n");
    out.append("    [[nodiscard]] static ::b8 UnpackInterfaceState(const ::Span<const ::u8> srcBytes, const ::u32 byteOffset, ");
    out.append(decl.name.data(), decl.name.size());
    out.append("& outInstance)noexcept{\r\n");
    out.append("        if(static_cast<::u64>(byteOffset) + static_cast<::u64>(s_InterfaceStateByteSize) > static_cast<::u64>(srcBytes.size()))\r\n");
    out.append("            return false;\r\n");
    if(totalStateSize > 0u){
        out.append("        const ::u8* const __adhd_base = srcBytes.data() + byteOffset;\r\n");
        emitTopLevelFieldsTransfer("outInstance.", false);
    }
    else{
        out.append("        (void)srcBytes;\r\n        (void)byteOffset;\r\n        (void)outInstance;\r\n");
    }
    out.append("        return true;\r\n    }\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

