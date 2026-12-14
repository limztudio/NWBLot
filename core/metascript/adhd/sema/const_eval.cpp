// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "const_eval.h"

#include "type_utils.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/literal_decoder.h>

#include <global/source_text.h>

#include <cmath>
#include <compare>
#include <cstdlib>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_const_eval{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] constexpr b8 TryEvaluateIntegerScalarLimit(const MStringView scalarType, const MStringView member, i64& outVal)noexcept{
    b8 isMin = false;
    if(!BuiltinTypeSemantics::TryMapScalarLimitMember(member, nullptr, &isMin))
        return false;
    const BuiltinScalarTypeInfo* info = BuiltinTypeSemantics::FindBuiltinScalarType(scalarType);
    if(!info || !info->isInteger)
        return false;
    outVal = isMin ? info->minIntValue : info->maxIntValue;
    return true;
}

[[nodiscard]] const BuiltinScalarTypeInfo* IntegralCastType(const TypeRef* type, const SymbolTable& symbols)noexcept{
    if(!type)
        return nullptr;
    MStringView name = symbols.resolveBaseTypeName(type->name);
    if(const EnumDecl* decl = symbols.findEnum(name))
        name = decl->sizeTypeName;
    return BuiltinTypeSemantics::IsIntegralOrBoolScalarType(name) ? BuiltinTypeSemantics::FindBuiltinScalarType(name) : nullptr;
}

[[nodiscard]] constexpr i64 ConvertIntegralConstant(const i64 value, const BuiltinScalarTypeInfo& type)noexcept{
    if(BuiltinTypeSemantics::IsBoolScalarType(type.adhdName))
        return value != 0 ? 1 : 0;
    const u32 shift = static_cast<u32>((sizeof(u64) - type.byteSize) * 8u);
    const u64 bits = static_cast<u64>(value) << shift;
    return type.isSigned ? static_cast<i64>(bits) >> shift : static_cast<i64>(bits >> shift);
}

[[nodiscard]] b8 IsValidConstTemplateArgGlobal(const Stmt* globalConst, const SymbolTable& symbols)noexcept{
    if(!globalConst || !globalConst->varType)
        return false;
    const MStringView baseName = symbols.resolveBaseTypeName(globalConst->varType->name);
    return BuiltinTypeSemantics::IsIntegralOrBoolScalarType(baseName) || symbols.isEnumType(baseName);
}


[[nodiscard]] constexpr b8 TryApplyUnaryConstantOp(const TokenType::Enum op, const i64 inner, i64& outVal)noexcept{
    switch(op){
    case TokenType::Plus: outVal = +inner; return true;
    case TokenType::Minus: outVal = static_cast<i64>(0u - static_cast<u64>(inner)); return true;
    case TokenType::Tilde: outVal = ~inner; return true;
    case TokenType::Bang: outVal = (inner == 0) ? 1 : 0; return true;
    default: return false;
    }
}

[[nodiscard]] constexpr b8 TryApplyBinaryConstantOp(const TokenType::Enum op, const i64 lhsVal, const i64 rhsVal, const BuiltinScalarTypeInfo& type, i64& outVal)noexcept{
    const b8 isSigned = type.isSigned;
    if(OperatorSemantics::IsBoolReturnOperatorToken(op)){
        const auto order = isSigned ? lhsVal <=> rhsVal : static_cast<u64>(lhsVal) <=> static_cast<u64>(rhsVal);
        switch(op){
        case TokenType::EqualEqual: outVal = order == 0; return true;
        case TokenType::BangEqual: outVal = order != 0; return true;
        case TokenType::Less: outVal = order < 0; return true;
        case TokenType::LessEqual: outVal = order <= 0; return true;
        case TokenType::Greater: outVal = order > 0; return true;
        case TokenType::GreaterEqual: outVal = order >= 0; return true;
        default: return false;
        }
    }
    switch(op){
    case TokenType::Plus: outVal = static_cast<i64>(static_cast<u64>(lhsVal) + static_cast<u64>(rhsVal)); return true;
    case TokenType::Minus: outVal = static_cast<i64>(static_cast<u64>(lhsVal) - static_cast<u64>(rhsVal)); return true;
    case TokenType::Star: outVal = static_cast<i64>(static_cast<u64>(lhsVal) * static_cast<u64>(rhsVal)); return true;
    case TokenType::Slash:
        if(rhsVal == 0 || (isSigned && lhsVal == Limit<i64>::s_Min && rhsVal == -1))
            return false;
        outVal = isSigned ? lhsVal / rhsVal : static_cast<i64>(static_cast<u64>(lhsVal) / static_cast<u64>(rhsVal));
        return true;
    case TokenType::Percent:
        if(rhsVal == 0)
            return false;
        if(!isSigned)
            outVal = static_cast<i64>(static_cast<u64>(lhsVal) % static_cast<u64>(rhsVal));
        else
            outVal = (lhsVal == Limit<i64>::s_Min && rhsVal == -1) ? 0 : (lhsVal % rhsVal);
        return true;
    case TokenType::LessLess:
    case TokenType::GreaterGreater:
        if(rhsVal < s_ShiftOperandMin || rhsVal >= static_cast<i64>(type.byteSize * 8u))
            return false;
        if(op == TokenType::LessLess)
            outVal = ConvertIntegralConstant(static_cast<i64>(static_cast<u64>(lhsVal) << rhsVal), type);
        else
            outVal = isSigned ? lhsVal >> rhsVal : static_cast<i64>(static_cast<u64>(lhsVal) >> rhsVal);
        return true;
    case TokenType::Pipe: outVal = lhsVal | rhsVal; return true;
    case TokenType::Caret: outVal = lhsVal ^ rhsVal; return true;
    case TokenType::Ampersand: outVal = lhsVal & rhsVal; return true;
    default: return false;
    }
}

