// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "source_emitter.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/material_metadata.h>
#include <core/metascript/adhd/shader_metadata.h>
#include <core/metascript/adhd/sema/gpu_partition_analyzer.h>
#include <core/metascript/adhd/sema/type_layout_analyzer.h>

#include "constructor_argument_emitter.h"
#include "builtin_call_emitter.h"
#include "simd_storage_emitter.h"
#include "simd_logic_emitter.h"
#include "simd_expression_analysis.h"
#include "parallel_statement_emitter.h"
#include "../codegen_common.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_source_emitter_expr{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 EmitStringByteAccessPrefix(MString& out, const Expr& expr){
    if(expr.isStringByteMutRef)
        out.append("reinterpret_cast<::u8&>(");
    else if(expr.isStringByteConstRef)
        out.append("reinterpret_cast<const ::u8&>(");
    else if(expr.isStringByteRead)
        out.append("static_cast<::u8>(");
    else
        return false;
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SourceEmitter::tryEmitFusedSimdLogicChain(MString& out, const Expr& expr, const b8 omitOuterBinaryParens)const{
    return SimdLogicEmitter(*this).tryEmit(out, expr, omitOuterBinaryParens);
}


void SourceEmitter::emitCpuRunnerHelperCall(
    MString& out,
    const usize helperIndex,
    const MethodDecl& helperFn,
    const MStringView extraArgsText,
    const Span<const Expr* const> argExprs
)const{
    const b8 helperIsCoro = GpuPartitionAnalyzer::CpuHelperNeedsCoroutine(helperFn, m_symbols, m_cpuRunnerPipeline);
    const b8 helperWrapWaveScope = helperIsCoro && m_inGpuCpuWaveCoroutine;
    if(helperWrapWaveScope){
        const u32 callSiteId = ++m_gpuCpuWaveSiteCounter;
        out.append("(::__hidden_gpu_span::CpuWaveScopeGuard(__adhd_wave_key, ");
        AppendUnsignedDecimal(out, callSiteId);
        out.append("u), ");
    }
    if(helperIsCoro)
        out.append("(co_await ");
    out.append("__adhd_cpu_helper_");
    AppendUnsignedDecimal(out, static_cast<u32>(helperIndex));
    out.push_back('_');
    out.append(helperFn.name.data(), helperFn.name.size());
    out.append("<IsParallel, WaveSize>(__adhd_tid_x, __adhd_tid_y, __adhd_tid_z, __adhd_ltid_x, __adhd_ltid_y, __adhd_ltid_z, __adhd_gid_x, __adhd_gid_y, __adhd_gid_z, __adhd_gidx");
    if(m_inGpuCpuHasHelperGroupShared)
        out.append(", __adhd_hgs");
    if(helperIsCoro && m_inGpuCpuRunnerUsesWaveSync)
        out.append(", __adhd_waves, __adhd_wave_key");
    if(!extraArgsText.empty())
        out.append(", ").append(extraArgsText.data(), extraArgsText.size());
    for(const Expr* arg : argExprs){
        out.append(", ");
        if(arg)
            emitExpr(out, *arg);
    }
    out.push_back(')');
    if(helperIsCoro)
        out.push_back(')');
    if(helperWrapWaveScope)
        out.push_back(')');
}

void SourceEmitter::emitExpr(MString& out, const Expr& expr, const b8 omitOuterBinaryParens)const{
    emitExprImpl(out, expr, omitOuterBinaryParens, 0u);
}

