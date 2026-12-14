// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "source_emitter.h"

#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/ast/builtin_type_semantics.h>

#include "simd_binary_emitter.h"
#include "simd_expression_analysis.h"
#include "simd_storage_emitter.h"
#include "simd_constructor_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static b8 AreCompatibleAlignedUnalignedStorageTypes(
    const MStringView srcType,
    const MStringView dstType,
    StorageVectorSimdInfo& outSrc,
    StorageVectorSimdInfo& outDst
)noexcept{
    if(srcType.empty() || dstType.empty() || srcType == dstType)
        return false;
    if(!SymbolTable::IsSimdOrUnalignedStorageType(srcType) || !SymbolTable::IsSimdOrUnalignedStorageType(dstType))
        return false;
    if(IsRegisterPromotableSimdType(srcType) || IsRegisterPromotableSimdType(dstType))
        return false;
    if(!TryGetStorageOrRegSimdInfo(srcType, outSrc) || !TryGetStorageOrRegSimdInfo(dstType, outDst))
        return false;
    return
        !outSrc.isMatrix && !outDst.isMatrix
        && outSrc.lanes == outDst.lanes
        && outSrc.isDouble == outDst.isDouble
        && outSrc.isInt == outDst.isInt
        && outSrc.isSigned == outDst.isSigned
        && !outSrc.loadFn.empty()
        && !outDst.storeFn.empty()
    ;
}

b8 SourceEmitter::isDirectSimdRegExpr(const Expr& expr)const noexcept{
    if(!IsRegisterPromotableSimdType(expr.resolvedSimdType))
        return false;
    if(expr.isVectorBoolOp)
        return false;
    if(expr.kind == ExprKind::MemberAccess && expr.isSwizzle)
        return true;
    if(expr.kind == ExprKind::Unary)
        return true;
    if(expr.kind == ExprKind::Binary && expr.op != TokenType::Equal)
        return true;
    if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::Identifier){
        if(expr.isBuiltinCall)
            return true;
        const MStringView baseCallee = m_symbols.resolveBaseTypeName(expr.lhs->text);
        if(SymbolTable::IsSimdRegisterType(baseCallee))
            return true;
    }
    return false;
}

void SourceEmitter::emitSimdInitializer(MString& out, const Expr& expr, const MStringView target)const{
    const MStringView source = GetExprVectorOrMatrixType(expr);
    StorageVectorSimdInfo info{};
    if(SymbolTable::IsSimdRegisterVectorType(target) && source != target
        && TryGetStorageOrRegSimdInfo(source, info) && !info.isInt && !info.isMatrix
        && (target == "VectorHalf" || info.isDouble != IsDoubleSimdType(target))){
        const Expr* arg = &expr;
        SimdConstructorEmitter(*this, out, target, Span<const Expr* const>(&arg, 1u)).emit();
        return;
    }
    emitSimdRegExpr(out, expr, target);
}

