// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "expr_parser.h"

#include <global/expected.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class StmtParser final{
private:
    struct SchedulingAttributes{
        ParallelCoreKind::Enum core = ParallelCoreKind::Any;
        ParallelPriorityKind::Enum priority = ParallelPriorityKind::Normal;
    };

    struct LoopAttributes{
        LoopHintKind::Enum hint = LoopHintKind::None;
        MStringView unrollCount;
    };


public:
    StmtParser(ParserCursor& cursor, TypeParser& typeParser, ExprParser& exprParser)noexcept
        : m_cursor(cursor)
        , m_typeParser(typeParser)
        , m_exprParser(exprParser)
    {}


public:
    void setReservedShaderDefines(const Span<const MStringView> reservedDefines)noexcept{
        m_reservedShaderDefines = reservedDefines;
    }

    [[nodiscard]] b8 parseBlockStatements(MVector<Stmt*>& outStatements);
    [[nodiscard]] Stmt* parseStatement();
    [[nodiscard]] Stmt* parseConstDeclaration(SourceSpan span, b8 isExtern = false, b8 allowBorrow = false);


private:
    [[nodiscard]] b8 rejectStatementAttributes(Span<const ParsedAttribute> attributes, SourceSpan span, MStringView message);
    [[nodiscard]] Expr* expectParenthesizedExpr(MStringView missingLeftParenMsg, MStringView missingRightParenMsg);
    [[nodiscard]] Stmt* parseSimpleKeywordStatement(StmtKind::Enum kind, SourceSpan span, Span<const ParsedAttribute> attributes, MStringView rejectAttrMsg, MStringView missingSemiMsg);
    [[nodiscard]] b8 parseScopedBodyStatements(MVector<Stmt*>& outStatements);
    [[nodiscard]] Stmt* parseIfStatement(SourceSpan span, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseSwitchStatement(SourceSpan span, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseForOrParallelFor(SourceSpan span, b8 isParallel, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseGpuFor(SourceSpan span, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseWhileStatement(SourceSpan span, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseDoWhileStatement(SourceSpan span, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseReturnStatement(SourceSpan span);
    [[nodiscard]] Stmt* parseParallelStatement(SourceSpan span, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseDiagnosticStatement(SourceSpan span, DiagnosticKind::Enum kind, Span<const ParsedAttribute> attributes);
    [[nodiscard]] Stmt* parseVarDeclWithType(TypeRef& varType, SourceSpan span, b8 isConst, b8 isExtern = false, b8 isGroupShared = false);
    [[nodiscard]] Expected<SchedulingAttributes> parseSchedulingAttributes(Span<const ParsedAttribute> attributes);
    [[nodiscard]] Expected<BranchHintKind::Enum> parseBranchHintAttributes(Span<const ParsedAttribute> attributes);
    [[nodiscard]] Expected<LoopAttributes> parseLoopHintAttributes(Span<const ParsedAttribute> attributes);


private:
    ParserCursor& m_cursor;
    TypeParser& m_typeParser;
    ExprParser& m_exprParser;
    Span<const MStringView> m_reservedShaderDefines;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

