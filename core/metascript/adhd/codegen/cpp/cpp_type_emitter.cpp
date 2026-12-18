// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cpp_type_emitter.h"
#include "codegen_symbols.h"
#include "source_emitter.h"
#include "../codegen_common.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/sema/type_layout_analyzer.h>
#include <core/metascript/adhd/sema/const_eval.h>
#include <core/metascript/adhd/sema/type_utils.h>

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_cpp_type_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsSynthesizedArenaParamCandidate(const ParamDecl& p, const SymbolTable& symbols)noexcept{
    if(!p.type || p.type->isAuto || p.type->isFuncType)
        return false;
    if(symbols.resolveRefMode(p.type) != ParamPassingMode::None)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(p.type);
    return unwrapped && unwrapped->refMode == ParamPassingMode::None && !symbols.hasTypeSymbol(unwrapped->name) && SymbolTable::IsArenaBackedContainer(unwrapped->name);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MStringView CppTypeEmitter::MapBuiltinCppType(const MStringView typeName)noexcept{
    if(typeName == BuiltinTypeSemantics::Float16ScalarTypeName())
        return "::Float16";
    if(BuiltinTypeSemantics::IsScalarType(typeName))
        return typeName;
    if(IsNonCopyableBaseInterfaceName(typeName))
        return FindNonCopyableBaseInterfaceCppName(typeName);
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(typeName))
        return objInfo->cppExportName;
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(typeName))
        return unalignedInfo->cppExportName;
    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(typeName))
        return genericInfo->cppExportName;
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(typeName)){
        return vecInfo->cppExportName;
    }
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(typeName))
        return matInfo->cppExportName;
    if(const BuiltinEnumInfo* enumInfo = FindBuiltinEnum(typeName))
        return enumInfo->cppTypeName;
    return {};
}

void CppTypeEmitter::appendQualifiedName(MString& out, const MStringView declNamespace, const MStringView symbolName)const{
    const b8 shadowsGeneratedType = symbolName == CodegenSymbols::s_GpuParamsTypeName;
    const MStringView ns = shadowsGeneratedType
        ? (!declNamespace.empty() ? declNamespace : (!m_localNamespace.empty() ? m_localNamespace : m_currentNamespace))
        : resolveCrossNamespace(declNamespace);
    if(!ns.empty() || shadowsGeneratedType)
        out.append(ContractSemantics::s_CppScopeSeparator);
    if(!ns.empty())
        out.append(ns).append(ContractSemantics::s_CppScopeSeparator);
    out.append(symbolName.data(), symbolName.size());
}

void CppTypeEmitter::emitConstantTokenCpp(MString& out, const MStringView token)const{
    if(token.empty())
        return;
    if(const BuiltinGlobalConstantInfo* builtinConst = FindBuiltinGlobalConstant(token); builtinConst && !builtinConst->cppExportName.empty()){
        out.append(builtinConst->cppExportName.data(), builtinConst->cppExportName.size());
        return;
    }
    if(const Stmt* gc = m_symbols.findGlobalConstant(token)){
        if(!gc->cppExportName.empty())
            out.append(gc->cppExportName.data(), gc->cppExportName.size());
        else
            appendQualifiedName(out, gc->cppNamespace, token);
        return;
    }
    out.append(token.data(), token.size());
}

