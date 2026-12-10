// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "parallel_statement_emitter.h"
#include "constructor_argument_emitter.h"
#include "source_emitter.h"
#include "switch_statement_emitter.h"

#include <core/metascript/adhd/sema/gpu_partition_analyzer.h>
#include <core/metascript/adhd/sema/type_layout_analyzer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SourceEmitter::emitStatementList(MString& out, const Span<const Stmt* const> statements, const u32 indent)const{
    const usize prevLocalDeclCount = m_activeLocalVarDecls.size();
    const Span<const Stmt* const> prevRemaining = m_remainingBlockStatements;
    ParallelStatementEmitter::BlockTaskScopeTracker taskScopeTracker(*this, statements);
    for(usize i = 0u; i < statements.size(); ++i){
        const Stmt* stmt = statements[i];
        if(!stmt)
            continue;
        taskScopeTracker.beforeStatement(out, i, indent);
        const Span<const Stmt* const> remaining(statements.data() + (i + 1u), statements.size() - (i + 1u));
        m_remainingBlockStatements = remaining;
        emitStmt(out, *stmt, indent);
        if(stmt->kind == StmtKind::VarDecl && !stmt->name.empty())
            m_activeLocalVarDecls.push_back(stmt);
        taskScopeTracker.afterStatement(out, *stmt, remaining, indent);
    }
    m_remainingBlockStatements = prevRemaining;
    m_activeLocalVarDecls.resize(prevLocalDeclCount);
}

void SourceEmitter::emitWaveScopeGuardIfNeeded(MString& out, const Span<const Stmt* const> statements, const u32 indent)const{
    if(!m_inGpuCpuWaveCoroutine)
        return;
    if(!GpuPartitionAnalyzer::StatementsContainWaveSync(statements, m_symbols, m_cpuRunnerPipeline))
        return;
    const u32 siteId = ++m_gpuCpuWaveSiteCounter;
    emitIndent(out, indent);
    out.append("::__hidden_gpu_span::CpuWaveScopeGuard __adhd_wg_");
    AppendUnsignedDecimal(out, siteId);
    out.append("(__adhd_wave_key, ");
    AppendUnsignedDecimal(out, siteId);
    out.append("u);\r\n");
}

void SourceEmitter::emitLoopBodyStatements(MString& out, const Span<const Stmt* const> statements, const u32 indent)const{
    const u32 prevSwitchBreakLabel = m_activeSwitchBreakLabelLine;
    m_activeSwitchBreakLabelLine = 0u;
    emitStatementList(out, statements, indent);
    m_activeSwitchBreakLabelLine = prevSwitchBreakLabel;
}

void SourceEmitter::emitWaveLoopBegin(
    MString& out,
    const Stmt& loopStmt,
    const u32 indent,
    u32& outLoopSiteId,
    u32& outLoopIndent,
    const b8 extraInitOne
)const{
    outLoopSiteId = 0u;
    outLoopIndent = indent;
    if(!m_inGpuCpuWaveCoroutine || !GpuPartitionAnalyzer::StmtContainsWaveSync(loopStmt, m_symbols, m_cpuRunnerPipeline))
        return;

    outLoopSiteId = ++m_gpuCpuWaveSiteCounter;
    emitIndent(out, indent);
    out.append("{\r\n");
    ++outLoopIndent;
    emitIndent(out, outLoopIndent);
    out.append("::__hidden_gpu_span::CpuWaveLoopGuard __adhd_wlg_");
    AppendUnsignedDecimal(out, outLoopSiteId);
    out.append("(__adhd_wave_key, ");
    AppendUnsignedDecimal(out, outLoopSiteId);
    out.append(extraInitOne ? "u, 1u);\r\n" : "u);\r\n");
}

void SourceEmitter::emitWaveLoopEnd(MString& out, const b8 wrapWaveLoop, const u32 indent)const{
    if(!wrapWaveLoop)
        return;
    emitIndent(out, indent);
    out.append("}\r\n");
}

void SourceEmitter::emitWaveLoopCondition(
    MString& out,
    const b8 wrapWaveLoop,
    const u32 loopSiteId,
    const Expr* const condExpr,
    const b8 advanceAfterCond
)const{
    if(!wrapWaveLoop){
        if(condExpr)
            emitExpr(out, *condExpr, true);
        return;
    }
    if(advanceAfterCond && condExpr){
        out.push_back('(');
        emitExpr(out, *condExpr, true);
        out.append(") && ");
    }
    out.append("__adhd_wlg_");
    AppendUnsignedDecimal(out, loopSiteId);
    out.append(".advanceAndContinue()");
    if(!advanceAfterCond && condExpr){
        out.append(" && (");
        emitExpr(out, *condExpr, true);
        out.push_back(')');
    }
}

