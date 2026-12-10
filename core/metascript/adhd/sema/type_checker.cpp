// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "asset_type_analyzer.h"
#include "borrow_lifetime_analyzer.h"
#include "callable_declaration_linker.h"
#include "const_eval.h"
#include "constructor_argument_checker.h"
#include "exception_spec_analyzer.h"
#include "gpu_partition_analyzer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_substitution.h"

#include <core/metascript/adhd/ast/ast_clone.h>
#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/contract_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>
#include <core/metascript/adhd/shader_metadata.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_checker{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 TypeRefReferencesAlias(const TypeRef* type, const MStringView targetAliasName, const SymbolTable& symbols, const u32 depth = 0u)noexcept{
    if(!type || depth > 16u)
        return false;
    if(type->isFuncType){
        if(TypeRefReferencesAlias(type->funcReturnType, targetAliasName, symbols, depth + 1u))
            return true;
        for(const FuncParamType& fp : type->funcParams){
            if(TypeRefReferencesAlias(fp.type, targetAliasName, symbols, depth + 1u))
                return true;
        }
        return false;
    }
    if(type->name == targetAliasName)
        return true;
    for(const TypeArg& targ : type->templateArgs){
        if(TypeRefReferencesAlias(targ.type, targetAliasName, symbols, depth + 1u))
            return true;
    }
    if(const TypeAliasDecl* nextAlias = symbols.findTypeAlias(type->name)){
        if(TypeRefReferencesAlias(nextAlias->aliasedType, targetAliasName, symbols, depth + 1u))
            return true;
    }
    return false;
}

[[nodiscard]] b8 ExprUsesOutOfLineConstruct(const Expr* expr)noexcept{
    if(!expr)
        return false;
    if(!expr->resolvedSimdType.empty() || expr->kind == ExprKind::Lambda)
        return true;
    if(expr->kind == ExprKind::Call && expr->lhs && expr->lhs->kind == ExprKind::Identifier){
        DiagnosticKind::Enum diagKind = DiagnosticKind::Assert;
        if(KeywordSemantics::TryParseDiagnosticKind(expr->lhs->text, diagKind))
            return true;
    }
    if(ExprUsesOutOfLineConstruct(expr->lhs) || ExprUsesOutOfLineConstruct(expr->rhs))
        return true;
    for(const Expr* arg : expr->arguments){
        if(ExprUsesOutOfLineConstruct(arg))
            return true;
    }
    return false;
}

[[nodiscard]] b8 StmtListIsAutoInlineable(const Span<const Stmt* const> stmts, u32& inOutCount)noexcept{
    for(const Stmt* s : stmts){
        if(!s)
            continue;
        ++inOutCount;
        if(inOutCount > 16u)
            return false;
        switch(s->kind){
        case StmtKind::Return:
            if(ExprUsesOutOfLineConstruct(s->expr))
                return false;
            break;
        case StmtKind::ExprStmt:
            if(!IsThisMemberSimpleAssignStmt(*s))
                return false;
            if(ExprUsesOutOfLineConstruct(s->expr->lhs) || ExprUsesOutOfLineConstruct(s->expr->rhs))
                return false;
            break;
        case StmtKind::If:
            if(ExprUsesOutOfLineConstruct(s->condition))
                return false;
            if(!StmtListIsAutoInlineable(s->statements, inOutCount) || !StmtListIsAutoInlineable(s->elseStatements, inOutCount))
                return false;
            break;
        case StmtKind::Switch:
            if(ExprUsesOutOfLineConstruct(s->expr))
                return false;
            for(const SwitchCase& sc : s->switchCases){
                if(ExprUsesOutOfLineConstruct(sc.matchExpr))
                    return false;
                if(!StmtListIsAutoInlineable(sc.statements, inOutCount))
                    return false;
            }
            break;
        default:
            return false;
        }
    }
    return true;
}

[[nodiscard]] b8 ShouldAutoInlineCallable(const MethodDecl& fn)noexcept{
    if(!fn.hasBody)
        return false;
    if(fn.hasSynthesizedArenaParams)
        return true;
    if(fn.usesScratchArena || fn.usesTaskScope || fn.isOutOfLine)
        return false;
    if(!fn.templateParams.empty())
        return true;
    u32 stmtCount = 0u;
    return StmtListIsAutoInlineable(fn.body, stmtCount);
}

[[nodiscard]] b8 ComputeCallableInjectsCallerArena(const MethodDecl& fn, const SymbolTable& symbols)noexcept{
    if(fn.isConstructor || fn.isDestructor || fn.returnsFromOwnerArena || !fn.returnType)
        return false;
    if(symbols.resolveRefMode(fn.returnType) != ParamPassingMode::None)
        return false;
    return TypeLayoutAnalyzer(symbols).requiresMotherArena(*fn.returnType);
}

