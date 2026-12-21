// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/assets/cook_metadata.h>
#include <global/string_view.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Tests::SceneCookPaths{


[[nodiscard]] inline AStringView RepoRoot()noexcept{
    return AStringView(NWB_REPO_ROOT);
}

[[nodiscard]] inline AStringView TestSceneDir()noexcept{
    return AStringView(NWB_TEST_SCENE_DIR);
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


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
