// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "expression_parser.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class StatementParser final{
public:
    StatementParser(const MStringView source, MetaArena& arena, Alloc::ScratchArena& scratchArena, MVector<ParseError>& errors, MStringMap<Value>& variables, Document::DeclarationList& declarations)
        : m_cursor(source, arena, scratchArena, errors)
        , m_validator(m_cursor)
        , m_expressions(m_cursor, m_validator, variables)
        , m_arena(arena)
        , m_scratchArena(scratchArena)
        , m_variables(variables)
        , m_declarations(declarations)
    {}


public:
    [[nodiscard]] b8 parseInto();


private:
    [[nodiscard]] b8 parseDeclaration(MStringView typeName, u32 typeLine, u32 typeColumn);
    [[nodiscard]] b8 declareVariable(MStringView typeName, MStringView variableName, Value&& initialValue, u32 typeLine, u32 typeColumn, u32 variableLine, u32 variableColumn);
    [[nodiscard]] b8 parseStatement();
    [[nodiscard]] b8 parseAssignment(MStringView firstName, u32 firstLine, u32 firstColumn);

    [[nodiscard]] Expected<NotNull<Value*>> resolveTarget(const ExpressionParser::ScratchPath& path, u32 errorLine, u32 errorColumn);


private:
    ParserCursor m_cursor;
    OperationValidator m_validator;
    ExpressionParser m_expressions;

    MetaArena& m_arena;
    Alloc::ScratchArena& m_scratchArena;
    MStringMap<Value>& m_variables;
    Document::DeclarationList& m_declarations;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

