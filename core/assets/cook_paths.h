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
    CookVector<ResolvedAssetRoot> logicRoots;
    CookVector<ResolvedAssetRoot> subsystemRoots;
    CookVector<Path> shaderSources;
    Path outputDirectory;
    Path cacheDirectory;


public:
    explicit ResolvedCookPaths(CookArena& arena)noexcept
        : repoRoot(arena)
        , assetRoots(arena)
        , logicRoots(arena)
        , subsystemRoots(arena)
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
[[nodiscard]] Expected<CookVector<ResolvedAssetRoot>, AssetRootResolutionError> ResolveLogicRootSpecs(const Path& repoRoot, Span<const CookString> specs, ScratchArena& scratchArena);
[[nodiscard]] Expected<CookVector<ResolvedAssetRoot>, AssetRootResolutionError> ResolveSubsystemRootSpecs(const Path& repoRoot, Span<const CookString> specs, ScratchArena& scratchArena);

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveLogicNicknameFromRoots(ArenaT& arena, const Span<const ResolvedAssetRoot> logicRoots, const AStringView nickname){
    if(logicRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveLogicNicknameFromRoots"));
    const auto path = ResolveScriptNicknamePath(logicRoots, ScriptNicknameKind::Logic, nickname, logicRoots[0].path.arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveLogicNicknameByNameFromRoots(ArenaT& arena, const Span<const ResolvedAssetRoot> logicRoots, const Name nickname){
    if(logicRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveLogicNicknameByNameFromRoots"));
    const auto path = ResolveScriptNicknamePathByName(logicRoots, ScriptNicknameKind::Logic, nickname, logicRoots[0].path.arena(), scratch);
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
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveSubsystemNicknameFromRoots(ArenaT& arena, const Span<const ResolvedAssetRoot> subsystemRoots, const AStringView nickname){
    if(subsystemRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveSubsystemNicknameFromRoots"));
    const auto path = ResolveScriptNicknamePath(subsystemRoots, ScriptNicknameKind::Subsystem, nickname, subsystemRoots[0].path.arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookSubsystemNickname(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView nickname){
    return ResolveSubsystemNicknameFromRoots(arena, paths.subsystemRoots, nickname);
}

[[nodiscard]] inline b8 HasLogicNicknameInRoots(const Span<const ResolvedAssetRoot> logicRoots, const AStringView nickname){
    return HasScriptNickname(logicRoots, ScriptNicknameKind::Logic, nickname);
}

[[nodiscard]] inline b8 HasLogicNicknameByNameInRoots(const Span<const ResolvedAssetRoot> logicRoots, const Name nickname){
    return HasScriptNicknameByName(logicRoots, ScriptNicknameKind::Logic, nickname);
}

[[nodiscard]] inline b8 HasSubsystemNicknameInRoots(const Span<const ResolvedAssetRoot> subsystemRoots, const AStringView nickname){
    return HasScriptNickname(subsystemRoots, ScriptNicknameKind::Subsystem, nickname);
}

[[nodiscard]] inline b8 ContainsAnyLogicNicknameInText(const Span<const ResolvedAssetRoot> logicRoots, const AStringView rawText){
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

