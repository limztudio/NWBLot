// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast/ast_decl.h"

#include <core/metascript/attribute_parser.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


interface IIncludeResolver;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ExprParser;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr MStringView s_Spirv15TargetProfile = "spirv_1_5";
inline constexpr MStringView s_Spirv16TargetProfile = "spirv_1_6";
inline constexpr MStringView s_SpvShaderNonUniformCapability = "spvShaderNonUniformEXT";
inline constexpr MStringView s_SpvVulkanMemoryModelCapability = "SPV_KHR_vulkan_memory_model";
inline constexpr MStringView s_SpvReplicatedCompositesCapability = "SPV_EXT_replicated_composites";
inline constexpr Array<MStringView, 8u> s_Spirv15BaselineCapabilities = {{
    "SPV_KHR_non_semantic_info",
    "SPV_GOOGLE_user_type",
    "spvDerivativeControl",
    "spvImageQuery",
    "spvImageGatherExtended",
    "spvSparseResidency",
    "spvMinLod",
    "spvFragmentFullyCoveredEXT",
}};

struct ShaderCapabilityInfo{
    u32 bit = ShaderCapabilityBit::None;
    MStringView slangCapability;
    b8 requiresSpirv16 = false;
    b8 requiresVulkanMemoryModel = false;
};

inline constexpr Array<ShaderCapabilityInfo, 14u> s_ShaderCapabilityTable = {{
    { ShaderCapabilityBit::SpvGroupNonUniform,            "spvGroupNonUniform",            false, false },
    { ShaderCapabilityBit::SpvGroupNonUniformBallot,      "spvGroupNonUniformBallot",      false, false },
    { ShaderCapabilityBit::SpvGroupNonUniformArithmetic,  "spvGroupNonUniformArithmetic",  false, false },
    { ShaderCapabilityBit::SpvGroupNonUniformVote,        "spvGroupNonUniformVote",        false, false },
    { ShaderCapabilityBit::SpvGroupNonUniformShuffle,     "spvGroupNonUniformShuffle",     false, false },
    { ShaderCapabilityBit::SpvInt64Atomics,               "spvInt64Atomics",               false, false },
    { ShaderCapabilityBit::SpvAtomicFloat32AddEXT,        "spvAtomicFloat32AddEXT",        false, false },
    { ShaderCapabilityBit::SpvAtomicFloat32MinMaxEXT,     "spvAtomicFloat32MinMaxEXT",     false, false },
    { ShaderCapabilityBit::SpvRayQueryKHR,                "spvRayQueryKHR",                false, false },
    { ShaderCapabilityBit::SpvRayTracingKHR,              "spvRayTracingKHR",              false, false },
    { ShaderCapabilityBit::SpvShaderInvocationReorderEXT, "spvShaderInvocationReorderEXT", false, false },
    { ShaderCapabilityBit::SpvGroupNonUniformQuad,        "spvGroupNonUniformQuad",        false, false },
    { ShaderCapabilityBit::SpvCooperativeVectorNV,        "spvCooperativeVectorNV",        true,  true  },
    { ShaderCapabilityBit::SpvCooperativeVectorTrainingNV, "spvCooperativeVectorTrainingNV", true, true  },
}};

namespace SourceDirectiveKind{
    enum Enum : u8{
        Relative = 0u,
        Standard = 1u,
        Macro = 2u,
        Unsupported = 3u,
    };
};

struct ScannedSourceDirective{
    MString name;
    MString rawLine;
    SourceDirectiveKind::Enum kind = SourceDirectiveKind::Relative;
    b8 isSlangHeader = false;


public:
    explicit ScannedSourceDirective(MetaArena& arena)noexcept
        : name(arena)
        , rawLine(arena)
    {}
};

class SymbolTable;

struct ShaderStageMappingInfo{
    MStringView slangStage;
    MStringView archiveStage;
};

struct ShaderCookAttrs{
    MStringView optLevel;
    MVector<ShaderDefineAxis> defines;
    b8 hasOpt = false;
    u32 cookAttrLine = 1u;
    u32 cookAttrColumn = 1u;
    b8 hasAnyCookAttr = false;


public:
    explicit ShaderCookAttrs(MetaArena& arena)noexcept
        : defines(arena)
    {}
};

struct ExtractedShaderDefine{
    MString name;
    MVector<MString> values;


public:
    explicit ExtractedShaderDefine(MetaArena& arena)noexcept
        : name(arena)
        , values(arena)
    {}
};

struct ExtractedShaderEntry{
    MString name;
    MString stage;
    MString entryPoint;
    MString meshComputeShadowEntryPoint;
    MString optimizationLevel;
    MVector<ExtractedShaderDefine> defines;


public:
    explicit ExtractedShaderEntry(MetaArena& arena)noexcept
        : name(arena)
        , stage(arena)
        , entryPoint(arena)
        , meshComputeShadowEntryPoint(arena)
        , optimizationLevel(arena)
        , defines(arena)
    {}
};

struct ShaderMetadataOptions{
    Span<const MString> macroDefinitions;
    Span<const MStringView> reservedDefines;
    MStringView meshComputeEmulationDefine;
    IIncludeResolver* includeResolver = nullptr;
};

struct ShaderStageBehaviorAttrs{
    MStringView outputTopology;
    MStringView tessPartitioning;
    MStringView patchConstantFunc;
    MStringView outputControlPointsText;
    MStringView maxTessFactorText;
    MStringView maxVertexCountText;
    MStringView geometryInstanceCountText;
};

