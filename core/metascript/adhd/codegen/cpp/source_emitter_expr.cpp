// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "source_emitter.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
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


void SourceEmitter::emitExpr(MString& out, const Expr& expr, const b8 omitOuterBinaryParens)const{
    emitExprImpl(out, expr, omitOuterBinaryParens, 0u);
}

void SourceEmitter::emitExprImpl(MString& out, const Expr& expr, const b8 omitOuterBinaryParens, const u8 suppressWrapMask)const{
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
        out.append(CodegenSymbols::s_StringViewCppType.data(), CodegenSymbols::s_StringViewCppType.size());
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
    case ExprKind::HalfLiteral:
    case ExprKind::BoolLiteral:{
        out.append(expr.text.data(), expr.text.size());
        break;
    }
    case ExprKind::Identifier:{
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
            const MStringView resolvedBaseType = m_symbols.resolveBaseTypeName(expr.lhs->text);
            MStringView limitSuffix;
            if(BuiltinTypeSemantics::IsNumericScalarType(resolvedBaseType) && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text, &limitSuffix)){
                out.append("::Limit<::");
                out.append(resolvedBaseType.data(), resolvedBaseType.size());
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
        if(expr.gpuKernelCallKind != Expr::GpuKernelCallKind::None && (expr.resolvedGpuKernel || expr.resolvedGpuPipeline)){
            const MethodDecl* kernel = expr.resolvedGpuKernel;
            const ClassDecl* pipeline = expr.resolvedGpuPipeline;
            if(kernel){
                MString kernelStructName(m_arena);
                kernelStructName.append(kernel->name.data(), kernel->name.size());
                kernelStructName.append("GpuKernel");
                m_typeEmitter.appendQualifiedName(out, kernel->cppNamespace, MStringView(kernelStructName.data(), kernelStructName.size()));
            }
            else{
                m_typeEmitter.appendQualifiedName(out, pipeline->cppNamespace, pipeline->name);
            }

            const Expr::GpuKernelCallKind::Enum kind = expr.gpuKernelCallKind;
            if(kind == Expr::GpuKernelCallKind::ParamsByteSize){
                out.append("::s_ParamsByteSize");
                break;
            }
            if(kind == Expr::GpuKernelCallKind::ShaderId){
                if(kernel){
                    out.append("::s_ShaderAssetId");
                }
                else{
                    const MStringView stageName = (expr.arguments.size() >= 2u && expr.arguments[1]) ? expr.arguments[1]->text : MStringView("vertex");
                    out.append("::s_");
                    AppendCapitalizedStageName(out, stageName);
                    out.append("ShaderAssetId");
                }
                break;
            }
            if(kind == Expr::GpuKernelCallKind::BuildVertexAttributes){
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
            auto emitGpuParamArg = [&](const Expr* const arg, const b8 useCpuView) -> void{
                if(!arg)
                    return;
                if(arg->cachedTypeRef){
                    const TypeRef* unw = m_symbols.unwrapTypeAlias(arg->cachedTypeRef);
                    const MStringView baseName = m_symbols.resolveBaseTypeName(unw ? unw->name : arg->cachedTypeRef->name);
                    if(BuiltinTypeSemantics::IsGpuDualSpanTypeName(baseName)){
                        out.push_back('(');
                        emitExpr(out, *arg);
                        out.append(useCpuView ? ").cpu" : ").gpu");
                        return;
                    }
                }
                emitExpr(out, *arg);
            };
            if(kind == Expr::GpuKernelCallKind::CollectResources){
                out.append("::CollectResources(");
                for(usize i = 1u; i < expr.arguments.size(); ++i){
                    if(i > 1u)
                        out.append(", ");
                    emitGpuParamArg(expr.arguments[i], false);
                }
                out.push_back(')');
                break;
            }
            if(kind == Expr::GpuKernelCallKind::PackParams){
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
                        emitGpuParamArg(expr.arguments[i], false);
                    }
                }
                out.push_back(')');
                break;
            }

            MStringView methodName = "Dispatch";
            b8 isVariant = false;
            b8 isIndirect = false;
            usize indirectScalarCount = 1u;
            usize typedCastArgCount = kernel ? static_cast<usize>(kernel->gpuKernelDim) : 0u;
            i32 signedCastArgOffset = -1;
            switch(kind){
            case Expr::GpuKernelCallKind::Dispatch: methodName = "Dispatch"; break;
            case Expr::GpuKernelCallKind::DispatchVariant: methodName = "DispatchVariant"; isVariant = true; break;
            case Expr::GpuKernelCallKind::DispatchIndirect: methodName = "DispatchIndirect"; isIndirect = true; break;
            case Expr::GpuKernelCallKind::DispatchIndirectVariant: methodName = "DispatchIndirectVariant"; isVariant = true; isIndirect = true; break;
            case Expr::GpuKernelCallKind::DispatchGroups: methodName = "DispatchGroups"; if(!kernel) typedCastArgCount = 3u; break;
            case Expr::GpuKernelCallKind::DispatchGroupsVariant: methodName = "DispatchGroupsVariant"; isVariant = true; if(!kernel) typedCastArgCount = 3u; break;
            case Expr::GpuKernelCallKind::Draw: methodName = "Draw"; typedCastArgCount = 2u; break;
            case Expr::GpuKernelCallKind::DrawVariant: methodName = "DrawVariant"; isVariant = true; typedCastArgCount = 2u; break;
            case Expr::GpuKernelCallKind::DrawIndexed: methodName = "DrawIndexed"; typedCastArgCount = 4u; signedCastArgOffset = 3; break;
            case Expr::GpuKernelCallKind::DrawIndexedVariant: methodName = "DrawIndexedVariant"; isVariant = true; typedCastArgCount = 4u; signedCastArgOffset = 3; break;
            case Expr::GpuKernelCallKind::DrawIndirect: methodName = "DrawIndirect"; isIndirect = true; indirectScalarCount = 2u; break;
            case Expr::GpuKernelCallKind::DrawIndirectVariant: methodName = "DrawIndirectVariant"; isVariant = true; isIndirect = true; indirectScalarCount = 2u; break;
            case Expr::GpuKernelCallKind::DrawIndexedIndirect: methodName = "DrawIndexedIndirect"; isIndirect = true; indirectScalarCount = 2u; break;
            case Expr::GpuKernelCallKind::DrawIndexedIndirectVariant: methodName = "DrawIndexedIndirectVariant"; isVariant = true; isIndirect = true; indirectScalarCount = 2u; break;
            case Expr::GpuKernelCallKind::DispatchMesh: methodName = "DispatchMesh"; typedCastArgCount = 3u; break;
            case Expr::GpuKernelCallKind::DispatchMeshVariant: methodName = "DispatchMeshVariant"; isVariant = true; typedCastArgCount = 3u; break;
            case Expr::GpuKernelCallKind::DispatchMeshIndirect: methodName = "DispatchMeshIndirect"; isIndirect = true; indirectScalarCount = 2u; break;
            case Expr::GpuKernelCallKind::DispatchMeshIndirectVariant: methodName = "DispatchMeshIndirectVariant"; isVariant = true; isIndirect = true; indirectScalarCount = 2u; break;
            case Expr::GpuKernelCallKind::DispatchRays: methodName = "DispatchRays"; typedCastArgCount = 3u; break;
            case Expr::GpuKernelCallKind::DispatchRaysVariant: methodName = "DispatchRaysVariant"; isVariant = true; typedCastArgCount = 3u; break;
            case Expr::GpuKernelCallKind::RunCpu: methodName = "RunCpu"; if(!kernel) typedCastArgCount = 3u; break;
            case Expr::GpuKernelCallKind::RunCpuParallel: methodName = "RunCpuWith"; if(!kernel) typedCastArgCount = 3u; break;
            default: break;
            }
            const b8 isCpuRunKind = (kind == Expr::GpuKernelCallKind::RunCpu || kind == Expr::GpuKernelCallKind::RunCpuParallel);
            out.append("::").append(methodName).push_back('(');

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
                    emitExpr(out, *expr.arguments[0]);
                }
            }
            else if(kind == Expr::GpuKernelCallKind::RunCpuParallel){
                comma();
                emitParallelForIndexLambda(out);
            }

            usize argCursor = expr.gpuTargetArgIndex() + 1u;
            if(isVariant){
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
                for(usize i = argCursor + 1u + indirectScalarCount; i < expr.arguments.size(); ++i){
                    comma();
                    emitGpuParamArg(expr.arguments[i], isCpuRunKind);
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
                for(usize i = argCursor + typedCastArgCount; i < expr.arguments.size(); ++i){
                    comma();
                    emitGpuParamArg(expr.arguments[i], isCpuRunKind);
                }
            }
            out.push_back(')');
            break;
        }
        if(m_inGpuCpuRunner && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
            const TypeRef* lhsUnwrapped = m_symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
            const MStringView lhsBase = m_symbols.resolveBaseTypeName(lhsUnwrapped ? lhsUnwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
            const GpuHandleKind::Enum lhsHk = BuiltinTypeSemantics::ClassifyGpuHandleType(lhsBase);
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
                if(BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)
                    && ((mName == "atomicCompareExchange" && expr.arguments.size() == 3u) || (mName != "atomicCompareExchange" && expr.arguments.size() == 2u))){
                    struct CpuSimpleAtomicDesc final{ MStringView methodName; MStringView atomicFn; MStringView assignOp; };
                    static constexpr CpuSimpleAtomicDesc s_SimpleAtomics[] = {
                        { "atomicAdd", "fetch_add", "+=" },
                        { "atomicAnd", "fetch_and", "&=" },
                        { "atomicOr", "fetch_or", "|=" },
                        { "atomicXor", "fetch_xor", "^=" },
                        { "atomicExchange", "exchange", "=" },
                    };
                    const MStringView atomicOp = mName;
                    out.append("([&](){ auto& __adhd_ref = (");
                    emitExpr(out, *expr.lhs->lhs);
                    out.append(")[static_cast<::usize>(");
                    if(expr.arguments[0]) emitExpr(out, *expr.arguments[0]);
                    out.append(")]; using __AdhdElemT = ::std::remove_reference_t<decltype(__adhd_ref)>; if constexpr(IsParallel){ ::std::atomic_ref<__AdhdElemT> __adhd_atom(__adhd_ref); ");
                    const CpuSimpleAtomicDesc* simpleDesc = nullptr;
                    for(const CpuSimpleAtomicDesc& d : s_SimpleAtomics){
                        if(d.methodName == atomicOp){
                            simpleDesc = &d;
                            break;
                        }
                    }
                    if(simpleDesc){
                        out.append("return __adhd_atom.").append(simpleDesc->atomicFn).push_back('(');
                        if(expr.arguments[1]) emitExpr(out, *expr.arguments[1]);
                        out.append("); } else { const __AdhdElemT __adhd_prev = __adhd_ref; __adhd_ref ").append(simpleDesc->assignOp).append(" (");
                        if(expr.arguments[1]) emitExpr(out, *expr.arguments[1]);
                        out.append("); return __adhd_prev; } }())");
                    }
                    else if(atomicOp == "atomicMin" || atomicOp == "atomicMax"){
                        const MStringView cmpOp = (atomicOp == "atomicMin") ? "<" : ">";
                        out.append("const __AdhdElemT __adhd_rhs = (");
                        if(expr.arguments[1]) emitExpr(out, *expr.arguments[1]);
                        out.append("); __AdhdElemT __adhd_prev = __adhd_atom.load(); while(__adhd_rhs ").append(cmpOp).append(" __adhd_prev && !__adhd_atom.compare_exchange_weak(__adhd_prev, __adhd_rhs)){} return __adhd_prev; } else { const __AdhdElemT __adhd_prev = __adhd_ref; const __AdhdElemT __adhd_rhs = (");
                        if(expr.arguments[1]) emitExpr(out, *expr.arguments[1]);
                        out.append("); if(__adhd_rhs ").append(cmpOp).append(" __adhd_ref) __adhd_ref = __adhd_rhs; return __adhd_prev; } }())");
                    }
                    else{
                        out.append("__AdhdElemT __adhd_prev = (");
                        if(expr.arguments[1]) emitExpr(out, *expr.arguments[1]);
                        out.append("); __adhd_atom.compare_exchange_strong(__adhd_prev, (");
                        if(expr.arguments[2]) emitExpr(out, *expr.arguments[2]);
                        out.append(")); return __adhd_prev; } else { const __AdhdElemT __adhd_prev = __adhd_ref; if(__adhd_prev == (");
                        if(expr.arguments[1]) emitExpr(out, *expr.arguments[1]);
                        out.append(")) __adhd_ref = (");
                        if(expr.arguments[2]) emitExpr(out, *expr.arguments[2]);
                        out.append("); return __adhd_prev; } }())");
                    }
                    break;
                }
            }
        }
        if(m_inGpuCpuRunner && m_cpuRunnerHelpers && !m_cpuRunnerHelpers->empty() && expr.lhs){
            const MethodDecl* targetHelper = nullptr;
            const usize argCount = expr.arguments.size();
            if(expr.lhs->kind == ExprKind::Identifier && !expr.isBuiltinCall && expr.isUserCallableCall){
                targetHelper = m_symbols.findFreeFunction(expr.lhs->text, &argCount);
                if(!targetHelper)
                    targetHelper = m_symbols.findFreeFunction(expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::ThisMember && m_cpuRunnerPipeline){
                targetHelper = m_symbols.findClassMethod(*m_cpuRunnerPipeline, expr.lhs->text, &argCount);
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
                    out.append("__adhd_cpu_helper_");
                    AppendUnsignedDecimal(out, static_cast<u32>(helperIndex));
                    out.push_back('_');
                    out.append(targetHelper->name.data(), targetHelper->name.size());
                    out.append("<IsParallel>(__adhd_tid_x, __adhd_tid_y, __adhd_tid_z");
                    for(const Expr* arg : expr.arguments){
                        out.append(", ");
                        if(arg)
                            emitExpr(out, *arg);
                    }
                    out.push_back(')');
                    break;
                }
            }
        }
        if(BuiltinCallEmitter(*this).tryEmit(out, expr))
            break;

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
            if(!omitOuterBinaryParens)
                out.push_back('(');
            out.append(locked ? "::AdhdAssignWrappedLocked(__adhd_parallel_arena_mutex, " : "::AdhdAssignWrapped(");
            const MStringView targetArena = (expr.useAdhdWrappedClassAssign || subWrappedClassAssign) ? activeClassArenaExpr() : CodegenSymbols::s_ScratchArenaVar;
            out.append(targetArena.data(), targetArena.size());
            out.append(", ");
            if(expr.lhs)
                emitExpr(out, *expr.lhs);
            out.append(", ");
            if(expr.rhs)
                emitExpr(out, *expr.rhs);
            out.append(omitOuterBinaryParens ? ")" : "))");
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
            else if(cap.mode == ParamPassingMode::Mut){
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
    else{
        emitExpr(out, *lhs);
        if(!callTemplateArgs.empty())
            m_typeEmitter.emitTypeArgListCpp(out, callTemplateArgs);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

