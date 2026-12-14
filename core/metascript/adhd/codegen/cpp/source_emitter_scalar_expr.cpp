// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "source_emitter.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SourceEmitter::tryEmitScalarFloatExpr(MString& out, const Expr& expr)const{
    if(expr.kind == ExprKind::Unary && expr.lhs && expr.lhs->resolvedScalarType == BuiltinTypeSemantics::Float16ScalarTypeName()
        && (expr.op == TokenType::PlusPlus || expr.op == TokenType::MinusMinus)){
        out.append("([](::Float16& __adhd_value)").append(lambdaExceptionSpec()).append("{ ");
        if(expr.isPostfix)
            out.append("const auto __adhd_old = __adhd_value; ");
        out.append(expr.op == TokenType::PlusPlus ? "__adhd_value += ::Float16(1.0f); " : "__adhd_value -= ::Float16(1.0f); ");
        out.append(expr.isPostfix ? "return __adhd_old; }(" : "return __adhd_value; }(");
        emitExpr(out, *expr.lhs);
        out.append("))");
        return true;
    }
    if(!m_emittingScalarSimd || !BuiltinTypeSemantics::IsFloatScalarType(expr.resolvedScalarType) || expr.resolvedScalarType == BuiltinTypeSemantics::Float16ScalarTypeName() || !expr.lhs || !expr.resolvedSimdType.empty() || !expr.resolvedUnalignedType.empty())
        return false;
    if(expr.kind == ExprKind::Call)
        return tryEmitScalarFloatCall(out, expr);
    const b8 unary = expr.kind == ExprKind::Unary;
    const b8 increment = unary && (expr.op == TokenType::PlusPlus || expr.op == TokenType::MinusMinus);
    const b8 assignment = expr.kind == ExprKind::Binary && (expr.op == TokenType::PlusEqual || expr.op == TokenType::MinusEqual || expr.op == TokenType::StarEqual || expr.op == TokenType::SlashEqual);
    MStringView operation;
    if(unary && expr.op == TokenType::Minus)
        operation = CodegenSymbols::s_ScalarOpNegate;
    else if((expr.kind == ExprKind::Binary && (expr.op == TokenType::Plus || expr.op == TokenType::PlusEqual)) || (increment && expr.op == TokenType::PlusPlus))
        operation = CodegenSymbols::s_ScalarOpAdd;
    else if((expr.kind == ExprKind::Binary && (expr.op == TokenType::Minus || expr.op == TokenType::MinusEqual)) || (increment && expr.op == TokenType::MinusMinus))
        operation = CodegenSymbols::s_ScalarOpSubtract;
    else if(expr.kind == ExprKind::Binary && (expr.op == TokenType::Star || expr.op == TokenType::StarEqual))
        operation = CodegenSymbols::s_ScalarOpMultiply;
    else if(expr.kind == ExprKind::Binary && (expr.op == TokenType::Slash || expr.op == TokenType::SlashEqual))
        operation = CodegenSymbols::s_ScalarOpDivide;
    else
        return false;
    if(!BuiltinTypeSemantics::IsScalarType(expr.lhs->resolvedScalarType) || (!unary && (!expr.rhs || !BuiltinTypeSemantics::IsScalarType(expr.rhs->resolvedScalarType))))
        return false;
    const MStringView f64Name = BuiltinTypeSemantics::Float64ScalarTypeName();
    const b8 isDouble = expr.lhs->resolvedScalarType == f64Name || (!unary && expr.rhs->resolvedScalarType == f64Name);
    const MStringView prefix = CodegenSymbols::SimdPrefix(isDouble);
    const MStringView scalarType = CodegenSymbols::SimdScalarCppType(isDouble);
    if(assignment){
        out.append("([](auto __target, const auto __rhs)").append(lambdaExceptionSpec()).append(" -> decltype(auto){ auto& __lhs = __target(); __lhs = ");
    }
    else if(increment){
        out.append("([](auto& __lhs)").append(lambdaExceptionSpec()).append(" -> decltype(auto){ ");
        if(expr.isPostfix)
            out.append("const auto __old = __lhs; ");
        out.append("__lhs = ");
    }
    out.append(prefix.data(), prefix.size());
    out.append("GetX(");
    out.append(prefix.data(), prefix.size());
    out.append(operation.data(), operation.size());
    out.push_back('(');
    const auto emitOperand = [&](const Expr* value, const MStringView replacement){
        out.append(prefix.data(), prefix.size());
        out.append("Replicate(static_cast<");
        out.append(scalarType.data(), scalarType.size());
        out.append(">(");
        if(replacement.empty())
            emitExpr(out, *value);
        else
            out.append(replacement.data(), replacement.size());
        out.append("))");
    };
    emitOperand(expr.lhs, assignment || increment ? CodegenSymbols::s_ScalarParamLhs : MStringView{});
    if(operation != CodegenSymbols::s_ScalarOpNegate){
        out.append(", ");
        emitOperand(expr.rhs, assignment ? CodegenSymbols::s_ScalarParamRhs : (increment ? CodegenSymbols::s_ScalarUnitOne : MStringView{}));
    }
    out.append("))");
    if(assignment){
        out.append("; return (__lhs); }([&]()").append(lambdaExceptionSpec()).append(" -> decltype(auto){ return (");
        emitExpr(out, *expr.lhs);
        out.append("); }, ");
        emitExpr(out, *expr.rhs);
        out.append("))");
    }
    else if(increment){
        out.append(expr.isPostfix ? "; return __old; }(" : "; return (__lhs); }(");
        emitExpr(out, *expr.lhs);
        out.append("))");
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

