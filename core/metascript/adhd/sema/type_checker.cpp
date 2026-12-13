// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "asset_type_analyzer.h"
#include "borrow_lifetime_analyzer.h"
#include "callable_declaration_linker.h"
#include "callable_template_deduction.h"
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
#include <core/metascript/arena_names.h>
#include "../../literal_decoder.h"

#include <global/hash_utils.h>

#include <cmath>
#include <cstdio>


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
    m_gpuForCalls.clear();
    m_hasGpuForTemplates = unit.hasGpuForTemplates();
    m_activeComputeGroupSharedNames.clear();
    m_visibleGpuTasks.clear();
    m_localResolvedGpuVirtualNames.clear();
    m_checkedGpuInstantiations.clear();
    m_pendingCpuRunChecks.clear();

    if(!m_symbols.build(unit, errors, true))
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

    HashSet<u32, MetaArena> seenSpecConstIds(m_arena);
    const auto computeSpecConstId = [](const MStringView nsPath, const MStringView constName)noexcept -> u32{
        u32 hash = s_Fnv32OffsetBasis;
        const auto mixBytes = [&](const MStringView bytes)noexcept -> void{
            for(const MChar ch : bytes)
                hash = UpdateFnv32Byte(hash, static_cast<u8>(ch));
        };
        mixBytes(nsPath);
        mixBytes("::");
        mixBytes(constName);
        return hash & 0x7FFFFFFFu;
    };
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
        if(gc->isSpecConst){
            const MStringView effNs = gc->isImported ? gc->cppNamespace : unit.cppNamespace;
            gc->specConstId = computeSpecConstId(effNs, gc->name);
            if(!seenSpecConstIds.insert(gc->specConstId).second){
                reportError(errors, gc->span, "specialization constant ID hash collision in translation unit");
                ok = false;
            }
        }
        if(gc->isImported){
            if(gc->expr && gc->varType && gc->varType->isAuto)
                deduceGlobalConstantAutoType(*gc, dummyGlobalCtx, emptyScope);
            continue;
        }
        m_recordGlobalHeaders = true;
        if(gc->isSpecConst){
            if(!gc->varType || gc->varType->isAuto){
                reportError(errors, gc->span, "'[spec_const]' constant must declare an explicit scalar type ('b8', 'i32', 'u32', or 'f32')");
                ok = false;
            }
            if(gc->isCtorInit || !isSpecConstLiteralExpr(gc->expr)){
                reportError(errors, gc->span, "'[spec_const]' constant requires a scalar literal default value");
                ok = false;
            }
        }
        if(gc->varType){
            if(!checkTypeRef(*gc->varType, nullptr, nullptr, errors))
                ok = false;
            const MStringView baseGcType = m_symbols.resolveBaseTypeName(gc->varType->name);
            if(gc->isSpecConst && !gc->varType->isAuto && baseGcType != "b8" && baseGcType != "i32" && baseGcType != "u32" && baseGcType != "f32"){
                reportError(errors, gc->span, "'[spec_const]' only supports scalar types 'b8', 'i32', 'u32', or 'f32'");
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
        if(SymbolTable::IsShaderOpaqueHandleType(baseSgType)){
            reportError(errors, sg->span, "'groupshared' variable cannot hold an opaque GPU resource or ray-query handle");
            ok = false;
        }
    }

    for(InterfaceDecl* iface : unit.interfaces){
        m_recordGlobalHeaders = !iface->isImported && !iface->isExtern;
        if(!checkInterfaceDecl(*iface, errors))
            ok = false;
    }

    {
        MVector<const ClassDecl*> visitingPipelines(m_arena);
        for(ClassDecl* classDecl : unit.classes){
            if(!classDecl || !classDecl->isGpuPipeline || classDecl->isExtern || !classDecl->templateParams.empty())
                continue;
            if(classDecl->borrowedStages.empty())
                continue;
            m_recordGlobalHeaders = !classDecl->isImported;
            if(!resolveGpuPipelineBorrowedStages(*classDecl, errors, visitingPipelines))
                ok = false;
        }
    }

    if(!checkGpuTemplateInstantiations(unit, errors))
        ok = false;

    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuPipeline)
            continue;
        MVector<const Stmt*> sc(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(nullptr, cls, m_symbols, m_arena, sc);
        if(!sc.empty()){
            m_symbols.registerGpuSpecConstantsClass(
                cls->name,
                cls->name,
                cls->cppNamespace,
                cls->isImported,
                cls->requiredHeader,
                Span<const Stmt* const>(sc.data(), sc.size()),
                Span<const TemplateParamDecl>(cls->templateParams.data(), cls->templateParams.size())
            );
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isGpuKernel)
            continue;
        MVector<const Stmt*> sc(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(fn, nullptr, m_symbols, m_arena, sc);
        if(!sc.empty()){
            MString kernelStructBuf(m_arena);
            kernelStructBuf.append(fn->name.data(), fn->name.size()).append("GpuKernel");
            m_symbols.registerGpuSpecConstantsClass(
                fn->name,
                InternArenaString(m_arena, MStringView(kernelStructBuf.data(), kernelStructBuf.size())),
                fn->cppNamespace,
                fn->isImported,
                fn->requiredHeader,
                Span<const Stmt* const>(sc.data(), sc.size()),
                Span<const TemplateParamDecl>(fn->templateParams.data(), fn->templateParams.size())
            );
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst)
            continue;
        MVector<const Stmt*> sc(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(inst->concreteKernel, inst->concretePipeline, m_symbols, m_arena, sc);
        if(sc.empty())
            continue;
        if(inst->concretePipeline){
            const ClassDecl* const tplPipe = inst->templatePipeline ? inst->templatePipeline : inst->concretePipeline;
            m_symbols.registerGpuSpecConstantsClass(
                inst->targetName,
                inst->targetName,
                tplPipe->cppNamespace,
                tplPipe->isImported,
                tplPipe->requiredHeader,
                Span<const Stmt* const>(sc.data(), sc.size()),
                Span<const TemplateParamDecl>(tplPipe->templateParams.data(), tplPipe->templateParams.size())
            );
        }
        else if(inst->concreteKernel){
            const MethodDecl* const tplKern = inst->templateKernel ? inst->templateKernel : inst->concreteKernel;
            MString kernelStructBuf(m_arena);
            kernelStructBuf.append(inst->targetName.data(), inst->targetName.size()).append("GpuKernel");
            m_symbols.registerGpuSpecConstantsClass(
                inst->targetName,
                InternArenaString(m_arena, MStringView(kernelStructBuf.data(), kernelStructBuf.size())),
                tplKern->cppNamespace,
                tplKern->isImported,
                tplKern->requiredHeader,
                Span<const Stmt* const>(sc.data(), sc.size()),
                Span<const TemplateParamDecl>(tplKern->templateParams.data(), tplKern->templateParams.size())
            );
        }
    }

    for(ClassDecl* classDecl : unit.classes){
        m_recordGlobalHeaders = !classDecl->isImported && !classDecl->isExtern;
        if(!checkClassDecl(*classDecl, errors))
            ok = false;
        if(!classDecl->isExtern){
            if(!classDecl->isImported && classDecl->isGpuPipeline && classDecl->hasGpuCpuThreshold){
                if(!GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*classDecl, "compute")){
                    reportError(errors, classDecl->gpuCpuThresholdExpr ? classDecl->gpuCpuThresholdExpr->span : classDecl->span, "'[cpu_threshold(...)]' on '[gpu_pipeline]' requires a 'compute' stage");
                    ok = false;
                }
                else if(classDecl->gpuCpuThresholdExpr){
                    MethodDecl dummyCtx(m_arena);
                    dummyCtx.templateParams = classDecl->templateParams;
                    if(!checkExpr(classDecl, {}, false, dummyCtx, *classDecl->gpuCpuThresholdExpr, errors))
                        ok = false;
                    const MStringView tBase = inferExprBaseType(classDecl, &dummyCtx, *classDecl->gpuCpuThresholdExpr, {});
                    if(!tBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(tBase)){
                        reportError(errors, classDecl->gpuCpuThresholdExpr->span, "'[cpu_threshold(...)]' value must be an integer scalar");
                        ok = false;
                    }
                    else if(!HasDependentConstTemplateParam(classDecl->gpuCpuThresholdExpr, classDecl, nullptr)){
                        i64 evalVal = 0;
                        if(!TryEvaluateExprConstant(classDecl->gpuCpuThresholdExpr, m_symbols, 0u, nullptr, evalVal) || evalVal < 0){
                            reportError(errors, classDecl->gpuCpuThresholdExpr->span, "'[cpu_threshold(...)]' on '[gpu_pipeline]' must evaluate to a non-negative integer constant");
                            ok = false;
                        }
                    }
                }
                if(classDecl->templateParams.empty()){
                    m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{
                        classDecl->gpuCpuThresholdExpr ? classDecl->gpuCpuThresholdExpr->span : classDecl->span,
                        nullptr,
                        classDecl,
                        {},
                        MVector<TypeArg>(m_arena),
                        "'[cpu_threshold(...)]' on '[gpu_pipeline]' compute stage uses shader-only intrinsics or unsupported resource types and cannot execute on CPU"
                    });
                }
            }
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
        if(fn->isGpuKernel && fn->hasGpuCpuThreshold){
            if(fn->gpuCpuThresholdExpr){
                if(!checkExpr(nullptr, {}, false, *fn, *fn->gpuCpuThresholdExpr, errors))
                    ok = false;
                const MStringView tBase = inferExprBaseType(nullptr, fn, *fn->gpuCpuThresholdExpr, {});
                if(!tBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(tBase)){
                    reportError(errors, fn->gpuCpuThresholdExpr->span, "'[cpu_threshold(...)]' value must be an integer scalar");
                    ok = false;
                }
                else if(!HasDependentConstTemplateParam(fn->gpuCpuThresholdExpr, nullptr, fn)){
                    i64 evalVal = 0;
                    if(!TryEvaluateExprConstant(fn->gpuCpuThresholdExpr, m_symbols, 0u, nullptr, evalVal) || evalVal < 0){
                        reportError(errors, fn->gpuCpuThresholdExpr->span, "'[cpu_threshold(...)]' on '[gpu_kernel]' must evaluate to a non-negative integer constant");
                        ok = false;
                    }
                }
            }
            if(fn->templateParams.empty()){
                m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{
                    fn->gpuCpuThresholdExpr ? fn->gpuCpuThresholdExpr->span : fn->span,
                    fn,
                    nullptr,
                    {},
                    MVector<TypeArg>(m_arena),
                    "'[cpu_threshold(...)]' on '[gpu_kernel]' uses shader-only intrinsics or unsupported resource types and cannot execute on CPU"
                });
            }
        }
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

    if(!checkPendingGpuTemplateInstantiationBodies(unit, errors))
        ok = false;

    if(m_hasGpuForTemplates && !instantiateGpuForCalls(unit, errors))
        ok = false;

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

    if(!checkPendingGpuTemplateInstantiationBodies(unit, errors))
        ok = false;

    m_recordGlobalHeaders = false;
    GpuPartitionAnalyzer::Analyze(unit, m_symbols, m_arena);

    HashSet<const void*, MetaArena> checkedImported(m_arena);
    HashSet<const ClassDecl*, MetaArena> dispatchImplClasses(m_arena);
    for(const ResolvedInterfaceDispatchTable& table : unit.interfaceDispatchTables){
        for(const ResolvedInterfaceDispatchEntry& entry : table.entries){
            if(entry.implClass)
                dispatchImplClasses.insert(entry.implClass);
        }
    }
    const auto drainImportedAndGpuConvergence = [&](const b8 checkImportedTemplates){
        b8 checkedAny = true;
        while(checkedAny){
            checkedAny = false;
            m_recordGlobalHeaders = false;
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
            if(checkImportedTemplates){
                m_recordGlobalHeaders = true;
                for(ClassDecl* owner : unit.classes){
                    if(!owner->isImported || owner->isExtern || owner->templateParams.empty())
                        continue;
                    if(!HasNonImportedInstantiation(unit, *owner))
                        continue;
                    if(checkedImported.insert(owner).second){
                        checkedAny = true;
                        if(!checkClassFieldInitializers(*owner, errors))
                            ok = false;
                    }
                    for(MethodDecl* method : owner->methods){
                        if(method->hasBody && !method->isExtern && checkedImported.insert(method).second){
                            checkedAny = true;
                            if(!checkMethodBody(owner, *method, errors))
                                ok = false;
                        }
                    }
                }
                m_recordGlobalHeaders = false;
            }
            if(checkedAny){
                if(!checkPendingGpuTemplateInstantiationBodies(unit, errors))
                    ok = false;
                GpuPartitionAnalyzer::Analyze(unit, m_symbols, m_arena);
            }
        }
    };

    drainImportedAndGpuConvergence(false);

    if(!m_layoutOptimizer.optimizeTranslationUnit(unit, errors))
        ok = false;

    drainImportedAndGpuConvergence(true);
    m_recordGlobalHeaders = false;

    for(const PendingCpuRunCheck& chk : m_pendingCpuRunChecks){
        const Span<const TypeArg> tmplArgsView(chk.tmplArgs.data(), chk.tmplArgs.size());
        if(chk.kernel){
            if(!GpuPartitionAnalyzer::SupportsCpuKernelRun(*chk.kernel, m_symbols, nullptr, chk.tmplParams, tmplArgsView)){
                reportError(errors, chk.span, chk.errorMessage);
                ok = false;
            }
        }
        else if(chk.pipeline){
            if(!GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*chk.pipeline, m_symbols, nullptr, chk.tmplParams, tmplArgsView)){
                reportError(errors, chk.span, chk.errorMessage);
                ok = false;
            }
        }
    }

    if(!finalizeGpuPipelineRayTracingSizes(unit, errors))
        ok = false;
    if(!finalizeGpuPipelineAmplificationPayloads(unit, errors))
        ok = false;

    const auto reportNoParamSpillViolation = [&](const SourceSpan span, const MStringView label, const MStringView name, const usize actualBytes){
        MString msg("'[no_param_spill]' violated: ", m_arena);
        msg.append(label.data(), label.size()).append(" '");
        msg.append(name.data(), name.size()).append("' parameter struct requires ");
        AppendUnsignedDecimal(msg, static_cast<u32>(actualBytes));
        msg.append(" bytes, exceeding 128-byte push-constant budget");
        reportError(errors, span, MStringView(msg.data(), msg.size()));
        ok = false;
    };
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->templateParams.empty())
            continue;
        if(fn->isGpuForKernel && GpuPartitionAnalyzer::CpuRunnerUsesGroupSync(*fn, m_symbols)){
            reportError(errors, fn->span, "'gpu_for' cannot call group-synchronizing barriers ('*WithGroupSync'); use a '[gpu_kernel]' or '[gpu_pipeline]' compute stage instead");
            ok = false;
        }
        if(fn->isGpuKernel && fn->noParamSpill){
            const usize bytes = GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(*fn, m_symbols);
            if(bytes > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
                reportNoParamSpillViolation(fn->span, fn->isGpuForKernel ? "gpu_for" : "GPU kernel", fn->name, bytes);
        }
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->templateParams.empty())
            continue;
        if(cls->isGpuPipeline && cls->noParamSpill){
            const usize bytes = GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(*cls, m_symbols, m_arena);
            if(bytes > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
                reportNoParamSpillViolation(cls->span, "GPU pipeline", cls->name, bytes);
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel && inst->concreteKernel->noParamSpill){
            const usize bytes = GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(*inst->concreteKernel, m_symbols);
            if(bytes > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
                reportNoParamSpillViolation(inst->span, "GPU kernel instantiation", inst->targetName, bytes);
        }
        if(inst->concretePipeline && inst->concretePipeline->noParamSpill){
            const usize bytes = GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(*inst->concretePipeline, m_symbols, m_arena);
            if(bytes > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
                reportNoParamSpillViolation(inst->span, "GPU pipeline instantiation", inst->targetName, bytes);
        }
    }

    m_activeUnit = nullptr;
    return ok;
}

b8 TypeChecker::instantiateGpuForCalls(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;
    HashSet<const MethodDecl*, MetaArena> checkedImports(m_arena);
    for(usize ci = 0u; ci < m_gpuForCalls.size(); ++ci){
        const GpuForCall call = m_gpuForCalls[ci];
        if(call.target->isImported && call.target->hasBody && !call.target->isGpuKernel && checkedImports.insert(call.target).second){
            if(!checkMethodBody(call.owner, *call.target, errors))
                ok = false;
        }
    }

    const auto collectArgs = [&](const GpuForCall& call, MVector<TypeArg>& args){
        if(call.owner && !call.owner->templateParams.empty()){
            const TypeRef* receiver = m_symbols.unwrapTypeAlias(call.receiver);
            if(receiver){
                for(const TypeArg& arg : receiver->templateArgs)
                    args.push_back(arg);
            }
            else if(call.callerOwner == call.owner){
                for(const TemplateParamDecl& param : call.owner->templateParams){
                    TypeArg arg;
                    if(param.constValueType){
                        arg.constantExpr = AllocateAstNode<Expr>(m_arena);
                        arg.constantExpr->kind = ExprKind::Identifier;
                        arg.constantExpr->text = param.name;
                    }
                    else{
                        arg.type = AllocateAstNode<TypeRef>(m_arena);
                        arg.type->name = param.name;
                    }
                    args.push_back(arg);
                }
            }
        }
        for(const TypeArg& arg : EffectiveCallTemplateArgs(*call.call))
            args.push_back(arg);
    };
    MVector<const MethodDecl*> path(m_arena);
    for(MethodDecl* kernel : m_synthesizedGpuKernels){
        if(!kernel->gpuForOwner || kernel->templateParams.empty())
            continue;
        const auto specialize = [&](const auto& self, const GpuForCall& call, const Span<const TypeArg> args) -> void{
            if(args.size() != kernel->templateParams.size()){
                reportError(errors, call.call->span, "cannot deduce all template arguments for 'gpu_for'");
                ok = false;
                return;
            }
            if(!call.caller){
                if(!findOrSynthesizeGpuTemplateInstantiation(kernel, nullptr, args, call.call->span, errors))
                    ok = false;
                return;
            }
            for(const MethodDecl* prev : path){
                if(prev == call.caller)
                    return;
            }
            path.push_back(call.caller);
            MVector<TemplateParamDecl> outer(m_arena);
            if(call.callerOwner)
                outer = call.callerOwner->templateParams;
            for(const TemplateParamDecl& p : call.caller->templateParams)
                outer.push_back(p);
            for(const GpuForCall& parent : m_gpuForCalls){
                if(parent.target != call.caller)
                    continue;
                MVector<TypeArg> bindings(m_arena);
                collectArgs(parent, bindings);
                if(bindings.size() != outer.size()){
                    reportError(errors, parent.call->span, "cannot deduce enclosing template arguments for 'gpu_for'");
                    ok = false;
                    continue;
                }
                MVector<TypeArg> concrete(m_arena);
                for(TypeArg arg : args){
                    if(arg.type)
                        arg.type = CloneTypeRef(m_arena, m_symbols.substituteTypeParams(*arg.type, outer, bindings));
                    if(arg.constantExpr && arg.constantExpr->kind == ExprKind::Identifier){
                        for(usize i = 0u; i < outer.size(); ++i){
                            if(outer[i].name == arg.constantExpr->text && bindings[i].constantExpr){
                                arg.constantExpr = bindings[i].constantExpr;
                                break;
                            }
                        }
                    }
                    concrete.push_back(arg);
                }
                self(self, parent, concrete);
            }
            path.pop_back();
        };
        for(const GpuForCall& call : m_gpuForCalls){
            if(kernel->gpuForOwner != call.target)
                continue;
            MVector<TypeArg> args(m_arena);
            collectArgs(call, args);
            specialize(specialize, call, args);
        }
    }
    return checkPendingGpuTemplateInstantiationBodies(unit, errors) && ok;
}

b8 TypeChecker::collectImplicitGpuTemplateInstantiations(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;
    m_activeUnit = &unit;
    m_checkedGpuInstantiations.clear();
    m_localResolvedGpuVirtualNames.clear();

    {
        MVector<const ClassDecl*> visitingPipelines(m_arena);
        for(ClassDecl* classDecl : unit.classes){
            if(!classDecl || !classDecl->isGpuPipeline || classDecl->isExtern || !classDecl->templateParams.empty())
                continue;
            if(classDecl->borrowedStages.empty())
                continue;
            if(!resolveGpuPipelineBorrowedStages(*classDecl, errors, visitingPipelines))
                ok = false;
        }
    }

    if(!checkGpuTemplateInstantiations(unit, errors))
        ok = false;

    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuPipeline)
            continue;
        MVector<const Stmt*> sc(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(nullptr, cls, m_symbols, m_arena, sc);
        if(!sc.empty()){
            m_symbols.registerGpuSpecConstantsClass(
                cls->name,
                cls->name,
                cls->cppNamespace,
                cls->isImported,
                cls->requiredHeader,
                Span<const Stmt* const>(sc.data(), sc.size()),
                Span<const TemplateParamDecl>(cls->templateParams.data(), cls->templateParams.size())
            );
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isGpuKernel)
            continue;
        MVector<const Stmt*> sc(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(fn, nullptr, m_symbols, m_arena, sc);
        if(!sc.empty()){
            MString kernelStructBuf(m_arena);
            kernelStructBuf.append(fn->name.data(), fn->name.size()).append("GpuKernel");
            m_symbols.registerGpuSpecConstantsClass(
                fn->name,
                InternArenaString(m_arena, MStringView(kernelStructBuf.data(), kernelStructBuf.size())),
                fn->cppNamespace,
                fn->isImported,
                fn->requiredHeader,
                Span<const Stmt* const>(sc.data(), sc.size()),
                Span<const TemplateParamDecl>(fn->templateParams.data(), fn->templateParams.size())
            );
        }
    }

    auto processCall = [&](
        const ClassDecl* ownerClass,
        const MethodDecl& enclosingMethod,
        Expr& callExpr,
        const Span<const ScopedVarInfo> scope
    ){
        if(!callExpr.lhs || callExpr.lhs->kind != ExprKind::Identifier)
            return;
        const MStringView callName = callExpr.lhs->text;
        const GpuHostIntrinsicInfo* info = FindGpuHostIntrinsic(callName);
        if(!info || m_symbols.findFreeFunction(callName) != nullptr || FindScopedVar(scope, callName) != nullptr)
            return;
        const Expr::GpuKernelCallKind::Enum callKind = info->kind;
        const Expr::GpuKernelCallKindDesc& kindDesc = Expr::GetGpuKernelCallKindDesc(callKind);
        const usize targetArgIdx = kindDesc.isTargetArg0 ? 0u : 1u;
        if(targetArgIdx >= callExpr.arguments.size() || !callExpr.arguments[targetArgIdx])
            return;
        Expr* const targetIdent = callExpr.arguments[targetArgIdx];
        MStringView targetQual{};
        MStringView targetName{};
        if(!SymbolTable::TryExtractGpuTargetExpr(*targetIdent, targetQual, targetName, m_arena))
            return;
        MethodDecl* const kernel = m_symbols.findGpuKernelQualified(targetQual, targetName);
        ClassDecl* const pipeline = kernel ? nullptr : m_symbols.findClassQualified(targetQual, targetName);
        if((!kernel || kernel->templateParams.empty()) && (!pipeline || !pipeline->isGpuPipeline || pipeline->templateParams.empty()))
            return;
        if(callKind == Expr::GpuKernelCallKind::VariantName && targetIdent->callTemplateArgs.empty())
            return;

        const Span<const TemplateParamDecl> targetTmplParams = kernel
            ? Span<const TemplateParamDecl>(kernel->templateParams.data(), kernel->templateParams.size())
            : Span<const TemplateParamDecl>(pipeline->templateParams.data(), pipeline->templateParams.size());

        MVector<TypeArg> chosenArgs(m_arena);
        if(!targetIdent->callTemplateArgs.empty()){
            chosenArgs.reserve(targetIdent->callTemplateArgs.size());
            for(const TypeArg& ta : targetIdent->callTemplateArgs)
                chosenArgs.push_back(ta);
        }
        else{
            MStringView deduceErr;
            if(!deduceGpuHostIntrinsicTemplateArgs(
                ownerClass,
                enclosingMethod,
                scope,
                callKind,
                kindDesc,
                callExpr,
                targetArgIdx,
                targetQual,
                targetName,
                kernel,
                pipeline,
                targetTmplParams,
                chosenArgs,
                deduceErr
            )){
                reportError(errors, targetIdent->span, deduceErr);
                ok = false;
                return;
            }
        }

        if(chosenArgs.empty())
            return;
        auto typeRefUsesOuterTmpl = [&](const auto& self, const TypeRef* tr, const u32 depth)noexcept -> b8{
            if(!tr || depth > 16u)
                return false;
            if(tr->templateArgs.empty() && !tr->isFuncType
                && (FindTemplateParam(ownerClass, &enclosingMethod, tr->name) != nullptr
                    || HasConstValueTemplateParam(ownerClass, &enclosingMethod, tr->name)))
                return true;
            for(const TypeArg& ta : tr->templateArgs){
                if(ta.type && self(self, ta.type, depth + 1u))
                    return true;
                if(ta.constantExpr && HasDependentConstTemplateParam(ta.constantExpr, ownerClass, &enclosingMethod))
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
        for(const TypeArg& ta : chosenArgs){
            if((ta.type && typeRefUsesOuterTmpl(typeRefUsesOuterTmpl, ta.type, 0u))
                || (ta.constantExpr && HasDependentConstTemplateParam(ta.constantExpr, ownerClass, &enclosingMethod)))
                return;
        }
        if(!findOrSynthesizeGpuTemplateInstantiation(
            kernel,
            pipeline,
            Span<const TypeArg>(chosenArgs.data(), chosenArgs.size()),
            targetIdent->span,
            errors
        )){
            ok = false;
        }
    };

    auto scanExpr = [&](const auto& selfExpr, const auto& selfStmt, const ClassDecl* ownerClass, const MethodDecl& enclosingMethod, Expr* e, MVector<ScopedVarInfo>& scope) -> void{
        if(!e)
            return;
        if(e->kind == ExprKind::Call)
            processCall(ownerClass, enclosingMethod, *e, Span<const ScopedVarInfo>(scope.data(), scope.size()));
        if(e->lhs) selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, e->lhs, scope);
        if(e->rhs) selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, e->rhs, scope);
        for(Expr* a : e->arguments)
            selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, a, scope);
        if(e->kind == ExprKind::Lambda && !e->lambdaBody.empty()){
            const usize savedScope = scope.size();
            for(const ParamDecl& lp : e->lambdaParams){
                ScopedVarInfo info;
                info.name = lp.name;
                info.type = lp.type;
                info.inferredTypeName = lp.type ? m_symbols.resolveBaseTypeName(lp.type->name) : MStringView{};
                info.mode = lp.mode;
                info.isParam = true;
                scope.push_back(info);
            }
            for(Stmt* ls : e->lambdaBody)
                selfStmt(selfStmt, selfExpr, ownerClass, enclosingMethod, ls, scope);
            scope.resize(savedScope);
        }
    };

    auto scanStmt = [&](const auto& selfStmt, const auto& selfExpr, const ClassDecl* ownerClass, const MethodDecl& enclosingMethod, Stmt* s, MVector<ScopedVarInfo>& scope) -> void{
        if(!s)
            return;
        const usize savedScope = scope.size();
        auto pushVar = [&](const MStringView varName, const TypeRef* varType, const Expr* initExpr, const b8 isConstVar){
            if(varName.empty())
                return;
            ScopedVarInfo info;
            info.name = varName;
            info.declStmt = s;
            info.isConst = isConstVar;
            if(varType && !varType->isAuto){
                info.type = varType;
                info.inferredTypeName = m_symbols.resolveBaseTypeName(varType->name);
            }
            else if(s->inferredAutoType){
                info.type = s->inferredAutoType;
                info.inferredTypeName = m_symbols.resolveBaseTypeName(s->inferredAutoType->name);
            }
            else if(initExpr){
                const TypeRef* infRef = inferExprTypeRef(ownerClass, &enclosingMethod, *initExpr, Span<const ScopedVarInfo>(scope.data(), scope.size()));
                info.type = infRef;
                info.inferredTypeName = infRef
                    ? m_symbols.resolveBaseTypeName(infRef->name)
                    : inferExprBaseType(ownerClass, &enclosingMethod, *initExpr, Span<const ScopedVarInfo>(scope.data(), scope.size()));
            }
            scope.push_back(info);
        };
        if(s->initStmt)
            selfStmt(selfStmt, selfExpr, ownerClass, enclosingMethod, s->initStmt, scope);
        selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, s->condition, scope);
        selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, s->stepExpr, scope);
        selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, s->expr, scope);
        selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, s->gpuCommandExpr, scope);
        selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, s->gpuForRangeExpr, scope);
        selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, s->gpuForIndirectBuf, scope);
        selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, s->gpuForIndirectOffset, scope);
        for(Expr* a : s->arguments)
            selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, a, scope);
        for(Stmt* is : s->gpuForInitStmts)
            selfStmt(selfStmt, selfExpr, ownerClass, enclosingMethod, is, scope);
        if(s->kind == StmtKind::VarDecl){
            const Expr* initExpr = s->expr ? s->expr : (s->isCtorInit && !s->arguments.empty() ? s->arguments[0] : nullptr);
            pushVar(s->name, s->varType, initExpr, s->isConst);
        }
        else if(s->kind == StmtKind::ForRange){
            pushVar(s->name, s->varType, nullptr, s->isConst);
        }
        for(Stmt* cs : s->statements)
            selfStmt(selfStmt, selfExpr, ownerClass, enclosingMethod, cs, scope);
        scope.resize(savedScope);
        const usize savedElse = scope.size();
        for(Stmt* es : s->elseStatements)
            selfStmt(selfStmt, selfExpr, ownerClass, enclosingMethod, es, scope);
        scope.resize(savedElse);
        for(const SwitchCase& sc : s->switchCases){
            const usize savedCase = scope.size();
            selfExpr(selfExpr, selfStmt, ownerClass, enclosingMethod, sc.matchExpr, scope);
            for(Stmt* cs : sc.statements)
                selfStmt(selfStmt, selfExpr, ownerClass, enclosingMethod, cs, scope);
            scope.resize(savedCase);
        }
    };

    auto scanCallable = [&](const ClassDecl* ownerClass, const MethodDecl& fn){
        if(fn.isImported || fn.isExtern || !fn.hasBody)
            return;
        MVector<ScopedVarInfo> scope(m_arena);
        scope.reserve(fn.params.size());
        for(const ParamDecl& p : fn.params){
            ScopedVarInfo info;
            info.name = p.name;
            info.type = p.type;
            info.inferredTypeName = p.type ? m_symbols.resolveBaseTypeName(p.type->name) : MStringView{};
            info.mode = p.mode;
            info.isParam = true;
            info.isConst = (p.mode == ParamPassingMode::In);
            scope.push_back(info);
        }
        for(Stmt* s : fn.body)
            scanStmt(scanStmt, scanExpr, ownerClass, fn, s, scope);
    };

    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn)
            scanCallable(nullptr, *fn);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern)
            continue;
        for(const MethodDecl* m : cls->methods){
            if(m)
                scanCallable(cls, *m);
        }
    }
    for(const MethodDecl* om : unit.outOfLineMethods){
        if(om)
            scanCallable(om->declaringClass, *om);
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
    return BuiltinTypeSemantics::IsNumericScalarType(baseCallee)
        || SymbolTable::IsSimdType(baseCallee)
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
    if(expr.scopeChain.size() >= 3u && !expr.lhs && !KeywordSemantics::IsThisKeyword(expr.text)){
        const usize n = expr.scopeChain.size();
        const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), n - 3u), expr.hasLeadingScope, m_arena);
        if(const EnumDecl* variantEnum = m_symbols.findGpuVariantEnumQualified(qual, expr.scopeChain[n - 3u], expr.scopeChain[n - 2u]))
            return variantEnum->name;
    }
    const MStringView resolvedRoot = m_symbols.resolveBaseTypeName(rootName);
    if(!resolvedRoot.empty() && m_symbols.isEnumType(resolvedRoot))
        return resolvedRoot;
    return {};
}

