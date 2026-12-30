// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "stmt_parser.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/shader_metadata.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_stmt_parser{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 CaseBranchTerminates(const Stmt* stmt)noexcept{
    if(!stmt)
        return false;
    if(IsTerminalJumpStmtKind(stmt->kind))
        return true;
    if(stmt->kind == StmtKind::Block)
        return !stmt->statements.empty() && CaseBranchTerminates(stmt->statements.back());
    if(stmt->kind == StmtKind::If)
        return !stmt->statements.empty() && !stmt->elseStatements.empty() && CaseBranchTerminates(stmt->statements.back()) && CaseBranchTerminates(stmt->elseStatements.back());
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 StmtParser::parseBlockStatements(MVector<Stmt*>& outStatements){
    if(!m_cursor.expect(TokenType::LeftBrace, "expected '{' to begin statement block"))
        return false;

    while(!m_cursor.check(TokenType::RightBrace) && !m_cursor.check(TokenType::EndOfFile)){
        Stmt* stmt = parseStatement();
        if(!stmt)
            return false;
        outStatements.push_back(stmt);
    }

    return m_cursor.expect(TokenType::RightBrace, "expected '}' to close statement block");
}

Stmt* StmtParser::parseStatement(){
    MVector<ParsedAttribute> attributes(m_cursor.arena());
    if(!AttributeParser::ParseOptionalList(m_cursor, attributes))
        return nullptr;

    const SourceSpan span{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};

    if(m_cursor.check(TokenType::LeftBrace)){
        if(!rejectStatementAttributes(attributes, span, "attributes are not permitted on a plain block statement"))
            return nullptr;
        Stmt* block = AllocateAstNode<Stmt>(m_cursor.arena());
        block->kind = StmtKind::Block;
        block->span = span;
        if(!parseBlockStatements(block->statements))
            return nullptr;
        return block;
    }

    if(m_cursor.check(TokenType::Identifier)){
        const MStringView tokText = m_cursor.current().text;
        const MStringView prohibitedErr = KeywordSemantics::FindProhibitedStmtKeywordError(tokText);
        if(!prohibitedErr.empty()){
            m_cursor.error(prohibitedErr);
            return nullptr;
        }
        if(KeywordSemantics::IsNestedTypeKeyword(tokText)){
            m_cursor.error("local or nested type declarations are prohibited in adhd; declare types at top-level file scope");
            return nullptr;
        }
    }

    struct UnattributedStmtDesc{
        MStringView keyword;
        Stmt* (*parseFn)(StmtParser&, SourceSpan);
        MStringView rejectAttrMessage;
    };
    static constexpr Array<UnattributedStmtDesc, 2> s_UnattributedStmts = {{
        {
            .keyword = "return",
            .parseFn = [](StmtParser& self, const SourceSpan s){ return self.parseReturnStatement(s); },
            .rejectAttrMessage = "attributes are not permitted on 'return' statements",
        },
        {
            .keyword = "const",
            .parseFn = [](StmtParser& self, const SourceSpan s){ return self.parseConstDeclaration(s, false, true); },
            .rejectAttrMessage = "attributes are not permitted on local 'const' declarations",
        },
    }};
    for(const UnattributedStmtDesc& entry : s_UnattributedStmts){
        if(m_cursor.matchIdentifier(entry.keyword)){
            if(!rejectStatementAttributes(attributes, span, entry.rejectAttrMessage))
                return nullptr;
            return entry.parseFn(*this, span);
        }
    }

    struct ControlStmtDesc{
        MStringView keyword;
        Stmt* (StmtParser::*parserMethod)(SourceSpan, Span<const ParsedAttribute>);
    };
    static constexpr Array<ControlStmtDesc, 4> s_ControlStmts = {{
        { .keyword = "if",     .parserMethod = &StmtParser::parseIfStatement      },
        { .keyword = "switch", .parserMethod = &StmtParser::parseSwitchStatement  },
        { .keyword = "while",  .parserMethod = &StmtParser::parseWhileStatement   },
        { .keyword = "do",     .parserMethod = &StmtParser::parseDoWhileStatement },
    }};
    for(const ControlStmtDesc& entry : s_ControlStmts){
        if(m_cursor.matchIdentifier(entry.keyword))
            return (this->*entry.parserMethod)(span, attributes);
    }

    struct ForStmtDesc{
        MStringView keyword;
        b8 isParallel;
    };
    static constexpr Array<ForStmtDesc, 2> s_ForStmts = {{
        { .keyword = "for",          .isParallel = false },
        { .keyword = "parallel_for", .isParallel = true  },
    }};
    for(const ForStmtDesc& entry : s_ForStmts){
        if(m_cursor.matchIdentifier(entry.keyword))
            return parseForOrParallelFor(span, entry.isParallel, attributes);
    }

    struct SimpleStmtDesc{
        MStringView keyword;
        StmtKind::Enum stmtKind;
        MStringView rejectAttrMessage;
        MStringView missingSemiMessage;
    };
    static constexpr Array<SimpleStmtDesc, 3> s_SimpleStmts = {{
        { .keyword = "break",    .stmtKind = StmtKind::Break,    .rejectAttrMessage = "attributes are not permitted on 'break' statements",    .missingSemiMessage = "expected ';' after 'break'"    },
        { .keyword = "continue", .stmtKind = StmtKind::Continue, .rejectAttrMessage = "attributes are not permitted on 'continue' statements", .missingSemiMessage = "expected ';' after 'continue'" },
        { .keyword = "discard",  .stmtKind = StmtKind::Discard,  .rejectAttrMessage = "attributes are not permitted on 'discard' statements",  .missingSemiMessage = "expected ';' after 'discard'"  },
    }};
    for(const SimpleStmtDesc& entry : s_SimpleStmts){
        if(m_cursor.matchIdentifier(entry.keyword))
            return parseSimpleKeywordStatement(entry.stmtKind, span, attributes, entry.rejectAttrMessage, entry.missingSemiMessage);
    }

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Parallel))
        return parseParallelStatement(span, attributes);

    if(m_cursor.matchIdentifier(KeywordSemantics::s_GpuFor))
        return parseGpuFor(span, attributes);

    if(m_cursor.check(TokenType::Identifier)){
        DiagnosticKind::Enum diagKind = DiagnosticKind::Assert;
        if(KeywordSemantics::TryParseDiagnosticKind(m_cursor.current().text, diagKind)){
            m_cursor.advance();
            return parseDiagnosticStatement(span, diagKind, attributes);
        }
    }

    b8 isLocalGroupShared = false;
    if(!attributes.empty()){
        if(attributes.size() == 1u && attributes[0].name == KeywordSemantics::s_GroupShared){
            if(!attributes[0].arguments.empty()){
                m_cursor.error(attributes[0].line, attributes[0].column, "'[groupshared]' does not accept arguments");
                return nullptr;
            }
            isLocalGroupShared = true;
        }
        else{
            m_cursor.error(span.line, span.column, "unexpected attributes before statement");
            return nullptr;
        }
    }

    if(m_cursor.check(TokenType::Identifier)){
        const ParamPassingMode::Enum leadingMode = KeywordSemantics::ParseParamPassingModeKeyword(m_cursor.current().text);
        const b8 startsWithRefKeyword = leadingMode == ParamPassingMode::Mut
            || (leadingMode == ParamPassingMode::Out && m_cursor.peekNextToken().type == TokenType::Identifier);
        const b8 startsWithRefOrProhibitedType = startsWithRefKeyword
            || !KeywordSemantics::FindProhibitedTypeKeywordError(m_cursor.current().text).empty();
        b8 canStartVarDecl = startsWithRefOrProhibitedType;
        if(!canStartVarDecl){
            const TokenType::Enum nextType = m_cursor.peekNextToken().type;
            canStartVarDecl = nextType == TokenType::Identifier
                || nextType == TokenType::Less
                || nextType == TokenType::ColonColon
                || nextType == TokenType::Star
                || nextType == TokenType::Ampersand
                || nextType == TokenType::LeftBracket
                || (nextType == TokenType::LeftParen && BuiltinTypeSemantics::IsFuncTypeName(m_cursor.current().text));
        }
        if(canStartVarDecl){
            const ParserCursor::Checkpoint cp = m_cursor.save();
            TypeRef* maybeType = m_typeParser.parseType(true, true);
            if(maybeType && !m_typeParser.hasPendingRightAngles() && m_cursor.check(TokenType::Identifier) && KeywordSemantics::FindProhibitedPostfixKeywordError(m_cursor.current().text).empty())
                return parseVarDeclWithType(*maybeType, span, false, false, isLocalGroupShared);
            if(startsWithRefOrProhibitedType){
                if(maybeType)
                    m_cursor.errorExpected("expected variable name");
                return nullptr;
            }
            if(!maybeType && m_cursor.failed()){
                if(m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand)){
                    const MStringView firstIdent = cp.current.text;
                    while(m_cursor.check(TokenType::Star) || m_cursor.check(TokenType::Ampersand))
                        m_cursor.advance();
                    if(BuiltinTypeSemantics::IsReservedPrimitiveOrContainerTypeName(firstIdent))
                        return nullptr;
                    if(m_cursor.check(TokenType::Identifier)){
                        m_cursor.advance();
                        if(m_cursor.check(TokenType::Equal) || m_cursor.check(TokenType::Semicolon))
                            return nullptr;
                    }
                }
                else if(m_cursor.check(TokenType::LeftBracket)){
                    const MStringView firstIdent = cp.current.text;
                    if(BuiltinTypeSemantics::IsReservedPrimitiveOrContainerTypeName(firstIdent))
                        return nullptr;
                    u32 bracketDepth = 1u;
                    m_cursor.advance();
                    while(bracketDepth > 0u && !m_cursor.check(TokenType::EndOfFile)){
                        if(m_cursor.check(TokenType::LeftBracket))
                            ++bracketDepth;
                        else if(m_cursor.check(TokenType::RightBracket))
                            --bracketDepth;
                        m_cursor.advance();
                    }
                    if(bracketDepth == 0u && m_cursor.check(TokenType::Identifier))
                        return nullptr;
                }
            }
            m_cursor.restore(cp);
            m_typeParser.resetPendingRightAngles();
        }
    }

    if(isLocalGroupShared){
        m_cursor.error(span.line, span.column, "'[groupshared]' is only permitted on local variable declarations");
        return nullptr;
    }

    Expr* expr = m_exprParser.parseExpression();
    if(!expr)
        return nullptr;
    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after expression"))
        return nullptr;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::ExprStmt;
    stmt->expr = expr;
    stmt->span = span;
    return stmt;
}

