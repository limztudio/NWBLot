// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cook.h"
#include "reference_resolver.h"

#include <core/assets/cook_metadata.h>
#include <core/assets/paths.h>
#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_assets_bunch_cook{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using namespace AssetsBunchCook;
namespace Metascript = Core::Metascript;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static Expected<b8, NameTextError::Enum> IsCompositeRootType(const AStringView typeName){
    const auto name = ToName(typeName);
    if(!name)
        return MakeUnexpected(name.error());
    return *name && Core::Assets::IsCompositeRootAssetType(**name);
}

[[nodiscard]] static const Core::Assets::CompositeInlineDeclarationRule* FindCompositeInlineRuleByDeclType(
    const Span<const Core::Assets::CompositeInlineDeclarationRule> rules,
    const Name declarationType
)noexcept{
    for(const Core::Assets::CompositeInlineDeclarationRule& rule : rules){
        if(rule.declarationType == declarationType)
            return &rule;
    }
    return nullptr;
}

[[nodiscard]] static b8 ValidateCompositeInlineTargetFields(
    const Path& nwbFilePath,
    const Metascript::Document& doc,
    const DeclarationLookup& declarations,
    const Metascript::Value& rootValue,
    const Span<const Core::Assets::CompositeInlineDeclarationRule> inlineRules,
    ScratchNameHashSet* const outReferencedInlineVariableHashes
){
    if(inlineRules.empty() || !rootValue.isMap())
        return true;

    for(const Core::Assets::CompositeInlineDeclarationRule& rule : inlineRules){
        const Metascript::Value* const fieldValue = rootValue.findField(rule.targetListField);
        if(!fieldValue || !fieldValue->isList())
            continue;

        const auto& items = fieldValue->asList();
        for(usize idx = 0u; idx < items.size(); ++idx){
            const Metascript::Value& item = items[idx];
            if(item.isString())
                continue;
            if(item.isReference()){
                const AStringView refText(item.asReference().data(), item.asReference().size());
                const Metascript::Document::Declaration* const targetDecl = declarations.find(refText);
                if(!targetDecl){
                    NWB_LOGGER_ERROR(
                        FOUNDATION_TEXT("Composite asset '{}': field '{}' entry {} references undeclared variable '{}'"),
                        PathToString<tchar>(nwbFilePath),
                        ConvertString(rule.targetListField),
                        idx,
                        ConvertString(refText)
                    );
                    return false;
                }
                const auto targetType = ToName(targetDecl->type);
                if(!targetType || !*targetType || **targetType != rule.declarationType){
                    NWB_LOGGER_ERROR(
                        FOUNDATION_TEXT("Composite asset '{}': field '{}' entry {} must be a string path or a declared '{}' reference"),
                        PathToString<tchar>(nwbFilePath),
                        ConvertString(rule.targetListField),
                        idx,
                        ConvertString(rule.declarationType.resolvedText())
                    );
                    return false;
                }
                const Metascript::Value* const targetValue = doc.findVariable(targetDecl->variable);
                if(!targetValue || !targetValue->isMap()){
                    NWB_LOGGER_ERROR(
                        FOUNDATION_TEXT("Composite asset '{}': '{}' declaration '{}' must assign fields"),
                        PathToString<tchar>(nwbFilePath),
                        ConvertString(rule.declarationType.resolvedText()),
                        ConvertString(targetDecl->variable)
                    );
                    return false;
                }
                if(outReferencedInlineVariableHashes){
                    const auto variableHash = ComputeNameHash(AStringView(targetDecl->variable));
                    if(!variableHash){
                        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': declaration variable contains an embedded null"), PathToString<tchar>(nwbFilePath));
                        return false;
                    }
                    outReferencedInlineVariableHashes->insert(*variableHash);
                }
                continue;
            }
            NWB_LOGGER_ERROR(
                FOUNDATION_TEXT("Composite asset '{}': field '{}' entry {} must be a string path or a declared '{}' reference"),
                PathToString<tchar>(nwbFilePath),
                ConvertString(rule.targetListField),
                idx,
                ConvertString(rule.declarationType.resolvedText())
            );
            return false;
        }
    }

    return true;
}