struct ActiveEnumEvalContext{
    const EnumDecl* enumDecl = nullptr;
    const i64* evaluatedValues = nullptr;
    usize evaluatedCount = 0u;
};

inline thread_local const ActiveEnumEvalContext* s_ActiveEnumCtx = nullptr;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 TryParseFloatLiteralConstant(const MStringView text, f64& outVal)noexcept{
    MStringView cleaned = text;
    if(!cleaned.empty() && (cleaned.back() == 'f' || cleaned.back() == 'F' || cleaned.back() == 'h' || cleaned.back() == 'H' || cleaned.back() == 'd' || cleaned.back() == 'D'))
        cleaned.remove_suffix(1u);
    char buf[128];
    usize len = 0u;
    for(const MChar ch : cleaned){
        if(ch == '\'')
            continue;
        if(len + 1u >= sizeof(buf))
            return false;
        buf[len++] = ch;
    }
    if(len == 0u)
        return false;
    buf[len] = '\0';
    char* endPtr = nullptr;
    const f64 parsed = std::strtod(buf, &endPtr);
    if(endPtr != buf + len || !std::isfinite(parsed))
        return false;
    outVal = parsed;
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MStringView IntegerLiteralTypeName(const MStringView text)noexcept{
    b8 hasU = false;
    b8 hasL = false;
    for(usize i = text.size(); i > 0u && LiteralDecoder::IsIntegerLiteralSuffixChar(text[i - 1u]); --i){
        const MChar c = text[i - 1u];
        if(c == 'u' || c == 'U')
            hasU = true;
        else
            hasL = true;
    }
    u64 value = 0u;
    if(LiteralDecoder::TryParseUnsignedIntegerLiteral(text, value)){
        const b8 prefixed = text.size() > 2u && text[0] == '0' && (text[1] == 'x' || text[1] == 'X' || text[1] == 'b' || text[1] == 'B');
        if(!hasL && prefixed && value > static_cast<u64>(Limit<i32>::s_Max) && value <= Limit<u32>::s_Max)
            hasU = true;
        if(value > Limit<u32>::s_Max || (!hasU && value > static_cast<u64>(Limit<i32>::s_Max)))
            hasL = true;
        if(value > static_cast<u64>(Limit<i64>::s_Max))
            hasU = true;
    }
    return BuiltinTypeSemantics::FindIntegerScalarTypeName(hasL ? 8u : 4u, !hasU);
}

b8 IsValidScopedEnumTemplateArg(const Expr* const expr, const SymbolTable& symbols, const EnumDecl** const outEnum, MStringView* const outEntryName)noexcept{
    if(!expr || expr->kind != ExprKind::ScopeAccess)
        return false;
    const EnumDecl* ed = nullptr;
    MStringView entryName;
    if(expr->scopeChain.size() == 2u){
        ed = symbols.findEnum(symbols.resolveBaseTypeName(expr->scopeChain[0]));
        entryName = expr->scopeChain[1];
    }
    else if(expr->scopeChain.size() == 3u){
        ed = symbols.findGpuVariantEnum(expr->scopeChain[0], expr->scopeChain[1]);
        entryName = expr->scopeChain[2];
    }
    else{
        return false;
    }
    if(!ed || entryName.empty())
        return false;

    for(const EnumEntry& entry : ed->entries){
        if(entry.name == entryName){
            if(outEnum)
                *outEnum = ed;
            if(outEntryName)
                *outEntryName = entryName;
            return true;
        }
    }
    return false;
}

b8 TryEvaluateEnumEntryConstant(const EnumDecl& ed, const MStringView targetEntry, const SymbolTable& symbols, const u32 depth, i64& outVal)noexcept{
    if(depth > 16u)
        return false;
    if(__hidden_adhd_const_eval::s_ActiveEnumCtx && __hidden_adhd_const_eval::s_ActiveEnumCtx->enumDecl == &ed){
        for(usize k = 0u; k < __hidden_adhd_const_eval::s_ActiveEnumCtx->evaluatedCount; ++k){
            if(ed.entries[k].name == targetEntry){
                outVal = __hidden_adhd_const_eval::s_ActiveEnumCtx->evaluatedValues[k];
                return true;
            }
        }
        return false;
    }

    constexpr usize s_MaxCachedEntries = 256u;
    Array<i64, s_MaxCachedEntries> cachedValues{};
    const __hidden_adhd_const_eval::ActiveEnumEvalContext* prevCtx = __hidden_adhd_const_eval::s_ActiveEnumCtx;
    __hidden_adhd_const_eval::ActiveEnumEvalContext localCtx{ &ed, cachedValues.data(), 0u };

    const auto* underlying = BuiltinTypeSemantics::FindBuiltinScalarType(ed.sizeTypeName);
    i64 nextSeq = 0;
    usize flagBitIndex = 0u;
    for(usize idx = 0u; idx < ed.entries.size(); ++idx){
        const EnumEntry& entry = ed.entries[idx];
        i64 curVal = 0;
        if(entry.valueExpr){
            localCtx.evaluatedCount = idx < s_MaxCachedEntries ? idx : s_MaxCachedEntries;
            __hidden_adhd_const_eval::s_ActiveEnumCtx = &localCtx;
            const b8 evalOk = TryEvaluateExprConstant(entry.valueExpr, symbols, depth + 1u, &ed, curVal);
            __hidden_adhd_const_eval::s_ActiveEnumCtx = prevCtx;
            if(!evalOk)
                return false;
        }
        else if(ed.isFlag){
            if(flagBitIndex >= s_I64ShiftOperandMax)
                return false;
            curVal = static_cast<i64>(u64(1) << flagBitIndex++);
        }
        else{
            curVal = nextSeq;
        }
        if(underlying && underlying->isInteger)
            curVal = __hidden_adhd_const_eval::ConvertIntegralConstant(curVal, *underlying);
        nextSeq = static_cast<i64>(static_cast<u64>(curVal) + 1u);
        if(idx < s_MaxCachedEntries)
            cachedValues[idx] = curVal;
        if(entry.name == targetEntry){
            outVal = curVal;
            return true;
        }
    }
    return false;
}

namespace __hidden_adhd_const_eval{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 TryEvaluateIntegral(const Expr* expr, const SymbolTable& symbols, const u32 depth, const EnumDecl* contextEnum, i64& outVal, const BuiltinScalarTypeInfo*& type)noexcept{
    if(!expr || depth > 16u)
        return false;

    switch(expr->kind){
    case ExprKind::IntegerLiteral:{
        u64 parsedVal = 0u;
        if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(expr->text, parsedVal))
            return false;
        type = BuiltinTypeSemantics::FindBuiltinScalarType(IntegerLiteralTypeName(expr->text));
        outVal = static_cast<i64>(parsedVal);
        return true;
    }
    case ExprKind::Identifier:{
        if(contextEnum && TryEvaluateEnumEntryConstant(*contextEnum, expr->text, symbols, depth, outVal)){
            type = BuiltinTypeSemantics::FindBuiltinScalarType(contextEnum->sizeTypeName);
            return type != nullptr;
        }
        if(const Stmt* globalConst = symbols.findGlobalConstant(expr->text)){
            if(globalConst->isSpecConst || !IsValidConstTemplateArgGlobal(globalConst, symbols))
                return false;
            const Expr* valExpr = globalConst->expr;
            if(!valExpr && globalConst->isCtorInit && globalConst->arguments.size() == 1u)
                valExpr = globalConst->arguments[0];
            type = IntegralCastType(globalConst->varType, symbols);
            if(!type || !TryEvaluateExprConstant(valExpr, symbols, depth + 1u, contextEnum, outVal))
                return false;
            outVal = ConvertIntegralConstant(outVal, *type);
            return true;
        }
        return false;
    }
    case ExprKind::BoolLiteral:
        type = BuiltinTypeSemantics::FindBuiltinScalarType("b8");
        return KeywordSemantics::TryParseBoolLiteral(expr->text, &outVal);
    case ExprKind::MemberAccess:{
        if(!expr->lhs || expr->lhs->kind != ExprKind::Identifier || !expr->lhs->callTemplateArgs.empty() || symbols.findGlobalConstant(expr->lhs->text))
            return false;
        const MStringView resolvedBaseType = symbols.resolveBaseTypeName(expr->lhs->text);
        type = BuiltinTypeSemantics::FindBuiltinScalarType(resolvedBaseType);
        return TryEvaluateIntegerScalarLimit(resolvedBaseType, expr->text, outVal);
    }
    case ExprKind::ScopeAccess:{
        const EnumDecl* ed = nullptr;
        MStringView entry;
        if(!IsValidScopedEnumTemplateArg(expr, symbols, &ed, &entry))
            return false;
        type = BuiltinTypeSemantics::FindBuiltinScalarType(ed->sizeTypeName);
        return type && TryEvaluateEnumEntryConstant(*ed, entry, symbols, depth, outVal);
    }
    case ExprKind::Unary:{
        if(expr->isPostfix)
            return false;
        const Expr* operand = expr->lhs ? expr->lhs : expr->rhs;
        i64 inner = 0;
        if(!TryEvaluateIntegral(operand, symbols, depth + 1u, contextEnum, inner, type)
            || !TryApplyUnaryConstantOp(expr->op, inner, outVal))
            return false;
        type = expr->op == TokenType::Bang ? BuiltinTypeSemantics::FindBuiltinScalarType("b8") : BuiltinTypeSemantics::PromoteIntegralOperands(type);
        if(!type->isSigned)
            outVal = ConvertIntegralConstant(outVal, *type);
        return true;
    }
    case ExprKind::Binary:{
        i64 lhsVal = 0;
        i64 rhsVal = 0;
        const BuiltinScalarTypeInfo* right = nullptr;
        if(!TryEvaluateIntegral(expr->lhs, symbols, depth + 1u, contextEnum, lhsVal, type))
            return false;
        const b8 logicalAnd = expr->op == TokenType::AmpersandAmpersand;
        const b8 logicalOr = expr->op == TokenType::PipePipe;
        if(logicalAnd || logicalOr){
            type = BuiltinTypeSemantics::FindBuiltinScalarType("b8");
            if((logicalAnd && lhsVal == 0) || (logicalOr && lhsVal != 0)){
                outVal = logicalOr;
                return IsConcreteConstTemplateArgExpr(expr->rhs, symbols, depth + 1u);
            }
            if(!TryEvaluateIntegral(expr->rhs, symbols, depth + 1u, contextEnum, rhsVal, right))
                return false;
            outVal = rhsVal != 0;
            return true;
        }
        if(!TryEvaluateIntegral(expr->rhs, symbols, depth + 1u, contextEnum, rhsVal, right))
            return false;
        const b8 shift = expr->op == TokenType::LessLess || expr->op == TokenType::GreaterGreater;
        type = BuiltinTypeSemantics::PromoteIntegralOperands(type, shift ? nullptr : right);
        if(!type->isSigned){
            lhsVal = ConvertIntegralConstant(lhsVal, *type);
            if(!shift)
                rhsVal = ConvertIntegralConstant(rhsVal, *type);
        }
        if(!TryApplyBinaryConstantOp(expr->op, lhsVal, rhsVal, *type, outVal))
            return false;
        if(OperatorSemantics::IsBoolReturnOperatorToken(expr->op))
            type = BuiltinTypeSemantics::FindBuiltinScalarType("b8");
        else if(!type->isSigned)
            outVal = ConvertIntegralConstant(outVal, *type);
        return true;
    }
    case ExprKind::Call:
    case ExprKind::Cast:{
        const Expr* operand = expr->lhs;
        if(expr->kind == ExprKind::Call){
            if(!expr->lhs || expr->lhs->kind != ExprKind::Identifier || !expr->callTemplateArgs.empty() || expr->arguments.size() > 1u)
                return false;
            const MStringView name = symbols.resolveBaseTypeName(expr->lhs->text);
            if(!BuiltinTypeSemantics::IsIntegralOrBoolScalarType(name))
                return false;
            type = BuiltinTypeSemantics::FindBuiltinScalarType(name);
            if(expr->arguments.empty()){
                outVal = 0;
                return true;
            }
            operand = expr->arguments[0];
        }
        else
            type = IntegralCastType(expr->targetType, symbols);
        if(!type || !TryEvaluateExprConstant(operand, symbols, depth + 1u, contextEnum, outVal))
            return false;
        outVal = ConvertIntegralConstant(outVal, *type);
        return true;
    }
    default:
        return false;
    }
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TryEvaluateExprConstant(const Expr* expr, const SymbolTable& symbols, const u32 depth, const EnumDecl* contextEnum, i64& outVal)noexcept{
    const BuiltinScalarTypeInfo* type = nullptr;
    return __hidden_adhd_const_eval::TryEvaluateIntegral(expr, symbols, depth, contextEnum, outVal, type);
}

b8 TryEvaluateLaunchInteger(const Expr* expr, const SymbolTable& symbols, const MStringView baseType, GpuSpanDetail::LaunchInteger& outVal)noexcept{
    i64 value = 0;
    const BuiltinScalarTypeInfo* info = nullptr;
    if(!__hidden_adhd_const_eval::TryEvaluateIntegral(expr, symbols, 0u, nullptr, value, info))
        return false;
    if(!info->isInteger || (!baseType.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(baseType)))
        return false;
    outVal = { static_cast<u64>(value), info->isSigned && value < 0 };
    return true;
}

b8 TryEvaluateFloatExprConstant(const Expr* const expr, const SymbolTable& symbols, const u32 depth, f64& outVal)noexcept{
    if(!expr || depth > 16u)
        return false;
    if(expr->kind == ExprKind::FloatLiteral || expr->kind == ExprKind::DoubleLiteral || expr->kind == ExprKind::HalfLiteral)
        return __hidden_adhd_const_eval::TryParseFloatLiteralConstant(expr->text, outVal);
    const BuiltinScalarTypeInfo* integral = nullptr;
    i64 value = 0;
    if(__hidden_adhd_const_eval::TryEvaluateIntegral(expr, symbols, depth, nullptr, value, integral)){
        outVal = integral->isSigned ? static_cast<f64>(value) : static_cast<f64>(static_cast<u64>(value));
        return true;
    }
    if(expr->kind == ExprKind::Unary && !expr->isPostfix){
        f64 inner = 0.0;
        if(!TryEvaluateFloatExprConstant(expr->lhs ? expr->lhs : expr->rhs, symbols, depth + 1u, inner))
            return false;
        if(expr->op == TokenType::Plus){ outVal = inner; return true; }
        if(expr->op == TokenType::Minus){ outVal = -inner; return true; }
        return false;
    }
    if(expr->kind == ExprKind::Binary){
        f64 lhs = 0.0;
        f64 rhs = 0.0;
        if(!TryEvaluateFloatExprConstant(expr->lhs, symbols, depth + 1u, lhs) || !TryEvaluateFloatExprConstant(expr->rhs, symbols, depth + 1u, rhs))
            return false;
        if(expr->op == TokenType::Plus) outVal = lhs + rhs;
        else if(expr->op == TokenType::Minus) outVal = lhs - rhs;
        else if(expr->op == TokenType::Star) outVal = lhs * rhs;
        else if(expr->op == TokenType::Slash){
            if(rhs == 0.0)
                return false;
            outVal = lhs / rhs;
        }
        else
            return false;
        return std::isfinite(outVal);
    }
    if(expr->kind == ExprKind::Cast){
        if(__hidden_adhd_const_eval::IntegralCastType(expr->targetType, symbols))
            return false;
        return TryEvaluateFloatExprConstant(expr->lhs, symbols, depth + 1u, outVal);
    }
    if(expr->kind == ExprKind::Identifier || expr->kind == ExprKind::ScopeAccess){
        const Stmt* gc = nullptr;
        if(expr->kind == ExprKind::Identifier){
            gc = symbols.findGlobalConstant(expr->text);
        }
        else if(expr->scopeChain.size() >= 2u || expr->hasLeadingScope){
            const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr->scopeChain.data(), expr->scopeChain.size() - 1u), expr->hasLeadingScope, symbols.arena());
            gc = symbols.findGlobalConstantQualified(qual, expr->scopeChain.back());
        }
        if(gc && gc->isConst && !gc->isSpecConst && gc->expr){
            const TypeRef* effType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
            const TypeRef* unw = effType ? symbols.unwrapTypeAlias(effType) : nullptr;
            const MStringView baseType = symbols.resolveBaseTypeName(unw ? unw->name : (effType ? effType->name : MStringView{}));
            if(BuiltinTypeSemantics::IsFloatScalarType(baseType) || BuiltinTypeSemantics::IsIntegerScalarType(baseType))
                return TryEvaluateFloatExprConstant(gc->expr, symbols, depth + 1u, outVal);
        }
    }
    return false;
}