namespace __hidden_adhd_type_checker{

[[nodiscard]] const Expr* SubstituteAttrExpr(
    const Expr* const srcExpr,
    const Span<const TemplateParamDecl> subParams,
    const Span<const TypeArg> subArgs,
    MetaArena& arena
){
    if(!srcExpr)
        return nullptr;
    if(subParams.empty() || subArgs.empty())
        return srcExpr;

    const auto subTypeFn = [&](const TypeRef* const t) -> TypeRef*{
        return CloneTypeRef(arena, t);
    };
    const auto subConstFn = [&](const MStringView ident, Span<const MStringView>) -> Expr*{
        for(usize pi = 0u; pi < subParams.size() && pi < subArgs.size(); ++pi){
            if(subParams[pi].name == ident && subParams[pi].constValueType && subArgs[pi].constantExpr)
                return CloneExprAst(arena, *subArgs[pi].constantExpr);
        }
        return nullptr;
    };
    MVector<MStringView> emptyShadow(arena);
    return CloneExprAstWithSubstitution(arena, *srcExpr, subTypeFn, subConstFn, emptyShadow);
}

[[nodiscard]] b8 CheckAttrExprTemplateParamDependency(
    const Expr* const expr,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& errors,
    const SourceSpan span,
    const MStringView expectedKind,
    b8& outIsDependent
){
    if(!expr)
        return true;
    const auto walk = [&](const auto& self, const Expr* const e) -> b8{
        if(!e)
            return true;
        if(e->kind == ExprKind::Identifier){
            const TemplateParamDecl* tp = nullptr;
            if(enclosingMethod){
                for(const TemplateParamDecl& mtp : enclosingMethod->templateParams){
                    if(mtp.name == e->text){
                        tp = &mtp;
                        break;
                    }
                }
            }
            if(!tp && enclosingClass){
                for(const TemplateParamDecl& ctp : enclosingClass->templateParams){
                    if(ctp.name == e->text){
                        tp = &ctp;
                        break;
                    }
                }
            }
            if(tp){
                if(!tp->constValueType){
                    ReportAdhdDiagnostic(arena, errors, span, "named constant in shader stage or pipeline attribute must refer to a 'const' template parameter, not a template type parameter");
                    return false;
                }
                const TypeRef* unw = symbols.unwrapTypeAlias(tp->constValueType);
                const MStringView baseType = symbols.resolveBaseTypeName(unw ? unw->name : tp->constValueType->name);
                if(expectedKind == "int" && !BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
                    ReportAdhdDiagnostic(arena, errors, span, "named attribute constant must refer to a 'const' integer scalar");
                    return false;
                }
                if(expectedKind == "bool" && baseType != "b8"){
                    ReportAdhdDiagnostic(arena, errors, span, "named attribute constant must refer to a 'const b8'");
                    return false;
                }
                if(expectedKind == "float" && !BuiltinTypeSemantics::IsFloatScalarType(baseType) && !BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
                    ReportAdhdDiagnostic(arena, errors, span, "named attribute constant must refer to a numeric 'const' scalar");
                    return false;
                }
                outIsDependent = true;
                return true;
            }
        }
        if(!self(self, e->lhs) || !self(self, e->rhs))
            return false;
        for(const Expr* arg : e->arguments){
            if(!self(self, arg))
                return false;
        }
        for(const TypeArg& ta : e->callTemplateArgs){
            if(!self(self, ta.constantExpr))
                return false;
        }
        return true;
    };
    return walk(walk, expr);
}

} // namespace __hidden_adhd_type_checker


