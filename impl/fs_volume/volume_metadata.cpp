// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "volume_file_system.h"
#include "volume_storage_detail.h"

#include <global/binary.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FS_VOLUME_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace FilesystemVolumeDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static Expected<u64> ComputeVolumeIndexBytes(const u64 fileCount)noexcept{
    if(fileCount > Limit<u64>::s_Max / static_cast<u64>(sizeof(VolumeIndexEntryDisk)))
        return MakeUnexpected(Failure{});

    return fileCount * static_cast<u64>(sizeof(VolumeIndexEntryDisk));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expected<u64> ComputeVolumeMetadataRequirement(const u64 fileCount)noexcept{
    const auto indexBytes = FilesystemVolumeDetail::ComputeVolumeIndexBytes(fileCount);
    if(!indexBytes)
        return indexBytes;

    u64 metadataBytes = 0u;
    const auto metadataBytesResult = AddNoOverflow(static_cast<u64>(sizeof(FilesystemVolumeDetail::VolumeHeaderDisk)), *indexBytes);
    if(!metadataBytesResult)
        return MakeUnexpected(Failure{});
    metadataBytes = *metadataBytesResult;
    return metadataBytes;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 VolumeFileSystem::loadMetadataLocked(Core::Alloc::ScratchArena& scratchArena){
    FilesystemVolumeDetail::VolumeHeaderDisk header;
    if(!readBytesLocked(0, sizeof(header), &header)){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "failed to read metadata header");
        return false;
    }

    if(header.magic != FilesystemVolumeDetail::s_VolumeMagic){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, FilesystemVolumeDetail::s_VolumeDetailMagicMismatch);
        return false;
    }
    if(header.segmentSize != m_segmentSize){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Filesystem('{}'): loadMetadata failed: segment size {} does not match mounted size {}"), ConvertString(m_volumeName), header.segmentSize, m_segmentSize);
        return false;
    }
    if(header.metadataBytes <= sizeof(header) || header.metadataBytes >= m_segmentSize){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "metadata byte range is invalid");
        return false;
    }

    u64 headerTotalBytes = 0;
    const auto headerTotalBytesResult = ::AddNoOverflow(static_cast<u64>(sizeof(header)), header.indexBytes);
    if(!headerTotalBytesResult){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, FilesystemVolumeDetail::s_VolumeDetailMetadataByteOverflow);
        return false;
    }
    headerTotalBytes = *headerTotalBytesResult;
    if(headerTotalBytes > header.metadataBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "metadata table exceeds reserved metadata area");
        return false;
    }

    if(header.nextFreeOffset < header.metadataBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, FilesystemVolumeDetail::s_VolumeDetailNextFreeInsideMetadata);
        return false;
    }

    const auto maxVolumeBytesResult = computeLogicalCapacityLocked();
    if(!maxVolumeBytesResult){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, FilesystemVolumeDetail::s_VolumeDetailSegmentCapacityOverflow);
        return false;
    }
    const u64 maxVolumeBytes = *maxVolumeBytesResult;
    if(header.nextFreeOffset > maxVolumeBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, FilesystemVolumeDetail::s_VolumeDetailNextFreeExceedsVolumeCapacity);
        return false;
    }
    const auto physicalCapacity = computePhysicalCapacityLocked();
    if(!physicalCapacity)
        return false;
    const u64 physicalCapacityBytes = *physicalCapacity;
    if(header.nextFreeOffset > physicalCapacityBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "next free offset exceeds physical volume bytes");
        return false;
    }
    if(header.indexBytes > static_cast<u64>(Limit<usize>::s_Max)){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "index byte count exceeds runtime addressable range");
        return false;
    }
    const auto expectedIndexBytes = FilesystemVolumeDetail::ComputeVolumeIndexBytes(header.fileCount);
    if(!expectedIndexBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "file count overflows index entry byte computation");
        return false;
    }

    if(header.indexBytes != *expectedIndexBytes){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Filesystem('{}'): loadMetadata failed: index byte count {} does not match expected {}"), ConvertString(m_volumeName), header.indexBytes, *expectedIndexBytes);
        return false;
    }

    const u8* indexPtr = nullptr;
    Vector<u8, Core::Alloc::ScratchArena> indexData{scratchArena};
    if(header.indexBytes > 0u){
        if(!m_writable && m_readMappings.size() == m_segmentPaths.size() && m_readMappings[0].mappedView != nullptr && static_cast<u64>(sizeof(header)) + header.indexBytes <= m_readMappings[0].mappedBytes){
            indexPtr = m_readMappings[0].mappedView + sizeof(header);
        }
        else{
            indexData.resize(static_cast<usize>(header.indexBytes), 0);
            if(!readBytesLocked(static_cast<u64>(sizeof(header)), header.indexBytes, indexData.data())){
                FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "failed to read metadata index");
                return false;
            }
            indexPtr = indexData.data();
        }
    }

    FileMap loadedFiles(0, Hasher<Name>(), EqualTo<Name>(), m_arena);
    loadedFiles.reserve(static_cast<usize>(header.fileCount));
    u64 cursor = 0;
    for(u64 i = 0u; i < header.fileCount; ++i){
        if(header.indexBytes - cursor < sizeof(FilesystemVolumeDetail::VolumeIndexEntryDisk)){
            FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "truncated metadata index entry");
            return false;
        }

        FilesystemVolumeDetail::VolumeIndexEntryDisk entry;
        FOUNDATION_MEMCPY(&entry, sizeof(entry), indexPtr + static_cast<usize>(cursor), sizeof(entry));
        cursor += sizeof(entry);

        u64 endOffset = 0;
        const auto endOffsetResult = ::AddNoOverflow(entry.offset, entry.size);
        if(!endOffsetResult){
            FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "index entry offset overflow");
            return false;
        }
        endOffset = *endOffsetResult;
        if(entry.offset < header.metadataBytes){
            FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "index entry points inside metadata area");
            return false;
        }
        if(endOffset > header.nextFreeOffset){
            FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "index entry end exceeds next free offset");
            return false;
        }

        const Name pathName(entry.hash);
        if(!pathName){
            FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "invalid path hash in metadata index");
            return false;
        }
        if(!loadedFiles.emplace(pathName, FileRecord{ entry.offset, entry.size }).second){
            FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "duplicate path hash in metadata index");
            return false;
        }
    }

    if(cursor != header.indexBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpLoadMetadata, "metadata cursor mismatch after index parse");
        return false;
    }

    m_metadataBytes = header.metadataBytes;
    m_nextFreeOffset = header.nextFreeOffset;
    m_files = Move(loadedFiles);
    m_writtenMetadataBytes = m_metadataBytes;

    return true;
}