b8 IsBoolValuedConstExpr(const Expr* const expr, const SymbolTable& symbols)noexcept{
    if(!expr)
        return false;
    if(expr->kind == ExprKind::BoolLiteral)
        return true;
    if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier)
        return BuiltinTypeSemantics::IsBoolScalarType(symbols.resolveBaseTypeName(expr->lhs->text));
    if(expr->kind == ExprKind::Unary && expr->op == TokenType::Bang)
        return true;
    if(expr->kind == ExprKind::Binary)
        return OperatorSemantics::IsBoolReturnOperatorToken(expr->op);
    if(expr->kind == ExprKind::Cast && expr->targetType){
        const TypeRef* unw = symbols.unwrapTypeAlias(expr->targetType);
        return symbols.resolveBaseTypeName(unw ? unw->name : expr->targetType->name) == "b8";
    }
    if(expr->kind == ExprKind::Identifier || expr->kind == ExprKind::ScopeAccess){
        const Stmt* gc = nullptr;
        if(expr->kind == ExprKind::Identifier){
            gc = symbols.findGlobalConstant(expr->text);
        }
        else if(expr->scopeChain.size() >= 2u || expr->hasLeadingScope){
            const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr->scopeChain.data(), expr->scopeChain.size() - 1u), expr->hasLeadingScope, symbols.arena());
            gc = symbols.findGlobalConstantQualified(qual, expr->scopeChain.back());
        }
        if(gc && gc->isConst){
            const TypeRef* effType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
            const TypeRef* unw = effType ? symbols.unwrapTypeAlias(effType) : nullptr;
            const MStringView base = symbols.resolveBaseTypeName(unw ? unw->name : (effType ? effType->name : MStringView{}));
            return base == "b8";
        }
    }
    return false;
}

