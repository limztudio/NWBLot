// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_stmt.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AstCloneDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] Stmt* CloneStmtImpl(
    const Stmt& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MetaArena& arena,
    MVector<MStringView>& shadowedLocals
);

template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] Expr* CloneExprImpl(
    const Expr& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MetaArena& arena,
    MVector<MStringView>& shadowedLocals
){
    if(src.kind == ExprKind::Identifier){
        if(Expr* replacement = subConstIdent(src.text, shadowedLocals))
            return replacement;
    }

    Expr* dst = AllocateAstNode<Expr>(arena);
    dst->kind = src.kind;
    dst->layoutQuery = src.layoutQuery;
    dst->span = src.span;
    dst->text = src.text;
    if(src.lhs)
        dst->lhs = CloneExprImpl(*src.lhs, subType, subConstIdent, arena, shadowedLocals);
    if(src.rhs)
        dst->rhs = CloneExprImpl(*src.rhs, subType, subConstIdent, arena, shadowedLocals);
    dst->targetType = subType(src.targetType);
    if(src.kind == ExprKind::Call && src.callTemplateArgs.empty() && dst->lhs && dst->lhs->kind == ExprKind::Identifier && !dst->lhs->callTemplateArgs.empty())
        dst->callTemplateArgs = Move(dst->lhs->callTemplateArgs);
    dst->callTemplateArgs.reserve(src.callTemplateArgs.size());
    for(const TypeArg& ta : src.callTemplateArgs){
        TypeArg copyTa;
        if(ta.constantExpr)
            copyTa.constantExpr = CloneExprImpl(*ta.constantExpr, subType, subConstIdent, arena, shadowedLocals);
        else if(ta.type){
            if(ta.type->refMode == ParamPassingMode::None && ta.type->templateArgs.empty() && !ta.type->isFuncType && ta.type->nestedMemberName.empty()){
                Expr* replacement = subConstIdent(ta.type->name, shadowedLocals);
                if(replacement && replacement->kind != ExprKind::Identifier)
                    copyTa.constantExpr = replacement;
            }
            if(!copyTa.constantExpr)
                copyTa.type = subType(ta.type);
        }
        dst->callTemplateArgs.push_back(copyTa);
    }
    dst->arguments.reserve(src.arguments.size());
    for(const Expr* a : src.arguments)
        dst->arguments.push_back(a ? CloneExprImpl(*a, subType, subConstIdent, arena, shadowedLocals) : nullptr);
    dst->scopeChain.reserve(src.scopeChain.size());
    for(const MStringView sc : src.scopeChain)
        dst->scopeChain.push_back(sc);
    dst->lambdaCaptures.reserve(src.lambdaCaptures.size());
    for(const LambdaCapture& lc : src.lambdaCaptures)
        dst->lambdaCaptures.push_back(lc);
    dst->lambdaParams.reserve(src.lambdaParams.size());
    const usize savedLambdaShadow = shadowedLocals.size();
    for(const ParamDecl& lp : src.lambdaParams){
        ParamDecl copyLp = lp;
        copyLp.type = subType(lp.type);
        dst->lambdaParams.push_back(copyLp);
        if(!lp.name.empty())
            shadowedLocals.push_back(lp.name);
    }
    dst->lambdaReturnType = subType(src.lambdaReturnType);
    dst->lambdaBody.reserve(src.lambdaBody.size());
    for(const Stmt* ls : src.lambdaBody)
        dst->lambdaBody.push_back(ls ? CloneStmtImpl(*ls, subType, subConstIdent, arena, shadowedLocals) : nullptr);
    while(shadowedLocals.size() > savedLambdaShadow)
        shadowedLocals.pop_back();
    dst->op = src.op;
    dst->isPostfix = src.isPostfix;
    dst->hasLeadingScope = src.hasLeadingScope;
    dst->isMutArg = src.isMutArg;
    dst->useAdhdSwap = src.useAdhdSwap;
    dst->isRetainedArg = src.isRetainedArg;
    return dst;
}

