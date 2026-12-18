// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "parallel_statement_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_source_emitter_parallel{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AppendTaskOptions(MString& out, const Stmt& stmt){
    const ParallelCoreInfo* coreInfo = KeywordSemantics::FindParallelCoreInfo(stmt.parallelCore);
    const MStringView costEnum = coreInfo ? coreInfo->cppCostEnum : MStringView("Any");
    const MStringView targetEnum = coreInfo ? coreInfo->cppTargetEnum : MStringView("Worker");

    const ParallelPriorityInfo* priorityInfo = KeywordSemantics::FindParallelPriorityInfo(stmt.parallelPriority);
    const MStringView priorityEnum = priorityInfo ? priorityInfo->cppPriorityEnum : MStringView("Normal");

    out.append("::NWB::Core::CpuTaskOptions{{}, ::NWB::Core::CpuTaskCost::");
    out.append(costEnum.data(), costEnum.size());
    out.append(", ::NWB::Core::CpuTaskPriority::");
    out.append(priorityEnum.data(), priorityEnum.size());
    out.append(", ::NWB::Core::CpuTaskTarget::");
    out.append(targetEnum.data(), targetEnum.size());
    out.push_back('}');
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsParallelGpuAutoDispatchExpr(const Expr& expr)noexcept{
    if(expr.gpuKernelCallKind != Expr::GpuKernelCallKind::DispatchAuto
        && expr.gpuKernelCallKind != Expr::GpuKernelCallKind::DispatchAutoVariant)
        return false;
    return (expr.resolvedGpuKernel && expr.resolvedGpuKernel->gpuCpuThresholdParallel) || (expr.resolvedGpuPipeline && expr.resolvedGpuPipeline->gpuCpuThresholdParallel);
}

