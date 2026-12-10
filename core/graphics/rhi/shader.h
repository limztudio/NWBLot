// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "resource.h"

#include <global/hash_utils.h>

#include <bit>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ShaderType{
    static constexpr u8 s_ShaderTypeVertexStageBase = 0;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


    enum Enum : u8{
        VertexStage = s_ShaderTypeVertexStageBase,
        HullStage,
        DomainStage,
        GeometryStage,
        PixelStage,
        ComputeStage,
        AmplificationStage,
        MeshStage,
        RayGenerationStage,
        AnyHitStage,
        ClosestHitStage,
        MissStage,
        IntersectionStage,
        CallableStage,

        kCount,
        Invalid = kCount,
    };
    enum Mask : u16{
        None            = 0x0000,

        Compute         = 0x0020,

        Vertex          = 0x0001,
        Hull            = 0x0002,
        Domain          = 0x0004,
        Geometry        = 0x0008,
        Pixel           = 0x0010,
        Amplification   = 0x0040,
        Mesh            = 0x0080,
        AllGraphics     = 0x00DF,

        RayGeneration   = 0x0100,
        AnyHit          = 0x0200,
        ClosestHit      = 0x0400,
        Miss            = 0x0800,
        Intersection    = 0x1000,
        Callable        = 0x2000,
        AllRayTracing   = 0x3F00,

        All             = 0x3FFF,
    };

    NWB_DEFINE_GRAPHICS_MASK_OPERATORS(Mask)

    [[nodiscard]] inline constexpr b8 IsValid(const Enum shaderType)noexcept{
        return shaderType < kCount;
    }

    [[nodiscard]] inline constexpr usize ToIndex(const Enum shaderType)noexcept{
        return static_cast<usize>(shaderType);
    }

    [[nodiscard]] inline constexpr Mask ToMask(const Enum shaderType)noexcept{
        switch(shaderType){
            case VertexStage: return Vertex;
            case HullStage: return Hull;
            case DomainStage: return Domain;
            case GeometryStage: return Geometry;
            case PixelStage: return Pixel;
            case ComputeStage: return Compute;
            case AmplificationStage: return Amplification;
            case MeshStage: return Mesh;
            case RayGenerationStage: return RayGeneration;
            case AnyHitStage: return AnyHit;
            case ClosestHitStage: return ClosestHit;
            case MissStage: return Miss;
            case IntersectionStage: return Intersection;
            case CallableStage: return Callable;
            default: return None;
        }
    }

    [[nodiscard]] inline constexpr Enum ToEnum(const Mask shaderType)noexcept{
        switch(shaderType){
            case Vertex: return VertexStage;
            case Hull: return HullStage;
            case Domain: return DomainStage;
            case Geometry: return GeometryStage;
            case Pixel: return PixelStage;
            case Compute: return ComputeStage;
            case Amplification: return AmplificationStage;
            case Mesh: return MeshStage;
            case RayGeneration: return RayGenerationStage;
            case AnyHit: return AnyHitStage;
            case ClosestHit: return ClosestHitStage;
            case Miss: return MissStage;
            case Intersection: return IntersectionStage;
            case Callable: return CallableStage;
            default: return Invalid;
        }
    }
};

struct ShaderDesc{
    static constexpr AStringView s_DefaultEntryName = "main";

    Name debugName;
    AStringView entryName = s_DefaultEntryName;
    ShaderType::Mask shaderType = ShaderType::None;
    u32 requiredWaveSize = 0u;


public:
    constexpr ShaderDesc& setShaderType(ShaderType::Mask value)noexcept{ shaderType = value; return *this; }

    constexpr ShaderDesc& setDebugName(const Name& value)noexcept{ debugName = value; return *this; }

    constexpr ShaderDesc& setEntryName(const AStringView value)noexcept{ entryName = value; return *this; }

    constexpr ShaderDesc& setRequiredWaveSize(u32 value)noexcept{ requiredWaveSize = value; return *this; }
};

struct ShaderSpecialization{
    u32 constantID = 0;
    u32 bits = 0;

    [[nodiscard]] static ShaderSpecialization FromBool(u32 id, b8 v)noexcept{
        ShaderSpecialization out;
        out.constantID = id;
        out.bits = v ? 1u : 0u;
        return out;
    }
    [[nodiscard]] static ShaderSpecialization FromI32(u32 id, i32 v)noexcept{
        ShaderSpecialization out;
        out.constantID = id;
        out.bits = std::bit_cast<u32>(v);
        return out;
    }
    [[nodiscard]] static ShaderSpecialization FromU32(u32 id, u32 v)noexcept{
        ShaderSpecialization out;
        out.constantID = id;
        out.bits = v;
        return out;
    }
    [[nodiscard]] static ShaderSpecialization FromF32(u32 id, f32 v)noexcept{
        ShaderSpecialization out;
        out.constantID = id;
        out.bits = std::bit_cast<u32>(v);
        return out;
    }

    [[nodiscard]] u32 rawBits()const noexcept{
        return bits;
    }
};

[[nodiscard]] inline u64 HashShaderSpecializations(Span<const ShaderSpecialization> constants)noexcept{
    if(constants.empty())
        return 0;

    u64 hash = s_Fnv64OffsetBasis;

    usize prevIdx = 0;
    u32 prevId = 0;
    for(usize emitted = 0; emitted < constants.size(); ++emitted){
        bool hasBest = false;
        usize bestIdx = 0;
        for(usize i = 0; i < constants.size(); ++i){
            const u32 cid = constants[i].constantID;
            if(emitted > 0 && (cid < prevId || (cid == prevId && i <= prevIdx)))
                continue;
            if(!hasBest || cid < constants[bestIdx].constantID || (cid == constants[bestIdx].constantID && i < bestIdx)){
                bestIdx = i;
                hasBest = true;
            }
        }
        hash = UpdateFnv64U32LittleEndian(hash, constants[bestIdx].constantID);
        hash = UpdateFnv64U32LittleEndian(hash, constants[bestIdx].rawBits());
        prevId = constants[bestIdx].constantID;
        prevIdx = bestIdx;
    }
    return hash == 0 ? 1ull : hash;
}

typedef GraphicsBackend::Handle<Shader> ShaderHandle;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