[[nodiscard]] static b8 ValidateSingleAssetCompositeInlineFields(
    const Path& nwbFilePath,
    const Metascript::Document& doc,
    Alloc::ScratchArena& scratchArena
){
    if(doc.declarations().size() != 1u)
        return true;

    const Metascript::Document::Declaration* const assetDeclaration = doc.findDeclaration(Core::Assets::s_MetadataAssetVariable);
    if(!assetDeclaration)
        return true;

    const auto rootType = ToName(assetDeclaration->type);
    if(!rootType || !*rootType){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': declaration type contains an embedded null"), PathToString<tchar>(nwbFilePath));
        return false;
    }

    if(!Core::Assets::HasCompositeInlineDeclarationRules(**rootType))
        return true;

    Vector<Core::Assets::CompositeInlineDeclarationRule, Alloc::ScratchArena> inlineRules(scratchArena);
    Core::Assets::CopyCompositeInlineDeclarationRules(**rootType, inlineRules);
    const Metascript::Value* const rootValue = doc.findVariable(assetDeclaration->variable);
    if(!rootValue)
        return true;

    const auto declarations = DeclarationLookup::Create(doc, scratchArena);
    if(!declarations)
        return false;

    return ValidateCompositeInlineTargetFields(
        nwbFilePath,
        doc,
        *declarations,
        *rootValue,
        Span<const Core::Assets::CompositeInlineDeclarationRule>(inlineRules.data(), inlineRules.size()),
        nullptr
    );
}