b8 SourceEmitter::tryEmitSimdVarDeclStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    if(stmt.usesScratchArena || (stmt.varType && m_symbols.resolveRefMode(stmt.varType) != ParamPassingMode::None))
        return false;
    const MStringView varSimdType = SimdExpressionAnalysis::ResolveLocalVarDeclSimdType(stmt, m_symbols);
    if(SymbolTable::IsSimdRegisterType(varSimdType)){
        const MStringView regType = SimdRegisterCppType(varSimdType);
        emitIndent(out, indent);
        if(stmt.isConst)
            out.append("const ");
        out.append(regType.data(), regType.size());
        out.push_back(' ');
        out.append(stmt.name.data(), stmt.name.size());
        out.append(" = ");
        if(stmt.expr && !stmt.isCtorInit)
            emitSimdInitializer(out, *stmt.expr, varSimdType);
        else
            SimdConstructorEmitter(*this, out, varSimdType, stmt.arguments).emit();
        out.append(";\r\n");
        return true;
    }
    const MStringView baseVarType = stmt.varType ? m_symbols.resolveBaseTypeName(stmt.varType->name) : MStringView{};
    StorageVectorSimdInfo dstStorageInfo{};
    if(!baseVarType.empty() && SymbolTable::IsSimdOrUnalignedStorageType(baseVarType) && TryGetStorageOrRegSimdInfo(baseVarType, dstStorageInfo) && !dstStorageInfo.storeFn.empty()){
        Span<const Expr* const> storeArgs;
        if(stmt.isCtorInit && !stmt.arguments.empty()){
            storeArgs = stmt.arguments;
        }
        else if(stmt.expr && stmt.expr->kind == ExprKind::Call && stmt.expr->lhs && stmt.expr->lhs->kind == ExprKind::Identifier && m_symbols.resolveBaseTypeName(stmt.expr->lhs->text) == baseVarType && !stmt.expr->arguments.empty()){
            storeArgs = stmt.expr->arguments;
        }
        const MStringView destination = stmt.isConst ? MStringView("__adhd_sv") : stmt.name;
        const auto emitStorageDeclaration = [&](const auto& emitStore){
            emitIndent(out, indent);
            if(stmt.isConst)
                out.append("const ");
            m_typeEmitter.emitTypeCpp(out, *stmt.varType);
            out.push_back(' ');
            out.append(stmt.name.data(), stmt.name.size());
            if(stmt.isConst){
                out.append(" = ([&]()").append(lambdaExceptionSpec()).append("{ ");
                m_typeEmitter.emitTypeCpp(out, *stmt.varType);
                out.append(" __adhd_sv{}; ");
            }
            else{
                out.append("{};\r\n");
                emitIndent(out, indent);
            }
            emitStore();
            out.append(stmt.isConst ? "; return __adhd_sv; }());\r\n" : ";\r\n");
        };
        if(!storeArgs.empty()){
            MString storeCallStr(m_arena);
            if(SimdStorageEmitter(*this).tryEmit(storeCallStr, baseVarType, storeArgs, destination)){
                emitStorageDeclaration([&](){
                    out.append(storeCallStr.data(), storeCallStr.size());
                });
                return true;
            }
        }
        if(stmt.isCtorInit || !stmt.expr)
            return false;
        const b8 fromRegister = IsRegisterPromotableSimdType(stmt.expr->resolvedSimdType);
        StorageVectorSimdInfo srcStorageInfo{};
        if(!fromRegister && !AreCompatibleAlignedUnalignedStorageTypes(GetExprVectorOrMatrixType(*stmt.expr), baseVarType, srcStorageInfo, dstStorageInfo))
            return false;
        emitStorageDeclaration([&](){
            out.append(dstStorageInfo.storeFn.data(), dstStorageInfo.storeFn.size());
            out.push_back('(');
            if(fromRegister)
                emitSimdRegExpr(out, *stmt.expr, dstStorageInfo.canonicalRegType);
            else{
                out.append(srcStorageInfo.loadFn.data(), srcStorageInfo.loadFn.size());
                out.push_back('(');
                emitExpr(out, *stmt.expr);
                out.push_back(')');
            }
            out.append(", ");
            out.append(destination.data(), destination.size());
            out.push_back(')');
        });
        return true;
    }
    return false;
}