b8 TypeChecker::evaluateAttrIntExpr(
    const Expr* const attrExpr,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const Span<const TemplateParamDecl> subParams,
    const Span<const TypeArg> subArgs,
    const SourceSpan span,
    i64& outVal,
    b8& outDependent,
    MVector<ParseError>& errors
)const{
    outVal = 0;
    outDependent = false;
    const Expr* const expr = __hidden_adhd_type_checker::SubstituteAttrExpr(attrExpr, subParams, subArgs, m_arena);
    if(!expr){
        reportError(errors, span, "invalid constant integer expression in shader stage or pipeline attribute");
        return false;
    }
    if(!__hidden_adhd_type_checker::CheckAttrExprTemplateParamDependency(expr, enclosingClass, enclosingMethod, m_symbols, m_arena, errors, span, "int", outDependent))
        return false;
    if(outDependent)
        return true;
    if(IsBoolValuedConstExpr(expr, m_symbols)){
        reportError(errors, span, "expected integer constant expression in attribute, not 'b8'");
        return false;
    }
    if(!TryEvaluateExprConstant(expr, m_symbols, 0u, nullptr, outVal)){
        reportError(errors, span, "attribute constant expression must evaluate to a compile-time 'const' integer scalar");
        return false;
    }
    return true;
}

