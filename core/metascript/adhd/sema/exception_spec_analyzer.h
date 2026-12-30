// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "symbol_table.h"
#include "type_layout_analyzer.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TypeChecker;
struct ScopedVarInfo;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ExceptionSpecAnalyzer final{
private:
    struct UnwindGraph;
    struct PendingGenericCallDep;


public:
    ExceptionSpecAnalyzer(MetaArena& arena, const TypeChecker& checker, const SymbolTable& symbols)noexcept
        : m_arena(arena)
        , m_checker(checker)
        , m_symbols(symbols)
        , m_layoutAnalyzer(symbols)
    {}


public:
    void analyze(TranslationUnit& unit)const;


private:
    void recordMethodDep(const MethodDecl* target, u32 dependentNode, UnwindGraph& graph)const;
    void recordClassDefaultCtorDep(const ClassDecl& cls, b8 requirePublic, u32 dependentNode, UnwindGraph& graph)const;
    void recordClassCallCtorDep(const ClassDecl& cls, Span<const Expr* const> args, const ClassDecl* ownerClass, const MethodDecl* method, Span<const ScopedVarInfo> scope, u32 dependentNode, UnwindGraph& graph)const;
    void recordMethodPass(const ClassDecl* ownerClass, u32 methodNode, MethodDecl& method, UnwindGraph& graph)const;
    void recordFieldDefaultsPass(const ClassDecl& cls, UnwindGraph& graph)const;
    [[nodiscard]] b8 exprCopiesArenaValue(const Expr& valueExpr, const TypeRef* targetType, MVector<ScopedVarInfo>& scope)const noexcept;
    void recordConstructorImplicitDeps(const ClassDecl& ownerClass, const MethodDecl& ctor, u32 ctorNode, MVector<ScopedVarInfo>& scope, UnwindGraph& graph)const;
    void recordDestructorImplicitDeps(const ClassDecl& ownerClass, u32 dtorNode, UnwindGraph& graph)const;
    void pushVarDeclToScope(const ClassDecl* ownerClass, const MethodDecl* method, const Stmt& stmt, MVector<ScopedVarInfo>& scope)const;
    void analyzeStatementList(const ClassDecl* ownerClass, const MethodDecl* method, u32 currentNode, Span<Stmt* const> statements, MVector<ScopedVarInfo>& scope, UnwindGraph& graph)const;
    void analyzeStatement(const ClassDecl* ownerClass, const MethodDecl* method, u32 currentNode, Stmt& stmt, MVector<ScopedVarInfo>& scope, UnwindGraph& graph)const;
    void analyzeExpr(const ClassDecl* ownerClass, const MethodDecl* method, u32 currentNode, Expr& expr, MVector<ScopedVarInfo>& scope, UnwindGraph& graph)const;
    void analyzeCallExpr(const ClassDecl* ownerClass, const MethodDecl* method, u32 currentNode, Expr& expr, MVector<ScopedVarInfo>& scope, UnwindGraph& graph)const;


private:
    MetaArena& m_arena;
    const TypeChecker& m_checker;
    const SymbolTable& m_symbols;
    TypeLayoutAnalyzer m_layoutAnalyzer;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

