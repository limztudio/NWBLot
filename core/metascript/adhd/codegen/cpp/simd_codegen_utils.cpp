// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "simd_codegen_utils.h"
#include "simd_builtin_tables.h"

#include "../../ast/operator_semantics.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] MStringView GetExprVectorOrMatrixType(const Expr& expr)noexcept{
    return !expr.resolvedSimdType.empty() ? expr.resolvedSimdType : expr.resolvedUnalignedType;
}

[[nodiscard]] b8 TryGetStorageOrRegSimdInfo(const MStringView typeName, StorageVectorSimdInfo& outInfo)noexcept{
    outInfo = {};
    if(typeName.empty())
        return false;
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(typeName)){
        if(vecInfo->isMixed)
            return false;
        outInfo.lanes = vecInfo->lanes;
        if(typeName == "VectorHalf"){
            outInfo.canonicalRegType = typeName;
            return true;
        }
        outInfo.isDouble = vecInfo->isDoubleReg;
        outInfo.isInt = vecInfo->isIntReg;
        outInfo.isSigned = vecInfo->isSignedInt;
        outInfo.loadFn = vecInfo->loadCppFunc;
        outInfo.storeFn = vecInfo->storeCppFunc;
        outInfo.canonicalRegType = outInfo.isInt
            ? FindIntSimdStorageVectorTypeName(outInfo.isDouble, outInfo.isSigned)
            : FindFloatSimdRegisterTypeName(outInfo.isDouble);
        return !outInfo.canonicalRegType.empty();
    }
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(typeName)){
        if(unalignedInfo->laneScalarType == BuiltinTypeSemantics::BoolScalarTypeName())
            return false;
        if(unalignedInfo->isHalfFloat){
            outInfo.lanes = unalignedInfo->lanes;
            outInfo.isDouble = false;
            outInfo.isInt = false;
            outInfo.isSigned = false;
            outInfo.loadFn = CodegenSymbols::s_SimdLoadHalf;
            outInfo.storeFn = CodegenSymbols::s_SimdStoreHalf;
            outInfo.canonicalRegType = FindFloatSimdRegisterTypeName(false);
            return !outInfo.canonicalRegType.empty();
        }
        const BuiltinScalarTypeInfo* laneInfo = BuiltinTypeSemantics::FindBuiltinScalarType(unalignedInfo->laneScalarType);
        if(!laneInfo)
            return false;
        if(laneInfo->byteSize < 4u){
            if(!laneInfo->isInteger)
                return false;
            outInfo.smallIntStorage = unalignedInfo;
        }
        outInfo.lanes = unalignedInfo->lanes;
        outInfo.isDouble = (laneInfo->byteSize == 8u);
        outInfo.isInt = laneInfo->isInteger;
        outInfo.isSigned = laneInfo->isSigned;
        if(!outInfo.smallIntStorage){
            outInfo.loadFn = CodegenSymbols::SimdLoadFunc(outInfo.isDouble, outInfo.isInt);
            outInfo.storeFn = CodegenSymbols::SimdStoreFunc(outInfo.isDouble, outInfo.isInt);
        }
        outInfo.canonicalRegType = outInfo.isInt
            ? FindIntSimdStorageVectorTypeName(outInfo.isDouble, outInfo.isSigned)
            : FindFloatSimdRegisterTypeName(outInfo.isDouble);
        return !outInfo.canonicalRegType.empty();
    }
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(typeName)){
        outInfo.lanes = matInfo->elemCount;
        outInfo.isDouble = matInfo->isDoubleReg;
        outInfo.isMatrix = true;
        outInfo.loadFn = matInfo->loadCppFunc;
        outInfo.storeFn = matInfo->storeCppFunc;
        outInfo.canonicalRegType = outInfo.isDouble ? MStringView("MatrixDouble") : MStringView("MatrixSingle");
        return true;
    }
    return false;
}

[[nodiscard]] b8 IsRegisterPromotableSimdType(const MStringView simdType)noexcept{
    return SymbolTable::IsSimdRegisterType(simdType);
}

[[nodiscard]] b8 IsDoubleSimdType(const MStringView simdType)noexcept{
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(simdType))
        return vecInfo->isDoubleReg && (vecInfo->isFloatReg || vecInfo->isIntReg);
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(simdType))
        return matInfo->isDoubleReg;
    return false;
}

[[nodiscard]] b8 IsIntSimdType(const MStringView simdType)noexcept{
    const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(simdType);
    return vecInfo && vecInfo->isIntReg;
}

[[nodiscard]] b8 IsSignedIntSimdType(const MStringView simdType)noexcept{
    const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(simdType);
    return vecInfo && vecInfo->isIntReg && vecInfo->isSignedInt;
}

[[nodiscard]] MStringView IntSimdLaneType(const MStringView simdType)noexcept{
    const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(simdType);
    if(vecInfo && vecInfo->isIntReg)
        return vecInfo->xyzScalarType;
    return BuiltinTypeSemantics::UInt64ScalarTypeName();
}

[[nodiscard]] MStringView SimdLaneCallSuffix(const u32 lane)noexcept{
    return s_SwizzleComponents[lane < 4u ? lane : 3u].cppLaneCallSuffix;
}

[[nodiscard]] MStringView SimdSplatIntrinsic(const u32 lane, const b8 isDouble)noexcept{
    const u32 idx = lane < 4u ? lane : 3u;
    return isDouble
        ? CodegenSymbols::s_DoubleSplatIntrinsics[idx]
        : CodegenSymbols::s_SingleSplatIntrinsics[idx];
}

