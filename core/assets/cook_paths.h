// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "cook_metadata.h"
#include "script_nickname_index.h"

#include <global/expected.h>
#include <global/filesystem/operations_file_io.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AssetRootDuplicatePolicy{
    enum Enum : u8{
        ExactText,
        HostFilesystem
    };
};

namespace AssetRootResolutionFailure{
    enum Enum : u8{
        ResolvePath,
        InspectInput
    };
};

struct AssetRootResolutionError{
    Path inputPath;
    usize sourceIndex;
    AssetRootResolutionFailure::Enum reason;
    ErrorCode error;
};

struct ResolvedCookPaths{
    Path repoRoot;
    CookVector<ResolvedAssetRoot> assetRoots;
    CookVector<Path> logicRoots;
    CookVector<Path> subsystemRoots;
    CookVector<Path> shaderRoots;
    CookVector<Path> shaderSources;
    Path outputDirectory;
    Path cacheDirectory;


public:
    explicit ResolvedCookPaths(CookArena& arena)noexcept
        : repoRoot(arena)
        , assetRoots(arena)
        , logicRoots(arena)
        , subsystemRoots(arena)
        , shaderRoots(arena)
        , shaderSources(arena)
        , outputDirectory(arena)
        , cacheDirectory(arena)
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookVirtualAssetPath(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView name){
    ScratchArena scratch(Name("ResolveCookVirtualAssetPath"));
    const auto path = ResolveVirtualAssetPath(paths.assetRoots, name, paths.repoRoot.arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

[[nodiscard]] Expected<CookVector<ResolvedAssetRoot>, AssetRootResolutionError> ResolveAssetRoots(const Path& repoRoot, Span<const CookString> sources, b8 inferFromInputs, AssetRootDuplicatePolicy::Enum duplicatePolicy, ScratchArena& scratchArena);
[[nodiscard]] Expected<CookVector<Path>, AssetRootResolutionError> ResolveScriptRoots(const Path& repoRoot, Span<const CookString> specs, ScratchArena& scratchArena);

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveLogicNicknameFromRoots(ArenaT& arena, const Span<const Path> logicRoots, const AStringView nickname){
    if(logicRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveLogicNicknameFromRoots"));
    const auto path = ResolveAttributedScriptPath(logicRoots, "logic", nickname, logicRoots[0].arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveLogicNicknameByNameFromRoots(ArenaT& arena, const Span<const Path> logicRoots, const Name nickname){
    if(logicRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveLogicNicknameByNameFromRoots"));
    const auto path = ResolveAttributedScriptPathByName(logicRoots, "logic", nickname, logicRoots[0].arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookLogicNickname(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView nickname){
    return ResolveLogicNicknameFromRoots(arena, paths.logicRoots, nickname);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookLogicNicknameByName(ArenaT& arena, const ResolvedCookPaths& paths, const Name nickname){
    return ResolveLogicNicknameByNameFromRoots(arena, paths.logicRoots, nickname);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveSubsystemNicknameFromRoots(ArenaT& arena, const Span<const Path> subsystemRoots, const AStringView nickname){
    if(subsystemRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveSubsystemNicknameFromRoots"));
    const auto path = ResolveAttributedScriptPath(subsystemRoots, "subsystem", nickname, subsystemRoots[0].arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveSubsystemNicknameByNameFromRoots(ArenaT& arena, const Span<const Path> subsystemRoots, const Name nickname){
    if(subsystemRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveSubsystemNicknameByNameFromRoots"));
    const auto path = ResolveAttributedScriptPathByName(subsystemRoots, "subsystem", nickname, subsystemRoots[0].arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookSubsystemNickname(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView nickname){
    return ResolveSubsystemNicknameFromRoots(arena, paths.subsystemRoots, nickname);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookSubsystemNicknameByName(ArenaT& arena, const ResolvedCookPaths& paths, const Name nickname){
    return ResolveSubsystemNicknameByNameFromRoots(arena, paths.subsystemRoots, nickname);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveShaderAttributeFromRoots(ArenaT& arena, const Span<const Path> shaderRoots, const AStringView attributeName, const AStringView nickname){
    if(shaderRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveShaderAttributeFromRoots"));
    const auto path = ResolveAttributedScriptPath(shaderRoots, attributeName, nickname, shaderRoots[0].arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveShaderAttributeByNameFromRoots(ArenaT& arena, const Span<const Path> shaderRoots, const AStringView attributeName, const Name nickname){
    if(shaderRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveShaderAttributeByNameFromRoots"));
    const auto path = ResolveAttributedScriptPathByName(shaderRoots, attributeName, nickname, shaderRoots[0].arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookShaderAttribute(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView attributeName, const AStringView nickname){
    return ResolveShaderAttributeFromRoots(arena, paths.shaderRoots, attributeName, nickname);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookShaderAttributeByName(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView attributeName, const Name nickname){
    return ResolveShaderAttributeByNameFromRoots(arena, paths.shaderRoots, attributeName, nickname);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<Vector<::Path<ArenaT>, ArenaT>> CollectShaderAttributesFromRoots(ArenaT& arena, const Span<const Path> shaderRoots, const AStringView attributeName){
    if(shaderRoots.empty())
        return Vector<::Path<ArenaT>, ArenaT>(arena);
    ScratchArena scratch(Name("CollectShaderAttributesFromRoots"));
    const auto paths = CollectAttributedScriptPaths(shaderRoots, attributeName, shaderRoots[0].arena(), scratch);
    if(!paths)
        return MakeUnexpected(Failure{});
    Vector<::Path<ArenaT>, ArenaT> result(arena);
    result.reserve(paths->size());
    for(const Path& path : *paths)
        result.emplace_back(arena, path);
    return result;
}

template<typename ArenaT>
[[nodiscard]] inline Expected<Vector<::Path<ArenaT>, ArenaT>> CollectCookShaderAttributes(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView attributeName){
    return CollectShaderAttributesFromRoots(arena, paths.shaderRoots, attributeName);
}

[[nodiscard]] inline b8 HasLogicNicknameInRoots(const Span<const Path> logicRoots, const AStringView nickname){
    return HasAttributedScriptNickname(logicRoots, "logic", nickname);
}

[[nodiscard]] inline b8 HasLogicNicknameByNameInRoots(const Span<const Path> logicRoots, const Name nickname){
    return HasAttributedScriptNicknameByName(logicRoots, "logic", nickname);
}

[[nodiscard]] inline b8 ContainsAnyLogicNicknameInText(const Span<const Path> logicRoots, const AStringView rawText){
    return ContainsAnyLogicNicknameToken(logicRoots, rawText);
}

[[nodiscard]] inline b8 IsValidScriptNicknameText(const AStringView nickname)noexcept{
    return IsValidScriptNickname(nickname);
}

[[nodiscard]] inline b8 IsReservedScriptNickname(const Name nickname)noexcept{
    return IsReservedScriptNicknameName(nickname);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