void CppTypeEmitter::emitConstantExprCpp(MString& out, const Expr& expr, const u8 parentPrecedence, const b8 isRightChild)const{
    struct Hooks{
        const CppTypeEmitter& self;
        void emitIntOrFallback(MString& dst, const Expr& e)const{
            if(e.kind == ExprKind::IntegerLiteral)
                AppendIntegerLiteral(dst, e.text);
            else
                dst.append(e.text.data(), e.text.size());
        }
        void emitToken(MString& dst, const MStringView token)const{
            self.emitConstantTokenCpp(dst, token);
        }
        [[nodiscard]] b8 tryEmitScopeHead(MString& dst, const Expr& e)const{
            const MStringView head = e.scopeChain[0];
            if(e.scopeChain.size() >= 3u){
                const usize scSize = e.scopeChain.size();
                const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(e.scopeChain.data(), scSize - 3u), e.hasLeadingScope, self.m_symbols.arena());
                if(const EnumDecl* variantEnum = self.m_symbols.findGpuVariantEnumQualified(qual, e.scopeChain[scSize - 3u], e.scopeChain[scSize - 2u]); variantEnum && !variantEnum->cppExportName.empty()){
                    dst.append(variantEnum->cppExportName.data(), variantEnum->cppExportName.size());
                    dst.append("::");
                    dst.append(e.scopeChain[scSize - 1u].data(), e.scopeChain[scSize - 1u].size());
                    return false;
                }
            }
            if(e.scopeChain.size() >= 2u){
                if(const EnumDecl* enumDecl = self.m_symbols.findEnum(head); enumDecl && !enumDecl->cppExportName.empty()){
                    MStringView scopeName = enumDecl->cppExportName;
                    if(!enumDecl->isDirectCppEnum)
                        scopeName = ContractSemantics::StripWrappedNwbEnumSuffix(scopeName);
                    dst.append(scopeName.data(), scopeName.size());
                }
                else if(const MStringView ns = self.m_symbols.findTypeNamespace(head); !ns.empty()){
                    self.appendQualifiedName(dst, ns, head);
                }
                else{
                    dst.append(head.data(), head.size());
                }
            }
            else{
                self.emitConstantTokenCpp(dst, head);
            }
            return true;
        }
        [[nodiscard]] b8 emitCastBegin(MString& dst, const Expr& e)const{
            dst.append("static_cast<");
            if(e.targetType)
                self.emitTypeCpp(dst, *e.targetType);
            dst.append(">(");
            return true;
        }
    };
    EmitConstantExprCommon(out, expr, m_symbols, parentPrecedence, isRightChild, Hooks{ *this });
}

void CppTypeEmitter::emitTypeArgCpp(MString& out, const TypeArg& arg)const{
    if(m_canonicalTemplateArguments && arg.constantExpr){
        if(arg.constantExpr->kind == ExprKind::BoolLiteral){
            out.append(arg.constantExpr->text.data(), arg.constantExpr->text.size());
            return;
        }
        i64 value = 0;
        if(TryEvaluateExprConstant(arg.constantExpr, m_symbols, value)){
            AppendSignedI64Decimal(out, value);
            return;
        }
    }
    if(arg.type)
        emitTypeCpp(out, *arg.type);
    else if(arg.constantExpr)
        emitConstantExprCpp(out, *arg.constantExpr);
}

