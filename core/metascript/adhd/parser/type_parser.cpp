// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_parser.h"
#include "expr_parser.h"

#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/attribute_parser.h>
#include <core/metascript/literal_decoder.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_parser{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsTemplateConstantExprStartToken(const Token& tok)noexcept{
    if(tok.type == TokenType::IntegerLiteral
        || tok.type == TokenType::LeftParen
        || tok.type == TokenType::Minus
        || tok.type == TokenType::Plus
        || tok.type == TokenType::Tilde
        || tok.type == TokenType::Bang)
        return true;
    if(tok.type != TokenType::Identifier)
        return false;
    if(KeywordSemantics::IsBoolLiteralText(tok.text))
        return true;
    ExprKind::Enum castKind = ExprKind::Cast;
    if(TryParseCastKeyword(tok.text, castKind))
        return true;
    for(const LayoutQuery& query : s_LayoutQueries){
        if(tok.text == query.keyword)
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


ParamPassingMode::Enum MatchParamPassingMode(ParserCursor& cursor){
    if(cursor.check(TokenType::Identifier)){
        const ParamPassingMode::Enum mode = KeywordSemantics::ParseParamPassingModeKeyword(cursor.current().text);
        if(mode != ParamPassingMode::None){
            cursor.advance();
            return mode;
        }
    }
    return ParamPassingMode::None;
}

b8 TryParseShaderIoAttribute(
    const ParsedAttribute& attr,
    const b8 allowIoAttributes,
    MStringView& inOutSemantic,
    u8& inOutInterpMask,
    const char*& outErrorMsg
)noexcept{
    outErrorMsg = nullptr;
    if(attr.name == KeywordSemantics::s_Semantic){
        if(!allowIoAttributes || attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr) || attr.arguments[0].kind != TokenType::StringLiteral || attr.arguments[0].text.empty()){
            outErrorMsg = "'[semantic(\"...\")]' expects one non-empty string literal argument";
            return false;
        }
        inOutSemantic = attr.arguments[0].text;
        return true;
    }
    if(attr.name == KeywordSemantics::s_VkLocation){
        outErrorMsg = "'[vk_location(...)]' is retired; stage IO locations are assigned automatically by field order";
        return false;
    }
    auto requireNoArgs = [&]()noexcept -> b8{
        if(!attr.arguments.empty()){
            outErrorMsg = "shader qualifier attribute does not accept arguments";
            return false;
        }
        return true;
    };
    u8 bit = 0u;
    if(attr.name == KeywordSemantics::s_RowMajor){
        outErrorMsg = "'[row_major]' is retired; ADHD shaders use row-major matrix layout by default";
        return false;
    }
    if(attr.name == KeywordSemantics::s_NoInterpolation)
        bit = ShaderInterpolationFlags::NoInterpolation;
    else if(attr.name == KeywordSemantics::s_NoPerspective)
        bit = ShaderInterpolationFlags::NoPerspective;
    else if(attr.name == KeywordSemantics::s_Centroid)
        bit = ShaderInterpolationFlags::Centroid;
    else if(attr.name == KeywordSemantics::s_Sample)
        bit = ShaderInterpolationFlags::Sample;
    else if(attr.name == KeywordSemantics::s_PerPrimitive)
        bit = ShaderInterpolationFlags::PerPrimitive;
    else
        return false;

    if(!requireNoArgs())
        return false;
    const u8 nextMask = static_cast<u8>(inOutInterpMask | bit);
    if((nextMask & ShaderInterpolationFlags::NoInterpolation) != 0u && (nextMask & ~ShaderInterpolationFlags::NoInterpolation) != 0u){
        outErrorMsg = "'nointerpolation' cannot be combined with 'noperspective', 'centroid', 'sample', or 'perprimitive'";
        return false;
    }
    if((nextMask & ShaderInterpolationFlags::PerPrimitive) != 0u && (nextMask & ~ShaderInterpolationFlags::PerPrimitive) != 0u){
        outErrorMsg = "'perprimitive' cannot be combined with 'nointerpolation', 'noperspective', 'centroid', or 'sample'";
        return false;
    }
    inOutInterpMask = nextMask;
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


TypeRef* TypeParser::parseType(const b8 allowRefMode, const b8 allowAuto, const b8 allowTemplateConstOp){
    ParamPassingMode::Enum refMode = ParamPassingMode::None;
    const SourceSpan startSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};

    if(allowRefMode){
        const ParamPassingMode::Enum mode = (m_cursor.check(TokenType::Identifier))
            ? KeywordSemantics::ParseParamPassingModeKeyword(m_cursor.current().text)
            : ParamPassingMode::None;
        if(mode == ParamPassingMode::Out){
            if(m_cursor.peekNextToken().type == TokenType::Identifier){
                m_cursor.error("'out' is only permitted on callable parameters");
                return nullptr;
            }
        }
        else if(mode != ParamPassingMode::None){
            refMode = mode;
            m_cursor.advance();
        }
    }

    if(m_cursor.check(TokenType::Identifier)){
        const MStringView prohibitedErr = KeywordSemantics::FindProhibitedTypeKeywordError(m_cursor.current().text);
        if(!prohibitedErr.empty()){
            m_cursor.error(prohibitedErr);
            return nullptr;
        }
        const ParamPassingMode::Enum extraMode = KeywordSemantics::ParseParamPassingModeKeyword(m_cursor.current().text);
        if(extraMode == ParamPassingMode::Const || extraMode == ParamPassingMode::Mut){
            m_cursor.error(allowRefMode
                ? MStringView("duplicate or conflicting reference qualifier ('const'/'mut') in type")
                : MStringView("reference qualifier ('const' or 'mut') is not permitted in this type position"));
            return nullptr;
        }
        if(extraMode == ParamPassingMode::Out && m_cursor.peekNextToken().type == TokenType::Identifier){
            m_cursor.error("'out' is only permitted on callable parameters");
            return nullptr;
        }
    }

    if(allowAuto && m_cursor.matchIdentifier(KeywordSemantics::s_Auto)){
        TypeRef* type = AllocateAstNode<TypeRef>(m_cursor.arena());
        type->name = KeywordSemantics::s_Auto;
        type->refMode = refMode;
        type->isAuto = true;
        type->span = startSpan;
        return type;
    }

    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected type name");
        return nullptr;
    }

    TypeRef* type = AllocateAstNode<TypeRef>(m_cursor.arena());
    MStringView typeName = m_cursor.current().text;
    type->refMode = refMode;
    type->span = startSpan;
    m_cursor.advance();

    while(!BuiltinTypeSemantics::IsFuncTypeName(typeName) && m_cursor.check(TokenType::ColonColon) && m_cursor.peekNextToken().type == TokenType::Identifier){
        m_cursor.advance();
        const MStringView memberName = m_cursor.current().text;
        m_cursor.advance();
        typeName = JoinScopedCppName(m_cursor.arena(), typeName, memberName);
    }
    type->name = typeName;

    if(BuiltinTypeSemantics::IsFuncTypeName(type->name)){
        type->isFuncType = true;
        if(!m_cursor.expect(TokenType::Less, "expected '<' after 'Func'"))
            return nullptr;

        if(m_cursor.check(TokenType::IntegerLiteral)){
            u64 capVal = 0u;
            if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(m_cursor.current().text, capVal) || capVal > Limit<u32>::s_Max){
                m_cursor.error("invalid Func capture byte capacity literal");
                return nullptr;
            }
            type->funcCaptureBytes = static_cast<u32>(capVal);
            m_cursor.advance();
            if(!m_cursor.expect(TokenType::Comma, "expected ',' after Func capture byte capacity"))
                return nullptr;
        }

        type->funcReturnType = parseType(true, false);
        if(!type->funcReturnType)
            return nullptr;

        if(!m_cursor.expect(TokenType::LeftParen, "expected '(' in Func<Ret(...)> signature"))
            return nullptr;

        if(!m_cursor.check(TokenType::RightParen)){
            for(;;){
                if(m_cursor.checkIdentifier(KeywordSemantics::s_RetiredIn)){
                    m_cursor.error(KeywordSemantics::s_RetiredInError);
                    return nullptr;
                }
                FuncParamType param;
                param.mode = MatchParamPassingMode(m_cursor);
                if(param.mode == ParamPassingMode::None){
                    m_cursor.error("Func parameter must explicitly specify 'const', 'mut', or 'out'");
                    return nullptr;
                }

                param.type = parseType(false, false);
                if(!param.type)
                    return nullptr;

                type->funcParams.push_back(param);

                if(m_cursor.check(TokenType::RightParen))
                    break;
                if(!m_cursor.expect(TokenType::Comma, "expected ',' or ')' in Func parameter list"))
                    return nullptr;
            }
        }

        if(!m_cursor.expect(TokenType::RightParen, "expected ')' after Func parameters"))
            return nullptr;

        if(!expectClosingAngle())
            return nullptr;
    }
    else if(m_cursor.check(TokenType::Less)){
        if(!parseTypeArgList(type->templateArgs))
            return nullptr;
        while(m_pendingRightAngles == 0u && m_cursor.check(TokenType::ColonColon) && m_cursor.peekNextToken().type == TokenType::Identifier){
            m_cursor.advance();
            const MStringView memberName = m_cursor.current().text;
            m_cursor.advance();
            type->nestedMemberName = type->nestedMemberName.empty()
                ? memberName
                : JoinScopedCppName(m_cursor.arena(), type->nestedMemberName, memberName);
        }
    }

    if(m_pendingRightAngles == 0u){
        const b8 canBeTemplateConstInfix = allowTemplateConstOp
            && type->refMode == ParamPassingMode::None
            && !type->isFuncType
            && type->templateArgs.empty()
            && (m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand));
        b8 suppressPointerOrRefError = false;
        if(canBeTemplateConstInfix){
            const TokenType::Enum afterOp = m_cursor.peekNextToken().type;
            if(afterOp != TokenType::Comma
                && afterOp != TokenType::Greater
                && afterOp != TokenType::GreaterGreater
                && afterOp != TokenType::EndOfFile
                && afterOp != TokenType::Star
                && afterOp != TokenType::Ampersand
            ){
                suppressPointerOrRefError = true;
            }
        }
        if(!suppressPointerOrRefError){
            if(m_cursor.check(TokenType::Star)){
                m_cursor.error("raw pointer types ('*') are prohibited in adhd");
                return nullptr;
            }
            if(m_cursor.check(TokenType::Ampersand)){
                m_cursor.error("C++ reference syntax ('&') is prohibited in adhd; use 'const' or 'mut'");
                return nullptr;
            }
        }
        if(m_cursor.check(TokenType::LeftBracket)){
            m_cursor.error(s_ProhibitedCStyleArrayError);
            return nullptr;
        }
    }

    return type;
}

