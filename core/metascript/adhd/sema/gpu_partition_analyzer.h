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

struct GpuPipelineMergedParam{
    ParamPassingMode::Enum mode = ParamPassingMode::None;
    const TypeRef* type = nullptr;
    MStringView name;
    SourceSpan span;
    GpuHandleKind::Enum handleKind = GpuHandleKind::None;
    b8 isGloballyCoherent = false;

    GpuPipelineMergedParam() = default;
    GpuPipelineMergedParam(const ParamDecl& param, const SymbolTable& symbols)noexcept;

    void setType(const TypeRef* resolvedType, const SymbolTable& symbols)noexcept;
};

struct GpuPipelineParamLayout{
    usize byteSize = 0u;
    usize fieldAlignment = 1u;
};

struct GpuHandleLeafOptions{
    b8 writableOnly = false;
    b8 bufferOrSpanOnly = false;
    b8 includePtr = true;
    b8 skipConstFields = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuNumericRequirements{
    b8 needsFloat64 = false;
    b8 needsInt8 = false;
    b8 needsStorageBuffer8BitAccess = false;
    b8 needsUniformAndStorageBuffer8BitAccess = false;
    b8 needsUniformAndStorageBuffer16BitAccess = false;
};

struct CpuRunnerHelperSpec{
    const MethodDecl* method = nullptr;
    Span<const TypeArg> templateArgs{};
};


class GpuPartitionAnalyzer final{
public:
    static constexpr usize s_MaxGpuPushConstantBytes = 128u;


public:
    static void Analyze(TranslationUnit& unit, MetaArena& arena, const SymbolTable& symbols);
    static void CollectCppIncludes(TranslationUnit& unit, MetaArena& arena, const SymbolTable& symbols);

