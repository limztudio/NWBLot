// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "volume_publisher.h"
#include "volume_file_system.h"
#include "volume_staging.h"
#include "volume_storage_detail.h"

#include <global/filesystem/utility.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FS_VOLUME_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_volume_publisher{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static constexpr u64 s_SegmentGrowthFactor = 2ull;
static constexpr char s_StagedVolumePathTokenSeparator = '_';
static constexpr usize s_StagedVolumePathTokenSeparatorCount = 2u;
static constexpr usize s_StagedVolumePathHashDigits = sizeof(u64) * 2u;
static constexpr AStringView s_AssetVolumeLogPrefix = "AssetVolume";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static StagedDirectoryPaths BuildStagedVolumePaths(const Path& outputDirectory, const AStringView volumeName, const AStringView configurationSafeName, Core::Alloc::ScratchArena& scratchArena){
    const AString<Core::Alloc::ScratchArena> volumeSafeName = BuildCanonicalSafeCacheName(scratchArena, volumeName);
    AString<Core::Alloc::ScratchArena> stageToken{scratchArena};
    stageToken.reserve(volumeSafeName.size() + configurationSafeName.size() + s_StagedVolumePathTokenSeparatorCount + s_StagedVolumePathHashDigits);
    stageToken += volumeSafeName;
    stageToken += s_StagedVolumePathTokenSeparator;
    stageToken += configurationSafeName;
    stageToken += s_StagedVolumePathTokenSeparator;
#if defined(FOUNDATION_UNICODE)
    AppendHexU64(ComputeFnv64Text(PathToString(scratchArena, outputDirectory)), stageToken);
#else
    AppendHexU64(ComputeFnv64Text(outputDirectory.native()), stageToken);
#endif
    return StagedDirectoryPaths::Create(scratchArena, outputDirectory, stageToken);
}

static Expected<u64> EstimateRequiredMetadataBytes(const u64 fileCount)noexcept{
    if(fileCount == 0)
        return FilesystemVolumeDetail::s_VolumeDefaultMetadataBytes;

    const auto metadataBytes = ComputeVolumeMetadataRequirement(fileCount);
    if(!metadataBytes)
        return MakeUnexpected(Failure{});
    u64 totalBytes = *metadataBytes;

    constexpr u64 s_MetadataPaddingBytes = 4ull * 1024ull;
    if(totalBytes <= Limit<u64>::s_Max - s_MetadataPaddingBytes)
        totalBytes += s_MetadataPaddingBytes;

    return Max(totalBytes, FilesystemVolumeDetail::s_VolumeDefaultMetadataBytes);
}

static Expected<VolumeOptions> ConfigureVolumeSizing(const u64 plannedFileCount){
    VolumeOptions config;
    const auto metadataSize = EstimateRequiredMetadataBytes(plannedFileCount);
    if(!metadataSize || *metadataSize == Limit<u64>::s_Max){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: metadata size overflow while planning volume"));
        return MakeUnexpected(Failure{});
    }

    config.metadataSize = *metadataSize;
    config.segmentSize = s_DefaultSegmentSize;
    while(config.segmentSize <= config.metadataSize){
        if(config.segmentSize > Limit<u64>::s_Max / s_SegmentGrowthFactor){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetVolume: segment size overflow while planning volume"));
            return MakeUnexpected(Failure{});
        }
        config.segmentSize *= s_SegmentGrowthFactor;
    }

    return config;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 PublishAssetVolume(const Core::Assets::AssetFilesystemWriteRequest& request){
    const auto options = __hidden_volume_publisher::ConfigureVolumeSizing(request.files.size());
    if(!options)
        return false;

    const Path& outputDirectory = request.mount.mountDirectory;
    const AStringView volumeName = request.mount.volumeName.view();
    const StagedDirectoryPaths paths = __hidden_volume_publisher::BuildStagedVolumePaths(outputDirectory, volumeName, request.configuration, request.scratchArena);
    const AStringView operation = __hidden_volume_publisher::s_AssetVolumeLogPrefix;
    if(!CreateNewStagedDirectory(paths.backupDirectory, operation, s_BackupDirectoryLabel))
        return false;
    StagedDirectoryCleanupGuard backupCleanup(paths.backupDirectory, operation, s_BackupDirectoryLabel);
    if(!CreateNewStagedDirectory(paths.stageDirectory, operation, s_StageDirectoryLabel))
        return false;
    StagedDirectoryCleanupGuard stageCleanup(paths.stageDirectory, operation);

    usize segmentCount = 0u;
    {
        VolumeFileSystem filesystem(outputDirectory.arena(), *options);
        Core::Filesystem::VolumeMountDesc mount = request.mount;
        mount.mountDirectory = paths.stageDirectory;
        if(!filesystem.mount(mount) || !request.writeFiles(filesystem))
            return false;
        segmentCount = filesystem.segmentCount();
        if(!filesystem.unmount())
            return false;
    }

    if(!PublishStagedVolume(paths, outputDirectory, volumeName, segmentCount, {}, request.scratchArena, &stageCleanup, &backupCleanup))
        return false;
    stageCleanup.dismiss();
    backupCleanup.dismiss();
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FS_VOLUME_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

