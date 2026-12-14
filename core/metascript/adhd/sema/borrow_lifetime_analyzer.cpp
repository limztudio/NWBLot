// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "borrow_lifetime_analyzer.h"

#include <core/metascript/adhd/ast/operator_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 BorrowLifetimeAnalyzer::isTemporaryOwnerExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope, const b8 requireObject)const noexcept{
    const TypeRef* exprTypeRef = nullptr;
    const MStringView baseType = m_checker.inferExprBaseType(ownerClass, method, expr, scope, &exprTypeRef);
    if(m_checker.m_symbols.resolveRefMode(exprTypeRef) != ParamPassingMode::None){
        if(requireObject && expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const TypeRef* receiverType = nullptr;
            const MStringView receiver = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope, &receiverType);
            const b8 unwrapsBorrow = m_checker.wrappedReferenceType(receiverType) && FindSpecialMethodSemantics(expr.lhs->text) == SpecialMethodKind::UnwrapValue;
            if(!unwrapsBorrow && !m_checker.m_symbols.isBorrowViewType(receiver))
                return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs->lhs, scope, true);
        }
        return false;
    }
    if(!requireObject && m_checker.m_symbols.isBorrowViewType(baseType))
        return false;

    switch(expr.kind){
    case ExprKind::Identifier:
    case ExprKind::ThisMember:
        return false;
    case ExprKind::MemberAccess:
        return expr.lhs != nullptr && isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope, requireObject);
    case ExprKind::Index:{
        if(!expr.lhs)
            return false;
        const TypeRef* containerTypeRef = nullptr;
        const MStringView lhsBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs, scope, &containerTypeRef);
        if(m_checker.m_symbols.isBorrowViewType(lhsBase))
            return false;
        const b8 recvIsConst = method ? m_checker.isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
        if(const MethodDecl* customOp = m_checker.resolveCustomOperator(ownerClass, method, containerTypeRef, lhsBase, OperatorSemantics::s_SubscriptSymbol, 1u, recvIsConst))
            return m_checker.m_symbols.resolveRefMode(customOp->returnType) == ParamPassingMode::None;
        return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope);
    }
    case ExprKind::Call:{
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier){
            if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(expr.lhs->text); fnInfo && fnInfo->returnsReference)
                return false;
        }
        if(expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView mName = expr.lhs->text;
            const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope);
            if(IsContainerOrWrapperValueAccessMethod(recvBase, mName, true)){
                return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs->lhs, scope);
            }
            if(!m_checker.m_symbols.hasTypeSymbol(recvBase)){
                if(const BuiltinReceiverMethodInfo* recvMethod = FindBuiltinReceiverMethod(recvBase, mName)){
                    if(recvMethod->returnsReference)
                        return isTemporaryOwnerExpr(ownerClass, method, *expr.lhs->lhs, scope);
                    if(recvMethod->synthesizeTypeRef && recvMethod->returnTypeName.empty())
                        return false;
                }
            }
            if(m_checker.m_symbols.isBorrowViewType(recvBase)){
                const BuiltinMemberMethodInfo* memberInfo = FindBuiltinMemberMethod(mName);
                if((memberInfo && !memberInfo->isMutating && memberInfo->returnRule == BuiltinMemberReturnRule::FirstTypeArg) || IsStringByteAccessorMethod(recvBase, mName))
                    return false;
            }
        }
        return true;
    }
    case ExprKind::Binary:
        if(OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op))
            return expr.lhs != nullptr && isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope);
        return true;
    case ExprKind::Unary:
        if(!expr.isPostfix && OperatorSemantics::IsIncrementOrDecrementOperatorToken(expr.op))
            return expr.lhs != nullptr && isTemporaryOwnerExpr(ownerClass, method, *expr.lhs, scope);
        return true;
    default:
        return true;
    }
}

