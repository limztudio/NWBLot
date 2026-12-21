// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "asset_file_discovery.h"
#include "built_asset_format.h"
#include "cook_dependency_registry.h"
#include "cook_entry_registry.h"
#include "expanded_metadata.h"
#include "metadata_extension.h"
#include "metadata_fields.h"

#include <core/assets/paths.h>
#include <core/task/cpu/scheduler.h>

#include <global/sha256.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using ParsedMetadataExtensionMap = CookMap<Name, ParsedMetadataExtension>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename EntryT>
using ParseMetadataValueFn = Expected<EntryT>(*)(Name, const Path&, const Core::Metascript::Value&, AssetArena&, Alloc::ScratchArena&);

template<typename PathArenaT, typename MetadataValue>
[[nodiscard]] inline Expected<b8> ParseMetadataBoolField(
    const ::Path<PathArenaT>& nwbFilePath,
    const AStringView diagnosticPrefix,
    const MetadataValue& value,
    const AStringView fieldLabel,
    const AStringView errorDetailText = "must be an integer boolean (0 or 1)"
){
    if(!value.isInteger()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("{} '{}': field '{}' {}"), ConvertString(diagnosticPrefix), PathToString<tchar>(nwbFilePath), ConvertString(fieldLabel), ConvertString(errorDetailText));
        return MakeUnexpected(Failure{});
    }
    const i64 integerValue = value.asInteger();
    if(integerValue != 0 && integerValue != 1){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("{} '{}': field '{}' must be 0 or 1"), ConvertString(diagnosticPrefix), PathToString<tchar>(nwbFilePath), ConvertString(fieldLabel));
        return MakeUnexpected(Failure{});
    }
    return integerValue != 0;
}

template<typename PathArenaT, typename MetadataValue>
[[nodiscard]] inline b8 ReadOptionalMetadataBoolField(
    const ::Path<PathArenaT>& nwbFilePath,
    const MetadataValue& asset,
    const AStringView diagnosticPrefix,
    const AStringView fieldLabel,
    b8& outValue
){
    const MetadataValue* const fieldValue = asset.findField(fieldLabel);
    if(!fieldValue)
        return true;
    const auto parsed = ParseMetadataBoolField(nwbFilePath, diagnosticPrefix, *fieldValue, fieldLabel, "must be 0 or 1");
    if(!parsed)
        return false;
    outValue = *parsed;
    return true;
}

template<typename PathArenaT, typename MetadataValue>
[[nodiscard]] inline b8 ReadOptionalFiniteF32Field(
    const ::Path<PathArenaT>& nwbFilePath,
    const MetadataValue& asset,
    const AStringView diagnosticPrefix,
    const AStringView fieldLabel,
    f32& outValue
){
    const MetadataValue* const fieldValue = asset.findField(fieldLabel);
    if(!fieldValue)
        return true;
    const auto parsed = ReadMetadataFiniteF32Value(nwbFilePath, *fieldValue, diagnosticPrefix, fieldLabel);
    if(!parsed)
        return false;
    outValue = *parsed;
    return true;
}

template<typename PathArenaT, typename MetadataValue>
[[nodiscard]] inline b8 ReadOptionalI32Field(
    const ::Path<PathArenaT>& nwbFilePath,
    const MetadataValue& asset,
    const AStringView diagnosticPrefix,
    const AStringView fieldLabel,
    i32& outValue
){
    const MetadataValue* const fieldValue = asset.findField(fieldLabel);
    if(!fieldValue)
        return true;
    if(!fieldValue->isInteger()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("{} '{}': field '{}' must be an integer"), ConvertString(diagnosticPrefix), PathToString<tchar>(nwbFilePath), ConvertString(fieldLabel));
        return false;
    }
    const i64 integerValue = fieldValue->asInteger();
    if(integerValue < static_cast<i64>(Limit<i32>::s_Min) || integerValue > static_cast<i64>(Limit<i32>::s_Max)){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("{} '{}': field '{}' is outside the supported 32-bit signed integer range"), ConvertString(diagnosticPrefix), PathToString<tchar>(nwbFilePath), ConvertString(fieldLabel));
        return false;
    }
    outValue = static_cast<i32>(integerValue);
    return true;
}

