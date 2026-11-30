// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/contract_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/codegen/cpp/source_emitter.h>

#include "exception_spec_analyzer.h"
#include "type_checker.h"
#include "type_comparator.h"
#include "type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_exception_spec_analyzer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 DoesBuiltinTypeRequireArenaOnNonEmptyInit(const MStringView baseType, const TypeRef* typeRef, const SymbolTable& symbols, const TypeLayoutAnalyzer& layoutAnalyzer)noexcept{
    if(typeRef)
        return layoutAnalyzer.requiresMotherArena(*typeRef);
    return !baseType.empty()
        && !symbols.hasTypeSymbol(baseType)
        && (SymbolTable::IsArenaBackedContainer(baseType) || IsArenaFirstCtorType(baseType));
}

[[nodiscard]] b8 ExternClassHasSafeTrivialDefault(const ClassDecl& cls)noexcept{
    return !cls.isAbstract && cls.isNothrowDefaultConstructible;
}

[[nodiscard]] b8 IsProvenNothrowBuiltinConstructibleType(const MStringView baseType, const SymbolTable& symbols)noexcept{
    if(baseType.empty() || symbols.hasTypeSymbol(baseType))
        return symbols.findEnum(baseType) != nullptr;
    if(BuiltinTypeSemantics::IsScalarType(baseType) || SymbolTable::IsSimdType(baseType) || FindBuiltinEnum(baseType) != nullptr)
        return true;
    if(const BuiltinObjectTypeInfo* obj = FindBuiltinObjectType(baseType))
        return !obj->isAbstract && obj->isNothrowDefaultConstructible;
    if(const BuiltinGenericTypeInfo* generic = FindBuiltinGenericType(baseType)){
        return generic->isCopyMoveConstructible
            || generic->isSmallValue
            || generic->isBorrowView
            || generic->isBinarySerializable
            || generic->emitsBraceFieldInit
            || generic->inlineLayoutKind == InlineLayoutKind::Atomic
            || (generic->isArenaBacked && generic->isSelfDefaulted);
    }
    return false;
}

[[nodiscard]] b8 HasPolymorphicSdkMatchingNothrow(const ClassDecl& sdk, const MethodDecl& method, const SymbolTable& symbols)noexcept{
    const TypeComparator comparator(symbols);
    for(const MethodDecl* candidate : sdk.methods){
        if(!candidate || candidate->name != method.name || candidate->isConst != method.isConst)
            continue;
        if(!comparator.areEquivalent(method.returnType, candidate->returnType))
            continue;
        if(!candidate->isVariadic && !comparator.doParamListsMatchWithSubst(method.params, candidate->params, {}, {}))
            continue;
        return !candidate->allowsCppUnwind;
    }
    return false;
}

[[nodiscard]] b8 IsNothrowOverrideContract(const ClassDecl& cls, const MethodDecl& method, const SymbolTable& symbols, MetaArena& arena, const u32 depth = 0u){
    if(depth > 32u || !method.isOverride)
        return false;

    const TypeComparator comparator(symbols);
    for(const TypeRef* baseType : cls.implementedInterfaces){
        if(!baseType)
            continue;
        const MStringView baseName = symbols.resolveBaseTypeName(baseType->name);
        if(const ClassDecl* sdk = symbols.findPolymorphicSdkInterface(baseName)){
            if(HasPolymorphicSdkMatchingNothrow(*sdk, method, symbols))
                return true;
            continue;
        }
        if(const InterfaceDecl* ifaceDecl = symbols.findInterface(baseName); ifaceDecl && ifaceDecl->isExtern){
            MVector<MethodDecl*> ifaceMethods(arena);
            symbols.collectAllInterfaceMethods(*baseType, ifaceMethods);
            for(const MethodDecl* req : ifaceMethods){
                if(!req || req->name != method.name || req->isConst != method.isConst || req->isOperator != method.isOperator)
                    continue;
                if(!comparator.areEquivalent(method.returnType, req->returnType) || !comparator.doParamListsMatch(method.params, req->params))
                    continue;
                if(req->isExtern && !req->allowsCppUnwind)
                    return true;
            }
            continue;
        }
        if(const auto* signature = FindBuiltinReceiverSignature(baseName, method.name)){
            if(signature->arity == method.params.size() && !signature->allowsCppUnwind)
                return true;
        }
    }

    if(!cls.systemTypeName.empty()){
        if(const ClassRoleContractInfo* sysContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::System)){
            if(const ClassDecl* sdk = symbols.findPolymorphicSdkInterface(sysContract->implicitInterfaceAdhdName)){
                if(HasPolymorphicSdkMatchingNothrow(*sdk, method, symbols))
                    return true;
            }
            else if(const auto* signature = FindBuiltinReceiverSignature(sysContract->implicitInterfaceAdhdName, method.name)){
                if(signature->arity == method.params.size() && !signature->allowsCppUnwind)
                    return true;
            }
        }
    }

    if(cls.concreteBase){
        const usize arity = method.params.size();
        if(const MethodDecl* baseMethod = symbols.findClassMethod(*cls.concreteBase, method.name, &arity, method.isConst)){
            if(baseMethod->isOverride
                && comparator.areEquivalent(method.returnType, baseMethod->returnType)
                && comparator.doParamListsMatch(method.params, baseMethod->params)){
                if(IsNothrowOverrideContract(*cls.concreteBase, *baseMethod, symbols, arena, depth + 1u))
                    return true;
            }
        }
    }

    return false;
}

void ResetStmtLambdas(Span<Stmt* const> stmts)noexcept;

void ResetExprLambdas(Expr* expr)noexcept{
    if(!expr)
        return;
    if(expr->kind == ExprKind::Lambda)
        expr->lambdaAllowsUnwind = false;
    ResetExprLambdas(expr->lhs);
    ResetExprLambdas(expr->rhs);
    for(Expr* arg : expr->arguments)
        ResetExprLambdas(arg);
    ResetStmtLambdas(expr->lambdaBody);
}

void ResetStmtLambdas(const Span<Stmt* const> stmts)noexcept{
    for(Stmt* s : stmts){
        if(!s)
            continue;
        ResetExprLambdas(s->expr);
        ResetExprLambdas(s->condition);
        ResetExprLambdas(s->stepExpr);
        for(Expr* arg : s->arguments)
            ResetExprLambdas(arg);
        if(s->initStmt){
            Stmt* initPtr = s->initStmt;
            ResetStmtLambdas(Span<Stmt* const>(&initPtr, 1u));
        }
        ResetStmtLambdas(s->statements);
        ResetStmtLambdas(s->elseStatements);
        for(SwitchCase& sc : s->switchCases)
            ResetStmtLambdas(sc.statements);
    }
}

[[nodiscard]] b8 CanClassHaveBodyUnwind(const MethodDecl& m)noexcept{
    return m.hasBody
        && !m.isExtern
        && !m.declaredBodylessInImport
        && !m.forceNothrowContract
        && !m.isOpenVirtualContract;
}

[[nodiscard]] b8 CanFreeFunctionHaveBodyUnwind(const MethodDecl& fn)noexcept{
    return fn.hasBody
        && !fn.isExtern
        && !fn.declaredBodylessInImport;
}

[[nodiscard]] b8 HasTypeTemplateParam(const MethodDecl& fn)noexcept{
    for(const TemplateParamDecl& tp : fn.templateParams){
        if(!tp.constValueType)
            return true;
    }
    return false;
}

[[nodiscard]] b8 IsEligibleGenericNoexceptFreeFunction(const MethodDecl& fn)noexcept{
    if(fn.isExtern
        || !fn.hasBody
        || fn.declaredBodylessInImport
        || fn.hasSeparateForwardDecl
        || !fn.ownerClassName.empty()
        || fn.usesScratchArena
        || fn.usesTaskScope
        || fn.injectsCallerArena
        || !HasTypeTemplateParam(fn)
    )
        return false;
    for(const TemplateParamDecl& tp : fn.templateParams){
        if(!tp.interfaceBounds.empty())
            return false;
    }
    return true;
}

[[nodiscard]] b8 TypeRefUsesTemplateTypeParam(const TypeRef* type, const MethodDecl& fn, const SymbolTable& symbols, const u32 depth = 0u)noexcept{
    if(!type || depth >= 8u)
        return false;
    for(const TemplateParamDecl& tp : fn.templateParams){
        if(!tp.constValueType && tp.name == type->name)
            return true;
    }
    if(const TypeRef* unwrapped = symbols.unwrapTypeAlias(type); unwrapped && unwrapped != type){
        if(TypeRefUsesTemplateTypeParam(unwrapped, fn, symbols, depth + 1u))
            return true;
    }
    for(const TypeArg& targ : type->templateArgs){
        if(targ.type && TypeRefUsesTemplateTypeParam(targ.type, fn, symbols, depth + 1u))
            return true;
    }
    if(type->funcReturnType && TypeRefUsesTemplateTypeParam(type->funcReturnType, fn, symbols, depth + 1u))
        return true;
    for(const FuncParamType& fp : type->funcParams){
        if(fp.type && TypeRefUsesTemplateTypeParam(fp.type, fn, symbols, depth + 1u))
            return true;
    }
    return false;
}

[[nodiscard]] b8 HasRoleContract(const ClassDecl& cls)noexcept{
    return !cls.assetTypeName.empty()
        || !cls.systemTypeName.empty()
        || !cls.subsystemTypeName.empty()
        || !cls.componentTypeName.empty();
}

[[nodiscard]] b8 IsLocalVariableIdentifier(const Expr& expr, const Span<const ScopedVarInfo> scope)noexcept{
    if(expr.kind != ExprKind::Identifier)
        return false;
    for(usize i = scope.size(); i > 0u; --i){
        if(scope[i - 1u].name == expr.text)
            return !scope[i - 1u].isParam && scope[i - 1u].mode == ParamPassingMode::None;
    }
    return false;
}

[[nodiscard]] b8 HasMultipleConstructors(const ClassDecl& cls)noexcept{
    u32 count = 0u;
    for(const MethodDecl* m : cls.methods){
        if(m && m->isConstructor){
            if(++count > 1u)
                return true;
        }
    }
    return false;
}

