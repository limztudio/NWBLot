// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "expr_parser.h"

#include "stmt_parser.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_expr_parser{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] Expr* MakeBinaryExpr(const Token& opTok, MetaArena& arena, Expr* lhs, Expr* rhs){
    Expr* node = AllocateAstNode<Expr>(arena);
    node->kind = ExprKind::Binary;
    node->op = opTok.type;
    node->text = opTok.text;
    node->lhs = lhs;
    node->rhs = rhs;
    node->span = SourceSpan{opTok.line, opTok.column, opTok.fileIndex};
    return node;
}

[[nodiscard]] Expr* MakeUnaryExpr(const Token& opTok, const b8 isPostfix, MetaArena& arena, Expr* operand){
    Expr* node = AllocateAstNode<Expr>(arena);
    node->kind = ExprKind::Unary;
    node->op = opTok.type;
    node->text = opTok.text;
    node->lhs = operand;
    node->isPostfix = isPostfix;
    node->span = SourceSpan{opTok.line, opTok.column, opTok.fileIndex};
    return node;
}

[[nodiscard]] Expr* MakeTokenExpr(MetaArena& arena, const ExprKind::Enum kind, const Token& tok, const SourceSpan span){
    Expr* node = AllocateAstNode<Expr>(arena);
    node->kind = kind;
    node->text = tok.text;
    node->span = span;
    return node;
}

[[nodiscard]] constexpr b8 IsUnambiguousCastOperandStartToken(const TokenType::Enum type)noexcept{
    if(type == TokenType::Identifier || type == TokenType::LeftParen)
        return true;
    ExprKind::Enum litKind = ExprKind::IntegerLiteral;
    if(TryMapLiteralTokenToExprKind(type, litKind))
        return true;
    return OperatorSemantics::IsPrefixUnaryOperatorToken(type) && !OperatorSemantics::IsIncrementOrDecrementOperatorToken(type) && OperatorSemantics::BinaryOperatorPrecedence(type) == 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Expr* ExprParser::parseAttributeArgExpr(const ParsedAttributeArg& arg){
    if(arg.kind == TokenType::StringLiteral)
        return nullptr;
    if(arg.hasStartCheckpoint){
        const ParserCursor::Checkpoint saved = m_cursor.save();
        ParserCursor::Checkpoint parseCp = arg.startCheckpoint;
        parseCp.errorCount = saved.errorCount;
        m_cursor.restore(parseCp);
        Expr* parsed = nullptr;
        {
            ParserCursor::SuppressErrorsScope suppressErrors(m_cursor);
            parsed = parseExpression();
        }
        const TokenType::Enum afterType = m_cursor.current().type;
        const b8 ok = parsed != nullptr
            && (afterType == TokenType::Comma || afterType == TokenType::RightParen || afterType == TokenType::RightBracket || afterType == TokenType::EndOfFile);
        m_cursor.restore(saved);
        return ok ? parsed : nullptr;
    }
    if(arg.text.empty())
        return nullptr;
    Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
    node->span = SourceSpan{arg.line, arg.column, arg.fileIndex};
    if(arg.kind == TokenType::IntegerLiteral)
        node->kind = ExprKind::IntegerLiteral;
    else if(arg.kind == TokenType::FloatLiteral)
        node->kind = ExprKind::FloatLiteral;
    else if(arg.kind == TokenType::DoubleLiteral)
        node->kind = ExprKind::DoubleLiteral;
    else if(arg.kind == TokenType::Identifier)
        node->kind = KeywordSemantics::IsBoolLiteralText(arg.text) ? ExprKind::BoolLiteral : ExprKind::Identifier;
    else
        return nullptr;
    node->text = arg.text;
    return node;
}

Expr* ExprParser::parseTemplateConstantArgTail(Expr* left){
    if(!left)
        return nullptr;
    for(;;){
        if(m_cursor.check(TokenType::ColonColon)){
            if(left->kind == ExprKind::Identifier)
                left = parseScopeAccessChain(nullptr, {}, left->text, left->span);
            else
                left = parseScopeAccessChain(left, {}, {}, left->span);
            if(!left)
                return nullptr;
            continue;
        }
        if(m_cursor.match(TokenType::Dot)){
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected member name after '.'");
                return nullptr;
            }
            const Token memberTok = m_cursor.current();
            m_cursor.advance();
            if(m_cursor.check(TokenType::ColonColon)){
                left = parseScopeAccessChain(left, {}, memberTok.text, SourceSpan{memberTok.line, memberTok.column, memberTok.fileIndex});
                if(!left)
                    return nullptr;
                continue;
            }
            Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
            node->kind = ExprKind::MemberAccess;
            node->lhs = left;
            node->text = memberTok.text;
            node->span = SourceSpan{memberTok.line, memberTok.column, memberTok.fileIndex};
            left = node;
            continue;
        }
        break;
    }
    return parseBinaryTailFromPrecedence(left, 1u, true);
}

