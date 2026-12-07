// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast/ast_decl.h"

#include <core/metascript/attribute_parser.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr MStringView s_Spirv15TargetProfile = "spirv_1_5";
inline constexpr MStringView s_SpvRayQueryCapability = "spvRayQueryKHR";
inline constexpr MStringView s_SpvShaderNonUniformCapability = "spvShaderNonUniformEXT";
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

enum class SourceDirectiveKind : u8{
    Relative = 0u,
    Standard = 1u,
    Macro = 2u,
    Unsupported = 3u,
};

struct ScannedSourceDirective{
    MString name;
    MString rawLine;
    SourceDirectiveKind kind = SourceDirectiveKind::Relative;
    b8 isSlangHeader = false;


public:
    explicit ScannedSourceDirective(MetaArena& arena)noexcept
        : name(arena)
        , rawLine(arena)
    {}
};

struct ShaderStageMappingInfo{
    MStringView slangStage;
    MStringView archiveStage;
};

struct ShaderCookAttrs{
    MStringView stage;
    MStringView optLevel;
    MStringView customName;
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
    b8 isStandaloneShaderStage = false;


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
};

class ShaderMetadataExtractor final{
public:
    [[nodiscard]] static const ShaderStageMappingInfo* LookupStageMapping(MStringView slangStage)noexcept;
    [[nodiscard]] static b8 IsValidStageName(MStringView slangStage)noexcept;
    [[nodiscard]] static b8 IsValidOptimizationLevel(MStringView optLevel)noexcept;
    [[nodiscard]] static b8 IsReservedShaderDefineName(MStringView name, Span<const MStringView> reservedDefines = {})noexcept;
    [[nodiscard]] static b8 IsValidShaderDefineValue(MStringView value)noexcept;
    [[nodiscard]] static b8 IsShaderCookAttributeName(MStringView attrName)noexcept;

    [[nodiscard]] static b8 TryParseNumThreadsAttribute(
        const ParsedAttribute& attr,
        Array<MStringView, 3u>& outNumThreads,
        MStringView& outErrorMsg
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

    [[nodiscard]] static MString FormatGpuForKernelName(
        MetaArena& arena,
        MStringView ownerClassName,
        MStringView callableName,
        SourceSpan span,
        u32 seq
    );

    [[nodiscard]] static MString ComputeDefaultVirtualShaderName(
        MStringView sourceRelPath,
        MStringView entryPointName,
        MetaArena& arena
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

