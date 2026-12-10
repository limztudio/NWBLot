// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_stmt.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_ast_clone{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] Stmt* CloneStmtImpl(
    MetaArena& arena,
    const Stmt& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MVector<MStringView>& shadowedLocals
);

template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] Expr* CloneExprImpl(
    MetaArena& arena,
    const Expr& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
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
        dst->lhs = CloneExprImpl(arena, *src.lhs, subType, subConstIdent, shadowedLocals);
    if(src.rhs)
        dst->rhs = CloneExprImpl(arena, *src.rhs, subType, subConstIdent, shadowedLocals);
    dst->targetType = subType(src.targetType);
    dst->callTemplateArgs.reserve(src.callTemplateArgs.size());
    for(const TypeArg& ta : src.callTemplateArgs){
        TypeArg copyTa;
        copyTa.type = subType(ta.type);
        copyTa.constantExpr = ta.constantExpr ? CloneExprImpl(arena, *ta.constantExpr, subType, subConstIdent, shadowedLocals) : nullptr;
        dst->callTemplateArgs.push_back(copyTa);
    }
    dst->arguments.reserve(src.arguments.size());
    for(const Expr* a : src.arguments)
        dst->arguments.push_back(a ? CloneExprImpl(arena, *a, subType, subConstIdent, shadowedLocals) : nullptr);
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
        dst->lambdaBody.push_back(ls ? CloneStmtImpl(arena, *ls, subType, subConstIdent, shadowedLocals) : nullptr);
    while(shadowedLocals.size() > savedLambdaShadow)
        shadowedLocals.pop_back();
    dst->op = src.op;
    dst->isPostfix = src.isPostfix;
    dst->isMutArg = src.isMutArg;
    dst->useAdhdSwap = src.useAdhdSwap;
    dst->isRetainedArg = src.isRetainedArg;
    return dst;
}