template<typename EntryT, ParseMetadataValueFn<EntryT> ParseValFn>
[[nodiscard]] inline Expected<EntryT> ParseCookMetadataDocument(
    const Path& assetRoot,
    const AStringView virtualRoot,
    const Path& nwbFilePath,
    const Core::Metascript::Document& doc,
    const AStringView diagnosticPrefix,
    AssetArena& arena,
    Alloc::ScratchArena& scratchArena
){
    return ParseCookMetadataDocument<EntryT>(assetRoot, virtualRoot, nwbFilePath, doc, diagnosticPrefix, [&](const Name virtualPath, const Core::Metascript::Value& asset){
        return ParseValFn(virtualPath, nwbFilePath, asset, arena, scratchArena);
    }, scratchArena);
}

template<typename EntryT, typename Reader>
[[nodiscard]] inline Expected<EntryT> ReadCookDependencyWith(const CookDependencyItemContext& context, const AStringView prefix, Reader&& reader){
    const auto read = [&](const Name path, const Core::Metascript::Value& value){
        if constexpr(requires{ reader(context.arena, context.assetType, path, context.nwbFilePath, value); })
            return reader(context.arena, context.assetType, path, context.nwbFilePath, value);
        else if constexpr(requires{ reader(context.assetType, path, context.nwbFilePath, value); })
            return reader(context.assetType, path, context.nwbFilePath, value);
        else if constexpr(requires{ reader(context.arena, path, context.nwbFilePath, value); })
            return reader(context.arena, path, context.nwbFilePath, value);
        else
            return reader(path, context.nwbFilePath, value);
    };
    if(context.document)
        return ParseCookMetadataDocument<EntryT>(context.assetRoot, context.virtualRoot, context.nwbFilePath, *context.document, prefix, read, context.scratchArena);
    return read(context.virtualPath, context.asset);
}

template<typename EntryT>
[[nodiscard]] inline Expected<EntryT> ReadCookDependencyEntry(const CookDependencyItemContext& context, const AStringView prefix, Expected<EntryT>(*reader)(Name, const Path&, const Core::Metascript::Value&)){
    return ReadCookDependencyWith<EntryT>(context, prefix, reader);
}

template<typename EntryT>
[[nodiscard]] inline Expected<EntryT> ReadCookDependencyEntry(const CookDependencyItemContext& context, const AStringView prefix, Expected<EntryT>(*reader)(::ArenaBase&, Name, const Path&, const Core::Metascript::Value&)){
    return ReadCookDependencyWith<EntryT>(context, prefix, reader);
}

template<typename EntryT>
[[nodiscard]] inline Expected<EntryT> ReadCookDependencyEntry(const CookDependencyItemContext& context, const AStringView prefix, Expected<EntryT>(*reader)(Name, Name, const Path&, const Core::Metascript::Value&)){
    return ReadCookDependencyWith<EntryT>(context, prefix, reader);
}

template<typename EntryT>
[[nodiscard]] inline Expected<EntryT> ReadCookDependencyEntry(const CookDependencyItemContext& context, const AStringView prefix, Expected<EntryT>(*reader)(::ArenaBase&, Name, Name, const Path&, const Core::Metascript::Value&)){
    return ReadCookDependencyWith<EntryT>(context, prefix, reader);
}

