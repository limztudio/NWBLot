// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../../sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SlangPortabilityChecker final{
public:
    SlangPortabilityChecker(MetaArena& arena, const SymbolTable& symbols)noexcept
        : m_arena(arena)
        , m_symbols(symbols)
    {}


public:
    [[nodiscard]] b8 checkTranslationUnit(const TranslationUnit& unit, MVector<ParseError>& errors)const;


private:
    [[nodiscard]] b8 checkTypeRef(
        const TypeRef& type,
        Span<const TemplateParamDecl> outerTemplateParams,
        Span<const TemplateParamDecl> innerTemplateParams,
        MVector<ParseError>& errors,
        u32 depth = 0u
    )const;
    [[nodiscard]] b8 checkTemplateParams(
        Span<const TemplateParamDecl> params,
        Span<const TemplateParamDecl> outerTemplateParams,
        Span<const TemplateParamDecl> innerTemplateParams,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 checkCallable(
        const MethodDecl& method,
        const ClassDecl* ownerClass,
        Span<const TemplateParamDecl> outerTemplateParams,
        b8 allowBodyless,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 checkStatementList(
        Span<const Stmt* const> stmts,
        Span<const TemplateParamDecl> outerTemplateParams,
        Span<const TemplateParamDecl> innerTemplateParams,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 checkStmt(
        const Stmt& stmt,
        Span<const TemplateParamDecl> outerTemplateParams,
        Span<const TemplateParamDecl> innerTemplateParams,
        MVector<ParseError>& errors
    )const;
    [[nodiscard]] b8 checkExpr(
        const Expr& expr,
        Span<const TemplateParamDecl> outerTemplateParams,
        Span<const TemplateParamDecl> innerTemplateParams,
        MVector<ParseError>& errors
    )const;


private:
    MetaArena& m_arena;
    const SymbolTable& m_symbols;
    mutable const MethodDecl* m_activeMethod = nullptr;
    mutable Span<const TemplateParamDecl> m_activeTemplateParams;
    mutable Span<const TypeArg> m_activeTemplateArgs;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