    [[nodiscard]] static b8 ComputeGpuTypeLayout(
        usize& outSize,
        usize& outAlign,
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        GpuDataLayoutKind::Enum layoutKind,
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

    [[nodiscard]] static u8 ComputeThreadgroupDim(const MethodDecl& method)noexcept;

    [[nodiscard]] static b8 ValidateGpuTypeAbiLayout(
        MString& outReason,
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        GpuDataLayoutKind::Enum layoutKind,
        b8 checkTailStride = true,
        u32 depth = 0u
    );

    [[nodiscard]] static b8 CanEmitInterfaceStateHelpers(
        const ClassDecl& decl,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 IsCpuRunnerTemplatedParamType(
        const TypeRef& typeRef,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 AreTemplateArgSpansEqual(
        Span<const TypeArg> a,
        Span<const TypeArg> b,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 ContainsGpuHandleFieldWithOptions(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        GpuHandleLeafOptions opts,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static b8 ContainsGpuHandleField(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        b8 writableOnly,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static b8 ContainsGpuBufferOrSpanHandle(
        const TypeRef& typeRef,
        const SymbolTable& symbols,
        u32 depth = 0u
    )noexcept;

    [[nodiscard]] static b8 IsGpuHandleStructType(
        const TypeRef& typeRef,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 GpuHelperReturnsMutable(const MethodDecl& helper, const ClassDecl* ownerPipeline, const SymbolTable& symbols)noexcept;
    [[nodiscard]] static b8 NeedsCpuRunnerStruct(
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

    [[nodiscard]] static b8 SupportsCpuKernelRun(
        const MethodDecl& kernel,
        const SymbolTable& symbols,
        Span<const TemplateParamDecl> activeTemplateParams = {},
        Span<const TypeArg> activeTemplateArgs = {},
        MVector<CpuRunnerHelperSpec>* outCpuHelpers = nullptr,
        MString* failure = nullptr
    )noexcept;

    [[nodiscard]] static b8 SupportsCpuPipelineComputeRun(
        const ClassDecl& pipeline,
        const SymbolTable& symbols,
        Span<const TemplateParamDecl> activeTemplateParams = {},
        Span<const TypeArg> activeTemplateArgs = {},
        MVector<CpuRunnerHelperSpec>* outCpuHelpers = nullptr,
        MString* failure = nullptr
    )noexcept;

    [[nodiscard]] static b8 SupportsCpuMethodBody(
        const ClassDecl& ownerClass,
        const MethodDecl& method,
        const SymbolTable& symbols,
        Span<const TemplateParamDecl> activeTemplateParams = {},
        Span<const TypeArg> activeTemplateArgs = {}
    )noexcept;

    [[nodiscard]] static b8 CpuRunnerHasGroupShared(
        const MethodDecl& callable,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline = nullptr
    )noexcept;

    [[nodiscard]] static GpuNumericRequirements CpuRunnerNumericRequirements(
        const MethodDecl& callable,
        const SymbolTable& symbols,
        const ClassDecl* ownerPipeline,
        Span<const TypeArg> templateArgs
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

    [[nodiscard]] static b8 InitializerUsesKernelIndices(
        const TypeRef* type, const MethodDecl* ctor, const Expr* initializer, Span<const Expr* const> args, const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 CpuRunnerUsesWaves(
        const MethodDecl& callable,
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

    [[nodiscard]] static b8 CallableNeedsWrappedCpuHelper(
        const MethodDecl& fn,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static b8 IsGpuPushConstantPassableType(
        MStringView& outError,
        const TypeRef& typeRef,
        const SymbolTable& symbols,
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

    [[nodiscard]] static b8 IsGpuPipelinePushParam(
        const ClassDecl& pipeline,
        const MethodDecl& stageMethod,
        const usize paramIndex,
        const ParamDecl& param,
        const SymbolTable& symbols
    )noexcept{
        return param.type != nullptr && !param.isShaderRecord && !IsGpuPipelineStageIoParam(pipeline, stageMethod, paramIndex, param, symbols);
    }

    [[nodiscard]] static MStringView EffectivePipelineStageName(const MethodDecl& method)noexcept{
        return !method.shaderStage.empty() ? method.shaderStage : method.name;
    }

    [[nodiscard]] static constexpr b8 IsRayTracingStageName(const MStringView stageName)noexcept{
        return stageName == "raygeneration" || stageName == "miss" || stageName == "closesthit" || stageName == "anyhit" || stageName == "intersection" || stageName == "callable";
    }

    [[nodiscard]] static const MethodDecl* FindGpuPipelineMethodByName(
        const ClassDecl& pipeline,
        MStringView methodName
    )noexcept;

    [[nodiscard]] static const MethodDecl* FindGpuPipelineStageMethod(
        const ClassDecl& pipeline,
        MStringView stageName
    )noexcept;

    [[nodiscard]] static const MethodDecl* FindGpuPipelinePatchConstantMethod(
        const ClassDecl& pipeline
    )noexcept;

    [[nodiscard]] static const TypeRef* FindGpuPipelineMeshOutputElementType(
        const ClassDecl& pipeline,
        MStringView outputWrapperName,
        const SymbolTable& symbols
    )noexcept;

    [[nodiscard]] static const ClassDecl* FindGpuPipelineVertexInputClass(
        const ClassDecl& pipeline,
        const SymbolTable& symbols
    )noexcept;

    template<typename Fn>
    static void ForEachGpuPipelineStage(
        const ClassDecl& pipeline,
        Fn&& fn,
        const b8 includePatchConstant = false
    ){
        for(const ClassDecl::GpuPipelineStageBorrow& borrow : pipeline.borrowedStages){
            if(!borrow.resolvedTarget || !borrow.resolvedMethod)
                continue;
            const MStringView stageName = !borrow.resolvedStageName.empty()
                ? borrow.resolvedStageName
                : EffectivePipelineStageName(*borrow.resolvedMethod);
            fn(*borrow.resolvedTarget, *borrow.resolvedMethod, stageName);
        }
        const MethodDecl* const patchConstMethod = includePatchConstant ? FindGpuPipelinePatchConstantMethod(pipeline) : nullptr;
        for(const MethodDecl* m : pipeline.methods){
            const b8 isPublicStage = m && m->access == AccessSpecifier::Public && !m->isConstructor && !m->isDestructor && !m->isOperator;
            const b8 isPatchConst = includePatchConstant && m && (m == patchConstMethod);
            if(!isPublicStage && !isPatchConst)
                continue;
            fn(pipeline, *m, EffectivePipelineStageName(*m));
        }
    }

    static void CollectGpuPipelineMergedParams(
        const ClassDecl& pipeline,
        const SymbolTable& symbols,
        MVector<GpuPipelineMergedParam>& outParams
    );

    static void CollectGpuLaunchParams(
        MVector<GpuPipelineMergedParam>& outParams,
        const MethodDecl* kernel,
        const ClassDecl* pipeline,
        Expr::GpuKernelCallKind::Enum kind,
        const SymbolTable& symbols,
        Span<const TemplateParamDecl> templateParams = {},
        Span<const TypeArg> templateArgs = {}
    );

    [[nodiscard]] static b8 ComputeGpuPipelineParamLayout(
        Span<const GpuPipelineMergedParam> params,
        const SymbolTable& symbols,
        GpuPipelineParamLayout& outLayout,
        MVector<usize>* outOffsets = nullptr
    );

    static void CollectReferencedSpecConstDecls(
        const MethodDecl* kernel,
        const ClassDecl* pipeline,
        const SymbolTable& symbols,
        MetaArena& arena,
        MVector<const Stmt*>& outDecls
    );

    [[nodiscard]] static b8 GlobalConstDependsOnSpecConst(
        const Stmt& gc,
        const SymbolTable& symbols,
        MetaArena& arena
    )noexcept;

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