void CppTypeEmitter::emitTypeCpp(MString& out, const TypeRef& type, const b8 ignoreRefMode)const{
    if(m_canonicalTemplateArguments && m_symbols.findTypeAlias(type.name)){
        const TypeRef* const resolved = m_symbols.unwrapTypeAlias(&type);
        if(resolved && resolved->name != type.name){
            emitTypeCpp(out, *resolved, ignoreRefMode);
            return;
        }
    }
    if(!ignoreRefMode && m_symbols.isMutableGenericBorrowView(&type)){
        const TypeRef* const unwrapped = m_symbols.unwrapTypeAlias(&type);
        const TypeRef& target = unwrapped ? *unwrapped : type;
        const BuiltinGenericTypeInfo* const genericInfo = FindBuiltinGenericType(target.name);
        if(genericInfo && genericInfo->isBorrowView && target.templateArgs.size() == 1u && target.templateArgs[0].type){
            const MStringView cppViewName = !genericInfo->cppExportName.empty() ? genericInfo->cppExportName : MStringView(target.name);
            out.append(cppViewName.data(), cppViewName.size());
            out.push_back('<');
            emitTypeCpp(out, *target.templateArgs[0].type);
            out.push_back('>');
            return;
        }
    }
    if(!ignoreRefMode && type.refMode != ParamPassingMode::None){
        out.append("::NotNull<");
        if(type.refMode == ParamPassingMode::Const)
            out.append("const ");
        emitTypeCpp(out, type, true);
        out.append("*>");
        return;
    }

    if(type.isAuto){
        out.append("auto");
        return;
    }

    if(type.isFuncType){
        const b8 injectsCallerArena = type.funcReturnType
            && m_symbols.resolveRefMode(type.funcReturnType) == ParamPassingMode::None
            && TypeLayoutAnalyzer(m_symbols).requiresMotherArena(*type.funcReturnType);
        out.append("::InplaceFunction<");
        AppendUnsignedDecimal(out, type.funcCaptureBytes);
        out.append("u, ");
        if(type.funcReturnType)
            emitReturnTypeCpp(out, *type.funcReturnType);
        else
            out.append("void");
        out.push_back('(');
        if(injectsCallerArena){
            out.append("::ArenaBase&");
            if(!type.funcParams.empty())
                out.append(", ");
        }
        for(usize i = 0u; i < type.funcParams.size(); ++i){
            if(i > 0u)
                out.append(", ");
            if(type.funcParams[i].type)
                emitParamTypeCpp(out, type.funcParams[i].mode, *type.funcParams[i].type, false);
        }
        out.append(")>");
        return;
    }

    const MStringView name = type.name;
    if(const EnumDecl* enumDecl = m_symbols.findEnum(name)){
        if(!enumDecl->cppExportName.empty()){
            out.append(enumDecl->cppExportName.data(), enumDecl->cppExportName.size());
            return;
        }
        appendQualifiedName(out, enumDecl->cppNamespace, name);
        out.append(enumDecl->isFlag ? "::Flag" : "::Enum");
        return;
    }
    if(const ClassDecl* nestedCls = !type.nestedMemberName.empty() ? m_symbols.findClassForTypeRef(type) : nullptr){
        if(!nestedCls->cppOwnerTemplateExportName.empty() && !nestedCls->cppNestedMemberName.empty()){
            out.append(nestedCls->cppOwnerTemplateExportName.data(), nestedCls->cppOwnerTemplateExportName.size());
            if(!type.templateArgs.empty())
                emitTypeArgListCpp(out, type.templateArgs);
            out.append("::").append(nestedCls->cppNestedMemberName.data(), nestedCls->cppNestedMemberName.size());
            return;
        }
    }
    if(m_symbols.hasTypeSymbol(name)){
        MStringView cppExport;
        const ClassDecl* cls = m_symbols.findClass(name);
        if(cls)
            cppExport = cls->cppExportName;
        else if(const TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(name))
            cppExport = aliasDecl->cppExportName;
        else if(const InterfaceDecl* iface = m_symbols.findInterface(name))
            cppExport = iface->cppExportName;
        if(cls && !type.templateArgs.empty() && !cls->cppOwnerTemplateExportName.empty() && !cls->cppNestedMemberName.empty()){
            out.append(cls->cppOwnerTemplateExportName.data(), cls->cppOwnerTemplateExportName.size());
            emitTypeArgListCpp(out, type.templateArgs);
            out.append("::").append(cls->cppNestedMemberName.data(), cls->cppNestedMemberName.size());
            return;
        }
        if(!cppExport.empty())
            out.append(cppExport.data(), cppExport.size());
        else
            appendQualifiedName(out, m_symbols.findTypeNamespace(name), name);
        if(cls && cls->isExtern && cls->isArenaOwner && type.templateArgs.empty() && cls->templateParams.empty()){
            out.push_back('<');
            out.append(BuiltinTypeSemantics::ArenaBaseCppName().data(), BuiltinTypeSemantics::ArenaBaseCppName().size());
            out.push_back('>');
        }
        if(!type.templateArgs.empty())
            emitTypeArgListCpp(out, type.templateArgs);
        if(!type.nestedMemberName.empty()){
            out.append("::");
            out.append(type.nestedMemberName.data(), type.nestedMemberName.size());
        }
        return;
    }
    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name); genericInfo && (genericInfo->inlineLayoutKind == InlineLayoutKind::Expected || genericInfo->inlineLayoutKind == InlineLayoutKind::Optional) && !type.templateArgs.empty() && type.templateArgs[0].type){
        const MStringView valBase = m_symbols.resolveBaseTypeName(type.templateArgs[0].type->name);
        if(const BuiltinSimdVectorInfo* simdVecInfo = FindBuiltinSimdVectorType(valBase); simdVecInfo && simdVecInfo->cppExportName == simdVecInfo->regCppType){
            const MStringView cppGenericName = !genericInfo->cppExportName.empty() ? genericInfo->cppExportName : name;
            out.append(cppGenericName.data(), cppGenericName.size());
            out.push_back('<');
            out.append(simdVecInfo->regCppType);
            out.append("Result");
            for(usize i = 1u; i < type.templateArgs.size(); ++i){
                out.append(", ");
                emitTypeArgCpp(out, type.templateArgs[i]);
            }
            out.push_back('>');
            return;
        }
    }
    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name); genericInfo && genericInfo->isBorrowView && type.templateArgs.size() == 1u && type.templateArgs[0].type){
        const MStringView cppViewName = !genericInfo->cppExportName.empty() ? genericInfo->cppExportName : name;
        out.append(cppViewName.data(), cppViewName.size());
        out.append("<const ");
        emitTypeCpp(out, *type.templateArgs[0].type);
        out.push_back('>');
        return;
    }
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(name); objInfo && objInfo->isArenaBacked){
        emitTypeWithCustomArenaCpp(out, type, BuiltinTypeSemantics::ArenaBaseCppName());
        return;
    }
    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name); genericInfo && genericInfo->isArenaBacked){
        emitTypeWithCustomArenaCpp(out, type, BuiltinTypeSemantics::ArenaBaseCppName());
        return;
    }
    if(const MStringView mappedBuiltin = MapBuiltinCppType(name); !mappedBuiltin.empty()){
        out.append(mappedBuiltin.data(), mappedBuiltin.size());
        if(!type.templateArgs.empty())
            emitTypeArgListCpp(out, type.templateArgs);
        if(!type.nestedMemberName.empty()){
            out.append("::");
            out.append(type.nestedMemberName.data(), type.nestedMemberName.size());
        }
        return;
    }

    out.append(name.data(), name.size());
    if(!type.templateArgs.empty())
        emitTypeArgListCpp(out, type.templateArgs);
    if(!type.nestedMemberName.empty()){
        out.append("::");
        out.append(type.nestedMemberName.data(), type.nestedMemberName.size());
    }
}

