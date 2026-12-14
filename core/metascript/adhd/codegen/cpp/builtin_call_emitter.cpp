// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "builtin_call_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SourceEmitter::tryEmitSimdRegisterCall(MString& out, const MStringView callee, const Expr& expr)const{
    MStringView registerCall = expr.callTemplateArgs.empty() ? MapSimdRegisterCall(callee) : MStringView{};
    if(registerCall.empty() && callee == "MatrixIdentity" && expr.callTemplateArgs.size() == 1u && expr.callTemplateArgs[0].type){
        const MStringView targetMat = m_symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
        if(SymbolTable::IsSimdRegisterMatrixType(targetMat))
            registerCall = IsDoubleSimdType(targetMat) ? MStringView("::MatrixDoubleIdentity") : MStringView("::MatrixIdentity");
    }
    if(registerCall.empty())
        return false;
    out.append(registerCall.data(), registerCall.size());
    out.push_back('(');
    for(usize i = 0u; i < expr.arguments.size(); ++i){
        if(i > 0u)
            out.append(", ");
        if(expr.arguments[i]){
            if(!expr.arguments[i]->isMutArg && IsRegisterPromotableSimdType(expr.arguments[i]->resolvedSimdType))
                emitSimdRegExpr(out, *expr.arguments[i], expr.arguments[i]->resolvedSimdType);
            else
                emitExpr(out, *expr.arguments[i]);
        }
    }
    out.push_back(')');
    return true;
}