b8 IsConcreteConstTemplateArgExpr(const Expr* const expr, const SymbolTable& symbols, const u32 depth)noexcept{
    if(!expr || depth > 16u)
        return false;
    i64 dummyVal = 0;
    if(TryEvaluateExprConstant(expr, symbols, depth, nullptr, dummyVal))
        return true;
    switch(expr->kind){
    case ExprKind::Identifier:{
        const Stmt* globalConst = symbols.findGlobalConstant(expr->text);
        return (globalConst && !globalConst->isSpecConst && __hidden_adhd_const_eval::IsValidConstTemplateArgGlobal(globalConst, symbols)) || FindBuiltinGlobalConstant(expr->text) != nullptr;
    }
    case ExprKind::ScopeAccess:
        return IsValidScopedEnumTemplateArg(expr, symbols);
    case ExprKind::Unary:
        if(expr->isPostfix)
            return false;
        return IsConcreteConstTemplateArgExpr(expr->lhs ? expr->lhs : expr->rhs, symbols, depth + 1u);
    case ExprKind::Binary:
        return IsConcreteConstTemplateArgExpr(expr->lhs, symbols, depth + 1u) && IsConcreteConstTemplateArgExpr(expr->rhs, symbols, depth + 1u);
    case ExprKind::Cast:
        return IsConcreteConstTemplateArgExpr(expr->lhs, symbols, depth + 1u);
    default:
        return false;
    }
}