b8 TypeChecker::evaluateAttrBoolExpr(
    const Expr* const attrExpr,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const Span<const TemplateParamDecl> subParams,
    const Span<const TypeArg> subArgs,
    const SourceSpan span,
    b8& outVal,
    b8& outDependent,
    MVector<ParseError>& errors
)const{
    outVal = false;
    outDependent = false;
    const Expr* const expr = __hidden_adhd_type_checker::SubstituteAttrExpr(attrExpr, subParams, subArgs, m_arena);
    if(!expr){
        reportError(errors, span, "invalid constant boolean expression in pipeline attribute");
        return false;
    }
    if(!__hidden_adhd_type_checker::CheckAttrExprTemplateParamDependency(expr, enclosingClass, enclosingMethod, m_symbols, m_arena, errors, span, "bool", outDependent))
        return false;
    if(outDependent)
        return true;
    i64 evalVal = 0;
    if(!IsBoolValuedConstExpr(expr, m_symbols) || !TryEvaluateExprConstant(expr, m_symbols, 0u, nullptr, evalVal)){
        reportError(errors, span, "pipeline boolean attribute expression must evaluate to a compile-time 'b8' constant");
        return false;
    }
    outVal = (evalVal != 0);
    return true;
}

b8 TypeChecker::evaluateAttrFloatExpr(
    const Expr* const attrExpr,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const Span<const TemplateParamDecl> subParams,
    const Span<const TypeArg> subArgs,
    const SourceSpan span,
    f32& outVal,
    b8& outDependent,
    MVector<ParseError>& errors
)const{
    outVal = 0.0f;
    outDependent = false;
    const Expr* const expr = __hidden_adhd_type_checker::SubstituteAttrExpr(attrExpr, subParams, subArgs, m_arena);
    if(!expr){
        reportError(errors, span, "invalid constant floating-point expression in attribute");
        return false;
    }
    if(!__hidden_adhd_type_checker::CheckAttrExprTemplateParamDependency(expr, enclosingClass, enclosingMethod, m_symbols, m_arena, errors, span, "float", outDependent))
        return false;
    if(outDependent)
        return true;
    f64 evalVal = 0.0;
    if(!TryEvaluateFloatExprConstant(expr, m_symbols, 0u, evalVal) || !std::isfinite(evalVal)){
        reportError(errors, span, "attribute constant expression must evaluate to a finite numeric compile-time constant");
        return false;
    }
    outVal = static_cast<f32>(evalVal);
    if(!std::isfinite(outVal)){
        reportError(errors, span, "attribute constant expression overflowed finite 32-bit float range");
        return false;
    }
    return true;
}

b8 TypeChecker::evaluatePipelineStateExprs(
    GpuPipelineStateDesc& ps,
    const ClassDecl* const enclosingClass,
    const Span<const TemplateParamDecl> subParams,
    const Span<const TypeArg> subArgs,
    const SourceSpan span,
    const b8 allowDependent,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    const auto evalBoolField = [&](Expr*& exprNode, b8& outVal) -> void{
        if(!exprNode)
            return;
        b8 dep = false;
        b8 val = false;
        if(!evaluateAttrBoolExpr(exprNode, enclosingClass, nullptr, subParams, subArgs, span, val, dep, errors)){
            ok = false;
            return;
        }
        if(dep){
            if(!allowDependent){
                reportError(errors, span, "pipeline boolean attribute constant expression could not be resolved during template instantiation");
                ok = false;
            }
            return;
        }
        outVal = val;
        exprNode = nullptr;
    };
    const auto evalU32Field = [&](Expr*& exprNode, u32& outVal, const u32 minVal, const u32 maxVal, const MStringView msg) -> void{
        if(!exprNode)
            return;
        b8 dep = false;
        i64 val = 0;
        if(!evaluateAttrIntExpr(exprNode, enclosingClass, nullptr, subParams, subArgs, span, val, dep, errors)){
            ok = false;
            return;
        }
        if(dep){
            if(!allowDependent){
                reportError(errors, span, msg);
                ok = false;
            }
            return;
        }
        if(val < static_cast<i64>(minVal) || val > static_cast<i64>(maxVal)){
            reportError(errors, span, msg);
            ok = false;
            return;
        }
        outVal = static_cast<u32>(val);
        exprNode = nullptr;
    };
    const auto evalU8Field = [&](Expr*& exprNode, u8& outVal, const MStringView msg) -> void{
        if(!exprNode)
            return;
        u32 tmp = 0u;
        evalU32Field(exprNode, tmp, 0u, 0xFFu, msg);
        if(!exprNode)
            outVal = static_cast<u8>(tmp);
    };
    const auto evalI32Field = [&](Expr*& exprNode, i32& outVal, const MStringView msg) -> void{
        if(!exprNode)
            return;
        b8 dep = false;
        i64 val = 0;
        if(!evaluateAttrIntExpr(exprNode, enclosingClass, nullptr, subParams, subArgs, span, val, dep, errors)){
            ok = false;
            return;
        }
        if(dep){
            if(!allowDependent){
                reportError(errors, span, msg);
                ok = false;
            }
            return;
        }
        if(val < static_cast<i64>(Limit<i32>::s_Min) || val > static_cast<i64>(Limit<i32>::s_Max)){
            reportError(errors, span, msg);
            ok = false;
            return;
        }
        outVal = static_cast<i32>(val);
        exprNode = nullptr;
    };
    const auto evalF32Field = [&](Expr*& exprNode, f32& outVal, const MStringView msg) -> void{
        if(!exprNode)
            return;
        b8 dep = false;
        f32 val = 0.0f;
        if(!evaluateAttrFloatExpr(exprNode, enclosingClass, nullptr, subParams, subArgs, span, val, dep, errors)){
            ok = false;
            return;
        }
        if(dep){
            if(!allowDependent){
                reportError(errors, span, msg);
                ok = false;
            }
            return;
        }
        outVal = val;
        exprNode = nullptr;
    };

    evalU32Field(ps.patchControlPointsExpr, ps.patchControlPoints, 0u, 32u, "'[topology(\"PatchList\", patch_control_points = N)]' requires 1 <= N <= 32");
    evalBoolField(ps.frontCounterClockwiseExpr, ps.frontCounterClockwise);
    evalBoolField(ps.depthClipEnableExpr, ps.depthClipEnable);
    evalI32Field(ps.depthBiasExpr, ps.depthBias, "'raster(depth_bias = ...)' expects a signed 32-bit integer constant");
    evalF32Field(ps.depthBiasClampExpr, ps.depthBiasClamp, "'raster(depth_bias_clamp = ...)' expects a finite floating-point constant");
    evalF32Field(ps.slopeScaledDepthBiasExpr, ps.slopeScaledDepthBias, "'raster(slope_scaled_depth_bias = ...)' expects a finite floating-point constant");
    evalBoolField(ps.depthTestEnableExpr, ps.depthTestEnable);
    evalBoolField(ps.depthWriteEnableExpr, ps.depthWriteEnable);
    evalBoolField(ps.stencilEnableExpr, ps.stencilEnable);
    evalU8Field(ps.stencilReadMaskExpr, ps.stencilReadMask, "'stencil_read_mask' expects an integer constant 0..255");
    evalU8Field(ps.stencilWriteMaskExpr, ps.stencilWriteMask, "'stencil_write_mask' expects an integer constant 0..255");
    evalU8Field(ps.stencilRefValueExpr, ps.stencilRefValue, "'stencil_ref' expects an integer constant 0..255");
    evalBoolField(ps.dynamicStencilRefExpr, ps.dynamicStencilRef);
    evalBoolField(ps.alphaToCoverageEnableExpr, ps.alphaToCoverageEnable);

    if(ps.sampleCountExpr){
        b8 dep = false;
        i64 sc = 0;
        if(!evaluateAttrIntExpr(ps.sampleCountExpr, enclosingClass, nullptr, subParams, subArgs, span, sc, dep, errors))
            ok = false;
        else if(dep){
            if(!allowDependent){
                reportError(errors, span, "'[sample_count(N)]' expects one of 1, 2, 4, 8, or 16");
                ok = false;
            }
        }
        else if(sc != 1 && sc != 2 && sc != 4 && sc != 8 && sc != 16){
            reportError(errors, span, "'[sample_count(N)]' expects one of 1, 2, 4, 8, or 16");
            ok = false;
        }
        else{
            ps.sampleCount = static_cast<u32>(sc);
            ps.sampleCountExpr = nullptr;
        }
    }

    evalU32Field(ps.maxRecursionDepthExpr, ps.maxRecursionDepth, 1u, Limit<u32>::s_Max, "'ray_tracing(max_recursion_depth = ...)' must be >= 1");
    evalBoolField(ps.allowOpacityMicromapsExpr, ps.allowOpacityMicromaps);
    evalBoolField(ps.allowClusterAccelerationStructuresExpr, ps.allowClusterAccelerationStructures);
    evalBoolField(ps.allowSpheresExpr, ps.allowSpheres);
    evalBoolField(ps.allowLinearSweptSpheresExpr, ps.allowLinearSweptSpheres);

    b8 seenResolvedA2C = false;
    b8 resolvedA2C = false;
    b8 anyPendingA2CExpr = false;
    for(usize bi = 0u; bi < ps.blendTargets.size(); ++bi){
        GpuPipelineBlendTargetState& bt = ps.blendTargets[bi];
        evalU32Field(bt.targetIndexExpr, bt.targetIndex, 0u, 7u, "'blend(target = ...)' expects integer 0..7");
        evalBoolField(bt.blendEnableExpr, bt.blendEnable);
        if(bt.hasAlphaToCoverageEnable){
            evalBoolField(bt.alphaToCoverageEnableExpr, bt.alphaToCoverageEnable);
            if(bt.alphaToCoverageEnableExpr){
                anyPendingA2CExpr = true;
            }
            else if(seenResolvedA2C && resolvedA2C != bt.alphaToCoverageEnable){
                reportError(errors, span, "conflicting 'alpha_to_coverage' values across '[blend(...)]' attributes");
                ok = false;
            }
            else{
                seenResolvedA2C = true;
                resolvedA2C = bt.alphaToCoverageEnable;
            }
        }
    }
    if(seenResolvedA2C && !anyPendingA2CExpr){
        ps.alphaToCoverageEnable = resolvedA2C;
        ps.alphaToCoverageEnableExpr = nullptr;
    }
    for(usize bi = 0u; bi < ps.blendTargets.size(); ++bi){
        if(ps.blendTargets[bi].targetIndexExpr)
            continue;
        for(usize bj = 0u; bj < bi; ++bj){
            if(!ps.blendTargets[bj].targetIndexExpr && ps.blendTargets[bj].targetIndex == ps.blendTargets[bi].targetIndex){
                reportError(errors, span, "duplicate '[blend(target = ...)]' render target index on the same pipeline");
                ok = false;
                break;
            }
        }
    }

    for(GpuPipelineRayHitGroupState& hg : ps.rayHitGroups){
        evalBoolField(hg.closestHitExpr, hg.hasClosestHit);
        evalBoolField(hg.anyHitExpr, hg.hasAnyHit);
        evalBoolField(hg.intersectionExpr, hg.hasIntersection);
    }

    return ok;
}