b8 BuiltinCallEmitter::tryEmit(MString& out, const Expr& expr)const{
    const BuiltinFunctionInfo* scopedFn = (expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u)
        ? FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1])
        : nullptr;
    if(expr.isBuiltinCall && expr.lhs && (expr.lhs->kind == ExprKind::Identifier || scopedFn != nullptr)){
        const MStringView callee = (expr.lhs->kind == ExprKind::Identifier) ? expr.lhs->text : scopedFn->adhdName;
        if(m_emitter.m_inGpuCpuRunner){
            if(expr.arguments.empty()){
                struct CpuCoordMap final{ MStringView name; MStringView cpp; };
                static constexpr CpuCoordMap s_CoordMaps[] = {
                    { "GpuIndex",         "__adhd_tid_x" },
                    { "GpuIndex2",        "::UInt2U(__adhd_tid_x, __adhd_tid_y)" },
                    { "GpuIndex3",        "::UInt3U(__adhd_tid_x, __adhd_tid_y, __adhd_tid_z)" },
                    { "GpuLocalIndex",    "__adhd_ltid_x" },
                    { "GpuLocalIndex2",   "::UInt2U(__adhd_ltid_x, __adhd_ltid_y)" },
                    { "GpuLocalIndex3",   "::UInt3U(__adhd_ltid_x, __adhd_ltid_y, __adhd_ltid_z)" },
                    { "GpuGroupId",       "__adhd_gid_x" },
                    { "GpuGroupId2",      "::UInt2U(__adhd_gid_x, __adhd_gid_y)" },
                    { "GpuGroupId3",      "::UInt3U(__adhd_gid_x, __adhd_gid_y, __adhd_gid_z)" },
                    { "GpuGroupIndex",    "__adhd_gidx" },
                    { "WaveGetLaneIndex", "(__adhd_gidx % __adhd_WaveSize)" },
                    { "WaveGetLaneCount", "__adhd_WaveSize" },
                };
                for(const CpuCoordMap& m : s_CoordMaps){
                    if(callee == m.name){
                        out.append(m.cpp.data(), m.cpp.size());
                        return true;
                    }
                }
                if(m_emitter.m_inGpuCpuCoroutine && BuiltinTypeSemantics::IsGpuGroupSyncBuiltinName(callee)){
                    out.append(m_emitter.m_inGpuCpuWaveCoroutine ? "co_await ::GpuSpanDetail::CpuBarrierAwaiter<__AdhdWaveMask>{}" : "co_await ::std::suspend_always{}");
                    return true;
                }
                if(BuiltinTypeSemantics::IsGpuMemoryBarrierOnlyBuiltinName(callee)){
                    out.append("::std::atomic_thread_fence(::std::memory_order_acq_rel)");
                    return true;
                }
            }
            if(m_emitter.m_inGpuCpuWaveCoroutine && BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(callee)){
                MString valueArg(m_emitter.m_arena);
                MString laneArg(m_emitter.m_arena);
                if(!expr.arguments.empty() && expr.arguments[0]){
                    if(SymbolTable::IsSimdRegisterVectorType(expr.resolvedSimdType))
                        m_emitter.emitSimdRegExpr(valueArg, *expr.arguments[0], expr.resolvedSimdType);
                    else
                        m_emitter.emitExpr(valueArg, *expr.arguments[0]);
                }
                if(expr.arguments.size() > 1u && expr.arguments[1])
                    m_emitter.emitExpr(laneArg, *expr.arguments[1]);
                const u32 siteId = ++m_emitter.m_gpuCpuWaveSiteCounter;
                auto appendWaveSitePrefix = [&](const MStringView fnName){
                    out.push_back('(');
                    out.append(fnName.data(), fnName.size());
                    out.append("(__adhd_waves[__adhd_gidx / __adhd_WaveSize], (__adhd_gidx % __adhd_WaveSize), __adhd_wave_key.withSite(");
                    AppendUnsignedDecimal(out, siteId);
                    out.append("u)");
                };
                if(callee == "WaveIsFirstLane" && expr.arguments.empty()){
                    out.append("(co_await ::GpuSpanDetail::WaveFirstLane(__adhd_waves[__adhd_gidx / __adhd_WaveSize], (__adhd_gidx % __adhd_WaveSize), __adhd_wave_key.withSite(");
                    AppendUnsignedDecimal(out, siteId);
                    out.append("u)))");
                    return true;
                }
                struct WaveBoolDesc final{ MStringView name; u32 mode; };
                static constexpr WaveBoolDesc s_WaveBoolOps[] = {
                    { "WaveActiveCountBits", 0u },
                    { "WavePrefixCountBits", 1u },
                    { "WaveActiveAllTrue",   2u },
                    { "WaveActiveAnyTrue",   3u },
                    { "WaveActiveBallot",    4u },
                };
                for(const WaveBoolDesc& wb : s_WaveBoolOps){
                    if(callee == wb.name && expr.arguments.size() == 1u && expr.arguments[0]){
                        out.append("(co_await ::GpuSpanDetail::WaveBoolOp<");
                        AppendUnsignedDecimal(out, wb.mode);
                        out.append(">(__adhd_waves[__adhd_gidx / __adhd_WaveSize], (__adhd_gidx % __adhd_WaveSize), __adhd_wave_key.withSite(");
                        AppendUnsignedDecimal(out, siteId);
                        out.append("u), static_cast<bool>(");
                        out.append(valueArg);
                        out.append(")))");
                        return true;
                    }
                }
                if(callee == "WaveReadLaneFirst" && expr.arguments.size() == 1u && expr.arguments[0]){
                    appendWaveSitePrefix("co_await ::GpuSpanDetail::WaveReadFirst");
                    out.append(", ");
                    out.append(valueArg);
                    out.append("))");
                    return true;
                }
                if(callee == "WaveReadLaneAt" && expr.arguments.size() == 2u && expr.arguments[0] && expr.arguments[1]){
                    appendWaveSitePrefix("co_await ::GpuSpanDetail::WaveReadAt<__adhd_WaveSize>");
                    out.append(", ");
                    out.append(valueArg);
                    out.append(", static_cast<::u32>(");
                    out.append(laneArg);
                    out.append(")))");
                    return true;
                }
                if(callee == "QuadReadLaneAt" && expr.arguments.size() == 2u && expr.arguments[0] && expr.arguments[1]){
                    appendWaveSitePrefix("co_await ::GpuSpanDetail::QuadReadLane<__adhd_WaveSize>");
                    out.append(", ");
                    out.append(valueArg);
                    out.append(", static_cast<::u32>(");
                    out.append(laneArg);
                    out.append(")))");
                    return true;
                }
                struct QuadAcrossDesc final{ MStringView name; u32 mask; };
                static constexpr QuadAcrossDesc s_QuadAcrossOps[] = {
                    { "QuadReadAcrossX",        1u },
                    { "QuadReadAcrossY",        2u },
                    { "QuadReadAcrossDiagonal", 3u },
                };
                for(const QuadAcrossDesc& qa : s_QuadAcrossOps){
                    if(callee == qa.name && expr.arguments.size() == 1u && expr.arguments[0]){
                        appendWaveSitePrefix("co_await ::GpuSpanDetail::QuadReadAcross<__adhd_WaveSize>");
                        out.append(", ");
                        out.append(valueArg);
                        out.append(", ");
                        AppendUnsignedDecimal(out, qa.mask);
                        out.append("u))");
                        return true;
                    }
                }
                struct WaveLaneOpDesc final{ MStringView name; MStringView helperFn; u32 floatOp; u32 signedIntOp; u32 unsignedIntOp; };
                static constexpr WaveLaneOpDesc s_WaveLaneOps[] = {
                    { "WaveActiveSum",     "WaveReduceOp", 0u,  5u,  8u  },
                    { "WaveActiveMin",     "WaveReduceOp", 1u,  6u,  9u  },
                    { "WaveActiveMax",     "WaveReduceOp", 2u,  7u,  10u },
                    { "WaveActiveBitOr",   "WaveReduceOp", 3u,  3u,  3u  },
                    { "WaveActiveBitAnd",  "WaveReduceOp", 4u,  4u,  4u  },
                    { "WaveActiveProduct", "WaveReduceOp", 11u, 12u, 12u },
                    { "WaveActiveBitXor",  "WaveReduceOp", 13u, 13u, 13u },
                    { "WavePrefixSum",     "WavePrefixOp", 0u,  5u,  8u  },
                    { "WavePrefixProduct", "WavePrefixOp", 11u, 12u, 12u },
                };
                for(const WaveLaneOpDesc& wl : s_WaveLaneOps){
                    if(callee == wl.name && expr.arguments.size() == 1u && expr.arguments[0]){
                        u32 opCode = wl.floatOp;
                        if(IsIntSimdType(expr.resolvedSimdType))
                            opCode = IsSignedIntSimdType(expr.resolvedSimdType) ? wl.signedIntOp : wl.unsignedIntOp;
                        out.append("(co_await ::GpuSpanDetail::").append(wl.helperFn.data(), wl.helperFn.size()).append("<");
                        AppendUnsignedDecimal(out, opCode);
                        out.append(">(__adhd_waves[__adhd_gidx / __adhd_WaveSize], (__adhd_gidx % __adhd_WaveSize), __adhd_wave_key.withSite(");
                        AppendUnsignedDecimal(out, siteId);
                        out.append("u), ");
                        out.append(valueArg);
                        out.append("))");
                        return true;
                    }
                }
            }
            if(BuiltinTypeSemantics::IsGpuInterlockedBuiltinName(callee) && expr.arguments.size() >= 2u && expr.arguments[0] && expr.arguments[1]){
                const SourceEmitter::CpuAtomicOp::Enum atomicOp = SourceEmitter::TryClassifyCpuAtomicOp(callee);
                if(atomicOp != SourceEmitter::CpuAtomicOp::None){
                    const b8 isCas = (atomicOp == SourceEmitter::CpuAtomicOp::CompareExchange && expr.arguments.size() == 4u && expr.arguments[2] && expr.arguments[3]);
                    const Expr* origOutExpr = isCas
                        ? expr.arguments[3]
                        : ((expr.arguments.size() == 3u && expr.arguments[2]) ? expr.arguments[2] : nullptr);
                    out.append("([](auto& __adhd_dest");
                    if(isCas)
                        out.append(", const auto __adhd_cmp, const auto __adhd_val");
                    else
                        out.append(", const auto __adhd_val");
                    if(origOutExpr)
                        out.append(", auto& __adhd_orig");
                    out.append(")noexcept -> void { using __AdhdAtomT = ::std::remove_reference_t<decltype(__adhd_dest)>; __AdhdAtomT __adhd_prev{}; ");
                    SourceEmitter::EmitCpuAtomicBody(
                        out,
                        atomicOp,
                        "__adhd_dest",
                        "__AdhdAtomT",
                        "__adhd_val",
                        isCas ? MStringView("__adhd_cmp") : MStringView{},
                        "__adhd_IsParallel",
                        true,
                        "__adhd_prev"
                    );
                    out.append(origOutExpr ? " __adhd_orig = __adhd_prev; }(" : " (void)__adhd_prev; }(");
                    m_emitter.emitExpr(out, *expr.arguments[0]);
                    out.append(", ");
                    m_emitter.emitExpr(out, *expr.arguments[1]);
                    if(isCas){
                        out.append(", ");
                        m_emitter.emitExpr(out, *expr.arguments[2]);
                    }
                    if(origOutExpr){
                        out.append(", ");
                        m_emitter.emitExpr(out, *origOutExpr);
                    }
                    out.append("))");
                    return true;
                }
            }
            if(callee == "NonUniformResourceIndex" && expr.arguments.size() == 1u && expr.arguments[0]){
                out.append("static_cast<::u32>(");
                m_emitter.emitExpr(out, *expr.arguments[0]);
                out.push_back(')');
                return true;
            }
        }
        if(callee == "Select" && expr.arguments.size() == 3u && expr.arguments[0] && expr.arguments[1] && expr.arguments[2]){
            const Expr& whenTrue = *expr.arguments[1];
            const Expr& whenFalse = *expr.arguments[2];
            MStringView result;
            if(whenTrue.kind == ExprKind::StringLiteral || whenFalse.kind == ExprKind::StringLiteral)
                result = BuiltinTypeSemantics::StringViewTypeName();
            else if(!expr.resolvedUnalignedType.empty() && (!whenTrue.resolvedScalarType.empty() || !whenFalse.resolvedScalarType.empty()))
                result = expr.resolvedUnalignedType;
            else if(!expr.resolvedScalarType.empty() && whenTrue.resolvedScalarType != whenFalse.resolvedScalarType)
                result = expr.resolvedScalarType;
            if(!result.empty()){
                TypeRef type(m_emitter.m_arena);
                type.name = result;
                out.append("::Select<");
                m_emitter.m_typeEmitter.emitTypeCpp(out, type);
                out.append(">(");
                m_emitter.emitExpr(out, *expr.arguments[0]);
                const b8 splatMask = !whenTrue.resolvedUnalignedType.empty() || !whenFalse.resolvedUnalignedType.empty();
                for(usize i = 1u; i < expr.arguments.size(); ++i){
                    out.append(", ");
                    const Expr& value = *expr.arguments[i];
                    const b8 broadcast = splatMask && BuiltinTypeSemantics::IsBoolScalarType(value.resolvedScalarType);
                    if(broadcast){
                        m_emitter.m_typeEmitter.emitTypeCpp(out, type);
                        out.push_back('(');
                    }
                    m_emitter.emitExpr(out, value);
                    if(broadcast)
                        out.push_back(')');
                }
                out.push_back(')');
                return true;
            }
        }
        const auto laneMask = [](const u32 lanes)noexcept{
            return static_cast<u8>((1u << lanes) - 1u);
        };
        if((callee == "All" || callee == "Any") && expr.arguments.size() == 1u && expr.arguments[0]){
            const b8 isAll = (callee == "All");
            const MStringView vecType = GetExprVectorOrMatrixType(*expr.arguments[0]);
            StorageVectorSimdInfo simdInfo{};
            if(TryGetStorageOrRegSimdInfo(vecType, simdInfo) && !simdInfo.isMatrix){
                const b8 isDouble = simdInfo.isDouble;
                const b8 isInt = simdInfo.isInt;
                const u32 effLanes = SymbolTable::IsSimdRegisterVectorType(vecType)
                    ? SimdMathOperandLanes(*expr.arguments[0])
                    : simdInfo.lanes;
                const u8 activeMask = laneMask(effLanes);
                const MStringView maskConst = SimdComponentMaskConstant(activeMask, isDouble);
                out.append("(static_cast<::b8>((");
                out.append(isDouble ? "::VectorDoubleMoveMask(" : "::VectorMoveMask(");
                if(isDouble)
                    out.append(isInt ? "::VectorDoubleEqualInt(" : "::VectorDoubleEqual(");
                else
                    out.append(isInt ? "::VectorEqualInt(" : "::VectorEqual(");
                m_emitter.emitSimdRegExpr(out, *expr.arguments[0], simdInfo.canonicalRegType);
                out.append(isDouble ? ", ::VectorDoubleZero())) & " : ", ::VectorZero())) & ");
                out.append(maskConst.data(), maskConst.size());
                out.push_back(')');
                if(isAll){
                    out.append(" == 0))");
                }
                else{
                    out.append(" != ");
                    out.append(maskConst.data(), maskConst.size());
                    out.append("))");
                }
                return true;
            }
            out.append("([](const auto& __adhd_v)noexcept -> ::b8 { using __V = ::std::remove_cvref_t<decltype(__adhd_v)>; ");
            out.append("if constexpr(requires{ __adhd_v.x; __adhd_v.y; }){ using __C = ::std::remove_cvref_t<decltype(__adhd_v.x)>; ");
            if(isAll){
                out.append("::b8 __r = (__adhd_v.x != __C{}) && (__adhd_v.y != __C{}); if constexpr(requires{ __adhd_v.z; }) __r = __r && (__adhd_v.z != __C{}); if constexpr(requires{ __adhd_v.w; }) __r = __r && (__adhd_v.w != __C{}); return __r;");
            }
            else{
                out.append("::b8 __r = (__adhd_v.x != __C{}) || (__adhd_v.y != __C{}); if constexpr(requires{ __adhd_v.z; }) __r = __r || (__adhd_v.z != __C{}); if constexpr(requires{ __adhd_v.w; }) __r = __r || (__adhd_v.w != __C{}); return __r;");
            }
            out.append(" } else { return static_cast<::b8>(__adhd_v != __V{}); } }(");
            m_emitter.emitExpr(out, *expr.arguments[0]);
            out.append("))");
            return true;
        }
        if(m_emitter.tryEmitSimdRegisterCall(out, callee, expr))
            return true;
        const MStringView arg0RegType = (!expr.arguments.empty() && expr.arguments[0]) ? expr.arguments[0]->resolvedSimdType : MStringView{};
        const b8 arg0IsRegVec = SymbolTable::IsSimdRegisterVectorType(arg0RegType);
        const b8 arg0IsRegMat = SymbolTable::IsSimdRegisterMatrixType(arg0RegType);
        const SpecialFunctionKind::Enum specialFn = FindSpecialFunctionKind(callee);
        if(specialFn == SpecialFunctionKind::IsFinite && expr.arguments.size() == 1u && expr.arguments[0] && arg0IsRegVec){
            const Expr& arg0 = *expr.arguments[0];
            const b8 isDouble = IsDoubleSimdType(arg0RegType);
            u8 activeMask = laneMask(SimdMathOperandLanes(arg0));
            const Expr* vecBase = &arg0;
            if(arg0.kind == ExprKind::MemberAccess && arg0.isSwizzle && arg0.lhs && arg0.lhs->resolvedSimdType == arg0.resolvedSimdType){
                u8 swizMask = 0u;
                for(usize i = 0u; i < arg0.text.size(); ++i)
                    swizMask |= static_cast<u8>(1u << MapSwizzleCharToLane(arg0.text[i]));
                if(!SimdComponentMaskConstant(swizMask, isDouble).empty()){
                    activeMask = swizMask;
                    vecBase = arg0.lhs;
                }
            }
            const MStringView maskConst = SimdComponentMaskConstant(activeMask, isDouble);
            const MStringView isFiniteFn = isDouble ? CodegenSymbols::s_SimdIsFiniteDouble : CodegenSymbols::s_SimdIsFiniteSingle;
            out.append(isFiniteFn.data(), isFiniteFn.size());
            m_emitter.emitSimdRegExpr(out, *vecBase, arg0RegType);
            out.append(", ");
            out.append(maskConst.data(), maskConst.size());
            out.push_back(')');
            return true;
        }
        if((callee == "IsNaN" || callee == "IsInf") && expr.arguments.size() == 1u && expr.arguments[0] && arg0IsRegVec){
            const b8 isDouble = IsDoubleSimdType(arg0RegType);
            const u32 effLanes = SimdMathOperandLanes(*expr.arguments[0]);
            const u8 activeMask = laneMask(effLanes);
            const MStringView maskConst = SimdComponentMaskConstant(activeMask, isDouble);
            out.append(isDouble ? "((::VectorDoubleMoveMask(::VectorDoubleIs" : "((::VectorMoveMask(::VectorIs");
            out.append(callee == "IsNaN" ? "NaN(" : "Infinite(");
            m_emitter.emitSimdRegExpr(out, *expr.arguments[0], arg0RegType);
            out.append(")) & ");
            out.append(maskConst.data(), maskConst.size());
            out.append(") != 0)");
            return true;
        }
        if(callee == "Determinant" && expr.arguments.size() == 1u && expr.arguments[0] && arg0IsRegMat){
            const b8 isDouble = IsDoubleSimdType(arg0RegType);
            out.append(isDouble ? "::VectorDoubleGetX(::MatrixDoubleDeterminant(" : "::VectorGetX(::MatrixDeterminant(");
            m_emitter.emitSimdRegExpr(out, *expr.arguments[0], arg0RegType);
            out.append("))");
            return true;
        }
        if((callee == "AsUInt" || callee == "AsInt") && expr.arguments.size() == 1u && expr.arguments[0] && arg0RegType == BuiltinTypeSemantics::VectorSingleTypeName()){
            const b8 toUInt = (callee == "AsUInt");
            out.append("([](const ::SIMDVectorSingle __adhd_in)").append(m_emitter.lambdaExceptionSpec()).append("{ ");
            out.append(toUInt ? "UInt4 __adhd_sv{}; ::StoreInt(__adhd_in, __adhd_sv); return __adhd_sv; }(" : "Int4 __adhd_sv{}; ::StoreInt(__adhd_in, __adhd_sv); return __adhd_sv; }(");
            m_emitter.emitSimdRegExpr(out, *expr.arguments[0], BuiltinTypeSemantics::VectorSingleTypeName());
            out.append("))");
            return true;
        }
        if(callee == "SinCos" && expr.arguments.size() == 3u && expr.arguments[0] && expr.arguments[1] && expr.arguments[2] && arg0IsRegVec){
            const b8 isDouble = IsDoubleSimdType(arg0RegType);
            if(arg0RegType == "VectorHalf")
                out.append("::VectorHalfSinCos(");
            else
                out.append(isDouble ? "::VectorDoubleSinCos(" : "::VectorSinCos(");
            m_emitter.emitExpr(out, *expr.arguments[1]);
            out.append(", ");
            m_emitter.emitExpr(out, *expr.arguments[2]);
            out.append(", ");
            m_emitter.emitSimdRegExpr(out, *expr.arguments[0], arg0RegType);
            out.push_back(')');
            return true;
        }
        const MStringView scalarReductionSuffix = SimdScalarReductionSuffixForCall(expr);
        if(!scalarReductionSuffix.empty() && !expr.arguments.empty() && expr.arguments[0] && arg0IsRegVec){
            const b8 isDouble = IsDoubleSimdType(arg0RegType);
            const u32 effLanes = SimdMathCallLanes(expr);
            const MStringView getXFn = isDouble ? CodegenSymbols::s_SimdGetXDouble : CodegenSymbols::s_SimdGetXSingle;
            if(arg0RegType == "VectorHalf")
                out.append("::Float16(");
            out.append(getXFn.data(), getXFn.size());
            AppendSimdLaneCountIntrinsicPrefix(out, isDouble, effLanes, scalarReductionSuffix);
            for(usize i = 0u; i < expr.arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(expr.arguments[i])
                    m_emitter.emitSimdRegExpr(out, *expr.arguments[i], arg0RegType, effLanes);
            }
            out.append("))");
            if(arg0RegType == "VectorHalf")
                out.push_back(')');
            return true;
        }
        if(specialFn == SpecialFunctionKind::Lerp && expr.arguments.size() == 3u && expr.arguments[0] && expr.arguments[1] && expr.arguments[2] && expr.resolvedSimdType.empty()){
            out.append("([](auto&& __adhd_lerp_a, auto&& __adhd_lerp_b, auto&& __adhd_lerp_t) -> decltype(auto) { return (");
            out.append(CodegenSymbols::s_ForwardTemplate.data(), CodegenSymbols::s_ForwardTemplate.size());
            out.append("<decltype(__adhd_lerp_a)>(__adhd_lerp_a) + ((");
            out.append(CodegenSymbols::s_ForwardTemplate.data(), CodegenSymbols::s_ForwardTemplate.size());
            out.append("<decltype(__adhd_lerp_b)>(__adhd_lerp_b) - __adhd_lerp_a) * ");
            out.append(CodegenSymbols::s_ForwardTemplate.data(), CodegenSymbols::s_ForwardTemplate.size());
            out.append("<decltype(__adhd_lerp_t)>(__adhd_lerp_t))); }(");
            m_emitter.emitExpr(out, *expr.arguments[0]);
            out.append(", ");
            m_emitter.emitExpr(out, *expr.arguments[1]);
            out.append(", ");
            m_emitter.emitExpr(out, *expr.arguments[2]);
            out.append("))");
            return true;
        }
        if(specialFn == SpecialFunctionKind::Rsqrt && expr.arguments.size() == 1u && expr.arguments[0] && expr.resolvedSimdType.empty()){
            out.append("(static_cast<::std::remove_cvref_t<decltype(");
            m_emitter.emitExpr(out, *expr.arguments[0]);
            out.append(")>>(1) / ");
            out.append(CodegenSymbols::s_SqrtFunc.data(), CodegenSymbols::s_SqrtFunc.size());
            m_emitter.emitExpr(out, *expr.arguments[0]);
            out.append("))");
            return true;
        }
        if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(callee)){
            if(fnInfo->numeric.kind == SlangBuiltinCallKind::LaneVectorPass && expr.resolvedSimdType.empty()
                && expr.resolvedScalarType == BuiltinTypeSemantics::Float16ScalarTypeName()){
                out.append("::Float16(").append(fnInfo->cppExportName).append("<::f32>(");
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        m_emitter.emitExpr(out, *expr.arguments[i]);
                }
                out.append("))");
                return true;
            }
            if(fnInfo->prependsScratchArena){
                out.append(fnInfo->cppExportName.data(), fnInfo->cppExportName.size());
                if(!expr.callTemplateArgs.empty())
                    m_emitter.m_typeEmitter.emitTypeArgListCpp(out, expr.callTemplateArgs);
                out.push_back('(');
                const MStringView arenaExpr = expr.injectClassArena ? m_emitter.activeClassArenaExpr() : CodegenSymbols::s_ScratchArenaVar;
                out.append(arenaExpr.data(), arenaExpr.size());
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    out.append(", ");
                    if(expr.arguments[i])
                        m_emitter.emitExpr(out, *expr.arguments[i]);
                }
                out.push_back(')');
                return true;
            }
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