b8 AreConstantTemplateArgsEquivalent(const Expr* const a, const Expr* const b, const SymbolTable& symbols)noexcept{
    if(a == b)
        return true;
    if(!a || !b)
        return false;
    if(IsBoolValuedConstExpr(a, symbols) != IsBoolValuedConstExpr(b, symbols))
        return false;
    if(ExprsStructurallyEqual(a, b, false))
        return true;
    i64 valA = 0;
    i64 valB = 0;
    if(TryEvaluateExprConstant(a, symbols, 0u, nullptr, valA) && TryEvaluateExprConstant(b, symbols, 0u, nullptr, valB))
        return valA == valB;
    return false;
}

b8 AreConstantTemplateArgsEquivalent(const TypeArg& a, const TypeArg& b, const SymbolTable& symbols)noexcept{
    if(a.constantExpr && b.constantExpr)
        return AreConstantTemplateArgsEquivalent(a.constantExpr, b.constantExpr, symbols);
    if(a.type && b.type && !a.constantExpr && !b.constantExpr && a.type->templateArgs.empty() && b.type->templateArgs.empty() && a.type->name == b.type->name)
        return true;
    const Expr* effA = a.constantExpr;
    const Expr* effB = b.constantExpr;
    Expr identA(symbols.arena());
    Expr identB(symbols.arena());
    const auto synthTypeArgExpr = [&](const TypeArg& ta, Expr& outExpr){
        const MStringView name = ta.type->name;
        const usize scopeSep = name.find(ContractSemantics::s_CppScopeSeparator);
        if(scopeSep != MStringView::npos){
            const MStringView scopeHead = name.substr(0u, scopeSep);
            const MStringView scopeMember = name.substr(scopeSep + ContractSemantics::s_CppScopeSeparator.size());
            if(!scopeHead.empty() && !scopeMember.empty() && scopeMember.find(ContractSemantics::s_CppScopeSeparator) == MStringView::npos){
                outExpr.kind = ExprKind::ScopeAccess;
                outExpr.scopeChain.push_back(scopeHead);
                outExpr.scopeChain.push_back(scopeMember);
                return;
            }
        }
        outExpr.kind = KeywordSemantics::IsBoolLiteralText(name) ? ExprKind::BoolLiteral : ExprKind::Identifier;
        outExpr.text = name;
    };
    if(!effA && a.type && a.type->templateArgs.empty() && !a.type->isFuncType && a.type->refMode == ParamPassingMode::None){
        synthTypeArgExpr(a, identA);
        effA = &identA;
    }
    if(!effB && b.type && b.type->templateArgs.empty() && !b.type->isFuncType && b.type->refMode == ParamPassingMode::None){
        synthTypeArgExpr(b, identB);
        effB = &identB;
    }
    return AreConstantTemplateArgsEquivalent(effA, effB, symbols);
}

