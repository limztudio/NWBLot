// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/builtin_type_semantics.h>

#include "type_checker.h"
#include "type_utils.h"
#include "return_statement_checker.h"
#include "local_variable_checker.h"
#include "callable_argument_checker.h"

#include "borrow_lifetime_analyzer.h"
#include "gpu_partition_analyzer.h"
#include "lambda_capture_analyzer.h"
#include "last_use_move_analyzer.h"
#include "type_layout_analyzer.h"
#include "../shader_metadata.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_adhd_stmt{


struct GpuForCaptureInfo{
    const ScopedVarInfo* outerVar = nullptr;
    const FieldDecl* ownerField = nullptr;
    MStringView rewrittenName;
    b8 mutated = false;
};

struct GpuForCapturedMethodInfo{
    MethodDecl* method = nullptr;
    MStringView rewrittenName;
};

[[nodiscard]] TypeRef* CloneTypeRefAst(MetaArena& arena, const TypeRef* const src){
    return CloneTypeRef(arena, src);
}

[[nodiscard]] Stmt* CloneStmtAst(MetaArena& arena, const Stmt& src);

[[nodiscard]] Expr* CloneExprAst(MetaArena& arena, const Expr& src){
    Expr* dst = AllocateAstNode<Expr>(arena);
    dst->kind = src.kind;
    dst->layoutQuery = src.layoutQuery;
    dst->span = src.span;
    dst->text = src.text;
    if(src.lhs)
        dst->lhs = CloneExprAst(arena, *src.lhs);
    if(src.rhs)
        dst->rhs = CloneExprAst(arena, *src.rhs);
    dst->targetType = CloneTypeRefAst(arena, src.targetType);
    for(const TypeArg& ta : src.callTemplateArgs){
        TypeArg copyTa = ta;
        copyTa.type = CloneTypeRefAst(arena, ta.type);
        dst->callTemplateArgs.push_back(copyTa);
    }
    for(const Expr* a : src.arguments)
        dst->arguments.push_back(a ? CloneExprAst(arena, *a) : nullptr);
    for(const MStringView sc : src.scopeChain)
        dst->scopeChain.push_back(sc);
    for(const LambdaCapture& lc : src.lambdaCaptures)
        dst->lambdaCaptures.push_back(lc);
    for(const ParamDecl& lp : src.lambdaParams){
        ParamDecl copyLp = lp;
        copyLp.type = CloneTypeRefAst(arena, lp.type);
        dst->lambdaParams.push_back(copyLp);
    }
    dst->lambdaReturnType = CloneTypeRefAst(arena, src.lambdaReturnType);
    for(const Stmt* ls : src.lambdaBody)
        dst->lambdaBody.push_back(ls ? CloneStmtAst(arena, *ls) : nullptr);
    dst->op = src.op;
    dst->isPostfix = src.isPostfix;
    return dst;
}

[[nodiscard]] Stmt* CloneStmtAst(MetaArena& arena, const Stmt& src){
    Stmt* dst = AllocateAstNode<Stmt>(arena);
    dst->kind = src.kind;
    dst->span = src.span;
    for(const Stmt* s : src.statements)
        dst->statements.push_back(s ? CloneStmtAst(arena, *s) : nullptr);
    for(const Stmt* s : src.elseStatements)
        dst->elseStatements.push_back(s ? CloneStmtAst(arena, *s) : nullptr);
    dst->varType = CloneTypeRefAst(arena, src.varType);
    dst->name = src.name;
    if(src.expr)
        dst->expr = CloneExprAst(arena, *src.expr);
    if(src.condition)
        dst->condition = CloneExprAst(arena, *src.condition);
    if(src.stepExpr)
        dst->stepExpr = CloneExprAst(arena, *src.stepExpr);
    if(src.initStmt)
        dst->initStmt = CloneStmtAst(arena, *src.initStmt);
    for(const Expr* a : src.arguments)
        dst->arguments.push_back(a ? CloneExprAst(arena, *a) : nullptr);
    dst->rangeMode = src.rangeMode;
    for(const SwitchCase& sc : src.switchCases){
        dst->switchCases.emplace_back(arena);
        SwitchCase& copySc = dst->switchCases.back();
        copySc.span = sc.span;
        copySc.isDefault = sc.isDefault;
        copySc.matchExpr = sc.matchExpr ? CloneExprAst(arena, *sc.matchExpr) : nullptr;
        for(const Stmt* cs : sc.statements)
            copySc.statements.push_back(cs ? CloneStmtAst(arena, *cs) : nullptr);
    }
    dst->diagnosticKind = src.diagnosticKind;
    dst->loopHint = src.loopHint;
    dst->loopUnrollCount = src.loopUnrollCount;
    dst->branchHint = src.branchHint;
    dst->isConst = src.isConst;
    dst->isGroupShared = src.isGroupShared;
    dst->isCtorInit = src.isCtorInit;
    dst->isEssential = src.isEssential;
    return dst;
}

class GpuForCaptureCollector final{
public:
    GpuForCaptureCollector(
        MetaArena& arena,
        const TypeChecker& checker,
        const SymbolTable& symbols,
        const ClassDecl* ownerClass,
        const MethodDecl& outerMethod,
        const b8 isConstThis,
        const Span<const ScopedVarInfo> outerScope,
        const Span<const MStringView> indexNames,
        MVector<GpuForCaptureInfo>& outCaptures,
        MVector<GpuForCapturedMethodInfo>& outCapturedMethods
    )noexcept
        : m_arena(arena)
        , m_checker(checker)
        , m_symbols(symbols)
        , m_ownerClass(ownerClass)
        , m_outerMethod(outerMethod)
        , m_isConstThis(isConstThis)
        , m_outerScope(outerScope)
        , m_captures(outCaptures)
        , m_capturedMethods(outCapturedMethods)
        , m_visitingMethods(arena)
        , m_localNames(arena)
    {
        for(const MStringView indexName : indexNames){
            if(!indexName.empty() && !ContainsStringView(m_localNames, indexName))
                m_localNames.push_back(indexName);
        }
    }

    b8 sawThisCapture = false;
    SourceSpan firstThisSpan{};
    b8 sawNonConstMethodCall = false;
    SourceSpan nonConstMethodSpan{};
    b8 sawNestedGpuFor = false;
    SourceSpan nestedGpuForSpan{};

    void scanStmtList(const Span<Stmt* const> stmts){
        const usize savedLocals = m_localNames.size();
        for(const Stmt* s : stmts){
            if(s)
                scanStmt(*s);
        }
        while(m_localNames.size() > savedLocals)
            m_localNames.pop_back();
    }

    void scanStmt(const Stmt& stmt){
        switch(stmt.kind){
        case StmtKind::GpuFor:
            if(!sawNestedGpuFor){
                sawNestedGpuFor = true;
                nestedGpuForSpan = stmt.span;
            }
            return;
        case StmtKind::VarDecl:
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            for(const Expr* a : stmt.arguments){
                if(a)
                    scanExpr(*a, false);
            }
            if(!stmt.name.empty() && !ContainsStringView(m_localNames, stmt.name))
                m_localNames.push_back(stmt.name);
            return;
        case StmtKind::Block:
        case StmtKind::ParallelBlock:
            scanStmtList(stmt.statements);
            return;
        case StmtKind::ExprStmt:
        case StmtKind::ParallelCall:
        case StmtKind::Return:
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            return;
        case StmtKind::If:
            if(stmt.condition)
                scanExpr(*stmt.condition, false);
            scanStmtList(stmt.statements);
            scanStmtList(stmt.elseStatements);
            return;
        case StmtKind::Switch:
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            for(const SwitchCase& sc : stmt.switchCases){
                if(sc.matchExpr)
                    scanExpr(*sc.matchExpr, false);
                scanStmtList(sc.statements);
            }
            return;
        case StmtKind::ForRange:
        case StmtKind::ParallelForRange:{
            const usize savedLocals = m_localNames.size();
            if(stmt.expr)
                scanExpr(*stmt.expr, false);
            if(!stmt.name.empty() && !ContainsStringView(m_localNames, stmt.name))
                m_localNames.push_back(stmt.name);
            scanStmtList(stmt.statements);
            while(m_localNames.size() > savedLocals)
                m_localNames.pop_back();
            return;
        }
        case StmtKind::ForIndex:
        case StmtKind::ParallelForIndex:{
            const usize savedLocals = m_localNames.size();
            if(stmt.initStmt)
                scanStmt(*stmt.initStmt);
            if(stmt.condition)
                scanExpr(*stmt.condition, false);
            if(stmt.stepExpr)
                scanExpr(*stmt.stepExpr, false);
            scanStmtList(stmt.statements);
            while(m_localNames.size() > savedLocals)
                m_localNames.pop_back();
            return;
        }
        case StmtKind::While:
        case StmtKind::DoWhile:
            if(stmt.condition)
                scanExpr(*stmt.condition, false);
            scanStmtList(stmt.statements);
            return;
        case StmtKind::Diagnostic:
            for(const Expr* a : stmt.arguments){
                if(a)
                    scanExpr(*a, false);
            }
            return;
        default:
            return;
        }
    }

