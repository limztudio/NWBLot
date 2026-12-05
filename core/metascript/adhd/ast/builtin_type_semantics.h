// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_common.h"

#include <global/numeric_range.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace SpecialBuiltinTypeKind{
    enum Enum : u8{
        Void,
        Func,
        Bool,
        ByteScalar,
        Int32,
        UInt32,
        Int64,
        UInt64,
        Usize,
        Float32,
        Float64,
        StringView,
        Name,
        Path,
        VectorSingle,
        VectorDouble,
        ArenaBase,
        BinaryByteView,
    };
};

namespace GpuHandleKind{
    enum Enum : u8{
        None,
        Span,
        Buffer,
        Constant,
        Texture2D,
        RWTexture2D,
        Texture3D,
        RWTexture3D,
        Sampler,
        Texture2DArray,
        RWTexture2DArray,
        TextureCube,
        SamplerComparison,
        RawBuffer,
        RWRawBuffer,
        AccelStruct,
    };
};

namespace GpuTextureElementCategory{
    enum Enum : u8{
        Float,
        UInt,
        SInt,
    };
};

struct SpecialBuiltinTypeInfo{
    SpecialBuiltinTypeKind::Enum kind;
    MStringView adhdName;
    MStringView cppName;
    b8 isReservedPrimitive;
};

struct BuiltinScalarTypeInfo{
    MStringView adhdName;
    u32 byteSize;
    u32 byteAlign;
    b8 isInteger;
    b8 isFixedWidthInt;
    b8 isSigned;
    b8 isFloat;
    i64 minIntValue = 0;
    i64 maxIntValue = 0;
};

struct ScalarLimitInfo{
    MStringView memberName;
    MStringView cppLimitSuffix;
    b8 isMin;
};


class BuiltinTypeSemantics final{
public:
    inline static constexpr Array<SpecialBuiltinTypeInfo, 18> s_SpecialBuiltinTypes = {{
        { .kind = SpecialBuiltinTypeKind::Void,           .adhdName = "void",           .cppName = "void",               .isReservedPrimitive = true  },
        { .kind = SpecialBuiltinTypeKind::Func,           .adhdName = "Func",           .cppName = "Func",               .isReservedPrimitive = true  },
        { .kind = SpecialBuiltinTypeKind::Bool,           .adhdName = "b8",             .cppName = "b8",                 .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::ByteScalar,     .adhdName = "u8",             .cppName = "u8",                 .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::Int32,          .adhdName = "i32",            .cppName = "i32",                .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::UInt32,         .adhdName = "u32",            .cppName = "u32",                .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::Int64,          .adhdName = "i64",            .cppName = "i64",                .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::UInt64,         .adhdName = "u64",            .cppName = "u64",                .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::Usize,          .adhdName = "usize",          .cppName = "usize",              .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::Float32,        .adhdName = "f32",            .cppName = "f32",                .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::Float64,        .adhdName = "f64",            .cppName = "f64",                .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::StringView,     .adhdName = "StringView",     .cppName = "::AStringView",      .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::Name,           .adhdName = "Name",           .cppName = "::Name",             .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::Path,           .adhdName = "Path",           .cppName = "::Path",             .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::VectorSingle,   .adhdName = "VectorSingle",   .cppName = "::SIMDVectorSingle", .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::VectorDouble,   .adhdName = "VectorDouble",   .cppName = "::SIMDVectorDouble", .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::ArenaBase,      .adhdName = "ArenaBase",      .cppName = "::ArenaBase",        .isReservedPrimitive = false },
        { .kind = SpecialBuiltinTypeKind::BinaryByteView, .adhdName = "BinaryByteView", .cppName = "::BinaryByteView",   .isReservedPrimitive = false },
    }};

