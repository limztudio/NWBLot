// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_expr.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace StmtKind{
    enum Enum : u8{
        Block,
        VarDecl,
        ExprStmt,
        Return,
        If,
        Switch,
        ForRange,
        ForIndex,
        While,
        DoWhile,
        Break,
        Continue,
        Discard,
        ParallelForRange,
        ParallelForIndex,
        ParallelBlock,
        ParallelCall,
        GpuFor,
        Diagnostic,
    };
};

[[nodiscard]] constexpr b8 IsTerminalJumpStmtKind(const StmtKind::Enum kind)noexcept{
    return kind == StmtKind::Return || kind == StmtKind::Break || kind == StmtKind::Continue;
}

[[nodiscard]] constexpr b8 IsSequentialLoopStmtKind(const StmtKind::Enum kind)noexcept{
    return kind == StmtKind::While || kind == StmtKind::DoWhile || kind == StmtKind::ForRange || kind == StmtKind::ForIndex;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct MethodDecl;

struct SwitchCase{
    Expr* matchExpr = nullptr;
    MVector<Stmt*> statements;
    SourceSpan span;
    b8 isDefault = false;


public:
    explicit SwitchCase(MetaArena& arena)noexcept
        : statements(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuForArgAdaptKind{
    enum Enum : u8{
        None = 0u,
        DualSpan = 1u,
        DualRawRead = 2u,
        DualRawWrite = 3u,
        AutoStageSpan = 4u,
        OwnedDualSpanRead = 5u,
        OwnedDualSpanWrite = 6u,
        OwnedDualRawRead = 7u,
        OwnedDualRawWrite = 8u,
        OwnedDualTextureRead = 9u,
        OwnedDualTextureWrite = 10u,
        AutoStageWriteBackSpan = 11u,
        WriteBackScalar = 12u,
        DualBuffer = 13u,
        DualTextureCube = 14u,
        DualAccelStruct = 15u,
        BareThisValue = 16u,
        WriteBackBool = 17u,
        WriteBackVector = 18u,
    };

    [[nodiscard]] constexpr b8 IsWriteBack(const u8 kind)noexcept{
        return kind == AutoStageWriteBackSpan || kind == WriteBackScalar || kind == WriteBackBool || kind == WriteBackVector;
    }
};

struct GpuForWriteOnlyKind{
    enum Enum : u8{
        None = 0u,
        FullStatic = 1u,
        CheckExtent1D = 2u,
    };
};

struct ShaderDefineAxis{
    MStringView name;
    MVector<MStringView> values;


public:
    explicit ShaderDefineAxis(MetaArena& arena)noexcept
        : values(arena)
    {}
};

struct GpuForWriteBackLink{
    MStringView producer;
    u32 sourceSlot;
    u32 targetSlot;
    const GpuForWriteBackLink* next;
};

struct Stmt{
    StmtKind::Enum kind = StmtKind::Block;
    SourceSpan span;

    MVector<Stmt*> statements;
    MVector<Stmt*> elseStatements;

    TypeRef* varType = nullptr;
    const TypeRef* inferredAutoType = nullptr;
    const MethodDecl* resolvedConstructor = nullptr;
    MStringView name;
    Expr* expr = nullptr;
    Expr* condition = nullptr;
    Expr* stepExpr = nullptr;
    Stmt* initStmt = nullptr;
    MVector<Expr*> arguments;
    Expr* gpuCommandExpr = nullptr;
    MethodDecl* synthesizedGpuKernel = nullptr;
    Array<Stmt*, 3u> gpuForInitStmts{};
    Array<Expr*, 3u> gpuForConditions{};
    Array<Expr*, 3u> gpuForStepExprs{};
    Array<Expr*, 3u> gpuForCounts{};
    Array<Expr*, 3u> gpuForStarts{};
    Array<Expr*, 3u> gpuForSteps{};
    Array<TypeRef*, 3u> gpuForAxisTypes{};
    Array<b8, 3u> gpuForNeedsStartParam{};
    Array<b8, 3u> gpuForNeedsStepParam{};
    Array<b8, 3u> gpuForInclusiveBound{};
    const GpuLaunchOverlapCheck* gpuLaunchOverlapChecks = nullptr;
    MVector<u8> gpuForArgAdaptKind;
    MVector<u8> gpuForArgWriteOnly;
    MVector<u8> gpuForArgVecLanes;
    u8 gpuForDim = 1u;
    const GpuForWriteBackLink* gpuForWriteBackInputs = nullptr;
    b8 gpuForExportsWriteBack = false;
    b8 gpuForKnownNonempty = false;
    b8 gpuForKnownEmpty = false;

    [[nodiscard]] u8 effectiveGpuForDim()const noexcept{
        return (gpuForDim >= 1u && gpuForDim <= 3u) ? gpuForDim : 1u;
    }

    ParamPassingMode::Enum rangeMode = ParamPassingMode::None;
    MVector<SwitchCase> switchCases;
    MVector<MStringView> parallelDependencies;
    b8 parallelNeedsGpuFlush = false;
    MStringView cppNamespace;
    MStringView cppExportName;
    MStringView requiredHeader;
    MStringView slangExportName;
    MStringView slangRequiredHeader;
    MStringView importedTopInclude;
    MStringView importedSourceFile;
    MStringView shaderOptLevel;
    MVector<ShaderDefineAxis> shaderDefines;
    Array<MStringView, 3u> gpuNumThreads{};
    Array<Expr*, 3u> gpuNumThreadExprs{};
    MStringView gpuWaveSizeText;
    Expr* gpuWaveSizeExpr = nullptr;
    u32 gpuWaveSize = 0u;

    ParallelCoreKind::Enum parallelCore = ParallelCoreKind::Any;
    ParallelPriorityKind::Enum parallelPriority = ParallelPriorityKind::Normal;
    DiagnosticKind::Enum diagnosticKind = DiagnosticKind::Assert;
    LoopHintKind::Enum loopHint = LoopHintKind::None;
    MStringView loopUnrollCount;
    BranchHintKind::Enum branchHint = BranchHintKind::None;

    u32 specConstId = 0u;
    b8 isSpecConst = false;
    b8 isConst = false;
    b8 isGroupShared = false;
    b8 isCtorInit = false;
    b8 isEssential = false;
    b8 lowerSwitchToIfChain = false;
    b8 usesScratchArena = false;
    b8 arenaFirstInit = false;
    b8 isImported = false;
    b8 isExtern = false;
    b8 isSlangExtern = false;
    b8 hasGpuNumThreads = false;
    b8 gpuHasWaveSize = false;
    b8 hasGpuCpuThreshold = false;
    b8 gpuCpuThresholdParallel = false;
    b8 hasShaderOpt = false;
    b8 gpuForUsesGraphPass = false;
    b8 gpuForHasCpuConsumer = false;
    b8 gpuForUsesCpuTaskScope = false;
    b8 gpuForUsesGraphScope = false;
    b8 gpuForUsesBatch = false;
    b8 gpuForCpuAccessible = false;
    b8 gpuForIsRange = false;
    b8 gpuForIsIndirect = false;
    b8 gpuForRangeArgMerged = false;
    ParamPassingMode::Enum gpuForRangeElemMode = ParamPassingMode::In;
    b8 isGpuReachable = false;
    b8 isGpuOnly = false;
    b8 noParamSpill = false;
    b8 isSynthesizedAxisDecl = false;
    Expr* gpuCpuThresholdExpr = nullptr;
    Expr* gpuShaderVariantExpr = nullptr;
    Expr* gpuForIndirectBuf = nullptr;
    Expr* gpuForIndirectOffset = nullptr;
    Expr* gpuForRangeExpr = nullptr;
    MStringView gpuForRangeElemName;
    TypeRef* gpuForRangeElemType = nullptr;


public:
    explicit Stmt(MetaArena& arena)noexcept
        : statements(arena)
        , elseStatements(arena)
        , arguments(arena)
        , gpuForArgAdaptKind(arena)
        , gpuForArgWriteOnly(arena)
        , gpuForArgVecLanes(arena)
        , switchCases(arena)
        , parallelDependencies(arena)
        , shaderDefines(arena)
    {}

    [[nodiscard]] constexpr b8 isCppExtern()const noexcept{
        return isExtern && (!isSlangExtern || !requiredHeader.empty() || !cppExportName.empty());
    }
};

[[nodiscard]] constexpr b8 IsThisMemberSimpleAssignStmt(const Stmt& stmt, const MStringView expectedFieldName = {})noexcept{
    if(stmt.kind != StmtKind::ExprStmt || !stmt.expr || stmt.expr->kind != ExprKind::Binary || stmt.expr->op != TokenType::Equal)
        return false;
    if(!stmt.expr->lhs || stmt.expr->lhs->kind != ExprKind::ThisMember || stmt.expr->lhs->text.empty())
        return false;
    return expectedFieldName.empty() || stmt.expr->lhs->text == expectedFieldName;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