    void scanExpr(const Expr& expr, const b8 isMutatedUse){
        switch(expr.kind){
        case ExprKind::ThisMember:{
            const FieldDecl* field = m_ownerClass ? SymbolTable::FindClassField(*m_ownerClass, expr.text) : nullptr;
            if(field && !field->isStatic){
                recordFieldCapture(field, isMutatedUse);
                return;
            }
            if(!sawThisCapture){
                sawThisCapture = true;
                firstThisSpan = expr.span;
            }
            return;
        }
        case ExprKind::Identifier:
            if(KeywordSemantics::IsThisKeyword(expr.text)){
                if(!sawThisCapture){
                    sawThisCapture = true;
                    firstThisSpan = expr.span;
                }
                return;
            }
            recordCapture(expr.text, isMutatedUse);
            return;
        case ExprKind::MemberAccess:
            if(expr.lhs)
                scanExpr(*expr.lhs, isMutatedUse);
            return;
        case ExprKind::Index:
            if(expr.lhs)
                scanExpr(*expr.lhs, isMutatedUse);
            if(expr.rhs)
                scanExpr(*expr.rhs, false);
            return;
        case ExprKind::Unary:{
            const b8 incDec = (expr.op == TokenType::PlusPlus || expr.op == TokenType::MinusMinus);
            if(expr.lhs)
                scanExpr(*expr.lhs, isMutatedUse || incDec);
            return;
        }
        case ExprKind::Binary:
            if(OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op)){
                if(expr.lhs)
                    scanExpr(*expr.lhs, true);
                if(expr.rhs)
                    scanExpr(*expr.rhs, false);
            }
            else{
                if(expr.lhs)
                    scanExpr(*expr.lhs, false);
                if(expr.rhs)
                    scanExpr(*expr.rhs, false);
            }
            return;
        case ExprKind::Cast:
        case ExprKind::BitCast:
            if(expr.lhs)
                scanExpr(*expr.lhs, false);
            return;
        case ExprKind::Call:{
            const MethodDecl* freeCallee = nullptr;
            const MethodDecl* classCallee = nullptr;
            if(expr.lhs){
                if(expr.lhs->kind == ExprKind::Identifier){
                    const usize argCount = expr.arguments.size();
                    freeCallee = m_symbols.findFreeFunction(expr.lhs->text, &argCount);
                    if(!freeCallee && FindOuterVar(expr.lhs->text))
                        scanExpr(*expr.lhs, false);
                }
                else if(expr.lhs->kind == ExprKind::ThisMember && !expr.lhs->text.empty() && m_ownerClass && expr.callTemplateArgs.empty()){
                    if(const FieldDecl* field = SymbolTable::FindClassField(*m_ownerClass, expr.lhs->text); field && !field->isStatic){
                        scanExpr(*expr.lhs, false);
                    }
                    else{
                        const usize argCount = expr.arguments.size();
                        MVector<MStringView> argTypeNames(m_arena);
                        MVector<u8> argIsMut(m_arena);
                        const MethodDecl& activeMethod = m_visitingMethods.empty() ? m_outerMethod : *m_visitingMethods.back();
                        m_checker.buildCallArgHints(
                            m_ownerClass,
                            &activeMethod,
                            Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()),
                            m_outerScope,
                            argTypeNames,
                            argIsMut
                        );
                        MethodDecl* candidate = m_symbols.findClassMethod(
                            *m_ownerClass,
                            expr.lhs->text,
                            &argCount,
                            m_isConstThis,
                            false,
                            Span<const MStringView>(argTypeNames.data(), argTypeNames.size()),
                            Span<const u8>(argIsMut.data(), argIsMut.size())
                        );
                        if(candidate && candidate->hasBody && !candidate->isStatic && !candidate->isOpenVirtualContract && !candidate->isOverride && !candidate->isExtern && candidate->templateParams.empty() && !candidate->isConstructor && !candidate->isDestructor){
                            classCallee = candidate;
                            if(m_isConstThis && !candidate->isConst && !sawNonConstMethodCall){
                                sawNonConstMethodCall = true;
                                nonConstMethodSpan = expr.span;
                            }
                            recordCapturedMethod(candidate);
                        }
                        else{
                            scanExpr(*expr.lhs, false);
                        }
                    }
                }
                else{
                    const b8 isMutMemberCall = expr.lhs->kind == ExprKind::MemberAccess
                        && BuiltinTypeSemantics::IsGpuMutatingMethodName(expr.lhs->text);
                    scanExpr(*expr.lhs, isMutMemberCall);
                }
            }
            const MethodDecl* paramCallee = freeCallee ? freeCallee : classCallee;
            for(usize ai = 0u; ai < expr.arguments.size(); ++ai){
                const Expr* arg = expr.arguments[ai];
                if(!arg)
                    continue;
                b8 argMut = arg->isMutArg;
                if(paramCallee && ai < paramCallee->params.size()){
                    const ParamPassingMode::Enum pm = paramCallee->params[ai].mode;
                    if(pm == ParamPassingMode::Mut || pm == ParamPassingMode::Out)
                        argMut = true;
                }
                scanExpr(*arg, argMut);
            }
            return;
        }
        case ExprKind::Lambda:{
            const usize savedLocals = m_localNames.size();
            for(const ParamDecl& p : expr.lambdaParams){
                if(!p.name.empty() && !ContainsStringView(m_localNames, p.name))
                    m_localNames.push_back(p.name);
            }
            scanStmtList(expr.lambdaBody);
            while(m_localNames.size() > savedLocals)
                m_localNames.pop_back();
            return;
        }
        default:
            return;
        }
    }

private:
    [[nodiscard]] const ScopedVarInfo* FindOuterVar(const MStringView name)const noexcept{
        for(usize i = m_outerScope.size(); i > 0u; --i){
            if(m_outerScope[i - 1u].name == name)
                return &m_outerScope[i - 1u];
        }
        return nullptr;
    }

    void recordCapture(const MStringView name, const b8 mutated){
        if(m_inCapturedMethod || name.empty() || ContainsStringView(m_localNames, name))
            return;
        const ScopedVarInfo* outer = FindOuterVar(name);
        if(!outer)
            return;
        for(GpuForCaptureInfo& existing : m_captures){
            if(existing.outerVar && existing.outerVar->name == name){
                existing.mutated |= mutated;
                return;
            }
        }
        m_captures.push_back(GpuForCaptureInfo{ outer, nullptr, name, mutated });
    }

    void recordCapturedMethod(MethodDecl* const candidate){
        if(!candidate)
            return;
        for(const GpuForCapturedMethodInfo& existing : m_capturedMethods){
            if(existing.method == candidate)
                return;
        }
        for(const MethodDecl* visiting : m_visitingMethods){
            if(visiting == candidate)
                return;
        }
        m_visitingMethods.push_back(candidate);
        const b8 prevInMethod = m_inCapturedMethod;
        m_inCapturedMethod = true;
        const usize savedLocals = m_localNames.size();
        for(const ParamDecl& p : candidate->params){
            if(!p.name.empty() && !ContainsStringView(m_localNames, p.name))
                m_localNames.push_back(p.name);
        }
        scanStmtList(candidate->body);
        while(m_localNames.size() > savedLocals)
            m_localNames.pop_back();
        m_inCapturedMethod = prevInMethod;
        m_visitingMethods.pop_back();
        m_capturedMethods.push_back(GpuForCapturedMethodInfo{ candidate, MStringView{} });
    }

    void recordFieldCapture(const FieldDecl* const field, const b8 mutated){
        if(!field)
            return;
        for(GpuForCaptureInfo& existing : m_captures){
            if(existing.ownerField == field){
                existing.mutated |= mutated;
                return;
            }
        }
        MString paramName("__adhd_this_", m_arena);
        paramName.append(field->name.data(), field->name.size());
        const MStringView interned = InternArenaString(m_arena, MStringView(paramName.data(), paramName.size()));
        m_captures.push_back(GpuForCaptureInfo{ nullptr, field, interned, mutated });
    }

private:
    MetaArena& m_arena;
    const TypeChecker& m_checker;
    const SymbolTable& m_symbols;
    const ClassDecl* m_ownerClass = nullptr;
    const MethodDecl& m_outerMethod;
    b8 m_isConstThis = false;
    b8 m_inCapturedMethod = false;
    Span<const ScopedVarInfo> m_outerScope;
    MVector<GpuForCaptureInfo>& m_captures;
    MVector<GpuForCapturedMethodInfo>& m_capturedMethods;
    MVector<MethodDecl*> m_visitingMethods;
    MVector<MStringView> m_localNames;
};


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TypeChecker::StatementsContainReturn(const Span<const Stmt* const> stmts)noexcept{
    for(const Stmt* stmt : stmts){
        if(!stmt)
            continue;
        if(stmt->kind == StmtKind::Return)
            return true;
        if(StatementsContainReturn(stmt->statements) || StatementsContainReturn(stmt->elseStatements))
            return true;
        for(const SwitchCase& sc : stmt->switchCases){
            if(StatementsContainReturn(sc.statements))
                return true;
        }
    }
    return false;
}

b8 TypeChecker::checkMethodBody(ClassDecl* ownerClass, MethodDecl& method, MVector<ParseError>& errors){
    if(!method.hasBody)
        return true;

    b8 ok = true;
    MVector<ScopedVarInfo> scope(m_arena);
    for(const ParamDecl& param : method.params){
        if(!param.name.empty() && FindScopedVar(scope, param.name)){
            reportError(errors, param.span, "duplicate parameter name");
            ok = false;
        }
        ScopedVarInfo info;
        info.name = param.name;
        info.type = param.type;
        info.mode = param.mode;
        info.isConst = (param.mode == ParamPassingMode::In);
        info.isParam = true;
        info.retainsBorrow = param.retainsBorrow;
        scope.push_back(info);
    }

    const b8 savedGpuCtx = m_inGpuContext;
    const usize savedGroupSharedCount = m_activeComputeGroupSharedNames.size();
    m_inGpuContext = SymbolTable::IsShaderEntrypoint(method) || (ownerClass != nullptr && ownerClass->isGpuPipeline);
    if(!checkStatementList(ownerClass, method, method.body, scope, errors))
        ok = false;
    m_activeComputeGroupSharedNames.resize(savedGroupSharedCount);
    m_inGpuContext = savedGpuCtx;
    if(!method.isConstructor && !method.isDestructor && !IsVoidTypeRef(m_symbols.unwrapTypeAlias(method.returnType))){
        if(!StatementsContainReturn(method.body)){
            reportError(errors, method.span, "non-void function or method must contain a 'return' statement");
            ok = false;
        }
    }
    return ok;
}

