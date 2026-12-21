// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cook_dependency_registry.h"
#include "arena_names.h"
#include "cook_paths.h"

#include <core/common/log.h>

#include <global/auto_registration.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CookDependencyRegistry::registerType(const Name& assetType, const CookDependencyExtractFunction extractDependencies, const Name& categoryAssetType){
    if(!assetType){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: tried to register an unnamed cook dependency type"));
        return false;
    }
    if(!extractDependencies){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: cook dependency type '{}' has no extract function"), ConvertString(assetType.resolvedText()));
        return false;
    }

    if(!m_lookup.emplace(assetType, MakeNotNull(extractDependencies)).second){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: duplicate cook dependency type registration '{}'"), ConvertString(assetType.resolvedText()));
        return false;
    }

    if(categoryAssetType){
        const auto [it, inserted] = m_categories.emplace(assetType, categoryAssetType);
        if(!inserted && it.value() != categoryAssetType){
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("AssetCook: conflicting category '{}' for cook dependency type '{}' (already '{}')")
                , ConvertString(categoryAssetType.resolvedText())
                , ConvertString(assetType.resolvedText())
                , ConvertString(it.value().resolvedText())
            );
            return false;
        }
    }
    return true;
}

b8 CookDependencyRegistry::registerDynamicType(const CookEntryDynamicTypeMatcher matchesType, const CookDependencyExtractFunction extractDependencies, const Name& categoryAssetType){
    if(!matchesType || !extractDependencies){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: invalid dynamic cook dependency type registration"));
        return false;
    }
    m_dynamicExtractors.push_back(DynamicExtractorEntry{ matchesType, categoryAssetType, MakeNotNull(extractDependencies) });
    return true;
}

b8 CookDependencyRegistry::registerSourceAssetType(const Name& assetType, const AStringView extension, const CookSourceAssetValidateFunction validate){
    if(!assetType){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: tried to register an unnamed source asset type"));
        return false;
    }
    if(extension.empty() || extension[0] != '.'){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: source asset type '{}' has invalid extension '{}'"), ConvertString(assetType.resolvedText()), ConvertString(extension));
        return false;
    }
    if(!validate){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: source asset type '{}' has no validate function"), ConvertString(assetType.resolvedText()));
        return false;
    }
    if(!m_sourceAssetTypes.try_emplace(assetType, m_arena, extension, MakeNotNull(validate)).second){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: duplicate source asset type registration '{}'"), ConvertString(assetType.resolvedText()));
        return false;
    }
    return true;
}

b8 CookDependencyRegistry::registerDefaultEntryAsset(const Name& virtualPath, const Name& assetType, const AStringView virtualPathText){
    if(!virtualPath || !assetType || virtualPathText.empty()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: invalid default cook entry asset registration"));
        return false;
    }
    if(m_defaultEntryAsset.virtualPath && (m_defaultEntryAsset.virtualPath != virtualPath || m_defaultEntryAsset.assetType != assetType)){
        NWB_LOGGER_ERROR(
            FOUNDATION_TEXT("AssetCook: duplicate default cook entry asset registration '{}' (already registered '{}')")
            , ConvertString(virtualPathText)
            , ConvertString(m_defaultEntryAsset.virtualPathText)
        );
        return false;
    }

    m_defaultEntryText.assign(virtualPathText.data(), virtualPathText.size());
    m_defaultEntryAsset.virtualPath = virtualPath;
    m_defaultEntryAsset.assetType = assetType;
    m_defaultEntryAsset.virtualPathText = AStringView(m_defaultEntryText);
    return true;
}

CookDependencyExtractFunction CookDependencyRegistry::find(const Name& assetType)const noexcept{
    const auto found = m_lookup.find(assetType);
    return found == m_lookup.end() ? nullptr : found.value().get();
}

b8 CookDependencyRegistry::isSourceAssetType(const Name& assetType)const noexcept{
    return assetType && m_sourceAssetTypes.find(assetType) != m_sourceAssetTypes.end();
}

AStringView CookDependencyRegistry::findSourceAssetExtension(const Name& assetType)const noexcept{
    const auto found = m_sourceAssetTypes.find(assetType);
    return found == m_sourceAssetTypes.end() ? AStringView{} : AStringView(found.value().extension);
}

b8 CookDependencyRegistry::validateSourceAsset(const ResolvedCookPaths& resolvedPaths, const Name& assetType, const AStringView sourceFilePath, const Name virtualPath)const{
    const auto found = m_sourceAssetTypes.find(assetType);
    if(found == m_sourceAssetTypes.end())
        return false;
    return found.value().validate.get()(resolvedPaths, sourceFilePath, virtualPath);
}

b8 CookDependencyRegistry::matchesAssetType(const Name& actualType, const Name& expectedType)const noexcept{
    if(!expectedType || actualType == expectedType)
        return true;
    if(!actualType)
        return false;

    const auto found = m_categories.find(actualType);
    return found != m_categories.end() && found.value() == expectedType;
}

b8 CookDependencyRegistry::matchesAssetType(const Name& actualType, const Name& expectedType, const Span<const Path> logicRoots)const{
    if(matchesAssetType(actualType, expectedType))
        return true;
    if(!actualType)
        return false;
    for(const DynamicExtractorEntry& entry : m_dynamicExtractors){
        if(entry.categoryAssetType == expectedType && entry.matchesType && entry.matchesType(actualType, logicRoots))
            return true;
    }
    return false;
}

b8 CookDependencyRegistry::extractDependencies(const CookDependencyItemContext& context, ICookDependencyCollector& collector)const{
    if(const CookDependencyExtractFunction extractor = find(context.assetType))
        return extractor(context, collector);
    for(const DynamicExtractorEntry& entry : m_dynamicExtractors){
        if(entry.matchesType && entry.matchesType(context.assetType, context.resolvedPaths.logicRoots))
            return entry.extractDependencies.get()(context, collector);
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


CookDependencyAutoRegistrar::CookDependencyAutoRegistrar(const CookDependencyRegistrationFunction function){
    ::RegisterAutoFactory(QueryAssetAutoRegistrationQueue<NotNull<CookDependencyRegistrationFunction>, AssetsArenaScope::s_CookDependencyQueueArena>(), function);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 RegisterAutoCollectedCookDependencyTypes(CookDependencyRegistry& registry, ScratchArena& scratchArena){
    Vector<NotNull<CookDependencyRegistrationFunction>, Core::Alloc::ScratchArena> functions{ scratchArena };
    return RunAutoCollectedFunctions(
        QueryAssetAutoRegistrationQueue<NotNull<CookDependencyRegistrationFunction>, AssetsArenaScope::s_CookDependencyQueueArena>(),
        registry,
        functions,
        [](){ NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: collected null cook dependency registration function")); },
        [](){ NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: failed to register auto-collected cook dependency type")); }
    );
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

