// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "const_eval.h"
#include "type_utils.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/literal_decoder.h>

#include <global/numeric_text.h>
#include <global/simd/type_vector_small.h>
#include <global/simplemath.h>
#include <global/source_text.h>

#include <compare>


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

[[nodiscard]] const BuiltinScalarTypeInfo* ScalarCastType(const TypeRef* type, const SymbolTable& symbols)noexcept{
    if(!type)
        return nullptr;
    MStringView name = symbols.resolveBaseTypeName(type->name);
    if(const EnumDecl* decl = symbols.findEnum(name))
        name = decl->sizeTypeName;
    return BuiltinTypeSemantics::FindBuiltinScalarType(name);
}

[[nodiscard]] const BuiltinScalarTypeInfo* ScalarConstructorType(const Expr* expr, const SymbolTable& symbols)noexcept{
    if(!expr->lhs || expr->lhs->kind != ExprKind::Identifier || !expr->callTemplateArgs.empty() || expr->arguments.size() > 1u)
        return nullptr;
    return BuiltinTypeSemantics::FindBuiltinScalarType(symbols.resolveBaseTypeName(expr->lhs->text));
}

[[nodiscard]] constexpr i64 ConvertIntegralConstant(const i64 value, const BuiltinScalarTypeInfo& type)noexcept{
    if(BuiltinTypeSemantics::IsBoolScalarType(type.adhdName))
        return value != 0 ? 1 : 0;
    const u32 shift = static_cast<u32>((sizeof(u64) - type.byteSize) * 8u);
    const u64 bits = static_cast<u64>(value) << shift;
    return type.isSigned ? static_cast<i64>(bits) >> shift : static_cast<i64>(bits >> shift);
}

[[nodiscard]] const BuiltinScalarTypeInfo* GlobalConstantType(const Stmt* global, const SymbolTable& symbols)noexcept{
    if(!global || !global->isConst || global->isSpecConst)
        return nullptr;
    return ScalarCastType(global->varType && !global->varType->isAuto ? global->varType : global->inferredAutoType, symbols);
}

struct ScalarConstant{
    const BuiltinScalarTypeInfo* type = nullptr;
    i64 integer = 0;
    f64 floating = 0.0;

    [[nodiscard]] b8 nonzero()const noexcept{
        return type->isFloat ? floating != 0.0 : integer != 0;
    }

    template<typename T>
    [[nodiscard]] T numericValue()const noexcept{
        if(type->isFloat)
            return static_cast<T>(floating);
        return type->isSigned ? static_cast<T>(integer) : static_cast<T>(static_cast<u64>(integer));
    }

    [[nodiscard]] b8 convert(const BuiltinScalarTypeInfo* target)noexcept{
        if(target->isFloat){
            if(target->byteSize == sizeof(f64))
                floating = numericValue<f64>();
            else{
                const f32 value = numericValue<f32>();
                floating = target->byteSize == sizeof(Float16) ? static_cast<f32>(Float16(value)) : value;
            }
            if(!IsFinite(floating))
                return false;
        }
        else if(!target->isInteger)
            integer = nonzero();
        else if(type->isFloat){
            const f64 value = Truncate(floating);
            const f64 limit = LdExp(1.0, static_cast<i32>(target->byteSize * 8u) - (target->isSigned ? 1 : 0));
            if(value < (target->isSigned ? -limit : 0.0) || value >= limit)
                return false;
            integer = target->isSigned ? static_cast<i64>(value) : static_cast<i64>(static_cast<u64>(value));
        }
        else
            integer = ConvertIntegralConstant(integer, *target);
        type = target;
        return true;
    }

    void setBool(const b8 value)noexcept{
        type = BuiltinTypeSemantics::FindBuiltinScalarType("b8");
        integer = value;
    }
};