[[nodiscard]] static Expected<NotNull<const Metascript::Document::Declaration*>> FindBunchItemDeclaration(
    const Path& nwbFilePath,
    const DeclarationLookup& declarations,
    const Metascript::Value& item,
    const usize itemIndex
){
    if(!item.isReference()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': item {} must be a declared asset reference"), PathToString<tchar>(nwbFilePath), itemIndex);
        return MakeUnexpected(Failure{});
    }

    const AStringView itemReference(item.asReference().data(), item.asReference().size());
    if(const Metascript::Document::Declaration* declaration = declarations.find(itemReference))
        return MakeNotNull(declaration);

    NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': item {} references undeclared asset variable '{}'"), PathToString<tchar>(nwbFilePath), itemIndex, ConvertString(itemReference));
    return MakeUnexpected(Failure{});
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static Core::Assets::AssetBunchExpanderAutoRegistrar s_AssetBunchExpanderRegistrar(&AssetsBunchCook::ExpandAssetBunchForAssetCook);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AssetsBunchCook{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<b8, NameTextError::Enum> HasAssetBunchDeclaration(const Core::Metascript::Document& doc){
    using namespace __hidden_assets_bunch_cook;

    for(const Core::Metascript::Document::Declaration& declaration : doc.declarations()){
        const auto isBunch = IsAssetBunchType(declaration.type);
        if(!isBunch)
            return MakeUnexpected(isBunch.error());
        if(*isBunch)
            return true;
    }
    return false;
}

Expected<b8, NameTextError::Enum> HasCompositeAssetDeclarations(const Core::Metascript::Document& doc){
    using namespace __hidden_assets_bunch_cook;

    const auto hasBunch = HasAssetBunchDeclaration(doc);
    if(!hasBunch)
        return MakeUnexpected(hasBunch.error());
    if(*hasBunch || doc.declarations().size() <= 1u)
        return false;

    const auto* const assetDeclaration = doc.findDeclaration(Core::Assets::s_MetadataAssetVariable);
    if(!assetDeclaration)
        return false;

    return IsCompositeRootType(assetDeclaration->type);
}

Expected<ExpandedAssetMetadataVector> ExpandAssetBunch(const Path& assetRoot, const AStringView virtualRoot, const Path& nwbFilePath, const Core::Metascript::Document& doc, Alloc::ScratchArena& scratchArena){
    using namespace __hidden_assets_bunch_cook;

    ExpandedAssetMetadataVector assets(scratchArena);

    const Metascript::Document::Declaration* bunchDeclaration = nullptr;
    for(const Metascript::Document::Declaration& declaration : doc.declarations()){
        const auto isBunch = IsAssetBunchType(declaration.type);
        if(!isBunch){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': declaration type contains an embedded null"), PathToString<tchar>(nwbFilePath));
            return MakeUnexpected(Failure{});
        }
        if(!*isBunch)
            continue;
        if(bunchDeclaration){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': multiple asset_bunch declarations are not allowed"), PathToString<tchar>(nwbFilePath));
            return MakeUnexpected(Failure{});
        }
        bunchDeclaration = &declaration;
    }
    if(!bunchDeclaration){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': missing asset_bunch declaration"), PathToString<tchar>(nwbFilePath));
        return MakeUnexpected(Failure{});
    }

    const Metascript::Value* bunchValue = doc.findVariable(bunchDeclaration->variable);
    if(!bunchValue || !bunchValue->isList()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': declaration must be initialized with a list"), PathToString<tchar>(nwbFilePath));
        return MakeUnexpected(Failure{});
    }

    const auto& list = bunchValue->asList();
    if(list.empty()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': list must contain at least one asset"), PathToString<tchar>(nwbFilePath));
        return MakeUnexpected(Failure{});
    }

    assets.reserve(list.size());

    {
        auto baseVirtualPathText = Core::Assets::AssetPathsDetail::BuildDerivedAssetVirtualPathText(assetRoot, virtualRoot, nwbFilePath, scratchArena, scratchArena);
        if(!baseVirtualPathText)
            return MakeUnexpected(Failure{});

        ScratchNameHashSet usedVariables(AddSize(list.size(), list.size()), Hasher<NameHash>(), EqualTo<NameHash>(), scratchArena);

        const auto declarations = DeclarationLookup::Create(doc, scratchArena);
        if(!declarations)
            return MakeUnexpected(Failure{});
        Vector<NotNull<const Metascript::Document::Declaration*>, Alloc::ScratchArena> itemDeclarations(scratchArena);
        itemDeclarations.reserve(list.size());
        for(usize itemIndex = 0u; itemIndex < list.size(); ++itemIndex){
            const auto itemDeclaration = FindBunchItemDeclaration(nwbFilePath, *declarations, list[itemIndex], itemIndex);
            if(!itemDeclaration)
                return MakeUnexpected(itemDeclaration.error());

            const AStringView variableName = (*itemDeclaration)->variable;
            const auto variableHash = ComputeNameHash(variableName);
            if(!variableHash){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': item variable contains an embedded null"), PathToString<tchar>(nwbFilePath));
                return MakeUnexpected(Failure{});
            }
            if(!usedVariables.insert(*variableHash).second){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': variable '{}' is listed more than once"), PathToString<tchar>(nwbFilePath), ConvertString(variableName));
                return MakeUnexpected(Failure{});
            }

            itemDeclarations.push_back(MakeNotNull(&**itemDeclaration));
        }

        ReferenceResolutionContext resolutionContext(
            nwbFilePath,
            doc,
            *declarations,
            *baseVirtualPathText,
            usedVariables,
            scratchArena
        );

        for(const auto itemDeclaration : itemDeclarations){
            const auto itemType = ToName(itemDeclaration->type);
            if(!itemType){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Asset bunch '{}': declaration type contains an embedded null"), PathToString<tchar>(nwbFilePath));
                return MakeUnexpected(Failure{});
            }
            if(*itemType && Core::Assets::HasCompositeInlineDeclarationRules(**itemType)){
                Vector<Core::Assets::CompositeInlineDeclarationRule, Alloc::ScratchArena> inlineRules(scratchArena);
                Core::Assets::CopyCompositeInlineDeclarationRules(**itemType, inlineRules);
                if(const Metascript::Value* const itemValue = doc.findVariable(itemDeclaration->variable)){
                    if(!ValidateCompositeInlineTargetFields(
                        nwbFilePath,
                        doc,
                        *declarations,
                        *itemValue,
                        Span<const Core::Assets::CompositeInlineDeclarationRule>(inlineRules.data(), inlineRules.size()),
                        nullptr
                    ))
                        return MakeUnexpected(Failure{});
                }
            }
            auto expandedItem = resolutionContext.expandItemDeclaration(*itemDeclaration, s_AssetBunchDiagnosticPrefix);
            if(!expandedItem)
                return MakeUnexpected(Failure{});
            assets.push_back(Move(*expandedItem));
        }
    }

    return assets;
}

Expected<ExpandedAssetMetadataVector> ExpandCompositeAsset(
    const Path& assetRoot,
    const AStringView virtualRoot,
    const Path& nwbFilePath,
    const Core::Metascript::Document& doc,
    Alloc::ScratchArena& scratchArena
){
    using namespace __hidden_assets_bunch_cook;

    ExpandedAssetMetadataVector assets(scratchArena);

    const auto hasComposite = HasCompositeAssetDeclarations(doc);
    if(!hasComposite){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': declaration type contains an embedded null"), PathToString<tchar>(nwbFilePath));
        return MakeUnexpected(Failure{});
    }
    if(!*hasComposite){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': missing composite root declaration"), PathToString<tchar>(nwbFilePath));
        return MakeUnexpected(Failure{});
    }

    const Metascript::Document::Declaration* const rootDeclaration = doc.findDeclaration(Core::Assets::s_MetadataAssetVariable);
    if(!rootDeclaration){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': missing 'asset' declaration"), PathToString<tchar>(nwbFilePath));
        return MakeUnexpected(Failure{});
    }
    const Metascript::Value* const rootValue = doc.findVariable(rootDeclaration->variable);
    if(!rootValue){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': missing 'asset' variable value"), PathToString<tchar>(nwbFilePath));
        return MakeUnexpected(Failure{});
    }

    {
        auto baseVirtualPathText = Core::Assets::AssetPathsDetail::BuildDerivedAssetVirtualPathText(assetRoot, virtualRoot, nwbFilePath, scratchArena, scratchArena);
        if(!baseVirtualPathText)
            return MakeUnexpected(Failure{});
        const auto baseVirtualPath = Name::FromText(AStringView(*baseVirtualPathText));
        if(!baseVirtualPath || !*baseVirtualPath)
            return MakeUnexpected(Failure{});

        const auto declarations = DeclarationLookup::Create(doc, scratchArena);
        if(!declarations)
            return MakeUnexpected(Failure{});

        const auto rootAssetType = ToName(rootDeclaration->type);
        if(!rootAssetType){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': declaration type contains an embedded null"), PathToString<tchar>(nwbFilePath));
            return MakeUnexpected(Failure{});
        }
        const Name effectiveRootAssetType = *rootAssetType ? **rootAssetType : s_NameNone;
        Vector<Core::Assets::CompositeInlineDeclarationRule, Alloc::ScratchArena> inlineRules(scratchArena);
        Core::Assets::CopyCompositeInlineDeclarationRules(effectiveRootAssetType, inlineRules);
        const Span<const Core::Assets::CompositeInlineDeclarationRule> inlineRulesSpan(inlineRules.data(), inlineRules.size());

        const usize declarationCapacity = AddSize(doc.declarations().size(), doc.declarations().size());
        ScratchNameHashSet assetVariableHashes(declarationCapacity, Hasher<NameHash>(), EqualTo<NameHash>(), scratchArena);
        ScratchNameHashSet inlineVariableHashes(declarationCapacity, Hasher<NameHash>(), EqualTo<NameHash>(), scratchArena);
        Vector<NotNull<const Metascript::Document::Declaration*>, Alloc::ScratchArena> auxiliaryDeclarations(scratchArena);
        Vector<NotNull<const Metascript::Document::Declaration*>, Alloc::ScratchArena> inlineDeclarations(scratchArena);
        auxiliaryDeclarations.reserve(doc.declarations().size());
        inlineDeclarations.reserve(doc.declarations().size());

        for(const Metascript::Document::Declaration& declaration : doc.declarations()){
            if(&declaration == rootDeclaration)
                continue;
            const auto typeName = ToName(declaration.type);
            if(!typeName || !*typeName){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': declaration type contains an embedded null"), PathToString<tchar>(nwbFilePath));
                return MakeUnexpected(Failure{});
            }
            if(**typeName == s_MetadataDeclarationTypeName)
                continue;

            const auto variableHash = ComputeNameHash(AStringView(declaration.variable));
            if(!variableHash){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("Composite asset '{}': declaration variable contains an embedded null"), PathToString<tchar>(nwbFilePath));
                return MakeUnexpected(Failure{});
            }
            if(assetVariableHashes.find(*variableHash) != assetVariableHashes.end() || inlineVariableHashes.find(*variableHash) != inlineVariableHashes.end()){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("Composite asset '{}': duplicate declaration variable '{}'")
                    , PathToString<tchar>(nwbFilePath)
                    , ConvertString(declaration.variable)
                );
                return MakeUnexpected(Failure{});
            }
            if(FindCompositeInlineRuleByDeclType(inlineRulesSpan, **typeName) != nullptr){
                inlineVariableHashes.insert(*variableHash);
                inlineDeclarations.push_back(MakeNotNull(&declaration));
                continue;
            }
            assetVariableHashes.insert(*variableHash);
            auxiliaryDeclarations.push_back(MakeNotNull(&declaration));
        }

        ScratchNameHashSet referencedAssetVariableHashes(declarationCapacity, Hasher<NameHash>(), EqualTo<NameHash>(), scratchArena);
        ScratchNameHashSet referencedInlineVariableHashes(declarationCapacity, Hasher<NameHash>(), EqualTo<NameHash>(), scratchArena);
        if(!ValidateCompositeInlineTargetFields(nwbFilePath, doc, *declarations, *rootValue, inlineRulesSpan, &referencedInlineVariableHashes))
            return MakeUnexpected(Failure{});

        ReferenceResolutionContext resolutionContext(
            nwbFilePath,
            doc,
            *declarations,
            *baseVirtualPathText,
            assetVariableHashes,
            scratchArena
        );

        auto resolvedRootValue = resolutionContext.resolveValue(*rootValue, rootValue->arena(), &referencedAssetVariableHashes);
        if(!resolvedRootValue)
            return MakeUnexpected(Failure{});

        for(const auto inlineDeclaration : inlineDeclarations){
            const AStringView variableName = inlineDeclaration->variable;
            const auto variableHash = ComputeNameHash(variableName);
            if(!variableHash || referencedInlineVariableHashes.find(*variableHash) == referencedInlineVariableHashes.end()){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("Composite asset '{}': declaration '{}' is not referenced by 'asset'")
                    , PathToString<tchar>(nwbFilePath)
                    , ConvertString(variableName)
                );
                return MakeUnexpected(Failure{});
            }
        }

        assets.reserve(AddSize(auxiliaryDeclarations.size(), 1u));
        for(const auto itemDeclaration : auxiliaryDeclarations){
            const AStringView variableName = itemDeclaration->variable;
            const auto variableHash = ComputeNameHash(variableName);
            if(!variableHash || referencedAssetVariableHashes.find(*variableHash) == referencedAssetVariableHashes.end()){
                NWB_LOGGER_ERROR(
                    FOUNDATION_TEXT("Composite asset '{}': declaration '{}' is not referenced by 'asset'")
                    , PathToString<tchar>(nwbFilePath)
                    , ConvertString(variableName)
                );
                return MakeUnexpected(Failure{});
            }

            auto expandedItem = resolutionContext.expandItemDeclaration(*itemDeclaration, s_CompositeAssetDiagnosticPrefix, &*variableHash);
            if(!expandedItem)
                return MakeUnexpected(Failure{});
            assets.push_back(Move(*expandedItem));
        }

        assets.push_back(ExpandedAssetMetadata{ effectiveRootAssetType, *baseVirtualPath, Move(*resolvedRootValue) });
    }

    return assets;
}