Stmt* StmtParser::parseConstDeclaration(const SourceSpan span, const b8 isExtern, const b8 allowBorrow){
    b8 isBorrow = false;
    if(m_cursor.matchIdentifier(KeywordSemantics::s_Borrow)){
        if(!allowBorrow){
            m_cursor.error(span.line, span.column, "'const borrow' is only permitted on local variables and parameters, not file-scope constants");
            return nullptr;
        }
        isBorrow = true;
    }

    TypeRef* varType = m_typeParser.parseType(false, !isExtern);
    if(!varType)
        return nullptr;
    if(isBorrow)
        varType->refMode = ParamPassingMode::Const;

    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected constant name after type");
        return nullptr;
    }
    Stmt* stmt = parseVarDeclWithType(*varType, span, true, isExtern);
    if(stmt){
        if(isBorrow && stmt->isCtorInit){
            m_cursor.error(span.line, span.column, "a 'const borrow' variable must be initialized with '= expr'");
            return nullptr;
        }
        stmt->isExplicitBorrow = isBorrow;
    }
    return stmt;
}

b8 StmtParser::rejectStatementAttributes(const Span<const ParsedAttribute> attributes, const SourceSpan span, const MStringView message){
    if(attributes.empty())
        return true;
    m_cursor.error(span.line, span.column, message);
    return false;
}