[[nodiscard]] b8 ComputeCallableHasSynthesizedArenaParams(const MethodDecl& fn, const SymbolTable& symbols)noexcept{
    if(fn.isDestructor || fn.isOverride || fn.isReflect || fn.isOperator)
        return false;
    for(const ParamDecl& p : fn.params){
        if(!p.type || p.type->isAuto || p.type->isFuncType)
            continue;
        if(symbols.resolveRefMode(p.type) != ParamPassingMode::None)
            continue;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(p.type);
        if(unwrapped && unwrapped->refMode == ParamPassingMode::None && SymbolTable::IsArenaBackedContainer(unwrapped->name))
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


const ScopedVarInfo* TypeChecker::FindScopedVar(const Span<const ScopedVarInfo> scope, const MStringView name, usize* const outIndex)noexcept{
    for(usize i = scope.size(); i > 0u; --i){
        if(scope[i - 1u].name == name){
            if(outIndex)
                *outIndex = i - 1u;
            return &scope[i - 1u];
        }
    }
    return nullptr;
}

ScopedVarInfo* TypeChecker::FindMutableScopedVar(const Span<ScopedVarInfo> scope, const MStringView name, usize* const outIndex)noexcept{
    for(usize i = scope.size(); i > 0u; --i){
        if(scope[i - 1u].name == name){
            if(outIndex)
                *outIndex = i - 1u;
            return &scope[i - 1u];
        }
    }
    return nullptr;
}

const Expr* TypeChecker::UnwrapMemberOrIndexRoot(const Expr* expr)noexcept{
    while(expr && (expr->kind == ExprKind::MemberAccess || expr->kind == ExprKind::Index))
        expr = expr->lhs;
    return expr;
}

b8 TypeChecker::DoesSynthesizedClassCtorPassArena(const ClassDecl& ctorCls, const MStringView baseClassName, const usize argCount, const MStringView firstArgBaseType)noexcept{
    if(argCount >= 2u)
        return true;
    if(argCount != 1u || firstArgBaseType == baseClassName)
        return false;
    if(!ctorCls.assetTypeName.empty() && (IsLiteralConstObjectType(firstArgBaseType) || IsStringLikeType(firstArgBaseType)))
        return false;
    return true;
}

b8 TypeChecker::HasNonImportedInstantiation(const TranslationUnit& unit, const ClassDecl& owner)noexcept{
    for(const ClassTemplateInstantiation* inst : unit.templateInstantiations){
        if(inst && !inst->isImported && inst->templateDecl == &owner)
            return true;
    }
    return false;
}

b8 TypeChecker::checkClassFieldInitializers(ClassDecl& owner, MVector<ParseError>& errors){
    b8 ok = true;
    MethodDecl fieldCtx(m_arena);
    for(FieldDecl* f : owner.fields){
        if(!f)
            continue;
        if(f->defaultExpr && !checkExpr(&owner, {}, false, fieldCtx, *f->defaultExpr, errors))
            ok = false;
        for(Expr* arg : f->ctorArgs){
            if(arg && !checkExpr(&owner, {}, false, fieldCtx, *arg, errors))
                ok = false;
        }
    }
    return ok;
}

b8 TypeChecker::checkTranslationUnit(TranslationUnit& unit, MVector<ParseError>& errors){
    ScopedAstNodePool astPoolScope(unit.astNodePool);
    b8 ok = true;
    m_activeUnit = &unit;
    m_recordGlobalHeaders = false;
    m_recordedRequiredHeaders.clear();
    m_recordedTypeHeaders.clear();
    m_synthesizedGpuKernels.clear();
    m_activeComputeGroupSharedNames.clear();

    if(!m_symbols.build(unit, errors))
        ok = false;

    if(!CallableDeclarationLinker(m_arena, m_symbols).link(unit, errors))
        ok = false;

    {
        const auto isReflectedRoot = [](const ClassDecl& c)noexcept -> b8{
            return c.isReflect || c.isSerialize || !c.assetTypeName.empty() || !c.componentTypeName.empty();
        };
        const auto markReferencedLocalClassesReflect = [&](auto& self, const TypeRef& ref, b8& changed, const u32 depth) -> void{
            if(depth > 16u)
                return;
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&ref);
            const TypeRef& effective = unwrapped ? *unwrapped : ref;
            const MStringView baseName = m_symbols.resolveBaseTypeName(effective.name);
            ClassDecl* target = m_symbols.findClass(baseName);
            if(target && !target->isImported && !target->isExtern && !target->isSerialize && !target->isGpuPipeline
                && !target->isMaterialStruct() && !target->isMaterialPatch()
                && target->assetTypeName.empty() && target->componentTypeName.empty()
                && target->systemTypeName.empty() && target->subsystemTypeName.empty()
                && target->templateParams.empty() && !target->isReflect){
                target->isReflect = true;
                changed = true;
            }
            for(const TypeArg& ta : effective.templateArgs){
                if(ta.type)
                    self(self, *ta.type, changed, depth + 1u);
            }
        };

        b8 reflectChanged = true;
        while(reflectChanged){
            reflectChanged = false;
            for(ClassDecl* cls : unit.classes){
                if(!cls || cls->isImported || cls->isExtern || !isReflectedRoot(*cls))
                    continue;
                for(const FieldDecl* field : cls->fields){
                    if(!field || field->isStatic || field->isTransient || !field->type)
                        continue;
                    if(field->access != AccessSpecifier::Public && !field->isReflect)
                        continue;
                    markReferencedLocalClassesReflect(markReferencedLocalClassesReflect, *field->type, reflectChanged, 0u);
                }
            }
        }
    }

    for(const EnumDecl* enumDecl : unit.enums){
        if(!enumDecl)
            continue;
        if(enumDecl->isImported || enumDecl->isExtern){
            if(enumDecl->entries.size() > 16u){
                HashSet<MStringView, MetaArena, MStringViewHash> seenEntries(m_arena);
                seenEntries.reserve(enumDecl->entries.size());
                for(const EnumEntry& entry : enumDecl->entries){
                    if(!seenEntries.insert(entry.name).second){
                        reportError(errors, entry.span, enumDecl->isFlag ? "duplicate enumerator name in flag" : "duplicate enumerator name in enum");
                        ok = false;
                    }
                }
            }
            else{
                for(usize i = 0u; i < enumDecl->entries.size(); ++i){
                    const EnumEntry& entry = enumDecl->entries[i];
                    for(usize j = 0u; j < i; ++j){
                        if(enumDecl->entries[j].name == entry.name){
                            reportError(errors, entry.span, enumDecl->isFlag ? "duplicate enumerator name in flag" : "duplicate enumerator name in enum");
                            ok = false;
                            break;
                        }
                    }
                }
            }
            continue;
        }

        u32 autoFlagBitIndex = 0u;
        MethodDecl dummyEnumCtx(m_arena);
        MVector<ScopedVarInfo> enumScope(m_arena);
        TypeRef* enumUnderlyingRef = AllocateAstNode<TypeRef>(m_arena);
        enumUnderlyingRef->name = enumDecl->name;
        const b8 useHashDup = enumDecl->entries.size() > 16u;
        HashSet<MStringView, MetaArena, MStringViewHash> seenEntries(m_arena);
        if(useHashDup)
            seenEntries.reserve(enumDecl->entries.size());

        for(usize i = 0u; i < enumDecl->entries.size(); ++i){
            const EnumEntry& entry = enumDecl->entries[i];
            if(const MStringView sentryErr = KeywordSemantics::FindForbiddenEnumSentryError(entry.name, enumDecl->isFlag); !sentryErr.empty()){
                reportError(errors, entry.span, sentryErr);
                ok = false;
            }
            if(useHashDup){
                if(!seenEntries.insert(entry.name).second){
                    reportError(errors, entry.span, enumDecl->isFlag ? "duplicate enumerator name in flag" : "duplicate enumerator name in enum");
                    ok = false;
                }
            }
            else{
                for(usize j = 0u; j < i; ++j){
                    if(enumDecl->entries[j].name == entry.name){
                        reportError(errors, entry.span, enumDecl->isFlag ? "duplicate enumerator name in flag" : "duplicate enumerator name in enum");
                        ok = false;
                        break;
                    }
                }
            }
            if(enumDecl->isFlag && !entry.valueExpr){
                if(autoFlagBitIndex >= static_cast<u32>(enumDecl->underlyingSize) * 8u){
                    reportError(errors, entry.span, "auto-assigned 'flag' bit position exceeds underlying flag bit width");
                    ok = false;
                }
                ++autoFlagBitIndex;
            }
            if(entry.valueExpr){
                if(!checkExpr(nullptr, enumScope, false, dummyEnumCtx, *entry.valueExpr, errors)){
                    ok = false;
                }
                else{
                    const MStringView valType = inferExprTypeName(nullptr, &dummyEnumCtx, *entry.valueExpr, enumScope);
                    i64 evalConstVal = 0;
                    if(
                        entry.valueExpr->kind == ExprKind::FloatLiteral
                        || entry.valueExpr->kind == ExprKind::DoubleLiteral
                        || entry.valueExpr->kind == ExprKind::HalfLiteral
                        || entry.valueExpr->kind == ExprKind::StringLiteral
                        || BuiltinTypeSemantics::IsFloatScalarType(valType)
                        || SymbolTable::IsStringSwitchType(valType)
                        || !TryEvaluateEnumEntryConstant(*enumDecl, entry.name, m_symbols, 0u, evalConstVal)
                    ){
                        reportError(errors, entry.span, enumDecl->isFlag
                            ? "flag entry value must be an integral constant expression"
                            : "enum entry value must be an integral constant expression");
                        ok = false;
                    }
                }
            }
            ScopedVarInfo entryVar;
            entryVar.name = entry.name;
            entryVar.inferredTypeName = enumDecl->name;
            entryVar.type = enumUnderlyingRef;
            entryVar.isConst = true;
            enumScope.push_back(entryVar);
        }
    }

    for(TypeAliasDecl* aliasDecl : unit.typeAliases){
        m_recordGlobalHeaders = !aliasDecl->isImported && !aliasDecl->isExtern;
        if(!checkTemplateParamBounds(aliasDecl->templateParams, nullptr, nullptr, errors))
            ok = false;
        if(aliasDecl->aliasedType){
            if(__hidden_adhd_type_checker::TypeRefReferencesAlias(aliasDecl->aliasedType, aliasDecl->name, m_symbols)){
                reportError(errors, aliasDecl->span, "cyclic 'type' alias declaration is prohibited");
                ok = false;
            }
            MethodDecl aliasScope(m_arena);
            aliasScope.templateParams = aliasDecl->templateParams;
            if(!checkTypeRef(*aliasDecl->aliasedType, nullptr, &aliasScope, true, errors))
                ok = false;
        }
    }

    {
        const TypeLayoutAnalyzer preLayoutAnalyzer(m_symbols);
        MVector<u8> classHasFieldOrBaseArena(unit.classes.size(), 0u, m_arena);
        for(ClassDecl* cls : unit.classes){
            if(!cls || cls->isExtern || !cls->canBorrowMotherArena())
                continue;
            for(const MethodDecl* method : cls->methods){
                if(method && method->returnsFromOwnerArena){
                    cls->needsClassArena = true;
                    break;
                }
            }
        }
        const usize maxArenaPasses = unit.classes.size() + 1u;
        for(usize pass = 0u; pass < maxArenaPasses; ++pass){
            b8 changed = false;
            for(usize clsIdx = 0u; clsIdx < unit.classes.size(); ++clsIdx){
                ClassDecl* cls = unit.classes[clsIdx];
                if(!cls || cls->isExtern || cls->isSerialize || !cls->subsystemTypeName.empty())
                    continue;
                const b8 fromBase = cls->concreteBase && cls->concreteBase->canBorrowMotherArena() && cls->concreteBase->needsClassArena;
                b8 fromField = false;
                if(!fromBase){
                    for(const FieldDecl* field : cls->fields){
                        if(field && !field->isStatic && field->type && preLayoutAnalyzer.requiresMotherArena(*field->type)){
                            fromField = true;
                            break;
                        }
                    }
                }
                if(fromBase || fromField){
                    if(classHasFieldOrBaseArena[clsIdx] == 0u){
                        classHasFieldOrBaseArena[clsIdx] = 1u;
                        changed = true;
                    }
                    if(!cls->needsClassArena){
                        cls->needsClassArena = true;
                        changed = true;
                    }
                }
            }
            if(!changed)
                break;
        }
        for(usize clsIdx = 0u; clsIdx < unit.classes.size(); ++clsIdx){
            ClassDecl* cls = unit.classes[clsIdx];
            if(!cls || cls->isExtern || cls->isSerialize || !cls->subsystemTypeName.empty())
                continue;
            if(!cls->usesStaticClassArena() && classHasFieldOrBaseArena[clsIdx] == 0u && cls->systemTypeName.empty())
                continue;
            for(MethodDecl* m : cls->methods){
                if(!m || m->isExtern || m->access != AccessSpecifier::Private || m->isConstructor || m->isDestructor
                    || m->isOverride || m->isStatic || m->isOperator || !m->returnType
                    || m_symbols.resolveRefMode(m->returnType) != ParamPassingMode::None
                    || !preLayoutAnalyzer.requiresMotherArena(*m->returnType)){
                    continue;
                }
                if(!m->isImported && m->returnsFromOwnerArena){
                    reportError(errors, m->span, "'[owner_result]' is prohibited on 'private' methods of arena-bearing classes; owner-arena return is decided automatically by the adhd compiler");
                    ok = false;
                }
                m->returnsFromOwnerArena = true;
            }
        }
        for(InterfaceDecl* iface : unit.interfaces){
            if(!iface || iface->isExtern)
                continue;
            for(MethodDecl* m : iface->methods){
                if(m && !m->isExtern)
                    m->injectsCallerArena = __hidden_adhd_type_checker::ComputeCallableInjectsCallerArena(*m, m_symbols);
            }
        }
        for(ClassDecl* cls : unit.classes){
            if(!cls || cls->isExtern)
                continue;
            for(MethodDecl* m : cls->methods){
                if(!m || m->isExtern)
                    continue;
                m->injectsCallerArena = __hidden_adhd_type_checker::ComputeCallableInjectsCallerArena(*m, m_symbols);
                m->hasSynthesizedArenaParams = __hidden_adhd_type_checker::ComputeCallableHasSynthesizedArenaParams(*m, m_symbols);
                if(m->isConstructor && !ConstructorArgumentChecker(*this).markRetainedParameters(*cls, *m, m->body, errors))
                    ok = false;
            }
        }
        for(MethodDecl* fn : unit.freeFunctions){
            if(!fn || fn->isExtern)
                continue;
            fn->injectsCallerArena = __hidden_adhd_type_checker::ComputeCallableInjectsCallerArena(*fn, m_symbols);
            fn->hasSynthesizedArenaParams = __hidden_adhd_type_checker::ComputeCallableHasSynthesizedArenaParams(*fn, m_symbols);
        }
    }

    HashSet<u32, MetaArena> seenVkConstantIds(m_arena);
    const auto isSpecConstLiteralExpr = [](const Expr* expr)noexcept -> b8{
        const Expr* cur = expr;
        if(cur && cur->kind == ExprKind::Unary && !cur->isPostfix && (cur->op == TokenType::Minus || cur->op == TokenType::Plus))
            cur = cur->lhs;
        return cur != nullptr && (cur->kind == ExprKind::BoolLiteral || cur->kind == ExprKind::IntegerLiteral
            || cur->kind == ExprKind::FloatLiteral || cur->kind == ExprKind::DoubleLiteral);
    };

    for(Stmt* gc : unit.globalConstants){
        if(!gc)
            continue;
        MethodDecl dummyGlobalCtx(m_arena);
        MVector<ScopedVarInfo> emptyScope(m_arena);
        if(gc->isExtern){
            m_recordGlobalHeaders = false;
            if(gc->varType && !checkTypeRef(*gc->varType, nullptr, nullptr, errors))
                ok = false;
            continue;
        }
        if(gc->hasVkConstantId && !seenVkConstantIds.insert(gc->vkConstantId).second){
            reportError(errors, gc->span, "duplicate '[vk_constant_id]' constant ID in translation unit");
            ok = false;
        }
        if(gc->isImported){
            if(gc->expr && gc->varType && gc->varType->isAuto)
                deduceGlobalConstantAutoType(*gc, dummyGlobalCtx, emptyScope);
            continue;
        }
        m_recordGlobalHeaders = true;
        if(gc->hasVkConstantId){
            if(!gc->varType || gc->varType->isAuto){
                reportError(errors, gc->span, "'[vk_constant_id]' constant must declare an explicit scalar type ('b8', 'i32', 'u32', or 'f32')");
                ok = false;
            }
            if(gc->isCtorInit || !isSpecConstLiteralExpr(gc->expr)){
                reportError(errors, gc->span, "'[vk_constant_id]' constant requires a scalar literal default value");
                ok = false;
            }
        }
        if(gc->varType){
            if(!checkTypeRef(*gc->varType, nullptr, nullptr, errors))
                ok = false;
            const MStringView baseGcType = m_symbols.resolveBaseTypeName(gc->varType->name);
            if(gc->hasVkConstantId && !gc->varType->isAuto && baseGcType != "b8" && baseGcType != "i32" && baseGcType != "u32" && baseGcType != "f32"){
                reportError(errors, gc->span, "'[vk_constant_id]' only supports scalar types 'b8', 'i32', 'u32', or 'f32'");
                ok = false;
            }
            if(m_symbols.isInterfaceOrAbstractType(baseGcType)){
                reportError(errors, gc->span, "file-level 'const' cannot have an 'interface' type");
                ok = false;
            }
            if(m_symbols.resolveRefMode(gc->varType) != ParamPassingMode::None){
                reportError(errors, gc->span, "file-level 'const' cannot declare an 'in' or 'mut' reference");
                ok = false;
            }
            if((!m_symbols.hasTypeSymbol(baseGcType) && (SymbolTable::IsArenaBackedContainer(baseGcType) || IsAtomicGenericType(baseGcType))) || TypeLayoutAnalyzer(m_symbols).requiresMotherArena(*gc->varType)){
                reportError(errors, gc->span, "file-level 'const' cannot have an arena-backed or 'Atomic' type; use compile-time fixed types");
                ok = false;
            }
        }
        if(gc->expr){
            if(!checkExpr(nullptr, emptyScope, false, dummyGlobalCtx, *gc->expr, errors))
                ok = false;
            if(gc->varType && gc->varType->isAuto)
                deduceGlobalConstantAutoType(*gc, dummyGlobalCtx, emptyScope);
        }
        if(gc->varType && !gc->varType->isAuto && TypeLayoutAnalyzer(m_symbols).containsSimdRegisterType(*gc->varType)){
            reportError(errors, gc->span, "file-level 'const' cannot hold SIMD calculation type ('VectorSingle', 'VectorDouble', 'MatrixSingle', 'MatrixDouble'); use memory-layout types instead");
            ok = false;
        }
        if(!ConstructorArgumentChecker(*this).check(
            nullptr,
            gc->isCtorInit ? gc->varType : nullptr,
            emptyScope,
            gc->span,
            dummyGlobalCtx,
            gc->arguments,
            errors
        )){
            ok = false;
        }
    }

    for(ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(!sg)
            continue;
        if(sg->isImported){
            m_recordGlobalHeaders = false;
            if(sg->type && !checkTypeRef(*sg->type, nullptr, nullptr, errors))
                ok = false;
            continue;
        }
        m_recordGlobalHeaders = true;
        if(!sg->type){
            reportError(errors, sg->span, "shader global declaration requires an explicit type");
            ok = false;
            continue;
        }
        if(!checkTypeRef(*sg->type, nullptr, nullptr, errors))
            ok = false;
        if(m_symbols.resolveRefMode(sg->type) != ParamPassingMode::None){
            reportError(errors, sg->span, "shader global declaration cannot have 'in', 'mut', or 'out' reference semantics");
            ok = false;
        }
        const MStringView baseSgType = m_symbols.resolveBaseTypeName(sg->type->name);
        if(m_symbols.isInterfaceOrAbstractType(baseSgType)){
            reportError(errors, sg->span, "shader global declaration cannot have an 'interface' type");
            ok = false;
        }
        if(sg->kind == ShaderGlobalKind::GroupShared){
            if(SymbolTable::IsShaderOpaqueHandleType(baseSgType)){
                reportError(errors, sg->span, "'groupshared' variable cannot hold an opaque GPU resource or ray-query handle");
                ok = false;
            }
        }
        if(sg->isGloballyCoherent && !SymbolTable::IsShaderWritableResourceType(baseSgType, sg->type)){
            reportError(errors, sg->span, "'[globallycoherent]' requires a writable RW* GPU resource type");
            ok = false;
        }
    }

    for(InterfaceDecl* iface : unit.interfaces){
        m_recordGlobalHeaders = !iface->isImported && !iface->isExtern;
        if(!checkInterfaceDecl(*iface, errors))
            ok = false;
    }

    if(!checkGpuTemplateInstantiations(unit, errors))
        ok = false;

    for(ClassDecl* classDecl : unit.classes){
        m_recordGlobalHeaders = !classDecl->isImported && !classDecl->isExtern;
        if(!checkClassDecl(*classDecl, errors))
            ok = false;
        if(!classDecl->isExtern){
            for(MethodDecl* m : classDecl->methods){
                if(m && !m->isExtern && (!classDecl->isImported || !m->isImported))
                    m->isInline = (!classDecl->assetTypeName.empty() && m->hasBody && !m->isOutOfLine) || __hidden_adhd_type_checker::ShouldAutoInlineCallable(*m);
            }
        }
    }

    if(!validateInterfaceDispatchTables(unit, errors))
        ok = false;

    for(MethodDecl* fn : unit.freeFunctions){
        if(fn->isImported || fn->isExtern)
            continue;
        m_recordGlobalHeaders = true;
        if(!fn->isOperator && !SymbolTable::IsShaderEntrypoint(*fn) && !fn->name.empty() && !IsAsciiUpper(fn->name[0])){
            reportError(errors, fn->span, "global function name must start with an uppercase letter");
            ok = false;
        }
        if(!checkCallableSignature(nullptr, *fn, errors))
            ok = false;
        if(!fn->hasBody){
            reportError(errors, fn->span, "declared function has no implementation body");
            ok = false;
            continue;
        }
        if(!m_parallelValidator.validateMethod(*fn, errors))
            ok = false;
        if(!checkMethodBody(nullptr, *fn, errors))
            ok = false;
        fn->isInline = __hidden_adhd_type_checker::ShouldAutoInlineCallable(*fn);
    }

    for(GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst)
            continue;
        m_recordGlobalHeaders = !inst->isImported;
        if(inst->concreteKernel){
            if(!checkCallableSignature(nullptr, *inst->concreteKernel, errors))
                ok = false;
            if(inst->concreteKernel->hasBody){
                if(!m_parallelValidator.validateMethod(*inst->concreteKernel, errors))
                    ok = false;
                if(!checkMethodBody(nullptr, *inst->concreteKernel, errors))
                    ok = false;
            }
        }
        if(inst->concretePipeline){
            for(MethodDecl* cm : inst->concretePipeline->methods){
                if(!cm)
                    continue;
                if(!checkCallableSignature(inst->concretePipeline, *cm, errors))
                    ok = false;
                if(cm->hasBody){
                    if(!m_parallelValidator.validateMethod(*cm, errors))
                        ok = false;
                    if(!checkMethodBody(inst->concretePipeline, *cm, errors))
                        ok = false;
                }
            }
        }
    }

    for(MethodDecl* gpuKernel : m_synthesizedGpuKernels){
        if(gpuKernel)
            unit.freeFunctions.push_back(gpuKernel);
    }
    m_synthesizedGpuKernels.clear();

    ExceptionSpecAnalyzer(m_arena, *this, m_symbols).analyze(unit);

    m_recordGlobalHeaders = true;
    for(const AssetRegistration& registration : unit.assetRegistrations){
        const ClassDecl* cls = m_symbols.findClass(registration.className);
        const InterfaceDecl* iface = m_symbols.findInterface(registration.className);
        const b8 concrete = cls && !cls->isExtern && cls->templateParams.empty() && (!cls->subsystemTypeName.empty() || !cls->assetTypeName.empty());
        if(!concrete && !(iface && !iface->isExtern && !iface->assetTypeName.empty())){
            reportError(errors, registration.span, "register_asset requires an asset or a subsystem");
            ok = false;
        }
        if(!checkTypeRef(*registration.registrar, nullptr, nullptr, errors)){
            ok = false;
            continue;
        }
        const TypeRef* registrar = m_symbols.unwrapTypeAlias(registration.registrar);
        const b8 familyCodec = registrar && registrar->name == ContractSemantics::s_CodecRegistrationType && registrar->templateArgs.size() == 1u;
        const b8 typedRegistrar = registrar && ((registrar->name == ContractSemantics::s_AssetRegistrationType && registrar->templateArgs.size() == 3u)
            || (registrar->name == ContractSemantics::s_FamilyCookRegistrationType && registrar->templateArgs.size() == 4u));
        const b8 familyMember = typedRegistrar
            && registrar->templateArgs[1].type
            && m_symbols.resolveBaseTypeName(registrar->templateArgs[1].type->name) == registration.className;
        const b8 assetKind = registrar && (registrar->name == ContractSemantics::s_CompositeRootRegistrationType || registrar->name == ContractSemantics::s_NonStandaloneAssetRegistrationType) && registrar->templateArgs.size() == 1u
            && registrar->templateArgs[0].type
            && m_symbols.resolveBaseTypeName(registrar->templateArgs[0].type->name) == registration.className;
        if(!familyCodec && !familyMember && !assetKind){
            reportError(errors, registration.span, "register_asset requires a codec registrar or a typed registrar for the named asset");
            ok = false;
        }
    }
    for(const StaticAssertion& assertion : unit.staticAssertions){
        MethodDecl fileScope(m_arena);
        if(!checkExpr(nullptr, {}, false, fileScope, *assertion.condition, errors))
            ok = false;
    }

    m_recordGlobalHeaders = false;
    if(!finalizeGpuPipelineAmplificationPayloads(unit, errors))
        ok = false;
    GpuPartitionAnalyzer::Analyze(unit, m_symbols, m_arena);

    HashSet<const void*, MetaArena> checkedImported(m_arena);
    {
        b8 checkedAny = true;
        HashSet<const ClassDecl*, MetaArena> dispatchImplClasses(m_arena);
        for(const ResolvedInterfaceDispatchTable& table : unit.interfaceDispatchTables){
            for(const ResolvedInterfaceDispatchEntry& entry : table.entries){
                if(entry.implClass)
                    dispatchImplClasses.insert(entry.implClass);
            }
        }
        while(checkedAny){
            checkedAny = false;
            for(Stmt* gc : unit.globalConstants){
                if(!unit.hasGpuCode || !gc || !gc->isImported || gc->isExtern || !gc->isGpuReachable)
                    continue;
                if(!checkedImported.insert(gc).second)
                    continue;
                checkedAny = true;
                MethodDecl dummyScope(m_arena);
                if(gc->expr && !checkExpr(nullptr, {}, false, dummyScope, *gc->expr, errors))
                    ok = false;
                for(Expr* arg : gc->arguments){
                    if(arg && !checkExpr(nullptr, {}, false, dummyScope, *arg, errors))
                        ok = false;
                }
            }
            for(ClassDecl* owner : unit.classes){
                const b8 isDispatchBound = dispatchImplClasses.find(owner) != dispatchImplClasses.end();
                if(!owner || !owner->isImported || owner->isExtern || (!owner->isGpuReachable && !isDispatchBound))
                    continue;
                if(!owner->templateParams.empty() && HasNonImportedInstantiation(unit, *owner))
                    continue;
                if(checkedImported.insert(owner).second){
                    checkedAny = true;
                    if(!checkClassFieldInitializers(*owner, errors))
                        ok = false;
                }
                for(MethodDecl* method : owner->methods){
                    if(!method || !method->isImported || method->isExtern || !method->hasBody || (!method->isGpuReachable && !isDispatchBound))
                        continue;
                    if(!checkedImported.insert(method).second)
                        continue;
                    checkedAny = true;
                    if(!checkMethodBody(owner, *method, errors))
                        ok = false;
                }
            }
            for(MethodDecl* fn : unit.freeFunctions){
                if(!fn || !fn->isImported || fn->isExtern || !fn->hasBody || !fn->isGpuReachable)
                    continue;
                if(!checkedImported.insert(fn).second)
                    continue;
                checkedAny = true;
                if(!checkMethodBody(nullptr, *fn, errors))
                    ok = false;
            }
            if(checkedAny)
                GpuPartitionAnalyzer::Analyze(unit, m_symbols, m_arena);
        }
    }

    if(!m_layoutOptimizer.optimizeTranslationUnit(unit, errors))
        ok = false;
    if(!finalizeGpuPipelineRayTracingSizes(unit, errors))
        ok = false;

    m_recordGlobalHeaders = true;
    for(ClassDecl* owner : unit.classes){
        if(!owner->isImported || owner->isExtern || owner->templateParams.empty())
            continue;
        if(!HasNonImportedInstantiation(unit, *owner))
            continue;
        if(checkedImported.insert(owner).second){
            if(!checkClassFieldInitializers(*owner, errors))
                ok = false;
        }
        for(MethodDecl* method : owner->methods){
            if(method->hasBody && !method->isExtern && checkedImported.find(method) == checkedImported.end() && !checkMethodBody(owner, *method, errors))
                ok = false;
        }
    }

    m_activeUnit = nullptr;
    return ok;
}