const ScopedVarInfo* BorrowLifetimeAnalyzer::localReferenceOwner(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& expr, const Span<const ScopedVarInfo> scope, const b8 takingAddress)const noexcept{
    const b8 needsStorage = takingAddress || expr.wrapInNotNull;
    if(expr.kind == ExprKind::Identifier){
        const ScopedVarInfo* local = TypeChecker::FindScopedVar(scope, expr.text);
        if(!local)
            return nullptr;
        if(!local->referenceOwnerName.empty())
            return TypeChecker::FindScopedVar(scope, local->referenceOwnerName);
        if(!needsStorage)
            return nullptr;
        if(local->isParam)
            return local->mode == ParamPassingMode::In && !local->retainsBorrow ? local : nullptr;
        return m_checker.m_symbols.resolveRefMode(local->type) == ParamPassingMode::None && local->mode == ParamPassingMode::None ? local : nullptr;
    }
    if((expr.kind == ExprKind::MemberAccess || expr.kind == ExprKind::Index) && expr.lhs){
        if(expr.kind == ExprKind::Index){
            const MStringView container = m_checker.inferExprBaseType(ownerClass, &method, *expr.lhs, scope);
            if(m_checker.m_symbols.isBorrowViewType(container))
                return localReferenceOwner(ownerClass, method, *expr.lhs, scope);
        }
        return localReferenceOwner(ownerClass, method, *expr.lhs, scope, needsStorage);
    }
    if(expr.kind != ExprKind::Call)
        return nullptr;
    const TypeRef* const result = m_checker.inferExprTypeRef(ownerClass, &method, expr, scope);
    const b8 borrowedResult = m_checker.wrappedReferenceType(result) != nullptr || m_checker.m_symbols.resolveRefMode(result) != ParamPassingMode::None;
    const b8 createsView = expr.lhs && expr.lhs->kind == ExprKind::Identifier && m_checker.m_symbols.isBorrowViewType(m_checker.m_symbols.resolveBaseTypeName(expr.lhs->text));
    if(expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && (needsStorage || borrowedResult)){
        const Expr& receiver = *expr.lhs->lhs;
        const TypeRef* const receiverType = m_checker.inferExprTypeRef(ownerClass, &method, receiver, scope);
        const b8 readsStoredBorrow = m_checker.wrappedReferenceType(receiverType) != nullptr && FindSpecialMethodSemantics(expr.lhs->text) == SpecialMethodKind::UnwrapValue;
        if(const auto* owner = localReferenceOwner(ownerClass, method, receiver, scope, !readsStoredBorrow))
            return owner;
    }
    for(const Expr* arg : expr.arguments){
        if(!arg)
            continue;
        if(const auto* owner = localReferenceOwner(ownerClass, method, *arg, scope, createsView || (borrowedResult && (arg->isRetainedArg || arg->isMutArg))))
            return owner;
    }
    return nullptr;
}

b8 BorrowLifetimeAnalyzer::borrowsTemporaryStringOwner(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    const MStringView baseType = m_checker.inferExprBaseType(ownerClass, method, expr, scope);
    if(IsOwningStringType(baseType))
        return isTemporaryOwnerExpr(ownerClass, method, expr, scope);
    if(!IsStringBorrowViewType(baseType))
        return false;

    if(expr.kind == ExprKind::Call && expr.lhs){
        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView baseCallee = m_checker.m_symbols.resolveBaseTypeName(expr.lhs->text);
            if((IsBuiltinStringViewBorrowFunction(expr.lhs->text) || baseCallee == BuiltinTypeSemantics::StringViewTypeName()) && !expr.arguments.empty() && expr.arguments[0])
                return borrowsTemporaryStringOwner(ownerClass, method, *expr.arguments[0], scope);
        }
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
            if(const BuiltinFunctionInfo* scopedFn = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]); scopedFn && scopedFn->returnsBorrowedView && !expr.arguments.empty() && expr.arguments[0])
                return borrowsTemporaryStringOwner(ownerClass, method, *expr.arguments[0], scope);
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView mName = expr.lhs->text;
            const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope);
            if(IsStringReceiverBorrowViewMethod(recvBase, mName)){
                if(borrowsTemporaryStringOwner(ownerClass, method, *expr.lhs->lhs, scope))
                    return true;
            }
        }
        for(const Expr* arg : expr.arguments){
            if(!arg)
                continue;
            const MStringView argBase = m_checker.inferExprBaseType(ownerClass, method, *arg, scope);
            if(IsStringLikeType(argBase) && borrowsTemporaryStringOwner(ownerClass, method, *arg, scope))
                return true;
        }
        return false;
    }
    if(expr.kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op) && expr.rhs)
        return borrowsTemporaryStringOwner(ownerClass, method, *expr.rhs, scope);
    if((expr.kind == ExprKind::Cast || expr.kind == ExprKind::BitCast) && expr.lhs)
        return borrowsTemporaryStringOwner(ownerClass, method, *expr.lhs, scope);
    return false;
}

