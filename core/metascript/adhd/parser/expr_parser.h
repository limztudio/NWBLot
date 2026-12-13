// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type_parser.h"

#include <core/metascript/attribute_parser.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class StmtParser;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class ExprParser final{
public:
    ExprParser(ParserCursor& cursor, TypeParser& typeParser)noexcept
        : m_cursor(cursor)
        , m_typeParser(typeParser)
    {}


public:
    void setStmtParser(StmtParser* stmtParser)noexcept{ m_stmtParser = stmtParser; }

    [[nodiscard]] Expr* parseExpression(){ return parseAssignment(); }
    [[nodiscard]] Expr* parseAttributeArgExpr(const ParsedAttributeArg& arg);
    [[nodiscard]] Expr* parseTemplateConstantArg(){ return parseBinaryFromPrecedence(1u, true); }
    [[nodiscard]] Expr* parseTemplateConstantArgTail(Expr* left);
    [[nodiscard]] b8 parseArgumentList(MVector<Expr*>& outArgs, usize gpuTargetArgIdx = Limit<usize>::s_Max);


private:
    [[nodiscard]] Expr* parseAssignment();
    [[nodiscard]] Expr* parseBinaryFromPrecedence(u8 minPrecedence = 1u, b8 stopAtGreater = false);
    [[nodiscard]] Expr* parseBinaryTailFromPrecedence(Expr* left, u8 minPrecedence = 1u, b8 stopAtGreater = false);
    [[nodiscard]] Expr* parseUnary();
    [[nodiscard]] Expr* parsePostfix();
    [[nodiscard]] Expr* parsePrimary();
    [[nodiscard]] Expr* parseScopeAccessChain(Expr* lhs, MStringView text, MStringView firstSegment, SourceSpan span);
    [[nodiscard]] Expr* parseLambda(SourceSpan span);


private:
    ParserCursor& m_cursor;
    TypeParser& m_typeParser;
    StmtParser* m_stmtParser = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

