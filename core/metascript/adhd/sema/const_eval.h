// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "symbol_table.h"

#include <global/gpu_launch_range.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline constexpr u64 s_MaxGpuHandleArrayExtent = 1024u;

[[nodiscard]] MStringView IntegerLiteralTypeName(MStringView text)noexcept;
[[nodiscard]] b8 IsValidScopedEnumTemplateArg(const Expr* expr, const SymbolTable& symbols, const EnumDecl** outEnum = nullptr, MStringView* outEntryName = nullptr)noexcept;
[[nodiscard]] b8 IsBoolConstTemplateArgExpr(const Expr* expr)noexcept;
[[nodiscard]] b8 TryEvaluateEnumEntryConstant(const EnumDecl& ed, MStringView targetEntry, const SymbolTable& symbols, u32 depth, i64& outVal)noexcept;
[[nodiscard]] b8 TryEvaluateExprConstant(const Expr* expr, const SymbolTable& symbols, u32 depth, const EnumDecl* contextEnum, i64& outVal)noexcept;
[[nodiscard]] inline b8 TryEvaluateExprConstant(const Expr* const expr, const SymbolTable& symbols, i64& outVal)noexcept{
    return TryEvaluateExprConstant(expr, symbols, 0u, nullptr, outVal);
}
[[nodiscard]] b8 TryEvaluateLaunchInteger(const Expr* expr, const SymbolTable& symbols, MStringView baseType, GpuSpanDetail::LaunchInteger& outVal)noexcept;
[[nodiscard]] b8 TryEvaluateFloatExprConstant(const Expr* expr, const SymbolTable& symbols, u32 depth, f64& outVal)noexcept;
[[nodiscard]] inline b8 TryEvaluateFloatExprConstant(const Expr* const expr, const SymbolTable& symbols, f64& outVal)noexcept{
    return TryEvaluateFloatExprConstant(expr, symbols, 0u, outVal);
}
[[nodiscard]] b8 IsBoolValuedConstExpr(const Expr* expr, const SymbolTable& symbols)noexcept;
[[nodiscard]] b8 IsConcreteConstTemplateArgExpr(const Expr* expr, const SymbolTable& symbols, u32 depth = 0u)noexcept;
[[nodiscard]] b8 AreConstantTemplateArgsEquivalent(const Expr* a, const Expr* b, const SymbolTable& symbols)noexcept;
[[nodiscard]] b8 AreConstantTemplateArgsEquivalent(const TypeArg& a, const TypeArg& b, const SymbolTable& symbols)noexcept;
[[nodiscard]] b8 HasConstValueTemplateParam(const ClassDecl* ownerClass, const MethodDecl* method, MStringView name)noexcept;
[[nodiscard]] b8 HasDependentConstTemplateParam(const Expr* expr, const ClassDecl* ownerClass, const MethodDecl* method, u32 depth = 0u)noexcept;
[[nodiscard]] b8 IsValidConstTemplateArgExpr(const Expr* expr, const ClassDecl* ownerClass, const MethodDecl* method, const SymbolTable& symbols, u32 depth = 0u)noexcept;
[[nodiscard]] b8 NormalizeConstantTemplateArg(TypeArg& arg, MetaArena& arena, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, const SymbolTable& symbols);
[[nodiscard]] b8 TryEvaluatePositiveArrayExtent(const TypeArg& extentArg, const SymbolTable& symbols, u64& outCount)noexcept;
[[nodiscard]] b8 TryEvaluateGpuHandleArrayExtent(const TypeArg& extentArg, const SymbolTable& symbols, u64& outCount)noexcept;
[[nodiscard]] usize ParseUnsignedConstant(const TypeArg& arg, const SymbolTable& symbols)noexcept;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

