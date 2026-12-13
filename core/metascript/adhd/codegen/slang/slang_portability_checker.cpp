// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_portability_checker.h"
#include "slang_semantics.h"
#include "slang_type_emitter.h"

#include "../../sema/gpu_partition_analyzer.h"
#include "../../sema/type_utils.h"
#include "../../ast/operator_semantics.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_portability_checker{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsDoubleMathOperand(
    const Expr& operand,
    const SymbolTable& symbols,
    const Span<const TemplateParamDecl> activeParams,
    const Span<const TypeArg> activeArgs
)noexcept{
    MStringView type = !operand.resolvedSimdType.empty() ? operand.resolvedSimdType : operand.resolvedScalarType;
    if(operand.cachedTypeRef){
        const TypeRef* ref = operand.cachedTypeRef;
        if(!activeParams.empty()){
            if(const TypeRef* resolved = symbols.substituteTypeParams(*ref, activeParams, activeArgs))
                ref = resolved;
        }
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(ref);
        type = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : ref->name);
    }
    return type == BuiltinTypeSemantics::Float64ScalarTypeName() || type == BuiltinTypeSemantics::VectorDoubleTypeName();
}

[[nodiscard]] b8 IsSlangArrayMethodSupported(const MStringView methodName)noexcept{
    return methodName == "size"
        || methodName == "empty"
        || methodName == "front"
        || methodName == "back"
        || methodName == "at"
        || methodName == "fill";
}

[[nodiscard]] b8 IsSlangAssignableSubscriptReturnExpr(
    const Expr& expr,
    const ClassDecl* const ownerClass,
    const MethodDecl* const activeMethod,
    const SymbolTable& symbols,
    const b8 allowBareThis = false
)noexcept;

[[nodiscard]] b8 ValidateSubscriptSetterReturns(
    const Span<const Stmt* const> stmts,
    const ClassDecl* const ownerClass,
    const MethodDecl* const activeMethod,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    b8 ok = true;
    for(const Stmt* const stmtPtr : stmts){
        if(!stmtPtr)
            continue;
        const Stmt& s = *stmtPtr;
        if(s.kind == StmtKind::Return){
            if(!s.expr || !IsSlangAssignableSubscriptReturnExpr(*s.expr, ownerClass, activeMethod, symbols)){
                ReportAdhdDiagnostic(arena, errors, s.span, "mutable 'operator[]' return expression must be an assignable lvalue in Slang output");
                ok = false;
            }
        }
        if(s.initStmt && !ValidateSubscriptSetterReturns(Span<const Stmt* const>(&s.initStmt, 1u), ownerClass, activeMethod, symbols, arena, errors))
            ok = false;
        if(!s.statements.empty() && !ValidateSubscriptSetterReturns(Span<const Stmt* const>(s.statements.data(), s.statements.size()), ownerClass, activeMethod, symbols, arena, errors))
            ok = false;
        if(!s.elseStatements.empty() && !ValidateSubscriptSetterReturns(Span<const Stmt* const>(s.elseStatements.data(), s.elseStatements.size()), ownerClass, activeMethod, symbols, arena, errors))
            ok = false;
        for(const SwitchCase& sc : s.switchCases){
            if(!sc.statements.empty() && !ValidateSubscriptSetterReturns(Span<const Stmt* const>(sc.statements.data(), sc.statements.size()), ownerClass, activeMethod, symbols, arena, errors))
                ok = false;
        }
    }
    return ok;
}

[[nodiscard]] b8 IsSlangBuiltinReceiverMethod(const MStringView recvBase, const MStringView methodName)noexcept{
    if(methodName == "has_value" || methodName == "value" || methodName == "size" || methodName == "empty" || methodName == "valid")
        return true;
    if(recvBase == "Array")
        return IsSlangArrayMethodSupported(methodName);
    if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(recvBase, methodName))
        return recvInfo->isShaderOnly;
    return false;
}

[[nodiscard]] b8 ReportGpuAbiMismatchIfInvalid(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    const SourceSpan span,
    MetaArena& arena,
    MVector<ParseError>& errors,
    const b8 checkTailStride = true
){
    MString reason(arena);
    if(GpuPartitionAnalyzer::ValidateGpuTypeAbiLayout(typeRef, symbols, layoutKind, reason, checkTailStride))
        return true;
    ReportAdhdDiagnostic(arena, errors, span, MStringView(reason.data(), reason.size()));
    return false;
}

[[nodiscard]] GpuDataLayoutKind::Enum ResolveBufferDataLayoutKind(
    const TypeRef& bufType,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum defaultKind
)noexcept{
    if(bufType.templateArgs.size() >= 2u && bufType.templateArgs[1].type){
        const MStringView layoutName = symbols.resolveBaseTypeName(bufType.templateArgs[1].type->name);
        if(layoutName == "ScalarDataLayout")
            return GpuDataLayoutKind::Scalar;
        if(layoutName == "Std430DataLayout")
            return GpuDataLayoutKind::Std430;
        if(layoutName == "Std140DataLayout")
            return GpuDataLayoutKind::Std140;
    }
    return defaultKind;
}

[[nodiscard]] b8 IsSlangConstructibleBuiltinType(const MStringView typeName)noexcept{
    if(BuiltinTypeSemantics::ClassifyGpuHandleType(typeName) != GpuHandleKind::None)
        return true;
    if(!SlangSemantics::MapScalarType(typeName).empty() && typeName != "void")
        return true;
    if(!SlangSemantics::MapVectorType(typeName).empty())
        return true;
    if(!SlangSemantics::MapMatrixType(typeName).empty())
        return true;
    return typeName == "Optional" || typeName == "Array" || typeName == "RayDesc" || typeName == "BuiltInTriangleIntersectionAttributes" || typeName == "CoopVec";
}

[[nodiscard]] const FieldDecl* ResolveFieldDeclForExpr(
    const Expr& expr,
    const ClassDecl* const activeClass,
    const SymbolTable& symbols
)noexcept{
    if(expr.kind == ExprKind::ThisMember && activeClass)
        return SymbolTable::FindClassField(*activeClass, expr.text);
    if(expr.kind == ExprKind::MemberAccess && expr.lhs && expr.lhs->cachedTypeRef){
        const TypeRef* const unwrapped = symbols.unwrapTypeAlias(expr.lhs->cachedTypeRef);
        const TypeRef& eff = unwrapped ? *unwrapped : *expr.lhs->cachedTypeRef;
        const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
        if(const ClassDecl* const cls = symbols.findClass(baseName))
            return SymbolTable::FindClassField(*cls, expr.text);
    }
    if(expr.kind == ExprKind::Index && expr.lhs && expr.lhs->cachedTypeRef){
        const TypeRef* const unwrapped = symbols.unwrapTypeAlias(expr.lhs->cachedTypeRef);
        const TypeRef& eff = unwrapped ? *unwrapped : *expr.lhs->cachedTypeRef;
        if(symbols.resolveBaseTypeName(eff.name) == "Array")
            return ResolveFieldDeclForExpr(*expr.lhs, activeClass, symbols);
    }
    return nullptr;
}

[[nodiscard]] b8 IsReadOnlyGpuHandleTarget(
    const Expr& expr,
    const ClassDecl* const activeClass,
    const SymbolTable& symbols
)noexcept{
    const FieldDecl* const field = ResolveFieldDeclForExpr(expr, activeClass, symbols);
    return field != nullptr && field->isConst;
}

[[nodiscard]] b8 IsImmutableGpuHandleSource(
    const Expr& expr,
    const ClassDecl* const activeClass,
    const MethodDecl* const activeMethod,
    const SymbolTable& symbols
)noexcept{
    const Expr* cur = &expr;
    while(cur){
        if(const FieldDecl* const field = ResolveFieldDeclForExpr(*cur, activeClass, symbols); field && field->isConst)
            return true;
        if(cur->kind == ExprKind::MemberAccess || cur->kind == ExprKind::Index){
            cur = cur->lhs;
            continue;
        }
        if(cur->kind == ExprKind::ThisMember)
            return activeMethod && activeMethod->isConst;
        if(cur->kind == ExprKind::Identifier){
            if(cur->resolvedLocalDecl){
                if(cur->resolvedLocalDecl->kind == StmtKind::ForRange)
                    return cur->resolvedLocalDecl->rangeMode == ParamPassingMode::In;
                return cur->resolvedLocalDecl->isConst;
            }
            if(activeMethod){
                for(const ParamDecl& p : activeMethod->params){
                    if(p.name == cur->text)
                        return p.mode == ParamPassingMode::In;
                }
            }
            return false;
        }
        return false;
    }
    return false;
}