b8 VolumeFileSystem::flushMetadataLocked(Core::Alloc::ScratchArena& scratchArena, const Name& excludedPath){
    FOUNDATION_ASSERT(!excludedPath || m_files.find(excludedPath) != m_files.end());
    if(m_segmentPaths.empty()){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, FilesystemVolumeDetail::s_VolumeDetailNoSegmentsMounted);
        return false;
    }
    if(m_nextFreeOffset < m_metadataBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, FilesystemVolumeDetail::s_VolumeDetailNextFreeInsideMetadata);
        return false;
    }
    const auto maxVolumeBytesResult = computeLogicalCapacityLocked();
    if(!maxVolumeBytesResult){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, FilesystemVolumeDetail::s_VolumeDetailSegmentCapacityOverflow);
        return false;
    }
    const u64 maxVolumeBytes = *maxVolumeBytesResult;
    if(m_nextFreeOffset > maxVolumeBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, FilesystemVolumeDetail::s_VolumeDetailNextFreeExceedsVolumeCapacity);
        return false;
    }

    FilesystemVolumeDetail::VolumeHeaderDisk header;
    header.magic = FilesystemVolumeDetail::s_VolumeMagic;
    header.segmentSize = m_segmentSize;
    header.metadataBytes = m_metadataBytes;
    header.fileCount = static_cast<u64>(m_files.size() - (excludedPath ? 1u : 0u));
    header.nextFreeOffset = m_nextFreeOffset;

    using FilesystemVolumeDetail::VolumeIndexEntryDisk;

    const auto indexBytes = FilesystemVolumeDetail::ComputeVolumeIndexBytes(header.fileCount);
    if(!indexBytes){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, "file count overflows index size");
        return false;
    }
    header.indexBytes = *indexBytes;
    if(header.indexBytes > static_cast<u64>(Limit<usize>::s_Max)){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, "metadata index exceeds runtime addressable range");
        return false;
    }

    u64 totalMetaBytes = 0;
    const auto totalMetaBytesResult = ::AddNoOverflow(static_cast<u64>(sizeof(header)), header.indexBytes);
    if(!totalMetaBytesResult){
        FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, FilesystemVolumeDetail::s_VolumeDetailMetadataByteOverflow);
        return false;
    }
    totalMetaBytes = *totalMetaBytesResult;
    if(totalMetaBytes > m_metadataBytes){
        NWB_LOGGER_WARNING(FOUNDATION_TEXT("Filesystem('{}'): flushMetadata failed: metadata requires {} bytes, reserved {} bytes"), ConvertString(m_volumeName), totalMetaBytes, m_metadataBytes);
        return false;
    }

    Vector<VolumeIndexEntryDisk, Core::Alloc::ScratchArena> sortedRecords{scratchArena};
    sortedRecords.reserve(static_cast<usize>(header.fileCount));
    for(const auto& [path, record] : m_files){
        if(excludedPath && path == excludedPath)
            continue;
        sortedRecords.push_back(VolumeIndexEntryDisk{ path.hash(), record.offset, record.size });
    }
    Sort(sortedRecords.begin(), sortedRecords.end(), [](const VolumeIndexEntryDisk& lhs, const VolumeIndexEntryDisk& rhs)noexcept{
        return ::LessNameHash(lhs.hash, rhs.hash);
    });

    const u64 writeEnd = m_writtenMetadataBytes == 0u ? m_metadataBytes : Max(totalMetaBytes, m_writtenMetadataBytes);
    Vector<u8, Core::Alloc::ScratchArena> metadataBuffer{scratchArena};
    metadataBuffer.reserve(static_cast<usize>(writeEnd));
    AppendPOD(metadataBuffer, header);
    AppendBytesNoReserveUnchecked(metadataBuffer, sortedRecords.data(), static_cast<usize>(header.indexBytes));
    if(writeEnd > totalMetaBytes)
        metadataBuffer.resize(static_cast<usize>(writeEnd), 0u);

    if(writeBytesLocked(0, metadataBuffer.data(), metadataBuffer.size())){
        m_writtenMetadataBytes = totalMetaBytes;
        return true;
    }

    FilesystemVolumeDetail::LogFailure(m_volumeName, FilesystemVolumeDetail::s_VolumeOpFlushMetadata, "metadata write failed");
    return false;
}

b8 VolumeFileSystem::canFitMetadataForFileCountLocked(const u64 fileCount)const noexcept{
    const auto metadataBytes = ComputeVolumeMetadataRequirement(fileCount);
    return metadataBytes && *metadataBytes <= m_metadataBytes;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_FS_VOLUME_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

