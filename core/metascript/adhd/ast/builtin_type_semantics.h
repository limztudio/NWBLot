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
        Texture1D,
        RWTexture1D,
        Texture2DMS,
        TextureCubeArray,
        SamplerComparison,
        RawBuffer,
        RWRawBuffer,
        AccelStruct,
        Ptr,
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

    [[nodiscard]] static constexpr b8 IsUnsignedIntegerScalarType(const MStringView name)noexcept{
        const BuiltinScalarTypeInfo* info = FindBuiltinScalarType(name);
        return info && info->isInteger && !info->isSigned;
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

    [[nodiscard]] static constexpr b8 IsSingleTargetFragmentReturnType(const MStringView baseName)noexcept{
        if(baseName == "f32" || baseName == "f16" || baseName == "i32" || baseName == "u32")
            return true;
        return baseName == "f32x2" || baseName == "f32x2u"
            || baseName == "f32x3" || baseName == "f32x3u"
            || baseName == "f32x4" || baseName == "f32x4u"
            || baseName == "f16x2" || baseName == "f16x3" || baseName == "f16x4"
            || baseName == "i32x2" || baseName == "i32x2u"
            || baseName == "i32x3" || baseName == "i32x3u"
            || baseName == "i32x4" || baseName == "i32x4u"
            || baseName == "u32x2" || baseName == "u32x2u"
            || baseName == "u32x3" || baseName == "u32x3u"
            || baseName == "u32x4" || baseName == "u32x4u";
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
        if(baseName == "GpuTexture1D") return GpuHandleKind::Texture1D;
        if(baseName == "GpuRWTexture1D") return GpuHandleKind::RWTexture1D;
        if(baseName == "GpuTexture2DMS") return GpuHandleKind::Texture2DMS;
        if(baseName == "GpuTextureCubeArray") return GpuHandleKind::TextureCubeArray;
        if(baseName == "GpuSamplerComparison") return GpuHandleKind::SamplerComparison;
        if(baseName == "GpuRawBuffer") return GpuHandleKind::RawBuffer;
        if(baseName == "GpuRWRawBuffer") return GpuHandleKind::RWRawBuffer;
        if(baseName == "GpuAccelStruct") return GpuHandleKind::AccelStruct;
        if(baseName == "Ptr") return GpuHandleKind::Ptr;
        return GpuHandleKind::None;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleType(const MStringView baseName)noexcept{
        return ClassifyGpuHandleType(baseName) != GpuHandleKind::None;
    }

    [[nodiscard]] static constexpr b8 IsGpuDualSpanTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuDualSpan";
    }

    [[nodiscard]] static constexpr b8 IsGpuDualBufferTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuDualBuffer";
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

    [[nodiscard]] static constexpr b8 IsGpuCpuPtrTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuPtr" || baseName == "GpuConstCpuPtr";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTexture1DTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuTexture1D";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTexture2DMSTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuTexture2DMS";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTextureCubeArrayTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuTextureCubeArray";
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

    [[nodiscard]] static constexpr b8 IsGpuDualTextureCubeTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuDualTextureCube";
    }

    [[nodiscard]] static constexpr b8 IsGpuDualAccelStructTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuDualAccelStruct";
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuAccelStructTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuCpuAccelStruct";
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

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualTextureCubeTypeName(const MStringView baseName)noexcept{
        return baseName == "GpuOwnedDualTextureCube";
    }

    [[nodiscard]] static constexpr b8 IsGpuOwnedDualTextureTypeName(const MStringView baseName)noexcept{
        return IsGpuOwnedDualTexture2DTypeName(baseName)
            || IsGpuOwnedDualTexture3DTypeName(baseName)
            || IsGpuOwnedDualTexture2DArrayTypeName(baseName)
            || IsGpuOwnedDualTextureCubeTypeName(baseName);
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuTextureTypeName(const MStringView baseName)noexcept{
        return IsGpuCpuTexture1DTypeName(baseName)
            || IsGpuCpuTexture2DTypeName(baseName)
            || IsGpuCpuTexture3DTypeName(baseName)
            || IsGpuCpuTexture2DArrayTypeName(baseName)
            || IsGpuCpuTexture2DMSTypeName(baseName)
            || IsGpuCpuTextureCubeTypeName(baseName)
            || IsGpuCpuTextureCubeArrayTypeName(baseName);
    }

    [[nodiscard]] static constexpr b8 MatchesGpuCpuTextureType(const GpuHandleKind::Enum handleKind, const MStringView cpuTexBaseName)noexcept{
        if(handleKind == GpuHandleKind::Texture1D || handleKind == GpuHandleKind::RWTexture1D)
            return IsGpuCpuTexture1DTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::Texture2D || handleKind == GpuHandleKind::RWTexture2D)
            return IsGpuCpuTexture2DTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::Texture3D || handleKind == GpuHandleKind::RWTexture3D)
            return IsGpuCpuTexture3DTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::Texture2DArray || handleKind == GpuHandleKind::RWTexture2DArray)
            return IsGpuCpuTexture2DArrayTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::Texture2DMS)
            return IsGpuCpuTexture2DMSTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::TextureCube)
            return IsGpuCpuTextureCubeTypeName(cpuTexBaseName);
        if(handleKind == GpuHandleKind::TextureCubeArray)
            return IsGpuCpuTextureCubeArrayTypeName(cpuTexBaseName);
        return false;
    }

    [[nodiscard]] static constexpr b8 MatchesGpuOwnedDualTextureType(const GpuHandleKind::Enum handleKind, const MStringView dualTexBaseName)noexcept{
        if(handleKind == GpuHandleKind::Texture2D || handleKind == GpuHandleKind::RWTexture2D)
            return IsGpuOwnedDualTexture2DTypeName(dualTexBaseName);
        if(handleKind == GpuHandleKind::Texture3D || handleKind == GpuHandleKind::RWTexture3D)
            return IsGpuOwnedDualTexture3DTypeName(dualTexBaseName);
        if(handleKind == GpuHandleKind::Texture2DArray || handleKind == GpuHandleKind::RWTexture2DArray)
            return IsGpuOwnedDualTexture2DArrayTypeName(dualTexBaseName);
        if(handleKind == GpuHandleKind::TextureCube)
            return IsGpuOwnedDualTextureCubeTypeName(dualTexBaseName);
        return false;
    }

    [[nodiscard]] static constexpr b8 IsGpuRayQueryCpuConstantName(const MStringView name)noexcept{
        return name == "RAY_FLAG_NONE"
            || name == "RAY_FLAG_FORCE_OPAQUE"
            || name == "RAY_FLAG_FORCE_NON_OPAQUE"
            || name == "RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH"
            || name == "RAY_FLAG_SKIP_CLOSEST_HIT_SHADER"
            || name == "RAY_FLAG_CULL_BACK_FACING_TRIANGLES"
            || name == "RAY_FLAG_CULL_FRONT_FACING_TRIANGLES"
            || name == "RAY_FLAG_CULL_OPAQUE"
            || name == "RAY_FLAG_CULL_NON_OPAQUE"
            || name == "RAY_FLAG_SKIP_TRIANGLES"
            || name == "RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES"
            || name == "COMMITTED_NOTHING"
            || name == "COMMITTED_TRIANGLE_HIT"
            || name == "COMMITTED_PROCEDURAL_PRIMITIVE_HIT"
            || name == "CANDIDATE_NON_OPAQUE_TRIANGLE"
            || name == "CANDIDATE_PROCEDURAL_PRIMITIVE"
            || name == "HIT_KIND_TRIANGLE_FRONT_FACE"
            || name == "HIT_KIND_TRIANGLE_BACK_FACE";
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
            || name == "WaveActiveBitXor"
            || name == "WaveActiveProduct"
            || name == "WavePrefixSum"
            || name == "WavePrefixProduct"
            || name == "WaveActiveBallot"
            || name == "WaveActiveAllTrue"
            || name == "WaveActiveAnyTrue"
            || name == "QuadReadAcrossX"
            || name == "QuadReadAcrossY"
            || name == "QuadReadAcrossDiagonal"
            || name == "QuadReadLaneAt";
    }

    [[nodiscard]] static constexpr b8 IsGpuWaveBuiltinName(const MStringView name)noexcept{
        return IsGpuWaveQueryBuiltinName(name) || IsGpuWaveSyncBuiltinName(name);
    }

    [[nodiscard]] static constexpr b8 IsGpuCpuCompatUtilityBuiltinName(const MStringView name)noexcept{
        return name == "NonUniformResourceIndex"
            || name == "All"
            || name == "Any";
    }

    [[nodiscard]] static constexpr b8 IsShaderBuiltinValueType(const MStringView name)noexcept{
        if(name == "void" || name == "b8" || name == "i8" || name == "u8" || name == "i16" || name == "u16"
            || name == "i32" || name == "u32" || name == "i64" || name == "u64"
            || name == "f16" || name == "f32" || name == "f64")
            return true;
        return name == "VectorHalf" || name == "VectorSingle" || name == "VectorDouble"
            || name == "b8x2" || name == "b8x3" || name == "b8x4"
            || name == "i8x2" || name == "i8x3" || name == "i8x4"
            || name == "u8x2" || name == "u8x3" || name == "u8x4"
            || name == "i16x2" || name == "i16x3" || name == "i16x4"
            || name == "u16x2" || name == "u16x3" || name == "u16x4"
            || name == "f16x2" || name == "f16x2u" || name == "f16x3" || name == "f16x4" || name == "f16x4u"
            || name == "f32x4" || name == "f32x4u" || name == "f32x3u" || name == "f32x2u"
            || name == "f32x3_i32" || name == "f32x3_u32"
            || name == "i32x4" || name == "i32x4u" || name == "i32x3u" || name == "i32x2u"
            || name == "u32x4" || name == "u32x4u" || name == "u32x3u" || name == "u32x2u"
            || name == "f64x2" || name == "f64x2u" || name == "f64x3" || name == "f64x3u" || name == "f64x4" || name == "f64x4u"
            || name == "f64x3_i64" || name == "f64x3_u64"
            || name == "i64x2u" || name == "i64x3u" || name == "i64x4" || name == "i64x4u"
            || name == "u64x2u" || name == "u64x3u" || name == "u64x4" || name == "u64x4u"
            || name == "MatrixSingle" || name == "MatrixDouble"
            || name == "f32x4x4" || name == "f32x4x4u" || name == "f32x3x4" || name == "f32x3x4u" || name == "f32x3x3u"
            || name == "f64x4x4" || name == "f64x4x4u" || name == "f64x3x4" || name == "f64x3x4u"
            || name == "f64x3x3" || name == "f64x3x3u";
    }

    [[nodiscard]] static constexpr b8 IsShaderSupportedGenericOrObjectType(const MStringView name)noexcept{
        return name == "Optional"
            || name == "Array"
            || name == "RayDesc"
            || name == "BuiltInTriangleIntersectionAttributes"
            || name == "CoopVec";
    }

    [[nodiscard]] static constexpr b8 IsShaderSupportedArrayMethod(const MStringView name)noexcept{
        return name == "size"
            || name == "empty"
            || name == "front"
            || name == "back"
            || name == "at"
            || name == "fill";
    }

    [[nodiscard]] static constexpr b8 IsShaderSupportedGenericMethod(const MStringView name)noexcept{
        return name == "has_value"
            || name == "value"
            || name == "size"
            || name == "empty"
            || name == "valid";
    }

    [[nodiscard]] static constexpr b8 IsShaderPortableMathBuiltinName(const MStringView name)noexcept{
        return name == "Min" || name == "Max" || name == "Abs" || name == "Clamp" || name == "Saturate"
            || name == "Floor" || name == "Ceil" || name == "Round" || name == "Truncate"
            || name == "Sqrt" || name == "Rsqrt" || name == "Lerp" || name == "Dot" || name == "Cross"
            || name == "Length" || name == "LengthSq" || name == "Normalize" || name == "Mul"
            || name == "Transpose" || name == "Inverse"
            || name == "Sin" || name == "Cos" || name == "Tan" || name == "ASin" || name == "ACos"
            || name == "ATan" || name == "ATan2" || name == "TanH"
            || name == "Exp" || name == "Exp2" || name == "Log" || name == "Log2" || name == "Pow" || name == "FMod"
            || name == "IsFinite" || name == "IsNaN" || name == "IsInf"
            || name == "DivideUp" || name == "AlignUp"
            || name == "Rcp" || name == "Frac" || name == "Step" || name == "SmoothStep" || name == "Sign"
            || name == "Fma" || name == "Mad" || name == "SinCos" || name == "Radians" || name == "Degrees"
            || name == "ReverseBits" || name == "F16ToF32" || name == "F32ToF16"
            || name == "Select" || name == "All" || name == "Any"
            || name == "Determinant" || name == "Reflect" || name == "Refract" || name == "LdExp"
            || name == "AsUInt" || name == "AsInt" || name == "AsFloat"
            || name == "FloorLog2" || name == "LowestSetBit" || name == "CountTrailingZeros" || name == "CountSetBits"
            || name == "ModF" || name == "MatrixDeterminant" || name == "MatrixDoubleDeterminant"
            || name == "MatrixIdentity";
    }

    [[nodiscard]] static constexpr b8 IsGpuTextureReadWriteCompatible(const GpuHandleKind::Enum paramKind, const GpuHandleKind::Enum argKind)noexcept{
        return (paramKind == GpuHandleKind::Texture2D && argKind == GpuHandleKind::RWTexture2D)
            || (paramKind == GpuHandleKind::Texture3D && argKind == GpuHandleKind::RWTexture3D)
            || (paramKind == GpuHandleKind::Texture2DArray && argKind == GpuHandleKind::RWTexture2DArray)
            || (paramKind == GpuHandleKind::Texture1D && argKind == GpuHandleKind::RWTexture1D);
    }

    [[nodiscard]] static constexpr b8 IsGpuInherentWritableHandleKind(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::RWTexture2DArray
            || kind == GpuHandleKind::RWTexture1D
            || kind == GpuHandleKind::RWRawBuffer;
    }

    [[nodiscard]] static constexpr b8 IsGpuWritableHandleKind(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::Ptr
            || IsGpuInherentWritableHandleKind(kind);
    }

    [[nodiscard]] static constexpr b8 IsGpuIndexableHandleKind(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::Ptr
            || kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::RWTexture2DArray
            || kind == GpuHandleKind::RWTexture1D;
    }

    [[nodiscard]] static constexpr b8 IsGpuTemplatedHandleKind(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::Ptr
            || kind == GpuHandleKind::Constant
            || kind == GpuHandleKind::Texture2D
            || kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::Texture3D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::Texture2DArray
            || kind == GpuHandleKind::RWTexture2DArray
            || kind == GpuHandleKind::TextureCube
            || kind == GpuHandleKind::Texture1D
            || kind == GpuHandleKind::RWTexture1D
            || kind == GpuHandleKind::Texture2DMS
            || kind == GpuHandleKind::TextureCubeArray;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleCpuBufferCompatible(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Span
            || kind == GpuHandleKind::Buffer
            || kind == GpuHandleKind::RawBuffer
            || kind == GpuHandleKind::RWRawBuffer;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleCpuTextureCompatible(const GpuHandleKind::Enum kind)noexcept{
        return kind == GpuHandleKind::Texture1D
            || kind == GpuHandleKind::RWTexture1D
            || kind == GpuHandleKind::Texture2D
            || kind == GpuHandleKind::RWTexture2D
            || kind == GpuHandleKind::Texture3D
            || kind == GpuHandleKind::RWTexture3D
            || kind == GpuHandleKind::Texture2DArray
            || kind == GpuHandleKind::RWTexture2DArray
            || kind == GpuHandleKind::Texture2DMS
            || kind == GpuHandleKind::TextureCube
            || kind == GpuHandleKind::TextureCubeArray;
    }

    [[nodiscard]] static constexpr b8 IsGpuHandleCpuKernelCompatible(const GpuHandleKind::Enum kind)noexcept{
        return IsGpuHandleCpuBufferCompatible(kind)
            || kind == GpuHandleKind::Ptr
            || kind == GpuHandleKind::Constant
            || IsGpuHandleCpuTextureCompatible(kind)
            || kind == GpuHandleKind::Sampler
            || kind == GpuHandleKind::SamplerComparison
            || kind == GpuHandleKind::AccelStruct;
    }

    [[nodiscard]] static constexpr b8 IsValidGpuIndirectBufferTypeName(const MStringView baseName)noexcept{
        return baseName == "BufferHandle"
            || baseName == "GpuBuffer"
            || baseName == "GpuSpan"
            || baseName == "GpuRawBuffer"
            || baseName == "GpuRWRawBuffer"
            || baseName == "Ptr"
            || IsGpuDualBufferTypeName(baseName)
            || IsGpuDualSpanTypeName(baseName)
            || IsGpuDualRawBufferTypeName(baseName)
            || IsGpuOwnedDualBufferTypeName(baseName)
            || IsGpuOwnedDualRawBufferTypeName(baseName);
    }

    [[nodiscard]] static constexpr b8 IsGpuAtomicMethodName(const MStringView name)noexcept{
        return name == "atomicAdd"
            || name == "atomicMul"
            || name == "atomicMin"
            || name == "atomicMax"
            || name == "atomicAnd"
            || name == "atomicOr"
            || name == "atomicXor"
            || name == "atomicExchange"
            || name == "atomicCompareExchange";
    }

    [[nodiscard]] static constexpr b8 IsGpuRawBufferAtomicMethodName(const MStringView name)noexcept{
        if(name == "atomicAddF32" || name == "atomicMinF32" || name == "atomicMaxF32" || name == "atomicCompareExchangeF32")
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
            || name == "gatherAlphaUniform"
            || name == "GatherRed"
            || name == "GatherGreen"
            || name == "GatherBlue"
            || name == "GatherAlpha";
    }

    [[nodiscard]] static constexpr GpuTextureElementCategory::Enum ClassifyGpuTextureElement(const MStringView baseType)noexcept{
        if(
            baseType == "u8" || baseType == "u8x2" || baseType == "u8x3" || baseType == "u8x4"
            || baseType == "u16" || baseType == "u16x2" || baseType == "u16x3" || baseType == "u16x4"
            || baseType == "u32" || baseType == "u32x2u" || baseType == "u32x3u" || baseType == "u32x4" || baseType == "u32x4u"
            || baseType == "u64" || baseType == "u64x2u" || baseType == "u64x3u" || baseType == "u64x4" || baseType == "u64x4u"
        )
            return GpuTextureElementCategory::UInt;
        if(
            baseType == "i8" || baseType == "i8x2" || baseType == "i8x3" || baseType == "i8x4"
            || baseType == "i16" || baseType == "i16x2" || baseType == "i16x3" || baseType == "i16x4"
            || baseType == "i32" || baseType == "i32x2u" || baseType == "i32x3u" || baseType == "i32x4" || baseType == "i32x4u"
            || baseType == "i64" || baseType == "i64x2u" || baseType == "i64x3u" || baseType == "i64x4" || baseType == "i64x4u"
        )
            return GpuTextureElementCategory::SInt;
        return GpuTextureElementCategory::Float;
    }

    [[nodiscard]] static constexpr MStringView ResolveGpuTextureGatherVectorTypeName(
        const MStringView elemBase,
        const MStringView defaultType,
        const b8 forSlang
    )noexcept{
        if(elemBase == "u8" || elemBase == "u8x2" || elemBase == "u8x3" || elemBase == "u8x4")
            return forSlang ? MStringView("vector<uint8_t, 4>") : MStringView("u8x4");
        if(elemBase == "i8" || elemBase == "i8x2" || elemBase == "i8x3" || elemBase == "i8x4")
            return forSlang ? MStringView("vector<int8_t, 4>") : MStringView("i8x4");
        if(elemBase == "u16" || elemBase == "u16x2" || elemBase == "u16x3" || elemBase == "u16x4")
            return forSlang ? MStringView("vector<uint16_t, 4>") : MStringView("u16x4");
        if(elemBase == "i16" || elemBase == "i16x2" || elemBase == "i16x3" || elemBase == "i16x4")
            return forSlang ? MStringView("vector<int16_t, 4>") : MStringView("i16x4");
        if(elemBase == "u32" || elemBase == "u32x2u" || elemBase == "u32x3u" || elemBase == "u32x4" || elemBase == "u32x4u")
            return forSlang ? MStringView("uint4") : MStringView("u32x4");
        if(elemBase == "i32" || elemBase == "i32x2u" || elemBase == "i32x3u" || elemBase == "i32x4" || elemBase == "i32x4u")
            return forSlang ? MStringView("int4") : MStringView("i32x4");
        if(elemBase == "u64" || elemBase == "u64x2u" || elemBase == "u64x3u" || elemBase == "u64x4" || elemBase == "u64x4u")
            return forSlang ? MStringView("vector<uint64_t, 4>") : MStringView("u64x4");
        if(elemBase == "i64" || elemBase == "i64x2u" || elemBase == "i64x3u" || elemBase == "i64x4" || elemBase == "i64x4u")
            return forSlang ? MStringView("vector<int64_t, 4>") : MStringView("i64x4");
        if(elemBase == "f16" || elemBase == "f16x2" || elemBase == "f16x3" || elemBase == "f16x4" || elemBase == "f16x2u" || elemBase == "f16x4u")
            return forSlang ? MStringView("half4") : MStringView("f16x4");
        return forSlang ? MStringView("float4") : defaultType;
    }

    [[nodiscard]] static constexpr b8 IsIntegerVectorConstructorForDims(const MStringView name, const usize dims)noexcept{
        if(dims == 2u)
            return name == "i32x2" || name == "u32x2" || name == "i32x2u" || name == "u32x2u";
        if(dims == 3u)
            return name == "i32x3" || name == "u32x3" || name == "i32x3u" || name == "u32x3u";
        return false;
    }

    [[nodiscard]] static constexpr b8 IsGpuGraphPassTypeName(const MStringView name)noexcept{
        return name == "GpuGraphComputeScope"
            || name == "GpuGraphComputePass"
            || name == "GpuGraphDirectPass"
            || name == "GpuGraphGraphicsPass"
            || name == "GpuGraphRayTracingPass";
    }

    [[nodiscard]] static constexpr b8 IsNonThreadSafeGpuWrapperTypeName(const MStringView baseName)noexcept{
        return baseName.starts_with("GpuOwnedDual")
            || baseName == "GpuKernelCommandContext"
            || baseName == "GpuGraphicsCommandContext"
            || baseName == "GpuRayTracingCommandContext"
            || IsGpuGraphPassTypeName(baseName);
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
            || name == "getSamplePosition"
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
        if(baseType == "f32x2u") return "RG32_FLOAT";
        if(baseType == "f32x3u") return "RGB32_FLOAT";
        if(baseType == "f32x4" || baseType == "f32x4u") return "RGBA32_FLOAT";
        if(baseType == "f16") return "R16_FLOAT";
        if(baseType == "f16x2" || baseType == "f16x2u") return "RG16_FLOAT";
        if(baseType == "f16x4" || baseType == "f16x4u") return "RGBA16_FLOAT";
        if(baseType == "u32") return "R32_UINT";
        if(baseType == "u32x2u") return "RG32_UINT";
        if(baseType == "u32x3u") return "RGB32_UINT";
        if(baseType == "u32x4" || baseType == "u32x4u") return "RGBA32_UINT";
        if(baseType == "i32") return "R32_SINT";
        if(baseType == "i32x2u") return "RG32_SINT";
        if(baseType == "i32x3u") return "RGB32_SINT";
        if(baseType == "i32x4" || baseType == "i32x4u") return "RGBA32_SINT";
        if(baseType == "u16") return "R16_UINT";
        if(baseType == "i16") return "R16_SINT";
        if(baseType == "u8") return "R8_UINT";
        if(baseType == "i8") return "R8_SINT";
        return {};
    }

    [[nodiscard]] static constexpr b8 IsValidRhiPrimitiveType(const MStringView text)noexcept{
        return text == "PointList"
            || text == "LineList"
            || text == "LineStrip"
            || text == "TriangleList"
            || text == "TriangleStrip"
            || text == "TriangleFan"
            || text == "TriangleListWithAdjacency"
            || text == "TriangleStripWithAdjacency"
            || text == "PatchList";
    }

    [[nodiscard]] static constexpr b8 IsValidRhiRasterFillMode(const MStringView text)noexcept{
        return text == "Solid" || text == "Wireframe";
    }

    [[nodiscard]] static constexpr b8 IsValidRhiRasterCullMode(const MStringView text)noexcept{
        return text == "Back" || text == "Front" || text == "None";
    }

    [[nodiscard]] static constexpr b8 IsValidRhiComparisonFunc(const MStringView text)noexcept{
        return text == "Never"
            || text == "Less"
            || text == "Equal"
            || text == "LessOrEqual"
            || text == "Greater"
            || text == "NotEqual"
            || text == "GreaterOrEqual"
            || text == "Always";
    }

    [[nodiscard]] static constexpr b8 IsValidRhiStencilOp(const MStringView text)noexcept{
        return text == "Keep"
            || text == "Zero"
            || text == "Replace"
            || text == "IncrementAndClamp"
            || text == "DecrementAndClamp"
            || text == "Invert"
            || text == "IncrementAndWrap"
            || text == "DecrementAndWrap";
    }

    [[nodiscard]] static constexpr b8 IsValidRhiBlendFactor(const MStringView text)noexcept{
        return text == "Zero"
            || text == "One"
            || text == "SrcColor"
            || text == "InvSrcColor"
            || text == "SrcAlpha"
            || text == "InvSrcAlpha"
            || text == "DstAlpha"
            || text == "InvDstAlpha"
            || text == "DstColor"
            || text == "InvDstColor"
            || text == "SrcAlphaSaturate"
            || text == "ConstantColor"
            || text == "InvConstantColor"
            || text == "Src1Color"
            || text == "InvSrc1Color"
            || text == "Src1Alpha"
            || text == "InvSrc1Alpha";
    }

    [[nodiscard]] static constexpr b8 IsValidRhiBlendOp(const MStringView text)noexcept{
        return text == "Add"
            || text == "Subtract"
            || text == "ReverseSubtract"
            || text == "Min"
            || text == "Max";
    }

    [[nodiscard]] static constexpr b8 TryParseRhiColorMask(const MStringView text, u8& outMask)noexcept{
        outMask = 0u;
        if(text.empty())
            return false;
        b8 sawNone = false;
        b8 sawAnyBit = false;
        usize pos = 0u;
        while(pos <= text.size()){
            usize sep = text.find('|', pos);
            const usize end = (sep == MStringView::npos) ? text.size() : sep;
            MStringView part = text.substr(pos, end - pos);
            while(!part.empty() && (part.front() == ' ' || part.front() == '\t'))
                part.remove_prefix(1u);
            while(!part.empty() && (part.back() == ' ' || part.back() == '\t'))
                part.remove_suffix(1u);
            if(part.empty())
                return false;
            if(part == "None"){
                sawNone = true;
            }
            else if(part == "Red"){
                outMask = static_cast<u8>(outMask | 1u);
                sawAnyBit = true;
            }
            else if(part == "Green"){
                outMask = static_cast<u8>(outMask | 2u);
                sawAnyBit = true;
            }
            else if(part == "Blue"){
                outMask = static_cast<u8>(outMask | 4u);
                sawAnyBit = true;
            }
            else if(part == "Alpha"){
                outMask = static_cast<u8>(outMask | 8u);
                sawAnyBit = true;
            }
            else if(part == "All"){
                outMask = 0xFu;
                sawAnyBit = true;
            }
            else{
                return false;
            }
            if(sep == MStringView::npos)
                break;
            pos = sep + 1u;
        }
        if(sawNone && sawAnyBit)
            return false;
        return sawNone || sawAnyBit;
    }

    [[nodiscard]] static constexpr b8 TryGetRhiVertexFormatByteSize(const MStringView text, u32& outBytes)noexcept{
        outBytes = 0u;
        if(text == "R8_UINT" || text == "R8_SINT" || text == "R8_UNORM" || text == "R8_SNORM"){
            outBytes = 1u;
            return true;
        }
        if(text == "RG8_UINT" || text == "RG8_SINT" || text == "RG8_UNORM" || text == "RG8_SNORM"
            || text == "R16_UINT" || text == "R16_SINT" || text == "R16_UNORM" || text == "R16_SNORM" || text == "R16_FLOAT"){
            outBytes = 2u;
            return true;
        }
        if(text == "RGBA8_UINT" || text == "RGBA8_SINT" || text == "RGBA8_UNORM" || text == "RGBA8_SNORM" || text == "RGBA8_UNORM_SRGB"
            || text == "BGRA8_UNORM" || text == "BGRA8_UNORM_SRGB"
            || text == "R10G10B10A2_UNORM" || text == "R11G11B10_FLOAT"
            || text == "RG16_UINT" || text == "RG16_SINT" || text == "RG16_UNORM" || text == "RG16_SNORM" || text == "RG16_FLOAT"
            || text == "R32_UINT" || text == "R32_SINT" || text == "R32_FLOAT"){
            outBytes = 4u;
            return true;
        }
        if(text == "RGBA16_UINT" || text == "RGBA16_SINT" || text == "RGBA16_FLOAT" || text == "RGBA16_UNORM" || text == "RGBA16_SNORM"
            || text == "RG32_UINT" || text == "RG32_SINT" || text == "RG32_FLOAT"){
            outBytes = 8u;
            return true;
        }
        if(text == "RGB32_UINT" || text == "RGB32_SINT" || text == "RGB32_FLOAT"){
            outBytes = 12u;
            return true;
        }
        if(text == "RGBA32_UINT" || text == "RGBA32_SINT" || text == "RGBA32_FLOAT"){
            outBytes = 16u;
            return true;
        }
        return false;
    }

    [[nodiscard]] static constexpr b8 IsValidRhiColorFormat(const MStringView text)noexcept{
        u32 unused = 0u;
        if(TryGetRhiVertexFormatByteSize(text, unused))
            return true;
        return text == "RGB8_UNORM"
            || text == "BGRA4_UNORM"
            || text == "B5G6R5_UNORM"
            || text == "B5G5R5A1_UNORM"
            || text == "BGRX8_UNORM"
            || text == "SRGBA8_UNORM"
            || text == "SBGRA8_UNORM"
            || text == "SBGRX8_UNORM";
    }

    [[nodiscard]] static constexpr b8 IsValidRhiDepthFormat(const MStringView text)noexcept{
        return text == "UNKNOWN"
            || text == "D16"
            || text == "D24S8"
            || text == "D32"
            || text == "D32S8";
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

