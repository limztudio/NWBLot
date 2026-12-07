// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/builtin_type_semantics.h>

#include "simd_storage_emitter.h"
#include "simd_constructor_emitter.h"
#include "simd_emission_fragments.h"
#include "simd_optimization_analysis.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SimdStorageEmitter::tryEmit(MString& out, const MStringView storageTypeName, const Span<const Expr* const> arguments, const MStringView dstExprText)const{
    if(arguments.empty())
        return false;

    if(SymbolTable::IsSimdStorageMatrixType(storageTypeName)){
        if(arguments.size() == 1u && arguments[0]){
            const MStringView argMatType = GetExprVectorOrMatrixType(*arguments[0]);
            if(SymbolTable::IsSimdMatrixType(argMatType)){
                const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(storageTypeName);
                const BuiltinSimdMatrixInfo* srcMatInfo = FindBuiltinSimdMatrixType(argMatType);
                if(matInfo && srcMatInfo && srcMatInfo->isDoubleReg == matInfo->isDoubleReg && SymbolTable::IsSimdRegisterMatrixType(argMatType)){
                    const MStringView regMatType = matInfo->isDoubleReg ? MStringView("MatrixDouble") : MStringView("MatrixSingle");
                    out.append(matInfo->storeCppFunc.data(), matInfo->storeCppFunc.size());
                    out.push_back('(');
                    m_emitter.emitSimdRegExpr(out, *arguments[0], regMatType);
                    out.append(", ");
                    out.append(dstExprText.data(), dstExprText.size());
                    out.push_back(')');
                    return true;
                }
            }
        }
        return false;
    }

    const BuiltinSimdVectorInfo* simdVecInfo = FindBuiltinSimdVectorType(storageTypeName);
    if(simdVecInfo && simdVecInfo->isMixed){
        const b8 isDouble = simdVecInfo->isDoubleReg;
        if(arguments.size() == 2u && arguments[0] && arguments[1] && SymbolTable::IsSimdRegisterVectorType(arguments[0]->resolvedSimdType) && IsDoubleSimdType(arguments[0]->resolvedSimdType) == isDouble){
            out.append(isDouble ? "::StoreDoubleInt(" : "::StoreFloatInt(");
            m_emitter.emitSimdRegExpr(out, *arguments[0], arguments[0]->resolvedSimdType);
            out.append(", ");
            m_emitter.emitExpr(out, *arguments[1]);
            out.append(", ");
            out.append(dstExprText.data(), dstExprText.size());
            out.push_back(')');
            return true;
        }
        if(arguments.size() == 4u && arguments[0] && arguments[1] && arguments[2] && arguments[3]){
            const Expr* srcSimdVec = nullptr;
            b8 matchesXyz = true;
            for(u32 i = 0u; i < 3u; ++i){
                const Expr* laneBase = nullptr;
                u32 laneIdx = 0u;
                if(!SimdExpressionAnalysis::TryMatchSingleLaneAccess(arguments[i], laneBase, laneIdx) || laneIdx != i || !laneBase || !SymbolTable::IsSimdRegisterVectorType(laneBase->resolvedSimdType) || IsDoubleSimdType(laneBase->resolvedSimdType) != isDouble){
                    matchesXyz = false;
                    break;
                }
                if(!srcSimdVec)
                    srcSimdVec = laneBase;
                else if(!SimdExpressionAnalysis::AreSamePureSimdExpr(*srcSimdVec, *laneBase)){
                    matchesXyz = false;
                    break;
                }
            }
            if(matchesXyz && srcSimdVec){
                out.append(isDouble ? "::StoreDoubleInt(" : "::StoreFloatInt(");
                m_emitter.emitSimdRegExpr(out, *srcSimdVec, srcSimdVec->resolvedSimdType);
                out.append(", ");
                m_emitter.emitExpr(out, *arguments[3]);
                out.append(", ");
                out.append(dstExprText.data(), dstExprText.size());
                out.push_back(')');
                return true;
            }
        }
        return false;
    }

    u32 lanes = 0u;
    b8 isDouble = false;
    b8 isIntLane = false;
    MStringView storeFn;
    if(simdVecInfo && !SymbolTable::IsSimdRegisterVectorType(storageTypeName)){
        lanes = simdVecInfo->lanes;
        isDouble = simdVecInfo->isDoubleReg;
        isIntLane = simdVecInfo->isIntReg;
        storeFn = simdVecInfo->storeCppFunc;
    }
    else if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(storageTypeName); unalignedInfo){
        lanes = unalignedInfo->lanes;
        if(unalignedInfo->isHalfFloat){
            isDouble = false;
            isIntLane = false;
            storeFn = CodegenSymbols::s_SimdStoreHalf;
        }
        else{
            const BuiltinScalarTypeInfo* laneInfo = BuiltinTypeSemantics::FindBuiltinScalarType(unalignedInfo->laneScalarType);
            if(laneInfo && (laneInfo->byteSize == 4u || laneInfo->byteSize == 8u)){
                isDouble = laneInfo->byteSize == 8u;
                isIntLane = laneInfo->isInteger;
                storeFn = CodegenSymbols::SimdStoreFunc(isDouble, isIntLane);
            }
        }
    }
    if(storeFn.empty())
        return false;

    const auto emitStoreVecWithReplacementW = [&](const Expr& baseVec, const u32 baseZeroedAbove, const Expr& wArg){
        const MStringView baseSimdType = SymbolTable::IsSimdRegisterVectorType(baseVec.resolvedSimdType)
            ? baseVec.resolvedSimdType
            : (isIntLane ? FindIntSimdStorageVectorTypeName(isDouble, true) : FindFloatSimdRegisterTypeName(isDouble));
        out.append(storeFn.data(), storeFn.size());
        out.push_back('(');
        SimdEmissionFragments::EmitSimdVecWithReplacedWLane(m_emitter, out, baseSimdType, baseVec, {}, baseZeroedAbove, wArg);
        out.append(", ");
        out.append(dstExprText.data(), dstExprText.size());
        out.push_back(')');
    };

    if(arguments.size() == 1u && arguments[0] && SymbolTable::IsSimdRegisterVectorType(arguments[0]->resolvedSimdType) && IsDoubleSimdType(arguments[0]->resolvedSimdType) == isDouble){
        out.append(storeFn.data(), storeFn.size());
        out.push_back('(');
        m_emitter.emitSimdRegExpr(out, *arguments[0], arguments[0]->resolvedSimdType);
        out.append(", ");
        out.append(dstExprText.data(), dstExprText.size());
        out.push_back(')');
        return true;
    }
    if(lanes == 4u && arguments.size() == 2u && arguments[0] && arguments[1] && GetExprVectorOrMatrixType(*arguments[1]).empty()){
        if(SymbolTable::IsSimdRegisterVectorType(arguments[0]->resolvedSimdType) && IsDoubleSimdType(arguments[0]->resolvedSimdType) == isDouble){
            emitStoreVecWithReplacementW(*arguments[0], 4u, *arguments[1]);
            return true;
        }
        if(!isIntLane){
            MStringView srcRegType;
            MStringView srcLoadFn;
            u32 srcZeroedAbove = 4u;
            if(SimdVectorSourceAnalysis::TryGetFloatVectorSourceInfo(*arguments[0], isDouble, srcRegType, srcLoadFn, srcZeroedAbove) && srcZeroedAbove >= 3u){
                emitStoreVecWithReplacementW(*arguments[0], srcZeroedAbove, *arguments[1]);
                return true;
            }
        }
    }
    if(arguments.size() == lanes && lanes >= 2u && lanes <= 4u){
        const Expr* srcSimdVec = nullptr;
        u32 srcZeroedAbove = 4u;
        b8 matchesPrefix = true;
        const u32 checkCount = (lanes == 4u) ? 3u : lanes;
        for(u32 i = 0u; i < checkCount; ++i){
            const Expr* laneBase = nullptr;
            u32 laneIdx = 0u;
            if(!SimdExpressionAnalysis::TryMatchSingleLaneAccess(arguments[i], laneBase, laneIdx) || laneIdx != i || !laneBase){
                matchesPrefix = false;
                break;
            }
            u32 candZeroedAbove = 4u;
            if(SymbolTable::IsSimdRegisterVectorType(laneBase->resolvedSimdType) && IsDoubleSimdType(laneBase->resolvedSimdType) == isDouble){
                candZeroedAbove = 4u;
            }
            else if(lanes == 4u && !isIntLane){
                MStringView candRegType;
                MStringView candLoadFn;
                if(!SimdVectorSourceAnalysis::TryGetFloatVectorSourceInfo(*laneBase, isDouble, candRegType, candLoadFn, candZeroedAbove) || candZeroedAbove < checkCount){
                    matchesPrefix = false;
                    break;
                }
            }
            else{
                matchesPrefix = false;
                break;
            }
            if(!srcSimdVec){
                srcSimdVec = laneBase;
                srcZeroedAbove = candZeroedAbove;
            }
            else if(!SimdExpressionAnalysis::AreSamePureSimdExpr(*srcSimdVec, *laneBase)){
                matchesPrefix = false;
                break;
            }
        }
        if(matchesPrefix && srcSimdVec){
            if(lanes < 4u){
                out.append(storeFn.data(), storeFn.size());
                out.push_back('(');
                m_emitter.emitSimdRegExpr(out, *srcSimdVec, srcSimdVec->resolvedSimdType);
                out.append(", ");
                out.append(dstExprText.data(), dstExprText.size());
                out.push_back(')');
                return true;
            }
            if(arguments[3] && GetExprVectorOrMatrixType(*arguments[3]).empty()){
                emitStoreVecWithReplacementW(*srcSimdVec, srcZeroedAbove, *arguments[3]);
                return true;
            }
        }
    }
    b8 hasAnyVectorArg = false;
    for(const Expr* arg : arguments){
        if(arg && !GetExprVectorOrMatrixType(*arg).empty()){
            hasAnyVectorArg = true;
            break;
        }
    }
    if(hasAnyVectorArg){
        StorageVectorSimdInfo dstInfo{};
        if(TryGetStorageOrRegSimdInfo(storageTypeName, dstInfo) && !dstInfo.isMatrix && !dstInfo.storeFn.empty()){
            out.append(dstInfo.storeFn.data(), dstInfo.storeFn.size());
            out.push_back('(');
            SimdConstructorEmitter(m_emitter, out, dstInfo.canonicalRegType, arguments).emit();
            out.append(", ");
            out.append(dstExprText.data(), dstExprText.size());
            out.push_back(')');
            return true;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

