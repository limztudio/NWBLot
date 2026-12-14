// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "borrow_lifetime_analyzer.h"
#include "gpu_partition_analyzer.h"

#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/literal_decoder.h>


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

[[nodiscard]] const Expr* Initializer(const Stmt& decl){
    return decl.expr ? decl.expr : (decl.isCtorInit && !decl.arguments.empty() ? decl.arguments[0] : nullptr);
}

[[nodiscard]] const Expr* DataPointerOwner(const Expr* expr){
    while(expr){
        if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->text == "data")
            return expr->lhs->lhs;
        if(expr->kind == ExprKind::Binary && (expr->op == TokenType::Plus || expr->op == TokenType::Minus)){
            if(expr->op == TokenType::Plus && expr->rhs && expr->rhs->kind == ExprKind::Call && expr->rhs->lhs && expr->rhs->lhs->text == "data")
                expr = expr->rhs;
            else
                expr = expr->lhs;
        }
        else if(expr->kind == ExprKind::Identifier && expr->resolvedLocalDecl)
            expr = expr->resolvedLocalDecl->expr;
        else
            break;
    }
    return nullptr;
}

[[nodiscard]] const Expr* UnwrapLocalBorrow(const Expr* expr, const SymbolTable& symbols){
    while(expr){
        if(const Expr* owner = DataPointerOwner(expr))
            expr = owner;
        else if(expr->kind == ExprKind::Identifier && expr->resolvedLocalDecl){
            const Stmt& decl = *expr->resolvedLocalDecl;
            if(ExprTypeName(*expr, symbols) != "Span" && symbols.resolveRefMode(decl.varType) == ParamPassingMode::None)
                break;
            expr = Initializer(decl);
        }
        else if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier
            && symbols.resolveBaseTypeName(expr->lhs->text) == "Span" && !expr->arguments.empty())
            expr = expr->arguments[0];
        else if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess
            && (expr->lhs->text == "subspan" || expr->lhs->text == "first" || expr->lhs->text == "last"))
            expr = expr->lhs->lhs;
        else
            break;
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

[[nodiscard]] const Expr* SubmissionReceiver(const Expr* expr, const SymbolTable& symbols){
    if(expr && expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->text == "pass")
        expr = expr->lhs->lhs;
    expr = UnwrapLocalBorrow(expr, symbols);
    if(expr && expr->resolvedLocalDecl && ExprTypeName(*expr, symbols) == "GpuGraphComputeBatch"){
        const Expr* init = Initializer(*expr->resolvedLocalDecl);
        if(init && init->kind == ExprKind::Call && init->lhs && init->lhs->text == "GpuGraphComputeBatch" && !init->arguments.empty())
            init = init->arguments[0];
        if(init)
            return UnwrapLocalBorrow(init, symbols);
    }
    return expr;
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

[[nodiscard]] b8 EmptyLaunch(const Expr& expr){
    const auto& desc = Expr::GetGpuKernelCallKindDesc(expr.gpuKernelCallKind);
    if(desc.isIndirect())
        return false;
    const usize first = expr.gpuTargetArgIndex() + 1u + (expr.hasGpuSpecConstArg ? 1u : 0u)
        + (expr.gpuVariantAxisArgCount ? expr.gpuVariantAxisArgCount : (desc.isVariant ? 1u : 0u));
    usize count = desc.isDraw() ? 2u : desc.pipelineTypedCastArgCount;
    if(expr.resolvedGpuKernel)
        count = expr.resolvedGpuKernel->gpuKernelDim;
    else if(!count && expr.resolvedGpuPipeline){
        const MethodDecl* stage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*expr.resolvedGpuPipeline, "compute");
        if(stage)
            count = GpuPartitionAnalyzer::ComputeThreadgroupDim(*stage);
    }
    for(usize i = first; i < first + count && i < expr.arguments.size(); ++i){
        const Expr* axis = expr.arguments[i];
        u64 value = 0u;
        if(axis && axis->kind == ExprKind::IntegerLiteral && LiteralDecoder::TryParseUnsignedIntegerLiteral(axis->text, value) && !value)
            return true;
    }
    return false;
}

