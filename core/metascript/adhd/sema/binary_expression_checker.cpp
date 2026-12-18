// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "binary_expression_checker.h"
#include "borrow_lifetime_analyzer.h"
#include "const_eval.h"
#include "lambda_capture_analyzer.h"
#include "type_layout_analyzer.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 BinaryExpressionChecker::applyInterfaceRefRebind(
    const ClassDecl* ownerClass,
    const MethodDecl& method,
    const TypeRef* targetType,
    const ParamPassingMode::Enum targetRefMode,
    const Span<const ScopedVarInfo> scope,
    const MStringView errorMessage,
    Expr& assignExpr,
    MVector<ParseError>& errors,
    b8& inOutRhsNeedsMut
){
    assignExpr.lhs->derefNotNull = false;
    assignExpr.isNotNullRebind = true;
    if(targetRefMode == ParamPassingMode::Mut){
        inOutRhsNeedsMut = true;
    }
    else if(targetRefMode == ParamPassingMode::Const && assignExpr.rhs){
        if(m_checker.isRvalueTemporaryExpr(ownerClass, &method, *assignExpr.rhs, scope)){
            m_checker.reportError(errors, assignExpr.span, "cannot rebind 'const' reference to a literal or rvalue temporary");
            return false;
        }
        PromoteStringByteReadToConstRef(*assignExpr.rhs);
    }
    const MStringView baseTypeName = targetType ? m_checker.m_symbols.resolveBaseTypeName(targetType->name) : MStringView{};
    if(assignExpr.rhs && !baseTypeName.empty() && m_checker.m_symbols.findInterface(baseTypeName)){
        return m_checker.verifyConcreteClassImplementsInterface(ownerClass, method, *assignExpr.rhs, targetType, scope, assignExpr.span, errorMessage, errors);
    }
    return true;
}