b8 TypeParser::parseTemplateParamList(MVector<TemplateParamDecl>& outParams){
    if(!m_cursor.match(TokenType::Less))
        return true;

    if(m_cursor.check(TokenType::Greater)){
        m_cursor.error("template parameter list cannot be empty");
        return false;
    }

    for(;;){
        TemplateParamDecl param(m_cursor.arena());
        param.span = SourceSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};

        if(m_cursor.matchIdentifier(KeywordSemantics::s_Const)){
            param.constValueType = parseType(false, false);
            if(!param.constValueType)
                return false;
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected compile-time constant parameter name");
                return false;
            }
            param.name = m_cursor.current().text;
            m_cursor.advance();
        }
        else{
            if(m_cursor.check(TokenType::Identifier)){
                const MStringView prohibitedErr = KeywordSemantics::FindProhibitedTemplateParamKeywordError(m_cursor.current().text);
                if(!prohibitedErr.empty()){
                    m_cursor.error(prohibitedErr);
                    return false;
                }
            }
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected template type parameter name");
                return false;
            }
            param.name = m_cursor.current().text;
            m_cursor.advance();

            if(m_cursor.match(TokenType::Colon)){
                for(;;){
                    if(!m_cursor.check(TokenType::Identifier)){
                        m_cursor.errorExpected("expected interface bound name after ':'");
                        return false;
                    }
                    TypeRef* boundType = parseType(false, false);
                    if(!boundType)
                        return false;
                    param.interfaceBounds.push_back(boundType);
                    if(!m_cursor.match(TokenType::Plus))
                        break;
                }
            }
        }

        outParams.push_back(Move(param));

        if(m_cursor.check(TokenType::Greater) || m_cursor.check(TokenType::GreaterGreater) || m_pendingRightAngles > 0u)
            break;
        if(!m_cursor.expect(TokenType::Comma, "expected ',' or '>' in template parameter list"))
            return false;
    }

    return expectClosingAngle();
}

