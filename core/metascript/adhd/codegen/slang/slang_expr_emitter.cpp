// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_expr_emitter.h"
#include "slang_semantics.h"
#include "../../sema/const_eval.h"
#include "../../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_expr_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangValueShape{
    u32 lanes = 0u;
    b8 isVector = false;
    b8 isMatrix = false;
    b8 isDouble = false;
    b8 isHalf = false;
    b8 isInt = false;
    b8 isSimdReg = false;
    u32 matRows = 0u;
    u32 matCols = 0u;
};

[[nodiscard]] b8 IsVectorExpr(const Expr& expr, const SymbolTable& symbols)noexcept{
    u32 lanes = 0u;
    if(!expr.resolvedSimdType.empty() && SymbolTable::IsSimdVectorType(expr.resolvedSimdType, lanes))
        return true;
    if(!expr.resolvedUnalignedType.empty() && SymbolTable::IsUnalignedVectorType(expr.resolvedUnalignedType))
        return true;
    if(expr.cachedTypeRef){
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.cachedTypeRef);
        const MStringView baseName = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.cachedTypeRef->name);
        return SymbolTable::IsSimdVectorType(baseName, lanes) || SymbolTable::IsUnalignedVectorType(baseName);
    }
    return false;
}

[[nodiscard]] SlangValueShape InferSlangBaseTypeShape(const MStringView baseName)noexcept{
    SlangValueShape shape{};
    if(baseName.empty())
        return shape;
    if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseName)){
        shape.isVector = true;
        shape.lanes = simdInfo->lanes;
        shape.isDouble = simdInfo->isDoubleReg;
        shape.isHalf = (simdInfo->xyzScalarType == BuiltinTypeSemantics::Float16ScalarTypeName());
        shape.isInt = simdInfo->isIntReg;
        shape.isSimdReg = SymbolTable::IsSimdRegisterVectorType(baseName);
        return shape;
    }
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(baseName)){
        shape.isVector = true;
        shape.lanes = unalignedInfo->lanes;
        shape.isDouble = (unalignedInfo->laneScalarType == BuiltinTypeSemantics::Float64ScalarTypeName()
            || unalignedInfo->laneScalarType == BuiltinTypeSemantics::Int64ScalarTypeName()
            || unalignedInfo->laneScalarType == BuiltinTypeSemantics::UInt64ScalarTypeName());
        shape.isHalf = unalignedInfo->isHalfFloat;
        shape.isInt = BuiltinTypeSemantics::IsIntegerScalarType(unalignedInfo->laneScalarType);
        return shape;
    }
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseName)){
        shape.isMatrix = true;
        shape.isDouble = matInfo->isDoubleReg;
        shape.isSimdReg = SymbolTable::IsSimdRegisterMatrixType(baseName);
        if(matInfo->elemCount == 9u){
            shape.matRows = 3u;
            shape.matCols = 3u;
        }
        else if(matInfo->elemCount == 12u){
            shape.matRows = 3u;
            shape.matCols = 4u;
        }
        else{
            shape.matRows = 4u;
            shape.matCols = 4u;
        }
        return shape;
    }
    if(baseName == BuiltinTypeSemantics::Float64ScalarTypeName() || baseName == BuiltinTypeSemantics::Int64ScalarTypeName() || baseName == BuiltinTypeSemantics::UInt64ScalarTypeName())
        shape.isDouble = true;
    else if(baseName == BuiltinTypeSemantics::Float16ScalarTypeName())
        shape.isHalf = true;
    return shape;
}

[[nodiscard]] SlangValueShape InferSlangExprShape(const Expr& expr, const SymbolTable& symbols)noexcept{
    MStringView exprType = !expr.resolvedSimdType.empty() ? expr.resolvedSimdType : expr.resolvedUnalignedType;
    if(exprType.empty() && expr.cachedTypeRef){
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.cachedTypeRef);
        exprType = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.cachedTypeRef->name);
    }
    if(exprType.empty() && expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isBuiltinCall && !expr.isUserCallableCall)
        exprType = symbols.resolveBaseTypeName(expr.lhs->text);
    SlangValueShape shape = InferSlangBaseTypeShape(exprType);
    if(expr.kind == ExprKind::MemberAccess && expr.isSwizzle && expr.lhs){
        const SlangValueShape lhsShape = InferSlangExprShape(*expr.lhs, symbols);
        if(expr.text.size() >= 1u && expr.text.size() <= 4u){
            shape.isVector = true;
            shape.lanes = static_cast<u32>(expr.text.size());
            shape.isDouble = lhsShape.isDouble;
            shape.isHalf = lhsShape.isHalf;
            shape.isInt = lhsShape.isInt;
            shape.isSimdReg = lhsShape.isSimdReg;
        }
    }
    return shape;
}