Expr* StmtParser::expectParenthesizedExpr(const MStringView missingLeftParenMsg, const MStringView missingRightParenMsg){
    if(!m_cursor.expect(TokenType::LeftParen, missingLeftParenMsg))
        return nullptr;

    Expr* expr = m_exprParser.parseExpression();
    if(!expr)
        return nullptr;

    if(!m_cursor.expect(TokenType::RightParen, missingRightParenMsg))
        return nullptr;

    return expr;
}

Stmt* StmtParser::parseSimpleKeywordStatement(const StmtKind::Enum kind, const SourceSpan span, const Span<const ParsedAttribute> attributes, const MStringView rejectAttrMsg, const MStringView missingSemiMsg){
    if(!rejectStatementAttributes(attributes, span, rejectAttrMsg))
        return nullptr;
    if(!m_cursor.expect(TokenType::Semicolon, missingSemiMsg))
        return nullptr;
    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = kind;
    stmt->span = span;
    return stmt;
}

b8 StmtParser::parseScopedBodyStatements(MVector<Stmt*>& outStatements){
    if(m_cursor.check(TokenType::LeftBrace))
        return parseBlockStatements(outStatements);

    Stmt* bodyStmt = parseStatement();
    if(!bodyStmt)
        return false;
    outStatements.push_back(bodyStmt);
    return true;
}

Stmt* StmtParser::parseIfStatement(const SourceSpan span, const Span<const ParsedAttribute> attributes){
    BranchHintKind::Enum branchHint = BranchHintKind::None;
    if(!applyBranchHintAttributes(attributes, branchHint))
        return nullptr;

    Expr* cond = expectParenthesizedExpr("expected '(' after 'if'", "expected ')' after 'if' condition");
    if(!cond)
        return nullptr;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::If;
    stmt->condition = cond;
    stmt->branchHint = branchHint;
    stmt->span = span;

    if(!parseScopedBodyStatements(stmt->statements))
        return nullptr;

    if(m_cursor.matchIdentifier(KeywordSemantics::s_Else)){
        if(!parseScopedBodyStatements(stmt->elseStatements))
            return nullptr;
    }

    return stmt;
}