b8 ExprParser::parseArgumentList(MVector<Expr*>& outArgs, const usize gpuTargetArgIdx){
    if(!m_cursor.expect(TokenType::LeftParen, "expected '(' before argument list"))
        return false;

    if(!m_cursor.check(TokenType::RightParen)){
        usize argIndex = 0u;
        for(;;){
            if(m_cursor.check(TokenType::Identifier)){
                if(m_cursor.checkIdentifier(KeywordSemantics::s_RetiredIn)){
                    m_cursor.error(KeywordSemantics::s_RetiredInError);
                    return false;
                }
                const ParamPassingMode::Enum argMode = KeywordSemantics::ParseParamPassingModeKeyword(m_cursor.current().text);
                if(argMode == ParamPassingMode::Const || argMode == ParamPassingMode::Mut || (argMode == ParamPassingMode::Out && m_cursor.peekNextToken().type == TokenType::Identifier)){
                    m_cursor.error("do not write 'const', 'mut', or 'out' at call sites in adhd");
                    return false;
                }
            }
            Expr* arg = nullptr;
            if(argIndex == gpuTargetArgIdx
                && (m_cursor.check(TokenType::Identifier)
                    || (m_cursor.check(TokenType::ColonColon) && m_cursor.peekNextToken().type == TokenType::Identifier))){
                const ParserCursor::Checkpoint cp = m_cursor.save();
                const b8 hasLeadingScope = m_cursor.match(TokenType::ColonColon);
                const Token firstTok = m_cursor.current();
                const SourceSpan targetSpan{firstTok.line, firstTok.column, firstTok.fileIndex};
                MVector<MStringView> segs(m_cursor.arena());
                segs.push_back(firstTok.text);
                m_cursor.advance();
                while(m_cursor.check(TokenType::ColonColon) && m_cursor.peekNextToken().type == TokenType::Identifier){
                    m_cursor.advance();
                    segs.push_back(m_cursor.current().text);
                    m_cursor.advance();
                }
                MVector<TypeArg> targetTargs(m_cursor.arena());
                b8 parsedTargetTemplateArgs = false;
                if(m_cursor.check(TokenType::Less)){
                    const ParserCursor::SuppressErrorsScope suppressErrors(m_cursor);
                    parsedTargetTemplateArgs =
                        m_typeParser.parseTypeArgList(targetTargs)
                        && !m_typeParser.hasPendingRightAngles()
                        && (m_cursor.check(TokenType::Comma) || m_cursor.check(TokenType::RightParen));
                }
                if((parsedTargetTemplateArgs || hasLeadingScope || segs.size() > 1u)
                    && (m_cursor.check(TokenType::Comma) || m_cursor.check(TokenType::RightParen))){
                    if(!hasLeadingScope && segs.size() == 1u){
                        arg = __hidden_adhd_expr_parser::MakeTokenExpr(m_cursor.arena(), ExprKind::Identifier, firstTok, targetSpan);
                    }
                    else{
                        Expr* scopeNode = AllocateAstNode<Expr>(m_cursor.arena());
                        scopeNode->kind = ExprKind::ScopeAccess;
                        scopeNode->hasLeadingScope = hasLeadingScope;
                        scopeNode->span = targetSpan;
                        for(const MStringView seg : segs)
                            scopeNode->scopeChain.push_back(seg);
                        arg = scopeNode;
                    }
                    if(parsedTargetTemplateArgs)
                        arg->callTemplateArgs = Move(targetTargs);
                }
                else{
                    m_cursor.restore(cp);
                    m_typeParser.resetPendingRightAngles();
                }
            }
            if(!arg){
                arg = parseExpression();
                if(!arg)
                    return false;
            }
            outArgs.push_back(arg);
            ++argIndex;

            if(m_cursor.check(TokenType::RightParen))
                break;
            if(!m_cursor.expect(TokenType::Comma, "expected ',' or ')' in argument list"))
                return false;
        }
    }

    return m_cursor.expect(TokenType::RightParen, "expected ')' after argument list");
}