b8 TypeParser::parseTypeArgList(MVector<TypeArg>& outArgs){
    if(!m_cursor.expect(TokenType::Less, "expected '<' before template arguments"))
        return false;

    ExprParser exprParser(m_cursor, *this);
    for(;;){
        TypeArg arg;
        if(__hidden_adhd_type_parser::IsTemplateConstantExprStartToken(m_cursor.current())){
            arg.constantExpr = exprParser.parseTemplateConstantArg();
            if(!arg.constantExpr)
                return false;
        }
        else{
            const ParserCursor::Checkpoint argCp = m_cursor.save();
            arg.type = parseType(true, false, true);
            if(!arg.type)
                return false;
            if(m_pendingRightAngles == 0u && arg.type->refMode == ParamPassingMode::None && !arg.type->isFuncType && arg.type->templateArgs.empty()){
                const TokenType::Enum curType = m_cursor.current().type;
                if(curType == TokenType::ColonColon || curType == TokenType::Dot || (curType != TokenType::Greater && curType != TokenType::GreaterGreater && OperatorSemantics::BinaryOperatorPrecedence(curType) > 0u)){
                    if(arg.type->name.find(ContractSemantics::s_CppScopeSeparator) != MStringView::npos){
                        m_cursor.restore(argCp);
                        m_pendingRightAngles = 0u;
                        arg.constantExpr = exprParser.parseTemplateConstantArg();
                    }
                    else{
                        Expr* head = MakeIdentifierExpr(m_cursor.arena(), arg.type->name, arg.type->span);
                        arg.constantExpr = exprParser.parseTemplateConstantArgTail(head);
                    }
                    if(!arg.constantExpr)
                        return false;
                    arg.type = nullptr;
                }
            }
        }

        outArgs.push_back(arg);

        if(m_cursor.check(TokenType::Greater) || m_cursor.check(TokenType::GreaterGreater) || m_pendingRightAngles > 0u)
            break;
        if(!m_cursor.expect(TokenType::Comma, "expected ',' or '>' in template arguments"))
            return false;
    }

    return expectClosingAngle();
}

