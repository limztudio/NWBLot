// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../../ast/ast_common.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace SlangBuiltinCallKind{
    enum Enum : u8{
        Unsupported = 0u,
        DirectRename,
        LaneScalar,
        IsFinite,
        IsNaN,
        IsInf,
        Cross,
        LaneVectorPass,
        Mul,
        MatrixInverse,
        MatrixDeterminantVec,
        DivideUp,
        AlignUp,
        MatrixIdentity,
        FloorLog2,
        LowestSetBit,
        CountTrailingZeros,
        CountSetBits,
    };
};

struct SlangBuiltinCallInfo{
    SlangBuiltinCallKind::Enum kind = SlangBuiltinCallKind::Unsupported;
    MStringView slangName;
};

struct SlangTypeMappingEntry{
    MStringView adhdName;
    MStringView slangName;
};

struct SlangScalarLimitEntry{
    MStringView scalarName;
    MStringView minLiteral;
    MStringView maxLiteral;
};

struct SlangBuiltinCallEntry{
    MStringView adhdName;
    SlangBuiltinCallKind::Enum kind;
    MStringView slangName;
};

class SlangSemantics final{
private:
    inline static constexpr SlangTypeMappingEntry s_ScalarMappings[] = {
        { "void", "void" },
        { "b8",   "bool" },
        { "i8",   "int8_t" },
        { "u8",   "uint8_t" },
        { "i16",  "int16_t" },
        { "u16",  "uint16_t" },
        { "i32",  "int" },
        { "u32",  "uint" },
        { "i64",  "int64_t" },
        { "u64",  "uint64_t" },
        { "f16",  "half" },
        { "f32",  "float" },
        { "f64",  "double" },
    };

    inline static constexpr SlangTypeMappingEntry s_VectorMappings[] = {
        { "VectorHalf",   "half4" },
        { "VectorSingle", "float4" },
        { "VectorDouble", "double4" },
        { "b8x2",         "bool2" },
        { "b8x3",         "bool3" },
        { "b8x4",         "bool4" },
        { "i8x2",         "vector<int8_t, 2>" },
        { "i8x3",         "vector<int8_t, 3>" },
        { "i8x4",         "vector<int8_t, 4>" },
        { "u8x2",         "vector<uint8_t, 2>" },
        { "u8x3",         "vector<uint8_t, 3>" },
        { "u8x4",         "vector<uint8_t, 4>" },
        { "i16x2",        "vector<int16_t, 2>" },
        { "i16x3",        "vector<int16_t, 3>" },
        { "i16x4",        "vector<int16_t, 4>" },
        { "u16x2",        "vector<uint16_t, 2>" },
        { "u16x3",        "vector<uint16_t, 3>" },
        { "u16x4",        "vector<uint16_t, 4>" },
        { "f16x2",        "half2" },
        { "f16x2u",       "half2" },
        { "f16x3",        "half3" },
        { "f16x4",        "half4" },
        { "f16x4u",       "half4" },
        { "f32x4",        "float4" },
        { "f32x4u",       "float4" },
        { "f32x3u",       "float3" },
        { "f32x2u",       "float2" },
        { "f32x3_i32",    "__AdhdF32x3I32" },
        { "f32x3_u32",    "__AdhdF32x3U32" },
        { "i32x4",        "int4" },
        { "i32x4u",       "int4" },
        { "i32x3u",       "int3" },
        { "i32x2u",       "int2" },
        { "u32x4",        "uint4" },
        { "u32x4u",       "uint4" },
        { "u32x3u",       "uint3" },
        { "u32x2u",       "uint2" },
        { "f64x2",        "double2" },
        { "f64x2u",       "double2" },
        { "f64x3",        "double3" },
        { "f64x3u",       "double3" },
        { "f64x4",        "double4" },
        { "f64x4u",       "double4" },
        { "f64x3_i64",    "__AdhdF64x3I64" },
        { "f64x3_u64",    "__AdhdF64x3U64" },
        { "i64x2u",       "int64_t2" },
        { "i64x3u",       "int64_t3" },
        { "i64x4",        "int64_t4" },
        { "i64x4u",       "int64_t4" },
        { "u64x2u",       "uint64_t2" },
        { "u64x3u",       "uint64_t3" },
        { "u64x4",        "uint64_t4" },
        { "u64x4u",       "uint64_t4" },
    };

    inline static constexpr SlangTypeMappingEntry s_MatrixMappings[] = {
        { "MatrixSingle", "float4x4" },
        { "MatrixDouble", "double4x4" },
        { "f32x4x4",      "float4x4" },
        { "f32x4x4u",     "float4x4" },
        { "f32x3x4",      "float3x4" },
        { "f32x3x4u",     "float3x4" },
        { "f32x3x3u",     "float3x3" },
        { "f64x4x4",      "double4x4" },
        { "f64x4x4u",     "double4x4" },
        { "f64x3x4",      "double3x4" },
        { "f64x3x4u",     "double3x4" },
        { "f64x3x3",      "double3x3" },
        { "f64x3x3u",     "double3x3" },
    };