Expr* ExprParser::parseAssignment(){
    Expr* lhs = parseBinaryFromPrecedence();
    if(!lhs)
        return nullptr;

    if(m_cursor.check(TokenType::Question)){
        m_cursor.error("ternary operator '? :' is prohibited in adhd; use 'if' / 'else' statements instead");
        return nullptr;
    }

    if(m_cursor.check(TokenType::Identifier)){
        const MStringView postfixErr = KeywordSemantics::FindProhibitedPostfixKeywordError(m_cursor.current().text);
        if(!postfixErr.empty()){
            m_cursor.error(postfixErr);
            return nullptr;
        }
    }

    if(OperatorSemantics::IsCompoundOrSimpleAssignment(m_cursor.current().type)){
        const Token opTok = m_cursor.current();
        m_cursor.advance();
        Expr* rhs = parseAssignment();
        if(!rhs)
            return nullptr;

        return __hidden_adhd_expr_parser::MakeBinaryExpr(opTok, m_cursor.arena(), lhs, rhs);
    }

    return lhs;
}

Expr* ExprParser::parseBinaryFromPrecedence(const u8 minPrecedence, const b8 stopAtGreater){
    Expr* left = parseUnary();
    return parseBinaryTailFromPrecedence(left, minPrecedence, stopAtGreater);
}

Expr* ExprParser::parseBinaryTailFromPrecedence(Expr* left, const u8 minPrecedence, const b8 stopAtGreater){
    while(left){
        const TokenType::Enum curType = m_cursor.current().type;
        if(stopAtGreater && (curType == TokenType::Greater || curType == TokenType::GreaterGreater))
            break;
        const u8 prec = OperatorSemantics::BinaryOperatorPrecedence(curType);
        if(prec == 0u || prec < minPrecedence)
            break;
        const Token opTok = m_cursor.current();
        m_cursor.advance();
        Expr* right = parseBinaryFromPrecedence(static_cast<u8>(prec + 1u), stopAtGreater);
        if(!right)
            return nullptr;
        left = __hidden_adhd_expr_parser::MakeBinaryExpr(opTok, m_cursor.arena(), left, right);
    }
    return left;
}

Expr* ExprParser::parseUnary(){
    const MStringView prohibitedUnaryErr = OperatorSemantics::FindProhibitedUnaryOperatorError(m_cursor.current().type);
    if(!prohibitedUnaryErr.empty()){
        m_cursor.error(prohibitedUnaryErr);
        return nullptr;
    }

    if(OperatorSemantics::IsPrefixUnaryOperatorToken(m_cursor.current().type)){
        const Token opTok = m_cursor.current();
        m_cursor.advance();
        Expr* operand = parseUnary();
        if(!operand)
            return nullptr;
        return __hidden_adhd_expr_parser::MakeUnaryExpr(opTok, false, m_cursor.arena(), operand);
    }

    return parsePostfix();
}