void TypeChecker::recordRequiredHeader(const MStringView header)noexcept{
    if(!m_recordGlobalHeaders || !m_activeUnit || header.empty())
        return;
    if(m_recordedRequiredHeaders.emplace(header, 1u).second)
        m_activeUnit->requiredGlobalHeaders.push_back(header);
}

void TypeChecker::recordBuiltinTypeHeader(const MStringView typeName)noexcept{
    if(!m_recordGlobalHeaders || !m_activeUnit || typeName.empty())
        return;
    if(!m_recordedTypeHeaders.emplace(typeName, 1u).second)
        return;
    if(const TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(typeName))
        recordRequiredHeader(aliasDecl->requiredHeader);
    const MStringView base = m_symbols.resolveBaseTypeName(typeName);
    if(base != typeName){
        if(const TypeAliasDecl* baseAliasDecl = m_symbols.findTypeAlias(base))
            recordRequiredHeader(baseAliasDecl->requiredHeader);
    }
    if(const EnumDecl* enumDecl = m_symbols.findEnum(base))
        recordRequiredHeader(enumDecl->requiredHeader);
    else if(const ClassDecl* cls = m_symbols.findClass(base))
        recordRequiredHeader(cls->requiredHeader);
    else if(const InterfaceDecl* iface = m_symbols.findInterface(base))
        recordRequiredHeader(iface->requiredHeader);
    if(base.empty() || m_symbols.hasTypeSymbol(base) || BuiltinTypeSemantics::IsScalarType(base))
        return;
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(base))
        recordRequiredHeader(objInfo->requiredHeader);
    else if(const BuiltinEnumInfo* enumInfo = FindBuiltinEnum(base))
        recordRequiredHeader(enumInfo->requiredHeader);
    else if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(base))
        recordRequiredHeader(genericInfo->requiredHeader);
}

