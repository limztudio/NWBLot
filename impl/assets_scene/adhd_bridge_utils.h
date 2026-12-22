// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/ecs/logic.h>
#include <core/metascript/adhd/logic_metadata.h>
#include <core/metascript/arena_names.h>
#include <global/filesystem/path.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl::AdhdBridgeDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename FileArenaT, typename DirArenaT>
[[nodiscard]] inline b8 ExtractMetadataWithIncludeViews(
    Core::Alloc::GlobalArena& arena,
    const ::Path<FileArenaT>& filePath,
    const Span<const ::Path<DirArenaT>> includeDirectories,
    const auto& extractNative
){
    Vector<BasicStringView<tchar>, Core::Alloc::GlobalArena> dirViews(arena);
    dirViews.reserve(includeDirectories.size());
    for(const ::Path<DirArenaT>& dir : includeDirectories)
        dirViews.push_back(dir.native());
    return extractNative(filePath.native(), Span<const BasicStringView<tchar>>(dirViews.data(), dirViews.size()));
}

inline void AppendIncludeDirPaths(
    Core::Metascript::MetaArena& metaArena,
    const Span<const BasicStringView<tchar>> includeDirNatives,
    Core::Metascript::MVector<::Path<Core::Metascript::MetaArena>>& outMetaIncludeDirs
){
    outMetaIncludeDirs.reserve(includeDirNatives.size());
    for(const BasicStringView<tchar> dirNative : includeDirNatives)
        outMetaIncludeDirs.emplace_back(metaArena, dirNative);
}

template<typename EntryT>
[[nodiscard]] inline b8 AppendEnumEntries(
    const Core::Metascript::MVector<Core::Metascript::Adhd::LogicEnumEntryMetadata>& srcEntries,
    const AStringView overflowMessage,
    Vector<EntryT, Core::Alloc::GlobalArena>& outEnumEntries,
    AString<Core::Alloc::GlobalArena>& outErrorMessage
){
    outEnumEntries.reserve(outEnumEntries.size() + srcEntries.size());
    for(const Core::Metascript::Adhd::LogicEnumEntryMetadata& srcEntry : srcEntries){
        EntryT dstEntry{};
        if(!dstEntry.name.assign(AStringView(srcEntry.name.data(), srcEntry.name.size()))){
            outErrorMessage.assign(overflowMessage.data(), overflowMessage.size());
            return false;
        }
        dstEntry.value = srcEntry.value;
        outEnumEntries.push_back(dstEntry);
    }
    return true;
}

inline void CopyIncludedPaths(
    const Core::Metascript::MVector<Core::Metascript::MString>& included,
    Core::Alloc::GlobalArena& arena,
    Vector<AString<Core::Alloc::GlobalArena>, Core::Alloc::GlobalArena>& outIncludedPaths
){
    outIncludedPaths.reserve(included.size());
    for(const Core::Metascript::MString& incPath : included)
        outIncludedPaths.emplace_back(incPath.data(), incPath.size(), arena);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