[[nodiscard]] const TypeRef* UnwrapArrayElementType(const SymbolTable& symbols, const TypeRef* type)noexcept{
    const TypeRef* checkType = symbols.unwrapTypeAlias(type);
    while(checkType && !symbols.hasTypeSymbol(checkType->name) && IsFixedArrayContainerType(checkType->name)){
        if(checkType->templateArgs.empty() || !checkType->templateArgs[0].type)
            return nullptr;
        checkType = symbols.unwrapTypeAlias(checkType->templateArgs[0].type);
    }
    return checkType;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


struct ExceptionSpecAnalyzer::UnwindGraph final{
    static constexpr u32 s_InvalidNode = Limit<u32>::s_Max;

    struct DepEdge final{
        u32 dependent = 0u;
        u32 next = s_InvalidNode;
    };

    struct MethodNodeRef final{
        u32 node = 0u;
        MethodDecl* decl = nullptr;
    };

    struct LambdaNodeRef final{
        u32 node = 0u;
        Expr* expr = nullptr;
    };

    struct PendingGenericCallDep final{
        u32 callerNode = 0u;
        const MethodDecl* callee = nullptr;
        const Expr* callExpr = nullptr;
    };

    MetaArena& arena;
    MVector<u8> unwinds;
    MVector<u8> canUnwind;
    MVector<u32> depHead;
    MVector<DepEdge> depEdges;
    HashMap<const MethodDecl*, u32, MetaArena> methodNodes;
    HashMap<const ClassDecl*, u32, MetaArena> classDefaultCtorNodes;
    HashMap<const Expr*, u32, MetaArena> lambdaNodes;
    MVector<MethodNodeRef> modifiableMethods;
    MVector<LambdaNodeRef> lambdas;
    MVector<PendingGenericCallDep> pendingGenericCalls;

    explicit UnwindGraph(MetaArena& inArena)noexcept
        : arena(inArena)
        , unwinds(inArena)
        , canUnwind(inArena)
        , depHead(inArena)
        , depEdges(inArena)
        , methodNodes(inArena)
        , classDefaultCtorNodes(inArena)
        , lambdaNodes(inArena)
        , modifiableMethods(inArena)
        , lambdas(inArena)
        , pendingGenericCalls(inArena)
    {}

    [[nodiscard]] u32 allocNode(const b8 initialUnwinds, const b8 allowUnwind){
        const u32 id = static_cast<u32>(unwinds.size());
        unwinds.push_back(initialUnwinds ? 1u : 0u);
        canUnwind.push_back(allowUnwind ? 1u : 0u);
        depHead.push_back(s_InvalidNode);
        return id;
    }

    [[nodiscard]] u32 registerMethod(MethodDecl* const decl, const b8 allowUnwind){
        const u32 id = allocNode(decl->allowsCppUnwind, allowUnwind);
        methodNodes.emplace(decl, id);
        if(allowUnwind)
            modifiableMethods.push_back(MethodNodeRef{ id, decl });
        return id;
    }

    [[nodiscard]] u32 registerClassDefaultCtor(const ClassDecl* const cls){
        const u32 id = allocNode(false, true);
        classDefaultCtorNodes.emplace(cls, id);
        return id;
    }

    [[nodiscard]] u32 findMethodNode(const MethodDecl* const decl)const noexcept{
        const auto it = methodNodes.find(decl);
        return it != methodNodes.end() ? it->second : s_InvalidNode;
    }

    [[nodiscard]] u32 findClassDefaultCtorNode(const ClassDecl* const cls)const noexcept{
        const auto it = classDefaultCtorNodes.find(cls);
        return it != classDefaultCtorNodes.end() ? it->second : s_InvalidNode;
    }

    [[nodiscard]] u32 ensureLambdaNode(const Expr* const expr){
        const auto [it, inserted] = lambdaNodes.emplace(expr, s_InvalidNode);
        if(!inserted)
            return it->second;
        const u32 id = allocNode(false, true);
        it.value() = id;
        return id;
    }

    [[nodiscard]] u32 ensureLambdaDecl(Expr* const expr){
        const auto [it, inserted] = lambdaNodes.emplace(expr, s_InvalidNode);
        u32 id = it->second;
        if(inserted){
            id = allocNode(false, true);
            it.value() = id;
        }
        lambdas.push_back(LambdaNodeRef{ id, expr });
        return id;
    }

    void markUnwinds(const u32 node)noexcept{
        if(node != s_InvalidNode && canUnwind[node])
            unwinds[node] = 1u;
    }

    void addDep(const u32 sourceNode, const u32 dependentNode){
        if(sourceNode == s_InvalidNode || dependentNode == s_InvalidNode || sourceNode == dependentNode || !canUnwind[dependentNode])
            return;
        if(unwinds[sourceNode]){
            unwinds[dependentNode] = 1u;
            return;
        }
        const u32 edgeIdx = static_cast<u32>(depEdges.size());
        depEdges.push_back(DepEdge{ dependentNode, depHead[sourceNode] });
        depHead[sourceNode] = edgeIdx;
    }

    void propagate(){
        MVector<u32> queue(arena);
        queue.reserve(unwinds.size());
        for(u32 id = 0u; id < static_cast<u32>(unwinds.size()); ++id){
            if(unwinds[id])
                queue.push_back(id);
        }
        for(usize head = 0u; head < queue.size(); ++head){
            const u32 src = queue[head];
            for(u32 edgeIdx = depHead[src]; edgeIdx != s_InvalidNode; edgeIdx = depEdges[edgeIdx].next){
                const u32 dst = depEdges[edgeIdx].dependent;
                if(!unwinds[dst] && canUnwind[dst]){
                    unwinds[dst] = 1u;
                    queue.push_back(dst);
                }
            }
        }
        for(const MethodNodeRef& ref : modifiableMethods){
            if(unwinds[ref.node])
                ref.decl->allowsCppUnwind = true;
        }
        for(const LambdaNodeRef& ref : lambdas){
            if(unwinds[ref.node])
                ref.expr->lambdaAllowsUnwind = true;
        }
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void ExceptionSpecAnalyzer::recordMethodDep(const MethodDecl* const target, const u32 dependentNode, UnwindGraph& graph)const{
    if(!target)
        return;
    const u32 targetNode = graph.findMethodNode(target);
    if(targetNode != UnwindGraph::s_InvalidNode)
        graph.addDep(targetNode, dependentNode);
    else if(target->allowsCppUnwind)
        graph.markUnwinds(dependentNode);
}

void ExceptionSpecAnalyzer::recordMethodPass(const ClassDecl* ownerClass, MethodDecl& method, const u32 methodNode, UnwindGraph& graph)const{
    MVector<ScopedVarInfo> scope(m_arena);
    scope.reserve(method.params.size() + 8u);
    for(const ParamDecl& p : method.params){
        ScopedVarInfo info;
        info.name = p.name;
        info.type = p.type;
        info.mode = p.mode;
        info.isConst = (p.mode == ParamPassingMode::In);
        info.isParam = true;
        info.retainsBorrow = p.retainsBorrow;
        scope.push_back(info);
    }

    if(ownerClass && method.isConstructor)
        recordConstructorImplicitDeps(*ownerClass, method, scope, methodNode, graph);
    if(ownerClass && method.isDestructor)
        recordDestructorImplicitDeps(*ownerClass, methodNode, graph);

    analyzeStatementList(ownerClass, &method, method.body, scope, methodNode, graph);
}

void ExceptionSpecAnalyzer::recordFieldDefaultsPass(const ClassDecl& cls, UnwindGraph& graph)const{
    MVector<ScopedVarInfo> emptyScope(m_arena);
    for(FieldDecl* field : cls.fields){
        if(!field)
            continue;
        if(field->defaultExpr)
            analyzeExpr(&cls, nullptr, *field->defaultExpr, emptyScope, UnwindGraph::s_InvalidNode, graph);
        for(Expr* arg : field->ctorArgs){
            if(arg)
                analyzeExpr(&cls, nullptr, *arg, emptyScope, UnwindGraph::s_InvalidNode, graph);
        }
    }
}

b8 ExceptionSpecAnalyzer::exprCopiesArenaValue(const Expr& valueExpr, const TypeRef* targetType, MVector<ScopedVarInfo>& scope)const{
    if(!targetType || !__hidden_adhd_exception_spec_analyzer::DoesBuiltinTypeRequireArenaOnNonEmptyInit(m_symbols.resolveBaseTypeName(targetType->name), targetType, m_symbols, m_layoutAnalyzer))
        return false;
    if(valueExpr.kind == ExprKind::StringLiteral)
        return true;
    if(valueExpr.kind == ExprKind::Call || IsAlwaysRvalueExprKind(valueExpr.kind))
        return false;
    return !__hidden_adhd_exception_spec_analyzer::IsLocalVariableIdentifier(valueExpr, scope);
}

void ExceptionSpecAnalyzer::recordClassDefaultCtorDep(const ClassDecl& cls, const b8 requirePublic, const u32 dependentNode, UnwindGraph& graph)const{
    if(const MethodDecl* ctor0 = m_symbols.findClassConstructor(cls, 0u, requirePublic)){
        recordMethodDep(ctor0, dependentNode, graph);
        return;
    }
    if(cls.isExtern){
        if(!__hidden_adhd_exception_spec_analyzer::ExternClassHasSafeTrivialDefault(cls))
            graph.markUnwinds(dependentNode);
        return;
    }
    const u32 clsDefaultNode = graph.findClassDefaultCtorNode(&cls);
    if(clsDefaultNode != UnwindGraph::s_InvalidNode)
        graph.addDep(clsDefaultNode, dependentNode);
    else if(!m_layoutAnalyzer.isClassNothrowDefaultConstructible(cls, cls.orderedFields.empty() ? cls.fields : cls.orderedFields))
        graph.markUnwinds(dependentNode);
}

void ExceptionSpecAnalyzer::recordClassCallCtorDep(
    const ClassDecl& cls,
    const Span<const Expr* const> args,
    const ClassDecl* ownerClass,
    const MethodDecl* method,
    const Span<const ScopedVarInfo> scope,
    const u32 dependentNode,
    UnwindGraph& graph
)const{
    const usize argCount = args.size();
    MVector<MStringView> argTypes(m_arena);
    MVector<u8> argIsMut(m_arena);
    if(argCount > 0u && __hidden_adhd_exception_spec_analyzer::HasMultipleConstructors(cls))
        m_checker.buildCallArgHints(ownerClass, method, args, scope, argTypes, argIsMut);
    const b8 requirePublic = !m_symbols.canAccessPrivateMembers(cls, ownerClass);
    if(const MethodDecl* ctor = m_symbols.findClassConstructor(cls, argCount, requirePublic, argTypes, argIsMut)){
        recordMethodDep(ctor, dependentNode, graph);
        return;
    }
    if(cls.isExtern){
        if(argCount > 0u || !__hidden_adhd_exception_spec_analyzer::ExternClassHasSafeTrivialDefault(cls))
            graph.markUnwinds(dependentNode);
        return;
    }
    if(argCount == 0u)
        recordClassDefaultCtorDep(cls, requirePublic, dependentNode, graph);
}

void ExceptionSpecAnalyzer::recordConstructorImplicitDeps(const ClassDecl& ownerClass, const MethodDecl& ctor, MVector<ScopedVarInfo>& scope, const u32 ctorNode, UnwindGraph& graph)const{
    for(const MethodDecl::DeducedCppBaseInit& baseInit : ctor.deducedCppBaseInits){
        if(!baseInit.isNothrow)
            graph.markUnwinds(ctorNode);
    }
    if(ownerClass.concreteBase)
        recordClassDefaultCtorDep(*ownerClass.concreteBase, false, ctorNode, graph);

    const Span<const FieldDecl* const> fields = ownerClass.orderedFields.empty() ? ownerClass.fields : ownerClass.orderedFields;
    for(const FieldDecl* field : fields){
        if(!field || field->isStatic || !field->type)
            continue;
        const TypeRef* fieldType = m_symbols.unwrapTypeAlias(field->type);
        if(!fieldType || m_symbols.resolveRefMode(fieldType) != ParamPassingMode::None)
            continue;
        const MStringView fieldBase = m_symbols.resolveBaseTypeName(fieldType->name);

        if(field->defaultExpr){
            analyzeExpr(&ownerClass, &ctor, *field->defaultExpr, scope, ctorNode, graph);
            if(field->defaultExpr->kind == ExprKind::StringLiteral && m_layoutAnalyzer.requiresMotherArena(*fieldType))
                graph.markUnwinds(ctorNode);
            else if(m_layoutAnalyzer.requiresMotherArena(*fieldType) && !m_checker.isRvalueTemporaryExpr(&ownerClass, &ctor, *field->defaultExpr, scope))
                graph.markUnwinds(ctorNode);
        }
        else if(field->hasCtorInit){
            for(Expr* arg : field->ctorArgs){
                if(arg)
                    analyzeExpr(&ownerClass, &ctor, *arg, scope, ctorNode, graph);
            }
            if(!field->ctorArgs.empty() && m_layoutAnalyzer.requiresMotherArena(*fieldType))
                graph.markUnwinds(ctorNode);
            if(const ClassDecl* fieldCls = m_symbols.findClass(fieldBase))
                recordClassCallCtorDep(*fieldCls, field->ctorArgs, &ownerClass, &ctor, scope, ctorNode, graph);
            else if(field->ctorArgs.size() == 1u && field->ctorArgs[0] && field->ctorArgs[0]->kind == ExprKind::StringLiteral && IsStringLikeType(fieldBase) && m_layoutAnalyzer.requiresMotherArena(*fieldType))
                graph.markUnwinds(ctorNode);
            else if(!__hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(fieldBase, m_symbols))
                graph.markUnwinds(ctorNode);
        }
        else{
            if(const ClassDecl* fieldCls = m_symbols.findClass(fieldBase))
                recordClassDefaultCtorDep(*fieldCls, !m_symbols.canAccessPrivateMembers(*fieldCls, &ownerClass), ctorNode, graph);
            else if(!(fieldType && fieldType->isFuncType) && !__hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(fieldBase, m_symbols))
                graph.markUnwinds(ctorNode);
        }
    }
}

void ExceptionSpecAnalyzer::recordDestructorImplicitDeps(const ClassDecl& ownerClass, const u32 dtorNode, UnwindGraph& graph)const{
    if(ownerClass.concreteBase){
        for(const MethodDecl* m : ownerClass.concreteBase->methods){
            if(m && m->isDestructor)
                recordMethodDep(m, dtorNode, graph);
        }
    }
    for(const FieldDecl* field : ownerClass.fields){
        if(!field || field->isStatic || !field->type)
            continue;
        const TypeRef* fieldType = m_symbols.unwrapTypeAlias(field->type);
        if(!fieldType || m_symbols.resolveRefMode(fieldType) != ParamPassingMode::None)
            continue;
        const MStringView fieldBase = m_symbols.resolveBaseTypeName(fieldType->name);
        if(const ClassDecl* fieldCls = m_symbols.findClass(fieldBase); fieldCls && !fieldCls->isExtern){
            for(const MethodDecl* fm : fieldCls->methods){
                if(fm && fm->isDestructor)
                    recordMethodDep(fm, dtorNode, graph);
            }
        }
    }
}

void ExceptionSpecAnalyzer::pushVarDeclToScope(const ClassDecl* ownerClass, const MethodDecl* method, const Stmt& stmt, MVector<ScopedVarInfo>& scope)const{
    ScopedVarInfo info;
    info.name = stmt.name;
    info.type = stmt.varType;
    info.mode = stmt.varType ? stmt.varType->refMode : ParamPassingMode::None;
    info.isConst = stmt.isConst;
    if(stmt.expr && stmt.expr->kind == ExprKind::Lambda)
        info.lambdaExpr = stmt.expr;
    if(stmt.varType && stmt.varType->isAuto && stmt.expr){
        info.inferredTypeName = m_checker.inferExprBaseType(ownerClass, method, *stmt.expr, scope);
        if(const TypeRef* resolved = m_checker.inferExprTypeRef(ownerClass, method, *stmt.expr, scope)){
            TypeRef* copy = AllocateAstNode<TypeRef>(m_arena);
            *copy = *resolved;
            copy->refMode = info.mode;
            info.type = copy;
        }
    }
    scope.push_back(info);
}

void ExceptionSpecAnalyzer::analyzeStatementList(const ClassDecl* ownerClass, const MethodDecl* method, const Span<Stmt* const> statements, MVector<ScopedVarInfo>& scope, const u32 currentNode, UnwindGraph& graph)const{
    const usize savedScopeSize = scope.size();
    for(Stmt* stmt : statements){
        if(stmt)
            analyzeStatement(ownerClass, method, *stmt, scope, currentNode, graph);
    }
    while(scope.size() > savedScopeSize)
        scope.pop_back();
}

void ExceptionSpecAnalyzer::analyzeStatement(const ClassDecl* ownerClass, const MethodDecl* method, Stmt& stmt, MVector<ScopedVarInfo>& scope, const u32 currentNode, UnwindGraph& graph)const{
    switch(stmt.kind){
    case StmtKind::Block:
        analyzeStatementList(ownerClass, method, stmt.statements, scope, currentNode, graph);
        break;
    case StmtKind::VarDecl:{
        if(stmt.expr)
            analyzeExpr(ownerClass, method, *stmt.expr, scope, currentNode, graph);
        for(Expr* arg : stmt.arguments){
            if(arg)
                analyzeExpr(ownerClass, method, *arg, scope, currentNode, graph);
        }

        const ParamPassingMode::Enum refMode = stmt.varType ? m_symbols.resolveRefMode(stmt.varType) : ParamPassingMode::None;
        const TypeRef* effectiveType = (stmt.varType && stmt.varType->isAuto && stmt.expr)
            ? m_checker.inferExprTypeRef(ownerClass, method, *stmt.expr, scope)
            : m_symbols.unwrapTypeAlias(stmt.varType);
        const MStringView baseType = effectiveType
            ? m_symbols.resolveBaseTypeName(effectiveType->name)
            : ((stmt.varType && stmt.varType->isAuto && stmt.expr)
                ? m_checker.inferExprBaseType(ownerClass, method, *stmt.expr, scope)
                : MStringView{});

        if(refMode == ParamPassingMode::None && !baseType.empty()){
            if(const ClassDecl* cls = m_symbols.findClass(baseType)){
                if(stmt.isCtorInit)
                    recordClassCallCtorDep(*cls, stmt.arguments, ownerClass, method, scope, currentNode, graph);
                else if(!stmt.expr)
                    recordClassDefaultCtorDep(*cls, !m_symbols.canAccessPrivateMembers(*cls, ownerClass), currentNode, graph);
                else if(exprCopiesArenaValue(*stmt.expr, effectiveType, scope))
                    graph.markUnwinds(currentNode);
            }
            else if(stmt.isCtorInit){
                if(!__hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(baseType, m_symbols))
                    graph.markUnwinds(currentNode);
                else if(!stmt.arguments.empty() && __hidden_adhd_exception_spec_analyzer::DoesBuiltinTypeRequireArenaOnNonEmptyInit(baseType, effectiveType, m_symbols, m_layoutAnalyzer))
                    graph.markUnwinds(currentNode);
            }
            else if(!stmt.expr){
                if(!(effectiveType && effectiveType->isFuncType) && !__hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(baseType, m_symbols))
                    graph.markUnwinds(currentNode);
            }
            else if(exprCopiesArenaValue(*stmt.expr, effectiveType, scope)){
                graph.markUnwinds(currentNode);
            }
        }

        pushVarDeclToScope(ownerClass, method, stmt, scope);
        break;
    }
    case StmtKind::ExprStmt:
        if(stmt.expr)
            analyzeExpr(ownerClass, method, *stmt.expr, scope, currentNode, graph);
        break;
    case StmtKind::Return:
        if(stmt.expr){
            analyzeExpr(ownerClass, method, *stmt.expr, scope, currentNode, graph);
            if(method && method->returnType && m_symbols.resolveRefMode(method->returnType) == ParamPassingMode::None){
                const TypeRef* retType = m_symbols.unwrapTypeAlias(method->returnType);
                if(exprCopiesArenaValue(*stmt.expr, retType, scope))
                    graph.markUnwinds(currentNode);
            }
        }
        break;
    case StmtKind::If:
        if(stmt.condition)
            analyzeExpr(ownerClass, method, *stmt.condition, scope, currentNode, graph);
        analyzeStatementList(ownerClass, method, stmt.statements, scope, currentNode, graph);
        analyzeStatementList(ownerClass, method, stmt.elseStatements, scope, currentNode, graph);
        break;
    case StmtKind::Switch:
        if(stmt.expr)
            analyzeExpr(ownerClass, method, *stmt.expr, scope, currentNode, graph);
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr)
                analyzeExpr(ownerClass, method, *sc.matchExpr, scope, currentNode, graph);
            analyzeStatementList(ownerClass, method, sc.statements, scope, currentNode, graph);
        }
        break;
    case StmtKind::ForRange:{
        if(stmt.expr)
            analyzeExpr(ownerClass, method, *stmt.expr, scope, currentNode, graph);
        const usize savedScopeSize = scope.size();
        ScopedVarInfo loopVar;
        loopVar.name = stmt.name;
        loopVar.mode = stmt.rangeMode;
        loopVar.isConst = (stmt.rangeMode == ParamPassingMode::In || stmt.isConst);
        const TypeRef* rangeTypeRef = stmt.expr ? m_checker.inferExprTypeRef(ownerClass, method, *stmt.expr, scope) : nullptr;
        const TypeRef* elemTypeRef = nullptr;
        if(stmt.varType && !stmt.varType->isAuto){
            elemTypeRef = m_symbols.unwrapTypeAlias(stmt.varType);
            loopVar.type = stmt.varType;
        }
        else if(rangeTypeRef){
            const TypeRef* unwrappedRange = m_symbols.unwrapTypeAlias(rangeTypeRef);
            if(unwrappedRange && !unwrappedRange->templateArgs.empty() && unwrappedRange->templateArgs[0].type){
                elemTypeRef = m_symbols.unwrapTypeAlias(unwrappedRange->templateArgs[0].type);
                loopVar.type = unwrappedRange->templateArgs[0].type;
            }
        }
        if(stmt.rangeMode == ParamPassingMode::None && elemTypeRef && m_layoutAnalyzer.requiresMotherArena(*elemTypeRef))
            graph.markUnwinds(currentNode);
        scope.push_back(loopVar);
        analyzeStatementList(ownerClass, method, stmt.statements, scope, currentNode, graph);
        while(scope.size() > savedScopeSize)
            scope.pop_back();
        break;
    }
    case StmtKind::ForIndex:{
        const usize savedScopeSize = scope.size();
        if(stmt.initStmt)
            analyzeStatement(ownerClass, method, *stmt.initStmt, scope, currentNode, graph);
        if(stmt.condition)
            analyzeExpr(ownerClass, method, *stmt.condition, scope, currentNode, graph);
        if(stmt.stepExpr)
            analyzeExpr(ownerClass, method, *stmt.stepExpr, scope, currentNode, graph);
        analyzeStatementList(ownerClass, method, stmt.statements, scope, currentNode, graph);
        while(scope.size() > savedScopeSize)
            scope.pop_back();
        break;
    }
    case StmtKind::While:
    case StmtKind::DoWhile:
        if(stmt.condition)
            analyzeExpr(ownerClass, method, *stmt.condition, scope, currentNode, graph);
        analyzeStatementList(ownerClass, method, stmt.statements, scope, currentNode, graph);
        break;
    case StmtKind::ParallelForRange:
    case StmtKind::ParallelForIndex:
    case StmtKind::ParallelBlock:
    case StmtKind::ParallelCall:
        graph.markUnwinds(currentNode);
        if(stmt.initStmt)
            analyzeStatement(ownerClass, method, *stmt.initStmt, scope, currentNode, graph);
        if(stmt.condition)
            analyzeExpr(ownerClass, method, *stmt.condition, scope, currentNode, graph);
        if(stmt.stepExpr)
            analyzeExpr(ownerClass, method, *stmt.stepExpr, scope, currentNode, graph);
        if(stmt.expr)
            analyzeExpr(ownerClass, method, *stmt.expr, scope, currentNode, graph);
        for(Expr* arg : stmt.arguments){
            if(arg)
                analyzeExpr(ownerClass, method, *arg, scope, currentNode, graph);
        }
        analyzeStatementList(ownerClass, method, stmt.statements, scope, currentNode, graph);
        break;
    case StmtKind::GpuFor:
        graph.markUnwinds(currentNode);
        if(stmt.gpuCommandExpr)
            analyzeExpr(ownerClass, method, *stmt.gpuCommandExpr, scope, currentNode, graph);
        if(stmt.expr)
            analyzeExpr(ownerClass, method, *stmt.expr, scope, currentNode, graph);
        for(Expr* arg : stmt.arguments){
            if(arg)
                analyzeExpr(ownerClass, method, *arg, scope, currentNode, graph);
        }
        break;
    case StmtKind::Diagnostic:
        if(stmt.diagnosticKind != DiagnosticKind::Assert)
            graph.markUnwinds(currentNode);
        for(Expr* arg : stmt.arguments){
            if(arg)
                analyzeExpr(ownerClass, method, *arg, scope, currentNode, graph);
        }
        break;
    case StmtKind::Break:
    case StmtKind::Continue:
    case StmtKind::Discard:
        break;
    }
}

void ExceptionSpecAnalyzer::analyzeExpr(const ClassDecl* ownerClass, const MethodDecl* method, Expr& expr, MVector<ScopedVarInfo>& scope, const u32 currentNode, UnwindGraph& graph)const{
    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::StringLiteral:
    case ExprKind::Identifier:
    case ExprKind::ThisMember:
    case ExprKind::LayoutQuery:
        break;
    case ExprKind::ScopeAccess:
        if(expr.lhs)
            analyzeExpr(ownerClass, method, *expr.lhs, scope, currentNode, graph);
        break;
    case ExprKind::MemberAccess:
        if(expr.lhs)
            analyzeExpr(ownerClass, method, *expr.lhs, scope, currentNode, graph);
        break;
    case ExprKind::Cast:
    case ExprKind::BitCast:
        if(expr.lhs)
            analyzeExpr(ownerClass, method, *expr.lhs, scope, currentNode, graph);
        if(expr.lhs && expr.targetType && m_symbols.resolveRefMode(expr.targetType) == ParamPassingMode::None){
            const TypeRef* targetUnwrapped = m_symbols.unwrapTypeAlias(expr.targetType);
            if(exprCopiesArenaValue(*expr.lhs, targetUnwrapped, scope))
                graph.markUnwinds(currentNode);
        }
        break;
    case ExprKind::Index:{
        if(expr.lhs)
            analyzeExpr(ownerClass, method, *expr.lhs, scope, currentNode, graph);
        if(expr.rhs)
            analyzeExpr(ownerClass, method, *expr.rhs, scope, currentNode, graph);
        if(expr.lhs){
            const TypeRef* lhsTypeRef = nullptr;
            const MStringView lhsBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs, scope, &lhsTypeRef);
            if(!m_symbols.hasTypeSymbol(lhsBase)){
                if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(lhsBase); genericInfo && genericInfo->isReflectedMap)
                    graph.markUnwinds(currentNode);
            }
            else if(const ClassDecl* cls = m_symbols.findClass(lhsBase)){
                const b8 recvIsConst = method ? m_checker.isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
                if(const MethodDecl* opMethod = m_checker.resolveCustomOperator(ownerClass, method, lhsTypeRef, lhsBase, OperatorSemantics::s_SubscriptSymbol, 1u, recvIsConst))
                    recordMethodDep(opMethod, currentNode, graph);
                else if(cls->isExtern)
                    graph.markUnwinds(currentNode);
            }
        }
        break;
    }
    case ExprKind::Unary:{
        if(expr.lhs){
            analyzeExpr(ownerClass, method, *expr.lhs, scope, currentNode, graph);
            if(expr.lhs->kind != ExprKind::IntegerLiteral && expr.lhs->kind != ExprKind::FloatLiteral && expr.lhs->kind != ExprKind::DoubleLiteral && expr.lhs->kind != ExprKind::HalfLiteral && expr.lhs->kind != ExprKind::BoolLiteral){
                const TypeRef* lhsTypeRef = nullptr;
                const MStringView lhsBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs, scope, &lhsTypeRef);
                const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
                if(!opSym.empty() && m_symbols.hasTypeSymbol(lhsBase)){
                    const b8 recvIsConst = method ? m_checker.isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
                    if(const MethodDecl* opMethod = m_checker.resolveCustomOperator(ownerClass, method, lhsTypeRef, lhsBase, opSym, 0u, recvIsConst))
                        recordMethodDep(opMethod, currentNode, graph);
                }
            }
        }
        break;
    }
    case ExprKind::Binary:{
        if(expr.lhs)
            analyzeExpr(ownerClass, method, *expr.lhs, scope, currentNode, graph);
        if(expr.rhs)
            analyzeExpr(ownerClass, method, *expr.rhs, scope, currentNode, graph);
        if(!expr.lhs)
            break;
        const b8 isAssign = OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op);
        if(!isAssign && (expr.lhs->kind == ExprKind::IntegerLiteral || expr.lhs->kind == ExprKind::FloatLiteral || expr.lhs->kind == ExprKind::DoubleLiteral || expr.lhs->kind == ExprKind::HalfLiteral || expr.lhs->kind == ExprKind::BoolLiteral))
            break;

        const TypeRef* lhsTypeRef = nullptr;
        const MStringView lhsBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs, scope, &lhsTypeRef);
        if(isAssign){
            if(__hidden_adhd_exception_spec_analyzer::DoesBuiltinTypeRequireArenaOnNonEmptyInit(lhsBase, lhsTypeRef, m_symbols, m_layoutAnalyzer))
                graph.markUnwinds(currentNode);
            if(m_symbols.hasTypeSymbol(lhsBase)){
                const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
                const b8 recvIsConst = method ? m_checker.isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
                if(const MethodDecl* opMethod = m_checker.resolveCustomOperator(ownerClass, method, lhsTypeRef, lhsBase, opSym, 1u, recvIsConst))
                    recordMethodDep(opMethod, currentNode, graph);
                else if(expr.op == TokenType::Equal){
                    if(const ClassDecl* cls = m_symbols.findClass(lhsBase); cls && cls->needsClassArena)
                        graph.markUnwinds(currentNode);
                }
            }
        }
        else{
            if(expr.op == TokenType::Plus && !m_symbols.hasTypeSymbol(lhsBase) && IsStringLikeType(lhsBase) && SymbolTable::IsArenaBackedContainer(lhsBase))
                graph.markUnwinds(currentNode);
            const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
            if(!opSym.empty() && m_symbols.hasTypeSymbol(lhsBase)){
                const b8 recvIsConst = method ? m_checker.isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
                if(const MethodDecl* opMethod = m_checker.resolveCustomOperator(ownerClass, method, lhsTypeRef, lhsBase, opSym, 1u, recvIsConst))
                    recordMethodDep(opMethod, currentNode, graph);
            }
        }
        break;
    }
    case ExprKind::Lambda:{
        const u32 lambdaNodeId = graph.ensureLambdaDecl(&expr);
        MVector<ScopedVarInfo> lambdaScope(m_arena);
        lambdaScope.reserve(expr.lambdaCaptures.size() + expr.lambdaParams.size());
        for(const LambdaCapture& cap : expr.lambdaCaptures){
            if(cap.isGlobalConstant)
                continue;
            if(KeywordSemantics::IsThisKeyword(cap.name)){
                ScopedVarInfo thisCap;
                thisCap.name = KeywordSemantics::s_This;
                thisCap.isConst = (cap.mode == ParamPassingMode::In) || (method && method->isConst);
                lambdaScope.push_back(thisCap);
                continue;
            }
            if(const ScopedVarInfo* outer = TypeChecker::FindScopedVar(scope, cap.name)){
                ScopedVarInfo capInfo = *outer;
                capInfo.mode = cap.mode;
                capInfo.isConst = (cap.mode == ParamPassingMode::In);
                if(cap.mode != ParamPassingMode::Mut && capInfo.type && m_symbols.resolveRefMode(capInfo.type) == ParamPassingMode::None){
                    const TypeRef* unwrappedCap = m_symbols.unwrapTypeAlias(capInfo.type);
                    if(unwrappedCap && m_layoutAnalyzer.requiresMotherArena(*unwrappedCap))
                        graph.markUnwinds(currentNode);
                }
                lambdaScope.push_back(capInfo);
            }
        }
        for(const ParamDecl& p : expr.lambdaParams){
            ScopedVarInfo pInfo;
            pInfo.name = p.name;
            pInfo.type = p.type;
            pInfo.mode = p.mode;
            pInfo.isConst = (p.mode == ParamPassingMode::In);
            pInfo.isParam = true;
            pInfo.retainsBorrow = p.retainsBorrow;
            lambdaScope.push_back(pInfo);
        }
        analyzeStatementList(ownerClass, method, expr.lambdaBody, lambdaScope, lambdaNodeId, graph);
        break;
    }
    case ExprKind::Call:
        analyzeCallExpr(ownerClass, method, expr, scope, currentNode, graph);
        break;
    }
}

