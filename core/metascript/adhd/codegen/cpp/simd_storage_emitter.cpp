// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "simd_storage_emitter.h"
#include "simd_constructor_emitter.h"
#include "simd_emission_fragments.h"
#include "simd_optimization_analysis.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SimdStorageEmitter::tryEmit(MString& out, const MStringView storageTypeName, const Span<const Expr* const> arguments, const MStringView dstExprText)const{
    if(arguments.empty() || (arguments.size() == 1u && arguments[0] && GetExprVectorOrMatrixType(*arguments[0]) == storageTypeName))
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
        const auto storeMixed = [&](const Expr& coordinates, const Expr& w){
            out.append(isDouble ? "::StoreDoubleInt(" : "::StoreFloatInt(");
            const Expr* arg = &coordinates;
            SimdConstructorEmitter(m_emitter, out, FindFloatSimdRegisterTypeName(isDouble), Span<const Expr* const>(&arg, 1u)).emit();
            out.append(", static_cast<").append(simdVecInfo->wScalarType).append(">(");
            m_emitter.emitExpr(out, w);
            out.append("), ").append(dstExprText).push_back(')');
        };
        if(arguments.size() == 2u && arguments[0] && arguments[1]){
            storeMixed(*arguments[0], *arguments[1]);
            return true;
        }
        if(arguments.size() == 4u && arguments[0] && arguments[1] && arguments[2] && arguments[3]){
            const Expr* srcSimdVec = nullptr;
            b8 matchesXyz = true;
            for(u32 i = 0u; i < 3u; ++i){
                const Expr* laneBase = nullptr;
                u32 laneIdx = 0u;
                if(!SimdExpressionAnalysis::TryMatchSingleLaneAccess(arguments[i], laneBase, laneIdx) || laneIdx != i || !laneBase || !SymbolTable::IsSimdRegisterVectorType(laneBase->resolvedSimdType)){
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
                storeMixed(*srcSimdVec, *arguments[3]);
                return true;
            }
        }
        return false;
    }

    StorageVectorSimdInfo dstInfo{};
    if(!TryGetStorageOrRegSimdInfo(storageTypeName, dstInfo) || dstInfo.isMatrix)
        return false;
    const u32 lanes = dstInfo.lanes;
    const b8 isDouble = dstInfo.isDouble;
    const b8 isIntLane = dstInfo.isInt;
    const MStringView storeFn = dstInfo.storeFn;
    if(dstInfo.smallIntStorage){
        if(!arguments[0] || GetExprVectorOrMatrixType(*arguments[0]).empty())
            return false;
        out.append(dstExprText).append(" = ([](const ::SIMDVectorSingle __adhd_v)noexcept{ return ");
        out.append(dstInfo.smallIntStorage->cppExportName).push_back('(');
        for(u32 i = 0u; i < lanes; ++i){
            if(i)
                out.append(", ");
            AppendIntSimdLaneExtract(out, "__adhd_v", i, false, dstInfo.smallIntStorage->laneScalarType);
        }
        out.append("); }(");
        SimdConstructorEmitter(m_emitter, out, dstInfo.canonicalRegType, arguments).emit();
        out.append("))");
        return true;
    }
    if(storeFn.empty())
        return false;

    const auto emitStoreVecWithReplacementW = [&](const Expr& baseVec, const u32 baseZeroedAbove, const Expr& wArg){
        const MStringView baseSimdType = SymbolTable::IsSimdRegisterVectorType(baseVec.resolvedSimdType)
            ? baseVec.resolvedSimdType
            : FindFloatSimdRegisterTypeName(isDouble);
        out.append(storeFn.data(), storeFn.size());
        out.push_back('(');
        SimdEmissionFragments::EmitSimdVecWithReplacedWLane(m_emitter, baseSimdType, baseVec, {}, baseZeroedAbove, wArg, out);
        out.append(", ");
        out.append(dstExprText.data(), dstExprText.size());
        out.push_back(')');
    };

    if(!isIntLane && arguments.size() == 1u && arguments[0] && SymbolTable::IsSimdRegisterVectorType(arguments[0]->resolvedSimdType) && IsDoubleSimdType(arguments[0]->resolvedSimdType) == isDouble){
        out.append(storeFn.data(), storeFn.size());
        out.push_back('(');
        m_emitter.emitSimdRegExpr(out, *arguments[0], arguments[0]->resolvedSimdType);
        out.append(", ");
        out.append(dstExprText.data(), dstExprText.size());
        out.push_back(')');
        return true;
    }
    if(!isIntLane && lanes == 4u && arguments.size() == 2u && arguments[0] && arguments[1] && GetExprVectorOrMatrixType(*arguments[1]).empty()){
        if(SymbolTable::IsSimdRegisterVectorType(arguments[0]->resolvedSimdType) && IsDoubleSimdType(arguments[0]->resolvedSimdType) == isDouble){
            emitStoreVecWithReplacementW(*arguments[0], 4u, *arguments[1]);
            return true;
        }
        MStringView srcRegType;
        MStringView srcLoadFn;
        u32 srcZeroedAbove = 4u;
        if(SimdVectorSourceAnalysis::TryGetFloatVectorSourceInfo(*arguments[0], isDouble, srcRegType, srcLoadFn, srcZeroedAbove) && srcZeroedAbove >= 3u){
            emitStoreVecWithReplacementW(*arguments[0], srcZeroedAbove, *arguments[1]);
            return true;
        }
    }
    if(!isIntLane && arguments.size() == lanes && lanes >= 2u && lanes <= 4u){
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
            else if(lanes == 4u){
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
    for(const Expr* arg : arguments){
        if(arg && !GetExprVectorOrMatrixType(*arg).empty()){
            out.append(storeFn).push_back('(');
            SimdConstructorEmitter(m_emitter, out, dstInfo.canonicalRegType, arguments).emit();
            out.append(", ").append(dstExprText).push_back(')');
            return true;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

