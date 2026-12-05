// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/keyword_semantics.h>

#include "stmt_parser.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


Stmt* StmtParser::parseParallelStatement(const SourceSpan span, const Span<const ParsedAttribute> attributes){
    ParallelCoreKind::Enum coreKind = ParallelCoreKind::Any;
    ParallelPriorityKind::Enum priorityKind = ParallelPriorityKind::Normal;
    if(!applySchedulingAttributes(attributes, coreKind, priorityKind))
        return nullptr;

    const auto finalizeParallelBlock = [&](const MStringView taskName, const b8 allowDependencies) -> Stmt*{
        Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
        stmt->kind = StmtKind::ParallelBlock;
        stmt->name = taskName;
        stmt->span = span;
        stmt->parallelCore = coreKind;
        stmt->parallelPriority = priorityKind;

        if(allowDependencies && m_cursor.match(TokenType::Colon)){
            for(;;){
                if(!m_cursor.check(TokenType::Identifier)){
                    m_cursor.errorExpected("expected prerequisite task name after ':'");
                    return nullptr;
                }
                stmt->parallelDependencies.push_back(m_cursor.current().text);
                m_cursor.advance();
                if(!m_cursor.match(TokenType::Comma))
                    break;
            }
        }

        if(!parseBlockStatements(stmt->statements))
            return nullptr;
        return stmt;
    };

    if(m_cursor.check(TokenType::LeftBrace))
        return finalizeParallelBlock({}, false);

    const ParserCursor::Checkpoint cp = m_cursor.save();
    if(m_cursor.check(TokenType::Identifier) && !m_cursor.checkIdentifier(KeywordSemantics::s_This)){
        const MStringView maybeTaskName = m_cursor.current().text;
        m_cursor.advance();

        if(m_cursor.check(TokenType::Equal)){
            m_cursor.error("named assignment in 'parallel' call is prohibited in adhd; use 'parallel func(args...);' or 'parallel TaskName { ... }'");
            return nullptr;
        }

        if(m_cursor.check(TokenType::Colon) || m_cursor.check(TokenType::LeftBrace))
            return finalizeParallelBlock(maybeTaskName, true);
    }
    m_cursor.restore(cp);

    Expr* callExpr = m_exprParser.parseExpression();
    if(!callExpr)
        return nullptr;
    if(callExpr->kind != ExprKind::Call){
        m_cursor.error(span.line, span.column, "expected callable invocation 'parallel func(args...);' or named block 'parallel TaskName { ... }'");
        return nullptr;
    }
    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after 'parallel' callable dispatch"))
        return nullptr;

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::ParallelCall;
    stmt->expr = callExpr;
    stmt->span = span;
    stmt->parallelCore = coreKind;
    stmt->parallelPriority = priorityKind;
    return stmt;
}

Stmt* StmtParser::parseDiagnosticStatement(const SourceSpan span, const DiagnosticKind::Enum kind, const Span<const ParsedAttribute> attributes){
    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::Diagnostic;
    stmt->diagnosticKind = kind;
    stmt->span = span;
    for(const ParsedAttribute& attr : attributes){
        b8 matchedAttr = false;
        struct DiagnosticAttrDesc{
            MStringView attrName;
            b8 Stmt::* field;
        };
        static constexpr Array<DiagnosticAttrDesc, 1> s_DiagnosticAttrs = {{
            { .attrName = "essential", .field = &Stmt::isEssential },
        }};
        if(attr.arguments.empty()){
            for(const DiagnosticAttrDesc& entry : s_DiagnosticAttrs){
                if(attr.name == entry.attrName){
                    stmt->*(entry.field) = true;
                    matchedAttr = true;
                    break;
                }
            }
        }
        if(!matchedAttr){
            m_cursor.error(attr.line, attr.column, "only '[essential]' is permitted on diagnostic statements");
            return nullptr;
        }
    }

    if(!m_exprParser.parseArgumentList(stmt->arguments))
        return nullptr;

    if(stmt->arguments.empty()){
        m_cursor.error(span.line, span.column, "diagnostic statement requires at least one argument");
        return nullptr;
    }

    if(!m_cursor.expect(TokenType::Semicolon, "expected ';' after diagnostic statement"))
        return nullptr;

    return stmt;
}