void ExceptionSpecAnalyzer::analyzeCallExpr(const ClassDecl* ownerClass, const MethodDecl* method, Expr& expr, MVector<ScopedVarInfo>& scope, const u32 currentNode, UnwindGraph& graph)const{
    if(expr.lhs && expr.lhs->kind != ExprKind::Identifier && expr.lhs->kind != ExprKind::ThisMember && expr.lhs->kind != ExprKind::ScopeAccess){
        if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs)
            analyzeExpr(ownerClass, method, *expr.lhs->lhs, scope, currentNode, graph);
        else
            analyzeExpr(ownerClass, method, *expr.lhs, scope, currentNode, graph);
    }
    for(Expr* arg : expr.arguments){
        if(arg)
            analyzeExpr(ownerClass, method, *arg, scope, currentNode, graph);
    }
    if(!expr.lhs)
        return;

    const usize argCount = expr.arguments.size();
    MVector<MStringView> argTypes(m_arena);
    MVector<u8> argIsMut(m_arena);
    b8 hintsBuilt = false;
    const auto ensureArgHints = [&](){
        if(!hintsBuilt && argCount > 0u){
            m_checker.buildCallArgHints(ownerClass, method, expr.arguments, scope, argTypes, argIsMut);
            hintsBuilt = true;
        }
    };

    if(expr.lhs->kind == ExprKind::Identifier){
        const MStringView callee = expr.lhs->text;
        DiagnosticKind::Enum diagKind = DiagnosticKind::Assert;
        if(KeywordSemantics::TryParseDiagnosticKind(callee, diagKind)){
            if(diagKind != DiagnosticKind::Assert)
                graph.markUnwinds(currentNode);
            return;
        }

        if(const ScopedVarInfo* localVar = TypeChecker::FindScopedVar(scope, callee)){
            if(localVar->lambdaExpr)
                graph.addDep(graph.ensureLambdaNode(localVar->lambdaExpr), currentNode);
            else
                graph.markUnwinds(currentNode);
            return;
        }
        if(TypeChecker::FindTemplateParam(ownerClass, method, callee) != nullptr){
            graph.markUnwinds(currentNode);
            return;
        }

        if(m_symbols.hasMultipleFreeFunctions(callee))
            ensureArgHints();
        if(const MethodDecl* fn = m_symbols.findFreeFunction(callee, &argCount, argTypes, argIsMut)){
            if(__hidden_adhd_exception_spec_analyzer::IsEligibleGenericNoexceptFreeFunction(*fn)){
                if(currentNode != UnwindGraph::s_InvalidNode)
                    graph.pendingGenericCalls.push_back(UnwindGraph::PendingGenericCallDep{ currentNode, fn, &expr });
            }
            else{
                recordMethodDep(fn, currentNode, graph);
            }
            return;
        }

        const MStringView baseCallee = m_symbols.resolveBaseTypeName(callee);
        if(const ClassDecl* ctorCls = m_symbols.findClass(baseCallee)){
            recordClassCallCtorDep(*ctorCls, expr.arguments, ownerClass, method, scope, currentNode, graph);
            return;
        }

        if(!m_symbols.hasTypeSymbol(baseCallee)){
            if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(callee)){
                if(fnInfo->allowsCppUnwind)
                    graph.markUnwinds(currentNode);
                return;
            }

            if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(baseCallee)){
                if(!__hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(baseCallee, m_symbols) || (genericInfo->isArenaBacked && argCount > 0u)){
                    graph.markUnwinds(currentNode);
                    return;
                }
                TypeRef constructedRef(m_arena);
                constructedRef.name = callee;
                constructedRef.templateArgs = expr.callTemplateArgs;
                if(m_layoutAnalyzer.requiresMotherArena(constructedRef)){
                    for(const Expr* arg : expr.arguments){
                        if(arg && !m_checker.isRvalueTemporaryExpr(ownerClass, method, *arg, scope)){
                            graph.markUnwinds(currentNode);
                            return;
                        }
                    }
                }
                return;
            }

            if(m_checker.isConstructibleTypeName(callee, baseCallee)
                && __hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(baseCallee, m_symbols)){
                if(argCount > 0u && (SymbolTable::IsArenaBackedContainer(baseCallee) || IsArenaFirstCtorType(baseCallee)))
                    graph.markUnwinds(currentNode);
                return;
            }
        }
        graph.markUnwinds(currentNode);
        return;
    }

    if(expr.lhs->kind == ExprKind::Lambda){
        graph.addDep(graph.ensureLambdaNode(expr.lhs), currentNode);
        return;
    }

    if(expr.lhs->kind == ExprKind::ThisMember && ownerClass){
        const b8 isConstThis = method ? m_checker.isThisConstInScope(*method, scope) : false;
        if(m_symbols.hasMultipleClassMethods(*ownerClass, expr.lhs->text, false))
            ensureArgHints();
        if(const MethodDecl* m = m_symbols.findClassMethod(*ownerClass, expr.lhs->text, &argCount, isConstThis, false, argTypes, argIsMut)){
            recordMethodDep(m, currentNode, graph);
            return;
        }
        if(SymbolTable::FindClassField(*ownerClass, expr.lhs->text) != nullptr){
            graph.markUnwinds(currentNode);
            return;
        }
        if(const BuiltinReceiverMethodInfo* inheritedRecv = m_symbols.findInheritedBuiltinReceiverMethod(ownerClass, nullptr, expr.lhs->text)){
            if(const BuiltinReceiverSignatureInfo* sig = FindBuiltinReceiverSignature(inheritedRecv->receiverTypeName, expr.lhs->text)){
                if(sig->allowsCppUnwind)
                    graph.markUnwinds(currentNode);
            }
            else if(inheritedRecv->allowsCppUnwind){
                graph.markUnwinds(currentNode);
            }
            return;
        }
        graph.markUnwinds(currentNode);
        return;
    }

    if(
        expr.lhs->kind == ExprKind::ScopeAccess
        && !expr.lhs->lhs
        && expr.lhs->text.empty()
        && expr.lhs->scopeChain.size() == 2u
        && m_checker.isUnshadowedTypeScopeAccess(scope, expr.lhs->scopeChain[0])
    ){
        const MStringView scopeName = m_symbols.resolveBaseTypeName(expr.lhs->scopeChain[0]);
        const MStringView memberName = expr.lhs->scopeChain[1];
        if(const ClassDecl* scopedCls = m_symbols.findClass(scopeName)){
            const b8 requirePublic = !m_symbols.canAccessPrivateMembers(*scopedCls, ownerClass);
            if(m_symbols.hasMultipleClassMethods(*scopedCls, memberName, true))
                ensureArgHints();
            if(const MethodDecl* m = m_symbols.findClassMethod(*scopedCls, memberName, &argCount, false, requirePublic, argTypes, argIsMut, true)){
                recordMethodDep(m, currentNode, graph);
                return;
            }
            if(SymbolTable::FindClassField(*scopedCls, memberName) != nullptr || scopedCls->isExtern){
                graph.markUnwinds(currentNode);
                return;
            }
        }
        if(!m_symbols.hasTypeSymbol(expr.lhs->scopeChain[0])){
            if(const BuiltinFunctionInfo* fnInfo = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], memberName)){
                if(fnInfo->allowsCppUnwind)
                    graph.markUnwinds(currentNode);
                return;
            }
        }
        graph.markUnwinds(currentNode);
        return;
    }

    if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
        const TypeRef* recvTypeRef = nullptr;
        const MStringView recvBase = m_checker.inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope, &recvTypeRef);
        const MStringView mName = expr.lhs->text;
        const b8 recvIsConst = method ? m_checker.isReceiverConst(ownerClass, *method, *expr.lhs->lhs, scope) : false;

        if(TypeChecker::FindTemplateParam(ownerClass, method, recvBase) != nullptr){
            graph.markUnwinds(currentNode);
            return;
        }

        if(const ClassDecl* cls = m_symbols.findClass(recvBase)){
            const b8 requirePublic = !m_symbols.canAccessPrivateMembers(*cls, ownerClass);
            if(m_symbols.hasMultipleClassMethods(*cls, mName, false))
                ensureArgHints();
            if(const MethodDecl* m = m_symbols.findClassMethod(*cls, mName, &argCount, recvIsConst, requirePublic, argTypes, argIsMut)){
                recordMethodDep(m, currentNode, graph);
                return;
            }
            if(SymbolTable::FindClassField(*cls, mName) != nullptr){
                graph.markUnwinds(currentNode);
                return;
            }
            if(const BuiltinReceiverMethodInfo* inheritedRecv = m_symbols.findInheritedBuiltinReceiverMethod(cls, nullptr, mName)){
                if(const BuiltinReceiverSignatureInfo* sig = FindBuiltinReceiverSignature(inheritedRecv->receiverTypeName, mName)){
                    if(sig->allowsCppUnwind)
                        graph.markUnwinds(currentNode);
                }
                else if(inheritedRecv->allowsCppUnwind){
                    graph.markUnwinds(currentNode);
                }
                return;
            }
            graph.markUnwinds(currentNode);
            return;
        }

        if(recvTypeRef){
            if(const InterfaceDecl* ifaceDecl = m_symbols.findInterface(recvBase)){
                if(!ifaceDecl->isExtern){
                    graph.markUnwinds(currentNode);
                    return;
                }
                if(m_symbols.hasMultipleInterfaceMethods(*recvTypeRef, mName))
                    ensureArgHints();
                if(const MethodDecl* m = m_symbols.findInterfaceMethod(*recvTypeRef, mName, &argCount, 0u, argTypes, argIsMut)){
                    recordMethodDep(m, currentNode, graph);
                    return;
                }
                graph.markUnwinds(currentNode);
                return;
            }
        }

        if(!m_symbols.hasTypeSymbol(recvBase)){
            const SpecialMethodKind::Enum specialMethod = FindSpecialMethodSemantics(mName);
            if(
                specialMethod == SpecialMethodKind::CheckedElementAccess
                || specialMethod == SpecialMethodKind::EcsEmplaceSystem
                || specialMethod == SpecialMethodKind::EcsEmplaceComponent
                || specialMethod == SpecialMethodKind::AssetLoadBinary
            ){
                graph.markUnwinds(currentNode);
                return;
            }
            if(const BuiltinReceiverSignatureInfo* sig = FindBuiltinReceiverSignature(recvBase, mName)){
                if(sig->allowsCppUnwind)
                    graph.markUnwinds(currentNode);
                return;
            }
            if(const BuiltinReceiverMethodInfo* recvMethod = FindBuiltinReceiverMethod(recvBase, mName)){
                if(recvMethod->allowsCppUnwind)
                    graph.markUnwinds(currentNode);
                return;
            }
            if(const BuiltinMemberMethodInfo* memberMethod = FindBuiltinMemberMethod(mName)){
                if(memberMethod->allowsCppUnwind)
                    graph.markUnwinds(currentNode);
                return;
            }
        }
        graph.markUnwinds(currentNode);
        return;
    }

    graph.markUnwinds(currentNode);
}