Expr* ExprParser::parsePostfix(){
    Expr* expr = parsePrimary();
    if(!expr)
        return nullptr;

    for(;;){
        if(m_cursor.check(TokenType::Arrow)){
            m_cursor.error("'->' pointer access is prohibited in adhd; use '.'");
            return nullptr;
        }

        if(m_cursor.match(TokenType::Dot)){
            if(expr->kind == ExprKind::ThisMember && expr->text.empty()){
                m_cursor.error("use 'this.member' directly instead of parenthesized '(this).member'");
                return nullptr;
            }
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected member or swizzle name after '.'");
                return nullptr;
            }
            const Token memberTok = m_cursor.current();
            m_cursor.advance();
            if(m_cursor.check(TokenType::ColonColon)){
                expr = parseScopeAccessChain(expr, {}, memberTok.text, SourceSpan{memberTok.line, memberTok.column, memberTok.fileIndex});
                if(!expr)
                    return nullptr;
                continue;
            }
            Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
            node->kind = ExprKind::MemberAccess;
            node->lhs = expr;
            node->text = memberTok.text;
            node->span = SourceSpan{memberTok.line, memberTok.column, memberTok.fileIndex};
            expr = node;
            continue;
        }

        if(m_cursor.match(TokenType::LeftBracket)){
            Expr* indexExpr = parseExpression();
            if(!indexExpr)
                return nullptr;
            if(!m_cursor.expect(TokenType::RightBracket, "expected ']' after index expression"))
                return nullptr;
            Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
            node->kind = ExprKind::Index;
            node->lhs = expr;
            node->rhs = indexExpr;
            node->span = expr->span;
            expr = node;
            continue;
        }

        const auto tryParseCallNode = [&](MVector<TypeArg>&& callTargs) -> b8{
            Expr* callNode = AllocateAstNode<Expr>(m_cursor.arena());
            callNode->kind = ExprKind::Call;
            callNode->lhs = expr;
            callNode->callTemplateArgs = Move(callTargs);
            callNode->span = expr->span;
            usize gpuTargetArgIdx = Limit<usize>::s_Max;
            if(expr && expr->kind == ExprKind::Identifier){
                if(const GpuHostIntrinsicInfo* info = FindGpuHostIntrinsic(expr->text))
                    gpuTargetArgIdx = Expr::GetGpuKernelCallKindDesc(info->kind).isTargetArg0 ? 0u : 1u;
            }
            if(!parseArgumentList(callNode->arguments, gpuTargetArgIdx))
                return false;
            expr = callNode;
            return true;
        };

        if(m_cursor.check(TokenType::Less)){
            const ParserCursor::Checkpoint cp = m_cursor.save();
            MVector<TypeArg> targs(m_cursor.arena());
            b8 parsedCallTargs = false;
            b8 parsedScopedCall = false;
            const b8 canHaveScopedTemplateArgs = expr->kind == ExprKind::Identifier
                || (expr->kind == ExprKind::ScopeAccess && !expr->lhs && expr->text.empty() && !expr->scopeChain.empty() && expr->callTemplateArgs.empty());
            {
                const ParserCursor::SuppressErrorsScope suppressErrors(m_cursor);
                if(m_typeParser.parseTypeArgList(targs) && !m_typeParser.hasPendingRightAngles()){
                    if(m_cursor.check(TokenType::LeftParen))
                        parsedCallTargs = true;
                    else if(canHaveScopedTemplateArgs && m_cursor.check(TokenType::ColonColon))
                        parsedScopedCall = true;
                }
            }
            if(parsedCallTargs){
                if(!tryParseCallNode(Move(targs)))
                    return nullptr;
                continue;
            }
            if(parsedScopedCall){
                if(expr->kind == ExprKind::Identifier){
                    Expr* scopeNode = parseScopeAccessChain(nullptr, {}, expr->text, expr->span);
                    if(!scopeNode)
                        return nullptr;
                    scopeNode->callTemplateArgs = Move(targs);
                    expr = scopeNode;
                }
                else{
                    while(m_cursor.match(TokenType::ColonColon)){
                        if(!m_cursor.check(TokenType::Identifier)){
                            m_cursor.errorExpected("expected identifier after '::'");
                            return nullptr;
                        }
                        expr->scopeChain.push_back(m_cursor.current().text);
                        m_cursor.advance();
                    }
                    expr->callTemplateArgs = Move(targs);
                }
                continue;
            }
            m_cursor.restore(cp);
            m_typeParser.resetPendingRightAngles();
        }

        if(m_cursor.check(TokenType::LeftParen)){
            if(!tryParseCallNode(MVector<TypeArg>(m_cursor.arena())))
                return nullptr;
            continue;
        }

        if(OperatorSemantics::IsIncrementOrDecrementOperatorToken(m_cursor.current().type)){
            const Token opTok = m_cursor.current();
            m_cursor.advance();
            expr = __hidden_adhd_expr_parser::MakeUnaryExpr(opTok, true, m_cursor.arena(), expr);
            continue;
        }

        break;
    }

    return expr;
}