void TypeChecker::recordBuiltinReturnTypeHeaders(
    const MStringView returnTypeName,
    const MStringView returnTypeArgName,
    const MStringView returnNestedTypeArgName,
    const MStringView returnErrorTypeName
)noexcept{
    recordBuiltinTypeHeader(returnTypeName);
    recordBuiltinTypeHeader(returnTypeArgName);
    recordBuiltinTypeHeader(returnNestedTypeArgName);
    recordBuiltinTypeHeader(returnErrorTypeName);
}

void TypeChecker::markScratchArenaUsed(MethodDecl& method)noexcept{
    method.usesScratchArena = true;
    m_activeParallelBlockUsesScratch = true;
}

b8 TypeChecker::isUnshadowedTypeScopeAccess(const Span<const ScopedVarInfo> scope, const MStringView scopeName)const noexcept{
    return !FindScopedVar(scope, scopeName) && !m_symbols.findGlobalConstant(scopeName);
}

b8 TypeChecker::isOwnedStackLocalVar(const ScopedVarInfo& local)const noexcept{
    return !local.isParam
        && local.mode == ParamPassingMode::None
        && m_symbols.resolveRefMode(local.type) == ParamPassingMode::None
        && !m_symbols.isBorrowViewType(resolveScopedVarBaseType(local));
}

const TypeRef* TypeChecker::wrappedReferenceType(const TypeRef* wrapper)const noexcept{
    const TypeRef* const type = m_symbols.unwrapTypeAlias(wrapper);
    if(!type || !IsOptionalOrExpectedGenericType(type->name) || m_symbols.hasTypeSymbol(type->name) || type->templateArgs.empty())
        return nullptr;
    const TypeRef* const value = type->templateArgs[0].type;
    return m_symbols.resolveRefMode(value) != ParamPassingMode::None ? value : nullptr;
}

b8 TypeChecker::checkWrappedReferenceArgument(const ClassDecl* ownerClass, const MethodDecl& method, const TypeRef& target, Expr& argument, const Span<const ScopedVarInfo> scope, MVector<ParseError>& errors)const{
    const TypeRef* const value = wrappedReferenceType(&target);
    const TypeRef* const source = m_symbols.unwrapTypeAlias(inferExprTypeRef(ownerClass, &method, argument, scope));
    if(!value || (source && source->name == m_symbols.resolveBaseTypeName(target.name) && source->name != m_symbols.resolveBaseTypeName(value->name) && wrappedReferenceType(source)))
        return true;
    if(argument.kind == ExprKind::Call && argument.isBuiltinCall && argument.lhs && argument.lhs->kind == ExprKind::Identifier){
        if(const BuiltinFunctionInfo* fn = FindBuiltinFunction(argument.lhs->text); fn && fn->returnRule == BuiltinFunctionReturnRule::Unexpected)
            return true;
    }
    if(BorrowLifetimeAnalyzer(*this).isTemporaryOwnerExpr(ownerClass, &method, argument, scope, true)){
        reportError(errors, argument.span, "a stored reference requires an lvalue with an enclosing lifetime");
        return false;
    }
    if(m_symbols.resolveRefMode(value) == ParamPassingMode::Mut && !isPotentiallyMutableLvalueExpr(ownerClass, method, argument, scope)){
        reportError(errors, argument.span, "a stored mutable reference requires a mutable lvalue");
        return false;
    }
    PromoteStringByteReadToConstRef(argument);
    argument.wrapInNotNull = true;
    return true;
}

b8 TypeChecker::isTaskLocalIdentifierExpr(const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(expr.kind != ExprKind::Identifier)
        return false;
    const ScopedVarInfo* local = FindScopedVar(scope, expr.text);
    return local && local->declaredParallelDepth == m_parallelDepth;
}

void TypeChecker::markSimdResultWrapperAdaptation(const TypeRef* const targetTypeRef, Expr& argExpr)const noexcept{
    if(!targetTypeRef)
        return;
    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(targetTypeRef);
    if(!unwrapped || unwrapped->templateArgs.empty() || !unwrapped->templateArgs[0].type || m_symbols.hasTypeSymbol(unwrapped->name))
        return;
    if(IsOptionalOrExpectedGenericType(unwrapped->name)){
        const MStringView valBase = m_symbols.resolveBaseTypeName(unwrapped->templateArgs[0].type->name);
        if(SymbolTable::IsSimdRegisterVectorType(valBase) && argExpr.resolvedSimdType == valBase)
            argExpr.wrapInSimdResult = true;
    }
}

