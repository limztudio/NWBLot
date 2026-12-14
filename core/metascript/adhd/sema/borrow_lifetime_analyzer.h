// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type_checker.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class BorrowLifetimeAnalyzer final{
public:
    explicit BorrowLifetimeAnalyzer(const TypeChecker& checker)noexcept
        : m_checker(checker)
    {}

    [[nodiscard]] b8 checkGpuWriteBackLifetimes(const MethodDecl& method, MVector<ParseError>& errors)const;
    [[nodiscard]] b8 isTemporaryOwnerExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope, b8 requireObject = false)const noexcept;
    [[nodiscard]] const ScopedVarInfo* localReferenceOwner(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& expr, Span<const ScopedVarInfo> scope, b8 takingAddress = false)const noexcept;
    [[nodiscard]] b8 borrowsTemporaryStringOwner(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope)const noexcept;
    [[nodiscard]] b8 borrowsLocalStringOwner(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, Span<const ScopedVarInfo> scope, MStringView* outOwnerName = nullptr, usize* outOwnerScopeIndex = nullptr)const noexcept;


private:
    const TypeChecker& m_checker;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

