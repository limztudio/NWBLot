// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cook_paths.h"

#include <global/algorithm.h>
#include <global/filesystem/operations.h>
#include <global/text_trim_parse.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_cook_paths{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr AStringView s_ImplDirectoryName = "impl";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 IsValidVirtualSlashPath(const AStringView text)noexcept{
    if(text.empty() || text.front() == '/' || text.back() == '/')
        return false;
    usize segStart = 0u;
    for(usize i = 0u; i <= text.size(); ++i){
        if(i < text.size() && text[i] == '\\')
            return false;
        if(i == text.size() || text[i] == '/'){
            const AStringView seg = text.substr(segStart, i - segStart);
            if(seg.empty() || seg == "." || seg == "..")
                return false;
            segStart = i + 1u;
        }
    }
    return true;
}

[[nodiscard]] static b8 AsciiPrefixMatchesCanonical(const AStringView fullPath, const AStringView canonicalPrefix)noexcept{
    if(fullPath.size() <= canonicalPrefix.size() + 1u || fullPath[canonicalPrefix.size()] != '/')
        return false;
    for(usize i = 0u; i < canonicalPrefix.size(); ++i){
        if(Canonicalize(fullPath[i]) != canonicalPrefix[i])
            return false;
    }
    return true;
}

[[maybe_unused]] static void CanonicalizeRootIdentity([[maybe_unused]] const AssetRootDuplicatePolicy::Enum duplicatePolicy, [[maybe_unused]] ScratchString& identity)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS)
    if(duplicatePolicy == AssetRootDuplicatePolicy::HostFilesystem)
        CanonicalizeTextInPlace(identity);
#endif
}
#if defined(FOUNDATION_PLATFORM_WINDOWS)
[[nodiscard]] static b8 IsAsciiPath(const TStringView text)noexcept{
    for(const tchar ch : text){
        if(static_cast<u32>(ch) >= 0x80u)
            return false;
    }
    return true;
}

[[nodiscard]] static b8 AsciiRootIdentityEquals(const TStringView lhs, const TStringView rhs, const AssetRootDuplicatePolicy::Enum duplicatePolicy)noexcept{
    if(lhs.size() != rhs.size())
        return false;
    for(usize i = 0u; i < lhs.size(); ++i){
        const tchar left = duplicatePolicy == AssetRootDuplicatePolicy::HostFilesystem ? Canonicalize(lhs[i]) : lhs[i];
        const tchar right = duplicatePolicy == AssetRootDuplicatePolicy::HostFilesystem ? Canonicalize(rhs[i]) : rhs[i];
        if(left != right)
            return false;
    }
    return true;
}
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<CookVector<ResolvedAssetRoot>, AssetRootResolutionError> ResolveAssetRoots(const Path& repoRoot, const Span<const CookString> sources, const b8 inferFromInputs, const AssetRootDuplicatePolicy::Enum duplicatePolicy, ScratchArena& scratchArena){
    CookArena& arena = repoRoot.arena();
    CookVector<ResolvedAssetRoot> roots(arena);
    roots.reserve(sources.size());
    for(usize sourceIndex = 0u; sourceIndex < sources.size(); ++sourceIndex){
        const AStringView source(sources[sourceIndex]);
        auto resolved = ResolveAbsolutePath(arena, repoRoot, source);
        if(!resolved){
            return MakeUnexpected(AssetRootResolutionError{ .inputPath = Path(arena, source), .sourceIndex = sourceIndex, .reason = AssetRootResolutionFailure::ResolvePath, .error = resolved.error(), });
        }
        Path path = Move(*resolved);
        if(inferFromInputs){
            const auto directory = IsDirectory(path);
            if(!directory){
                return MakeUnexpected(AssetRootResolutionError{ .inputPath = Move(path), .sourceIndex = sourceIndex, .reason = AssetRootResolutionFailure::InspectInput, .error = directory.error(), });
            }
            if(!*directory)
                path = Move(path).parentPath();
            ::Path<ScratchArena> ancestor(scratchArena, path);
            while(!ancestor.empty()){
                static_assert(s_AssetsDirectoryName == "assets");
                if(EqualsAsciiIgnoreCase(ancestor.filenameView(), FOUNDATION_TEXT("assets"))){
                    path = Path(arena, ancestor);
                    break;
                }
                if(ancestor.parentPathView() == ancestor.native())
                    break;
                ancestor = Move(ancestor).parentPath();
            }
        }

        b8 duplicate = false;
        b8 needsOwnedComparison = true;
#if defined(FOUNDATION_PLATFORM_WINDOWS)
        b8 allAscii = __hidden_cook_paths::IsAsciiPath(path.native());
        if(allAscii){
            for(const ResolvedAssetRoot& root : roots){
                if(!__hidden_cook_paths::IsAsciiPath(root.path.native())){
                    allAscii = false;
                    break;
                }
            }
        }
        if(allAscii){
            needsOwnedComparison = false;
            for(const ResolvedAssetRoot& root : roots){
                if(__hidden_cook_paths::AsciiRootIdentityEquals(root.path.native(), path.native(), duplicatePolicy)){
                    duplicate = true;
                    break;
                }
            }
        }
#elif !defined(FOUNDATION_UNICODE)
        needsOwnedComparison = false;
        for(const ResolvedAssetRoot& root : roots){
            if(root.path.native() == path.native()){
                duplicate = true;
                break;
            }
        }
#endif
        if(needsOwnedComparison){
            ScratchString identity = PathToString(scratchArena, path);
            __hidden_cook_paths::CanonicalizeRootIdentity(duplicatePolicy, identity);
            for(const ResolvedAssetRoot& root : roots){
                ScratchString existing = PathToString(scratchArena, root.path);
                __hidden_cook_paths::CanonicalizeRootIdentity(duplicatePolicy, existing);
                if(existing == identity){
                    duplicate = true;
                    break;
                }
            }
        }
        if(duplicate)
            continue;

        const b8 isImplRoot = AssetPathsDetail::CanonicalNativeTextEquals(::Path<ScratchArena>(scratchArena, path.parentPathView()).filenameView(), __hidden_cook_paths::s_ImplDirectoryName, scratchArena);
        const AStringView virtualRoot = isImplRoot ? s_EngineVirtualRoot : s_ProjectVirtualRoot;
        roots.emplace_back(Move(path), virtualRoot);
    }
    return roots;
}

