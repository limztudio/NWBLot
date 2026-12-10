// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "const_eval.h"

#include "type_utils.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/literal_decoder.h>

#include <global/source_text.h>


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

[[nodiscard]] b8 IsValidConstTemplateArgGlobal(const Stmt* globalConst, const SymbolTable& symbols)noexcept{
    if(!globalConst || !globalConst->varType)
        return false;
    const MStringView baseName = symbols.resolveBaseTypeName(globalConst->varType->name);
    return BuiltinTypeSemantics::IsIntegralOrBoolScalarType(baseName) || symbols.isEnumType(baseName);
}


[[nodiscard]] constexpr b8 TryApplyUnaryConstantOp(const TokenType::Enum op, const i64 inner, i64& outVal)noexcept{
    switch(op){
    case TokenType::Plus: outVal = +inner; return true;
    case TokenType::Minus: outVal = -inner; return true;
    case TokenType::Tilde: outVal = ~inner; return true;
    case TokenType::Bang: outVal = (inner == 0) ? 1 : 0; return true;
    default: return false;
    }
}

[[nodiscard]] constexpr b8 TryApplyBinaryConstantOp(const TokenType::Enum op, const i64 lhsVal, const i64 rhsVal, i64& outVal)noexcept{
    switch(op){
    case TokenType::Plus: outVal = lhsVal + rhsVal; return true;
    case TokenType::Minus: outVal = lhsVal - rhsVal; return true;
    case TokenType::Star: outVal = lhsVal * rhsVal; return true;
    case TokenType::Slash:
        if(rhsVal == 0 || (lhsVal == Limit<i64>::s_Min && rhsVal == -1))
            return false;
        outVal = lhsVal / rhsVal;
        return true;
    case TokenType::Percent:
        if(rhsVal == 0)
            return false;
        outVal = (lhsVal == Limit<i64>::s_Min && rhsVal == -1) ? 0 : (lhsVal % rhsVal);
        return true;
    case TokenType::LessLess:
        if(rhsVal < s_ShiftOperandMin || rhsVal >= s_I64ShiftOperandMax)
            return false;
        outVal = static_cast<i64>(static_cast<u64>(lhsVal) << static_cast<u64>(rhsVal));
        return true;
    case TokenType::GreaterGreater:
        if(rhsVal < s_ShiftOperandMin || rhsVal >= s_I64ShiftOperandMax)
            return false;
        outVal = lhsVal >> rhsVal;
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


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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

b8 IsBoolConstTemplateArgExpr(const Expr* const expr)noexcept{
    return expr && expr->kind == ExprKind::BoolLiteral;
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
            nextSeq = static_cast<i64>(static_cast<u64>(curVal) + 1u);
        }
        else if(ed.isFlag){
            if(flagBitIndex >= s_I64ShiftOperandMax)
                return false;
            curVal = static_cast<i64>(u64(1) << flagBitIndex++);
            nextSeq = static_cast<i64>(static_cast<u64>(curVal) + 1u);
        }
        else{
            curVal = nextSeq;
            nextSeq = static_cast<i64>(static_cast<u64>(nextSeq) + 1u);
        }
        if(idx < s_MaxCachedEntries)
            cachedValues[idx] = curVal;
        if(entry.name == targetEntry){
            outVal = curVal;
            return true;
        }
    }
    return false;
}