void SourceEmitter::emitSimdAssignment(MString& out, const Expr& expr)const{
    const Expr& lhs = *expr.lhs;
    if(!lhs.isSwizzle && IsRegisterPromotableSimdType(lhs.resolvedSimdType)){
        const MStringView simdType = lhs.resolvedSimdType;
        emitExpr(out, lhs);
        out.append(" = ");
        if(expr.op == TokenType::Equal || !SimdBinaryEmitter(*this).tryEmit(out, MapSimdAssignToBinaryOp(expr.op), lhs, *expr.rhs, simdType))
            emitSimdInitializer(out, *expr.rhs, simdType);
        return;
    }
    const MStringView type = lhs.lhs->resolvedSimdType;
    const b8 isDouble = IsDoubleSimdType(type);
    if(!lhs.isSwizzle){
        u32 lane = 0u;
        const b8 dynamic = lhs.kind == ExprKind::Index && !SimdExpressionAnalysis::TryMatchConstLaneIndex(*lhs.rhs, lane);
        if(lhs.kind == ExprKind::MemberAccess)
            lane = MapSwizzleCharToLane(lhs.text[0]);
        const b8 isInt = IsIntSimdType(type);
        const b8 isHalf = type == "VectorHalf";
        Expr dst(m_arena);
        dst.kind = ExprKind::Identifier;
        dst.text = "__adhd_dst";
        dst.resolvedSimdType = type;
        Expr index(m_arena);
        index.kind = ExprKind::Identifier;
        index.text = "__adhd_lane";

        const b8 unary = expr.kind == ExprKind::Unary;
        out.append("([&]()").append(lambdaExceptionSpec()).append("{ ");
        if(!unary){
            out.append("const auto __adhd_src = ");
            emitExpr(out, *expr.rhs);
            out.append("; ");
        }
        out.append("auto& __adhd_dst = ");
        emitExpr(out, *lhs.lhs);
        if(dynamic){
            out.append("; const usize __adhd_lane = static_cast<usize>(");
            emitExpr(out, *lhs.rhs);
            out.push_back(')');
        }
        if(expr.op != TokenType::Equal){
            out.append("; const auto __adhd_old = ");
            emitSimdLaneGetExpr(out, dst, lane, dynamic ? &index : nullptr);
        }
        out.append("; __adhd_dst = ");
        if(isInt)
            out.append(isDouble ? "::VectorDoubleSetInt" : "::VectorSetInt");
        else
            out.append(isDouble ? "::VectorDoubleSet" : "::VectorSet");
        out.append(dynamic ? "ByIndex(" : SimdLaneCallSuffix(lane)).append("__adhd_dst, ");
        if(isInt)
            out.append(isDouble ? "static_cast<u64>(" : "static_cast<u32>(");
        else if(isHalf)
            out.append("::Float16(");
        if(unary)
            out.append(expr.op == TokenType::PlusPlus ? "__adhd_old + " : "__adhd_old - ").append(isHalf ? "::Float16(1.0f)" : "1");
        else{
            if(expr.op != TokenType::Equal)
                out.append("__adhd_old").append(SimdBinaryScalarOpSymbol(MapSimdAssignToBinaryOp(expr.op)));
            out.append("__adhd_src");
        }
        if(isInt || isHalf)
            out.push_back(')');
        if(dynamic)
            out.append(", __adhd_lane");
        out.append("); return ");
        if(unary && expr.isPostfix)
            out.append("__adhd_old");
        else
            emitSimdLaneGetExpr(out, dst, lane, dynamic ? &index : nullptr);
        out.append("; }())");
        return;
    }
    const u32 width = static_cast<u32>(lhs.text.size());
    Array<u32, 4> writeLanes{ 0u, 1u, 2u, 3u };
    for(u32 i = 0u; i < width; ++i)
        writeLanes[MapSwizzleCharToLane(lhs.text[i])] = 4u + i;

    out.append("([&]()").append(lambdaExceptionSpec()).append("{ const auto __adhd_src = ");
    emitSimdRegExpr(out, *expr.rhs, type, width);
    out.append("; auto& __adhd_dst = ");
    emitExpr(out, *lhs.lhs);
    out.append("; const auto __adhd_value = ");
    if(expr.op == TokenType::Equal){
        if(type == "VectorHalf")
            out.append("::Half4::FromFloatVec(__adhd_src).toFloatVec()");
        else
            out.append("__adhd_src");
    }
    else{
        Expr dst(m_arena);
        dst.kind = ExprKind::Identifier;
        dst.text = "__adhd_dst";
        dst.resolvedSimdType = type;
        Expr selected(m_arena);
        selected.kind = ExprKind::MemberAccess;
        selected.lhs = &dst;
        selected.resolvedSimdType = type;
        selected.text = lhs.text;
        selected.isSwizzle = true;
        Expr src(m_arena);
        src.kind = ExprKind::Identifier;
        src.text = "__adhd_src";
        src.resolvedSimdType = type;
        if(!SimdBinaryEmitter(*this).tryEmit(out, MapSimdAssignToBinaryOp(expr.op), selected, src, type))
            TerminateInvariant();
    }
    out.append(isDouble ? "; __adhd_dst = ::VectorDoublePermute<" : "; __adhd_dst = ::VectorPermute<");
    for(u32 i = 0u; i < 4u; ++i){
        if(i != 0u)
            out.append(", ");
        AppendUnsignedDecimal(out, writeLanes[i]);
        out.push_back('u');
    }
    out.append(">(__adhd_dst, __adhd_value); return ");
    if(width < 4u){
        out.append(isDouble ? "::VectorDoubleAndInt(" : "::VectorAndInt(");
        out.append("__adhd_value, ").append(SimdInPlaceLaneMaskConstant(width == 2u ? 0x3u : 0x7u, isDouble)).push_back(')');
    }
    else
        out.append("__adhd_value");
    out.append("; }())");
}