Expected<CookVector<ResolvedAssetRoot>, AssetRootResolutionError> ResolveLogicRootSpecs(const Path& repoRoot, const Span<const CookString> specs, [[maybe_unused]] ScratchArena& scratchArena){
    CookArena& arena = repoRoot.arena();
    CookVector<ResolvedAssetRoot> roots(arena);
    roots.reserve(specs.size());
    for(usize sourceIndex = 0u; sourceIndex < specs.size(); ++sourceIndex){
        const AStringView rawSpec = TrimView(AStringView(specs[sourceIndex]));
        const usize eqPos = rawSpec.find('=');
        if(eqPos == AStringView::npos || eqPos == 0u || eqPos + 1u >= rawSpec.size()){
            return MakeUnexpected(AssetRootResolutionError{ .inputPath = Path(arena, rawSpec), .sourceIndex = sourceIndex, .reason = AssetRootResolutionFailure::ResolvePath, .error = {}, });
        }
        AStringView prefix = TrimView(rawSpec.substr(0u, eqPos));
        const AStringView dirText = TrimView(rawSpec.substr(eqPos + 1u));
        while(!prefix.empty() && prefix.back() == '/')
            prefix.remove_suffix(1u);
        if(!__hidden_cook_paths::IsValidVirtualSlashPath(prefix) || dirText.empty() || prefix.size() > ACompactString::s_MaxLength){
            return MakeUnexpected(AssetRootResolutionError{ .inputPath = Path(arena, rawSpec), .sourceIndex = sourceIndex, .reason = AssetRootResolutionFailure::ResolvePath, .error = {}, });
        }
        ACompactString prefixCompact;
        if(!prefixCompact.assign(prefix) || prefixCompact.empty()){
            return MakeUnexpected(AssetRootResolutionError{ .inputPath = Path(arena, rawSpec), .sourceIndex = sourceIndex, .reason = AssetRootResolutionFailure::ResolvePath, .error = {}, });
        }
        auto resolved = ResolveAbsolutePath(arena, repoRoot, dirText);
        if(!resolved){
            return MakeUnexpected(AssetRootResolutionError{ .inputPath = Path(arena, dirText), .sourceIndex = sourceIndex, .reason = AssetRootResolutionFailure::ResolvePath, .error = resolved.error(), });
        }
        roots.emplace_back(Move(*resolved), prefixCompact.view());
    }
    return roots;
}

Expected<CookVector<ResolvedAssetRoot>, AssetRootResolutionError> ResolveSubsystemRootSpecs(const Path& repoRoot, const Span<const CookString> specs, ScratchArena& scratchArena){
    return ResolveLogicRootSpecs(repoRoot, specs, scratchArena);
}

Expected<Path> ResolveVirtualLogicPath(const Span<const ResolvedAssetRoot> logicRoots, const AStringView virtualPath, AssetArena& arena, Alloc::ScratchArena& scratchArena){
    if(logicRoots.empty() || !__hidden_cook_paths::IsValidVirtualSlashPath(virtualPath))
        return MakeUnexpected(Failure{});

    struct MatchEntry final{
        usize rootIndex = 0u;
        usize prefixLen = 0u;
    };
    Vector<MatchEntry, Alloc::ScratchArena> matches(scratchArena);
    matches.reserve(logicRoots.size());
    for(usize i = 0u; i < logicRoots.size(); ++i){
        const AStringView prefix = logicRoots[i].virtualRoot.view();
        if(prefix.empty())
            continue;
        if(__hidden_cook_paths::AsciiPrefixMatchesCanonical(virtualPath, prefix))
            matches.push_back(MatchEntry{ i, prefix.size() });
    }
    if(matches.empty())
        return MakeUnexpected(Failure{});

    for(usize i = 1u; i < matches.size(); ++i){
        const MatchEntry key = matches[i];
        usize j = i;
        while(j > 0u && matches[j - 1u].prefixLen < key.prefixLen){
            matches[j] = matches[j - 1u];
            --j;
        }
        matches[j] = key;
    }

    for(const MatchEntry& match : matches){
        const ResolvedAssetRoot& root = logicRoots[match.rootIndex];
        const AStringView rel = virtualPath.substr(match.prefixLen + 1u);
        Path candidate(arena, root.path);
        usize segStart = 0u;
        for(usize i = 0u; i <= rel.size(); ++i){
            if(i == rel.size() || rel[i] == '/'){
                candidate /= rel.substr(segStart, i - segStart);
                segStart = i + 1u;
            }
        }
        const auto regular = IsRegularFile(candidate);
        if(regular && *regular)
            return candidate;
    }
    return MakeUnexpected(Failure{});
}

Expected<Path> ResolveVirtualSubsystemPath(const Span<const ResolvedAssetRoot> subsystemRoots, const AStringView virtualPath, AssetArena& arena, Alloc::ScratchArena& scratchArena){
    return ResolveVirtualLogicPath(subsystemRoots, virtualPath, arena, scratchArena);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

