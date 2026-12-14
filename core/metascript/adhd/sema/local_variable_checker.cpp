// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "local_variable_checker.h"
#include "constructor_argument_checker.h"
#include "borrow_lifetime_analyzer.h"
#include "lambda_capture_analyzer.h"
#include "type_layout_analyzer.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 LocalVariableChecker::check(ClassDecl* ownerClass, MethodDecl& method, Stmt& stmt, MVector<ScopedVarInfo>& scope, MVector<ParseError>& errors){
    b8 ok = true;
    const b8 isAutoDeclaration = stmt.varType && stmt.varType->isAuto;
    if(!stmt.name.empty() && m_checker.FindScopedVar(scope, stmt.name)){
        m_checker.reportError(errors, stmt.span, "duplicate variable or parameter name in scope");
        ok = false;
    }
    const ParamPassingMode::Enum varRefMode = m_checker.m_symbols.resolveRefMode(stmt.varType);
    if(stmt.isGroupShared){
        const bool isSupportedGsStage = m_checker.m_inGpuContext && (ownerClass != nullptr
            ? (method.name == "compute" || method.name == "mesh" || method.name == "amplification")
            : method.isGpuKernel);
        if(!isSupportedGsStage){
            m_checker.reportError(errors, stmt.span, "'[groupshared]' local variable is only allowed inside '[gpu_kernel]', compute, mesh, or amplification shader entrypoints");
            ok = false;
        }
        for(const MStringView prevName : m_checker.m_activeComputeGroupSharedNames){
            if(prevName == stmt.name){
                m_checker.reportError(errors, stmt.span, "duplicate '[groupshared]' variable name in the same compute kernel");
                ok = false;
                break;
            }
        }
        m_checker.m_activeComputeGroupSharedNames.push_back(stmt.name);
        if(varRefMode != ParamPassingMode::None){
            m_checker.reportError(errors, stmt.span, "'[groupshared]' local variable cannot use 'in', 'mut', or 'out' reference semantics");
            ok = false;
        }
        if(stmt.varType){
            const MStringView baseGsType = m_checker.m_symbols.resolveBaseTypeName(stmt.varType->name);
            if(SymbolTable::IsShaderOpaqueHandleType(baseGsType) || BuiltinTypeSemantics::IsGpuHandleType(baseGsType)){
                m_checker.reportError(errors, stmt.span, "'[groupshared]' variable cannot hold an opaque GPU resource handle");
                ok = false;
            }
            if(TypeLayoutAnalyzer(m_checker.m_symbols).requiresMotherArena(*stmt.varType)
                || (!m_checker.m_symbols.hasTypeSymbol(baseGsType) && SymbolTable::IsArenaBackedContainer(baseGsType))){
                m_checker.reportError(errors, stmt.span, "'[groupshared]' variable cannot use an arena-backed container");
                ok = false;
            }
        }
    }
    if(stmt.varType){
        if(!m_checker.checkTypeRef(*stmt.varType, ownerClass, &method, errors))
            ok = false;
        const MStringView baseVarTypeName = m_checker.m_symbols.resolveBaseTypeName(stmt.varType->name);
        if(m_checker.m_symbols.isInterfaceOrAbstractType(baseVarTypeName)){
            if(varRefMode == ParamPassingMode::None){
                m_checker.reportError(errors, stmt.span, "local variable of 'interface' type must specify 'in' or 'mut'; interfaces cannot be instantiated by value");
                ok = false;
            }
            else if(stmt.expr && m_checker.m_symbols.findInterface(baseVarTypeName) && !m_checker.verifyConcreteClassImplementsInterface(
                ownerClass,
                method,
                *stmt.expr,
                stmt.varType,
                scope,
                stmt.span,
                "cannot bind concrete class to interface reference: class does not implement the interface",
                errors
            )){
                ok = false;
            }
        }
        b8 isSelfDefaultedVar = m_checker.m_symbols.isSelfDefaultedType(*stmt.varType, ownerClass);
        if(isSelfDefaultedVar && !m_checker.m_symbols.hasTypeSymbol(baseVarTypeName) && IsFixedArrayContainerType(baseVarTypeName)){
            if(const TypeRef* unwrappedArr = m_checker.m_symbols.unwrapTypeAlias(stmt.varType); unwrappedArr && !unwrappedArr->templateArgs.empty() && unwrappedArr->templateArgs[0].type){
                const TypeRef* elemRef = unwrappedArr->templateArgs[0].type;
                const MStringView elemBase = m_checker.m_symbols.resolveBaseTypeName(elemRef->name);
                const b8 elemHasClass = !elemRef->nestedMemberName.empty()
                    ? (m_checker.m_symbols.findClassForTypeRef(*elemRef) != nullptr)
                    : (m_checker.m_symbols.findClass(elemBase) != nullptr);
                if(m_checker.m_symbols.resolveRefMode(elemRef) != ParamPassingMode::None || (elemHasClass && !m_checker.m_symbols.isSelfDefaultedType(*elemRef, ownerClass)))
                    isSelfDefaultedVar = false;
            }
        }
        if(!stmt.isGroupShared && !stmt.expr && !stmt.isCtorInit && (varRefMode != ParamPassingMode::None || !isSelfDefaultedVar)){
            m_checker.reportError(errors, stmt.span, "uninitialized variable declaration is prohibited in adhd; every local variable must be initialized at declaration");
            ok = false;
        }
        if(!stmt.isGroupShared && varRefMode == ParamPassingMode::None){
            const TypeLayoutAnalyzer layoutAnalyzer(m_checker.m_symbols);
            const b8 isArenaContainer = !m_checker.m_symbols.hasTypeSymbol(baseVarTypeName) && SymbolTable::IsArenaBackedContainer(baseVarTypeName);
            const b8 isNonRootClass = !isArenaContainer && layoutAnalyzer.isNonRootMotherArenaType(*stmt.varType);
            const b8 isArenaDefaultArray = !stmt.expr && !stmt.isCtorInit && layoutAnalyzer.isFixedArrayNeedingArenaDefaultInit(*stmt.varType);
            const b8 isReboundValueInit = (stmt.expr != nullptr) && !stmt.varType->isAuto && layoutAnalyzer.requiresMotherArena(*stmt.varType);
            b8 callerPassedArena = false;
            if(stmt.isCtorInit && !stmt.arguments.empty()){
                auto isExplicitArenaArg = [](const Expr& argExpr, const MStringView inferredType)noexcept -> b8{
                    if(!inferredType.empty())
                        return false;
                    if((argExpr.kind == ExprKind::MemberAccess || argExpr.kind == ExprKind::ThisMember) && KeywordSemantics::IsUnresolvedArenaMemberName(argExpr.text))
                        return true;
                    if(argExpr.kind == ExprKind::Identifier && KeywordSemantics::IsUnresolvedArenaVarName(argExpr.text))
                        return true;
                    return false;
                };
                if(isNonRootClass){
                    const ClassDecl* ctorCls = m_checker.m_symbols.findClass(baseVarTypeName);
                    b8 hasUserCtor = false;
                    if(ctorCls){
                        for(const MethodDecl* m : ctorCls->methods){
                            if(m && m->isConstructor){
                                hasUserCtor = true;
                                break;
                            }
                        }
                    }
                    if(ctorCls && !hasUserCtor){
                        const MStringView arg0Type = (stmt.arguments.size() == 1u && stmt.arguments[0])
                            ? m_checker.inferExprBaseType(ownerClass, &method, *stmt.arguments[0], scope)
                            : MStringView{};
                        if(stmt.arguments.size() >= 2u || (stmt.arguments.size() == 1u && stmt.arguments[0] && TypeChecker::DoesSynthesizedClassCtorPassArena(*ctorCls, baseVarTypeName, stmt.arguments.size(), arg0Type)))
                            callerPassedArena = true;
                    }
                }
                else if(isArenaContainer && baseVarTypeName != BuiltinTypeSemantics::PathTypeName() && stmt.arguments.size() == 1u && stmt.arguments[0]){
                    const MStringView arg0Type = m_checker.inferExprBaseType(ownerClass, &method, *stmt.arguments[0], scope);
                    if(isExplicitArenaArg(*stmt.arguments[0], arg0Type))
                        callerPassedArena = true;
                }
            }
            if(!callerPassedArena && (isArenaContainer || isNonRootClass || isArenaDefaultArray || isReboundValueInit)){
                stmt.usesScratchArena = true;
                stmt.arenaFirstInit = (!m_checker.m_symbols.hasTypeSymbol(baseVarTypeName) && IsArenaFirstCtorType(baseVarTypeName)) || isNonRootClass;
                if(ownerClass && !ownerClass->assetTypeName.empty())
                    ownerClass->needsClassArena = true;
                else if(!stmt.expr)
                    m_checker.markScratchArenaUsed(method);
            }
        }
        if(!LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).bindFuncTarget(stmt.varType, stmt.expr, errors))
            ok = false;
        if(stmt.isCtorInit){
            for(Expr* arg : stmt.arguments){
                if(arg && !LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).bindFuncTarget(stmt.varType, arg, errors))
                    ok = false;
            }
        }
    }

    if(stmt.expr){
        const b8 isMutRefBinding = (varRefMode == ParamPassingMode::Mut);
        if(!m_checker.checkExpr(ownerClass, scope, isMutRefBinding, method, *stmt.expr, errors))
            ok = false;
        if(stmt.expr->returnsFromThisArena)
            stmt.usesScratchArena = false;
        else if(stmt.usesScratchArena && (!ownerClass || ownerClass->assetTypeName.empty()))
            m_checker.markScratchArenaUsed(method);
        if(varRefMode == ParamPassingMode::In){
            if(m_checker.isRvalueTemporaryExpr(ownerClass, &method, *stmt.expr, scope)){
                m_checker.reportError(errors, stmt.span, "cannot bind 'in' reference variable to a literal or rvalue temporary");
                ok = false;
            }
            else{
                PromoteStringByteReadToConstRef(*stmt.expr);
            }
        }
        if(stmt.varType && stmt.varType->isAuto && !stmt.expr->resolvedSimdType.empty()){
            stmt.varType->isAuto = false;
            stmt.varType->name = stmt.expr->resolvedSimdType;
        }
        if(stmt.varType && !stmt.varType->isAuto && varRefMode == ParamPassingMode::None)
            m_checker.markSimdResultWrapperAdaptation(stmt.varType, *stmt.expr);
    }

    ConstructorArgumentChecker ctorChecker(m_checker);
    const TypeRef* ctorType = stmt.isCtorInit ? stmt.varType : nullptr;
    if(!stmt.isCtorInit && !stmt.expr && !stmt.isGroupShared)
        ctorType = ctorChecker.defaultClassType(stmt.varType, ownerClass);
    if(!ctorChecker.check(
        ownerClass,
        ctorType,
        scope,
        stmt.span,
        method,
        stmt.arguments,
        errors,
        &stmt.resolvedConstructor
    )){
        ok = false;
    }
    if(m_checker.m_symbols.isMutableGenericBorrowView(stmt.varType) && stmt.isCtorInit && stmt.arguments.size() == 1u && stmt.arguments[0]){
        if(!m_checker.checkExpr(ownerClass, scope, true, method, *stmt.arguments[0], errors))
            ok = false;
    }
    if(stmt.isCtorInit && stmt.varType && varRefMode == ParamPassingMode::None && stmt.arguments.size() == 1u && stmt.arguments[0])
        m_checker.markSimdResultWrapperAdaptation(stmt.varType, *stmt.arguments[0]);

    ScopedVarInfo info;
    info.name = stmt.name;
    info.type = stmt.varType;
    info.isGroupShared = stmt.isGroupShared;
    if(stmt.varType && stmt.varType->isAuto && stmt.expr && stmt.expr->kind != ExprKind::Lambda){
        info.inferredTypeName = m_checker.inferExprTypeName(ownerClass, &method, *stmt.expr, scope);
        const TypeRef* exprTypeRef = m_checker.inferExprTypeRef(ownerClass, &method, *stmt.expr, scope);
        if(!exprTypeRef && (BuiltinTypeSemantics::IsScalarType(info.inferredTypeName) || FindBuiltinUnalignedVectorType(info.inferredTypeName))){
            TypeRef* inferred = AllocateAstNode<TypeRef>(m_checker.m_arena);
            inferred->name = info.inferredTypeName;
            inferred->span = stmt.varType->span;
            exprTypeRef = inferred;
        }
        const MStringView effectiveAutoName = exprTypeRef
            ? m_checker.m_symbols.resolveBaseTypeName(exprTypeRef->name)
            : info.inferredTypeName;
        if(varRefMode == ParamPassingMode::None && !effectiveAutoName.empty() && m_checker.m_symbols.isInterfaceOrAbstractType(effectiveAutoName)){
            m_checker.reportError(errors, stmt.span, "local variable of 'interface' type must specify 'in' or 'mut'; interfaces cannot be instantiated by value");
            ok = false;
        }
        if(varRefMode != ParamPassingMode::None){
            if(exprTypeRef){
                const ParamPassingMode::Enum savedRefMode = stmt.varType->refMode;
                const SourceSpan savedSpan = stmt.varType->span;
                TypeRef* inferredRef = CloneTypeRefWithMode(m_checker.m_arena, *exprTypeRef, savedRefMode);
                inferredRef->span = savedSpan;
                inferredRef->isAuto = false;
                stmt.inferredAutoType = inferredRef;
                info.type = stmt.inferredAutoType;
            }
            else if(!effectiveAutoName.empty()){
                stmt.varType->isAuto = false;
                stmt.varType->name = effectiveAutoName;
                info.type = stmt.varType;
            }
            else{
                info.type = stmt.varType;
            }
        }
        else if(exprTypeRef){
            stmt.inferredAutoType = exprTypeRef;
            info.type = stmt.inferredAutoType;
            if(!stmt.expr->returnsFromThisArena && TypeLayoutAnalyzer(m_checker.m_symbols).requiresMotherArena(*stmt.inferredAutoType)){
                stmt.usesScratchArena = true;
                m_checker.markScratchArenaUsed(method);
            }
        }
    }
    if(stmt.expr && stmt.expr->isReadOnlyGpuView)
        stmt.isConst = true;
    if(stmt.isCtorInit && stmt.varType){
        const TypeRef* view = m_checker.m_symbols.unwrapTypeAlias(stmt.varType);
        if(view && BuiltinTypeSemantics::IsGpuHandleType(view->name)){
            const TypeRef* element = view->templateArgs.empty() ? nullptr : view->templateArgs[0].type;
            if(!m_checker.checkGpuTypedView(ownerClass, method, view->name, element, stmt.arguments, scope, stmt.isConst, errors))
                ok = false;
        }
    }
    info.mode = varRefMode;
    info.declStmt = &stmt;
    info.isConst = stmt.isConst || (varRefMode == ParamPassingMode::In);
    info.isParam = false;
    info.declaredParallelDepth = m_checker.m_parallelDepth;
    const TypeRef* const declaredType = m_checker.m_symbols.unwrapTypeAlias(info.type);
    const b8 tracksCallable = isAutoDeclaration || (declaredType && declaredType->isFuncType);
    if(tracksCallable && stmt.expr && stmt.expr->kind == ExprKind::Lambda)
        info.lambdaExpr = stmt.expr;
    else if(tracksCallable && stmt.expr && stmt.expr->kind == ExprKind::Identifier){
        if(const ScopedVarInfo* source = m_checker.FindScopedVar(scope, stmt.expr->text)){
            info.lambdaExpr = source->lambdaExpr;
            info.callableFunction = source->callableFunction;
        }
        else if(!m_checker.m_symbols.findGlobalConstant(stmt.expr->text)){
            b8 ambiguous = false;
            info.callableFunction = m_checker.m_symbols.findUniqueFreeFunction(stmt.expr->text, ambiguous);
            if(info.callableFunction){
                stmt.expr->resolvedCallee = info.callableFunction;
                stmt.expr->isNamespaceScopedSymbol = true;
                stmt.expr->resolvedCppNamespace = info.callableFunction->cppNamespace;
            }
        }
    }
    const MStringView effectiveVarBase = m_checker.resolveScopedVarBaseType(info);
    const b8 isView = m_checker.m_symbols.isBorrowViewType(effectiveVarBase);
    const b8 holdsReference = m_checker.wrappedReferenceType(info.type) || varRefMode != ParamPassingMode::None || isView;
    if(holdsReference){
        const Expr* init = stmt.expr ? stmt.expr : (stmt.isCtorInit && stmt.arguments.size() == 1u ? stmt.arguments[0] : nullptr);
        if(init){
            if(const auto* owner = BorrowLifetimeAnalyzer(m_checker).localReferenceOwner(ownerClass, method, *init, scope, varRefMode != ParamPassingMode::None || (stmt.isCtorInit && isView)))
                info.referenceOwnerName = owner->name;
        }
    }
    const Expr* stringViewInitExpr = stmt.expr
        ? stmt.expr
        : (stmt.isCtorInit && !stmt.arguments.empty() ? stmt.arguments[0] : nullptr);
    if(IsStringBorrowViewType(effectiveVarBase) && stringViewInitExpr){
        if(BorrowLifetimeAnalyzer(m_checker).borrowsTemporaryStringOwner(ownerClass, &method, *stringViewInitExpr, scope)){
            m_checker.reportError(errors, stmt.span, "cannot bind 'StringView' variable to a temporary owning string");
            ok = false;
        }
        else{
            MStringView borrowedOwnerName;
            if(BorrowLifetimeAnalyzer(m_checker).borrowsLocalStringOwner(ownerClass, &method, *stringViewInitExpr, scope, &borrowedOwnerName)){
                info.borrowsLocalStringOwner = true;
                info.borrowedLocalOwnerName = borrowedOwnerName;
            }
        }
    }
    scope.push_back(info);
    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