[[nodiscard]] b8 IsSlangAssignableSubscriptReturnExpr(
    const Expr& expr,
    const ClassDecl* const ownerClass,
    const MethodDecl* const activeMethod,
    const SymbolTable& symbols,
    const b8 allowBareThis
)noexcept{
    switch(expr.kind){
    case ExprKind::ThisMember:
        return (allowBareThis || !expr.text.empty())
            && !(activeMethod && activeMethod->isConst)
            && !IsReadOnlyGpuHandleTarget(expr, ownerClass, symbols);
    case ExprKind::Identifier:{
        if(expr.isBuiltinConstant || expr.resolvedLocalDecl != nullptr || !activeMethod)
            return false;
        for(const ParamDecl& p : activeMethod->params){
            if(p.name == expr.text)
                return p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out;
        }
        return false;
    }
    case ExprKind::MemberAccess:
        return !IsReadOnlyGpuHandleTarget(expr, ownerClass, symbols)
            && expr.lhs != nullptr
            && IsSlangAssignableSubscriptReturnExpr(*expr.lhs, ownerClass, activeMethod, symbols, true);
    case ExprKind::Index:
        if(!expr.lhs)
            return false;
        if(const TypeRef* lhsType = expr.lhs->cachedTypeRef ? symbols.unwrapTypeAlias(expr.lhs->cachedTypeRef) : nullptr){
            const MStringView baseName = symbols.resolveBaseTypeName(lhsType->name);
            const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
            if(hk != GpuHandleKind::None){
                const b8 writableKind = (hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Ptr || hk == GpuHandleKind::RWRawBuffer);
                return writableKind && !IsImmutableGpuHandleSource(*expr.lhs, ownerClass, activeMethod, symbols);
            }
        }
        return IsSlangAssignableSubscriptReturnExpr(*expr.lhs, ownerClass, activeMethod, symbols, true);
    default:
        return false;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SlangPortabilityChecker::checkTranslationUnit(const TranslationUnit& unit, MVector<ParseError>& errors)const{
    b8 ok = true;

    for(const EnumDecl* enumDecl : unit.enums){
        if(!enumDecl || !enumDecl->isGpuReachable)
            continue;
        if(enumDecl->isExtern && !enumDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, enumDecl->span, "'extern' enum without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(enumDecl->isImported || enumDecl->isExtern)
            continue;
        if(SlangSemantics::MapScalarType(enumDecl->sizeTypeName).empty()){
            ReportAdhdDiagnostic(m_arena, errors, enumDecl->span, "enum underlying type is not portable to Slang output");
            ok = false;
        }
        for(const EnumEntry& entry : enumDecl->entries){
            if(entry.valueExpr && !checkExpr(*entry.valueExpr, {}, {}, errors))
                ok = false;
        }
    }

    for(const TypeAliasDecl* aliasDecl : unit.typeAliases){
        if(!aliasDecl || !aliasDecl->isGpuReachable)
            continue;
        if(aliasDecl->isExtern && !aliasDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, aliasDecl->span, "'extern' type alias without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(aliasDecl->isImported || aliasDecl->isExtern)
            continue;
        if(!checkTemplateParams(aliasDecl->templateParams, aliasDecl->templateParams, {}, errors))
            ok = false;
        if(aliasDecl->aliasedType && !checkTypeRef(*aliasDecl->aliasedType, aliasDecl->templateParams, {}, errors))
            ok = false;
    }

    for(const Stmt* globalConst : unit.globalConstants){
        if(!globalConst || !globalConst->isGpuReachable)
            continue;
        if(globalConst->isExtern && !globalConst->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, globalConst->span, "'extern' global constant without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(globalConst->isImported || globalConst->isExtern)
            continue;
        if(!checkStmt(*globalConst, {}, {}, errors))
            ok = false;
    }

    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(!sg || !sg->isGpuReachable || sg->isImported)
            continue;
        if(sg->type && !checkTypeRef(*sg->type, {}, {}, errors))
            ok = false;
        if(sg->type){
            const TypeRef* sgUnwrapped = m_symbols.unwrapTypeAlias(sg->type);
            if(sgUnwrapped){
                const MStringView bufBase = m_symbols.resolveBaseTypeName(sgUnwrapped->name);
                const b8 isCb = (bufBase == "ConstantBuffer");
                const b8 isSb = (bufBase == "StructuredBuffer" || bufBase == "RWStructuredBuffer");
                if((isCb || isSb) && !sgUnwrapped->templateArgs.empty() && sgUnwrapped->templateArgs[0].type){
                    const TypeRef* innerType = m_symbols.unwrapTypeAlias(sgUnwrapped->templateArgs[0].type);
                    const GpuDataLayoutKind::Enum defaultLayout = isCb ? GpuDataLayoutKind::Std140 : GpuDataLayoutKind::Std430;
                    const GpuDataLayoutKind::Enum bufLayout = __hidden_adhd_slang_portability_checker::ResolveBufferDataLayoutKind(*sgUnwrapped, m_symbols, defaultLayout);
                    if(innerType){
                        const b8 checkOuterStride = true;
                        if(!__hidden_adhd_slang_portability_checker::ReportGpuAbiMismatchIfInvalid(*innerType, m_symbols, bufLayout, sg->span, m_arena, errors, checkOuterStride))
                            ok = false;
                    }
                }
            }
        }
    }

    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(!ifaceDecl || !ifaceDecl->isGpuReachable)
            continue;
        if(ifaceDecl->isExtern && !ifaceDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, ifaceDecl->span, "'extern' interface without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(ifaceDecl->isImported || ifaceDecl->isExtern)
            continue;
        if(!ifaceDecl->assetTypeName.empty()){
            ReportAdhdDiagnostic(m_arena, errors, ifaceDecl->span, "'[asset]' interface is not portable to Slang output");
            ok = false;
        }
        if(!checkTemplateParams(ifaceDecl->templateParams, ifaceDecl->templateParams, {}, errors))
            ok = false;
        for(const TypeRef* baseIface : ifaceDecl->baseInterfaces){
            if(baseIface && !checkTypeRef(*baseIface, ifaceDecl->templateParams, {}, errors))
                ok = false;
        }
        for(const MethodDecl* method : ifaceDecl->methods){
            if(method && method->isGpuReachable && !checkCallable(*method, nullptr, ifaceDecl->templateParams, true, errors))
                ok = false;
        }
    }

    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || !classDecl->isGpuReachable || classDecl->isMaterialPatch())
            continue;
        if(classDecl->isGpuPipeline && !classDecl->templateParams.empty())
            continue;
        if(classDecl->isExtern && !classDecl->isSlangExtern && !classDecl->isSlangStruct){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'extern' class without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(classDecl->isSlangStruct){
            if(!classDecl->templateParams.empty() || !classDecl->implementedInterfaces.empty() || classDecl->concreteBase != nullptr){
                ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "GPU-reachable 'extern class' cannot have template parameters or base types");
                ok = false;
            }
            if(!classDecl->methods.empty()){
                ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "GPU-reachable 'extern class' without '[slang_header]' cannot declare methods");
                ok = false;
            }
            if(classDecl->fields.empty()){
                ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "GPU-reachable 'extern class' without '[slang_header]' must declare at least one field");
                ok = false;
            }
            for(const FieldDecl* field : classDecl->fields){
                if(!field)
                    continue;
                if(field->isStatic || field->usesClassArena){
                    ReportAdhdDiagnostic(m_arena, errors, field->span, "static and arena-backed fields are not portable to Slang output");
                    ok = false;
                }
                if(field->type && !checkTypeRef(*field->type, {}, {}, errors))
                    ok = false;
            }
            continue;
        }
        if(classDecl->isExtern)
            continue;
        if(classDecl->isArenaOwner || classDecl->needsClassArena){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'[arena]' or arena-backed class is not portable to Slang output");
            ok = false;
        }
        if(classDecl->isExtensible || classDecl->concreteBase != nullptr){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'[extensible]' and concrete class inheritance are not portable to Slang output");
            ok = false;
        }
        if(
            !classDecl->assetTypeName.empty()
            || !classDecl->systemTypeName.empty()
            || !classDecl->subsystemTypeName.empty()
            || !classDecl->componentTypeName.empty()
        ){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'[asset]', '[system]', '[subsystem]', and '[component]' classes are not portable to Slang output");
            ok = false;
        }
        if(classDecl->hasExplicitDestructor){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "destructors are not portable to Slang output");
            ok = false;
        }
        if(!classDecl->friendClasses.empty()){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "C++ friend declarations are not portable to Slang output");
            ok = false;
        }
        if(!checkTemplateParams(classDecl->templateParams, classDecl->templateParams, {}, errors))
            ok = false;
        for(const TypeRef* iface : classDecl->implementedInterfaces){
            if(iface && !checkTypeRef(*iface, classDecl->templateParams, {}, errors))
                ok = false;
        }
        for(const FieldDecl* field : classDecl->fields){
            if(!field)
                continue;
            if(field->isStatic || field->usesClassArena){
                ReportAdhdDiagnostic(m_arena, errors, field->span, "static and arena-backed fields are not portable to Slang output");
                ok = false;
            }
            if(field->type && !checkTypeRef(*field->type, classDecl->templateParams, {}, errors))
                ok = false;
            if(field->defaultExpr && !checkExpr(*field->defaultExpr, classDecl->templateParams, {}, errors))
                ok = false;
            for(const Expr* ctorArg : field->ctorArgs){
                if(ctorArg && !checkExpr(*ctorArg, classDecl->templateParams, {}, errors))
                    ok = false;
            }
        }
        for(const MethodDecl* method : classDecl->methods){
            if(method && method->isGpuReachable && !method->isSynthesizedMaterialMethod && !checkCallable(*method, classDecl, classDecl->templateParams, false, errors))
                ok = false;
        }
    }

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isGpuReachable)
            continue;
        if(fn->isGpuKernel && !fn->templateParams.empty())
            continue;
        if(fn->isExtern && !fn->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, fn->span, "'extern' function without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(fn->isImported || fn->isExtern)
            continue;
        if(!checkCallable(*fn, nullptr, fn->templateParams, !fn->hasBody, errors))
            ok = false;
    }

    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel && inst->templateKernel){
            m_activeTemplateParams = inst->templateKernel->templateParams;
            m_activeTemplateArgs = inst->templateArgs;
            if(!checkCallable(*inst->concreteKernel, nullptr, {}, false, errors))
                ok = false;
            m_activeTemplateParams = {};
            m_activeTemplateArgs = {};
        }
        if(inst->concretePipeline && inst->templatePipeline){
            m_activeTemplateParams = inst->templatePipeline->templateParams;
            m_activeTemplateArgs = inst->templateArgs;
            for(const MethodDecl* cm : inst->concretePipeline->methods){
                if(cm && cm->isGpuReachable && !checkCallable(*cm, inst->concretePipeline, {}, false, errors))
                    ok = false;
            }
            m_activeTemplateParams = {};
            m_activeTemplateArgs = {};
        }
    }

    if(!GpuPartitionAnalyzer::ValidateGpuRecursion(unit, m_symbols, m_arena, errors))
        ok = false;

    return ok;
}

