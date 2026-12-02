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

[[nodiscard]] b8 IsCompoundOrAssignOp(const TokenType::Enum op)noexcept{
    switch(op){
    case TokenType::Equal:
    case TokenType::PlusEqual:
    case TokenType::MinusEqual:
    case TokenType::StarEqual:
    case TokenType::SlashEqual:
    case TokenType::PercentEqual:
    case TokenType::AmpersandEqual:
    case TokenType::PipeEqual:
    case TokenType::CaretEqual:
    case TokenType::LessLessEqual:
    case TokenType::GreaterGreaterEqual:
        return true;
    default:
        return false;
    }
}

[[nodiscard]] const Expr* ExtractRootIdent(const Expr* e)noexcept{
    while(e && (e->kind == ExprKind::MemberAccess || e->kind == ExprKind::Index))
        e = e->lhs;
    return (e && e->kind == ExprKind::Identifier) ? e : nullptr;
}

class GpuForCaptureCollector final{
public:
    GpuForCaptureCollector(
        MetaArena& arena,
        const SymbolTable& symbols,
        const ClassDecl* ownerClass,
        const Span<const ScopedVarInfo> outerScope,
        const Span<const MStringView> indexNames,
        MVector<GpuForCaptureInfo>& outCaptures
    )noexcept
        : m_arena(arena)
        , m_symbols(symbols)
        , m_ownerClass(ownerClass)
        , m_outerScope(outerScope)
        , m_captures(outCaptures)
        , m_localNames(arena)
    {
        for(const MStringView indexName : indexNames){
            if(!indexName.empty() && !ContainsStringView(m_localNames, indexName))
                m_localNames.push_back(indexName);
        }
    }

