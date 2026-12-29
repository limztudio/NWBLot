// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "built_asset_format.h"

#include <global/binary.h>
#include <global/name_hash_text.h>
#include <global/text_utils.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace BuiltAssetFormatDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using VirtualPathToken = Array<char, NameHashTextCodec::s_TextLength + 1u>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 ValidArtifactSource(const u32 flags, const AStringView source)noexcept{
    if(flags == 0u)
        return source.empty();
    return flags == s_BuiltAssetFlagStandalone && !source.empty() && !HasEmbeddedNull(source);
}

[[nodiscard]] static AStringView FormatVirtualPathToken(const NameHash& hash, VirtualPathToken& token)noexcept{
    NameHashTextCodec::Format(token.data(), token.size(), hash);
    return AStringView(token.data(), NameHashTextCodec::s_TextLength);
}

[[nodiscard]] static b8 AppendVirtualPathText(Vector<u8, ScratchArena>& bytes, const Name& path){
    const AStringView text = path.resolvedText();
    const auto textHash = ComputeNameHash(text);
    if(!text.empty() && textHash && *textHash == path.identityHash())
        return AppendString(bytes, text);

    VirtualPathToken token;
    return AppendString(bytes, FormatVirtualPathToken(path.identityHash(), token));
}

[[nodiscard]] static Expected<Name> DecodeVirtualPath(const NameHash& hash, const AStringView text){
    if(hash == NameHash{} || text.empty())
        return MakeUnexpected(Failure{});
    if(text.size() == NameHashTextCodec::s_TextLength){
        VirtualPathToken token;
        if(text == FormatVirtualPathToken(hash, token))
            return Name(hash);
    }
    auto path = Name::FromText(text);
    if(!path || path->identityHash() != hash)
        return MakeUnexpected(Failure{});
    return Move(*path);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 EncodeBuiltAssetBytes(
    const u32 flags,
    const Sha256Digest& paramSha256,
    const AStringView sourcePathText,
    const Span<const BuiltAssetEncodeEntry> entries,
    Vector<u8, ScratchArena>& outBytes
){
    outBytes.clear();
    if(!ValidArtifactSource(flags, sourcePathText) || entries.empty() || entries.size() > static_cast<usize>(Limit<u32>::s_Max))
        return false;

    usize reserveBytes = sizeof(BuiltAssetFileHeader);
    b8 canReserve = AddBinaryStringReserveBytes(reserveBytes, sourcePathText);
    for(const BuiltAssetEncodeEntry& entry : entries){
        if(!canReserve)
            break;
        const AStringView virtualPathText = entry.virtualPath.resolvedText();
        usize entryBytes = sizeof(u32) + sizeof(NameHash) * 2u + sizeof(u64) * 2u + entry.payloadBytes.size();
        if(!AddBinaryStringReserveBytes(entryBytes, virtualPathText) || !AddBinaryReserveBytes(reserveBytes, entryBytes))
            canReserve = false;
    }
    if(canReserve)
        outBytes.reserve(reserveBytes);

    const BuiltAssetFileHeader placeholderHeader{};
    AppendPOD(outBytes, placeholderHeader);
    if(!AppendString(outBytes, sourcePathText))
        return false;

    for(const BuiltAssetEncodeEntry& entry : entries){
        if(!entry.virtualPath)
            return false;
        if(!entry.payloadBytes.empty() && entry.payloadBytes.data() == nullptr)
            return false;

        AppendPOD(outBytes, entry.nwbSubIndex);
        AppendPOD(outBytes, entry.assetTypeHash);
        AppendPOD(outBytes, entry.virtualPath.hash());
        if(!AppendVirtualPathText(outBytes, entry.virtualPath))
            return false;
        const u64 payloadSize = static_cast<u64>(entry.payloadBytes.size());
        AppendPOD(outBytes, payloadSize);
        AppendPOD(outBytes, entry.payloadHashFnv64);
        if(!CanAppendBytes(outBytes, entry.payloadBytes.size()))
            return false;
        AppendBytesUnchecked(outBytes, entry.payloadBytes.data(), entry.payloadBytes.size());
    }

    constexpr usize s_PayloadSectionOffset = sizeof(BuiltAssetFileHeader);
    const usize payloadSectionSize = outBytes.size() - s_PayloadSectionOffset;

    BuiltAssetFileHeader header;
    header.flags = flags;
    header.entryCount = static_cast<u32>(entries.size());
    header.paramSha256 = paramSha256;
    header.payloadSectionSize = static_cast<u64>(payloadSectionSize);
    header.payloadSectionHashFnv64 = ComputeFnv64Bytes(outBytes.data() + s_PayloadSectionOffset, payloadSectionSize);
    FOUNDATION_MEMCPY(outBytes.data(), sizeof(header), &header, sizeof(header));
    return true;
}

b8 DecodeBuiltAssetBytes(
    const Span<const u8> bytes,
    DecodedBuiltAssetFileView& outFile,
    Vector<DecodedBuiltAssetEntryView, ScratchArena>& outEntries
){
    outEntries.clear();
    outFile = {};

    usize cursor = 0u;
    const auto header = ReadPOD<BuiltAssetFileHeader>(bytes, cursor);
    if(!header)
        return false;
    if(header->magic != s_BuiltAssetMagic || header->version != s_BuiltAssetVersion || header->headerSize != sizeof(BuiltAssetFileHeader))
        return false;
    if(header->entryCount == 0u || header->payloadSectionSize > static_cast<u64>(Limit<usize>::s_Max))
        return false;

    const usize payloadSectionSize = static_cast<usize>(header->payloadSectionSize);
    if(cursor > bytes.size() || bytes.size() - cursor != payloadSectionSize)
        return false;
    if(ComputeFnv64Bytes(bytes.data() + cursor, payloadSectionSize) != header->payloadSectionHashFnv64)
        return false;

    const auto sourcePathText = ReadString(bytes, cursor);
    if(!sourcePathText || !ValidArtifactSource(header->flags, *sourcePathText))
        return false;

    constexpr usize s_MinimumEntryBytes = sizeof(u32) + sizeof(NameHash) * 2u + sizeof(u32) + 1u + sizeof(u64) * 2u;
    if(header->entryCount > (bytes.size() - cursor) / s_MinimumEntryBytes)
        return false;

    outEntries.reserve(header->entryCount);
    for(u32 entryIndex = 0u; entryIndex < header->entryCount; ++entryIndex){
        const auto nwbSubIndex = ReadPOD<u32>(bytes, cursor);
        const auto assetTypeHash = ReadPOD<NameHash>(bytes, cursor);
        const auto virtualPathHash = ReadPOD<NameHash>(bytes, cursor);
        const auto virtualPathText = ReadString(bytes, cursor);
        const auto payloadSize = ReadPOD<u64>(bytes, cursor);
        const auto payloadHashFnv64 = ReadPOD<u64>(bytes, cursor);
        if(!nwbSubIndex || !assetTypeHash || !virtualPathHash || !virtualPathText || !payloadSize || !payloadHashFnv64)
            return false;
        if(*payloadSize > static_cast<u64>(Limit<usize>::s_Max))
            return false;

        const usize payloadByteCount = static_cast<usize>(*payloadSize);
        if(!CanReadBytes(bytes, cursor, payloadByteCount))
            return false;
        const usize payloadOffset = cursor;
        const u8* const payloadData = bytes.data() + cursor;
        cursor += payloadByteCount;
        if(ComputeFnv64Bytes(payloadData, payloadByteCount) != *payloadHashFnv64)
            return false;

        const auto virtualPath = DecodeVirtualPath(*virtualPathHash, *virtualPathText);
        if(!virtualPath)
            return false;

        outEntries.push_back(DecodedBuiltAssetEntryView{
            .nwbSubIndex = *nwbSubIndex,
            .assetType = Name(*assetTypeHash),
            .virtualPath = *virtualPath,
            .payloadOffset = payloadOffset,
            .payloadSize = payloadByteCount,
        });
    }
    if(cursor != bytes.size())
        return false;

    outFile.header = *header;
    outFile.sourcePathText = *sourcePathText;
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

