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
    out.append("::GpuSpanDetail::CpuWaveScopeGuard __adhd_wg_");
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
    out.append("::GpuSpanDetail::CpuWaveLoopGuard __adhd_wlg_");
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
        if(m_inGpuCpuRunner && effectiveVarType){
            const TypeRef* variable = m_symbols.unwrapTypeAlias(effectiveVarType);
            const GpuHandleKind::Enum kind = BuiltinTypeSemantics::ClassifyGpuHandleType(m_symbols.resolveBaseTypeName(variable->name));
            if((stmt.expr || stmt.isCtorInit) && (kind == GpuHandleKind::Span || kind == GpuHandleKind::Buffer)
                && !variable->templateArgs.empty() && variable->templateArgs[0].type
                && GpuPartitionAnalyzer::ContainsGpuHandleField(*variable->templateArgs[0].type, m_symbols, false))
                out.append("auto");
            else
                emitCpuRunnerTypeCpp(out, *effectiveVarType, !stmt.isConst);
        }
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
            if(m_inGpuCpuRunner && effectiveVarType && BuiltinTypeSemantics::ClassifyGpuHandleType(baseVarType) != GpuHandleKind::None){
                out.append(" = ");
                emitCpuHandleConstructorExpr(out, *effectiveVarType, Span<const Expr* const>(stmt.arguments.data(), stmt.arguments.size()), stmt.isConst);
                out.append(";\r\n");
            }
            else{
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
        }
        else if(stmt.expr){
            const MStringView effectiveBaseType = effectiveVarType ? m_symbols.resolveBaseTypeName(effectiveVarType->name) : MStringView{};
            const b8 prevConstInit = m_inCpuConstHandleInit;
            m_inCpuConstHandleInit = stmt.isConst;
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
            m_inCpuConstHandleInit = prevConstInit;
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
            const auto appendAxisCppType = [&](const TypeRef* const axisType){
                if(axisType)
                    m_typeEmitter.emitTypeCpp(out, *axisType);
                else
                    out.append("::u32");
            };
            const auto isDualResource = [](const u8 adaptKind)noexcept -> b8{
                return adaptKind == GpuForArgAdaptKind::DualSpan
                    || adaptKind == GpuForArgAdaptKind::DualBuffer
                    || adaptKind == GpuForArgAdaptKind::DualTextureCube
                    || adaptKind == GpuForArgAdaptKind::DualAccelStruct
                    || adaptKind == GpuForArgAdaptKind::DualRawRead
                    || adaptKind == GpuForArgAdaptKind::DualRawWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualSpanRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualSpanWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualRawRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualRawWrite
                    || adaptKind == GpuForArgAdaptKind::OwnedDualTextureRead
                    || adaptKind == GpuForArgAdaptKind::OwnedDualTextureWrite;
            };
            const auto isCmdAdaptedKind = [&](const u8 adaptKind)noexcept -> b8{
                return isDualResource(adaptKind)
                    || adaptKind == GpuForArgAdaptKind::AutoStageSpan
                    || adaptKind == GpuForArgAdaptKind::AutoStageWriteBackSpan
                    || adaptKind == GpuForArgAdaptKind::WriteBackScalar
                    || adaptKind == GpuForArgAdaptKind::WriteBackBool
                    || adaptKind == GpuForArgAdaptKind::WriteBackVector;
            };
            const auto isWriteBackKind = [](const u8 adaptKind)noexcept -> b8{
                return adaptKind == GpuForArgAdaptKind::AutoStageWriteBackSpan
                    || adaptKind == GpuForArgAdaptKind::WriteBackScalar
                    || adaptKind == GpuForArgAdaptKind::WriteBackBool
                    || adaptKind == GpuForArgAdaptKind::WriteBackVector;
            };
            const auto argWriteOnlyKind = [&](const usize ai)noexcept -> u8{
                return ai < stmt.gpuForArgWriteOnly.size()
                    ? stmt.gpuForArgWriteOnly[ai]
                    : static_cast<u8>(GpuForWriteOnlyKind::None);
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
            const auto findActiveGpuForDep = [&](const MStringView depName)noexcept -> const Stmt*{
                for(usize si = m_activeScopeGpuForTasks.size(); si > 0u; --si){
                    const Stmt* s = m_activeScopeGpuForTasks[si - 1u];
                    if(s && s->name == depName)
                        return s;
                }
                return nullptr;
            };

            const b8 indirectAdapt = stmt.gpuForIsIndirect && isDualIndirectBuffer(stmt.gpuForIndirectBuf);

            Array<const TypeRef*, 3u> axisTypeRefs{};
            for(u8 axis = 0u; axis < dim; ++axis)
                axisTypeRefs[axis] = resolveAxisTypeRef(axis);
            b8 hasAnyWriteBackArg = false;
            b8 hasDualArgs = false;
            for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                    ? stmt.gpuForArgAdaptKind[ai]
                    : GpuForArgAdaptKind::None;
                if(isWriteBackKind(adaptKind))
                    hasAnyWriteBackArg = true;
                if(isDualResource(adaptKind))
                    hasDualArgs = true;
            }
            const b8 hasVariantDispatch = (stmt.gpuShaderVariantExpr != nullptr) || !stmt.shaderDefines.empty();

            const auto boundScopeIt = m_gpuForBoundScopeVars.find(&stmt);
            const MStringView preboundScopeVar = (boundScopeIt != m_gpuForBoundScopeVars.end())
                ? MStringView(boundScopeIt->second.data(), boundScopeIt->second.size())
                : MStringView{};
            const auto emitGpuCmdTarget = [&](){
                if(!preboundScopeVar.empty())
                    out.append(preboundScopeVar.data(), preboundScopeVar.size());
                else if(stmt.gpuCommandExpr)
                    emitExpr(out, *stmt.gpuCommandExpr);
            };

            if(!stmt.name.empty() && stmt.gpuForUsesGraphPass){
                emitIndent(out, indent);
                out.append("::NWB::Core::GpuTaskId __adhd_gpu_task_");
                out.append(stmt.name.data(), stmt.name.size());
                out.append("{};\r\n");
            }
            if(!stmt.name.empty() && stmt.gpuForHasCpuConsumer){
                emitIndent(out, indent);
                out.append("::NWB::Core::CpuTaskHandle __adhd_task_");
                out.append(stmt.name.data(), stmt.name.size());
                out.append("{};\r\n");
            }

            const b8 explicitThreshold = stmt.hasGpuCpuThreshold && stmt.gpuCpuThresholdExpr != nullptr;
            const b8 dependentKernel = !stmt.synthesizedGpuKernel->templateParams.empty();
            b8 hasGraphPredecessor = false;
            b8 hasCpuPredecessor = false;
            for(const MStringView name : stmt.parallelDependencies){
                const Stmt* parent = findActiveGpuForDep(name);
                if(parent && parent->gpuForUsesGraphPass)
                    hasGraphPredecessor = true;
                else
                    hasCpuPredecessor = true;
            }
            const b8 automatic = !(stmt.gpuForUsesGraphPass && hasGraphPredecessor)
                && (explicitThreshold || (stmt.gpuForCpuAccessible
                    && (dependentKernel || GpuPartitionAnalyzer::SupportsCpuKernelRun(*stmt.synthesizedGpuKernel, m_symbols))));
            const b8 useBoundRawArgs = automatic || stmt.gpuLaunchOverlapChecks || hasDualArgs;
            const auto emitArgExprOrRange = [&](const usize ai, const Expr& arg){
                if(stmt.gpuForIsRange && !stmt.gpuForRangeArgMerged && ai + 1u == stmt.arguments.size()){
                    out.append("__adhd_gf_range");
                }
                else if(useBoundRawArgs){
                    out.append("__adhd_gf_raw_");
                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                }
                else{
                    emitExpr(out, arg);
                }
            };

            const auto emitDefaultVariant = [&](){
                out.append("::StringView(");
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
                out.push_back(')');
            };

            const auto resolveArgVecBaseName = [&](const Expr* const a)noexcept -> MStringView{
                if(!a)
                    return {};
                if(!a->resolvedSimdType.empty())
                    return a->resolvedSimdType;
                if(!a->resolvedUnalignedType.empty())
                    return a->resolvedUnalignedType;
                if(a->cachedTypeRef){
                    const TypeRef* aUnw = m_symbols.unwrapTypeAlias(a->cachedTypeRef);
                    return m_symbols.resolveBaseTypeName(aUnw ? aUnw->name : a->cachedTypeRef->name);
                }
                return {};
            };

            auto emitGpuForArg = [&](const usize ai, const b8 useCpuView, const MStringView cmdVarName, const b8 useBoundVar) -> void{
                const Expr* arg = stmt.arguments[ai];
                if(!arg)
                    return;
                const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                    ? stmt.gpuForArgAdaptKind[ai]
                    : GpuForArgAdaptKind::None;
                const u8 writeOnlyKind = argWriteOnlyKind(ai);
                if(useBoundVar && !useCpuView){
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
                const b8 isView = adaptKind == GpuForArgAdaptKind::DualSpan || adaptKind == GpuForArgAdaptKind::DualBuffer;
                const u8 accessKind = isView
                    ? (arg->isMutArg ? GpuForArgAdaptKind::OwnedDualSpanWrite : GpuForArgAdaptKind::OwnedDualSpanRead)
                    : adaptKind;
                switch(accessKind){
                case GpuForArgAdaptKind::BareThisValue:
                    out.append("(*this)");
                    return;
                case GpuForArgAdaptKind::DualTextureCube:
                case GpuForArgAdaptKind::DualAccelStruct:
                    out.push_back('(');
                    emitArgExprOrRange(ai, *arg);
                    out.append(useCpuView ? ").cpu" : ").gpu");
                    return;
                case GpuForArgAdaptKind::DualRawRead:
                case GpuForArgAdaptKind::OwnedDualSpanRead:
                case GpuForArgAdaptKind::OwnedDualRawRead:
                case GpuForArgAdaptKind::OwnedDualTextureRead:
                    out.push_back('(');
                    emitArgExprOrRange(ai, *arg);
                    if(useCpuView){
                        out.append(").acquireCpuRead()");
                    }
                    else{
                        out.append(stmt.gpuForUsesGraphPass ? ").prepareGraphRead(" : ").acquireGpuRead(");
                        out.append(cmdVarName.data(), cmdVarName.size());
                        out.push_back(')');
                    }
                    return;
                case GpuForArgAdaptKind::DualRawWrite:
                case GpuForArgAdaptKind::OwnedDualSpanWrite:
                case GpuForArgAdaptKind::OwnedDualRawWrite:
                case GpuForArgAdaptKind::OwnedDualTextureWrite:{
                    const b8 isSpanWrite = (accessKind == GpuForArgAdaptKind::OwnedDualSpanWrite);
                    if(isSpanWrite && writeOnlyKind == GpuForWriteOnlyKind::CheckExtent1D){
                        out.push_back('[');
                        if(useCpuView)
                            out.append("__adhd_gf_cnt_0");
                        else
                            out.append("&").append(cmdVarName).append(", __adhd_gf_cnt_0");
                        out.append("](auto& __adhd_d)").append(lambdaExceptionSpec()).append(" -> decltype(auto){ return __adhd_d.");
                        if(useCpuView)
                            out.append("acquireCpuWrite(");
                        else
                            out.append(stmt.gpuForUsesGraphPass ? "prepareGraphWrite(" : "acquireGpuWrite(").append(cmdVarName).append(", ");
                        out.append("static_cast<::usize>(__adhd_gf_cnt_0) >= __adhd_d.");
                        out.append(isView ? "size()); }(" : "gpuSpan().size()); }(");
                        emitArgExprOrRange(ai, *arg);
                        out.push_back(')');
                        return;
                    }
                    const char* const overwriteLiteral = (writeOnlyKind == GpuForWriteOnlyKind::FullStatic) ? "true" : "false";
                    out.push_back('(');
                    emitArgExprOrRange(ai, *arg);
                    if(useCpuView){
                        out.append(").acquireCpuWrite(").append(overwriteLiteral).push_back(')');
                    }
                    else{
                        out.append(stmt.gpuForUsesGraphPass ? ").prepareGraphWrite(" : ").acquireGpuWrite(");
                        out.append(cmdVarName.data(), cmdVarName.size());
                        out.append(", ").append(overwriteLiteral).push_back(')');
                    }
                    return;
                }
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
                        emitArgExprOrRange(ai, *arg);
                        out.append("))");
                        return;
                    }
                    emitArgExprOrRange(ai, *arg);
                    return;
                }
                case GpuForArgAdaptKind::AutoStageWriteBackSpan:{
                    if(const TypeRef* elemType = resolveSpanElemType(ai)){
                        if(useCpuView){
                            out.append("([](auto& __adhd_c)").append(lambdaExceptionSpec()).append("{ return ::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(__adhd_c.data(), __adhd_c.size()); }(");
                            emitArgExprOrRange(ai, *arg);
                            out.append("))");
                        }
                        else{
                            out.append("([&").append(cmdVarName);
                            if(writeOnlyKind == GpuForWriteOnlyKind::CheckExtent1D)
                                out.append(", __adhd_gf_cnt_0");
                            out.append("](auto& __adhd_c)").append(lambdaExceptionSpec()).append("{ return ");
                            out.append(cmdVarName.data(), cmdVarName.size());
                            out.append(!m_activeTemplateParams.empty() ? ".template stageWriteBackSpan<" : ".stageWriteBackSpan<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(__adhd_c.data(), __adhd_c.size()), ");
                            if(writeOnlyKind == GpuForWriteOnlyKind::FullStatic)
                                out.append("false");
                            else if(writeOnlyKind == GpuForWriteOnlyKind::CheckExtent1D)
                                out.append("static_cast<::usize>(__adhd_gf_cnt_0) < __adhd_c.size()");
                            else
                                out.append("true");
                            out.append("); }(");
                            emitArgExprOrRange(ai, *arg);
                            out.append("))");
                        }
                        return;
                    }
                    emitArgExprOrRange(ai, *arg);
                    return;
                }
                case GpuForArgAdaptKind::WriteBackScalar:{
                    if(const TypeRef* elemType = resolveSpanElemType(ai)){
                        if(useCpuView){
                            out.append("::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(&(");
                            emitArgExprOrRange(ai, *arg);
                            out.append("), 1u)");
                        }
                        else{
                            out.append(cmdVarName.data(), cmdVarName.size());
                            out.append(!m_activeTemplateParams.empty() ? ".template stageWriteBackSpan<" : ".stageWriteBackSpan<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(::Span<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(&(");
                            emitArgExprOrRange(ai, *arg);
                            out.append("), 1u), true)");
                        }
                        return;
                    }
                    emitArgExprOrRange(ai, *arg);
                    return;
                }
                case GpuForArgAdaptKind::WriteBackBool:{
                    if(useCpuView){
                        out.append("::Span<::u32>(&__adhd_gf_bool_cpu_");
                        AppendUnsignedDecimal(out, static_cast<u32>(ai));
                        out.append(", 1u)");
                    }
                    else{
                        out.append(cmdVarName.data(), cmdVarName.size());
                        out.append(".stageWriteBackBool(::Span<::b8>(&(");
                        emitArgExprOrRange(ai, *arg);
                        out.append("), 1u), true)");
                    }
                    return;
                }
                case GpuForArgAdaptKind::WriteBackVector:{
                    if(const TypeRef* laneType = resolveSpanElemType(ai)){
                        const u8 lanes = ai < stmt.gpuForArgVecLanes.size() ? stmt.gpuForArgVecLanes[ai] : 4u;
                        const MStringView argBase = resolveArgVecBaseName(arg);
                        if(SymbolTable::IsSimdRegisterVectorType(argBase)){
                            const b8 isDoubleVec = (argBase == BuiltinTypeSemantics::VectorDoubleTypeName());
                            if(useCpuView){
                                out.append(isDoubleVec ? "::Span<::f64>(__adhd_gf_vec_cpu_" : "::Span<::f32>(__adhd_gf_vec_cpu_");
                                AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                out.append(".raw, 4u)");
                            }
                            else{
                                out.append(cmdVarName.data(), cmdVarName.size());
                                out.append(isDoubleVec ? ".stageWriteBackSimdDouble4(" : ".stageWriteBackSimdFloat4(");
                                emitArgExprOrRange(ai, *arg);
                                out.append(", true)");
                            }
                        }
                        else{
                            if(useCpuView){
                                out.append("::Span<");
                                m_typeEmitter.emitTypeCpp(out, *laneType);
                                out.append(">((");
                                emitArgExprOrRange(ai, *arg);
                                out.append(").raw, ");
                                AppendUnsignedDecimal(out, lanes);
                                out.append("u)");
                            }
                            else{
                                out.append(cmdVarName.data(), cmdVarName.size());
                                out.append(!m_activeTemplateParams.empty() ? ".template stageWriteBackSpan<" : ".stageWriteBackSpan<");
                                m_typeEmitter.emitTypeCpp(out, *laneType);
                                out.append(">(::Span<");
                                m_typeEmitter.emitTypeCpp(out, *laneType);
                                out.append(">((");
                                emitArgExprOrRange(ai, *arg);
                                out.append(").raw, ");
                                AppendUnsignedDecimal(out, lanes);
                                out.append("u), true)");
                            }
                        }
                        return;
                    }
                    emitArgExprOrRange(ai, *arg);
                    return;
                }
                default:
                    emitArgExprOrRange(ai, *arg);
                    return;
                }
            };

            emitIndent(out, indent);
            out.append("{\r\n");

            emitIndent(out, indent + 1u);
            out.append("auto& __adhd_gf_target = (");
            emitGpuCmdTarget();
            out.append(");\r\n");
            emitIndent(out, indent + 1u);
            out.append("if(::AdhdBeginLaunch(__adhd_gf_target)");
            for(const MStringView dep : stmt.parallelDependencies){
                if(const Stmt* parent = findActiveGpuForDep(dep); parent && parent->gpuForUsesGraphPass)
                    out.append(" && __adhd_gpu_task_").append(dep).append(".valid()");
            }
            out.append("){\r\n");
            emitIndent(out, indent + 1u);
            out.append(stmt.gpuForUsesBatch ? "[[maybe_unused]] auto& __adhd_gf_cmd = __adhd_gf_target.pass();\r\n" : "[[maybe_unused]] auto& __adhd_gf_cmd = __adhd_gf_target;\r\n");

            if(stmt.gpuForIsRange && stmt.gpuForRangeExpr){
                emitIndent(out, indent + 1u);
                out.append("auto&& __adhd_gf_range = (");
                emitExpr(out, *stmt.gpuForRangeExpr);
                out.append(");\r\n");

                emitIndent(out, indent + 1u);
                out.append("const ::u32 __adhd_gf_cnt_0 = ::GpuSpanDetail::GpuForTripCount<::u32>(0u, __adhd_gf_range.size(), 1u, false);\r\n");
            }
            else if(!stmt.gpuForIsIndirect){
                for(u8 axis = 0u; axis < dim; ++axis){
                    const b8 hasStart = stmt.gpuForNeedsStartParam[axis] && stmt.gpuForStarts[axis] != nullptr;
                    const b8 hasStep = stmt.gpuForNeedsStepParam[axis] && stmt.gpuForSteps[axis] != nullptr;
                    if(hasStart){
                        emitIndent(out, indent + 1u);
                        out.append("const auto __adhd_gf_origin_");
                        AppendUnsignedDecimal(out, axis);
                        out.append(" = (");
                        emitExpr(out, *stmt.gpuForStarts[axis]);
                        out.append(");\r\n");
                        emitIndent(out, indent + 1u);
                        out.append("const ");
                        appendAxisCppType(axisTypeRefs[axis]);
                        out.append(" __adhd_gf_start_");
                        AppendUnsignedDecimal(out, axis);
                        out.append(" = static_cast<");
                        appendAxisCppType(axisTypeRefs[axis]);
                        out.append(">(__adhd_gf_origin_");
                        AppendUnsignedDecimal(out, axis);
                        out.append(");\r\n");
                    }
                    if(hasStep){
                        emitIndent(out, indent + 1u);
                        out.append("const ");
                        appendAxisCppType(axisTypeRefs[axis]);
                        out.append(" __adhd_gf_step_");
                        AppendUnsignedDecimal(out, axis);
                        out.append(" = ::GpuSpanDetail::GpuForStride<");
                        appendAxisCppType(axisTypeRefs[axis]);
                        out.append(">(");
                        emitExpr(out, *stmt.gpuForSteps[axis]);
                        out.append(");\r\n");
                    }
                    emitIndent(out, indent + 1u);
                    out.append("const ::u32 __adhd_gf_cnt_");
                    AppendUnsignedDecimal(out, axis);
                    out.append(" = ::GpuSpanDetail::GpuForTripCount<");
                    appendAxisCppType(axisTypeRefs[axis]);
                    out.append(">(");
                    if(hasStart){
                        out.append("__adhd_gf_origin_");
                        AppendUnsignedDecimal(out, axis);
                    }
                    else
                        out.append("0u");
                    out.append(", ");
                    if(stmt.gpuForCounts[axis])
                        emitExpr(out, *stmt.gpuForCounts[axis]);
                    else
                        out.append("0u");
                    out.append(", ");
                    if(hasStep){
                        out.append("__adhd_gf_step_");
                        AppendUnsignedDecimal(out, axis);
                    }
                    else
                        out.append("1u");
                    out.append(stmt.gpuForInclusiveBound[axis] ? ", true);\r\n" : ", false);\r\n");
                }
            }

            auto emitGpuForTrailingArgs = [&](const b8 useCpuView, const MStringView cmdVarName, const b8 useBoundVar) -> void{
                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                    out.append(", ");
                    emitGpuForArg(ai, useCpuView, cmdVarName, useBoundVar);
                }
                if(!stmt.gpuForIsIndirect && !stmt.gpuForIsRange){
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
            auto emitCommitWriteBackCall = [&](const u8 adaptKind, const usize ai, const MStringView cmdVar){
                out.append(cmdVar.data(), cmdVar.size());
                out.append(adaptKind == GpuForArgAdaptKind::WriteBackBool ? ".commitWriteBackBool(__adhd_gf_wb_" : ".commitWriteBackSpan(__adhd_gf_wb_");
                AppendUnsignedDecimal(out, static_cast<u32>(ai));
                out.append(");");
            };
            const auto emitGraphSubmissionStart = [&](const u32 callIndent){
                emitIndent(out, callIndent);
                if(stmt.gpuForUsesGraphPass && hasCpuPredecessor){
                    out.append("if(");
                    b8 first = true;
                    for(const MStringView name : stmt.parallelDependencies){
                        if(const Stmt* dep = findActiveGpuForDep(name); dep && dep->gpuForUsesGraphPass)
                            continue;
                        if(!first)
                            out.append(" && ");
                        first = false;
                        out.append("__adhd_gf_cmd.addCpuTaskDependency(__adhd_task_").append(name).append(", ::NWB::Core::GpuCpuDependencyStage::Execute)");
                    }
                    out.append(")");
                }
                out.append("{\r\n");
                if(stmt.gpuForUsesGraphPass && hasGraphPredecessor && !stmt.parallelNeedsGpuFlush){
                    for(const MStringView name : stmt.parallelDependencies){
                        if(const Stmt* dep = findActiveGpuForDep(name); dep && dep->gpuForUsesGraphPass){
                            emitIndent(out, callIndent + 1u);
                            out.append("__adhd_gf_cmd.addTaskDependency(__adhd_gpu_task_").append(name).append(");\r\n");
                        }
                    }
                }
            };
            const auto emitGraphSubmissionEnd = [&](const u32 callIndent){
                if(stmt.gpuForUsesGraphPass && !stmt.name.empty() && stmt.gpuForHasCpuConsumer){
                    emitIndent(out, callIndent + 1u);
                    out.append("if(__adhd_gpu_task_").append(stmt.name).append(".valid() && !__adhd_task_").append(stmt.name).append(".valid()){\r\n");
                    emitIndent(out, callIndent + 2u);
                    out.append("__adhd_gpu_task_").append(stmt.name).append(" = {};\r\n");
                    emitIndent(out, callIndent + 2u);
                    out.append("::AdhdRejectLaunch(__adhd_gf_target);\r\n");
                    emitIndent(out, callIndent + 1u);
                    out.append("}\r\n");
                }
                emitIndent(out, callIndent);
                out.append(stmt.gpuForUsesGraphPass && hasCpuPredecessor ? "} else ::AdhdRejectLaunch(__adhd_gf_target);\r\n" : "}\r\n");
            };
            const auto emitKernelType = [&](){
                const MethodDecl& kernel = *stmt.synthesizedGpuKernel;
                out.append(kernel.name).append("GpuKernel");
                if(!kernel.templateParams.empty()){
                    out.push_back('<');
                    for(usize i = 0u; i < kernel.templateParams.size(); ++i){
                        if(i > 0u)
                            out.append(", ");
                        out.append(kernel.templateParams[i].name);
                    }
                    out.push_back('>');
                }
            };
            auto emitGpuDispatch = [&](const u32 callIndent) -> void{
                const auto emitDispatchFnName = [&](){
                    emitKernelType();
                    if(stmt.gpuForIsIndirect){
                        if(stmt.gpuForUsesGraphPass)
                            out.append(hasVariantDispatch ? "::GraphDispatchIndirectVariant(" : "::GraphDispatchIndirect(");
                        else
                            out.append(hasVariantDispatch ? "::DispatchIndirectVariant(" : "::DispatchIndirect(");
                    }
                    else{
                        if(stmt.gpuForUsesGraphPass)
                            out.append(hasVariantDispatch ? "::GraphDispatchVariant(" : "::GraphDispatch(");
                        else
                            out.append(hasVariantDispatch ? "::DispatchVariant(" : "::Dispatch(");
                    }
                };
                if(hasDualArgs || indirectAdapt){
                    emitIndent(out, callIndent);
                    out.append("if(");
                    if(indirectAdapt)
                        out.append("::GpuSpanDetail::RequiresCpu(__adhd_gf_indirect)");
                    b8 first = !indirectAdapt;
                    for(usize ai = 0u; ai < stmt.arguments.size() && ai < stmt.gpuForArgAdaptKind.size(); ++ai){
                        if(!isDualResource(stmt.gpuForArgAdaptKind[ai]))
                            continue;
                        if(!first)
                            out.append(" || ");
                        first = false;
                        out.append("::GpuSpanDetail::RequiresCpu(");
                        emitArgExprOrRange(ai, *stmt.arguments[ai]);
                        out.append(")");
                    }
                    out.append(") ::AdhdRejectLaunch(__adhd_gf_target); else\r\n");
                }
                emitGraphSubmissionStart(callIndent);
                {
                    if(indirectAdapt && stmt.gpuForIndirectBuf){
                        emitIndent(out, callIndent + 1u);
                        out.append("decltype(auto) __adhd_gf_ind_buf = (__adhd_gf_indirect");
                        out.append(stmt.gpuForUsesGraphPass ? ").prepareGraphRead(__adhd_gf_cmd);\r\n" : ").acquireGpuRead(__adhd_gf_cmd);\r\n");
                    }
                    for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                        const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                            ? stmt.gpuForArgAdaptKind[ai]
                            : GpuForArgAdaptKind::None;
                        if(isWriteBackKind(adaptKind)){
                            emitIndent(out, callIndent + 1u);
                            out.append("auto __adhd_gf_wb_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append(" = ");
                            emitGpuForArg(ai, false, "__adhd_gf_cmd", false);
                            out.append(";");
                            if(stmt.gpuForUsesGraphPass){
                                out.push_back(' ');
                                emitCommitWriteBackCall(adaptKind, ai, "__adhd_gf_cmd");
                            }
                            out.append("\r\n");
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
                    out.append("const auto __adhd_gf_task_res = ");
                    emitDispatchFnName();
                    out.append("__adhd_gf_target");
                    if(hasVariantDispatch){
                        out.append(", ");
                        if(stmt.gpuShaderVariantExpr)
                            out.append("::StringView(__adhd_gf_variant)");
                        else
                            emitDefaultVariant();
                    }
                    if(stmt.gpuForIsIndirect){
                        out.append(indirectAdapt ? ", __adhd_gf_ind_buf" : ", __adhd_gf_indirect");
                        out.append(", static_cast<::u32>(__adhd_gf_offset.bits)");
                    }
                    else
                        emitAxisCountArgs(true);
                    emitGpuForTrailingArgs(false, "__adhd_gf_cmd", true);
                    out.append(");\r\n");
                    emitIndent(out, callIndent + 1u);
                    if(!stmt.gpuForUsesGraphPass && hasAnyWriteBackArg){
                        out.append("if(::AdhdCheckLaunch(__adhd_gf_target, __adhd_gf_task_res)){\r\n");
                        for(usize ai = 0u; ai < stmt.gpuForArgAdaptKind.size(); ++ai){
                            const u8 adaptKind = stmt.gpuForArgAdaptKind[ai];
                            if(isWriteBackKind(adaptKind)){
                                emitIndent(out, callIndent + 2u);
                                emitCommitWriteBackCall(adaptKind, ai, "__adhd_gf_cmd");
                                out.append("\r\n");
                            }
                        }
                        emitIndent(out, callIndent + 1u);
                        out.append("} else{\r\n");
                        for(usize ai = stmt.gpuForArgAdaptKind.size(); ai > 0u; --ai){
                            if(isWriteBackKind(stmt.gpuForArgAdaptKind[ai - 1u])){
                                emitIndent(out, callIndent + 2u);
                                out.append("::AdhdDiscardWriteBack(__adhd_gf_cmd, __adhd_gf_wb_");
                                AppendUnsignedDecimal(out, static_cast<u32>(ai - 1u));
                                out.append(");\r\n");
                            }
                        }
                        emitIndent(out, callIndent + 1u);
                        out.append("}\r\n");
                    }
                    else{
                        out.append("::AdhdCheckLaunch(__adhd_gf_target, __adhd_gf_task_res);\r\n");
                        if(!stmt.name.empty() && stmt.gpuForUsesGraphPass){
                            emitIndent(out, callIndent + 1u);
                            out.append("if(__adhd_gf_task_res.has_value()) __adhd_gpu_task_");
                            out.append(stmt.name.data(), stmt.name.size());
                            out.append(" = __adhd_gf_task_res.value();\r\n");
                        }
                        if(stmt.gpuForUsesGraphPass && !stmt.name.empty() && stmt.gpuForHasCpuConsumer){
                            emitIndent(out, callIndent + 1u);
                            out.append("if(__adhd_gf_task_res.has_value()){\r\n");
                            emitIndent(out, callIndent + 2u);
                            out.append("const auto __adhd_gf_ext_res = s_AdhdTaskScheduler.createExternalTask();\r\n");
                            emitIndent(out, callIndent + 2u);
                            out.append("if(__adhd_gf_ext_res.has_value()){\r\n");
                            emitIndent(out, callIndent + 3u);
                            out.append("const ::NWB::Core::CpuTaskHandle __adhd_gf_gpu_done = __adhd_gf_ext_res.value();\r\n");
                            emitIndent(out, callIndent + 3u);
                            out.append("if(__adhd_gf_cmd.bindTaskCompletion(__adhd_gf_task_res.value(), __adhd_gf_gpu_done, s_AdhdTaskScheduler)){\r\n");
                            if(hasAnyWriteBackArg){
                                emitIndent(out, callIndent + 4u);
                                out.append("const auto __adhd_gf_wb_batch = __adhd_gf_cmd.writeBackBatch();\r\n");
                                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                                    const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                                        ? stmt.gpuForArgAdaptKind[ai]
                                        : GpuForArgAdaptKind::None;
                                    if(!isWriteBackKind(adaptKind))
                                        continue;
                                    emitIndent(out, callIndent + 4u);
                                    out.append("const ::u32 __adhd_gf_wb_idx_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                    out.append(" = __adhd_gf_wb_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                    out.append(".entryIndex;\r\n");
                                    emitIndent(out, callIndent + 4u);
                                    out.append("const ::b8 __adhd_gf_wb_ok_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                    out.append(" = __adhd_gf_wb_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                    out.append(".valid;\r\n");
                                }
                            }
                            emitIndent(out, callIndent + 4u);
                            out.append("const ::Array<::NWB::Core::CpuTaskHandle, 1u> __adhd_gf_done_deps = { __adhd_gf_gpu_done };\r\n");
                            emitIndent(out, callIndent + 4u);
                            out.append("__adhd_task_");
                            out.append(stmt.name.data(), stmt.name.size());
                            out.append(" = __adhd_task_scope.submitChecked([");
                            if(hasAnyWriteBackArg){
                                out.append("__adhd_gf_wb_batch");
                                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                                    const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                                        ? stmt.gpuForArgAdaptKind[ai]
                                        : GpuForArgAdaptKind::None;
                                    if(!isWriteBackKind(adaptKind))
                                        continue;
                                    out.append(", __adhd_gf_wb_idx_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                    out.append(", __adhd_gf_wb_ok_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                }
                            }
                            out.append("]()noexcept{\r\n");
                            if(hasAnyWriteBackArg){
                                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                                    const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                                        ? stmt.gpuForArgAdaptKind[ai]
                                        : GpuForArgAdaptKind::None;
                                    if(!isWriteBackKind(adaptKind))
                                        continue;
                                    emitIndent(out, callIndent + 5u);
                                    out.append("if(__adhd_gf_wb_ok_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                    out.append(") (void)__adhd_gf_wb_batch.applyEntry(__adhd_gf_wb_idx_");
                                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                                    out.append(");\r\n");
                                }
                            }
                            emitIndent(out, callIndent + 4u);
                            out.append("}, ::NWB::Core::CpuTaskOptions{}, __adhd_gf_done_deps.data(), 1u);\r\n");
                            emitIndent(out, callIndent + 3u);
                            out.append("}\r\n");
                            emitIndent(out, callIndent + 3u);
                            out.append("else{\r\n");
                            emitIndent(out, callIndent + 4u);
                            out.append("if(!s_AdhdTaskScheduler.completeExternalTask(__adhd_gf_gpu_done, true)) ::TerminateInvariant();\r\n");
                            emitIndent(out, callIndent + 3u);
                            out.append("}\r\n");
                            emitIndent(out, callIndent + 2u);
                            out.append("}\r\n");
                            emitIndent(out, callIndent + 1u);
                            out.append("}\r\n");
                        }
                    }
                    emitGraphSubmissionEnd(callIndent);
                }
            };

            if(!stmt.gpuForIsIndirect){
                emitIndent(out, indent + 1u);
                out.append("const ::u64 __adhd_gf_total = ::GpuSpanDetail::GridInvocationCount(");
                emitAxisCountArgs(false);
                out.append(");\r\n");
                emitIndent(out, indent + 1u);
                out.append("if(__adhd_gf_total != 0u){\r\n");
            }
            else{
                emitIndent(out, indent + 1u);
                out.append("const auto __adhd_gf_offset = ::GpuSpanDetail::LaunchInteger::From(");
                if(stmt.gpuForIndirectOffset)
                    emitExpr(out, *stmt.gpuForIndirectOffset);
                else
                    out.append("0u");
                out.append(");\r\n");
                emitIndent(out, indent + 1u);
                out.append("if(!__adhd_gf_offset.fitsU32()) ::AdhdRejectLaunch(__adhd_gf_target); else{\r\n");
                emitIndent(out, indent + 1u);
                out.append("decltype(auto) __adhd_gf_indirect = (");
                emitExpr(out, *stmt.gpuForIndirectBuf);
                out.append(");\r\n");
            }

            if(stmt.gpuShaderVariantExpr){
                emitIndent(out, indent + 1u);
                out.append("const auto& __adhd_gf_variant = (");
                emitExpr(out, *stmt.gpuShaderVariantExpr);
                out.append(");\r\n");
            }
            if(useBoundRawArgs){
                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                    if(!stmt.arguments[ai])
                        continue;
                    if(stmt.gpuForIsRange && !stmt.gpuForRangeArgMerged && ai + 1u == stmt.arguments.size())
                        continue;
                    emitIndent(out, indent + 1u);
                    out.append("[[maybe_unused]] decltype(auto) __adhd_gf_raw_");
                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                    out.append(" = (");
                    emitExpr(out, *stmt.arguments[ai]);
                    out.append(");\r\n");
                }
            }
            if(stmt.gpuLaunchOverlapChecks){
                const auto emitCheckedResource = [&](const usize index){
                    if(index == stmt.arguments.size())
                        out.append("__adhd_gf_indirect");
                    else
                        emitArgExprOrRange(index, *stmt.arguments[index]);
                };
                emitIndent(out, indent + 1u);
                out.append("if(");
                for(const GpuLaunchOverlapCheck* check = stmt.gpuLaunchOverlapChecks; check; check = check->next){
                    if(check != stmt.gpuLaunchOverlapChecks)
                        out.append(" || ");
                    out.append("::AdhdLaunchOverlaps(");
                    if(check->resources.empty()){
                        emitCheckedResource(check->first);
                        out.append(", ");
                        emitCheckedResource(check->second);
                    }
                    else{
                        out.append("{ ");
                        for(const GpuLaunchResource& leaf : check->resources){
                            out.append("{ ");
                            emitCheckedResource(leaf.index);
                            out.append(leaf.path).append(leaf.writable ? ", true }, " : ", false }, ");
                        }
                        out.append("}");
                    }
                    out.append(", __adhd_gf_cmd)");
                }
                out.append(") ::AdhdRejectLaunch(__adhd_gf_target); else{\r\n");
            }
            if(automatic){
                b8 hasHandleParams = false;
                for(usize pi = 0u; pi < stmt.synthesizedGpuKernel->params.size(); ++pi){
                    const TypeRef* pType = stmt.synthesizedGpuKernel->params[pi].type;
                    if(pType && GpuPartitionAnalyzer::CountGpuHandleLeaves(*pType, m_symbols) > 0u){
                        hasHandleParams = true;
                        break;
                    }
                }

                emitIndent(out, indent + 1u);
                if(dependentKernel){
                    out.append("::b8 __adhd_gf_ran = false;\r\n");
                    emitIndent(out, indent + 1u);
                    out.append("if constexpr(");
                    emitKernelType();
                    out.append("::s_SupportsCpuRun){\r\n");
                    emitIndent(out, indent + 1u);
                }
                out.append("const ::AdhdComputeLaunch<");
                emitKernelType();
                out.append("> __adhd_launch(__adhd_gf_cmd);\r\n");
                emitIndent(out, indent + 1u);
                out.append("if(__adhd_launch.cpuAllowed() && ");
                if(stmt.gpuShaderVariantExpr){
                    out.append("::StringView(__adhd_gf_variant) == ");
                    emitDefaultVariant();
                    out.append(" && ");
                }
                if(explicitThreshold){
                    out.append("::GpuSpanDetail::BelowCpuThreshold(__adhd_gf_total, ");
                    emitExpr(out, *stmt.gpuCpuThresholdExpr);
                    out.append(")");
                }
                else{
                    out.append("::AdhdDispatchCost::For(__adhd_gf_cmd, ").append(stmt.gpuForUsesGraphPass ? "true)" : "false)");
                    for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                        const Expr* arg = stmt.arguments[ai];
                        if(!arg)
                            continue;
                        const u8 kind = stmt.gpuForArgAdaptKind[ai];
                        const b8 dual = isDualResource(kind);
                        const b8 span = kind == GpuForArgAdaptKind::AutoStageSpan || kind == GpuForArgAdaptKind::AutoStageWriteBackSpan;
                        if(!dual && !span){
                            if(isWriteBackKind(kind)){
                                out.append(".cell(sizeof(");
                                emitArgExprOrRange(ai, *arg);
                                out.append("))");
                            }
                            continue;
                        }
                        out.append(dual ? ".dual(" : ".host(");
                        emitArgExprOrRange(ai, *arg);
                        if(span)
                            out.append(isWriteBackKind(kind) ? ", true" : ", false");
                        if(span && argWriteOnlyKind(ai) == GpuForWriteOnlyKind::CheckExtent1D){
                            out.append(", static_cast<::usize>(__adhd_gf_cnt_0) >= (");
                            emitArgExprOrRange(ai, *arg);
                            out.append(").size())");
                        }
                        else
                            out.append(argWriteOnlyKind(ai) == GpuForWriteOnlyKind::FullStatic ? ", true)" : ", false)");
                    }
                    out.append(".shouldRunCpu(__adhd_gf_total)");
                }
                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                    const Expr* arg = stmt.arguments[ai];
                    if(!arg)
                        continue;
                    const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                        ? stmt.gpuForArgAdaptKind[ai]
                        : GpuForArgAdaptKind::None;
                    if(explicitThreshold && isDualResource(adaptKind)){
                        out.append(" && (");
                        emitArgExprOrRange(ai, *arg);
                        out.append(").canRunCpu()");
                    }
                    else if(adaptKind == GpuForArgAdaptKind::AutoStageSpan
                        || adaptKind == GpuForArgAdaptKind::AutoStageWriteBackSpan){
                        if(const TypeRef* elemType = resolveSpanElemType(ai)){
                            out.append(" && !::AdhdHasPendingWriteBack<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(__adhd_gf_cmd, ::Span<const ");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">((");
                            emitArgExprOrRange(ai, *arg);
                            out.append(").data(), (");
                            emitArgExprOrRange(ai, *arg);
                            out.append(").size()))");
                        }
                    }
                    else if(adaptKind == GpuForArgAdaptKind::WriteBackScalar){
                        if(const TypeRef* elemType = resolveSpanElemType(ai)){
                            out.append(" && !::AdhdHasPendingWriteBack<");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(__adhd_gf_cmd, ::Span<const ");
                            m_typeEmitter.emitTypeCpp(out, *elemType);
                            out.append(">(&(");
                            emitArgExprOrRange(ai, *arg);
                            out.append("), 1u))");
                        }
                    }
                    else if(adaptKind == GpuForArgAdaptKind::WriteBackBool){
                        out.append(" && !::AdhdHasPendingWriteBack<::b8>(__adhd_gf_cmd, ::Span<const ::b8>(&(");
                        emitArgExprOrRange(ai, *arg);
                        out.append("), 1u))");
                    }
                    else if(adaptKind == GpuForArgAdaptKind::WriteBackVector){
                        const MStringView argBase = resolveArgVecBaseName(arg);
                        if(SymbolTable::IsSimdRegisterVectorType(argBase)){
                            const b8 isDoubleVec = (argBase == BuiltinTypeSemantics::VectorDoubleTypeName());
                            out.append(isDoubleVec ? " && !::AdhdHasPendingWriteBackSimdDouble4(__adhd_gf_cmd, " : " && !::AdhdHasPendingWriteBackSimdFloat4(__adhd_gf_cmd, ");
                            emitArgExprOrRange(ai, *arg);
                            out.push_back(')');
                        }
                        else if(const TypeRef* laneType = resolveSpanElemType(ai)){
                            const u8 lanes = ai < stmt.gpuForArgVecLanes.size() ? stmt.gpuForArgVecLanes[ai] : 4u;
                            out.append(" && !::AdhdHasPendingWriteBack<");
                            m_typeEmitter.emitTypeCpp(out, *laneType);
                            out.append(">(__adhd_gf_cmd, ::Span<const ");
                            m_typeEmitter.emitTypeCpp(out, *laneType);
                            out.append(">((");
                            emitArgExprOrRange(ai, *arg);
                            out.append(").raw, ");
                            AppendUnsignedDecimal(out, lanes);
                            out.append("u))");
                        }
                    }
                }
                if(stmt.gpuForUsesGraphPass){
                    if(hasHandleParams){
                        out.append(" && !__adhd_gf_target.hasUpstreamGraphDependencies(");
                        emitKernelType();
                        out.append("::CollectResources(");
                        u32 preArgCount = 0u;
                        for(usize ai = 0u; ai < stmt.arguments.size() && ai < stmt.synthesizedGpuKernel->params.size(); ++ai){
                            const TypeRef* pType = stmt.synthesizedGpuKernel->params[ai].type;
                            if(!pType || GpuPartitionAnalyzer::CountGpuHandleLeaves(*pType, m_symbols) == 0u)
                                continue;
                            if(preArgCount++ > 0u)
                                out.append(", ");
                            const Expr* arg = stmt.arguments[ai];
                            const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                                ? stmt.gpuForArgAdaptKind[ai]
                                : GpuForArgAdaptKind::None;
                            switch(adaptKind){
                            case GpuForArgAdaptKind::BareThisValue:
                                out.append("(*this)");
                                break;
                            case GpuForArgAdaptKind::OwnedDualSpanRead:
                            case GpuForArgAdaptKind::OwnedDualSpanWrite:
                                out.push_back('(');
                                if(arg) emitArgExprOrRange(ai, *arg);
                                out.append(").gpuSpan()");
                                break;
                            case GpuForArgAdaptKind::OwnedDualRawRead:
                                out.push_back('(');
                                if(arg) emitArgExprOrRange(ai, *arg);
                                out.append(").readOnlyGpuRaw()");
                                break;
                            case GpuForArgAdaptKind::OwnedDualRawWrite:
                                out.push_back('(');
                                if(arg) emitArgExprOrRange(ai, *arg);
                                out.append(").gpuRaw()");
                                break;
                            case GpuForArgAdaptKind::OwnedDualTextureRead:
                                out.push_back('(');
                                if(arg) emitArgExprOrRange(ai, *arg);
                                out.append(").gpuSrv()");
                                break;
                            case GpuForArgAdaptKind::OwnedDualTextureWrite:
                                out.push_back('(');
                                if(arg) emitArgExprOrRange(ai, *arg);
                                out.append(").gpuUav()");
                                break;
                            case GpuForArgAdaptKind::DualSpan:
                            case GpuForArgAdaptKind::DualBuffer:
                            case GpuForArgAdaptKind::DualTextureCube:
                            case GpuForArgAdaptKind::DualAccelStruct:
                            case GpuForArgAdaptKind::DualRawWrite:
                                out.push_back('(');
                                if(arg) emitArgExprOrRange(ai, *arg);
                                out.append(").gpu");
                                break;
                            case GpuForArgAdaptKind::DualRawRead:
                                out.push_back('(');
                                if(arg) emitArgExprOrRange(ai, *arg);
                                out.append(").readOnlyGpu()");
                                break;
                            case GpuForArgAdaptKind::AutoStageSpan:
                            case GpuForArgAdaptKind::AutoStageWriteBackSpan:{
                                if(const TypeRef* elemType = resolveSpanElemType(ai)){
                                    out.append("::AdhdFindResidentSpan<");
                                    m_typeEmitter.emitTypeCpp(out, *elemType);
                                    out.append(">(__adhd_gf_cmd, ::Span<const ");
                                    m_typeEmitter.emitTypeCpp(out, *elemType);
                                    out.append(">((");
                                    if(arg) emitArgExprOrRange(ai, *arg);
                                    out.append(").data(), (");
                                    if(arg) emitArgExprOrRange(ai, *arg);
                                    out.append(").size()))");
                                }
                                break;
                            }
                            case GpuForArgAdaptKind::WriteBackScalar:
                            case GpuForArgAdaptKind::WriteBackBool:
                            case GpuForArgAdaptKind::WriteBackVector:{
                                const TypeRef* elemType = resolveSpanElemType(ai);
                                out.append("::GpuSpan<");
                                if(elemType)
                                    m_typeEmitter.emitTypeCpp(out, *elemType);
                                else
                                    out.append("::u32");
                                out.append(">{}");
                                break;
                            }
                            default:
                                if(arg) emitArgExprOrRange(ai, *arg);
                                break;
                            }
                        }
                        out.append("))");
                    }
                    else{
                        out.append(" && !__adhd_gf_target.hasUpstreamGraphDependencies(::GpuResourceBindings<0u>{})");
                    }
                }
                out.append("){\r\n");

                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                    const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                        ? stmt.gpuForArgAdaptKind[ai]
                        : GpuForArgAdaptKind::None;
                    if(adaptKind == GpuForArgAdaptKind::WriteBackBool && stmt.arguments[ai]){
                        emitIndent(out, indent + 2u);
                        out.append("::u32 __adhd_gf_bool_cpu_");
                        AppendUnsignedDecimal(out, static_cast<u32>(ai));
                        out.append(" = (");
                        emitArgExprOrRange(ai, *stmt.arguments[ai]);
                        out.append(") ? 1u : 0u;\r\n");
                    }
                    else if(adaptKind == GpuForArgAdaptKind::WriteBackVector && stmt.arguments[ai]){
                        const Expr* arg = stmt.arguments[ai];
                        const MStringView argBase = resolveArgVecBaseName(arg);
                        if(SymbolTable::IsSimdRegisterVectorType(argBase)){
                            const b8 isDoubleVec = (argBase == BuiltinTypeSemantics::VectorDoubleTypeName());
                            emitIndent(out, indent + 2u);
                            out.append(isDoubleVec ? "::Double4 __adhd_gf_vec_cpu_" : "::Float4 __adhd_gf_vec_cpu_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append("{}; ");
                            out.append(isDoubleVec ? "::StoreDouble(" : "::StoreFloat(");
                            emitArgExprOrRange(ai, *arg);
                            out.append(", __adhd_gf_vec_cpu_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append(");\r\n");
                        }
                    }
                }

                emitIndent(out, indent + 2u);
                emitComputeCpuCallStart(out, stmt.gpuCpuThresholdParallel, false);
                emitAxisCountArgs(true);
                emitGpuForTrailingArgs(true, {}, false);
                out.append(");\r\n");

                for(usize ai = 0u; ai < stmt.arguments.size(); ++ai){
                    const u8 adaptKind = ai < stmt.gpuForArgAdaptKind.size()
                        ? stmt.gpuForArgAdaptKind[ai]
                        : GpuForArgAdaptKind::None;
                    if(adaptKind == GpuForArgAdaptKind::WriteBackBool && stmt.arguments[ai]){
                        emitIndent(out, indent + 2u);
                        out.append("(");
                        emitArgExprOrRange(ai, *stmt.arguments[ai]);
                        out.append(") = (__adhd_gf_bool_cpu_");
                        AppendUnsignedDecimal(out, static_cast<u32>(ai));
                        out.append(" != 0u);\r\n");
                    }
                    else if(adaptKind == GpuForArgAdaptKind::WriteBackVector && stmt.arguments[ai]){
                        const Expr* arg = stmt.arguments[ai];
                        const MStringView argBase = resolveArgVecBaseName(arg);
                        if(SymbolTable::IsSimdRegisterVectorType(argBase)){
                            const b8 isDoubleVec = (argBase == BuiltinTypeSemantics::VectorDoubleTypeName());
                            emitIndent(out, indent + 2u);
                            out.append("(");
                            emitArgExprOrRange(ai, *arg);
                            out.append(isDoubleVec ? ") = ::LoadDouble(__adhd_gf_vec_cpu_" : ") = ::LoadFloat(__adhd_gf_vec_cpu_");
                            AppendUnsignedDecimal(out, static_cast<u32>(ai));
                            out.append(");\r\n");
                        }
                    }
                }
                if(stmt.gpuForUsesGraphPass){
                    emitIndent(out, indent + 2u);
                    out.append("const auto __adhd_gf_cpu_bar = __adhd_gf_target.submitCpuCompletedBarrier();\r\n");
                    emitIndent(out, indent + 2u);
                    if(!stmt.name.empty())
                        out.append("if(::AdhdCheckLaunch(__adhd_gf_target, __adhd_gf_cpu_bar)) __adhd_gpu_task_").append(stmt.name).append(" = __adhd_gf_cpu_bar.value();\r\n");
                    else
                        out.append("::AdhdCheckLaunch(__adhd_gf_target, __adhd_gf_cpu_bar);\r\n");
                }
                if(dependentKernel){
                    emitIndent(out, indent + 2u);
                    out.append("__adhd_gf_ran = true;\r\n");
                }
                emitIndent(out, indent + 1u);
                out.append("}\r\n");
                if(dependentKernel){
                    emitIndent(out, indent + 1u);
                    out.append("}\r\n");
                }
                emitIndent(out, indent + 1u);
                out.append(dependentKernel ? "if(!__adhd_gf_ran){\r\n" : "else{\r\n");
                emitGpuDispatch(indent + 2u);
                emitIndent(out, indent + 1u);
                out.append("}\r\n");
            }
            else{
                emitGpuDispatch(indent + 1u);
            }

            if(stmt.gpuLaunchOverlapChecks){
                emitIndent(out, indent + 1u);
                out.append("}\r\n");
            }
            emitIndent(out, indent + 1u);
            out.append("}\r\n");
            if(!stmt.gpuForIsIndirect && stmt.gpuForUsesGraphPass){
                emitIndent(out, indent + 1u);
                out.append("else\r\n");
                emitGraphSubmissionStart(indent + 1u);
                emitIndent(out, indent + 2u);
                out.append(stmt.gpuForUsesBatch ? "const auto __adhd_empty = __adhd_gf_target.submitEmpty();\r\n" : "const auto __adhd_empty = __adhd_gf_target.submitCpuCompletedBarrier();\r\n");
                emitIndent(out, indent + 2u);
                out.append("::AdhdCheckLaunch(__adhd_gf_target, __adhd_empty);\r\n");
                if(!stmt.name.empty()){
                    emitIndent(out, indent + 2u);
                    out.append("if(__adhd_empty.has_value()) __adhd_gpu_task_").append(stmt.name).append(" = __adhd_empty.value();\r\n");
                    if(stmt.gpuForHasCpuConsumer){
                        emitIndent(out, indent + 2u);
                        out.append("if(__adhd_empty.has_value()){\r\n");
                        emitIndent(out, indent + 3u);
                        out.append("const auto __adhd_done = s_AdhdTaskScheduler.createExternalTask();\r\n");
                        emitIndent(out, indent + 3u);
                        out.append("if(__adhd_done.has_value()){\r\n");
                        emitIndent(out, indent + 4u);
                        out.append("if(__adhd_gf_cmd.bindTaskCompletion(__adhd_empty.value(), __adhd_done.value(), s_AdhdTaskScheduler)) __adhd_task_").append(stmt.name).append(" = __adhd_done.value();\r\n");
                        emitIndent(out, indent + 4u);
                        out.append("else if(!s_AdhdTaskScheduler.completeExternalTask(__adhd_done.value(), true)) ::TerminateInvariant();\r\n");
                        emitIndent(out, indent + 3u);
                        out.append("}\r\n");
                        emitIndent(out, indent + 2u);
                        out.append("}\r\n");
                    }
                }
                emitGraphSubmissionEnd(indent + 1u);
            }
            emitIndent(out, indent + 1u);
            out.append("} else ::AdhdRejectLaunch(__adhd_gf_target);\r\n");
            if(!stmt.name.empty() && stmt.gpuForHasCpuConsumer && stmt.gpuForUsesGraphPass){
                emitIndent(out, indent + 1u);
                out.append("if(!__adhd_task_").append(stmt.name).append(".valid()){\r\n");
                emitIndent(out, indent + 2u);
                out.append("const auto __adhd_completed = s_AdhdTaskScheduler.createExternalTask();\r\n");
                emitIndent(out, indent + 2u);
                out.append("if(!__adhd_completed.has_value()) ::TerminateInvariant();\r\n");
                emitIndent(out, indent + 2u);
                out.append("__adhd_task_").append(stmt.name).append(" = __adhd_completed.value();\r\n");
                emitIndent(out, indent + 2u);
                out.append("if(!s_AdhdTaskScheduler.completeExternalTask(__adhd_completed.value(), !__adhd_gpu_task_").append(stmt.name).append(".valid())) ::TerminateInvariant();\r\n");
                emitIndent(out, indent + 1u);
                out.append("}\r\n");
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