void CollectWriteBackWaits(const WriteBackBlock& site, MetaArena& arena, MVector<const Expr*>& waits){
    const Stmt& launch = *site.statements[site.index];
    if(launch.name.empty())
        return;

    MVector<MStringView> consumers(arena);
    consumers.push_back(launch.name);
    const auto joins = [&](const MStringView name){
        for(const MStringView consumer : consumers){
            if(consumer == name)
                return true;
        }
        return false;
    };
    for(const Stmt* stmt : site.statements.subspan(site.index + 1u)){
        if(!stmt)
            continue;
        if(stmt->kind == StmtKind::ParallelBlock && !stmt->name.empty()){
            for(const MStringView dependency : stmt->parallelDependencies){
                if(joins(dependency)){
                    consumers.push_back(stmt->name);
                    break;
                }
            }
        }
        else if(stmt->kind == StmtKind::ExprStmt && IsParallelWaitCallExpr(stmt->expr)){
            for(const Expr* arg : stmt->expr->arguments){
                if(arg && joins(arg->text)){
                    waits.push_back(stmt->expr);
                    break;
                }
            }
        }
    }
}

struct WriteBackUse{
    const SymbolTable& symbols;
    const Stmt& launch;
    const Expr* call;
    const Expr* cmd;
    const Expr* dst;
    Span<const Expr* const> waits;
    const Expr* batch;
    b8 beforeFinish = false;

    enum : u32{
        Completed = 0u,
        Pending = 1u,
        Returned = 2u,
        Broken = 4u,
        Continued = 8u,
        Invalidated = 16u,
        Premature = 32u,
    };

    [[nodiscard]] b8 finishesBatch(const Expr* expr)const{
        return batch && expr && expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess
            && expr->lhs->text == "finish" && SameReceiver(expr->lhs->lhs, batch, symbols);
    }

    [[nodiscard]] b8 invalidates(const Expr* receiver)const{
        if(!receiver)
            return false;
        const MStringView type = ExprTypeName(*receiver, symbols);
        if(type != "Vector" && type != "FixedVector")
            return false;
        for(const Expr* path = dst; path; path = UnwrapLocalBorrow(path->lhs, symbols)){
            if(SameReceiver(receiver, path, symbols))
                return true;
            if(path->kind != ExprKind::MemberAccess && path->kind != ExprKind::Index)
                break;
        }
        return false;
    }