b8 BinaryExpressionChecker::check(ClassDecl* ownerClass, const Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors){
    b8 ok = true;

    const b8 isAssign = OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op);
    b8 lhsNeedsMut = isAssign;
    b8 rhsNeedsMut = false;
    if(expr.lhs && expr.op != TokenType::Equal){
        const TypeRef* lhsTypeRef = nullptr;
        const MStringView lhsType = m_checker.inferExprBaseType(ownerClass, &method, *expr.lhs, scope, &lhsTypeRef);
        const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
        const b8 recvIsConst = m_checker.isReceiverConst(ownerClass, method, *expr.lhs, scope);
        const ClassDecl* opDeclCls = nullptr;
        if(MethodDecl* opMethod = m_checker.resolveCustomOperator(
            ownerClass,
            &method,
            lhsTypeRef,
            lhsType,
            opSym,
            1u,
            recvIsConst,
            &opDeclCls
        )){
            expr.resolvedCallee = opMethod;
            if(opDeclCls && !m_checker.m_symbols.canAccessMember(*opDeclCls, ownerClass, opMethod->declaringClass, opMethod->access)){
                m_checker.reportError(errors, expr.span, "cannot call 'private' or 'protected' operator outside of its declaring class");
                ok = false;
            }
            if(!opMethod->isConst)
                lhsNeedsMut = true;
            if(!opMethod->params.empty() && opMethod->params[0].mode == ParamPassingMode::Mut)
                rhsNeedsMut = true;
        }
        else if((opDeclCls && !opDeclCls->isExtern) || m_checker.m_symbols.findInterface(lhsType)){
            m_checker.reportError(errors, expr.span, "binary operator is not defined on operand type");
            ok = false;
        }
        else if(const TemplateParamDecl* lhsTp = m_checker.FindTemplateParam(ownerClass, &method, lhsType)){
            if(!m_checker.canDeferTemplateOperator(ownerClass, method, *lhsTp)){
                m_checker.reportError(errors, expr.span, "binary operator is not defined on operand type");
                ok = false;
            }
        }
    }
    const FieldDecl* lhsThisField = nullptr;
    ScopedVarInfo* lhsLocal = nullptr;
    const TypeRef* lhsMemberOrIndexTypeRef = nullptr;
    auto isRebindableFieldRef = [&](const ParamPassingMode::Enum refMode, const MStringView baseTypeName, const b8 allowMutRebind)noexcept -> b8{
        return refMode != ParamPassingMode::None && (
            allowMutRebind
            || refMode == ParamPassingMode::Const
            || m_checker.m_symbols.findInterface(baseTypeName)
            || m_checker.m_symbols.isAbstractBuiltinType(baseTypeName)
        );
    };
    auto isRebindableLocalInterfaceRef = [&](const ScopedVarInfo& localVar, const ParamPassingMode::Enum refMode, const MStringView baseTypeName)noexcept -> b8{
        return !localVar.isConst
            && refMode == ParamPassingMode::Mut
            && (m_checker.m_symbols.findInterface(baseTypeName) || m_checker.m_symbols.isAbstractBuiltinType(baseTypeName));
    };
    if(expr.op == TokenType::Equal && expr.lhs){
        if(expr.lhs->kind == ExprKind::ThisMember && ownerClass && !expr.lhs->text.empty()){
            lhsThisField = SymbolTable::FindClassField(*ownerClass, expr.lhs->text);
            if(lhsThisField && lhsThisField->type){
                const MStringView baseFieldTypeName = m_checker.m_symbols.resolveBaseTypeName(lhsThisField->type->name);
                const ParamPassingMode::Enum fieldRefMode = m_checker.m_symbols.resolveRefMode(lhsThisField->type);
                if(isRebindableFieldRef(fieldRefMode, baseFieldTypeName, method.isConstructor)){
                    if(m_checker.isThisConstInScope(method, scope)){
                        m_checker.reportError(errors, expr.lhs->span, "cannot mutate 'this.member' inside a 'const' method or 'const this' lambda");
                        ok = false;
                    }
                    lhsNeedsMut = false;
                }
            }
        }
        else if(expr.lhs->kind == ExprKind::Identifier){
            lhsLocal = m_checker.FindMutableScopedVar(expr.lhs->text, scope);
            if(lhsLocal && lhsLocal->type && !lhsLocal->isParam){
                const MStringView baseLocalTypeName = m_checker.m_symbols.resolveBaseTypeName(lhsLocal->type->name);
                const ParamPassingMode::Enum localRefMode = (lhsLocal->mode != ParamPassingMode::None) ? lhsLocal->mode : m_checker.m_symbols.resolveRefMode(lhsLocal->type);
                if(isRebindableLocalInterfaceRef(*lhsLocal, localRefMode, baseLocalTypeName))
                    lhsNeedsMut = false;
            }
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess || expr.lhs->kind == ExprKind::Index){
            lhsMemberOrIndexTypeRef = m_checker.inferExprTypeRef(ownerClass, &method, *expr.lhs, scope);
            const ParamPassingMode::Enum lhsRefMode = m_checker.m_symbols.resolveRefMode(lhsMemberOrIndexTypeRef);
            const MStringView baseLhsTypeName = lhsMemberOrIndexTypeRef ? m_checker.m_symbols.resolveBaseTypeName(lhsMemberOrIndexTypeRef->name) : MStringView{};
            if(isRebindableFieldRef(lhsRefMode, baseLhsTypeName, false)){
                lhsNeedsMut = false;
                if(expr.lhs->lhs){
                    const b8 savedDeref = expr.lhs->lhs->derefNotNull;
                    if(!m_checker.checkExpr(true, ownerClass, scope, method, *expr.lhs->lhs, errors))
                        ok = false;
                    expr.lhs->lhs->derefNotNull = savedDeref;
                }
            }
        }
    }
    if(expr.lhs && !m_checker.checkExpr(lhsNeedsMut, ownerClass, scope, method, *expr.lhs, errors))
        ok = false;
    b8 rhsInClassArenaCtx = false;
    if(lhsThisField){
        const MStringView baseFieldTypeName = lhsThisField->type ? m_checker.m_symbols.resolveBaseTypeName(lhsThisField->type->name) : MStringView{};
        if(lhsThisField->type && TypeLayoutAnalyzer(m_checker.m_symbols).requiresMotherArena(*lhsThisField->type))
            rhsInClassArenaCtx = true;
        const ParamPassingMode::Enum fieldRefMode = lhsThisField->type ? m_checker.m_symbols.resolveRefMode(lhsThisField->type) : ParamPassingMode::None;
        if(isRebindableFieldRef(fieldRefMode, baseFieldTypeName, method.isConstructor)){
            if(!applyInterfaceRefRebind(
                ownerClass,
                method,
                lhsThisField->type,
                fieldRefMode,
                scope,
                "cannot bind interface reference member to concrete class that does not implement the interface",
                expr,
                errors,
                rhsNeedsMut
            )){
                ok = false;
            }
        }
        if(!LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).bindFuncTarget(lhsThisField->type, expr.rhs, errors))
            ok = false;
    }
    else if(lhsLocal && lhsLocal->type){
        const MStringView baseLocalTypeName = m_checker.m_symbols.resolveBaseTypeName(lhsLocal->type->name);
        const ParamPassingMode::Enum resolvedLocalRefMode = (lhsLocal->mode != ParamPassingMode::None) ? lhsLocal->mode : m_checker.m_symbols.resolveRefMode(lhsLocal->type);
        if(m_checker.m_symbols.isMutableGenericBorrowView(lhsLocal->type))
            rhsNeedsMut = true;
        if(expr.lhs->derefNotNull && !lhsLocal->isParam && isRebindableLocalInterfaceRef(*lhsLocal, resolvedLocalRefMode, baseLocalTypeName)){
            if(!applyInterfaceRefRebind(
                ownerClass,
                method,
                lhsLocal->type,
                ParamPassingMode::Mut,
                scope,
                "cannot rebind interface reference to concrete class that does not implement the interface",
                expr,
                errors,
                rhsNeedsMut
            )){
                ok = false;
            }
        }
        if(!LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).bindFuncTarget(lhsLocal->type, expr.rhs, errors))
            ok = false;
        if(expr.rhs){
            const TypeRef* const assignedType = m_checker.m_symbols.unwrapTypeAlias(lhsLocal->type);
            const b8 tracksCallable = lhsLocal->lambdaExpr || lhsLocal->callableFunction || (assignedType && assignedType->isFuncType);
            ScopedVarInfo* mutableLocal = lhsLocal;
            if(expr.rhs->kind == ExprKind::Lambda){
                mutableLocal->lambdaExpr = expr.rhs;
                mutableLocal->callableFunction = nullptr;
            }
            else if(expr.rhs->kind == ExprKind::Identifier){
                const ScopedVarInfo* rhsLocal = m_checker.FindScopedVar(scope, expr.rhs->text);
                const Expr* const rhsLambda = rhsLocal ? rhsLocal->lambdaExpr : nullptr;
                MethodDecl* const rhsFunction = rhsLocal ? rhsLocal->callableFunction : nullptr;
                mutableLocal->lambdaExpr = rhsLambda;
                mutableLocal->callableFunction = rhsFunction;
                if(!rhsLocal && tracksCallable && !m_checker.m_symbols.findGlobalConstant(expr.rhs->text)){
                    b8 ambiguous = false;
                    mutableLocal->callableFunction = m_checker.m_symbols.findUniqueFreeFunction(expr.rhs->text, ambiguous);
                    if(mutableLocal->callableFunction){
                        expr.rhs->isNamespaceScopedSymbol = true;
                        expr.rhs->resolvedCppNamespace = mutableLocal->callableFunction->cppNamespace;
                    }
                }
            }
            else{
                mutableLocal->lambdaExpr = nullptr;
                mutableLocal->callableFunction = nullptr;
            }
        }
    }
    else if(lhsMemberOrIndexTypeRef){
        if(!LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).bindFuncTarget(lhsMemberOrIndexTypeRef, expr.rhs, errors))
            ok = false;
        const ParamPassingMode::Enum lhsRefMode = m_checker.m_symbols.resolveRefMode(lhsMemberOrIndexTypeRef);
        const MStringView baseLhsTypeName = m_checker.m_symbols.resolveBaseTypeName(lhsMemberOrIndexTypeRef->name);
        if(expr.lhs->derefNotNull && isRebindableFieldRef(lhsRefMode, baseLhsTypeName, false)){
            if(!applyInterfaceRefRebind(
                ownerClass,
                method,
                lhsMemberOrIndexTypeRef,
                lhsRefMode,
                scope,
                "cannot rebind interface reference to concrete class that does not implement the interface",
                expr,
                errors,
                rhsNeedsMut
            )){
                ok = false;
            }
        }
    }
    if(expr.rhs){
        if(rhsNeedsMut)
            expr.rhs->isMutArg = true;
        const b8 savedClassArenaCtx = m_checker.m_inClassArenaContext;
        if(rhsInClassArenaCtx)
            m_checker.m_inClassArenaContext = true;
        if(!m_checker.checkExpr(rhsNeedsMut, ownerClass, scope, method, *expr.rhs, errors))
            ok = false;
        m_checker.m_inClassArenaContext = savedClassArenaCtx;
        if(expr.op == TokenType::Equal && expr.lhs && expr.lhs->kind == ExprKind::ThisMember && LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).isEscapingMutCaptureLambda(expr.rhs)){
            m_checker.reportError(errors, expr.span, "cannot store lambda with 'mut' capture into 'this.member'; mutable reference captures cannot escape their enclosing scope");
            ok = false;
        }
    }
    if(expr.lhs && expr.rhs){
        const MStringView lhsType = m_checker.inferExprTypeName(ownerClass, &method, *expr.lhs, scope);
        const MStringView rhsType = m_checker.inferExprTypeName(ownerClass, &method, *expr.rhs, scope);
        if(isAssign && expr.lhs->isSwizzle){
            if(expr.op != TokenType::Equal && expr.op != TokenType::PlusEqual && expr.op != TokenType::MinusEqual
                && expr.op != TokenType::StarEqual && expr.op != TokenType::SlashEqual){
                m_checker.reportError(errors, expr.span, "unsupported compound assignment on SIMD swizzle");
                ok = false;
            }
            if(!rhsType.empty() && rhsType != lhsType && !BuiltinTypeSemantics::IsNumericScalarType(rhsType)){
                m_checker.reportError(errors, expr.rhs->span, "SIMD swizzle assignment requires a matching register or a numeric scalar");
                ok = false;
            }
        }
        const b8 matchingMasks = lhsType == rhsType && (lhsType == "b8x2" || lhsType == "b8x3" || lhsType == "b8x4");
        const b8 isBoolVecLogical = matchingMasks && (expr.op == TokenType::AmpersandAmpersand || expr.op == TokenType::PipePipe
            || expr.op == TokenType::EqualEqual || expr.op == TokenType::BangEqual);
        const b8 isBoolVecBinary = isBoolVecLogical || (matchingMasks && (expr.op == TokenType::Ampersand
            || expr.op == TokenType::Pipe || expr.op == TokenType::Caret || expr.op == TokenType::AmpersandEqual
            || expr.op == TokenType::PipeEqual || expr.op == TokenType::CaretEqual));
        if(expr.op != TokenType::Equal && expr.op != TokenType::EqualEqual && expr.op != TokenType::BangEqual && !isBoolVecBinary){
            if(SymbolTable::IsSimdOrUnalignedStorageType(lhsType) || SymbolTable::IsSimdOrUnalignedStorageType(rhsType)){
                m_checker.reportError(errors, expr.span, "SIMD arithmetic and bitwise operators require 'VectorHalf', 'VectorSingle', 'VectorDouble', 'MatrixSingle', or 'MatrixDouble'; load memory-layout values first");
                ok = false;
            }
        }
        if(
            (
                OperatorSemantics::IsRelationalOrEqualityOperatorToken(expr.op)
                && (SymbolTable::IsSimdRegisterVectorType(lhsType) || SymbolTable::IsSimdRegisterVectorType(rhsType))
            )
            || isBoolVecLogical
        ){
            expr.isVectorBoolOp = true;
        }
        if(expr.op == TokenType::Equal){
            if(expr.lhs->kind == ExprKind::ThisMember && expr.lhs->text.empty() && !lhsType.empty() && !rhsType.empty() && lhsType != rhsType){
                m_checker.reportError(errors, expr.span, "cannot assign incompatible type to 'this'");
                ok = false;
            }
            if(!expr.isNotNullRebind && !expr.lhs->isSwizzle)
                m_checker.adaptSimdVectorValue(lhsType, *expr.rhs);
            if(const TypeRef* lhsTargetTypeRef = m_checker.inferExprTypeRef(ownerClass, &method, *expr.lhs, scope)){
                m_checker.markSimdResultWrapperAdaptation(lhsTargetTypeRef, *expr.rhs);
                if(!expr.isNotNullRebind && !expr.rhs->wrapInSimdResult && expr.lhs->resolvedSimdType.empty() && m_checker.m_symbols.resolveRefMode(lhsTargetTypeRef) == ParamPassingMode::None){
                    const TypeLayoutAnalyzer layoutAnalyzer(m_checker.m_symbols);
                    const TypeRef* unwrappedLhs = m_checker.m_symbols.unwrapTypeAlias(lhsTargetTypeRef);
                    if(layoutAnalyzer.isArenaBackedValueWrapper(*lhsTargetTypeRef)){
                        const Expr* rootLhs = TypeChecker::UnwrapMemberOrIndexRoot(expr.lhs);
                        if(rootLhs && rootLhs->kind == ExprKind::ThisMember && ownerClass){
                            expr.useAdhdWrappedClassAssign = true;
                            ownerClass->needsClassArena = true;
                        }
                        else{
                            expr.useAdhdWrappedScratchAssign = true;
                            m_checker.markScratchArenaUsed(method);
                        }
                    }
                    else if(layoutAnalyzer.requiresMotherArena(*lhsTargetTypeRef)){
                        const ClassDecl* lhsCls = unwrappedLhs ? m_checker.m_symbols.findClass(unwrappedLhs->name) : nullptr;
                        if(!lhsCls || !SymbolTable::HasCustomAssignOperator(*lhsCls))
                            expr.useAdhdAssign = true;
                    }
                }
            }
        }
        const EnumDecl* lhsEnum = m_checker.m_symbols.findEnum(lhsType);
        const EnumDecl* rhsEnum = m_checker.m_symbols.findEnum(rhsType);
        const BuiltinEnumInfo* lhsBuiltinEnum = (lhsEnum || m_checker.m_symbols.hasTypeSymbol(lhsType)) ? nullptr : FindBuiltinEnum(lhsType);
        const BuiltinEnumInfo* rhsBuiltinEnum = (rhsEnum || m_checker.m_symbols.hasTypeSymbol(rhsType)) ? nullptr : FindBuiltinEnum(rhsType);
        const b8 differentEnums = (lhsEnum && rhsEnum && lhsEnum != rhsEnum)
            || (lhsBuiltinEnum && rhsBuiltinEnum && lhsBuiltinEnum != rhsBuiltinEnum)
            || (lhsEnum && rhsBuiltinEnum) || (lhsBuiltinEnum && rhsEnum);
        if(expr.op == TokenType::Equal && (lhsEnum || lhsBuiltinEnum)){
            const b8 rhsIsBuiltinScalar = !rhsEnum && !rhsBuiltinEnum && !m_checker.m_symbols.hasTypeSymbol(rhsType) && BuiltinTypeSemantics::IsScalarType(rhsType);
            if(differentEnums || rhsIsBuiltinScalar){
                m_checker.reportError(errors, expr.span, "cannot assign a different enum or scalar type to an enum or flag");
                ok = false;
            }
        }
        if(OperatorSemantics::IsBitwiseFlagOperatorToken(expr.op)){
            const b8 lhsNonFlag = (lhsEnum && !lhsEnum->isFlag) || (lhsBuiltinEnum && !lhsBuiltinEnum->isFlag);
            const b8 rhsNonFlag = !m_checker.m_symbols.findClass(lhsType) && ((rhsEnum && !rhsEnum->isFlag) || (rhsBuiltinEnum && !rhsBuiltinEnum->isFlag));
            if(lhsNonFlag || rhsNonFlag){
                m_checker.reportError(errors, expr.span, "bitwise operators are only supported on 'flag' types, not 'enum' types");
                ok = false;
            }
            else if(differentEnums){
                m_checker.reportError(errors, expr.span, "cannot combine values of two different 'flag' types in a bitwise operation");
                ok = false;
            }
        }
        else if((lhsEnum || lhsBuiltinEnum) && OperatorSemantics::IsArithmeticOrShiftAssignOperatorToken(expr.op)){
            m_checker.reportError(errors, expr.span, "arithmetic and shift compound assignment operators are not supported on 'enum' or 'flag' types");
            ok = false;
        }
        if(expr.op == TokenType::Equal && IsStringBorrowViewType(lhsType)){
            if(BorrowLifetimeAnalyzer(m_checker).borrowsTemporaryStringOwner(ownerClass, &method, *expr.rhs, scope)){
                m_checker.reportError(errors, expr.span, "cannot assign 'StringView' from a temporary owning string");
                ok = false;
            }
            else{
                MStringView borrowedOwnerName;
                usize borrowedOwnerIdx = 0u;
                if(BorrowLifetimeAnalyzer(m_checker).borrowsLocalStringOwner(ownerClass, &method, *expr.rhs, scope, &borrowedOwnerName, &borrowedOwnerIdx)){
                    const Expr* rootLhs = TypeChecker::UnwrapMemberOrIndexRoot(expr.lhs);
                    usize rootLocalIdx = 0u;
                    ScopedVarInfo* rootLocal = (rootLhs && rootLhs->kind == ExprKind::Identifier)
                        ? TypeChecker::FindMutableScopedVar(rootLhs->text, scope, &rootLocalIdx)
                        : nullptr;
                    if(!rootLocal || rootLocal->isParam || rootLocal->mode != ParamPassingMode::None || m_checker.m_symbols.resolveRefMode(rootLocal->type) != ParamPassingMode::None){
                        m_checker.reportError(errors, expr.span, "cannot store 'StringView' borrowing a stack-local string into an escaping target");
                        ok = false;
                    }
                    else if(rootLocalIdx < borrowedOwnerIdx){
                        m_checker.reportError(errors, expr.span, "cannot assign 'StringView' from a shorter-lived block-local string");
                        ok = false;
                    }
                    else{
                        rootLocal->borrowsLocalStringOwner = true;
                        rootLocal->borrowedLocalOwnerName = borrowedOwnerName;
                    }
                }
            }
        }
        if(expr.op == TokenType::Equal && m_checker.wrappedReferenceType(m_checker.inferExprTypeRef(ownerClass, &method, *expr.lhs, scope))){
            if(const auto* source = BorrowLifetimeAnalyzer(m_checker).localReferenceOwner(ownerClass, method, *expr.rhs, scope)){
                const Expr* root = TypeChecker::UnwrapMemberOrIndexRoot(expr.lhs);
                ScopedVarInfo* target = root && root->kind == ExprKind::Identifier ? TypeChecker::FindMutableScopedVar(root->text, scope) : nullptr;
                if(!target || target->isParam || target->mode != ParamPassingMode::None || target < source){
                    m_checker.reportError(errors, expr.span, "cannot assign a stored reference into a longer-lived target");
                    ok = false;
                }
                else
                    target->referenceOwnerName = source->name;
            }
        }
        if(ok && OperatorSemantics::IsRelationalOrEqualityOperatorToken(expr.op)
            && expr.lhs->kind == ExprKind::ScopeAccess && expr.rhs->kind == ExprKind::ScopeAccess){
            const EnumDecl* left = nullptr;
            const EnumDecl* right = nullptr;
            MStringView leftEntry;
            MStringView rightEntry;
            if(IsValidScopedEnumTemplateArg(expr.lhs, m_checker.m_symbols, &left, &leftEntry)
                && IsValidScopedEnumTemplateArg(expr.rhs, m_checker.m_symbols, &right, &rightEntry)
                && left == right && leftEntry == rightEntry){
                const b8 result = expr.op == TokenType::EqualEqual || expr.op == TokenType::LessEqual || expr.op == TokenType::GreaterEqual;
                expr.kind = ExprKind::BoolLiteral;
                expr.text = result ? MStringView("true") : MStringView("false");
                expr.op = TokenType::EndOfFile;
                expr.lhs = nullptr;
                expr.rhs = nullptr;
            }
        }
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

