// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/assets/bunch/cook.h>
#include <pipeline/cook_workspace.h>
#include <core/assets/input_list.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Pipeline{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CookDependencyAccess final : NoCopy{
public:
    explicit CookDependencyAccess(AssetCookWorkspace& workspace) : m_workspace(workspace), registry(workspace.arena){}
    [[nodiscard]] b8 registerTypes(){ return Core::Assets::RegisterAutoCollectedCookDependencyTypes(registry, m_workspace.scratch); }

    [[nodiscard]] Expected<Core::Metascript::Document> read(const Core::Assets::DiscoveredNwbFile& file, const AStringView prefix)const{
        Core::Metascript::Document document(m_workspace.arena);
        Core::Assets::ScratchArena scratch(m_workspace.arena.allocationLog());
        Core::Assets::ScratchString source(scratch);
        if(!Core::Assets::ParseMetadataDocumentText(file.filePath, prefix, [&](const AStringView text){ return document.parse(text); }, source, document))
            return MakeUnexpected(Failure{});
        return document;
    }

    template<typename Visit>
    [[nodiscard]] Expected<b8, Core::Assets::AssetBunchExpandFailure::Enum> visitExpanded(
        const Core::Assets::DiscoveredNwbFile& file,
        const Core::Metascript::Document& document,
        Visit&& visit
    )const{
        Core::Assets::ScratchArena scratch(m_workspace.arena.allocationLog());
        const auto expanded = Core::Assets::AssetsBunchCook::ExpandAssetBunchForAssetCook({file.assetRoot, file.virtualRoot, file.filePath, document, scratch});
        if(!expanded)
            return MakeUnexpected(expanded.error());
        return visit(Span<const Core::Assets::ExpandedAssetMetadata>(expanded->data(), expanded->size()));
    }
    [[nodiscard]] b8 expandBunch(const Core::Assets::DiscoveredNwbFile& file, const Core::Metascript::Document& document)const{
        Core::Assets::ScratchArena scratch(m_workspace.arena.allocationLog());
        return Core::Assets::AssetsBunchCook::ExpandAssetBunch(file.assetRoot, file.virtualRoot, file.filePath, document, scratch).has_value();
    }
    [[nodiscard]] b8 expandComposite(const Core::Assets::DiscoveredNwbFile& file, const Core::Metascript::Document& document)const{
        Core::Assets::ScratchArena scratch(m_workspace.arena.allocationLog());
        return Core::Assets::AssetsBunchCook::ExpandCompositeAsset(file.assetRoot, file.virtualRoot, file.filePath, document, scratch).has_value();
    }

    template<typename Visit>
    [[nodiscard]] b8 extract(
        const Core::Assets::ResolvedCookPaths& resolvedPaths,
        const Core::Assets::DiscoveredNwbFile& file,
        const Name type,
        const Name path,
        const Core::Metascript::Value& asset,
        const Optional<NotNull<const Core::Metascript::Document*>>& document,
        Visit&& visit
    )const{
        class Collector final : public Core::Assets::ICookDependencyCollector{
        public:
            explicit Collector(Visit& callback) : m_callback(callback){}
            b8 addAssetDependency(const Name& dependency, const Name& expectedType)override{ return m_callback(dependency, expectedType); }
        private:
            Visit& m_callback;
        };
        Core::Assets::AssetArena arena(m_workspace.arena.allocationLog());
        Core::Assets::ScratchArena scratch(m_workspace.arena.allocationLog());
        Collector collector(visit);
        return registry.extractDependencies({file.assetRoot, file.virtualRoot, file.filePath, resolvedPaths, type, path, asset,
            document ? document->get() : nullptr, arena, scratch}, collector);
    }

    [[nodiscard]] b8 isSourceAssetType(const Name assetType)const noexcept{
        return registry.isSourceAssetType(assetType);
    }

    [[nodiscard]] AStringView findSourceAssetExtension(const Name assetType)const noexcept{
        return registry.findSourceAssetExtension(assetType);
    }

    [[nodiscard]] b8 validateSourceAsset(const Core::Assets::ResolvedCookPaths& resolvedPaths, const Name assetType, const AStringView sourceFilePath, const Name virtualPath)const{
        return registry.validateSourceAsset(resolvedPaths, assetType, sourceFilePath, virtualPath);
    }

    [[nodiscard]] b8 matchesAssetType(const Core::Assets::ResolvedCookPaths& resolvedPaths, const Name actualType, const Name expectedType)const{
        return registry.matchesAssetType(actualType, expectedType, resolvedPaths.logicRoots);
    }

private:
    AssetCookWorkspace& m_workspace;
public:
    Core::Assets::CookDependencyRegistry registry;
};

template<typename Inputs>
[[nodiscard]] inline Expected<AString<::ArenaBase>> EncodeCookInputPaths(::ArenaBase& output, const Inputs& inputs){
    Core::Assets::AssetArena arena(output.allocationLog());
    Core::Assets::ScratchArena scratch(output.allocationLog());
    const auto values = CopyCookInputStrings(arena, inputs);
    const auto text = Core::Assets::EncodeAssetInputList(values, scratch);
    if(!text)
        return MakeUnexpected(Failure{});
    return AString<::ArenaBase>(AStringView(*text), output);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