void SourceEmitter::emitExprImpl(MString& out, const Expr& expr, const b8 omitOuterBinaryParens, const u8 suppressWrapMask)const{
    if(m_wrappedAssignOwnerSubExpr && &expr == m_wrappedAssignOwnerSubExpr){
        out.append(m_wrappedAssignOwnerSubName.data(), m_wrappedAssignOwnerSubName.size());
        return;
    }

    constexpr u8 s_SuppressFormatArgWrap = 1u << 0u;
    constexpr u8 s_SuppressSimdResult = 1u << 1u;
    constexpr u8 s_SuppressNotNull = 1u << 2u;
    constexpr u8 s_SuppressFuncType = 1u << 3u;
    constexpr u8 s_SuppressAdaptToTChar = 1u << 4u;
    constexpr u8 s_SuppressAdaptToByteView = 1u << 5u;

    const TokenType::Enum prevUnfusedLogicOp = m_unfusedLogicOp;
    if(expr.kind != ExprKind::Binary || expr.op != prevUnfusedLogicOp)
        m_unfusedLogicOp = TokenType::EndOfFile;

    if((suppressWrapMask & s_SuppressFormatArgWrap) == 0u && expr.formatArgWrapKind != 0u){
        const u8 nextMask = suppressWrapMask | s_SuppressFormatArgWrap;
        if(const BuiltinFormatArgWrapInfo* wrapInfo = FindFormatArgWrapInfo(expr.formatArgWrapKind)){
            out.append(wrapInfo->cppPrefix.data(), wrapInfo->cppPrefix.size());
            emitExprImpl(out, expr, false, nextMask);
            out.append(wrapInfo->cppSuffix.data(), wrapInfo->cppSuffix.size());
        }
        else{
            emitExprImpl(out, expr, false, nextMask);
        }
        return;
    }

    if((suppressWrapMask & s_SuppressSimdResult) == 0u && expr.wrapInSimdResult){
        const MStringView resultPrefix = IsDoubleSimdType(expr.resolvedSimdType) ? CodegenSymbols::s_SimdResultDouble : CodegenSymbols::s_SimdResultSingle;
        out.append(resultPrefix.data(), resultPrefix.size());
        emitExprImpl(out, expr, false, suppressWrapMask | s_SuppressSimdResult);
        out.append(" }");
        return;
    }

    if((suppressWrapMask & s_SuppressNotNull) == 0u && expr.wrapInNotNull){
        out.append("::MakeNotNull(::AddressOf(");
        emitExprImpl(out, expr, false, suppressWrapMask | s_SuppressNotNull);
        out.append("))");
        return;
    }

    if((suppressWrapMask & s_SuppressFuncType) == 0u && expr.wrapInFuncType && expr.kind == ExprKind::Lambda){
        m_typeEmitter.emitTypeCpp(out, *expr.wrapInFuncType, true);
        out.push_back('(');
        emitExprImpl(out, expr, false, suppressWrapMask | s_SuppressFuncType);
        out.push_back(')');
        return;
    }

    if((suppressWrapMask & s_SuppressAdaptToTChar) == 0u && expr.adaptToTChar && expr.kind != ExprKind::StringLiteral){
        out.append("::ConvertString(");
        emitExprImpl(out, expr, false, suppressWrapMask | s_SuppressAdaptToTChar);
        out.push_back(')');
        return;
    }

    if((suppressWrapMask & s_SuppressAdaptToByteView) == 0u && expr.adaptToByteView){
        const MStringView excSpec = lambdaExceptionSpec();
        const MStringView byteViewCpp = BuiltinTypeSemantics::BinaryByteViewCppName();
        out.append("([](const auto& __adhd_bytes)");
        out.append(excSpec.data(), excSpec.size());
        out.append("{ if constexpr(requires{ __adhd_bytes.data(); __adhd_bytes.size(); }){ return ");
        out.append(byteViewCpp.data(), byteViewCpp.size());
        out.append("{ reinterpret_cast<const ");
        out.append(CodegenSymbols::s_ByteCppType.data(), CodegenSymbols::s_ByteCppType.size());
        out.append("*>(__adhd_bytes.data()), __adhd_bytes.size() * sizeof(*__adhd_bytes.data()) }; }else{ const ");
        const MStringView svCpp = BuiltinTypeSemantics::StringViewCppName();
        out.append(svCpp.data(), svCpp.size());
        out.append(" __adhd_sv(__adhd_bytes); return ");
        out.append(byteViewCpp.data(), byteViewCpp.size());
        out.append("{ reinterpret_cast<const ");
        out.append(CodegenSymbols::s_ByteCppType.data(), CodegenSymbols::s_ByteCppType.size());
        out.append("*>(__adhd_sv.data()), __adhd_sv.size() }; } }(");
        emitExprImpl(out, expr, false, suppressWrapMask | s_SuppressAdaptToByteView);
        out.append("))");
        return;
    }

    if(expr.moveAtLastUse){
        if(m_cpuRunnerGroupSharedRemap && expr.resolvedLocalDecl){
            if(const auto it = m_cpuRunnerGroupSharedRemap->find(expr.resolvedLocalDecl); it != m_cpuRunnerGroupSharedRemap->end()){
                out.append(it->second.data(), it->second.size());
                return;
            }
        }
        out.append("::Move(");
        if(m_noexceptLocalSubstitutions){
            if(const auto it = m_noexceptLocalSubstitutions->find(expr.text); it != m_noexceptLocalSubstitutions->end()){
                out.append(it->second.data(), it->second.size());
                out.push_back(')');
                return;
            }
        }
        out.append(expr.text.data(), expr.text.size());
        out.push_back(')');
        return;
    }

    if((suppressWrapMask & s_SuppressDirectSimdReg) == 0u && isDirectSimdRegExpr(expr)){
        emitSimdRegExpr(out, expr, expr.resolvedSimdType);
        return;
    }

    if(tryEmitScalarFloatExpr(out, expr))
        return;

    if(m_noexceptSubexprSubstitutions){
        if(const auto it = m_noexceptSubexprSubstitutions->find(&expr); it != m_noexceptSubexprSubstitutions->end()){
            if(expr.derefNotNull)
                out.append("(*");
            out.append(it->second.data(), it->second.size());
            if(expr.derefNotNull)
                out.push_back(')');
            return;
        }
    }

    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::BoolLiteral:{
        out.append(expr.text.data(), expr.text.size());
        break;
    }
    case ExprKind::HalfLiteral:{
        out.append("::Float16(");
        MStringView litText = expr.text;
        if(!litText.empty() && (litText.back() == 'h' || litText.back() == 'H')){
            out.append(litText.data(), litText.size() - 1u);
            out.push_back('f');
        }
        else{
            out.append(litText.data(), litText.size());
        }
        out.push_back(')');
        break;
    }
    case ExprKind::Identifier:{
        if(m_cpuRunnerGroupSharedRemap && expr.resolvedLocalDecl){
            if(const auto it = m_cpuRunnerGroupSharedRemap->find(expr.resolvedLocalDecl); it != m_cpuRunnerGroupSharedRemap->end()){
                if(expr.derefNotNull)
                    out.append("(*");
                out.append(it->second.data(), it->second.size());
                if(expr.derefNotNull)
                    out.push_back(')');
                break;
            }
        }
        if(m_noexceptLocalSubstitutions){
            if(const auto it = m_noexceptLocalSubstitutions->find(expr.text); it != m_noexceptLocalSubstitutions->end()){
                if(expr.derefNotNull)
                    out.append("(*");
                out.append(it->second.data(), it->second.size());
                if(expr.derefNotNull)
                    out.push_back(')');
                break;
            }
        }
        if(expr.derefNotNull){
            out.append("(*");
            out.append(expr.text.data(), expr.text.size());
            out.push_back(')');
        }
        else{
            if(const BuiltinGlobalConstantInfo* globalConst = expr.isBuiltinConstant ? FindBuiltinGlobalConstant(expr.text) : nullptr)
                out.append(globalConst->cppExportName.data(), globalConst->cppExportName.size());
            else if(!expr.resolvedCppExportName.empty())
                out.append(expr.resolvedCppExportName.data(), expr.resolvedCppExportName.size());
            else if(expr.isNamespaceScopedSymbol || !expr.resolvedCppNamespace.empty())
                m_typeEmitter.appendQualifiedName(out, expr.resolvedCppNamespace, expr.text);
            else
                out.append(expr.text.data(), expr.text.size());
        }
        break;
    }
    case ExprKind::StringLiteral:{
        if(expr.adaptToTChar){
            out.append("FOUNDATION_TEXT(\"");
            out.append(expr.text.data(), expr.text.size());
            out.append("\")");
        }
        else{
            out.push_back('"');
            out.append(expr.text.data(), expr.text.size());
            out.push_back('"');
        }
        break;
    }
    case ExprKind::ThisMember:{
        if(expr.text.empty()){
            out.append("(*this)");
        }
        else if(expr.derefNotNull){
            out.append("(*this->");
            out.append(expr.text.data(), expr.text.size());
            out.push_back(')');
        }
        else{
            out.append("this->");
            out.append(expr.text.data(), expr.text.size());
        }
        break;
    }
    case ExprKind::MemberAccess:{
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && expr.lhs->callTemplateArgs.empty() && !expr.derefNotNull && !expr.isPointerMemberAccess && !m_symbols.findGlobalConstant(expr.lhs->text)){
            MStringView targetTypeName = expr.lhs->text;
            if(!m_activeTemplateParams.empty()){
                const usize cnt = m_activeTemplateParams.size() < m_activeTemplateArgs.size() ? m_activeTemplateParams.size() : m_activeTemplateArgs.size();
                for(usize i = 0u; i < cnt; ++i){
                    if(m_activeTemplateParams[i].name == targetTypeName && m_activeTemplateArgs[i].type){
                        const TypeRef* unw = m_symbols.unwrapTypeAlias(m_activeTemplateArgs[i].type);
                        targetTypeName = unw ? unw->name : m_activeTemplateArgs[i].type->name;
                        break;
                    }
                }
            }
            const MStringView resolvedBaseType = m_symbols.resolveBaseTypeName(targetTypeName);
            MStringView limitSuffix;
            if(BuiltinTypeSemantics::IsNumericScalarType(resolvedBaseType) && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text, &limitSuffix)){
                const MStringView limitType = (resolvedBaseType == BuiltinTypeSemantics::Float16ScalarTypeName())
                    ? MStringView("Float16")
                    : resolvedBaseType;
                out.append("::Limit<::");
                out.append(limitType.data(), limitType.size());
                out.append(limitSuffix.data(), limitSuffix.size());
                break;
            }
        }
        u32 lane = 0u;
        if(!expr.isMutArg && expr.lhs && SymbolTable::IsSimdRegisterVectorType(expr.lhs->resolvedSimdType) && IsSingleSwizzleLane(expr.text, lane)){
            emitSimdLaneGetExpr(out, *expr.lhs, lane, nullptr);
            break;
        }
        if(expr.derefNotNull)
            out.append("(*(");
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        if(expr.isPointerMemberAccess)
            out.append("->");
        else
            out.push_back('.');
        const MStringView memberText = !expr.resolvedCppExportName.empty() ? expr.resolvedCppExportName : expr.text;
        out.append(memberText.data(), memberText.size());
        if(expr.derefNotNull)
            out.append("))");
        break;
    }
    case ExprKind::ScopeAccess:{
        if(expr.isBuiltinConstant && expr.scopeChain.size() == 2u){
            if(const BuiltinGlobalConstantInfo* scopedConst = FindBuiltinScopedConstant(expr.scopeChain[0], expr.scopeChain[1])){
                out.append(scopedConst->cppExportName.data(), scopedConst->cppExportName.size());
                break;
            }
        }
        if(expr.scopeChain.size() == 2u && !m_symbols.findEnum(expr.scopeChain[0])){
            if(const BuiltinEnumInfo* builtinEnum = FindBuiltinEnum(expr.scopeChain[0])){
                out.append(builtinEnum->cppScopeName.data(), builtinEnum->cppScopeName.size());
                out.append("::");
                out.append(expr.scopeChain[1].data(), expr.scopeChain[1].size());
                break;
            }
        }
        if(!expr.resolvedCppExportName.empty()){
            out.append(expr.resolvedCppExportName.data(), expr.resolvedCppExportName.size());
            break;
        }
        for(usize i = 0u; i < expr.scopeChain.size(); ++i){
            if(i > 0u)
                out.append("::");
            if(i == 0u)
                m_typeEmitter.appendQualifiedName(out, expr.resolvedCppNamespace, expr.scopeChain[i]);
            else
                out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
        }
        break;
    }
    case ExprKind::Index:{
        if(!expr.isMutArg && expr.lhs && expr.rhs && SymbolTable::IsSimdRegisterVectorType(expr.lhs->resolvedSimdType)){
            u32 staticLane = 0u;
            if(SimdExpressionAnalysis::TryMatchConstLaneIndex(*expr.rhs, staticLane))
                emitSimdLaneGetExpr(out, *expr.lhs, staticLane, nullptr);
            else
                emitSimdLaneGetExpr(out, *expr.lhs, 0u, expr.rhs);
            break;
        }
        const b8 closeStringByteAccess = __hidden_adhd_source_emitter_expr::EmitStringByteAccessPrefix(out, expr);
        if(expr.derefNotNull)
            out.append("(*(");
        if(expr.useAdhdMapIndex){
            out.append("(::AdhdMapIndex(");
            if(expr.lhs)
                emitExpr(out, *expr.lhs);
            out.append(", ");
            if(expr.rhs)
                emitExpr(out, *expr.rhs);
            out.append("))");
        }
        else{
            if(expr.lhs)
                emitExpr(out, *expr.lhs);
            if(expr.isMatrixRowIndex)
                out.append((expr.lhs && SymbolTable::IsSimdRegisterMatrixType(expr.lhs->resolvedSimdType)) ? ".v[" : ".rows[");
            else if(expr.isVectorRawIndex)
                out.append(".raw[");
            else
                out.push_back('[');
            if(expr.rhs)
                emitExpr(out, *expr.rhs);
            out.push_back(']');
        }
        if(expr.derefNotNull)
            out.append("))");
        if(closeStringByteAccess)
            out.push_back(')');
        break;
    }
    case ExprKind::Call:{
        if((expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConstId || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConst) && expr.resolvedVkConstDecl){
            const Stmt& gc = *expr.resolvedVkConstDecl;
            if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConstId){
                AppendUnsignedDecimal(out, gc.vkConstantId);
                out.push_back('u');
                break;
            }
            const TypeRef* effType = (gc.varType && !gc.varType->isAuto) ? gc.varType : gc.inferredAutoType;
            const MStringView factoryName = MapVkSpecConstFactoryName(effType, m_symbols);
            const MStringView castType = MapVkSpecConstCppTypeName(effType, m_symbols);
            if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                m_typeEmitter.emitTypeCpp(out, *expr.callTemplateArgs[0].type);
            else
                out.append("::NWB::Core::ShaderSpecialization");
            out.append("::").append(factoryName.data(), factoryName.size()).push_back('(');
            AppendUnsignedDecimal(out, gc.vkConstantId);
            out.append("u, static_cast<").append(castType.data(), castType.size()).append(">(");
            if(expr.arguments.size() >= 2u && expr.arguments[1])
                emitExpr(out, *expr.arguments[1]);
            else if(gc.expr)
                m_typeEmitter.emitConstantExprCpp(out, *gc.expr);
            else
                out.append("0");
            out.append("))");
            break;
        }
        if(expr.materialIntrinsicKind != Expr::MaterialIntrinsicKind::None){
            switch(expr.materialIntrinsicKind){
            case Expr::MaterialIntrinsicKind::LayoutHash:
            case Expr::MaterialIntrinsicKind::ConstantByteSize:
            case Expr::MaterialIntrinsicKind::MutableByteSize:{
                if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                    m_typeEmitter.emitTypeCpp(out, *expr.callTemplateArgs[0].type);
                if(expr.materialIntrinsicKind == Expr::MaterialIntrinsicKind::LayoutHash)
                    out.append("::s_MaterialTypedLayoutHash");
                else if(expr.materialIntrinsicKind == Expr::MaterialIntrinsicKind::ConstantByteSize)
                    out.append("::s_MaterialConstantByteSize");
                else
                    out.append("::s_MaterialMutableByteSize");
                break;
            }
            case Expr::MaterialIntrinsicKind::PackConstant:
            case Expr::MaterialIntrinsicKind::PackMutable:{
                out.push_back('(');
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append(expr.materialIntrinsicKind == Expr::MaterialIntrinsicKind::PackConstant ? ").packConstantBytes(" : ").packMutableBytes(");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.push_back(')');
                break;
            }
            case Expr::MaterialIntrinsicKind::UnpackConstant:
            case Expr::MaterialIntrinsicKind::UnpackMutable:{
                out.push_back('(');
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.append(expr.materialIntrinsicKind == Expr::MaterialIntrinsicKind::UnpackConstant ? ").unpackConstantBytes(" : ").unpackMutableBytes(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.push_back(')');
                break;
            }
            case Expr::MaterialIntrinsicKind::PackMutablePatch:{
                out.push_back('(');
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append(").packMutablePatch(");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.append(", ");
                if(expr.arguments.size() >= 3u && expr.arguments[2])
                    emitExpr(out, *expr.arguments[2]);
                out.push_back(')');
                break;
            }
            default:
                break;
            }
            break;
        }
        if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::RegisterCpuInterface
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::UnregisterCpuInterface
            || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::ClearCpuInterface){
            if(!expr.resolvedDispatchInterface)
                break;
            const InterfaceDecl& iface = *expr.resolvedDispatchInterface;
            MString ifaceCpp(m_arena);
            if(!iface.cppExportName.empty())
                ifaceCpp.append(iface.cppExportName.data(), iface.cppExportName.size());
            else
                m_typeEmitter.appendQualifiedName(ifaceCpp, iface.cppNamespace, iface.name);

            out.append("::GpuCpuInterfaceDispatchRegistry<").append(ifaceCpp).append(">::");
            if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::RegisterCpuInterface && expr.resolvedDispatchImplClass){
                const ClassDecl& implCls = *expr.resolvedDispatchImplClass;
                MString implCpp(m_arena);
                if(!implCls.cppExportName.empty())
                    implCpp.append(implCls.cppExportName.data(), implCls.cppExportName.size());
                else
                    m_typeEmitter.appendQualifiedName(implCpp, implCls.cppNamespace, implCls.name);
                out.append("RegisterStatic<").append(implCpp).append(">(static_cast<::u32>(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append("))");
            }
            else if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::UnregisterCpuInterface){
                out.append("Unregister(static_cast<::u32>(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append("))");
            }
            else{
                out.append("Clear()");
            }
            break;
        }
        if(expr.isGpuDispatchInterface() && expr.resolvedDispatchInterface && expr.resolvedCallee){
            const InterfaceDecl& iface = *expr.resolvedDispatchInterface;
            const MethodDecl& dispMethod = *expr.resolvedCallee;
            const b8 isVoidReturn = !dispMethod.returnType || m_symbols.resolveBaseTypeName(dispMethod.returnType->name) == BuiltinTypeSemantics::VoidTypeName();

            MString ifaceCpp(m_arena);
            if(!iface.cppExportName.empty())
                ifaceCpp.append(iface.cppExportName.data(), iface.cppExportName.size());
            else
                m_typeEmitter.appendQualifiedName(ifaceCpp, iface.cppNamespace, iface.name);

            MString retCpp(m_arena);
            if(isVoidReturn)
                retCpp.append("void");
            else
                m_typeEmitter.emitTypeCpp(retCpp, *dispMethod.returnType);

            out.append("([&]()").append(lambdaExceptionSpec()).append(" -> ").append(retCpp).append("{ ");
            out.append("const ::u32 __adhd_disp_id = static_cast<::u32>(");
            if(expr.lhs && expr.lhs->lhs && !expr.lhs->lhs->arguments.empty() && expr.lhs->lhs->arguments[0])
                emitExpr(out, *expr.lhs->lhs->arguments[0]);
            out.append("); ");

            const ResolvedInterfaceDispatchTable* matchedTable = nullptr;
            if(const TranslationUnit* const activeUnit = m_lineTracker.unit()){
                for(const ResolvedInterfaceDispatchTable& table : activeUnit->interfaceDispatchTables){
                    if(table.iface == &iface && !table.entries.empty()){
                        matchedTable = &table;
                        break;
                    }
                }
            }

            const auto emitForwardedDispatchArgs = [&](){
                out.push_back('(');
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        emitExpr(out, *expr.arguments[i]);
                }
                out.push_back(')');
            };

            if(matchedTable){
                out.append("switch(__adhd_disp_id){ ");
                for(const ResolvedInterfaceDispatchEntry& entry : matchedTable->entries){
                    if(!entry.implClass)
                        continue;
                    const ClassDecl& implCls = *entry.implClass;
                    MString implCpp(m_arena);
                    if(!implCls.cppExportName.empty())
                        implCpp.append(implCls.cppExportName.data(), implCls.cppExportName.size());
                    else
                        m_typeEmitter.appendQualifiedName(implCpp, implCls.cppNamespace, implCls.name);
                    out.append("case ");
                    AppendUnsignedDecimal(out, entry.dispatchId);
                    out.append("u:{ const ").append(implCpp).append(" __adhd_impl{}; ");
                    if(!isVoidReturn)
                        out.append("return ");
                    out.append("__adhd_impl.").append(dispMethod.name);
                    emitForwardedDispatchArgs();
                    out.append("; ");
                    if(isVoidReturn)
                        out.append("return; ");
                    out.append("} ");
                }
                out.append("default: break; } ");
            }

            out.append("if(const auto* const __adhd_disp = ::GpuCpuInterfaceDispatchRegistry<").append(ifaceCpp).append(">::Find(__adhd_disp_id))");
            if(!isVoidReturn)
                out.append(" return ");
            else
                out.append("{ ");
            out.append("__adhd_disp->").append(dispMethod.name);
            emitForwardedDispatchArgs();
            out.append("; ");
            if(isVoidReturn)
                out.append("return; } ");
            else{
                out.append("return ");
                if(expr.lhs && expr.lhs->lhs && expr.lhs->lhs->arguments.size() >= 2u && expr.lhs->lhs->arguments[1])
                    emitExpr(out, *expr.lhs->lhs->arguments[1]);
                out.append("; ");
            }
            out.append("}())");
            break;
        }
        if(expr.isGpuLoadMaterial() && expr.resolvedMaterialInterface){
            const ClassDecl& iface = *expr.resolvedMaterialInterface;
            auto findRunnerHelperIdx = [&](const MethodDecl* const targetFn)noexcept -> usize{
                if(!m_inGpuCpuRunner || !m_cpuRunnerHelpers || !targetFn)
                    return m_cpuRunnerHelpers ? m_cpuRunnerHelpers->size() : 0u;
                for(usize hi = 0u; hi < m_cpuRunnerHelpers->size(); ++hi){
                    if((*m_cpuRunnerHelpers)[hi] == targetFn)
                        return hi;
                }
                return m_cpuRunnerHelpers->size();
            };

            TypeRef ifaceRef(m_arena);
            ifaceRef.name = iface.name;
            const b8 ifaceHasGpuHandles = m_inGpuCpuRunner
                && GpuPartitionAnalyzer::ContainsGpuHandleField(ifaceRef, m_symbols, false);

            MVector<ParseError> unusedErrors(m_arena);
            ExtractedMaterialInterface extracted(m_arena);
            MaterialMetadataExtractor::ResolvedMaterialBindings bindings;
            b8 usesRunnerHelper = false;
            if(m_inGpuCpuRunner
                && MaterialMetadataExtractor::ExtractInterface(iface, m_symbols, m_arena, extracted, unusedErrors)
                && MaterialMetadataExtractor::ResolveMaterialBindings(m_symbols, bindings)){
                usesRunnerHelper = ifaceHasGpuHandles;
                if(!usesRunnerHelper && m_cpuRunnerHelpers && !m_cpuRunnerHelpers->empty()){
                    if(extracted.hasMutableBlocks && expr.arguments.size() == 1u && findRunnerHelperIdx(bindings.instanceLoader) < m_cpuRunnerHelpers->size())
                        usesRunnerHelper = true;
                    for(const ExtractedMaterialBlock& blk : extracted.blocks){
                        if(usesRunnerHelper)
                            break;
                        for(const ExtractedMaterialField& field : blk.fields){
                            const MethodDecl* loadFn = MaterialMetadataExtractor::FindMaterialFieldLoader(m_symbols, bindings, blk.blockClass, field.fieldType);
                            if(findRunnerHelperIdx(loadFn) < m_cpuRunnerHelpers->size()){
                                usesRunnerHelper = true;
                                break;
                            }
                        }
                    }
                }
            }

            if(usesRunnerHelper){
                MString ifaceCpp(m_arena);
                if(m_inGpuCpuRunner)
                    emitCpuRunnerTypeCpp(ifaceCpp, ifaceRef, true);
                else if(!iface.cppExportName.empty())
                    ifaceCpp.append(iface.cppExportName.data(), iface.cppExportName.size());
                else
                    m_typeEmitter.appendQualifiedName(ifaceCpp, iface.cppNamespace, iface.name);

                auto emitLoaderCall = [&](const MethodDecl* const loadFn, const MStringView argsTail){
                    const usize helperIndex = findRunnerHelperIdx(loadFn);
                    if(loadFn && helperIndex < (m_cpuRunnerHelpers ? m_cpuRunnerHelpers->size() : 0u)){
                        emitCpuRunnerHelperCall(out, helperIndex, *loadFn, argsTail, {});
                    }
                    else if(loadFn){
                        if(!loadFn->cppExportName.empty())
                            out.append(loadFn->cppExportName.data(), loadFn->cppExportName.size());
                        else
                            m_typeEmitter.appendQualifiedName(out, loadFn->cppNamespace, loadFn->name);
                        out.push_back('(');
                        out.append(argsTail.data(), argsTail.size());
                        out.push_back(')');
                    }
                };

                const b8 hasArg2 = (expr.arguments.size() == 2u) && extracted.hasMutableBlocks;
                out.append("([&](const auto& material");
                if(hasArg2)
                    out.append(", const auto& instance");
                out.append(")").append(lambdaExceptionSpec()).append(" -> ").append(ifaceCpp).append("{ ");
                out.append(ifaceCpp).append(" __adhd_mat{}; ");
                if(extracted.hasMutableBlocks && !hasArg2 && bindings.instanceLoader){
                    out.append("const auto instance = ");
                    emitLoaderCall(bindings.instanceLoader, "material");
                    out.append("; ");
                }
                for(const ExtractedMaterialBlock& blk : extracted.blocks){
                    out.append("decltype(__adhd_mat.").append(blk.name).append(") __adhd_blk_").append(blk.name).append("{}; ");
                    for(const ExtractedMaterialField& field : blk.fields){
                        const b8 isConstBlk = (blk.blockClass == MaterialBlockClassKind::MaterialConstant);
                        const MethodDecl* loadFn = MaterialMetadataExtractor::FindMaterialFieldLoader(m_symbols, bindings, blk.blockClass, field.fieldType);
                        const u32 absOffset = blk.storageByteBegin + field.offset;
                        MString argsTail(m_arena);
                        argsTail.append("material, ");
                        if(!isConstBlk && extracted.hasMutableBlocks)
                            argsTail.append("instance, ");
                        AppendUnsignedDecimal(argsTail, absOffset);
                        argsTail.push_back('u');
                        out.append("__adhd_blk_").append(blk.name).push_back('.');
                        out.append(field.name.data(), field.name.size()).append(" = ");
                        if(MaterialMetadataExtractor::IsResourceFieldType(field.fieldType) && field.decl && field.decl->type){
                            if(m_inGpuCpuRunner){
                                out.append("([](const auto __adhd_slot)").append(lambdaExceptionSpec())
                                    .append("{ using __AdhdFieldT = decltype(__adhd_blk_").append(blk.name).push_back('.');
                                out.append(field.name.data(), field.name.size()).append("); ");
                                out.append("if constexpr(::std::is_constructible_v<__AdhdFieldT, decltype(__adhd_slot)>){ return __AdhdFieldT(__adhd_slot); }else{ (void)__adhd_slot; return __AdhdFieldT{}; } }(");
                                emitLoaderCall(loadFn, MStringView(argsTail.data(), argsTail.size()));
                                out.append(")); ");
                            }
                            else{
                                m_typeEmitter.emitTypeCpp(out, *field.decl->type);
                                out.push_back('(');
                                emitLoaderCall(loadFn, MStringView(argsTail.data(), argsTail.size()));
                                out.append("); ");
                            }
                        }
                        else{
                            emitLoaderCall(loadFn, MStringView(argsTail.data(), argsTail.size()));
                            out.append("; ");
                        }
                    }
                    out.append("__adhd_mat.").append(blk.name).append(" = __adhd_blk_").append(blk.name).append("; ");
                }
                out.append("return __adhd_mat; }(");
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        emitExpr(out, *expr.arguments[i]);
                }
                out.append("))");
                break;
            }

            out.append("__adhd_material_load_");
            out.append(iface.name.data(), iface.name.size());
            out.push_back('(');
            for(usize i = 0u; i < expr.arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(expr.arguments[i])
                    emitExpr(out, *expr.arguments[i]);
            }
            out.push_back(')');
            break;
        }
        if(expr.gpuKernelCallKind != Expr::GpuKernelCallKind::None && (expr.resolvedGpuKernel || expr.resolvedGpuPipeline)){
            const MethodDecl* kernel = expr.resolvedGpuKernel;
            const ClassDecl* pipeline = expr.resolvedGpuPipeline;
            const usize targetArgIdx = expr.isGpuTargetArg0() ? 0u : 1u;
            const Expr* const targetIdent = (targetArgIdx < expr.arguments.size()) ? expr.arguments[targetArgIdx] : nullptr;
            const b8 isTemplatedTarget = (kernel && !kernel->templateParams.empty()) || (pipeline && !pipeline->templateParams.empty());
            const Expr::GpuKernelCallKind::Enum kind = expr.gpuKernelCallKind;

            MString gpuTargetQual(m_arena);
            if(kernel){
                MString kernelStructName(m_arena);
                kernelStructName.append(kernel->name.data(), kernel->name.size());
                kernelStructName.append(
                    (kind == Expr::GpuKernelCallKind::VariantName && isTemplatedTarget && (!targetIdent || targetIdent->callTemplateArgs.empty()))
                        ? "GpuKernelVariants"
                        : "GpuKernel"
                );
                m_typeEmitter.appendQualifiedName(gpuTargetQual, kernel->cppNamespace, MStringView(kernelStructName.data(), kernelStructName.size()));
            }
            else{
                MString pipeStructName(m_arena);
                pipeStructName.append(pipeline->name.data(), pipeline->name.size());
                if(kind == Expr::GpuKernelCallKind::VariantName && isTemplatedTarget && (!targetIdent || targetIdent->callTemplateArgs.empty()))
                    pipeStructName.append("Variants");
                m_typeEmitter.appendQualifiedName(gpuTargetQual, pipeline->cppNamespace, MStringView(pipeStructName.data(), pipeStructName.size()));
            }
            if(targetIdent && !targetIdent->callTemplateArgs.empty())
                m_typeEmitter.emitTypeArgListCpp(gpuTargetQual, targetIdent->callTemplateArgs);
            if(kind == Expr::GpuKernelCallKind::ParamsByteSize){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append("::s_ParamsByteSize");
                break;
            }
            if(kind == Expr::GpuKernelCallKind::PipelineStateKey){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append("::s_StateKey");
                break;
            }
            const Expr::GpuKernelCallKindDesc& kindDesc = Expr::GetGpuKernelCallKindDesc(kind);
            if(kindDesc.isPipelineStateBuilder){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append(kindDesc.baseMethodName.data(), kindDesc.baseMethodName.size());
                if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                    m_typeEmitter.emitTypeCpp(out, *expr.callTemplateArgs[0].type);
                out.append(">()");
                break;
            }
            if(kind == Expr::GpuKernelCallKind::ShaderId){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                if(kernel){
                    out.append("::s_ShaderAssetId");
                }
                else{
                    const MStringView stageName = (expr.arguments.size() >= 2u && expr.arguments[1]) ? expr.arguments[1]->text : MStringView("vertex");
                    out.append("::s_");
                    ShaderMetadataExtractor::AppendCapitalizedStageName(out, stageName);
                    out.append("ShaderAssetId");
                }
                break;
            }
            if(kind == Expr::GpuKernelCallKind::WaveSize){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                if(kernel){
                    out.append("::s_WaveSize");
                }
                else{
                    const MStringView stageName = (expr.arguments.size() >= 2u && expr.arguments[1]) ? expr.arguments[1]->text : MStringView("compute");
                    out.append("::s_");
                    ShaderMetadataExtractor::AppendCapitalizedStageName(out, stageName);
                    out.append("WaveSize");
                }
                break;
            }
            if(kind == Expr::GpuKernelCallKind::BuildSpecializations){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append("::BuildSpecializations<");
                if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                    m_typeEmitter.emitTypeCpp(out, *expr.callTemplateArgs[0].type);
                out.append(">(");
                if(expr.arguments.size() > 1u){
                    MVector<const Stmt*> specConsts(m_arena);
                    const MethodDecl* const effKernel = (expr.resolvedGpuTemplateInst && expr.resolvedGpuTemplateInst->concreteKernel)
                        ? expr.resolvedGpuTemplateInst->concreteKernel
                        : kernel;
                    const ClassDecl* const effPipeline = (expr.resolvedGpuTemplateInst && expr.resolvedGpuTemplateInst->concretePipeline)
                        ? expr.resolvedGpuTemplateInst->concretePipeline
                        : pipeline;
                    GpuPartitionAnalyzer::CollectReferencedVkConstantDecls(effKernel, effPipeline, m_symbols, m_arena, specConsts);
                    out.append(gpuTargetQual.data(), gpuTargetQual.size());
                    out.append("::SpecConstants{ ");
                    for(usize si = 0u; si < specConsts.size() && (1u + si) < expr.arguments.size(); ++si){
                        if(si > 0u)
                            out.append(", ");
                        const Stmt* const gc = specConsts[si];
                        const TypeRef* effType = (gc && gc->varType && !gc->varType->isAuto) ? gc->varType : (gc ? gc->inferredAutoType : nullptr);
                        const MStringView castType = MapVkSpecConstCppTypeName(effType, m_symbols);
                        out.append("static_cast<").append(castType.data(), castType.size()).append(">(");
                        if(expr.arguments[1u + si])
                            emitExpr(out, *expr.arguments[1u + si]);
                        out.push_back(')');
                    }
                    out.append(" }");
                }
                out.push_back(')');
                break;
            }
            if(kind == Expr::GpuKernelCallKind::VariantName){
                const MStringView fnName = expr.gpuVariantStageName.empty() ? MStringView("VariantName") : expr.gpuVariantStageName;
                const usize firstAxisIdx = expr.gpuVariantStageName.empty() ? 1u : 2u;
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append("::").append(fnName.data(), fnName.size()).push_back('(');
                for(usize ai = firstAxisIdx; ai < expr.arguments.size(); ++ai){
                    if(ai > firstAxisIdx)
                        out.append(", ");
                    if(expr.arguments[ai])
                        emitExpr(out, *expr.arguments[ai]);
                }
                out.push_back(')');
                break;
            }
            if(kind == Expr::GpuKernelCallKind::BuildVertexAttributes){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append("::BuildVertexAttributes<");
                if(expr.callTemplateArgs.size() >= 2u && expr.callTemplateArgs[0].type && expr.callTemplateArgs[1].type){
                    m_typeEmitter.emitTypeCpp(out, *expr.callTemplateArgs[0].type);
                    out.append(", ");
                    m_typeEmitter.emitTypeCpp(out, *expr.callTemplateArgs[1].type);
                }
                out.append(">(");
                if(expr.arguments.size() >= 2u && expr.arguments[1]){
                    out.append("static_cast<::u32>(");
                    emitExpr(out, *expr.arguments[1]);
                    out.push_back(')');
                }
                out.push_back(')');
                break;
            }
            const b8 isCpuRunKind = (kind == Expr::GpuKernelCallKind::RunCpu || kind == Expr::GpuKernelCallKind::RunCpuParallel);
            const Expr* const cmdExpr = !expr.isGpuTargetArg0() && !expr.arguments.empty() ? expr.arguments[0] : nullptr;

            const MethodDecl* const effectiveKernel = (expr.resolvedGpuTemplateInst && expr.resolvedGpuTemplateInst->concreteKernel)
                ? expr.resolvedGpuTemplateInst->concreteKernel
                : kernel;
            const ClassDecl* const effectivePipeline = (expr.resolvedGpuTemplateInst && expr.resolvedGpuTemplateInst->concretePipeline)
                ? expr.resolvedGpuTemplateInst->concretePipeline
                : pipeline;
            const Span<const TemplateParamDecl> targetTmplParams = kernel
                ? Span<const TemplateParamDecl>(kernel->templateParams.data(), kernel->templateParams.size())
                : Span<const TemplateParamDecl>(pipeline->templateParams.data(), pipeline->templateParams.size());
            const Span<const TypeArg> targetTmplArgs = (targetIdent && !targetIdent->callTemplateArgs.empty())
                ? Span<const TypeArg>(targetIdent->callTemplateArgs.data(), targetIdent->callTemplateArgs.size())
                : Span<const TypeArg>{};
            const auto substituteOuterDependentParamType = [&](const TypeRef* const paramType) -> const TypeRef*{
                if(!paramType || expr.resolvedGpuTemplateInst != nullptr || targetTmplParams.empty() || targetTmplArgs.empty())
                    return paramType;
                return m_symbols.substituteTypeParams(*paramType, targetTmplParams, targetTmplArgs);
            };

            MVector<GpuPipelineMergedParam> paramMeta(m_arena);
            if(effectiveKernel){
                for(const ParamDecl& kp : effectiveKernel->params){
                    const TypeRef* kpType = substituteOuterDependentParamType(kp.type);
                    const TypeRef* kpUnw = kpType ? m_symbols.unwrapTypeAlias(kpType) : nullptr;
                    const MStringView kpBase = kpUnw ? m_symbols.resolveBaseTypeName(kpUnw->name) : MStringView{};
                    paramMeta.push_back(GpuPipelineMergedParam{
                        kp.mode,
                        kpType,
                        kp.name,
                        kp.span,
                        BuiltinTypeSemantics::ClassifyGpuHandleType(kpBase),
                        kp.isRowMajor,
                        kp.isGloballyCoherent
                    });
                }
            }
            else if(effectivePipeline){
                if(isCpuRunKind){
                    if(const MethodDecl* computeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, "compute")){
                        for(usize pi = 0u; pi < computeMethod->params.size(); ++pi){
                            const ParamDecl& kp = computeMethod->params[pi];
                            if(!kp.type || GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*effectivePipeline, *computeMethod, pi, kp, m_symbols))
                                continue;
                            const TypeRef* kpType = substituteOuterDependentParamType(kp.type);
                            const TypeRef* kpUnw = kpType ? m_symbols.unwrapTypeAlias(kpType) : nullptr;
                            const MStringView kpBase = m_symbols.resolveBaseTypeName(kpUnw ? kpUnw->name : (kpType ? kpType->name : MStringView{}));
                            paramMeta.push_back(GpuPipelineMergedParam{
                                kp.mode,
                                kpType,
                                kp.name,
                                kp.span,
                                BuiltinTypeSemantics::ClassifyGpuHandleType(kpBase),
                                kp.isRowMajor,
                                kp.isGloballyCoherent
                            });
                        }
                    }
                }
                else{
                    MVector<GpuPipelineMergedParam> merged(m_arena);
                    GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(*effectivePipeline, m_symbols, merged);
                    for(GpuPipelineMergedParam& mp : merged){
                        if(mp.type)
                            mp.type = substituteOuterDependentParamType(mp.type);
                    }
                    if(kind == Expr::GpuKernelCallKind::CollectResources){
                        for(const GpuPipelineMergedParam& mp : merged){
                            if(mp.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*mp.type, m_symbols, false))
                                paramMeta.push_back(mp);
                        }
                    }
                    else{
                        paramMeta = Move(merged);
                    }
                }
            }
            if(effectiveKernel && kind == Expr::GpuKernelCallKind::CollectResources){
                MVector<GpuPipelineMergedParam> filtered(m_arena);
                for(const GpuPipelineMergedParam& mp : paramMeta){
                    if(mp.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*mp.type, m_symbols, false))
                        filtered.push_back(mp);
                }
                paramMeta = Move(filtered);
            }

            const auto classifyOwnedDualArg = [&](const MStringView baseName, const GpuPipelineMergedParam* const meta, b8& outReadOnly, b8& outWriteAll, MStringView& outFallbackSuffix) -> b8{
                if(BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName)){
                    const b8 isOut = (meta && meta->mode == ParamPassingMode::Out);
                    const b8 isMut = (meta && meta->mode == ParamPassingMode::Mut);
                    const b8 wantsBuffer = (meta && meta->handleKind == GpuHandleKind::Buffer);
                    outReadOnly = !isOut && !isMut;
                    outWriteAll = isOut;
                    outFallbackSuffix = wantsBuffer ? MStringView(").gpuBufferHandle()") : MStringView(").gpuSpan()");
                    return true;
                }
                if(BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(baseName)){
                    outReadOnly = meta && meta->handleKind == GpuHandleKind::RawBuffer;
                    outWriteAll = (meta && meta->mode == ParamPassingMode::Out);
                    outFallbackSuffix = outReadOnly ? MStringView(").readOnlyGpuRaw()") : MStringView(").gpuRaw()");
                    return true;
                }
                if(BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(baseName)){
                    outReadOnly = !(meta && BuiltinTypeSemantics::IsGpuWritableHandleKind(meta->handleKind));
                    outWriteAll = (meta && meta->mode == ParamPassingMode::Out);
                    outFallbackSuffix = outReadOnly ? MStringView(").gpuSrv()") : MStringView(").gpuUav()");
                    return true;
                }
                return false;
            };

            const auto argUsesCmdAdaptation = [&](const Expr* const arg, const usize paramIdx) -> b8{
                if(!arg || !arg->cachedTypeRef || isCpuRunKind || expr.isGpuGraphLaunch || cmdExpr == nullptr)
                    return false;
                const TypeRef* unw = m_symbols.unwrapTypeAlias(arg->cachedTypeRef);
                const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : arg->cachedTypeRef->name);
                if(BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName)
                    || BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(baseName)
                    || BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(baseName))
                    return true;
                const GpuPipelineMergedParam* const meta = (paramIdx < paramMeta.size()) ? &paramMeta[paramIdx] : nullptr;
                if(meta != nullptr && meta->mode == ParamPassingMode::In){
                    const b8 isHostContainer = (baseName == "Span" || baseName == "Vector" || baseName == "Array" || baseName == "FixedVector");
                    if(isHostContainer && (meta->handleKind == GpuHandleKind::Span || meta->handleKind == GpuHandleKind::Buffer)){
                        const TypeRef* expUnw = meta->type ? m_symbols.unwrapTypeAlias(meta->type) : nullptr;
                        if(expUnw && expUnw->templateArgs.size() == 1u && expUnw->templateArgs[0].type)
                            return true;
                    }
                    if(isHostContainer && meta->handleKind == GpuHandleKind::RawBuffer)
                        return true;
                    if(meta->handleKind == GpuHandleKind::Constant && baseName != "GpuConstant"){
                        const TypeRef* expUnw = meta->type ? m_symbols.unwrapTypeAlias(meta->type) : nullptr;
                        if(expUnw && expUnw->templateArgs.size() == 1u && expUnw->templateArgs[0].type)
                            return true;
                    }
                }
                return false;
            };

            const auto argUsesGraphDualAdaptation = [&](const Expr* const arg) -> b8{
                if(!arg || !arg->cachedTypeRef || isCpuRunKind || !expr.isGpuGraphLaunch || cmdExpr == nullptr)
                    return false;
                const TypeRef* unw = m_symbols.unwrapTypeAlias(arg->cachedTypeRef);
                const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : arg->cachedTypeRef->name);
                return BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName)
                    || BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(baseName)
                    || BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(baseName);
            };

            const auto emitCmdAdaptedArgInit = [&](const Expr& arg, const usize paramIdx) -> void{
                const GpuPipelineMergedParam* const meta = (paramIdx < paramMeta.size()) ? &paramMeta[paramIdx] : nullptr;
                const TypeRef* unw = m_symbols.unwrapTypeAlias(arg.cachedTypeRef);
                const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : arg.cachedTypeRef->name);
                b8 isReadOnly = false;
                b8 isOut = false;
                MStringView unusedSuffix;
                if(classifyOwnedDualArg(baseName, meta, isReadOnly, isOut, unusedSuffix)){
                    const b8 wantsBuffer = BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName)
                        && meta && meta->handleKind == GpuHandleKind::Buffer;
                    out.push_back('(');
                    emitExpr(out, arg);
                    if(wantsBuffer){
                        if(isReadOnly)
                            out.append(").acquireGpuBufferRead(__adhd_cmd)");
                        else
                            out.append(isOut ? ").acquireGpuBufferWrite(__adhd_cmd, true)" : ").acquireGpuBufferWrite(__adhd_cmd, false)");
                    }
                    else if(isReadOnly){
                        out.append(").acquireGpuRead(__adhd_cmd)");
                    }
                    else{
                        out.append(isOut ? ").acquireGpuWrite(__adhd_cmd, true)" : ").acquireGpuWrite(__adhd_cmd, false)");
                    }
                    return;
                }
                if(meta != nullptr && meta->mode == ParamPassingMode::In){
                    const b8 isHostContainer = (baseName == "Span" || baseName == "Vector" || baseName == "Array" || baseName == "FixedVector");
                    if(isHostContainer && (meta->handleKind == GpuHandleKind::Span || meta->handleKind == GpuHandleKind::Buffer)){
                        const TypeRef* expUnw = m_symbols.unwrapTypeAlias(meta->type);
                        const MStringView uploadFn = (meta->handleKind == GpuHandleKind::Span)
                            ? MStringView("uploadReadOnlySpan<")
                            : MStringView("uploadReadOnlyBuffer<");
                        out.append("([&__adhd_cmd](const auto& __adhd_c)").append(lambdaExceptionSpec()).append("{ return __adhd_cmd");
                        out.append(!m_activeTemplateParams.empty() ? ".template " : ".");
                        out.append(uploadFn.data(), uploadFn.size());
                        m_typeEmitter.emitTypeCpp(out, *expUnw->templateArgs[0].type);
                        out.append(">(");
                        out.append("::Span<const ");
                        m_typeEmitter.emitTypeCpp(out, *expUnw->templateArgs[0].type);
                        out.append(">(__adhd_c.data(), __adhd_c.size())); }(");
                        emitExpr(out, arg);
                        out.append("))");
                        return;
                    }
                    if(isHostContainer && meta->handleKind == GpuHandleKind::RawBuffer){
                        out.append("([&__adhd_cmd](const auto& __adhd_c)").append(lambdaExceptionSpec())
                            .append("{ return __adhd_cmd.uploadReadOnlyRaw(::Span<const ::u8>(__adhd_c.data(), __adhd_c.size())); }(");
                        emitExpr(out, arg);
                        out.append("))");
                        return;
                    }
                    if(meta->handleKind == GpuHandleKind::Constant && baseName != "GpuConstant"){
                        const TypeRef* expUnw = m_symbols.unwrapTypeAlias(meta->type);
                        out.append("__adhd_cmd");
                        out.append(!m_activeTemplateParams.empty() ? ".template uploadConstant<" : ".uploadConstant<");
                        m_typeEmitter.emitTypeCpp(out, *expUnw->templateArgs[0].type);
                        out.append(">(");
                        emitExpr(out, arg);
                        out.push_back(')');
                        return;
                    }
                }
                emitExpr(out, arg);
            };

            auto emitGpuParamArg = [&](const Expr* const arg, const b8 useCpuView, const usize paramIdx, const b8 hasCmdScope, const b8 hasGraphDualScope, const usize rawArgIdx) -> void{
                if(!arg)
                    return;
                if(hasCmdScope && argUsesCmdAdaptation(arg, paramIdx)){
                    out.append("__adhd_gp_");
                    AppendUnsignedDecimal(out, static_cast<u32>(rawArgIdx));
                    return;
                }
                const GpuPipelineMergedParam* const meta = (paramIdx < paramMeta.size()) ? &paramMeta[paramIdx] : nullptr;
                if(hasGraphDualScope && argUsesGraphDualAdaptation(arg)){
                    const TypeRef* unw = m_symbols.unwrapTypeAlias(arg->cachedTypeRef);
                    const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : arg->cachedTypeRef->name);
                    b8 isReadOnly = false;
                    b8 isOut = false;
                    MStringView fallbackSuffix;
                    classifyOwnedDualArg(baseName, meta, isReadOnly, isOut, fallbackSuffix);
                    out.append("(__adhd_gp_");
                    AppendUnsignedDecimal(out, static_cast<u32>(rawArgIdx));
                    out.append(fallbackSuffix.data(), fallbackSuffix.size());
                    return;
                }
                if(arg->cachedTypeRef){
                    const TypeRef* unw = m_symbols.unwrapTypeAlias(arg->cachedTypeRef);
                    const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : arg->cachedTypeRef->name);
                    const auto emitOwnedDualFallback = [&](const b8 wantsReadOnly, const b8 isOut, const MStringView fallbackSuffix){
                        out.push_back('(');
                        emitExpr(out, *arg);
                        if(useCpuView){
                            if(wantsReadOnly)
                                out.append(").acquireCpuRead()");
                            else
                                out.append(isOut ? ").acquireCpuWrite(true)" : ").acquireCpuWrite(false)");
                        }
                        else{
                            out.append(fallbackSuffix.data(), fallbackSuffix.size());
                        }
                    };
                    if(BuiltinTypeSemantics::IsGpuDualSpanTypeName(baseName)
                        || BuiltinTypeSemantics::IsGpuDualBufferTypeName(baseName)
                        || BuiltinTypeSemantics::IsGpuDualTextureCubeTypeName(baseName)
                        || BuiltinTypeSemantics::IsGpuDualAccelStructTypeName(baseName)){
                        out.push_back('(');
                        emitExpr(out, *arg);
                        out.append(useCpuView ? ").cpu" : ").gpu");
                        return;
                    }
                    if(BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName)){
                        const b8 isOut = (meta && meta->mode == ParamPassingMode::Out);
                        const b8 isMut = (meta && meta->mode == ParamPassingMode::Mut);
                        const b8 wantsBuffer = (meta && meta->handleKind == GpuHandleKind::Buffer);
                        emitOwnedDualFallback(!isOut && !isMut, isOut, wantsBuffer ? MStringView(").gpuBufferHandle()") : MStringView(").gpuSpan()"));
                        return;
                    }
                    if(BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(baseName)){
                        const b8 wantsReadOnly = meta && meta->handleKind == GpuHandleKind::RawBuffer;
                        out.push_back('(');
                        emitExpr(out, *arg);
                        if(useCpuView)
                            out.append(wantsReadOnly ? ").readOnlyCpu()" : ").cpu");
                        else
                            out.append(wantsReadOnly ? ").readOnlyGpu()" : ").gpu");
                        return;
                    }
                    if(BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(baseName)){
                        const b8 wantsReadOnly = meta && meta->handleKind == GpuHandleKind::RawBuffer;
                        const b8 isOut = (meta && meta->mode == ParamPassingMode::Out);
                        emitOwnedDualFallback(wantsReadOnly, isOut, wantsReadOnly ? MStringView(").readOnlyGpuRaw()") : MStringView(").gpuRaw()"));
                        return;
                    }
                    if(BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(baseName)){
                        const b8 wantsReadOnly = !(meta && BuiltinTypeSemantics::IsGpuWritableHandleKind(meta->handleKind));
                        const b8 isOut = (meta && meta->mode == ParamPassingMode::Out);
                        emitOwnedDualFallback(wantsReadOnly, isOut, wantsReadOnly ? MStringView(").gpuSrv()") : MStringView(").gpuUav()"));
                        return;
                    }
                }
                emitExpr(out, *arg);
            };
            if(kind == Expr::GpuKernelCallKind::CollectResources){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append("::CollectResources(");
                for(usize i = 1u; i < expr.arguments.size(); ++i){
                    if(i > 1u)
                        out.append(", ");
                    emitGpuParamArg(expr.arguments[i], false, i - 1u, false, false, i);
                }
                out.push_back(')');
                break;
            }
            if(kind == Expr::GpuKernelCallKind::PackParams){
                out.append(gpuTargetQual.data(), gpuTargetQual.size());
                out.append("::Pack(");
                const usize dimCount = kernel ? static_cast<usize>(kernel->gpuKernelDim) : 0u;
                for(usize i = 1u; i < expr.arguments.size(); ++i){
                    if(i > 1u)
                        out.append(", ");
                    if(kernel && (i - 1u) < dimCount){
                        out.append("static_cast<::u32>(");
                        if(expr.arguments[i]) emitExpr(out, *expr.arguments[i]);
                        out.push_back(')');
                    }
                    else{
                        const usize pIdx = kernel ? (i - 1u - dimCount) : (i - 1u);
                        emitGpuParamArg(expr.arguments[i], false, pIdx, false, false, i);
                    }
                }
                out.push_back(')');
                break;
            }

            const MStringView baseMethodName = kindDesc.baseMethodName.empty() ? MStringView("Dispatch") : kindDesc.baseMethodName;
            const MStringView variantMethodName = kindDesc.variantMethodName;
            const b8 isVariant = kindDesc.isVariant;
            const b8 isIndirect = kindDesc.isIndirect();
            const usize indirectScalarCount = kindDesc.indirectScalarCount;
            const usize typedCastArgCount = isIndirect
                ? 0u
                : (kernel ? static_cast<usize>(kernel->gpuKernelDim) : static_cast<usize>(kindDesc.pipelineTypedCastArgCount));
            const i32 signedCastArgOffset = kindDesc.signedCastArgOffset;

            const u32 variantArgCount = (expr.gpuVariantAxisArgCount > 0u) ? expr.gpuVariantAxisArgCount : (isVariant ? 1u : 0u);
            const MStringView methodName = (isVariant && expr.gpuVariantAxisArgCount == 0u) ? variantMethodName : baseMethodName;

            const usize argStartCursor = expr.gpuTargetArgIndex() + 1u + variantArgCount;
            const usize firstParamArgIdx = isIndirect
                ? (argStartCursor + 1u + indirectScalarCount)
                : (argStartCursor + typedCastArgCount);
            b8 hasCmdAdaptedArgs = false;
            b8 hasGraphDualAdaptedArgs = false;
            if(cmdExpr != nullptr && !isCpuRunKind){
                for(usize i = firstParamArgIdx; i < expr.arguments.size(); ++i){
                    if(argUsesCmdAdaptation(expr.arguments[i], i - firstParamArgIdx))
                        hasCmdAdaptedArgs = true;
                    if(argUsesGraphDualAdaptation(expr.arguments[i]))
                        hasGraphDualAdaptedArgs = true;
                }
            }

            if(hasCmdAdaptedArgs){
                out.append("([&]()").append(lambdaExceptionSpec()).append("{ auto& __adhd_cmd = (");
                emitExpr(out, *cmdExpr);
                out.append("); ");
                for(usize i = firstParamArgIdx; i < expr.arguments.size(); ++i){
                    if(argUsesCmdAdaptation(expr.arguments[i], i - firstParamArgIdx)){
                        out.append("decltype(auto) __adhd_gp_");
                        AppendUnsignedDecimal(out, static_cast<u32>(i));
                        out.append(" = ");
                        emitCmdAdaptedArgInit(*expr.arguments[i], i - firstParamArgIdx);
                        out.append("; ");
                    }
                }
                out.append("return ");
            }
            else if(hasGraphDualAdaptedArgs){
                out.append("([&]()").append(lambdaExceptionSpec()).append("{ auto& __adhd_pass = (");
                emitExpr(out, *cmdExpr);
                out.append("); ");
                for(usize i = firstParamArgIdx; i < expr.arguments.size(); ++i){
                    if(!argUsesGraphDualAdaptation(expr.arguments[i]))
                        continue;
                    const GpuPipelineMergedParam* const meta = ((i - firstParamArgIdx) < paramMeta.size()) ? &paramMeta[i - firstParamArgIdx] : nullptr;
                    const TypeRef* unw = m_symbols.unwrapTypeAlias(expr.arguments[i]->cachedTypeRef);
                    const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : expr.arguments[i]->cachedTypeRef->name);
                    b8 isReadOnly = false;
                    b8 isOut = false;
                    MStringView unusedSuffix;
                    classifyOwnedDualArg(baseName, meta, isReadOnly, isOut, unusedSuffix);
                    out.append("auto& __adhd_gp_");
                    AppendUnsignedDecimal(out, static_cast<u32>(i));
                    out.append(" = (");
                    emitExpr(out, *expr.arguments[i]);
                    out.append("); __adhd_pass.addBeforeLaunchHook([__adhd_p_");
                    AppendUnsignedDecimal(out, static_cast<u32>(i));
                    out.append(" = &__adhd_gp_");
                    AppendUnsignedDecimal(out, static_cast<u32>(i));
                    out.append("](auto& __adhd_cmd)").append(lambdaExceptionSpec()).append("{ (void)__adhd_p_");
                    AppendUnsignedDecimal(out, static_cast<u32>(i));
                    if(isReadOnly)
                        out.append("->acquireGpuRead(__adhd_cmd); }); ");
                    else{
                        out.append(isOut ? "->acquireGpuWrite(__adhd_cmd, true); }); " : "->acquireGpuWrite(__adhd_cmd, false); }); ");
                        out.append("__adhd_pass.addAcceptedHook([__adhd_p_");
                        AppendUnsignedDecimal(out, static_cast<u32>(i));
                        out.append(" = &__adhd_gp_");
                        AppendUnsignedDecimal(out, static_cast<u32>(i));
                        out.append("](const auto& __adhd_tok)").append(lambdaExceptionSpec()).append("{ __adhd_p_");
                        AppendUnsignedDecimal(out, static_cast<u32>(i));
                        out.append("->attachGpuWriteToken(__adhd_tok); }); ");
                    }
                }
                out.append("return ");
            }
            out.append(gpuTargetQual.data(), gpuTargetQual.size());
            out.append("::");
            if(expr.isGpuGraphLaunch)
                out.append("Graph");
            out.append(methodName).push_back('(');

            b8 hasPriorArg = false;
            auto comma = [&](){
                if(hasPriorArg)
                    out.append(", ");
                hasPriorArg = true;
            };
            const b8 takesCmdArg = !expr.isGpuTargetArg0();
            if(takesCmdArg){
                if(!expr.arguments.empty() && expr.arguments[0]){
                    comma();
                    if(hasCmdAdaptedArgs)
                        out.append("__adhd_cmd");
                    else if(hasGraphDualAdaptedArgs)
                        out.append("__adhd_pass");
                    else
                        emitExpr(out, *expr.arguments[0]);
                }
            }
            else if(kind == Expr::GpuKernelCallKind::RunCpuParallel){
                comma();
                emitParallelForIndexLambda(out);
            }

            usize argCursor = expr.gpuTargetArgIndex() + 1u;
            for(u32 vi = 0u; vi < variantArgCount; ++vi){
                if(argCursor < expr.arguments.size() && expr.arguments[argCursor]){
                    comma();
                    emitExpr(out, *expr.arguments[argCursor]);
                }
                ++argCursor;
            }
            if(isIndirect){
                if(argCursor < expr.arguments.size() && expr.arguments[argCursor]){
                    comma();
                    emitExpr(out, *expr.arguments[argCursor]);
                }
                for(usize k = 1u; k <= indirectScalarCount && (argCursor + k) < expr.arguments.size(); ++k){
                    comma();
                    out.append("static_cast<::u32>(");
                    if(expr.arguments[argCursor + k])
                        emitExpr(out, *expr.arguments[argCursor + k]);
                    out.push_back(')');
                }
                for(usize i = firstParamArgIdx; i < expr.arguments.size(); ++i){
                    comma();
                    emitGpuParamArg(expr.arguments[i], isCpuRunKind, i - firstParamArgIdx, hasCmdAdaptedArgs, hasGraphDualAdaptedArgs, i);
                }
            }
            else{
                for(usize i = 0u; i < typedCastArgCount && (argCursor + i) < expr.arguments.size(); ++i){
                    comma();
                    out.append((signedCastArgOffset >= 0 && static_cast<i32>(i) == signedCastArgOffset) ? "static_cast<::i32>(" : "static_cast<::u32>(");
                    if(expr.arguments[argCursor + i])
                        emitExpr(out, *expr.arguments[argCursor + i]);
                    out.push_back(')');
                }
                for(usize i = firstParamArgIdx; i < expr.arguments.size(); ++i){
                    comma();
                    emitGpuParamArg(expr.arguments[i], isCpuRunKind, i - firstParamArgIdx, hasCmdAdaptedArgs, hasGraphDualAdaptedArgs, i);
                }
            }
            out.push_back(')');
            if(hasCmdAdaptedArgs || hasGraphDualAdaptedArgs)
                out.append("; }())");
            break;
        }
        if(m_inGpuCpuRunner && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
            const TypeRef* lhsUnwrapped = m_symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
            const MStringView lhsBase = m_symbols.resolveBaseTypeName(lhsUnwrapped ? lhsUnwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
            const GpuHandleKind::Enum lhsHk = BuiltinTypeSemantics::ClassifyGpuHandleType(lhsBase);
            const auto tryEmitTypedSimdStore = [&](const TypeRef& elemType, const Expr& valArg, const MStringView dstExpr, MString& outCall) -> b8{
                if(!SymbolTable::IsSimdRegisterType(valArg.resolvedSimdType))
                    return false;
                const TypeRef* elemUnw = m_symbols.unwrapTypeAlias(&elemType);
                const MStringView elemBase = m_symbols.resolveBaseTypeName(elemUnw ? elemUnw->name : elemType.name);
                if(!SymbolTable::IsSimdOrUnalignedStorageType(elemBase))
                    return false;
                const Expr* valArgs[1] = { &valArg };
                return SimdStorageEmitter(*this).tryEmit(outCall, elemBase, Span<const Expr* const>(valArgs, 1u), dstExpr);
            };
            if(lhsHk == GpuHandleKind::Span || lhsHk == GpuHandleKind::Buffer){
                const MStringView mName = expr.lhs->text;
                if(expr.arguments.empty() && mName == "valid"){
                    out.append("((");
                    emitExpr(out, *expr.lhs->lhs);
                    out.append(").data() != nullptr)");
                    break;
                }
                if(mName == "loadUniform" && expr.arguments.size() == 1u && expr.arguments[0]){
                    out.append("((");
                    emitExpr(out, *expr.lhs->lhs);
                    out.append(")[static_cast<::usize>(");
                    emitExpr(out, *expr.arguments[0]);
                    out.append(")])");
                    break;
                }
                if(mName == "storeUniform" && expr.arguments.size() == 2u && expr.arguments[0] && expr.arguments[1]){
                    MString elemAccess(m_arena);
                    elemAccess.push_back('(');
                    emitExpr(elemAccess, *expr.lhs->lhs);
                    elemAccess.append(")[static_cast<::usize>(");
                    emitExpr(elemAccess, *expr.arguments[0]);
                    elemAccess.append(")]");
                    if(lhsUnwrapped && lhsUnwrapped->templateArgs.size() == 1u && lhsUnwrapped->templateArgs[0].type){
                        MString storeCallStr(m_arena);
                        if(tryEmitTypedSimdStore(*lhsUnwrapped->templateArgs[0].type, *expr.arguments[1], MStringView(elemAccess.data(), elemAccess.size()), storeCallStr)){
                            out.append(storeCallStr.data(), storeCallStr.size());
                            break;
                        }
                    }
                    out.push_back('(');
                    out.append(elemAccess.data(), elemAccess.size());
                    out.append(" = (");
                    emitExpr(out, *expr.arguments[1]);
                    out.append("))");
                    break;
                }
                if(const CpuAtomicOp::Enum atomicOp = TryClassifyCpuAtomicOp(mName); atomicOp != CpuAtomicOp::None
                    && ((atomicOp == CpuAtomicOp::CompareExchange && expr.arguments.size() == 3u) || (atomicOp != CpuAtomicOp::CompareExchange && expr.arguments.size() == 2u))){
                    const b8 isCas = (atomicOp == CpuAtomicOp::CompareExchange);
                    out.append("([](auto&& __adhd_buf, const ::usize __adhd_idx");
                    if(isCas)
                        out.append(", const auto __adhd_acmp, const auto __adhd_aval");
                    else
                        out.append(", const auto __adhd_aval");
                    out.append(")").append(lambdaExceptionSpec()).append("{ auto& __adhd_ref = __adhd_buf[__adhd_idx]; using __AdhdElemT = ::std::remove_reference_t<decltype(__adhd_ref)>; __AdhdElemT __adhd_prev{}; ");
                    EmitCpuAtomicBody(
                        out,
                        atomicOp,
                        "__adhd_ref",
                        "__AdhdElemT",
                        "__adhd_aval",
                        isCas ? MStringView("__adhd_acmp") : MStringView{},
                        "IsParallel",
                        true,
                        "__adhd_prev"
                    );
                    out.append(" return __adhd_prev; }(");
                    emitExpr(out, *expr.lhs->lhs);
                    out.append(", static_cast<::usize>(");
                    if(expr.arguments[0]) emitExpr(out, *expr.arguments[0]);
                    out.append("), ");
                    if(expr.arguments[1]) emitExpr(out, *expr.arguments[1]);
                    if(isCas){
                        out.append(", ");
                        if(expr.arguments[2]) emitExpr(out, *expr.arguments[2]);
                    }
                    out.append("))");
                    break;
                }
            }
            else if(lhsHk == GpuHandleKind::RWRawBuffer){
                const MStringView mName = expr.lhs->text;
                if((mName == "store" || mName == "storeUniform")
                    && expr.callTemplateArgs.size() == 1u
                    && expr.callTemplateArgs[0].type
                    && expr.arguments.size() == 2u
                    && expr.arguments[0]
                    && expr.arguments[1]
                ){
                    MString storeCallStr(m_arena);
                    if(tryEmitTypedSimdStore(*expr.callTemplateArgs[0].type, *expr.arguments[1], "__adhd_tmp", storeCallStr)){
                        emitCallTargetExpr(out, expr.lhs, expr.isBuiltinCall, expr.isUserCallableCall, expr.callTemplateArgs);
                        out.push_back('(');
                        emitExpr(out, *expr.arguments[0]);
                        out.append(", ([&]()").append(lambdaExceptionSpec()).append("{ ");
                        m_typeEmitter.emitTypeCpp(out, *expr.callTemplateArgs[0].type);
                        out.append(" __adhd_tmp{}; ");
                        out.append(storeCallStr.data(), storeCallStr.size());
                        out.append("; return __adhd_tmp; }()))");
                        break;
                    }
                }
            }
        }
        if(m_inGpuCpuRunner && m_cpuRunnerHelpers && !m_cpuRunnerHelpers->empty() && expr.lhs){
            const MethodDecl* targetHelper = nullptr;
            const usize argCount = expr.arguments.size();
            if(expr.lhs->kind == ExprKind::Identifier && !expr.isBuiltinCall && expr.isUserCallableCall){
                targetHelper = (expr.resolvedCallee && !expr.resolvedCallee->declaringClass)
                    ? expr.resolvedCallee
                    : m_symbols.findFreeFunction(expr.lhs->text, &argCount);
                if(!targetHelper)
                    targetHelper = m_symbols.findFreeFunction(expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::ThisMember && m_cpuRunnerPipeline){
                targetHelper = (expr.resolvedCallee && expr.resolvedCallee->declaringClass == m_cpuRunnerPipeline)
                    ? expr.resolvedCallee
                    : m_symbols.findClassMethod(*m_cpuRunnerPipeline, expr.lhs->text, &argCount);
                if(!targetHelper)
                    targetHelper = m_symbols.findClassMethod(*m_cpuRunnerPipeline, expr.lhs->text);
            }
            if(targetHelper){
                usize helperIndex = m_cpuRunnerHelpers->size();
                for(usize hi = 0u; hi < m_cpuRunnerHelpers->size(); ++hi){
                    if((*m_cpuRunnerHelpers)[hi] == targetHelper){
                        helperIndex = hi;
                        break;
                    }
                }
                if(helperIndex < m_cpuRunnerHelpers->size()){
                    emitCpuRunnerHelperCall(out, helperIndex, *targetHelper, {}, Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
                    break;
                }
            }
        }
        if(BuiltinCallEmitter(*this).tryEmit(out, expr))
            break;

        if(expr.useAdhdSwap && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.arguments.size() == 1u && expr.arguments[0]){
            const b8 locked = (m_parallelWorkerDepth > 0u);
            out.append(locked ? "::AdhdSwapLocked(__adhd_parallel_arena_mutex, " : "::AdhdSwap(");
            if(expr.lhs->isPointerMemberAccess)
                out.append("(*(");
            emitExpr(out, *expr.lhs->lhs);
            if(expr.lhs->isPointerMemberAccess)
                out.append("))");
            out.append(", ");
            emitExpr(out, *expr.arguments[0]);
            out.push_back(')');
            break;
        }

        if(expr.isStringSubstr && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            out.append("([](const auto& __adhd_str, const ::usize __adhd_pos = 0u, const ::usize __adhd_count = ::AStringView::npos)").append(lambdaExceptionSpec()).append("{ const ::AStringView __adhd_view(__adhd_str.data(), __adhd_str.size()); const ::usize __adhd_clamped = __adhd_pos < __adhd_view.size() ? __adhd_pos : __adhd_view.size(); const ::AStringView __adhd_sub = __adhd_view.substr(__adhd_clamped, __adhd_count); return ::RemoveCVRef_T<decltype(__adhd_str)>(__adhd_sub.data(), __adhd_sub.size(), __adhd_str.get_allocator()); }(");
            emitExpr(out, *expr.lhs->lhs);
            for(const Expr* arg : expr.arguments){
                if(!arg)
                    continue;
                out.append(", ");
                emitExpr(out, *arg);
            }
            out.append("))");
            break;
        }
        MStringView baseCallee = (expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall && !expr.isBuiltinCall)
            ? m_symbols.resolveBaseTypeName(expr.lhs->text)
            : MStringView{};
        MStringView substitutedArena{};
        if(!m_activeTemplateParams.empty() && expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall && !expr.isBuiltinCall && !m_symbols.findFreeFunction(expr.lhs->text)){
            TypeRef candidateType(m_arena);
            candidateType.name = expr.lhs->text;
            candidateType.templateArgs = expr.callTemplateArgs;
            if(const TypeRef* subType = m_symbols.substituteTypeParams(candidateType, m_activeTemplateParams, m_activeTemplateArgs)){
                const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
                if(expr.arguments.empty() && layoutAnalyzer.requiresMotherArena(*subType)){
                    const MStringView targetArena = (m_inFieldInitializer || expr.injectClassArena)
                        ? activeClassArenaExpr()
                        : CodegenSymbols::s_ScratchArenaVar;
                    out.append("::AdhdDefaultConstructInArena<");
                    m_typeEmitter.emitTypeCpp(out, *subType);
                    out.append(">(");
                    out.append(targetArena.data(), targetArena.size());
                    out.push_back(')');
                    break;
                }
                const MStringView subBase = m_symbols.resolveBaseTypeName(subType->name);
                if(SymbolTable::IsArenaBackedContainer(subBase) || layoutAnalyzer.isNonRootMotherArenaType(*subType)){
                    baseCallee = subBase;
                    substitutedArena = m_inFieldInitializer ? activeClassArenaExpr() : CodegenSymbols::s_ScratchArenaVar;
                }
            }
        }
        if(SymbolTable::IsSimdOrUnalignedStorageType(baseCallee) && !expr.arguments.empty()){
            MString storeCallStr(m_arena);
            if(SimdStorageEmitter(*this).tryEmit(storeCallStr, baseCallee, expr.arguments, "__adhd_tmp")){
                TypeRef tmpType(m_arena);
                tmpType.name = expr.lhs->text;
                out.append("([&]()").append(lambdaExceptionSpec()).append("{ ");
                m_typeEmitter.emitTypeCpp(out, tmpType);
                out.append(" __adhd_tmp{}; ");
                out.append(storeCallStr.data(), storeCallStr.size());
                out.append("; return __adhd_tmp; }())");
                break;
            }
        }
        const b8 closeStringByteAccess = __hidden_adhd_source_emitter_expr::EmitStringByteAccessPrefix(out, expr);
        if(expr.derefNotNull)
            out.append("(*");
        emitCallTargetExpr(out, expr.lhs, expr.isBuiltinCall, expr.isUserCallableCall, expr.callTemplateArgs);
        const MStringView injectedArena = expr.injectClassArena
            ? activeClassArenaExpr()
            : (expr.injectScratchArena ? CodegenSymbols::s_ScratchArenaVar : substitutedArena);
        ConstructorArgumentEmitter(*this).emit(out, baseCallee, expr.arguments, injectedArena, false, false);
        if(expr.unwrapSimdResultValue)
            out.append(".value");
        if(expr.derefNotNull)
            out.push_back(')');
        if(closeStringByteAccess)
            out.push_back(')');
        break;
    }
    case ExprKind::Unary:{
        if(expr.isPostfix){
            if(expr.lhs)
                emitExpr(out, *expr.lhs);
            out.append(expr.text.data(), expr.text.size());
        }
        else{
            out.append(expr.text.data(), expr.text.size());
            if(expr.lhs){
                const b8 wrapPrefixChild = (expr.lhs->kind == ExprKind::Unary && !expr.lhs->isPostfix);
                if(wrapPrefixChild)
                    out.push_back('(');
                emitExpr(out, *expr.lhs);
                if(wrapPrefixChild)
                    out.push_back(')');
            }
        }
        break;
    }
    case ExprKind::Binary:{
        if(expr.isNotNullRebind){
            if(!omitOuterBinaryParens)
                out.push_back('(');
            if(expr.lhs)
                emitExpr(out, *expr.lhs);
            out.append(" = ::MakeNotNull(::AddressOf(");
            if(expr.rhs)
                emitExpr(out, *expr.rhs);
            out.append(omitOuterBinaryParens ? "))" : ")))");
            break;
        }
        b8 subWrappedClassAssign = false;
        b8 subAdhdAssign = false;
        if(
            !m_activeTemplateParams.empty()
            && expr.op == TokenType::Equal
            && !expr.isNotNullRebind
            && !expr.useAdhdWrappedClassAssign
            && !expr.useAdhdWrappedScratchAssign
            && !expr.useAdhdAssign
            && expr.lhs
            && expr.lhs->kind == ExprKind::ThisMember
        ){
            for(const FieldDecl* field : m_activeOrderedFields){
                if(field && field->name == expr.lhs->text && field->usesClassArena && field->type){
                    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(field->type);
                    if(unwrapped && IsOptionalOrExpectedGenericType(unwrapped->name))
                        subWrappedClassAssign = true;
                    else
                        subAdhdAssign = true;
                    break;
                }
            }
        }
        if(expr.useAdhdWrappedClassAssign || expr.useAdhdWrappedScratchAssign || subWrappedClassAssign){
            const b8 locked = (m_parallelWorkerDepth > 0u);
            const MStringView fallbackArena = (expr.useAdhdWrappedClassAssign || subWrappedClassAssign) ? activeClassArenaExpr() : CodegenSymbols::s_ScratchArenaVar;
            const Expr* ownerNode = nullptr;
            {
                const Expr* cur = expr.lhs;
                while(cur && (cur->kind == ExprKind::MemberAccess || cur->kind == ExprKind::Index)){
                    const Expr* parent = cur->lhs;
                    if(!parent)
                        break;
                    const TypeRef* parentType = parent->cachedTypeRef;
                    const TypeRef* unwrappedParent = parentType ? m_symbols.unwrapTypeAlias(parentType) : nullptr;
                    const b8 parentIsFixedInlineSeq = unwrappedParent && !m_symbols.hasTypeSymbol(unwrappedParent->name)
                        && (unwrappedParent->name == "Array" || unwrappedParent->name == "FixedVector");
                    if(!parentIsFixedInlineSeq){
                        ownerNode = parent;
                        break;
                    }
                    cur = parent;
                }
            }
            if(!omitOuterBinaryParens)
                out.push_back('(');
            if(ownerNode){
                out.append("([&](auto&& __adhd_owner) -> decltype(auto){ return ");
                out.append(locked ? "::AdhdAssignWrappedLocked(__adhd_parallel_arena_mutex, " : "::AdhdAssignWrapped(");
                out.append("::AdhdResolveOwnerArena(__adhd_owner, ");
                out.append(fallbackArena.data(), fallbackArena.size());
                out.append("), ");
                const Expr* prevSubExpr = m_wrappedAssignOwnerSubExpr;
                const MStringView prevSubName = m_wrappedAssignOwnerSubName;
                m_wrappedAssignOwnerSubExpr = ownerNode;
                m_wrappedAssignOwnerSubName = "__adhd_owner";
                emitExpr(out, *expr.lhs);
                m_wrappedAssignOwnerSubExpr = prevSubExpr;
                m_wrappedAssignOwnerSubName = prevSubName;
                out.append(", ");
                if(expr.rhs)
                    emitExpr(out, *expr.rhs);
                out.append("); }(");
                emitExpr(out, *ownerNode);
                out.append("))");
            }
            else{
                out.append(locked ? "::AdhdAssignWrappedLocked(__adhd_parallel_arena_mutex, " : "::AdhdAssignWrapped(");
                out.append(fallbackArena.data(), fallbackArena.size());
                out.append(", ");
                if(expr.lhs)
                    emitExpr(out, *expr.lhs);
                out.append(", ");
                if(expr.rhs)
                    emitExpr(out, *expr.rhs);
                out.push_back(')');
            }
            if(!omitOuterBinaryParens)
                out.push_back(')');
            break;
        }
        if(expr.useAdhdAssign || subAdhdAssign){
            const b8 locked = (m_parallelWorkerDepth > 0u);
            if(!omitOuterBinaryParens)
                out.push_back('(');
            out.append(locked ? "::AdhdAssignLocked(__adhd_parallel_arena_mutex, " : "::AdhdAssign(");
            if(expr.lhs)
                emitExpr(out, *expr.lhs);
            out.append(", ");
            if(expr.rhs)
                emitExpr(out, *expr.rhs);
            out.append(omitOuterBinaryParens ? ")" : "))");
            break;
        }
        if(expr.op == TokenType::AmpersandAmpersand || expr.op == TokenType::PipePipe){
            if(prevUnfusedLogicOp != expr.op && tryEmitFusedSimdLogicChain(out, expr, omitOuterBinaryParens))
                break;
            m_unfusedLogicOp = expr.op;
        }
        if(expr.isVectorBoolOp && expr.lhs && expr.rhs){
            const MStringView rawSimd = !expr.lhs->resolvedSimdType.empty() ? expr.lhs->resolvedSimdType : expr.rhs->resolvedSimdType;
            StorageVectorSimdInfo simdInfo{};
            if(!rawSimd.empty() && TryGetStorageOrRegSimdInfo(rawSimd, simdInfo) && !simdInfo.isMatrix){
                const b8 isDouble = simdInfo.isDouble;
                const b8 isInt = simdInfo.isInt;
                const b8 isUnsigned = isInt && !simdInfo.isSigned;
                MStringView cmpFn;
                switch(expr.op){
                case TokenType::EqualEqual:
                    cmpFn = isDouble ? (isInt ? MStringView("::VectorDoubleEqualInt(") : MStringView("::VectorDoubleEqual("))
                                     : (isInt ? MStringView("::VectorEqualInt(") : MStringView("::VectorEqual("));
                    break;
                case TokenType::BangEqual:
                    cmpFn = isDouble ? (isInt ? MStringView("::VectorDoubleNotEqualInt(") : MStringView("::VectorDoubleNotEqual("))
                                     : (isInt ? MStringView("::VectorNotEqualInt(") : MStringView("::VectorNotEqual("));
                    break;
                case TokenType::Less:
                    cmpFn = isDouble ? (isInt ? (isUnsigned ? MStringView("::VectorDoubleLessUInt(") : MStringView("::VectorDoubleLessInt(")) : MStringView("::VectorDoubleLess("))
                                     : (isInt ? (isUnsigned ? MStringView("::VectorLessUInt(") : MStringView("::VectorLessInt(")) : MStringView("::VectorLess("));
                    break;
                case TokenType::LessEqual:
                    cmpFn = isDouble ? (isInt ? (isUnsigned ? MStringView("::VectorDoubleLessOrEqualUInt(") : MStringView("::VectorDoubleLessOrEqualInt(")) : MStringView("::VectorDoubleLessOrEqual("))
                                     : (isInt ? (isUnsigned ? MStringView("::VectorLessOrEqualUInt(") : MStringView("::VectorLessOrEqualInt(")) : MStringView("::VectorLessOrEqual("));
                    break;
                case TokenType::Greater:
                    cmpFn = isDouble ? (isInt ? (isUnsigned ? MStringView("::VectorDoubleGreaterUInt(") : MStringView("::VectorDoubleGreaterInt(")) : MStringView("::VectorDoubleGreater("))
                                     : (isInt ? (isUnsigned ? MStringView("::VectorGreaterUInt(") : MStringView("::VectorGreaterInt(")) : MStringView("::VectorGreater("));
                    break;
                case TokenType::GreaterEqual:
                    cmpFn = isDouble ? (isInt ? (isUnsigned ? MStringView("::VectorDoubleGreaterOrEqualUInt(") : MStringView("::VectorDoubleGreaterOrEqualInt(")) : MStringView("::VectorDoubleGreaterOrEqual("))
                                     : (isInt ? (isUnsigned ? MStringView("::VectorGreaterOrEqualUInt(") : MStringView("::VectorGreaterOrEqualInt(")) : MStringView("::VectorGreaterOrEqual("));
                    break;
                default:
                    break;
                }
                if(!cmpFn.empty()){
                    const u32 lanes = simdInfo.lanes;
                    const MStringView maskFn = isDouble
                        ? (lanes == 2u ? MStringView("::VectorDoubleMaskToBool2(") : (lanes == 3u ? MStringView("::VectorDoubleMaskToBool3(") : MStringView("::VectorDoubleMaskToBool4(")))
                        : (lanes == 2u ? MStringView("::VectorMaskToBool2(") : (lanes == 3u ? MStringView("::VectorMaskToBool3(") : MStringView("::VectorMaskToBool4(")));
                    out.append(maskFn.data(), maskFn.size());
                    out.append(cmpFn.data(), cmpFn.size());
                    emitSimdRegExpr(out, *expr.lhs, simdInfo.canonicalRegType);
                    out.append(", ");
                    emitSimdRegExpr(out, *expr.rhs, simdInfo.canonicalRegType);
                    out.append("))");
                    break;
                }
            }
        }
        if(!omitOuterBinaryParens)
            out.push_back('(');
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        out.push_back(' ');
        out.append(expr.text.data(), expr.text.size());
        out.push_back(' ');
        if(expr.rhs){
            m_unfusedLogicOp = (expr.op == TokenType::AmpersandAmpersand || expr.op == TokenType::PipePipe) ? expr.op : TokenType::EndOfFile;
            emitExpr(out, *expr.rhs);
        }
        m_unfusedLogicOp = TokenType::EndOfFile;
        if(!omitOuterBinaryParens)
            out.push_back(')');
        break;
    }
    case ExprKind::Cast:{
        out.append("static_cast<");
        if(expr.targetType)
            m_typeEmitter.emitTypeCpp(out, *expr.targetType);
        out.append(">(");
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        out.push_back(')');
        break;
    }
    case ExprKind::LayoutQuery:{
        if(expr.layoutQuery == LayoutQueryKind::CppConstructible){
            out.append("::IsConstructible_V<");
            for(usize i = 0u; i < expr.callTemplateArgs.size(); ++i){
                if(i != 0u)
                    out.append(", ");
                m_typeEmitter.emitReturnTypeCpp(out, *expr.callTemplateArgs[i].type);
            }
            out.push_back('>');
            break;
        }
        if(expr.layoutQuery == LayoutQueryKind::NothrowCall){
            out.append("noexcept(");
            if(!expr.resolvedCppExportName.empty())
                out.append(expr.resolvedCppExportName);
            else
                m_typeEmitter.appendQualifiedName(out, expr.resolvedCppNamespace, expr.text);
            out.push_back('(');
            for(usize i = 0u; i < expr.callTemplateArgs.size(); ++i){
                if(i != 0u)
                    out.append(", ");
                out.append("::DeclVal<");
                const TypeRef& argument = *expr.callTemplateArgs[i].type;
                const TypeRef* underlying = m_symbols.unwrapTypeAlias(&argument);
                const TypeRef& view = underlying ? *underlying : argument;
                if(m_symbols.resolveRefMode(&argument) == ParamPassingMode::Mut && !m_symbols.hasTypeSymbol(view.name)
                    && m_symbols.isBorrowViewType(view.name) && view.templateArgs.size() == 1u && view.templateArgs[0].type){
                    m_typeEmitter.emitParamTypeCpp(out, ParamPassingMode::Mut, view, false);
                    out.push_back('&');
                }
                else
                    m_typeEmitter.emitReturnTypeCpp(out, argument);
                out.append(">()");
            }
            out.append("))");
            break;
        }
        const LayoutQuery& query = s_LayoutQueries[expr.layoutQuery];
        out.append(query.cppPrefix.data(), query.cppPrefix.size());
        m_typeEmitter.emitTypeCpp(out, *expr.targetType);
        out.append(query.cppSuffix.data(), query.cppSuffix.size());
        if(expr.layoutQuery == LayoutQueryKind::Offset){
            out.append(expr.text.data(), expr.text.size());
            out.append("); }()");
        }
        break;
    }
    case ExprKind::BitCast:{
        if(
            expr.targetType
            && expr.targetType->refMode == ParamPassingMode::None
            && expr.targetType->templateArgs.empty()
            && expr.lhs
            && !expr.lhs->isMutArg
        ){
            const Expr* vecBase = nullptr;
            u32 staticLane = 0u;
            const Expr* dynamicIdx = nullptr;
            if(
                expr.lhs->kind == ExprKind::MemberAccess
                && !expr.lhs->isSwizzle
                && expr.lhs->lhs
                && SymbolTable::IsSimdRegisterVectorType(expr.lhs->lhs->resolvedSimdType)
                && IsSingleSwizzleLane(expr.lhs->text, staticLane)
            ){
                vecBase = expr.lhs->lhs;
            }
            else if(
                expr.lhs->kind == ExprKind::Index
                && expr.lhs->lhs
                && expr.lhs->rhs
                && SymbolTable::IsSimdRegisterVectorType(expr.lhs->lhs->resolvedSimdType)
            ){
                vecBase = expr.lhs->lhs;
                if(!SimdExpressionAnalysis::TryMatchConstLaneIndex(*expr.lhs->rhs, staticLane))
                    dynamicIdx = expr.lhs->rhs;
            }
            if(vecBase && !dynamicIdx){
                while(
                    vecBase->kind == ExprKind::MemberAccess
                    && vecBase->isSwizzle
                    && vecBase->lhs
                    && vecBase->lhs->resolvedSimdType == vecBase->resolvedSimdType
                    && staticLane < vecBase->text.size()
                ){
                    staticLane = MapSwizzleCharToLane(vecBase->text[staticLane]);
                    vecBase = vecBase->lhs;
                }
            }
            if(vecBase){
                const MStringView vecSimd = vecBase->resolvedSimdType;
                const b8 isDouble = IsDoubleSimdType(vecSimd);
                const MStringView targetScalar = m_symbols.resolveBaseTypeName(expr.targetType->name);
                const b8 isUnsignedIntTarget = isDouble ? (targetScalar == BuiltinTypeSemantics::UInt64ScalarTypeName()) : (targetScalar == BuiltinTypeSemantics::UInt32ScalarTypeName());
                const b8 isSignedIntTarget = isDouble ? (targetScalar == BuiltinTypeSemantics::Int64ScalarTypeName()) : (targetScalar == BuiltinTypeSemantics::Int32ScalarTypeName());
                const b8 isFloatTarget = isDouble ? (targetScalar == BuiltinTypeSemantics::Float64ScalarTypeName()) : (targetScalar == BuiltinTypeSemantics::Float32ScalarTypeName());
                if(isUnsignedIntTarget || isSignedIntTarget || isFloatTarget){
                    if(isSignedIntTarget){
                        const MStringView signedType = isDouble ? BuiltinTypeSemantics::Int64ScalarTypeName() : BuiltinTypeSemantics::Int32ScalarTypeName();
                        out.append("static_cast<");
                        out.append(signedType.data(), signedType.size());
                        out.append(">(");
                    }
                    const MStringView getPrefix = isFloatTarget
                        ? (isDouble ? CodegenSymbols::s_SimdGetDoublePrefix : CodegenSymbols::s_SimdGetSinglePrefix)
                        : (isDouble ? CodegenSymbols::s_SimdGetIntDoublePrefix : CodegenSymbols::s_SimdGetIntSinglePrefix);
                    out.append(getPrefix.data(), getPrefix.size());
                    if(dynamicIdx){
                        out.append(CodegenSymbols::s_SimdGetByIndexSuffix.data(), CodegenSymbols::s_SimdGetByIndexSuffix.size());
                        emitSimdRegExpr(out, *vecBase, vecSimd);
                        out.append(", static_cast<usize>(");
                        emitExpr(out, *dynamicIdx);
                        out.append("))");
                    }
                    else{
                        const MStringView laneSuffix = SimdLaneCallSuffix(staticLane);
                        out.append(laneSuffix.data(), laneSuffix.size());
                        emitSimdRegExpr(out, *vecBase, vecSimd);
                        out.push_back(')');
                    }
                    if(isSignedIntTarget)
                        out.push_back(')');
                    break;
                }
            }
        }
        out.append("::BitCast<");
        if(expr.targetType)
            m_typeEmitter.emitTypeCpp(out, *expr.targetType);
        out.append(">(");
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        out.push_back(')');
        break;
    }
    case ExprKind::Lambda:{
        out.push_back('[');
        b8 firstEmittedCap = true;
        for(usize i = 0u; i < expr.lambdaCaptures.size(); ++i){
            const LambdaCapture& cap = expr.lambdaCaptures[i];
            if(cap.isGlobalConstant)
                continue;
            if(!firstEmittedCap)
                out.append(", ");
            firstEmittedCap = false;
            if(KeywordSemantics::IsThisKeyword(cap.name)){
                out.append(KeywordSemantics::s_This.data(), KeywordSemantics::s_This.size());
            }
            else if(cap.mode == ParamPassingMode::Mut && !cap.isNotNullLocal){
                out.push_back('&');
                out.append(cap.name.data(), cap.name.size());
            }
            else{
                out.append(cap.name.data(), cap.name.size());
            }
        }
        out.push_back(']');
        m_typeEmitter.emitParamListCpp(out, expr.lambdaParams, expr.lambdaInjectsCallerArena);
        const b8 lambdaUnwinds = expr.lambdaAllowsUnwind || m_inConditionalNoexcept;
        out.append(lambdaUnwinds ? "" : "noexcept").append(" -> ");
        if(expr.lambdaReturnType)
            m_typeEmitter.emitReturnTypeCpp(out, *expr.lambdaReturnType);
        else
            out.append("void");
        out.append("{\r\n");
        if(statementsNeedSimdFloatingPointEnv(expr.lambdaBody))
            out.append("#pragma STDC FENV_ACCESS ON\r\n");
        emitUnusedParamSuppressions(out, expr.lambdaParams, expr.lambdaBody, 2u);
        if(expr.lambdaInjectsCallerArena){
            emitIndent(out, 2u);
            if(expr.lambdaUsesScratchArena)
                out.append("::ArenaBase& __adhd_scratch = __adhd_caller_arena;\r\n");
            else
                out.append("(void)__adhd_caller_arena;\r\n");
        }
        else if(expr.lambdaUsesScratchArena){
            emitScratchArenaPrologue(out, 2u, "lambda");
        }
        if(expr.lambdaUsesTaskScope)
            ParallelStatementEmitter(*this).emitTaskSchedulerPrologue(out, 2u);
        const b8 prevLambdaUnwind = m_allowsCppUnwind;
        const TypeRef* prevLambdaCallerRet = m_activeCallerArenaReturnType;
        const u32 prevLambdaParallelDepth = m_parallelWorkerDepth;
        const b8 prevLambdaHasActiveTaskScope = m_hasActiveTaskScope;
        const u32 prevLambdaTaskGuardCounter = m_taskGuardCounter;
        const u32 prevSwitchBreak = m_activeSwitchBreakLabelLine;
        m_allowsCppUnwind = lambdaUnwinds;
        m_activeCallerArenaReturnType = expr.lambdaInjectsCallerArena ? expr.lambdaReturnType : nullptr;
        m_parallelWorkerDepth = 0u;
        m_hasActiveTaskScope = false;
        m_taskGuardCounter = 0u;
        m_activeSwitchBreakLabelLine = 0u;
        emitStatementList(out, expr.lambdaBody, 2u);
        m_activeSwitchBreakLabelLine = prevSwitchBreak;
        m_taskGuardCounter = prevLambdaTaskGuardCounter;
        m_hasActiveTaskScope = prevLambdaHasActiveTaskScope;
        m_parallelWorkerDepth = prevLambdaParallelDepth;
        m_activeCallerArenaReturnType = prevLambdaCallerRet;
        m_allowsCppUnwind = prevLambdaUnwind;
        out.append("    }");
        break;
    }
    }
}