void CppTypeEmitter::emitReturnTypeCpp(MString& out, const TypeRef& type)const{
    if(m_symbols.isMutableGenericBorrowView(&type)){
        emitTypeCpp(out, type, false);
        return;
    }
    const ParamPassingMode::Enum refMode = m_symbols.resolveRefMode(&type);
    if(refMode != ParamPassingMode::None){
        if(refMode == ParamPassingMode::Const)
            out.append("const ");
        const TypeRef* unwrapped = type.refMode != ParamPassingMode::None ? &type : m_symbols.unwrapTypeAlias(&type);
        const TypeRef& innerType = unwrapped ? *unwrapped : type;
        emitTypeCpp(out, innerType, true);
        out.push_back('&');
        return;
    }
    emitTypeCpp(out, type, false);
}

void CppTypeEmitter::emitTypeWithCustomArenaCpp(MString& out, const TypeRef& type, const MStringView arenaExpr)const{
    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type);
    const TypeRef& target = unwrapped ? *unwrapped : type;
    const MStringView name = target.name;
    if(!m_symbols.hasTypeSymbol(name)){
        if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(name); objInfo && objInfo->isArenaBacked){
            const MStringView cppObjName = !objInfo->cppExportName.empty() ? objInfo->cppExportName : name;
            out.append(cppObjName.data(), cppObjName.size());
            out.push_back('<');
            out.append(arenaExpr.data(), arenaExpr.size());
            out.push_back('>');
            return;
        }
        if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(name); genericInfo && genericInfo->isArenaBacked){
            const MStringView cppGenericName = !genericInfo->cppExportName.empty() ? genericInfo->cppExportName : name;
            out.append(cppGenericName.data(), cppGenericName.size());
            out.push_back('<');
            if(genericInfo->emitsFirstTypeArgOnlyInCpp){
                if(!target.templateArgs.empty() && target.templateArgs[0].type){
                    emitTypeCpp(out, *target.templateArgs[0].type);
                    out.append(", ");
                }
                out.append(arenaExpr.data(), arenaExpr.size());
            }
            else{
                for(usize i = 0u; i < target.templateArgs.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    emitTypeArgCpp(out, target.templateArgs[i]);
                }
                if(!target.templateArgs.empty())
                    out.append(", ");
                out.append(arenaExpr.data(), arenaExpr.size());
            }
            out.push_back('>');
            return;
        }
    }
    emitTypeCpp(out, type);
}

void CppTypeEmitter::emitTypeArgListCpp(MString& out, const Span<const TypeArg> args)const{
    out.push_back('<');
    for(usize i = 0u; i < args.size(); ++i){
        if(i > 0u)
            out.append(", ");
        emitTypeArgCpp(out, args[i]);
    }
    out.push_back('>');
}

