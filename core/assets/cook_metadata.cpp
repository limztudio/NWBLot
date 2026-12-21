// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cook_metadata_internal.h"
#include "asset_producer_fingerprint.h"

#include <core/common/log.h>

#include <global/filesystem/operations.h>
#include <global/scope_exit.h>
#include <global/source_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_cook_metadata{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static void LogMetascriptParseErrors(const Path& nwbFilePath, const Core::Metascript::Document& doc){
    for(const Core::Metascript::ParseError& err : doc.errors()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: meta '{}' parse error at {}:{}: {}"), PathToString<tchar>(nwbFilePath), err.line, err.column, ConvertString(AStringView(err.message)));
    }
}

[[nodiscard]] static Expected<Core::Metascript::Document> ParseMetascriptDocumentText(const Path& nwbFilePath, const AStringView metaText, CookArena& cookArena){
    Core::Metascript::Document doc(cookArena);
    if(!doc.parse(metaText)){
        LogMetascriptParseErrors(nwbFilePath, doc);
        return MakeUnexpected(Failure{});
    }
    return doc;
}

[[nodiscard]] static b8 ParseDeclaredAssetItem(
    const DiscoveredNwbFile& discoveredNwbFile,
    const usize nwbFileIndex,
    const u32 nwbSubIndex,
    const Name assetType,
    const Name virtualPath,
    const Core::Metascript::Value& asset,
    const Span<const ResolvedAssetRoot> logicRoots,
    const CookMetadataDetail::CookMetadataRegistrySnapshot& registrySnapshot,
    CookArena& cookArena,
    Core::CpuTaskScheduler& cpuScheduler,
    ScratchArena& scratchArena,
    CookEntryPathHashSet& seenPropertyAssetPathHashes,
    ParsedAssetMetadata& outMetadata,
    b8& inOutStandalone
){
    if(CookMetadataDetail::IsNonStandaloneAssetType(registrySnapshot, assetType))
        inOutStandalone = false;

    CookEntryParseContext parseContext{ cookArena, cpuScheduler, scratchArena, seenPropertyAssetPathHashes, logicRoots, assetType, nwbFileIndex, nwbSubIndex };
    return outMetadata.entryRegistry.parseValue(assetType, virtualPath, discoveredNwbFile.filePath, asset, parseContext);
}

