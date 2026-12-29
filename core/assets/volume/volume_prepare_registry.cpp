// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "volume_prepare_registry.h"

#include "arena_names.h"

#include <core/assets/arena_names.h>
#include <core/assets/cook/built_asset_format.h>
#include <core/common/log.h>

#include <global/assert.h>
#include <global/auto_registration.h>
#include <global/filesystem/operations_file_io.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AssetsVolumeCookDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


AssetVolumePrepareAutoRegistrar::AssetVolumePrepareAutoRegistrar(const AssetVolumePrepareFunction function){
    ::RegisterAutoFactory(QueryAssetAutoRegistrationQueue<NotNull<AssetVolumePrepareFunction>, AssetsVolumeArenaScope::s_PrepareQueueArena>(), function);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 RegisterAutoCollectedAssetVolumePreparers(AssetVolumePrepareContext& context){
    Vector<NotNull<AssetVolumePrepareFunction>, Core::Alloc::ScratchArena> functions{context.scratchArena};
    return RunAutoCollectedFunctions(
        QueryAssetAutoRegistrationQueue<NotNull<AssetVolumePrepareFunction>, AssetsVolumeArenaScope::s_PrepareQueueArena>(), context, functions, [](){ NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: collected null volume prepare function")); },
        [](){ NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: failed to run auto-collected volume prepare step")); }
    );
}

b8 VisitCachedBuiltAssetEntriesOfTypesRaw(
    const ParsedAssetMetadata& parsedMetadata,
    ScratchArena& scratchArena,
    const Span<const Name> assetTypes,
    void* const user,
    b8(* const visitor)(void*, Name, Name, Span<const u8>)
){
    if(assetTypes.empty() || !visitor)
        return true;

    const auto matchesRequestedType = [assetTypes](const Name& assetType)noexcept -> b8{
        for(const Name& requested : assetTypes){
            if(assetType == requested)
                return true;
        }
        return false;
    };

    Vector<u8, ScratchArena> cacheBytes(scratchArena);
    Vector<DecodedBuiltAssetEntryView, ScratchArena> decodedEntries(scratchArena);
    DecodedBuiltAssetFileView decodedFile;
    for(const NwbFileAssetCacheRecord& record : parsedMetadata.fileCacheRecords){
        if(!record.loadedFromCache)
            continue;

        b8 hasMatchingType = false;
        for(const Name& cachedType : record.cachedAssetTypes){
            if(matchesRequestedType(cachedType)){
                hasMatchingType = true;
                break;
            }
        }
        if(!hasMatchingType)
            continue;

        cacheBytes.clear();
        if(!ReadBinaryFile(record.cacheFilePath, cacheBytes))
            return false;
        if(!BuiltAssetFormatDetail::DecodeBuiltAssetBytes(Span<const u8>(cacheBytes.data(), cacheBytes.size()), decodedFile, decodedEntries))
            return false;

        for(const DecodedBuiltAssetEntryView& entry : decodedEntries){
            if(!matchesRequestedType(entry.assetType))
                continue;
            const Span<const u8> payloadBytes(cacheBytes.data() + entry.payloadOffset, entry.payloadSize);
            if(!visitor(user, entry.assetType, entry.virtualPath, payloadBytes))
                return false;
        }
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