template<typename EntryT, ParseMetadataValueFn<EntryT> ParseValFn>
[[nodiscard]] inline Expected<EntryT> ParseCookDependencyEntry(const CookDependencyItemContext& context, const AStringView diagnosticPrefix){
    return context.document
        ? ParseCookMetadataDocument<EntryT, ParseValFn>(context.assetRoot, context.virtualRoot, context.nwbFilePath, *context.document, diagnosticPrefix, context.arena, context.scratchArena)
        : ParseValFn(context.virtualPath, context.nwbFilePath, context.asset, context.arena, context.scratchArena)
    ;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct NwbFileAssetCacheRecord{
    Path cacheFilePath;
    CookString sourcePathText;
    CookVector<Name> cachedVirtualPaths;
    CookVector<Name> cachedAssetTypes;
    Sha256Digest paramSha256 = {};
    b8 standalone = false;
    b8 loadedFromCache = false;
    b8 canWriteCache = false;


public:
    explicit NwbFileAssetCacheRecord(CookArena& arena)noexcept
        : cacheFilePath(arena)
        , sourcePathText(arena)
        , cachedVirtualPaths(arena)
        , cachedAssetTypes(arena)
    {}
};

using NwbFileAssetCacheRecordVector = CookVector<NwbFileAssetCacheRecord>;

struct ParsedAssetMetadata{
    CookArena& arena;
    CookEntryRegistry entryRegistry;
    ParsedMetadataExtensionMap extensions;
    NwbFileAssetCacheRecordVector fileCacheRecords;


public:
    explicit ParsedAssetMetadata(CookArena& arena)
        : arena(arena)
        , entryRegistry(arena)
        , extensions(0, Hasher<Name>(), EqualTo<Name>(), arena)
        , fileCacheRecords(arena)
    {}
};

template<typename T>
[[nodiscard]] T* FindParsedMetadataExtension(const Name& extensionName, ParsedAssetMetadata& inOutMetadata)noexcept{
    auto found = inOutMetadata.extensions.find(extensionName);
    if(found == inOutMetadata.extensions.end() || !found.value())
        return nullptr;
    if(found.value().getDeleter().destroyFunction() != &ParsedMetadataExtensionDeleter::DestroyObject<T>)
        return nullptr;
    return static_cast<T*>(found.value().get());
}

template<typename T>
[[nodiscard]] const T* FindParsedMetadataExtension(const Name& extensionName, const ParsedAssetMetadata& metadata)noexcept{
    auto found = metadata.extensions.find(extensionName);
    if(found == metadata.extensions.end() || !found.value())
        return nullptr;
    if(found.value().getDeleter().destroyFunction() != &ParsedMetadataExtensionDeleter::DestroyObject<T>)
        return nullptr;
    return static_cast<const T*>(found.value().get());
}

template<typename T, typename... Args>
[[nodiscard]] T& RequireParsedMetadataExtension(const Name& extensionName, ParsedAssetMetadata& inOutMetadata, Args&&... args){
    auto existing = inOutMetadata.extensions.find(extensionName);
    if(existing != inOutMetadata.extensions.end() && existing.value()){
        if(existing.value().getDeleter().destroyFunction() != &ParsedMetadataExtensionDeleter::DestroyObject<T>){
            FOUNDATION_ASSERT_MSG(false, FOUNDATION_TEXT("AssetCook metadata extension type mismatch"));
            throw RuntimeException("AssetCook metadata extension type mismatch");
        }
        return *static_cast<T*>(existing.value().get());
    }

    ParsedMetadataExtension pending = MakeParsedMetadataExtension<T>(inOutMetadata.arena, Forward<Args>(args)...);
    auto inserted = inOutMetadata.extensions.try_emplace(extensionName, Move(pending));
    if(!inserted.second && !inserted.first.value())
        inserted.first.value() = Move(pending);
    return *static_cast<T*>(inserted.first.value().get());
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AssetMetadataParseResult{
    enum Enum : u8{
        Unsupported,
        Parsed,
        Error
    };
};

struct AssetDocumentMetadataParseContext{
    CookArena& cookArena;
    const DiscoveredNwbFile& discoveredNwbFile;
    Name assetType = s_NameNone;
    const Core::Metascript::Document& doc;
    ParsedAssetMetadata& parsedMetadata;
    ScratchArena& scratchArena;
};

using AssetDocumentMetadataParseFunction = AssetMetadataParseResult::Enum (*)(AssetDocumentMetadataParseContext& context);

class AssetMetadataParserAutoRegistrar final{
public:
    explicit AssetMetadataParserAutoRegistrar(AssetDocumentMetadataParseFunction documentFunction);
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AssetBunchExpandFailure{
    enum Enum : u8{
        Unsupported,
        Error
    };
};

struct AssetBunchExpandContext{
    const Path& assetRoot;
    AStringView virtualRoot;
    const Path& nwbFilePath;
    const Core::Metascript::Document& doc;
    ScratchArena& scratchArena;
};

using AssetBunchExpandFunction = Expected<ExpandedAssetMetadataVector, AssetBunchExpandFailure::Enum> (*)(const AssetBunchExpandContext& context);

class AssetBunchExpanderAutoRegistrar final{
public:
    explicit AssetBunchExpanderAutoRegistrar(AssetBunchExpandFunction function);
};

class CompositeRootAssetTypeAutoRegistrar final{
public:
    explicit CompositeRootAssetTypeAutoRegistrar(const Name& assetType);
};

inline constexpr AStringView s_CompositeInlineTypeKey = "$type";

struct CompositeInlineListFieldRule{
    Name rootAssetType = s_NameNone;
    AStringView targetListField{};
};

class CompositeInlineListFieldAutoRegistrar final{
public:
    explicit CompositeInlineListFieldAutoRegistrar(const CompositeInlineListFieldRule& rule);
};

template<typename Asset>
class CompositeRootRegistration final{
public:
    CompositeRootRegistration() : m_registration(Asset::AssetTypeName()){}

private:
    CompositeRootAssetTypeAutoRegistrar m_registration;
};

struct AssetPairedSidecarRule{
    AStringView sidecarExtension;
};

struct CookExternalSourceCollectContext{
    const DiscoveredNwbFile& discoveredNwbFile;
    const Path& repoRoot;
    Span<const ResolvedAssetRoot> logicRoots;
    Span<const ResolvedAssetRoot> subsystemRoots;
    AStringView metaText;
    ScratchArena& scratchArena;
    const Core::Metascript::Document* (*ensureParsedDocument)(void* user) = nullptr;
    void* ensureParsedDocumentUser = nullptr;


public:
    [[nodiscard]] Optional<NotNull<const Core::Metascript::Document*>> parseDocument()const noexcept{
        if(!ensureParsedDocument)
            return {};
        if(const Core::Metascript::Document* doc = ensureParsedDocument(ensureParsedDocumentUser))
            return MakeNotNull(doc);
        return {};
    }
};

struct CookExternalSourceOutput{
    Vector<::Path<ScratchArena>, ScratchArena>& paths;
    b8& canUseCache;


public:
    void addPath(const AStringView pathText){
        paths.emplace_back(paths.get_allocator().arena(), pathText);
    }
    template<typename ArenaT>
    void addPath(const ::Path<ArenaT>& path){
        paths.emplace_back(paths.get_allocator().arena(), path);
    }
    void disableCache()noexcept{
        canUseCache = false;
    }
};

using CookExternalSourceCollectorFunction = b8 (*)(
    const CookExternalSourceCollectContext& context,
    Vector<::Path<ScratchArena>, ScratchArena>& outPaths,
    b8& outCanUseCache
);

class NonStandaloneAssetTypeAutoRegistrar final{
public:
    explicit NonStandaloneAssetTypeAutoRegistrar(const Name& assetType, AStringView tokenText = {});
};

template<typename Asset>
class NonStandaloneAssetRegistration final{
public:
    NonStandaloneAssetRegistration() : m_registration(Asset::AssetTypeName(), Asset::s_AssetTypeText){}
private:
    NonStandaloneAssetTypeAutoRegistrar m_registration;
};

class AssetPairedSidecarRuleAutoRegistrar final{
public:
    explicit AssetPairedSidecarRuleAutoRegistrar(const AssetPairedSidecarRule& rule);
};

class CookExternalSourceCollectorAutoRegistrar final{
public:
    explicit CookExternalSourceCollectorAutoRegistrar(CookExternalSourceCollectorFunction function);
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void RegisterCompositeRootAssetType(const Name& assetType);
[[nodiscard]] b8 IsCompositeRootAssetType(const Name& assetType);
void RegisterCompositeInlineListFieldRule(const CompositeInlineListFieldRule& rule);
[[nodiscard]] b8 HasCompositeInlineListFieldRules(const Name& rootAssetType);
void CopyCompositeInlineListFieldRules(const Name& rootAssetType, Vector<CompositeInlineListFieldRule, ScratchArena>& outRules);
void RegisterNonStandaloneAssetType(const Name& assetType, AStringView tokenText = {});
[[nodiscard]] b8 IsLikelyNonStandaloneFirstToken(AStringView firstToken);
void RegisterAssetPairedSidecarRule(const AssetPairedSidecarRule& rule);
void RegisterCookExternalSourceCollector(CookExternalSourceCollectorFunction function);
[[nodiscard]] b8 AddPlannedFileCount(u64 additionalFileCount, u64& inOutPlannedFileCount);
[[nodiscard]] AssetMetadataParseResult::Enum TryAutoCollectedDocumentMetadataParsers(AssetDocumentMetadataParseContext& context);
[[nodiscard]] Expected<ExpandedAssetMetadataVector, AssetBunchExpandFailure::Enum> TryAutoCollectedAssetBunchExpanders(const AssetBunchExpandContext& context);
[[nodiscard]] b8 ParseAssetMetadata(CookArena& cookArena, Core::CpuTaskScheduler& cpuScheduler, ScratchArena& scratchArena, ParsedAssetMetadata& outMetadata, Span<const DiscoveredNwbFile> nwbFiles, const Path& repoRoot, Span<const ResolvedAssetRoot> logicRoots, Span<const ResolvedAssetRoot> subsystemRoots, const Path& assetCacheDirectory, b8 allowEmptyMetadata = false);

#define NWB_COOK_DISPATCH(fn) \
    [](auto&&... __nwbCookArgs) -> decltype(fn(::Forward<decltype(__nwbCookArgs)>(__nwbCookArgs)...)){ \
        return fn(::Forward<decltype(__nwbCookArgs)>(__nwbCookArgs)...); \
    }

namespace CookEntryRegistrationDetail{
template<typename Read>
[[nodiscard]] consteval b8 CanInvokeDocumentReader()noexcept{
    return requires(
        Read read,
        CookEntryParseContext& context,
        const Path& root,
        AStringView virtualRoot,
        const Path& path,
        const Core::Metascript::Document& document
    ){
        read(context.cookArena, root, virtualRoot, path, document);
    } || requires(
        Read read,
        const Path& root,
        AStringView virtualRoot,
        const Path& path,
        const Core::Metascript::Document& document
    ){
        read(root, virtualRoot, path, document);
    };
}

template<typename Read>
[[nodiscard]] inline decltype(auto) InvokeDocumentReader(
    CookEntryParseContext& context,
    const Path& root,
    const AStringView virtualRoot,
    const Path& path,
    const Core::Metascript::Document& document
){
    if constexpr(requires(Read read){ read(context.cookArena, root, virtualRoot, path, document); })
        return Read{}(context.cookArena, root, virtualRoot, path, document);
    else
        return Read{}(root, virtualRoot, path, document);
}

template<typename Read>
[[nodiscard]] inline decltype(auto) InvokeValueReader(
    CookEntryParseContext& context,
    const Name virtualPath,
    const Path& path,
    const Core::Metascript::Value& value
){
    if constexpr(requires(Read read){ read(context.cookArena, context.declaredAssetType, virtualPath, path, value); })
        return Read{}(context.cookArena, context.declaredAssetType, virtualPath, path, value);
    else if constexpr(requires(Read read){ read(context.declaredAssetType, virtualPath, path, value); })
        return Read{}(context.declaredAssetType, virtualPath, path, value);
    else if constexpr(requires(Read read){ read(context.cookArena, virtualPath, path, value, context.cpuScheduler); })
        return Read{}(context.cookArena, virtualPath, path, value, context.cpuScheduler);
    else if constexpr(requires(Read read){ read(virtualPath, path, value, context.cpuScheduler); })
        return Read{}(virtualPath, path, value, context.cpuScheduler);
    else if constexpr(requires(Read read){ read(context.cookArena, virtualPath, path, value); })
        return Read{}(context.cookArena, virtualPath, path, value);
    else
        return Read{}(virtualPath, path, value);
}

template<typename Build>
[[nodiscard]] inline decltype(auto) InvokeAssetBuilder(AssetArena& arena, auto& entry){
    if constexpr(requires(Build build){ build(arena, entry); })
        return Build{}(arena, entry);
    else
        return Build{}(entry);
}
};

template<typename Entry, typename Asset, typename Codec, const AStringView& DiagnosticPrefix, b8 AcceptsValue, typename Read, typename Build>
[[nodiscard]] inline b8 RegisterCookEntry(
    CookEntryRegistry& registry,
    const TStringView label,
    const b8 logsFailure,
    Read,
    Build
){
    using Bucket = CookEntryBucket<Entry, Asset, Codec>;
    typename Bucket::DocumentParseFunction readDocument;
    typename Bucket::ValueParseFunction readValue = nullptr;
    if constexpr(!AcceptsValue && CookEntryRegistrationDetail::CanInvokeDocumentReader<Read>()){
        readDocument = [](const Path& root, const AStringView virtualRoot, const Path& path, const Core::Metascript::Document& document, CookEntryParseContext& context){
            return CookEntryRegistrationDetail::InvokeDocumentReader<Read>(context, root, virtualRoot, path, document);
        };
    }
    else{
        readDocument = [](const Path& root, const AStringView virtualRoot, const Path& path, const Core::Metascript::Document& document, CookEntryParseContext& context){
            return ParseCookMetadataDocument<Entry>(root, virtualRoot, path, document, DiagnosticPrefix, [&](const Name virtualPath, const Core::Metascript::Value& value){
                return CookEntryRegistrationDetail::InvokeValueReader<Read>(context, virtualPath, path, value);
            }, context.scratchArena);
        };
        if constexpr(AcceptsValue){
            readValue = [](const Name virtualPath, const Path& path, const Core::Metascript::Value& value, CookEntryParseContext& context){
                return CookEntryRegistrationDetail::InvokeValueReader<Read>(context, virtualPath, path, value);
            };
        }
    }
    const typename Bucket::BuildAssetFunction build = [](Entry& entry, AssetArena& arena, ScratchArena&){
        return CookEntryRegistrationDetail::InvokeAssetBuilder<Build>(arena, entry);
    };
    return RegisterDocumentValueCookEntry<Entry, Asset, Codec>(label, readDocument, readValue, build, logsFailure, registry);
}

#define NWB_REGISTER_COOK_ENTRY(entryType, assetType, codecType, diagnosticPrefix, acceptsValue, labelLiteral, logsFailure, parseFn, buildFn) \
    static ::NWB::Core::Assets::CookEntryAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbCookEntryRegistrar_)( \
        [](::NWB::Core::Assets::CookEntryRegistry& registry){ \
            return ::NWB::Core::Assets::RegisterCookEntry<entryType, assetType, codecType, diagnosticPrefix, acceptsValue>( \
                registry, \
                FOUNDATION_TEXT(labelLiteral), \
                logsFailure, \
                NWB_COOK_DISPATCH(parseFn), \
                NWB_COOK_DISPATCH(buildFn) \
            ); \
        } \
    );

#define NWB_REGISTER_COMPONENT_COOK_ENTRY(entryType, assetType, codecType, diagnosticPrefix, parseFn) \
    static ::NWB::Core::Assets::CookEntryAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbCookEntryRegistrar_)( \
        [](::NWB::Core::Assets::CookEntryRegistry& registry){ \
            return ::NWB::Core::Assets::RegisterCookEntry<entryType, assetType, codecType, diagnosticPrefix, true>( \
                registry, \
                FOUNDATION_TEXT("component"), \
                true, \
                NWB_COOK_DISPATCH(parseFn), \
                [](const entryType& entry) -> ::Expected<assetType>{ \
                    assetType asset(entry.virtualPath); \
                    asset.component = entry.component; \
                    if(!asset.validatePayload()) \
                        return ::MakeUnexpected(::Failure{}); \
                    return asset; \
                } \
            ); \
        } \
    );

#define NWB_REGISTER_ASSET_PAIRED_SIDECAR(extensionExpr) \
    static ::NWB::Core::Assets::AssetPairedSidecarRuleAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbAssetPairedSidecarRegistrar_)( \
        { .sidecarExtension = (extensionExpr) } \
    );

#define NWB_REGISTER_ASSET_DOCUMENT_METADATA_PARSER(docFn) \
    static ::NWB::Core::Assets::AssetMetadataParserAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbAssetMetadataParserRegistrar_)(&docFn);