[[nodiscard]] constexpr b8 TryApplyComparison(const TokenType::Enum op, const auto order, i64& outVal)noexcept{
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

[[nodiscard]] b8 TryApplyFloatOp(const TokenType::Enum op, ScalarConstant& lhs, ScalarConstant& rhs)noexcept{
    const auto name = BuiltinTypeSemantics::PromoteFloatScalarTypes(lhs.type->adhdName, rhs.type->adhdName);
    const auto* target = BuiltinTypeSemantics::FindBuiltinScalarType(name);
    if(!target || !lhs.convert(target) || !rhs.convert(target))
        return false;
    if(OperatorSemantics::IsBoolReturnOperatorToken(op)){
        lhs.type = BuiltinTypeSemantics::FindBuiltinScalarType("b8");
        return TryApplyComparison(op, lhs.floating <=> rhs.floating, lhs.integer);
    }
    const auto apply = [&](const auto left, const auto right){
        switch(op){
        case TokenType::Plus: lhs.floating = left + right; break;
        case TokenType::Minus: lhs.floating = left - right; break;
        case TokenType::Star: lhs.floating = left * right; break;
        case TokenType::Slash:
            if(right == 0)
                return false;
            lhs.floating = left / right;
            break;
        default: return false;
        }
        return lhs.convert(target);
    };
    if(target->byteSize == sizeof(f64))
        return apply(lhs.floating, rhs.floating);
    return apply(static_cast<f32>(lhs.floating), static_cast<f32>(rhs.floating));
}

[[nodiscard]] constexpr b8 TryApplyUnaryConstantOp(const TokenType::Enum op, const i64 inner, i64& outVal)noexcept{
    switch(op){
    case TokenType::Plus: outVal = +inner; return true;
    case TokenType::Minus: outVal = static_cast<i64>(0u - static_cast<u64>(inner)); return true;
    case TokenType::Tilde: outVal = ~inner; return true;
    default: return false;
    }
}

[[nodiscard]] constexpr b8 TryApplyBinaryConstantOp(const TokenType::Enum op, const i64 lhsVal, const i64 rhsVal, const BuiltinScalarTypeInfo& type, i64& outVal)noexcept{
    const b8 isSigned = type.isSigned;
    if(OperatorSemantics::IsBoolReturnOperatorToken(op)){
        const auto order = isSigned ? lhsVal <=> rhsVal : static_cast<u64>(lhsVal) <=> static_cast<u64>(rhsVal);
        return TryApplyComparison(op, order, outVal);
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

inline thread_local const ActiveEnumEvalContext* g_ActiveEnumContext = nullptr;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 TryParseFloatLiteralConstant(const MStringView text, ScalarConstant& out)noexcept{
    MStringView cleaned = text;
    if(!cleaned.empty() && (cleaned.back() == 'f' || cleaned.back() == 'F' || cleaned.back() == 'h' || cleaned.back() == 'H' || cleaned.back() == 'd' || cleaned.back() == 'D'))
        cleaned.remove_suffix(1u);
    MChar buffer[128];
    const auto digits = LiteralDecoder::RemoveDigitSeparators(cleaned, buffer);
    if(!digits)
        return false;

    if(out.type->byteSize == sizeof(f64)){
        const auto value = ParseFiniteTerminatedFloat<f64>(buffer, digits->size());
        if(!value)
            return false;
        out.floating = *value;
    }
    else{
        const auto value = ParseFiniteTerminatedFloat<f32>(buffer, digits->size());
        if(!value)
            return false;
        out.floating = *value;
    }
    return out.convert(out.type);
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
    if(const auto parsed = LiteralDecoder::TryParseUnsignedIntegerLiteral(text)){
        const u64 value = *parsed;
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
    if(__hidden_adhd_const_eval::g_ActiveEnumContext && __hidden_adhd_const_eval::g_ActiveEnumContext->enumDecl == &ed){
        for(usize k = 0u; k < __hidden_adhd_const_eval::g_ActiveEnumContext->evaluatedCount; ++k){
            if(ed.entries[k].name == targetEntry){
                outVal = __hidden_adhd_const_eval::g_ActiveEnumContext->evaluatedValues[k];
                return true;
            }
        }
        return false;
    }

    constexpr usize s_MaxCachedEntries = 256u;
    Array<i64, s_MaxCachedEntries> cachedValues{};
    const __hidden_adhd_const_eval::ActiveEnumEvalContext* prevCtx = __hidden_adhd_const_eval::g_ActiveEnumContext;
    __hidden_adhd_const_eval::ActiveEnumEvalContext localCtx{ &ed, cachedValues.data(), 0u };

    const auto* underlying = BuiltinTypeSemantics::FindBuiltinScalarType(ed.sizeTypeName);
    i64 nextSeq = 0;
    usize flagBitIndex = 0u;
    for(usize idx = 0u; idx < ed.entries.size(); ++idx){
        const EnumEntry& entry = ed.entries[idx];
        i64 curVal = 0;
        if(entry.valueExpr){
            localCtx.evaluatedCount = idx < s_MaxCachedEntries ? idx : s_MaxCachedEntries;
            __hidden_adhd_const_eval::g_ActiveEnumContext = &localCtx;
            const b8 evalOk = TryEvaluateExprConstant(entry.valueExpr, symbols, depth + 1u, &ed, curVal);
            __hidden_adhd_const_eval::g_ActiveEnumContext = prevCtx;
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


[[nodiscard]] b8 IsConstantOperand(const Expr* expr, const ClassDecl* ownerClass, const MethodDecl* method, const SymbolTable& symbols, const u32 depth)noexcept{
    if(!expr || depth > 16u)
        return false;
    const auto valid = [&](const Expr* child){ return IsConstantOperand(child, ownerClass, method, symbols, depth + 1u); };
    switch(expr->kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
        return true;
    case ExprKind::Identifier:
        return HasConstValueTemplateParam(ownerClass, method, expr->text) || GlobalConstantType(symbols.findGlobalConstantRef(*expr), symbols) || FindBuiltinGlobalConstant(expr->text);
    case ExprKind::ScopeAccess:
        return IsValidScopedEnumTemplateArg(expr, symbols) || GlobalConstantType(symbols.findGlobalConstantRef(*expr), symbols);
    case ExprKind::LayoutQuery:
    case ExprKind::MemberAccess:{
        i64 value = 0;
        return TryEvaluateExprConstant(expr, symbols, depth, nullptr, value);
    }
    case ExprKind::Unary:
        return !expr->isPostfix && !OperatorSemantics::IsIncrementOrDecrementOperatorToken(expr->op) && valid(expr->lhs ? expr->lhs : expr->rhs);
    case ExprKind::Binary:
        return !OperatorSemantics::IsCompoundOrSimpleAssignment(expr->op) && valid(expr->lhs) && valid(expr->rhs);
    case ExprKind::Cast:
        return ScalarCastType(expr->targetType, symbols) && valid(expr->lhs);
    case ExprKind::Call:
        return ScalarConstructorType(expr, symbols) && (expr->arguments.empty() || valid(expr->arguments[0]));
    default:
        return false;
    }
}

[[nodiscard]] b8 TryEvaluateScalar(const Expr* expr, const SymbolTable& symbols, const u32 depth, const EnumDecl* contextEnum, ScalarConstant& out, b8* outDeferred = nullptr)noexcept{
    if(!expr || depth > 16u)
        return false;
    const auto evaluate = [&](const Expr* child, ScalarConstant& value){ return TryEvaluateScalar(child, symbols, depth + 1u, contextEnum, value, outDeferred); };
    const BuiltinScalarTypeInfo*& type = out.type;
    i64& outVal = out.integer;
    switch(expr->kind){
    case ExprKind::LayoutQuery:{
        const auto* layout = ScalarCastType(expr->targetType, symbols);
        if(!layout || (expr->layoutQuery != LayoutQueryKind::Size && expr->layoutQuery != LayoutQueryKind::Alignment)){
            if(outDeferred)
                *outDeferred = true;
            return false;
        }
        type = BuiltinTypeSemantics::FindBuiltinScalarType("usize");
        outVal = expr->layoutQuery == LayoutQueryKind::Size ? layout->byteSize : layout->byteAlign;
        return true;
    }
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
        type = BuiltinTypeSemantics::FindBuiltinScalarType(LookupFixedLiteralExprTypeName(expr->kind));
        return TryParseFloatLiteralConstant(expr->text, out);
    case ExprKind::IntegerLiteral:{
        const auto parsed = LiteralDecoder::TryParseUnsignedIntegerLiteral(expr->text);
        if(!parsed)
            return false;
        type = BuiltinTypeSemantics::FindBuiltinScalarType(IntegerLiteralTypeName(expr->text));
        outVal = static_cast<i64>(*parsed);
        return true;
    }
    case ExprKind::Identifier:
    case ExprKind::ScopeAccess:{
        if(expr->kind == ExprKind::Identifier && contextEnum && TryEvaluateEnumEntryConstant(*contextEnum, expr->text, symbols, depth, outVal)){
            type = BuiltinTypeSemantics::FindBuiltinScalarType(contextEnum->sizeTypeName);
            return type != nullptr;
        }
        const EnumDecl* ed = nullptr;
        MStringView entry;
        if(IsValidScopedEnumTemplateArg(expr, symbols, &ed, &entry)){
            type = BuiltinTypeSemantics::FindBuiltinScalarType(ed->sizeTypeName);
            return type && TryEvaluateEnumEntryConstant(*ed, entry, symbols, depth, outVal);
        }
        const Stmt* global = symbols.findGlobalConstantRef(*expr);
        const auto* target = GlobalConstantType(global, symbols);
        if(outDeferred && ((global && global->isExtern) || (!global && expr->kind == ExprKind::Identifier && FindBuiltinGlobalConstant(expr->text))))
            *outDeferred = true;
        if(!target)
            return false;
        const Expr* init = global->expr;
        if(!init && global->isCtorInit && global->arguments.size() == 1u)
            init = global->arguments[0];
        return evaluate(init, out) && out.convert(target);
    }
    case ExprKind::BoolLiteral:{
        const auto parsed = LiteralDecoder::TryParseBoolLiteral(expr->text);
        if(!parsed)
            return false;
        type = BuiltinTypeSemantics::FindBuiltinScalarType("b8");
        outVal = *parsed;
        return true;
    }
    case ExprKind::MemberAccess:{
        if(!expr->lhs || expr->lhs->kind != ExprKind::Identifier || !expr->lhs->callTemplateArgs.empty() || symbols.findGlobalConstant(expr->lhs->text))
            return false;
        const MStringView resolvedBaseType = symbols.resolveBaseTypeName(expr->lhs->text);
        type = BuiltinTypeSemantics::FindBuiltinScalarType(resolvedBaseType);
        return TryEvaluateIntegerScalarLimit(resolvedBaseType, expr->text, outVal);
    }
    case ExprKind::Unary:{
        if(expr->isPostfix || !evaluate(expr->lhs ? expr->lhs : expr->rhs, out))
            return false;
        if(expr->op == TokenType::Bang){
            out.setBool(!out.nonzero());
            return true;
        }
        if(type->isFloat){
            if(expr->op == TokenType::Minus)
                out.floating = -out.floating;
            return expr->op == TokenType::Plus || expr->op == TokenType::Minus;
        }
        if(!TryApplyUnaryConstantOp(expr->op, outVal, outVal))
            return false;
        type = BuiltinTypeSemantics::PromoteIntegralOperands(type);
        if(!type->isSigned)
            outVal = ConvertIntegralConstant(outVal, *type);
        return true;
    }
    case ExprKind::Binary:{
        if(!evaluate(expr->lhs, out))
            return false;
        const b8 logicalAnd = expr->op == TokenType::AmpersandAmpersand;
        const b8 logicalOr = expr->op == TokenType::PipePipe;
        if((logicalAnd && !out.nonzero()) || (logicalOr && out.nonzero())){
            out.setBool(logicalOr);
            return IsConstantOperand(expr->rhs, nullptr, nullptr, symbols, depth + 1u);
        }
        ScalarConstant rhs;
        if(!evaluate(expr->rhs, rhs))
            return false;
        if(logicalAnd || logicalOr){
            out.setBool(rhs.nonzero());
            return true;
        }
        if(type->isFloat || rhs.type->isFloat)
            return TryApplyFloatOp(expr->op, out, rhs);
        const b8 shift = expr->op == TokenType::LessLess || expr->op == TokenType::GreaterGreater;
        type = BuiltinTypeSemantics::PromoteIntegralOperands(type, shift ? nullptr : rhs.type);
        if(!type->isSigned){
            outVal = ConvertIntegralConstant(outVal, *type);
            if(!shift)
                rhs.integer = ConvertIntegralConstant(rhs.integer, *type);
        }
        if(!TryApplyBinaryConstantOp(expr->op, outVal, rhs.integer, *type, outVal))
            return false;
        if(OperatorSemantics::IsBoolReturnOperatorToken(expr->op))
            type = BuiltinTypeSemantics::FindBuiltinScalarType("b8");
        else if(!type->isSigned)
            outVal = ConvertIntegralConstant(outVal, *type);
        return true;
    }
    case ExprKind::Call:
    case ExprKind::Cast:{
        const b8 call = expr->kind == ExprKind::Call;
        const auto* target = call ? ScalarConstructorType(expr, symbols) : ScalarCastType(expr->targetType, symbols);
        if(!target)
            return false;
        if(call && expr->arguments.empty()){
            out = { target };
            return true;
        }
        return evaluate(call ? expr->arguments[0] : expr->lhs, out) && out.convert(target);
    }
    default:
        return false;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TryEvaluateExprConstant(const Expr* expr, const SymbolTable& symbols, const u32 depth, const EnumDecl* contextEnum, i64& outVal)noexcept{
    __hidden_adhd_const_eval::ScalarConstant value;
    if(!__hidden_adhd_const_eval::TryEvaluateScalar(expr, symbols, depth, contextEnum, value) || value.type->isFloat)
        return false;
    outVal = value.integer;
    return true;
}

b8 TryEvaluateLaunchInteger(const Expr* expr, const SymbolTable& symbols, const MStringView baseType, GpuSpanDetail::LaunchInteger& outVal)noexcept{
    __hidden_adhd_const_eval::ScalarConstant value;
    if(!__hidden_adhd_const_eval::TryEvaluateScalar(expr, symbols, 0u, nullptr, value))
        return false;
    if(!value.type->isInteger || (!baseType.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(baseType)))
        return false;
    outVal = { static_cast<u64>(value.integer), value.type->isSigned && value.integer < 0 };
    return true;
}

b8 TryEvaluateFloatExprConstant(const Expr* const expr, const SymbolTable& symbols, const u32 depth, f64& outVal)noexcept{
    __hidden_adhd_const_eval::ScalarConstant value;
    if(!__hidden_adhd_const_eval::TryEvaluateScalar(expr, symbols, depth, nullptr, value))
        return false;
    outVal = value.numericValue<f64>();
    return true;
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
        const auto* global = symbols.findGlobalConstantRef(*expr);
        const auto* type = __hidden_adhd_const_eval::GlobalConstantType(global, symbols);
        return type && BuiltinTypeSemantics::IsBoolScalarType(type->adhdName);
    }
    return false;
}

b8 IsConcreteConstTemplateArgExpr(const Expr* const expr, const SymbolTable& symbols, const u32 depth)noexcept{
    return IsValidConstTemplateArgExpr(expr, nullptr, nullptr, symbols, depth);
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

b8 IsValidConstTemplateArgExpr(const Expr* const expr, const ClassDecl* const ownerClass, const MethodDecl* const method, const SymbolTable& symbols, const u32 depth, b8* outDeferred)noexcept{
    if(!expr || depth > 16u)
        return false;
    __hidden_adhd_const_eval::ScalarConstant value;
    if(__hidden_adhd_const_eval::TryEvaluateScalar(expr, symbols, depth, nullptr, value, outDeferred))
        return !value.type->isFloat;
    return __hidden_adhd_const_eval::IsConstantOperand(expr, ownerClass, method, symbols, depth);
}

b8 NormalizeConstantTemplateArg(const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, const SymbolTable& symbols, TypeArg& arg, MetaArena& arena, b8* outDeferred){
    if(outDeferred)
        *outDeferred = false;
    if(arg.constantExpr)
        return IsValidConstTemplateArgExpr(arg.constantExpr, enclosingClass, enclosingMethod, symbols, 0u, outDeferred);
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
            if(IsValidConstTemplateArgExpr(scopedCandidate, enclosingClass, enclosingMethod, symbols, 0u, outDeferred)){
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
    if(IsValidConstTemplateArgExpr(candidate, enclosingClass, enclosingMethod, symbols, 0u, outDeferred)){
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