void ExceptionSpecAnalyzer::analyze(TranslationUnit& unit)const{
    for(InterfaceDecl* iface : unit.interfaces){
        if(!iface || iface->isExtern)
            continue;
        for(MethodDecl* m : iface->methods){
            if(!m || m->isExtern)
                continue;
            m->isOpenVirtualContract = true;
            m->allowsCppUnwind = true;
        }
    }

    UnwindGraph graph(m_arena);
    MVector<ClassDecl*> nonExternClasses(m_arena);
    nonExternClasses.reserve(unit.classes.size());

    for(ClassDecl* cls : unit.classes){
        if(!cls || cls->isExtern)
            continue;
        nonExternClasses.push_back(cls);

        const b8 hasRole = __hidden_adhd_exception_spec_analyzer::HasRoleContract(*cls);
        b8 hasNonTrivialInterfaceBase = false;
        for(const TypeRef* base : cls->implementedInterfaces){
            if(base && !IsNonCopyableBaseInterfaceName(m_symbols.resolveBaseTypeName(base->name))){
                hasNonTrivialInterfaceBase = true;
                break;
            }
        }
        for(FieldDecl* f : cls->fields){
            if(!f)
                continue;
            __hidden_adhd_exception_spec_analyzer::ResetExprLambdas(f->defaultExpr);
            for(Expr* arg : f->ctorArgs)
                __hidden_adhd_exception_spec_analyzer::ResetExprLambdas(arg);
        }
        for(MethodDecl* m : cls->methods){
            if(!m || m->isExtern)
                continue;
            m->forceNothrowContract = false;
            m->isOpenVirtualContract = false;
            if(m->isDestructor){
                if(m_symbols.hasPolymorphicBase(*cls) || hasNonTrivialInterfaceBase || cls->isExtensible || cls->concreteBase != nullptr || hasRole)
                    m->forceNothrowContract = true;
            }
            else if(m->isConstructor){
                if(hasRole)
                    m->forceNothrowContract = true;
            }
            else if(m->isOverride){
                if(__hidden_adhd_exception_spec_analyzer::IsNothrowOverrideContract(*cls, *m, m_symbols, m_arena))
                    m->forceNothrowContract = true;
                else if(cls->isExtensible)
                    m->isOpenVirtualContract = true;
            }

            if(m->forceNothrowContract)
                m->allowsCppUnwind = false;
            else if(m->isOpenVirtualContract)
                m->allowsCppUnwind = true;
            else if(!m->hasBody || m->declaredBodylessInImport)
                m->allowsCppUnwind = true;
            else
                m->allowsCppUnwind = false;

            __hidden_adhd_exception_spec_analyzer::ResetStmtLambdas(m->body);
            (void)graph.registerMethod(m, __hidden_adhd_exception_spec_analyzer::CanClassHaveBodyUnwind(*m));
        }
        (void)graph.registerClassDefaultCtor(cls);
    }

    for(MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isExtern)
            continue;
        fn->synthesizedNoexceptClauses.clear();
        if(__hidden_adhd_exception_spec_analyzer::IsEligibleGenericNoexceptFreeFunction(*fn)){
            fn->allowsCppUnwind = true;
            __hidden_adhd_exception_spec_analyzer::ResetStmtLambdas(fn->body);
            (void)graph.registerMethod(fn, false);
            continue;
        }
        fn->allowsCppUnwind = !fn->hasBody || fn->declaredBodylessInImport;
        __hidden_adhd_exception_spec_analyzer::ResetStmtLambdas(fn->body);
        (void)graph.registerMethod(fn, __hidden_adhd_exception_spec_analyzer::CanFreeFunctionHaveBodyUnwind(*fn));
    }

    for(ClassDecl* cls : nonExternClasses){
        const u32 clsDefaultNode = graph.findClassDefaultCtorNode(cls);
        if(clsDefaultNode == UnwindGraph::s_InvalidNode)
            continue;
        if(cls->concreteBase){
            const ClassDecl& base = *cls->concreteBase;
            b8 baseHasUserCtor = false;
            for(const MethodDecl* method : base.methods){
                if(method && method->isConstructor){
                    baseHasUserCtor = true;
                    if(method->minArgCount == 0u)
                        recordMethodDep(method, clsDefaultNode, graph);
                }
            }
            if(!baseHasUserCtor && !base.isExtern)
                graph.addDep(graph.findClassDefaultCtorNode(&base), clsDefaultNode);
        }
        const Span<const FieldDecl* const> fields = cls->orderedFields.empty() ? cls->fields : cls->orderedFields;
        for(const FieldDecl* field : fields){
            if(!field || field->isStatic || !field->type)
                continue;
            if(m_symbols.resolveRefMode(field->type) != ParamPassingMode::None)
                continue;
            const TypeRef* checkType = __hidden_adhd_exception_spec_analyzer::UnwrapArrayElementType(m_symbols, field->type);
            if(!checkType)
                continue;
            const MStringView baseFieldType = m_symbols.resolveBaseTypeName(checkType->name);
            if(const ClassDecl* fieldCls = m_symbols.findClass(baseFieldType)){
                b8 fieldHasUserCtor = false;
                for(const MethodDecl* method : fieldCls->methods){
                    if(!method || !method->isConstructor)
                        continue;
                    fieldHasUserCtor = true;
                    if(field->hasCtorInit){
                        const usize argCount = field->ctorArgs.size();
                        if(argCount >= method->minArgCount && argCount <= method->params.size())
                            recordMethodDep(method, clsDefaultNode, graph);
                    }
                    else if(field->defaultExpr){
                        recordMethodDep(method, clsDefaultNode, graph);
                    }
                    else if(method->minArgCount == 0u){
                        recordMethodDep(method, clsDefaultNode, graph);
                    }
                }
                if(!fieldHasUserCtor && !fieldCls->isExtern)
                    graph.addDep(graph.findClassDefaultCtorNode(fieldCls), clsDefaultNode);
            }
        }
    }

    for(ClassDecl* cls : nonExternClasses){
        const b8 skipImportedDefaultLambdas = cls->isImported && cls->templateParams.empty();
        if(!skipImportedDefaultLambdas)
            recordFieldDefaultsPass(*cls, graph);
        for(MethodDecl* m : cls->methods){
            if(!m || m->isExtern || !m->hasBody)
                continue;
            const u32 mNode = graph.findMethodNode(m);
            if(skipImportedDefaultLambdas && (graph.unwinds[mNode] || !graph.canUnwind[mNode]))
                continue;
            recordMethodPass(cls, *m, mNode, graph);
        }
    }
    for(MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isExtern || !fn->hasBody)
            continue;
        if(__hidden_adhd_exception_spec_analyzer::IsEligibleGenericNoexceptFreeFunction(*fn))
            continue;
        const u32 fnNode = graph.findMethodNode(fn);
        if(fn->isImported && fn->templateParams.empty() && (graph.unwinds[fnNode] || !graph.canUnwind[fnNode]))
            continue;
        recordMethodPass(nullptr, *fn, fnNode, graph);
    }

    graph.propagate();

    {
        MVector<MethodDecl*> eligibleGenerics(m_arena);
        HashMap<const MethodDecl*, usize, MetaArena> eligibleIdxByPtr(m_arena);
        for(MethodDecl* fn : unit.freeFunctions){
            if(fn && __hidden_adhd_exception_spec_analyzer::IsEligibleGenericNoexceptFreeFunction(*fn)){
                eligibleIdxByPtr.emplace(fn, eligibleGenerics.size());
                eligibleGenerics.push_back(fn);
            }
        }

        if(!eligibleGenerics.empty()){
            MVector<MVector<usize>> genericDeps(m_arena);
            genericDeps.reserve(eligibleGenerics.size());
            for(usize i = 0u; i < eligibleGenerics.size(); ++i)
                genericDeps.emplace_back(m_arena);

            const auto collectGenericCallEdgesExpr = [&](const auto& selfExpr, const Expr* expr, MVector<usize>& outEdges) -> void{
                if(!expr)
                    return;
                selfExpr(selfExpr, expr->lhs, outEdges);
                selfExpr(selfExpr, expr->rhs, outEdges);
                for(const Expr* arg : expr->arguments)
                    selfExpr(selfExpr, arg, outEdges);
                if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier){
                    const MStringView callee = expr->lhs->text;
                    const usize argCount = expr->arguments.size();
                    if(const MethodDecl* found = m_symbols.findFreeFunction(callee, &argCount)){
                        if(const auto it = eligibleIdxByPtr.find(found); it != eligibleIdxByPtr.end())
                            outEdges.push_back(it->second);
                    }
                    else if(m_symbols.hasMultipleFreeFunctions(callee)){
                        for(usize candIdx = 0u; candIdx < eligibleGenerics.size(); ++candIdx){
                            if(eligibleGenerics[candIdx]->name == callee && eligibleGenerics[candIdx]->acceptsArgCount(argCount))
                                outEdges.push_back(candIdx);
                        }
                    }
                }
            };
            const auto collectGenericCallEdgesStmts = [&](const auto& selfStmts, Span<Stmt* const> stmts, MVector<usize>& outEdges) -> void{
                for(const Stmt* s : stmts){
                    if(!s)
                        continue;
                    if(s->initStmt){
                        Stmt* initPtr = s->initStmt;
                        selfStmts(selfStmts, Span<Stmt* const>(&initPtr, 1u), outEdges);
                    }
                    collectGenericCallEdgesExpr(collectGenericCallEdgesExpr, s->condition, outEdges);
                    collectGenericCallEdgesExpr(collectGenericCallEdgesExpr, s->stepExpr, outEdges);
                    collectGenericCallEdgesExpr(collectGenericCallEdgesExpr, s->expr, outEdges);
                    for(const Expr* a : s->arguments)
                        collectGenericCallEdgesExpr(collectGenericCallEdgesExpr, a, outEdges);
                    selfStmts(selfStmts, s->statements, outEdges);
                    selfStmts(selfStmts, s->elseStatements, outEdges);
                    for(const SwitchCase& sc : s->switchCases){
                        collectGenericCallEdgesExpr(collectGenericCallEdgesExpr, sc.matchExpr, outEdges);
                        selfStmts(selfStmts, sc.statements, outEdges);
                    }
                }
            };

            for(usize i = 0u; i < eligibleGenerics.size(); ++i)
                collectGenericCallEdgesStmts(collectGenericCallEdgesStmts, eligibleGenerics[i]->body, genericDeps[i]);

            MVector<u8> visitState(m_arena);
            visitState.assign(eligibleGenerics.size(), 0u);
            MVector<u8> inCycle(m_arena);
            inCycle.assign(eligibleGenerics.size(), 0u);
            MVector<usize> topoOrder(m_arena);
            topoOrder.reserve(eligibleGenerics.size());

            const auto dfsTopo = [&](const auto& selfDfs, const usize idx) -> void{
                visitState[idx] = 1u;
                for(const usize dep : genericDeps[idx]){
                    if(visitState[dep] == 0u){
                        selfDfs(selfDfs, dep);
                        if(inCycle[dep])
                            inCycle[idx] = 1u;
                    }
                    else if(visitState[dep] == 1u || inCycle[dep]){
                        inCycle[idx] = 1u;
                    }
                }
                visitState[idx] = 2u;
                topoOrder.push_back(idx);
            };
            for(usize i = 0u; i < eligibleGenerics.size(); ++i){
                if(visitState[i] == 0u)
                    dfsTopo(dfsTopo, i);
            }

            const CppTypeEmitter typeEmitter(m_symbols);
            const SourceEmitter exprEmitter(m_arena, m_symbols);

            for(const usize fnIdx : topoOrder){
                MethodDecl& fn = *eligibleGenerics[fnIdx];
                if(inCycle[fnIdx]){
                    fn.allowsCppUnwind = true;
                    fn.synthesizedNoexceptClauses.clear();
                    continue;
                }

                MVector<ScopedVarInfo> gScope(m_arena);
                gScope.reserve(fn.params.size() + 8u);
                for(const ParamDecl& p : fn.params){
                    ScopedVarInfo info;
                    info.name = p.name;
                    info.type = p.type;
                    info.mode = p.mode;
                    info.isConst = (p.mode == ParamPassingMode::In);
                    info.isParam = true;
                    info.retainsBorrow = p.retainsBorrow;
                    gScope.push_back(info);
                }

                MStringMap<MString> localSubs(m_arena);
                HashSet<MStringView, MetaArena, MStringViewHash> unsubstitutableLocals(m_arena);
                HashSet<MStringView, MetaArena, MStringViewHash> seenClauses(m_arena);
                MVector<MString> pendingClauses(m_arena);

                const auto addClause = [&](MString&& clause){
                    if(clause.empty())
                        return;
                    const MStringView view(clause.data(), clause.size());
                    if(seenClauses.find(view) != seenClauses.end())
                        return;
                    pendingClauses.push_back(Move(clause));
                    const MString& stored = pendingClauses.back();
                    seenClauses.insert(MStringView(stored.data(), stored.size()));
                };

                for(const ParamDecl& p : fn.params){
                    if(p.copiesArgument && p.type && __hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(p.type, fn, m_symbols)){
                        MString clause("::IsNothrowDestructible_V<", m_arena);
                        typeEmitter.emitTypeCpp(clause, *p.type);
                        clause.push_back('>');
                        addClause(Move(clause));
                    }
                }

                const auto classifyExpr = [&](const auto& selfCls, const Expr& expr, b8& outDependent, b8& outAbort) -> void{
                    if(outAbort)
                        return;
                    if(expr.injectScratchArena || expr.injectClassArena || expr.kind == ExprKind::Lambda){
                        outAbort = true;
                        return;
                    }
                    if(expr.kind == ExprKind::Identifier){
                        if(unsubstitutableLocals.find(expr.text) != unsubstitutableLocals.end()){
                            outAbort = true;
                            return;
                        }
                        if(const ScopedVarInfo* localVar = TypeChecker::FindScopedVar(gScope, expr.text)){
                            if(localVar->type && __hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(localVar->type, fn, m_symbols))
                                outDependent = true;
                        }
                        else if(const TemplateParamDecl* tp = TypeChecker::FindTemplateParam(nullptr, &fn, expr.text); tp && !tp->constValueType){
                            outDependent = true;
                        }
                    }
                    if((expr.kind == ExprKind::Cast || expr.kind == ExprKind::BitCast || expr.kind == ExprKind::LayoutQuery)
                        && expr.targetType && __hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(expr.targetType, fn, m_symbols)){
                        outDependent = true;
                        if(expr.lhs && m_symbols.resolveRefMode(expr.targetType) == ParamPassingMode::None && m_layoutAnalyzer.requiresMotherArena(*expr.targetType)){
                            outAbort = true;
                            return;
                        }
                    }
                    if(expr.kind == ExprKind::Cast && expr.targetType && m_symbols.resolveRefMode(expr.targetType) == ParamPassingMode::None && expr.lhs){
                        const TypeRef* targetUnwrapped = m_symbols.unwrapTypeAlias(expr.targetType);
                        if(exprCopiesArenaValue(*expr.lhs, targetUnwrapped, gScope)){
                            outAbort = true;
                            return;
                        }
                    }

                    b8 lhsDep = false;
                    b8 rhsDep = false;
                    if(expr.kind == ExprKind::Call && expr.lhs){
                        if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
                            selfCls(selfCls, *expr.lhs->lhs, lhsDep, outAbort);
                            if(outAbort)
                                return;
                        }
                        else if(expr.lhs->kind != ExprKind::Identifier && expr.lhs->kind != ExprKind::ThisMember && expr.lhs->kind != ExprKind::ScopeAccess){
                            selfCls(selfCls, *expr.lhs, lhsDep, outAbort);
                            if(outAbort)
                                return;
                        }
                        b8 anyArgDep = false;
                        for(const Expr* arg : expr.arguments){
                            if(arg){
                                b8 argDep = false;
                                selfCls(selfCls, *arg, argDep, outAbort);
                                if(outAbort)
                                    return;
                                anyArgDep |= argDep;
                            }
                        }
                        if(lhsDep || anyArgDep)
                            outDependent = true;
                        for(const TypeArg& ta : expr.callTemplateArgs){
                            if(ta.type && __hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(ta.type, fn, m_symbols))
                                outDependent = true;
                        }

                        if(expr.lhs->kind == ExprKind::Identifier){
                            const MStringView callee = expr.lhs->text;
                            DiagnosticKind::Enum diagKind = DiagnosticKind::Assert;
                            if(KeywordSemantics::TryParseDiagnosticKind(callee, diagKind)){
                                if(diagKind != DiagnosticKind::Assert)
                                    outAbort = true;
                                return;
                            }
                            if(TypeChecker::FindScopedVar(gScope, callee) || TypeChecker::FindTemplateParam(nullptr, &fn, callee)){
                                outDependent = true;
                                return;
                            }
                            const usize argCount = expr.arguments.size();
                            MVector<MStringView> argTypes(m_arena);
                            MVector<u8> argIsMut(m_arena);
                            if(argCount > 0u && m_symbols.hasMultipleFreeFunctions(callee))
                                m_checker.buildCallArgHints(nullptr, &fn, expr.arguments, gScope, argTypes, argIsMut);
                            if(const MethodDecl* targetFn = m_symbols.findFreeFunction(callee, &argCount, argTypes, argIsMut)){
                                if(targetFn->isExtern){
                                    b8 isAutoExtern = !targetFn->templateParams.empty();
                                    if(!isAutoExtern){
                                        for(const ParamDecl& tp : targetFn->params){
                                            if(tp.type && tp.type->isAuto){
                                                isAutoExtern = true;
                                                break;
                                            }
                                        }
                                    }
                                    if(targetFn->isResolvedExtern && isAutoExtern && (anyArgDep || outDependent)){
                                        outDependent = true;
                                        return;
                                    }
                                    if(targetFn->allowsCppUnwind){
                                        outAbort = true;
                                        return;
                                    }
                                    if(anyArgDep || outDependent)
                                        outDependent = true;
                                    return;
                                }
                                if(!targetFn->templateParams.empty()){
                                    if(targetFn->allowsCppUnwind){
                                        outAbort = true;
                                        return;
                                    }
                                    if(!targetFn->synthesizedNoexceptClauses.empty() || anyArgDep || outDependent){
                                        outDependent = true;
                                        return;
                                    }
                                    return;
                                }
                                if(targetFn->allowsCppUnwind)
                                    outAbort = true;
                                return;
                            }
                            if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(callee)){
                                if(fnInfo->isResolvedExtern && (anyArgDep || outDependent)){
                                    b8 isGenericBuiltin = fnInfo->requiresExplicitTypeArg || fnInfo->explicitTypeParamMask != 0u;
                                    if(!isGenericBuiltin){
                                        for(usize ai = 0u; ai < fnInfo->arity && ai < fnInfo->argRules.size(); ++ai){
                                            if(fnInfo->argRules[ai] == BuiltinFunctionArgRule::Any || fnInfo->argRules[ai] == BuiltinFunctionArgRule::MutAny){
                                                isGenericBuiltin = true;
                                                break;
                                            }
                                        }
                                    }
                                    if(isGenericBuiltin){
                                        outDependent = true;
                                        return;
                                    }
                                }
                                if(fnInfo->allowsCppUnwind){
                                    outAbort = true;
                                    return;
                                }
                                if(anyArgDep || outDependent)
                                    outDependent = true;
                                return;
                            }
                            const MStringView baseCallee = m_symbols.resolveBaseTypeName(callee);
                            if(lhsDep || anyArgDep){
                                outDependent = true;
                                return;
                            }
                            if(const ClassDecl* ctorCls = m_symbols.findClass(baseCallee)){
                                UnwindGraph tempGraph(m_arena);
                                const u32 probeNode = tempGraph.allocNode(false, true);
                                recordClassCallCtorDep(*ctorCls, expr.arguments, nullptr, &fn, gScope, probeNode, tempGraph);
                                if(tempGraph.unwinds[probeNode])
                                    outAbort = true;
                                else if(const MethodDecl* ctor = m_symbols.findClassConstructor(*ctorCls, argCount, true, argTypes, argIsMut); ctor && ctor->allowsCppUnwind)
                                    outAbort = true;
                                return;
                            }
                            if(!__hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(baseCallee, m_symbols))
                                outAbort = true;
                            return;
                        }
                        if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
                            if(lhsDep){
                                outDependent = true;
                                return;
                            }
                            const TypeRef* recvTypeRef = nullptr;
                            const MStringView recvBase = m_checker.inferExprBaseType(nullptr, &fn, *expr.lhs->lhs, gScope, &recvTypeRef);
                            const MStringView mName = expr.lhs->text;
                            const b8 recvIsConst = m_checker.isReceiverConst(nullptr, fn, *expr.lhs->lhs, gScope);
                            if(recvTypeRef && __hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(recvTypeRef, fn, m_symbols)){
                                outDependent = true;
                                return;
                            }
                            const usize argCount = expr.arguments.size();
                            if(const ClassDecl* cls = m_symbols.findClass(recvBase)){
                                MVector<MStringView> argTypes(m_arena);
                                MVector<u8> argIsMut(m_arena);
                                if(argCount > 0u && m_symbols.hasMultipleClassMethods(*cls, mName, false))
                                    m_checker.buildCallArgHints(nullptr, &fn, expr.arguments, gScope, argTypes, argIsMut);
                                if(const MethodDecl* m = m_symbols.findClassMethod(*cls, mName, &argCount, recvIsConst, true, argTypes, argIsMut)){
                                    if(m->allowsCppUnwind)
                                        outAbort = true;
                                    return;
                                }
                                outAbort = true;
                                return;
                            }
                            if(!m_symbols.hasTypeSymbol(recvBase)){
                                if(const BuiltinReceiverSignatureInfo* sig = FindBuiltinReceiverSignature(recvBase, mName)){
                                    if(sig->allowsCppUnwind)
                                        outAbort = true;
                                    return;
                                }
                                if(const BuiltinReceiverMethodInfo* rm = FindBuiltinReceiverMethod(recvBase, mName)){
                                    if(rm->allowsCppUnwind)
                                        outAbort = true;
                                    return;
                                }
                                if(const BuiltinMemberMethodInfo* mm = FindBuiltinMemberMethod(mName)){
                                    if(mm->allowsCppUnwind)
                                        outAbort = true;
                                    return;
                                }
                            }
                            outAbort = true;
                            return;
                        }
                        if(anyArgDep || lhsDep){
                            outDependent = true;
                            return;
                        }
                        outAbort = true;
                        return;
                    }

                    if(expr.lhs){
                        selfCls(selfCls, *expr.lhs, lhsDep, outAbort);
                        if(outAbort)
                            return;
                        outDependent |= lhsDep;
                    }
                    if(expr.rhs){
                        selfCls(selfCls, *expr.rhs, rhsDep, outAbort);
                        if(outAbort)
                            return;
                        outDependent |= rhsDep;
                    }
                    for(const Expr* arg : expr.arguments){
                        if(arg){
                            b8 argDep = false;
                            selfCls(selfCls, *arg, argDep, outAbort);
                            if(outAbort)
                                return;
                            outDependent |= argDep;
                        }
                    }

                    if(!outDependent
                        && expr.kind == ExprKind::Binary
                        && OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op)
                        && expr.lhs
                    ){
                        const TypeRef* lhsTypeRef = nullptr;
                        const MStringView lhsBase = m_checker.inferExprBaseType(nullptr, &fn, *expr.lhs, gScope, &lhsTypeRef);
                        if(__hidden_adhd_exception_spec_analyzer::DoesBuiltinTypeRequireArenaOnNonEmptyInit(lhsBase, lhsTypeRef, m_symbols, m_layoutAnalyzer)){
                            outAbort = true;
                            return;
                        }
                        if(m_symbols.hasTypeSymbol(lhsBase)){
                            const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
                            const b8 recvIsConst = m_checker.isReceiverConst(nullptr, fn, *expr.lhs, gScope);
                            if(const MethodDecl* opMethod = m_checker.resolveCustomOperator(nullptr, &fn, lhsTypeRef, lhsBase, opSym, 1u, recvIsConst); opMethod && opMethod->allowsCppUnwind)
                                outAbort = true;
                        }
                    }
                };

                b8 abortSynthesis = false;
                const auto emitExprWithNoexceptSubs = [&](MString& clause, const Expr& expr){
                    HashMap<const Expr*, MString, MetaArena> subexprSubs(m_arena);
                    const auto collectSubexprSubstitutions = [&](const auto& selfSub, const Expr& cur) -> void{
                        if(cur.kind == ExprKind::Call || cur.kind == ExprKind::Index){
                            b8 curDep = false;
                            b8 curAbort = false;
                            classifyExpr(classifyExpr, cur, curDep, curAbort);
                            if(!curDep && !curAbort && cur.resolvedSimdType.empty()){
                                const TypeRef* curTypeRef = m_checker.inferExprTypeRef(nullptr, &fn, cur, gScope);
                                const TypeRef* unwrapped = curTypeRef ? m_symbols.unwrapTypeAlias(curTypeRef) : nullptr;
                                if(unwrapped && !unwrapped->isAuto && !unwrapped->isFuncType
                                    && !IsVoidTypeRef(unwrapped)
                                    && !__hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(unwrapped, fn, m_symbols)
                                ){
                                    MString sub("::DeclVal<", m_arena);
                                    if(m_symbols.resolveRefMode(unwrapped) != ParamPassingMode::None){
                                        typeEmitter.emitTypeCpp(sub, *unwrapped);
                                    }
                                    else if(m_checker.isPotentiallyMutableLvalueExpr(nullptr, fn, cur, gScope)){
                                        typeEmitter.emitTypeCpp(sub, *unwrapped, true);
                                        sub.push_back('&');
                                    }
                                    else{
                                        b8 emitConstRef = false;
                                        if(cur.kind == ExprKind::Index && cur.lhs){
                                            const MStringView lhsBase = m_checker.inferExprBaseType(nullptr, &fn, *cur.lhs, gScope);
                                            const ClassDecl* lhsCls = m_symbols.findClass(lhsBase);
                                            const BuiltinReceiverMethodInfo* brm = (!m_symbols.hasTypeSymbol(lhsBase))
                                                ? FindBuiltinReceiverMethod(lhsBase, OperatorSemantics::s_SubscriptSymbol)
                                                : nullptr;
                                            emitConstRef = (!lhsCls || lhsCls->isExtern)
                                                && !SymbolTable::IsSimdRegisterVectorType(lhsBase)
                                                && !SymbolTable::IsSimdMatrixType(lhsBase)
                                                && !IsStringLikeType(lhsBase)
                                                && (!brm || brm->returnsReference);
                                        }
                                        else if(cur.kind == ExprKind::Call && cur.lhs && cur.lhs->kind == ExprKind::MemberAccess && cur.lhs->lhs
                                            && FindSpecialMethodSemantics(cur.lhs->text) == SpecialMethodKind::UnwrapValue
                                            && m_checker.isReceiverConst(nullptr, fn, *cur.lhs->lhs, gScope)
                                        ){
                                            emitConstRef = true;
                                        }
                                        if(emitConstRef)
                                            sub.append("const ");
                                        typeEmitter.emitTypeCpp(sub, *unwrapped, true);
                                        if(emitConstRef)
                                            sub.push_back('&');
                                    }
                                    sub.append(">()");
                                    subexprSubs.emplace(&cur, Move(sub));
                                    return;
                                }
                            }
                        }
                        if(cur.lhs)
                            selfSub(selfSub, *cur.lhs);
                        if(cur.rhs)
                            selfSub(selfSub, *cur.rhs);
                        for(const Expr* arg : cur.arguments){
                            if(arg)
                                selfSub(selfSub, *arg);
                        }
                    };
                    collectSubexprSubstitutions(collectSubexprSubstitutions, expr);
                    exprEmitter.setNoexceptLocalSubstitutions(&localSubs);
                    exprEmitter.setNoexceptSubexprSubstitutions(subexprSubs.empty() ? nullptr : &subexprSubs);
                    exprEmitter.emitExpr(clause, expr);
                    exprEmitter.setNoexceptSubexprSubstitutions(nullptr);
                    exprEmitter.setNoexceptLocalSubstitutions(nullptr);
                };
                const auto emitExprNoexceptClause = [&](const Expr& expr, const TypeRef* conversionTarget, const b8 staticCastBool = false){
                    MString clause("noexcept(", m_arena);
                    if(staticCastBool){
                        clause.append("static_cast<b8>(");
                    }
                    else if(conversionTarget){
                        clause.append("::DeclVal<void(*)(");
                        typeEmitter.emitTypeCpp(clause, *conversionTarget);
                        clause.append(")noexcept>()(");
                    }
                    emitExprWithNoexceptSubs(clause, expr);
                    if(staticCastBool || conversionTarget)
                        clause.push_back(')');
                    clause.push_back(')');
                    if(MStringView(clause.data(), clause.size()).find("[](") != MStringView::npos){
                        abortSynthesis = true;
                        return;
                    }
                    addClause(Move(clause));
                };
                const auto classifyAndEmitNoexcept = [&](const Expr* expr){
                    if(!expr || abortSynthesis)
                        return;
                    b8 dep = false;
                    classifyExpr(classifyExpr, *expr, dep, abortSynthesis);
                    if(!abortSynthesis && dep)
                        emitExprNoexceptClause(*expr, nullptr);
                };
                const auto registerLocalSub = [&](
                    const MStringView name,
                    const TypeRef* type,
                    const b8 isConst,
                    const b8 canSubstitute,
                    MVector<MStringView>& curLocalNames,
                    MVector<MStringView>& curUnsubstNames
                ){
                    if(canSubstitute && type && !type->isAuto){
                        MString sub("::DeclVal<", m_arena);
                        if(isConst)
                            sub.append("const ");
                        typeEmitter.emitTypeCpp(sub, *type);
                        sub.append("&>()");
                        if(localSubs.find(name) == localSubs.end()){
                            localSubs.emplace(MString(name.data(), name.size(), m_arena), Move(sub));
                            curLocalNames.push_back(name);
                        }
                    }
                    else if(unsubstitutableLocals.find(name) == unsubstitutableLocals.end()){
                        unsubstitutableLocals.insert(name);
                        curUnsubstNames.push_back(name);
                    }
                };
                const auto popLocalSubs = [&](
                    const MVector<MStringView>& localNames,
                    const MVector<MStringView>& unsubstNames,
                    const usize savedScopeSize
                ){
                    for(const MStringView name : localNames)
                        localSubs.erase(name);
                    for(const MStringView name : unsubstNames)
                        unsubstitutableLocals.erase(name);
                    while(gScope.size() > savedScopeSize)
                        gScope.pop_back();
                };

                const auto walkStmts = [&](const auto& selfWalk, Span<Stmt* const> statements) -> void{
                    const usize savedScopeSize = gScope.size();
                    MVector<MStringView> addedLocalNames(m_arena);
                    MVector<MStringView> addedUnsubstNames(m_arena);

                    const auto walkOneStmt = [&](const auto& selfOne, const Stmt* stmt, MVector<MStringView>& curLocalNames, MVector<MStringView>& curUnsubstNames) -> void{
                        if(!stmt || abortSynthesis)
                            return;
                        switch(stmt->kind){
                        case StmtKind::Block:
                            selfWalk(selfWalk, stmt->statements);
                            break;
                        case StmtKind::VarDecl:{
                            b8 initDep = false;
                            if(stmt->expr){
                                classifyExpr(classifyExpr, *stmt->expr, initDep, abortSynthesis);
                                if(abortSynthesis)
                                    break;
                            }
                            b8 argsDep = false;
                            for(const Expr* arg : stmt->arguments){
                                if(arg){
                                    b8 ad = false;
                                    classifyExpr(classifyExpr, *arg, ad, abortSynthesis);
                                    if(abortSynthesis)
                                        break;
                                    argsDep |= ad;
                                }
                            }
                            if(abortSynthesis)
                                break;

                            const ParamPassingMode::Enum refMode = stmt->varType ? m_symbols.resolveRefMode(stmt->varType) : ParamPassingMode::None;
                            const TypeRef* resolvedVarType = (stmt->varType && stmt->varType->isAuto && stmt->expr)
                                ? m_checker.inferExprTypeRef(nullptr, &fn, *stmt->expr, gScope)
                                : stmt->varType;
                            const TypeRef* effectiveType = resolvedVarType ? m_symbols.unwrapTypeAlias(resolvedVarType) : nullptr;
                            const b8 varTypeDep = __hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(effectiveType, fn, m_symbols);

                            if(refMode == ParamPassingMode::None && varTypeDep){
                                if(effectiveType){
                                    MString dtorClause("::IsNothrowDestructible_V<", m_arena);
                                    typeEmitter.emitTypeCpp(dtorClause, *effectiveType);
                                    dtorClause.push_back('>');
                                    addClause(Move(dtorClause));
                                    if(!stmt->expr && !stmt->isCtorInit){
                                        MString defClause("::IsNothrowDefaultConstructible_V<", m_arena);
                                        typeEmitter.emitTypeCpp(defClause, *effectiveType);
                                        defClause.push_back('>');
                                        addClause(Move(defClause));
                                    }
                                }
                            }
                            else if(refMode == ParamPassingMode::None){
                                const MStringView baseType = effectiveType
                                    ? m_symbols.resolveBaseTypeName(effectiveType->name)
                                    : (stmt->expr ? m_checker.inferExprBaseType(nullptr, &fn, *stmt->expr, gScope) : MStringView{});
                                if(!baseType.empty()){
                                    if(const ClassDecl* cls = m_symbols.findClass(baseType)){
                                        if(cls->isArenaOwner || (effectiveType && m_layoutAnalyzer.requiresMotherArena(*effectiveType))){
                                            abortSynthesis = true;
                                            break;
                                        }
                                        if(!cls->isExtern){
                                            for(const MethodDecl* fm : cls->methods){
                                                if(fm && fm->isDestructor && fm->allowsCppUnwind){
                                                    abortSynthesis = true;
                                                    break;
                                                }
                                            }
                                            if(abortSynthesis)
                                                break;
                                        }
                                    }
                                    else if(!__hidden_adhd_exception_spec_analyzer::IsProvenNothrowBuiltinConstructibleType(baseType, m_symbols)){
                                        abortSynthesis = true;
                                        break;
                                    }
                                    else if(!stmt->arguments.empty() && __hidden_adhd_exception_spec_analyzer::DoesBuiltinTypeRequireArenaOnNonEmptyInit(baseType, effectiveType, m_symbols, m_layoutAnalyzer)){
                                        abortSynthesis = true;
                                        break;
                                    }
                                    else if(stmt->expr && exprCopiesArenaValue(*stmt->expr, effectiveType, gScope)){
                                        abortSynthesis = true;
                                        break;
                                    }
                                }
                            }

                            if((initDep || varTypeDep) && stmt->expr){
                                const TypeRef* convTarget = (refMode == ParamPassingMode::None && stmt->varType && !stmt->varType->isAuto) ? stmt->varType : nullptr;
                                emitExprNoexceptClause(*stmt->expr, convTarget);
                            }
                            else if(argsDep){
                                for(const Expr* arg : stmt->arguments)
                                    classifyAndEmitNoexcept(arg);
                            }

                            pushVarDeclToScope(nullptr, &fn, *stmt, gScope);
                            const ScopedVarInfo& pushed = gScope.back();
                            registerLocalSub(stmt->name, pushed.type, pushed.isConst, pushed.lambdaExpr == nullptr, curLocalNames, curUnsubstNames);
                            break;
                        }
                        case StmtKind::ExprStmt:
                            classifyAndEmitNoexcept(stmt->expr);
                            break;
                        case StmtKind::Return:
                            if(stmt->expr){
                                b8 dep = false;
                                classifyExpr(classifyExpr, *stmt->expr, dep, abortSynthesis);
                                if(abortSynthesis)
                                    break;
                                const b8 nonVoidRet = fn.returnType
                                    && m_symbols.resolveRefMode(fn.returnType) == ParamPassingMode::None
                                    && !IsVoidTypeRef(m_symbols.unwrapTypeAlias(fn.returnType));
                                const b8 retTypeDep = __hidden_adhd_exception_spec_analyzer::TypeRefUsesTemplateTypeParam(fn.returnType, fn, m_symbols);
                                if(dep || retTypeDep)
                                    emitExprNoexceptClause(*stmt->expr, nonVoidRet ? fn.returnType : nullptr);
                            }
                            break;
                        case StmtKind::If:
                            classifyAndEmitNoexcept(stmt->condition);
                            if(!abortSynthesis)
                                selfWalk(selfWalk, stmt->statements);
                            if(!abortSynthesis)
                                selfWalk(selfWalk, stmt->elseStatements);
                            break;
                        case StmtKind::Switch:
                            classifyAndEmitNoexcept(stmt->expr);
                            for(const SwitchCase& sc : stmt->switchCases){
                                if(abortSynthesis)
                                    break;
                                classifyAndEmitNoexcept(sc.matchExpr);
                                if(!abortSynthesis)
                                    selfWalk(selfWalk, sc.statements);
                            }
                            break;
                        case StmtKind::ForRange:{
                            classifyAndEmitNoexcept(stmt->expr);
                            if(abortSynthesis)
                                break;
                            const usize savedLoopScope = gScope.size();
                            ScopedVarInfo loopVar;
                            loopVar.name = stmt->name;
                            loopVar.mode = stmt->rangeMode;
                            loopVar.isConst = (stmt->rangeMode == ParamPassingMode::In || stmt->isConst);
                            const TypeRef* rangeTypeRef = stmt->expr ? m_checker.inferExprTypeRef(nullptr, &fn, *stmt->expr, gScope) : nullptr;
                            const TypeRef* elemTypeRef = nullptr;
                            if(stmt->varType && !stmt->varType->isAuto){
                                elemTypeRef = m_symbols.unwrapTypeAlias(stmt->varType);
                                loopVar.type = stmt->varType;
                            }
                            else if(rangeTypeRef){
                                const TypeRef* unwrappedRange = m_symbols.unwrapTypeAlias(rangeTypeRef);
                                if(unwrappedRange && !unwrappedRange->templateArgs.empty() && unwrappedRange->templateArgs[0].type){
                                    elemTypeRef = m_symbols.unwrapTypeAlias(unwrappedRange->templateArgs[0].type);
                                    loopVar.type = unwrappedRange->templateArgs[0].type;
                                }
                            }
                            if(stmt->rangeMode == ParamPassingMode::None && elemTypeRef && m_layoutAnalyzer.requiresMotherArena(*elemTypeRef)){
                                abortSynthesis = true;
                                break;
                            }
                            gScope.push_back(loopVar);
                            MVector<MStringView> loopLocalNames(m_arena);
                            MVector<MStringView> loopUnsubstNames(m_arena);
                            registerLocalSub(stmt->name, loopVar.type, loopVar.isConst, true, loopLocalNames, loopUnsubstNames);
                            selfWalk(selfWalk, stmt->statements);
                            popLocalSubs(loopLocalNames, loopUnsubstNames, savedLoopScope);
                            break;
                        }
                        case StmtKind::ForIndex:{
                            const usize savedLoopScope = gScope.size();
                            MVector<MStringView> initLocalNames(m_arena);
                            MVector<MStringView> initUnsubstNames(m_arena);
                            if(stmt->initStmt)
                                selfOne(selfOne, stmt->initStmt, initLocalNames, initUnsubstNames);
                            classifyAndEmitNoexcept(stmt->condition);
                            classifyAndEmitNoexcept(stmt->stepExpr);
                            if(!abortSynthesis)
                                selfWalk(selfWalk, stmt->statements);
                            popLocalSubs(initLocalNames, initUnsubstNames, savedLoopScope);
                            break;
                        }
                        case StmtKind::While:
                        case StmtKind::DoWhile:
                            classifyAndEmitNoexcept(stmt->condition);
                            if(!abortSynthesis)
                                selfWalk(selfWalk, stmt->statements);
                            break;
                        case StmtKind::ParallelForRange:
                        case StmtKind::ParallelForIndex:
                        case StmtKind::ParallelBlock:
                        case StmtKind::ParallelCall:
                        case StmtKind::GpuFor:
                            abortSynthesis = true;
                            break;
                        case StmtKind::Diagnostic:
                            if(stmt->diagnosticKind != DiagnosticKind::Assert){
                                abortSynthesis = true;
                                break;
                            }
                            for(usize ai = 0u; ai < stmt->arguments.size(); ++ai){
                                const Expr* arg = stmt->arguments[ai];
                                if(!arg)
                                    continue;
                                b8 dep = false;
                                classifyExpr(classifyExpr, *arg, dep, abortSynthesis);
                                if(abortSynthesis)
                                    break;
                                if(dep)
                                    emitExprNoexceptClause(*arg, nullptr, stmt->diagnosticKind == DiagnosticKind::Assert && ai == 0u);
                            }
                            break;
                        case StmtKind::Break:
                        case StmtKind::Continue:
                        case StmtKind::Discard:
                            break;
                        }
                    };

                    for(const Stmt* stmt : statements){
                        if(!stmt || abortSynthesis)
                            break;
                        walkOneStmt(walkOneStmt, stmt, addedLocalNames, addedUnsubstNames);
                    }

                    popLocalSubs(addedLocalNames, addedUnsubstNames, savedScopeSize);
                };

                walkStmts(walkStmts, fn.body);
                if(abortSynthesis){
                    fn.allowsCppUnwind = true;
                    fn.synthesizedNoexceptClauses.clear();
                }
                else{
                    fn.allowsCppUnwind = false;
                    fn.synthesizedNoexceptClauses = Move(pendingClauses);
                }
            }
        }
    }

    if(!graph.pendingGenericCalls.empty()){
        for(const UnwindGraph::PendingGenericCallDep& dep : graph.pendingGenericCalls){
            if(!dep.callee)
                continue;
            b8 unwindsCall = dep.callee->allowsCppUnwind;
            if(!unwindsCall && dep.callExpr){
                for(const Expr* arg : dep.callExpr->arguments){
                    if(!arg)
                        continue;
                    if(arg->kind == ExprKind::Lambda){
                        const u32 lNode = graph.ensureLambdaNode(arg);
                        if(arg->lambdaAllowsUnwind || (lNode != UnwindGraph::s_InvalidNode && graph.unwinds[lNode])){
                            unwindsCall = true;
                            break;
                        }
                    }
                    else if(!dep.callee->synthesizedNoexceptClauses.empty() && arg->injectScratchArena){
                        unwindsCall = true;
                        break;
                    }
                }
            }
            if(unwindsCall)
                graph.markUnwinds(dep.callerNode);
        }
        graph.propagate();
    }

    for(ClassDecl* cls : nonExternClasses){
        for(MethodDecl* m : cls->methods){
            if(m && m->isDestructor && !m->forceNothrowContract && __hidden_adhd_exception_spec_analyzer::IsNothrowOverrideContract(*cls, *m, m_symbols, m_arena))
                m->allowsCppUnwind = false;
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

