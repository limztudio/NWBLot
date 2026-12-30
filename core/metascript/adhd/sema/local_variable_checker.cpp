// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "local_variable_checker.h"
#include "constructor_argument_checker.h"
#include "borrow_lifetime_analyzer.h"
#include "gpu_partition_analyzer.h"
#include "lambda_capture_analyzer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct LocalVariableChecker::CopyElisionAnalyzer final{
    struct StorageRoot final{
        b8 isValid = false;
        b8 isThis = false;
        b8 isImmutableChain = false;
        MStringView identName{};
        MStringView directThisField{};
    };

    [[nodiscard]] static b8 IsSharedOwnershipType(const MStringView baseName)noexcept{
        return baseName == "Shared" || baseName == "RefCountPtr";
    }

    [[nodiscard]] static b8 IsIndirectOwnershipType(const MStringView baseName)noexcept{
        return IsSharedOwnershipType(baseName) || baseName == "UniquePtr" || baseName == "NotNullUniquePtr";
    }

    [[nodiscard]] static b8 ExprMentionsLocalVar(const Expr* const expr, const MStringView varName)noexcept{
        if(!expr)
            return false;
        if(expr->kind == ExprKind::Identifier && expr->text == varName)
            return true;
        if(expr->kind == ExprKind::Lambda){
            for(const LambdaCapture& cap : expr->lambdaCaptures){
                if(!cap.isThisCapture && cap.name == varName)
                    return true;
            }
            for(const Stmt* s : expr->lambdaBody){
                if(StmtMentionsLocalVar(s, varName))
                    return true;
            }
        }
        if(expr->kind == ExprKind::ThisMember)
            return false;
        if(ExprMentionsLocalVar(expr->lhs, varName) || ExprMentionsLocalVar(expr->rhs, varName))
            return true;
        for(const Expr* arg : expr->arguments){
            if(ExprMentionsLocalVar(arg, varName))
                return true;
        }
        return false;
    }

    [[nodiscard]] static b8 StmtMentionsLocalVar(const Stmt* const stmt, const MStringView varName)noexcept{
        if(!stmt)
            return false;
        if(stmt->initStmt && StmtMentionsLocalVar(stmt->initStmt, varName))
            return true;
        if(ExprMentionsLocalVar(stmt->expr, varName)
            || ExprMentionsLocalVar(stmt->condition, varName)
            || ExprMentionsLocalVar(stmt->stepExpr, varName)
            || ExprMentionsLocalVar(stmt->gpuCommandExpr, varName)
            || ExprMentionsLocalVar(stmt->gpuForIndirectBuf, varName)
            || ExprMentionsLocalVar(stmt->gpuForIndirectOffset, varName)
            || ExprMentionsLocalVar(stmt->gpuForRangeExpr, varName)
            || ExprMentionsLocalVar(stmt->gpuCpuThresholdExpr, varName)
            || ExprMentionsLocalVar(stmt->gpuShaderVariantExpr, varName))
            return true;
        for(const Expr* arg : stmt->arguments){
            if(ExprMentionsLocalVar(arg, varName))
                return true;
        }
        for(const Stmt* initStmt : stmt->gpuForInitStmts){
            if(StmtMentionsLocalVar(initStmt, varName))
                return true;
        }
        for(const Expr* e : stmt->gpuForConditions){
            if(ExprMentionsLocalVar(e, varName))
                return true;
        }
        for(const Expr* e : stmt->gpuForStepExprs){
            if(ExprMentionsLocalVar(e, varName))
                return true;
        }
        for(const Expr* e : stmt->gpuForCounts){
            if(ExprMentionsLocalVar(e, varName))
                return true;
        }
        for(const Expr* e : stmt->gpuForStarts){
            if(ExprMentionsLocalVar(e, varName))
                return true;
        }
        for(const Expr* e : stmt->gpuForSteps){
            if(ExprMentionsLocalVar(e, varName))
                return true;
        }
        for(const Stmt* nested : stmt->statements){
            if(StmtMentionsLocalVar(nested, varName))
                return true;
        }
        for(const Stmt* nested : stmt->elseStatements){
            if(StmtMentionsLocalVar(nested, varName))
                return true;
        }
        for(const SwitchCase& sc : stmt->switchCases){
            if(ExprMentionsLocalVar(sc.matchExpr, varName))
                return true;
            for(const Stmt* nested : sc.statements){
                if(StmtMentionsLocalVar(nested, varName))
                    return true;
            }
        }
        return false;
    }

    [[nodiscard]] static usize FindLastUseStmtIndex(const Span<Stmt* const> remainingStatements, const MStringView varName)noexcept{
        for(usize i = remainingStatements.size(); i > 0u; --i){
            if(StmtMentionsLocalVar(remainingStatements[i - 1u], varName))
                return i - 1u;
        }
        return TypeChecker::s_InvalidStmtIndex;
    }

    [[nodiscard]] static b8 ExprCapturesVarInLambda(const Expr* const expr, const MStringView varName)noexcept{
        if(!expr)
            return false;
        if(expr->kind == ExprKind::Lambda){
            for(const LambdaCapture& cap : expr->lambdaCaptures){
                if(!cap.isThisCapture && cap.name == varName)
                    return true;
            }
            for(const Stmt* s : expr->lambdaBody){
                if(StmtCapturesVarInLambda(s, varName))
                    return true;
            }
        }
        if(ExprCapturesVarInLambda(expr->lhs, varName) || ExprCapturesVarInLambda(expr->rhs, varName))
            return true;
        for(const Expr* arg : expr->arguments){
            if(ExprCapturesVarInLambda(arg, varName))
                return true;
        }
        return false;
    }

    [[nodiscard]] static b8 StmtCapturesVarInLambda(const Stmt* const stmt, const MStringView varName)noexcept{
        if(!stmt)
            return false;
        if(stmt->initStmt && StmtCapturesVarInLambda(stmt->initStmt, varName))
            return true;
        if(ExprCapturesVarInLambda(stmt->expr, varName)
            || ExprCapturesVarInLambda(stmt->condition, varName)
            || ExprCapturesVarInLambda(stmt->stepExpr, varName))
            return true;
        for(const Expr* arg : stmt->arguments){
            if(ExprCapturesVarInLambda(arg, varName))
                return true;
        }
        for(const Stmt* nested : stmt->statements){
            if(StmtCapturesVarInLambda(nested, varName))
                return true;
        }
        for(const Stmt* nested : stmt->elseStatements){
            if(StmtCapturesVarInLambda(nested, varName))
                return true;
        }
        for(const SwitchCase& sc : stmt->switchCases){
            if(ExprCapturesVarInLambda(sc.matchExpr, varName))
                return true;
            for(const Stmt* nested : sc.statements){
                if(StmtCapturesVarInLambda(nested, varName))
                    return true;
            }
        }
        return false;
    }

    [[nodiscard]] static b8 StatementsCaptureVarInLambda(const Span<Stmt* const> remainingStatements, const MStringView varName)noexcept{
        for(const Stmt* s : remainingStatements){
            if(StmtCapturesVarInLambda(s, varName))
                return true;
        }
        return false;
    }

    [[nodiscard]] static b8 UnwrapStorageLvalueRoot(const Expr* expr, b8& outIsThis, MStringView& outIdentName)noexcept{
        while(expr){
            if(expr->kind == ExprKind::MemberAccess || expr->kind == ExprKind::Index){
                expr = expr->lhs;
                continue;
            }
            if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->lhs){
                expr = expr->lhs->lhs;
                continue;
            }
            if(expr->kind == ExprKind::ThisMember){
                outIsThis = true;
                outIdentName = expr->text;
                return true;
            }
            if(expr->kind == ExprKind::Identifier){
                outIsThis = false;
                outIdentName = expr->text;
                return true;
            }
            return false;
        }
        return false;
    }

    [[nodiscard]] static b8 HasMutableReferenceAliasInScope(const Span<const ScopedVarInfo> scope, const MStringView rootIdent, const SymbolTable& symbols)noexcept{
        if(rootIdent.empty())
            return false;
        for(const ScopedVarInfo& v : scope){
            if(v.isParam || v.referenceOwnerName != rootIdent)
                continue;
            if(v.mode == ParamPassingMode::Mut || (v.type && symbols.resolveRefMode(v.type) == ParamPassingMode::Mut))
                return true;
        }
        return false;
    }

    [[nodiscard]] static StorageRoot ExtractInitStorageRoot(
        const TypeChecker& checker,
        const SymbolTable& symbols,
        const ClassDecl* const ownerClass,
        const MethodDecl& method,
        const Expr& expr,
        const Span<const ScopedVarInfo> scope
    )noexcept{
        StorageRoot root;
        b8 crossedMutRef = false;
        usize chainSteps = 0u;
        MStringView topThisField;

        const Expr* cur = &expr;
        while(cur){
            if(cur->kind == ExprKind::MemberAccess || cur->kind == ExprKind::Index){
                const TypeRef* midType = checker.inferExprTypeRef(ownerClass, &method, *cur, scope);
                if(symbols.resolveRefMode(midType) == ParamPassingMode::Mut)
                    crossedMutRef = true;
                const TypeRef* lhsType = cur->lhs ? checker.inferExprTypeRef(ownerClass, &method, *cur->lhs, scope) : nullptr;
                const MStringView lhsBase = lhsType ? symbols.resolveBaseTypeName(lhsType->name) : MStringView{};
                if(IsSharedOwnershipType(lhsBase))
                    return StorageRoot{};
                if(IsIndirectOwnershipType(lhsBase) || (lhsType && symbols.isMutableGenericBorrowView(lhsType)))
                    crossedMutRef = true;
                ++chainSteps;
                cur = cur->lhs;
                continue;
            }
            if(cur->kind == ExprKind::Call && cur->lhs && cur->lhs->kind == ExprKind::MemberAccess && cur->lhs->lhs){
                const TypeRef* midType = checker.inferExprTypeRef(ownerClass, &method, *cur, scope);
                if(symbols.resolveRefMode(midType) == ParamPassingMode::Mut)
                    crossedMutRef = true;
                if(cur->resolvedCallee && cur->resolvedCallee->returnType
                    && symbols.resolveRefMode(cur->resolvedCallee->returnType) == ParamPassingMode::Mut)
                    crossedMutRef = true;
                const TypeRef* recvType = checker.inferExprTypeRef(ownerClass, &method, *cur->lhs->lhs, scope);
                const MStringView recvBase = recvType ? symbols.resolveBaseTypeName(recvType->name) : MStringView{};
                if(IsSharedOwnershipType(recvBase))
                    return StorageRoot{};
                const b8 isReadOnlyBuiltinAccess = !cur->resolvedCallee
                    && (IsContainerOrWrapperValueAccessMethod(recvBase, cur->lhs->text, false)
                        || IsReadOnlyMemberQueryOnKnownReceiver(checker, symbols, ownerClass, method, scope, *cur->lhs->lhs, cur->lhs->text, cur->arguments.size()));
                if(IsIndirectOwnershipType(recvBase)
                    || (recvType && symbols.isMutableGenericBorrowView(recvType))
                    || (cur->resolvedCallee && !cur->resolvedCallee->isConst)
                    || (!cur->resolvedCallee && !isReadOnlyBuiltinAccess))
                    crossedMutRef = true;
                ++chainSteps;
                cur = cur->lhs->lhs;
                continue;
            }
            break;
        }

        if(!cur)
            return root;

        if(cur->kind == ExprKind::ScopeAccess && !cur->lhs){
            root.isValid = true;
            root.isImmutableChain = true;
            return root;
        }

        if(cur->kind == ExprKind::ThisMember){
            root.isValid = true;
            root.isThis = true;
            if(!cur->text.empty()){
                topThisField = cur->text;
                if(ownerClass){
                    if(const FieldDecl* f = SymbolTable::FindClassField(*ownerClass, cur->text)){
                        if(f->type){
                            if(symbols.resolveRefMode(f->type) == ParamPassingMode::Mut)
                                crossedMutRef = true;
                            const MStringView fieldBase = symbols.resolveBaseTypeName(f->type->name);
                            if(chainSteps > 0u && IsSharedOwnershipType(fieldBase))
                                return StorageRoot{};
                            if(IsIndirectOwnershipType(fieldBase) || symbols.isMutableGenericBorrowView(f->type))
                                crossedMutRef = true;
                        }
                    }
                }
                if(chainSteps == 0u || !crossedMutRef)
                    root.directThisField = topThisField;
            }
            const ScopedVarInfo* lambdaThis = nullptr;
            for(usize i = scope.size(); i > 0u; --i){
                if(scope[i - 1u].name == KeywordSemantics::s_This){
                    lambdaThis = &scope[i - 1u];
                    break;
                }
            }
            const b8 thisIsConst = method.isConst || (lambdaThis && lambdaThis->isConst);
            root.isImmutableChain = thisIsConst && !crossedMutRef;
            return root;
        }

        if(cur->kind == ExprKind::Identifier){
            const ScopedVarInfo* var = nullptr;
            for(usize i = scope.size(); i > 0u; --i){
                if(scope[i - 1u].name == cur->text){
                    var = &scope[i - 1u];
                    break;
                }
            }
            if(!var){
                if(symbols.findGlobalConstant(cur->text) || FindBuiltinGlobalConstant(cur->text)){
                    root.isValid = true;
                    root.isImmutableChain = true;
                }
                return root;
            }

            const ScopedVarInfo* rootVar = var;
            while(rootVar && !rootVar->referenceOwnerName.empty()){
                const ScopedVarInfo* next = nullptr;
                for(usize i = scope.size(); i > 0u; --i){
                    if(scope[i - 1u].name == rootVar->referenceOwnerName){
                        next = &scope[i - 1u];
                        break;
                    }
                }
                if(!next || next == rootVar)
                    break;
                rootVar = next;
            }

            root.isValid = true;
            root.isThis = false;
            root.identName = rootVar->name;
            const ParamPassingMode::Enum rootRefMode = (rootVar->mode != ParamPassingMode::None)
                ? rootVar->mode
                : (rootVar->type ? symbols.resolveRefMode(rootVar->type) : ParamPassingMode::None);
            const MStringView rootBase = rootVar->type ? symbols.resolveBaseTypeName(rootVar->type->name) : MStringView{};
            if(chainSteps > 0u && IsSharedOwnershipType(rootBase))
                return StorageRoot{};
            if(rootVar->type && (IsIndirectOwnershipType(rootBase) || symbols.isMutableGenericBorrowView(rootVar->type)))
                crossedMutRef = true;
            if(HasMutableReferenceAliasInScope(scope, root.identName, symbols))
                return StorageRoot{};
            const b8 rootIsImmutable = (rootVar->isConst || rootRefMode == ParamPassingMode::Const);
            root.isImmutableChain = rootIsImmutable && !crossedMutRef;
            return root;
        }

        return root;
    }

    [[nodiscard]] static b8 ExprTouchesRoot(const Expr* const expr, const StorageRoot& root)noexcept{
        if(!expr)
            return false;
        if(expr->kind == ExprKind::ThisMember){
            if(!root.isThis)
                return false;
            if(root.directThisField.empty() || expr->text.empty())
                return true;
            return expr->text == root.directThisField;
        }
        if(expr->kind == ExprKind::Identifier)
            return !root.isThis && expr->text == root.identName;
        if(ExprTouchesRoot(expr->lhs, root) || ExprTouchesRoot(expr->rhs, root))
            return true;
        for(const Expr* arg : expr->arguments){
            if(ExprTouchesRoot(arg, root))
                return true;
        }
        return false;
    }

    [[nodiscard]] static b8 IsReadOnlyMemberQueryOnKnownReceiver(
        const TypeChecker& checker,
        const SymbolTable& symbols,
        const ClassDecl* const ownerClass,
        const MethodDecl& method,
        const Span<const ScopedVarInfo> scope,
        const Expr& recvExpr,
        const MStringView memberName,
        const usize argCount
    )noexcept{
        const MStringView recvBase = checker.inferExprBaseType(ownerClass, &method, recvExpr, scope);
        if(recvBase.empty())
            return false;
        if(const ClassDecl* cls = symbols.findClass(recvBase)){
            const MethodDecl* nonConstMatch = symbols.findClassMethod(*cls, memberName, &argCount, false);
            const MethodDecl* constMatch = symbols.findClassMethod(*cls, memberName, &argCount, true);
            return constMatch != nullptr && (!nonConstMatch || nonConstMatch->isConst) && !symbols.hasMultipleClassMethods(*cls, memberName);
        }
        if(!symbols.hasTypeSymbol(recvBase)){
            if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(recvBase, memberName))
                return !recvInfo->isMutating;
            if(const BuiltinMemberMethodInfo* memberInfo = FindBuiltinMemberMethod(memberName))
                return !memberInfo->isMutating;
        }
        return false;
    }

    [[nodiscard]] static b8 ExprMayMutateRoot(
        const Expr* const expr,
        const StorageRoot& root,
        const TypeChecker& checker,
        const SymbolTable& symbols,
        const ClassDecl* const ownerClass,
        const MethodDecl& method,
        const Span<const ScopedVarInfo> scope
    )noexcept{
        if(!expr)
            return false;

        if(expr->kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(expr->op)){
            b8 lhsIsThis = false;
            MStringView lhsIdent;
            if(expr->lhs && UnwrapStorageLvalueRoot(expr->lhs, lhsIsThis, lhsIdent)){
                if(root.isThis && lhsIsThis){
                    if(root.directThisField.empty() || lhsIdent.empty() || lhsIdent == root.directThisField)
                        return true;
                    if(expr->lhs->kind != ExprKind::ThisMember)
                        return true;
                }
                else if(!root.isThis && !lhsIsThis && lhsIdent == root.identName){
                    return true;
                }
            }
            return ExprMayMutateRoot(expr->lhs, root, checker, symbols, ownerClass, method, scope)
                || ExprMayMutateRoot(expr->rhs, root, checker, symbols, ownerClass, method, scope);
        }

        if(expr->kind == ExprKind::Unary && OperatorSemantics::IsIncrementOrDecrementOperatorToken(expr->op)){
            if(ExprTouchesRoot(expr->lhs, root))
                return true;
        }

        if(expr->kind == ExprKind::Lambda){
            for(const LambdaCapture& cap : expr->lambdaCaptures){
                if(cap.mode != ParamPassingMode::Mut)
                    continue;
                if(root.isThis && cap.isThisCapture)
                    return true;
                if(!root.isThis && !cap.isThisCapture && cap.name == root.identName)
                    return true;
            }
            for(const Stmt* s : expr->lambdaBody){
                if(StmtMayMutateRoot(s, root, checker, symbols, ownerClass, method, scope))
                    return true;
            }
            return false;
        }

        if(expr->kind == ExprKind::Call){
            for(const Expr* arg : expr->arguments){
                if(ExprMayMutateRoot(arg, root, checker, symbols, ownerClass, method, scope))
                    return true;
                if(ExprTouchesRoot(arg, root))
                    return true;
            }
            if(!expr->lhs)
                return false;
            if(expr->lhs->kind == ExprKind::ThisMember && root.isThis){
                const usize argCount = expr->arguments.size();
                if(!ownerClass)
                    return true;
                const MethodDecl* nonConstMatch = symbols.findClassMethod(*ownerClass, expr->lhs->text, &argCount, false);
                const MethodDecl* constMatch = symbols.findClassMethod(*ownerClass, expr->lhs->text, &argCount, true);
                if(!constMatch || (nonConstMatch && !nonConstMatch->isConst) || symbols.hasMultipleClassMethods(*ownerClass, expr->lhs->text))
                    return true;
            }
            else if(expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->lhs){
                if(ExprMayMutateRoot(expr->lhs->lhs, root, checker, symbols, ownerClass, method, scope))
                    return true;
                if(ExprTouchesRoot(expr->lhs->lhs, root)
                    && !IsReadOnlyMemberQueryOnKnownReceiver(checker, symbols, ownerClass, method, scope, *expr->lhs->lhs, expr->lhs->text, expr->arguments.size())){
                    return true;
                }
            }
            else if(ExprMayMutateRoot(expr->lhs, root, checker, symbols, ownerClass, method, scope)){
                return true;
            }
            return false;
        }

        if(ExprMayMutateRoot(expr->lhs, root, checker, symbols, ownerClass, method, scope)
            || ExprMayMutateRoot(expr->rhs, root, checker, symbols, ownerClass, method, scope))
            return true;
        for(const Expr* arg : expr->arguments){
            if(ExprMayMutateRoot(arg, root, checker, symbols, ownerClass, method, scope))
                return true;
        }
        return false;
    }

    [[nodiscard]] static b8 StmtMayMutateRoot(
        const Stmt* const stmt,
        const StorageRoot& root,
        const TypeChecker& checker,
        const SymbolTable& symbols,
        const ClassDecl* const ownerClass,
        const MethodDecl& method,
        const Span<const ScopedVarInfo> scope
    )noexcept{
        if(!stmt)
            return false;
        if(stmt->kind == StmtKind::VarDecl){
            const b8 isMutRefDecl = !stmt->isConst && stmt->varType
                && (symbols.resolveRefMode(stmt->varType) == ParamPassingMode::Mut || symbols.isMutableGenericBorrowView(stmt->varType));
            if(isMutRefDecl && ExprTouchesRoot(stmt->expr, root))
                return true;
            if(stmt->isCtorInit){
                for(const Expr* arg : stmt->arguments){
                    if(ExprTouchesRoot(arg, root))
                        return true;
                }
            }
        }
        if((stmt->kind == StmtKind::ForRange || stmt->kind == StmtKind::ParallelForRange)
            && stmt->rangeMode == ParamPassingMode::Mut
            && ExprTouchesRoot(stmt->expr, root))
            return true;
        if(stmt->kind == StmtKind::GpuFor){
            if(stmt->gpuForRangeElemMode == ParamPassingMode::Mut && ExprTouchesRoot(stmt->gpuForRangeExpr, root))
                return true;
            if(ExprTouchesRoot(stmt->gpuCommandExpr, root))
                return true;
            for(const Expr* arg : stmt->arguments){
                if(ExprTouchesRoot(arg, root))
                    return true;
            }
        }
        if(stmt->initStmt && StmtMayMutateRoot(stmt->initStmt, root, checker, symbols, ownerClass, method, scope))
            return true;
        if(ExprMayMutateRoot(stmt->expr, root, checker, symbols, ownerClass, method, scope)
            || ExprMayMutateRoot(stmt->condition, root, checker, symbols, ownerClass, method, scope)
            || ExprMayMutateRoot(stmt->stepExpr, root, checker, symbols, ownerClass, method, scope))
            return true;
        for(const Expr* arg : stmt->arguments){
            if(ExprMayMutateRoot(arg, root, checker, symbols, ownerClass, method, scope))
                return true;
        }
        for(const Stmt* nested : stmt->statements){
            if(StmtMayMutateRoot(nested, root, checker, symbols, ownerClass, method, scope))
                return true;
        }
        for(const Stmt* nested : stmt->elseStatements){
            if(StmtMayMutateRoot(nested, root, checker, symbols, ownerClass, method, scope))
                return true;
        }
        for(const SwitchCase& sc : stmt->switchCases){
            if(ExprMayMutateRoot(sc.matchExpr, root, checker, symbols, ownerClass, method, scope))
                return true;
            for(const Stmt* nested : sc.statements){
                if(StmtMayMutateRoot(nested, root, checker, symbols, ownerClass, method, scope))
                    return true;
            }
        }
        return false;
    }

    [[nodiscard]] static b8 StatementsMayMutateRoot(
        const Span<Stmt* const> remainingStatements,
        const usize lastUseIdx,
        const StorageRoot& root,
        const TypeChecker& checker,
        const SymbolTable& symbols,
        const ClassDecl* const ownerClass,
        const MethodDecl& method,
        const Span<const ScopedVarInfo> scope
    )noexcept{
        if(!root.isValid)
            return true;
        if(root.isImmutableChain)
            return false;
        if(lastUseIdx == TypeChecker::s_InvalidStmtIndex)
            return false;
        for(usize i = 0u; i <= lastUseIdx && i < remainingStatements.size(); ++i){
            if(StmtMayMutateRoot(remainingStatements[i], root, checker, symbols, ownerClass, method, scope))
                return true;
        }
        return false;
    }

    [[nodiscard]] static b8 IsEligibleForCopyElisionAutoBorrow(
        const TypeRef& valueType,
        const ClassDecl* const ownerClass,
        const MethodDecl& method,
        const SymbolTable& symbols,
        const TypeChecker& checker
    )noexcept{
        const MStringView baseName = symbols.resolveBaseTypeName(valueType.name);
        if(baseName.empty() || valueType.isAuto || valueType.isFuncType)
            return false;
        if(TypeChecker::FindTemplateParam(ownerClass, &method, valueType.name) != nullptr
            || TypeChecker::FindTemplateParam(ownerClass, &method, baseName) != nullptr)
            return false;
        if(symbols.isSmallValueType(baseName))
            return false;
        if(BuiltinTypeSemantics::IsGpuHandleType(baseName) || SymbolTable::IsShaderOpaqueHandleType(baseName))
            return false;
        if(GpuPartitionAnalyzer::ContainsGpuHandleField(valueType, symbols, false))
            return false;
        if(SymbolTable::IsSimdType(baseName) || SymbolTable::IsUnalignedVectorType(baseName))
            return false;
        if(baseName == "Shared"
            || baseName == "UniquePtr"
            || baseName == "NotNullUniquePtr"
            || baseName == "RefCountPtr"
            || baseName == "AssetRef")
            return false;
        if(checker.wrappedReferenceType(&valueType) != nullptr)
            return false;
        if(baseName == "Optional" && !valueType.templateArgs.empty() && valueType.templateArgs[0].type){
            const MStringView elemBase = symbols.resolveBaseTypeName(valueType.templateArgs[0].type->name);
            if(symbols.isSmallValueType(elemBase))
                return false;
        }
        if(symbols.findClass(baseName) != nullptr || FindBuiltinObjectType(baseName) != nullptr)
            return true;
        if(const BuiltinGenericTypeInfo* generic = FindBuiltinGenericType(baseName))
            return !generic->isSmallValue && !generic->isBorrowView;
        return false;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 LocalVariableChecker::check(
    ClassDecl* ownerClass,
    MethodDecl& method,
    Stmt& stmt,
    MVector<ScopedVarInfo>& scope,
    MVector<ParseError>& errors,
    const Span<Stmt* const> remainingStatements
){
    b8 ok = true;
    const b8 isAutoDeclaration = stmt.varType && stmt.varType->isAuto;
    if(!stmt.name.empty() && m_checker.FindScopedVar(scope, stmt.name)){
        m_checker.reportError(errors, stmt.span, "duplicate variable or parameter name in scope");
        ok = false;
    }

    ParamPassingMode::Enum varRefMode = m_checker.m_symbols.resolveRefMode(stmt.varType);
    if(stmt.isGroupShared){
        const bool isSupportedGsStage = m_checker.m_inGpuContext && (ownerClass != nullptr
            ? (method.name == "compute" || method.name == "mesh" || method.name == "amplification")
            : method.isGpuKernel);
        if(!isSupportedGsStage){
            m_checker.reportError(errors, stmt.span, "'[groupshared]' local variable is only allowed inside '[gpu_kernel]', compute, mesh, or amplification shader entrypoints");
            ok = false;
        }
        for(const MStringView prevName : m_checker.m_activeComputeGroupSharedNames){
            if(prevName == stmt.name){
                m_checker.reportError(errors, stmt.span, "duplicate '[groupshared]' variable name in the same compute kernel");
                ok = false;
                break;
            }
        }
        m_checker.m_activeComputeGroupSharedNames.push_back(stmt.name);
        if(varRefMode != ParamPassingMode::None){
            m_checker.reportError(errors, stmt.span, "'[groupshared]' local variable cannot use 'const', 'mut', or 'out' reference semantics");
            ok = false;
        }
        if(stmt.varType){
            const MStringView baseGsType = m_checker.m_symbols.resolveBaseTypeName(stmt.varType->name);
            if(SymbolTable::IsShaderOpaqueHandleType(baseGsType) || BuiltinTypeSemantics::IsGpuHandleType(baseGsType)){
                m_checker.reportError(errors, stmt.span, "'[groupshared]' variable cannot hold an opaque GPU resource handle");
                ok = false;
            }
            if(TypeLayoutAnalyzer(m_checker.m_symbols).requiresMotherArena(*stmt.varType)
                || (!m_checker.m_symbols.hasTypeSymbol(baseGsType) && SymbolTable::IsArenaBackedContainer(baseGsType))){
                m_checker.reportError(errors, stmt.span, "'[groupshared]' variable cannot use an arena-backed container");
                ok = false;
            }
        }
    }

    if(stmt.varType){
        if(!m_checker.checkTypeRef(*stmt.varType, errors, ownerClass, &method))
            ok = false;
        const MStringView baseVarTypeName = m_checker.m_symbols.resolveBaseTypeName(stmt.varType->name);
        if(m_checker.m_symbols.isInterfaceOrAbstractType(baseVarTypeName)){
            if(varRefMode == ParamPassingMode::None && !stmt.isConst){
                m_checker.reportError(errors, stmt.span, "local variable of 'interface' type must specify 'const' or 'mut'; interfaces cannot be instantiated by value");
                ok = false;
            }
            else if(stmt.isConst && (!stmt.expr || stmt.isCtorInit)){
                m_checker.reportError(errors, stmt.span, "cannot instantiate 'interface' type by value; bind 'const' to an existing object with '= expr'");
                ok = false;
            }
        }
        if(!stmt.isGroupShared && !stmt.expr && !stmt.isCtorInit
            && (varRefMode != ParamPassingMode::None || !m_checker.m_symbols.isSelfDefaultedType(*stmt.varType, ownerClass))){
            m_checker.reportError(errors, stmt.span, "uninitialized variable declaration is prohibited in adhd; every local variable must be initialized at declaration");
            ok = false;
        }
        if(stmt.isExplicitBorrow && (!stmt.expr || stmt.isCtorInit)){
            m_checker.reportError(errors, stmt.span, "a 'const borrow' variable must be initialized with '= expr'");
            ok = false;
        }
        if(!LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).bindFuncTarget(stmt.varType, stmt.expr, errors))
            ok = false;
        if(stmt.isCtorInit){
            for(Expr* arg : stmt.arguments){
                if(arg && !LambdaCaptureAnalyzer(m_checker.m_arena, scope, m_checker.m_symbols).bindFuncTarget(stmt.varType, arg, errors))
                    ok = false;
            }
        }
    }

    if(stmt.expr){
        const b8 isMutRefBinding = (varRefMode == ParamPassingMode::Mut);
        if(!m_checker.checkExpr(isMutRefBinding, ownerClass, scope, method, *stmt.expr, errors))
            ok = false;
        if(stmt.varType && stmt.varType->isAuto && !stmt.expr->resolvedSimdType.empty()){
            stmt.varType->isAuto = false;
            stmt.varType->name = stmt.expr->resolvedSimdType;
        }
        if(stmt.varType && !stmt.varType->isAuto && varRefMode == ParamPassingMode::None){
            m_checker.adaptSimdVectorValue(m_checker.m_symbols.resolveBaseTypeName(stmt.varType->name), *stmt.expr);
            m_checker.markSimdResultWrapperAdaptation(stmt.varType, *stmt.expr);
        }
    }

    ConstructorArgumentChecker ctorChecker(m_checker);
    const TypeRef* ctorType = stmt.isCtorInit ? stmt.varType : nullptr;
    if(!stmt.isCtorInit && !stmt.expr && !stmt.isGroupShared)
        ctorType = ctorChecker.defaultClassType(stmt.varType, ownerClass);
    if(!ctorChecker.check(
        ctorType,
        stmt.span,
        ownerClass,
        scope,
        method,
        stmt.arguments,
        errors,
        &stmt.resolvedConstructor
    )){
        ok = false;
    }
    if(m_checker.m_symbols.isMutableGenericBorrowView(stmt.varType) && stmt.isCtorInit && stmt.arguments.size() == 1u && stmt.arguments[0]){
        if(!m_checker.checkExpr(true, ownerClass, scope, method, *stmt.arguments[0], errors))
            ok = false;
    }
    if(stmt.isCtorInit && stmt.varType && varRefMode == ParamPassingMode::None && stmt.arguments.size() == 1u && stmt.arguments[0])
        m_checker.markSimdResultWrapperAdaptation(stmt.varType, *stmt.arguments[0]);

    ScopedVarInfo info;
    info.name = stmt.name;
    info.type = stmt.varType;
    info.isGroupShared = stmt.isGroupShared;
    const TypeRef* exprTypeRef = nullptr;
    MStringView effectiveAutoName;
    if(stmt.varType && stmt.varType->isAuto && stmt.expr && stmt.expr->kind != ExprKind::Lambda){
        info.inferredTypeName = m_checker.inferExprTypeName(ownerClass, &method, *stmt.expr, scope);
        exprTypeRef = m_checker.inferExprTypeRef(ownerClass, &method, *stmt.expr, scope);
        if(!exprTypeRef && (BuiltinTypeSemantics::IsScalarType(info.inferredTypeName) || FindBuiltinUnalignedVectorType(info.inferredTypeName))){
            TypeRef* inferred = AllocateAstNode<TypeRef>(m_checker.m_arena);
            inferred->name = info.inferredTypeName;
            inferred->span = stmt.varType->span;
            exprTypeRef = inferred;
        }
        effectiveAutoName = exprTypeRef
            ? m_checker.m_symbols.resolveBaseTypeName(exprTypeRef->name)
            : info.inferredTypeName;
        if(varRefMode == ParamPassingMode::None && !stmt.isConst && !effectiveAutoName.empty() && m_checker.m_symbols.isInterfaceOrAbstractType(effectiveAutoName)){
            m_checker.reportError(errors, stmt.span, "local variable of 'interface' type must specify 'const' or 'mut'; interfaces cannot be instantiated by value");
            ok = false;
        }
    }

    if(stmt.isConst && !stmt.isExplicitBorrow && stmt.expr && !stmt.isCtorInit && !stmt.isGroupShared && varRefMode == ParamPassingMode::None){
        if(!exprTypeRef && stmt.expr->kind != ExprKind::Lambda)
            exprTypeRef = m_checker.inferExprTypeRef(ownerClass, &method, *stmt.expr, scope);
        const TypeRef* const candidateRawType = isAutoDeclaration ? exprTypeRef : stmt.varType;
        const TypeRef* const unwrappedCandidate = candidateRawType ? m_checker.m_symbols.unwrapTypeAlias(candidateRawType) : nullptr;
        const MStringView candidateBaseName = unwrappedCandidate
            ? m_checker.m_symbols.resolveBaseTypeName(unwrappedCandidate->name)
            : (isAutoDeclaration ? effectiveAutoName : MStringView{});

        b8 shouldAutoBorrow = false;
        const b8 isRvalueTemp = m_checker.isRvalueTemporaryExpr(ownerClass, &method, *stmt.expr, scope);
        const b8 isInterfaceOrAbstract = !candidateBaseName.empty() && m_checker.m_symbols.isInterfaceOrAbstractType(candidateBaseName);
        b8 isGpuHandleElem = false;
        for(const Expr* root = stmt.expr; root; root = (root->kind == ExprKind::MemberAccess) ? root->lhs : nullptr){
            if(root->isGpuHandleIndex){
                isGpuHandleElem = true;
                break;
            }
        }
        if(isInterfaceOrAbstract){
            shouldAutoBorrow = true;
        }
        else if(!m_checker.m_inGpuContext && !isGpuHandleElem && unwrappedCandidate){
            TypeRef valueType = *unwrappedCandidate;
            valueType.refMode = ParamPassingMode::None;
            const b8 isTempOwner = isRvalueTemp || BorrowLifetimeAnalyzer(m_checker).isTemporaryOwnerExpr(ownerClass, &method, *stmt.expr, scope, true);
            if(!isTempOwner && stmt.expr->kind != ExprKind::Lambda){
                const TypeLayoutAnalyzer layoutAnalyzer(m_checker.m_symbols);
                const b8 isCopyable = layoutAnalyzer.isTypeConstructible(valueType, true);
                const b8 exactType = isAutoDeclaration
                    ? (exprTypeRef != nullptr)
                    : (stmt.varType && exprTypeRef && TypeComparator(m_checker.m_symbols).areEquivalentIgnoringRefMode(stmt.varType, exprTypeRef));
                const b8 nonCopyableTypeMatch = isAutoDeclaration
                    ? (exprTypeRef != nullptr)
                    : (stmt.varType && (!exprTypeRef || TypeComparator(m_checker.m_symbols).areEquivalentIgnoringRefMode(stmt.varType, exprTypeRef)));
                if(!isCopyable){
                    if(nonCopyableTypeMatch)
                        shouldAutoBorrow = true;
                }
                else if(exactType){
                    const b8 requiresArena = layoutAnalyzer.requiresMotherArena(valueType);
                    const b8 capturedInLambda = CopyElisionAnalyzer::StatementsCaptureVarInLambda(remainingStatements, stmt.name);
                    if(requiresArena || !capturedInLambda){
                        const b8 eligibleCopyElision = requiresArena || CopyElisionAnalyzer::IsEligibleForCopyElisionAutoBorrow(valueType, ownerClass, method, m_checker.m_symbols, m_checker);
                        if(eligibleCopyElision){
                            const usize lastUseIdx = CopyElisionAnalyzer::FindLastUseStmtIndex(remainingStatements, stmt.name);
                            const CopyElisionAnalyzer::StorageRoot root = CopyElisionAnalyzer::ExtractInitStorageRoot(m_checker, m_checker.m_symbols, ownerClass, method, *stmt.expr, scope);
                            if(!CopyElisionAnalyzer::StatementsMayMutateRoot(remainingStatements, lastUseIdx, root, m_checker, m_checker.m_symbols, ownerClass, method, scope))
                                shouldAutoBorrow = true;
                        }
                    }
                }
            }
        }

        if(shouldAutoBorrow && stmt.varType){
            stmt.varType->refMode = ParamPassingMode::Const;
            varRefMode = ParamPassingMode::Const;
        }
    }

    if(stmt.expr && varRefMode == ParamPassingMode::Const){
        if(m_checker.isRvalueTemporaryExpr(ownerClass, &method, *stmt.expr, scope)){
            m_checker.reportError(errors, stmt.span, stmt.isExplicitBorrow
                ? "cannot bind 'const borrow' variable to a literal or rvalue temporary"
                : "cannot bind 'const' reference variable to a literal or rvalue temporary");
            ok = false;
        }
        else{
            PromoteStringByteReadToConstRef(*stmt.expr);
        }
    }

    if(stmt.varType && varRefMode != ParamPassingMode::None && stmt.expr){
        const MStringView refBase = isAutoDeclaration ? effectiveAutoName : m_checker.m_symbols.resolveBaseTypeName(stmt.varType->name);
        if(!refBase.empty() && m_checker.m_symbols.findInterface(refBase)){
            const TypeRef* expectedIface = isAutoDeclaration && exprTypeRef ? exprTypeRef : stmt.varType;
            if(!m_checker.verifyConcreteClassImplementsInterface(
                ownerClass,
                method,
                *stmt.expr,
                expectedIface,
                scope,
                stmt.span,
                "cannot bind concrete class to interface reference: class does not implement the interface",
                errors
            )){
                ok = false;
            }
        }
    }

    if(stmt.varType && stmt.varType->isAuto && stmt.expr && stmt.expr->kind != ExprKind::Lambda){
        if(varRefMode != ParamPassingMode::None){
            if(exprTypeRef){
                const SourceSpan savedSpan = stmt.varType->span;
                TypeRef* inferredRef = CloneTypeRefWithMode(m_checker.m_arena, *exprTypeRef, varRefMode);
                inferredRef->span = savedSpan;
                inferredRef->isAuto = false;
                stmt.inferredAutoType = inferredRef;
                info.type = stmt.inferredAutoType;
            }
            else if(!effectiveAutoName.empty()){
                stmt.varType->isAuto = false;
                stmt.varType->name = effectiveAutoName;
                info.type = stmt.varType;
            }
            else{
                info.type = stmt.varType;
            }
        }
        else if(exprTypeRef){
            TypeRef* inferredValRef = CloneTypeRefWithMode(m_checker.m_arena, *exprTypeRef, ParamPassingMode::None);
            inferredValRef->span = stmt.varType->span;
            stmt.inferredAutoType = inferredValRef;
            info.type = stmt.inferredAutoType;
        }
    }

    if(!stmt.isGroupShared && stmt.varType && varRefMode == ParamPassingMode::None){
        const TypeRef* const resolvedTypeForArena = (stmt.varType->isAuto && stmt.inferredAutoType) ? stmt.inferredAutoType : stmt.varType;
        if(resolvedTypeForArena && !resolvedTypeForArena->isAuto){
            const MStringView baseVarTypeName = m_checker.m_symbols.resolveBaseTypeName(resolvedTypeForArena->name);
            const TypeLayoutAnalyzer layoutAnalyzer(m_checker.m_symbols);
            const b8 isArenaContainer = !m_checker.m_symbols.hasTypeSymbol(baseVarTypeName) && SymbolTable::IsArenaBackedContainer(baseVarTypeName);
            const b8 isNonRootClass = !isArenaContainer && layoutAnalyzer.isNonRootMotherArenaType(*resolvedTypeForArena);
            const b8 isArenaDefaultArray = !stmt.expr && !stmt.isCtorInit && layoutAnalyzer.isFixedArrayNeedingArenaDefaultInit(*resolvedTypeForArena);
            const b8 isReboundValueInit = (stmt.expr != nullptr) && layoutAnalyzer.requiresMotherArena(*resolvedTypeForArena);
            b8 callerPassedArena = false;
            if(stmt.isCtorInit && !stmt.arguments.empty()){
                auto isExplicitArenaArg = [](const Expr& argExpr, const MStringView inferredType)noexcept -> b8{
                    if(!inferredType.empty())
                        return false;
                    if((argExpr.kind == ExprKind::MemberAccess || argExpr.kind == ExprKind::ThisMember) && KeywordSemantics::IsUnresolvedArenaMemberName(argExpr.text))
                        return true;
                    if(argExpr.kind == ExprKind::Identifier && KeywordSemantics::IsUnresolvedArenaVarName(argExpr.text))
                        return true;
                    return false;
                };
                if(isNonRootClass){
                    const ClassDecl* ctorCls = m_checker.m_symbols.findClass(baseVarTypeName);
                    b8 hasUserCtor = false;
                    if(ctorCls){
                        for(const MethodDecl* m : ctorCls->methods){
                            if(m && m->isConstructor){
                                hasUserCtor = true;
                                break;
                            }
                        }
                    }
                    if(ctorCls && !hasUserCtor){
                        const MStringView arg0Type = (stmt.arguments.size() == 1u && stmt.arguments[0])
                            ? m_checker.inferExprBaseType(ownerClass, &method, *stmt.arguments[0], scope)
                            : MStringView{};
                        if(stmt.arguments.size() >= 2u || (stmt.arguments.size() == 1u && stmt.arguments[0] && TypeChecker::DoesSynthesizedClassCtorPassArena(*ctorCls, baseVarTypeName, stmt.arguments.size(), arg0Type)))
                            callerPassedArena = true;
                    }
                }
                else if(isArenaContainer && baseVarTypeName != BuiltinTypeSemantics::PathTypeName() && stmt.arguments.size() == 1u && stmt.arguments[0]){
                    const MStringView arg0Type = m_checker.inferExprBaseType(ownerClass, &method, *stmt.arguments[0], scope);
                    if(isExplicitArenaArg(*stmt.arguments[0], arg0Type))
                        callerPassedArena = true;
                }
            }
            if(!callerPassedArena && (isArenaContainer || isNonRootClass || isArenaDefaultArray || isReboundValueInit)){
                stmt.usesScratchArena = true;
                stmt.arenaFirstInit = (!m_checker.m_symbols.hasTypeSymbol(baseVarTypeName) && IsArenaFirstCtorType(baseVarTypeName)) || isNonRootClass;
                if(stmt.expr && stmt.expr->returnsFromThisArena)
                    stmt.usesScratchArena = false;
                else if(ownerClass && !ownerClass->assetTypeName.empty())
                    ownerClass->needsClassArena = true;
                else
                    m_checker.markScratchArenaUsed(method);
            }
        }
    }

    if(stmt.expr && stmt.expr->isReadOnlyGpuView)
        stmt.isConst = true;
    if(stmt.isCtorInit && stmt.varType){
        const TypeRef* view = m_checker.m_symbols.unwrapTypeAlias(stmt.varType);
        if(view && BuiltinTypeSemantics::IsGpuHandleType(view->name)){
            const TypeRef* element = view->templateArgs.empty() ? nullptr : view->templateArgs[0].type;
            if(!m_checker.checkGpuTypedView(ownerClass, method, view->name, element, scope, stmt.arguments, stmt.isConst, errors))
                ok = false;
        }
    }
    info.mode = varRefMode;
    info.declStmt = &stmt;
    info.isConst = stmt.isConst || (varRefMode == ParamPassingMode::Const);
    info.isParam = false;
    info.declaredParallelDepth = m_checker.m_parallelDepth;
    const TypeRef* const declaredType = m_checker.m_symbols.unwrapTypeAlias(info.type);
    const b8 tracksCallable = isAutoDeclaration || (declaredType && declaredType->isFuncType);
    if(tracksCallable && stmt.expr && stmt.expr->kind == ExprKind::Lambda)
        info.lambdaExpr = stmt.expr;
    else if(tracksCallable && stmt.expr && stmt.expr->kind == ExprKind::Identifier){
        if(const ScopedVarInfo* source = m_checker.FindScopedVar(scope, stmt.expr->text)){
            info.lambdaExpr = source->lambdaExpr;
            info.callableFunction = source->callableFunction;
        }
        else if(!m_checker.m_symbols.findGlobalConstant(stmt.expr->text)){
            b8 ambiguous = false;
            info.callableFunction = m_checker.m_symbols.findUniqueFreeFunction(stmt.expr->text, ambiguous);
            if(info.callableFunction){
                stmt.expr->resolvedCallee = info.callableFunction;
                stmt.expr->isNamespaceScopedSymbol = true;
                stmt.expr->resolvedCppNamespace = info.callableFunction->cppNamespace;
            }
        }
    }
    const MStringView effectiveVarBase = m_checker.resolveScopedVarBaseType(info);
    const b8 isView = m_checker.m_symbols.isBorrowViewType(effectiveVarBase);
    const b8 holdsReference = m_checker.wrappedReferenceType(info.type) || varRefMode != ParamPassingMode::None || isView;
    if(holdsReference){
        const Expr* init = stmt.expr ? stmt.expr : (stmt.isCtorInit && stmt.arguments.size() == 1u ? stmt.arguments[0] : nullptr);
        if(init){
            if(const auto* owner = BorrowLifetimeAnalyzer(m_checker).localReferenceOwner(ownerClass, method, *init, scope, varRefMode != ParamPassingMode::None || (stmt.isCtorInit && isView)))
                info.referenceOwnerName = owner->name;
        }
    }
    const Expr* stringViewInitExpr = stmt.expr
        ? stmt.expr
        : (stmt.isCtorInit && !stmt.arguments.empty() ? stmt.arguments[0] : nullptr);
    if(IsStringBorrowViewType(effectiveVarBase) && stringViewInitExpr){
        if(BorrowLifetimeAnalyzer(m_checker).borrowsTemporaryStringOwner(ownerClass, &method, *stringViewInitExpr, scope)){
            m_checker.reportError(errors, stmt.span, "cannot bind 'StringView' variable to a temporary owning string");
            ok = false;
        }
        else{
            MStringView borrowedOwnerName;
            if(BorrowLifetimeAnalyzer(m_checker).borrowsLocalStringOwner(ownerClass, &method, *stringViewInitExpr, scope, &borrowedOwnerName)){
                info.borrowsLocalStringOwner = true;
                info.borrowedLocalOwnerName = borrowedOwnerName;
            }
        }
    }
    scope.push_back(info);
    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

