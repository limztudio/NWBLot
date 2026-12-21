// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "attribute_parser.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 AttributeParser::ParseOptionalList(ParserCursor& cursor, MVector<ParsedAttribute>& outAttributes, const b8 allowDuplicateNames){
    return AttributeParser(cursor, allowDuplicateNames).parseSingleBracketList(outAttributes);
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

    if(!m_allowDuplicateNames && attr.name != "shader_define" && attr.name != "blend" && attr.name != "ray_hit_group" && attr.name != "use_stage"){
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

            if(m_cursor.check(TokenType::StringLiteral)){
                const Token& cur = m_cursor.current();
                ParsedAttributeArg strArg{};
                strArg.name = argName;
                strArg.text = cur.text;
                strArg.kind = TokenType::StringLiteral;
                strArg.line = cur.line;
                strArg.column = cur.column;
                strArg.fileIndex = cur.fileIndex;
                attr.arguments.push_back(strArg);
                m_cursor.advance();
            }
            else{
                const ParserCursor::Checkpoint argCp = m_cursor.save();
                usize tokCount = 0u;
                b8 simpleMinusNumber = false;
                u32 nestedParens = 0u;
                u32 nestedBrackets = 0u;
                MString exprText(m_cursor.arena());
                TokenType::Enum prevKind = TokenType::EndOfFile;
                while(!m_cursor.check(TokenType::EndOfFile)){
                    const Token& cur = m_cursor.current();
                    if(nestedParens == 0u && nestedBrackets == 0u
                        && (cur.type == TokenType::Comma || cur.type == TokenType::RightParen || cur.type == TokenType::RightBracket || cur.type == TokenType::Semicolon || cur.type == TokenType::LeftBrace))
                        break;
                    if(cur.type == TokenType::LeftBracket)
                        ++nestedBrackets;
                    else if(cur.type == TokenType::RightBracket){
                        if(nestedBrackets == 0u)
                            break;
                        --nestedBrackets;
                    }
                    else if(cur.type == TokenType::LeftParen)
                        ++nestedParens;
                    else if(cur.type == TokenType::RightParen){
                        if(nestedParens == 0u)
                            break;
                        --nestedParens;
                    }
                    if(cur.type == TokenType::StringLiteral && attr.name != "shader_variant" && attr.name != "cpu_threshold"){
                        m_cursor.error(cur.line, cur.column, "unexpected string literal inside expression attribute argument");
                        return false;
                    }
                    if(!exprText.empty() && prevKind != TokenType::ColonColon && cur.type != TokenType::ColonColon)
                        exprText.push_back(' ');
                    exprText.append(cur.text.data(), cur.text.size());
                    if(tokCount == 0u && cur.type == TokenType::Minus){
                        const Token& nx = m_cursor.peekNextToken();
                        if(nx.type == TokenType::IntegerLiteral || nx.type == TokenType::FloatLiteral || nx.type == TokenType::DoubleLiteral)
                            simpleMinusNumber = true;
                    }
                    prevKind = cur.type;
                    ++tokCount;
                    m_cursor.advance();
                }
                if(tokCount == 0u){
                    m_cursor.errorExpected("expected attribute argument (string, identifier, or number)");
                    return false;
                }
                if(tokCount == 1u || (tokCount == 2u && simpleMinusNumber)){
                    m_cursor.restore(argCp);
                    const b8 hasMinus = m_cursor.match(TokenType::Minus);
                    const Token& tok = m_cursor.current();
                    if(hasMinus){
                        if(tok.type != TokenType::IntegerLiteral && tok.type != TokenType::FloatLiteral && tok.type != TokenType::DoubleLiteral){
                            m_cursor.errorExpected("expected numeric literal after '-' in attribute argument");
                            return false;
                        }
                        MChar* const buf = static_cast<MChar*>(m_cursor.arena().allocate(alignof(MChar), tok.text.size() + 1u));
                        buf[0] = '-';
                        for(usize ci = 0u; ci < tok.text.size(); ++ci)
                            buf[1u + ci] = tok.text[ci];
                        ParsedAttributeArg numArg{};
                        numArg.name = argName;
                        numArg.text = MStringView(buf, tok.text.size() + 1u);
                        numArg.kind = tok.type;
                        numArg.line = argCp.current.line;
                        numArg.column = argCp.current.column;
                        numArg.fileIndex = argCp.current.fileIndex;
                        numArg.startCheckpoint = argCp;
                        numArg.hasStartCheckpoint = true;
                        attr.arguments.push_back(numArg);
                    }
                    else{
                        if(
                            tok.type != TokenType::Identifier
                            && tok.type != TokenType::IntegerLiteral
                            && tok.type != TokenType::FloatLiteral
                            && tok.type != TokenType::DoubleLiteral
                        ){
                            m_cursor.errorExpected("expected attribute argument (string, identifier, or number)");
                            return false;
                        }
                        ParsedAttributeArg litArg{};
                        litArg.name = argName;
                        litArg.text = tok.text;
                        litArg.kind = tok.type;
                        litArg.line = argCp.current.line;
                        litArg.column = argCp.current.column;
                        litArg.fileIndex = argCp.current.fileIndex;
                        litArg.startCheckpoint = argCp;
                        litArg.hasStartCheckpoint = true;
                        attr.arguments.push_back(litArg);
                    }
                    m_cursor.advance();
                }
                else{
                    MChar* const buf = static_cast<MChar*>(m_cursor.arena().allocate(alignof(MChar), exprText.size()));
                    for(usize ci = 0u; ci < exprText.size(); ++ci)
                        buf[ci] = exprText[ci];
                    ParsedAttributeArg exprArg{};
                    exprArg.name = argName;
                    exprArg.text = MStringView(buf, exprText.size());
                    exprArg.kind = TokenType::Identifier;
                    exprArg.isExpression = true;
                    exprArg.line = argCp.current.line;
                    exprArg.column = argCp.current.column;
                    exprArg.fileIndex = argCp.current.fileIndex;
                    exprArg.startCheckpoint = argCp;
                    exprArg.hasStartCheckpoint = true;
                    attr.arguments.push_back(exprArg);
                }
            }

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