Expr* ExprParser::parsePrimary(){
    const Token tok = m_cursor.current();
    const SourceSpan span{tok.line, tok.column, tok.fileIndex};

    ExprKind::Enum literalKind = ExprKind::IntegerLiteral;
    if(TryMapLiteralTokenToExprKind(tok.type, literalKind)){
        m_cursor.advance();
        return __hidden_adhd_expr_parser::MakeTokenExpr(m_cursor.arena(), literalKind, tok, span);
    }

    if(m_cursor.match(TokenType::LeftParen)){
        if(m_cursor.check(TokenType::Identifier)){
            const MStringView prohibitedTypeErr = KeywordSemantics::FindProhibitedTypeKeywordError(m_cursor.current().text);
            if(!prohibitedTypeErr.empty()){
                m_cursor.error(prohibitedTypeErr);
                return nullptr;
            }
            const TokenType::Enum nextType = m_cursor.peekNextToken().type;
            const b8 canBeCastType = nextType == TokenType::RightParen
                || nextType == TokenType::Less
                || nextType == TokenType::ColonColon
                || nextType == TokenType::Star
                || nextType == TokenType::Ampersand
                || nextType == TokenType::Identifier
                || (nextType == TokenType::LeftParen && BuiltinTypeSemantics::IsFuncTypeName(m_cursor.current().text));
            if(canBeCastType){
                const ParserCursor::Checkpoint cp = m_cursor.save();
                TypeRef* maybeType = m_typeParser.parseType(false, false);
                if(!maybeType && (m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand))){
                    while(m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand))
                        m_cursor.advance();
                    if(m_cursor.match(TokenType::RightParen)){
                        const b8 nextIsCastOperand = __hidden_adhd_expr_parser::IsUnambiguousCastOperandStartToken(m_cursor.current().type)
                            || m_cursor.check(TokenType::Plus)
                            || m_cursor.check(TokenType::Minus);
                        if(nextIsCastOperand)
                            return nullptr;
                    }
                }
                if(maybeType && !m_typeParser.hasPendingRightAngles() && m_cursor.match(TokenType::RightParen)){
                    const b8 isKnownType = maybeType->refMode != ParamPassingMode::None || maybeType->isFuncType || !maybeType->templateArgs.empty() || BuiltinTypeSemantics::IsBuiltinTypeName(maybeType->name);
                    const b8 looksLikeType = isKnownType || (!maybeType->name.empty() && IsAsciiUpper(maybeType->name[0]));
                    const b8 nextIsUnambiguousCastOperand = __hidden_adhd_expr_parser::IsUnambiguousCastOperandStartToken(m_cursor.current().type);
                    const b8 nextIsPlusOrMinus = m_cursor.check(TokenType::Plus) || m_cursor.check(TokenType::Minus);
                    if((looksLikeType && nextIsUnambiguousCastOperand) || (isKnownType && nextIsPlusOrMinus)){
                        m_cursor.error("C-style '(T)x' cast is prohibited in adhd; use 'cast<T>(x)' or 'bit_cast<T>(x)'");
                        return nullptr;
                    }
                }
                m_cursor.restore(cp);
                m_typeParser.resetPendingRightAngles();
            }
        }
        Expr* inner = parseExpression();
        if(!inner)
            return nullptr;
        if(!m_cursor.expect(TokenType::RightParen, "expected ')' after expression"))
            return nullptr;
        return inner;
    }

    if(tok.type == TokenType::Identifier){
        const MStringView prohibitedErr = KeywordSemantics::FindProhibitedExprKeywordError(tok.text);
        if(!prohibitedErr.empty()){
            m_cursor.error(prohibitedErr);
            return nullptr;
        }

        if(KeywordSemantics::IsBoolLiteralText(tok.text)){
            m_cursor.advance();
            return __hidden_adhd_expr_parser::MakeTokenExpr(m_cursor.arena(), ExprKind::BoolLiteral, tok, span);
        }

        if(KeywordSemantics::IsThisKeyword(tok.text)){
            m_cursor.advance();
            if(!m_cursor.match(TokenType::Dot)){
                Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
                node->kind = ExprKind::ThisMember;
                node->span = span;
                return node;
            }
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected member name after 'this.'");
                return nullptr;
            }
            const Token memberTok = m_cursor.current();
            m_cursor.advance();
            if(m_cursor.check(TokenType::ColonColon))
                return parseScopeAccessChain(nullptr, KeywordSemantics::s_This, memberTok.text, span);
            Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
            node->kind = ExprKind::ThisMember;
            node->text = memberTok.text;
            node->span = span;
            return node;
        }

        for(usize index = 0u; index < s_LayoutQueries.size(); ++index){
            if(tok.text != s_LayoutQueries[index].keyword)
                continue;
            m_cursor.advance();
            Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
            node->kind = ExprKind::LayoutQuery;
            node->span = span;
            node->layoutQuery = static_cast<LayoutQueryKind::Enum>(index);
            if(node->layoutQuery == LayoutQueryKind::CppConstructible){
                if(!m_typeParser.parseTypeArgList(node->callTemplateArgs))
                    return nullptr;
                if(node->callTemplateArgs.empty() || !node->callTemplateArgs.front().type){
                    m_cursor.error("is_cpp_constructible requires an owner type");
                    return nullptr;
                }
                for(const TypeArg& arg : node->callTemplateArgs){
                    if(!arg.type){
                        m_cursor.error("is_cpp_constructible requires type arguments");
                        return nullptr;
                    }
                }
                if(!m_cursor.expect(TokenType::LeftParen, "expected '(' after constructibility query types")
                    || !m_cursor.expect(TokenType::RightParen, "expected ')' after constructibility query"))
                    return nullptr;
                return node;
            }
            if(node->layoutQuery == LayoutQueryKind::NothrowCall){
                if(m_cursor.check(TokenType::Less) && !m_typeParser.parseTypeArgList(node->callTemplateArgs))
                    return nullptr;
                for(const TypeArg& arg : node->callTemplateArgs){
                    if(!arg.type){
                        m_cursor.error("is_nothrow_call requires argument types");
                        return nullptr;
                    }
                }
                if(!m_cursor.expect(TokenType::LeftParen, "expected '(' before function in is_nothrow_call"))
                    return nullptr;
                if(!m_cursor.check(TokenType::Identifier)){
                    m_cursor.error("is_nothrow_call requires a free function name");
                    return nullptr;
                }
                node->text = m_cursor.current().text;
                m_cursor.advance();
                if(!m_cursor.expect(TokenType::RightParen, "expected ')' after function name"))
                    return nullptr;
                return node;
            }
            if(!m_cursor.expect(TokenType::Less, "expected '<type>' after layout query"))
                return nullptr;
            node->targetType = m_typeParser.parseType(false, false);
            if(!node->targetType || !m_typeParser.expectClosingAngle() || !m_cursor.expect(TokenType::LeftParen, "expected '(' after layout query type"))
                return nullptr;
            if(node->layoutQuery == LayoutQueryKind::Offset){
                if(!m_cursor.check(TokenType::Identifier)){
                    m_cursor.error("offset_of requires a field name");
                    return nullptr;
                }
                node->text = m_cursor.current().text;
                m_cursor.advance();
            }
            if(!m_cursor.expect(TokenType::RightParen, "expected ')' after layout query"))
                return nullptr;
            return node;
        }
        ExprKind::Enum castKind = ExprKind::Cast;
        if(TryParseCastKeyword(tok.text, castKind)){
            m_cursor.advance();
            if(!m_cursor.expect(TokenType::Less, "expected '<' after cast keyword"))
                return nullptr;
            TypeRef* targetType = m_typeParser.parseType(false, false);
            if(!targetType)
                return nullptr;
            if(!m_typeParser.expectClosingAngle())
                return nullptr;
            if(!m_cursor.expect(TokenType::LeftParen, "expected '(' after cast<T>"))
                return nullptr;
            Expr* inner = parseExpression();
            if(!inner)
                return nullptr;
            if(!m_cursor.expect(TokenType::RightParen, "expected ')' after cast expression"))
                return nullptr;

            Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
            node->kind = castKind;
            node->targetType = targetType;
            node->lhs = inner;
            node->span = span;
            return node;
        }

        if(tok.text == KeywordSemantics::s_Lambda){
            m_cursor.advance();
            return parseLambda(span);
        }

        m_cursor.advance();

        if(m_cursor.check(TokenType::ColonColon))
            return parseScopeAccessChain(nullptr, {}, tok.text, span);

        return __hidden_adhd_expr_parser::MakeTokenExpr(m_cursor.arena(), ExprKind::Identifier, tok, span);
    }

    m_cursor.errorExpected("expected expression");
    return nullptr;
}