    inline static constexpr SlangScalarLimitEntry s_ScalarLimitEntries[] = {
        { "i8",  "(-128)",                         "127" },
        { "u8",  "0u",                             "255u" },
        { "i16", "(-32768)",                       "32767" },
        { "u16", "0u",                             "65535u" },
        { "i32", "(-2147483647 - 1)",              "2147483647" },
        { "u32", "0u",                             "0xffffffffu" },
        { "i64", "(-9223372036854775807LL - 1LL)", "9223372036854775807LL" },
        { "u64", "0ULL",                           "0xffffffffffffffffULL" },
        { "f16", "(-65504.0h)",                    "65504.0h" },
        { "f32", "(-3.402823466e+38f)",            "3.402823466e+38f" },
        { "f64", "(-1.7976931348623157e+308)",     "1.7976931348623157e+308" },
    };

    inline static constexpr SlangBuiltinCallEntry s_BuiltinCallEntries[] = {
        { "Min",            SlangBuiltinCallKind::DirectRename,   "min" },
        { "Max",            SlangBuiltinCallKind::DirectRename,   "max" },
        { "Abs",            SlangBuiltinCallKind::DirectRename,   "abs" },
        { "Clamp",          SlangBuiltinCallKind::DirectRename,   "clamp" },
        { "Saturate",       SlangBuiltinCallKind::DirectRename,   "saturate" },
        { "Floor",          SlangBuiltinCallKind::DirectRename,   "floor" },
        { "Ceil",           SlangBuiltinCallKind::DirectRename,   "ceil" },
        { "Round",          SlangBuiltinCallKind::DirectRename,   "rint" },
        { "Truncate",       SlangBuiltinCallKind::DirectRename,   "trunc" },
        { "Sqrt",           SlangBuiltinCallKind::DirectRename,   "sqrt" },
        { "Rsqrt",          SlangBuiltinCallKind::DirectRename,   "rsqrt" },
        { "Lerp",           SlangBuiltinCallKind::DirectRename,   "lerp" },
        { "Dot",            SlangBuiltinCallKind::LaneScalar,     "dot" },
        { "Cross",          SlangBuiltinCallKind::Cross,          "cross" },
        { "Length",         SlangBuiltinCallKind::LaneScalar,     "length" },
        { "LengthSq",       SlangBuiltinCallKind::LaneScalar,     "__adhd_length_sq" },
        { "Normalize",      SlangBuiltinCallKind::LaneVectorPass, "__adhd_normalize" },
        { "Mul",            SlangBuiltinCallKind::Mul,            "mul" },
        { "Transpose",      SlangBuiltinCallKind::DirectRename,   "transpose" },
        { "Inverse",        SlangBuiltinCallKind::MatrixInverse,  "" },
        { "Sin",            SlangBuiltinCallKind::DirectRename,   "sin" },
        { "Cos",            SlangBuiltinCallKind::DirectRename,   "cos" },
        { "Tan",            SlangBuiltinCallKind::DirectRename,   "tan" },
        { "ASin",           SlangBuiltinCallKind::DirectRename,   "asin" },
        { "ACos",           SlangBuiltinCallKind::DirectRename,   "acos" },
        { "ATan",           SlangBuiltinCallKind::DirectRename,   "atan" },
        { "ATan2",          SlangBuiltinCallKind::DirectRename,   "atan2" },
        { "TanH",           SlangBuiltinCallKind::DirectRename,   "tanh" },
        { "Exp",            SlangBuiltinCallKind::DirectRename,   "exp" },
        { "Exp2",           SlangBuiltinCallKind::DirectRename,   "exp2" },
        { "Log",            SlangBuiltinCallKind::DirectRename,   "log" },
        { "Log2",           SlangBuiltinCallKind::DirectRename,   "log2" },
        { "Pow",            SlangBuiltinCallKind::DirectRename,   "pow" },
        { "FMod",           SlangBuiltinCallKind::DirectRename,   "fmod" },
        { "IsFinite",       SlangBuiltinCallKind::IsFinite,       "" },
        { "IsNaN",          SlangBuiltinCallKind::IsNaN,          "" },
        { "IsInf",          SlangBuiltinCallKind::IsInf,          "" },
        { "DivideUp",       SlangBuiltinCallKind::DivideUp,       "" },
        { "AlignUp",        SlangBuiltinCallKind::AlignUp,        "" },
        { "Rcp",            SlangBuiltinCallKind::DirectRename,   "rcp" },
        { "Frac",           SlangBuiltinCallKind::DirectRename,   "frac" },
        { "Step",           SlangBuiltinCallKind::DirectRename,   "step" },
        { "SmoothStep",     SlangBuiltinCallKind::DirectRename,   "smoothstep" },
        { "Sign",           SlangBuiltinCallKind::DirectRename,   "sign" },
        { "Fma",            SlangBuiltinCallKind::DirectRename,   "fma" },
        { "Mad",            SlangBuiltinCallKind::DirectRename,   "mad" },
        { "SinCos",         SlangBuiltinCallKind::DirectRename,   "sincos" },
        { "Radians",        SlangBuiltinCallKind::DirectRename,   "radians" },
        { "Degrees",        SlangBuiltinCallKind::DirectRename,   "degrees" },
        { "ReverseBits",    SlangBuiltinCallKind::DirectRename,   "reversebits" },
        { "F16ToF32",       SlangBuiltinCallKind::DirectRename,   "f16tof32" },
        { "F32ToF16",       SlangBuiltinCallKind::DirectRename,   "f32tof16" },
        { "Select",         SlangBuiltinCallKind::DirectRename,   "select" },
        { "All",            SlangBuiltinCallKind::DirectRename,   "all" },
        { "Any",            SlangBuiltinCallKind::DirectRename,   "any" },
        { "Determinant",    SlangBuiltinCallKind::DirectRename,   "determinant" },
        { "Reflect",        SlangBuiltinCallKind::LaneVectorPass, "reflect" },
        { "Refract",        SlangBuiltinCallKind::LaneVectorPass, "refract" },
        { "LdExp",          SlangBuiltinCallKind::DirectRename,   "ldexp" },
        { "AsUInt",         SlangBuiltinCallKind::DirectRename,   "asuint" },
        { "AsInt",          SlangBuiltinCallKind::DirectRename,   "asint" },
        { "AsFloat",        SlangBuiltinCallKind::DirectRename,   "asfloat" },
        { "FloorLog2",          SlangBuiltinCallKind::FloorLog2,            "firstbithigh" },
        { "LowestSetBit",       SlangBuiltinCallKind::LowestSetBit,         "" },
        { "CountTrailingZeros", SlangBuiltinCallKind::CountTrailingZeros,   "" },
        { "CountSetBits",       SlangBuiltinCallKind::CountSetBits,         "" },
        { "ModF",               SlangBuiltinCallKind::DirectRename,   "modf" },
        { "MatrixDeterminant",       SlangBuiltinCallKind::MatrixDeterminantVec, "determinant" },
        { "MatrixDoubleDeterminant", SlangBuiltinCallKind::MatrixDeterminantVec, "determinant" },
        { "MatrixIdentity",          SlangBuiltinCallKind::MatrixIdentity,       "" },
    };