b8 SlangPortabilityChecker::checkTypeRef(
    const TypeRef& type,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors,
    const u32 depth
)const{
    if(depth > 32u){
        ReportAdhdDiagnostic(m_arena, errors, type.span, "type recursion depth exceeded during Slang portability checking");
        return false;
    }

    if(type.isFuncType){
        ReportAdhdDiagnostic(m_arena, errors, type.span, "'Func<...>' function types are not portable to Slang output");
        return false;
    }

    if(type.isAuto)
        return true;

    if(!m_activeTemplateParams.empty() && FindTemplateParamByName(m_activeTemplateParams, type.name)){
        if(const TypeRef* subType = m_symbols.substituteTypeParams(type, m_activeTemplateParams, m_activeTemplateArgs)){
            const Span<const TemplateParamDecl> prevParams = m_activeTemplateParams;
            const Span<const TypeArg> prevArgs = m_activeTemplateArgs;
            m_activeTemplateParams = {};
            m_activeTemplateArgs = {};
            const b8 subOk = checkTypeRef(*subType, outerTemplateParams, innerTemplateParams, errors, depth + 1u);
            m_activeTemplateParams = prevParams;
            m_activeTemplateArgs = prevArgs;
            return subOk;
        }
    }

    if(FindTemplateParamByName(innerTemplateParams, type.name) || FindTemplateParamByName(outerTemplateParams, type.name)){
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    const MStringView baseName = m_symbols.resolveBaseTypeName(type.name);

    if(baseName == "Array"){
        if(type.templateArgs.size() < 2u || !type.templateArgs[0].type){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'Array<T, N>' requires element type and size argument in Slang output");
            return false;
        }
        return checkTypeRef(*type.templateArgs[0].type, outerTemplateParams, innerTemplateParams, errors, depth + 1u);
    }

    auto containsTemplateParam = [&](const auto& self, const TypeRef& tr, const u32 d)noexcept -> b8{
        if(d > 16u)
            return true;
        if(FindTemplateParamByName(outerTemplateParams, tr.name) || FindTemplateParamByName(innerTemplateParams, tr.name))
            return true;
        for(const TypeArg& ta : tr.templateArgs){
            if(ta.type && self(self, *ta.type, d + 1u))
                return true;
        }
        return false;
    };

    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind != GpuHandleKind::None){
        if(!BuiltinTypeSemantics::IsGpuTemplatedHandleKind(handleKind))
            return true;
        if(type.templateArgs.size() != 1u || !type.templateArgs[0].type){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "GPU handle type requires exactly one element type in Slang output");
            return false;
        }
        const TypeRef& elemType = *type.templateArgs[0].type;
        if(!checkTypeRef(elemType, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
            return false;
        if(handleKind == GpuHandleKind::Buffer || handleKind == GpuHandleKind::Span || handleKind == GpuHandleKind::Ptr || handleKind == GpuHandleKind::Constant){
            if(!containsTemplateParam(containsTemplateParam, elemType, 0u)){
                if(!__hidden_adhd_slang_portability_checker::ReportGpuAbiMismatchIfInvalid(elemType, m_symbols, GpuDataLayoutKind::Scalar, type.span, m_arena, errors, true))
                    return false;
            }
        }
        return true;
    }

    if(baseName == "Optional"){
        if(type.templateArgs.size() != 1u || !type.templateArgs[0].type){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'Optional<T>' requires exactly one element type in Slang output");
            return false;
        }
        if(m_symbols.resolveRefMode(type.templateArgs[0].type) != ParamPassingMode::None){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "reference 'Optional<in/mut T>' is not portable to Slang output");
            return false;
        }
        return checkTypeRef(*type.templateArgs[0].type, outerTemplateParams, innerTemplateParams, errors, depth + 1u);
    }

    if(!SlangSemantics::MapBuiltinValueType(baseName).empty()){
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    if(IsShaderOnlyBuiltinType(baseName)){
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        const b8 isCb = (baseName == "ConstantBuffer");
        const b8 isSb = (baseName == "StructuredBuffer" || baseName == "RWStructuredBuffer");
        if(ok && (isCb || isSb) && !type.templateArgs.empty() && type.templateArgs[0].type){
            const TypeRef* innerType = m_symbols.unwrapTypeAlias(type.templateArgs[0].type);
            if(!innerType)
                innerType = type.templateArgs[0].type;
            if(innerType && !containsTemplateParam(containsTemplateParam, *innerType, 0u)){
                const GpuDataLayoutKind::Enum defaultLayout = isCb ? GpuDataLayoutKind::Std140 : GpuDataLayoutKind::Std430;
                const GpuDataLayoutKind::Enum bufLayout = __hidden_adhd_slang_portability_checker::ResolveBufferDataLayoutKind(type, m_symbols, defaultLayout);
                if(!__hidden_adhd_slang_portability_checker::ReportGpuAbiMismatchIfInvalid(*innerType, m_symbols, bufLayout, type.span, m_arena, errors, true))
                    return false;
            }
        }
        return ok;
    }

    if(const EnumDecl* enumDecl = m_symbols.findEnum(type.name)){
        if(m_symbols.findGpuVariantOwnerForEnum(enumDecl) != nullptr){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "host-only GPU shader variant enum cannot be used in Slang output");
            return false;
        }
        if(enumDecl->isExtern && !enumDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' enum without '[slang_header]' is not portable to Slang output");
            return false;
        }
        return true;
    }

    if(const InterfaceDecl* ifaceDecl = m_symbols.findInterface(type.name)){
        if(ifaceDecl->isExtern && !ifaceDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' interface without '[slang_header]' is not portable to Slang output");
            return false;
        }
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    if(const ClassDecl* classDecl = m_symbols.findClass(type.name)){
        if(classDecl->isExtern && !classDecl->isSlangExtern && !classDecl->isSlangStruct){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' class without '[slang_header]' is not portable to Slang output");
            return false;
        }
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    if(const TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(type.name)){
        if(aliasDecl->isExtern && !aliasDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' type alias without '[slang_header]' is not portable to Slang output");
            return false;
        }
        b8 ok = true;
        if(aliasDecl->aliasedType && !aliasDecl->isExtern && !checkTypeRef(*aliasDecl->aliasedType, aliasDecl->templateParams, {}, errors, depth + 1u))
            ok = false;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    ReportAdhdDiagnostic(m_arena, errors, type.span, "type is not portable to Slang output");
    return false;
}

b8 SlangPortabilityChecker::checkTemplateParams(
    const Span<const TemplateParamDecl> params,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    for(const TemplateParamDecl& tp : params){
        if(tp.constValueType){
            const MStringView baseConstType = m_symbols.resolveBaseTypeName(tp.constValueType->name);
            if(SlangSemantics::MapScalarType(baseConstType).empty() || baseConstType == "void" || baseConstType == "f16" || baseConstType == "f32" || baseConstType == "f64"){
                ReportAdhdDiagnostic(m_arena, errors, tp.span, "non-type generic parameter must be a Slang-portable integral or bool type");
                ok = false;
            }
        }
        for(const TypeRef* bound : tp.interfaceBounds){
            if(bound && !checkTypeRef(*bound, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
    }
    return ok;
}

b8 SlangPortabilityChecker::checkCallable(
    const MethodDecl& method,
    const ClassDecl* ownerClass,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const b8 allowBodyless,
    MVector<ParseError>& errors
)const{
    if(method.isExtern && !method.isSlangExtern){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "'extern' callable without '[slang_header]' is not portable to Slang output");
        return false;
    }
    if(method.isImported || method.isExtern)
        return true;

    b8 ok = true;
    if(method.isDestructor){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "destructors are not portable to Slang output");
        ok = false;
    }
    if(
        method.usesScratchArena
        || method.usesTaskScope
        || method.injectsCallerArena
        || method.returnsFromOwnerArena
        || method.hasSynthesizedArenaParams
        || method.isVariadic
        || (method.returnsReference && !(method.isOperator && method.name == OperatorSemantics::s_SubscriptSymbol))
        || method.returnsBorrowedView
    ){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "CPU-specific callable attributes, variadics, arenas, or reference/borrow returns are not portable to Slang output");
        ok = false;
    }
    if(method.returnType && method.returnType->refMode == ParamPassingMode::Mut && method.isOperator && method.name == OperatorSemantics::s_SubscriptSymbol && method.hasBody){
        if(!__hidden_adhd_slang_portability_checker::ValidateSubscriptSetterReturns(Span<const Stmt* const>(method.body.data(), method.body.size()), ownerClass, &method, m_symbols, m_arena, errors))
            ok = false;
    }
    if(!allowBodyless && !method.hasBody){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "bodyless method/function definition is not portable to Slang output");
        ok = false;
    }

    const b8 isNonThreadGroupStage =
        ownerClass && ownerClass->isGpuPipeline && method.access == AccessSpecifier::Public && !SymbolTable::StageSupportsThreadGroupSemantics(GpuPartitionAnalyzer::EffectivePipelineStageName(method));
    if(isNonThreadGroupStage && method.deducedKernelSemanticMask != KernelSemanticBit::None){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "thread/group index functions ('GpuIndex', 'GpuLocalIndex', 'GpuGroupId', 'GpuGroupIndex') can only be called from 'compute', 'mesh', or 'amplification' shader stages");
        ok = false;
    }
    if(method.isOperator && method.deducedKernelSemanticMask != KernelSemanticBit::None){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "custom GPU operators cannot call thread/group index intrinsics ('GpuIndex', 'GpuLocalIndex', 'GpuGroupId', 'GpuGroupIndex')");
        ok = false;
    }
    if(method.deducedStageRequirementMask != ShaderStageRequirementBit::None){
        if(method.deducedStageRequirementMask == ShaderStageRequirementBit::AllStages){
            ReportAdhdDiagnostic(m_arena, errors, method.span, "shader function mixes stage-specific intrinsics from incompatible shader stages");
            ok = false;
        }
        else{
            MStringView entryStage;
            if(method.isGpuKernel)
                entryStage = "compute";
            else if(ownerClass && ownerClass->isGpuPipeline && method.access == AccessSpecifier::Public && !method.isConstructor && !method.isDestructor && !method.isOperator)
                entryStage = GpuPartitionAnalyzer::EffectivePipelineStageName(method);
            if(!entryStage.empty()){
                u32 stageBit = ShaderStageRequirementBit::OtherStage;
                if(entryStage == "raygeneration") stageBit = ShaderStageRequirementBit::RayGen;
                else if(entryStage == "anyhit") stageBit = ShaderStageRequirementBit::AnyHit;
                else if(entryStage == "closesthit") stageBit = ShaderStageRequirementBit::ClosestHit;
                else if(entryStage == "miss") stageBit = ShaderStageRequirementBit::Miss;
                else if(entryStage == "intersection") stageBit = ShaderStageRequirementBit::Intersection;
                else if(entryStage == "callable") stageBit = ShaderStageRequirementBit::Callable;
                else if(entryStage == "mesh") stageBit = ShaderStageRequirementBit::Mesh;
                else if(entryStage == "amplification") stageBit = ShaderStageRequirementBit::Amplification;
                else if(entryStage == "hull") stageBit = ShaderStageRequirementBit::Hull;
                else if(entryStage == "domain") stageBit = ShaderStageRequirementBit::Domain;
                else if(entryStage == "geometry") stageBit = ShaderStageRequirementBit::Geometry;
                if((method.deducedStageRequirementMask & stageBit) != 0u){
                    ReportAdhdDiagnostic(m_arena, errors, method.span, "stage-specific shader intrinsic cannot be used in this shader stage");
                    ok = false;
                }
            }
        }
    }

    if(!checkTemplateParams(method.templateParams, outerTemplateParams, method.templateParams, errors))
        ok = false;

    if(method.returnType && !checkTypeRef(*method.returnType, outerTemplateParams, method.templateParams, errors))
        ok = false;

    const b8 isPipelineStage = (ownerClass && ownerClass->isGpuPipeline && method.access == AccessSpecifier::Public);
    const b8 isPipelinePatchConst = (ownerClass && ownerClass->isGpuPipeline && GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(*ownerClass) == &method);
    const b8 isEntryMethod = method.isGpuKernel || SymbolTable::IsShaderEntrypoint(method) || isPipelineStage || isPipelinePatchConst;
    const b8 isFragmentEntry = isPipelineStage && method.name == "fragment";
    for(usize paramIdx = 0u; paramIdx < method.params.size(); ++paramIdx){
        const ParamDecl& param = method.params[paramIdx];
        if((param.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u && !isFragmentEntry){
            ReportAdhdDiagnostic(m_arena, errors, param.span, "'[perprimitive]' is only valid on 'fragment' shader input parameters");
            ok = false;
        }
        if(param.retainsBorrow || param.forwardsArgument || param.copiesArgument){
            ReportAdhdDiagnostic(m_arena, errors, param.span, "'borrow', 'forward', and 'copy' parameter modes are not portable to Slang output");
            ok = false;
        }
        if(param.type){
            const TypeRef* pUnwFunc = m_symbols.unwrapTypeAlias(param.type);
            if(pUnwFunc && pUnwFunc->isFuncType){
                if(isEntryMethod || param.mode == ParamPassingMode::Mut || param.mode == ParamPassingMode::Out){
                    ReportAdhdDiagnostic(m_arena, errors, param.span, "'Func<...>' in Slang output is only supported as an 'in' parameter on non-entrypoint helper functions");
                    ok = false;
                }
                if(pUnwFunc->funcReturnType && !checkTypeRef(*pUnwFunc->funcReturnType, outerTemplateParams, method.templateParams, errors))
                    ok = false;
                for(const FuncParamType& fp : pUnwFunc->funcParams){
                    if(fp.type && !checkTypeRef(*fp.type, outerTemplateParams, method.templateParams, errors))
                        ok = false;
                }
            }
            else if(!checkTypeRef(*param.type, outerTemplateParams, method.templateParams, errors)){
                ok = false;
            }
        }
        if(param.type && (method.isGpuKernel || isPipelineStage || isPipelinePatchConst)){
            if((isPipelineStage || isPipelinePatchConst) && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerClass, method, paramIdx, param, m_symbols))
                continue;
            const TypeRef* pUnwrapped = m_symbols.unwrapTypeAlias(param.type);
            const TypeRef& pEff = pUnwrapped ? *pUnwrapped : *param.type;
            const MStringView pBase = m_symbols.resolveBaseTypeName(pEff.name);
            const GpuHandleKind::Enum pHk = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
            const TypeRef* abiType = nullptr;
            constexpr GpuDataLayoutKind::Enum abiLayout = GpuDataLayoutKind::Scalar;
            if((pHk == GpuHandleKind::Span || pHk == GpuHandleKind::Buffer || pHk == GpuHandleKind::Ptr || pHk == GpuHandleKind::Constant)
                && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                abiType = m_symbols.unwrapTypeAlias(pEff.templateArgs[0].type);
                if(!abiType)
                    abiType = pEff.templateArgs[0].type;
            }
            else if(pHk == GpuHandleKind::None && pBase != "b8"){
                abiType = &pEff;
            }
            if(abiType){
                if(!__hidden_adhd_slang_portability_checker::ReportGpuAbiMismatchIfInvalid(*abiType, m_symbols, abiLayout, param.span, m_arena, errors))
                    ok = false;
            }
        }
    }

    if(method.hasBody){
        const MethodDecl* const prevActiveMethod = m_activeMethod;
        m_activeMethod = &method;
        if(ownerClass){
            if(!checkStatementList(method.body, ownerClass->templateParams, method.templateParams, errors))
                ok = false;
        }
        else{
            if(!checkStatementList(method.body, outerTemplateParams, method.templateParams, errors))
                ok = false;
        }
        m_activeMethod = prevActiveMethod;
    }

    return ok;
}

