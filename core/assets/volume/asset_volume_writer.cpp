// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "asset_volume_writer.h"

#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_asset_volume_writer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static_assert(AssetsVolumeCookDetail::s_AssetVolumeName.size() <= ACompactString::s_MaxLength, "asset volume name must fit ACompactString");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static b8 BuildWriteItems(const AssetsVolumeCookDetail::AssetVolumePackManifest& manifest, Vector<Filesystem::DeferredWriteItem, ScratchArena>& items){
    items.reserve(manifest.entries.size());
    for(const AssetsVolumeCookDetail::AssetVolumePackEntry& entry : manifest.entries){
#if defined(NWB_DEBUG)
        const b8 hashMismatch = entry.identity.payloadHash != ComputeFnv64Bytes(entry.payloadBytes.data(), entry.payloadBytes.size());
#else
        const b8 hashMismatch = false;
#endif
        if(entry.identity.cookKeyHash == 0u || entry.identity.payloadSize != static_cast<u64>(entry.payloadBytes.size()) || hashMismatch){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: manifest payload identity mismatch '{}'"), ConvertString(entry.virtualPath.resolvedText()));
            return false;
        }
        Filesystem::DeferredWriteItem item;
        item.virtualPath = entry.virtualPath;
        item.data = entry.payloadBytes.empty() ? nullptr : entry.payloadBytes.data();
        item.bytes = entry.payloadBytes.size();
        items.push_back(item);
    }

    return true;
}

static b8 ValidateManifestEntryCount(const AssetsVolumeCookDetail::AssetVolumePackManifest& manifest){
    if(static_cast<u64>(manifest.entries.size()) == manifest.plannedFileCount)
        return true;

    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: manifest file count mismatch, planned {} but produced {}"), manifest.plannedFileCount, manifest.entries.size());
    return false;
}

static b8 ValidateUniqueManifestPaths(const AssetsVolumeCookDetail::AssetVolumePackManifest& manifest, ScratchArena& scratchArena){
    HashSet<Name, ScratchArena> paths(scratchArena);
    paths.reserve(manifest.entries.size());
    for(const auto& entry : manifest.entries){
        if(!paths.insert(entry.virtualPath).second){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: duplicate manifest identity '{}'"), ConvertString(entry.virtualPath.resolvedText()));
            return false;
        }
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 AssetFilesystemWriteRequest::writeFiles(Filesystem::IFilesystem& filesystem)const{
    if(!filesystem.mounted() || !filesystem.writable()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: gathering requires a writable filesystem mount"));
        return false;
    }
    filesystem.reserveFileCapacity(files.size());
    if(!filesystem.writeFilesDeferred(files.data(), files.size())){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: failed to write manifest payloads"));
        return false;
    }
    if(!filesystem.flush()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: failed to flush filesystem"));
        return false;
    }
    const u64 written = filesystem.fileCount();
    if(written != files.size()){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: expected {} files after flush, found {}"), files.size(), written);
        return false;
    }
    return true;
}

b8 AssetFilesystemWriteRequest::publish(const Filesystem::FilesystemFactory& factory)const{
    auto filesystem = Filesystem::CreateFilesystem(mount.mountDirectory.arena(), mount, factory);
    return filesystem && writeFiles(**filesystem) && (*filesystem)->unmount();
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace AssetsVolumeCookDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<AssetVolumeWriteResult> WriteAssetVolume(const Path& outputDirectory, const AStringView configuration, const AssetVolumePackManifest& manifest, const AssetFilesystemPublisher publisher, ScratchArena& scratchArena){
    if(!publisher || !__hidden_asset_volume_writer::ValidateManifestEntryCount(manifest) || !__hidden_asset_volume_writer::ValidateUniqueManifestPaths(manifest, scratchArena))
        return MakeUnexpected(Failure{});

    Vector<Filesystem::DeferredWriteItem, ScratchArena> items(scratchArena);
    if(!__hidden_asset_volume_writer::BuildWriteItems(manifest, items))
        return MakeUnexpected(Failure{});

    Filesystem::VolumeMountDesc mount(outputDirectory.arena());
    mount.volumeName = ACompactString(s_AssetVolumeName);
    mount.mountDirectory = outputDirectory;
    mount.createIfMissing = true;
    mount.usage = Filesystem::VolumeUsage::CookWrite;
    if(!publisher(AssetFilesystemWriteRequest{ mount, configuration, items, scratchArena })){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: failed to publish '{}' to '{}'"), ConvertString(mount.volumeName), PathToString<tchar>(outputDirectory));
        return MakeUnexpected(Failure{});
    }
    return AssetVolumeWriteResult{ .volumeName = mount.volumeName, .fileCount = manifest.plannedFileCount };
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