void TypeChecker::markFormatArgWrap(
    const ClassDecl* ownerClass,
    const MethodDecl* method,
    Expr& arg,
    const Span<const ScopedVarInfo> scope,
    const b8 requireDiagnosticWrapFlag
)const noexcept{
    const MStringView fmtArgType = inferExprBaseType(ownerClass, method, arg, scope);
    if(m_symbols.hasTypeSymbol(fmtArgType))
        return;
    if(const BuiltinObjectTypeInfo* fmtObj = FindBuiltinObjectType(fmtArgType)){
        if(!requireDiagnosticWrapFlag){
            arg.formatArgWrapKind = fmtObj->formatArgWrapKind;
        }
        else if(const BuiltinFormatArgWrapInfo* wrapInfo = FindFormatArgWrapInfo(fmtObj->formatArgWrapKind); wrapInfo && wrapInfo->wrapInDiagnosticFormat){
            arg.formatArgWrapKind = fmtObj->formatArgWrapKind;
        }
    }
}

void TypeChecker::deduceGlobalConstantAutoType(Stmt& gc, MethodDecl& dummyCtx, const Span<const ScopedVarInfo> emptyScope)const noexcept{
    if(!gc.expr || !gc.varType || !gc.varType->isAuto)
        return;
    if(const TypeRef* inferredRef = inferExprTypeRef(nullptr, &dummyCtx, *gc.expr, emptyScope); inferredRef && !inferredRef->isAuto){
        const SourceSpan savedSpan = gc.varType->span;
        *gc.varType = *inferredRef;
        gc.varType->span = savedSpan;
        gc.varType->isAuto = false;
        return;
    }
    const MStringView inferredName = inferExprTypeName(nullptr, &dummyCtx, *gc.expr, emptyScope);
    if(!inferredName.empty()){
        gc.varType->isAuto = false;
        gc.varType->name = inferredName;
    }
}

b8 TypeChecker::checkBuiltinVectorOrMatrixCtorCall(
    const ClassDecl* ownerClass,
    const MethodDecl& method,
    const MStringView baseCallee,
    const Span<Expr* const> arguments,
    const Span<const ScopedVarInfo> scope,
    const SourceSpan errorSpan,
    MVector<ParseError>& errors,
    const b8 checkSingleValueMaxArity
)const{
    b8 ok = true;
    const b8 isBuiltin = !m_symbols.hasTypeSymbol(baseCallee);
    b8 checkedVectorArity = false;
    if(isBuiltin){
        const auto tryCompositeVectorCtor = [&]()noexcept -> b8{
            u32 targetLanes = 0u;
            if(const BuiltinSimdVectorInfo* vInfo = FindBuiltinSimdVectorType(baseCallee); vInfo && !vInfo->isMixed)
                targetLanes = vInfo->lanes;
            else if(const BuiltinUnalignedVectorInfo* uInfo = FindBuiltinUnalignedVectorType(baseCallee))
                targetLanes = uInfo->lanes;
            if(targetLanes < 2u || arguments.size() < 2u)
                return false;
            u32 totalLanes = 0u;
            for(const Expr* arg : arguments){
                if(!arg)
                    return false;
                const MStringView argType = inferExprTypeName(ownerClass, &method, *arg, scope);
                if(BuiltinTypeSemantics::IsScalarType(argType)){
                    totalLanes += 1u;
                }
                else if(const BuiltinSimdVectorInfo* av = FindBuiltinSimdVectorType(argType); av && !av->isMixed){
                    totalLanes += av->lanes;
                }
                else if(const BuiltinUnalignedVectorInfo* au = FindBuiltinUnalignedVectorType(argType)){
                    totalLanes += au->lanes;
                }
                else{
                    return false;
                }
            }
            return totalLanes == targetLanes;
        };

        if(!IsValidBuiltinVectorOrMatrixCtorArity(baseCallee, arguments.size())){
            if(tryCompositeVectorCtor()){
                checkedVectorArity = true;
            }
            else{
                reportError(errors, errorSpan, "wrong number of arguments to built-in vector/matrix constructor");
                ok = false;
                checkedVectorArity = true;
            }
        }
        else if(arguments.size() == 2u && arguments[0] && !SymbolTable::IsSimdRegisterVectorType(baseCallee)){
            const BuiltinSimdVectorInfo* simdVecInfo = FindBuiltinSimdVectorType(baseCallee);
            const BuiltinUnalignedVectorInfo* unalignedInfo = simdVecInfo ? nullptr : FindBuiltinUnalignedVectorType(baseCallee);
            const b8 requiresSimdRegArg0 = (simdVecInfo && simdVecInfo->lanes == 4u && simdVecInfo->altCtorArity != 2u)
                || (unalignedInfo && unalignedInfo->lanes == 4u && unalignedInfo->altCtorArity != 2u);
            if(requiresSimdRegArg0 && !SymbolTable::IsSimdRegisterVectorType(inferExprTypeName(ownerClass, &method, *arguments[0], scope))){
                if(tryCompositeVectorCtor()){
                    checkedVectorArity = true;
                }
                else{
                    reportError(errors, errorSpan, "wrong number of arguments to built-in vector/matrix constructor");
                    ok = false;
                    checkedVectorArity = true;
                }
            }
        }
        if(const BuiltinSimdVectorInfo* simdVecInfo = FindBuiltinSimdVectorType(baseCallee); simdVecInfo && simdVecInfo->isMixed && arguments.size() == 1u && arguments[0]){
            const MStringView arg0Type = inferExprTypeName(ownerClass, &method, *arguments[0], scope);
            if(arg0Type != baseCallee){
                reportError(errors, errorSpan, "mixed float/integer SIMD vector type does not support single-scalar splat construction; provide all 4 lane arguments");
                ok = false;
            }
        }
    }
    if(
        !checkedVectorArity
        && checkSingleValueMaxArity
        && arguments.size() > 1u
        && (
            m_symbols.isEnumType(baseCallee)
            || (isBuiltin && (BuiltinTypeSemantics::IsScalarType(baseCallee) || IsSingleValueCtorBuiltinType(baseCallee)))
        )
    ){
        reportError(errors, errorSpan, "scalar, enum, or single-value constructor accepts at most 1 argument");
        ok = false;
    }
    return ok;
}

void TypeChecker::buildCallArgHints(const ClassDecl* ownerClass, const MethodDecl* method, const Span<const Expr* const> args, const Span<const ScopedVarInfo> scope, MVector<MStringView>& outArgTypes, MVector<u8>& outArgIsMut)const{
    outArgTypes.clear();
    outArgIsMut.clear();
    outArgTypes.reserve(args.size());
    outArgIsMut.reserve(args.size());
    for(const Expr* arg : args){
        b8 isMut = arg && arg->isMutArg;
        if(!isMut && arg && method){
            if(arg->kind == ExprKind::Identifier){
                if(FindScopedVar(scope, arg->text) != nullptr && !isReceiverConst(ownerClass, *method, *arg, scope))
                    isMut = true;
            }
            else if(arg->kind == ExprKind::ThisMember || arg->kind == ExprKind::MemberAccess || arg->kind == ExprKind::Index){
                if(!isReceiverConst(ownerClass, *method, *arg, scope))
                    isMut = true;
            }
        }
        outArgIsMut.push_back(isMut ? 1u : 0u);
        outArgTypes.push_back(arg ? inferExprTypeName(ownerClass, method, *arg, scope) : MStringView{});
    }
}

MStringView ResolveScopedVarBaseType(const SymbolTable& symbols, const ScopedVarInfo& var)noexcept{
    if(!var.inferredTypeName.empty())
        return var.inferredTypeName;
    if(var.type)
        return symbols.resolveBaseTypeName(var.type->name);
    return {};
}


MStringView TypeChecker::resolveScopedVarBaseType(const ScopedVarInfo& var)const noexcept{
    return ResolveScopedVarBaseType(m_symbols, var);
}

b8 TypeChecker::isThisConstInScope(const MethodDecl& method, const Span<const ScopedVarInfo> scope)const noexcept{
    const ScopedVarInfo* lambdaThis = m_inLambda ? FindScopedVar(scope, KeywordSemantics::s_This) : nullptr;
    return method.isConst || (lambdaThis && lambdaThis->isConst);
}

b8 TypeChecker::validateThisAccess(const ClassDecl* ownerClass, const SourceSpan span, const Span<const ScopedVarInfo> scope, MVector<ParseError>& errors)const{
    if(!ownerClass){
        reportError(errors, span, "'this' cannot be used in a free function");
        return false;
    }
    if(m_inLambda && !FindScopedVar(scope, KeywordSemantics::s_This)){
        reportError(errors, span, "accessing 'this' inside a lambda requires capturing 'in this' or 'mut this'");
        return false;
    }
    return true;
}

b8 TypeChecker::isConstructibleTypeName(const MStringView calleeName, const MStringView baseCallee)const noexcept{
    if(m_symbols.findClass(baseCallee) != nullptr || m_symbols.findTypeAlias(calleeName) != nullptr)
        return true;
    if(m_symbols.hasTypeSymbol(baseCallee))
        return false;
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(baseCallee))
        return !objInfo->isAbstract;
    return SymbolTable::IsSimdType(baseCallee)
        || SymbolTable::IsArenaBackedContainer(baseCallee)
        || m_symbols.isSelfDefaultedType(baseCallee);
}

b8 TypeChecker::isRvalueTemporaryExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(IsAlwaysRvalueExprKind(expr.kind))
        return true;
    const TypeRef* retType = inferExprTypeRef(ownerClass, method, expr, scope);
    return m_symbols.resolveRefMode(retType) == ParamPassingMode::None && BorrowLifetimeAnalyzer(*this).isTemporaryOwnerExpr(ownerClass, method, expr, scope);
}

