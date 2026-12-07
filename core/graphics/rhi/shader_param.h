// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#ifndef NWB_CORE_GRAPHICS_RHI_SHADER_PARAM_H
#define NWB_CORE_GRAPHICS_RHI_SHADER_PARAM_H


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/global.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


typedef u64 GpuVirtualAddress;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct IndirectInstanceDesc{
    Array<Float4, 3> transform = {};
    u32 instanceID : 24;
    u32 instanceMask : 8;
    u32 instanceContributionToHitGroupIndex : 24;
    u32 flags : 8;
    GpuVirtualAddress blasDeviceAddress;
};
static_assert(IsStandardLayout_V<IndirectInstanceDesc>, "IndirectInstanceDesc must stay GPU-uploadable");
static_assert(IsTriviallyCopyable_V<IndirectInstanceDesc>, "IndirectInstanceDesc must stay GPU-uploadable");
static constexpr usize s_IndirectInstanceDescByteSize = 64u;
static_assert(sizeof(IndirectInstanceDesc) == s_IndirectInstanceDescByteSize, "IndirectInstanceDesc GPU layout drifted");
static_assert(alignof(IndirectInstanceDesc) >= alignof(Float4), "IndirectInstanceDesc must stay SIMD-aligned");
static_assert((offsetof(IndirectInstanceDesc, transform) % alignof(Float4)) == s_AlignRemainderZero, "IndirectInstanceDesc::transform must stay SIMD-aligned");

struct IndirectArgs{
    u32               clusterCount;
    u32               clusterReferencesStride = sizeof(GpuVirtualAddress);
    GpuVirtualAddress clusterAddresses;
};
static_assert(IsStandardLayout_V<IndirectArgs>, "IndirectArgs must stay GPU-uploadable");
static_assert(IsTriviallyCopyable_V<IndirectArgs>, "IndirectArgs must stay GPU-uploadable");
static constexpr usize s_IndirectArgsByteSize = 16u;
static_assert(sizeof(IndirectArgs) == s_IndirectArgsByteSize, "IndirectArgs GPU layout drifted");
static_assert(alignof(IndirectArgs) == alignof(GpuVirtualAddress), "IndirectArgs GPU alignment drifted");
static constexpr usize s_IndirectArgsClusterCountOffset = 0u;
static_assert(offsetof(IndirectArgs, clusterCount) == s_IndirectArgsClusterCountOffset, "IndirectArgs::clusterCount layout drifted");
static constexpr usize s_IndirectArgsClusterReferencesStrideOffset = 4u;
static_assert(offsetof(IndirectArgs, clusterReferencesStride) == s_IndirectArgsClusterReferencesStrideOffset, "IndirectArgs::clusterReferencesStride layout drifted");
static constexpr usize s_IndirectArgsClusterAddressesOffset = 8u;
static_assert(offsetof(IndirectArgs, clusterAddresses) == s_IndirectArgsClusterAddressesOffset, "IndirectArgs::clusterAddresses layout drifted");
static_assert(IndirectArgs{}.clusterReferencesStride >= sizeof(GpuVirtualAddress), "IndirectArgs default cluster-reference stride is invalid");


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