void AppendSlangZeroPadArgs(MString& out, const u32 count, const b8 isDouble, const b8 isInt, const b8 isHalf = false){
    const MStringView lit = isInt ? MStringView("0") : (isHalf ? MStringView("0.0h") : (isDouble ? MStringView("0.0") : MStringView("0.0f")));
    for(u32 i = 0u; i < count; ++i){
        out.append(", ");
        out.append(lit.data(), lit.size());
    }
}

void AppendSlangVecTypePrefix(MString& out, const u32 lanes, const b8 isDouble, const b8 isInt, const b8 isHalf = false){
    if(isInt)
        out.append(isDouble ? "int64_t" : "int");
    else if(isHalf)
        out.append("half");
    else
        out.append(isDouble ? "double" : "float");
    out.push_back(static_cast<char>('0' + lanes));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SlangExprEmitter::emitExpr(MString& out, const Expr& expr, const b8 omitOuterBinaryParens)const{
    emitExprImpl(out, expr, omitOuterBinaryParens, true);
}

void SlangExprEmitter::emitExprImpl(MString& out, const Expr& expr, const b8 omitOuterBinaryParens, const b8 padRegSwizzle)const{
    const SymbolTable& symbols = m_typeEmitter.symbols();

    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
        m_typeEmitter.emitCleanNumericLiteral(out, expr.text);
        break;
    case ExprKind::BoolLiteral:
        out.append(expr.text.data(), expr.text.size());
        break;
    case ExprKind::Identifier:{
        MStringView emittedIdent = expr.text;
        if(!expr.isBuiltinConstant && m_groupSharedRemap){
            if(const auto remapIt = m_groupSharedRemap->find(expr.text); remapIt != m_groupSharedRemap->end())
                emittedIdent = MStringView(remapIt.value().data(), remapIt.value().size());
        }
        if(const Stmt* globalConst = symbols.findGlobalConstant(expr.text); globalConst && globalConst->isSlangExtern && !globalConst->slangExportName.empty())
            emittedIdent = globalConst->slangExportName;
        out.append(emittedIdent.data(), emittedIdent.size());
        break;
    }
    case ExprKind::ThisMember:
        if(expr.text.empty()){
            out.append("this");
        }
        else{
            out.append("this.");
            out.append(expr.text.data(), expr.text.size());
        }
        break;
    case ExprKind::MemberAccess:{
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && expr.lhs->callTemplateArgs.empty() && !expr.isPointerMemberAccess && !symbols.findGlobalConstant(expr.lhs->text)){
            const MStringView resolvedBaseType = symbols.resolveBaseTypeName(expr.lhs->text);
            if(BuiltinTypeSemantics::IsNumericScalarType(resolvedBaseType) && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text)){
                const MStringView limitLit = SlangSemantics::MapScalarLimitLiteral(resolvedBaseType, expr.text);
                out.append(limitLit.data(), limitLit.size());
                break;
            }
        }
        const b8 wrapShortRegSwizzle = padRegSwizzle
            && expr.isSwizzle
            && expr.lhs != nullptr
            && SymbolTable::IsSimdRegisterVectorType(expr.resolvedSimdType)
            && expr.text.size() >= 2u
            && expr.text.size() <= 3u;
        const __hidden_adhd_slang_expr_emitter::SlangValueShape swizShape = wrapShortRegSwizzle
            ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(expr, symbols)
            : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
        if(wrapShortRegSwizzle){
            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, swizShape.isDouble, swizShape.isInt, swizShape.isHalf);
            out.push_back('(');
        }
        if(expr.lhs)
            emitExprImpl(out, *expr.lhs, false, false);
        out.push_back('.');
        out.append(expr.text.data(), expr.text.size());
        if(wrapShortRegSwizzle){
            __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, 4u - static_cast<u32>(expr.text.size()), swizShape.isDouble, swizShape.isInt, swizShape.isHalf);
            out.push_back(')');
        }
        break;
    }
    case ExprKind::ScopeAccess:{
        if(!expr.scopeChain.empty()){
            if(const EnumDecl* e = symbols.findEnum(expr.scopeChain[0]); e && e->isSlangExtern && !e->slangExportName.empty()){
                out.append(e->slangExportName.data(), e->slangExportName.size());
                for(usize i = 1u; i < expr.scopeChain.size(); ++i){
                    out.append("::");
                    out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
                }
                break;
            }
            if(const ClassDecl* c = symbols.findClass(expr.scopeChain[0]); c && c->isSlangExtern && !c->slangExportName.empty()){
                out.append(c->slangExportName.data(), c->slangExportName.size());
                for(usize i = 1u; i < expr.scopeChain.size(); ++i){
                    out.append("::");
                    out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
                }
                break;
            }
        }
        for(usize i = 0u; i < expr.scopeChain.size(); ++i){
            if(i > 0u)
                out.append("::");
            out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
        }
        break;
    }
    case ExprKind::Index:
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        out.push_back('[');
        if(expr.rhs)
            emitExpr(out, *expr.rhs);
        out.push_back(']');
        break;
    case ExprKind::Unary:
        if(expr.isPostfix){
            if(expr.lhs)
                emitExprImpl(out, *expr.lhs, false, padRegSwizzle);
            out.append(expr.text.data(), expr.text.size());
        }
        else{
            out.append(expr.text.data(), expr.text.size());
            if(expr.lhs){
                const b8 wrapPrefixChild = (expr.lhs->kind == ExprKind::Unary && !expr.lhs->isPostfix);
                if(wrapPrefixChild)
                    out.push_back('(');
                emitExprImpl(out, *expr.lhs, false, padRegSwizzle);
                if(wrapPrefixChild)
                    out.push_back(')');
            }
        }
        break;
    case ExprKind::Binary:{
        b8 rhsPadRegSwizzle = padRegSwizzle;
        if(expr.op == TokenType::Equal && expr.lhs){
            const __hidden_adhd_slang_expr_emitter::SlangValueShape lhsShape = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.lhs, symbols);
            if(lhsShape.isVector && lhsShape.lanes < 4u)
                rhsPadRegSwizzle = false;
        }
        if(!omitOuterBinaryParens)
            out.push_back('(');
        if(expr.lhs)
            emitExprImpl(out, *expr.lhs, false, padRegSwizzle);
        out.push_back(' ');
        out.append(expr.text.data(), expr.text.size());
        out.push_back(' ');
        if(expr.rhs)
            emitExprImpl(out, *expr.rhs, false, rhsPadRegSwizzle);
        if(!omitOuterBinaryParens)
            out.push_back(')');
        break;
    }
    case ExprKind::Cast:
        if(expr.targetType)
            m_typeEmitter.emitType(out, *expr.targetType);
        out.push_back('(');
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        out.push_back(')');
        break;
    case ExprKind::BitCast:
        out.append("bit_cast<");
        if(expr.targetType)
            m_typeEmitter.emitType(out, *expr.targetType);
        out.append(">(");
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        out.push_back(')');
        break;
    case ExprKind::LayoutQuery:
        out.append("sizeof(");
        if(expr.targetType)
            m_typeEmitter.emitType(out, *expr.targetType);
        out.push_back(')');
        break;
    case ExprKind::Call:
        emitCallExpr(out, expr);
        break;
    default:
        break;
    }
}

