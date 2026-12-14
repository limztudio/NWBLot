// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "simd_constructor_emitter.h"
#include "simd_emission_fragments.h"
#include "simd_optimization_analysis.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SimdConstructorEmitter::emit()const{
    const auto isHalfStorage = [](const Expr& expr)noexcept{
        const auto* storage = FindBuiltinUnalignedVectorType(expr.resolvedUnalignedType);
        return storage && storage->isHalfFloat;
    };
    const b8 narrow = m_simdType == "VectorHalf" && !m_arguments.empty() && !(m_arguments.size() == 1u
        && m_arguments[0] && (m_arguments[0]->resolvedSimdType == "VectorHalf"
            || m_arguments[0]->resolvedScalarType == "f16"
            || isHalfStorage(*m_arguments[0])));
    if(narrow)
        m_output.append("::Half4::FromFloatVec(");
    emitLanes();
    if(narrow)
        m_output.append(").toFloatVec()");
}

void SimdConstructorEmitter::emitLanes()const{
    MString& out = m_output;
    const MStringView simdType = m_simdType;
    const Span<const Expr* const> arguments = m_arguments;
    const b8 isDouble = IsDoubleSimdType(simdType);
    const b8 isInt = IsIntSimdType(simdType);

    if(SymbolTable::IsSimdMatrixType(simdType)){
        if(arguments.empty() || !arguments[0]){
            out.append(isDouble ? "::SIMDMatrixDouble{}" : "::SIMDMatrix{}");
            return;
        }
        if(SimdConstantAnalysis::IsIdentityMatrixCtorArgs(arguments, m_emitter.m_symbols)){
            out.append(isDouble ? "::MatrixDoubleIdentity()" : "::MatrixIdentity()");
            return;
        }
        if(arguments.size() == 1u && arguments[0] && !arguments[0]->resolvedSimdType.empty()){
            if(SymbolTable::IsSimdStorageMatrixType(arguments[0]->resolvedSimdType)){
                const BuiltinSimdMatrixInfo* srcMatInfo = FindBuiltinSimdMatrixType(arguments[0]->resolvedSimdType);
                const MStringView loadFn = srcMatInfo ? srcMatInfo->loadCppFunc : (isDouble ? MStringView("::LoadDouble") : MStringView("::LoadFloat"));
                out.append(loadFn.data(), loadFn.size());
                out.push_back('(');
                m_emitter.emitExpr(out, *arguments[0]);
                out.push_back(')');
                return;
            }
            m_emitter.emitSimdRegExpr(out, *arguments[0], simdType);
            return;
        }
        u32 rowVecLanes = 0u;
        if((arguments.size() == 3u || arguments.size() == 4u) && arguments[0] && (SymbolTable::IsSimdVectorType(arguments[0]->resolvedSimdType, rowVecLanes) || !arguments[0]->resolvedUnalignedType.empty())){
            const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(simdType);
            const MStringView rowSimdType = matInfo ? matInfo->rowVectorType : FindFloatSimdRegisterTypeName(isDouble);
            out.append(isDouble ? "::SIMDMatrixDouble{ .v = { " : "::SIMDMatrix{ .v = { ");
            for(usize i = 0u; i < arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    m_emitter.emitSimdRegExpr(out, *arguments[i], rowSimdType);
            }
            if(arguments.size() == 3u)
                out.append(isDouble ? ", ::s_DoubleSIMDIdentityR3" : ", ::s_SIMDIdentityR3");
            out.append(" } }");
            return;
        }
        if(arguments.size() == 9u || arguments.size() == 12u || arguments.size() == 16u){
            if(arguments.size() == 16u){
                b8 allZero = true;
                for(const Expr* arg : arguments){
                    if(!arg || !SimdExpressionAnalysis::IsZeroScalarLiteral(*arg, &m_emitter.m_symbols)){
                        allZero = false;
                        break;
                    }
                }
                if(allZero){
                    out.append(isDouble ? "::SIMDMatrixDouble{}" : "::SIMDMatrix{}");
                    return;
                }
            }
            const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(simdType);
            const MStringView rowSimdType = matInfo ? matInfo->rowVectorType : FindFloatSimdRegisterTypeName(isDouble);
            const usize cols = (arguments.size() == 9u) ? 3u : 4u;
            const usize rows = (arguments.size() == 16u) ? 4u : 3u;
            out.append(isDouble ? "::SIMDMatrixDouble{ .v = { " : "::SIMDMatrix{ .v = { ");
            for(usize r = 0u; r < rows; ++r){
                if(r > 0u)
                    out.append(", ");
                SimdConstructorEmitter(m_emitter, out, rowSimdType, Span<const Expr* const>(arguments.data() + (r * cols), cols)).emit();
            }
            if(rows == 3u)
                out.append(isDouble ? ", ::s_DoubleSIMDIdentityR3" : ", ::s_SIMDIdentityR3");
            out.append(" } }");
            return;
        }
        if(arguments.size() == 1u && arguments[0] && SimdExpressionAnalysis::IsZeroScalarLiteral(*arguments[0], &m_emitter.m_symbols)){
            out.append(isDouble ? "::SIMDMatrixDouble{}" : "::SIMDMatrix{}");
            return;
        }
        out.append("([](const auto __adhd_row)noexcept{ return ");
        out.append(isDouble ? "::SIMDMatrixDouble" : "::SIMDMatrix");
        out.append("{ .v = { __adhd_row, __adhd_row, __adhd_row, __adhd_row } }; }(");
        m_emitter.emitSimdRegExpr(out, *arguments[0], FindFloatSimdRegisterTypeName(isDouble));
        out.append("))");
        return;
    }

    b8 allZeroArgs = true;
    for(const Expr* arg : arguments){
        if(!arg || !SimdExpressionAnalysis::IsZeroScalarLiteral(*arg, &m_emitter.m_symbols)){
            allZeroArgs = false;
            break;
        }
    }
    if(arguments.empty() || allZeroArgs){
        if(isInt)
            out.append(isDouble ? "::VectorDoubleFalseInt()" : "::VectorFalseInt()");
        else
            out.append(isDouble ? "::VectorDoubleZero()" : "::VectorZero()");
        return;
    }
    if(!isInt){
        const MStringView knownConst = SimdConstantAnalysis::TryMatchKnownSimdFloatVectorConstant(arguments, isDouble, &m_emitter.m_symbols);
        if(!knownConst.empty()){
            out.append(knownConst.data(), knownConst.size());
            return;
        }
    }
    const auto requiresNumericConversion = [&](const Expr& arg){
        StorageVectorSimdInfo source{};
        return
            TryGetStorageOrRegSimdInfo(GetExprVectorOrMatrixType(arg), source) && !source.isMatrix
            && (source.isInt != isInt || (isInt && source.isDouble != isDouble))
        ;
    };
    if(arguments.size() == 1u && arguments[0] && !requiresNumericConversion(*arguments[0])){
        const Expr& arg0 = *arguments[0];
        MStringView loadFn;
        u32 srcLanes = 0u;
        if(SimdVectorSourceAnalysis::TryGetStorageVectorLoadInfo(arg0, isDouble, loadFn, srcLanes)){
            out.append(loadFn.data(), loadFn.size());
            out.push_back('(');
            m_emitter.emitExpr(out, arg0);
            out.push_back(')');
            return;
        }
        StorageVectorSimdInfo src{};
        const BuiltinSimdVectorInfo* vec = FindBuiltinSimdVectorType(arg0.resolvedSimdType);
        const b8 convertPrecision = vec && vec->isMixed
            ? vec->isDoubleReg != isDouble
            : TryGetStorageOrRegSimdInfo(GetExprVectorOrMatrixType(arg0), src) && !src.isInt && !src.isMatrix && src.isDouble != isDouble;
        if(!isInt && convertPrecision){
            out.append(isDouble ? "::ConvertVectorSingleToDouble(" : "::ConvertVectorDoubleToSingle(");
            SimdConstructorEmitter(m_emitter, out, FindFloatSimdRegisterTypeName(!isDouble), arguments).emit();
            out.push_back(')');
            return;
        }
        if(simdType == "VectorSingle" && arg0.resolvedSimdType == "VectorHalf"){
            out.append("static_cast<::SIMDVectorSingle>(");
            m_emitter.emitSimdRegExpr(out, arg0, arg0.resolvedSimdType);
            out.push_back(')');
            return;
        }
        m_emitter.emitSimdRegExpr(out, arg0, !arg0.resolvedSimdType.empty() ? arg0.resolvedSimdType : simdType);
        return;
    }
    if(arguments.size() == 2u && arguments[0] && arguments[1] && GetExprVectorOrMatrixType(*arguments[1]).empty() && !requiresNumericConversion(*arguments[0])){
        MStringView loadFn;
        u32 srcLanes = 0u;
        if(SimdVectorSourceAnalysis::TryGetStorageVectorLoadInfo(*arguments[0], isDouble, loadFn, srcLanes)){
            SimdEmissionFragments::EmitSimdVecWithReplacedWLane(m_emitter, simdType, *arguments[0], loadFn, srcLanes, *arguments[1], out);
            return;
        }
        if(arguments[0]->resolvedSimdType == simdType){
            SimdEmissionFragments::EmitSimdVecWithReplacedWLane(m_emitter, simdType, *arguments[0], {}, 4u, *arguments[1], out);
            return;
        }
        if(!isInt && (SymbolTable::IsSimdRegisterVectorType(arguments[0]->resolvedSimdType)
            || SimdVectorSourceAnalysis::TryGetStorageVectorLoadInfo(*arguments[0], !isDouble, loadFn, srcLanes))){
            out.append(isDouble ? "::VectorDoubleSetW(" : "::VectorSetW(");
            SimdConstructorEmitter(m_emitter, out, FindFloatSimdRegisterTypeName(isDouble), Span<const Expr* const>(arguments.data(), 1u)).emit();
            out.append(isDouble ? ", static_cast<f64>(" : ", static_cast<f32>(");
            m_emitter.emitExpr(out, *arguments[1]);
            out.append("))");
            return;
        }
    }
    if(arguments.size() == 2u && arguments[0] && arguments[1]){
        const MStringView t0 = GetExprVectorOrMatrixType(*arguments[0]);
        const MStringView t1 = GetExprVectorOrMatrixType(*arguments[1]);
        StorageVectorSimdInfo i0{}, i1{};
        if(
            TryGetStorageOrRegSimdInfo(t0, i0) && !i0.isMatrix && i0.isInt == isInt && i0.isDouble == isDouble
            && TryGetStorageOrRegSimdInfo(t1, i1) && !i1.isMatrix && i1.isInt == isInt && i1.isDouble == isDouble
            && SimdConstantAnalysis::InferEffectiveSimdLanes(*arguments[0], &m_emitter.m_symbols) == 2u
            && SimdConstantAnalysis::InferEffectiveSimdLanes(*arguments[1], &m_emitter.m_symbols) == 2u
        ){
            out.append(isDouble ? "::VectorDoublePermute<0u, 1u, 4u, 5u>(" : "::VectorPermute<0u, 1u, 4u, 5u>(");
            m_emitter.emitSimdRegExpr(out, *arguments[0], simdType);
            out.append(", ");
            m_emitter.emitSimdRegExpr(out, *arguments[1], simdType);
            out.push_back(')');
            return;
        }
    }

    const BuiltinSimdVectorInfo* simdVecInfo = FindBuiltinSimdVectorType(simdType);
    const Expr* storageBase = nullptr;
    u32 firstStorageLane = 0u;
    MStringView prefixLoadFn;
    u32 prefixStorageLanes = 0u;
    if(
        simdVecInfo
        && !simdVecInfo->isMixed
        && SimdExpressionAnalysis::TryMatchSingleLaneAccess(arguments[0], storageBase, firstStorageLane)
        && firstStorageLane == 0u
        && storageBase
        && !requiresNumericConversion(*storageBase)
        && SimdVectorSourceAnalysis::TryGetStorageVectorLoadInfo(*storageBase, isDouble, prefixLoadFn, prefixStorageLanes)
        && arguments.size() >= prefixStorageLanes
    ){
        b8 matchesStoragePrefix = true;
        for(u32 i = 1u; i < prefixStorageLanes; ++i){
            const Expr* laneBase = nullptr;
            u32 laneIdx = 0u;
            if(!SimdExpressionAnalysis::TryMatchSingleLaneAccess(arguments[i], laneBase, laneIdx) || laneIdx != i || !SimdExpressionAnalysis::AreSamePureSimdExpr(*storageBase, *laneBase)){
                matchesStoragePrefix = false;
                break;
            }
        }
        if(matchesStoragePrefix){
            b8 trailingAllZero = true;
            for(usize i = prefixStorageLanes; i < arguments.size(); ++i){
                if(!arguments[i] || !SimdExpressionAnalysis::IsZeroScalarLiteral(*arguments[i], &m_emitter.m_symbols)){
                    trailingAllZero = false;
                    break;
                }
            }
            if(trailingAllZero){
                out.append(prefixLoadFn.data(), prefixLoadFn.size());
                out.push_back('(');
                m_emitter.emitExpr(out, *storageBase);
                out.push_back(')');
                return;
            }
            if(prefixStorageLanes == 3u && arguments.size() == 4u && arguments[3]){
                SimdEmissionFragments::EmitSimdVecWithReplacedWLane(m_emitter, simdType, *storageBase, prefixLoadFn, prefixStorageLanes, *arguments[3], out);
                return;
            }
        }
    }

    if(!isInt && tryEmitCastConstructor(isDouble))
        return;
    if(tryEmitLaneOperation(isDouble, isInt))
        return;
    if(tryEmitLaneConstructor(isDouble, isInt))
        return;

    b8 hasAnyVectorArg = false;
    for(const Expr* arg : arguments){
        if(arg && !GetExprVectorOrMatrixType(*arg).empty()){
            hasAnyVectorArg = true;
            break;
        }
    }
    if(hasAnyVectorArg){
        const MStringView rawWordType = IntSimdRawWordType(isDouble);
        const b8 signedTarget = IsSignedIntSimdType(simdType);
        out.append("([&]()").append(m_emitter.lambdaExceptionSpec()).append("{ ");
        MVector<u32> argLanes(arguments.size(), m_emitter.m_arena);
        for(usize i = 0u; i < arguments.size(); ++i){
            const MStringView at = arguments[i] ? GetExprVectorOrMatrixType(*arguments[i]) : MStringView{};
            StorageVectorSimdInfo aInfo{};
            if(!at.empty() && TryGetStorageOrRegSimdInfo(at, aInfo) && !aInfo.isMatrix){
                argLanes[i] = SimdConstantAnalysis::InferEffectiveSimdLanes(*arguments[i], &m_emitter.m_symbols);
                if(i == 0u && argLanes[i] == 4u && arguments.size() == 2u && arguments[1] && GetExprVectorOrMatrixType(*arguments[1]).empty())
                    argLanes[i] = 3u;
                out.append("const ");
                const MStringView aRegType = SimdRegisterCppType(aInfo.canonicalRegType);
                out.append(aRegType.data(), aRegType.size());
                out.append(" __c");
                AppendUnsignedDecimal(out, i);
                out.append(" = ");
                m_emitter.emitSimdRegExpr(out, *arguments[i], aInfo.canonicalRegType);
                out.append("; ");
            }
            else{
                argLanes[i] = 1u;
            }
        }
        out.append("return ");
        if(isInt)
            out.append(isDouble ? "::VectorDoubleSetInt(" : "::VectorSetInt(");
        else
            out.append(isDouble ? "::VectorDoubleSet(" : "::VectorSet(");
        u32 emittedLanes = 0u;
        for(usize i = 0u; i < arguments.size() && emittedLanes < 4u; ++i){
            const MStringView at = arguments[i] ? GetExprVectorOrMatrixType(*arguments[i]) : MStringView{};
            StorageVectorSimdInfo aInfo{};
            if(!at.empty() && TryGetStorageOrRegSimdInfo(at, aInfo) && !aInfo.isMatrix){
                for(u32 l = 0u; l < argLanes[i] && emittedLanes < 4u; ++l){
                    if(emittedLanes > 0u)
                        out.append(", ");
                    const MStringView laneSuffix = SimdLaneCallSuffix(l);
                    out.append(isInt ? "static_cast<" : (isDouble ? "static_cast<f64>(" : "static_cast<f32>("));
                    if(isInt){
                        out.append(rawWordType.data(), rawWordType.size());
                        out.append(">(");
                    }
                    if(aInfo.isInt){
                        if(aInfo.isSigned){
                            out.append("static_cast<");
                            out.append(aInfo.isDouble ? "i64" : "i32");
                            out.append(">(");
                        }
                        const MStringView getIntPrefix = aInfo.isDouble ? CodegenSymbols::s_SimdGetIntDoublePrefix : CodegenSymbols::s_SimdGetIntSinglePrefix;
                        out.append(getIntPrefix.data(), getIntPrefix.size());
                        out.append(laneSuffix.data(), laneSuffix.size());
                        out.append("__c");
                        AppendUnsignedDecimal(out, i);
                        out.push_back(')');
                        if(aInfo.isSigned)
                            out.push_back(')');
                    }
                    else{
                        if(signedTarget)
                            out.append(isDouble ? "static_cast<i64>(" : "static_cast<i32>(");
                        out.append(aInfo.isDouble ? "::VectorDoubleGet" : "::VectorGet");
                        out.append(laneSuffix.data(), laneSuffix.size());
                        out.append("__c");
                        AppendUnsignedDecimal(out, i);
                        out.push_back(')');
                        if(signedTarget)
                            out.push_back(')');
                    }
                    out.push_back(')');
                    ++emittedLanes;
                }
            }
            else{
                if(emittedLanes > 0u)
                    out.append(", ");
                if(isInt){
                    out.append("static_cast<");
                    out.append(rawWordType.data(), rawWordType.size());
                    out.append(">(");
                    if(signedTarget)
                        out.append(isDouble ? "static_cast<i64>(" : "static_cast<i32>(");
                    if(arguments[i])
                        m_emitter.emitExpr(out, *arguments[i]);
                    else
                        out.append("0u");
                    if(signedTarget)
                        out.push_back(')');
                    out.push_back(')');
                }
                else{
                    out.append(isDouble ? "static_cast<f64>(" : "static_cast<f32>(");
                    if(arguments[i])
                        m_emitter.emitExpr(out, *arguments[i]);
                    else
                        out.append(isDouble ? "0.0" : "0.0f");
                    out.push_back(')');
                }
                ++emittedLanes;
            }
        }
        while(emittedLanes < 4u){
            out.append(", ");
            out.append(isInt ? "0u" : (isDouble ? "0.0" : "0.0f"));
            ++emittedLanes;
        }
        out.append("); }())");
        return;
    }

    if(isInt){
        out.append(isDouble ? "::VectorDoubleSetInt(" : "::VectorSetInt(");
        for(usize i = 0u; i < 4u; ++i){
            if(i > 0u)
                out.append(", ");
            out.append(isDouble ? "static_cast<u64>(" : "static_cast<u32>(");
            if(i < arguments.size() && arguments[i])
                m_emitter.emitExpr(out, *arguments[i]);
            else
                out.append("0u");
            out.push_back(')');
        }
        out.push_back(')');
        return;
    }

    const b8 isHalf = (simdType == "VectorHalf");
    out.append(isDouble ? "::VectorDoubleSet(" : "::VectorSet(");
    for(usize i = 0u; i < 4u; ++i){
        if(i > 0u)
            out.append(", ");
        if(i < arguments.size() && arguments[i]){
            if(isHalf)
                out.append("static_cast<::f32>(");
            m_emitter.emitExpr(out, *arguments[i]);
            if(isHalf)
                out.push_back(')');
        }
        else{
            out.append(isDouble ? "0.0" : "0.0f");
        }
    }
    out.push_back(')');
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

