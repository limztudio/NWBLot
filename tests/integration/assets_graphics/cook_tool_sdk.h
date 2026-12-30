// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <pipeline/asset_gatherer/merge.h>
#include <pipeline/volume_workspace.h>
#include <tests/common/memory_sdk.h>

#include <core/assets/cook/cook_metadata_internal.h>
#include <core/metascript/parser.h>

#include <gtest/gtest.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::GraphicsCookToolSdk{

struct NullAllocation{
    static void* operator new(usize)noexcept{ return nullptr; }
    static void operator delete(void* pointer)noexcept{ ::operator delete(pointer); }
};

template<typename Bucket>
b8 RegisterBucket(Core::Assets::CookEntryRegistry& registry, const Name type){ return registry.registerCustomType<Bucket>(type); }

template<typename Entry>
auto& RegistryEntries(Core::Assets::CookEntryRegistry& registry, const Name type){ return registry.entries<Entry>(type); }

inline bool HasBucket(const Core::Assets::CookEntryRegistry& registry, const Name type)noexcept{ return registry.find(type) != nullptr; }

inline Core::Assets::CookMetadataDetail::DiscoveredPathSet DiscoveredPaths(Core::Alloc::ScratchArena& storage){
    return Core::Assets::CookMetadataDetail::DiscoveredPathSet(0u, Hasher<AStringView>{}, EqualTo<>{}, storage);
}
template<typename Text>
u8 CStringByte(const Text& text, const usize index)noexcept{ return static_cast<u8>(text.c_str()[index]); }

using TestDeclarationRef = Optional<NotNull<const Core::Metascript::Document::Declaration*>>;
inline TestDeclarationRef Declaration(const Core::Metascript::Document& doc, const AStringView name){
    if(const auto* declaration = doc.findDeclaration(name))
        return MakeNotNull(declaration);
    return {};
}
inline TestDeclarationRef FirstDeclaration(const Core::Metascript::Document& doc){
    if(!doc.declarations().empty())
        return MakeNotNull(&doc.declarations().front());
    return {};
}

inline AStringView CurrentTestName(){ return testing::UnitTest::GetInstance()->current_test_info()->name(); }
inline Core::Assets::AssetBytes& MergeOutput(Core::BinaryUpdateContext& context)noexcept{ return context.output; }

template<typename Policy>
b8 Merge(const Name& name, BinaryByteView bytes, Core::BinaryUpdateContext& context){
    return Policy{}.merge(name, bytes, context);
}
template<typename Policy>
Pipeline::GatherMergeCallback BindMerge()noexcept{
    return &Core::Assets::InvokeAssetGatherMerge<&Merge<Policy>>;
}

inline Core::Assets::AssetBytes Bytes(HeapStorage& storage){
    return Core::Assets::AssetBytes(storage.arena);
}

template<typename RootArena, typename SourceArena>
Expected<Core::Assets::AssetString> DeriveOwnedPath(const ::Path<RootArena>& root, const AStringView virtualRoot, const ::Path<SourceArena>& source, HeapStorage& owner, Core::Alloc::ScratchArena& scratch){
    return Core::Assets::AssetPathsDetail::BuildDerivedAssetVirtualPathText(root, virtualRoot, source, owner.arena, scratch);
}

template<typename Asset>
Expected<Asset> TakeAssetValue(Core::Assets::IAsset& source){
    if(!Core::Assets::CastAsset<Asset>(&source))
        return MakeUnexpected(Failure{});
    return Move(static_cast<Asset&>(source));
}

template<typename RootArena, typename FileArena>
void AppendCatalogFile(Pipeline::CookFileCatalog& catalog, const ::Path<RootArena>& root, const ::Path<FileArena>& file, const AStringView normalized, const AStringView virtualRoot){
    auto& arena = catalog.files.get_allocator().arena();
    catalog.files.emplace_back(arena, Path(arena, root), file, normalized, virtualRoot);
}

template<typename Storage, typename Arena>
Path OwnPath(Storage& storage, const ::Path<Arena>& source){
    return Path(storage.arena, source);
}

inline void PrepareCacheRecord(
    const Path& assetCacheDirectory,
    const Core::Assets::DiscoveredNwbFile& discoveredNwbFile,
    const AStringView metaText,
    const Sha256Digest& producerDigest,
    Core::Alloc::ScratchArena& scratchArena,
    Core::Assets::ScratchString& inOutSourcePathText,
    Core::Assets::ScratchString& inOutCacheFileName,
    Core::Assets::NwbFileAssetCacheRecord& outRecord
){
    Core::Assets::CookMetadataDetail::CookMetadataRegistrySnapshot registrySnapshot(scratchArena);
    Core::Assets::CookMetadataDetail::CaptureMetadataRegistrySnapshot(registrySnapshot);
    const Path emptyRepoRoot(assetCacheDirectory.arena());
    const Span<const Path> emptyLogicRoots;
    const Span<const Path> emptySubsystemRoots;
    const Span<const Path> emptyShaderRoots;
    Core::Assets::CookMetadataDetail::PrepareNwbFileAssetCacheRecord(
        scratchArena,
        inOutSourcePathText,
        inOutCacheFileName,
        outRecord,
        nullptr,
        nullptr,
        assetCacheDirectory,
        discoveredNwbFile,
        emptyRepoRoot,
        emptyLogicRoots,
        emptySubsystemRoots,
        emptyShaderRoots,
        metaText,
        producerDigest,
        registrySnapshot
    );
}

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