    inline static constexpr Array<BuiltinScalarTypeInfo, 14> s_BuiltinScalarTypes = {{
        { .adhdName = "b8",    .byteSize = 1u, .byteAlign = 1u, .isInteger = false, .isFixedWidthInt = false, .isSigned = false, .isFloat = false },
        { .adhdName = "i8",    .byteSize = 1u, .byteAlign = 1u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = true,  .isFloat = false, .minIntValue = static_cast<i64>(Limit<::i8>::s_Min),    .maxIntValue = static_cast<i64>(Limit<::i8>::s_Max)    },
        { .adhdName = "u8",    .byteSize = 1u, .byteAlign = 1u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = false, .isFloat = false, .minIntValue = static_cast<i64>(Limit<::u8>::s_Min),    .maxIntValue = static_cast<i64>(Limit<::u8>::s_Max)    },
        { .adhdName = "i16",   .byteSize = 2u, .byteAlign = 2u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = true,  .isFloat = false, .minIntValue = static_cast<i64>(Limit<::i16>::s_Min),   .maxIntValue = static_cast<i64>(Limit<::i16>::s_Max)   },
        { .adhdName = "u16",   .byteSize = 2u, .byteAlign = 2u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = false, .isFloat = false, .minIntValue = static_cast<i64>(Limit<::u16>::s_Min),   .maxIntValue = static_cast<i64>(Limit<::u16>::s_Max)   },
        { .adhdName = "i32",   .byteSize = 4u, .byteAlign = 4u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = true,  .isFloat = false, .minIntValue = static_cast<i64>(Limit<::i32>::s_Min),   .maxIntValue = static_cast<i64>(Limit<::i32>::s_Max)   },
        { .adhdName = "u32",   .byteSize = 4u, .byteAlign = 4u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = false, .isFloat = false, .minIntValue = static_cast<i64>(Limit<::u32>::s_Min),   .maxIntValue = static_cast<i64>(Limit<::u32>::s_Max)   },
        { .adhdName = "i64",   .byteSize = 8u, .byteAlign = 8u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = true,  .isFloat = false, .minIntValue = static_cast<i64>(Limit<::i64>::s_Min),   .maxIntValue = static_cast<i64>(Limit<::i64>::s_Max)   },
        { .adhdName = "u64",   .byteSize = 8u, .byteAlign = 8u, .isInteger = true,  .isFixedWidthInt = true,  .isSigned = false, .isFloat = false, .minIntValue = static_cast<i64>(Limit<::u64>::s_Min),   .maxIntValue = static_cast<i64>(Limit<::u64>::s_Max)   },
        { .adhdName = "isize", .byteSize = 8u, .byteAlign = 8u, .isInteger = true,  .isFixedWidthInt = false, .isSigned = true,  .isFloat = false, .minIntValue = static_cast<i64>(Limit<::isize>::s_Min), .maxIntValue = static_cast<i64>(Limit<::isize>::s_Max) },
        { .adhdName = "usize", .byteSize = 8u, .byteAlign = 8u, .isInteger = true,  .isFixedWidthInt = false, .isSigned = false, .isFloat = false, .minIntValue = static_cast<i64>(Limit<::usize>::s_Min), .maxIntValue = static_cast<i64>(Limit<::usize>::s_Max) },
        { .adhdName = "f16",   .byteSize = 2u, .byteAlign = 2u, .isInteger = false, .isFixedWidthInt = false, .isSigned = false, .isFloat = true  },
        { .adhdName = "f32",   .byteSize = 4u, .byteAlign = 4u, .isInteger = false, .isFixedWidthInt = false, .isSigned = false, .isFloat = true  },
        { .adhdName = "f64",   .byteSize = 8u, .byteAlign = 8u, .isInteger = false, .isFixedWidthInt = false, .isSigned = false, .isFloat = true  },
    }};

    inline static constexpr Array<ScalarLimitInfo, 2> s_ScalarLimits = {{
        { .memberName = "min", .cppLimitSuffix = ">::s_Min", .isMin = true  },
        { .memberName = "max", .cppLimitSuffix = ">::s_Max", .isMin = false },
    }};