b8 TypeChecker::canonicalizeGpuTemplateArgs(
    MVector<TypeArg>& args,
    const Span<const TemplateParamDecl> tmplParams,
    const SourceSpan span,
    MVector<ParseError>& errors
)const{
    (void)span;
    (void)errors;
    const auto canonicalizeConstExpr = [&](const Expr* const srcExpr, const TypeRef* const expectedConstType) -> Expr*{
        if(!srcExpr)
            return nullptr;
        if(IsValidScopedEnumTemplateArg(srcExpr, m_symbols))
            return CloneExprAst(m_arena, *srcExpr);
        i64 evalVal = 0;
        if(!TryEvaluateExprConstant(srcExpr, m_symbols, 0u, nullptr, evalVal))
            return CloneExprAst(m_arena, *srcExpr);
        b8 isBool = false;
        if(expectedConstType){
            const TypeRef* unw = m_symbols.unwrapTypeAlias(expectedConstType);
            const MStringView base = m_symbols.resolveBaseTypeName(unw ? unw->name : expectedConstType->name);
            isBool = (base == "b8");
        }
        else{
            isBool = IsBoolValuedConstExpr(srcExpr, m_symbols);
        }
        if(isBool){
            Expr* be = AllocateAstNode<Expr>(m_arena);
            be->kind = ExprKind::BoolLiteral;
            be->text = (evalVal != 0) ? MStringView("true") : MStringView("false");
            be->span = srcExpr->span;
            return be;
        }
        if(evalVal < 0){
            Expr* lit = AllocateAstNode<Expr>(m_arena);
            lit->kind = ExprKind::IntegerLiteral;
            MString buf(m_arena);
            AppendUnsignedDecimal(buf, static_cast<u64>(0u - static_cast<u64>(evalVal)));
            lit->text = InternArenaString(m_arena, MStringView(buf.data(), buf.size()));
            lit->span = srcExpr->span;
            Expr* neg = AllocateAstNode<Expr>(m_arena);
            neg->kind = ExprKind::Unary;
            neg->op = TokenType::Minus;
            neg->lhs = lit;
            neg->span = srcExpr->span;
            return neg;
        }
        Expr* lit = AllocateAstNode<Expr>(m_arena);
        lit->kind = ExprKind::IntegerLiteral;
        MString buf(m_arena);
        AppendUnsignedDecimal(buf, static_cast<u64>(evalVal));
        lit->text = InternArenaString(m_arena, MStringView(buf.data(), buf.size()));
        lit->span = srcExpr->span;
        return lit;
    };

    const auto canonicalizeType = [&](const auto& self, const TypeRef* const tr, const u32 depth) -> TypeRef*{
        if(!tr || depth > 16u)
            return nullptr;
        const TypeRef* effective = tr;
        if(const TypeRef* unw = m_symbols.unwrapTypeAlias(tr))
            effective = unw;
        TypeRef* cloned = CloneTypeRef(m_arena, effective);
        if(!cloned)
            return nullptr;
        for(TypeArg& nested : cloned->templateArgs){
            if(nested.type)
                nested.type = self(self, nested.type, depth + 1u);
            else if(nested.constantExpr)
                nested.constantExpr = canonicalizeConstExpr(nested.constantExpr, nullptr);
        }
        if(cloned->isFuncType){
            if(cloned->funcReturnType)
                cloned->funcReturnType = self(self, cloned->funcReturnType, depth + 1u);
            for(FuncParamType& fp : cloned->funcParams){
                if(fp.type)
                    fp.type = self(self, fp.type, depth + 1u);
            }
        }
        return cloned;
    };

    for(usize i = 0u; i < args.size(); ++i){
        TypeArg& ta = args[i];
        const TypeRef* expectedConstType = (i < tmplParams.size()) ? tmplParams[i].constValueType : nullptr;
        if(expectedConstType && ta.type)
            (void)NormalizeConstantTemplateArg(ta, m_arena, nullptr, nullptr, m_symbols);
        if(ta.type)
            ta.type = canonicalizeType(canonicalizeType, ta.type, 0u);
        else if(ta.constantExpr)
            ta.constantExpr = canonicalizeConstExpr(ta.constantExpr, expectedConstType);
    }
    return true;
}

