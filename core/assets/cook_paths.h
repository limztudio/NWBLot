// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "cook_metadata.h"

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
[[nodiscard]] Expected<Path> ResolveVirtualLogicPath(Span<const ResolvedAssetRoot> logicRoots, AStringView virtualPath, AssetArena& arena, Alloc::ScratchArena& scratchArena);
[[nodiscard]] Expected<Path> ResolveVirtualSubsystemPath(Span<const ResolvedAssetRoot> subsystemRoots, AStringView virtualPath, AssetArena& arena, Alloc::ScratchArena& scratchArena);

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveVirtualLogicPathFromRoots(ArenaT& arena, const Span<const ResolvedAssetRoot> logicRoots, const AStringView virtualPath){
    if(logicRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveVirtualLogicPathFromRoots"));
    const auto path = ResolveVirtualLogicPath(logicRoots, virtualPath, logicRoots[0].path.arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookLogicPath(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView virtualPath){
    return ResolveVirtualLogicPathFromRoots(arena, paths.logicRoots, virtualPath);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveVirtualSubsystemPathFromRoots(ArenaT& arena, const Span<const ResolvedAssetRoot> subsystemRoots, const AStringView virtualPath){
    if(subsystemRoots.empty())
        return MakeUnexpected(Failure{});
    ScratchArena scratch(Name("ResolveVirtualSubsystemPathFromRoots"));
    const auto path = ResolveVirtualSubsystemPath(subsystemRoots, virtualPath, subsystemRoots[0].path.arena(), scratch);
    if(!path)
        return MakeUnexpected(Failure{});
    return ::Path<ArenaT>(arena, *path);
}

template<typename ArenaT>
[[nodiscard]] inline Expected<::Path<ArenaT>> ResolveCookSubsystemPath(ArenaT& arena, const ResolvedCookPaths& paths, const AStringView virtualPath){
    return ResolveVirtualSubsystemPathFromRoots(arena, paths.subsystemRoots, virtualPath);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