Stmt* StmtParser::parseSwitchStatement(const SourceSpan span, const Span<const ParsedAttribute> attributes){
    BranchHintKind::Enum branchHint = BranchHintKind::None;
    if(!applyBranchHintAttributes(attributes, branchHint))
        return nullptr;

    Expr* subject = expectParenthesizedExpr("expected '(' after 'switch'", "expected ')' after 'switch' expression");
    if(!subject)
        return nullptr;

    if(!m_cursor.expect(TokenType::LeftBrace, "expected '{' to start 'switch' body"))
        return nullptr;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::Switch;
    stmt->expr = subject;
    stmt->branchHint = branchHint;
    stmt->span = span;

    b8 hasDefault = false;
    while(!m_cursor.check(TokenType::RightBrace) && !m_cursor.check(TokenType::EndOfFile)){
        SwitchCase switchCase(m_cursor.arena());
        switchCase.span = SourceSpan{m_cursor.current().line, m_cursor.current().column, m_cursor.current().fileIndex};

        if(m_cursor.matchIdentifier(KeywordSemantics::s_Case)){
            switchCase.matchExpr = m_exprParser.parseExpression();
            if(!switchCase.matchExpr)
                return nullptr;
            if(!m_cursor.expect(TokenType::Colon, "expected ':' after 'case' value"))
                return nullptr;
        }
        else if(m_cursor.matchIdentifier(KeywordSemantics::s_Default)){
            if(hasDefault){
                m_cursor.error(switchCase.span.line, switchCase.span.column, "duplicate 'default' label in 'switch' statement");
                return nullptr;
            }
            hasDefault = true;
            switchCase.isDefault = true;
            if(!m_cursor.expect(TokenType::Colon, "expected ':' after 'default'"))
                return nullptr;
        }
        else{
            m_cursor.errorExpected("expected 'case' or 'default' inside 'switch'");
            return nullptr;
        }

        while(!m_cursor.check(TokenType::RightBrace) && !m_cursor.check(TokenType::EndOfFile) && !m_cursor.checkIdentifier(KeywordSemantics::s_Case) && !m_cursor.checkIdentifier(KeywordSemantics::s_Default)){
            Stmt* caseStmt = parseStatement();
            if(!caseStmt)
                return nullptr;
            switchCase.statements.push_back(caseStmt);
        }

        const b8 isStackedEmptyLabel = switchCase.statements.empty() && (m_cursor.checkIdentifier(KeywordSemantics::s_Case) || m_cursor.checkIdentifier(KeywordSemantics::s_Default));
        if(!isStackedEmptyLabel){
            if(switchCase.statements.empty()){
                m_cursor.error(switchCase.span.line, switchCase.span.column, "'switch' case cannot be empty without 'break' or 'return'");
                return nullptr;
            }
            if(!__hidden_adhd_stmt_parser::CaseBranchTerminates(switchCase.statements.back())){
                m_cursor.error(switchCase.span.line, switchCase.span.column, "implicit fallthrough in 'switch' is prohibited in adhd; end each case with 'break;' or 'return'");
                return nullptr;
            }
        }

        stmt->switchCases.push_back(Move(switchCase));
    }

    if(!m_cursor.expect(TokenType::RightBrace, "expected '}' to close 'switch' statement"))
        return nullptr;

    return stmt;
}

Stmt* StmtParser::parseForOrParallelFor(const SourceSpan span, const b8 isParallel, const Span<const ParsedAttribute> attributes){
    ParallelCoreKind::Enum coreKind = ParallelCoreKind::Any;
    ParallelPriorityKind::Enum priorityKind = ParallelPriorityKind::Normal;
    LoopHintKind::Enum loopHint = LoopHintKind::None;
    MStringView unrollCount;
    if(isParallel){
        if(!applySchedulingAttributes(attributes, coreKind, priorityKind))
            return nullptr;
    }
    else if(!applyLoopHintAttributes(attributes, loopHint, unrollCount)){
        return nullptr;
    }

    if(!m_cursor.expect(TokenType::LeftParen, "expected '(' after loop keyword"))
        return nullptr;

    ParamPassingMode::Enum rangeMode = ParamPassingMode::None;
    if(m_cursor.check(TokenType::Identifier)){
        if(m_cursor.checkIdentifier(KeywordSemantics::s_RetiredIn)){
            m_cursor.error(KeywordSemantics::s_RetiredInError);
            return nullptr;
        }
        const ParamPassingMode::Enum candidateMode = KeywordSemantics::ParseParamPassingModeKeyword(m_cursor.current().text);
        if(candidateMode == ParamPassingMode::Out){
            if(m_cursor.peekNextToken().type == TokenType::Identifier){
                m_cursor.error("'out' is not permitted in range-based loops; use 'const' or 'mut'");
                return nullptr;
            }
        }
        else if(candidateMode != ParamPassingMode::None){
            rangeMode = candidateMode;
            m_cursor.advance();
        }
    }

    if(rangeMode != ParamPassingMode::None){
        TypeRef* elemType = m_typeParser.parseType(false, true);
        if(!elemType)
            return nullptr;
        if(!m_cursor.check(TokenType::Identifier)){
            m_cursor.errorExpected("expected loop variable name");
            return nullptr;
        }
        const MStringView varName = m_cursor.current().text;
        m_cursor.advance();

        if(!m_cursor.expect(TokenType::Colon, "expected ':' in range-based loop"))
            return nullptr;

        Expr* rangeExpr = m_exprParser.parseExpression();
        if(!rangeExpr)
            return nullptr;

        if(!m_cursor.expect(TokenType::RightParen, "expected ')' after range expression"))
            return nullptr;

        Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
        stmt->kind = isParallel ? StmtKind::ParallelForRange : StmtKind::ForRange;
        stmt->span = span;
        stmt->rangeMode = rangeMode;
        stmt->varType = elemType;
        stmt->name = varName;
        stmt->expr = rangeExpr;
        stmt->parallelCore = coreKind;
        stmt->parallelPriority = priorityKind;
        stmt->loopHint = loopHint;
        stmt->loopUnrollCount = unrollCount;

        if(!parseScopedBodyStatements(stmt->statements))
            return nullptr;
        return stmt;
    }

    TypeRef* indexType = m_typeParser.parseType(false, true);
    if(!indexType)
        return nullptr;

    if(!m_cursor.check(TokenType::Identifier)){
        m_cursor.errorExpected("expected loop variable name");
        return nullptr;
    }
    const MStringView indexName = m_cursor.current().text;
    m_cursor.advance();

    if(m_cursor.check(TokenType::Colon)){
        m_cursor.error("range-based loop variable must explicitly specify 'const' or 'mut' in adhd");
        return nullptr;
    }

    if(!m_cursor.expect(TokenType::Equal, "expected '=' to initialize index loop variable"))
        return nullptr;

    Expr* initExpr = m_exprParser.parseExpression();
    if(!initExpr)
        return nullptr;

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after loop initializer"))
        return nullptr;

    Expr* condExpr = m_exprParser.parseExpression();
    if(!condExpr)
        return nullptr;

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after loop condition"))
        return nullptr;

    Expr* stepExpr = m_exprParser.parseExpression();
    if(!stepExpr)
        return nullptr;

    if(!m_cursor.expect(TokenType::RightParen, "expected ')' after loop step expression"))
        return nullptr;

    Stmt* initStmt = AllocateAstNode<Stmt>(m_cursor.arena());
    initStmt->kind = StmtKind::VarDecl;
    initStmt->varType = indexType;
    initStmt->name = indexName;
    initStmt->expr = initExpr;
    initStmt->span = span;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = isParallel ? StmtKind::ParallelForIndex : StmtKind::ForIndex;
    stmt->span = span;
    stmt->initStmt = initStmt;
    stmt->condition = condExpr;
    stmt->stepExpr = stepExpr;
    stmt->parallelCore = coreKind;
    stmt->parallelPriority = priorityKind;
    stmt->loopHint = loopHint;
    stmt->loopUnrollCount = unrollCount;

    if(!parseScopedBodyStatements(stmt->statements))
        return nullptr;

    return stmt;
}