b8 HasConstValueTemplateParam(const ClassDecl* ownerClass, const MethodDecl* method, const MStringView name)noexcept{
    return FindEnclosingTemplateParam(ownerClass, method, name, true) != nullptr;
}

b8 HasDependentConstTemplateParam(const Expr* const expr, const ClassDecl* const ownerClass, const MethodDecl* const method, const u32 depth)noexcept{
    if(!expr || depth > 16u)
        return false;
    switch(expr->kind){
    case ExprKind::Identifier:
        return HasConstValueTemplateParam(ownerClass, method, expr->text);
    case ExprKind::Unary:
        return HasDependentConstTemplateParam(expr->lhs ? expr->lhs : expr->rhs, ownerClass, method, depth + 1u);
    case ExprKind::Binary:
    case ExprKind::Index:
        return HasDependentConstTemplateParam(expr->lhs, ownerClass, method, depth + 1u) || HasDependentConstTemplateParam(expr->rhs, ownerClass, method, depth + 1u);
    case ExprKind::MemberAccess:
    case ExprKind::ScopeAccess:
    case ExprKind::Cast:
    case ExprKind::BitCast:
        return HasDependentConstTemplateParam(expr->lhs, ownerClass, method, depth + 1u);
    case ExprKind::Call:{
        if(HasDependentConstTemplateParam(expr->lhs, ownerClass, method, depth + 1u))
            return true;
        for(const Expr* arg : expr->arguments){
            if(HasDependentConstTemplateParam(arg, ownerClass, method, depth + 1u))
                return true;
        }
        for(const TypeArg& ta : expr->callTemplateArgs){
            if(HasDependentConstTemplateParam(ta.constantExpr, ownerClass, method, depth + 1u))
                return true;
        }
        return false;
    }
    default:
        return false;
    }
}