    [[nodiscard]] u32 expression(const Expr* expr)const{
        if(!expr)
            return Pending;
        if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess){
            const MStringView name = expr->lhs->text;
            const Expr* receiver = expr->lhs->lhs;
            if(beforeFinish && finishesBatch(expr))
                return Completed;
            if((name == "executeAndSync" || name == "applyPendingWriteBacks" || name == "flushAndApplyWriteBacks")
                && SameReceiver(SubmissionReceiver(receiver, symbols), cmd, symbols))
                return beforeFinish ? Premature : Completed;
            if((name == "resize" || name == "reserve" || name == "clear" || name == "assign" || name == "shrink_to_fit"
                || name == "push_back" || name == "emplace_back" || name == "pop_back" || name == "erase" || name == "insert"
                || name == "emplace" || name == "swap") && invalidates(receiver))
                return Invalidated;
            if(name == "swap" && !expr->arguments.empty() && invalidates(expr->arguments[0]))
                return Invalidated;
        }
        if(expr->kind == ExprKind::Binary && expr->op == TokenType::Equal && invalidates(expr->lhs))
            return Invalidated;
        for(const Expr* wait : waits){
            if(wait == expr)
                return Completed;
        }
        const u32 lhs = expression(expr->lhs);
        if(lhs != Pending)
            return lhs;
        const u32 rhs = expression(expr->rhs);
        if(rhs == Invalidated || rhs == Premature || (rhs == Completed && expr->op != TokenType::AmpersandAmpersand && expr->op != TokenType::PipePipe))
            return rhs;
        for(const Expr* arg : expr->arguments){
            const u32 result = expression(arg);
            if(result != Pending)
                return result;
        }
        return Pending;
    }

    [[nodiscard]] u32 branches(const Stmt& stmt)const{
        const Expr* test = stmt.condition;
        const b8 negated = test && test->kind == ExprKind::Unary && test->op == TokenType::Bang;
        if(negated)
            test = test->lhs;
        if(test && test->kind == ExprKind::Call && test->lhs && test->lhs->kind == ExprKind::MemberAccess && test->lhs->text == "has_value")
            test = test->lhs->lhs;
        const Expr* testedCall = test && test->resolvedLocalDecl ? test->resolvedLocalDecl->expr : test;
        if(test && (test == call || (launch.kind == StmtKind::VarDecl && launch.expr == call && test->resolvedLocalDecl == &launch) || finishesBatch(testedCall)))
            return after(negated ? stmt.elseStatements : stmt.statements);
        return after(stmt.statements) | after(stmt.elseStatements);
    }

    [[nodiscard]] u32 after(const Span<Stmt* const> body)const{
        u32 flow = Pending;
        for(const Stmt* stmt : body){
            if(!stmt || !(flow & Pending))
                continue;
            flow = (flow & ~Pending) | statement(*stmt);
        }
        return flow;
    }

    [[nodiscard]] u32 statement(const Stmt& stmt)const{
        u32 effect = stmt.initStmt ? expression(stmt.initStmt->expr) : Pending;
        if(effect == Pending)
            effect = expression(stmt.expr);
        if(effect == Pending && stmt.kind != StmtKind::DoWhile)
            effect = expression(stmt.condition);
        for(const Expr* arg : stmt.arguments){
            if(effect == Pending)
                effect = expression(arg);
        }
        if(effect != Pending)
            return effect;
        switch(stmt.kind){
        case StmtKind::Return: return Returned;
        case StmtKind::Break: return Broken;
        case StmtKind::Continue: return Continued;
        case StmtKind::Block: return after(stmt.statements);
        case StmtKind::If: return branches(stmt);
        case StmtKind::Switch:{
            u32 flow = Completed;
            b8 hasDefault = false;
            for(const auto& sc : stmt.switchCases){
                hasDefault |= sc.isDefault;
                flow |= after(sc.statements);
            }
            if(!hasDefault || (flow & Broken))
                flow |= Pending;
            return flow & ~Broken;
        }
        default:
            if(!IsSequentialLoopStmtKind(stmt.kind))
                return Pending;
            u32 flow = after(stmt.statements);
            if((flow & (Pending | Continued)) && expression(stmt.stepExpr) == Invalidated)
                return Invalidated;
            if(stmt.kind == StmtKind::DoWhile && (flow & (Pending | Continued)))
                flow = (flow & ~(Pending | Continued)) | expression(stmt.condition);
            if(stmt.kind != StmtKind::DoWhile || (flow & Broken))
                flow |= Pending;
            return flow & ~(Broken | Continued);
        }
    }

    [[nodiscard]] u32 check(const WriteBackBlock& site, const Stmt* owner)const{
        const Stmt* scope = cmd && ExprTypeName(*cmd, symbols) == "GpuGraphComputeScope" ? LocalStorage(cmd, symbols) : nullptr;
        u32 flow = launch.kind == StmtKind::If ? branches(launch) : (launch.kind == StmtKind::Return ? Returned : Pending);
        for(const WriteBackBlock* block = &site; block && flow; block = block->outer){
            const Stmt& parent = *block->statements[block->index];
            if(block != &site && (IsSequentialLoopStmtKind(parent.kind) || parent.kind == StmtKind::Switch)){
                if(IsSequentialLoopStmtKind(parent.kind) && (flow & (Pending | Continued))){
                    if(expression(parent.stepExpr) == Invalidated || expression(parent.condition) == Invalidated)
                        return Invalidated;
                    flow |= after(parent.statements) & (Returned | Invalidated);
                    flow = (flow & ~Continued) | Pending;
                }
                if(flow & Broken)
                    flow = (flow & ~Broken) | Pending;
            }
            if(flow & Pending){
                const usize next = block->index + 1u;
                flow = (flow & ~Pending) | after(block->statements.subspan(next));
            }
            if(flow & (Invalidated | Premature))
                return flow & (Invalidated | Premature);
            if(!flow)
                return Completed;
            for(usize i = block->index; i > 0u; --i){
                const Stmt* declaration = block->statements[i - 1u];
                if(declaration && declaration == owner)
                    return Pending;
                if(declaration && declaration == scope)
                    return Completed;
            }
        }
        return Completed;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 BorrowLifetimeAnalyzer::checkGpuWriteBackLifetimes(const MethodDecl& method, MVector<ParseError>& errors)const{
    using __hidden_adhd_borrow_lifetime::WriteBackBlock;
    const SymbolTable& symbols = m_checker.m_symbols;
    b8 ok = true;
    const auto checkWrite = [&](const WriteBackBlock& site, const Expr& cmd, const Expr& dst, const Expr* call, const Span<const Expr* const> waits = {}){
        using namespace __hidden_adhd_borrow_lifetime;
        const Stmt* owner = LocalStorage(&dst, symbols);
        const Expr* batch = ExprTypeName(cmd, symbols) == "GpuGraphComputeBatch" ? &cmd : nullptr;
        WriteBackUse use{ symbols, *site.statements[site.index], call, SubmissionReceiver(&cmd, symbols), UnwrapLocalBorrow(&dst, symbols), waits, batch };
        u32 result = WriteBackUse::Completed;
        if(batch){
            use.beforeFinish = true;
            result = use.check(site, owner);
            use.beforeFinish = false;
        }
        if(result == WriteBackUse::Completed)
            result = use.check(site, owner);
        if(result == WriteBackUse::Completed)
            return;
        MString message(m_checker.m_arena);
        if(owner)
            message.append("GPU write-back may outlive local '").append(owner->name).append("'; ");
        else
            message.append("GPU write-back destination may be invalidated; ");
        if(result & WriteBackUse::Premature)
            message.append("finish the GPU batch before applying write-backs on its pass");
        else if(result == WriteBackUse::Invalidated)
            message.append("complete the write-back before resizing or replacing its storage");
        else
            message.append("complete the write-back before leaving its scope or declare the destination before its owning GpuGraphComputeScope");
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
            if((expr->isGpuGraphLaunch || expr->isDirectGpuLaunch()) && !expr->arguments.empty() && expr->arguments[0]
                && !__hidden_adhd_borrow_lifetime::EmptyLaunch(*expr)){
                for(usize i = 2u; i < expr->arguments.size(); ++i){
                    const Expr* arg = expr->arguments[i];
                    if(!arg || !arg->isMutArg)
                        continue;
                    const MStringView name = __hidden_adhd_borrow_lifetime::ExprTypeName(*arg, symbols);
                    if(name == "Vector" || name == "Array" || name == "FixedVector" || name == "Span")
                        checkWrite(site, *expr->arguments[0], *arg, expr);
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
                if(stmt->gpuCommandExpr){
                    MVector<const Expr*> waits(m_checker.m_arena);
                    __hidden_adhd_borrow_lifetime::CollectWriteBackWaits(site, m_checker.m_arena, waits);
                    for(usize i = 0u; i < stmt->gpuForArgAdaptKind.size() && i < stmt->arguments.size(); ++i){
                        const u8 kind = stmt->gpuForArgAdaptKind[i];
                        if(stmt->arguments[i] && (kind == GpuForArgAdaptKind::AutoStageWriteBackSpan || kind == GpuForArgAdaptKind::WriteBackScalar
                            || kind == GpuForArgAdaptKind::WriteBackBool || kind == GpuForArgAdaptKind::WriteBackVector))
                            checkWrite(site, *stmt->gpuCommandExpr, *stmt->arguments[i], nullptr, waits);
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