b8 TypeChecker::concretizeGpuTemplateInstantiation(
    TranslationUnit& unit,
    GpuTemplateInstantiation& inst,
    MethodDecl* const kernel,
    ClassDecl* const pipeline,
    MVector<MString>* const localResolvedVirtualNames,
    MVector<ParseError>& errors
){
    b8 ok = true;
    const Span<const TemplateParamDecl> tmplParams = kernel
        ? Span<const TemplateParamDecl>(kernel->templateParams.data(), kernel->templateParams.size())
        : Span<const TemplateParamDecl>(pipeline->templateParams.data(), pipeline->templateParams.size());
    const Span<const TypeArg> instArgs(inst.templateArgs.data(), inst.templateArgs.size());
    const MStringView effectiveVirtualPath = inst.isImported ? inst.importedSourceFile : unit.shaderVirtualFilePath;

    const auto substituteTypeForInst = [&](const TypeRef* const srcType) -> TypeRef*{
        if(!srcType)
            return nullptr;
        TypeRef* cloned = CloneTypeRef(m_arena, srcType);
        const TypeRef* sub = m_symbols.substituteTypeParams(*cloned, tmplParams, instArgs);
        return sub ? CloneTypeRef(m_arena, sub) : cloned;
    };

    const auto substituteNumThreadsForInst = [&](
        const Array<MStringView, 3u>& srcDims,
        const Array<Expr*, 3u>& srcExprs,
        const SourceSpan errSpan,
        Array<MStringView, 3u>& outDims,
        Array<Expr*, 3u>& outExprs,
        Array<u32, 3u>& outResolvedDims,
        b8& outAllKnown
    ) -> b8{
        outDims = srcDims;
        outExprs = Array<Expr*, 3u>{};
        outResolvedDims = Array<u32, 3u>{ 1u, 1u, 1u };
        outAllKnown = true;
        b8 dimsOk = true;
        for(usize d = 0u; d < 3u; ++d){
            const Expr* const dimExpr = srcExprs[d];
            if(!dimExpr)
                continue;
            i64 evalVal = 0;
            b8 dep = false;
            if(!evaluateAttrIntExpr(dimExpr, pipeline, kernel, tmplParams, instArgs, errSpan, evalVal, dep, errors)){
                dimsOk = false;
                outAllKnown = false;
                continue;
            }
            if(dep || evalVal <= 0){
                reportError(errors, errSpan, "threadgroup dimension must be a positive integer >= 1");
                dimsOk = false;
                outAllKnown = false;
                continue;
            }
            outResolvedDims[d] = static_cast<u32>(evalVal);
            MString buf(m_arena);
            AppendUnsignedDecimal(buf, static_cast<u64>(evalVal));
            outDims[d] = InternArenaString(m_arena, MStringView(buf.data(), buf.size()));
            Expr* lit = AllocateAstNode<Expr>(m_arena);
            lit->kind = ExprKind::IntegerLiteral;
            lit->text = outDims[d];
            lit->span = errSpan;
            outExprs[d] = lit;
        }
        return dimsOk;
    };

    const auto substituteIntAttrTextForInst = [&](
        const Expr* const srcExpr,
        const MStringView srcText,
        const SourceSpan errSpan,
        Expr*& outExpr
    ) -> MStringView{
        outExpr = nullptr;
        if(!srcExpr)
            return srcText;
        i64 evalVal = 0;
        b8 dep = false;
        if(!evaluateAttrIntExpr(srcExpr, pipeline, kernel, tmplParams, instArgs, errSpan, evalVal, dep, errors)){
            ok = false;
            return srcText;
        }
        if(dep || evalVal <= 0){
            reportError(errors, errSpan, "shader stage attribute constant template parameter must evaluate to a positive integer >= 1");
            ok = false;
            return srcText;
        }
        MString buf(m_arena);
        AppendUnsignedDecimal(buf, static_cast<u64>(evalVal));
        const MStringView text = InternArenaString(m_arena, MStringView(buf.data(), buf.size()));
        Expr* lit = AllocateAstNode<Expr>(m_arena);
        lit->kind = ExprKind::IntegerLiteral;
        lit->text = text;
        lit->span = errSpan;
        outExpr = lit;
        return text;
    };

    const auto substituteFloatAttrTextForInst = [&](
        const Expr* const srcExpr,
        const MStringView srcText,
        const SourceSpan errSpan,
        Expr*& outExpr
    ) -> MStringView{
        outExpr = nullptr;
        if(!srcExpr)
            return srcText;
        f32 evalVal = 0.0f;
        b8 dep = false;
        if(!evaluateAttrFloatExpr(srcExpr, pipeline, kernel, tmplParams, instArgs, errSpan, evalVal, dep, errors)){
            ok = false;
            return srcText;
        }
        if(dep || evalVal <= 0.0f){
            reportError(errors, errSpan, "shader stage attribute constant template parameter must evaluate to a positive float > 0.0");
            ok = false;
            return srcText;
        }
        char buf[64];
        const int n = std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(evalVal));
        if(n <= 0)
            return srcText;
        const MStringView text = InternArenaString(m_arena, MStringView(buf, static_cast<usize>(n)));
        Expr* lit = AllocateAstNode<Expr>(m_arena);
        lit->kind = ExprKind::FloatLiteral;
        lit->text = text;
        lit->span = errSpan;
        outExpr = lit;
        return text;
    };

    const auto cloneMethodForGpuInst = [&](
        const MethodDecl& orig,
        const ClassDecl* const concreteOwner,
        const MStringView newName,
        const b8 overrideImported,
        const MStringView overrideImportedSourceFile
    ) -> MethodDecl*{
        MethodDecl* cm = AllocateAstNode<MethodDecl>(m_arena);
        cm->declaringClass = concreteOwner;
        cm->access = orig.access;
        cm->ownerClassName = concreteOwner ? concreteOwner->name : MStringView{};
        cm->returnType = substituteTypeForInst(orig.returnType);
        cm->name = newName;
        cm->params.reserve(orig.params.size());
        for(const ParamDecl& p : orig.params){
            ParamDecl cp = p;
            cp.type = substituteTypeForInst(p.type);
            cm->params.push_back(cp);
        }
        cm->body.reserve(orig.body.size());
        {
            const auto subTypeFn = [&](const TypeRef* const t) -> TypeRef*{
                return substituteTypeForInst(t);
            };
            const auto subConstFn = [&](const MStringView ident, Span<const MStringView> shadowedLocals) -> Expr*{
                if(ident.empty())
                    return nullptr;
                for(const MStringView shadowed : shadowedLocals){
                    if(shadowed == ident)
                        return nullptr;
                }
                for(usize pi = 0u; pi < tmplParams.size() && pi < instArgs.size(); ++pi){
                    if(tmplParams[pi].name == ident && tmplParams[pi].constValueType && instArgs[pi].constantExpr)
                        return CloneExprAst(m_arena, *instArgs[pi].constantExpr);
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
        cm->shaderDefines.reserve(orig.shaderDefines.size());
        for(const ShaderDefineAxis& sd : orig.shaderDefines)
            cm->shaderDefines.push_back(sd);
        cm->numThreads = orig.numThreads;
        cm->resolvedNumThreads = orig.resolvedNumThreads;
        cm->hasResolvedNumThreads = orig.hasResolvedNumThreads;
        cm->numThreadExprs = orig.numThreadExprs;
        cm->hasNumThreads = orig.hasNumThreads;
        cm->waveSizeText = orig.waveSizeText;
        cm->waveSizeExpr = orig.waveSizeExpr;
        cm->waveSize = orig.waveSize;
        cm->hasWaveSize = orig.hasWaveSize;
        cm->outputControlPointsExpr = orig.outputControlPointsExpr;
        cm->maxTessFactorExpr = orig.maxTessFactorExpr;
        cm->maxVertexCountExpr = orig.maxVertexCountExpr;
        cm->geometryInstanceCountExpr = orig.geometryInstanceCountExpr;
        cm->hasShaderOpt = orig.hasShaderOpt;
        cm->isGpuKernel = orig.isGpuKernel;
        cm->isGpuForKernel = orig.isGpuForKernel;
        cm->hasGpuCpuThreshold = orig.hasGpuCpuThreshold;
        cm->gpuCpuThresholdParallel = orig.gpuCpuThresholdParallel;
        if(orig.gpuCpuThresholdExpr){
            const auto subTypeFn = [&](const TypeRef* const t) -> TypeRef*{
                return substituteTypeForInst(t);
            };
            const auto subConstFn = [&](const MStringView ident, Span<const MStringView>) -> Expr*{
                if(ident.empty())
                    return nullptr;
                for(usize pi = 0u; pi < tmplParams.size() && pi < instArgs.size(); ++pi){
                    if(tmplParams[pi].name == ident && tmplParams[pi].constValueType && instArgs[pi].constantExpr)
                        return CloneExprAst(m_arena, *instArgs[pi].constantExpr);
                }
                return nullptr;
            };
            MVector<MStringView> emptyShadow(m_arena);
            cm->gpuCpuThresholdExpr = CloneExprAstWithSubstitution(m_arena, *orig.gpuCpuThresholdExpr, subTypeFn, subConstFn, emptyShadow);
        }
        cm->noParamSpill = orig.noParamSpill;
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

    if(kernel){
        inst.templateKernel = kernel;
        MethodDecl* concrete = cloneMethodForGpuInst(*kernel, nullptr, inst.mangledEntryBase, inst.isImported, inst.importedSourceFile);
        if(inst.hasShaderOpt){
            concrete->hasShaderOpt = true;
            concrete->shaderOptLevel = inst.shaderOptLevel;
        }
        const MString assetName = ShaderMetadataExtractor::ResolveGpuTemplateKernelAssetName(
            inst.shaderCustomName,
            inst.mangledEntryBase,
            effectiveVirtualPath,
            m_arena
        );
        concrete->shaderCustomName = InternArenaString(m_arena, MStringView(assetName.data(), assetName.size()));
        if(!inst.isImported && localResolvedVirtualNames){
            for(const MString& existing : *localResolvedVirtualNames){
                if(existing == assetName){
                    reportError(errors, inst.span, "duplicate resolved shader virtual name from 'gpu_instantiate'");
                    ok = false;
                    break;
                }
            }
            localResolvedVirtualNames->push_back(MString(assetName.data(), assetName.size(), m_arena));
        }
        if(concrete->hasNumThreads){
            Array<MStringView, 3u> subDims{};
            Array<Expr*, 3u> subExprs{};
            Array<u32, 3u> subResolvedDims{ 1u, 1u, 1u };
            b8 subAllKnown = false;
            if(!substituteNumThreadsForInst(kernel->numThreads, kernel->numThreadExprs, inst.span, subDims, subExprs, subResolvedDims, subAllKnown))
                ok = false;
            concrete->numThreads = subDims;
            concrete->numThreadExprs = subExprs;
            if(!validateThreadgroupDimensions(concrete->numThreadExprs, inst.span, errors, nullptr, concrete, &concrete->resolvedNumThreads, &concrete->hasResolvedNumThreads))
                ok = false;
        }
        if(concrete->hasWaveSize){
            concrete->waveSizeText = substituteIntAttrTextForInst(kernel->waveSizeExpr, kernel->waveSizeText, inst.span, concrete->waveSizeExpr);
            if(!validateWaveSizeAttribute(concrete->waveSizeExpr, inst.span, concrete->waveSize, errors))
                ok = false;
        }
        for(const ParamDecl& cp : concrete->params){
            if(!cp.type)
                continue;
            MStringView gpuParamErr;
            if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*cp.type, cp.mode, m_symbols, gpuParamErr)){
                reportError(errors, inst.span, gpuParamErr);
                ok = false;
            }
        }
        inst.concreteKernel = concrete;
    }
    else if(pipeline){
        inst.templatePipeline = pipeline;
        ClassDecl* concrete = AllocateAstNode<ClassDecl>(m_arena);
        concrete->name = inst.mangledEntryBase;
        concrete->span = pipeline->span;
        concrete->cppNamespace = pipeline->cppNamespace;
        concrete->importedTopInclude = pipeline->importedTopInclude;
        concrete->importedSourceFile = inst.importedSourceFile;
        concrete->shaderOptLevel = pipeline->shaderOptLevel;
        concrete->hasShaderOpt = pipeline->hasShaderOpt;
        concrete->isImported = inst.isImported;
        concrete->isGpuPipeline = true;
        concrete->hasGpuCpuThreshold = pipeline->hasGpuCpuThreshold;
        concrete->gpuCpuThresholdParallel = pipeline->gpuCpuThresholdParallel;
        if(pipeline->gpuCpuThresholdExpr){
            const auto subTypeFn = [&](const TypeRef* const t) -> TypeRef*{
                return substituteTypeForInst(t);
            };
            const auto subConstFn = [&](const MStringView ident, Span<const MStringView>) -> Expr*{
                if(ident.empty())
                    return nullptr;
                for(usize pi = 0u; pi < tmplParams.size() && pi < instArgs.size(); ++pi){
                    if(tmplParams[pi].name == ident && tmplParams[pi].constValueType && instArgs[pi].constantExpr)
                        return CloneExprAst(m_arena, *instArgs[pi].constantExpr);
                }
                return nullptr;
            };
            MVector<MStringView> emptyShadow(m_arena);
            concrete->gpuCpuThresholdExpr = CloneExprAstWithSubstitution(m_arena, *pipeline->gpuCpuThresholdExpr, subTypeFn, subConstFn, emptyShadow);
        }
        concrete->noParamSpill = pipeline->noParamSpill;
        const auto cloneSubAttrExpr = [&](const Expr* const srcExpr) -> Expr*{
            if(!srcExpr)
                return nullptr;
            const auto subTypeFn = [&](const TypeRef* const t) -> TypeRef*{
                return substituteTypeForInst(t);
            };
            const auto subConstFn = [&](const MStringView ident, Span<const MStringView>) -> Expr*{
                if(ident.empty())
                    return nullptr;
                for(usize pi = 0u; pi < tmplParams.size() && pi < instArgs.size(); ++pi){
                    if(tmplParams[pi].name == ident && tmplParams[pi].constValueType && instArgs[pi].constantExpr)
                        return CloneExprAst(m_arena, *instArgs[pi].constantExpr);
                }
                return nullptr;
            };
            MVector<MStringView> emptyShadow(m_arena);
            return CloneExprAstWithSubstitution(m_arena, *srcExpr, subTypeFn, subConstFn, emptyShadow);
        };
        concrete->pipelineState.hasTopology = pipeline->pipelineState.hasTopology;
        concrete->pipelineState.primitiveType = pipeline->pipelineState.primitiveType;
        concrete->pipelineState.patchControlPoints = pipeline->pipelineState.patchControlPoints;
        concrete->pipelineState.patchControlPointsExpr = cloneSubAttrExpr(pipeline->pipelineState.patchControlPointsExpr);
        concrete->pipelineState.hasRaster = pipeline->pipelineState.hasRaster;
        concrete->pipelineState.fillMode = pipeline->pipelineState.fillMode;
        concrete->pipelineState.cullMode = pipeline->pipelineState.cullMode;
        concrete->pipelineState.frontCounterClockwise = pipeline->pipelineState.frontCounterClockwise;
        concrete->pipelineState.depthClipEnable = pipeline->pipelineState.depthClipEnable;
        concrete->pipelineState.depthBias = pipeline->pipelineState.depthBias;
        concrete->pipelineState.depthBiasClamp = pipeline->pipelineState.depthBiasClamp;
        concrete->pipelineState.slopeScaledDepthBias = pipeline->pipelineState.slopeScaledDepthBias;
        concrete->pipelineState.frontCounterClockwiseExpr = cloneSubAttrExpr(pipeline->pipelineState.frontCounterClockwiseExpr);
        concrete->pipelineState.depthClipEnableExpr = cloneSubAttrExpr(pipeline->pipelineState.depthClipEnableExpr);
        concrete->pipelineState.depthBiasExpr = cloneSubAttrExpr(pipeline->pipelineState.depthBiasExpr);
        concrete->pipelineState.depthBiasClampExpr = cloneSubAttrExpr(pipeline->pipelineState.depthBiasClampExpr);
        concrete->pipelineState.slopeScaledDepthBiasExpr = cloneSubAttrExpr(pipeline->pipelineState.slopeScaledDepthBiasExpr);
        concrete->pipelineState.hasDepthStencil = pipeline->pipelineState.hasDepthStencil;
        concrete->pipelineState.depthTestEnable = pipeline->pipelineState.depthTestEnable;
        concrete->pipelineState.depthWriteEnable = pipeline->pipelineState.depthWriteEnable;
        concrete->pipelineState.depthFunc = pipeline->pipelineState.depthFunc;
        concrete->pipelineState.stencilEnable = pipeline->pipelineState.stencilEnable;
        concrete->pipelineState.stencilReadMask = pipeline->pipelineState.stencilReadMask;
        concrete->pipelineState.stencilWriteMask = pipeline->pipelineState.stencilWriteMask;
        concrete->pipelineState.stencilRefValue = pipeline->pipelineState.stencilRefValue;
        concrete->pipelineState.dynamicStencilRef = pipeline->pipelineState.dynamicStencilRef;
        concrete->pipelineState.depthTestEnableExpr = cloneSubAttrExpr(pipeline->pipelineState.depthTestEnableExpr);
        concrete->pipelineState.depthWriteEnableExpr = cloneSubAttrExpr(pipeline->pipelineState.depthWriteEnableExpr);
        concrete->pipelineState.stencilEnableExpr = cloneSubAttrExpr(pipeline->pipelineState.stencilEnableExpr);
        concrete->pipelineState.stencilReadMaskExpr = cloneSubAttrExpr(pipeline->pipelineState.stencilReadMaskExpr);
        concrete->pipelineState.stencilWriteMaskExpr = cloneSubAttrExpr(pipeline->pipelineState.stencilWriteMaskExpr);
        concrete->pipelineState.stencilRefValueExpr = cloneSubAttrExpr(pipeline->pipelineState.stencilRefValueExpr);
        concrete->pipelineState.dynamicStencilRefExpr = cloneSubAttrExpr(pipeline->pipelineState.dynamicStencilRefExpr);
        concrete->pipelineState.frontFaceStencil = pipeline->pipelineState.frontFaceStencil;
        concrete->pipelineState.backFaceStencil = pipeline->pipelineState.backFaceStencil;
        concrete->pipelineState.hasBlend = pipeline->pipelineState.hasBlend;
        concrete->pipelineState.alphaToCoverageEnable = pipeline->pipelineState.alphaToCoverageEnable;
        concrete->pipelineState.alphaToCoverageEnableExpr = cloneSubAttrExpr(pipeline->pipelineState.alphaToCoverageEnableExpr);
        concrete->pipelineState.blendTargets.reserve(pipeline->pipelineState.blendTargets.size());
        for(const GpuPipelineBlendTargetState& bt : pipeline->pipelineState.blendTargets){
            GpuPipelineBlendTargetState btCopy = bt;
            btCopy.targetIndexExpr = cloneSubAttrExpr(bt.targetIndexExpr);
            btCopy.blendEnableExpr = cloneSubAttrExpr(bt.blendEnableExpr);
            btCopy.alphaToCoverageEnableExpr = cloneSubAttrExpr(bt.alphaToCoverageEnableExpr);
            concrete->pipelineState.blendTargets.push_back(btCopy);
        }
        concrete->pipelineState.hasDeclaredFramebufferInfo = pipeline->pipelineState.hasDeclaredFramebufferInfo;
        concrete->pipelineState.hasRtFormats = pipeline->pipelineState.hasRtFormats;
        concrete->pipelineState.rtFormats.reserve(pipeline->pipelineState.rtFormats.size());
        for(const MStringView fmt : pipeline->pipelineState.rtFormats)
            concrete->pipelineState.rtFormats.push_back(fmt);
        concrete->pipelineState.hasDepthFormat = pipeline->pipelineState.hasDepthFormat;
        concrete->pipelineState.depthFormat = pipeline->pipelineState.depthFormat;
        concrete->pipelineState.hasSampleCount = pipeline->pipelineState.hasSampleCount;
        concrete->pipelineState.sampleCount = pipeline->pipelineState.sampleCount;
        concrete->pipelineState.sampleCountExpr = cloneSubAttrExpr(pipeline->pipelineState.sampleCountExpr);
        concrete->pipelineState.hasRayTracing = pipeline->pipelineState.hasRayTracing;
        concrete->pipelineState.maxPayloadSize = pipeline->pipelineState.maxPayloadSize;
        concrete->pipelineState.maxAttributeSize = pipeline->pipelineState.maxAttributeSize;
        concrete->pipelineState.maxRecursionDepth = pipeline->pipelineState.maxRecursionDepth;
        concrete->pipelineState.allowOpacityMicromaps = pipeline->pipelineState.allowOpacityMicromaps;
        concrete->pipelineState.allowClusterAccelerationStructures = pipeline->pipelineState.allowClusterAccelerationStructures;
        concrete->pipelineState.allowSpheres = pipeline->pipelineState.allowSpheres;
        concrete->pipelineState.allowLinearSweptSpheres = pipeline->pipelineState.allowLinearSweptSpheres;
        concrete->pipelineState.maxRecursionDepthExpr = cloneSubAttrExpr(pipeline->pipelineState.maxRecursionDepthExpr);
        concrete->pipelineState.allowOpacityMicromapsExpr = cloneSubAttrExpr(pipeline->pipelineState.allowOpacityMicromapsExpr);
        concrete->pipelineState.allowClusterAccelerationStructuresExpr = cloneSubAttrExpr(pipeline->pipelineState.allowClusterAccelerationStructuresExpr);
        concrete->pipelineState.allowSpheresExpr = cloneSubAttrExpr(pipeline->pipelineState.allowSpheresExpr);
        concrete->pipelineState.allowLinearSweptSpheresExpr = cloneSubAttrExpr(pipeline->pipelineState.allowLinearSweptSpheresExpr);
        concrete->pipelineState.rayHitGroups.reserve(pipeline->pipelineState.rayHitGroups.size());
        for(const GpuPipelineRayHitGroupState& hg : pipeline->pipelineState.rayHitGroups){
            GpuPipelineRayHitGroupState hgCopy = hg;
            hgCopy.closestHitExpr = cloneSubAttrExpr(hg.closestHitExpr);
            hgCopy.anyHitExpr = cloneSubAttrExpr(hg.anyHitExpr);
            hgCopy.intersectionExpr = cloneSubAttrExpr(hg.intersectionExpr);
            concrete->pipelineState.rayHitGroups.push_back(hgCopy);
        }
        concrete->shaderDefines.reserve(pipeline->shaderDefines.size());
        for(const ShaderDefineAxis& sd : pipeline->shaderDefines)
            concrete->shaderDefines.push_back(sd);
        concrete->borrowedStages.reserve(pipeline->borrowedStages.size());
        for(const ClassDecl::GpuPipelineStageBorrow& borrow : pipeline->borrowedStages)
            concrete->borrowedStages.push_back(borrow);

        concrete->methods.reserve(pipeline->methods.size());
        for(const MethodDecl* origM : pipeline->methods){
            if(!origM)
                continue;
            MethodDecl* cm = cloneMethodForGpuInst(*origM, concrete, origM->name, inst.isImported, inst.importedSourceFile);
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
                    cm->outputControlPointsExpr = nullptr;
                    cm->patchConstantFunc = {};
                }
            }
            if(inst.hasShaderOpt && !origM->hasShaderOpt){
                cm->hasShaderOpt = true;
                cm->shaderOptLevel = inst.shaderOptLevel;
            }
            if(cm->access == AccessSpecifier::Public && !cm->isConstructor && !cm->isDestructor && !cm->isOperator && cm->hasBody){
                const MString stageAssetName = ShaderMetadataExtractor::ResolveGpuTemplatePipelineStageAssetName(
                    inst.shaderCustomName,
                    inst.mangledEntryBase,
                    origM->name,
                    effectiveVirtualPath,
                    m_arena
                );
                cm->shaderCustomName = InternArenaString(m_arena, MStringView(stageAssetName.data(), stageAssetName.size()));
                if(!inst.isImported && localResolvedVirtualNames){
                    for(const MString& existing : *localResolvedVirtualNames){
                        if(existing == stageAssetName){
                            reportError(errors, inst.span, "duplicate resolved shader virtual name across 'gpu_instantiate' stages");
                            ok = false;
                            break;
                        }
                    }
                    localResolvedVirtualNames->push_back(MString(stageAssetName.data(), stageAssetName.size(), m_arena));
                }
                if(cm->hasNumThreads){
                    Array<MStringView, 3u> subDims{};
                    Array<Expr*, 3u> subExprs{};
                    Array<u32, 3u> subResolvedDims{ 1u, 1u, 1u };
                    b8 subAllKnown = false;
                    if(!substituteNumThreadsForInst(origM->numThreads, origM->numThreadExprs, inst.span, subDims, subExprs, subResolvedDims, subAllKnown))
                        ok = false;
                    cm->numThreads = subDims;
                    cm->numThreadExprs = subExprs;
                    if(!validateThreadgroupDimensions(cm->numThreadExprs, inst.span, errors, concrete, cm, &cm->resolvedNumThreads, &cm->hasResolvedNumThreads))
                        ok = false;
                }
                if(cm->hasWaveSize){
                    cm->waveSizeText = substituteIntAttrTextForInst(origM->waveSizeExpr, origM->waveSizeText, inst.span, cm->waveSizeExpr);
                    if(!validateWaveSizeAttribute(cm->waveSizeExpr, inst.span, cm->waveSize, errors))
                        ok = false;
                }
                cm->outputControlPointsText = substituteIntAttrTextForInst(origM->outputControlPointsExpr, origM->outputControlPointsText, inst.span, cm->outputControlPointsExpr);
                cm->maxTessFactorText = substituteFloatAttrTextForInst(origM->maxTessFactorExpr, origM->maxTessFactorText, inst.span, cm->maxTessFactorExpr);
                cm->maxVertexCountText = substituteIntAttrTextForInst(origM->maxVertexCountExpr, origM->maxVertexCountText, inst.span, cm->maxVertexCountExpr);
                cm->geometryInstanceCountText = substituteIntAttrTextForInst(origM->geometryInstanceCountExpr, origM->geometryInstanceCountText, inst.span, cm->geometryInstanceCountExpr);
            }
            concrete->methods.push_back(cm);
        }

        prepareGpuPipelineStageIoParams(*concrete);
        if(!concrete->borrowedStages.empty()){
            MVector<const ClassDecl*> visitingConcrete(m_arena);
            if(!resolveGpuPipelineBorrowedStages(*concrete, errors, visitingConcrete))
                ok = false;
        }

        const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(*concrete);
        for(MethodDecl* cm : concrete->methods){
            const b8 isPublicStage = cm && cm->access == AccessSpecifier::Public && !cm->isConstructor && !cm->isDestructor && !cm->isOperator;
            const b8 isPatchConst = cm && (cm == patchConstMethod);
            if(!isPublicStage && !isPatchConst)
                continue;
            if(isPublicStage && !validateTessAndGeometryMethodAttrs(concrete, *cm, cm->name, inst.span, errors))
                ok = false;
            for(usize pi = 0u; pi < cm->params.size(); ++pi){
                ParamDecl& cp = cm->params[pi];
                if(!validateGpuPipelineStageParamAttribute(*concrete, *cm, cp, inst.span, errors))
                    ok = false;
                if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*concrete, *cm, pi, cp, m_symbols) || !cp.type)
                    continue;
                MStringView gpuParamErr;
                if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*cp.type, cp.mode, m_symbols, gpuParamErr)){
                    reportError(errors, inst.span, gpuParamErr);
                    ok = false;
                }
            }
        }

        if(!validateGpuPipelineGraphicsChain(*concrete, errors))
            ok = false;
        if(!validateGpuPipelineMeshAndFragment(*concrete, errors))
            ok = false;
        if(!evaluatePipelineStateExprs(concrete->pipelineState, pipeline, tmplParams, instArgs, inst.span, false, errors))
            ok = false;
        if(!validateGpuPipelineState(*concrete, errors))
            ok = false;

        inst.concretePipeline = concrete;
    }

    return ok;
}