b8 SlangPortabilityChecker::checkStatementList(
    const Span<const Stmt* const> stmts,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    for(const Stmt* stmt : stmts){
        if(stmt && !checkStmt(*stmt, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
    }
    return ok;
}

b8 SlangPortabilityChecker::checkStmt(
    const Stmt& stmt,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    if(stmt.usesScratchArena || stmt.isExtern){
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "scratch arena or 'extern' statements are not portable to Slang output");
        return false;
    }

    switch(stmt.kind){
    case StmtKind::ParallelForRange:
    case StmtKind::ParallelForIndex:
    case StmtKind::ParallelBlock:
    case StmtKind::ParallelCall:
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "CPU task parallel constructs are not portable to Slang output");
        return false;
    case StmtKind::GpuFor:
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "'gpu_for' cannot be compiled inside GPU/Slang code");
        return false;
    case StmtKind::Diagnostic:{
        const b8 isAssert = stmt.diagnosticKind == DiagnosticKind::Assert;
        if(stmt.arguments.empty()){
            ReportAdhdDiagnostic(m_arena, errors, stmt.span, "GPU diagnostic statement requires at least one argument");
            return false;
        }
        b8 ok = true;
        if(isAssert){
            if(!stmt.arguments[0] || !checkExpr(*stmt.arguments[0], outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        const usize fmtIdx = isAssert ? 1u : 0u;
        if(stmt.arguments.size() > fmtIdx){
            const Expr* fmtExpr = stmt.arguments[fmtIdx];
            if(!fmtExpr || fmtExpr->kind != ExprKind::StringLiteral || fmtExpr->injectScratchArena || fmtExpr->useAdhdMapIndex || fmtExpr->formatArgWrapKind != 0u){
                ReportAdhdDiagnostic(m_arena, errors, fmtExpr ? fmtExpr->span : stmt.span, "GPU diagnostic format message must be a string literal");
                return false;
            }
            for(usize i = fmtIdx + 1u; i < stmt.arguments.size(); ++i){
                const Expr* arg = stmt.arguments[i];
                if(!arg){
                    ok = false;
                    continue;
                }
                if(!checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
                SlangPrintfValueInfo printfInfo{};
                if(!SlangTypeEmitter::TryClassifyPrintfValue(*arg, m_symbols, printfInfo)){
                    ReportAdhdDiagnostic(m_arena, errors, arg->span, "diagnostic argument type is not printable in Slang output");
                    ok = false;
                }
            }
            usize placeholderCount = 0u;
            if(!SlangTypeEmitter::FormatPrintfMessage(fmtExpr->text, {}, nullptr, placeholderCount)){
                ReportAdhdDiagnostic(m_arena, errors, fmtExpr->span, "unbalanced '{}' placeholder in GPU diagnostic format string");
                ok = false;
            }
            else if(placeholderCount != (stmt.arguments.size() - (fmtIdx + 1u))){
                ReportAdhdDiagnostic(m_arena, errors, fmtExpr->span, "GPU diagnostic format placeholder count does not match argument count");
                ok = false;
            }
        }
        return ok;
    }
    case StmtKind::Block:
        return checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors);
    case StmtKind::VarDecl:{
        b8 ok = true;
        const b8 hasStaticCallableInit = stmt.expr
            && (stmt.expr->kind == ExprKind::Lambda || (stmt.expr->kind == ExprKind::Identifier && stmt.expr->resolvedCallee));
        const TypeRef* varUnw = stmt.varType ? m_symbols.unwrapTypeAlias(stmt.varType) : nullptr;
        const TypeRef* infUnw = stmt.inferredAutoType ? m_symbols.unwrapTypeAlias(stmt.inferredAutoType) : nullptr;
        auto checkFuncTypeParts = [&](const TypeRef& fnType){
            if(fnType.funcReturnType && !checkTypeRef(*fnType.funcReturnType, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
            for(const FuncParamType& fp : fnType.funcParams){
                if(fp.type && !checkTypeRef(*fp.type, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
            }
        };
        if(stmt.varType && !stmt.varType->isAuto){
            if(hasStaticCallableInit && stmt.isConst && varUnw && varUnw->isFuncType)
                checkFuncTypeParts(*varUnw);
            else if(!checkTypeRef(*stmt.varType, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        else if(stmt.inferredAutoType){
            if(hasStaticCallableInit && infUnw && infUnw->isFuncType)
                checkFuncTypeParts(*infUnw);
            else if(!checkTypeRef(*stmt.inferredAutoType, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        if(stmt.varType && m_symbols.resolveRefMode(stmt.varType) != ParamPassingMode::None){
            ReportAdhdDiagnostic(m_arena, errors, stmt.span, "local reference variables are not portable to Slang output");
            ok = false;
        }
        if(stmt.expr && !checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        for(const Expr* arg : stmt.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        if(!stmt.isConst){
            const TypeRef* varEffType = (stmt.varType && !stmt.varType->isAuto) ? stmt.varType : stmt.inferredAutoType;
            const ClassDecl* const activeClass = m_activeMethod ? m_activeMethod->declaringClass : nullptr;
            if(varEffType && GpuPartitionAnalyzer::ContainsGpuBufferOrSpanHandle(*varEffType, m_symbols)){
                if(stmt.expr && __hidden_adhd_slang_portability_checker::IsImmutableGpuHandleSource(*stmt.expr, activeClass, m_activeMethod, m_symbols)){
                    ReportAdhdDiagnostic(m_arena, errors, stmt.span, "cannot copy read-only GPU buffer/span handle into a mutable variable; declare it 'const' or pass the owning parameter as 'mut'");
                    ok = false;
                }
                else if(stmt.isCtorInit){
                    for(const Expr* arg : stmt.arguments){
                        if(arg && arg->cachedTypeRef
                            && GpuPartitionAnalyzer::ContainsGpuBufferOrSpanHandle(*arg->cachedTypeRef, m_symbols)
                            && __hidden_adhd_slang_portability_checker::IsImmutableGpuHandleSource(*arg, activeClass, m_activeMethod, m_symbols)){
                            ReportAdhdDiagnostic(m_arena, errors, stmt.span, "cannot copy read-only GPU buffer/span handle into a mutable variable; declare it 'const' or pass the owning parameter as 'mut'");
                            ok = false;
                            break;
                        }
                    }
                }
            }
        }
        return ok;
    }
    case StmtKind::ExprStmt:
    case StmtKind::Return:
        return stmt.expr ? checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors) : true;
    case StmtKind::If:{
        b8 ok = true;
        if(stmt.condition && !checkExpr(*stmt.condition, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.elseStatements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::Switch:{
        b8 ok = true;
        if(stmt.expr && !checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr && !checkExpr(*sc.matchExpr, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
            if(!checkStatementList(sc.statements, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        return ok;
    }
    case StmtKind::ForRange:{
        b8 ok = true;
        const TypeRef* containerType = stmt.expr ? m_symbols.unwrapTypeAlias(stmt.expr->cachedTypeRef) : nullptr;
        const MStringView containerBase = containerType ? m_symbols.resolveBaseTypeName(containerType->name) : MStringView{};
        const b8 validArray = (containerBase == "Array" && containerType->templateArgs.size() >= 2u);
        const b8 validGpuSpan = (BuiltinTypeSemantics::ClassifyGpuHandleType(containerBase) == GpuHandleKind::Span && !containerType->templateArgs.empty() && containerType->templateArgs[0].type != nullptr);
        if(!containerType || (!validArray && !validGpuSpan)){
            ReportAdhdDiagnostic(
                m_arena,
                errors,
                stmt.span,
                BuiltinTypeSemantics::ClassifyGpuHandleType(containerBase) == GpuHandleKind::Buffer
                    ? "range-based 'for' in Slang output does not support unsized 'GpuBuffer<T>'; use 'GpuSpan<T>' or an indexed 'for' loop"
                    : "range-based 'for' in Slang output only supports 'Array<T, N>' or 'GpuSpan<T>'"
            );
            ok = false;
        }
        else if(stmt.rangeMode == ParamPassingMode::Mut && validArray && !validGpuSpan){
            const auto isPureArrayLvaluePath = [&](const auto& self, const Expr* const e)noexcept -> b8{
                if(!e)
                    return false;
                switch(e->kind){
                case ExprKind::ThisMember:
                    return !e->text.empty();
                case ExprKind::Identifier:
                    return !e->isBuiltinConstant && !e->resolvedCallee && !m_symbols.findGlobalConstant(e->text);
                case ExprKind::MemberAccess:
                case ExprKind::Index:
                    return self(self, e->lhs);
                default:
                    return false;
                }
            };
            if(!isPureArrayLvaluePath(isPureArrayLvaluePath, stmt.expr)){
                ReportAdhdDiagnostic(
                    m_arena,
                    errors,
                    stmt.span,
                    "mutable range-based 'for' over 'Array<T, N>' requires an assignable lvalue container expression in Slang output"
                );
                ok = false;
            }
        }
        if(stmt.varType && !stmt.varType->isAuto && !checkTypeRef(*stmt.varType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(stmt.expr && !checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::ForIndex:{
        b8 ok = true;
        if(stmt.initStmt && !checkStmt(*stmt.initStmt, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(stmt.condition && !checkExpr(*stmt.condition, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(stmt.stepExpr && !checkExpr(*stmt.stepExpr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::While:
    case StmtKind::DoWhile:{
        b8 ok = true;
        if(stmt.condition && !checkExpr(*stmt.condition, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::Break:
    case StmtKind::Continue:
    case StmtKind::Discard:
        return true;
    }
    return true;
}

b8 SlangPortabilityChecker::checkExpr(
    const Expr& expr,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    if(
        expr.injectScratchArena
        || expr.injectClassArena
        || expr.returnsFromThisArena
        || expr.useAdhdMapIndex
        || expr.isStringSubstr
        || expr.adaptToTChar
        || expr.adaptToByteView
        || expr.formatArgWrapKind != 0u
    ){
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "CPU arena, string, or container operations are not portable to Slang output");
        return false;
    }

    if(expr.isGpuHostIntrinsic()){
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "GPU host launch and reflection intrinsics cannot be called from GPU/Slang code");
        return false;
    }

    if(expr.materialIntrinsicKind != Expr::MaterialIntrinsicKind::None){
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "host material layout/packing intrinsic cannot be used inside GPU/Slang code");
        return false;
    }

    if(expr.isGpuLoadMaterial()){
        b8 loadOk = true;
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                loadOk = false;
        }
        return loadOk;
    }

    if(expr.isGpuDispatchInterface()){
        b8 dispOk = true;
        if(expr.lhs && expr.lhs->lhs){
            for(const Expr* dispArg : expr.lhs->lhs->arguments){
                if(dispArg && !checkExpr(*dispArg, outerTemplateParams, innerTemplateParams, errors))
                    dispOk = false;
            }
        }
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                dispOk = false;
        }
        return dispOk;
    }

    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::InterfaceStateByteSize){
        if(expr.callTemplateArgs.size() == 1u && expr.callTemplateArgs[0].type)
            return checkTypeRef(*expr.callTemplateArgs[0].type, outerTemplateParams, innerTemplateParams, errors);
        return true;
    }

    b8 ok = true;
    switch(expr.kind){
    case ExprKind::Lambda:{
        b8 lambdaOk = true;
        if(expr.hasMutLocalCapture || expr.hasMutContainerCapture){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'mut' lambda captures are not portable to Slang/SPIR-V (no local reference pointers on GPU); capture by value or pass a GPU buffer handle instead");
            lambdaOk = false;
        }
        if(expr.lambdaUsesScratchArena || expr.lambdaUsesTaskScope || expr.lambdaInjectsCallerArena){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "lambdas using CPU arenas or task scopes are not portable to Slang output");
            lambdaOk = false;
        }
        for(const LambdaCapture& cap : expr.lambdaCaptures){
            if(cap.mode == ParamPassingMode::Mut){
                ReportAdhdDiagnostic(m_arena, errors, cap.span, "'mut' lambda captures (including 'mut this') are not portable to Slang/SPIR-V");
                lambdaOk = false;
            }
            if(cap.capturedType && !checkTypeRef(*cap.capturedType, outerTemplateParams, innerTemplateParams, errors))
                lambdaOk = false;
        }
        for(const ParamDecl& lp : expr.lambdaParams){
            if(lp.type && !checkTypeRef(*lp.type, outerTemplateParams, innerTemplateParams, errors))
                lambdaOk = false;
        }
        if(expr.lambdaReturnType && !checkTypeRef(*expr.lambdaReturnType, outerTemplateParams, innerTemplateParams, errors))
            lambdaOk = false;
        if(!checkStatementList(expr.lambdaBody, outerTemplateParams, innerTemplateParams, errors))
            lambdaOk = false;
        return lambdaOk;
    }
    case ExprKind::StringLiteral:
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "string literals are not portable to Slang output");
        return false;
    case ExprKind::LayoutQuery:
        if(expr.layoutQuery != LayoutQueryKind::Size && expr.layoutQuery != LayoutQueryKind::Alignment){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "only 'size_of' and 'align_of' layout queries are portable to Slang output");
            return false;
        }
        if(expr.targetType && !checkTypeRef(*expr.targetType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    case ExprKind::HalfLiteral:
        return true;
    case ExprKind::Identifier:
        if(expr.isBuiltinConstant){
            if(const BuiltinGlobalConstantInfo* constInfo = FindBuiltinGlobalConstant(expr.text); constInfo && constInfo->isShaderOnly)
                return true;
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ builtin global constant is not portable to Slang output");
            return false;
        }
        if(const Stmt* globalConst = m_symbols.findGlobalConstant(expr.text); globalConst && globalConst->isExtern && !globalConst->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' constant reference without '[slang_header]' is not portable to Slang output");
            return false;
        }
        return true;
    case ExprKind::ScopeAccess:{
        if(expr.isBuiltinConstant){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ builtin scoped constant is not portable to Slang output");
            return false;
        }
        if(!expr.scopeChain.empty()){
            if(expr.scopeChain.size() == 3u && m_symbols.findGpuVariantEnum(expr.scopeChain[0], expr.scopeChain[1]) != nullptr){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "host-only GPU shader variant enum cannot be used in Slang output");
                return false;
            }
            if(expr.scopeChain.size() == 2u){
                if(const GpuVariantTargetInfo* vt = m_symbols.findGpuVariantTarget(expr.scopeChain[0])){
                    if(expr.scopeChain[1] == "VariantName" || m_symbols.findGpuVariantStage(*vt, expr.scopeChain[1]) != nullptr){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "host-only GPU shader variant selector cannot be used in Slang output");
                        return false;
                    }
                }
            }
            if(const EnumDecl* e = m_symbols.findEnum(expr.scopeChain[0])){
                if(e->isExtern && !e->isSlangExtern){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' enum without '[slang_header]' is not portable to Slang output");
                    return false;
                }
            }
            else if(const ClassDecl* c = m_symbols.findClass(expr.scopeChain[0])){
                if(c->isExtern && !c->isSlangExtern){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' class scope access without '[slang_header]' is not portable to Slang output");
                    return false;
                }
            }
            else if(const BuiltinEnumInfo* builtinEnum = FindBuiltinEnum(expr.scopeChain[0]); builtinEnum && !builtinEnum->isShaderOnly){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ builtin enum is not portable to Slang output");
                return false;
            }
        }
        return true;
    }
    case ExprKind::MemberAccess:
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && !m_symbols.findGlobalConstant(expr.lhs->text)){
            MStringView targetTypeName = expr.lhs->text;
            b8 matchedTemplateTypeArg = false;
            if(!m_activeTemplateParams.empty()){
                const usize cnt = m_activeTemplateParams.size() < m_activeTemplateArgs.size() ? m_activeTemplateParams.size() : m_activeTemplateArgs.size();
                for(usize i = 0u; i < cnt; ++i){
                    if(m_activeTemplateParams[i].name == targetTypeName && m_activeTemplateArgs[i].type){
                        const TypeRef* unw = m_symbols.unwrapTypeAlias(m_activeTemplateArgs[i].type);
                        targetTypeName = unw ? unw->name : m_activeTemplateArgs[i].type->name;
                        matchedTemplateTypeArg = true;
                        break;
                    }
                }
            }
            const MStringView baseName = m_symbols.resolveBaseTypeName(targetTypeName);
            if(BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text)){
                if(BuiltinTypeSemantics::IsNumericScalarType(baseName)){
                    if(SlangSemantics::MapScalarLimitLiteral(baseName, expr.text).empty()){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "scalar limit member is not portable to Slang output");
                        return false;
                    }
                    return true;
                }
                if(matchedTemplateTypeArg){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "scalar limit member requires a numeric scalar type");
                    return false;
                }
            }
        }
        if(expr.lhs && !checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    case ExprKind::Call:{
        if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::VariantName
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::WaveSize
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConst
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConstId
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildSpecializations
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::PipelineStateKey
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildVertexAttributes
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildRenderState
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildPipelineDesc
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildFramebufferInfo
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildRayTracingStateConfig){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "host-only GPU intrinsic cannot be used in Slang output");
            return false;
        }
        if(expr.lhs){
            if(expr.lhs->kind == ExprKind::Identifier){
                const MStringView callee = expr.lhs->text;
                if(expr.isBuiltinCall){
                    const MStringView baseCallee = m_symbols.resolveBaseTypeName(callee);
                    const BuiltinNumericInfo& numeric = FindBuiltinNumericInfo(callee);
                    if(!numeric.supportsGpuDouble){
                        for(const Expr* arg : expr.arguments){
                            if(arg && __hidden_adhd_slang_portability_checker::IsDoubleMathOperand(*arg, m_symbols, m_activeTemplateParams, m_activeTemplateArgs)){
                                MString message("'", m_arena);
                                message.append(callee.data(), callee.size());
                                message.append("' does not support double precision on the GPU. Use f32 or VectorSingle, or keep this operation on the CPU");
                                ReportAdhdDiagnostic(m_arena, errors, expr.span, MStringView(message.data(), message.size()));
                                ok = false;
                                break;
                            }
                        }
                    }
                    if(!__hidden_adhd_slang_portability_checker::IsSlangConstructibleBuiltinType(baseCallee)
                        && numeric.kind == SlangBuiltinCallKind::Unsupported
                        && FindShaderBuiltinFunctionSlangName(callee).empty()){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "builtin call is not supported in Slang output");
                        ok = false;
                    }
                }
                else if(expr.isUserCallableCall){
                    const usize argCount = expr.arguments.size();
                    const MethodDecl* fn = (expr.resolvedCallee && !expr.resolvedCallee->declaringClass)
                        ? expr.resolvedCallee
                        : m_symbols.findFreeFunction(callee, &argCount);
                    if(!fn)
                        fn = m_symbols.findFreeFunction(callee);
                    if(fn && fn->isExtern && !fn->isSlangExtern){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' function call without '[slang_header]' is not portable to Slang output");
                        ok = false;
                    }
                }
                else{
                    const MStringView baseCallee = m_symbols.resolveBaseTypeName(callee);
                    if(const ClassDecl* cls = m_symbols.findClass(baseCallee); cls && cls->isExtern){
                        if(!cls->isSlangExtern && !cls->isSlangStruct){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' type construction without '[slang_header]' is not portable to Slang output");
                            ok = false;
                        }
                    }
                    else if(!m_symbols.hasTypeSymbol(callee)
                        && !FindTemplateParamByName(innerTemplateParams, callee)
                        && !FindTemplateParamByName(outerTemplateParams, callee)
                        && !__hidden_adhd_slang_portability_checker::IsSlangConstructibleBuiltinType(baseCallee)
                    ){
                        const TypeArg* activeTarg = nullptr;
                        if(!m_activeTemplateParams.empty()){
                            const usize cnt = m_activeTemplateParams.size() < m_activeTemplateArgs.size() ? m_activeTemplateParams.size() : m_activeTemplateArgs.size();
                            for(usize ti = 0u; ti < cnt; ++ti){
                                if(m_activeTemplateParams[ti].name == callee){
                                    activeTarg = &m_activeTemplateArgs[ti];
                                    break;
                                }
                            }
                        }
                        if(activeTarg && activeTarg->type){
                            if(!checkTypeRef(*activeTarg->type, outerTemplateParams, innerTemplateParams, errors))
                                ok = false;
                        }
                        else{
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "constructor or call target is not portable to Slang output");
                            ok = false;
                        }
                    }
                }
            }
            else if(expr.lhs->kind == ExprKind::MemberAccess){
                MStringView recvBase;
                const TypeRef* resolvedRecvType = (expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef) ? expr.lhs->lhs->cachedTypeRef : nullptr;
                if(resolvedRecvType && !m_activeTemplateParams.empty()){
                    if(const TypeRef* subRecv = m_symbols.substituteTypeParams(*resolvedRecvType, m_activeTemplateParams, m_activeTemplateArgs))
                        resolvedRecvType = subRecv;
                }
                if(resolvedRecvType){
                    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(resolvedRecvType);
                    const TypeRef* recvEff = unwrapped ? unwrapped : resolvedRecvType;
                    recvBase = m_symbols.resolveBaseTypeName(recvEff->name);
                    const GpuHandleKind::Enum recvHk = BuiltinTypeSemantics::ClassifyGpuHandleType(recvBase);
                    if(
                        (recvHk == GpuHandleKind::RawBuffer || recvHk == GpuHandleKind::RWRawBuffer)
                        && (expr.lhs->text == "load" || expr.lhs->text == "loadUniform" || expr.lhs->text == "store" || expr.lhs->text == "storeUniform")
                    ){
                        const Span<const TypeArg> rawTargs = !expr.callTemplateArgs.empty()
                            ? Span<const TypeArg>(expr.callTemplateArgs.data(), expr.callTemplateArgs.size())
                            : Span<const TypeArg>(expr.lhs->callTemplateArgs.data(), expr.lhs->callTemplateArgs.size());
                        if(!rawTargs.empty() && rawTargs[0].type){
                            const auto containsTemplateParam = [&](const auto& self, const TypeRef& tr, const u32 d)noexcept -> b8{
                                if(d > 16u)
                                    return true;
                                if(FindTemplateParamByName(outerTemplateParams, tr.name) || FindTemplateParamByName(innerTemplateParams, tr.name))
                                    return true;
                                for(const TypeArg& ta : tr.templateArgs){
                                    if(ta.type && self(self, *ta.type, d + 1u))
                                        return true;
                                }
                                return false;
                            };
                            if(!containsTemplateParam(containsTemplateParam, *rawTargs[0].type, 0u)){
                                if(!__hidden_adhd_slang_portability_checker::ReportGpuAbiMismatchIfInvalid(*rawTargs[0].type, m_symbols, GpuDataLayoutKind::Scalar, expr.span, m_arena, errors, true))
                                    ok = false;
                            }
                        }
                    }
                    if(
                        !m_activeTemplateParams.empty()
                        && BuiltinTypeSemantics::IsGpuAtomicMethodName(expr.lhs->text)
                        && (
                            recvHk == GpuHandleKind::Span
                            || recvHk == GpuHandleKind::Buffer
                            || recvHk == GpuHandleKind::Ptr
                            || recvHk == GpuHandleKind::RWTexture2D
                            || recvHk == GpuHandleKind::RWTexture3D
                            || recvHk == GpuHandleKind::RWTexture2DArray
                            || recvHk == GpuHandleKind::RWTexture1D
                        )
                    ){
                        const TypeRef* elemRef = (!recvEff->templateArgs.empty() && recvEff->templateArgs[0].type)
                            ? m_symbols.unwrapTypeAlias(recvEff->templateArgs[0].type)
                            : nullptr;
                        const MStringView elemBase = elemRef ? m_symbols.resolveBaseTypeName(elemRef->name) : MStringView{};
                        const b8 isBufferOrPtr = (recvHk == GpuHandleKind::Span || recvHk == GpuHandleKind::Buffer || recvHk == GpuHandleKind::Ptr);
                        const b8 isIntAtomicElem = (elemBase == "u32" || elemBase == "i32" || elemBase == "u64" || elemBase == "i64");
                        const b8 isFloatAtomicElem = (elemBase == "f32" || (isBufferOrPtr && (elemBase == "f64" || elemBase == "f16")));
                        const b8 isFloatSupportedOp = (expr.lhs->text == "atomicAdd" || expr.lhs->text == "atomicMin" || expr.lhs->text == "atomicMax" || expr.lhs->text == "atomicExchange"
                            || (isBufferOrPtr && (expr.lhs->text == "atomicMul" || expr.lhs->text == "atomicCompareExchange")));
                        if(!isIntAtomicElem && !isFloatAtomicElem){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'atomic*' on GPU buffer/texture handles requires 'u32', 'i32', 'u64', 'i64', 'f32' (or 'f16'/'f64' on buffers/ptrs)");
                            ok = false;
                        }
                        else if(!isBufferOrPtr && expr.lhs->text == "atomicMul"){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'atomicMul' is only supported on GPU buffer and 'Ptr' handles");
                            ok = false;
                        }
                        else if(isFloatAtomicElem && !isFloatSupportedOp){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, isBufferOrPtr
                                ? "floating-point GPU buffer/ptr handles only support 'atomicAdd', 'atomicMul', 'atomicMin', 'atomicMax', 'atomicExchange', and 'atomicCompareExchange'"
                                : "'f32' GPU texture handles only support 'atomicAdd', 'atomicMin', 'atomicMax', and 'atomicExchange'");
                            ok = false;
                        }
                    }
                }
                if(recvBase == "Array" && !__hidden_adhd_slang_portability_checker::IsSlangArrayMethodSupported(expr.lhs->text)){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "unsupported 'Array<T, N>' method in Slang output (supported: 'size', 'empty', 'front', 'back', 'at', 'fill')");
                    ok = false;
                }
                else if(expr.isBuiltinCall && !__hidden_adhd_slang_portability_checker::IsSlangBuiltinReceiverMethod(recvBase, expr.lhs->text)){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "builtin member call is not portable to Slang output");
                    ok = false;
                }
                else if(!expr.isBuiltinCall && !recvBase.empty()){
                    const usize argCount = expr.arguments.size();
                    if(const ClassDecl* cls = m_symbols.findClass(recvBase); cls && cls->isExtern){
                        const MethodDecl* m = (expr.resolvedCallee && expr.resolvedCallee->declaringClass == cls)
                            ? expr.resolvedCallee
                            : m_symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                        if(m && m->isExtern && !m->isSlangExtern){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' method call without '[slang_header]' is not portable to Slang output");
                            ok = false;
                        }
                    }
                }
                for(const TypeArg& targ : expr.lhs->callTemplateArgs){
                    if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors))
                        ok = false;
                }
                if(!checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
            }
            else if(expr.lhs->kind == ExprKind::ScopeAccess){
                if(expr.isBuiltinCall){
                    const BuiltinFunctionInfo* scopedBuiltin = (expr.lhs->scopeChain.size() == 2u)
                        ? FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1])
                        : nullptr;
                    if(!scopedBuiltin || !scopedBuiltin->isShaderOnly){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ scoped builtin call is not portable to Slang output");
                        ok = false;
                    }
                }
                else if(!expr.isBuiltinCall && expr.lhs->scopeChain.size() == 2u){
                    const usize argCount = expr.arguments.size();
                    if(const ClassDecl* cls = m_symbols.findClass(expr.lhs->scopeChain[0]); cls && cls->isExtern){
                        const MethodDecl* m = (expr.resolvedCallee && expr.resolvedCallee->declaringClass == cls)
                            ? expr.resolvedCallee
                            : m_symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
                        if(m && m->isExtern && !m->isSlangExtern){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' static method call without '[slang_header]' is not portable to Slang output");
                            ok = false;
                        }
                    }
                }
                for(const TypeArg& targ : expr.lhs->callTemplateArgs){
                    if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors))
                        ok = false;
                }
                if(!checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
            }
            else{
                for(const TypeArg& targ : expr.lhs->callTemplateArgs){
                    if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors))
                        ok = false;
                }
                if(!checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
            }
        }
        for(const TypeArg& targ : expr.callTemplateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        return ok;
    }
    case ExprKind::Cast:
    case ExprKind::BitCast:
        if(expr.targetType && !checkTypeRef(*expr.targetType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(expr.lhs && !checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    case ExprKind::Binary:
    case ExprKind::Unary:
    case ExprKind::Index:{
        if(!m_activeTemplateParams.empty() && expr.lhs && expr.lhs->cachedTypeRef){
            const TypeRef* resolvedLhs = m_symbols.substituteTypeParams(*expr.lhs->cachedTypeRef, m_activeTemplateParams, m_activeTemplateArgs);
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(resolvedLhs ? resolvedLhs : expr.lhs->cachedTypeRef);
            const MStringView lhsBase = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.lhs->cachedTypeRef->name);
            if(const ClassDecl* cls = m_symbols.findClass(lhsBase); cls && !cls->isExtern){
                if(expr.kind == ExprKind::Index){
                    const usize arity = 1u;
                    if(!m_symbols.findClassOperator(*cls, OperatorSemantics::s_SubscriptSymbol, &arity)){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "indexing custom class requires 'operator[]' to be defined");
                        ok = false;
                    }
                }
                else if(expr.kind == ExprKind::Unary){
                    const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
                    const usize arity = 0u;
                    if(!opSym.empty() && !m_symbols.findClassOperator(*cls, opSym, &arity)){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "unary operator is not defined on operand type");
                        ok = false;
                    }
                }
                else if(expr.op != TokenType::Equal){
                    const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
                    const usize arity = 1u;
                    if(!opSym.empty() && !m_symbols.findClassOperator(*cls, opSym, &arity)){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "binary operator is not defined on operand type");
                        ok = false;
                    }
                }
            }
        }
        if(expr.lhs && !checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(expr.rhs && !checkExpr(*expr.rhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        const ClassDecl* const activeClass = m_activeMethod ? m_activeMethod->declaringClass : nullptr;
        if(expr.kind == ExprKind::Binary && expr.op == TokenType::Equal && expr.rhs && expr.rhs->cachedTypeRef
            && GpuPartitionAnalyzer::ContainsGpuBufferOrSpanHandle(*expr.rhs->cachedTypeRef, m_symbols)
            && __hidden_adhd_slang_portability_checker::IsImmutableGpuHandleSource(*expr.rhs, activeClass, m_activeMethod, m_symbols)
            && !(expr.lhs && __hidden_adhd_slang_portability_checker::IsReadOnlyGpuHandleTarget(*expr.lhs, activeClass, m_symbols))){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "cannot assign read-only GPU buffer/span handle to a mutable target; pass the owning parameter as 'mut'");
            ok = false;
        }
        return ok;
    }
    default:
        if(expr.lhs && !checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(expr.rhs && !checkExpr(*expr.rhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        return ok;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