void CppTypeEmitter::emitParamTypeCpp(MString& out, const ParamPassingMode::Enum mode, const TypeRef& type, const b8 topLevelConst, const b8 retainsBorrow)const{
    if(mode == ParamPassingMode::Mut || mode == ParamPassingMode::Out){
        if(!m_symbols.hasTypeSymbol(type.name)){
            if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(type.name); genericInfo && genericInfo->isBorrowView && type.templateArgs.size() == 1u && type.templateArgs[0].type){
                if(topLevelConst)
                    out.append("const ");
                const MStringView cppViewName = !genericInfo->cppExportName.empty() ? genericInfo->cppExportName : MStringView(type.name);
                out.append(cppViewName.data(), cppViewName.size());
                out.push_back('<');
                emitTypeCpp(out, *type.templateArgs[0].type);
                out.push_back('>');
                return;
            }
        }
        emitTypeCpp(out, type);
        out.push_back('&');
        return;
    }

    if(!retainsBorrow && m_symbols.isSmallValueType(type.name) && (type.templateArgs.empty() || m_symbols.isBorrowViewType(type.name)) && !type.isFuncType){
        if(topLevelConst)
            out.append("const ");
        emitTypeCpp(out, type);
        return;
    }

    out.append("const ");
    emitTypeCpp(out, type);
    out.push_back('&');
}

void CppTypeEmitter::emitParamListCpp(MString& out, const Span<const ParamDecl> params, const b8 injectCallerArena)const{
    out.push_back('(');
    b8 first = true;
    if(injectCallerArena){
        out.append("::ArenaBase& __adhd_caller_arena");
        first = false;
    }
    for(usize i = 0u; i < params.size(); ++i){
        if(!first)
            out.append(", ");
        first = false;
        const ParamDecl& p = params[i];
        if(p.type)
            emitParamTypeCpp(out, p.mode, *p.type, true, p.retainsBorrow || p.cppConstReference);
        out.push_back(' ');
        out.append(p.name.data(), p.name.size());
    }
    out.push_back(')');
}

void CppTypeEmitter::emitTemplateHeaderCpp(MString& out, const Span<const TemplateParamDecl> params)const{
    if(params.empty())
        return;

    out.append("template<");
    for(usize i = 0u; i < params.size(); ++i){
        if(i > 0u)
            out.append(", ");
        appendTemplateParamDeclCpp(out, params[i]);
    }
    out.append(">\r\n");
}

void CppTypeEmitter::emitCallableTemplateHeaderCpp(MString& out, const MethodDecl& callable, const b8 includeDefaults, const MStringView indent)const{
    usize synthCount = 0u;
    if(callable.hasSynthesizedArenaParams){
        for(const ParamDecl& p : callable.params){
            if(__hidden_adhd_cpp_type_emitter::IsSynthesizedArenaParamCandidate(p, m_symbols))
                ++synthCount;
        }
    }
    if(callable.templateParams.empty() && synthCount == 0u)
        return;

    out.append(indent.data(), indent.size());
    out.append("template<");
    b8 first = true;
    for(usize i = 0u; i < callable.templateParams.size(); ++i){
        if(!first)
            out.append(", ");
        first = false;
        appendTemplateParamDeclCpp(out, callable.templateParams[i]);
    }
    for(usize k = 0u; k < synthCount; ++k){
        if(!first)
            out.append(", ");
        first = false;
        out.append("typename __AdhdArena");
        AppendUnsignedDecimal(out, k);
        if(includeDefaults)
            out.append(" = ::ArenaBase");
    }
    out.append(">\r\n");
}

void CppTypeEmitter::emitMethodSignature(MString& out, const ClassDecl* ownerClass, const MethodDecl& method, const b8 isDeclarationInClass)const{
    emitMethodSignature(out, ownerClass, method, isDeclarationInClass, ownerClass ? ownerClass->needsClassArena : false);
}