const MethodDecl* TypeChecker::resolveCustomOperator(
    const ClassDecl* ownerClass,
    const MethodDecl* method,
    const TypeRef* lhsTypeRef,
    const MStringView lhsBaseType,
    const MStringView opSym,
    const usize arity,
    const b8 recvIsConst,
    const ClassDecl** outDeclaringClass
)const noexcept{
    if(outDeclaringClass)
        *outDeclaringClass = nullptr;
    if(opSym.empty())
        return nullptr;
    if(const ClassDecl* cls = m_symbols.findClass(lhsBaseType)){
        if(outDeclaringClass)
            *outDeclaringClass = cls;
        return m_symbols.findClassOperator(*cls, opSym, &arity, recvIsConst, !m_symbols.canAccessPrivateMembers(*cls, ownerClass));
    }
    if(lhsTypeRef && m_symbols.findInterface(lhsBaseType))
        return m_symbols.findInterfaceMethod(*lhsTypeRef, opSym, &arity);
    if(const TemplateParamDecl* tp = FindTemplateParam(ownerClass, method, lhsBaseType)){
        for(const TypeRef* boundRef : tp->interfaceBounds){
            if(!boundRef)
                continue;
            if(const MethodDecl* boundOp = m_symbols.findInterfaceMethod(*boundRef, opSym, &arity))
                return boundOp;
        }
    }
    return nullptr;
}

MStringView TypeChecker::resolveScopeAccessEnumTypeName(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope, const ClassDecl** outAccessedClass, const FieldDecl** outAccessedField)const noexcept{
    if(outAccessedClass)
        *outAccessedClass = nullptr;
    if(outAccessedField)
        *outAccessedField = nullptr;
    if(expr.scopeChain.empty())
        return {};

    const MStringView rootName = expr.scopeChain[0];
    if(KeywordSemantics::IsThisKeyword(expr.text)){
        if(ownerClass){
            if(const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, rootName); field && field->type){
                const MStringView fieldTypeName = m_symbols.resolveBaseTypeName(field->type->name);
                if(m_symbols.isEnumType(fieldTypeName))
                    return fieldTypeName;
            }
        }
        return {};
    }
    if(expr.lhs){
        const TypeRef* lhsTypeRef = nullptr;
        const MStringView lhsBase = inferExprBaseType(ownerClass, method, *expr.lhs, scope, &lhsTypeRef);
        if(const ClassDecl* targetCls = m_symbols.findClass(lhsBase)){
            if(const FieldDecl* field = SymbolTable::FindClassField(*targetCls, rootName); field && field->type){
                if(outAccessedClass)
                    *outAccessedClass = targetCls;
                if(outAccessedField)
                    *outAccessedField = field;
                const TypeRef* ft = m_symbols.substituteTypeParams(field->type, targetCls->templateParams, lhsTypeRef);
                const MStringView fieldTypeName = ft ? m_symbols.resolveBaseTypeName(ft->name) : MStringView{};
                if(!fieldTypeName.empty() && m_symbols.isEnumType(fieldTypeName))
                    return fieldTypeName;
            }
        }
        else if(!m_symbols.hasTypeSymbol(lhsBase)){
            if(const BuiltinFieldInfo* bf = FindBuiltinField(lhsBase, rootName)){
                const MStringView bfTypeName = m_symbols.resolveBaseTypeName(bf->fieldTypeName);
                if(!bfTypeName.empty() && m_symbols.isEnumType(bfTypeName))
                    return bfTypeName;
            }
        }
        return {};
    }
    if(const ScopedVarInfo* local = FindScopedVar(scope, rootName)){
        const MStringView localTypeName = resolveScopedVarBaseType(*local);
        if(!localTypeName.empty() && m_symbols.isEnumType(localTypeName))
            return localTypeName;
        return {};
    }
    if(const Stmt* gc = m_symbols.findGlobalConstant(rootName); gc && gc->varType){
        const MStringView gcTypeName = m_symbols.resolveBaseTypeName(gc->varType->name);
        if(!gcTypeName.empty() && m_symbols.isEnumType(gcTypeName))
            return gcTypeName;
        return {};
    }
    if(expr.scopeChain.size() == 3u && !expr.lhs && !KeywordSemantics::IsThisKeyword(expr.text)){
        if(const EnumDecl* variantEnum = m_symbols.findGpuVariantEnum(expr.scopeChain[0], expr.scopeChain[1]))
            return variantEnum->name;
    }
    const MStringView resolvedRoot = m_symbols.resolveBaseTypeName(rootName);
    if(!resolvedRoot.empty() && m_symbols.isEnumType(resolvedRoot))
        return resolvedRoot;
    return {};
}