#define NWB_REGISTER_COOK_EXTERNAL_SOURCE_COLLECTOR(collectFn) \
    static ::NWB::Core::Assets::CookExternalSourceCollectorAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbCookExternalSourceRegistrar_)( \
        []( \
            const ::NWB::Core::Assets::CookExternalSourceCollectContext& context, \
            ::Vector<::Path<::NWB::Core::Assets::ScratchArena>, ::NWB::Core::Assets::ScratchArena>& outPaths, \
            ::b8& outCanUseCache \
        ) -> ::b8{ \
            ::NWB::Core::Assets::CookExternalSourceOutput output{ outPaths, outCanUseCache }; \
            return collectFn(context, output); \
        } \
    );

template<typename Entry, typename Asset, typename Codec, const AStringView& DiagnosticPrefix, typename Match, typename Read, typename Build>
[[nodiscard]] inline b8 RegisterDynamicCookEntry(
    CookEntryRegistry& registry,
    const TStringView label,
    const b8 logsFailure,
    Match,
    Read,
    Build
){
    using Bucket = CookEntryBucket<Entry, Asset, Codec>;
    typename Bucket::DocumentParseFunction readDocument = [](const Path& root, const AStringView virtualRoot, const Path& path, const Core::Metascript::Document& document, CookEntryParseContext& context){
        return ParseCookMetadataDocument<Entry>(root, virtualRoot, path, document, DiagnosticPrefix, [&](const Name virtualPath, const Core::Metascript::Value& value){
            return CookEntryRegistrationDetail::InvokeValueReader<Read>(context, virtualPath, path, value);
        }, context.scratchArena);
    };
    typename Bucket::ValueParseFunction readValue = [](const Name virtualPath, const Path& path, const Core::Metascript::Value& value, CookEntryParseContext& context){
        return CookEntryRegistrationDetail::InvokeValueReader<Read>(context, virtualPath, path, value);
    };
    const typename Bucket::BuildAssetFunction build = [](Entry& entry, AssetArena& arena, ScratchArena&){
        return CookEntryRegistrationDetail::InvokeAssetBuilder<Build>(arena, entry);
    };
    const CookEntryDynamicTypeMatcher matcher = [](const Name assetType, const Span<const ResolvedAssetRoot> logicRoots){
        return Match{}(assetType, logicRoots);
    };
    return registry.registerDynamicType<Entry, Asset, Codec>(Asset::AssetTypeName(), label, matcher, readDocument, readValue, build, logsFailure);
}

