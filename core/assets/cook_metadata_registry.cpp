// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cook_metadata_internal.h"
#include "arena_names.h"

#include <global/auto_registration.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_cook_metadata_registry{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class RegistrationTextPool final : NoCopy{
public:
    RegistrationTextPool()
        : m_arena(AssetsArenaScope::s_MetadataRegistrationTextArena)
        , m_values(m_arena)
    {}

    [[nodiscard]] AStringView intern(const AStringView text){
        ScopedLock lock(m_mutex);
        for(const AssetString& value : m_values){
            if(AStringView(value) == text)
                return AStringView(value);
        }
        m_values.emplace_back(text, m_arena);
        return AStringView(m_values.back());
    }


private:
    Futex m_mutex;
    AssetArena m_arena;
    Deque<AssetString, AssetArena> m_values;
};

[[nodiscard]] static AStringView StableRegistrationText(const AStringView text){
    static RegistrationTextPool s_TextPool;
    return s_TextPool.intern(text);
}


[[nodiscard]] static AssetMetadataParseResult::Enum TryMetadataParsersSpan(
    const Span<const NotNull<AssetDocumentMetadataParseFunction>> parsers,
    AssetDocumentMetadataParseContext& context
){
    for(const NotNull<AssetDocumentMetadataParseFunction> function : parsers){
        const AssetMetadataParseResult::Enum result = (*function)(context);
        if(result == AssetMetadataParseResult::Unsupported)
            continue;
        return result;
    }

    return AssetMetadataParseResult::Unsupported;
}

[[nodiscard]] static Expected<ExpandedAssetMetadataVector, AssetBunchExpandFailure::Enum> TryBunchExpandersSpan(
    const Span<const NotNull<AssetBunchExpandFunction>> functions,
    const AssetBunchExpandContext& context
){
    for(const NotNull<AssetBunchExpandFunction> function : functions){
        auto result = (*function)(context);
        if(!result && result.error() == AssetBunchExpandFailure::Unsupported)
            continue;
        return result;
    }

    return MakeUnexpected(AssetBunchExpandFailure::Unsupported);
}

[[nodiscard]] static b8 ContainsNonStandaloneAssetType(const Span<const Name> types, const Name& assetType)noexcept{
    for(const Name& entry : types){
        if(entry == assetType)
            return true;
    }
    return false;
}

