// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuPipelineMergedParam{
    ParamPassingMode::Enum mode = ParamPassingMode::None;
    const TypeRef* type = nullptr;
    MStringView name;
    SourceSpan span;
    b8 isGpuSpan = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class GpuPartitionAnalyzer final{
public:
    static void Analyze(TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena);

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

    static void CollectGpuPipelineMergedParams(
        const ClassDecl& pipeline,
        const SymbolTable& symbols,
        MVector<GpuPipelineMergedParam>& outParams
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