[[nodiscard]] MStringView SimdInPlaceLaneMaskConstant(const u8 laneMask, const b8 isDouble)noexcept{
    return CodegenSymbols::LookupMaskSymbol(CodegenSymbols::s_InPlaceLaneMasks, laneMask, isDouble);
}

[[nodiscard]] MStringView SimdInPlaceSignFlipMaskConstant(const u8 negMask, const b8 isDouble)noexcept{
    return CodegenSymbols::LookupMaskSymbol(CodegenSymbols::s_SignFlipMasks, negMask, isDouble);
}

[[nodiscard]] MStringView SimdComponentMaskConstant(const u8 laneMask, const b8 isDouble)noexcept{
    return CodegenSymbols::LookupMaskSymbol(CodegenSymbols::s_ComponentMasks, laneMask, isDouble);
}

void AppendIntSimdLaneExtract(MString& out, const MStringView varName, const u32 lane, const b8 isDouble, const MStringView laneType){
    const MStringView laneSuffix = SimdLaneCallSuffix(lane);
    const MStringView getIntPrefix = isDouble ? CodegenSymbols::s_SimdGetIntDoublePrefix : CodegenSymbols::s_SimdGetIntSinglePrefix;
    out.append("static_cast<");
    out.append(laneType.data(), laneType.size());
    out.append(">(");
    out.append(getIntPrefix.data(), getIntPrefix.size());
    out.append(laneSuffix.data(), laneSuffix.size());
    out.append(varName.data(), varName.size());
    out.append("))");
}

[[nodiscard]] MStringView SimdRegisterCppType(const MStringView simdType)noexcept{
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(simdType); vecInfo && !vecInfo->regCppType.empty())
        return vecInfo->regCppType;
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(simdType))
        return matInfo->regCppType;
    return BuiltinTypeSemantics::SpecialTypeCppName(SpecialBuiltinTypeKind::VectorSingle);
}

[[nodiscard]] MStringView SimdLoadFunctionCpp(const MStringView simdType)noexcept{
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(simdType); vecInfo && !vecInfo->loadCppFunc.empty())
        return vecInfo->loadCppFunc;
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(simdType))
        return matInfo->loadCppFunc;
    return CodegenSymbols::s_SimdLoadFloat;
}

[[nodiscard]] MStringView MapBuiltinMathFunction(const MStringView name)noexcept{
    const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(name);
    return fnInfo ? fnInfo->cppExportName : MStringView{};
}

[[nodiscard]] MStringView MapSimdRegisterCall(const MStringView callee)noexcept{
    return ContainsSortedStringView(s_SimdRegisterCallNames, callee) ? MapBuiltinMathFunction(callee) : MStringView{};
}

[[nodiscard]] MStringView MapSimdScalarReductionSuffix(const MStringView callee)noexcept{
    return FindBuiltinNumericInfo(callee).kind == SlangBuiltinCallKind::LaneScalar ? callee : MStringView{};
}

[[nodiscard]] b8 IsSimdScalarReductionFunction(const MStringView callee)noexcept{
    return !MapSimdScalarReductionSuffix(callee).empty();
}

[[nodiscard]] b8 IsSimdZeroPreservingCall(const MStringView callee)noexcept{
    return ContainsSortedStringView(s_SimdZeroPreservingCalls, callee);
}

[[nodiscard]] MStringView MapSimdUnaryFloatIntrinsic(const MStringView callee, const b8 isDouble)noexcept{
    const BuiltinNumericInfo& entry = FindBuiltinNumericInfo(callee);
    return isDouble ? entry.doubleIntrinsicPrefix : entry.floatIntrinsicPrefix;
}

void AppendSimdLaneCountIntrinsicPrefix(MString& out, const b8 isDouble, const u32 effLanes, const MStringView suffix){
    const MStringView prefix = CodegenSymbols::SimdPrefix(isDouble);
    out.append(prefix.data(), prefix.size());
    out.push_back(effLanes == 2u ? '2' : (effLanes == 3u ? '3' : '4'));
    out.append(suffix.data(), suffix.size());
    out.push_back('(');
}

[[nodiscard]] TokenType::Enum MapSimdAssignToBinaryOp(const TokenType::Enum op)noexcept{
    const SimdBinaryOpInfo* info = OperatorSemantics::FindSimdBinaryOpByAssign(op);
    return info ? info->binaryToken : op;
}

[[nodiscard]] MStringView SimdBinaryScalarOpSymbol(const TokenType::Enum binaryOp)noexcept{
    const SimdBinaryOpInfo* info = OperatorSemantics::FindSimdBinaryOp(binaryOp);
    return info ? info->paddedBinarySymbol : MStringView{};
}

[[nodiscard]] b8 IsSimdIntLaneFallbackBinaryOp(const TokenType::Enum binaryOp)noexcept{
    const SimdBinaryOpInfo* info = OperatorSemantics::FindSimdBinaryOp(binaryOp);
    return info && info->isIntLaneFallback;
}

[[nodiscard]] MStringView MapSimdBitwiseBinaryIntrinsic(const TokenType::Enum binaryOp, const b8 isDouble)noexcept{
    const SimdBinaryOpInfo* info = OperatorSemantics::FindSimdBinaryOp(binaryOp);
    if(!info)
        return {};
    return isDouble ? info->bitwiseIntrinsicDouble : info->bitwiseIntrinsicSingle;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