b8 TypeParser::parseParamList(MVector<ParamDecl>& outParams, usize* outMinArgCount, b8* outHasDefaultArgs, b8* outIsVariadic, const b8 allowAuto, const b8 isExtern){
    if(!m_cursor.expect(TokenType::LeftParen, "expected '(' for parameter list"))
        return false;

    usize minArgCount = 0u;
    b8 hasDefaultArgs = false;
    b8 isVariadic = false;

    if(!m_cursor.check(TokenType::RightParen)){
        for(;;){
            if(isExtern && m_cursor.check(TokenType::Dot)){
                usize dotCount = 0u;
                while(m_cursor.match(TokenType::Dot))
                    ++dotCount;
                if(dotCount != 3u){
                    m_cursor.error("expected '...' for variadic 'extern' parameter list");
                    return false;
                }
                if(!m_cursor.check(TokenType::RightParen)){
                    m_cursor.errorExpected("expected ')' after variadic 'extern' parameter pack");
                    return false;
                }
                isVariadic = true;
                break;
            }

            ParamDecl param;
            param.span = SourceSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};

            MVector<ParsedAttribute> paramAttrs(m_cursor.arena());
            if(!AttributeParser::ParseOptionalList(m_cursor, paramAttrs))
                return false;
            for(const ParsedAttribute& attr : paramAttrs){
                if(isExtern){
                    m_cursor.error(attr.line, attr.column, "shader parameter attributes are not permitted on 'extern' parameters");
                    return false;
                }
                if(attr.name == "payload"){
                    m_cursor.error(attr.line, attr.column, "'payload' attribute is prohibited in adhd; mesh shader payload parameters are decided automatically by the adhd compiler");
                    return false;
                }
                if(attr.name == KeywordSemantics::s_GloballyCoherent){
                    if(!attr.arguments.empty()){
                        m_cursor.error(attr.line, attr.column, "'[globallycoherent]' does not accept arguments");
                        return false;
                    }
                    param.isGloballyCoherent = true;
                    continue;
                }
                if(attr.name == KeywordSemantics::s_ShaderRecord){
                    if(isExtern || param.isShaderRecord || !attr.arguments.empty()){
                        m_cursor.error(attr.line, attr.column, "'[shader_record]' takes no arguments and may appear once on an RT stage parameter");
                        return false;
                    }
                    param.isShaderRecord = true;
                    continue;
                }
                if(KeywordSemantics::IsProhibitedGeometryInputPrimitiveAttr(attr.name)){
                    m_cursor.error(attr.line, attr.column, "'[point]'/'[line]'/'[triangle]'/'[lineadj]'/'[triangleadj]' attributes are prohibited in adhd; geometry input primitive is decided automatically from the input 'Array<T, N>' count");
                    return false;
                }
                const char* ioErr = nullptr;
                if(!TryParseShaderIoAttribute(attr, true, param.shaderSemantic, param.shaderInterpolationMask, ioErr)){
                    m_cursor.error(attr.line, attr.column, ioErr ? ioErr : "unsupported attribute on parameter; expected 'semantic(\"...\")' or interpolation qualifier");
                    return false;
                }
            }

            if(m_cursor.checkIdentifier(KeywordSemantics::s_RetiredIn)){
                m_cursor.error(KeywordSemantics::s_RetiredInError);
                return false;
            }
            param.mode = MatchParamPassingMode(m_cursor);
            if(param.mode == ParamPassingMode::None){
                if(isExtern)
                    param.mode = ParamPassingMode::Const;
                else{
                    m_cursor.error("every parameter in adhd must explicitly specify 'const', 'mut', or 'out'");
                    return false;
                }
            }

            if(m_cursor.matchIdentifier(KeywordSemantics::s_ForwardParam)){
                if(param.mode != ParamPassingMode::Mut || allowAuto || isExtern){
                    m_cursor.error("'forward' requires a mutable generic function parameter");
                    return false;
                }
                param.forwardsArgument = true;
            }
            else if(m_cursor.matchIdentifier(KeywordSemantics::s_CopyParam)){
                if(param.mode != ParamPassingMode::Mut || allowAuto || isExtern){
                    m_cursor.error("'copy' requires a mutable generic function parameter");
                    return false;
                }
                param.copiesArgument = true;
            }
            if(m_cursor.matchIdentifier(KeywordSemantics::s_Borrow)){
                if(param.mode != ParamPassingMode::Const || (allowAuto && !isExtern)){
                    m_cursor.error("'borrow' requires a 'const' parameter on a callable declaration");
                    return false;
                }
                param.retainsBorrow = true;
            }
            param.type = parseType(false, allowAuto);
            if(!param.type)
                return false;

            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected parameter name");
                return false;
            }
            param.name = m_cursor.current().text;
            m_cursor.advance();

            if(m_cursor.check(TokenType::LeftBracket)){
                m_cursor.error(s_ProhibitedCStyleArrayError);
                return false;
            }
            if(m_cursor.match(TokenType::Equal)){
                if(!isExtern){
                    m_cursor.error("default parameter arguments are prohibited in adhd");
                    return false;
                }
                hasDefaultArgs = true;
                u32 parenDepth = 0u;
                u32 bracketDepth = 0u;
                u32 braceDepth = 0u;
                b8 consumedAny = false;
                while(!m_cursor.check(TokenType::EndOfFile)){
                    if(parenDepth == 0u && bracketDepth == 0u && braceDepth == 0u
                        && (m_cursor.check(TokenType::Comma) || m_cursor.check(TokenType::RightParen)))
                        break;
                    if(m_cursor.check(TokenType::LeftParen))
                        ++parenDepth;
                    else if(m_cursor.check(TokenType::RightParen) && parenDepth > 0u)
                        --parenDepth;
                    else if(m_cursor.check(TokenType::LeftBracket))
                        ++bracketDepth;
                    else if(m_cursor.check(TokenType::RightBracket) && bracketDepth > 0u)
                        --bracketDepth;
                    else if(m_cursor.check(TokenType::LeftBrace))
                        ++braceDepth;
                    else if(m_cursor.check(TokenType::RightBrace) && braceDepth > 0u)
                        --braceDepth;
                    m_cursor.advance();
                    consumedAny = true;
                }
                if(!consumedAny || parenDepth != 0u || bracketDepth != 0u || braceDepth != 0u){
                    m_cursor.errorExpected("expected default argument expression after '='");
                    return false;
                }
            }
            else{
                if(hasDefaultArgs){
                    m_cursor.error("non-default parameter cannot follow a parameter with a default argument");
                    return false;
                }
                ++minArgCount;
            }

            outParams.push_back(param);

            if(m_cursor.check(TokenType::RightParen))
                break;
            if(!m_cursor.expect(TokenType::Comma, "expected ',' or ')' in parameter list"))
                return false;
        }
    }

    if(outMinArgCount)
        *outMinArgCount = minArgCount;
    if(outHasDefaultArgs)
        *outHasDefaultArgs = hasDefaultArgs;
    if(outIsVariadic)
        *outIsVariadic = isVariadic;

    return m_cursor.expect(TokenType::RightParen, "expected ')' after parameter list");
}

b8 TypeParser::expectClosingAngle(){
    if(m_pendingRightAngles > 0u){
        --m_pendingRightAngles;
        return true;
    }
    if(m_cursor.match(TokenType::Greater))
        return true;
    if(m_cursor.match(TokenType::GreaterGreater)){
        m_pendingRightAngles = 1u;
        return true;
    }
    m_cursor.errorExpected("expected '>'");
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