b8 TryEvaluateExprConstant(const Expr* expr, const SymbolTable& symbols, const u32 depth, const EnumDecl* contextEnum, i64& outVal)noexcept{
    if(!expr || depth > 16u)
        return false;

    switch(expr->kind){
    case ExprKind::IntegerLiteral:{
        u64 parsedVal = 0u;
        if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(expr->text, parsedVal))
            return false;
        outVal = static_cast<i64>(parsedVal);
        return true;
    }
    case ExprKind::Identifier:{
        if(contextEnum && TryEvaluateEnumEntryConstant(*contextEnum, expr->text, symbols, depth, outVal))
            return true;
        if(const Stmt* globalConst = symbols.findGlobalConstant(expr->text)){
            if(globalConst->hasVkConstantId || !__hidden_adhd_const_eval::IsValidConstTemplateArgGlobal(globalConst, symbols))
                return false;
            const Expr* valExpr = globalConst->expr;
            if(!valExpr && globalConst->isCtorInit && globalConst->arguments.size() == 1u)
                valExpr = globalConst->arguments[0];
            if(valExpr)
                return TryEvaluateExprConstant(valExpr, symbols, depth + 1u, contextEnum, outVal);
        }
        return false;
    }
    case ExprKind::BoolLiteral:
        return KeywordSemantics::TryParseBoolLiteral(expr->text, &outVal);
    case ExprKind::MemberAccess:{
        if(!expr->lhs || expr->lhs->kind != ExprKind::Identifier || !expr->lhs->callTemplateArgs.empty() || symbols.findGlobalConstant(expr->lhs->text))
            return false;
        const MStringView resolvedBaseType = symbols.resolveBaseTypeName(expr->lhs->text);
        return __hidden_adhd_const_eval::TryEvaluateIntegerScalarLimit(resolvedBaseType, expr->text, outVal);
    }
    case ExprKind::ScopeAccess:{
        if(expr->scopeChain.size() == 3u){
            const EnumDecl* ed = symbols.findGpuVariantEnum(expr->scopeChain[0], expr->scopeChain[1]);
            if(!ed)
                return false;
            return TryEvaluateEnumEntryConstant(*ed, expr->scopeChain[2], symbols, depth, outVal);
        }
        if(expr->scopeChain.size() != 2u)
            return false;
        const EnumDecl* ed = symbols.findEnum(symbols.resolveBaseTypeName(expr->scopeChain[0]));
        if(!ed)
            return false;
        return TryEvaluateEnumEntryConstant(*ed, expr->scopeChain[1], symbols, depth, outVal);
    }
    case ExprKind::Unary:{
        if(expr->isPostfix)
            return false;
        const Expr* operand = expr->lhs ? expr->lhs : expr->rhs;
        i64 inner = 0;
        if(!TryEvaluateExprConstant(operand, symbols, depth + 1u, contextEnum, inner))
            return false;
        return __hidden_adhd_const_eval::TryApplyUnaryConstantOp(expr->op, inner, outVal);
    }
    case ExprKind::Binary:{
        i64 lhsVal = 0;
        i64 rhsVal = 0;
        if(!TryEvaluateExprConstant(expr->lhs, symbols, depth + 1u, contextEnum, lhsVal) || !TryEvaluateExprConstant(expr->rhs, symbols, depth + 1u, contextEnum, rhsVal))
            return false;
        return __hidden_adhd_const_eval::TryApplyBinaryConstantOp(expr->op, lhsVal, rhsVal, outVal);
    }
    case ExprKind::Cast:
        return TryEvaluateExprConstant(expr->lhs, symbols, depth + 1u, contextEnum, outVal);
    default:
        return false;
    }
}

b8 IsConcreteConstTemplateArgExpr(const Expr* const expr, const SymbolTable& symbols, const u32 depth)noexcept{
    if(!expr || depth > 16u)
        return false;
    i64 dummyVal = 0;
    if(TryEvaluateExprConstant(expr, symbols, 0u, nullptr, dummyVal))
        return true;
    switch(expr->kind){
    case ExprKind::Identifier:{
        const Stmt* globalConst = symbols.findGlobalConstant(expr->text);
        return (globalConst && !globalConst->hasVkConstantId && __hidden_adhd_const_eval::IsValidConstTemplateArgGlobal(globalConst, symbols))
            || FindBuiltinGlobalConstant(expr->text) != nullptr;
    }
    case ExprKind::ScopeAccess:
        return IsValidScopedEnumTemplateArg(expr, symbols);
    case ExprKind::Unary:
        if(expr->isPostfix)
            return false;
        return IsConcreteConstTemplateArgExpr(expr->lhs ? expr->lhs : expr->rhs, symbols, depth + 1u);
    case ExprKind::Binary:
        return IsConcreteConstTemplateArgExpr(expr->lhs, symbols, depth + 1u)
            && IsConcreteConstTemplateArgExpr(expr->rhs, symbols, depth + 1u);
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
    if(IsBoolConstTemplateArgExpr(a) != IsBoolConstTemplateArgExpr(b))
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
    if(!effA && a.type && a.type->templateArgs.empty() && !a.type->isFuncType && a.type->refMode == ParamPassingMode::None){
        identA.kind = KeywordSemantics::IsBoolLiteralText(a.type->name) ? ExprKind::BoolLiteral : ExprKind::Identifier;
        identA.text = a.type->name;
        effA = &identA;
    }
    if(!effB && b.type && b.type->templateArgs.empty() && !b.type->isFuncType && b.type->refMode == ParamPassingMode::None){
        identB.kind = KeywordSemantics::IsBoolLiteralText(b.type->name) ? ExprKind::BoolLiteral : ExprKind::Identifier;
        identB.text = b.type->name;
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
        return HasDependentConstTemplateParam(expr->lhs, ownerClass, method, depth + 1u)
            || HasDependentConstTemplateParam(expr->rhs, ownerClass, method, depth + 1u);
    case ExprKind::Cast:
        return HasDependentConstTemplateParam(expr->lhs, ownerClass, method, depth + 1u);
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
        return IsValidConstTemplateArgExpr(expr->lhs, ownerClass, method, symbols, depth + 1u)
            && IsValidConstTemplateArgExpr(expr->rhs, ownerClass, method, symbols, depth + 1u);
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
    if(!expr || IsBoolConstTemplateArgExpr(expr))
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