Stmt* StmtParser::parseGpuFor(const SourceSpan span, const Span<const ParsedAttribute> attributes){
    Array<MStringView, 3u> gpuNumThreads{ "64", "1", "1" };
    Array<Expr*, 3u> gpuNumThreadExprs{};
    b8 hasGpuNumThreads = false;
    MStringView gpuWaveSizeText;
    Expr* gpuWaveSizeExpr = nullptr;
    b8 gpuHasWaveSize = false;
    b8 hasGpuCpuThreshold = false;
    b8 gpuCpuThresholdParallel = false;
    Expr* gpuCpuThresholdExpr = nullptr;
    Expr* gpuShaderVariantExpr = nullptr;
    ShaderCookAttrs cookAttrs(m_cursor.arena());
    for(const ParsedAttribute& attr : attributes){
        if(attr.name == KeywordSemantics::s_NumThreads){
            if(hasGpuNumThreads){
                m_cursor.error(attr.line, attr.column, "duplicate '[numthreads(...)]' attribute on 'gpu_for'");
                return nullptr;
            }
            const auto dimensions = ShaderMetadataExtractor::ParseNumThreadsAttribute(attr);
            if(!dimensions){
                m_cursor.error(attr.line, attr.column, dimensions.error());
                return nullptr;
            }
            gpuNumThreads = *dimensions;
            for(usize i = 0u; i < 3u && i < attr.arguments.size(); ++i)
                gpuNumThreadExprs[i] = m_exprParser.parseAttributeArgExpr(attr.arguments[i]);
            hasGpuNumThreads = true;
            continue;
        }
        if(attr.name == KeywordSemantics::s_WaveSize){
            if(gpuHasWaveSize){
                m_cursor.error(attr.line, attr.column, "duplicate '[wavesize(...)]' attribute on 'gpu_for'");
                return nullptr;
            }
            if(attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr)
                || (attr.arguments[0].kind != TokenType::IntegerLiteral && attr.arguments[0].kind != TokenType::Identifier)
                || attr.arguments[0].text.empty())
            {
                m_cursor.error(attr.line, attr.column, "'[wavesize(N)]' expects one integer literal or identifier argument");
                return nullptr;
            }
            gpuWaveSizeText = attr.arguments[0].text;
            gpuWaveSizeExpr = m_exprParser.parseAttributeArgExpr(attr.arguments[0]);
            gpuHasWaveSize = true;
            continue;
        }
        if(attr.name == KeywordSemantics::s_CpuThreshold){
            const auto threshold = ShaderMetadataExtractor::ParseCpuThresholdAttribute(attr, hasGpuCpuThreshold, m_exprParser);
            if(!threshold){
                m_cursor.error(attr.line, attr.column, threshold.error());
                return nullptr;
            }
            gpuCpuThresholdExpr = &threshold->expression;
            gpuCpuThresholdParallel = threshold->parallel;
            hasGpuCpuThreshold = true;
            continue;
        }
        if(attr.name == "shader_variant"){
            if(gpuShaderVariantExpr){
                m_cursor.error(attr.line, attr.column, "duplicate '[shader_variant(...)]' attribute on 'gpu_for'");
                return nullptr;
            }
            if(attr.arguments.size() != 1u || AttributeParser::HasNamedArguments(attr)
                || (attr.arguments[0].kind != TokenType::StringLiteral && attr.arguments[0].kind != TokenType::Identifier)
                || attr.arguments[0].text.empty())
            {
                m_cursor.error(attr.line, attr.column, "'[shader_variant(...)]' expects a non-empty string expression");
                return nullptr;
            }
            if(attr.arguments[0].kind == TokenType::StringLiteral){
                gpuShaderVariantExpr = AllocateAstNode<Expr>(m_cursor.arena());
                gpuShaderVariantExpr->kind = ExprKind::StringLiteral;
                gpuShaderVariantExpr->text = attr.arguments[0].text;
                gpuShaderVariantExpr->span = SourceSpan{ attr.line, attr.column, attr.fileIndex };
            }
            else{
                gpuShaderVariantExpr = m_exprParser.parseAttributeArgExpr(attr.arguments[0]);
                if(!gpuShaderVariantExpr){
                    m_cursor.error(attr.line, attr.column, "'[shader_variant(...)]' expects a string expression");
                    return nullptr;
                }
            }
            continue;
        }
        if(attr.name == KeywordSemantics::s_NoParamSpill){
            m_cursor.error(attr.line, attr.column, KeywordSemantics::s_RetiredNoParamSpillError);
            return nullptr;
        }
        const auto cookAttribute = ShaderMetadataExtractor::ParseCookAttribute(attr, m_reservedShaderDefines, m_cursor.arena(), cookAttrs);
        if(!cookAttribute){
            m_cursor.error(attr.line, attr.column, cookAttribute.error());
            return nullptr;
        }
        const b8 matchedCookAttr = *cookAttribute;
        if(matchedCookAttr)
            continue;
        m_cursor.error(attr.line, attr.column, "'gpu_for' only accepts '[numthreads(x, y, z)]', '[wavesize(N)]', '[cpu_threshold(N[, parallel])]', '[shader_define(...)]', and '[shader_variant(...)]'");
        return nullptr;
    }

    MStringView taskName;
    if(m_cursor.check(TokenType::Identifier) && m_cursor.peekNextToken().type == TokenType::LeftParen){
        taskName = m_cursor.current().text;
        m_cursor.advance();
    }

    if(!m_cursor.expect(TokenType::LeftParen, "expected '(' after 'gpu_for'"))
        return nullptr;

    Expr* cmdExpr = m_exprParser.parseExpression();
    if(!cmdExpr)
        return nullptr;

    if(!m_cursor.expect(TokenType::Comma, "expected ',' after command list expression in 'gpu_for'"))
        return nullptr;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::GpuFor;
    stmt->span = span;
    stmt->name = taskName;
    stmt->gpuCommandExpr = cmdExpr;

    u8 dim = 0u;
    if(m_cursor.checkIdentifier("indirect") && m_cursor.peekNextToken().type == TokenType::LeftParen){
        if(hasGpuCpuThreshold){
            m_cursor.error(span.line, span.column, "'[cpu_threshold(...)]' cannot be used on indirect 'gpu_for'");
            return nullptr;
        }
        m_cursor.advance();
        m_cursor.advance();
        Expr* bufExpr = m_exprParser.parseExpression();
        if(!bufExpr)
            return nullptr;
        Expr* offsetExpr = nullptr;
        if(m_cursor.match(TokenType::Comma)){
            offsetExpr = m_exprParser.parseExpression();
            if(!offsetExpr)
                return nullptr;
        }
        if(!m_cursor.expect(TokenType::RightParen, "expected ')' after indirect dispatch arguments in 'gpu_for'"))
            return nullptr;
        stmt->gpuForIsIndirect = true;
        stmt->gpuForIndirectBuf = bufExpr;
        stmt->gpuForIndirectOffset = offsetExpr;

        while(m_cursor.match(TokenType::Comma)){
            if(dim >= 3u){
                m_cursor.errorExpected("'gpu_for' supports at most 3 loop axes (x, y, z)");
                return nullptr;
            }
            TypeRef* indexType = m_typeParser.parseType(false, true);
            if(!indexType)
                return nullptr;
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected loop variable name in indirect 'gpu_for'");
                return nullptr;
            }
            const MStringView indexName = m_cursor.current().text;
            m_cursor.advance();

            Expr* zeroExpr = AllocateAstNode<Expr>(m_cursor.arena());
            zeroExpr->kind = ExprKind::IntegerLiteral;
            zeroExpr->text = "0";
            zeroExpr->span = span;

            Stmt* initStmt = AllocateAstNode<Stmt>(m_cursor.arena());
            initStmt->kind = StmtKind::VarDecl;
            initStmt->varType = indexType;
            initStmt->name = indexName;
            initStmt->expr = zeroExpr;
            initStmt->span = span;

            stmt->gpuForInitStmts[dim] = initStmt;
            ++dim;
        }
        if(dim == 0u)
            dim = 1u;
    }
    else{
        while(true){
            if(dim >= 3u){
                m_cursor.errorExpected("'gpu_for' supports at most 3 loop axes (x, y, z)");
                return nullptr;
            }
            if(m_cursor.checkIdentifier(KeywordSemantics::s_RetiredIn)){
                m_cursor.error(KeywordSemantics::s_RetiredInError);
                return nullptr;
            }
            const ParamPassingMode::Enum elemMode = MatchParamPassingMode(m_cursor);
            TypeRef* indexType = m_typeParser.parseType(false, true);
            if(!indexType)
                return nullptr;

            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected loop variable name in 'gpu_for'");
                return nullptr;
            }
            const MStringView indexName = m_cursor.current().text;
            m_cursor.advance();

            if(dim == 0u && m_cursor.match(TokenType::Colon)){
                Expr* rangeExpr = m_exprParser.parseExpression();
                if(!rangeExpr)
                    return nullptr;
                stmt->gpuForIsRange = true;
                stmt->gpuForRangeElemMode = (elemMode == ParamPassingMode::None) ? ParamPassingMode::Const : elemMode;
                stmt->gpuForRangeElemType = indexType;
                stmt->gpuForRangeElemName = indexName;
                stmt->gpuForRangeExpr = rangeExpr;
                dim = 1u;
                break;
            }
            if(elemMode != ParamPassingMode::None){
                m_cursor.error(span.line, span.column, "indexed 'gpu_for' axis cannot specify 'const', 'mut', or 'out' before the index type");
                return nullptr;
            }

            if(!m_cursor.expect(TokenType::Equal, "expected '=' to initialize 'gpu_for' index variable"))
                return nullptr;

            Expr* initExpr = m_exprParser.parseExpression();
            if(!initExpr)
                return nullptr;

            if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after 'gpu_for' initializer"))
                return nullptr;

            Expr* condExpr = m_exprParser.parseExpression();
            if(!condExpr)
                return nullptr;

            if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after 'gpu_for' condition"))
                return nullptr;

            Expr* stepExpr = m_exprParser.parseExpression();
            if(!stepExpr)
                return nullptr;

            Stmt* initStmt = AllocateAstNode<Stmt>(m_cursor.arena());
            initStmt->kind = StmtKind::VarDecl;
            initStmt->varType = indexType;
            initStmt->name = indexName;
            initStmt->expr = initExpr;
            initStmt->span = span;

            stmt->gpuForInitStmts[dim] = initStmt;
            stmt->gpuForConditions[dim] = condExpr;
            stmt->gpuForStepExprs[dim] = stepExpr;
            ++dim;

            if(!m_cursor.match(TokenType::Comma))
                break;
        }
    }

    if(!m_cursor.expect(TokenType::RightParen, "expected ')' after 'gpu_for' loop axis"))
        return nullptr;

    if(m_cursor.match(TokenType::Colon)){
        do{
            if(!m_cursor.check(TokenType::Identifier)){
                m_cursor.errorExpected("expected task dependency name after ':' or ',' in 'gpu_for'");
                return nullptr;
            }
            stmt->parallelDependencies.push_back(m_cursor.current().text);
            m_cursor.advance();
        }while(m_cursor.match(TokenType::Comma));
    }

    if(!hasGpuNumThreads){
        if(dim == 2u)
            gpuNumThreads = Array<MStringView, 3u>{ "8", "8", "1" };
        else if(dim == 3u)
            gpuNumThreads = Array<MStringView, 3u>{ "4", "4", "4" };
    }
    stmt->gpuForDim = dim;
    stmt->gpuNumThreads = gpuNumThreads;
    stmt->gpuNumThreadExprs = gpuNumThreadExprs;
    stmt->hasGpuNumThreads = hasGpuNumThreads;
    stmt->gpuWaveSizeText = gpuWaveSizeText;
    stmt->gpuWaveSizeExpr = gpuWaveSizeExpr;
    stmt->gpuHasWaveSize = gpuHasWaveSize;
    stmt->hasGpuCpuThreshold = hasGpuCpuThreshold;
    stmt->gpuCpuThresholdParallel = gpuCpuThresholdParallel;
    stmt->gpuCpuThresholdExpr = gpuCpuThresholdExpr;
    stmt->shaderDefines = Move(cookAttrs.defines);
    stmt->gpuShaderVariantExpr = gpuShaderVariantExpr;

    if(!parseScopedBodyStatements(stmt->statements))
        return nullptr;

    return stmt;
}

