// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "attribute_parser.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 AttributeParser::ParseOptionalList(ParserCursor& cursor, MVector<ParsedAttribute>& outAttributes){
    return AttributeParser(cursor).parseSingleBracketList(outAttributes);
}

b8 AttributeParser::parseSingleBracketList(MVector<ParsedAttribute>& outAttributes){
    if(!m_cursor.check(TokenType::LeftBracket))
        return true;

    m_cursor.advance();

    if(m_cursor.check(TokenType::RightBracket)){
        m_cursor.errorExpected("expected attribute name inside '[...]'");
        return false;
    }

    for(;;){
        if(!parseAttributeItem(outAttributes))
            return false;

        if(m_cursor.check(TokenType::RightBracket))
            break;

        if(!m_cursor.expect(TokenType::Comma, "expected ',' or ']' in attribute list"))
            return false;
    }

    if(!m_cursor.expect(TokenType::RightBracket, "expected ']' after attribute list"))
        return false;

    if(m_cursor.check(TokenType::LeftBracket)){
        m_cursor.error("stacked '[...]' attribute blocks are prohibited; combine attributes with ',' inside a single '[...]'");
        return false;
    }

    return true;
}

b8 AttributeParser::parseAttributeItem(MVector<ParsedAttribute>& outAttributes){
    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected attribute name");
        return false;
    }

    ParsedAttribute attr(m_cursor.arena());
    attr.name = m_cursor.current().text;
    attr.line = m_cursor.current().line;
    attr.column = m_cursor.current().column;
    attr.fileIndex = m_cursor.current().fileIndex;
    m_cursor.advance();

    if(attr.name != "shader_define" && attr.name != "blend" && attr.name != "ray_hit_group"){
        for(const ParsedAttribute& existing : outAttributes){
            if(existing.name == attr.name){
                m_cursor.error(attr.line, attr.column, "duplicate attribute in '[...]' list");
                return false;
            }
        }
    }

    if(m_cursor.match(TokenType::LeftParen)){
        if(m_cursor.check(TokenType::RightParen)){
            m_cursor.errorExpected("empty attribute argument list '()' is not allowed; omit '()' for zero-argument attributes");
            return false;
        }
        for(;;){
            MStringView argName;
            if(m_cursor.check(TokenType::Identifier) && m_cursor.peekNextToken().type == TokenType::Equal){
                argName = m_cursor.current().text;
                m_cursor.advance();
                m_cursor.advance();
            }

            const b8 hasMinus = m_cursor.match(TokenType::Minus);
            const Token& tok = m_cursor.current();
            if(hasMinus){
                if(tok.type != TokenType::IntegerLiteral && tok.type != TokenType::FloatLiteral && tok.type != TokenType::DoubleLiteral){
                    m_cursor.errorExpected("expected numeric literal after '-' in attribute argument");
                    return false;
                }
                MChar* const buf = static_cast<MChar*>(m_cursor.arena().allocate(tok.text.size() + 1u, alignof(MChar)));
                buf[0] = '-';
                for(usize ci = 0u; ci < tok.text.size(); ++ci)
                    buf[1u + ci] = tok.text[ci];
                attr.arguments.push_back(ParsedAttributeArg{argName, MStringView(buf, tok.text.size() + 1u), tok.type});
            }
            else{
                if(
                    tok.type != TokenType::StringLiteral
                    && tok.type != TokenType::Identifier
                    && tok.type != TokenType::IntegerLiteral
                    && tok.type != TokenType::FloatLiteral
                    && tok.type != TokenType::DoubleLiteral
                ){
                    m_cursor.errorExpected("expected attribute argument (string, identifier, or number)");
                    return false;
                }
                attr.arguments.push_back(ParsedAttributeArg{argName, tok.text, tok.type});
            }
            m_cursor.advance();

            if(m_cursor.check(TokenType::RightParen))
                break;
            if(!m_cursor.expect(TokenType::Comma, "expected ',' or ')' in attribute arguments"))
                return false;
        }

        if(!m_cursor.expect(TokenType::RightParen, "expected ')' after attribute arguments"))
            return false;
    }

    outAttributes.push_back(Move(attr));
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