b8 BorrowLifetimeAnalyzer::borrowsLocalStringOwner(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope, MStringView* outOwnerName, usize* outOwnerScopeIndex)const noexcept{
    const auto checkRootLocalOwner = [&](const Expr& candidate)noexcept -> b8{
        const Expr* root = &candidate;
        while(root){
            if(root->kind == ExprKind::MemberAccess && root->lhs){
                const TypeRef* midType = m_checker.inferExprTypeRef(ownerClass, method, *root, scope);
                if(m_checker.m_symbols.resolveRefMode(midType) != ParamPassingMode::None)
                    return false;
                root = root->lhs;
                continue;
            }
            if(root->kind == ExprKind::Index && root->lhs){
                const TypeRef* midType = m_checker.inferExprTypeRef(ownerClass, method, *root, scope);
                if(m_checker.m_symbols.resolveRefMode(midType) != ParamPassingMode::None)
                    return false;
                const MStringView parentBase = m_checker.inferExprBaseType(ownerClass, method, *root->lhs, scope);
                if(m_checker.m_symbols.isBorrowViewType(parentBase))
                    return false;
                root = root->lhs;
                continue;
            }
            if(root->kind == ExprKind::Call && root->lhs && root->lhs->kind == ExprKind::MemberAccess && root->lhs->lhs){
                const MStringView mName = root->lhs->text;
                const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *root->lhs->lhs, scope);
                if(IsContainerOrWrapperValueAccessMethod(recvBase, mName, false)){
                    root = root->lhs->lhs;
                    continue;
                }
            }
            break;
        }
        if(!root || root->kind != ExprKind::Identifier)
            return false;
        usize localIdx = 0u;
        const ScopedVarInfo* local = TypeChecker::FindScopedVar(scope, root->text, &localIdx);
        if(!local)
            return false;
        if(local->borrowsLocalStringOwner){
            usize ownerIdx = localIdx;
            if(!local->borrowedLocalOwnerName.empty() && !TypeChecker::FindScopedVar(scope, local->borrowedLocalOwnerName, &ownerIdx))
                ownerIdx = localIdx;
            if(outOwnerName)
                *outOwnerName = local->borrowedLocalOwnerName;
            if(outOwnerScopeIndex)
                *outOwnerScopeIndex = ownerIdx;
            return true;
        }
        const MStringView candidateBase = m_checker.inferExprBaseType(ownerClass, method, candidate, scope);
        if(IsOwningStringType(candidateBase) && m_checker.isOwnedStackLocalVar(*local)){
            if(outOwnerName)
                *outOwnerName = local->name;
            if(outOwnerScopeIndex)
                *outOwnerScopeIndex = localIdx;
            return true;
        }
        return false;
    };

    const MStringView baseType = m_checker.inferExprBaseType(ownerClass, method, expr, scope);
    if(IsOwningStringType(baseType))
        return checkRootLocalOwner(expr);
    if(checkRootLocalOwner(expr))
        return true;
    if(!IsStringBorrowViewType(baseType))
        return false;

    if(expr.kind == ExprKind::Call && expr.lhs){
        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView baseCallee = m_checker.m_symbols.resolveBaseTypeName(expr.lhs->text);
            if((IsBuiltinStringViewBorrowFunction(expr.lhs->text) || baseCallee == BuiltinTypeSemantics::StringViewTypeName()) && !expr.arguments.empty() && expr.arguments[0])
                return borrowsLocalStringOwner(ownerClass, method, *expr.arguments[0], scope, outOwnerName, outOwnerScopeIndex);
        }
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
            if(const BuiltinFunctionInfo* scopedFn = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]); scopedFn && scopedFn->returnsBorrowedView && !expr.arguments.empty() && expr.arguments[0])
                return borrowsLocalStringOwner(ownerClass, method, *expr.arguments[0], scope, outOwnerName, outOwnerScopeIndex);
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView mName = expr.lhs->text;
            const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope);
            if(IsStringReceiverBorrowViewMethod(recvBase, mName)){
                if(borrowsLocalStringOwner(ownerClass, method, *expr.lhs->lhs, scope, outOwnerName, outOwnerScopeIndex))
                    return true;
            }
        }
        for(const Expr* arg : expr.arguments){
            if(!arg)
                continue;
            const MStringView argBase = m_checker.inferExprBaseType(ownerClass, method, *arg, scope);
            if(IsStringLikeType(argBase)
                && borrowsLocalStringOwner(ownerClass, method, *arg, scope, outOwnerName, outOwnerScopeIndex)){
                return true;
            }
        }
        return false;
    }
    if(expr.kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op) && expr.rhs)
        return borrowsLocalStringOwner(ownerClass, method, *expr.rhs, scope, outOwnerName, outOwnerScopeIndex);
    if((expr.kind == ExprKind::Cast || expr.kind == ExprKind::BitCast) && expr.lhs)
        return borrowsLocalStringOwner(ownerClass, method, *expr.lhs, scope, outOwnerName, outOwnerScopeIndex);
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_borrow_lifetime{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct WriteBackBlock{
    const WriteBackBlock* outer;
    Span<Stmt* const> statements;
    usize index;
};

[[nodiscard]] MStringView ExprTypeName(const Expr& expr, const SymbolTable& symbols){
    const TypeRef* type = expr.cachedTypeRef;
    if(!type && expr.resolvedLocalDecl)
        type = expr.resolvedLocalDecl->inferredAutoType ? expr.resolvedLocalDecl->inferredAutoType : expr.resolvedLocalDecl->varType;
    type = symbols.unwrapTypeAlias(type);
    return type ? symbols.resolveBaseTypeName(type->name) : MStringView{};
}

[[nodiscard]] const Expr* UnwrapLocalBorrow(const Expr* expr, const SymbolTable& symbols){
    while(expr && expr->kind == ExprKind::Identifier && expr->resolvedLocalDecl){
        const Stmt& decl = *expr->resolvedLocalDecl;
        const b8 isView = ExprTypeName(*expr, symbols) == "Span";
        if(!isView && symbols.resolveRefMode(decl.varType) == ParamPassingMode::None)
            break;
        expr = decl.expr ? decl.expr : (decl.isCtorInit && !decl.arguments.empty() ? decl.arguments[0] : nullptr);
        if(isView && expr && expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier
            && symbols.resolveBaseTypeName(expr->lhs->text) == "Span" && !expr->arguments.empty())
            expr = expr->arguments[0];
    }
    return expr;
}

[[nodiscard]] const Stmt* LocalStorage(const Expr* expr, const SymbolTable& symbols){
    while((expr = UnwrapLocalBorrow(expr, symbols)) != nullptr){
        if(expr->kind == ExprKind::Identifier)
            return expr->resolvedLocalDecl;
        if(expr->kind != ExprKind::MemberAccess && expr->kind != ExprKind::Index)
            break;
        expr = expr->lhs;
    }
    return nullptr;
}

[[nodiscard]] b8 SameReceiver(const Expr* lhs, const Expr* rhs, const SymbolTable& symbols){
    lhs = UnwrapLocalBorrow(lhs, symbols);
    rhs = UnwrapLocalBorrow(rhs, symbols);
    if(!lhs || !rhs || lhs->kind != rhs->kind || lhs->text != rhs->text)
        return false;
    if(lhs->kind == ExprKind::MemberAccess)
        return SameReceiver(lhs->lhs, rhs->lhs, symbols);
    return (lhs->kind == ExprKind::Identifier || lhs->kind == ExprKind::ThisMember) && lhs->resolvedLocalDecl == rhs->resolvedLocalDecl;
}

[[nodiscard]] b8 CompletesWriteBack(const Expr* expr, const Expr& cmd, const SymbolTable& symbols){
    if(!expr)
        return false;
    if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess){
        const MStringView name = expr->lhs->text;
        if((name == "executeAndSync" || name == "applyPendingWriteBacks" || name == "flushAndApplyWriteBacks")
            && SameReceiver(expr->lhs->lhs, &cmd, symbols))
            return true;
    }
    if(CompletesWriteBack(expr->lhs, cmd, symbols))
        return true;
    if(expr->op != TokenType::AmpersandAmpersand && expr->op != TokenType::PipePipe && CompletesWriteBack(expr->rhs, cmd, symbols))
        return true;
    for(const Expr* arg : expr->arguments){
        if(CompletesWriteBack(arg, cmd, symbols))
            return true;
    }
    return false;
}

