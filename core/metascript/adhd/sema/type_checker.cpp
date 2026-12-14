// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "asset_type_analyzer.h"
#include "borrow_lifetime_analyzer.h"
#include "callable_declaration_linker.h"
#include "callable_template_deduction.h"
#include "concrete_type_analyzer.h"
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


[[nodiscard]] Expr* MakeTemplateValueCast(const TypeRef* target, MetaArena& arena, Expr* value){
    Expr* cast = AllocateAstNode<Expr>(arena);
    cast->kind = ExprKind::Cast;
    cast->targetType = CloneTypeRef(arena, target);
    cast->span = value->span;
    cast->lhs = value;
    return cast;
}

[[nodiscard]] b8 IsNumericHelperType(const MStringView name)noexcept{
    return BuiltinTypeSemantics::IsNumericScalarType(name) || SymbolTable::IsSimdRegisterType(name);
}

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


MStringView ResolveScopedVarBaseType(const SymbolTable& symbols, const ScopedVarInfo& var)noexcept{
    if(!var.inferredTypeName.empty())
        return var.inferredTypeName;
    if(var.type)
        return symbols.resolveBaseTypeName(var.type->name);
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_checker{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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
    return CloneExprAstWithSubstitution(*srcExpr, subTypeFn, subConstFn, arena, emptyShadow);
}

[[nodiscard]] b8 CheckAttrExprTemplateParamDependency(
    const Expr* const expr,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const SymbolTable& symbols,
    const SourceSpan span,
    const MStringView expectedKind,
    MetaArena& arena,
    MVector<ParseError>& errors,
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

ScopedVarInfo* TypeChecker::FindMutableScopedVar(const MStringView name, const Span<ScopedVarInfo> scope, usize* const outIndex)noexcept{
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

b8 TypeChecker::checkTranslationUnit(TranslationUnit& unit, MVector<ParseError>& errors){
    ScopedAstNodePool astPoolScope(unit.astNodePool);
    b8 ok = true;
    m_activeUnit = &unit;
    m_recordGlobalHeaders = false;
    m_recordedRequiredHeaders.clear();
    m_recordedTypeHeaders.clear();
    m_synthesizedGpuKernels.clear();
    m_gpuForCalls.clear();
    m_numericHelpers.clear();
    m_pendingNumericHelpers.clear();
    m_pendingAggregateCalls.clear();
    m_numericOperatorTemplates.clear();
    m_nonNumericHelperCalls.clear();
    m_hasGpuForTemplates = unit.hasGpuForTemplates();
    m_activeComputeGroupSharedNames.clear();
    m_visibleGpuTasks.clear();
    m_localResolvedGpuVirtualNames.clear();
    m_checkedGpuInstantiations.clear();
    m_checkedHostMethods.clear();
    m_importedHostHelpers.clear();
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
                if(!checkExpr(false, nullptr, enumScope, dummyEnumCtx, *entry.valueExpr, errors)){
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
            if(!checkTypeRef(*aliasDecl->aliasedType, errors, nullptr, &aliasScope, true))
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
                if(m->isConstructor && !ConstructorArgumentChecker(*this).markRetainedParameters(*cls, m->body, *m, errors))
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
        return
            cur != nullptr
            && (cur->kind == ExprKind::BoolLiteral || cur->kind == ExprKind::IntegerLiteral
                || cur->kind == ExprKind::FloatLiteral || cur->kind == ExprKind::DoubleLiteral)
        ;
    };

    const auto checkGlobalInitializer = [&](Stmt& gc, MethodDecl& dummyGlobalCtx){
        b8 valid = true;
        MVector<ScopedVarInfo> emptyScope(m_arena);
        if(gc.expr){
            if(!checkExpr(false, nullptr, emptyScope, dummyGlobalCtx, *gc.expr, errors))
                valid = false;
            if(gc.varType && gc.varType->isAuto)
                deduceGlobalConstantAutoType(gc, dummyGlobalCtx, emptyScope);
        }
        if(gc.varType && !gc.varType->isAuto && TypeLayoutAnalyzer(m_symbols).containsSimdRegisterType(*gc.varType)){
            reportError(errors, gc.span, "file-level 'const' cannot hold SIMD calculation type ('VectorHalf', 'VectorSingle', 'VectorDouble', 'MatrixSingle', 'MatrixDouble'); use memory-layout types instead");
            valid = false;
        }
        if(!ConstructorArgumentChecker(*this).check(
            gc.isCtorInit ? gc.varType : nullptr,
            gc.span,
            nullptr,
            emptyScope,
            dummyGlobalCtx,
            gc.arguments,
            errors,
            &gc.resolvedConstructor
        )){
            valid = false;
        }
        if(valid)
            adaptSimdStorageInitializer(gc.varType, gc.span, gc.expr, gc.isCtorInit, gc.arguments);
        return valid;
    };
    for(Stmt* gc : unit.globalConstants){
        if(!gc)
            continue;
        MethodDecl dummyGlobalCtx(m_arena);
        if(gc->isExtern){
            m_recordGlobalHeaders = false;
            if(gc->varType && !checkTypeRef(*gc->varType, errors, nullptr, nullptr))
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
                deduceGlobalConstantAutoType(*gc, dummyGlobalCtx, {});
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
            if(!checkTypeRef(*gc->varType, errors, nullptr, nullptr))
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
        if(!checkGlobalInitializer(*gc, dummyGlobalCtx))
            ok = false;
    }

    for(ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(!sg)
            continue;
        if(sg->isImported){
            m_recordGlobalHeaders = false;
            if(sg->type && !checkTypeRef(*sg->type, errors, nullptr, nullptr))
                ok = false;
            continue;
        }
        m_recordGlobalHeaders = true;
        if(!sg->type){
            reportError(errors, sg->span, "shader global declaration requires an explicit type");
            ok = false;
            continue;
        }
        if(!checkTypeRef(*sg->type, errors, nullptr, nullptr))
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

    if(!prepareGpuDeclarations(true, unit, errors))
        ok = false;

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
                    if(!checkCpuThresholdExpr(classDecl, dummyCtx, *classDecl->gpuCpuThresholdExpr, errors))
                        ok = false;
                }
                if(classDecl->templateParams.empty()){
                    queueCpuRunCheck(
                        classDecl->gpuCpuThresholdExpr ? classDecl->gpuCpuThresholdExpr->span : classDecl->span,
                        nullptr,
                        classDecl,
                        "'[cpu_threshold(...)]' on '[gpu_pipeline]' compute stage uses shader-only intrinsics or unsupported resource types and cannot execute on CPU"
                    );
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
            if(fn->gpuCpuThresholdExpr && !checkCpuThresholdExpr(nullptr, *fn, *fn->gpuCpuThresholdExpr, errors))
                ok = false;
            if(fn->templateParams.empty()){
                queueCpuRunCheck(
                    fn->gpuCpuThresholdExpr ? fn->gpuCpuThresholdExpr->span : fn->span,
                    fn,
                    nullptr,
                    "'[cpu_threshold(...)]' on '[gpu_kernel]' uses shader-only intrinsics or unsupported resource types and cannot execute on CPU"
                );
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

    if(!m_importedHostHelpers.empty()){
        HashSet<const MethodDecl*, MetaArena> checked(m_arena);
        const b8 recordHeaders = m_recordGlobalHeaders;
        m_recordGlobalHeaders = false;
        for(usize i = 0u; i < m_importedHostHelpers.size(); ++i){
            MethodDecl* helper = m_importedHostHelpers[i];
            if(!checked.insert(helper).second)
                continue;
            ClassDecl* owner = helper->declaringClass ? m_symbols.findClass(helper->declaringClass->name) : nullptr;
            if(!checkMethodBody(owner, *helper, errors))
                ok = false;
        }
        m_recordGlobalHeaders = recordHeaders;
    }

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
        if(!checkTypeRef(*registration.registrar, errors, nullptr, nullptr)){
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
        if(!checkExpr(false, nullptr, {}, fileScope, *assertion.condition, errors))
            ok = false;
    }

    if(!checkPendingGpuTemplateInstantiationBodies(unit, errors))
        ok = false;

    m_recordGlobalHeaders = false;
    GpuPartitionAnalyzer::Analyze(unit, m_arena, m_symbols);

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
                if(!checkGlobalInitializer(*gc, dummyScope))
                    ok = false;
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
            for(PendingAggregateCall& pending : m_pendingAggregateCalls){
                if(!pending.call || !pending.caller->isGpuReachable)
                    continue;
                specializeNumericHelper(*pending.target, pending.receiver, nullptr, *pending.call, errors);
                pending.call = nullptr;
                checkedAny = true;
            }
            if(checkedAny){
                if(!checkPendingGpuTemplateInstantiationBodies(unit, errors))
                    ok = false;
                GpuPartitionAnalyzer::Analyze(unit, m_arena, m_symbols);
            }
        }
    };

    drainImportedAndGpuConvergence(false);

    if(!m_layoutOptimizer.optimizeTranslationUnit(unit, errors))
        ok = false;

    drainImportedAndGpuConvergence(true);
    m_recordGlobalHeaders = false;
    GpuPartitionAnalyzer::CollectCppIncludes(unit, m_arena, m_symbols);

    if(ok && !BorrowLifetimeAnalyzer(*this).checkGpuWriteBackLifetimes(m_checkedHostMethods, errors))
        ok = false;
    for(const NonNumericHelperCall& call : m_nonNumericHelperCalls){
        if(m_numericOperatorTemplates.find(call.target) != m_numericOperatorTemplates.end()){
            reportError(errors, call.span, "unconstrained template operator requires numeric scalar or SIMD register arguments");
            ok = false;
        }
    }
    for(const PendingCpuRunCheck& chk : m_pendingCpuRunChecks){
        MString failure(m_arena);
        const b8 supported = chk.kernel
            ? GpuPartitionAnalyzer::SupportsCpuKernelRun(*chk.kernel, m_symbols, chk.tmplParams, chk.tmplArgs, nullptr, &failure)
            : GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*chk.pipeline, m_symbols, chk.tmplParams, chk.tmplArgs, nullptr, &failure);
        if(!supported){
            MString message(chk.errorMessage, m_arena);
            if(!failure.empty())
                message.append(" (").append(failure).push_back(')');
            reportError(errors, chk.span, message);
            ok = false;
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

b8 TypeChecker::collectImplicitGpuTemplateInstantiations(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;
    m_activeUnit = &unit;
    m_checkedGpuInstantiations.clear();
    m_localResolvedGpuVirtualNames.clear();

    if(!prepareGpuDeclarations(false, unit, errors))
        ok = false;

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
                targetTmplParams,
                kernel,
                pipeline,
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
            Span<const TypeArg>(chosenArgs.data(), chosenArgs.size()),
            targetIdent->span,
            kernel,
            pipeline,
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

const GpuTemplateInstantiation* TypeChecker::findOrSynthesizeGpuTemplateInstantiation(
    const Span<const TypeArg> args,
    const SourceSpan span,
    MethodDecl* const kernel,
    ClassDecl* const pipeline,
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
    if(!canonicalizeGpuTemplateArgs(tmplParams, span, canonArgs, errors))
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
    if(!ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(m_arena, canonicalSig, canonErr, canonView, &m_symbols)){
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

const TypeRef* ScopedVarInfo::bindRangeElement(const SymbolTable& symbols, const TypeRef* rangeType)noexcept{
    const TypeRef* range = symbols.unwrapTypeAlias(rangeType);
    if(!range || range->templateArgs.empty())
        return nullptr;
    if(range->templateArgs.size() >= 2u && IsReflectedMapContainerType(symbols.resolveBaseTypeName(range->name))){
        mapEntryContainer = range;
        return nullptr;
    }
    type = range->templateArgs[0].type;
    return symbols.unwrapTypeAlias(type);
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
    return
        BuiltinTypeSemantics::IsNumericScalarType(baseCallee)
        || SymbolTable::IsSimdType(baseCallee)
        || SymbolTable::IsArenaBackedContainer(baseCallee)
        || m_symbols.isSelfDefaultedType(baseCallee)
    ;
}

b8 TypeChecker::isRvalueTemporaryExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(IsAlwaysRvalueExprKind(expr.kind))
        return true;
    const TypeRef* retType = inferExprTypeRef(ownerClass, method, expr, scope);
    return m_symbols.resolveRefMode(retType) == ParamPassingMode::None && BorrowLifetimeAnalyzer(*this).isTemporaryOwnerExpr(ownerClass, method, expr, scope);
}

MethodDecl* TypeChecker::resolveCustomOperator(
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
            if(MethodDecl* boundOp = m_symbols.findInterfaceMethod(*boundRef, opSym, &arity))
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
    return
        !local.isParam
        && local.mode == ParamPassingMode::None
        && m_symbols.resolveRefMode(local.type) == ParamPassingMode::None
        && !m_symbols.isBorrowViewType(resolveScopedVarBaseType(local))
    ;
}

const TypeRef* TypeChecker::wrappedReferenceType(const TypeRef* wrapper)const noexcept{
    const TypeRef* const type = m_symbols.unwrapTypeAlias(wrapper);
    if(!type || !IsOptionalOrExpectedGenericType(type->name) || m_symbols.hasTypeSymbol(type->name) || type->templateArgs.empty())
        return nullptr;
    const TypeRef* const value = type->templateArgs[0].type;
    return m_symbols.resolveRefMode(value) != ParamPassingMode::None ? value : nullptr;
}

b8 TypeChecker::checkWrappedReferenceArgument(const ClassDecl* ownerClass, const MethodDecl& method, const TypeRef& target, const Span<const ScopedVarInfo> scope, Expr& argument, MVector<ParseError>& errors)const{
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

void TypeChecker::initSimdConstructor(Expr& expr, const MStringView expected, const SourceSpan span){
    expr.kind = ExprKind::Call;
    expr.span = span;
    expr.lhs = MakeIdentifierExpr(m_arena, expected, span);
    if(SymbolTable::IsUnalignedVectorType(expected))
        expr.resolvedUnalignedType = expected;
    else
        expr.resolvedSimdType = expected;
}

void TypeChecker::adaptSimdStorageInitializer(const TypeRef* type, const SourceSpan span, Expr*& value, b8& directInit, MVector<Expr*>& args){
    if(!type || type->isAuto || m_symbols.resolveRefMode(type) != ParamPassingMode::None)
        return;
    const MStringView expected = m_symbols.resolveBaseTypeName(type->name);
    if(!SymbolTable::IsSimdOrUnalignedStorageType(expected))
        return;
    if(value){
        adaptSimdVectorValue(expected, *value);
        return;
    }
    if(!directInit || args.empty() || !args[0] || (args[0]->resolvedSimdType.empty() && args[0]->resolvedUnalignedType.empty()))
        return;
    value = AllocateAstNode<Expr>(m_arena);
    initSimdConstructor(*value, expected, span);
    value->arguments = Move(args);
    directInit = false;
}

void TypeChecker::adaptSimdVectorValue(const MStringView expected, Expr& expr){
    const MStringView actual = expr.resolvedSimdType.empty() ? expr.resolvedUnalignedType : expr.resolvedSimdType;
    if(actual.empty() || actual == expected)
        return;
    const auto vectorLanes = [](const MStringView name) -> u32{
        if(const BuiltinSimdVectorInfo* simd = FindBuiltinSimdVectorType(name))
            return simd->isMixed ? 0u : simd->lanes;
        if(const BuiltinUnalignedVectorInfo* storage = FindBuiltinUnalignedVectorType(name))
            return BuiltinTypeSemantics::IsNumericScalarType(storage->laneScalarType) ? storage->lanes : 0u;
        return 0u;
    };
    const u32 srcLanes = vectorLanes(actual);
    const u32 dstLanes = vectorLanes(expected);
    if(!srcLanes || !dstLanes)
        return;
    if(srcLanes != dstLanes && !SymbolTable::IsSimdRegisterVectorType(expected) && !SymbolTable::IsSimdRegisterVectorType(actual))
        return;
    Expr* source = AllocateAstNode<Expr>(m_arena);
    if(expr.kind == ExprKind::Call && expr.resolvedCallee){
        for(PendingAggregateCall& pending : m_pendingAggregateCalls){
            if(pending.call == &expr)
                pending.call = source;
        }
        for(GpuForCall& pending : m_gpuForCalls){
            if(pending.call == &expr)
                pending.call = source;
        }
    }
    *source = Move(expr);
    expr = Expr(m_arena);
    initSimdConstructor(expr, expected, source->span);
    expr.arguments.push_back(source);
}

b8 TypeChecker::adaptSimdInput(
    const ClassDecl* ownerClass,
    const MethodDecl& method,
    const Span<const ScopedVarInfo> scope,
    const MStringView expected,
    const b8 writable,
    Expr& expr,
    MVector<ParseError>& errors
){
    if(!SymbolTable::IsSimdRegisterType(expected)){
        if(SymbolTable::IsSimdOrUnalignedStorageType(expected)){
            const MStringView actual = expr.resolvedSimdType.empty() ? expr.resolvedUnalignedType : expr.resolvedSimdType;
            if(writable && !actual.empty() && actual != expected){
                reportError(errors, expr.span, "a writable SIMD storage argument must match the parameter type");
                return false;
            }
            adaptSimdVectorValue(expected, expr);
        }
        return true;
    }
    const MStringView actual = inferExprBaseType(ownerClass, &method, expr, scope);
    if(expected != actual && SymbolTable::IsSimdRegisterVectorType(expected) && SymbolTable::IsSimdRegisterVectorType(actual)){
        if(writable){
            reportError(errors, expr.span, "a writable SIMD argument must match the parameter precision");
            return false;
        }
        adaptSimdVectorValue(expected, expr);
        return true;
    }
    if(!SymbolTable::IsSimdOrUnalignedStorageType(actual))
        return true;
    MString message("load SIMD storage with ", m_arena);
    message.append(expected.data(), expected.size());
    message.append("(value) before passing or returning it as a register");
    reportError(errors, expr.span, message);
    return false;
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
    const Span<const ScopedVarInfo> scope,
    const b8 requireDiagnosticWrapFlag,
    Expr& arg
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
    const Span<const ScopedVarInfo> scope,
    const SourceSpan errorSpan,
    const b8 checkSingleValueMaxArity,
    const Span<Expr* const> arguments,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    const b8 isBuiltin = !m_symbols.hasTypeSymbol(baseCallee);
    b8 checkedVectorArity = false;
    if(isBuiltin){
        const auto tryCompositeVectorCtor = [&]()noexcept -> b8{
            u32 targetLanes = 0u;
            if(const BuiltinSimdVectorInfo* vInfo = FindBuiltinSimdVectorType(baseCallee)){
                if(vInfo->isMixed){
                    if(arguments.size() != 2u || !arguments[0] || !arguments[1])
                        return false;
                    const MStringView coords = inferExprTypeName(ownerClass, &method, *arguments[0], scope);
                    return
                        (SymbolTable::IsSimdVectorType(coords, targetLanes) || SymbolTable::IsUnalignedVectorType(coords, targetLanes))
                        && targetLanes >= 3u && BuiltinTypeSemantics::IsScalarType(inferExprTypeName(ownerClass, &method, *arguments[1], scope))
                    ;
                }
                targetLanes = vInfo->lanes;
            }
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

b8 TypeChecker::HasNonImportedInstantiation(const TranslationUnit& unit, const ClassDecl& owner)noexcept{
    for(const ClassTemplateInstantiation* inst : unit.templateInstantiations){
        if(inst && !inst->isImported && inst->templateDecl == &owner)
            return true;
    }
    return false;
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
                if(!findOrSynthesizeGpuTemplateInstantiation(args, call.call->span, kernel, nullptr, errors))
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
    if(!__hidden_adhd_type_checker::CheckAttrExprTemplateParamDependency(expr, enclosingClass, enclosingMethod, m_symbols, span, "int", m_arena, errors, outDependent))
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
    if(!__hidden_adhd_type_checker::CheckAttrExprTemplateParamDependency(expr, enclosingClass, enclosingMethod, m_symbols, span, "bool", m_arena, errors, outDependent))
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
    if(!__hidden_adhd_type_checker::CheckAttrExprTemplateParamDependency(expr, enclosingClass, enclosingMethod, m_symbols, span, "float", m_arena, errors, outDependent))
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
    const ClassDecl* const enclosingClass,
    const Span<const TemplateParamDecl> subParams,
    const Span<const TypeArg> subArgs,
    const SourceSpan span,
    const b8 allowDependent,
    GpuPipelineStateDesc& ps,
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
    const Span<const TemplateParamDecl> tmplParams,
    const SourceSpan span,
    MVector<TypeArg>& args,
    MVector<ParseError>& errors
)const{
    (void)span;
    (void)errors;
    const auto canonicalizeConstExpr = [&](const Expr* const srcExpr, const TypeRef* const expectedConstType) -> Expr*{
        if(!srcExpr)
            return nullptr;
        const TypeRef* unw = m_symbols.unwrapTypeAlias(expectedConstType);
        const MStringView base = expectedConstType ? m_symbols.resolveBaseTypeName(unw ? unw->name : expectedConstType->name) : MStringView{};
        const EnumDecl* expectedEnum = expectedConstType ? m_symbols.findEnum(base) : nullptr;
        if((!expectedConstType || expectedEnum) && IsValidScopedEnumTemplateArg(srcExpr, m_symbols))
            return CloneExprAst(m_arena, *srcExpr);
        i64 evalVal = 0;
        if(!TryEvaluateExprConstant(srcExpr, m_symbols, 0u, nullptr, evalVal))
            return CloneExprAst(m_arena, *srcExpr);
        if(expectedConstType ? BuiltinTypeSemantics::IsBoolScalarType(base) : IsBoolValuedConstExpr(srcExpr, m_symbols))
            return MakeBoolLiteralExpr(m_arena, evalVal != 0 ? "true" : "false", srcExpr->span);
        const BuiltinScalarTypeInfo* type = BuiltinTypeSemantics::FindBuiltinScalarType(expectedEnum ? expectedEnum->sizeTypeName : base);
        const b8 wide = type && type->byteSize == sizeof(u64);
        Expr* literal = nullptr;
        if(type && type->isInteger && !type->isSigned){
            const u64 value = static_cast<u64>(evalVal);
            literal = MakeUnsignedLiteralExpr(m_arena, value, srcExpr->span, wide || value > static_cast<u64>(Limit<i32>::s_Max), wide);
        }
        else
            literal = AllocateSignedIntegerLiteral(m_arena, evalVal, srcExpr->span, wide);
        return expectedEnum ? __hidden_adhd_type_checker::MakeTemplateValueCast(expectedConstType, m_arena, literal) : literal;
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
        if(expectedConstType && ta.type && !NormalizeConstantTemplateArg(nullptr, nullptr, m_symbols, ta, m_arena))
            return false;
        if(ta.type)
            ta.type = canonicalizeType(canonicalizeType, ta.type, 0u);
        else if(ta.constantExpr)
            ta.constantExpr = canonicalizeConstExpr(ta.constantExpr, expectedConstType);
    }
    return true;
}

b8 TypeChecker::isValueHelperTemplate(const MethodDecl& method, const b8 allowAggregate)const noexcept{
    const ClassDecl* owner = method.declaringClass;
    if((method.templateParams.empty() && (!owner || owner->templateParams.empty()))
        || (owner && (owner->isGpuPipeline || owner->isExtern)) || method.isGpuKernel || method.isExtern || method.isOperator
        || !method.hasBody || method.returnsReference || !method.returnType || method.isSynthesizedGpuHelper || method.numericSpecialization)
        return false;
    const auto supportedParams = [](const Span<const TemplateParamDecl> params){
        for(const TemplateParamDecl& param : params){
            if(!param.interfaceBounds.empty())
                return false;
        }
        return true;
    };
    if(!supportedParams(method.templateParams) || (owner && !supportedParams(owner->templateParams)))
        return false;
    const auto isValueType = [&](const TypeRef& type){
        const TypeRef* value = &type;
        if(BuiltinTypeSemantics::IsGpuTemplatedHandleKind(BuiltinTypeSemantics::ClassifyGpuHandleType(type.name))){
            if(type.templateArgs.size() != 1u || !type.templateArgs[0].type)
                return false;
            value = type.templateArgs[0].type;
        }
        if(allowAggregate){
            if(const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(value))
                value = unwrapped;
        }
        if(allowAggregate && value->nestedMemberName.empty() && !value->isFuncType){
            const ClassDecl* cls = m_symbols.findClassForTypeRef(*value);
            if(value->name == "Array" || (cls && !cls->isExtern && !cls->isGpuPipeline))
                return true;
        }
        return
            value->templateArgs.empty() && value->nestedMemberName.empty() && !value->isFuncType
            && (FindTemplateParam(owner, &method, value->name) || __hidden_adhd_type_checker::IsNumericHelperType(value->name)
                || BuiltinTypeSemantics::IsBoolScalarType(value->name))
        ;
    };
    const b8 returnsValue = method.returnType->name != BuiltinTypeSemantics::VoidTypeName();
    if(returnsValue && !isValueType(*method.returnType))
        return false;
    b8 hasOutput = false;
    for(const ParamDecl& arg : method.params){
        if(!arg.type || arg.forwardsArgument || !isValueType(*arg.type))
            return false;
        if(arg.mode == ParamPassingMode::Out || arg.mode == ParamPassingMode::Mut)
            hasOutput = true;
    }
    return returnsValue || hasOutput;
}

b8 TypeChecker::canDeferTemplateOperator(const ClassDecl* ownerClass, const MethodDecl& method, const TemplateParamDecl& param){
    if(!param.interfaceBounds.empty())
        return false;
    if((method.isGpuKernel && !method.templateParams.empty()) || (ownerClass && ownerClass->isGpuPipeline && !ownerClass->templateParams.empty()))
        return true;
    if(!isValueHelperTemplate(method, false))
        return false;
    m_numericOperatorTemplates.insert(&method);
    return true;
}

void TypeChecker::specializeNumericHelper(const MethodDecl& target, const TypeRef* receiver, const MethodDecl* caller, Expr& call, MVector<ParseError>& errors){
    const Span<const TypeArg> args = EffectiveCallTemplateArgs(call);
    if(!m_activeUnit || args.size() != target.templateParams.size())
        return;
    const ClassDecl* owner = target.declaringClass;
    MString name("__adhd_numeric_", m_arena);
    MVector<TemplateParamDecl> params(m_arena);
    MVector<TypeArg> canonical(m_arena);
    if(owner){
        name.append(owner->name).append("_");
        if(!owner->templateParams.empty()){
            receiver = m_symbols.unwrapTypeAlias(receiver);
            if(!receiver || receiver->templateArgs.size() != owner->templateParams.size())
                return;
            params = owner->templateParams;
            canonical = receiver->templateArgs;
        }
    }
    name.append(target.name);
    for(const TemplateParamDecl& param : target.templateParams)
        params.push_back(param);
    for(const TypeArg& arg : args)
        canonical.push_back(arg);
    if(!canonicalizeGpuTemplateArgs(params, call.span, canonical, errors))
        return;
    b8 hasAggregate = false;
    for(usize i = 0u; i < canonical.size(); ++i){
        const TypeArg& arg = canonical[i];
        if(params[i].constValueType){
            i64 value = 0;
            if(!arg.constantExpr || !TryEvaluateExprConstant(arg.constantExpr, m_symbols, 0u, nullptr, value))
                return;
            name.append("_c");
            AppendUnsignedDecimal(name, static_cast<u64>(value));
            continue;
        }
        if(!arg.type)
            return;
        if(!__hidden_adhd_type_checker::IsNumericHelperType(arg.type->name)){
            if(caller && (m_symbols.hasTypeSymbol(arg.type->name) || BuiltinTypeSemantics::IsBuiltinTypeName(arg.type->name)))
                m_nonNumericHelperCalls.push_back(NonNumericHelperCall{ &target, call.span });
            const ClassDecl* cls = m_symbols.findClassForTypeRef(*arg.type);
            if((arg.type->name != "Array" && (!cls || cls->isExtern || cls->isGpuPipeline))
                || !ConcreteTypeAnalyzer(m_symbols).isConcreteTypeRef(*arg.type))
                return;
            MString sig(m_arena);
            MStringView error;
            if(!ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(m_arena, sig, error, Span<const TypeArg>(&arg, 1u), &m_symbols))
                return;
            hasAggregate = true;
            name.append("_").append(ShaderMetadataExtractor::FormatGpuTemplateMangledSuffix(sig, m_arena));
            continue;
        }
        name.append("_").append(arg.type->name);
    }
    if(!hasAggregate && !isValueHelperTemplate(target, false))
        return;
    if(hasAggregate && caller && !m_inGpuContext && caller->hasBody && !caller->isGpuReachable){
        m_pendingAggregateCalls.push_back(PendingAggregateCall{ caller, &target, receiver, &call });
        return;
    }
    if(owner){
        for(usize i = 0u; i < owner->methods.size(); ++i){
            if(owner->methods[i] == &target){
                name.append("_m");
                AppendUnsignedDecimal(name, i);
                break;
            }
        }
    }
    else if(m_symbols.hasMultipleFreeFunctions(target.name)){
        MVector<MethodDecl*> overloads(m_arena);
        m_symbols.collectFreeFunctionOverloads(target.name, overloads);
        for(usize i = 0u; i < overloads.size(); ++i){
            if(overloads[i] == &target){
                name.append("_o");
                AppendUnsignedDecimal(name, i);
                break;
            }
        }
    }
    name.append("_");
    AppendUnsignedDecimal(name, MStringViewHash{}(m_activeUnit->shaderVirtualFilePath));
    const auto it = m_numericHelpers.find(name);
    MethodDecl* helper = it == m_numericHelpers.end() ? nullptr : it->second;
    if(!helper){
        helper = cloneSpecializedMethod(target, InternArenaString(m_arena, name), params, canonical);
        helper->isInline = true;
        if(owner){
            NumericMethodSpecialization* spec = AllocateAstNode<NumericMethodSpecialization>(m_arena);
            spec->origin = &target;
            spec->owner.name = owner->name;
            for(usize i = 0u; i < owner->templateParams.size(); ++i)
                spec->owner.templateArgs.push_back(canonical[i]);
            for(usize i = owner->templateParams.size(); i < canonical.size(); ++i){
                const TypeArg& arg = canonical[i];
                spec->arguments.push_back(arg);
                if(arg.constantExpr || (arg.type && __hidden_adhd_type_checker::IsNumericHelperType(arg.type->name)))
                    spec->needsCppSpecialization = true;
            }
            helper->declaringClass = owner;
            helper->ownerClassName = owner->name;
            helper->numericSpecialization = spec;
            helper->access = target.access;
            helper->isConst = target.isConst;
            helper->isImported = target.isImported;
            helper->cppNamespace = target.cppNamespace;
        }
        else
            m_symbols.registerFreeFunction(helper);
        m_numericHelpers.emplace(helper->name, helper);
        m_pendingNumericHelpers.push_back(helper);
    }
    call.resolvedCallee = helper;
    if(owner)
        return;
    call.lhs->text = helper->name;
    call.callTemplateArgs.clear();
    call.deducedTemplateArgs.clear();
}

TypeRef* TypeChecker::cloneSpecializedType(const TypeRef* type, const Span<const TemplateParamDecl> params, const Span<const TypeArg> args){
    if(!type)
        return nullptr;
    TypeRef* cloned = CloneTypeRef(m_arena, type);
    const TypeRef* sub = m_symbols.substituteTypeParams(*cloned, params, args);
    return sub ? CloneTypeRef(m_arena, sub) : cloned;
}

MethodDecl* TypeChecker::cloneSpecializedMethod(
    const MethodDecl& original, const MStringView name, const Span<const TemplateParamDecl> params, const Span<const TypeArg> args
){
    const auto subType = [&](const TypeRef* type){
        return cloneSpecializedType(type, params, args);
    };
    const auto subIdentifier = [&](const MStringView ident, const Span<const MStringView> locals) -> Expr*{
        if(ident.empty() || ContainsStringView(locals, ident))
            return nullptr;
        for(usize i = 0u; i < params.size() && i < args.size(); ++i){
            if(params[i].name != ident)
                continue;
            if(params[i].constValueType && args[i].constantExpr){
                Expr* value = CloneExprAst(m_arena, *args[i].constantExpr);
                const MStringView target = m_symbols.resolveBaseTypeName(params[i].constValueType->name);
                const auto* type = BuiltinTypeSemantics::FindBuiltinScalarType(target);
                if(type && type->isInteger && (type->byteSize < sizeof(u32) || target == "u32"))
                    return __hidden_adhd_type_checker::MakeTemplateValueCast(params[i].constValueType, m_arena, value);
                return value;
            }
            if(args[i].type && (__hidden_adhd_type_checker::IsNumericHelperType(args[i].type->name)
                || args[i].type->name == "Array" || m_symbols.findClassForTypeRef(*args[i].type))){
                Expr* typeName = AllocateAstNode<Expr>(m_arena);
                typeName->kind = ExprKind::Identifier;
                typeName->text = args[i].type->name;
                if(!args[i].type->templateArgs.empty())
                    typeName->callTemplateArgs = Move(CloneTypeRef(m_arena, args[i].type)->templateArgs);
                typeName->span = params[i].span;
                return typeName;
            }
        }
        return nullptr;
    };
    MethodDecl* result = AllocateAstNode<MethodDecl>(m_arena);
    result->name = name;
    result->span = original.span;
    result->returnType = subType(original.returnType);
    result->hasBody = original.hasBody;
    result->params.reserve(original.params.size());
    MVector<MStringView> locals(m_arena);
    for(const ParamDecl& param : original.params){
        ParamDecl copy = param;
        copy.type = subType(param.type);
        result->params.push_back(copy);
        if(!param.name.empty())
            locals.push_back(param.name);
    }
    result->body.reserve(original.body.size());
    for(const Stmt* stmt : original.body)
        result->body.push_back(stmt ? CloneStmtAstWithSubstitution(*stmt, subType, subIdentifier, m_arena, locals) : nullptr);
    return result;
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
        MethodDecl* cm = cloneSpecializedMethod(orig, newName, tmplParams, instArgs);
        cm->declaringClass = concreteOwner;
        cm->access = orig.access;
        cm->ownerClassName = concreteOwner ? concreteOwner->name : MStringView{};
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
                return cloneSpecializedType(t, tmplParams, instArgs);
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
            cm->gpuCpuThresholdExpr = CloneExprAstWithSubstitution(*orig.gpuCpuThresholdExpr, subTypeFn, subConstFn, m_arena, emptyShadow);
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
            if(!validateThreadgroupDimensions(concrete->numThreadExprs, inst.span, nullptr, concrete, errors, &concrete->resolvedNumThreads, &concrete->hasResolvedNumThreads))
                ok = false;
        }
        if(concrete->hasWaveSize){
            concrete->waveSizeText = substituteIntAttrTextForInst(kernel->waveSizeExpr, kernel->waveSizeText, inst.span, concrete->waveSizeExpr);
            if(!validateWaveSizeAttribute(concrete->waveSize, errors, concrete->waveSizeExpr, inst.span))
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
                return cloneSpecializedType(t, tmplParams, instArgs);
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
            concrete->gpuCpuThresholdExpr = CloneExprAstWithSubstitution(*pipeline->gpuCpuThresholdExpr, subTypeFn, subConstFn, m_arena, emptyShadow);
        }
        concrete->noParamSpill = pipeline->noParamSpill;
        const auto cloneSubAttrExpr = [&](const Expr* const srcExpr) -> Expr*{
            if(!srcExpr)
                return nullptr;
            const auto subTypeFn = [&](const TypeRef* const t) -> TypeRef*{
                return cloneSpecializedType(t, tmplParams, instArgs);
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
            return CloneExprAstWithSubstitution(*srcExpr, subTypeFn, subConstFn, m_arena, emptyShadow);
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
                    if(!validateThreadgroupDimensions(cm->numThreadExprs, inst.span, concrete, cm, errors, &cm->resolvedNumThreads, &cm->hasResolvedNumThreads))
                        ok = false;
                }
                if(cm->hasWaveSize){
                    cm->waveSizeText = substituteIntAttrTextForInst(origM->waveSizeExpr, origM->waveSizeText, inst.span, cm->waveSizeExpr);
                    if(!validateWaveSizeAttribute(cm->waveSize, errors, cm->waveSizeExpr, inst.span))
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
            if(isPublicStage && !validateGpuPipelineStageAttrs(concrete, cm->name, inst.span, *cm, errors))
                ok = false;
            for(usize pi = 0u; pi < cm->params.size(); ++pi){
                ParamDecl& cp = cm->params[pi];
                if(!validateGpuPipelineStageParamAttribute(*concrete, *cm, inst.span, cp, errors))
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
        if(!evaluatePipelineStateExprs(pipeline, tmplParams, instArgs, inst.span, false, concrete->pipelineState, errors))
            ok = false;
        if(!validateGpuPipelineState(*concrete, errors))
            ok = false;

        inst.concretePipeline = concrete;
    }

    return ok;
}

void TypeChecker::queueCpuRunCheck(
    const SourceSpan span,
    const MethodDecl* kernel,
    const ClassDecl* pipeline,
    const MStringView errorMessage,
    const Span<const TemplateParamDecl> templateParams,
    const Span<const TypeArg> templateArgs
){
    MVector<TypeArg> args(m_arena);
    args.reserve(templateArgs.size());
    for(const TypeArg& arg : templateArgs)
        args.push_back(arg);
    m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{ span, kernel, pipeline, templateParams, Move(args), errorMessage });
}

b8 TypeChecker::checkCpuThresholdExpr(ClassDecl* pipeline, MethodDecl& context, Expr& threshold, MVector<ParseError>& errors){
    const b8 ok = checkExpr(false, pipeline, {}, context, threshold, errors);
    const MStringView base = inferExprBaseType(pipeline, &context, threshold, {});
    if(!base.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(base)){
        reportError(errors, threshold.span, "'[cpu_threshold(...)]' value must be an integer scalar");
        return false;
    }
    if(!HasDependentConstTemplateParam(&threshold, pipeline, pipeline ? nullptr : &context)){
        i64 value = 0;
        if(!TryEvaluateExprConstant(&threshold, m_symbols, 0u, nullptr, value) || value < 0){
            reportError(errors, threshold.span, pipeline
                ? "'[cpu_threshold(...)]' on '[gpu_pipeline]' must evaluate to a non-negative integer constant"
                : "'[cpu_threshold(...)]' on '[gpu_kernel]' must evaluate to a non-negative integer constant");
            return false;
        }
    }
    return ok;
}

b8 TypeChecker::prepareGpuDeclarations(const b8 fullCheck, TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;
    MVector<const ClassDecl*> visitingPipelines(m_arena);
    for(ClassDecl* pipeline : unit.classes){
        if(!pipeline || !pipeline->isGpuPipeline || pipeline->isExtern || !pipeline->templateParams.empty() || pipeline->borrowedStages.empty())
            continue;
        if(fullCheck)
            m_recordGlobalHeaders = !pipeline->isImported;
        if(!resolveGpuPipelineBorrowedStages(*pipeline, errors, visitingPipelines))
            ok = false;
    }

    if(!checkGpuTemplateInstantiations(unit, errors))
        ok = false;

    const auto registerSpecConstants = [&](const MStringView name, const auto& source, const MethodDecl* kernel, const ClassDecl* pipeline){
        MVector<const Stmt*> constants(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(kernel, pipeline, m_symbols, m_arena, constants);
        if(constants.empty())
            return;
        MStringView structName = name;
        if(kernel){
            MString kernelName(m_arena);
            kernelName.append(name.data(), name.size()).append("GpuKernel");
            structName = InternArenaString(m_arena, MStringView(kernelName.data(), kernelName.size()));
        }
        m_symbols.registerGpuSpecConstantsClass(name, structName, source.cppNamespace, source.isImported, source.requiredHeader, constants, source.templateParams);
    };
    for(const ClassDecl* pipeline : unit.classes){
        if(pipeline && pipeline->isGpuPipeline)
            registerSpecConstants(pipeline->name, *pipeline, nullptr, pipeline);
    }
    for(const MethodDecl* kernel : unit.freeFunctions){
        if(kernel && kernel->isGpuKernel)
            registerSpecConstants(kernel->name, *kernel, kernel, nullptr);
    }
    if(fullCheck){
        for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
            if(!inst)
                continue;
            if(inst->concretePipeline)
                registerSpecConstants(inst->targetName, inst->templatePipeline ? *inst->templatePipeline : *inst->concretePipeline, nullptr, inst->concretePipeline);
            else if(inst->concreteKernel)
                registerSpecConstants(inst->targetName, inst->templateKernel ? *inst->templateKernel : *inst->concreteKernel, inst->concreteKernel, nullptr);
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
        if(!checkTemplateArgBounds(tmplParams, enclosingClass, enclosingMethod, inst->span, Span<TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()), errors)){
            ok = false;
            continue;
        }
        if(!checkTemplateArgTypes(errors, Span<TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()), enclosingClass, enclosingMethod, inst->span)){
            ok = false;
            continue;
        }
        if(!canonicalizeGpuTemplateArgs(tmplParams, inst->span, inst->templateArgs, errors)){
            ok = false;
            continue;
        }

        MString canonicalSig(m_arena);
        MStringView canonErr;
        if(!ShaderMetadataExtractor::TryFormatCanonicalGpuTemplateArgs(
                m_arena,
                canonicalSig,
                canonErr,
                Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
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

b8 TypeChecker::checkPendingGpuTemplateInstantiationBodies(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;
    b8 progress = true;
    while(progress){
        progress = false;
        if(!m_pendingNumericHelpers.empty()){
            progress = true;
            const b8 prevRecordHeaders = m_recordGlobalHeaders;
            m_recordGlobalHeaders = true;
            for(usize i = 0u; i < m_pendingNumericHelpers.size(); ++i){
                MethodDecl* helper = m_pendingNumericHelpers[i];
                ClassDecl* owner = helper->declaringClass ? m_symbols.findClass(helper->declaringClass->name) : nullptr;
                if(owner)
                    owner->methods.push_back(helper);
                else
                    unit.freeFunctions.push_back(helper);
                if(!checkCallableSignature(owner, *helper, errors) || !checkMethodBody(owner, *helper, errors))
                    ok = false;
            }
            m_pendingNumericHelpers.clear();
            m_recordGlobalHeaders = prevRecordHeaders;
        }
        const usize count = unit.gpuTemplateInstantiations.size();
        for(usize i = 0u; i < count; ++i){
            GpuTemplateInstantiation* const inst = unit.gpuTemplateInstantiations[i];
            if(!inst || !m_checkedGpuInstantiations.insert(inst).second)
                continue;
            progress = true;
            const b8 prevRecordHeaders = m_recordGlobalHeaders;
            m_recordGlobalHeaders = !inst->isImported;
            const auto checkThreshold = [&](const Expr* threshold, const MethodDecl* kernel, const ClassDecl* pipeline, const auto* source){
                i64 value = 0;
                if(threshold && (!TryEvaluateExprConstant(threshold, m_symbols, 0u, nullptr, value) || value < 0)){
                    reportError(errors, inst->span, kernel
                        ? "'[cpu_threshold(...)]' on GPU kernel instantiation must evaluate to a non-negative integer constant"
                        : "'[cpu_threshold(...)]' on GPU pipeline instantiation must evaluate to a non-negative integer constant");
                    ok = false;
                }
                queueCpuRunCheck(
                    inst->span, kernel, pipeline,
                    kernel
                        ? "'[cpu_threshold(...)]' on GPU kernel instantiation uses shader-only intrinsics or unsupported resource types and cannot execute on CPU"
                        : "'[cpu_threshold(...)]' on GPU pipeline instantiation compute stage uses shader-only intrinsics or unsupported resource types and cannot execute on CPU",
                    source ? Span<const TemplateParamDecl>(source->templateParams) : Span<const TemplateParamDecl>{},
                    inst->templateArgs
                );
            };
            if(inst->concreteKernel){
                if(!checkCallableSignature(nullptr, *inst->concreteKernel, errors))
                    ok = false;
                if(!inst->isImported && inst->concreteKernel->hasGpuCpuThreshold)
                    checkThreshold(inst->concreteKernel->gpuCpuThresholdExpr, inst->concreteKernel, nullptr, inst->templateKernel);
                if(inst->concreteKernel->hasBody){
                    if(!m_parallelValidator.validateMethod(*inst->concreteKernel, errors))
                        ok = false;
                    if(!checkMethodBody(nullptr, *inst->concreteKernel, errors))
                        ok = false;
                }
            }
            if(inst->concretePipeline){
                if(!inst->isImported && inst->concretePipeline->hasGpuCpuThreshold)
                    checkThreshold(inst->concretePipeline->gpuCpuThresholdExpr, nullptr, inst->concretePipeline, inst->templatePipeline);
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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

