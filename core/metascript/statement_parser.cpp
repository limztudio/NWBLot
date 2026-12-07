// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "statement_parser.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_metascript_statement_parser{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


constexpr MStringView s_DuplicateVariableDeclarationMessage = "duplicate variable declaration";


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 StatementParser::parseInto(){
    while(m_cursor.m_current.type != TokenType::EndOfFile){
        if(!parseStatement())
            return false;
    }
    return !m_cursor.failed();
}

b8 StatementParser::parseDeclaration(const MStringView typeName, const u32 typeLine, const u32 typeColumn){
    const MStringView variableName = m_cursor.m_current.text;
    const u32 variableLine = m_cursor.m_current.line;
    const u32 variableColumn = m_cursor.m_current.column;
    m_cursor.advance();

    Value initialValue(m_arena);
    if(m_cursor.m_current.type == TokenType::Equal){
        m_cursor.advance();
        initialValue = m_expressions.parseExpression();
        if(m_cursor.failed())
            return false;
    }

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after declaration"))
        return false;

    return declareVariable(typeName, variableName, Move(initialValue), typeLine, typeColumn, variableLine, variableColumn);
}

b8 StatementParser::declareVariable(const MStringView typeName, const MStringView variableName, Value&& initialValue, const u32 typeLine, const u32 typeColumn, const u32 variableLine, const u32 variableColumn){
    if(typeName.empty()){
        m_cursor.error(typeLine, typeColumn, "type name must not be empty");
        return false;
    }
    if(variableName.empty()){
        m_cursor.error(variableLine, variableColumn, "variable name must not be empty");
        return false;
    }
    MString key(variableName.data(), variableName.size(), m_arena);
    if(!m_variables.emplace(Move(key), Move(initialValue)).second){
        m_cursor.error(variableLine, variableColumn, __hidden_metascript_statement_parser::s_DuplicateVariableDeclarationMessage);
        return false;
    }
    m_declarations.emplace_back(typeName, variableName, m_arena);
    return true;
}

b8 StatementParser::parseStatement(){
    if(m_cursor.m_current.type != TokenType::Identifier){
        m_cursor.errorExpected("expected identifier at start of statement");
        return false;
    }

    const MStringView firstName = m_cursor.m_current.text;
    const u32 firstLine = m_cursor.m_current.line;
    const u32 firstColumn = m_cursor.m_current.column;
    m_cursor.advance();

    if(m_cursor.m_current.type == TokenType::Identifier)
        return parseDeclaration(firstName, firstLine, firstColumn);

    return parseAssignment(firstName, firstLine, firstColumn);
}

b8 StatementParser::parseAssignment(const MStringView firstName, const u32 firstLine, const u32 firstColumn){
    ExpressionParser::ScratchPath path{m_scratchArena};
    path.reserve(ExpressionParser::s_InitialReferencePathSegmentCount);
    path.push_back(firstName);
    if(!m_expressions.parseReferencePath(path))
        return false;

    const TokenType::Enum assignOp = m_cursor.m_current.type;
    const u32 assignLine = m_cursor.m_current.line;
    const u32 assignColumn = m_cursor.m_current.column;
    if(assignOp != TokenType::Equal && assignOp != TokenType::PlusEqual && assignOp != TokenType::MinusEqual && assignOp != TokenType::StarEqual && assignOp != TokenType::SlashEqual){
        m_cursor.errorExpected("expected assignment operator");
        return false;
    }
    m_cursor.advance();

    Value rhs = m_expressions.parseExpression();
    if(m_cursor.failed())
        return false;

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after expression"))
        return false;

    const auto target = resolveTarget(path, firstLine, firstColumn);
    if(!target)
        return false;
    Value& targetValue = **target;

    if(!m_validator.validateAssignment(assignOp, targetValue, rhs, assignLine, assignColumn))
        return false;

    switch(assignOp){
    case TokenType::Equal:
        targetValue = Move(rhs);
        break;
    case TokenType::PlusEqual:
        targetValue += rhs;
        break;
    case TokenType::MinusEqual:
        targetValue -= rhs;
        break;
    case TokenType::StarEqual:
        targetValue *= rhs;
        break;
    case TokenType::SlashEqual:
        targetValue /= rhs;
        break;
    default:
        break;
    }

    return true;
}

Expected<NotNull<Value*>> StatementParser::resolveTarget(const ExpressionParser::ScratchPath& path, const u32 errorLine, const u32 errorColumn){
    FOUNDATION_ASSERT(!path.empty());

    const auto rootName = path[0];
    const auto rootIt = m_variables.find(rootName);
    if(rootIt == m_variables.end()){
        m_cursor.error(errorLine, errorColumn, "assignments must target a declared variable");
        return MakeUnexpected(Failure{});
    }

    auto current = MakeNotNull(&rootIt.value());
    for(usize i = 1; i < path.size(); ++i){
        if(current->isNull())
            current->makeMap();
        else if(!current->isMap()){
            m_cursor.error(errorLine, errorColumn, "cannot access field on non-map value");
            return MakeUnexpected(Failure{});
        }

        current = &current->field(path[i]);
    }

    return current;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