b8 SourceEmitter::tryEmitSimdAssignStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    if(stmt.expr && stmt.expr->kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(stmt.expr->op) && stmt.expr->lhs && stmt.expr->rhs){
        const Expr& lhs = *stmt.expr->lhs;
        const Expr& rhs = *stmt.expr->rhs;

        if(lhs.isSwizzle || IsRegisterPromotableSimdType(lhs.resolvedSimdType)){
            emitIndent(out, indent);
            emitSimdAssignment(out, *stmt.expr);
            out.append(";\r\n");
            return true;
        }

        if(stmt.expr->op == TokenType::Equal && rhs.kind == ExprKind::Call && rhs.lhs && rhs.lhs->kind == ExprKind::Identifier && !rhs.arguments.empty()){
            const MStringView rhsBaseCallee = m_symbols.resolveBaseTypeName(rhs.lhs->text);
            if(SymbolTable::IsSimdOrUnalignedStorageType(rhsBaseCallee)){
                MString lhsExprText(m_arena);
                emitExpr(lhsExprText, lhs);
                MString storeCallStr(m_arena);
                if(SimdStorageEmitter(*this).tryEmit(storeCallStr, rhsBaseCallee, rhs.arguments, MStringView(lhsExprText.data(), lhsExprText.size()))){
                    emitIndent(out, indent);
                    out.append(storeCallStr.data(), storeCallStr.size());
                    out.append(";\r\n");
                    return true;
                }
            }
        }

        const MStringView lhsStorageType = GetExprVectorOrMatrixType(lhs);
        StorageVectorSimdInfo lhsStorageInfo{};
        if(
            stmt.expr->op == TokenType::Equal
            && !lhsStorageType.empty()
            && !IsRegisterPromotableSimdType(lhsStorageType)
            && TryGetStorageOrRegSimdInfo(lhsStorageType, lhsStorageInfo)
            && !lhsStorageInfo.storeFn.empty()
            && IsRegisterPromotableSimdType(rhs.resolvedSimdType)
        ){
            MString rhsRegStr(m_arena);
            emitSimdRegExpr(rhsRegStr, rhs, lhsStorageInfo.canonicalRegType);
            MString lhsExprText(m_arena);
            emitExpr(lhsExprText, lhs);
            emitIndent(out, indent);
            out.append(lhsStorageInfo.storeFn.data(), lhsStorageInfo.storeFn.size());
            out.push_back('(');
            out.append(rhsRegStr.data(), rhsRegStr.size());
            out.append(", ");
            out.append(lhsExprText.data(), lhsExprText.size());
            out.append(");\r\n");
            return true;
        }
        const MStringView rhsStorageType = GetExprVectorOrMatrixType(rhs);
        StorageVectorSimdInfo rhsStorageInfo{};
        if(
            stmt.expr->op == TokenType::Equal
            && AreCompatibleAlignedUnalignedStorageTypes(rhsStorageType, lhsStorageType, rhsStorageInfo, lhsStorageInfo)
        ){
            MString rhsExprText(m_arena);
            emitExpr(rhsExprText, rhs);
            MString lhsExprText(m_arena);
            emitExpr(lhsExprText, lhs);
            emitIndent(out, indent);
            out.append(lhsStorageInfo.storeFn.data(), lhsStorageInfo.storeFn.size());
            out.push_back('(');
            out.append(rhsStorageInfo.loadFn.data(), rhsStorageInfo.loadFn.size());
            out.push_back('(');
            out.append(rhsExprText.data(), rhsExprText.size());
            out.append("), ");
            out.append(lhsExprText.data(), lhsExprText.size());
            out.append(");\r\n");
            return true;
        }
    }
    return false;
}

