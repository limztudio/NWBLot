// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <impl/assets_shader/cook_constants.adhd.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AdhdExtractedShaderDefine{
    AString<::ArenaBase> name;
    Vector<AString<::ArenaBase>, ::ArenaBase> values;


public:
    explicit AdhdExtractedShaderDefine(::ArenaBase& arena)noexcept
        : name(arena)
        , values(arena)
    {}
};

struct AdhdExtractedShaderEntry{
    AString<::ArenaBase> name;
    AString<::ArenaBase> archiveStage;
    AString<::ArenaBase> entryPoint;
    AString<::ArenaBase> meshComputeShadowEntryPoint;
    AString<::ArenaBase> sourcePath;
    ShaderBinaryPayload::ShaderOptimizationLevel::Enum optimizationLevel = ShaderBinaryPayload::ShaderOptimizationLevel::Default;
    Vector<AdhdExtractedShaderDefine, ::ArenaBase> defines;


public:
    explicit AdhdExtractedShaderEntry(::ArenaBase& arena)noexcept
        : name(arena)
        , archiveStage(arena)
        , entryPoint(arena)
        , meshComputeShadowEntryPoint(arena)
        , sourcePath(arena)
        , defines(arena)
    {}
};

struct AdhdScannedSourceDirective{
    AString<::ArenaBase> name;
    AString<::ArenaBase> rawLine;
    ShaderBinaryPayload::IncludeKind::Enum kind = ShaderBinaryPayload::IncludeKind::Relative;
    b8 isSlangHeader = false;


public:
    explicit AdhdScannedSourceDirective(::ArenaBase& arena)noexcept
        : name(arena)
        , rawLine(arena)
    {}
};


[[nodiscard]] AStringView AdhdShaderCompilerVersionTag()noexcept;
[[nodiscard]] AStringView SlangCompilerBuildTag()noexcept;
[[nodiscard]] Span<const AStringView> Spirv15BaselineCapabilities()noexcept;
[[nodiscard]] AStringView SpirvTargetProfileForCapabilities(u32 capabilityMask)noexcept;
void CollectSpirvCapabilitiesForMask(u32 capabilityMask, Vector<AStringView, ::ArenaBase>& outCapabilities);

[[nodiscard]] b8 ScanAdhdShaderSourceDirectives(
    AStringView sourceText,
    Vector<AdhdScannedSourceDirective, ::ArenaBase>& outDirectives
);

[[nodiscard]] b8 ScanAdhdInterfaceDispatchUsages(
    AStringView sourceText,
    Vector<AString<::ArenaBase>, ::ArenaBase>& outInterfaceNames
);

[[nodiscard]] b8 ExtractAdhdInterfaceImplClass(
    const ::Path<::ArenaBase>& sourcePath,
    AStringView targetInterfaceName,
    AString<::ArenaBase>& outClassName,
    AString<::ArenaBase>& outErrorMessage
);

[[nodiscard]] b8 FormatAdhdProgrammaticPipelineEntryPoint(
    AStringView targetName,
    Span<const AStringView> templateArgs,
    AStringView stageName,
    AString<::ArenaBase>& outEntryPoint
);

[[nodiscard]] b8 ExtractAdhdShaderMetadataWithDefinesViews(
    TStringView sourcePathText,
    TStringView repoRootText,
    AStringView virtualSourcePath,
    Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    Span<const AStringView> reservedDefines,
    AStringView meshComputeEmulationDefine,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
);

template<typename SourcePathArenaT, typename RepoPathArenaT>
[[nodiscard]] inline b8 ExtractAdhdShaderMetadataWithDefines(
    const ::Path<SourcePathArenaT>& sourcePath,
    const ::Path<RepoPathArenaT>& repoRoot,
    const AStringView virtualSourcePath,
    const Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    const Span<const AStringView> reservedDefines,
    const AStringView meshComputeEmulationDefine,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
){
    return ExtractAdhdShaderMetadataWithDefinesViews(
        sourcePath.native(),
        repoRoot.native(),
        virtualSourcePath,
        defines,
        reservedDefines,
        meshComputeEmulationDefine,
        outEntries,
        outErrorMessage
    );
}

template<typename SourcePathArenaT, typename RepoPathArenaT>
[[nodiscard]] inline b8 ExtractAdhdShaderMetadata(
    const ::Path<SourcePathArenaT>& sourcePath,
    const ::Path<RepoPathArenaT>& repoRoot,
    const AStringView virtualSourcePath,
    const Span<const AStringView> reservedDefines,
    const AStringView meshComputeEmulationDefine,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
){
    return ExtractAdhdShaderMetadataWithDefinesViews(
        sourcePath.native(),
        repoRoot.native(),
        virtualSourcePath,
        Span<const ShaderBinaryPayload::ShaderMacroDefinition>{},
        reservedDefines,
        meshComputeEmulationDefine,
        outEntries,
        outErrorMessage
    );
}

[[nodiscard]] b8 CompileAdhdShaderToSlang(
    const ::Path<::ArenaBase>& sourcePath,
    AStringView entryPoint,
    Span<const ::Path<::ArenaBase>> includeDirectories,
    Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    Span<const ShaderBinaryPayload::ShaderInterfaceDispatchTable> dispatchTables,
    Span<const ShaderBinaryPayload::ShaderProgrammaticInstantiation> programmaticInstantiations,
    b8 emitOnlyProgrammaticGpuEntrypoints,
    AString<::ArenaBase>& outSlangSource,
    u32& outCapabilityMask,
    b8& outHasExternalIncludes,
    AString<::ArenaBase>& outErrorMessage
);

[[nodiscard]] b8 QueryShaderDiskFileStamp(
    const ::Path<::ArenaBase>& filePath,
    u64& outFileSize,
    u64& outMtimeLow,
    u64& outMtimeHigh
)noexcept;

[[nodiscard]] b8 CompileSlangSourceToSpirv(
    AStringView loweredSlang,
    const ::Path<::ArenaBase>& sourcePath,
    AStringView entryPoint,
    AStringView slangStage,
    Span<const AStringView> compilerArguments,
    Span<const ::Path<::ArenaBase>> includeDirectories,
    Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    b8 defineFinalMacro,
    Vector<u8, ::ArenaBase>& outBytecode,
    AString<::ArenaBase>& outDiagnostics
);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