void SourceEmitter::emitCallTargetExpr(MString& out, const Expr* lhs, const b8 isBuiltinCall, const b8 isUserCallableCall, const Span<const TypeArg> callTemplateArgs)const{
    if(!lhs)
        return;
    if(lhs->kind == ExprKind::Identifier){
        if(isUserCallableCall){
            if(!lhs->resolvedCppExportName.empty())
                out.append(lhs->resolvedCppExportName.data(), lhs->resolvedCppExportName.size());
            else
                m_typeEmitter.appendQualifiedName(out, lhs->resolvedCppNamespace, lhs->text);
            if(!callTemplateArgs.empty())
                m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
            return;
        }
        const MStringView mappedMath = isBuiltinCall ? MapBuiltinMathFunction(lhs->text) : MStringView{};
        if(!mappedMath.empty()){
            out.append(mappedMath.data(), mappedMath.size());
            if(!callTemplateArgs.empty())
                m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
        }
        else{
            TypeRef maybeType(m_arena);
            maybeType.name = lhs->text;
            maybeType.templateArgs.assign(callTemplateArgs.begin(), callTemplateArgs.end());
            m_typeEmitter.emitTypeCpp(out, maybeType);
        }
    }
    else if(isBuiltinCall && lhs->kind == ExprKind::ScopeAccess && lhs->scopeChain.size() == 2u){
        if(const BuiltinFunctionInfo* scopedFn = FindBuiltinScopedFunction(lhs->scopeChain[0], lhs->scopeChain[1])){
            out.append(scopedFn->cppExportName.data(), scopedFn->cppExportName.size());
            if(!callTemplateArgs.empty())
                m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
            return;
        }
        emitExpr(out, *lhs);
        if(!callTemplateArgs.empty())
            m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
    }
    else if(!callTemplateArgs.empty() && lhs->kind == ExprKind::MemberAccess && !lhs->derefNotNull){
        if(lhs->lhs)
            emitExpr(out, *lhs->lhs);
        if(lhs->isPointerMemberAccess)
            out.append("->template ");
        else
            out.append(".template ");
        const MStringView memberText = !lhs->resolvedCppExportName.empty() ? lhs->resolvedCppExportName : lhs->text;
        out.append(memberText.data(), memberText.size());
        m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
    }
    else if(!callTemplateArgs.empty() && lhs->kind == ExprKind::ThisMember && !lhs->text.empty() && !lhs->derefNotNull){
        out.append("this->template ");
        out.append(lhs->text.data(), lhs->text.size());
        m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
    }
    else{
        emitExpr(out, *lhs);
        if(!callTemplateArgs.empty())
            m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