namespace WriteBackFlow{
    enum Enum : u8{ Pending, Completed, Returned };
};

[[nodiscard]] WriteBackFlow::Enum WriteBackAfter(const Span<Stmt* const> body, const Expr& cmd, const Stmt& launch, const SymbolTable& symbols){
    for(const Stmt* stmt : body){
        if(!stmt)
            continue;
        if(CompletesWriteBack(stmt->expr, cmd, symbols) || CompletesWriteBack(stmt->condition, cmd, symbols))
            return WriteBackFlow::Completed;
        for(const Expr* arg : stmt->arguments){
            if(CompletesWriteBack(arg, cmd, symbols))
                return WriteBackFlow::Completed;
        }
        if(stmt->kind == StmtKind::Return)
            return WriteBackFlow::Returned;
        if(stmt->kind == StmtKind::Break || stmt->kind == StmtKind::Continue)
            return WriteBackFlow::Pending;
        if(stmt->kind != StmtKind::Block && stmt->kind != StmtKind::If)
            continue;
        WriteBackFlow::Enum flow = WriteBackAfter(stmt->statements, cmd, launch, symbols);
        if(stmt->kind == StmtKind::If){
            const Expr* test = stmt->condition;
            const b8 negated = test && test->kind == ExprKind::Unary && test->op == TokenType::Bang;
            if(negated)
                test = test->lhs;
            if(test && test->kind == ExprKind::Call && test->lhs && test->lhs->kind == ExprKind::MemberAccess && test->lhs->text == "has_value")
                test = test->lhs->lhs;
            const WriteBackFlow::Enum otherwise = WriteBackAfter(stmt->elseStatements, cmd, launch, symbols);
            if(test && test->resolvedLocalDecl == &launch && launch.kind == StmtKind::VarDecl)
                flow = negated ? otherwise : flow;
            else if(flow == WriteBackFlow::Returned || otherwise == WriteBackFlow::Returned)
                return WriteBackFlow::Returned;
            else if(otherwise == WriteBackFlow::Pending)
                flow = WriteBackFlow::Pending;
        }
        if(flow != WriteBackFlow::Pending)
            return flow;
    }
    return WriteBackFlow::Pending;
}