void SourceEmitter::emitStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    if(m_suppressLineDirectivesDepth == 0u && stmt.kind != StmtKind::Block && !(m_inGpuCpuRunner && stmt.isGroupShared))
        m_lineTracker.emitLine(out, stmt.span);

    switch(stmt.kind){
    case StmtKind::Block:{
        emitIndent(out, indent);
        out.append("{\r\n");
        emitStatementList(out, stmt.statements, indent + 1u);
        emitIndent(out, indent);
        out.append("}\r\n");
        break;
    }
    case StmtKind::VarDecl:{
        if(m_inGpuCpuRunner && stmt.isGroupShared)
            break;
        if(tryEmitSimdVarDeclStmt(out, stmt, indent))
            break;
        if(stmt.varType && stmt.varType->isAuto && stmt.varType->refMode != ParamPassingMode::None && stmt.expr){
            emitIndent(out, indent);
            if(stmt.isConst)
                out.append("const ");
            out.append("auto ");
            out.append(stmt.name.data(), stmt.name.size());
            out.append(" = ([&]()").append(lambdaExceptionSpec());
            out.append(stmt.varType->refMode == ParamPassingMode::In ? "{ const auto& __adhd_ref = (" : "{ auto& __adhd_ref = (");
            emitExpr(out, *stmt.expr);
            out.append("); return ::MakeNotNull(::AddressOf(__adhd_ref)); }());\r\n");
            break;
        }
        const TypeRef* rawVarType = (stmt.varType && !stmt.varType->isAuto) ? stmt.varType : stmt.inferredAutoType;
        const TypeRef* effectiveVarType = (!m_activeTemplateParams.empty() && rawVarType)
            ? m_symbols.substituteTypeParams(*rawVarType, m_activeTemplateParams, m_activeTemplateArgs)
            : rawVarType;
        const b8 varUsesScratch = stmt.usesScratchArena
            || (!m_activeTemplateParams.empty() && effectiveVarType && TypeLayoutAnalyzer(m_symbols).requiresMotherArena(*effectiveVarType));
        const MStringView varInjectedArena = (m_activeOwnerClass && !m_activeOwnerClass->assetTypeName.empty() && m_activeOwnerNeedsArena)
            ? MStringView("*this->__adhd_arena")
            : CodegenSymbols::s_ScratchArenaVar;
        emitIndent(out, indent);
        if(stmt.isConst)
            out.append("const ");
        if(m_inGpuCpuRunner && effectiveVarType)
            emitCpuRunnerTypeCpp(out, *effectiveVarType, !stmt.isConst);
        else if(stmt.varType && stmt.varType->isAuto && stmt.usesScratchArena && stmt.inferredAutoType)
            m_typeEmitter.emitTypeCpp(out, *stmt.inferredAutoType);
        else if(stmt.varType)
            m_typeEmitter.emitTypeCpp(out, *stmt.varType);
        else
            out.append("auto");
        out.push_back(' ');
        out.append(stmt.name.data(), stmt.name.size());

        if(stmt.varType && m_symbols.resolveRefMode(stmt.varType) != ParamPassingMode::None && !m_symbols.isMutableGenericBorrowView(stmt.varType) && stmt.expr){
            out.append(" = ::MakeNotNull(::AddressOf(");
            emitExpr(out, *stmt.expr);
            out.append("));\r\n");
        }
        else if(stmt.isCtorInit){
            const MStringView baseVarType = effectiveVarType ? m_symbols.resolveBaseTypeName(effectiveVarType->name) : MStringView{};
            ConstructorArgumentEmitter(*this).emit(
                out,
                baseVarType,
                stmt.arguments,
                varUsesScratch ? varInjectedArena : MStringView{},
                false,
                true
            );
            out.append(";\r\n");
        }
        else if(stmt.expr){
            const MStringView effectiveBaseType = effectiveVarType ? m_symbols.resolveBaseTypeName(effectiveVarType->name) : MStringView{};
            if(varUsesScratch && stmt.expr->kind == ExprKind::StringLiteral && !effectiveBaseType.empty() && SymbolTable::IsArenaBackedContainer(effectiveBaseType)){
                if(stmt.arenaFirstInit || IsArenaFirstCtorType(effectiveBaseType)){
                    out.push_back('(');
                    out.append(varInjectedArena.data(), varInjectedArena.size());
                    out.append(", ");
                    emitExpr(out, *stmt.expr);
                    out.append(");\r\n");
                }
                else{
                    out.push_back('(');
                    emitExpr(out, *stmt.expr);
                    out.append(", ");
                    out.append(varInjectedArena.data(), varInjectedArena.size());
                    out.append(");\r\n");
                }
            }
            else if(
                varUsesScratch
                && effectiveVarType
                && !stmt.expr->wrapInSimdResult
                && !(stmt.expr->kind == ExprKind::Call && (stmt.expr->injectScratchArena || stmt.expr->injectClassArena || stmt.expr->returnsFromThisArena))
            ){
                out.append(" = ::AdhdRebindConstruct<");
                m_typeEmitter.emitTypeCpp(out, *effectiveVarType);
                out.append(">(");
                out.append(varInjectedArena.data(), varInjectedArena.size());
                out.append(", ");
                emitExpr(out, *stmt.expr);
                out.append(");\r\n");
            }
            else{
                out.append(" = ");
                emitExpr(out, *stmt.expr);
                out.append(";\r\n");
            }
        }
        else if(varUsesScratch){
            if(effectiveVarType && TypeLayoutAnalyzer(m_symbols).isFixedArrayNeedingArenaDefaultInit(*effectiveVarType)){
                out.append(" = ::AdhdDefaultConstructInArena<");
                m_typeEmitter.emitTypeCpp(out, *effectiveVarType);
                out.append(">(");
                out.append(varInjectedArena.data(), varInjectedArena.size());
                out.append(");\r\n");
            }
            else{
                out.push_back('(');
                out.append(varInjectedArena.data(), varInjectedArena.size());
                out.append(");\r\n");
            }
        }
        else{
            out.append("{};\r\n");
        }
        if(stmt.isSynthesizedAxisDecl && !stmt.name.empty()){
            emitIndent(out, indent);
            out.append("(void)").append(stmt.name.data(), stmt.name.size()).append(";\r\n");
        }
        break;
    }
    case StmtKind::ExprStmt:{
        if(m_skippedCtorAssignExprs && stmt.expr){
            b8 skip = false;
            for(const Expr* skippedExpr : *m_skippedCtorAssignExprs){
                if(skippedExpr == stmt.expr){
                    skip = true;
                    break;
                }
            }
            if(skip)
                break;
        }
        if(tryEmitSimdAssignStmt(out, stmt, indent))
            break;
        if(ParallelStatementEmitter(*this).tryEmitParallelWaitStmt(out, stmt, indent))
            break;

        emitIndent(out, indent);
        if(stmt.expr)
            emitExpr(out, *stmt.expr);
        out.append(";\r\n");
        break;
    }
    case StmtKind::Return:{
        if(tryEmitSimdReturnStmt(out, stmt, indent))
            break;
        emitIndent(out, indent);
        out.append(m_inGpuCpuCoroutine ? "co_return" : "return");
        if(stmt.expr){
            if(m_activeCallerArenaReturnType && !(stmt.expr->kind == ExprKind::Call && stmt.expr->injectScratchArena)){
                b8 moveLocalReturnValue = false;
                if(stmt.expr->kind == ExprKind::Identifier && !stmt.expr->derefNotNull && !stmt.expr->moveAtLastUse){
                    for(usize i = m_activeLocalVarDecls.size(); i > 0u; --i){
                        const Stmt* localDecl = m_activeLocalVarDecls[i - 1u];
                        if(localDecl && localDecl->name == stmt.expr->text){
                            if(
                                localDecl->kind == StmtKind::VarDecl
                                && !localDecl->isConst
                                && (!localDecl->varType || m_symbols.resolveRefMode(localDecl->varType) == ParamPassingMode::None)
                            ){
                                moveLocalReturnValue = true;
                            }
                            break;
                        }
                    }
                }
                out.append(" ::AdhdRebindConstruct<");
                m_typeEmitter.emitTypeCpp(out, *m_activeCallerArenaReturnType);
                out.append(">(__adhd_caller_arena, ");
                if(moveLocalReturnValue)
                    out.append("::Move(");
                emitExpr(out, *stmt.expr);
                if(moveLocalReturnValue)
                    out.push_back(')');
                out.push_back(')');
            }
            else{
                out.push_back(' ');
                emitExpr(out, *stmt.expr);
            }
        }
        out.append(";\r\n");
        break;
    }
    case StmtKind::Break:{
        emitIndent(out, indent);
        if(m_activeSwitchBreakLabelLine != 0u){
            out.append("goto __adhd_switch_break_");
            AppendUnsignedDecimal(out, m_activeSwitchBreakLabelLine);
            out.append(";\r\n");
        }
        else{
            out.append("break;\r\n");
        }
        break;
    }
    case StmtKind::Continue:{
        emitIndent(out, indent);
        out.append("continue;\r\n");
        break;
    }
    case StmtKind::Discard:{
        break;
    }
    case StmtKind::If:{
        emitIndent(out, indent);
        out.append("if(");
        if(stmt.condition)
            emitExpr(out, *stmt.condition, true);
        out.append("){\r\n");
        emitWaveScopeGuardIfNeeded(out, stmt.statements, indent + 1u);
        emitStatementList(out, stmt.statements, indent + 1u);
        emitIndent(out, indent);
        out.append("}\r\n");
        if(!stmt.elseStatements.empty()){
            emitIndent(out, indent);
            out.append("else{\r\n");
            emitWaveScopeGuardIfNeeded(out, stmt.elseStatements, indent + 1u);
            emitStatementList(out, stmt.elseStatements, indent + 1u);
            emitIndent(out, indent);
            out.append("}\r\n");
        }
        break;
    }
    case StmtKind::Switch:{
        SwitchStatementEmitter(*this).emit(out, stmt, indent);
        break;
    }
    case StmtKind::ForRange:{
        u32 loopSiteId = 0u;
        u32 loopIndent = indent;
        emitWaveLoopBegin(out, stmt, indent, loopSiteId, loopIndent);
        const b8 wrapWaveLoop = loopSiteId != 0u;
        emitIndent(out, loopIndent);
        out.append("for(");
        if(m_inGpuCpuRunner && stmt.varType && GpuPartitionAnalyzer::ContainsGpuHandleField(*stmt.varType, m_symbols, false)){
            out.append(stmt.rangeMode == ParamPassingMode::In ? "const auto& " : "auto& ");
        }
        else{
            if(stmt.rangeMode == ParamPassingMode::In)
                out.append("const ");
            if(stmt.varType)
                m_typeEmitter.emitTypeCpp(out, *stmt.varType);
            else
                out.append("auto");
            out.append("& ");
        }
        out.append(stmt.name.data(), stmt.name.size());
        out.append(" : ");
        if(stmt.expr)
            emitExpr(out, *stmt.expr);
        out.append("){\r\n");
        if(wrapWaveLoop){
            emitIndent(out, loopIndent + 1u);
            out.append("(void)__adhd_wlg_");
            AppendUnsignedDecimal(out, loopSiteId);
            out.append(".advanceAndContinue();\r\n");
        }
        const usize prevForRangeDecls = m_activeLocalVarDecls.size();
        if(!stmt.name.empty())
            m_activeLocalVarDecls.push_back(&stmt);
        ParallelStatementEmitter(*this).emitLoopBodyTaskGuardIfNeeded(out, stmt.statements, loopIndent + 1u);
        emitLoopBodyStatements(out, stmt.statements, loopIndent + 1u);
        m_activeLocalVarDecls.resize(prevForRangeDecls);
        emitIndent(out, loopIndent);
        out.append("}\r\n");
        emitWaveLoopEnd(out, wrapWaveLoop, indent);
        break;
    }
    case StmtKind::ForIndex:{
        u32 loopSiteId = 0u;
        u32 loopIndent = indent;
        emitWaveLoopBegin(out, stmt, indent, loopSiteId, loopIndent);
        const b8 wrapWaveLoop = loopSiteId != 0u;
        emitIndent(out, loopIndent);
        out.append("for(");
        const usize prevForIdxDecls = m_activeLocalVarDecls.size();
        if(stmt.initStmt && stmt.initStmt->varType){
            m_typeEmitter.emitTypeCpp(out, *stmt.initStmt->varType);
            out.push_back(' ');
            out.append(stmt.initStmt->name.data(), stmt.initStmt->name.size());
            out.append(" = ");
            if(stmt.initStmt->expr)
                emitExpr(out, *stmt.initStmt->expr);
            else if(stmt.initStmt->isCtorInit && !stmt.initStmt->arguments.empty() && stmt.initStmt->arguments[0])
                emitExpr(out, *stmt.initStmt->arguments[0]);
            else
                out.append("0");
            if(!stmt.initStmt->name.empty())
                m_activeLocalVarDecls.push_back(&stmt);
        }
        else if(stmt.initStmt && stmt.initStmt->kind == StmtKind::ExprStmt && stmt.initStmt->expr){
            emitExpr(out, *stmt.initStmt->expr);
        }
        out.append("; ");
        emitWaveLoopCondition(out, wrapWaveLoop, loopSiteId, stmt.condition);
        out.append("; ");
        const b8 delayStepAfterBody = wrapWaveLoop && stmt.stepExpr
            && GpuPartitionAnalyzer::ExprContainsWaveSync(*stmt.stepExpr, m_symbols, m_cpuRunnerPipeline);
        if(delayStepAfterBody){
            MString bodyBuf(m_arena);
            ParallelStatementEmitter(*this).emitLoopBodyTaskGuardIfNeeded(bodyBuf, stmt.statements, loopIndent + 1u);
            emitLoopBodyStatements(bodyBuf, stmt.statements, loopIndent + 1u);
            m_activeLocalVarDecls.resize(prevForIdxDecls);
            emitExpr(out, *stmt.stepExpr);
            out.append("){\r\n");
            out.append(bodyBuf.data(), bodyBuf.size());
        }
        else{
            if(stmt.stepExpr)
                emitExpr(out, *stmt.stepExpr);
            out.append("){\r\n");
            ParallelStatementEmitter(*this).emitLoopBodyTaskGuardIfNeeded(out, stmt.statements, loopIndent + 1u);
            emitLoopBodyStatements(out, stmt.statements, loopIndent + 1u);
            m_activeLocalVarDecls.resize(prevForIdxDecls);
        }
        emitIndent(out, loopIndent);
        out.append("}\r\n");
        emitWaveLoopEnd(out, wrapWaveLoop, indent);
        break;
    }
    case StmtKind::While:{
        u32 loopSiteId = 0u;
        u32 loopIndent = indent;
        emitWaveLoopBegin(out, stmt, indent, loopSiteId, loopIndent);
        const b8 wrapWaveLoop = loopSiteId != 0u;
        emitIndent(out, loopIndent);
        out.append("while(");
        emitWaveLoopCondition(out, wrapWaveLoop, loopSiteId, stmt.condition);
        out.append("){\r\n");
        emitLoopBodyStatements(out, stmt.statements, loopIndent + 1u);
        emitIndent(out, loopIndent);
        out.append("}\r\n");
        emitWaveLoopEnd(out, wrapWaveLoop, indent);
        break;
    }
    case StmtKind::DoWhile:{
        u32 loopSiteId = 0u;
        u32 loopIndent = indent;
        emitWaveLoopBegin(out, stmt, indent, loopSiteId, loopIndent, true);
        const b8 wrapWaveLoop = loopSiteId != 0u;
        emitIndent(out, loopIndent);
        out.append("do{\r\n");
        emitLoopBodyStatements(out, stmt.statements, loopIndent + 1u);
        emitIndent(out, loopIndent);
        out.append("}while(");
        emitWaveLoopCondition(out, wrapWaveLoop, loopSiteId, stmt.condition, true);
        out.append(");\r\n");
        emitWaveLoopEnd(out, wrapWaveLoop, indent);
        break;
    }
    case StmtKind::ParallelForRange:
    case StmtKind::ParallelForIndex:
    case StmtKind::ParallelBlock:
    case StmtKind::ParallelCall:{
        ParallelStatementEmitter(*this).emitParallelStmt(out, stmt, indent);
        break;
    }
    case StmtKind::GpuFor:{
        if(stmt.synthesizedGpuKernel && stmt.gpuCommandExpr){
            const u8 dim = stmt.effectiveGpuForDim();
            const auto resolveAxisTypeRef = [&](const u8 axis) -> const TypeRef*{
                if(stmt.gpuForAxisTypes[axis])
                    return stmt.gpuForAxisTypes[axis];
                if(stmt.gpuForInitStmts[axis]){
                    if(stmt.gpuForInitStmts[axis]->varType && !stmt.gpuForInitStmts[axis]->varType->isAuto)
                        return stmt.gpuForInitStmts[axis]->varType;
                    if(stmt.gpuForInitStmts[axis]->inferredAutoType)
                        return stmt.gpuForInitStmts[axis]->inferredAutoType;
                }
                return nullptr;
            };
            const auto isAxisSigned = [&](const TypeRef* const axisType) -> b8{
                if(!axisType)
                    return false;
                const TypeRef* unw = m_symbols.unwrapTypeAlias(axisType);
                const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : axisType->name);
                const BuiltinScalarTypeInfo* info = BuiltinTypeSemantics::FindBuiltinScalarType(baseName);
                return info && info->isSigned;
            };
            const auto appendAxisCppType = [&](const TypeRef* const axisType){
                if(axisType)
                    m_typeEmitter.emitTypeCpp(out, *axisType);
                else
                    out.append("::u32");
            };
            const auto isCmdAdaptedKind = [](const u8 adaptKind)noexcept -> b8{
                return adaptKind == GpuForArgAdaptKind::OwnedDualSpanRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualSpanWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualRawRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualRawWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualTextureRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualTextureWrite
                    || adaptKind == GpuForArgAdaptKind::AutoStageSpan
                    || adaptKind == GpuForArgAdaptKind::AutoStageWriteBackSpan
                    || adaptKind == GpuForArgAdaptKind::WriteBackScalar;
            };
            const auto isWriteBackKind = [](const u8 adaptKind)noexcept -> b8{
                return adaptKind == GpuForArgAdaptKind::AutoStageWriteBackSpan
                    || adaptKind == GpuForArgAdaptKind::WriteBackScalar;
            };
            const auto isOwnedDualKind = [](const u8 adaptKind)noexcept -> b8{
                return adaptKind == GpuForArgAdaptKind::OwnedDualSpanRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualSpanWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualRawRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualRawWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualTextureRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualTextureWrite;
            };
            const auto isOwnedDualWriteKind = [](const u8 adaptKind)noexcept -> b8{
                return adaptKind == GpuForArgAdaptKind::OwnedDualSpanWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualRawWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualTextureWrite;
            };
            const auto ownedDualGraphSuffix = [](const u8 adaptKind)noexcept -> MStringView{
                switch(adaptKind){
                case GpuForArgAdaptKind::OwnedDualSpanRead:
                case GpuForArgAdaptKind::OwnedDualSpanWrite:    return ").gpuSpan()";
                case GpuForArgAdaptKind::OwnedDualRawRead:      return ").readOnlyGpuRaw()";
                case GpuForArgAdaptKind::OwnedDualRawWrite:     return ").gpuRaw()";
                case GpuForArgAdaptKind::OwnedDualTextureRead:  return ").gpuSrv()";
                case GpuForArgAdaptKind::OwnedDualTextureWrite: return ").gpuUav()";
                default:                                        return {};
                }
            };
            const auto resolveSpanElemType = [&](const usize ai) -> const TypeRef*{
                if(!stmt.synthesizedGpuKernel || ai >= stmt.synthesizedGpuKernel->params.size())
                    return nullptr;
                const TypeRef* kpType = stmt.synthesizedGpuKernel->params[ai].type;
                const TypeRef* kpUnw = kpType ? m_symbols.unwrapTypeAlias(kpType) : nullptr;
                if(kpUnw && kpUnw->templateArgs.size() == 1u)
                    return kpUnw->templateArgs[0].type;
                return nullptr;
            };

            Array<const TypeRef*, 3u> axisTypeRefs{};
            Array<b8, 3u> axisSigned{};
            b8 anyCustomBounds = false;
            b8 anyAxisSigned = false;
            for(u8 axis = 0u; axis < dim; ++axis){
                axisTypeRefs[axis] = resolveAxisTypeRef(axis);
                axisSigned[axis] = isAxisSigned(axisTypeRefs[axis]);
                if(axisSigned[axis])
                    anyAxisSigned = true;
                const b8 hasStart = stmt.gpuForNeedsStartParam[axis] && stmt.gpuForStarts[axis] != nullptr;
                const b8 hasStep = stmt.gpuForNeedsStepParam[axis] && stmt.gpuForSteps[axis] != nullptr;
                if(hasStart || hasStep || stmt.gpuForInclusiveBound[axis])
                    anyCustomBounds = true;
            }
            b8 hasAnyCmdAdaptedArg = false;
            for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                    ? stmt.gpuForArgAdaptKind[ai]
                    : GpuForArgAdaptKind::None;
                if(isCmdAdaptedKind(adaptKind)){
                    hasAnyCmdAdaptedArg = true;
                    break;
                }
            }
            const b8 hasVariantDispatch = (stmt.gpuShaderVariantExpr != nullptr) || !stmt.shaderDefines.empty();
            const b8 needsBlock = anyCustomBounds || stmt.hasGpuCpuThreshold || anyAxisSigned || hasAnyCmdAdaptedArg || stmt.gpuForUsesGraphPass || hasVariantDispatch;

            const auto emitVariantArg = [&](){
                out.append("::StringView(");
                if(stmt.gpuShaderVariantExpr){
                    emitExpr(out, *stmt.gpuShaderVariantExpr);
                }
                else{
                    MVector<const ShaderDefineAxis*> sorted(m_arena);
                    sorted.reserve(stmt.shaderDefines.size());
                    for(const ShaderDefineAxis& ax : stmt.shaderDefines){
                        if(!ax.values.empty())
                            sorted.push_back(&ax);
                    }
                    for(usize k = 1u; k < sorted.size(); ++k){
                        const ShaderDefineAxis* key = sorted[k];
                        usize j = k;
                        while(j > 0u && sorted[j - 1u]->name > key->name){
                            sorted[j] = sorted[j - 1u];
                            --j;
                        }
                        sorted[j] = key;
                    }
                    out.push_back('"');
                    for(usize ai = 0u; ai < sorted.size(); ++ai){
                        if(ai > 0u)
                            out.push_back(';');
                        const ShaderDefineAxis* ax = sorted[ai];
                        out.append(ax->name.data(), ax->name.size());
                        out.push_back('=');
                        out.append(ax->values[0].data(), ax->values[0].size());
                    }
                    out.push_back('"');
                }
                out.push_back(')');
            };

            auto emitGpuForArg = [&](const usize ai, const b8 useCpuView, const MStringView cmdVarName, const b8 useBoundVar) -> void{
                const Expr* arg = stmt.arguments[ai];
                if(!arg)
                    return;
                const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                    ? stmt.gpuForArgAdaptKind[ai]
                    : GpuForArgAdaptKind::None;
                if(useBoundVar && !useCpuView){
                    if(stmt.gpuForUsesGraphPass && isOwnedDualKind(adaptKind)){
                        out.append("(__adhd_gf_dual_");
                        AppendUnsignedDecimal(out, static_cast<u32>(ai));
                        const MStringView suf = ownedDualGraphSuffix(adaptKind);
                        out.append(suf.data(), suf.size());
                        return;
                    }
                    if(isWriteBackKind(adaptKind)){
                        out.append("__adhd_gf_wb_");
                        AppendUnsignedDecimal(out, static_cast<u32>(ai));
                        out.append(".span");
                        return;
                    }
                    if(isCmdAdaptedKind(adaptKind)){
                        out.append("__adhd_gf_arg_");
                        AppendUnsignedDecimal(out, static_cast<u32>(ai));
                        return;
                    }
                }
                switch(adaptKind){
                case GpuForArgAdaptKind::BareThisValue:
                    out.append("(*this)");
                    return;
                case GpuForArgAdaptKind::DualSpan:
                case GpuForArgAdaptKind::DualBuffer:
                case GpuForArgAdaptKind::DualTextureCube:
                case GpuForArgAdaptKind::DualAccelStruct:
                    out.push_back('(');
                    emitExpr(out, *arg);
                    out.append(useCpuView ? ").cpu" : ").gpu");
                    return;
                case GpuForArgAdaptKind::DualRawRead:
                    out.push_back('(');
                    emitExpr(out, *arg);
                    out.append(useCpuView ? ").readOnlyCpu()" : ").readOnlyGpu()");
                    return;
                case GpuForArgAdaptKind::DualRawWrite:
                    out.push_back('(');
                    emitExpr(out, *arg);
                    out.append(useCpuView ? ").cpu" : ").gpu");
                    return;
                case GpuForArgAdaptKind::OwnedDualSpanRead:
                case GpuForArgAdaptKind::OwnedDualRawRead:
                case GpuForArgAdaptKind::OwnedDualTextureRead:
                    out.push_back('(');
                    emitExpr(out, *arg);
                    if(useCpuView){
                        out.append(").acquireCpuRead()");
                    }
                    else{
                        out.append(").acquireGpuRead(");
                        out.append(cmdVarName.data(), cmdVarName.size());
                        out.push_back(')');
                    }
                    return;
                case GpuForArgAdaptKind::OwnedDualSpanWrite:
                case GpuForArgAdaptKind::OwnedDualRawWrite:
                case GpuForArgAdaptKind::OwnedDualTextureWrite:
                    out.push_back('(');
                    emitExpr(out, *arg);
                    if(useCpuView){
                        out.append(").acquireCpuWrite(false)");
                    }
                    else{
                        out.append(").acquireGpuWrite(");
                        out.append(cmdVarName.data(), cmdVarName.size());
                        out.append(", false)");
                    }
                    return;
                case GpuForArgAdaptKind::AutoStageSpan:{
                    if(const TypeRef* elemType = resolveSpanElemType(ai)){
                        out.append("([");
                        if(!useCpuView)
                            out.append("&").append(cmdVarName);
                        out.append("](const auto& __adhd_c)").append(lambdaExceptionSpec()).append("{ return ");
                        if(!useCpuView){
                            out.append(cmdVarName.data(), cmdVarName.size());
                            out.append(!m_activeTemplateParams.empty() ? ".template uploadReadOnlySpan<" : ".uploadReadOnlySpan<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(");
                        }
                        out.append("::Span<const ");
                        m_typeEmitter.emitTypeCpp(out, *elemType);
                        out.append(">(__adhd_c.data(), __adhd_c.size())");
                        if(!useCpuView)
                            out.push_back(')');
                        out.append("; }(");
                        emitExpr(out, *arg);
                        out.append("))");
                        return;
                    }
                    emitExpr(out, *arg);
                    return;
                }
                case GpuForArgAdaptKind::AutoStageWriteBackSpan:{
                    if(const TypeRef* elemType = resolveSpanElemType(ai)){
                        if(useCpuView){
                            out.append("([](auto& __adhd_c)").append(lambdaExceptionSpec()).append("{ return ::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(__adhd_c.data(), __adhd_c.size()); }(");
                            emitExpr(out, *arg);
                            out.append("))");
                        }
                        else{
                            out.append("([&").append(cmdVarName).append("](auto& __adhd_c)").append(lambdaExceptionSpec()).append("{ return ");
                            out.append(cmdVarName.data(), cmdVarName.size());
                            out.append(!m_activeTemplateParams.empty() ? ".template stageWriteBackSpan<" : ".stageWriteBackSpan<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(__adhd_c.data(), __adhd_c.size())); }(");
                            emitExpr(out, *arg);
                            out.append("))");
                        }
                        return;
                    }
                    emitExpr(out, *arg);
                    return;
                }
                case GpuForArgAdaptKind::WriteBackScalar:{
                    if(const TypeRef* elemType = resolveSpanElemType(ai)){
                        if(useCpuView){
                            out.append("::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(&(");
                            emitExpr(out, *arg);
                            out.append("), 1u)");
                        }
                        else{
                            out.append(cmdVarName.data(), cmdVarName.size());
                            out.append(!m_activeTemplateParams.empty() ? ".template stageWriteBackSpan<" : ".stageWriteBackSpan<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(&(");
                            emitExpr(out, *arg);
                            out.append("), 1u))");
                        }
                        return;
                    }
                    emitExpr(out, *arg);
                    return;
                }
                default:
                    emitExpr(out, *arg);
                    return;
                }
            };

            if(!needsBlock){
                emitIndent(out, indent);
                out.append(stmt.synthesizedGpuKernel->name.data(), stmt.synthesizedGpuKernel->name.size());
                out.append("GpuKernel::Dispatch(");
                emitExpr(out, *stmt.gpuCommandExpr);
                for(u8 axis = 0u; axis < dim; ++axis){
                    const Expr* cnt = stmt.gpuForCounts[axis];
                    out.append(", static_cast<::u32>(");
                    if(cnt)
                        emitExpr(out, *cnt);
                    else
                        out.append("0u");
                    out.push_back(')');
                }
                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                    out.append(", ");
                    emitGpuForArg(ai, false, {}, false);
                }
                out.append(");\r\n");
                break;
            }

            emitIndent(out, indent);
            out.append("{\r\n");
            for(u8 axis = 0u; axis < dim; ++axis){
                const b8 hasStart = stmt.gpuForNeedsStartParam[axis] && stmt.gpuForStarts[axis] != nullptr;
                const b8 hasStep = stmt.gpuForNeedsStepParam[axis] && stmt.gpuForSteps[axis] != nullptr;
                const b8 isSigned = axisSigned[axis];
                const MStringView calcType = isSigned ? MStringView("::i64") : MStringView("::u64");
                const MStringView calcZero = isSigned ? MStringView("0ll") : MStringView("0ull");
                if(hasStart){
                    emitIndent(out, indent + 1u);
                    out.append("const ");
                    appendAxisCppType(axisTypeRefs[axis]);
                    out.append(" __adhd_gf_start_");
                    AppendUnsignedDecimal(out, axis);
                    out.append(" = static_cast<");
                    appendAxisCppType(axisTypeRefs[axis]);
                    out.append(">(");
                    emitExpr(out, *stmt.gpuForStarts[axis]);
                    out.append(");\r\n");
                }
                if(hasStep){
                    emitIndent(out, indent + 1u);
                    out.append("const ");
                    appendAxisCppType(axisTypeRefs[axis]);
                    out.append(" __adhd_gf_step_");
                    AppendUnsignedDecimal(out, axis);
                    out.append(" = static_cast<");
                    appendAxisCppType(axisTypeRefs[axis]);
                    out.append(">(");
                    emitExpr(out, *stmt.gpuForSteps[axis]);
                    out.append(");\r\n");
                }
                emitIndent(out, indent + 1u);
                out.append("const ").append(calcType).append(" __adhd_gf_end_");
                AppendUnsignedDecimal(out, axis);
                out.append(" = static_cast<").append(calcType).append(">(");
                if(stmt.gpuForCounts[axis])
                    emitExpr(out, *stmt.gpuForCounts[axis]);
                else
                    out.append(calcZero.data(), calcZero.size());
                out.append(");\r\n");

                const b8 isInclusive = stmt.gpuForInclusiveBound[axis];
                const auto appendStartCalcExpr = [&](){
                    if(hasStart){
                        out.append("static_cast<").append(calcType).append(">(__adhd_gf_start_");
                        AppendUnsignedDecimal(out, axis);
                        out.push_back(')');
                    }
                    else{
                        out.append(calcZero.data(), calcZero.size());
                    }
                };
                emitIndent(out, indent + 1u);
                out.append("const ::u64 __adhd_gf_trips_");
                AppendUnsignedDecimal(out, axis);
                out.append(" = (");
                if(hasStep){
                    out.append("static_cast<").append(calcType).append(">(__adhd_gf_step_");
                    AppendUnsignedDecimal(out, axis);
                    out.append(") <= ").append(calcZero).append(" || ");
                }
                out.append("__adhd_gf_end_");
                AppendUnsignedDecimal(out, axis);
                out.append(isInclusive ? " < " : " <= ");
                appendStartCalcExpr();
                out.append(") ? 0ull : ");
                if(!hasStep){
                    if(isInclusive){
                        out.append("((static_cast<::u64>(__adhd_gf_end_");
                        AppendUnsignedDecimal(out, axis);
                        out.append(") - static_cast<::u64>(");
                        appendStartCalcExpr();
                        out.append(")) + 1ull);\r\n");
                    }
                    else{
                        out.append("(static_cast<::u64>(__adhd_gf_end_");
                        AppendUnsignedDecimal(out, axis);
                        out.append(") - static_cast<::u64>(");
                        appendStartCalcExpr();
                        out.append("));\r\n");
                    }
                }
                else{
                    out.append("((((static_cast<::u64>(__adhd_gf_end_");
                    AppendUnsignedDecimal(out, axis);
                    out.append(") - static_cast<::u64>(");
                    appendStartCalcExpr();
                    out.append("))");
                    if(!isInclusive)
                        out.append(" - 1ull");
                    out.append(") / static_cast<::u64>(__adhd_gf_step_");
                    AppendUnsignedDecimal(out, axis);
                    out.append(")) + 1ull);\r\n");
                }
                emitIndent(out, indent + 1u);
                out.append("const ::u32 __adhd_gf_cnt_");
                AppendUnsignedDecimal(out, axis);
                out.append(" = (__adhd_gf_trips_");
                AppendUnsignedDecimal(out, axis);
                out.append(" > 0xffffffffull) ? 0xffffffffu : static_cast<::u32>(__adhd_gf_trips_");
                AppendUnsignedDecimal(out, axis);
                out.append(");\r\n");
            }

            auto emitGpuForTrailingArgs = [&](const b8 useCpuView, const MStringView cmdVarName, const b8 useBoundVar) -> void{
                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                    out.append(", ");
                    emitGpuForArg(ai, useCpuView, cmdVarName, useBoundVar);
                }
                for(u8 axis = 0u; axis < dim; ++axis){
                    if(stmt.gpuForNeedsStartParam[axis] && stmt.gpuForStarts[axis] != nullptr){
                        out.append(", __adhd_gf_start_");
                        AppendUnsignedDecimal(out, axis);
                    }
                    if(stmt.gpuForNeedsStepParam[axis] && stmt.gpuForSteps[axis] != nullptr){
                        out.append(", __adhd_gf_step_");
                        AppendUnsignedDecimal(out, axis);
                    }
                }
            };
            auto emitAxisCountArgs = [&](const b8 leadingComma) -> void{
                for(u8 axis = 0u; axis < dim; ++axis){
                    if(leadingComma || axis > 0u)
                        out.append(", ");
                    out.append("__adhd_gf_cnt_");
                    AppendUnsignedDecimal(out, axis);
                }
            };
            auto emitGpuDispatch = [&](const u32 callIndent) -> void{
                const auto emitDispatchFnName = [&](){
                    out.append(stmt.synthesizedGpuKernel->name.data(), stmt.synthesizedGpuKernel->name.size());
                    if(stmt.gpuForUsesGraphPass)
                        out.append(hasVariantDispatch ? "GpuKernel::GraphDispatchVariant(" : "GpuKernel::GraphDispatch(");
                    else
                        out.append(hasVariantDispatch ? "GpuKernel::DispatchVariant(" : "GpuKernel::Dispatch(");
                };

                if(stmt.gpuForUsesGraphPass || hasAnyCmdAdaptedArg){
                    emitIndent(out, callIndent);
                    out.append("{\r\n");
                    emitIndent(out, callIndent + 1u);
                    out.append("auto& __adhd_gf_cmd = (");
                    emitExpr(out, *stmt.gpuCommandExpr);
                    out.append(");\r\n");
                    for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                        const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                            ? stmt.gpuForArgAdaptKind[ai]
                            : GpuForArgAdaptKind::None;
                        if(stmt.gpuForUsesGraphPass && isOwnedDualKind(adaptKind) && stmt.arguments[ai]){
                            emitIndent(out, callIndent + 1u);
                            out.append("auto& __adhd_gf_dual_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append(" = (");
                            emitExpr(out, *stmt.arguments[ai]);
                            out.append("); __adhd_gf_cmd.addBeforeLaunchHook([__adhd_gf_p_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append(" = &__adhd_gf_dual_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append("](auto& __adhd_cmd)").append(lambdaExceptionSpec()).append("{ (void)__adhd_gf_p_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            if(isOwnedDualWriteKind(adaptKind)){
                                out.append("->acquireGpuWrite(__adhd_cmd, false); }); __adhd_gf_cmd.addAcceptedHook([__adhd_gf_p_");
                                AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                out.append(" = &__adhd_gf_dual_");
                                AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                out.append("](const auto& __adhd_tok)").append(lambdaExceptionSpec()).append("{ __adhd_gf_p_");
                                AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                out.append("->attachGpuWriteToken(__adhd_tok); });\r\n");
                            }
                            else{
                                out.append("->acquireGpuRead(__adhd_cmd); });\r\n");
                            }
                        }
                        else if(isWriteBackKind(adaptKind)){
                            emitIndent(out, callIndent + 1u);
                            out.append("auto __adhd_gf_wb_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append(" = ");
                            emitGpuForArg(ai, false, "__adhd_gf_cmd", false);
                            if(stmt.gpuForUsesGraphPass){
                                out.append("; __adhd_gf_cmd.commitWriteBackSpan(__adhd_gf_wb_");
                                AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                out.append(");\r\n");
                            }
                            else{
                                out.append(";\r\n");
                            }
                        }
                        else if(isCmdAdaptedKind(adaptKind)){
                            emitIndent(out, callIndent + 1u);
                            out.append("decltype(auto) __adhd_gf_arg_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append(" = ");
                            emitGpuForArg(ai, false, "__adhd_gf_cmd", false);
                            out.append(";\r\n");
                        }
                    }
                    emitIndent(out, callIndent + 1u);
                    if(stmt.gpuForUsesGraphPass)
                        out.append("(void)");
                    emitDispatchFnName();
                    out.append("__adhd_gf_cmd");
                    if(hasVariantDispatch){
                        out.append(", ");
                        emitVariantArg();
                    }
                    emitAxisCountArgs(true);
                    emitGpuForTrailingArgs(false, "__adhd_gf_cmd", true);
                    out.append(");\r\n");
                    if(!stmt.gpuForUsesGraphPass){
                        for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                            const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                                ? stmt.gpuForArgAdaptKind[ai]
                                : GpuForArgAdaptKind::None;
                            if(isWriteBackKind(adaptKind)){
                                emitIndent(out, callIndent + 1u);
                                out.append("__adhd_gf_cmd.commitWriteBackSpan(__adhd_gf_wb_");
                                AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                out.append(");\r\n");
                            }
                        }
                    }
                    emitIndent(out, callIndent);
                    out.append("}\r\n");
                }
                else{
                    emitIndent(out, callIndent);
                    emitDispatchFnName();
                    emitExpr(out, *stmt.gpuCommandExpr);
                    if(hasVariantDispatch){
                        out.append(", ");
                        emitVariantArg();
                    }
                    emitAxisCountArgs(true);
                    emitGpuForTrailingArgs(false, {}, false);
                    out.append(");\r\n");
                }
            };

            if(stmt.hasGpuCpuThreshold && stmt.gpuCpuThresholdExpr){
                emitIndent(out, indent + 1u);
                out.append("const ::u64 __adhd_gf_total = ");
                for(u8 axis = 0u; axis < dim; ++axis){
                    if(axis > 0u)
                        out.append(" * ");
                    out.append("static_cast<::u64>(__adhd_gf_cnt_");
                    AppendUnsignedDecimal(out, axis);
                    out.push_back(')');
                }
                out.append(";\r\n");

                emitIndent(out, indent + 1u);
                out.append("if(__adhd_gf_total < static_cast<::u64>(");
                emitExpr(out, *stmt.gpuCpuThresholdExpr);
                out.append(")){\r\n");
                emitIndent(out, indent + 2u);
                out.append(stmt.synthesizedGpuKernel->name.data(), stmt.synthesizedGpuKernel->name.size());
                if(stmt.gpuCpuThresholdParallel){
                    out.append("GpuKernel::RunCpuWith(");
                    emitParallelForIndexLambda(out);
                    emitAxisCountArgs(true);
                }
                else{
                    out.append("GpuKernel::RunCpu(");
                    emitAxisCountArgs(false);
                }
                emitGpuForTrailingArgs(true, {}, false);
                out.append(");\r\n");
                emitIndent(out, indent + 1u);
                out.append("}\r\n");
                emitIndent(out, indent + 1u);
                out.append("else{\r\n");
                emitGpuDispatch(indent + 2u);
                emitIndent(out, indent + 1u);
                out.append("}\r\n");
            }
            else{
                emitGpuDispatch(indent + 1u);
            }

            emitIndent(out, indent);
            out.append("}\r\n");
        }
        break;
    }
    case StmtKind::Diagnostic:{
        emitIndent(out, indent);
        MStringView macroPrefix;
        if(const DiagnosticKindInfo* diagInfo = KeywordSemantics::FindDiagnosticKindInfo(stmt.diagnosticKind)){
            if(stmt.arguments.size() > 1u)
                macroPrefix = stmt.isEssential ? diagInfo->essentialMsgMacroPrefix : diagInfo->defaultMsgMacroPrefix;
            else
                macroPrefix = stmt.isEssential ? diagInfo->essentialMacroPrefix : diagInfo->defaultMacroPrefix;
        }
        out.append(macroPrefix.data(), macroPrefix.size());
        {
            const SuppressLineDirectivesScope suppressLines(*this);
            for(usize i = 0u; i < stmt.arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(stmt.arguments[i])
                    emitExpr(out, *stmt.arguments[i]);
            }
        }
        out.append(");\r\n");
        break;
    }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