b8 TypeChecker::checkGpuTemplateInstantiations(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;

    const auto containsTypeAliasRef = [&](const auto& self, const TypeRef* const tr, const u32 depth) -> b8{
        if(!tr || depth > 16u)
            return false;
        if(m_symbols.findTypeAlias(tr->name) != nullptr)
            return true;
        for(const TypeArg& ta : tr->templateArgs){
            if(ta.type && self(self, ta.type, depth + 1u))
                return true;
        }
        if(tr->isFuncType){
            if(tr->funcReturnType && self(self, tr->funcReturnType, depth + 1u))
                return true;
            for(const FuncParamType& fp : tr->funcParams){
                if(fp.type && self(self, fp.type, depth + 1u))
                    return true;
            }
        }
        return false;
    };

    const auto substituteTypeForInst = [&](const TypeRef* const srcType, const Span<const TemplateParamDecl> params, const Span<const TypeArg> args) -> TypeRef*{
        if(!srcType)
            return nullptr;
        TypeRef* cloned = CloneTypeRef(m_arena, srcType);
        const TypeRef* sub = m_symbols.substituteTypeParams(*cloned, params, args);
        return sub ? CloneTypeRef(m_arena, sub) : cloned;
    };

    const auto substituteNumThreadsForInst = [&](
        const Array<MStringView, 3u>& srcDims,
        const Span<const TemplateParamDecl> params,
        const Span<const TypeArg> args,
        const SourceSpan errSpan,
        Array<MStringView, 3u>& outDims
    ) -> b8{
        outDims = srcDims;
        b8 dimsOk = true;
        for(usize d = 0u; d < 3u; ++d){
            const MStringView dim = srcDims[d];
            if(dim.empty() || IsAsciiDigit(dim[0]))
                continue;
            for(usize pi = 0u; pi < params.size() && pi < args.size(); ++pi){
                if(params[pi].name != dim || !params[pi].constValueType)
                    continue;
                i64 evalVal = 0;
                if(!args[pi].constantExpr || !TryEvaluateExprConstant(args[pi].constantExpr, m_symbols, 0u, nullptr, evalVal) || evalVal <= 0){
                    reportError(errors, errSpan, "threadgroup dimension must be a positive integer >= 1");
                    dimsOk = false;
                    break;
                }
                MString buf(m_arena);
                AppendUnsignedDecimal(buf, static_cast<u64>(evalVal));
                outDims[d] = InternArenaString(m_arena, MStringView(buf.data(), buf.size()));
                break;
            }
        }
        return dimsOk;
    };

    const auto substituteAttrTextForInst = [&](
        const MStringView srcText,
        const Span<const TemplateParamDecl> params,
        const Span<const TypeArg> args,
        const SourceSpan errSpan
    ) -> MStringView{
        if(srcText.empty() || IsAsciiDigit(srcText[0]))
            return srcText;
        for(usize pi = 0u; pi < params.size() && pi < args.size(); ++pi){
            if(params[pi].name != srcText || !params[pi].constValueType)
                continue;
            i64 evalVal = 0;
            if(!args[pi].constantExpr || !TryEvaluateExprConstant(args[pi].constantExpr, m_symbols, 0u, nullptr, evalVal) || evalVal <= 0){
                reportError(errors, errSpan, "shader stage attribute constant template parameter must evaluate to a positive integer >= 1");
                ok = false;
                return srcText;
            }
            MString buf(m_arena);
            AppendUnsignedDecimal(buf, static_cast<u64>(evalVal));
            return InternArenaString(m_arena, MStringView(buf.data(), buf.size()));
        }
        return srcText;
    };

    const auto cloneMethodForGpuInst = [&](
        const MethodDecl& orig,
        const ClassDecl* const concreteOwner,
        const MStringView newName,
        const Span<const TemplateParamDecl> params,
        const Span<const TypeArg> args,
        const b8 overrideImported,
        const MStringView overrideImportedSourceFile
    ) -> MethodDecl*{
        MethodDecl* cm = AllocateAstNode<MethodDecl>(m_arena);
        cm->declaringClass = concreteOwner;
        cm->access = orig.access;
        cm->ownerClassName = concreteOwner ? concreteOwner->name : MStringView{};
        cm->returnType = substituteTypeForInst(orig.returnType, params, args);
        cm->name = newName;
        cm->params.reserve(orig.params.size());
        for(const ParamDecl& p : orig.params){
            ParamDecl cp = p;
            cp.type = substituteTypeForInst(p.type, params, args);
            cm->params.push_back(cp);
        }
        cm->body.reserve(orig.body.size());
        {
            const auto subTypeFn = [&](const TypeRef* const t) -> TypeRef*{
                return substituteTypeForInst(t, params, args);
            };
            const auto subConstFn = [&](const MStringView ident, Span<const MStringView> shadowedLocals) -> Expr*{
                if(ident.empty())
                    return nullptr;
                for(const MStringView shadowed : shadowedLocals){
                    if(shadowed == ident)
                        return nullptr;
                }
                for(usize pi = 0u; pi < params.size() && pi < args.size(); ++pi){
                    if(params[pi].name == ident && params[pi].constValueType && args[pi].constantExpr)
                        return CloneExprAst(m_arena, *args[pi].constantExpr);
                }
                return nullptr;
            };
            MVector<MStringView> shadowedLocals(m_arena);
            for(const ParamDecl& cp : orig.params){
                if(!cp.name.empty())
                    shadowedLocals.push_back(cp.name);
            }
            for(const Stmt* s : orig.body){
                cm->body.push_back(s
                    ? CloneStmtAstWithSubstitution(m_arena, *s, subTypeFn, subConstFn, shadowedLocals)
                    : nullptr);
            }
        }
        cm->span = orig.span;
        cm->hasBody = orig.hasBody;
        cm->isConst = orig.isConst;
        cm->isOverride = orig.isOverride;
        cm->isConstructor = orig.isConstructor;
        cm->isDestructor = orig.isDestructor;
        cm->isOperator = orig.isOperator;
        cm->isInline = orig.isInline;
        cm->usesScratchArena = orig.usesScratchArena;
        cm->cppNamespace = orig.cppNamespace;
        cm->cppExportName = orig.cppExportName;
        cm->requiredHeader = orig.requiredHeader;
        cm->slangExportName = orig.slangExportName;
        cm->slangRequiredHeader = orig.slangRequiredHeader;
        cm->importedTopInclude = orig.importedTopInclude;
        cm->importedSourceFile = overrideImportedSourceFile;
        cm->shaderStage = orig.shaderStage;
        cm->outputTopology = orig.outputTopology;
        cm->tessDomain = orig.tessDomain;
        cm->tessPartitioning = orig.tessPartitioning;
        cm->patchConstantFunc = orig.patchConstantFunc;
        cm->outputControlPointsText = orig.outputControlPointsText;
        cm->maxTessFactorText = orig.maxTessFactorText;
        cm->maxVertexCountText = orig.maxVertexCountText;
        cm->geometryInstanceCountText = orig.geometryInstanceCountText;
        cm->returnSemantic = orig.returnSemantic;
        cm->shaderOptLevel = orig.shaderOptLevel;
        cm->shaderCustomName = orig.shaderCustomName;
        cm->shaderDefines.reserve(orig.shaderDefines.size());
        for(const ShaderDefineAxis& sd : orig.shaderDefines)
            cm->shaderDefines.push_back(sd);
        cm->numThreads = orig.numThreads;
        cm->hasNumThreads = orig.hasNumThreads;
        cm->waveSizeText = orig.waveSizeText;
        cm->waveSize = orig.waveSize;
        cm->hasWaveSize = orig.hasWaveSize;
        cm->hasShaderOpt = orig.hasShaderOpt;
        cm->isGpuKernel = orig.isGpuKernel;
        cm->isMaterialLoader = orig.isMaterialLoader;
        cm->isSynthesizedGpuHelper = orig.isSynthesizedGpuHelper;
        cm->isCapturedByGpuFor = orig.isCapturedByGpuFor;
        cm->gpuKernelDim = orig.gpuKernelDim;
        cm->isEarlyDepthStencil = orig.isEarlyDepthStencil;
        cm->isStatic = orig.isStatic;
        cm->returnsReference = orig.returnsReference;
        cm->isImported = overrideImported;
        return cm;
    };

    const TypeComparator comparator(m_symbols);
    MVector<MString> localResolvedVirtualNames(m_arena);

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel || !fn->templateParams.empty())
            continue;
        MString assetName = !fn->shaderCustomName.empty()
            ? MString(fn->shaderCustomName.data(), fn->shaderCustomName.size(), m_arena)
            : ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(unit.shaderVirtualFilePath, fn->name, m_arena);
        localResolvedVirtualNames.push_back(Move(assetName));
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline || !cls->templateParams.empty())
            continue;
        for(const MethodDecl* m : cls->methods){
            if(!m || m->access != AccessSpecifier::Public || m->isConstructor || m->isDestructor || m->isOperator || !m->hasBody)
                continue;
            MString entryName(m_arena);
            entryName.append(cls->name.data(), cls->name.size()).push_back('_');
            entryName.append(m->name.data(), m->name.size());
            MString assetName(m_arena);
            if(!m->shaderCustomName.empty()){
                assetName.assign(m->shaderCustomName.data(), m->shaderCustomName.size());
            }
            else if(!cls->shaderCustomName.empty()){
                assetName.append(cls->shaderCustomName.data(), cls->shaderCustomName.size()).push_back('/');
                assetName.append(m->name.data(), m->name.size());
            }
            else{
                assetName = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(unit.shaderVirtualFilePath, MStringView(entryName.data(), entryName.size()), m_arena);
            }
            localResolvedVirtualNames.push_back(Move(assetName));
        }
    }

    for(usize instIdx = 0u; instIdx < unit.gpuTemplateInstantiations.size(); ++instIdx){
        GpuTemplateInstantiation* const inst = unit.gpuTemplateInstantiations[instIdx];
        if(!inst)
            continue;
        m_recordGlobalHeaders = !inst->isImported;

        MethodDecl* const kernel = m_symbols.findGpuKernel(inst->targetName);
        ClassDecl* pipeline = m_symbols.findClass(inst->targetName);
        if(pipeline && !pipeline->isGpuPipeline)
            pipeline = nullptr;

        if(!kernel && !pipeline){
            reportError(errors, inst->span, "'gpu_instantiate' target must name a templated '[gpu_kernel]' function or '[gpu_pipeline]' class");
            ok = false;
            continue;
        }
        const Span<const TemplateParamDecl> tmplParams = kernel
            ? Span<const TemplateParamDecl>(kernel->templateParams.data(), kernel->templateParams.size())
            : Span<const TemplateParamDecl>(pipeline->templateParams.data(), pipeline->templateParams.size());
        if(tmplParams.empty()){
            reportError(errors, inst->span, "'gpu_instantiate' target must declare template parameters");
            ok = false;
            continue;
        }

        const ClassDecl* const enclosingClass = pipeline;
        const MethodDecl* const enclosingMethod = kernel;
        if(!checkTemplateArgBounds(tmplParams, Span<TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()), enclosingClass, enclosingMethod, inst->span, errors)){
            ok = false;
            continue;
        }
        if(!checkTemplateArgTypes(Span<TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()), enclosingClass, enclosingMethod, inst->span, errors)){
            ok = false;
            continue;
        }

        b8 hasTypeAliasArg = false;
        for(const TypeArg& ta : inst->templateArgs){
            if(ta.type && containsTypeAliasRef(containsTypeAliasRef, ta.type, 0u)){
                reportError(errors, inst->span, "'gpu_instantiate' type arguments must use canonical concrete types, not 'type' aliases");
                hasTypeAliasArg = true;
                ok = false;
                break;
            }
        }
        if(hasTypeAliasArg)
            continue;

        MString canonicalSig(m_arena);
        MStringView canonErr;
        if(!ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(
                Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
                m_arena,
                canonicalSig,
                canonErr
            )){
            reportError(errors, inst->span, canonErr.empty() ? MStringView("non-canonical argument in 'gpu_instantiate'") : canonErr);
            ok = false;
            continue;
        }

        inst->canonicalArgSig = InternArenaString(m_arena, MStringView(canonicalSig.data(), canonicalSig.size()));
        const MString mangledSuffix = ShaderMetadataExtractor::FormatGpuTemplateMangledSuffix(inst->canonicalArgSig, m_arena);
        inst->mangledSuffix = InternArenaString(m_arena, MStringView(mangledSuffix.data(), mangledSuffix.size()));
        const MString mangledEntryBase = ShaderMetadataExtractor::FormatGpuTemplateEntryBase(inst->targetName, inst->mangledSuffix, m_arena);
        inst->mangledEntryBase = InternArenaString(m_arena, MStringView(mangledEntryBase.data(), mangledEntryBase.size()));

        b8 duplicateInst = false;
        for(usize prevIdx = 0u; prevIdx < instIdx; ++prevIdx){
            const GpuTemplateInstantiation* prev = unit.gpuTemplateInstantiations[prevIdx];
            if(!prev || prev->targetName != inst->targetName)
                continue;
            if(comparator.areTemplateArgListsEqual(Span<const TypeArg>(prev->templateArgs.data(), prev->templateArgs.size()), Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()))){
                reportError(errors, inst->span, "duplicate 'gpu_instantiate' for the same target and template arguments");
                duplicateInst = true;
                ok = false;
                break;
            }
        }
        if(duplicateInst)
            continue;

        const Span<const TypeArg> instArgs(inst->templateArgs.data(), inst->templateArgs.size());
        const MStringView effectiveVirtualPath = inst->isImported ? inst->importedSourceFile : unit.shaderVirtualFilePath;

        if(kernel){
            inst->templateKernel = kernel;
            MethodDecl* concrete = cloneMethodForGpuInst(*kernel, nullptr, inst->mangledEntryBase, tmplParams, instArgs, inst->isImported, inst->importedSourceFile);
            if(inst->hasShaderOpt){
                concrete->hasShaderOpt = true;
                concrete->shaderOptLevel = inst->shaderOptLevel;
            }
            const MString assetName = ShaderMetadataExtractor::ResolveGpuTemplateKernelAssetName(
                kernel->shaderCustomName,
                inst->shaderCustomName,
                inst->mangledSuffix,
                inst->mangledEntryBase,
                effectiveVirtualPath,
                m_arena
            );
            concrete->shaderCustomName = InternArenaString(m_arena, MStringView(assetName.data(), assetName.size()));
            if(!inst->isImported){
                for(const MString& existing : localResolvedVirtualNames){
                    if(existing == assetName){
                        reportError(errors, inst->span, "duplicate resolved shader virtual name from 'gpu_instantiate'");
                        ok = false;
                        break;
                    }
                }
                localResolvedVirtualNames.push_back(MString(assetName.data(), assetName.size(), m_arena));
            }
            if(concrete->hasNumThreads){
                Array<MStringView, 3u> subDims{};
                if(!substituteNumThreadsForInst(kernel->numThreads, tmplParams, instArgs, inst->span, subDims))
                    ok = false;
                concrete->numThreads = subDims;
                if(!validateThreadgroupDimensions(concrete->numThreads, inst->span, errors))
                    ok = false;
            }
            if(concrete->hasWaveSize){
                concrete->waveSizeText = substituteAttrTextForInst(kernel->waveSizeText, tmplParams, instArgs, inst->span);
                if(!validateWaveSizeAttribute(concrete->waveSizeText, inst->span, concrete->waveSize, errors))
                    ok = false;
            }
            for(const ParamDecl& cp : concrete->params){
                if(!cp.type)
                    continue;
                MStringView gpuParamErr;
                if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*cp.type, cp.mode, m_symbols, gpuParamErr)){
                    reportError(errors, inst->span, gpuParamErr);
                    ok = false;
                }
            }
            inst->concreteKernel = concrete;
        }
        else if(pipeline){
            inst->templatePipeline = pipeline;
            ClassDecl* concrete = AllocateAstNode<ClassDecl>(m_arena);
            concrete->name = inst->mangledEntryBase;
            concrete->span = pipeline->span;
            concrete->cppNamespace = pipeline->cppNamespace;
            concrete->importedTopInclude = pipeline->importedTopInclude;
            concrete->importedSourceFile = inst->importedSourceFile;
            concrete->shaderOptLevel = pipeline->shaderOptLevel;
            concrete->shaderCustomName = pipeline->shaderCustomName;
            concrete->hasShaderOpt = pipeline->hasShaderOpt;
            concrete->isImported = inst->isImported;
            concrete->isGpuPipeline = true;
            concrete->pipelineState.hasTopology = pipeline->pipelineState.hasTopology;
            concrete->pipelineState.primitiveType = pipeline->pipelineState.primitiveType;
            concrete->pipelineState.patchControlPoints = pipeline->pipelineState.patchControlPoints;
            concrete->pipelineState.hasRaster = pipeline->pipelineState.hasRaster;
            concrete->pipelineState.fillMode = pipeline->pipelineState.fillMode;
            concrete->pipelineState.cullMode = pipeline->pipelineState.cullMode;
            concrete->pipelineState.frontCounterClockwise = pipeline->pipelineState.frontCounterClockwise;
            concrete->pipelineState.depthClipEnable = pipeline->pipelineState.depthClipEnable;
            concrete->pipelineState.depthBias = pipeline->pipelineState.depthBias;
            concrete->pipelineState.depthBiasClamp = pipeline->pipelineState.depthBiasClamp;
            concrete->pipelineState.slopeScaledDepthBias = pipeline->pipelineState.slopeScaledDepthBias;
            concrete->pipelineState.hasDepthStencil = pipeline->pipelineState.hasDepthStencil;
            concrete->pipelineState.depthTestEnable = pipeline->pipelineState.depthTestEnable;
            concrete->pipelineState.depthWriteEnable = pipeline->pipelineState.depthWriteEnable;
            concrete->pipelineState.depthFunc = pipeline->pipelineState.depthFunc;
            concrete->pipelineState.stencilEnable = pipeline->pipelineState.stencilEnable;
            concrete->pipelineState.stencilReadMask = pipeline->pipelineState.stencilReadMask;
            concrete->pipelineState.stencilWriteMask = pipeline->pipelineState.stencilWriteMask;
            concrete->pipelineState.stencilRefValue = pipeline->pipelineState.stencilRefValue;
            concrete->pipelineState.dynamicStencilRef = pipeline->pipelineState.dynamicStencilRef;
            concrete->pipelineState.frontFaceStencil = pipeline->pipelineState.frontFaceStencil;
            concrete->pipelineState.backFaceStencil = pipeline->pipelineState.backFaceStencil;
            concrete->pipelineState.hasBlend = pipeline->pipelineState.hasBlend;
            concrete->pipelineState.alphaToCoverageEnable = pipeline->pipelineState.alphaToCoverageEnable;
            concrete->pipelineState.blendTargets.reserve(pipeline->pipelineState.blendTargets.size());
            for(const GpuPipelineBlendTargetState& bt : pipeline->pipelineState.blendTargets)
                concrete->pipelineState.blendTargets.push_back(bt);
            concrete->pipelineState.hasDeclaredFramebufferInfo = pipeline->pipelineState.hasDeclaredFramebufferInfo;
            concrete->pipelineState.hasRtFormats = pipeline->pipelineState.hasRtFormats;
            concrete->pipelineState.rtFormats.reserve(pipeline->pipelineState.rtFormats.size());
            for(const MStringView fmt : pipeline->pipelineState.rtFormats)
                concrete->pipelineState.rtFormats.push_back(fmt);
            concrete->pipelineState.hasDepthFormat = pipeline->pipelineState.hasDepthFormat;
            concrete->pipelineState.depthFormat = pipeline->pipelineState.depthFormat;
            concrete->pipelineState.hasSampleCount = pipeline->pipelineState.hasSampleCount;
            concrete->pipelineState.sampleCount = pipeline->pipelineState.sampleCount;
            concrete->pipelineState.hasRayTracing = pipeline->pipelineState.hasRayTracing;
            concrete->pipelineState.maxPayloadSize = pipeline->pipelineState.maxPayloadSize;
            concrete->pipelineState.maxAttributeSize = pipeline->pipelineState.maxAttributeSize;
            concrete->pipelineState.maxRecursionDepth = pipeline->pipelineState.maxRecursionDepth;
            concrete->pipelineState.allowOpacityMicromaps = pipeline->pipelineState.allowOpacityMicromaps;
            concrete->pipelineState.allowClusterAccelerationStructures = pipeline->pipelineState.allowClusterAccelerationStructures;
            concrete->pipelineState.allowSpheres = pipeline->pipelineState.allowSpheres;
            concrete->pipelineState.allowLinearSweptSpheres = pipeline->pipelineState.allowLinearSweptSpheres;
            concrete->pipelineState.rayHitGroups.reserve(pipeline->pipelineState.rayHitGroups.size());
            for(const GpuPipelineRayHitGroupState& hg : pipeline->pipelineState.rayHitGroups)
                concrete->pipelineState.rayHitGroups.push_back(hg);
            concrete->shaderDefines.reserve(pipeline->shaderDefines.size());
            for(const ShaderDefineAxis& sd : pipeline->shaderDefines)
                concrete->shaderDefines.push_back(sd);

            concrete->methods.reserve(pipeline->methods.size());
            for(const MethodDecl* origM : pipeline->methods){
                if(!origM)
                    continue;
                MethodDecl* cm = cloneMethodForGpuInst(*origM, concrete, origM->name, tmplParams, instArgs, inst->isImported, inst->importedSourceFile);
                if(cm->access == AccessSpecifier::Public && !cm->isConstructor && !cm->isDestructor && !cm->isOperator && cm->hasBody){
                    for(ParamDecl& cp : cm->params){
                        cp.geometryInputPrimitive = GeometryInputPrimitiveKind::None;
                        cp.isPatchConstantInput = false;
                        cp.shaderInterpolationMask &= ~ShaderInterpolationFlags::PerPrimitive;
                    }
                    if(cm->name == "mesh")
                        cm->outputTopology = {};
                    if(cm->name == "hull" || cm->name == "domain")
                        cm->tessDomain = {};
                    if(cm->name == "hull"){
                        cm->outputControlPointsText = {};
                        cm->patchConstantFunc = {};
                    }
                }
                if(inst->hasShaderOpt && !origM->hasShaderOpt){
                    cm->hasShaderOpt = true;
                    cm->shaderOptLevel = inst->shaderOptLevel;
                }
                if(cm->access == AccessSpecifier::Public && !cm->isConstructor && !cm->isDestructor && !cm->isOperator && cm->hasBody){
                    const MString stageAssetName = ShaderMetadataExtractor::ResolveGpuTemplatePipelineStageAssetName(
                        pipeline->shaderCustomName,
                        inst->shaderCustomName,
                        origM->shaderCustomName,
                        inst->mangledSuffix,
                        inst->mangledEntryBase,
                        origM->name,
                        effectiveVirtualPath,
                        m_arena
                    );
                    cm->shaderCustomName = InternArenaString(m_arena, MStringView(stageAssetName.data(), stageAssetName.size()));
                    if(!inst->isImported){
                        for(const MString& existing : localResolvedVirtualNames){
                            if(existing == stageAssetName){
                                reportError(errors, inst->span, "duplicate resolved shader virtual name across 'gpu_instantiate' stages");
                                ok = false;
                                break;
                            }
                        }
                        localResolvedVirtualNames.push_back(MString(stageAssetName.data(), stageAssetName.size(), m_arena));
                    }
                    if(cm->hasNumThreads){
                        Array<MStringView, 3u> subDims{};
                        if(!substituteNumThreadsForInst(origM->numThreads, tmplParams, instArgs, inst->span, subDims))
                            ok = false;
                        cm->numThreads = subDims;
                        if(!validateThreadgroupDimensions(cm->numThreads, inst->span, errors))
                            ok = false;
                    }
                    if(cm->hasWaveSize){
                        cm->waveSizeText = substituteAttrTextForInst(origM->waveSizeText, tmplParams, instArgs, inst->span);
                        if(!validateWaveSizeAttribute(cm->waveSizeText, inst->span, cm->waveSize, errors))
                            ok = false;
                    }
                    cm->outputControlPointsText = substituteAttrTextForInst(origM->outputControlPointsText, tmplParams, instArgs, inst->span);
                    cm->maxTessFactorText = substituteAttrTextForInst(origM->maxTessFactorText, tmplParams, instArgs, inst->span);
                    cm->maxVertexCountText = substituteAttrTextForInst(origM->maxVertexCountText, tmplParams, instArgs, inst->span);
                    cm->geometryInstanceCountText = substituteAttrTextForInst(origM->geometryInstanceCountText, tmplParams, instArgs, inst->span);
                }
                concrete->methods.push_back(cm);
            }

            prepareGpuPipelineStageIoParams(*concrete);

            const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(*concrete);
            for(const MethodDecl* cm : concrete->methods){
                const b8 isPublicStage = cm && cm->access == AccessSpecifier::Public && !cm->isConstructor && !cm->isDestructor && !cm->isOperator;
                const b8 isPatchConst = cm && (cm == patchConstMethod);
                if(!isPublicStage && !isPatchConst)
                    continue;
                if(isPublicStage && !validateTessAndGeometryMethodAttrs(concrete, *cm, cm->name, inst->span, errors))
                    ok = false;
                for(usize pi = 0u; pi < cm->params.size(); ++pi){
                    const ParamDecl& cp = cm->params[pi];
                    if(!validateGpuPipelineStageParamAttribute(*concrete, *cm, cp, inst->span, errors))
                        ok = false;
                    if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*concrete, *cm, pi, cp, m_symbols) || !cp.type)
                        continue;
                    MStringView gpuParamErr;
                    if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*cp.type, cp.mode, m_symbols, gpuParamErr)){
                        reportError(errors, inst->span, gpuParamErr);
                        ok = false;
                    }
                }
            }

            if(!validateGpuPipelineGraphicsChain(*concrete, errors))
                ok = false;
            if(!validateGpuPipelineMeshAndFragment(*concrete, errors))
                ok = false;

            if(!validateGpuPipelineState(*concrete, errors))
                ok = false;

            inst->concretePipeline = concrete;
        }
    }

    m_recordGlobalHeaders = false;
    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