Stmt* StmtParser::parseWhileStatement(const SourceSpan span, const Span<const ParsedAttribute> attributes){
    LoopHintKind::Enum loopHint = LoopHintKind::None;
    MStringView unrollCount;
    if(!applyLoopHintAttributes(attributes, loopHint, unrollCount))
        return nullptr;

    Expr* cond = expectParenthesizedExpr("expected '(' after 'while'", "expected ')' after 'while' condition");
    if(!cond)
        return nullptr;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::While;
    stmt->condition = cond;
    stmt->loopHint = loopHint;
    stmt->loopUnrollCount = unrollCount;
    stmt->span = span;

    if(!parseScopedBodyStatements(stmt->statements))
        return nullptr;

    return stmt;
}

Stmt* StmtParser::parseDoWhileStatement(const SourceSpan span, const Span<const ParsedAttribute> attributes){
    LoopHintKind::Enum loopHint = LoopHintKind::None;
    MStringView unrollCount;
    if(!applyLoopHintAttributes(attributes, loopHint, unrollCount))
        return nullptr;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::DoWhile;
    stmt->loopHint = loopHint;
    stmt->loopUnrollCount = unrollCount;
    stmt->span = span;

    if(!parseScopedBodyStatements(stmt->statements))
        return nullptr;

    if(!m_cursor.matchIdentifier(KeywordSemantics::s_While)){
        m_cursor.errorExpected("expected 'while' after 'do' body");
        return nullptr;
    }

    stmt->condition = expectParenthesizedExpr("expected '(' after 'while' in do-while", "expected ')' after do-while condition");
    if(!stmt->condition)
        return nullptr;

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after do-while statement"))
        return nullptr;

    return stmt;
}