[[nodiscard]] static b8 MatchesNonStandaloneFirstToken(
    const Span<const AStringView> tokens,
    const AStringView firstToken
)noexcept{
    for(const AStringView token : tokens){
        if(token == firstToken)
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace CookMetadataDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CopyPairedSidecarRules(Vector<AssetPairedSidecarRule, ScratchArena>& outRules){
    QueryAssetAutoRegistrationQueue<AssetPairedSidecarRule, AssetsArenaScope::s_PairedSidecarRuleQueueArena>().copyTo(outRules);
}

void CaptureMetadataRegistrySnapshot(CookMetadataRegistrySnapshot& outSnapshot){
    QueryAssetAutoRegistrationQueue<NotNull<AssetDocumentMetadataParseFunction>, AssetsArenaScope::s_MetadataParserQueueArena>().copyTo(outSnapshot.metadataParsers);
    QueryAssetAutoRegistrationQueue<NotNull<AssetBunchExpandFunction>, AssetsArenaScope::s_BunchExpanderQueueArena>().copyTo(outSnapshot.bunchExpanders);
    QueryAssetAutoRegistrationQueue<Name, AssetsArenaScope::s_NonStandaloneTypeQueueArena>().copyTo(outSnapshot.nonStandaloneTypes);
    QueryAssetAutoRegistrationQueue<AStringView, AssetsArenaScope::s_NonStandaloneTokenQueueArena>().copyTo(outSnapshot.nonStandaloneTokens);
    QueryAssetAutoRegistrationQueue<AssetPairedSidecarRule, AssetsArenaScope::s_PairedSidecarRuleQueueArena>().copyTo(outSnapshot.pairedSidecarRules);
    QueryAssetAutoRegistrationQueue<NotNull<CookExternalSourceCollectorFunction>, AssetsArenaScope::s_ExternalSourceCollectorQueueArena>().copyTo(outSnapshot.externalSourceCollectors);
}

AssetMetadataParseResult::Enum TryDocumentMetadataParsers(const CookMetadataRegistrySnapshot& snapshot, AssetDocumentMetadataParseContext& context){
    return __hidden_cook_metadata_registry::TryMetadataParsersSpan(
        Span<const NotNull<AssetDocumentMetadataParseFunction>>(snapshot.metadataParsers.data(), snapshot.metadataParsers.size()),
        context
    );
}

Expected<ExpandedAssetMetadataVector, AssetBunchExpandFailure::Enum> TryAssetBunchExpanders(const CookMetadataRegistrySnapshot& snapshot, const AssetBunchExpandContext& context){
    return __hidden_cook_metadata_registry::TryBunchExpandersSpan(
        Span<const NotNull<AssetBunchExpandFunction>>(snapshot.bunchExpanders.data(), snapshot.bunchExpanders.size()),
        context
    );
}

b8 IsNonStandaloneAssetType(const CookMetadataRegistrySnapshot& snapshot, const Name& assetType)noexcept{
    if(!assetType)
        return false;
    return __hidden_cook_metadata_registry::ContainsNonStandaloneAssetType(
        Span<const Name>(snapshot.nonStandaloneTypes.data(), snapshot.nonStandaloneTypes.size()),
        assetType
    );
}

b8 IsLikelyNonStandaloneFirstToken(const CookMetadataRegistrySnapshot& snapshot, const AStringView firstToken)noexcept{
    if(firstToken.empty())
        return false;
    return __hidden_cook_metadata_registry::MatchesNonStandaloneFirstToken(
        Span<const AStringView>(snapshot.nonStandaloneTokens.data(), snapshot.nonStandaloneTokens.size()),
        firstToken
    );
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AssetMetadataParserAutoRegistrar::AssetMetadataParserAutoRegistrar(const AssetDocumentMetadataParseFunction documentFunction){
    ::RegisterAutoFactory(QueryAssetAutoRegistrationQueue<NotNull<AssetDocumentMetadataParseFunction>, AssetsArenaScope::s_MetadataParserQueueArena>(), documentFunction);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AssetBunchExpanderAutoRegistrar::AssetBunchExpanderAutoRegistrar(const AssetBunchExpandFunction function){
    ::RegisterAutoFactory(QueryAssetAutoRegistrationQueue<NotNull<AssetBunchExpandFunction>, AssetsArenaScope::s_BunchExpanderQueueArena>(), function);
}

CompositeRootAssetTypeAutoRegistrar::CompositeRootAssetTypeAutoRegistrar(const Name& assetType){
    RegisterCompositeRootAssetType(assetType);
}

CompositeInlineDeclarationAutoRegistrar::CompositeInlineDeclarationAutoRegistrar(const CompositeInlineDeclarationRule& rule){
    RegisterCompositeInlineDeclarationRule(rule);
}

NonStandaloneAssetTypeAutoRegistrar::NonStandaloneAssetTypeAutoRegistrar(const Name& assetType, const AStringView tokenText){
    RegisterNonStandaloneAssetType(assetType, tokenText);
}

AssetPairedSidecarRuleAutoRegistrar::AssetPairedSidecarRuleAutoRegistrar(const AssetPairedSidecarRule& rule){
    RegisterAssetPairedSidecarRule(rule);
}

CookExternalSourceCollectorAutoRegistrar::CookExternalSourceCollectorAutoRegistrar(const CookExternalSourceCollectorFunction function){
    RegisterCookExternalSourceCollector(function);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void RegisterCompositeRootAssetType(const Name& assetType){
    if(!assetType)
        return;

    QueryAssetAutoRegistrationQueue<Name, AssetsArenaScope::s_CompositeRootTypeQueueArena>().appendUnique(
        assetType,
        [](const Name& lhs, const Name& rhs)noexcept{ return lhs == rhs; }
    );
}

b8 IsCompositeRootAssetType(const Name& assetType){
    if(!assetType)
        return false;

    return QueryAssetAutoRegistrationQueue<Name, AssetsArenaScope::s_CompositeRootTypeQueueArena>().contains(
        assetType,
        [](const Name& lhs, const Name& rhs)noexcept{ return lhs == rhs; }
    );
}

void RegisterCompositeInlineDeclarationRule(const CompositeInlineDeclarationRule& rule){
    if(!rule.rootAssetType || !rule.declarationType || rule.targetListField.empty())
        return;

    const CompositeInlineDeclarationRule stored{
        rule.rootAssetType,
        rule.declarationType,
        __hidden_cook_metadata_registry::StableRegistrationText(rule.targetListField)
    };
    QueryAssetAutoRegistrationQueue<CompositeInlineDeclarationRule, AssetsArenaScope::s_CompositeInlineDeclarationQueueArena>().appendUnique(
        stored,
        [](const CompositeInlineDeclarationRule& lhs, const CompositeInlineDeclarationRule& rhs)noexcept{
            return lhs.rootAssetType == rhs.rootAssetType
                && lhs.declarationType == rhs.declarationType
                && lhs.targetListField == rhs.targetListField;
        }
    );
}

b8 IsCompositeInlineDeclarationType(const Name& rootAssetType, const Name& declarationType){
    if(!rootAssetType || !declarationType)
        return false;

    const CompositeInlineDeclarationRule key{ rootAssetType, declarationType, {} };
    return QueryAssetAutoRegistrationQueue<CompositeInlineDeclarationRule, AssetsArenaScope::s_CompositeInlineDeclarationQueueArena>().contains(
        key,
        [](const CompositeInlineDeclarationRule& current, const CompositeInlineDeclarationRule& target)noexcept{
            return current.rootAssetType == target.rootAssetType
                && current.declarationType == target.declarationType;
        }
    );
}

b8 HasCompositeInlineDeclarationRules(const Name& rootAssetType){
    if(!rootAssetType)
        return false;

    const CompositeInlineDeclarationRule key{ rootAssetType, s_NameNone, {} };
    return QueryAssetAutoRegistrationQueue<CompositeInlineDeclarationRule, AssetsArenaScope::s_CompositeInlineDeclarationQueueArena>().contains(
        key,
        [](const CompositeInlineDeclarationRule& current, const CompositeInlineDeclarationRule& target)noexcept{
            return current.rootAssetType == target.rootAssetType;
        }
    );
}

void CopyCompositeInlineDeclarationRules(const Name& rootAssetType, Vector<CompositeInlineDeclarationRule, ScratchArena>& outRules){
    outRules.clear();
    if(!rootAssetType)
        return;

    Vector<CompositeInlineDeclarationRule, ScratchArena> allRules(outRules.get_allocator().arena());
    QueryAssetAutoRegistrationQueue<CompositeInlineDeclarationRule, AssetsArenaScope::s_CompositeInlineDeclarationQueueArena>().copyTo(allRules);
    for(const CompositeInlineDeclarationRule& rule : allRules){
        if(rule.rootAssetType == rootAssetType)
            outRules.push_back(rule);
    }
}

void RegisterNonStandaloneAssetType(const Name& assetType, const AStringView tokenText){
    if(assetType){
        QueryAssetAutoRegistrationQueue<Name, AssetsArenaScope::s_NonStandaloneTypeQueueArena>().appendUnique(
            assetType,
            [](const Name& lhs, const Name& rhs)noexcept{ return lhs == rhs; }
        );
    }

    Array<char, NameDetail::s_SymbolTextBufferLength> resolvedToken = {};
    if(tokenText.empty())
        CopyFixedBuffer(resolvedToken, assetType.resolvedText());
    const AStringView effectiveToken = !tokenText.empty() ? tokenText : FixedBufferView(resolvedToken);
    if(!effectiveToken.empty()){
        QueryAssetAutoRegistrationQueue<AStringView, AssetsArenaScope::s_NonStandaloneTokenQueueArena>().appendUnique(
            __hidden_cook_metadata_registry::StableRegistrationText(effectiveToken),
            [](const AStringView lhs, const AStringView rhs)noexcept{ return lhs == rhs; }
        );
    }
}

b8 IsLikelyNonStandaloneFirstToken(const AStringView firstToken){
    if(firstToken.empty())
        return false;

    return QueryAssetAutoRegistrationQueue<AStringView, AssetsArenaScope::s_NonStandaloneTokenQueueArena>().contains(
        firstToken,
        [](const AStringView lhs, const AStringView rhs)noexcept{ return lhs == rhs; }
    );
}

void RegisterAssetPairedSidecarRule(const AssetPairedSidecarRule& rule){
    if(rule.sidecarExtension.empty())
        return;

    QueryAssetAutoRegistrationQueue<AssetPairedSidecarRule, AssetsArenaScope::s_PairedSidecarRuleQueueArena>().appendUnique(
        AssetPairedSidecarRule{ __hidden_cook_metadata_registry::StableRegistrationText(rule.sidecarExtension) },
        [](const AssetPairedSidecarRule& lhs, const AssetPairedSidecarRule& rhs)noexcept{
            return lhs.sidecarExtension == rhs.sidecarExtension;
        });
}

void RegisterCookExternalSourceCollector(const CookExternalSourceCollectorFunction function){
    if(function == nullptr)
        return;

    QueryAssetAutoRegistrationQueue<NotNull<CookExternalSourceCollectorFunction>, AssetsArenaScope::s_ExternalSourceCollectorQueueArena>().appendUnique(
        NotNull(function),
        [](const NotNull<CookExternalSourceCollectorFunction> lhs, const NotNull<CookExternalSourceCollectorFunction> rhs)noexcept{
            return lhs.get() == rhs.get();
        });
}

AssetMetadataParseResult::Enum TryAutoCollectedDocumentMetadataParsers(AssetDocumentMetadataParseContext& context){
    Vector<NotNull<AssetDocumentMetadataParseFunction>, Core::Alloc::ScratchArena> parsers{context.scratchArena};
    QueryAssetAutoRegistrationQueue<NotNull<AssetDocumentMetadataParseFunction>, AssetsArenaScope::s_MetadataParserQueueArena>().copyTo(parsers);
    return __hidden_cook_metadata_registry::TryMetadataParsersSpan(
        Span<const NotNull<AssetDocumentMetadataParseFunction>>(parsers.data(), parsers.size()),
        context
    );
}

Expected<ExpandedAssetMetadataVector, AssetBunchExpandFailure::Enum> TryAutoCollectedAssetBunchExpanders(const AssetBunchExpandContext& context){
    Vector<NotNull<AssetBunchExpandFunction>, Core::Alloc::ScratchArena> functions{context.scratchArena};
    QueryAssetAutoRegistrationQueue<NotNull<AssetBunchExpandFunction>, AssetsArenaScope::s_BunchExpanderQueueArena>().copyTo(functions);
    return __hidden_cook_metadata_registry::TryBunchExpandersSpan(Span<const NotNull<AssetBunchExpandFunction>>(functions.data(), functions.size()), context);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