b8 TypeChecker::checkStatementList(ClassDecl* ownerClass, MethodDecl& method, MVector<Stmt*>& statements, MVector<ScopedVarInfo>& scope, MVector<ParseError>& errors){
    const usize savedScopeSize = scope.size();
    b8 ok = true;

    for(Stmt* stmt : statements){
        if(!stmt)
            continue;
        if(!checkStatement(ownerClass, method, *stmt, scope, errors))
            ok = false;
    }

    LastUseMoveAnalyzer(m_symbols).analyze(statements, scope, savedScopeSize);
    const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
    for(const Stmt* stmt : statements){
        if(!stmt || stmt->kind != StmtKind::VarDecl || !stmt->expr)
            continue;
        const ParamPassingMode::Enum declRefMode = stmt->varType ? stmt->varType->refMode : ParamPassingMode::None;
        if(declRefMode != ParamPassingMode::None)
            continue;
        const TypeRef* effectiveType = (stmt->varType && stmt->varType->isAuto && stmt->inferredAutoType)
            ? stmt->inferredAutoType
            : stmt->varType;
        if(!effectiveType || effectiveType->refMode != ParamPassingMode::None)
            continue;
        if(isRvalueTemporaryExpr(ownerClass, &method, *stmt->expr, scope))
            continue;
        const b8 requireCopy = !stmt->expr->moveAtLastUse;
        if(!layoutAnalyzer.isTypeConstructible(*effectiveType, requireCopy)){
            reportError(errors, stmt->span, requireCopy
                ? "cannot copy a non-copyable type"
                : "cannot move or copy a non-constructible type");
            ok = false;
        }
    }
    while(scope.size() > savedScopeSize)
        scope.pop_back();

    return ok;
}