Stmt* StmtParser::parseVarDeclWithType(TypeRef& varType, const SourceSpan span, const b8 isConst, const b8 isExtern, const b8 isGroupShared){
    const MStringView varName = m_cursor.current().text;
    m_cursor.advance();

    if(!isConst && m_cursor.check(TokenType::LeftBracket)){
        m_cursor.error(span.line, span.column, s_ProhibitedCStyleArrayError);
        return nullptr;
    }

    if(isGroupShared){
        if(isConst || m_cursor.check(TokenType::Equal) || m_cursor.check(TokenType::LeftParen)){
            m_cursor.error(span.line, span.column, "'[groupshared]' local variable cannot be 'const' or have an initializer");
            return nullptr;
        }
        if(varType.isAuto){
            m_cursor.error(span.line, span.column, "'[groupshared]' local variable requires an explicit type");
            return nullptr;
        }
    }

    Stmt* stmt = AllocateAstNode<Stmt>(m_cursor.arena());
    stmt->kind = StmtKind::VarDecl;
    stmt->varType = &varType;
    stmt->name = varName;
    stmt->isConst = isConst;
    stmt->isGroupShared = isGroupShared;
    stmt->span = span;

    if(m_cursor.match(TokenType::Equal)){
        stmt->expr = m_exprParser.parseExpression();
        if(!stmt->expr)
            return nullptr;
    }
    else if(m_cursor.check(TokenType::LeftParen)){
        if(varType.isAuto){
            m_cursor.error(span.line, span.column, isConst ? "'auto' constant must be initialized with '= expr'" : "'auto' variable must be initialized with '= expr'");
            return nullptr;
        }
        stmt->isCtorInit = true;
        if(!m_exprParser.parseArgumentList(stmt->arguments))
            return nullptr;
    }
    else if((!isConst || isExtern) && m_cursor.check(TokenType::Semicolon)){
        if(varType.isAuto){
            m_cursor.error(span.line, span.column, isExtern ? "'auto' is not permitted on uninitialized 'extern const' declaration" : "uninitialized variable declaration is prohibited in adhd; every local variable must be initialized at declaration");
            return nullptr;
        }
    }
    else{
        m_cursor.errorExpected(isConst ? "expected '=' or '(' to initialize 'const' value" : "expected '=' or '(' to initialize local variable");
        return nullptr;
    }

    if(!m_cursor.expect(TokenType::Semicolon, isConst ? "expected ';' after 'const' declaration" : "expected ';' after variable declaration"))
        return nullptr;

    return stmt;
}

b8 StmtParser::applySchedulingAttributes(const Span<const ParsedAttribute> attributes, ParallelCoreKind::Enum& outCore, ParallelPriorityKind::Enum& outPriority){
    b8 seenCore = false;
    b8 seenPriority = false;
    auto parseAttr = [&](const ParsedAttribute& attr, b8& seenFlag, const MStringView duplicateErr, const MStringView argErr, const MStringView invalidErr, auto&& parseFn) -> b8{
        if(seenFlag){
            m_cursor.error(attr.line, attr.column, duplicateErr);
            return false;
        }
        seenFlag = true;
        if(attr.arguments.size() != 1u || attr.arguments[0].kind != TokenType::Identifier){
            m_cursor.error(attr.line, attr.column, argErr);
            return false;
        }
        if(!parseFn(attr.arguments[0].text)){
            m_cursor.error(attr.line, attr.column, invalidErr);
            return false;
        }
        return true;
    };
    for(const ParsedAttribute& attr : attributes){
        if(attr.name == "core"){
            if(!parseAttr(
                attr,
                seenCore,
                "duplicate 'core' attribute on parallel statement",
                "'core' attribute requires a single identifier argument (Heavy, Light, MainThread, or Any)",
                "invalid 'core' attribute value; expected Heavy, Light, MainThread, or Any",
                [&](const MStringView text){ return KeywordSemantics::TryParseParallelCoreKind(text, outCore); }
            ))
                return false;
            continue;
        }
        if(attr.name == "priority"){
            if(!parseAttr(
                attr,
                seenPriority,
                "duplicate 'priority' attribute on parallel statement",
                "'priority' attribute requires a single identifier argument (Critical, Normal, or Background)",
                "invalid 'priority' attribute value; expected Critical, Normal, or Background",
                [&](const MStringView text){ return KeywordSemantics::TryParseParallelPriorityKind(text, outPriority); }
            ))
                return false;
            continue;
        }
        m_cursor.error(attr.line, attr.column, "unsupported attribute on parallel statement; only 'core(...)' and 'priority(...)' are permitted");
        return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

