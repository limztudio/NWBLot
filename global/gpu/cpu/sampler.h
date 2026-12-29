// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/gpu/handles.h>
#include <global/simd/type.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuCpuFilterMode{
    enum Enum : u8{
        Point = 0u,
        Linear = 1u,
    };
};

namespace GpuCpuAddressMode{
    enum Enum : u8{
        Clamp = 0u,
        Wrap = 1u,
        Mirror = 2u,
        Border = 3u,
    };
};

namespace GpuCpuCompareOp{
    enum Enum : u8{
        Never = 0u,
        Less = 1u,
        Equal = 2u,
        LessEqual = 3u,
        Greater = 4u,
        NotEqual = 5u,
        GreaterEqual = 6u,
        Always = 7u,
    };
};

struct GpuCpuTextureMipLevel{
    u32 offsetTexels = 0u;
    u32 width = 0u;
    u32 height = 0u;
    u32 depthOrSlices = 1u;
    u32 rowPitchTexels = 0u;
    u32 slicePitchTexels = 0u;
};


struct GpuCpuSampler{
    GpuCpuFilterMode::Enum filter = GpuCpuFilterMode::Linear;
    GpuCpuAddressMode::Enum addressU = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressV = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressW = GpuCpuAddressMode::Clamp;
    GpuCpuFilterMode::Enum mipFilter = GpuCpuFilterMode::Linear;
    f32 mipLodBias = 0.0f;
    Float4U borderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f);
    u32 slot = 0xffffffffu;


    constexpr GpuCpuSampler()noexcept = default;
    constexpr GpuCpuSampler(const GpuSampler& s)noexcept
        : slot(s.slot)
    {}
    constexpr GpuCpuSampler(
        const GpuCpuFilterMode::Enum inFilter,
        const GpuCpuAddressMode::Enum inAddressU = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressV = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressW = GpuCpuAddressMode::Clamp,
        const Float4U inBorderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f),
        const f32 inMipLodBias = 0.0f,
        const u64 inSlot = 0xffffffffu,
        const GpuCpuFilterMode::Enum inMipFilter = GpuCpuFilterMode::Linear
    )noexcept
        : filter(inFilter)
        , addressU(inAddressU)
        , addressV(inAddressV)
        , addressW(inAddressW)
        , mipFilter(inMipFilter)
        , mipLodBias(inMipLodBias)
        , borderColor(inBorderColor)
        , slot(GpuSlotHandle::CheckedSlot(inSlot))
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};

struct GpuCpuSamplerComparison{
    GpuCpuFilterMode::Enum filter = GpuCpuFilterMode::Linear;
    GpuCpuAddressMode::Enum addressU = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressV = GpuCpuAddressMode::Clamp;
    GpuCpuAddressMode::Enum addressW = GpuCpuAddressMode::Clamp;
    GpuCpuCompareOp::Enum compareOp = GpuCpuCompareOp::LessEqual;
    GpuCpuFilterMode::Enum mipFilter = GpuCpuFilterMode::Linear;
    f32 mipLodBias = 0.0f;
    Float4U borderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f);
    u32 slot = 0xffffffffu;


    constexpr GpuCpuSamplerComparison()noexcept = default;
    constexpr GpuCpuSamplerComparison(const GpuSamplerComparison& s)noexcept
        : slot(s.slot)
    {}
    constexpr GpuCpuSamplerComparison(
        const GpuCpuCompareOp::Enum inCompareOp,
        const GpuCpuFilterMode::Enum inFilter = GpuCpuFilterMode::Linear,
        const GpuCpuAddressMode::Enum inAddressU = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressV = GpuCpuAddressMode::Clamp,
        const GpuCpuAddressMode::Enum inAddressW = GpuCpuAddressMode::Clamp,
        const Float4U inBorderColor = Float4U(0.0f, 0.0f, 0.0f, 0.0f),
        const f32 inMipLodBias = 0.0f,
        const u64 inSlot = 0xffffffffu,
        const GpuCpuFilterMode::Enum inMipFilter = GpuCpuFilterMode::Linear
    )noexcept
        : filter(inFilter)
        , addressU(inAddressU)
        , addressV(inAddressV)
        , addressW(inAddressW)
        , compareOp(inCompareOp)
        , mipFilter(inMipFilter)
        , mipLodBias(inMipLodBias)
        , borderColor(inBorderColor)
        , slot(GpuSlotHandle::CheckedSlot(inSlot))
    {}


    [[nodiscard]] constexpr b8 valid()const noexcept{ return slot != 0xffffffffu; }
};

static_assert(sizeof(GpuSampler) == 4u && sizeof(GpuSamplerComparison) == 4u);
static_assert(sizeof(GpuCpuSampler) == 32u && alignof(GpuCpuSampler) == 4u);
static_assert(sizeof(GpuCpuSamplerComparison) == 32u && alignof(GpuCpuSamplerComparison) == 4u);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