b8 TypeChecker::checkStatement(ClassDecl* ownerClass, MethodDecl& method, Stmt& stmt, MVector<ScopedVarInfo>& scope, MVector<ParseError>& errors){
    b8 ok = true;

    auto checkLoopOrParallelBody = [&](const b8 isPar) -> b8{
        const u32 savedLoop = m_loopDepth;
        const u32 savedSwitch = m_switchDepth;
        const b8 savedParScratch = m_activeParallelBlockUsesScratch;
        if(isPar){
            m_loopDepth = 0u;
            m_switchDepth = 0u;
            m_activeParallelBlockUsesScratch = false;
            ++m_parallelDepth;
        }
        else{
            ++m_loopDepth;
        }
        const b8 bodyOk = checkStatementList(ownerClass, method, stmt.statements, scope, errors);
        if(isPar){
            --m_parallelDepth;
            stmt.usesScratchArena = m_activeParallelBlockUsesScratch;
            m_activeParallelBlockUsesScratch = savedParScratch;
        }
        m_loopDepth = savedLoop;
        m_switchDepth = savedSwitch;
        return bodyOk;
    };

    switch(stmt.kind){
    case StmtKind::Block:{
        if(!checkStatementList(ownerClass, method, stmt.statements, scope, errors))
            ok = false;
        break;
    }
    case StmtKind::ParallelBlock:{
        method.usesTaskScope = true;
        if(!checkLoopOrParallelBody(true))
            ok = false;
        break;
    }
    case StmtKind::VarDecl:{
        if(!LocalVariableChecker(*this).check(ownerClass, method, stmt, scope, errors))
            ok = false;
        break;
    }
    case StmtKind::ExprStmt:{
        if(IsParallelWaitCallExpr(stmt.expr)){
            method.usesTaskScope = true;
            if(m_parallelDepth > 0u){
                reportError(errors, stmt.span, "'wait' cannot be used inside a 'parallel' or 'parallel_for' construct");
                ok = false;
            }
            if(!stmt.expr->callTemplateArgs.empty()){
                reportError(errors, stmt.span, "'wait' does not accept template arguments");
                ok = false;
            }
            if(stmt.expr->arguments.empty()){
                reportError(errors, stmt.span, "'wait' requires at least one 'parallel' task name argument");
                ok = false;
            }
            break;
        }
        if(stmt.expr && !checkExpr(ownerClass, scope, false, method, *stmt.expr, errors))
            ok = false;
        break;
    }
    case StmtKind::Return:{
        if(!ReturnStatementChecker(*this).check(ownerClass, scope, method, stmt, errors))
            ok = false;
        break;
    }
    case StmtKind::Break:{
        if(m_loopDepth == 0u && m_switchDepth == 0u){
            reportError(errors, stmt.span, "'break' cannot be used outside of a sequential loop or 'switch'");
            ok = false;
        }
        break;
    }
    case StmtKind::Continue:{
        if(m_loopDepth == 0u){
            reportError(errors, stmt.span, "'continue' cannot be used outside of a sequential loop");
            ok = false;
        }
        break;
    }
    case StmtKind::Discard:{
        break;
    }
    case StmtKind::ParallelCall:{
        method.usesTaskScope = true;
        const b8 savedParScratch = m_activeParallelBlockUsesScratch;
        m_activeParallelBlockUsesScratch = false;
        ++m_parallelDepth;
        if(stmt.expr && !checkExpr(ownerClass, scope, false, method, *stmt.expr, errors))
            ok = false;
        --m_parallelDepth;
        stmt.usesScratchArena = m_activeParallelBlockUsesScratch;
        m_activeParallelBlockUsesScratch = savedParScratch || stmt.usesScratchArena;
        break;
    }
    case StmtKind::If:{
        if(stmt.condition && !checkExpr(ownerClass, scope, false, method, *stmt.condition, errors))
            ok = false;
        if(!checkStatementList(ownerClass, method, stmt.statements, scope, errors))
            ok = false;
        if(!stmt.elseStatements.empty() && !checkStatementList(ownerClass, method, stmt.elseStatements, scope, errors))
            ok = false;
        break;
    }
    case StmtKind::Switch:{
        if(stmt.expr){
            if(!checkExpr(ownerClass, scope, false, method, *stmt.expr, errors))
                ok = false;
            const TypeRef* subjTypeRef = inferExprTypeRef(ownerClass, &method, *stmt.expr, scope);
            const MStringView subjectType = inferExprTypeName(ownerClass, &method, *stmt.expr, scope);
            const b8 isUserSubjType = m_symbols.hasTypeSymbol(subjectType);
            const b8 isNonSwitchableBuiltin = !isUserSubjType && (BuiltinTypeSemantics::IsFloatScalarType(subjectType) || BuiltinTypeSemantics::IsVoidTypeName(subjectType) || SymbolTable::IsSimdType(subjectType) || SymbolTable::IsUnalignedVectorType(subjectType) || FindBuiltinGenericType(subjectType) != nullptr);
            if(!subjectType.empty() && (isNonSwitchableBuiltin || (subjTypeRef && subjTypeRef->isFuncType))){
                reportError(errors, stmt.span, "invalid 'switch' subject type; floating-point, SIMD, container, callable, and 'void' types cannot be switched on");
                ok = false;
            }
            if(!isUserSubjType && SymbolTable::IsStringSwitchType(subjectType)){
                stmt.lowerSwitchToIfChain = true;
            }
            else{
                const ClassDecl* switchCls = nullptr;
                const MethodDecl* eqOp = resolveCustomOperator(ownerClass, &method, subjTypeRef, subjectType, OperatorSemantics::MapTokenTypeToOperatorSymbol(TokenType::EqualEqual), 1u, true, &switchCls);
                if(switchCls){
                    if(!eqOp && !(switchCls->isExtern && switchCls->isEqualitySwitch)){
                        reportError(errors, stmt.span, "switch on custom class requires 'operator==' to be defined on the class");
                        ok = false;
                    }
                    stmt.lowerSwitchToIfChain = true;
                }
                else if(subjTypeRef && m_symbols.findInterface(subjectType)){
                    if(!eqOp){
                        reportError(errors, stmt.span, "switch on interface requires 'operator==' to be declared on the interface");
                        ok = false;
                    }
                    stmt.lowerSwitchToIfChain = true;
                }
                else if(FindTemplateParam(ownerClass, &method, subjectType)){
                    if(!eqOp){
                        reportError(errors, stmt.span, "switch on template parameter requires 'operator==' in its interface bounds");
                        ok = false;
                    }
                    stmt.lowerSwitchToIfChain = true;
                }
                else if(eqOp){
                    stmt.lowerSwitchToIfChain = true;
                }
            }
        }
        ++m_switchDepth;
        const b8 useHashedSwitchDups = stmt.switchCases.size() > 16u;
        struct ScopeCaseKey{
            MStringView a;
            MStringView b;
            [[nodiscard]] b8 operator==(const ScopeCaseKey& rhs)const noexcept{ return a == rhs.a && b == rhs.b; }
        };
        struct ScopeCaseKeyHash{
            [[nodiscard]] usize operator()(const ScopeCaseKey& key)const noexcept{
                return static_cast<usize>(MixMurmur64Finalizer(ComputeFnv64Bytes(key.a.data(), key.a.size()) ^ MixMurmur64Finalizer(ComputeFnv64Bytes(key.b.data(), key.b.size()))));
            }
        };
        struct ConstCaseKey{
            i64 val = 0;
            u8 isBool = 0u;
            [[nodiscard]] b8 operator==(const ConstCaseKey& rhs)const noexcept{ return val == rhs.val && isBool == rhs.isBool; }
        };
        struct ConstCaseKeyHash{
            [[nodiscard]] usize operator()(const ConstCaseKey& key)const noexcept{
                return static_cast<usize>(MixMurmur64Finalizer(static_cast<u64>(key.val) ^ (static_cast<u64>(key.isBool) << 56u)));
            }
        };
        struct LitIdentCaseKey{
            u8 kind = 0u;
            MStringView text;
            [[nodiscard]] b8 operator==(const LitIdentCaseKey& rhs)const noexcept{ return kind == rhs.kind && text == rhs.text; }
        };
        struct LitIdentCaseKeyHash{
            [[nodiscard]] usize operator()(const LitIdentCaseKey& key)const noexcept{
                return static_cast<usize>(MixMurmur64Finalizer(ComputeFnv64Bytes(key.text.data(), key.text.size()) ^ (static_cast<u64>(key.kind) << 56u)));
            }
        };
        HashSet<LitIdentCaseKey, MetaArena, LitIdentCaseKeyHash> seenLitIdentCases(m_arena);
        HashSet<ScopeCaseKey, MetaArena, ScopeCaseKeyHash> seenScopeCases(m_arena);
        HashSet<ConstCaseKey, MetaArena, ConstCaseKeyHash> seenConstCases(m_arena);
        if(useHashedSwitchDups){
            seenLitIdentCases.reserve(stmt.switchCases.size());
            seenScopeCases.reserve(stmt.switchCases.size());
            seenConstCases.reserve(stmt.switchCases.size());
        }

        for(usize i = 0u; i < stmt.switchCases.size(); ++i){
            SwitchCase& sc = stmt.switchCases[i];
            if(sc.matchExpr){
                if(!checkExpr(ownerClass, scope, false, method, *sc.matchExpr, errors))
                    ok = false;
                if(sc.matchExpr->kind == ExprKind::StringLiteral)
                    stmt.lowerSwitchToIfChain = true;
                if(useHashedSwitchDups){
                    b8 isDup = false;
                    if(IsLiteralExprKind(sc.matchExpr->kind) || sc.matchExpr->kind == ExprKind::Identifier){
                        if(!seenLitIdentCases.insert(LitIdentCaseKey{ static_cast<u8>(sc.matchExpr->kind), sc.matchExpr->text }).second)
                            isDup = true;
                    }
                    else if(sc.matchExpr->kind == ExprKind::ScopeAccess && sc.matchExpr->scopeChain.size() == 2u){
                        if(!seenScopeCases.insert(ScopeCaseKey{ sc.matchExpr->scopeChain[0], sc.matchExpr->scopeChain[1] }).second)
                            isDup = true;
                    }
                    if(!isDup && !stmt.lowerSwitchToIfChain && sc.matchExpr->kind != ExprKind::StringLiteral){
                        i64 curConst = 0;
                        if(TryEvaluateExprConstant(sc.matchExpr, m_symbols, 0u, nullptr, curConst)){
                            const u8 curIsBool = (sc.matchExpr->kind == ExprKind::BoolLiteral) ? 1u : 0u;
                            if(!seenConstCases.insert(ConstCaseKey{ curConst, curIsBool }).second)
                                isDup = true;
                        }
                    }
                    if(isDup){
                        reportError(errors, sc.matchExpr->span, "duplicate 'case' value in 'switch' statement");
                        ok = false;
                    }
                }
                else{
                    for(usize j = 0u; j < i; ++j){
                        const SwitchCase& prevSc = stmt.switchCases[j];
                        if(prevSc.isDefault || !prevSc.matchExpr)
                            continue;
                        b8 isDup = false;
                        if(prevSc.matchExpr->kind == sc.matchExpr->kind){
                            if(IsLiteralExprKind(sc.matchExpr->kind) || sc.matchExpr->kind == ExprKind::Identifier){
                                isDup = (prevSc.matchExpr->text == sc.matchExpr->text);
                            }
                            else if(sc.matchExpr->kind == ExprKind::ScopeAccess && prevSc.matchExpr->scopeChain.size() == 2u && sc.matchExpr->scopeChain.size() == 2u){
                                isDup = (prevSc.matchExpr->scopeChain[0] == sc.matchExpr->scopeChain[0]
                                    && prevSc.matchExpr->scopeChain[1] == sc.matchExpr->scopeChain[1]);
                            }
                        }
                        if(!isDup && !stmt.lowerSwitchToIfChain && sc.matchExpr->kind != ExprKind::StringLiteral && prevSc.matchExpr->kind != ExprKind::StringLiteral){
                            i64 prevConst = 0;
                            i64 curConst = 0;
                            if(TryEvaluateExprConstant(prevSc.matchExpr, m_symbols, 0u, nullptr, prevConst) && TryEvaluateExprConstant(sc.matchExpr, m_symbols, 0u, nullptr, curConst)){
                                const b8 prevIsBool = (prevSc.matchExpr->kind == ExprKind::BoolLiteral);
                                const b8 curIsBool = (sc.matchExpr->kind == ExprKind::BoolLiteral);
                                if(prevIsBool == curIsBool && prevConst == curConst)
                                    isDup = true;
                            }
                        }
                        if(isDup){
                            reportError(errors, sc.matchExpr->span, "duplicate 'case' value in 'switch' statement");
                            ok = false;
                            break;
                        }
                    }
                }
            }
            if(!checkStatementList(ownerClass, method, sc.statements, scope, errors))
                ok = false;
        }
        --m_switchDepth;
        break;
    }
    case StmtKind::ForRange:
    case StmtKind::ParallelForRange:{
        const b8 isPar = (stmt.kind == StmtKind::ParallelForRange);
        if(isPar)
            method.usesTaskScope = true;
        if(!stmt.name.empty() && FindScopedVar(scope, stmt.name)){
            reportError(errors, stmt.span, "duplicate variable or parameter name in scope");
            ok = false;
        }
        if(stmt.expr && !checkExpr(ownerClass, scope, stmt.rangeMode == ParamPassingMode::Mut || stmt.rangeMode == ParamPassingMode::Out, method, *stmt.expr, errors))
            ok = false;
        const TypeRef* elemTypeRef = nullptr;
        MStringView resolvedElemName;
        if(stmt.varType){
            if(stmt.expr){
                const TypeRef* containerType = inferExprTypeRef(ownerClass, &method, *stmt.expr, scope);
                if(isPar && containerType){
                    const MStringView containerBaseName = m_symbols.resolveBaseTypeName(containerType->name);
                    if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(containerBaseName); genericInfo && genericInfo->isNonRandomAccessContainer){
                        reportError(errors, stmt.span, "range-based 'parallel_for' requires a random-access indexable container (such as 'Vector', 'Array', or 'Span')");
                        ok = false;
                    }
                }
                if(containerType && !containerType->templateArgs.empty() && containerType->templateArgs[0].type){
                    elemTypeRef = m_symbols.unwrapTypeAlias(containerType->templateArgs[0].type);
                    if(elemTypeRef){
                        if(stmt.rangeMode == ParamPassingMode::Mut && m_symbols.resolveRefMode(elemTypeRef) == ParamPassingMode::In){
                            reportError(errors, stmt.span, "cannot iterate with 'mut' over a container of read-only 'in' references");
                            ok = false;
                        }
                        resolvedElemName = m_symbols.resolveBaseTypeName(elemTypeRef->name);
                        if(stmt.varType->isAuto){
                            if(elemTypeRef->templateArgs.empty() && !elemTypeRef->isFuncType && SymbolTable::IsSimdType(resolvedElemName)){
                                stmt.varType->isAuto = false;
                                stmt.varType->name = resolvedElemName;
                            }
                        }
                        else if(elemTypeRef->refMode != ParamPassingMode::None && stmt.varType->refMode == ParamPassingMode::None){
                            stmt.varType->refMode = elemTypeRef->refMode;
                        }
                    }
                }
            }
            if(!checkTypeRef(*stmt.varType, ownerClass, &method, errors))
                ok = false;
        }
        const usize saved = scope.size();
        ScopedVarInfo loopVar;
        loopVar.name = stmt.name;
        loopVar.type = elemTypeRef ? elemTypeRef : stmt.varType;
        loopVar.inferredTypeName = resolvedElemName;
        loopVar.mode = stmt.rangeMode;
        loopVar.isConst = (stmt.rangeMode == ParamPassingMode::In);
        if(stmt.expr){
            const MStringView collection = inferExprBaseType(ownerClass, &method, *stmt.expr, scope);
            if(const auto* owner = BorrowLifetimeAnalyzer(*this).localReferenceOwner(ownerClass, method, *stmt.expr, scope, !m_symbols.isBorrowViewType(collection)))
                loopVar.referenceOwnerName = owner->name;
        }
        loopVar.isParam = true;
        loopVar.retainsBorrow = true;
        scope.push_back(loopVar);
        if(!checkLoopOrParallelBody(isPar))
            ok = false;
        while(scope.size() > saved)
            scope.pop_back();
        break;
    }
    case StmtKind::ForIndex:
    case StmtKind::ParallelForIndex:{
        const b8 isPar = (stmt.kind == StmtKind::ParallelForIndex);
        if(isPar){
            method.usesTaskScope = true;
            const b8 validInit = stmt.initStmt && stmt.initStmt->kind == StmtKind::VarDecl && (stmt.initStmt->expr != nullptr || stmt.initStmt->isCtorInit);
            const b8 validCond = stmt.condition && stmt.condition->kind == ExprKind::Binary
                && (stmt.condition->op == TokenType::Less || stmt.condition->op == TokenType::LessEqual)
                && stmt.condition->lhs != nullptr
                && stmt.condition->lhs->kind == ExprKind::Identifier
                && stmt.initStmt != nullptr
                && stmt.condition->lhs->text == stmt.initStmt->name
                && stmt.condition->rhs != nullptr;
            b8 validStep = false;
            if(stmt.stepExpr && stmt.initStmt){
                const MStringView idxName = stmt.initStmt->name;
                if(stmt.stepExpr->kind == ExprKind::Unary && stmt.stepExpr->op == TokenType::PlusPlus && stmt.stepExpr->lhs && stmt.stepExpr->lhs->kind == ExprKind::Identifier && stmt.stepExpr->lhs->text == idxName){
                    validStep = true;
                }
                else if(stmt.stepExpr->kind == ExprKind::Binary && stmt.stepExpr->lhs && stmt.stepExpr->lhs->kind == ExprKind::Identifier && stmt.stepExpr->lhs->text == idxName && stmt.stepExpr->rhs){
                    const Expr* stepAmountExpr = nullptr;
                    if(stmt.stepExpr->op == TokenType::PlusEqual){
                        stepAmountExpr = stmt.stepExpr->rhs;
                    }
                    else if(stmt.stepExpr->op == TokenType::Equal && stmt.stepExpr->rhs->kind == ExprKind::Binary && stmt.stepExpr->rhs->op == TokenType::Plus && stmt.stepExpr->rhs->lhs && stmt.stepExpr->rhs->rhs){
                        if(stmt.stepExpr->rhs->lhs->kind == ExprKind::Identifier && stmt.stepExpr->rhs->lhs->text == idxName)
                            stepAmountExpr = stmt.stepExpr->rhs->rhs;
                        else if(stmt.stepExpr->rhs->rhs->kind == ExprKind::Identifier && stmt.stepExpr->rhs->rhs->text == idxName)
                            stepAmountExpr = stmt.stepExpr->rhs->lhs;
                    }
                    if(stepAmountExpr){
                        i64 constStep = 1;
                        validStep = !TryEvaluateExprConstant(stepAmountExpr, m_symbols, 0u, nullptr, constStep) || constStep > 0;
                    }
                }
            }
            if(!validInit || !validCond || !validStep){
                reportError(errors, stmt.span, "indexed 'parallel_for' requires canonical bounds ('parallel_for(usize i = start; i < end; ++i)')");
                ok = false;
            }
        }
        const usize saved = scope.size();
        if(stmt.initStmt && !checkStatement(ownerClass, method, *stmt.initStmt, scope, errors))
            ok = false;
        if(isPar && saved < scope.size()){
            const MStringView idxType = resolveScopedVarBaseType(scope[saved]);
            if(!idxType.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idxType) && !FindTemplateParam(ownerClass, &method, idxType)){
                reportError(errors, stmt.span, "indexed 'parallel_for' requires an integer loop variable type");
                ok = false;
            }
        }
        if(isPar)
            ++m_parallelDepth;
        if(stmt.condition && !checkExpr(ownerClass, scope, false, method, *stmt.condition, errors))
            ok = false;
        if(stmt.stepExpr && !checkExpr(ownerClass, scope, false, method, *stmt.stepExpr, errors))
            ok = false;
        if(isPar)
            --m_parallelDepth;
        if(isPar){
            for(usize i = saved; i < scope.size(); ++i)
                scope[i].isConst = true;
        }
        if(!checkLoopOrParallelBody(isPar))
            ok = false;
        while(scope.size() > saved)
            scope.pop_back();
        break;
    }
    case StmtKind::While:
    case StmtKind::DoWhile:{
        if(stmt.condition && !checkExpr(ownerClass, scope, false, method, *stmt.condition, errors))
            ok = false;
        ++m_loopDepth;
        if(!checkStatementList(ownerClass, method, stmt.statements, scope, errors))
            ok = false;
        --m_loopDepth;
        break;
    }
    case StmtKind::GpuFor:{
        if(m_inGpuContext){
            reportError(errors, stmt.span, "cannot launch 'gpu_for' from inside a GPU kernel or shader");
            ok = false;
            break;
        }
        if(!m_activeUnit || !stmt.gpuCommandExpr){
            ok = false;
            break;
        }
        if(!checkExpr(ownerClass, scope, true, method, *stmt.gpuCommandExpr, errors))
            ok = false;

        const u8 dim = stmt.effectiveGpuForDim();
        MVector<MStringView> axisNames(m_arena);
        Array<TypeRef*, 3u> axisIdxTypeRefs{};
        Array<MStringView, 3u> axisIdxBases{};
        MVector<ScopedVarInfo> gpuScope(m_arena);

        for(u8 axis = 0u; axis < dim; ++axis){
            Stmt* initStmt = stmt.gpuForInitStmts[axis];
            Expr* condExpr = stmt.gpuForConditions[axis];
            Expr* stepExpr = stmt.gpuForStepExprs[axis];
            const MStringView idxName = initStmt ? initStmt->name : MStringView{};
            if(!initStmt || initStmt->kind != StmtKind::VarDecl || idxName.empty() || !initStmt->varType || !initStmt->expr){
                reportError(errors, stmt.span, "'gpu_for' requires a loop initializer ('u32 i = start; i < count; ++i' or 'i += stride')");
                ok = false;
                continue;
            }
            if(FindScopedVar(scope, idxName) || ContainsStringView(axisNames, idxName)){
                reportError(errors, initStmt->span, "duplicate variable or parameter name in scope");
                ok = false;
            }
            axisNames.push_back(idxName);

            if(initStmt->expr && !checkExpr(ownerClass, scope, false, method, *initStmt->expr, errors))
                ok = false;
            const MStringView startBase = initStmt->expr ? inferExprBaseType(ownerClass, &method, *initStmt->expr, scope) : MStringView{};
            if(!startBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(startBase)){
                reportError(errors, initStmt->expr->span, "'gpu_for' start expression must have an integer scalar type");
                ok = false;
            }
            i64 initConstVal = -1;
            const b8 initIsZero = TryEvaluateExprConstant(initStmt->expr, m_symbols, 0u, nullptr, initConstVal) && initConstVal == 0;
            stmt.gpuForStarts[axis] = initStmt->expr;
            stmt.gpuForNeedsStartParam[axis] = !initIsZero;

            TypeRef* idxTypeRef = initStmt->varType;
            if(idxTypeRef->isAuto){
                const TypeRef* deduced = inferExprTypeRef(ownerClass, &method, *initStmt->expr, scope);
                if(deduced){
                    idxTypeRef = CloneTypeRef(m_arena, deduced);
                }
                else{
                    idxTypeRef = AllocateAstNode<TypeRef>(m_arena);
                    idxTypeRef->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                    idxTypeRef->span = initStmt->span;
                }
                initStmt->inferredAutoType = idxTypeRef;
            }
            else if(!checkTypeRef(*idxTypeRef, ownerClass, &method, errors)){
                ok = false;
            }
            const TypeRef* idxUnwrapped = m_symbols.unwrapTypeAlias(idxTypeRef);
            const MStringView idxBase = m_symbols.resolveBaseTypeName(idxUnwrapped ? idxUnwrapped->name : idxTypeRef->name);
            if(!idxBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idxBase)){
                reportError(errors, initStmt->span, "'gpu_for' loop variable must have an integer scalar type");
                ok = false;
            }
            axisIdxTypeRefs[axis] = idxTypeRef;
            axisIdxBases[axis] = idxBase;

            const b8 validCond = condExpr
                && condExpr->kind == ExprKind::Binary
                && (condExpr->op == TokenType::Less || condExpr->op == TokenType::LessEqual)
                && condExpr->lhs != nullptr
                && condExpr->lhs->kind == ExprKind::Identifier
                && condExpr->lhs->text == idxName
                && condExpr->rhs != nullptr;
            if(!validCond){
                reportError(errors, condExpr ? condExpr->span : stmt.span, "'gpu_for' condition must be '<index> < <count>' or '<index> <= <last>'");
                ok = false;
            }
            else{
                stmt.gpuForInclusiveBound[axis] = (condExpr->op == TokenType::LessEqual);
                stmt.gpuForCounts[axis] = condExpr->rhs;
                if(!checkExpr(ownerClass, scope, false, method, *condExpr->rhs, errors))
                    ok = false;
                const MStringView cntBase = inferExprBaseType(ownerClass, &method, *condExpr->rhs, scope);
                if(!cntBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(cntBase)){
                    reportError(errors, condExpr->rhs->span, "'gpu_for' bound must be an integer scalar");
                    ok = false;
                }
            }

            const b8 isIncStep = stepExpr
                && stepExpr->kind == ExprKind::Unary
                && stepExpr->op == TokenType::PlusPlus
                && stepExpr->lhs != nullptr
                && stepExpr->lhs->kind == ExprKind::Identifier
                && stepExpr->lhs->text == idxName;
            const b8 isPlusEqStep = stepExpr
                && stepExpr->kind == ExprKind::Binary
                && stepExpr->op == TokenType::PlusEqual
                && stepExpr->lhs != nullptr
                && stepExpr->lhs->kind == ExprKind::Identifier
                && stepExpr->lhs->text == idxName
                && stepExpr->rhs != nullptr;
            if(!isIncStep && !isPlusEqStep){
                reportError(errors, stepExpr ? stepExpr->span : stmt.span, "'gpu_for' step must be '++<index>', '<index>++', or '<index> += <stride>'");
                ok = false;
            }
            else if(isPlusEqStep){
                if(!checkExpr(ownerClass, scope, false, method, *stepExpr->rhs, errors))
                    ok = false;
                const MStringView stepBase = inferExprBaseType(ownerClass, &method, *stepExpr->rhs, scope);
                if(!stepBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(stepBase)){
                    reportError(errors, stepExpr->rhs->span, "'gpu_for' stride must have an integer scalar type");
                    ok = false;
                }
                i64 stepConstVal = -1;
                if(TryEvaluateExprConstant(stepExpr->rhs, m_symbols, 0u, nullptr, stepConstVal)){
                    if(stepConstVal <= 0){
                        reportError(errors, stepExpr->rhs->span, "'gpu_for' stride must be a positive integer");
                        ok = false;
                    }
                    else if(stepConstVal != 1){
                        stmt.gpuForSteps[axis] = stepExpr->rhs;
                        stmt.gpuForNeedsStepParam[axis] = true;
                    }
                }
                else{
                    stmt.gpuForSteps[axis] = stepExpr->rhs;
                    stmt.gpuForNeedsStepParam[axis] = true;
                }
            }

            ScopedVarInfo idxVar;
            idxVar.name = idxName;
            idxVar.type = idxTypeRef;
            idxVar.inferredTypeName = idxBase;
            idxVar.isConst = true;
            gpuScope.push_back(idxVar);
        }

        if(stmt.hasGpuNumThreads){
            if(!validateThreadgroupDimensions(stmt.gpuNumThreads, stmt.span, errors))
                ok = false;
        }

        if(stmt.hasGpuCpuThreshold && stmt.gpuCpuThresholdExpr){
            if(stmt.gpuCpuThresholdParallel)
                method.usesTaskScope = true;
            Expr* const threshExpr = stmt.gpuCpuThresholdExpr;
            if(threshExpr->kind == ExprKind::Identifier
                && ownerClass
                && !FindScopedVar(scope, threshExpr->text)
                && SymbolTable::FindClassField(*ownerClass, threshExpr->text))
            {
                threshExpr->kind = ExprKind::ThisMember;
            }
            if(!checkExpr(ownerClass, scope, false, method, *threshExpr, errors))
                ok = false;
            const MStringView threshBase = inferExprBaseType(ownerClass, &method, *threshExpr, scope);
            if(!threshBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(threshBase)){
                reportError(errors, threshExpr->span, "'[cpu_threshold(...)]' value must be an integer scalar");
                ok = false;
            }
        }

        MVector<__hidden_adhd_adhd_stmt::GpuForCaptureInfo> captures(m_arena);
        MVector<__hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo> capturedMethods(m_arena);
        __hidden_adhd_adhd_stmt::GpuForCaptureCollector collector(
            m_arena,
            *this,
            m_symbols,
            ownerClass,
            method,
            isThisConstInScope(method, scope),
            scope,
            Span<const MStringView>(axisNames.data(), axisNames.size()),
            captures,
            capturedMethods
        );
        collector.scanStmtList(stmt.statements);
        if(collector.sawThisCapture){
            reportError(errors, collector.firstThisSpan, "'gpu_for' cannot capture bare 'this' or unsupported class methods; access fields as 'this.<field>'");
            ok = false;
        }
        if(collector.sawNonConstMethodCall){
            reportError(errors, collector.nonConstMethodSpan, "cannot call non-'const' method on 'this' inside a 'const' method");
            ok = false;
        }
        if(collector.sawNestedGpuFor){
            reportError(errors, collector.nestedGpuForSpan, "nested 'gpu_for' is not supported");
            ok = false;
        }

        const usize gpuForId = m_gpuForCounter++;
        MethodDecl* kernel = AllocateAstNode<MethodDecl>(m_arena);
        const MString kernelNameStr = ShaderMetadataExtractor::FormatGpuForKernelName(
            m_arena,
            ownerClass ? ownerClass->name : MStringView{},
            method.name,
            stmt.span,
            gpuForId
        );
        kernel->name = InternArenaString(m_arena, MStringView(kernelNameStr.data(), kernelNameStr.size()));
        kernel->span = stmt.span;
        kernel->hasBody = true;
        kernel->isGpuKernel = true;
        kernel->gpuKernelDim = dim;
        kernel->shaderStage = "compute";
        kernel->hasNumThreads = true;
        kernel->numThreads = stmt.gpuNumThreads;
        kernel->isGpuReachable = true;
        kernel->isGpuOnly = true;
        kernel->returnType = AllocateAstNode<TypeRef>(m_arena);
        kernel->returnType->name = BuiltinTypeSemantics::VoidTypeName();
        kernel->returnType->span = stmt.span;

        stmt.arguments.clear();
        stmt.gpuForArgAdaptKind.clear();
        b8 sawNonDualHandleCapture = false;
        MVector<ParamDecl> capturedFieldParams(m_arena);

        for(const __hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
            if(!cap.outerVar && !cap.ownerField)
                continue;

            const TypeRef* rawCapType = nullptr;
            MStringView capBase;
            b8 outerReadOnly = false;
            if(cap.outerVar){
                capBase = resolveScopedVarBaseType(*cap.outerVar);
                rawCapType = cap.outerVar->type;
                outerReadOnly = (cap.outerVar->isConst || cap.outerVar->mode == ParamPassingMode::In);
            }
            else{
                rawCapType = cap.ownerField->type;
                if(rawCapType){
                    const TypeRef* fu = m_symbols.unwrapTypeAlias(rawCapType);
                    capBase = m_symbols.resolveBaseTypeName(fu ? fu->name : rawCapType->name);
                }
                const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(rawCapType);
                if(fieldRefMode != ParamPassingMode::None)
                    outerReadOnly = (fieldRefMode == ParamPassingMode::In);
                else
                    outerReadOnly = isThisConstInScope(method, scope);
            }

            if(!rawCapType && !capBase.empty()){
                TypeRef* synthRawCapType = AllocateAstNode<TypeRef>(m_arena);
                synthRawCapType->name = capBase;
                synthRawCapType->span = stmt.span;
                rawCapType = synthRawCapType;
            }
            if(!rawCapType){
                reportError(errors, stmt.span, "cannot deduce captured variable type in 'gpu_for'");
                ok = false;
                continue;
            }

            const TypeRef* capUnwrapped = m_symbols.unwrapTypeAlias(rawCapType);
            const MStringView effCapBase = capUnwrapped ? m_symbols.resolveBaseTypeName(capUnwrapped->name) : capBase;
            const b8 isDualSpan = BuiltinTypeSemantics::IsGpuDualSpanTypeName(effCapBase);
            const b8 isOwnedDualSpan = BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(effCapBase);
            const b8 isDualRaw = BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(effCapBase);
            const b8 isOwnedDualRaw = BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(effCapBase);
            const b8 isOwnedDualTex2D = BuiltinTypeSemantics::IsGpuOwnedDualTexture2DTypeName(effCapBase);
            const b8 isOwnedDualTex3D = BuiltinTypeSemantics::IsGpuOwnedDualTexture3DTypeName(effCapBase);
            const b8 isOwnedDualTex2DArray = BuiltinTypeSemantics::IsGpuOwnedDualTexture2DArrayTypeName(effCapBase);
            const b8 isOwnedDualTex = isOwnedDualTex2D || isOwnedDualTex3D || isOwnedDualTex2DArray;
            const b8 hasGpuHandleCapture = capUnwrapped && GpuPartitionAnalyzer::ContainsGpuHandleField(*capUnwrapped, m_symbols, false);
            const b8 isAutoStageHostSpan = !cap.mutated
                && !hasGpuHandleCapture
                && (effCapBase == "Span" || effCapBase == "Vector" || effCapBase == "Array" || effCapBase == "FixedVector");

            TypeRef* kernelParamType = nullptr;
            MStringView kernelParamBase = effCapBase;
            u8 adaptKind = GpuForArgAdaptKind::None;
            if(isDualSpan || isOwnedDualSpan){
                if(!capUnwrapped || capUnwrapped->templateArgs.size() != 1u || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, isOwnedDualSpan ? "'GpuOwnedDualBuffer<T>' requires exactly 1 element type argument" : "'GpuDualSpan<T>' requires exactly 1 element type argument");
                    ok = false;
                    continue;
                }
                TypeRef* unwrappedGpuSpan = AllocateAstNode<TypeRef>(m_arena);
                unwrappedGpuSpan->name = "GpuSpan";
                unwrappedGpuSpan->span = stmt.span;
                unwrappedGpuSpan->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedGpuSpan;
                kernelParamBase = "GpuSpan";
                if(isOwnedDualSpan)
                    adaptKind = cap.mutated ? GpuForArgAdaptKind::OwnedDualSpanWrite : GpuForArgAdaptKind::OwnedDualSpanRead;
                else
                    adaptKind = GpuForArgAdaptKind::DualSpan;
            }
            else if(isDualRaw || isOwnedDualRaw){
                TypeRef* unwrappedRaw = AllocateAstNode<TypeRef>(m_arena);
                unwrappedRaw->name = cap.mutated ? MStringView("GpuRWRawBuffer") : MStringView("GpuRawBuffer");
                unwrappedRaw->span = stmt.span;
                kernelParamType = unwrappedRaw;
                kernelParamBase = unwrappedRaw->name;
                if(isOwnedDualRaw)
                    adaptKind = cap.mutated ? GpuForArgAdaptKind::OwnedDualRawWrite : GpuForArgAdaptKind::OwnedDualRawRead;
                else
                    adaptKind = cap.mutated ? GpuForArgAdaptKind::DualRawWrite : GpuForArgAdaptKind::DualRawRead;
            }
            else if(isOwnedDualTex){
                if(!capUnwrapped || capUnwrapped->templateArgs.size() != 1u || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, "dual owned texture requires exactly 1 texel type argument");
                    ok = false;
                    continue;
                }
                MStringView targetTexName = cap.mutated ? MStringView("GpuRWTexture2D") : MStringView("GpuTexture2D");
                if(isOwnedDualTex3D)
                    targetTexName = cap.mutated ? MStringView("GpuRWTexture3D") : MStringView("GpuTexture3D");
                else if(isOwnedDualTex2DArray)
                    targetTexName = cap.mutated ? MStringView("GpuRWTexture2DArray") : MStringView("GpuTexture2DArray");
                TypeRef* unwrappedTex = AllocateAstNode<TypeRef>(m_arena);
                unwrappedTex->name = targetTexName;
                unwrappedTex->span = stmt.span;
                unwrappedTex->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedTex;
                kernelParamBase = targetTexName;
                adaptKind = cap.mutated ? GpuForArgAdaptKind::OwnedDualTextureWrite : GpuForArgAdaptKind::OwnedDualTextureRead;
            }
            else if(isAutoStageHostSpan){
                if(!capUnwrapped || capUnwrapped->templateArgs.empty() || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, "captured host container requires an element type argument");
                    ok = false;
                    continue;
                }
                TypeRef* unwrappedGpuSpan = AllocateAstNode<TypeRef>(m_arena);
                unwrappedGpuSpan->name = "GpuSpan";
                unwrappedGpuSpan->span = stmt.span;
                unwrappedGpuSpan->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedGpuSpan;
                kernelParamBase = "GpuSpan";
                adaptKind = GpuForArgAdaptKind::AutoStageSpan;
            }
            else{
                kernelParamType = CloneTypeRef(m_arena, rawCapType);
            }

            ParamPassingMode::Enum capMode = ParamPassingMode::In;
            const GpuHandleKind::Enum capHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(kernelParamBase);
            const b8 hasWritableHandle = BuiltinTypeSemantics::IsGpuWritableHandleKind(capHandleKind)
                || (capHandleKind == GpuHandleKind::None && kernelParamType && GpuPartitionAnalyzer::ContainsGpuHandleField(*kernelParamType, m_symbols, true));
            if(hasWritableHandle){
                if(cap.mutated){
                    if(outerReadOnly){
                        reportError(errors, stmt.span, "cannot mutate read-only GPU buffer or texture inside 'gpu_for'");
                        ok = false;
                    }
                    else{
                        capMode = ParamPassingMode::Mut;
                    }
                }
            }
            else if(cap.mutated){
                reportError(errors, stmt.span, "'gpu_for' cannot mutate captured CPU variable; write results to a mutable 'GpuSpan<T>', 'GpuDualSpan<T>', 'GpuOwnedDualBuffer<T>', 'GpuBuffer<T>', or 'GpuRWTexture*<T>'");
                ok = false;
            }

            if(!isDualSpan && !isOwnedDualSpan && !isDualRaw && !isOwnedDualRaw && !isOwnedDualTex && !isAutoStageHostSpan
                && (capHandleKind != GpuHandleKind::None || GpuPartitionAnalyzer::ContainsGpuHandleField(*kernelParamType, m_symbols, false)))
            {
                sawNonDualHandleCapture = true;
            }

            MStringView paramErr;
            if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*kernelParamType, capMode, m_symbols, paramErr)){
                reportError(errors, stmt.span, paramErr);
                ok = false;
            }

            const MStringView paramName = cap.rewrittenName;
            ParamDecl kp;
            kp.mode = capMode;
            kp.type = kernelParamType;
            kp.name = paramName;
            kp.span = stmt.span;
            kernel->params.push_back(kp);

            if(cap.ownerField)
                capturedFieldParams.push_back(kp);

            ScopedVarInfo gvar;
            gvar.name = paramName;
            gvar.type = kernelParamType;
            gvar.inferredTypeName = kernelParamBase;
            gvar.mode = capMode;
            gvar.isConst = (capMode == ParamPassingMode::In);
            gvar.isParam = true;
            gpuScope.push_back(gvar);

            Expr* passArg = AllocateAstNode<Expr>(m_arena);
            passArg->kind = cap.ownerField ? ExprKind::ThisMember : ExprKind::Identifier;
            passArg->text = cap.ownerField ? cap.ownerField->name : cap.outerVar->name;
            passArg->span = stmt.span;
            passArg->isMutArg = (capMode == ParamPassingMode::Mut);
            if(!checkExpr(ownerClass, scope, passArg->isMutArg, method, *passArg, errors))
                ok = false;
            stmt.arguments.push_back(passArg);
            stmt.gpuForArgAdaptKind.push_back(adaptKind);
        }

        if(stmt.hasGpuCpuThreshold && sawNonDualHandleCapture){
            reportError(errors, stmt.span, "'[cpu_threshold(...)]' on 'gpu_for' requires all captured GPU buffers to use 'GpuDualSpan<T>', 'GpuOwnedDualBuffer<T>', 'GpuDualRawBuffer', or 'GpuOwnedDualRawBuffer'");
            ok = false;
        }

        MVector<MethodDecl*> synthesizedHelpers(m_arena);
        if(!capturedMethods.empty()){
            const auto appendDec = [](MString& dst, usize val){
                char buf[32];
                usize len = 0u;
                do{
                    buf[len++] = static_cast<char>('0' + (val % 10u));
                    val /= 10u;
                }while(val != 0u);
                while(len > 0u)
                    dst.push_back(buf[--len]);
            };

            for(usize mi = 0u; mi < capturedMethods.size(); ++mi){
                MethodDecl* const cm = capturedMethods[mi].method;
                if(!cm)
                    continue;
                cm->isCapturedByGpuFor = true;
                MString helperName("__adhd_gf_m_", m_arena);
                appendDec(helperName, gpuForId);
                helperName.push_back('_');
                appendDec(helperName, mi);
                helperName.push_back('_');
                helperName.append(cm->name.data(), cm->name.size());
                const MStringView internedHelper = InternArenaString(m_arena, MStringView(helperName.data(), helperName.size()));
                capturedMethods[mi].rewrittenName = internedHelper;

                MethodDecl* helper = AllocateAstNode<MethodDecl>(m_arena);
                helper->name = internedHelper;
                helper->span = cm->span;
                helper->hasBody = true;
                helper->isGpuReachable = true;
                helper->isGpuOnly = true;
                helper->isSynthesizedGpuHelper = true;
                helper->isInline = true;
                if(cm->returnType){
                    helper->returnType = __hidden_adhd_adhd_stmt::CloneTypeRefAst(m_arena, cm->returnType);
                }
                else{
                    helper->returnType = AllocateAstNode<TypeRef>(m_arena);
                    helper->returnType->name = BuiltinTypeSemantics::VoidTypeName();
                    helper->returnType->span = cm->span;
                }
                for(const ParamDecl& origParam : cm->params){
                    ParamDecl p = origParam;
                    p.type = __hidden_adhd_adhd_stmt::CloneTypeRefAst(m_arena, origParam.type);
                    helper->params.push_back(p);
                }
                for(const ParamDecl& fp : capturedFieldParams)
                    helper->params.push_back(fp);
                for(const Stmt* s : cm->body)
                    helper->body.push_back(s ? __hidden_adhd_adhd_stmt::CloneStmtAst(m_arena, *s) : nullptr);

                m_symbols.registerFreeFunction(helper);
                synthesizedHelpers.push_back(helper);
                m_synthesizedGpuKernels.push_back(helper);
            }
        }

        Array<MStringView, 3u> startParamNames{};
        Array<MStringView, 3u> stepParamNames{};
        const auto addSyntheticParam = [&](const MStringView prefix, const u8 axis, TypeRef* const axisType, const MStringView axisBase, MStringView& outName){
            MString nameBuf(prefix.data(), prefix.size(), m_arena);
            nameBuf.push_back(static_cast<MChar>('0' + axis));
            outName = InternArenaString(m_arena, MStringView(nameBuf.data(), nameBuf.size()));

            TypeRef* paramType = axisType ? axisType : AllocateAstNode<TypeRef>(m_arena);
            if(!axisType){
                paramType->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                paramType->span = stmt.span;
            }
            const MStringView paramBase = !axisBase.empty() ? axisBase : BuiltinTypeSemantics::UInt32ScalarTypeName();

            ParamDecl kp;
            kp.mode = ParamPassingMode::In;
            kp.type = paramType;
            kp.name = outName;
            kp.span = stmt.span;
            kernel->params.push_back(kp);

            ScopedVarInfo gvar;
            gvar.name = outName;
            gvar.type = paramType;
            gvar.inferredTypeName = paramBase;
            gvar.mode = ParamPassingMode::In;
            gvar.isConst = true;
            gvar.isParam = true;
            gpuScope.push_back(gvar);
        };
        for(u8 axis = 0u; axis < dim; ++axis){
            if(stmt.gpuForNeedsStartParam[axis] && stmt.gpuForStarts[axis])
                addSyntheticParam("__adhd_start_", axis, axisIdxTypeRefs[axis], axisIdxBases[axis], startParamNames[axis]);
            if(stmt.gpuForNeedsStepParam[axis] && stmt.gpuForSteps[axis])
                addSyntheticParam("__adhd_step_", axis, axisIdxTypeRefs[axis], axisIdxBases[axis], stepParamNames[axis]);
        }

        const b8 isOuterThisConst = isThisConstInScope(method, scope);
        auto rewriteCapturedFieldsInExpr = [&](const auto& self, const auto& stmtWalker, Expr& e, const MethodDecl& curMethod, const Span<const ScopedVarInfo> curScope) -> void{
            if(e.kind == ExprKind::Call && e.lhs && e.lhs->kind == ExprKind::ThisMember && !e.lhs->text.empty()){
                const usize origArgCount = e.arguments.size();
                MVector<const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo*> matchingMethods(m_arena);
                for(const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo& cm : capturedMethods){
                    if(cm.method && cm.method->name == e.lhs->text && cm.method->params.size() == origArgCount)
                        matchingMethods.push_back(&cm);
                }
                const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo* matchedMethod = nullptr;
                if(matchingMethods.size() == 1u){
                    matchedMethod = matchingMethods[0];
                }
                else if(matchingMethods.size() > 1u && ownerClass){
                    MVector<MStringView> argTypeNames(m_arena);
                    MVector<u8> argIsMut(m_arena);
                    buildCallArgHints(
                        ownerClass,
                        &curMethod,
                        Span<const Expr* const>(e.arguments.data(), e.arguments.size()),
                        curScope,
                        argTypeNames,
                        argIsMut
                    );
                    const MethodDecl* resolved = m_symbols.findClassMethod(
                        *ownerClass,
                        e.lhs->text,
                        &origArgCount,
                        isOuterThisConst,
                        false,
                        Span<const MStringView>(argTypeNames.data(), argTypeNames.size()),
                        Span<const u8>(argIsMut.data(), argIsMut.size())
                    );
                    for(const __hidden_adhd_adhd_stmt::GpuForCapturedMethodInfo* candidate : matchingMethods){
                        if(candidate->method == resolved){
                            matchedMethod = candidate;
                            break;
                        }
                    }
                    if(!matchedMethod)
                        matchedMethod = matchingMethods[0];
                }
                if(matchedMethod){
                    e.lhs->kind = ExprKind::Identifier;
                    e.lhs->text = matchedMethod->rewrittenName;
                    for(Expr* a : e.arguments){
                        if(a)
                            self(self, stmtWalker, *a, curMethod, curScope);
                    }
                    for(const ParamDecl& fp : capturedFieldParams){
                        Expr* extraArg = AllocateAstNode<Expr>(m_arena);
                        extraArg->kind = ExprKind::Identifier;
                        extraArg->text = fp.name;
                        extraArg->span = e.span;
                        extraArg->isMutArg = (fp.mode == ParamPassingMode::Mut);
                        e.arguments.push_back(extraArg);
                    }
                    return;
                }
            }
            if(e.kind == ExprKind::ThisMember){
                for(const __hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
                    if(cap.ownerField && cap.ownerField->name == e.text){
                        e.kind = ExprKind::Identifier;
                        e.text = cap.rewrittenName;
                        return;
                    }
                }
            }
            if(e.lhs)
                self(self, stmtWalker, *e.lhs, curMethod, curScope);
            if(e.rhs)
                self(self, stmtWalker, *e.rhs, curMethod, curScope);
            for(Expr* a : e.arguments){
                if(a)
                    self(self, stmtWalker, *a, curMethod, curScope);
            }
            if(e.kind == ExprKind::Lambda)
                stmtWalker(stmtWalker, e.lambdaBody, curMethod, curScope);
        };
        auto rewriteCapturedFieldsInStmtList = [&](const auto& self, const Span<Stmt* const> stmts, const MethodDecl& curMethod, const Span<const ScopedVarInfo> curScope) -> void{
            for(Stmt* s : stmts){
                if(!s || s->kind == StmtKind::GpuFor)
                    continue;
                if(s->expr)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->expr, curMethod, curScope);
                if(s->condition)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->condition, curMethod, curScope);
                if(s->stepExpr)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->stepExpr, curMethod, curScope);
                if(s->initStmt)
                    self(self, Span<Stmt* const>(&s->initStmt, 1u), curMethod, curScope);
                for(Expr* a : s->arguments){
                    if(a)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *a, curMethod, curScope);
                }
                self(self, s->statements, curMethod, curScope);
                self(self, s->elseStatements, curMethod, curScope);
                for(const SwitchCase& sc : s->switchCases){
                    if(sc.matchExpr)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *sc.matchExpr, curMethod, curScope);
                    self(self, sc.statements, curMethod, curScope);
                }
            }
        };
        MVector<MVector<ScopedVarInfo>> helperScopes(m_arena);
        helperScopes.reserve(synthesizedHelpers.size());
        for(MethodDecl* helper : synthesizedHelpers){
            helperScopes.emplace_back(m_arena);
            if(!helper)
                continue;
            MVector<ScopedVarInfo>& hScope = helperScopes.back();
            for(const ParamDecl& p : helper->params){
                ScopedVarInfo hv;
                hv.name = p.name;
                hv.type = p.type;
                if(p.type){
                    const TypeRef* unw = m_symbols.unwrapTypeAlias(p.type);
                    hv.inferredTypeName = m_symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
                }
                hv.mode = p.mode;
                hv.isConst = (p.mode == ParamPassingMode::In);
                hv.isParam = true;
                hScope.push_back(hv);
            }
            rewriteCapturedFieldsInStmtList(rewriteCapturedFieldsInStmtList, helper->body, *helper, Span<const ScopedVarInfo>(hScope.data(), hScope.size()));
        }
        rewriteCapturedFieldsInStmtList(rewriteCapturedFieldsInStmtList, stmt.statements, *kernel, Span<const ScopedVarInfo>(gpuScope.data(), gpuScope.size()));

        const b8 savedGpu = m_inGpuContext;
        const u32 savedLoop = m_loopDepth;
        const u32 savedSwitch = m_switchDepth;
        const b8 savedInLambda = m_inLambda;
        m_inGpuContext = true;
        m_loopDepth = 0u;
        m_switchDepth = 0u;
        m_inLambda = false;
        for(usize hi = 0u; hi < synthesizedHelpers.size(); ++hi){
            MethodDecl* helper = synthesizedHelpers[hi];
            if(!helper)
                continue;
            m_loopDepth = 0u;
            m_switchDepth = 0u;
            m_inLambda = false;
            if(!checkStatementList(nullptr, *helper, helper->body, helperScopes[hi], errors))
                ok = false;
        }
        auto rewriteOuterGpuForContinue = [&](const auto& self, const Span<Stmt* const> stmts)noexcept -> void{
            for(Stmt* s : stmts){
                if(!s)
                    continue;
                if(s->kind == StmtKind::Continue){
                    s->kind = StmtKind::Return;
                    s->expr = nullptr;
                    continue;
                }
                if(s->kind == StmtKind::Block || s->kind == StmtKind::If){
                    self(self, s->statements);
                    self(self, s->elseStatements);
                }
                else if(s->kind == StmtKind::Switch){
                    for(const SwitchCase& sc : s->switchCases)
                        self(self, sc.statements);
                }
            }
        };
        rewriteOuterGpuForContinue(rewriteOuterGpuForContinue, stmt.statements);

        m_loopDepth = 0u;
        m_switchDepth = 0u;
        m_inLambda = false;
        if(!checkStatementList(nullptr, *kernel, stmt.statements, gpuScope, errors))
            ok = false;
        m_inLambda = savedInLambda;
        m_switchDepth = savedSwitch;
        m_loopDepth = savedLoop;
        m_inGpuContext = savedGpu;

        static constexpr MStringView s_AxisComponentNames[3u] = { "x", "y", "z" };
        for(u8 axis = 0u; axis < dim && axis < axisNames.size(); ++axis){
            const Stmt* axisInitStmt = stmt.gpuForInitStmts[axis];
            const SourceSpan axisSpan = axisInitStmt ? axisInitStmt->span : stmt.span;

            Expr* gpuIdxIdent = AllocateAstNode<Expr>(m_arena);
            gpuIdxIdent->kind = ExprKind::Identifier;
            gpuIdxIdent->text = (dim == 1u) ? MStringView("GpuIndex") : (dim == 2u ? MStringView("GpuIndex2") : MStringView("GpuIndex3"));
            gpuIdxIdent->span = axisSpan;

            Expr* gpuIdxCall = AllocateAstNode<Expr>(m_arena);
            gpuIdxCall->kind = ExprKind::Call;
            gpuIdxCall->lhs = gpuIdxIdent;
            gpuIdxCall->isBuiltinCall = true;
            gpuIdxCall->span = axisSpan;

            Expr* rawIndexExpr = gpuIdxCall;
            if(dim >= 2u){
                Expr* compAccess = AllocateAstNode<Expr>(m_arena);
                compAccess->kind = ExprKind::MemberAccess;
                compAccess->lhs = gpuIdxCall;
                compAccess->text = s_AxisComponentNames[axis];
                compAccess->span = axisSpan;
                rawIndexExpr = compAccess;
            }

            if(axisIdxTypeRefs[axis] && axisIdxBases[axis] != BuiltinTypeSemantics::UInt32ScalarTypeName()){
                Expr* castExpr = AllocateAstNode<Expr>(m_arena);
                castExpr->kind = ExprKind::Cast;
                castExpr->targetType = axisIdxTypeRefs[axis];
                castExpr->lhs = rawIndexExpr;
                castExpr->span = axisSpan;
                rawIndexExpr = castExpr;
            }

            if(stmt.gpuForNeedsStepParam[axis] && !stepParamNames[axis].empty()){
                Expr* stepIdent = AllocateAstNode<Expr>(m_arena);
                stepIdent->kind = ExprKind::Identifier;
                stepIdent->text = stepParamNames[axis];
                stepIdent->span = axisSpan;

                Expr* scaled = AllocateAstNode<Expr>(m_arena);
                scaled->kind = ExprKind::Binary;
                scaled->op = TokenType::Star;
                scaled->text = "*";
                scaled->lhs = rawIndexExpr;
                scaled->rhs = stepIdent;
                scaled->span = axisSpan;
                rawIndexExpr = scaled;
            }

            if(stmt.gpuForNeedsStartParam[axis] && !startParamNames[axis].empty()){
                Expr* startIdent = AllocateAstNode<Expr>(m_arena);
                startIdent->kind = ExprKind::Identifier;
                startIdent->text = startParamNames[axis];
                startIdent->span = axisSpan;

                Expr* shifted = AllocateAstNode<Expr>(m_arena);
                shifted->kind = ExprKind::Binary;
                shifted->op = TokenType::Plus;
                shifted->text = "+";
                shifted->lhs = startIdent;
                shifted->rhs = rawIndexExpr;
                shifted->span = axisSpan;
                rawIndexExpr = shifted;
            }

            Stmt* idxDecl = AllocateAstNode<Stmt>(m_arena);
            idxDecl->kind = StmtKind::VarDecl;
            idxDecl->isConst = true;
            idxDecl->varType = axisIdxTypeRefs[axis];
            idxDecl->name = axisNames[axis];
            idxDecl->expr = rawIndexExpr;
            idxDecl->span = axisSpan;
            idxDecl->isSynthesizedAxisDecl = true;
            kernel->body.push_back(idxDecl);
        }
        for(Stmt* bodyStmt : stmt.statements){
            if(bodyStmt)
                kernel->body.push_back(bodyStmt);
        }

        if(stmt.hasGpuCpuThreshold && !GpuPartitionAnalyzer::SupportsCpuKernelRun(*kernel, m_symbols)){
            reportError(errors, stmt.span, "'[cpu_threshold(...)]' on 'gpu_for' body uses shader-only constructs and cannot execute on CPU");
            ok = false;
        }

        stmt.synthesizedGpuKernel = kernel;
        m_synthesizedGpuKernels.push_back(kernel);
        break;
    }
    case StmtKind::Diagnostic:{
        for(usize i = 0u; i < stmt.arguments.size(); ++i){
            Expr* arg = stmt.arguments[i];
            if(!arg)
                continue;
            if(!checkExpr(ownerClass, scope, false, method, *arg, errors))
                ok = false;
            const b8 isAfterCond = (stmt.diagnosticKind != DiagnosticKind::Assert) || (i >= 1u);
            if(isAfterCond)
                markStringToPathAdaptation(ownerClass, &method, scope, *arg);
            const b8 isFormatValue = stmt.diagnosticKind == DiagnosticKind::Assert ? i >= 2u : i >= 1u;
            if(isFormatValue){
                if(!inferExprTypeRef(ownerClass, &method, *arg, scope)){
                    const MStringView fmtType = inferExprBaseType(ownerClass, &method, *arg, scope);
                    if(!fmtType.empty()){
                        TypeRef* synthType = AllocateAstNode<TypeRef>(m_arena);
                        synthType->name = fmtType;
                        synthType->span = arg->span;
                        arg->cachedTypeRef = synthType;
                        arg->hasCachedTypeRef = true;
                    }
                }
                markFormatArgWrap(ownerClass, &method, *arg, scope, true);
            }
        }
        break;
    }
    default:
        break;
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

