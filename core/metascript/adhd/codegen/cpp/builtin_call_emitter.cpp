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
        if(m_emitter.m_inGpuCpuRunner && expr.arguments.empty()){
            if(callee == "GpuIndex"){
                out.append("__adhd_tid_x");
                return true;
            }
            if(callee == "GpuIndex2"){
                out.append("::UInt2U(__adhd_tid_x, __adhd_tid_y)");
                return true;
            }
            if(callee == "GpuIndex3"){
                out.append("::UInt3U(__adhd_tid_x, __adhd_tid_y, __adhd_tid_z)");
                return true;
            }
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
            u8 activeMask = 0xFu;
            const Expr* vecBase = &arg0;
            if(arg0.kind == ExprKind::MemberAccess && arg0.isSwizzle && arg0.lhs && arg0.lhs->resolvedSimdType == arg0.resolvedSimdType){
                u8 swizMask = 0u;
                for(usize i = 0u; i < arg0.text.size(); ++i)
                    swizMask |= static_cast<u8>(1u << MapSwizzleCharToLane(arg0.text[i]));
                if(!SimdComponentMaskConstant(swizMask, isDouble).empty()){
                    activeMask = swizMask;
                    vecBase = arg0.lhs;
                }
                else{
                    const u32 effLanes = SimdConstantAnalysis::InferEffectiveSimdLanes(arg0, &m_emitter.m_symbols);
                    activeMask = effLanes == 2u ? 0x3u : (effLanes == 3u ? 0x7u : 0xFu);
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
            const u32 effLanes = SimdConstantAnalysis::InferEffectiveSimdLanes(*expr.arguments[0], &m_emitter.m_symbols);
            const u8 activeMask = effLanes == 2u ? 0x3u : (effLanes == 3u ? 0x7u : 0xFu);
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
            out.append("([&]()").append(m_emitter.lambdaExceptionSpec()).append("{ ");
            out.append(toUInt ? "UInt4 __adhd_sv{}; ::StoreInt(" : "Int4 __adhd_sv{}; ::StoreInt(");
            m_emitter.emitSimdRegExpr(out, *expr.arguments[0], BuiltinTypeSemantics::VectorSingleTypeName());
            out.append(", __adhd_sv); return __adhd_sv; }())");
            return true;
        }
        if(callee == "SinCos" && expr.arguments.size() == 3u && expr.arguments[0] && expr.arguments[1] && expr.arguments[2] && arg0IsRegVec){
            const b8 isDouble = IsDoubleSimdType(arg0RegType);
            out.append(isDouble ? "::VectorDoubleSinCos(" : "::VectorSinCos(");
            m_emitter.emitExpr(out, *expr.arguments[1]);
            out.append(", ");
            m_emitter.emitExpr(out, *expr.arguments[2]);
            out.append(", ");
            m_emitter.emitSimdRegExpr(out, *expr.arguments[0], arg0RegType);
            out.push_back(')');
            return true;
        }
        const MStringView scalarReductionSuffix = MapSimdScalarReductionSuffix(callee);
        if(!scalarReductionSuffix.empty() && !expr.arguments.empty() && expr.arguments[0] && arg0IsRegVec){
            const b8 isDouble = IsDoubleSimdType(arg0RegType);
            u32 effLanes = SimdConstantAnalysis::InferEffectiveSimdLanes(*expr.arguments[0], &m_emitter.m_symbols);
            if(expr.arguments.size() == 2u && expr.arguments[1]){
                const u32 effLanes1 = SimdConstantAnalysis::InferEffectiveSimdLanes(*expr.arguments[1], &m_emitter.m_symbols);
                if(effLanes1 > effLanes)
                    effLanes = effLanes1;
            }
            const MStringView getXFn = isDouble ? CodegenSymbols::s_SimdGetXDouble : CodegenSymbols::s_SimdGetXSingle;
            out.append(getXFn.data(), getXFn.size());
            AppendSimdLaneCountIntrinsicPrefix(out, isDouble, effLanes, scalarReductionSuffix);
            for(usize i = 0u; i < expr.arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(expr.arguments[i])
                    m_emitter.emitSimdRegExpr(out, *expr.arguments[i], arg0RegType);
            }
            out.append("))");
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
            out.append("(static_cast<decltype(");
            m_emitter.emitExpr(out, *expr.arguments[0]);
            out.append(")>(1) / ");
            out.append(CodegenSymbols::s_SqrtFunc.data(), CodegenSymbols::s_SqrtFunc.size());
            m_emitter.emitExpr(out, *expr.arguments[0]);
            out.append("))");
            return true;
        }
        if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(callee)){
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