const GpuTemplateInstantiation* TypeChecker::findOrSynthesizeGpuTemplateInstantiation(
    MethodDecl* const kernel,
    ClassDecl* const pipeline,
    const Span<const TypeArg> args,
    const SourceSpan span,
    MVector<ParseError>& errors
){
    if(!kernel && !pipeline)
        return nullptr;
    const Span<const TemplateParamDecl> tmplParams = kernel
        ? Span<const TemplateParamDecl>(kernel->templateParams.data(), kernel->templateParams.size())
        : Span<const TemplateParamDecl>(pipeline->templateParams.data(), pipeline->templateParams.size());
    const MStringView targetName = kernel ? kernel->name : pipeline->name;

    MVector<TypeArg> canonArgs(m_arena);
    canonArgs.reserve(args.size());
    for(const TypeArg& ta : args){
        TypeArg copy;
        copy.type = ta.type ? CloneTypeRef(m_arena, ta.type) : nullptr;
        copy.constantExpr = ta.constantExpr ? CloneExprAst(m_arena, *ta.constantExpr) : nullptr;
        canonArgs.push_back(copy);
    }
    if(!canonicalizeGpuTemplateArgs(canonArgs, tmplParams, span, errors))
        return nullptr;

    const MStringView targetQual = kernel
        ? (kernel->isImported ? kernel->cppNamespace : m_symbols.translationUnit().cppNamespace)
        : (pipeline->isImported ? pipeline->cppNamespace : m_symbols.translationUnit().cppNamespace);
    const Span<const TypeArg> canonView(canonArgs.data(), canonArgs.size());
    if(const GpuTemplateInstantiation* const existing = m_symbols.findGpuTemplateInstantiationQualified(targetQual, targetName, canonView)){
        if((kernel && existing->concreteKernel) || (pipeline && existing->concretePipeline))
            return existing;
    }
    if(!m_activeUnit)
        return nullptr;

    MString canonicalSig(m_arena);
    MStringView canonErr;
    if(!ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(canonView, m_arena, canonicalSig, canonErr, &m_symbols)){
        reportError(errors, span, canonErr.empty() ? MStringView("non-canonical argument for implicit GPU template instantiation") : canonErr);
        return nullptr;
    }

    GpuTemplateInstantiation* const inst = AllocateAstNode<GpuTemplateInstantiation>(m_arena);
    inst->targetQualifier = targetQual;
    inst->targetName = targetName;
    inst->templateArgs = Move(canonArgs);
    inst->span = span;
    inst->isImported = false;
    inst->canonicalArgSig = InternArenaString(m_arena, MStringView(canonicalSig.data(), canonicalSig.size()));
    const MString mangledSuffix = ShaderMetadataExtractor::FormatGpuTemplateMangledSuffix(inst->canonicalArgSig, m_arena);
    inst->mangledSuffix = InternArenaString(m_arena, MStringView(mangledSuffix.data(), mangledSuffix.size()));
    const MString mangledEntryBase = ShaderMetadataExtractor::FormatGpuTemplateEntryBase(inst->targetName, inst->mangledSuffix, m_arena);
    inst->mangledEntryBase = InternArenaString(m_arena, MStringView(mangledEntryBase.data(), mangledEntryBase.size()));

    m_activeUnit->gpuTemplateInstantiations.push_back(inst);

    const b8 prevRecordHeaders = m_recordGlobalHeaders;
    m_recordGlobalHeaders = true;
    const b8 concretized = concretizeGpuTemplateInstantiation(*m_activeUnit, *inst, kernel, pipeline, &m_localResolvedGpuVirtualNames, errors);
    m_recordGlobalHeaders = prevRecordHeaders;
    if(!concretized){
        m_activeUnit->gpuTemplateInstantiations.pop_back();
        return nullptr;
    }
    return inst;
}