    template<usize N>
    [[nodiscard]] static constexpr MStringView LookupTypeTable(const SlangTypeMappingEntry (&table)[N], const MStringView name)noexcept{
        for(const SlangTypeMappingEntry& entry : table){
            if(entry.adhdName == name)
                return entry.slangName;
        }
        return {};
    }


public:
    [[nodiscard]] static constexpr MStringView MapScalarType(const MStringView adhdName)noexcept{
        return LookupTypeTable(s_ScalarMappings, adhdName);
    }

    [[nodiscard]] static constexpr MStringView MapVectorType(const MStringView adhdName)noexcept{
        return LookupTypeTable(s_VectorMappings, adhdName);
    }

    [[nodiscard]] static constexpr MStringView MapMatrixType(const MStringView adhdName)noexcept{
        return LookupTypeTable(s_MatrixMappings, adhdName);
    }

    [[nodiscard]] static constexpr MStringView MapBuiltinValueType(const MStringView adhdName)noexcept{
        if(const MStringView s = MapScalarType(adhdName); !s.empty())
            return s;
        if(const MStringView v = MapVectorType(adhdName); !v.empty())
            return v;
        return MapMatrixType(adhdName);
    }

    [[nodiscard]] static constexpr MStringView MapScalarLimitLiteral(const MStringView scalarTypeName, const MStringView memberName)noexcept{
        for(const SlangScalarLimitEntry& entry : s_ScalarLimitEntries){
            if(entry.scalarName == scalarTypeName){
                if(memberName == "min")
                    return entry.minLiteral;
                if(memberName == "max")
                    return entry.maxLiteral;
                return {};
            }
        }
        return {};
    }

    [[nodiscard]] static constexpr SlangBuiltinCallInfo LookupBuiltinCall(const MStringView adhdName)noexcept{
        for(const SlangBuiltinCallEntry& entry : s_BuiltinCallEntries){
            if(entry.adhdName == adhdName)
                return SlangBuiltinCallInfo{ entry.kind, entry.slangName };
        }
        return SlangBuiltinCallInfo{};
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

