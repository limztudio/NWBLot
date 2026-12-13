// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <cstddef>
#include <cstdint>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace StringLiteralDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr uint32_t s_RecordMagic = 0x474C4253u;
inline constexpr size_t s_RecordHeaderBytes = 24u;
inline constexpr size_t s_RecordMinAlignment = 16u;
inline constexpr uint32_t s_MaxRecordBytes = 0xFFFFFFFFu;
inline constexpr unsigned s_RecordPayloadFieldIndex = 6u;
inline constexpr const char s_RecordNamePrefix[] = "__glb_literal_";
inline constexpr const char s_CoffSectionName[] = ".glb$M";
inline constexpr const char s_MachOSectionName[] = "__DATA,__glblit";
inline constexpr const char s_ElfSectionName[] = "glb_literals";

inline constexpr size_t s_MaskSeedByteIndexMask = 7u;
inline constexpr size_t s_MaskSeedByteBits = 8u;
inline constexpr size_t s_MaskIndexMultiplier = 0x9du;
inline constexpr size_t s_MaskIndexFoldShift = 8u;

struct StringLiteralRecordHeader{
    uint32_t magic;
    uint32_t byteCount;
    uint32_t payloadOffset;
    uint32_t recordStride;
    uint64_t seed;
};

static_assert(sizeof(StringLiteralRecordHeader) == s_RecordHeaderBytes);
static_assert(alignof(StringLiteralRecordHeader) <= s_RecordMinAlignment);

[[nodiscard]] constexpr uint8_t ComputeMaskByte(const uint64_t seed, const size_t index)noexcept{
    return static_cast<uint8_t>(
        (seed >> ((index & s_MaskSeedByteIndexMask) * s_MaskSeedByteBits))
        ^ (index * s_MaskIndexMultiplier + (index >> s_MaskIndexFoldShift))
    );
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