void SlangExprEmitter::emitCallExpr(MString& out, const Expr& expr)const{
    const SymbolTable& symbols = m_typeEmitter.symbols();

    if(expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.arguments.empty()){
        const TypeRef* recvType = expr.lhs->lhs->cachedTypeRef ? symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef) : nullptr;
        const MStringView recvBase = recvType ? symbols.resolveBaseTypeName(recvType->name) : MStringView{};
        if(recvBase == "Optional"){
            if(expr.lhs->text == "has_value"){
                out.push_back('(');
                emitExpr(out, *expr.lhs->lhs);
                out.append(".hasValue)");
                return;
            }
            if(expr.lhs->text == "value"){
                out.push_back('(');
                emitExpr(out, *expr.lhs->lhs);
                out.append(".value)");
                return;
            }
        }
        else if(recvBase == "Array" && recvType->templateArgs.size() >= 2u){
            if(expr.lhs->text == "size"){
                u64 count = 0u;
                if(TryEvaluateGpuHandleArrayExtent(recvType->templateArgs[1], symbols, count)){
                    AppendUnsignedDecimal(out, static_cast<u32>(count));
                    out.push_back('u');
                }
                else{
                    out.append("uint(");
                    m_typeEmitter.emitTypeArg(out, recvType->templateArgs[1]);
                    out.push_back(')');
                }
                return;
            }
            if(expr.lhs->text == "empty"){
                out.append("false");
                return;
            }
        }
    }

    if(expr.isGpuLoadMaterial() && expr.resolvedMaterialInterface){
        const ClassDecl& iface = *expr.resolvedMaterialInterface;
        if(iface.isImported && !iface.cppNamespace.empty()){
            out.append(iface.cppNamespace.data(), iface.cppNamespace.size());
            out.append("::");
        }
        out.append("__adhd_material_load_");
        out.append(iface.name.data(), iface.name.size());
        out.push_back('(');
        for(usize i = 0u; i < expr.arguments.size(); ++i){
            if(i > 0u)
                out.append(", ");
            if(expr.arguments[i])
                emitExprImpl(out, *expr.arguments[i], false, false);
        }
        out.push_back(')');
        return;
    }

    if(expr.isBuiltinCall && expr.lhs){

        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView callee = expr.lhs->text;
            const SlangBuiltinCallInfo builtinInfo = SlangSemantics::LookupBuiltinCall(callee);
            switch(builtinInfo.kind){
            case SlangBuiltinCallKind::DirectRename:{
                const b8 padArgs = (callee != "Dot" && callee != "Length");
                out.append(builtinInfo.slangName.data(), builtinInfo.slangName.size());
                out.push_back('(');
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        emitExprImpl(out, *expr.arguments[i], false, padArgs);
                }
                out.push_back(')');
                return;
            }
            case SlangBuiltinCallKind::LengthSq:{
                out.append("dot((");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExprImpl(out, *expr.arguments[0], false, false);
                out.append("), (");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExprImpl(out, *expr.arguments[0], false, false);
                out.append("))");
                return;
            }
            case SlangBuiltinCallKind::IsFinite:
            case SlangBuiltinCallKind::IsNaN:
            case SlangBuiltinCallKind::IsInf:{
                const b8 isVec = !expr.arguments.empty() && expr.arguments[0] && __hidden_adhd_slang_expr_emitter::IsVectorExpr(*expr.arguments[0], symbols);
                if(builtinInfo.kind == SlangBuiltinCallKind::IsFinite)
                    out.append(isVec ? "all(isfinite(" : "isfinite(");
                else if(builtinInfo.kind == SlangBuiltinCallKind::IsNaN)
                    out.append(isVec ? "any(isnan(" : "isnan(");
                else
                    out.append(isVec ? "any(isinf(" : "isinf(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExprImpl(out, *expr.arguments[0], false, false);
                out.append(isVec ? "))" : ")");
                return;
            }
            case SlangBuiltinCallKind::Cross:{
                if(expr.arguments.size() == 2u && expr.arguments[0] && expr.arguments[1]){
                    const __hidden_adhd_slang_expr_emitter::SlangValueShape arg0Shape = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols);
                    const __hidden_adhd_slang_expr_emitter::SlangValueShape arg1Shape = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[1], symbols);
                    const __hidden_adhd_slang_expr_emitter::SlangValueShape resShape = __hidden_adhd_slang_expr_emitter::InferSlangBaseTypeShape(expr.resolvedSimdType);
                    const b8 wrapTo4 = resShape.isVector && resShape.lanes == 4u;
                    if(wrapTo4){
                        __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, resShape.isDouble, false, resShape.isHalf);
                        out.push_back('(');
                    }
                    out.append("cross(");
                    const auto emitCrossArg = [&](const Expr& a, const __hidden_adhd_slang_expr_emitter::SlangValueShape& s){
                        if(s.isVector && s.lanes == 4u){
                            out.push_back('(');
                            emitExprImpl(out, a, false, false);
                            out.append(").xyz");
                        }
                        else{
                            emitExprImpl(out, a, false, false);
                        }
                    };
                    emitCrossArg(*expr.arguments[0], arg0Shape);
                    out.append(", ");
                    emitCrossArg(*expr.arguments[1], arg1Shape);
                    out.push_back(')');
                    if(wrapTo4){
                        __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, 1u, resShape.isDouble, false, resShape.isHalf);
                        out.push_back(')');
                    }
                    return;
                }
                break;
            }
            case SlangBuiltinCallKind::LaneVectorPass:{
                const __hidden_adhd_slang_expr_emitter::SlangValueShape arg0Shape = (!expr.arguments.empty() && expr.arguments[0])
                    ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols)
                    : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
                const b8 wrapToReg4 = SymbolTable::IsSimdRegisterVectorType(expr.resolvedSimdType)
                    && arg0Shape.isVector
                    && arg0Shape.lanes >= 2u
                    && arg0Shape.lanes < 4u;
                if(wrapToReg4){
                    __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, arg0Shape.isDouble, false, arg0Shape.isHalf);
                    out.push_back('(');
                }
                out.append(builtinInfo.slangName.data(), builtinInfo.slangName.size());
                out.push_back('(');
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        emitExprImpl(out, *expr.arguments[i], false, !wrapToReg4);
                }
                out.push_back(')');
                if(wrapToReg4){
                    __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, 4u - arg0Shape.lanes, arg0Shape.isDouble, false, arg0Shape.isHalf);
                    out.push_back(')');
                }
                return;
            }
            case SlangBuiltinCallKind::Mul:{
                if(expr.arguments.size() == 2u && expr.arguments[0] && expr.arguments[1]){
                    const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols);
                    const __hidden_adhd_slang_expr_emitter::SlangValueShape s1 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[1], symbols);
                    const auto emitMulVec = [&](const Expr& vecArg, const __hidden_adhd_slang_expr_emitter::SlangValueShape& vecShape, const __hidden_adhd_slang_expr_emitter::SlangValueShape& matShape){
                        if(matShape.matCols == 4u && vecShape.isVector && vecShape.lanes >= 2u && vecShape.lanes < 4u){
                            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, matShape.isDouble, false);
                            out.push_back('(');
                            emitExprImpl(out, vecArg, false, false);
                            if(vecShape.lanes == 2u)
                                out.append(matShape.isDouble ? ", 0.0, 1.0)" : ", 0.0f, 1.0f)");
                            else
                                out.append(matShape.isDouble ? ", 1.0)" : ", 1.0f)");
                        }
                        else{
                            emitExpr(out, vecArg);
                        }
                    };
                    out.append("mul(");
                    if(!s0.isMatrix && s1.isMatrix){
                        emitExpr(out, *expr.arguments[1]);
                        out.append(", ");
                        emitMulVec(*expr.arguments[0], s0, s1);
                    }
                    else if(s0.isMatrix && !s1.isMatrix){
                        emitExpr(out, *expr.arguments[0]);
                        out.append(", ");
                        emitMulVec(*expr.arguments[1], s1, s0);
                    }
                    else{
                        emitExpr(out, *expr.arguments[0]);
                        out.append(", ");
                        emitExpr(out, *expr.arguments[1]);
                    }
                    out.push_back(')');
                    return;
                }
                break;
            }
            case SlangBuiltinCallKind::MatrixInverse:{
                const __hidden_adhd_slang_expr_emitter::SlangValueShape arg0Shape = (!expr.arguments.empty() && expr.arguments[0])
                    ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols)
                    : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
                out.append(arg0Shape.isDouble ? "__adhd_matrix_inverse_d(" : "__adhd_matrix_inverse_f(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.push_back(')');
                return;
            }
            case SlangBuiltinCallKind::MatrixDeterminantVec:{
                const __hidden_adhd_slang_expr_emitter::SlangValueShape arg0Shape = (!expr.arguments.empty() && expr.arguments[0])
                    ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols)
                    : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
                __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, arg0Shape.isDouble, false);
                out.append("(determinant(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append("))");
                return;
            }
            case SlangBuiltinCallKind::DivideUp:{
                out.append("(((");
                if(expr.arguments.size() >= 1u && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append(") + (");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.append(") - 1) / (");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.append("))");
                return;
            }
            case SlangBuiltinCallKind::AlignUp:{
                out.append("((((");
                if(expr.arguments.size() >= 1u && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append(") + (");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.append(") - 1) / (");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.append(")) * (");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitExpr(out, *expr.arguments[1]);
                out.append("))");
                return;
            }
            case SlangBuiltinCallKind::MatrixIdentity:{
                MStringView targetMat = "float4x4";
                b8 is3x3 = false;
                if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type){
                    const MStringView baseMat = symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
                    if(const MStringView mappedMat = SlangSemantics::MapMatrixType(baseMat); !mappedMat.empty()){
                        targetMat = mappedMat;
                        is3x3 = (mappedMat == "float3x3" || mappedMat == "double3x3");
                    }
                }
                out.append(targetMat.data(), targetMat.size());
                out.append(is3x3 ? "(1, 0, 0, 0, 1, 0, 0, 0, 1)" : "(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)");
                return;
            }
            case SlangBuiltinCallKind::Unsupported:{
                if(const MStringView shaderFn = FindShaderBuiltinFunctionSlangName(callee); !shaderFn.empty()){
                    out.append(shaderFn.data(), shaderFn.size());
                    if(IsShaderBuiltinVarExpr(callee))
                        return;
                    out.push_back('(');
                    for(usize i = 0u; i < expr.arguments.size(); ++i){
                        if(i > 0u)
                            out.append(", ");
                        if(expr.arguments[i])
                            emitExpr(out, *expr.arguments[i]);
                    }
                    out.push_back(')');
                    return;
                }
                break;
            }
            }
        }
    }

    if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall){
        const MStringView baseCallee = symbols.resolveBaseTypeName(expr.lhs->text);
        if(baseCallee == "Optional"){
            if(expr.arguments.empty()){
                out.append("none");
                return;
            }
            out.append("Optional");
            m_typeEmitter.emitTypeArgList(out, expr.callTemplateArgs);
            out.push_back('(');
            for(usize i = 0u; i < expr.arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(expr.arguments[i])
                    emitExpr(out, *expr.arguments[i]);
            }
            out.push_back(')');
            return;
        }
        if(baseCallee == "Array" && expr.callTemplateArgs.size() >= 2u){
            MString arrType(m_arena);
            if(expr.callTemplateArgs[0].type)
                m_typeEmitter.emitType(arrType, *expr.callTemplateArgs[0].type);
            arrType.push_back('[');
            m_typeEmitter.emitTypeArg(arrType, expr.callTemplateArgs[1]);
            arrType.push_back(']');
            if(expr.arguments.empty()){
                out.push_back('(');
                out.append(arrType.data(), arrType.size());
                out.append(")(");
                if(expr.cachedTypeRef)
                    m_typeEmitter.emitTypeDefaultValue(out, *expr.cachedTypeRef);
                else
                    out.append("{}");
                out.push_back(')');
            }
            else{
                out.append(arrType.data(), arrType.size());
                out.push_back('(');
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        emitExpr(out, *expr.arguments[i]);
                }
                out.push_back(')');
            }
            return;
        }
        if(!SlangSemantics::MapBuiltinValueType(baseCallee).empty()){
            emitBuiltinConstructExpr(out, baseCallee, expr.arguments);
            return;
        }
        const GpuHandleKind::Enum gpuHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee);
        if(gpuHandleKind != GpuHandleKind::None){
            const TypeRef* elemType = (!expr.callTemplateArgs.empty() ? expr.callTemplateArgs[0].type : nullptr);
            const ParamPassingMode::Enum mode =
                BuiltinTypeSemantics::IsGpuWritableHandleKind(gpuHandleKind) ? ParamPassingMode::Mut : ParamPassingMode::In;
            m_typeEmitter.emitGpuHandleType(out, gpuHandleKind, mode, elemType);
            out.append(".__make(");
            if(expr.arguments.empty()){
                out.append(gpuHandleKind == GpuHandleKind::Span ? "0xFFFFFFFFu, 0u, 0u" : "0xFFFFFFFFu");
            }
            else{
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        emitExpr(out, *expr.arguments[i]);
                }
            }
            out.push_back(')');
            return;
        }
        if(const ClassDecl* cls = symbols.findClass(baseCallee); cls && cls->isSlangExtern && !cls->slangExportName.empty()){
            out.append(cls->slangExportName.data(), cls->slangExportName.size());
            m_typeEmitter.emitTypeArgList(out, expr.callTemplateArgs);
            out.push_back('(');
            for(usize i = 0u; i < expr.arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(expr.arguments[i])
                    emitExpr(out, *expr.arguments[i]);
            }
            out.push_back(')');
            return;
        }
    }

    if(!expr.isBuiltinCall && expr.lhs){
        if(expr.isUserCallableCall && expr.lhs->kind == ExprKind::Identifier){
            const usize argCount = expr.arguments.size();
            const MethodDecl* fn = symbols.findFreeFunction(expr.lhs->text, &argCount);
            if(!fn)
                fn = symbols.findFreeFunction(expr.lhs->text);
            if(fn && fn->isSlangExtern && !fn->slangExportName.empty()){
                out.append(fn->slangExportName.data(), fn->slangExportName.size());
                m_typeEmitter.emitTypeArgList(out, expr.callTemplateArgs);
                out.push_back('(');
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(expr.arguments[i])
                        emitExpr(out, *expr.arguments[i]);
                }
                out.push_back(')');
                return;
            }
        }
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
            const usize argCount = expr.arguments.size();
            if(const ClassDecl* cls = symbols.findClass(expr.lhs->scopeChain[0]); cls && cls->isSlangExtern){
                const MethodDecl* m = symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
                if(m && m->isSlangExtern && !m->slangExportName.empty()){
                    if(m->slangExportName.find("::") != MStringView::npos || cls->slangExportName.empty()){
                        out.append(m->slangExportName.data(), m->slangExportName.size());
                    }
                    else{
                        out.append(cls->slangExportName.data(), cls->slangExportName.size());
                        out.append("::");
                        out.append(m->slangExportName.data(), m->slangExportName.size());
                    }
                    m_typeEmitter.emitTypeArgList(out, expr.callTemplateArgs);
                    out.push_back('(');
                    for(usize i = 0u; i < expr.arguments.size(); ++i){
                        if(i > 0u)
                            out.append(", ");
                        if(expr.arguments[i])
                            emitExpr(out, *expr.arguments[i]);
                    }
                    out.push_back(')');
                    return;
                }
            }
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
            const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
            const usize argCount = expr.arguments.size();
            if(const ClassDecl* cls = symbols.findClass(recvBase); cls && cls->isSlangExtern){
                const MethodDecl* m = symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                if(m && m->isSlangExtern && !m->slangExportName.empty()){
                    const usize sep = m->slangExportName.rfind("::");
                    const MStringView leafName = (sep != MStringView::npos) ? m->slangExportName.substr(sep + 2u) : m->slangExportName;
                    emitExprImpl(out, *expr.lhs->lhs, false, false);
                    out.push_back('.');
                    out.append(leafName.data(), leafName.size());
                    m_typeEmitter.emitTypeArgList(out, expr.callTemplateArgs);
                    out.push_back('(');
                    for(usize i = 0u; i < expr.arguments.size(); ++i){
                        if(i > 0u)
                            out.append(", ");
                        if(expr.arguments[i])
                            emitExpr(out, *expr.arguments[i]);
                    }
                    out.push_back(')');
                    return;
                }
            }
        }
    }

    const MethodDecl* targetMethod = nullptr;
    if(!expr.isBuiltinCall){
        if(expr.resolvedCallee){
            targetMethod = expr.resolvedCallee;
        }
        else if(expr.lhs){
            const usize argCount = expr.arguments.size();
            if(expr.isUserCallableCall && expr.lhs->kind == ExprKind::Identifier){
                targetMethod = symbols.findFreeFunction(expr.lhs->text, &argCount);
                if(!targetMethod)
                    targetMethod = symbols.findFreeFunction(expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::ThisMember && m_ownerClass){
                targetMethod = symbols.findClassMethod(*m_ownerClass, expr.lhs->text, &argCount);
                if(!targetMethod)
                    targetMethod = symbols.findClassMethod(*m_ownerClass, expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
                const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
                const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
                if(const ClassDecl* cls = symbols.findClass(recvBase)){
                    targetMethod = symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                    if(!targetMethod)
                        targetMethod = symbols.findClassMethod(*cls, expr.lhs->text);
                }
            }
            else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
                if(const ClassDecl* cls = symbols.findClass(symbols.resolveBaseTypeName(expr.lhs->scopeChain[0]))){
                    targetMethod = symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
                    if(!targetMethod)
                        targetMethod = symbols.findClassMethod(*cls, expr.lhs->scopeChain[1]);
                }
            }
        }
    }

    const u8 semMask = (targetMethod && !targetMethod->isConstructor && !targetMethod->isSlangExtern && !SymbolTable::IsShaderEntrypoint(*targetMethod))
        ? targetMethod->deducedKernelSemanticMask
        : KernelSemanticBit::None;

    if(expr.lhs)
        emitExpr(out, *expr.lhs);
    m_typeEmitter.emitTypeArgList(out, expr.callTemplateArgs);
    out.push_back('(');
    b8 needArgComma = false;
    if((semMask & KernelSemanticBit::DispatchThreadId) != 0u){
        out.append("__adhd_tid");
        needArgComma = true;
    }
    if((semMask & KernelSemanticBit::GroupThreadId) != 0u){
        if(needArgComma) out.append(", ");
        out.append("__adhd_gtid");
        needArgComma = true;
    }
    if((semMask & KernelSemanticBit::GroupId) != 0u){
        if(needArgComma) out.append(", ");
        out.append("__adhd_gid");
        needArgComma = true;
    }
    if((semMask & KernelSemanticBit::GroupIndex) != 0u){
        if(needArgComma) out.append(", ");
        out.append("__adhd_gidx");
        needArgComma = true;
    }
    for(usize i = 0u; i < expr.arguments.size(); ++i){
        if(needArgComma)
            out.append(", ");
        needArgComma = true;
        if(expr.arguments[i])
            emitExpr(out, *expr.arguments[i]);
    }
    out.push_back(')');
}