b8 IsValidConstTemplateArgExpr(const Expr* const expr, const ClassDecl* const ownerClass, const MethodDecl* const method, const SymbolTable& symbols, const u32 depth)noexcept{
    if(!expr || depth > 16u)
        return false;
    if(IsConcreteConstTemplateArgExpr(expr, symbols))
        return true;
    switch(expr->kind){
    case ExprKind::Identifier:
        return HasConstValueTemplateParam(ownerClass, method, expr->text);
    case ExprKind::Unary:
        if(expr->isPostfix)
            return false;
        return IsValidConstTemplateArgExpr(expr->lhs ? expr->lhs : expr->rhs, ownerClass, method, symbols, depth + 1u);
    case ExprKind::Binary:
        return IsValidConstTemplateArgExpr(expr->lhs, ownerClass, method, symbols, depth + 1u) && IsValidConstTemplateArgExpr(expr->rhs, ownerClass, method, symbols, depth + 1u);
    case ExprKind::Cast:
        return IsValidConstTemplateArgExpr(expr->lhs, ownerClass, method, symbols, depth + 1u);
    default:
        return false;
    }
}

b8 NormalizeConstantTemplateArg(TypeArg& arg, MetaArena& arena, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, const SymbolTable& symbols){
    if(arg.constantExpr)
        return IsValidConstTemplateArgExpr(arg.constantExpr, enclosingClass, enclosingMethod, symbols);
    if(!arg.type || arg.type->refMode != ParamPassingMode::None || !arg.type->templateArgs.empty() || arg.type->isFuncType)
        return false;
    const MStringView name = arg.type->name;
    const usize scopeSep = name.find(ContractSemantics::s_CppScopeSeparator);
    if(scopeSep != MStringView::npos){
        const MStringView scopeHead = name.substr(0u, scopeSep);
        const MStringView scopeMember = name.substr(scopeSep + ContractSemantics::s_CppScopeSeparator.size());
        if(!scopeHead.empty() && !scopeMember.empty() && scopeMember.find(ContractSemantics::s_CppScopeSeparator) == MStringView::npos){
            Expr* scopedCandidate = AllocateAstNode<Expr>(arena);
            scopedCandidate->kind = ExprKind::ScopeAccess;
            scopedCandidate->span = arg.type->span;
            scopedCandidate->scopeChain.push_back(scopeHead);
            scopedCandidate->scopeChain.push_back(scopeMember);
            if(IsValidConstTemplateArgExpr(scopedCandidate, enclosingClass, enclosingMethod, symbols)){
                arg.constantExpr = scopedCandidate;
                arg.type = nullptr;
                return true;
            }
        }
        return false;
    }
    if(KeywordSemantics::IsBoolLiteralText(name)){
        arg.constantExpr = MakeBoolLiteralExpr(arena, name, arg.type->span);
        arg.type = nullptr;
        return true;
    }
    Expr* candidate = MakeIdentifierExpr(arena, name, arg.type->span);
    if(IsValidConstTemplateArgExpr(candidate, enclosingClass, enclosingMethod, symbols)){
        arg.constantExpr = candidate;
        arg.type = nullptr;
        return true;
    }
    return false;
}

