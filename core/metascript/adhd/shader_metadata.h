// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast/ast_decl.h"

#include <core/metascript/attribute_parser.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct ShaderStageMappingInfo{
    MStringView slangStage;
    MStringView archiveStage;
    MStringView shaderAssetType;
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
    MString slangStage;
    MString shaderAssetType;
    MString entryPoint;
    MString sourcePath;
    MString optimizationLevel;
    MVector<ExtractedShaderDefine> defines;


public:
    explicit ExtractedShaderEntry(MetaArena& arena)noexcept
        : name(arena)
        , stage(arena)
        , slangStage(arena)
        , shaderAssetType(arena)
        , entryPoint(arena)
        , sourcePath(arena)
        , optimizationLevel(arena)
        , defines(arena)
    {}
};

class ShaderMetadataExtractor final{
public:
    [[nodiscard]] static const ShaderStageMappingInfo* LookupStageMapping(MStringView slangStage)noexcept;
    [[nodiscard]] static b8 IsValidStageName(MStringView slangStage)noexcept;
    [[nodiscard]] static b8 IsValidOptimizationLevel(MStringView optLevel)noexcept;
    [[nodiscard]] static b8 IsReservedShaderDefineName(MStringView name)noexcept;
    [[nodiscard]] static b8 IsValidShaderDefineValue(MStringView value)noexcept;
    [[nodiscard]] static b8 IsShaderCookAttributeName(MStringView attrName)noexcept;

    [[nodiscard]] static b8 TryParseCookAttribute(
        const ParsedAttribute& attr,
        ShaderCookAttrs& attrs,
        MetaArena& arena,
        MString& outErrorMsg,
        b8& outMatched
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
        MVector<ParseError>& outErrors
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

    [[nodiscard]] static MString FormatShaderIdsAdhd(
        Span<const ExtractedShaderEntry> entries,
        MetaArena& arena,
        MVector<ParseError>* outErrors = nullptr
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