void SlangExprEmitter::emitBuiltinConstructExpr(MString& out, const MStringView baseType, const Span<const Expr* const> arguments)const{
    const SymbolTable& symbols = m_typeEmitter.symbols();
    const MStringView slangBuiltinType = SlangSemantics::MapBuiltinValueType(baseType);
    if(slangBuiltinType.empty())
        return;

    const __hidden_adhd_slang_expr_emitter::SlangValueShape dstShape = __hidden_adhd_slang_expr_emitter::InferSlangBaseTypeShape(baseType);
    out.append(slangBuiltinType.data(), slangBuiltinType.size());
    out.push_back('(');

    if(dstShape.isMatrix){
        if(arguments.empty()){
            out.push_back('0');
        }
        else if(arguments.size() == 1u && arguments[0]){
            const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols);
            if(!s0.isVector && !s0.isMatrix){
                for(u32 r = 0u; r < dstShape.matRows; ++r){
                    if(r > 0u)
                        out.append(", ");
                    __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, dstShape.matCols, dstShape.isDouble, false);
                    out.push_back('(');
                    emitExpr(out, *arguments[0]);
                    out.push_back(')');
                }
            }
            else if(s0.isMatrix && dstShape.matRows == 4u && s0.matRows == 3u && (s0.matCols == 3u || s0.matCols == 4u)){
                for(u32 r = 0u; r < 3u; ++r){
                    if(r > 0u)
                        out.append(", ");
                    if(s0.matCols == 3u){
                        __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, dstShape.isDouble, false);
                        out.append("((");
                        emitExpr(out, *arguments[0]);
                        out.append(")[");
                        AppendUnsignedDecimal(out, r);
                        out.append(dstShape.isDouble ? "], 0.0)" : "], 0.0f)");
                    }
                    else{
                        out.push_back('(');
                        emitExpr(out, *arguments[0]);
                        out.append(")[");
                        AppendUnsignedDecimal(out, r);
                        out.push_back(']');
                    }
                }
                out.append(", ");
                __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, dstShape.isDouble, false);
                out.append(dstShape.isDouble ? "(0.0, 0.0, 0.0, 1.0)" : "(0.0f, 0.0f, 0.0f, 1.0f)");
            }
            else{
                emitExpr(out, *arguments[0]);
            }
        }
        else if(dstShape.matRows == 4u && arguments.size() == 3u && arguments[0] && __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols).isVector){
            for(usize i = 0u; i < 3u; ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    emitExpr(out, *arguments[i]);
            }
            out.append(", ");
            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, dstShape.isDouble, false);
            out.append(dstShape.isDouble ? "(0.0, 0.0, 0.0, 1.0)" : "(0.0f, 0.0f, 0.0f, 1.0f)");
        }
        else{
            for(usize i = 0u; i < arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    emitExpr(out, *arguments[i]);
            }
        }
        out.push_back(')');
        return;
    }

    if(dstShape.isVector){
        if(arguments.empty()){
            out.push_back('0');
        }
        else if(arguments.size() == 1u && arguments[0]){
            const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols);
            if(!s0.isVector && !s0.isMatrix){
                emitExpr(out, *arguments[0]);
            }
            else if(s0.lanes < dstShape.lanes){
                emitExprImpl(out, *arguments[0], false, false);
                __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, dstShape.lanes - s0.lanes, dstShape.isDouble, dstShape.isInt, dstShape.isHalf);
            }
            else if(s0.lanes > dstShape.lanes){
                out.push_back('(');
                emitExprImpl(out, *arguments[0], false, false);
                out.append(dstShape.lanes == 2u ? ").xy" : ").xyz");
            }
            else{
                emitExprImpl(out, *arguments[0], false, false);
            }
        }
        else if(arguments.size() == 2u && arguments[0] && arguments[1]){
            const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols);
            const __hidden_adhd_slang_expr_emitter::SlangValueShape s1 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[1], symbols);
            if(dstShape.lanes == 4u && s0.isVector && s0.lanes == 4u && !s1.isVector){
                out.push_back('(');
                emitExprImpl(out, *arguments[0], false, false);
                out.append(").xyz, ");
                emitExpr(out, *arguments[1]);
            }
            else{
                emitExprImpl(out, *arguments[0], false, false);
                out.append(", ");
                emitExprImpl(out, *arguments[1], false, false);
            }
        }
        else{
            for(usize i = 0u; i < arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    emitExprImpl(out, *arguments[i], false, false);
            }
        }
        out.push_back(')');
        return;
    }

    for(usize i = 0u; i < arguments.size(); ++i){
        if(i > 0u)
            out.append(", ");
        if(arguments[i])
            emitExpr(out, *arguments[i]);
    }
    out.push_back(')');
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