Expr* ExprParser::parseScopeAccessChain(Expr* lhs, const MStringView text, const MStringView firstSegment, const SourceSpan span){
    Expr* scopeNode = AllocateAstNode<Expr>(m_cursor.arena());
    scopeNode->kind = ExprKind::ScopeAccess;
    scopeNode->lhs = lhs;
    scopeNode->text = text;
    scopeNode->span = span;
    scopeNode->scopeChain.push_back(firstSegment);
    while(m_cursor.match(TokenType::ColonColon)){
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected("expected identifier after '::'");
            return nullptr;
        }
        scopeNode->scopeChain.push_back(m_cursor.current().text);
        m_cursor.advance();
    }
    return scopeNode;
}

Expr* ExprParser::parseLambda(const SourceSpan span){
    Expr* node = AllocateAstNode<Expr>(m_cursor.arena());
    node->kind = ExprKind::Lambda;
    node->span = span;

    if(m_cursor.match(TokenType::LeftBracket)){
        if(!m_cursor.check(TokenType::RightBracket)){
            for(;;){
                LambdaCapture cap;
                cap.span = SourceSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};
                if(m_cursor.checkIdentifier(KeywordSemantics::s_RetiredIn)){
                    m_cursor.error(KeywordSemantics::s_RetiredInError);
                    return nullptr;
                }
                cap.mode = MatchParamPassingMode(m_cursor);
                if(cap.mode == ParamPassingMode::None || cap.mode == ParamPassingMode::Out){
                    m_cursor.error("lambda capture must explicitly specify 'const' or 'mut'");
                    return nullptr;
                }

                if(!m_cursor.check(TokenType::Identifier)){
                    m_cursor.errorExpected("expected captured variable name after 'const'/'mut'");
                    return nullptr;
                }
                cap.name = m_cursor.current().text;
                m_cursor.advance();

                node->lambdaCaptures.push_back(cap);

                if(m_cursor.check(TokenType::RightBracket))
                    break;
                if(!m_cursor.expect(TokenType::Comma, "expected ',' or ']' in lambda capture list"))
                    return nullptr;
            }
        }
        if(!m_cursor.expect(TokenType::RightBracket, "expected ']' after lambda captures"))
            return nullptr;
    }

    if(!m_typeParser.parseParamList(node->lambdaParams, nullptr, nullptr, nullptr, true))
        return nullptr;

    if(!m_cursor.expect(TokenType::Arrow, "expected '-> ReturnType' after lambda parameters"))
        return nullptr;

    node->lambdaReturnType = m_typeParser.parseType(true, false);
    if(!node->lambdaReturnType)
        return nullptr;

    if(!m_stmtParser || !m_stmtParser->parseBlockStatements(node->lambdaBody))
        return nullptr;

    return node;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

