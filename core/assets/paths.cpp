// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "paths.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AssetPathsDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CanonicalNativeTextEquals(const TStringView nativeText, const AStringView expected, Alloc::ScratchArena& scratchArena){
    if constexpr(!IsSame_V<tchar, char>){
        b8 needsConversion = false;
        for(const tchar ch : nativeText){
            if(static_cast<u32>(ch) >= 0x80u){
                needsConversion = true;
                break;
            }
        }
        if(!needsConversion){
            for(const char ch : expected){
                if(static_cast<u8>(ch) >= 0x80u){
                    needsConversion = true;
                    break;
                }
            }
        }
        if(needsConversion){
            auto converted = PathToString<char>(scratchArena, nativeText);
            CanonicalizeTextInPlace(converted);
            return AStringView(converted) == expected;
        }
    }
    if(nativeText.size() != expected.size())
        return false;
    for(usize index = 0u; index < nativeText.size(); ++index){
        if(Canonicalize(nativeText[index]) != static_cast<tchar>(expected[index]))
            return false;
    }
    return true;
}


Expected<ACompactString> ExtractAssetVirtualRoot(const AStringView virtualPath, Alloc::ScratchArena& scratchArena){
    ACompactString virtualRoot;

    const ::Path<Alloc::ScratchArena> parsedVirtualPath(scratchArena, virtualPath);
    const auto componentIt = parsedVirtualPath.begin();
    if(componentIt == parsedVirtualPath.end())
        return MakeUnexpected(Failure{});

    AString<Alloc::ScratchArena> convertedComponentText(scratchArena);
    const AStringView componentText = NativeTextView(componentIt.nativeComponent(), convertedComponentText);
    if(!virtualRoot.assign(componentText) || virtualRoot.empty())
        return MakeUnexpected(Failure{});
    return virtualRoot;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 HasReservedAssetVirtualRoot(const AStringView virtualPath, Alloc::ScratchArena& scratchArena){
    const auto virtualRoot = AssetPathsDetail::ExtractAssetVirtualRoot(virtualPath, scratchArena);
    if(!virtualRoot)
        return false;

    return virtualRoot->view() == s_EngineVirtualRoot || virtualRoot->view() == s_ProjectVirtualRoot;
}

b8 HasReservedAssetVirtualRoot(const AStringView virtualPath){
    Alloc::ScratchArena scratchArena;
    return HasReservedAssetVirtualRoot(virtualPath, scratchArena);
}

Expected<Path> ResolveVirtualAssetPath(const Span<const ResolvedAssetRoot> assetRoots, const AStringView virtualPath, AssetArena& arena, Alloc::ScratchArena& scratchArena){
    const ::Path<Alloc::ScratchArena> parsedVirtualPath(scratchArena, virtualPath);
    auto componentIt = parsedVirtualPath.begin();
    if(componentIt == parsedVirtualPath.end())
        return MakeUnexpected(Failure{});

    ACompactString requestedVirtualRoot;
    {
        AString<Alloc::ScratchArena> convertedComponentText(scratchArena);
        const AStringView componentText = AssetPathsDetail::NativeTextView(componentIt.nativeComponent(), convertedComponentText);
        if(!requestedVirtualRoot.assign(componentText) || requestedVirtualRoot.empty())
            return MakeUnexpected(Failure{});
    }
    ++componentIt;

    Optional<Path> firstResolvedPath;
    for(const auto& assetRoot : assetRoots){
        if(assetRoot.virtualRoot != requestedVirtualRoot)
            continue;

        Path resolvedPath(arena, assetRoot.path);
        const auto appendComponent = [&](const AStringView componentText){
            if(componentText.empty() || componentText == "." || componentText == ".." || componentText.find('/') != AStringView::npos){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Assets: invalid virtual path '{}'; components must not be empty, '.', '..' or contain path separators"), ConvertString(virtualPath));
                return false;
            }
            resolvedPath /= componentText;
            return true;
        };
        for(auto subIt = componentIt; subIt != parsedVirtualPath.end(); ++subIt){
#if !defined(FOUNDATION_UNICODE)
            const AStringView nativeComponent = subIt.nativeComponent();
            b8 alreadyCanonical = true;
            for(const char ch : nativeComponent){
                if(Canonicalize(ch) != ch){
                    alreadyCanonical = false;
                    break;
                }
            }
            if(alreadyCanonical){
                if(!appendComponent(nativeComponent))
                    return MakeUnexpected(Failure{});
                continue;
            }
#endif
            AString<Alloc::ScratchArena> componentText = PathToString(scratchArena, subIt.nativeComponent());
            CanonicalizeTextInPlace(componentText);
            if(!appendComponent(AStringView(componentText)))
                return MakeUnexpected(Failure{});
        }
        resolvedPath = resolvedPath.lexicallyNormal();
        const auto fileExists = FileExists(resolvedPath);
        if(!fileExists && !IsMissingPathError(fileExists.error())){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Assets: failed to inspect resolved path '{}': {}"), PathToString<tchar>(resolvedPath), ConvertString(fileExists.error().message()));
            return MakeUnexpected(Failure{});
        }
        if(fileExists && *fileExists)
            return resolvedPath;
        if(!firstResolvedPath.has_value())
            firstResolvedPath.emplace(Move(resolvedPath));
    }

    if(firstResolvedPath.has_value())
        return Move(*firstResolvedPath);
    return MakeUnexpected(Failure{});
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

