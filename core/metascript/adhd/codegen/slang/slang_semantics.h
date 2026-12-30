// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../../ast/ast_common.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangTypeMappingEntry{
    MStringView adhdName;
    MStringView slangName;
};

struct SlangScalarLimitEntry{
    MStringView scalarName;
    MStringView minLiteral;
    MStringView maxLiteral;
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


private:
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
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

