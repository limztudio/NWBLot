// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuDataLayoutKind{
    enum Enum : u8{
        Scalar,
        Std430,
        Std140,
    };
};

namespace GpuComputeSemanticKind{
    enum Enum : u8{
        None,
        DispatchThreadId,
        GroupId,
        GroupThreadId,
        GroupIndex,
    };
};

struct GpuPipelineMergedParam{
    ParamPassingMode::Enum mode = ParamPassingMode::None;
    const TypeRef* type = nullptr;
    MStringView name;
    SourceSpan span;
    GpuHandleKind::Enum handleKind = GpuHandleKind::None;
    b8 isRowMajor = false;
    b8 isGloballyCoherent = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuPartitionAnalyzer final{
public:
    static constexpr usize s_MaxGpuPushConstantBytes = 128u;

    [[nodiscard]] static CookTimeDeferMode ComputeCookDeferredDeclarations(
        TranslationUnit& unit,
        const SymbolTable& symbols,
        MetaArena& arena,
        CookTimeDeferMode requestedDeferMode,
        b8 allowAutoDefer,
        b8 isStandaloneShaderSource
    );

    static void Analyze(TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena);

    [[nodiscard]] static b8 ComputeGpuTypeLayout(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        GpuDataLayoutKind::Enum layoutKind,
        usize& outSize,
        usize& outAlign,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static usize ComputeGpuKernelParamsByteSize(
        const MethodDecl& kernel,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static usize ComputeGpuPipelineParamsByteSize(
        const ClassDecl& pipeline,
        const SymbolTable& symbols,
        MetaArena& arena
    );

    [[nodiscard]] static b8 ValidateGpuStructAbiLayout(
        const ClassDecl& cls,
        const SymbolTable& symbols,
        GpuDataLayoutKind::Enum layoutKind,
        MString& outReason
    );

    [[nodiscard]] static GpuComputeSemanticKind::Enum ClassifyGpuComputeSemantic(MStringView semantic)noexcept;

    [[nodiscard]] static b8 SupportsCpuKernelRun(
        const MethodDecl& kernel,
        const SymbolTable& symbols,
        MVector<const MethodDecl*>* outCpuHelpers = nullptr
    )noexcept;

    [[nodiscard]] static b8 SupportsCpuPipelineComputeRun(
        const ClassDecl& pipeline,
        const SymbolTable& symbols,
        MVector<const MethodDecl*>* outCpuHelpers = nullptr
    )noexcept;

    [[nodiscard]] static b8 CpuRunnerHasGroupShared(
        const MethodDecl& callable,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 CpuRunnerUsesGroupSync(
        const MethodDecl& callable,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 CpuRunnerUsesWaveSync(
        const MethodDecl& callable,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 StatementsContainWaveSync(
        Span<const Stmt* const> stmts,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 StmtContainsWaveSync(
        const Stmt& stmt,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 ExprContainsWaveSync(
        const Expr& expr,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 CpuRunnerUsesWorkgroupCoords(
        const MethodDecl& callable,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 CpuHelperNeedsCoroutine(
        const MethodDecl& helper,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static b8 ContainsGpuHandleField(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        b8 writableOnly,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static b8 IsGpuHandleStructType(
        const TypeRef& typeRef,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 AreAllGpuHandleFieldsCpuCompatible(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static b8 HasCpuRunnerTemplatedStructParam(
        const MethodDecl& kernel,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 HasCpuRunnerTemplatedStructParam(
        const ClassDecl& pipeline,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static u32 CountGpuHandleLeaves(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static b8 IsGpuPushConstantPassableType(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        MStringView& outError,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static b8 IsValidGpuKernelParam(
        const TypeRef& typeRef,
        ParamPassingMode::Enum mode,
        const SymbolTable& symbols,
        MStringView& outError
    )noexcept;

    [[nodiscard]] static b8 IsGpuPipelineStageIoParam(
        const ClassDecl& pipeline,
        const MethodDecl& stageMethod,
        usize paramIndex,
        const ParamDecl& param,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static const MethodDecl* FindGpuPipelineStageMethod(
        const ClassDecl& pipeline,
        MStringView stageName
    )noexcept;

    [[nodiscard]] static const ClassDecl* FindGpuPipelineVertexInputClass(
        const ClassDecl& pipeline,
        const SymbolTable& symbols
    )noexcept;

    static void CollectGpuPipelineMergedParams(
        const ClassDecl& pipeline,
        const SymbolTable& symbols,
        MVector<GpuPipelineMergedParam>& outParams
    );

    [[nodiscard]] static b8 ValidateGpuRecursion(
        const TranslationUnit& unit,
        const SymbolTable& symbols,
        MetaArena& arena,
        MVector<ParseError>& errors
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