#define NWB_REGISTER_DYNAMIC_COOK_ENTRY(entryType, assetType, codecType, diagnosticPrefix, labelLiteral, logsFailure, matchFn, parseFn, buildFn) \
    static ::NWB::Core::Assets::CookEntryAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbDynamicCookEntryRegistrar_)( \
        [](::NWB::Core::Assets::CookEntryRegistry& registry){ \
            return ::NWB::Core::Assets::RegisterDynamicCookEntry<entryType, assetType, codecType, diagnosticPrefix>( \
                registry, \
                FOUNDATION_TEXT(labelLiteral), \
                logsFailure, \
                NWB_COOK_DISPATCH(matchFn), \
                NWB_COOK_DISPATCH(parseFn), \
                NWB_COOK_DISPATCH(buildFn) \
            ); \
        } \
    );

#define NWB_REGISTER_COMPOSITE_INLINE_LIST_FIELD(rootAssetTypeExpr, targetListFieldExpr) \
    static ::NWB::Core::Assets::CompositeInlineListFieldAutoRegistrar NWB_ASSETS_UNIQUE_NAME(s_NwbCompositeInlineListFieldRegistrar_)( \
        ::NWB::Core::Assets::CompositeInlineListFieldRule{ ::Name(rootAssetTypeExpr), (targetListFieldExpr) } \
    );


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