void CppTypeEmitter::emitMethodSignature(MString& out, const ClassDecl* ownerClass, const MethodDecl& method, const b8 isDeclarationInClass, const b8 ownerNeedsMotherArena, const Span<const TypeArg> ownerArgs)const{
    const b8 isOverrideDestructor = method.isDestructor && ownerClass && m_symbols.hasPolymorphicBase(*ownerClass);
    const b8 prependMotherArena = method.isConstructor
        && ownerClass
        && ownerClass->canBorrowMotherArena()
        && ownerNeedsMotherArena;
    const b8 prependCallerArena = !method.isConstructor && !method.isDestructor && method.injectsCallerArena;

    if(!method.isConstructor && !method.isDestructor){
        if(isDeclarationInClass && method.isOverride)
            out.append("virtual ");
        if(method.returnType && ownerClass && !ownerArgs.empty())
            emitReturnTypeCpp(out, *m_symbols.substituteTypeParams(*method.returnType, ownerClass->templateParams, ownerArgs));
        else if(method.returnType)
            emitReturnTypeCpp(out, *method.returnType);
        else
            out.append("void");
        out.push_back(' ');
    }
    else if(isDeclarationInClass && (isOverrideDestructor || (method.isDestructor && ownerClass && ownerClass->isExtensible))){
        out.append("virtual ");
    }
    else if(isDeclarationInClass && prependMotherArena && method.params.empty()){
        out.append("explicit ");
    }

    if(!isDeclarationInClass && ownerClass){
        out.append(ownerClass->name.data(), ownerClass->name.size());
        if(!ownerArgs.empty())
            emitTypeArgListCpp(out, ownerArgs);
        else if(!ownerClass->templateParams.empty()){
            out.push_back('<');
            for(usize i = 0u; i < ownerClass->templateParams.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                out.append(ownerClass->templateParams[i].name.data(), ownerClass->templateParams[i].name.size());
            }
            out.push_back('>');
        }
        out.append("::");
    }

    if(method.isDestructor)
        out.push_back('~');
    if(method.isOperator)
        out.append("operator");
    out.append(method.name.data(), method.name.size());

    out.push_back('(');
    b8 firstParam = true;
    if(prependMotherArena){
        out.append("::ArenaBase& __adhd_mother_arena");
        firstParam = false;
    }
    else if(prependCallerArena){
        out.append("::ArenaBase& __adhd_caller_arena");
        firstParam = false;
    }
    usize synthIdx = 0u;
    for(usize i = 0u; i < method.params.size(); ++i){
        if(!firstParam)
            out.append(", ");
        firstParam = false;
        const ParamDecl& p = method.params[i];
        if(p.type){
            if(method.hasSynthesizedArenaParams && __hidden_adhd_cpp_type_emitter::IsSynthesizedArenaParamCandidate(p, m_symbols)){
                constexpr MStringView prefix = "__AdhdArena";
                char arenaNameBuf[32];
                FOUNDATION_MEMCPY(arenaNameBuf, sizeof(arenaNameBuf), prefix.data(), prefix.size());
                const MStringView digitsView = TextDetail::FormatDecimalBuffer(static_cast<u64>(synthIdx++), arenaNameBuf + prefix.size());
                const MStringView arenaNameView(arenaNameBuf, prefix.size() + digitsView.size());
                if(p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out){
                    emitTypeWithCustomArenaCpp(out, *p.type, arenaNameView);
                    out.push_back('&');
                }
                else{
                    out.append("const ");
                    emitTypeWithCustomArenaCpp(out, *p.type, arenaNameView);
                    out.push_back('&');
                }
            }
            else if(p.forwardsArgument || p.copiesArgument){
                emitTypeCpp(out, *p.type);
                if(p.forwardsArgument)
                    out.append("&&");
            }
            else{
                emitParamTypeCpp(out, p.mode, *p.type, true, p.retainsBorrow || p.cppConstReference);
            }
        }
        out.push_back(' ');
        out.append(p.name.data(), p.name.size());
    }
    out.push_back(')');

    if(method.isConst)
        out.append("const");
    if(!method.synthesizedNoexceptClauses.empty()){
        SourceEmitter exprEmitter(out.get_allocator().arena(), m_symbols);
        exprEmitter.setCurrentNamespace(m_currentNamespace);
        exprEmitter.setLocalNamespace(m_localNamespace);
        exprEmitter.emitSynthesizedNoexceptClauses(
            out,
            Span<const NoexceptClause>(method.synthesizedNoexceptClauses.data(), method.synthesizedNoexceptClauses.size())
        );
    }
    else if(!method.allowsCppUnwind)
        out.append(method.isConst ? " noexcept" : "noexcept");
    else if(method.isDestructor)
        out.append("noexcept(false)");
    if(isDeclarationInClass && (method.isOverride || isOverrideDestructor))
        out.append(" override");
}

void CppTypeEmitter::appendTemplateParamDeclCpp(MString& out, const TemplateParamDecl& param)const{
    if(param.constValueType){
        emitTypeCpp(out, *param.constValueType);
        out.push_back(' ');
        out.append(param.name.data(), param.name.size());
    }
    else{
        out.append("typename ");
        out.append(param.name.data(), param.name.size());
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