    [[nodiscard]] static constexpr const SpecialBuiltinTypeInfo* FindSpecialBuiltinType(const SpecialBuiltinTypeKind::Enum kind)noexcept{
        for(const SpecialBuiltinTypeInfo& info : s_SpecialBuiltinTypes){
            if(info.kind == kind)
                return &info;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr MStringView SpecialTypeName(const SpecialBuiltinTypeKind::Enum kind)noexcept{
        const SpecialBuiltinTypeInfo* info = FindSpecialBuiltinType(kind);
        return info ? info->adhdName : MStringView{};
    }

    [[nodiscard]] static constexpr MStringView SpecialTypeCppName(const SpecialBuiltinTypeKind::Enum kind)noexcept{
        const SpecialBuiltinTypeInfo* info = FindSpecialBuiltinType(kind);
        return info ? info->cppName : MStringView{};
    }

    [[nodiscard]] static constexpr MStringView VoidTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Void); }
    [[nodiscard]] static constexpr MStringView FuncTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Func); }
    [[nodiscard]] static constexpr MStringView BoolScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Bool); }
    [[nodiscard]] static constexpr MStringView ByteScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::ByteScalar); }
    [[nodiscard]] static constexpr MStringView Int32ScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Int32); }
    [[nodiscard]] static constexpr MStringView UInt32ScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::UInt32); }
    [[nodiscard]] static constexpr MStringView Int64ScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Int64); }
    [[nodiscard]] static constexpr MStringView UInt64ScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::UInt64); }
    [[nodiscard]] static constexpr MStringView UsizeScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Usize); }
    [[nodiscard]] static constexpr MStringView Float32ScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Float32); }
    [[nodiscard]] static constexpr MStringView Float64ScalarTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Float64); }
    [[nodiscard]] static constexpr MStringView Float16ScalarTypeName()noexcept{ return MStringView("f16"); }
    [[nodiscard]] static constexpr MStringView StringViewTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::StringView); }
    [[nodiscard]] static constexpr MStringView StringViewCppName()noexcept{ return SpecialTypeCppName(SpecialBuiltinTypeKind::StringView); }
    [[nodiscard]] static constexpr MStringView NameTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Name); }
    [[nodiscard]] static constexpr MStringView NameCppName()noexcept{ return SpecialTypeCppName(SpecialBuiltinTypeKind::Name); }
    [[nodiscard]] static constexpr MStringView PathTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::Path); }
    [[nodiscard]] static constexpr MStringView VectorSingleTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::VectorSingle); }
    [[nodiscard]] static constexpr MStringView VectorDoubleTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::VectorDouble); }
    [[nodiscard]] static constexpr MStringView ArenaBaseTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::ArenaBase); }
    [[nodiscard]] static constexpr MStringView ArenaBaseCppName()noexcept{ return SpecialTypeCppName(SpecialBuiltinTypeKind::ArenaBase); }
    [[nodiscard]] static constexpr MStringView BinaryByteViewTypeName()noexcept{ return SpecialTypeName(SpecialBuiltinTypeKind::BinaryByteView); }
    [[nodiscard]] static constexpr MStringView BinaryByteViewCppName()noexcept{ return SpecialTypeCppName(SpecialBuiltinTypeKind::BinaryByteView); }

    [[nodiscard]] static constexpr b8 IsVoidTypeName(const MStringView name)noexcept{
        return name == VoidTypeName();
    }

    [[nodiscard]] static constexpr b8 IsFuncTypeName(const MStringView name)noexcept{
        return name == FuncTypeName();
    }

    [[nodiscard]] static constexpr MStringView PromoteFloatScalarTypes(const MStringView lhs, const MStringView rhs)noexcept{
        const MStringView f64Name = Float64ScalarTypeName();
        if(lhs == f64Name || rhs == f64Name)
            return f64Name;
        const MStringView f32Name = Float32ScalarTypeName();
        if(lhs == f32Name || rhs == f32Name)
            return f32Name;
        const MStringView f16Name = Float16ScalarTypeName();
        if(lhs == f16Name || rhs == f16Name)
            return f16Name;
        return {};
    }

    [[nodiscard]] static constexpr MStringView FindIntegerScalarTypeName(const u32 byteSize, const b8 isSigned)noexcept{
        for(const BuiltinScalarTypeInfo& info : s_BuiltinScalarTypes){
            if(info.isInteger && info.isFixedWidthInt && info.byteSize == byteSize && info.isSigned == isSigned)
                return info.adhdName;
        }
        return {};
    }

    [[nodiscard]] static constexpr MStringView FindPointerSizedIntScalarTypeName(const b8 isSigned)noexcept{
        for(const BuiltinScalarTypeInfo& info : s_BuiltinScalarTypes){
            if(info.isInteger && !info.isFixedWidthInt && info.isSigned == isSigned)
                return info.adhdName;
        }
        return {};
    }

    [[nodiscard]] static constexpr MStringView FindFloatScalarTypeName(const u32 byteSize)noexcept{
        for(const BuiltinScalarTypeInfo& info : s_BuiltinScalarTypes){
            if(info.isFloat && info.byteSize == byteSize)
                return info.adhdName;
        }
        return {};
    }

    [[nodiscard]] static constexpr const BuiltinScalarTypeInfo* FindBuiltinScalarType(const MStringView name)noexcept{
        for(const BuiltinScalarTypeInfo& info : s_BuiltinScalarTypes){
            if(info.adhdName == name)
                return &info;
        }
        return nullptr;
    }

    [[nodiscard]] static constexpr b8 IsScalarType(const MStringView name)noexcept{
        return FindBuiltinScalarType(name) != nullptr;
    }

    [[nodiscard]] static constexpr b8 IsIntegerScalarType(const MStringView name)noexcept{
        const BuiltinScalarTypeInfo* info = FindBuiltinScalarType(name);
        return info && info->isInteger;
    }

    [[nodiscard]] static constexpr b8 IsFloatScalarType(const MStringView name)noexcept{
        const BuiltinScalarTypeInfo* info = FindBuiltinScalarType(name);
        return info && info->isFloat;
    }

    [[nodiscard]] static constexpr b8 IsNumericScalarType(const MStringView name)noexcept{
        const BuiltinScalarTypeInfo* info = FindBuiltinScalarType(name);
        return info && (info->isInteger || info->isFloat);
    }

    [[nodiscard]] static constexpr b8 IsIntegralOrBoolScalarType(const MStringView name)noexcept{
        const BuiltinScalarTypeInfo* info = FindBuiltinScalarType(name);
        return info && !info->isFloat;
    }

    [[nodiscard]] static constexpr b8 IsBoolScalarType(const MStringView name)noexcept{
        const BuiltinScalarTypeInfo* info = FindBuiltinScalarType(name);
        return info && !info->isInteger && !info->isFloat;
    }

    [[nodiscard]] static constexpr b8 TryMapScalarLimitMember(const MStringView member, MStringView* outCppLimitSuffix = nullptr, b8* outIsMin = nullptr)noexcept{
        for(const ScalarLimitInfo& entry : s_ScalarLimits){
            if(member == entry.memberName){
                if(outCppLimitSuffix) *outCppLimitSuffix = entry.cppLimitSuffix;
                if(outIsMin) *outIsMin = entry.isMin;
                return true;
            }
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 ResolveFixedWidthIntScalar(const MStringView name, usize& outSize, usize& outAlign, b8* outIsSigned = nullptr)noexcept{
        const BuiltinScalarTypeInfo* info = FindBuiltinScalarType(name);
        if(!info || !info->isFixedWidthInt)
            return false;
        outSize = info->byteSize;
        outAlign = info->byteAlign;
        if(outIsSigned)
            *outIsSigned = info->isSigned;
        return true;
    }

    [[nodiscard]] static b8 IsReservedPrimitiveOrContainerTypeName(MStringView name)noexcept;
    [[nodiscard]] static b8 IsBuiltinTypeName(MStringView name)noexcept;

    [[nodiscard]] static constexpr GpuHandleKind::Enum ClassifyGpuHandleType(const MStringView baseName)noexcept{
        if(baseName == "GpuSpan") return GpuHandleKind::Span;
        if(baseName == "GpuBuffer") return GpuHandleKind::Buffer;
        if(baseName == "GpuConstant") return GpuHandleKind::Constant;
        if(baseName == "GpuTexture2D") return GpuHandleKind::Texture2D;
        if(baseName == "GpuRWTexture2D") return GpuHandleKind::RWTexture2D;
        if(baseName == "GpuTexture3D") return GpuHandleKind::Texture3D;
        if(baseName == "GpuRWTexture3D") return GpuHandleKind::RWTexture3D;
        if(baseName == "GpuSampler") return GpuHandleKind::Sampler;
        if(baseName == "GpuTexture2DArray") return GpuHandleKind::Texture2DArray;
        if(baseName == "GpuRWTexture2DArray") return GpuHandleKind::RWTexture2DArray;
        if(baseName == "GpuTextureCube") return GpuHandleKind::TextureCube;
        if(baseName == "GpuSamplerComparison") return GpuHandleKind::SamplerComparison;
        if(baseName == "GpuRawBuffer") return GpuHandleKind::RawBuffer;
        if(baseName == "GpuRWRawBuffer") return GpuHandleKind::RWRawBuffer;
        if(baseName == "GpuAccelStruct") return GpuHandleKind::AccelStruct;
        return GpuHandleKind::None;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleType(const MStringView baseName)noexcept{
        return ClassifyGpuHandleType(baseName) != GpuHandleKind::None;
    }

    [[nodiscard]] static constexpr b8 IsGpuDualSpanTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuDualSpan";
    }

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualBufferTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuOwnedDualBuffer";
    }

    [[nodiscard]] static constexpr b8 IsGpuDualRawBufferTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuDualRawBuffer";
    }

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualRawBufferTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuOwnedDualRawBuffer";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTexture2DTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuTexture2D";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTexture3DTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuTexture3D";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTexture2DArrayTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuTexture2DArray";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTextureCubeTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuTextureCube";
    }

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualTexture2DTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuOwnedDualTexture2D";
    }

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualTexture3DTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuOwnedDualTexture3D";
    }

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualTexture2DArrayTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuOwnedDualTexture2DArray";
    }

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualTextureTypeName(const MStringView baseName)noexcept{
        return IsGpuOwnedDualTexture2DTypeName(baseName)
            || IsGpuOwnedDualTexture3DTypeName(baseName)
            || IsGpuOwnedDualTexture2DArrayTypeName(baseName);
    }

    [[nodiscard]] static constexpr b8 MatchesGpuCpuTextureType(const GpuHandleKind::Enum handleKind, const MStringView cpuTexBaseName)noexcept{
        if(handleKind == GpuHandleKind::Texture2D || handleKind == GpuHandleKind::RWTexture2D)
            return IsGpuCpuTexture2DTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::Texture3D || handleKind == GpuHandleKind::RWTexture3D)
            return IsGpuCpuTexture3DTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::Texture2DArray || handleKind == GpuHandleKind::RWTexture2DArray)
            return IsGpuCpuTexture2DArrayTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::TextureCube)
            return IsGpuCpuTextureCubeTypeName(cpuTexBaseName);
        return false;
    }

    [[nodiscard]] static constexpr b8 MatchesGpuOwnedDualTextureType(const GpuHandleKind::Enum handleKind, const MStringView dualTexBaseName)noexcept{
        if(handleKind == GpuHandleKind::Texture2D || handleKind == GpuHandleKind::RWTexture2D)
            return IsGpuOwnedDualTexture2DTypeName(dualTexBaseName);
        if(handleKind == GpuHandleKind::Texture3D || handleKind == GpuHandleKind::RWTexture3D)
            return IsGpuOwnedDualTexture3DTypeName(dualTexBaseName);
        if(handleKind == GpuHandleKind::Texture2DArray || handleKind == GpuHandleKind::RWTexture2DArray)
            return IsGpuOwnedDualTexture2DArrayTypeName(dualTexBaseName);
        return false;
    }

    [[nodiscard]] static constexpr b8 IsGpuGroupSyncBuiltinName(const MStringView name)noexcept{
        return name == "GroupMemoryBarrierWithGroupSync"
            || name == "DeviceMemoryBarrierWithGroupSync"
            || name == "AllMemoryBarrierWithGroupSync";
    }

    [[nodiscard]] static constexpr b8 IsGpuMemoryBarrierOnlyBuiltinName(const MStringView name)noexcept{
        return name == "GroupMemoryBarrier"
            || name == "DeviceMemoryBarrier"
            || name == "AllMemoryBarrier";
    }

    [[nodiscard]] static constexpr b8 IsGpuWorkgroupIndexBuiltinName(const MStringView name)noexcept{
        return name == "GpuLocalIndex"
            || name == "GpuLocalIndex2"
            || name == "GpuLocalIndex3"
            || name == "GpuGroupId"
            || name == "GpuGroupId2"
            || name == "GpuGroupId3"
            || name == "GpuGroupIndex";
    }

    [[nodiscard]] static constexpr b8 IsGpuInterlockedBuiltinName(const MStringView name)noexcept{
        return name == "InterlockedAdd"
            || name == "InterlockedMin"
            || name == "InterlockedMax"
            || name == "InterlockedOr"
            || name == "InterlockedAnd"
            || name == "InterlockedXor"
            || name == "InterlockedExchange"
            || name == "InterlockedCompareExchange";
    }

    [[nodiscard]] static constexpr b8 IsGpuWaveQueryBuiltinName(const MStringView name)noexcept{
        return name == "WaveGetLaneIndex" || name == "WaveGetLaneCount";
    }

    [[nodiscard]] static constexpr b8 IsGpuWaveSyncBuiltinName(const MStringView name)noexcept{
        return name == "WaveIsFirstLane"
            || name == "WavePrefixCountBits"
            || name == "WaveActiveCountBits"
            || name == "WaveReadLaneFirst"
            || name == "WaveReadLaneAt"
            || name == "WaveActiveSum"
            || name == "WaveActiveMin"
            || name == "WaveActiveMax"
            || name == "WaveActiveBitOr"
            || name == "WaveActiveBitAnd"
            || name == "WaveActiveAllTrue"
            || name == "WaveActiveAnyTrue";
    }

    [[nodiscard]] static constexpr b8 IsGpuWaveBuiltinName(const MStringView name)noexcept{
        return IsGpuWaveQueryBuiltinName(name) || IsGpuWaveSyncBuiltinName(name);
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuCompatUtilityBuiltinName(const MStringView name)noexcept{
        return name == "NonUniformResourceIndex"
            || name == "All"
            || name == "Any";
    }

    [[nodiscard]] static constexpr b8 IsGpuWritableHandleKind(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::RWTexture2DArray
            || kind == GpuHandleKind::RWRawBuffer;
    }

    [[nodiscard]] static constexpr b8 IsGpuIndexableHandleKind(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::RWTexture2DArray;
    }

    [[nodiscard]] static constexpr b8 IsGpuTemplatedHandleKind(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::Constant
            || kind == GpuHandleKind::Texture2D
            || kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::Texture3D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::Texture2DArray
            || kind == GpuHandleKind::RWTexture2DArray
            || kind == GpuHandleKind::TextureCube;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleCpuBufferCompatible(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::RawBuffer
            || kind == GpuHandleKind::RWRawBuffer;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleCpuTextureCompatible(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Texture2D
            || kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::Texture3D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::Texture2DArray
            || kind == GpuHandleKind::RWTexture2DArray
            || kind == GpuHandleKind::TextureCube;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleCpuKernelCompatible(const GpuHandleKind::Enum kind)noexcept{
        return IsGpuHandleCpuBufferCompatible(kind)
            || kind == GpuHandleKind::Constant
            || IsGpuHandleCpuTextureCompatible(kind)
            || kind == GpuHandleKind::Sampler
            || kind == GpuHandleKind::SamplerComparison;
    }

    [[nodiscard]] static constexpr b8 IsGpuAtomicMethodName(const MStringView name)noexcept{
        return name == "atomicAdd"
            || name == "atomicMin"
            || name == "atomicMax"
            || name == "atomicAnd"
            || name == "atomicOr"
            || name == "atomicXor"
            || name == "atomicExchange"
            || name == "atomicCompareExchange";
    }

    [[nodiscard]] static constexpr b8 IsGpuRawBufferAtomicMethodName(const MStringView name)noexcept{
        if(name == "atomicAddF32")
            return true;
        return name.ends_with("64") && IsGpuAtomicMethodName(name.substr(0u, name.size() - 2u));
    }

    [[nodiscard]] static constexpr b8 IsGpuStoreMethodName(const MStringView name)noexcept{
        return name == "store"
            || name == "storeUniform"
            || name == "storeU32"
            || name == "storeU32Uniform"
            || name == "storeU32x2"
            || name == "storeU32x2Uniform"
            || name == "storeU32x3"
            || name == "storeU32x3Uniform"
            || name == "storeU32x4"
            || name == "storeU32x4Uniform";
    }

    [[nodiscard]] static constexpr b8 IsGpuMutatingMethodName(const MStringView name)noexcept{
        return IsGpuStoreMethodName(name) || IsGpuAtomicMethodName(name) || IsGpuRawBufferAtomicMethodName(name);
    }

    [[nodiscard]] static constexpr b8 IsGpuTextureGatherMethodName(const MStringView name)noexcept{
        return name == "gatherRed"
            || name == "gatherRedUniform"
            || name == "gatherGreen"
            || name == "gatherGreenUniform"
            || name == "gatherBlue"
            || name == "gatherBlueUniform"
            || name == "gatherAlpha"
            || name == "gatherAlphaUniform";
    }

    [[nodiscard]] static constexpr GpuTextureElementCategory::Enum ClassifyGpuTextureElement(const MStringView baseType)noexcept{
        if(baseType == "u32" || baseType == "u32x2" || baseType == "u32x2u" || baseType == "u32x3" || baseType == "u32x3u" || baseType == "u32x4" || baseType == "u32x4u")
            return GpuTextureElementCategory::UInt;
        if(baseType == "i32" || baseType == "i32x2" || baseType == "i32x2u" || baseType == "i32x3" || baseType == "i32x3u" || baseType == "i32x4" || baseType == "i32x4u")
            return GpuTextureElementCategory::SInt;
        return GpuTextureElementCategory::Float;
    }

    [[nodiscard]] static constexpr b8 IsGpuRawBufferMethodCpuCompatible(const MStringView name)noexcept{
        return name == "valid"
            || name == "load"
            || name == "loadUniform"
            || name == "loadU32"
            || name == "loadU32Uniform"
            || name == "loadU32x2"
            || name == "loadU32x2Uniform"
            || name == "loadU32x3"
            || name == "loadU32x3Uniform"
            || name == "loadU32x4"
            || name == "loadU32x4Uniform"
            || IsGpuMutatingMethodName(name);
    }

    [[nodiscard]] static constexpr b8 IsGpuTextureMethodCpuCompatible(const MStringView name)noexcept{
        return name == "valid"
            || name == "getDimensions"
            || name == "load"
            || name == "loadUniform"
            || name == "store"
            || name == "storeUniform"
            || name == "sample"
            || name == "sampleUniform"
            || name == "sampleLevel"
            || name == "sampleLevelUniform"
            || name == "sampleGrad"
            || name == "sampleGradUniform"
            || name == "sampleBias"
            || name == "sampleBiasUniform"
            || name == "sampleCmpLevelZero"
            || name == "sampleCmpLevelZeroUniform"
            || IsGpuTextureGatherMethodName(name)
            || IsGpuAtomicMethodName(name);
    }

    [[nodiscard]] static constexpr MStringView TryMapAdhdVertexTypeToRhiFormat(const MStringView baseType)noexcept{
        if(baseType == "f32") return "R32_FLOAT";
        if(baseType == "f32x2" || baseType == "f32x2u") return "RG32_FLOAT";
        if(baseType == "f32x3" || baseType == "f32x3u") return "RGB32_FLOAT";
        if(baseType == "f32x4" || baseType == "f32x4u") return "RGBA32_FLOAT";
        if(baseType == "f16") return "R16_FLOAT";
        if(baseType == "f16x2" || baseType == "f16x2u") return "RG16_FLOAT";
        if(baseType == "f16x4" || baseType == "f16x4u") return "RGBA16_FLOAT";
        if(baseType == "u32") return "R32_UINT";
        if(baseType == "u32x2" || baseType == "u32x2u") return "RG32_UINT";
        if(baseType == "u32x3" || baseType == "u32x3u") return "RGB32_UINT";
        if(baseType == "u32x4" || baseType == "u32x4u") return "RGBA32_UINT";
        if(baseType == "i32") return "R32_SINT";
        if(baseType == "i32x2" || baseType == "i32x2u") return "RG32_SINT";
        if(baseType == "i32x3" || baseType == "i32x3u") return "RGB32_SINT";
        if(baseType == "i32x4" || baseType == "i32x4u") return "RGBA32_SINT";
        if(baseType == "u16") return "R16_UINT";
        if(baseType == "i16") return "R16_SINT";
        if(baseType == "u8") return "R8_UINT";
        if(baseType == "i8") return "R8_SINT";
        return {};
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