template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] Stmt* CloneStmtImpl(
    MetaArena& arena,
    const Stmt& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MVector<MStringView>& shadowedLocals
){
    Stmt* dst = AllocateAstNode<Stmt>(arena);
    dst->kind = src.kind;
    dst->span = src.span;
    dst->varType = subType(src.varType);
    dst->name = src.name;
    dst->rangeMode = src.rangeMode;

    if(src.expr)
        dst->expr = CloneExprImpl(arena, *src.expr, subType, subConstIdent, shadowedLocals);
    dst->arguments.reserve(src.arguments.size());
    for(const Expr* a : src.arguments)
        dst->arguments.push_back(a ? CloneExprImpl(arena, *a, subType, subConstIdent, shadowedLocals) : nullptr);

    const usize savedInitShadow = shadowedLocals.size();
    if(src.initStmt)
        dst->initStmt = CloneStmtImpl(arena, *src.initStmt, subType, subConstIdent, shadowedLocals);
    if((src.kind == StmtKind::ForRange || src.kind == StmtKind::ParallelForRange) && !src.name.empty())
        shadowedLocals.push_back(src.name);

    if(src.condition)
        dst->condition = CloneExprImpl(arena, *src.condition, subType, subConstIdent, shadowedLocals);
    if(src.stepExpr)
        dst->stepExpr = CloneExprImpl(arena, *src.stepExpr, subType, subConstIdent, shadowedLocals);

    if(src.gpuCommandExpr)
        dst->gpuCommandExpr = CloneExprImpl(arena, *src.gpuCommandExpr, subType, subConstIdent, shadowedLocals);
    if(src.gpuCpuThresholdExpr)
        dst->gpuCpuThresholdExpr = CloneExprImpl(arena, *src.gpuCpuThresholdExpr, subType, subConstIdent, shadowedLocals);
    if(src.gpuShaderVariantExpr)
        dst->gpuShaderVariantExpr = CloneExprImpl(arena, *src.gpuShaderVariantExpr, subType, subConstIdent, shadowedLocals);

    dst->gpuForDim = src.gpuForDim;
    for(usize axis = 0u; axis < 3u; ++axis){
        if(src.gpuForInitStmts[axis])
            dst->gpuForInitStmts[axis] = CloneStmtImpl(arena, *src.gpuForInitStmts[axis], subType, subConstIdent, shadowedLocals);
        if(src.gpuForConditions[axis])
            dst->gpuForConditions[axis] = CloneExprImpl(arena, *src.gpuForConditions[axis], subType, subConstIdent, shadowedLocals);
        if(src.gpuForStepExprs[axis])
            dst->gpuForStepExprs[axis] = CloneExprImpl(arena, *src.gpuForStepExprs[axis], subType, subConstIdent, shadowedLocals);
        if(src.gpuForCounts[axis])
            dst->gpuForCounts[axis] = CloneExprImpl(arena, *src.gpuForCounts[axis], subType, subConstIdent, shadowedLocals);
        if(src.gpuForStarts[axis])
            dst->gpuForStarts[axis] = CloneExprImpl(arena, *src.gpuForStarts[axis], subType, subConstIdent, shadowedLocals);
        if(src.gpuForSteps[axis])
            dst->gpuForSteps[axis] = CloneExprImpl(arena, *src.gpuForSteps[axis], subType, subConstIdent, shadowedLocals);
        dst->gpuForNeedsStartParam[axis] = src.gpuForNeedsStartParam[axis];
        dst->gpuForNeedsStepParam[axis] = src.gpuForNeedsStepParam[axis];
        dst->gpuForInclusiveBound[axis] = src.gpuForInclusiveBound[axis];
    }

    const usize savedBlockShadow = shadowedLocals.size();
    dst->statements.reserve(src.statements.size());
    for(const Stmt* s : src.statements)
        dst->statements.push_back(s ? CloneStmtImpl(arena, *s, subType, subConstIdent, shadowedLocals) : nullptr);
    while(shadowedLocals.size() > savedBlockShadow)
        shadowedLocals.pop_back();

    const usize savedElseShadow = shadowedLocals.size();
    dst->elseStatements.reserve(src.elseStatements.size());
    for(const Stmt* s : src.elseStatements)
        dst->elseStatements.push_back(s ? CloneStmtImpl(arena, *s, subType, subConstIdent, shadowedLocals) : nullptr);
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
        copySc.matchExpr = sc.matchExpr ? CloneExprImpl(arena, *sc.matchExpr, subType, subConstIdent, shadowedLocals) : nullptr;
        const usize savedCaseShadow = shadowedLocals.size();
        copySc.statements.reserve(sc.statements.size());
        for(const Stmt* cs : sc.statements)
            copySc.statements.push_back(cs ? CloneStmtImpl(arena, *cs, subType, subConstIdent, shadowedLocals) : nullptr);
        while(shadowedLocals.size() > savedCaseShadow)
            shadowedLocals.pop_back();
    }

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
    dst->shaderCustomName = src.shaderCustomName;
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
    dst->gpuWaveSizeText = src.gpuWaveSizeText;
    dst->gpuWaveSize = src.gpuWaveSize;
    dst->parallelCore = src.parallelCore;
    dst->parallelPriority = src.parallelPriority;
    dst->diagnosticKind = src.diagnosticKind;
    dst->loopHint = src.loopHint;
    dst->loopUnrollCount = src.loopUnrollCount;
    dst->branchHint = src.branchHint;
    dst->vkConstantId = src.vkConstantId;
    dst->hasVkConstantId = src.hasVkConstantId;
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
    dst->isSynthesizedAxisDecl = src.isSynthesizedAxisDecl;

    if(src.kind == StmtKind::VarDecl && !src.name.empty())
        shadowedLocals.push_back(src.name);

    return dst;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline Expr* CloneExprAst(MetaArena& arena, const Expr& src){
    MVector<MStringView> shadowed(arena);
    const auto subType = [&arena](const TypeRef* const t) -> TypeRef*{ return CloneTypeRef(arena, t); };
    const auto subConst = [](MStringView, Span<const MStringView>) -> Expr*{ return nullptr; };
    return __hidden_adhd_ast_clone::CloneExprImpl(arena, src, subType, subConst, shadowed);
}

[[nodiscard]] inline Stmt* CloneStmtAst(MetaArena& arena, const Stmt& src){
    MVector<MStringView> shadowed(arena);
    const auto subType = [&arena](const TypeRef* const t) -> TypeRef*{ return CloneTypeRef(arena, t); };
    const auto subConst = [](MStringView, Span<const MStringView>) -> Expr*{ return nullptr; };
    return __hidden_adhd_ast_clone::CloneStmtImpl(arena, src, subType, subConst, shadowed);
}

template<typename SubTypeFn, typename SubConstIdentFn>
[[nodiscard]] inline Stmt* CloneStmtAstWithSubstitution(
    MetaArena& arena,
    const Stmt& src,
    SubTypeFn&& subType,
    SubConstIdentFn&& subConstIdent,
    MVector<MStringView>& shadowedLocals
){
    return __hidden_adhd_ast_clone::CloneStmtImpl(arena, src, subType, subConstIdent, shadowedLocals);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