struct PreparedVariantAxisInfo{
    MString enumName;
    MStringView defineName;
    MVector<MString> memberNames;
    MVector<MStringView> values;


public:
    explicit PreparedVariantAxisInfo(MetaArena& arena)noexcept
        : enumName(arena)
        , memberNames(arena)
        , values(arena)
    {}
};

class ShaderMetadataExtractor final{
public:
    static void AppendCapitalizedStageName(MString& out, MStringView stageName);
    [[nodiscard]] static b8 IsValidStageName(MStringView slangStage)noexcept;
    [[nodiscard]] static b8 IsShaderCookAttributeName(MStringView attrName)noexcept;

    [[nodiscard]] static b8 TryParseNumThreadsAttribute(
        const ParsedAttribute& attr,
        Array<MStringView, 3u>& outNumThreads,
        MStringView& outErrorMsg
    )noexcept;

    [[nodiscard]] static b8 TryParseCpuThresholdAttribute(
        const ParsedAttribute& attr,
        ExprParser& parser,
        b8& inOutHasThreshold,
        b8& outParallel,
        Expr*& outExpr,
        MStringView& outErrorMsg
    )noexcept;

    [[nodiscard]] static b8 TryParseStageBehaviorAttribute(
        const ParsedAttribute& attr,
        ShaderStageBehaviorAttrs& attrs,
        MStringView& outErrorMsg,
        b8& outMatched
    )noexcept;

    [[nodiscard]] static b8 TryParseCookAttribute(
        const ParsedAttribute& attr,
        ShaderCookAttrs& attrs,
        MetaArena& arena,
        MString& outErrorMsg,
        b8& outMatched,
        Span<const MStringView> reservedDefines = {}
    );

    [[nodiscard]] static b8 ValidateCookAttributes(
        const ShaderCookAttrs& attrs,
        b8 isShaderEntryOwner,
        MString& outErrorMsg,
        u32& outLine,
        u32& outCol
    );

    static void EmitVariantEnumsAndSelectorCpp(
        MString& out,
        Span<const ShaderDefineAxis> defines,
        MetaArena& arena,
        MVector<MString>* outEnumNames = nullptr,
        b8* outOverflow = nullptr
    );

    static void CollectPipelineUnionDefines(
        const ClassDecl& pipeline,
        MVector<ShaderDefineAxis>& outDefines
    );

    static void CollectPipelineStageDefines(
        const ClassDecl& pipeline,
        MStringView stageName,
        MVector<ShaderDefineAxis>& outDefines
    );

    static void CollectPreparedVariantAxes(
        Span<const ShaderDefineAxis> defines,
        MetaArena& arena,
        MVector<PreparedVariantAxisInfo>& outAxes,
        b8* outOverflow = nullptr
    );

    static void CollectPipelinePreparedVariantAxes(
        const ClassDecl& pipeline,
        MetaArena& arena,
        MVector<PreparedVariantAxisInfo>& outAxes,
        b8* outOverflow = nullptr
    );

    static void EmitPipelineVariantEnumsAndSelectorsCpp(
        MString& out,
        const ClassDecl& pipeline,
        MetaArena& arena,
        MVector<MString>* outEnumNames = nullptr,
        b8* outOverflow = nullptr
    );

    [[nodiscard]] static b8 ExtractFromSource(
        MStringView sourceText,
        MStringView sourceRelPath,
        MetaArena& arena,
        MVector<ExtractedShaderEntry>& outEntries,
        MVector<ParseError>& outErrors,
        const ShaderMetadataOptions& options = {}
    );

    [[nodiscard]] static b8 ScanSourceDirectives(
        MStringView sourceText,
        MetaArena& arena,
        MVector<ScannedSourceDirective>& outDirectives
    );

    [[nodiscard]] static b8 ScanInterfaceDispatchUsages(
        MStringView sourceText,
        MetaArena& arena,
        MVector<MString>& outInterfaceNames
    );

    [[nodiscard]] static b8 ExtractInterfaceImplementers(
        MStringView sourceText,
        MStringView targetInterfaceName,
        MetaArena& arena,
        MVector<MString>& outClassNames,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static MString FormatGpuForKernelName(
        MetaArena& arena,
        MStringView ownerClassName,
        MStringView callableName,
        u32 localSeq,
        u32 overloadIndex = 0u
    );

    [[nodiscard]] static u32 ComputeCallableOverloadIndex(
        const TranslationUnit& unit,
        const ClassDecl* ownerClass,
        const MethodDecl& method
    )noexcept;

    [[nodiscard]] static MString ComputeDefaultVirtualShaderName(
        MStringView sourceRelPath,
        MStringView entryPointName,
        MetaArena& arena
    );

    [[nodiscard]] static b8 TryFormatCanonicalGpuTemplateArgs(
        Span<const TypeArg> args,
        MetaArena& arena,
        MString& outCanonicalSig,
        MStringView& outErrorMsg,
        const SymbolTable* symbols = nullptr
    );

    [[nodiscard]] static MString FormatGpuTemplateMangledSuffix(
        MStringView canonicalArgSig,
        MetaArena& arena
    );

    [[nodiscard]] static MString FormatGpuTemplateEntryBase(
        MStringView targetName,
        MStringView mangledSuffix,
        MetaArena& arena
    );

    [[nodiscard]] static MString ResolveGpuTemplateKernelAssetName(
        MStringView instCustomName,
        MStringView mangledEntryBase,
        MStringView sourceRelPath,
        MetaArena& arena
    );

    [[nodiscard]] static MString ResolveGpuTemplatePipelineStageAssetName(
        MStringView instCustomName,
        MStringView mangledEntryBase,
        MStringView stageName,
        MStringView sourceRelPath,
        MetaArena& arena
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