Stmt* StmtParser::parseReturnStatement(const SourceSpan span){
    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::Return;
    stmt->span = span;

    if(!m_cursor.match(TokenType::Semicolon)){
        stmt->expr = m_exprParser.parseExpression();
        if(!stmt->expr)
            return nullptr;
        if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after return value"))
            return nullptr;
    }

    return stmt;
}

b8 StmtParser::applyBranchHintAttributes(const Span<const ParsedAttribute> attributes, BranchHintKind::Enum& outHint){
    outHint = BranchHintKind::None;
    for(const ParsedAttribute& attr : attributes){
        BranchHintKind::Enum kind = BranchHintKind::None;
        if(attr.name == KeywordSemantics::s_Branch)
            kind = BranchHintKind::Branch;
        else if(attr.name == KeywordSemantics::s_Flatten)
            kind = BranchHintKind::Flatten;
        else{
            m_cursor.error(attr.line, attr.column, "unsupported attribute on branch statement; expected 'branch' or 'flatten'");
            return false;
        }
        if(!attr.arguments.empty()){
            m_cursor.error(attr.line, attr.column, "'[branch]' and '[flatten]' do not accept arguments");
            return false;
        }
        if(outHint != BranchHintKind::None){
            m_cursor.error(attr.line, attr.column, "'[branch]' and '[flatten]' cannot be combined on the same statement");
            return false;
        }
        outHint = kind;
    }
    return true;
}

