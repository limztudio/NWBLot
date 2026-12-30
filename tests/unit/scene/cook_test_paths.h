// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/assets/bunch/cook.h>
#include <core/assets/cook/cook_metadata.h>
#include <core/assets/cook/cook_paths.h>

#include <global/string_view.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::SceneCookPaths{


[[nodiscard]] inline AStringView RepoRoot()noexcept{
    return AStringView(NWB_REPO_ROOT);
}

[[nodiscard]] inline AStringView TestSceneDir()noexcept{
    return AStringView(NWB_TEST_SCENE_DIR);
}

[[nodiscard]] inline b8 ParseExpandedSceneValue(
    const AStringView scriptText,
    Core::Metascript::Document& outDoc,
    Core::Metascript::Value& outValue
){
    if(!outDoc.parse(scriptText))
        return false;
    Core::Alloc::ScratchArena scratch{ Name("tests/scene/cook_expand") };
    Core::Alloc::GlobalArena pathArena{ scratch.allocationLog() };
    const Path assetRoot{ pathArena, AStringView("tests/unit/scene") };
    const Path filePath{ pathArena, AStringView("tests/unit/scene/subsystems_test.nwb") };
    const Core::Assets::AssetBunchExpandContext context{ assetRoot, AStringView("test"), filePath, outDoc, scratch };
    const auto expanded = Core::Assets::AssetsBunchCook::ExpandAssetBunchForAssetCook(context);
    if(!expanded){
        if(expanded.error() != Core::Assets::AssetBunchExpandFailure::Unsupported)
            return false;
        const Core::Metascript::Value* const assetVar = outDoc.findVariable(Core::Assets::s_MetadataAssetVariable);
        if(!assetVar)
            return false;
        outValue = *assetVar;
        return true;
    }
    const Name sceneType("scene");
    for(const Core::Assets::ExpandedAssetMetadata& item : *expanded){
        if(item.assetType == sceneType){
            outValue = item.value;
            return true;
        }
    }
    return false;
}

struct TestExternalSourceCollector{
    mutable Core::Alloc::ScratchArena scratch{ Name("tests/scene/cook_external_sources") };
    Vector<::Path<Core::Alloc::ScratchArena>, Core::Alloc::ScratchArena> paths{ scratch };
    b8 canUseCache = true;
    Core::Assets::CookExternalSourceOutput output{ paths, canUseCache };

    [[nodiscard]] usize count()const noexcept{
        return paths.size();
    }

    [[nodiscard]] b8 containsSuffix(const AStringView suffix)const{
        for(const auto& path : paths){
            const auto text = ::PathToGenericString<char>(scratch, path);
            if(AStringView(text.data(), text.size()).ends_with(suffix))
                return true;
        }
        return false;
    }
};

struct TestSceneExternalSourceContext{
    Core::Alloc::ScratchArena scratch{ Name("tests/scene/cook_ext_ctx_scratch") };
    Core::Assets::CookArena arena{ scratch.allocationLog() };
    Core::Metascript::Document doc{ arena };
    AString<Core::Assets::CookArena> metaText{ arena };
    Path assetRoot{ arena, AStringView("tests/unit/scene") };
    Path filePath{ arena, AStringView("tests/unit/scene/subsystems_ext.nwb") };
    Core::Assets::DiscoveredNwbFile discovered{ arena, assetRoot, filePath, AStringView("tests/unit/scene/subsystems_ext.nwb"), AStringView("test") };
    b8 parseAttempted = false;
    b8 parseOk = false;
    Core::Assets::CookExternalSourceCollectContext context;

    [[nodiscard]] static const Core::Metascript::Document* EnsureParsedDocument(void* const user){
        auto* const self = static_cast<TestSceneExternalSourceContext*>(user);
        if(!self->parseAttempted){
            self->parseAttempted = true;
            self->parseOk = self->doc.parse(AStringView(self->metaText.data(), self->metaText.size()));
        }
        return self->parseOk ? &self->doc : nullptr;
    }

    TestSceneExternalSourceContext(const AStringView scriptText, const Core::Assets::ResolvedCookPaths& paths)
        : metaText(scriptText, arena)
        , context{
            discovered,
            paths.repoRoot,
            Span<const Path>(paths.logicRoots.data(), paths.logicRoots.size()),
            Span<const Path>(paths.subsystemRoots.data(), paths.subsystemRoots.size()),
            Span<const Path>(paths.shaderRoots.data(), paths.shaderRoots.size()),
            AStringView(metaText.data(), metaText.size()),
            scratch,
            &EnsureParsedDocument,
            this
        }
    {}
};


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