Expected<ExpandedAssetMetadataVector, AssetBunchExpandFailure::Enum> ExpandAssetBunchForAssetCook(const AssetBunchExpandContext& context){
    const auto hasBunch = HasAssetBunchDeclaration(context.doc);
    if(!hasBunch)
        return MakeUnexpected(AssetBunchExpandFailure::Error);
    if(*hasBunch){
        auto assets = ExpandAssetBunch(context.assetRoot, context.virtualRoot, context.nwbFilePath, context.doc, context.scratchArena);
        if(!assets)
            return MakeUnexpected(AssetBunchExpandFailure::Error);
        return Move(*assets);
    }

    const auto hasComposite = HasCompositeAssetDeclarations(context.doc);
    if(!hasComposite)
        return MakeUnexpected(AssetBunchExpandFailure::Error);
    if(!*hasComposite){
        if(!__hidden_assets_bunch_cook::ValidateSingleAssetCompositeInlineFields(context.nwbFilePath, context.doc, context.scratchArena))
            return MakeUnexpected(AssetBunchExpandFailure::Error);
        return MakeUnexpected(AssetBunchExpandFailure::Unsupported);
    }

    auto assets = ExpandCompositeAsset(context.assetRoot, context.virtualRoot, context.nwbFilePath, context.doc, context.scratchArena);
    if(!assets)
        return MakeUnexpected(AssetBunchExpandFailure::Error);
    return Move(*assets);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