b8 TryEvaluatePositiveArrayExtent(const TypeArg& extentArg, const SymbolTable& symbols, u64& outCount)noexcept{
    outCount = 0u;
    const Expr* expr = extentArg.constantExpr;
    Expr identExpr(symbols.arena());
    if(!expr && extentArg.type && extentArg.type->templateArgs.empty() && !extentArg.type->isFuncType && extentArg.type->refMode == ParamPassingMode::None){
        if(KeywordSemantics::IsBoolLiteralText(extentArg.type->name))
            return false;
        identExpr.kind = ExprKind::Identifier;
        identExpr.text = extentArg.type->name;
        expr = &identExpr;
    }
    if(!expr || IsBoolValuedConstExpr(expr, symbols))
        return false;
    i64 evaluated = 0;
    if(!TryEvaluateExprConstant(expr, symbols, 0u, nullptr, evaluated) || evaluated <= 0)
        return false;
    outCount = static_cast<u64>(evaluated);
    return true;
}

b8 TryEvaluateGpuHandleArrayExtent(const TypeArg& extentArg, const SymbolTable& symbols, u64& outCount)noexcept{
    if(!TryEvaluatePositiveArrayExtent(extentArg, symbols, outCount) || outCount > s_MaxGpuHandleArrayExtent){
        outCount = 0u;
        return false;
    }
    return true;
}

usize ParseUnsignedConstant(const TypeArg& arg, const SymbolTable& symbols)noexcept{
    u64 evaluated = 0u;
    if(TryEvaluatePositiveArrayExtent(arg, symbols, evaluated))
        return static_cast<usize>(evaluated);
    return 1u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