    b8 sawThisCapture = false;
    SourceSpan firstThisSpan{};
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
            if(IsCompoundOrAssignOp(expr.op)){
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
            if(expr.lhs){
                if(expr.lhs->kind == ExprKind::Identifier){
                    const usize argCount = expr.arguments.size();
                    freeCallee = m_symbols.findFreeFunction(expr.lhs->text, &argCount);
                    if(!freeCallee && FindOuterVar(expr.lhs->text))
                        scanExpr(*expr.lhs, false);
                }
                else{
                    const b8 isMutMemberCall = expr.lhs->kind == ExprKind::MemberAccess
                        && BuiltinTypeSemantics::IsGpuMutatingMethodName(expr.lhs->text);
                    scanExpr(*expr.lhs, isMutMemberCall);
                }
            }
            for(usize ai = 0u; ai < expr.arguments.size(); ++ai){
                const Expr* arg = expr.arguments[ai];
                if(!arg)
                    continue;
                b8 argMut = arg->isMutArg;
                if(freeCallee && ai < freeCallee->params.size()){
                    const ParamPassingMode::Enum pm = freeCallee->params[ai].mode;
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
        if(name.empty() || ContainsStringView(m_localNames, name))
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
    const SymbolTable& m_symbols;
    const ClassDecl* m_ownerClass = nullptr;
    Span<const ScopedVarInfo> m_outerScope;
    MVector<GpuForCaptureInfo>& m_captures;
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
        loopVar.type = elemTypeRef ? const_cast<TypeRef*>(elemTypeRef) : stmt.varType;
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
                    idxTypeRef = const_cast<TypeRef*>(deduced);
                }
                else{
                    idxTypeRef = AllocateAstNode<TypeRef>(m_arena);
                    idxTypeRef->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
                    idxTypeRef->span = initStmt->span;
                }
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
                && condExpr->op == TokenType::Less
                && condExpr->lhs != nullptr
                && condExpr->lhs->kind == ExprKind::Identifier
                && condExpr->lhs->text == idxName
                && condExpr->rhs != nullptr;
            if(!validCond){
                reportError(errors, condExpr ? condExpr->span : stmt.span, "'gpu_for' condition must be '<index> < <count>'");
                ok = false;
            }
            else{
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
        __hidden_adhd_adhd_stmt::GpuForCaptureCollector collector(m_arena, m_symbols, ownerClass, scope, Span<const MStringView>(axisNames.data(), axisNames.size()), captures);
        collector.scanStmtList(stmt.statements);
        if(collector.sawThisCapture){
            reportError(errors, collector.firstThisSpan, "'gpu_for' cannot capture bare 'this' or class methods; access fields as 'this.<field>'");
            ok = false;
        }
        if(collector.sawNestedGpuFor){
            reportError(errors, collector.nestedGpuForSpan, "nested 'gpu_for' is not supported");
            ok = false;
        }

        MethodDecl* kernel = AllocateAstNode<MethodDecl>(m_arena);
        const MString kernelNameStr = ShaderMetadataExtractor::FormatGpuForKernelName(
            m_arena,
            ownerClass ? ownerClass->name : MStringView{},
            method.name,
            stmt.span,
            m_gpuForCounter++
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
        stmt.gpuForArgIsDualSpan.clear();
        b8 sawNonDualHandleCapture = false;

        for(const __hidden_adhd_adhd_stmt::GpuForCaptureInfo& cap : captures){
            if(!cap.outerVar && !cap.ownerField)
                continue;

            TypeRef* rawCapType = nullptr;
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
                rawCapType = AllocateAstNode<TypeRef>(m_arena);
                rawCapType->name = capBase;
                rawCapType->span = stmt.span;
            }
            if(!rawCapType){
                reportError(errors, stmt.span, "cannot deduce captured variable type in 'gpu_for'");
                ok = false;
                continue;
            }

            const TypeRef* capUnwrapped = m_symbols.unwrapTypeAlias(rawCapType);
            const MStringView effCapBase = capUnwrapped ? m_symbols.resolveBaseTypeName(capUnwrapped->name) : capBase;
            const b8 isDualSpan = BuiltinTypeSemantics::IsGpuDualSpanTypeName(effCapBase);

            TypeRef* kernelParamType = rawCapType;
            MStringView kernelParamBase = effCapBase;
            if(isDualSpan){
                if(!capUnwrapped || capUnwrapped->templateArgs.size() != 1u || !capUnwrapped->templateArgs[0].type){
                    reportError(errors, stmt.span, "'GpuDualSpan<T>' requires exactly 1 element type argument");
                    ok = false;
                    continue;
                }
                TypeRef* unwrappedGpuSpan = AllocateAstNode<TypeRef>(m_arena);
                unwrappedGpuSpan->name = "GpuSpan";
                unwrappedGpuSpan->span = stmt.span;
                unwrappedGpuSpan->templateArgs.push_back(capUnwrapped->templateArgs[0]);
                kernelParamType = unwrappedGpuSpan;
                kernelParamBase = "GpuSpan";
            }

            ParamPassingMode::Enum capMode = ParamPassingMode::In;
            const GpuHandleKind::Enum capHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(kernelParamBase);
            if(BuiltinTypeSemantics::IsGpuWritableHandleKind(capHandleKind)){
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
                reportError(errors, stmt.span, "'gpu_for' cannot mutate captured CPU variable; write results to a mutable 'GpuSpan<T>', 'GpuDualSpan<T>', 'GpuBuffer<T>', or 'GpuRWTexture*<T>'");
                ok = false;
            }

            if(!isDualSpan && (capHandleKind != GpuHandleKind::None || GpuPartitionAnalyzer::ContainsGpuHandleField(*kernelParamType, m_symbols, false)))
                sawNonDualHandleCapture = true;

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
            stmt.gpuForArgIsDualSpan.push_back(isDualSpan ? 1u : 0u);
        }

        if(stmt.hasGpuCpuThreshold && sawNonDualHandleCapture){
            reportError(errors, stmt.span, "'[cpu_threshold(...)]' on 'gpu_for' requires all captured GPU buffers to use 'GpuDualSpan<T>'");
            ok = false;
        }

        Array<MStringView, 3u> startParamNames{};
        Array<MStringView, 3u> stepParamNames{};
        const auto addSyntheticU32Param = [&](const MStringView prefix, const u8 axis, MStringView& outName){
            MString nameBuf(prefix.data(), prefix.size(), m_arena);
            nameBuf.push_back(static_cast<MChar>('0' + axis));
            outName = InternArenaString(m_arena, MStringView(nameBuf.data(), nameBuf.size()));

            TypeRef* u32Type = AllocateAstNode<TypeRef>(m_arena);
            u32Type->name = BuiltinTypeSemantics::UInt32ScalarTypeName();
            u32Type->span = stmt.span;

            ParamDecl kp;
            kp.mode = ParamPassingMode::In;
            kp.type = u32Type;
            kp.name = outName;
            kp.span = stmt.span;
            kernel->params.push_back(kp);

            ScopedVarInfo gvar;
            gvar.name = outName;
            gvar.type = u32Type;
            gvar.inferredTypeName = BuiltinTypeSemantics::UInt32ScalarTypeName();
            gvar.mode = ParamPassingMode::In;
            gvar.isConst = true;
            gvar.isParam = true;
            gpuScope.push_back(gvar);
        };
        for(u8 axis = 0u; axis < dim; ++axis){
            if(stmt.gpuForNeedsStartParam[axis] && stmt.gpuForStarts[axis])
                addSyntheticU32Param("__adhd_start_", axis, startParamNames[axis]);
            if(stmt.gpuForNeedsStepParam[axis] && stmt.gpuForSteps[axis])
                addSyntheticU32Param("__adhd_step_", axis, stepParamNames[axis]);
        }

        auto rewriteCapturedFieldsInExpr = [&](const auto& self, const auto& stmtWalker, Expr& e) -> void{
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
                self(self, stmtWalker, *e.lhs);
            if(e.rhs)
                self(self, stmtWalker, *e.rhs);
            for(Expr* a : e.arguments){
                if(a)
                    self(self, stmtWalker, *a);
            }
            if(e.kind == ExprKind::Lambda)
                stmtWalker(stmtWalker, e.lambdaBody);
        };
        auto rewriteCapturedFieldsInStmtList = [&](const auto& self, const Span<Stmt* const> stmts) -> void{
            for(Stmt* s : stmts){
                if(!s || s->kind == StmtKind::GpuFor)
                    continue;
                if(s->expr)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->expr);
                if(s->condition)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->condition);
                if(s->stepExpr)
                    rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *s->stepExpr);
                if(s->initStmt)
                    self(self, Span<Stmt* const>(&s->initStmt, 1u));
                for(Expr* a : s->arguments){
                    if(a)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *a);
                }
                self(self, s->statements);
                self(self, s->elseStatements);
                for(const SwitchCase& sc : s->switchCases){
                    if(sc.matchExpr)
                        rewriteCapturedFieldsInExpr(rewriteCapturedFieldsInExpr, self, *sc.matchExpr);
                    self(self, sc.statements);
                }
            }
        };
        rewriteCapturedFieldsInStmtList(rewriteCapturedFieldsInStmtList, stmt.statements);

        const b8 savedGpu = m_inGpuContext;
        const u32 savedLoop = m_loopDepth;
        const u32 savedSwitch = m_switchDepth;
        const b8 savedInLambda = m_inLambda;
        m_inGpuContext = true;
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

            Expr* idxInitExpr = rawIndexExpr;
            if(axisIdxTypeRefs[axis] && axisIdxBases[axis] != BuiltinTypeSemantics::UInt32ScalarTypeName()){
                Expr* castExpr = AllocateAstNode<Expr>(m_arena);
                castExpr->kind = ExprKind::Cast;
                castExpr->targetType = axisIdxTypeRefs[axis];
                castExpr->lhs = rawIndexExpr;
                castExpr->span = axisSpan;
                idxInitExpr = castExpr;
            }

            Stmt* idxDecl = AllocateAstNode<Stmt>(m_arena);
            idxDecl->kind = StmtKind::VarDecl;
            idxDecl->isConst = true;
            idxDecl->varType = axisIdxTypeRefs[axis];
            idxDecl->name = axisNames[axis];
            idxDecl->expr = idxInitExpr;
            idxDecl->span = axisSpan;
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
            if(isFormatValue)
                markFormatArgWrap(ownerClass, &method, *arg, scope, true);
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

