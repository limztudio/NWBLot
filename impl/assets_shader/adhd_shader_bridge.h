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
    AString<::ArenaBase> sourcePath;
    ShaderBinaryPayload::ShaderOptimizationLevel::Enum optimizationLevel = ShaderBinaryPayload::ShaderOptimizationLevel::Default;
    Vector<AdhdExtractedShaderDefine, ::ArenaBase> defines;


public:
    explicit AdhdExtractedShaderEntry(::ArenaBase& arena)noexcept
        : name(arena)
        , archiveStage(arena)
        , entryPoint(arena)
        , sourcePath(arena)
        , defines(arena)
    {}
};


[[nodiscard]] AStringView AdhdShaderCompilerVersionTag()noexcept;
[[nodiscard]] AStringView ConfiguredSlangExecutable()noexcept;

[[nodiscard]] b8 ExtractAdhdShaderMetadataWithDefinesViews(
    TStringView sourcePathText,
    TStringView repoRootText,
    Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
);

[[nodiscard]] b8 ExtractAdhdShaderMetadataViews(
    TStringView sourcePathText,
    TStringView repoRootText,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
);

template<typename SourcePathArenaT, typename RepoPathArenaT>
[[nodiscard]] inline b8 ExtractAdhdShaderMetadataWithDefines(
    const ::Path<SourcePathArenaT>& sourcePath,
    const ::Path<RepoPathArenaT>& repoRoot,
    const Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
){
    return ExtractAdhdShaderMetadataWithDefinesViews(sourcePath.native(), repoRoot.native(), defines, outEntries, outErrorMessage);
}

template<typename SourcePathArenaT, typename RepoPathArenaT>
[[nodiscard]] inline b8 ExtractAdhdShaderMetadata(
    const ::Path<SourcePathArenaT>& sourcePath,
    const ::Path<RepoPathArenaT>& repoRoot,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
){
    return ExtractAdhdShaderMetadataWithDefinesViews(
        sourcePath.native(),
        repoRoot.native(),
        Span<const ShaderBinaryPayload::ShaderMacroDefinition>{},
        outEntries,
        outErrorMessage
    );
}

[[nodiscard]] b8 CompileAdhdShaderToSlang(
    const ::Path<::ArenaBase>& sourcePath,
    AStringView entryPoint,
    Span<const ::Path<::ArenaBase>> includeDirectories,
    Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    AString<::ArenaBase>& outSlangSource,
    b8& outUsesRayQuery,
    AString<::ArenaBase>& outErrorMessage
);

[[nodiscard]] b8 QueryShaderDiskFileStamp(
    const ::Path<::ArenaBase>& filePath,
    u64& outFileSize,
    u64& outMtimeLow,
    u64& outMtimeHigh
)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