template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] Stmt* CloneStmtImpl(
    const Stmt& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MetaArena& arena,
    MVector<MStringView>& shadowedLocals
){
    Stmt* dst = AllocateAstNode<Stmt>(arena);
    dst->kind = src.kind;
    dst->span = src.span;
    dst->varType = subType(src.varType);
    dst->name = src.name;
    dst->rangeMode = src.rangeMode;

    if(src.expr)
        dst->expr = CloneExprImpl(*src.expr, subType, subConstIdent, arena, shadowedLocals);
    dst->arguments.reserve(src.arguments.size());
    for(const Expr* a : src.arguments)
        dst->arguments.push_back(a ? CloneExprImpl(*a, subType, subConstIdent, arena, shadowedLocals) : nullptr);

    const usize savedInitShadow = shadowedLocals.size();
    if(src.initStmt)
        dst->initStmt = CloneStmtImpl(*src.initStmt, subType, subConstIdent, arena, shadowedLocals);
    if((src.kind == StmtKind::ForRange || src.kind == StmtKind::ParallelForRange) && !src.name.empty())
        shadowedLocals.push_back(src.name);

    if(src.condition)
        dst->condition = CloneExprImpl(*src.condition, subType, subConstIdent, arena, shadowedLocals);
    if(src.stepExpr)
        dst->stepExpr = CloneExprImpl(*src.stepExpr, subType, subConstIdent, arena, shadowedLocals);

    if(src.gpuCommandExpr)
        dst->gpuCommandExpr = CloneExprImpl(*src.gpuCommandExpr, subType, subConstIdent, arena, shadowedLocals);
    if(src.gpuCpuThresholdExpr)
        dst->gpuCpuThresholdExpr = CloneExprImpl(*src.gpuCpuThresholdExpr, subType, subConstIdent, arena, shadowedLocals);
    if(src.gpuShaderVariantExpr)
        dst->gpuShaderVariantExpr = CloneExprImpl(*src.gpuShaderVariantExpr, subType, subConstIdent, arena, shadowedLocals);
    if(src.gpuForIndirectBuf)
        dst->gpuForIndirectBuf = CloneExprImpl(*src.gpuForIndirectBuf, subType, subConstIdent, arena, shadowedLocals);
    if(src.gpuForIndirectOffset)
        dst->gpuForIndirectOffset = CloneExprImpl(*src.gpuForIndirectOffset, subType, subConstIdent, arena, shadowedLocals);
    if(src.gpuForRangeExpr)
        dst->gpuForRangeExpr = CloneExprImpl(*src.gpuForRangeExpr, subType, subConstIdent, arena, shadowedLocals);
    dst->gpuForRangeElemName = src.gpuForRangeElemName;
    dst->gpuForRangeElemType = src.gpuForRangeElemType ? subType(src.gpuForRangeElemType) : nullptr;
    dst->gpuForRangeElemMode = src.gpuForRangeElemMode;

    dst->gpuForDim = src.gpuForDim;
    dst->gpuForKnownNonempty = src.gpuForKnownNonempty;
    dst->gpuForKnownEmpty = src.gpuForKnownEmpty;
    for(usize axis = 0u; axis < 3u; ++axis){
        if(src.gpuForInitStmts[axis])
            dst->gpuForInitStmts[axis] = CloneStmtImpl(*src.gpuForInitStmts[axis], subType, subConstIdent, arena, shadowedLocals);
        if(src.gpuForConditions[axis])
            dst->gpuForConditions[axis] = CloneExprImpl(*src.gpuForConditions[axis], subType, subConstIdent, arena, shadowedLocals);
        if(src.gpuForStepExprs[axis])
            dst->gpuForStepExprs[axis] = CloneExprImpl(*src.gpuForStepExprs[axis], subType, subConstIdent, arena, shadowedLocals);
        if(src.gpuForCounts[axis])
            dst->gpuForCounts[axis] = CloneExprImpl(*src.gpuForCounts[axis], subType, subConstIdent, arena, shadowedLocals);
        if(src.gpuForStarts[axis])
            dst->gpuForStarts[axis] = CloneExprImpl(*src.gpuForStarts[axis], subType, subConstIdent, arena, shadowedLocals);
        if(src.gpuForSteps[axis])
            dst->gpuForSteps[axis] = CloneExprImpl(*src.gpuForSteps[axis], subType, subConstIdent, arena, shadowedLocals);
        dst->gpuForAxisTypes[axis] = src.gpuForAxisTypes[axis] ? subType(src.gpuForAxisTypes[axis]) : nullptr;
        dst->gpuForNeedsStartParam[axis] = src.gpuForNeedsStartParam[axis];
        dst->gpuForNeedsStepParam[axis] = src.gpuForNeedsStepParam[axis];
        dst->gpuForInclusiveBound[axis] = src.gpuForInclusiveBound[axis];
    }
    dst->gpuForArgAdaptKind.reserve(src.gpuForArgAdaptKind.size());
    for(const u8 k : src.gpuForArgAdaptKind)
        dst->gpuForArgAdaptKind.push_back(k);
    dst->gpuForArgWriteOnly.reserve(src.gpuForArgWriteOnly.size());
    for(const u8 w : src.gpuForArgWriteOnly)
        dst->gpuForArgWriteOnly.push_back(w);
    dst->gpuForArgVecLanes.reserve(src.gpuForArgVecLanes.size());
    for(const u8 l : src.gpuForArgVecLanes)
        dst->gpuForArgVecLanes.push_back(l);

    const usize savedBlockShadow = shadowedLocals.size();
    dst->statements.reserve(src.statements.size());
    for(const Stmt* s : src.statements)
        dst->statements.push_back(s ? CloneStmtImpl(*s, subType, subConstIdent, arena, shadowedLocals) : nullptr);
    while(shadowedLocals.size() > savedBlockShadow)
        shadowedLocals.pop_back();

    const usize savedElseShadow = shadowedLocals.size();
    dst->elseStatements.reserve(src.elseStatements.size());
    for(const Stmt* s : src.elseStatements)
        dst->elseStatements.push_back(s ? CloneStmtImpl(*s, subType, subConstIdent, arena, shadowedLocals) : nullptr);
    while(shadowedLocals.size() > savedElseShadow)
        shadowedLocals.pop_back();

    while(shadowedLocals.size() > savedInitShadow)
        shadowedLocals.pop_back();
    dst->switchCases.reserve(src.switchCases.size());
    for(const SwitchCase& sc : src.switchCases){
        dst->switchCases.emplace_back(arena);
        SwitchCase& copySc = dst->switchCases.back();
        copySc.span = sc.span;
        copySc.isDefault = sc.isDefault;
        copySc.matchExpr = sc.matchExpr ? CloneExprImpl(*sc.matchExpr, subType, subConstIdent, arena, shadowedLocals) : nullptr;
        const usize savedCaseShadow = shadowedLocals.size();
        copySc.statements.reserve(sc.statements.size());
        for(const Stmt* cs : sc.statements)
            copySc.statements.push_back(cs ? CloneStmtImpl(*cs, subType, subConstIdent, arena, shadowedLocals) : nullptr);
        while(shadowedLocals.size() > savedCaseShadow)
            shadowedLocals.pop_back();
    }

    dst->parallelNeedsGpuFlush = src.parallelNeedsGpuFlush;
    dst->parallelDependencies.reserve(src.parallelDependencies.size());
    for(const MStringView dep : src.parallelDependencies)
        dst->parallelDependencies.push_back(dep);

    dst->cppNamespace = src.cppNamespace;
    dst->cppExportName = src.cppExportName;
    dst->requiredHeader = src.requiredHeader;
    dst->slangExportName = src.slangExportName;
    dst->slangRequiredHeader = src.slangRequiredHeader;
    dst->importedTopInclude = src.importedTopInclude;
    dst->importedSourceFile = src.importedSourceFile;
    dst->shaderOptLevel = src.shaderOptLevel;
    dst->shaderDefines.reserve(src.shaderDefines.size());
    for(const ShaderDefineAxis& sd : src.shaderDefines){
        dst->shaderDefines.emplace_back(arena);
        ShaderDefineAxis& copySd = dst->shaderDefines.back();
        copySd.name = sd.name;
        copySd.values.reserve(sd.values.size());
        for(const MStringView val : sd.values)
            copySd.values.push_back(val);
    }
    dst->gpuNumThreads = src.gpuNumThreads;
    for(usize axis = 0u; axis < 3u; ++axis){
        if(src.gpuNumThreadExprs[axis])
            dst->gpuNumThreadExprs[axis] = CloneExprImpl(*src.gpuNumThreadExprs[axis], subType, subConstIdent, arena, shadowedLocals);
    }
    dst->gpuWaveSizeText = src.gpuWaveSizeText;
    if(src.gpuWaveSizeExpr)
        dst->gpuWaveSizeExpr = CloneExprImpl(*src.gpuWaveSizeExpr, subType, subConstIdent, arena, shadowedLocals);
    dst->gpuWaveSize = src.gpuWaveSize;
    dst->parallelCore = src.parallelCore;
    dst->parallelPriority = src.parallelPriority;
    dst->diagnosticKind = src.diagnosticKind;
    dst->loopHint = src.loopHint;
    dst->loopUnrollCount = src.loopUnrollCount;
    dst->branchHint = src.branchHint;
    dst->specConstId = src.specConstId;
    dst->isSpecConst = src.isSpecConst;
    dst->isConst = src.isConst;
    dst->isGroupShared = src.isGroupShared;
    dst->isCtorInit = src.isCtorInit;
    dst->isEssential = src.isEssential;
    dst->isImported = src.isImported;
    dst->isExtern = src.isExtern;
    dst->isSlangExtern = src.isSlangExtern;
    dst->hasGpuNumThreads = src.hasGpuNumThreads;
    dst->gpuHasWaveSize = src.gpuHasWaveSize;
    dst->hasGpuCpuThreshold = src.hasGpuCpuThreshold;
    dst->gpuCpuThresholdParallel = src.gpuCpuThresholdParallel;
    dst->hasShaderOpt = src.hasShaderOpt;
    dst->gpuForUsesGraphPass = src.gpuForUsesGraphPass;
    dst->gpuForHasCpuConsumer = src.gpuForHasCpuConsumer;
    dst->gpuForUsesCpuTaskScope = src.gpuForUsesCpuTaskScope;
    dst->gpuForUsesGraphScope = src.gpuForUsesGraphScope;
    dst->gpuForUsesBatch = src.gpuForUsesBatch;
    dst->gpuForCpuAccessible = src.gpuForCpuAccessible;
    dst->gpuForIsRange = src.gpuForIsRange;
    dst->gpuForIsIndirect = src.gpuForIsIndirect;
    dst->gpuForRangeArgMerged = src.gpuForRangeArgMerged;
    dst->noParamSpill = src.noParamSpill;
    dst->isSynthesizedAxisDecl = src.isSynthesizedAxisDecl;

    if(src.kind == StmtKind::VarDecl && !src.name.empty())
        shadowedLocals.push_back(src.name);

    return dst;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline Expr* CloneExprAst(MetaArena& arena, const Expr& src){
    MVector<MStringView> shadowed(arena);
    const auto subType = [&arena](const TypeRef* const t) -> TypeRef*{ return CloneTypeRef(arena, t); };
    const auto subConst = [](MStringView, Span<const MStringView>) -> Expr*{ return nullptr; };
    return AstCloneDetail::CloneExprImpl(src, subType, subConst, arena, shadowed);
}

[[nodiscard]] inline Stmt* CloneStmtAst(MetaArena& arena, const Stmt& src){
    MVector<MStringView> shadowed(arena);
    const auto subType = [&arena](const TypeRef* const t) -> TypeRef*{ return CloneTypeRef(arena, t); };
    const auto subConst = [](MStringView, Span<const MStringView>) -> Expr*{ return nullptr; };
    return AstCloneDetail::CloneStmtImpl(src, subType, subConst, arena, shadowed);
}

template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] inline Expr* CloneExprAstWithSubstitution(
    const Expr& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MetaArena& arena,
    MVector<MStringView>& shadowedLocals
){
    return AstCloneDetail::CloneExprImpl(src, subType, subConstIdent, arena, shadowedLocals);
}

template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] inline Stmt* CloneStmtAstWithSubstitution(
    const Stmt& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MetaArena& arena,
    MVector<MStringView>& shadowedLocals
){
    return AstCloneDetail::CloneStmtImpl(src, subType, subConstIdent, arena, shadowedLocals);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

