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
    b8 rayQuery = false;
    b8 emitMeshComputeShadow = true;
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

[[nodiscard]] b8 ExtractAdhdShaderMetadataViews(
    TStringView sourcePathText,
    TStringView repoRootText,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
);

template<typename SourcePathArenaT, typename RepoPathArenaT>
[[nodiscard]] inline b8 ExtractAdhdShaderMetadata(
    const ::Path<SourcePathArenaT>& sourcePath,
    const ::Path<RepoPathArenaT>& repoRoot,
    Vector<AdhdExtractedShaderEntry, ::ArenaBase>& outEntries,
    AString<::ArenaBase>& outErrorMessage
){
    return ExtractAdhdShaderMetadataViews(sourcePath.native(), repoRoot.native(), outEntries, outErrorMessage);
}

[[nodiscard]] b8 CompileAdhdShaderToSlang(
    const ::Path<::ArenaBase>& sourcePath,
    Span<const ::Path<::ArenaBase>> includeDirectories,
    Span<const ShaderBinaryPayload::ShaderMacroDefinition> defines,
    AString<::ArenaBase>& outSlangSource,
    AString<::ArenaBase>& outErrorMessage
);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