[[nodiscard]] b8 MayOutliveLocal(const WriteBackBlock& site, const Expr& cmd, const Stmt& owner, const SymbolTable& symbols){
    const Stmt* scope = ExprTypeName(cmd, symbols) == "GpuGraphComputeScope" ? LocalStorage(&cmd, symbols) : nullptr;
    WriteBackFlow::Enum flow = WriteBackFlow::Pending;
    for(const WriteBackBlock* block = &site; block; block = block->outer){
        const usize next = block->index + 1u;
        if(flow == WriteBackFlow::Pending && next < block->statements.size()){
            const Span<Stmt* const> rest(block->statements.data() + next, block->statements.size() - next);
            flow = WriteBackAfter(rest, cmd, *site.statements[site.index], symbols);
            if(flow == WriteBackFlow::Completed)
                return false;
        }
        for(usize i = block->index; i > 0u; --i){
            const Stmt* declaration = block->statements[i - 1u];
            if(declaration == &owner)
                return true;
            if(declaration && declaration == scope)
                return false;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 BorrowLifetimeAnalyzer::checkGpuWriteBackLifetimes(const MethodDecl& method, MVector<ParseError>& errors)const{
    using __hidden_adhd_borrow_lifetime::WriteBackBlock;
    const SymbolTable& symbols = m_checker.m_symbols;
    b8 ok = true;
    const auto checkWrite = [&](const WriteBackBlock& site, const Expr& cmd, const Expr& dst){
        const Stmt* owner = __hidden_adhd_borrow_lifetime::LocalStorage(&dst, symbols);
        if(!owner || !__hidden_adhd_borrow_lifetime::MayOutliveLocal(site, cmd, *owner, symbols))
            return;
        MString message("GPU write-back may outlive local '", m_checker.m_arena);
        message.append(owner->name).append("'; complete the write-back before leaving its scope or declare the destination before its owning GpuGraphComputeScope");
        m_checker.reportError(errors, dst.span, message);
        ok = false;
    };
    const auto checkBlock = [&](const auto& self, const Span<Stmt* const> statements, const WriteBackBlock* outer) -> void{
        WriteBackBlock site{ outer, statements, 0u };
        const auto checkExpr = [&](const auto& visit, const Expr* expr) -> void{
            if(!expr)
                return;
            if(expr->kind == ExprKind::Lambda)
                self(self, expr->lambdaBody, nullptr);
            if((expr->isGpuGraphLaunch || expr->gpuKernelCallKind == Expr::GpuKernelCallKind::DispatchAuto
                || expr->gpuKernelCallKind == Expr::GpuKernelCallKind::DispatchAutoVariant)
                && !expr->arguments.empty() && expr->arguments[0]){
                for(usize i = 2u; i < expr->arguments.size(); ++i){
                    const Expr* arg = expr->arguments[i];
                    if(!arg || !arg->isMutArg)
                        continue;
                    const MStringView name = __hidden_adhd_borrow_lifetime::ExprTypeName(*arg, symbols);
                    if(name == "Vector" || name == "Array" || name == "FixedVector" || name == "Span")
                        checkWrite(site, *expr->arguments[0], *arg);
                }
            }
            visit(visit, expr->lhs);
            visit(visit, expr->rhs);
            for(const Expr* arg : expr->arguments)
                visit(visit, arg);
        };
        for(; site.index < statements.size(); ++site.index){
            const Stmt* stmt = statements[site.index];
            if(!stmt)
                continue;
            if(stmt->kind == StmtKind::GpuFor){
                if(stmt->gpuForUsesGraphPass && !stmt->gpuForHasCpuConsumer && stmt->gpuCommandExpr){
                    for(usize i = 0u; i < stmt->gpuForArgAdaptKind.size() && i < stmt->arguments.size(); ++i){
                        const u8 kind = stmt->gpuForArgAdaptKind[i];
                        if(stmt->arguments[i] && (kind == GpuForArgAdaptKind::AutoStageWriteBackSpan || kind == GpuForArgAdaptKind::WriteBackScalar
                            || kind == GpuForArgAdaptKind::WriteBackBool || kind == GpuForArgAdaptKind::WriteBackVector))
                            checkWrite(site, *stmt->gpuCommandExpr, *stmt->arguments[i]);
                    }
                }
                continue;
            }
            checkExpr(checkExpr, stmt->expr);
            checkExpr(checkExpr, stmt->condition);
            checkExpr(checkExpr, stmt->stepExpr);
            if(stmt->initStmt)
                checkExpr(checkExpr, stmt->initStmt->expr);
            for(const Expr* arg : stmt->arguments)
                checkExpr(checkExpr, arg);
            if(!stmt->statements.empty())
                self(self, stmt->statements, &site);
            if(!stmt->elseStatements.empty())
                self(self, stmt->elseStatements, &site);
            for(const SwitchCase& sc : stmt->switchCases)
                self(self, sc.statements, &site);
        }
    };
    checkBlock(checkBlock, method.body, nullptr);
    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