b8 StmtParser::applyLoopHintAttributes(const Span<const ParsedAttribute> attributes, LoopHintKind::Enum& outHint, MStringView& outUnrollCount){
    outHint = LoopHintKind::None;
    outUnrollCount = {};
    for(const ParsedAttribute& attr : attributes){
        LoopHintKind::Enum kind = LoopHintKind::None;
        if(attr.name == KeywordSemantics::s_Unroll){
            kind = LoopHintKind::Unroll;
            if(!attr.arguments.empty()){
                if(attr.arguments.size() != 1u || (attr.arguments[0].kind != TokenType::IntegerLiteral && attr.arguments[0].kind != TokenType::Identifier)){
                    m_cursor.error(attr.line, attr.column, "'[unroll(...)]' expects zero arguments or one positive integer count/constant");
                    return false;
                }
                outUnrollCount = attr.arguments[0].text;
            }
        }
        else if(attr.name == KeywordSemantics::s_ForceUnroll){
            kind = LoopHintKind::ForceUnroll;
            if(!attr.arguments.empty()){
                if(attr.arguments.size() != 1u || (attr.arguments[0].kind != TokenType::IntegerLiteral && attr.arguments[0].kind != TokenType::Identifier)){
                    m_cursor.error(attr.line, attr.column, "'[force_unroll(...)]' expects zero arguments or one positive integer count/constant");
                    return false;
                }
                outUnrollCount = attr.arguments[0].text;
            }
        }
        else if(attr.name == KeywordSemantics::s_Loop){
            kind = LoopHintKind::Loop;
            if(!attr.arguments.empty()){
                m_cursor.error(attr.line, attr.column, "'[loop]' does not accept arguments");
                return false;
            }
        }
        else{
            m_cursor.error(attr.line, attr.column, "unsupported attribute on loop statement; expected 'unroll', 'force_unroll', or 'loop'");
            return false;
        }
        if(outHint != LoopHintKind::None){
            m_cursor.error(attr.line, attr.column, "'[unroll]', '[force_unroll]', and '[loop]' cannot be combined on the same loop");
            return false;
        }
        outHint = kind;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