[[nodiscard]] static b8 ParseSingleAssetDocument(
    const DiscoveredNwbFile& discoveredNwbFile,
    const usize nwbFileIndex,
    const Core::Metascript::Document& doc,
    const Span<const ResolvedAssetRoot> logicRoots,
    const CookMetadataDetail::CookMetadataRegistrySnapshot& registrySnapshot,
    CookArena& cookArena,
    Core::CpuTaskScheduler& cpuScheduler,
    ScratchArena& scratchArena,
    CookEntryPathHashSet& seenPropertyAssetPathHashes,
    ParsedAssetMetadata& outMetadata,
    b8& inOutStandalone
){
    const auto* assetDeclaration = doc.findDeclaration(s_MetadataAssetVariable);
    if(!assetDeclaration){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: meta '{}' is missing asset declaration '{}'"), PathToString<tchar>(discoveredNwbFile.filePath), ConvertString(s_MetadataAssetVariable));
        return false;
    }
    const AStringView rawAssetTypeText(assetDeclaration->type);
    const auto assetTypeResult = ToName(rawAssetTypeText);
    if(!assetTypeResult){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: asset type contains an embedded null in meta '{}'"), PathToString<tchar>(discoveredNwbFile.filePath));
        return false;
    }
    const Name assetType = *assetTypeResult ? **assetTypeResult : s_NameNone;
    AssetDocumentMetadataParseContext metadataParseContext{ cookArena, discoveredNwbFile, assetType, doc, outMetadata, scratchArena };
    const AssetMetadataParseResult::Enum metadataParseResult = CookMetadataDetail::TryDocumentMetadataParsers(registrySnapshot, metadataParseContext);
    if(metadataParseResult == AssetMetadataParseResult::Parsed){
        inOutStandalone = false;
        return true;
    }
    if(metadataParseResult == AssetMetadataParseResult::Error)
        return false;

    if(outMetadata.entryRegistry.hasParser(assetType, logicRoots)){
        if(CookMetadataDetail::IsNonStandaloneAssetType(registrySnapshot, assetType))
            inOutStandalone = false;

        CookEntryParseContext parseContext{ cookArena, cpuScheduler, scratchArena, seenPropertyAssetPathHashes, logicRoots, assetType, nwbFileIndex, 0u };
        return outMetadata.entryRegistry.parseDocument(assetType, discoveredNwbFile.assetRoot, discoveredNwbFile.virtualRoot.view(), discoveredNwbFile.filePath, doc, parseContext);
    }

    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: unsupported asset type '{}' in meta '{}'"), ConvertString(rawAssetTypeText), PathToString<tchar>(discoveredNwbFile.filePath));
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 AddPlannedFileCount(const u64 additionalFileCount, u64& inOutPlannedFileCount){
    if(inOutPlannedFileCount > Limit<u64>::s_Max - additionalFileCount){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: planned file count overflow"));
        return false;
    }

    inOutPlannedFileCount += additionalFileCount;
    return true;
}

b8 ParseAssetMetadata(
    CookArena& cookArena,
    Core::CpuTaskScheduler& cpuScheduler,
    ScratchArena& scratchArena,
    ParsedAssetMetadata& outMetadata,
    const Span<const DiscoveredNwbFile> nwbFiles,
    const Path& repoRoot,
    const Span<const ResolvedAssetRoot> logicRoots,
    const Span<const ResolvedAssetRoot> subsystemRoots,
    const Path& assetCacheDirectory,
    const b8 allowEmptyMetadata
){
    CookEntryPathHashSet seenPropertyAssetPathHashes(0, Hasher<NameHash>(), EqualTo<NameHash>(), scratchArena);

    seenPropertyAssetPathHashes.reserve(nwbFiles.size());

    b8 useAssetCache = !assetCacheDirectory.empty();
    Sha256Digest producerDigest = {};
    CookMetadataDetail::CookMetadataRegistrySnapshot registrySnapshot(scratchArena);
    Optional<CookMetadataDetail::CookExternalSourceDigestCache> externalDigestCache;
    if(!nwbFiles.empty())
        CookMetadataDetail::CaptureMetadataRegistrySnapshot(registrySnapshot);
    if(useAssetCache && !nwbFiles.empty()){
        AssetProducerFingerprint::Resolve(useAssetCache, producerDigest);
        if(useAssetCache)
            externalDigestCache.emplace();
    }
    CookMetadataDetail::CookExternalSourceDigestCache* const externalDigestCachePtr = externalDigestCache ? &*externalDigestCache : nullptr;

    outMetadata.fileCacheRecords.clear();
    if(useAssetCache){
        outMetadata.fileCacheRecords.reserve(nwbFiles.size());
        for(usize fileIndex = 0u; fileIndex < nwbFiles.size(); ++fileIndex)
            outMetadata.fileCacheRecords.emplace_back(cookArena);
    }

    struct PreparedCookMetaFile final{
        AInteropString metaText;
        AInteropString sourcePathText;
        AInteropString cacheFileName;
        UniquePtr<CookMetadataDetail::LazyCookDocumentParser<Core::Metascript::MetaArena>> parsedDocument;
        Sha256Digest paramSha256 = {};
        b8 readOk = false;
        b8 canUseCache = false;
    };

    Vector<PreparedCookMetaFile, ScratchArena> preparedFiles(scratchArena);
    b8 useParallelPrep = nwbFiles.size() >= 4u && cpuScheduler.isParallelEnabled();
    if(useParallelPrep){
        preparedFiles.resize(nwbFiles.size());
        const auto prepResult = cpuScheduler.parallelFor(usize{ 0u }, nwbFiles.size(), [&](const usize fileIndex){
            Alloc::ScratchArena workerScratch;
            ScratchString sourcePathText{workerScratch};
            ScratchString cacheFileName{workerScratch};
            PreparedCookMetaFile& entry = preparedFiles[fileIndex];
            const DiscoveredNwbFile& discoveredNwbFile = nwbFiles[fileIndex];
            if(!ReadTextFile(discoveredNwbFile.filePath, entry.metaText))
                return;
            entry.readOk = true;
            StripUtf8Bom(entry.metaText);
            if(useAssetCache){
                entry.parsedDocument = MakeUnique<CookMetadataDetail::LazyCookDocumentParser<Core::Metascript::MetaArena>>();
                entry.parsedDocument->metaText = AStringView(entry.metaText);
                entry.parsedDocument->arenaName = Name("cook_meta/prep_doc");
                entry.canUseCache = CookMetadataDetail::ComputeNwbFileAssetCacheData(
                    workerScratch,
                    sourcePathText,
                    cacheFileName,
                    entry.paramSha256,
                    externalDigestCachePtr,
                    entry.parsedDocument.get(),
                    discoveredNwbFile,
                    repoRoot,
                    logicRoots,
                    subsystemRoots,
                    AStringView(entry.metaText),
                    producerDigest,
                    registrySnapshot,
                    &CookMetadataDetail::LazyCookDocumentParser<Core::Metascript::MetaArena>::Ensure
                );
                entry.sourcePathText.assign(sourcePathText.data(), sourcePathText.size());
                entry.cacheFileName.assign(cacheFileName.data(), cacheFileName.size());
            }
        });
        if(!prepResult){
            preparedFiles.clear();
            useParallelPrep = false;
        }
    }

    ScratchArena fileScratchArena;

    b8 parsedAnyMetadata = false;
    for(usize fileIndex = 0u; fileIndex < nwbFiles.size(); ++fileIndex){
        Alloc::ScratchArena::Scope fileScratchScope(fileScratchArena);
        ScopeExit releasePreparedDoc([&]()noexcept{
            if(useParallelPrep)
                preparedFiles[fileIndex].parsedDocument.reset();
        });
        ScratchString metaText{fileScratchArena};
        ScratchString sourcePathText{fileScratchArena};
        ScratchString cacheFileName{fileScratchArena};

        const DiscoveredNwbFile& discoveredNwbFile = nwbFiles[fileIndex];
        AStringView metaTextView;
        if(useParallelPrep){
            const PreparedCookMetaFile& prepared = preparedFiles[fileIndex];
            if(!prepared.readOk){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: failed to read meta '{}'"), PathToString<tchar>(discoveredNwbFile.filePath));
                return false;
            }
            metaTextView = AStringView(prepared.metaText);
        }
        else{
            metaText.clear();
            if(!ReadTextFile(discoveredNwbFile.filePath, metaText)){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: failed to read meta '{}'"), PathToString<tchar>(discoveredNwbFile.filePath));
                return false;
            }
            StripUtf8Bom(metaText);
            metaTextView = AStringView(metaText);
        }

        CookMetadataDetail::LazyCookDocumentParser<CookArena> serialParser;
        serialParser.metaText = metaTextView;
        serialParser.arena = &cookArena;

        if(useAssetCache){
            NwbFileAssetCacheRecord& cacheRecord = outMetadata.fileCacheRecords[fileIndex];
            const AStringView firstToken = ReadFirstIdentifierAfterCComments(metaTextView);
            if(useParallelPrep){
                const PreparedCookMetaFile& prepared = preparedFiles[fileIndex];
                CookMetadataDetail::PopulateNwbFileAssetCacheRecord(
                    assetCacheDirectory,
                    AStringView(prepared.sourcePathText),
                    AStringView(prepared.cacheFileName),
                    prepared.paramSha256,
                    prepared.canUseCache,
                    cacheRecord
                );
            }
            else{
                CookMetadataDetail::PrepareNwbFileAssetCacheRecord(
                    fileScratchArena,
                    sourcePathText,
                    cacheFileName,
                    cacheRecord,
                    externalDigestCachePtr,
                    &serialParser,
                    assetCacheDirectory,
                    discoveredNwbFile,
                    repoRoot,
                    logicRoots,
                    subsystemRoots,
                    metaTextView,
                    producerDigest,
                    registrySnapshot,
                    &CookMetadataDetail::LazyCookDocumentParser<CookArena>::Ensure
                );
            }

#if !defined(NWB_BUILDMODE)
            if(cacheRecord.canWriteCache && !CookMetadataDetail::IsLikelyNonStandaloneFirstToken(registrySnapshot, firstToken)){
                const auto cacheResult = CookMetadataDetail::TryLoadNwbFileAssetCache(
                    cacheRecord,
                    fileScratchArena,
                    seenPropertyAssetPathHashes,
                    outMetadata,
                    registrySnapshot
                );
                if(cacheResult == CookMetadataDetail::NwbCacheLoadResult::Error)
                    return false;
                if(cacheResult == CookMetadataDetail::NwbCacheLoadResult::Hit){
                    cacheRecord.standalone = true;
                    cacheRecord.loadedFromCache = true;
                    parsedAnyMetadata = true;
                    NWB_LOGGER_INFO(FOUNDATION_TEXT("AssetCook: '{}' is already cached at '{}'"), PathToString<tchar>(discoveredNwbFile.filePath), PathToString<tchar>(cacheRecord.cacheFilePath));
                    continue;
                }
            }
#else
            (void)firstToken;
#endif
        }

        Optional<Core::Metascript::Document> localParsedDoc;
        const Core::Metascript::Document* docPtr = nullptr;
        if(useParallelPrep && preparedFiles[fileIndex].parsedDocument && preparedFiles[fileIndex].parsedDocument->attempted){
            const auto& prepDoc = *preparedFiles[fileIndex].parsedDocument;
            if(!prepDoc.ok){
                __hidden_cook_metadata::LogMetascriptParseErrors(discoveredNwbFile.filePath, *prepDoc.doc);
                return false;
            }
            docPtr = &*prepDoc.doc;
        }
        else if(serialParser.attempted){
            if(!serialParser.ok){
                __hidden_cook_metadata::LogMetascriptParseErrors(discoveredNwbFile.filePath, *serialParser.doc);
                return false;
            }
            docPtr = &*serialParser.doc;
        }
        else{
            auto parsedDoc = __hidden_cook_metadata::ParseMetascriptDocumentText(discoveredNwbFile.filePath, metaTextView, cookArena);
            if(!parsedDoc)
                return false;
            localParsedDoc.emplace(Move(*parsedDoc));
            docPtr = &*localParsedDoc;
        }
        const auto& doc = *docPtr;

        b8 fileIsStandalone = true;
        AssetBunchExpandContext assetBunchExpandContext{ discoveredNwbFile.assetRoot, discoveredNwbFile.virtualRoot.view(), discoveredNwbFile.filePath, doc, fileScratchArena };
        auto expandedAssets = CookMetadataDetail::TryAssetBunchExpanders(registrySnapshot, assetBunchExpandContext);
        if(!expandedAssets && expandedAssets.error() == AssetBunchExpandFailure::Error)
            return false;
        if(expandedAssets){
            if(expandedAssets->size() > static_cast<usize>(Limit<u32>::s_Max))
                return false;
            for(usize itemIndex = 0u; itemIndex < expandedAssets->size(); ++itemIndex){
                const ExpandedAssetMetadata& expandedAsset = (*expandedAssets)[itemIndex];
                const b8 parsedItem = __hidden_cook_metadata::ParseDeclaredAssetItem(
                    discoveredNwbFile,
                    fileIndex,
                    static_cast<u32>(itemIndex),
                    expandedAsset.assetType,
                    expandedAsset.virtualPath,
                    expandedAsset.value,
                    logicRoots,
                    registrySnapshot,
                    cookArena,
                    cpuScheduler,
                    fileScratchArena,
                    seenPropertyAssetPathHashes,
                    outMetadata,
                    fileIsStandalone
                );
                if(!parsedItem)
                    return false;
                parsedAnyMetadata = true;
            }
            if(useAssetCache)
                outMetadata.fileCacheRecords[fileIndex].standalone = fileIsStandalone;
            continue;
        }

        if(doc.declarations().size() > 1u){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: meta '{}' declares multiple asset objects without an asset_bunch object"), PathToString<tchar>(discoveredNwbFile.filePath));
            return false;
        }

        if(!__hidden_cook_metadata::ParseSingleAssetDocument(discoveredNwbFile, fileIndex, doc, logicRoots, registrySnapshot, cookArena, cpuScheduler, fileScratchArena, seenPropertyAssetPathHashes, outMetadata, fileIsStandalone))
            return false;
        if(useAssetCache)
            outMetadata.fileCacheRecords[fileIndex].standalone = fileIsStandalone;
        parsedAnyMetadata = true;
    }

    if(!parsedAnyMetadata && !allowEmptyMetadata){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: no asset metadata found in asset roots"));
        return false;
    }

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