b8 SourceEmitter::tryEmitSimdReturnStmt(MString& out, const Stmt& stmt, const u32 indent)const{
    if(stmt.expr && !stmt.expr->wrapInSimdResult && stmt.expr->kind == ExprKind::Call && stmt.expr->lhs && stmt.expr->lhs->kind == ExprKind::Identifier && !stmt.expr->arguments.empty()){
        const MStringView baseCallee = m_symbols.resolveBaseTypeName(stmt.expr->lhs->text);
        if(SymbolTable::IsSimdOrUnalignedStorageType(baseCallee)){
            MString storeCallStr(m_arena);
            if(SimdStorageEmitter(*this).tryEmit(storeCallStr, baseCallee, stmt.expr->arguments, "__adhd_simd_ret")){
                TypeRef retType(m_arena);
                retType.name = stmt.expr->lhs->text;
                emitIndent(out, indent);
                m_typeEmitter.emitTypeCpp(out, retType);
                out.append(" __adhd_simd_ret{};\r\n");
                emitIndent(out, indent);
                out.append(storeCallStr.data(), storeCallStr.size());
                out.append(";\r\n");
                emitIndent(out, indent);
                out.append(m_inGpuCpuCoroutine ? "co_return __adhd_simd_ret;\r\n" : "return __adhd_simd_ret;\r\n");
                return true;
            }
        }
    }
    if(m_activeReturnType && stmt.expr && !stmt.expr->wrapInSimdResult && m_symbols.resolveRefMode(m_activeReturnType) == ParamPassingMode::None){
        const TypeRef* resolvedRet = (!m_activeTemplateParams.empty() && m_activeTemplateArgs.size() == m_activeTemplateParams.size())
            ? m_symbols.substituteTypeParams(*m_activeReturnType, m_activeTemplateParams, m_activeTemplateArgs)
            : m_activeReturnType;
        if(!resolvedRet)
            resolvedRet = m_activeReturnType;
        const TypeRef* unwRet = m_symbols.unwrapTypeAlias(resolvedRet);
        const TypeRef& effRet = unwRet ? *unwRet : *resolvedRet;
        const MStringView dstBase = m_symbols.resolveBaseTypeName(effRet.name);
        const MStringView srcBase = GetExprVectorOrMatrixType(*stmt.expr);
        StorageVectorSimdInfo srcInfo{};
        StorageVectorSimdInfo dstInfo{};
        if(AreCompatibleAlignedUnalignedStorageTypes(srcBase, dstBase, srcInfo, dstInfo)){
            emitIndent(out, indent);
            m_typeEmitter.emitTypeCpp(out, effRet);
            out.append(" __adhd_simd_ret{};\r\n");
            emitIndent(out, indent);
            out.append(dstInfo.storeFn.data(), dstInfo.storeFn.size());
            out.push_back('(');
            out.append(srcInfo.loadFn.data(), srcInfo.loadFn.size());
            out.push_back('(');
            emitExpr(out, *stmt.expr);
            out.append("), __adhd_simd_ret);\r\n");
            emitIndent(out, indent);
            out.append(m_inGpuCpuCoroutine ? "co_return __adhd_simd_ret;\r\n" : "return __adhd_simd_ret;\r\n");
            return true;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