b8 TypeChecker::checkPendingGpuTemplateInstantiationBodies(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;
    b8 progress = true;
    while(progress){
        progress = false;
        const usize count = unit.gpuTemplateInstantiations.size();
        for(usize i = 0u; i < count; ++i){
            GpuTemplateInstantiation* const inst = unit.gpuTemplateInstantiations[i];
            if(!inst || !m_checkedGpuInstantiations.insert(inst).second)
                continue;
            progress = true;
            const b8 prevRecordHeaders = m_recordGlobalHeaders;
            m_recordGlobalHeaders = !inst->isImported;
            if(inst->concreteKernel){
                if(!checkCallableSignature(nullptr, *inst->concreteKernel, errors))
                    ok = false;
                if(!inst->isImported && inst->concreteKernel->hasGpuCpuThreshold){
                    if(inst->concreteKernel->gpuCpuThresholdExpr){
                        i64 evalVal = 0;
                        if(!TryEvaluateExprConstant(inst->concreteKernel->gpuCpuThresholdExpr, m_symbols, 0u, nullptr, evalVal) || evalVal < 0){
                            reportError(errors, inst->span, "'[cpu_threshold(...)]' on GPU kernel instantiation must evaluate to a non-negative integer constant");
                            ok = false;
                        }
                    }
                    m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{
                        inst->span,
                        inst->concreteKernel,
                        nullptr,
                        inst->templateKernel ? Span<const TemplateParamDecl>(inst->templateKernel->templateParams.data(), inst->templateKernel->templateParams.size()) : Span<const TemplateParamDecl>{},
                        [&](){ MVector<TypeArg> c(m_arena); for(const TypeArg& ta : inst->templateArgs) c.push_back(ta); return c; }(),
                        "'[cpu_threshold(...)]' on GPU kernel instantiation uses shader-only intrinsics or unsupported resource types and cannot execute on CPU"
                    });
                }
                if(inst->concreteKernel->hasBody){
                    if(!m_parallelValidator.validateMethod(*inst->concreteKernel, errors))
                        ok = false;
                    if(!checkMethodBody(nullptr, *inst->concreteKernel, errors))
                        ok = false;
                }
            }
            if(inst->concretePipeline){
                if(!inst->isImported && inst->concretePipeline->hasGpuCpuThreshold){
                    if(inst->concretePipeline->gpuCpuThresholdExpr){
                        i64 evalVal = 0;
                        if(!TryEvaluateExprConstant(inst->concretePipeline->gpuCpuThresholdExpr, m_symbols, 0u, nullptr, evalVal) || evalVal < 0){
                            reportError(errors, inst->span, "'[cpu_threshold(...)]' on GPU pipeline instantiation must evaluate to a non-negative integer constant");
                            ok = false;
                        }
                    }
                    m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{
                        inst->span,
                        nullptr,
                        inst->concretePipeline,
                        inst->templatePipeline ? Span<const TemplateParamDecl>(inst->templatePipeline->templateParams.data(), inst->templatePipeline->templateParams.size()) : Span<const TemplateParamDecl>{},
                        [&](){ MVector<TypeArg> c(m_arena); for(const TypeArg& ta : inst->templateArgs) c.push_back(ta); return c; }(),
                        "'[cpu_threshold(...)]' on GPU pipeline instantiation compute stage uses shader-only intrinsics or unsupported resource types and cannot execute on CPU"
                    });
                }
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
            m_recordGlobalHeaders = prevRecordHeaders;
        }
    }
    return ok;
}

b8 TypeChecker::checkGpuTemplateInstantiations(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;

    const TypeComparator comparator(m_symbols);
    m_localResolvedGpuVirtualNames.clear();

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel || !fn->templateParams.empty())
            continue;
        MString assetName = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(unit.shaderVirtualFilePath, fn->name, m_arena);
        m_localResolvedGpuVirtualNames.push_back(Move(assetName));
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
            MString assetName = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(unit.shaderVirtualFilePath, MStringView(entryName.data(), entryName.size()), m_arena);
            m_localResolvedGpuVirtualNames.push_back(Move(assetName));
        }
    }

    for(usize instIdx = 0u; instIdx < unit.gpuTemplateInstantiations.size(); ++instIdx){
        GpuTemplateInstantiation* const inst = unit.gpuTemplateInstantiations[instIdx];
        if(!inst)
            continue;
        m_recordGlobalHeaders = !inst->isImported;

        b8 kernelAmbiguous = false;
        b8 pipelineAmbiguous = false;
        MethodDecl* const kernel = m_symbols.findGpuKernelQualified(inst->targetQualifier, inst->targetName, &kernelAmbiguous);
        ClassDecl* pipeline = m_symbols.findClassQualified(inst->targetQualifier, inst->targetName, &pipelineAmbiguous);
        if(pipeline && !pipeline->isGpuPipeline)
            pipeline = nullptr;

        if(kernelAmbiguous || pipelineAmbiguous){
            reportError(errors, inst->span, "ambiguous 'gpu_instantiate' target across namespaces; qualify with 'Namespace::'");
            ok = false;
            continue;
        }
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
        if(!canonicalizeGpuTemplateArgs(inst->templateArgs, tmplParams, inst->span, errors)){
            ok = false;
            continue;
        }

        MString canonicalSig(m_arena);
        MStringView canonErr;
        if(!ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(
                Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
                m_arena,
                canonicalSig,
                canonErr,
                &m_symbols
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
            if(!prev)
                continue;
            const b8 sameResolvedTarget =
                (kernel && prev->templateKernel == kernel)
                || (pipeline && prev->templatePipeline == pipeline)
                || (!kernel && !pipeline && prev->targetName == inst->targetName && prev->targetQualifier == inst->targetQualifier);
            if(!sameResolvedTarget)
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

        if(!concretizeGpuTemplateInstantiation(unit, *inst, kernel, pipeline, &m_localResolvedGpuVirtualNames, errors))
            ok = false;
    }

    m_recordGlobalHeaders = false;
    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

