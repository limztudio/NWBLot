// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../../sema/type_utils.h"
#include "codegen_symbols.h"
#include "simd_expression_analysis.h"
#include "simd_constant_analysis.h"
#include "simd_lane_zero_analysis.h"
#include "simd_vector_source_analysis.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct StorageVectorSimdInfo{
    MStringView canonicalRegType;
    MStringView loadFn;
    MStringView storeFn;
    const BuiltinUnalignedVectorInfo* smallIntStorage = nullptr;
    u32 lanes = 4u;
    b8 isDouble = false;
    b8 isInt = false;
    b8 isSigned = false;
    b8 isMatrix = false;
};

[[nodiscard]] MStringView GetExprVectorOrMatrixType(const Expr& expr)noexcept;
[[nodiscard]] b8 TryGetStorageOrRegSimdInfo(MStringView typeName, StorageVectorSimdInfo& outInfo)noexcept;
[[nodiscard]] b8 IsRegisterPromotableSimdType(MStringView simdType)noexcept;
[[nodiscard]] b8 IsDoubleSimdType(MStringView simdType)noexcept;
[[nodiscard]] b8 IsIntSimdType(MStringView simdType)noexcept;
[[nodiscard]] b8 IsSignedIntSimdType(MStringView simdType)noexcept;
[[nodiscard]] MStringView IntSimdLaneType(MStringView simdType)noexcept;
[[nodiscard]] constexpr MStringView IntSimdRawWordType(const b8 isDouble)noexcept{
    return isDouble ? BuiltinTypeSemantics::UInt64ScalarTypeName() : BuiltinTypeSemantics::UInt32ScalarTypeName();
}
[[nodiscard]] MStringView SimdLaneCallSuffix(u32 lane)noexcept;
[[nodiscard]] MStringView SimdSplatIntrinsic(u32 lane, b8 isDouble)noexcept;
[[nodiscard]] MStringView SimdInPlaceLaneMaskConstant(u8 laneMask, b8 isDouble)noexcept;
[[nodiscard]] MStringView SimdInPlaceSignFlipMaskConstant(u8 negMask, b8 isDouble)noexcept;
[[nodiscard]] MStringView SimdComponentMaskConstant(u8 laneMask, b8 isDouble)noexcept;
void AppendIntSimdLaneExtract(MString& out, MStringView varName, u32 lane, b8 isDouble, MStringView laneType);
[[nodiscard]] MStringView SimdRegisterCppType(MStringView simdType)noexcept;
[[nodiscard]] MStringView SimdLoadFunctionCpp(MStringView simdType)noexcept;
[[nodiscard]] MStringView MapBuiltinMathFunction(MStringView name)noexcept;
[[nodiscard]] MStringView MapSimdRegisterCall(MStringView callee)noexcept;
[[nodiscard]] MStringView MapSimdScalarReductionSuffix(MStringView callee)noexcept;
[[nodiscard]] inline MStringView SimdScalarReductionSuffixForCall(const Expr& call)noexcept{
    if(call.lhs->text == "Cross" && SimdMathCallLanes(call) == 2u)
        return "Cross";
    return MapSimdScalarReductionSuffix(call.lhs->text);
}
[[nodiscard]] b8 IsSimdScalarReductionFunction(MStringView callee)noexcept;
[[nodiscard]] b8 IsSimdZeroPreservingCall(MStringView callee)noexcept;
[[nodiscard]] MStringView MapSimdUnaryFloatIntrinsic(MStringView callee, b8 isDouble)noexcept;
void AppendSimdLaneCountIntrinsicPrefix(MString& out, b8 isDouble, u32 effLanes, MStringView suffix);
[[nodiscard]] TokenType::Enum MapSimdAssignToBinaryOp(TokenType::Enum op)noexcept;
[[nodiscard]] MStringView SimdBinaryScalarOpSymbol(TokenType::Enum binaryOp)noexcept;
[[nodiscard]] b8 IsSimdIntLaneFallbackBinaryOp(TokenType::Enum binaryOp)noexcept;
[[nodiscard]] MStringView MapSimdBitwiseBinaryIntrinsic(TokenType::Enum binaryOp, b8 isDouble)noexcept;
[[nodiscard]] constexpr b8 IsSingleSwizzleLane(const MStringView text, u32& outLane)noexcept{
    return text.size() == 1u && TryMapSwizzleCharToLane(text[0], outLane);
}
[[nodiscard]] constexpr u32 MapSwizzleCharToLane(const char c)noexcept{
    u32 lane = 3u;
    return TryMapSwizzleCharToLane(c, lane) ? lane : 3u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