[[nodiscard]] b8 ExprUsesTaskScopeLambda(const Expr* const expr)noexcept{
    if(!expr)
        return false;
    if((expr->kind == ExprKind::Lambda && expr->lambdaUsesTaskScope)
        || expr->gpuKernelCallKind == Expr::GpuKernelCallKind::RunCpuParallel
        || IsParallelGpuAutoDispatchExpr(*expr))
        return true;
    if(ExprUsesTaskScopeLambda(expr->lhs) || ExprUsesTaskScopeLambda(expr->rhs))
        return true;
    for(const Expr* const arg : expr->arguments){
        if(ExprUsesTaskScopeLambda(arg))
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ParallelStatementEmitter::BlockTaskScopeTracker::BlockTaskScopeTracker(const SourceEmitter& emitter, const Span<const Stmt* const> statements)noexcept
    : m_emitter(emitter)
    , m_statements(statements)
    , m_prevHasActiveTaskScope(emitter.m_hasActiveTaskScope)
    , m_prevGpuForTaskCount(emitter.m_activeScopeGpuForTasks.size())
    , m_prevGpuComputeScopeCount(emitter.m_activeGpuComputeScopes.size())
    , m_gpuGuardEpochStart(emitter.m_activeGpuComputeScopes.size())
{
    if(!emitter.m_hasActiveTaskScope && NeedsLocalTaskScopeInList(statements, m_firstTaskStmtIndex))
        m_pendingLocalScope = true;
}

ParallelStatementEmitter::BlockTaskScopeTracker::~BlockTaskScopeTracker()noexcept{
    m_emitter.m_hasActiveTaskScope = m_prevHasActiveTaskScope;
    m_emitter.m_activeScopeGpuForTasks.resize(m_prevGpuForTaskCount);
    m_emitter.m_activeGpuComputeScopes.resize(m_prevGpuComputeScopeCount);
}

void ParallelStatementEmitter::BlockTaskScopeTracker::beforeStatement(MString& out, const usize index, const u32 indent){
    if(m_pendingLocalScope && index == m_firstTaskStmtIndex){
        ParallelStatementEmitter(m_emitter).emitTaskScopeDecl(out, indent);
        m_emitter.m_hasActiveTaskScope = true;
        m_pendingLocalScope = false;
    }
    if(index < m_statements.size()){
        const Stmt* const s = m_statements[index];
        if(s && s->kind == StmtKind::GpuFor && !s->parallelDependencies.empty()){
            const auto isGpuTask = [&](const MStringView name){
                for(const Stmt* task : m_emitter.m_activeScopeGpuForTasks){
                    if(task && task->name == name)
                        return true;
                }
                return false;
            };
            b8 flush = s->parallelNeedsGpuFlush;
            if(!s->gpuForUsesGraphPass){
                for(const MStringView dep : s->parallelDependencies)
                    flush = flush || isGpuTask(dep);
            }
            if(flush)
                ParallelStatementEmitter(m_emitter).emitFlushActiveGpuScopes(out, indent);
            for(const MStringView dep : s->parallelDependencies){
                if(!flush && isGpuTask(dep))
                    continue;
                m_emitter.emitIndent(out, indent);
                out.append("s_AdhdTaskScheduler.wait(__adhd_task_").append(dep).append(");\r\n");
            }
        }
        if(s && s->kind == StmtKind::GpuFor && s->gpuForUsesGraphScope && s->gpuCommandExpr){
            const Expr& cmdExpr = *s->gpuCommandExpr;
            const Stmt* localDecl = nullptr;
            const FieldDecl* fieldDecl = nullptr;
            MStringView paramName;
            b8 canDeduplicate = false;
            if(cmdExpr.kind == ExprKind::Identifier && !cmdExpr.text.empty()){
                localDecl = cmdExpr.resolvedLocalDecl;
                if(!localDecl)
                    paramName = cmdExpr.text;
                canDeduplicate = true;
            }
            else if(cmdExpr.kind == ExprKind::ThisMember && !cmdExpr.text.empty() && m_emitter.m_activeOwnerClass){
                fieldDecl = SymbolTable::FindClassField(*m_emitter.m_activeOwnerClass, cmdExpr.text);
                if(fieldDecl)
                    canDeduplicate = true;
            }

            MStringView matchedVar;
            if(canDeduplicate){
                for(usize si = m_gpuGuardEpochStart; si < m_emitter.m_activeGpuComputeScopes.size(); ++si){
                    const SourceEmitter::ActiveGpuComputeScopeEntry& existing = m_emitter.m_activeGpuComputeScopes[si];
                    if(existing.localDecl == localDecl && existing.fieldDecl == fieldDecl && existing.paramName == paramName){
                        matchedVar = MStringView(existing.boundVarName.data(), existing.boundVarName.size());
                        break;
                    }
                }
            }

            if(matchedVar.empty()){
                const u32 guardId = m_emitter.m_gpuScopeGuardCounter++;
                MString boundVar("__adhd_gpu_scope_", m_emitter.m_arena);
                AppendUnsignedDecimal(boundVar, guardId);

                m_emitter.emitIndent(out, indent);
                out.append("auto& ").append(boundVar).append(" = (");
                m_emitter.emitExpr(out, cmdExpr);
                out.append(");\r\n");

                ParallelStatementEmitter(m_emitter).emitGpuComputeScopeFlushGuard(out, MStringView(boundVar.data(), boundVar.size()), indent);

                MString mapCopy(boundVar.data(), boundVar.size(), m_emitter.m_arena);
                m_emitter.m_gpuForBoundScopeVars.insert_or_assign(s, Move(mapCopy));
                m_emitter.m_activeGpuComputeScopes.push_back(SourceEmitter::ActiveGpuComputeScopeEntry{
                    localDecl,
                    fieldDecl,
                    paramName,
                    Move(boundVar)
                });
            }
            else{
                MString mapCopy(matchedVar.data(), matchedVar.size(), m_emitter.m_arena);
                m_emitter.m_gpuForBoundScopeVars.insert_or_assign(s, Move(mapCopy));
            }
        }
    }
}

void ParallelStatementEmitter::BlockTaskScopeTracker::afterStatement(MString& out, const Stmt& stmt, const Span<const Stmt* const> remaining, const u32 indent){
    if(stmt.kind == StmtKind::GpuFor && !stmt.name.empty())
        m_emitter.m_activeScopeGpuForTasks.push_back(&stmt);
    if(m_emitter.m_hasActiveTaskScope && stmt.kind == StmtKind::VarDecl && StatementsContainAsyncParallelStmt(remaining)){
        ParallelStatementEmitter(m_emitter).emitTaskScopeJoinGuard(out, indent, m_emitter.m_taskGuardCounter++);
        m_gpuGuardEpochStart = m_emitter.m_activeGpuComputeScopes.size();
    }
}

b8 ParallelStatementEmitter::StmtsUseTaskScope(const Span<const Stmt* const> statements, const b8 includeNestedLambdasAndGpuFor)noexcept{
    for(const Stmt* s : statements){
        if(s && StmtUsesTaskScope(*s, includeNestedLambdasAndGpuFor))
            return true;
    }
    return false;
}

b8 ParallelStatementEmitter::StmtUsesTaskScope(const Stmt& stmt, const b8 includeNestedLambdasAndGpuFor)noexcept{
    switch(stmt.kind){
    case StmtKind::ParallelForRange:
    case StmtKind::ParallelForIndex:
    case StmtKind::ParallelBlock:
    case StmtKind::ParallelCall:
        return true;
    case StmtKind::GpuFor:
        if(stmt.gpuForHasCpuConsumer || stmt.gpuForUsesCpuTaskScope)
            return true;
        if(includeNestedLambdasAndGpuFor && stmt.gpuCpuThresholdParallel)
            return true;
        break;
    case StmtKind::ExprStmt:
        if(IsParallelWaitCallExpr(stmt.expr)
            || (stmt.expr && stmt.expr->gpuKernelCallKind == Expr::GpuKernelCallKind::RunCpuParallel)
            || (stmt.expr && __hidden_adhd_source_emitter_parallel::IsParallelGpuAutoDispatchExpr(*stmt.expr)))
            return true;
        break;
    case StmtKind::Block:
    case StmtKind::While:
    case StmtKind::DoWhile:
    case StmtKind::ForRange:
    case StmtKind::ForIndex:
        if(StmtsUseTaskScope(stmt.statements, includeNestedLambdasAndGpuFor))
            return true;
        break;
    case StmtKind::If:
        if(StmtsUseTaskScope(stmt.statements, includeNestedLambdasAndGpuFor)
            || StmtsUseTaskScope(stmt.elseStatements, includeNestedLambdasAndGpuFor))
            return true;
        break;
    case StmtKind::Switch:
        for(const SwitchCase& sc : stmt.switchCases){
            if(StmtsUseTaskScope(sc.statements, includeNestedLambdasAndGpuFor))
                return true;
        }
        break;
    default:
        break;
    }
    if(!includeNestedLambdasAndGpuFor)
        return false;
    if(__hidden_adhd_source_emitter_parallel::ExprUsesTaskScopeLambda(stmt.expr)
        || __hidden_adhd_source_emitter_parallel::ExprUsesTaskScopeLambda(stmt.condition)
        || __hidden_adhd_source_emitter_parallel::ExprUsesTaskScopeLambda(stmt.stepExpr))
        return true;
    for(const Expr* const arg : stmt.arguments){
        if(__hidden_adhd_source_emitter_parallel::ExprUsesTaskScopeLambda(arg))
            return true;
    }
    return stmt.initStmt != nullptr && StmtUsesTaskScope(*stmt.initStmt, true);
}

b8 ParallelStatementEmitter::StatementsContainAsyncParallelStmt(const Span<const Stmt* const> statements)noexcept{
    for(const Stmt* s : statements){
        if(!s)
            continue;
        switch(s->kind){
        case StmtKind::ParallelBlock:
        case StmtKind::ParallelCall:
            return true;
        case StmtKind::GpuFor:
            if(s->gpuForHasCpuConsumer || s->gpuForUsesCpuTaskScope)
                return true;
            break;
        case StmtKind::Block:
        case StmtKind::While:
        case StmtKind::DoWhile:
        case StmtKind::ForRange:
        case StmtKind::ForIndex:
            if(StatementsContainAsyncParallelStmt(s->statements))
                return true;
            break;
        case StmtKind::If:
            if(StatementsContainAsyncParallelStmt(s->statements) || StatementsContainAsyncParallelStmt(s->elseStatements))
                return true;
            break;
        case StmtKind::Switch:{
            for(const SwitchCase& sc : s->switchCases){
                if(StatementsContainAsyncParallelStmt(sc.statements))
                    return true;
            }
            break;
        }
        default:
            break;
        }
    }
    return false;
}

b8 ParallelStatementEmitter::NeedsLocalTaskScopeInList(const Span<const Stmt* const> statements, usize& outFirstTaskStmtIndex)noexcept{
    usize count = 0u;
    usize firstIdx = 0u;
    for(usize i = 0u; i < statements.size(); ++i){
        const Stmt* const s = statements[i];
        if(s && StmtUsesTaskScope(*s)){
            if(count == 0u)
                firstIdx = i;
            ++count;
        }
    }
    if(count == 0u)
        return false;
    const Stmt* const first = statements[firstIdx];
    if(
        count == 1u
        && (first->kind == StmtKind::Block || first->kind == StmtKind::If || first->kind == StmtKind::Switch || IsSequentialLoopStmtKind(first->kind))
    )
        return false;
    outFirstTaskStmtIndex = firstIdx;
    return true;
}

void ParallelStatementEmitter::emitTaskSchedulerPrologue(MString& out, const u32 indent)const{
    m_emitter.emitIndent(out, indent);
    out.append("::NWB::Core::CpuTaskScheduler& s_AdhdTaskScheduler = ::NWB::Core::SharedCpuTaskScheduler();\r\n");
    m_emitter.emitIndent(out, indent);
    out.append("[[maybe_unused]] ::Futex __adhd_parallel_arena_mutex;\r\n");
}

void ParallelStatementEmitter::emitTaskScopeDecl(MString& out, const u32 indent)const{
    m_emitter.emitIndent(out, indent);
    out.append("::NWB::Core::CpuTaskScope __adhd_task_scope(s_AdhdTaskScheduler);\r\n");
}

void ParallelStatementEmitter::emitGpuComputeScopeFlushGuard(MString& out, const MStringView scopeVarName, const u32 indent)const{
    if(scopeVarName.empty())
        return;
    m_emitter.emitIndent(out, indent);
    const u32 guardId = m_emitter.m_gpuScopeGuardCounter++;
    if(const ClassDecl* guardCls = m_emitter.m_symbols.findClass("GpuGraphComputeScopeAutoFlushGuard")){
        out.append("const ");
        if(!guardCls->cppNamespace.empty()){
            out.append("::");
            out.append(guardCls->cppNamespace.data(), guardCls->cppNamespace.size());
        }
        out.append("::GpuGraphComputeScopeAutoFlushGuard __adhd_gpu_scope_guard_");
        AppendUnsignedDecimal(out, guardId);
        out.push_back('(');
        out.append(scopeVarName.data(), scopeVarName.size());
        out.append(");\r\n");
    }
    else{
        out.append("const ::AdhdGpuComputeScopeAutoFlushGuard __adhd_gpu_scope_guard_");
        AppendUnsignedDecimal(out, guardId);
        out.push_back('(');
        out.append(scopeVarName.data(), scopeVarName.size());
        out.append(");\r\n");
    }
}

void ParallelStatementEmitter::emitFlushActiveGpuScopes(MString& out, const u32 indent)const{
    for(const SourceEmitter::ActiveGpuComputeScopeEntry& entry : m_emitter.m_activeGpuComputeScopes){
        m_emitter.emitIndent(out, indent);
        out.append("if(").append(entry.boundVarName).append(".hasUnsubmittedTasks()) (void)").append(entry.boundVarName).append(".flushAsync();\r\n");
    }
}

void ParallelStatementEmitter::emitTaskScopeJoinGuard(MString& out, const u32 indent, const u32 guardId)const{
    m_emitter.emitIndent(out, indent);
    out.append("const ::NWB::Core::CpuTaskScope::JoinGuard __adhd_task_guard_");
    AppendUnsignedDecimal(out, guardId);
    out.append("(__adhd_task_scope);\r\n");
    for(const SourceEmitter::ActiveGpuComputeScopeEntry& entry : m_emitter.m_activeGpuComputeScopes)
        emitGpuComputeScopeFlushGuard(out, MStringView(entry.boundVarName.data(), entry.boundVarName.size()), indent);
}

void ParallelStatementEmitter::emitLoopBodyTaskGuardIfNeeded(MString& out, const Span<const Stmt* const> statements, const u32 indent)const{
    if(m_emitter.m_hasActiveTaskScope && StatementsContainAsyncParallelStmt(statements))
        emitTaskScopeJoinGuard(out, indent, m_emitter.m_taskGuardCounter++);
}

b8 ParallelStatementEmitter::tryEmitParallelWaitStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    if(!IsParallelWaitCallExpr(stmt.expr))
        return false;

    emitFlushActiveGpuScopes(out, indent);

    if(stmt.expr->arguments.empty()){
        m_emitter.emitIndent(out, indent);
        out.append("__adhd_task_scope.wait();\r\n");
    }
    else{
        for(const Expr* arg : stmt.expr->arguments){
            if(!arg || arg->kind != ExprKind::Identifier)
                continue;
            m_emitter.emitIndent(out, indent);
            out.append("s_AdhdTaskScheduler.wait(__adhd_task_");
            out.append(arg->text.data(), arg->text.size());
            out.append(");\r\n");
        }
    }
    return true;
}

void ParallelStatementEmitter::emitParallelStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    using namespace __hidden_adhd_source_emitter_parallel;

    const auto emitWorkerStatements = [&](const Stmt* const declToPush){
        const usize prevDecls = m_emitter.m_activeLocalVarDecls.size();
        const TypeRef* prevRet = m_emitter.m_activeCallerArenaReturnType;
        const TypeRef* prevActiveRet = m_emitter.m_activeReturnType;
        const b8 prevActiveTaskScope = m_emitter.m_hasActiveTaskScope;
        if(declToPush)
            m_emitter.m_activeLocalVarDecls.push_back(declToPush);
        m_emitter.m_activeCallerArenaReturnType = nullptr;
        m_emitter.m_activeReturnType = nullptr;
        m_emitter.m_hasActiveTaskScope = false;
        ++m_emitter.m_parallelWorkerDepth;
        m_emitter.emitStatementList(out, stmt.statements, indent + 1u);
        --m_emitter.m_parallelWorkerDepth;
        m_emitter.m_hasActiveTaskScope = prevActiveTaskScope;
        m_emitter.m_activeReturnType = prevActiveRet;
        m_emitter.m_activeCallerArenaReturnType = prevRet;
        m_emitter.m_activeLocalVarDecls.resize(prevDecls);
    };

    switch(stmt.kind){
    case StmtKind::ParallelForRange:{
        m_emitter.emitIndent(out, indent);
        out.append("__adhd_task_scope.parallelForChecked(0u, (");
        if(stmt.expr)
            m_emitter.emitExpr(out, *stmt.expr);
        out.append(").size(), 1u, [&](const usize __adhd_idx)noexcept{\r\n");
        if(m_emitter.statementsNeedSimdFloatingPointEnv(stmt.statements))
            out.append("#pragma STDC FENV_ACCESS ON\r\n");
        if(stmt.usesScratchArena)
            m_emitter.emitScratchArenaPrologue(out, indent + 1u, "parallel");
        m_emitter.emitIndent(out, indent + 1u);
        if(stmt.rangeMode == ParamPassingMode::Const)
            out.append("const ");
        if(stmt.varType)
            m_emitter.m_typeEmitter.emitTypeCpp(out, *stmt.varType);
        else
            out.append("auto");
        out.append("& ");
        out.append(stmt.name.data(), stmt.name.size());
        out.append(" = (");
        if(stmt.expr)
            m_emitter.emitExpr(out, *stmt.expr);
        out.append(")[__adhd_idx];\r\n");

        emitWorkerStatements(!stmt.name.empty() ? &stmt : nullptr);

        m_emitter.emitIndent(out, indent);
        out.append("}, ");
        AppendTaskOptions(out, stmt);
        out.append(");\r\n");
        break;
    }
    case StmtKind::ParallelForIndex:{
        m_emitter.emitIndent(out, indent);
        out.append("__adhd_task_scope.parallelForChecked(static_cast<usize>(");
        if(stmt.initStmt && stmt.initStmt->expr)
            m_emitter.emitExpr(out, *stmt.initStmt->expr);
        else if(stmt.initStmt && stmt.initStmt->isCtorInit && !stmt.initStmt->arguments.empty() && stmt.initStmt->arguments[0])
            m_emitter.emitExpr(out, *stmt.initStmt->arguments[0]);
        else
            out.append("0u");
        out.append("), static_cast<usize>(");
        if(stmt.condition && stmt.condition->kind == ExprKind::Binary && stmt.condition->rhs){
            m_emitter.emitExpr(out, *stmt.condition->rhs);
            if(stmt.condition->op == TokenType::LessEqual)
                out.append(" + 1u");
        }
        else if(stmt.condition)
            m_emitter.emitExpr(out, *stmt.condition);
        else
            out.append("0u");
        out.append("), ");
        if(stmt.stepExpr && stmt.stepExpr->kind == ExprKind::Binary){
            if(stmt.stepExpr->op == TokenType::PlusEqual && stmt.stepExpr->rhs){
                out.append("static_cast<usize>(");
                m_emitter.emitExpr(out, *stmt.stepExpr->rhs);
                out.push_back(')');
            }
            else if(stmt.stepExpr->op == TokenType::Equal && stmt.stepExpr->rhs && stmt.stepExpr->rhs->kind == ExprKind::Binary && stmt.stepExpr->rhs->op == TokenType::Plus){
                const MStringView idxName = stmt.initStmt ? MStringView(stmt.initStmt->name.data(), stmt.initStmt->name.size()) : MStringView{};
                const Expr* stepOperand = (stmt.stepExpr->rhs->rhs && stmt.stepExpr->rhs->rhs->kind == ExprKind::Identifier && stmt.stepExpr->rhs->rhs->text == idxName)
                    ? stmt.stepExpr->rhs->lhs
                    : stmt.stepExpr->rhs->rhs;
                out.append("static_cast<usize>(");
                if(stepOperand)
                    m_emitter.emitExpr(out, *stepOperand);
                else
                    out.append("1u");
                out.push_back(')');
            }
            else{
                out.append("1u");
            }
        }
        else{
            out.append("1u");
        }
        out.append(", [&](const usize __adhd_idx)noexcept{\r\n");
        if(m_emitter.statementsNeedSimdFloatingPointEnv(stmt.statements))
            out.append("#pragma STDC FENV_ACCESS ON\r\n");
        if(stmt.usesScratchArena)
            m_emitter.emitScratchArenaPrologue(out, indent + 1u, "parallel");
        if(stmt.initStmt && stmt.initStmt->varType){
            m_emitter.emitIndent(out, indent + 1u);
            if(stmt.initStmt->varType->isAuto){
                out.append("const auto ");
                out.append(stmt.initStmt->name.data(), stmt.initStmt->name.size());
                out.append(" = __adhd_idx;\r\n");
            }
            else{
                out.append("const ");
                m_emitter.m_typeEmitter.emitTypeCpp(out, *stmt.initStmt->varType);
                out.push_back(' ');
                out.append(stmt.initStmt->name.data(), stmt.initStmt->name.size());
                out.append(" = static_cast<");
                m_emitter.m_typeEmitter.emitTypeCpp(out, *stmt.initStmt->varType);
                out.append(">(__adhd_idx);\r\n");
            }
        }
        emitWorkerStatements((stmt.initStmt && !stmt.initStmt->name.empty()) ? &stmt : nullptr);
        m_emitter.emitIndent(out, indent);
        out.append("}, ");
        AppendTaskOptions(out, stmt);
        out.append(");\r\n");
        break;
    }
    case StmtKind::ParallelBlock:{
        const auto appendBlockSuffix = [&](){
            if(!stmt.name.empty())
                out.append(stmt.name.data(), stmt.name.size());
            else
                AppendUnsignedDecimal(out, stmt.span.line);
        };
        if(!stmt.parallelDependencies.empty()){
            m_emitter.emitIndent(out, indent);
            out.append("const ::Array<::NWB::Core::CpuTaskHandle, ");
            AppendUnsignedDecimal(out, stmt.parallelDependencies.size());
            out.append("u> __adhd_deps_");
            appendBlockSuffix();
            out.append(" = { ");
            for(usize i = 0u; i < stmt.parallelDependencies.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                out.append("__adhd_task_");
                out.append(stmt.parallelDependencies[i].data(), stmt.parallelDependencies[i].size());
            }
            out.append(" };\r\n");
        }
        m_emitter.emitIndent(out, indent);
        if(!stmt.name.empty()){
            out.append("const ::NWB::Core::CpuTaskHandle __adhd_task_");
            appendBlockSuffix();
            out.append(" = __adhd_task_scope.submitChecked([&]()noexcept{\r\n");
        }
        else{
            out.append("__adhd_task_scope.submitDetachedChecked([&]()noexcept{\r\n");
        }
        if(m_emitter.statementsNeedSimdFloatingPointEnv(stmt.statements))
            out.append("#pragma STDC FENV_ACCESS ON\r\n");
        if(stmt.usesScratchArena)
            m_emitter.emitScratchArenaPrologue(out, indent + 1u, "parallel");
        emitWorkerStatements((stmt.initStmt && !stmt.initStmt->name.empty()) ? &stmt : nullptr);
        m_emitter.emitIndent(out, indent);
        out.append("}, ");
        AppendTaskOptions(out, stmt);
        if(!stmt.parallelDependencies.empty()){
            out.append(", __adhd_deps_");
            appendBlockSuffix();
            out.append(".data(), ");
            AppendUnsignedDecimal(out, stmt.parallelDependencies.size());
            out.push_back('u');
        }
        out.append(");\r\n");
        break;
    }
    case StmtKind::ParallelCall:{
        if(stmt.expr && stmt.expr->kind == ExprKind::Call && !stmt.expr->arguments.empty()){
            m_emitter.emitIndent(out, indent);
            out.append("{\r\n");
            for(usize i = 0u; i < stmt.expr->arguments.size(); ++i){
                const Expr* arg = stmt.expr->arguments[i];
                if(arg && arg->isMutArg)
                    continue;
                m_emitter.emitIndent(out, indent + 1u);
                out.append("const auto __adhd_arg_");
                AppendUnsignedDecimal(out, i);
                out.append(" = (");
                if(arg)
                    m_emitter.emitExpr(out, *arg);
                out.append(");\r\n");
            }
            m_emitter.emitIndent(out, indent + 1u);
            out.append("__adhd_task_scope.submitDetachedChecked([&");
            for(usize i = 0u; i < stmt.expr->arguments.size(); ++i){
                const Expr* arg = stmt.expr->arguments[i];
                if(!arg || !arg->isMutArg){
                    out.append(", __adhd_arg_");
                    AppendUnsignedDecimal(out, i);
                }
            }
            out.append("]()noexcept{ ");
            if(stmt.usesScratchArena){
                out.append("\r\n");
                m_emitter.emitScratchArenaPrologue(out, indent + 2u, "parallel");
                m_emitter.emitIndent(out, indent + 2u);
            }
            const MStringView parallelCallee = (stmt.expr->lhs && stmt.expr->lhs->kind == ExprKind::Identifier)
                ? stmt.expr->lhs->text
                : MStringView{};
            const MStringView baseParallelCallee = !parallelCallee.empty()
                ? m_emitter.m_symbols.resolveBaseTypeName(parallelCallee)
                : MStringView{};
            const b8 parallelArenaLast = !stmt.expr->isBuiltinCall
                && !stmt.expr->isUserCallableCall
                && !baseParallelCallee.empty()
                && !m_emitter.m_symbols.hasTypeSymbol(baseParallelCallee)
                && SymbolTable::IsArenaBackedContainer(baseParallelCallee)
                && !IsArenaFirstCtorType(baseParallelCallee);
            const b8 parallelArenaFirst = !parallelArenaLast;
            const MStringView parallelArena = stmt.expr->injectClassArena
                ? m_emitter.activeClassArenaExpr()
                : (stmt.expr->injectScratchArena ? CodegenSymbols::s_ScratchArenaVar : MStringView{});
            m_emitter.emitCallTargetExpr(out, stmt.expr->lhs, stmt.expr->isBuiltinCall, stmt.expr->isUserCallableCall, stmt.expr->callTemplateArgs);
            out.push_back('(');
            if(!parallelArena.empty() && parallelArenaFirst){
                out.append(parallelArena.data(), parallelArena.size());
                if(!stmt.expr->arguments.empty())
                    out.append(", ");
            }
            for(usize i = 0u; i < stmt.expr->arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                const Expr* arg = stmt.expr->arguments[i];
                if(arg && arg->isMutArg)
                    m_emitter.emitExpr(out, *arg);
                else{
                    out.append("__adhd_arg_");
                    AppendUnsignedDecimal(out, i);
                }
            }
            if(!parallelArena.empty() && !parallelArenaFirst){
                if(!stmt.expr->arguments.empty())
                    out.append(", ");
                out.append(parallelArena.data(), parallelArena.size());
            }
            out.append("); }, ");
            AppendTaskOptions(out, stmt);
            out.append(");\r\n");
            m_emitter.emitIndent(out, indent);
            out.append("}\r\n");
        }
        else{
            m_emitter.emitIndent(out, indent);
            out.append("__adhd_task_scope.submitDetachedChecked([&]()noexcept{ ");
            if(stmt.usesScratchArena){
                out.append("\r\n");
                m_emitter.emitScratchArenaPrologue(out, indent + 1u, "parallel");
                m_emitter.emitIndent(out, indent + 1u);
            }
            if(stmt.expr)
                m_emitter.emitExpr(out, *stmt.expr);
            out.append("; }, ");
            AppendTaskOptions(out, stmt);
            out.append(");\r\n");
        }
        break;
    }
    default:
        break;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

