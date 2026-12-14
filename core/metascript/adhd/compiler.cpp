// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "compiler.h"

#include "cache_utils.h"
#include "clang/cpp_extern_trait_resolver.h"
#include "clang/cpp_header_importer.h"
#include "shader_metadata.h"
#include "slang/slang_extern_resolver.h"
#include "slang/slang_header_importer.h"
#include "codegen/codegen_common.h"
#include "codegen/cpp/cpp_backend.h"
#include "codegen/slang/slang_backend.h"
#include "parser/decl_parser.h"
#include "sema/type_checker.h"
#include "sema/type_utils.h"

#include <core/metascript/arena_names.h>
#include <core/metascript/preprocessor_semantics.h>

#include <global/algorithm.h>

#include <cstdio>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_compiler{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct FreshInjectedModule{
    u32 moduleIndex = 0u;
    MStringView resolvedKey;
    MStringView cppNamespace;
};

struct ModuleRenameMaps{
    HashMap<MStringView, MStringView, MetaArena, MStringViewHash> typeRenames;
    HashMap<MStringView, MStringView, MetaArena, MStringViewHash> valueRenames;
    HashMap<MStringView, MStringView, MetaArena, MStringViewHash> freeFnRenames;

    explicit ModuleRenameMaps(MetaArena& arena)noexcept
        : typeRenames(arena)
        , valueRenames(arena)
        , freeFnRenames(arena)
    {}
};

[[nodiscard]] MStringView AllocPrefixedName(MetaArena& arena, const u32 moduleIndex, const MStringView orig){
    char prefix[32];
    const int n = ::std::snprintf(prefix, sizeof(prefix), "__m%u_", moduleIndex);
    MString buf(arena);
    if(n > 0)
        buf.append(prefix, static_cast<usize>(n));
    buf.append(orig.data(), orig.size());
    return InternArenaString(arena, MStringView(buf.data(), buf.size()));
}

[[nodiscard]] b8 IsShadowedName(const MVector<MStringView>& shadows, const MStringView name)noexcept{
    for(usize i = shadows.size(); i > 0u; --i){
        if(shadows[i - 1u] == name)
            return true;
    }
    return false;
}

void RewriteExpr(const ModuleRenameMaps& maps, b8 isCallee, Expr* expr, MVector<MStringView>& shadows, MetaArena& arena);

void RewriteTypeRef(const ModuleRenameMaps& maps, TypeRef* const tr, MVector<MStringView>& shadows, MetaArena& arena){
    if(!tr)
        return;
    if(!tr->name.empty() && !IsShadowedName(shadows, tr->name)){
        if(const auto it = maps.typeRenames.find(tr->name); it != maps.typeRenames.end())
            tr->name = it.value();
    }
    for(TypeArg& arg : tr->templateArgs){
        RewriteTypeRef(maps, arg.type, shadows, arena);
        RewriteExpr(maps, false, arg.constantExpr, shadows, arena);
    }
    RewriteTypeRef(maps, tr->funcReturnType, shadows, arena);
    for(FuncParamType& fp : tr->funcParams)
        RewriteTypeRef(maps, fp.type, shadows, arena);
}

void RewriteTemplateParamsAndPushShadows(
    const ModuleRenameMaps& maps,
    MVector<TemplateParamDecl>& tparams,
    MVector<MStringView>& shadows,
    MetaArena& arena
){
    for(TemplateParamDecl& tp : tparams){
        RewriteTypeRef(maps, tp.constValueType, shadows, arena);
        for(TypeRef* bound : tp.interfaceBounds)
            RewriteTypeRef(maps, bound, shadows, arena);
        if(!tp.name.empty())
            shadows.push_back(tp.name);
    }
}

void RewriteStmt(const ModuleRenameMaps& maps, Stmt* stmt, MVector<MStringView>& shadows, MetaArena& arena);

void RewriteExpr(const ModuleRenameMaps& maps, const b8 isCallee, Expr* const expr, MVector<MStringView>& shadows, MetaArena& arena){
    if(!expr)
        return;

    RewriteTypeRef(maps, expr->targetType, shadows, arena);
    for(TypeArg& ta : expr->callTemplateArgs){
        RewriteTypeRef(maps, ta.type, shadows, arena);
        RewriteExpr(maps, false, ta.constantExpr, shadows, arena);
    }
    for(TypeArg& ta : expr->deducedTemplateArgs){
        RewriteTypeRef(maps, ta.type, shadows, arena);
        RewriteExpr(maps, false, ta.constantExpr, shadows, arena);
    }
    for(Expr* arg : expr->arguments)
        RewriteExpr(maps, false, arg, shadows, arena);

    switch(expr->kind){
    case ExprKind::Call:
        RewriteExpr(maps, true, expr->lhs, shadows, arena);
        return;
    case ExprKind::MemberAccess:
        RewriteExpr(maps, false, expr->lhs, shadows, arena);
        return;
    case ExprKind::ScopeAccess:{
        if(expr->lhs){
            RewriteExpr(maps, false, expr->lhs, shadows, arena);
        }
        else if(!expr->scopeChain.empty() && !IsShadowedName(shadows, expr->scopeChain[0])){
            if(const auto it = maps.typeRenames.find(expr->scopeChain[0]); it != maps.typeRenames.end()){
                expr->scopeChain[0] = it.value();
            }
            else if(expr->scopeChain.size() >= 2u){
                if(const auto fnIt = maps.freeFnRenames.find(expr->scopeChain[0]); fnIt != maps.freeFnRenames.end())
                    expr->scopeChain[0] = fnIt.value();
            }
            else if(const auto valIt = maps.valueRenames.find(expr->scopeChain[0]); valIt != maps.valueRenames.end()){
                expr->scopeChain[0] = valIt.value();
            }
        }
        return;
    }
    case ExprKind::Identifier:{
        if(expr->text.empty() || IsShadowedName(shadows, expr->text))
            return;
        if(isCallee){
            if(const auto fnIt = maps.freeFnRenames.find(expr->text); fnIt != maps.freeFnRenames.end()){
                expr->text = fnIt.value();
                return;
            }
            if(const auto tyIt = maps.typeRenames.find(expr->text); tyIt != maps.typeRenames.end()){
                expr->text = tyIt.value();
                return;
            }
            if(const auto valIt = maps.valueRenames.find(expr->text); valIt != maps.valueRenames.end())
                expr->text = valIt.value();
            return;
        }
        if(const auto valIt = maps.valueRenames.find(expr->text); valIt != maps.valueRenames.end()){
            expr->text = valIt.value();
            return;
        }
        if(const auto tyIt = maps.typeRenames.find(expr->text); tyIt != maps.typeRenames.end())
            expr->text = tyIt.value();
        return;
    }
    case ExprKind::Lambda:{
        const usize savedShadowCount = shadows.size();
        for(const LambdaCapture& cap : expr->lambdaCaptures){
            if(!cap.name.empty())
                shadows.push_back(cap.name);
        }
        for(ParamDecl& lp : expr->lambdaParams){
            RewriteTypeRef(maps, lp.type, shadows, arena);
            if(!lp.name.empty())
                shadows.push_back(lp.name);
        }
        RewriteTypeRef(maps, expr->lambdaReturnType, shadows, arena);
        for(Stmt* st : expr->lambdaBody)
            RewriteStmt(maps, st, shadows, arena);
        shadows.resize(savedShadowCount);
        return;
    }
    default:
        RewriteExpr(maps, false, expr->lhs, shadows, arena);
        RewriteExpr(maps, false, expr->rhs, shadows, arena);
        return;
    }
}

void RewriteStmtList(const ModuleRenameMaps& maps, MVector<Stmt*>& stmts, MVector<MStringView>& shadows, MetaArena& arena){
    const usize savedShadowCount = shadows.size();
    for(Stmt* st : stmts)
        RewriteStmt(maps, st, shadows, arena);
    shadows.resize(savedShadowCount);
}

void RewriteStmt(const ModuleRenameMaps& maps, Stmt* const stmt, MVector<MStringView>& shadows, MetaArena& arena){
    if(!stmt)
        return;
    if(stmt->kind == StmtKind::VarDecl){
        RewriteTypeRef(maps, stmt->varType, shadows, arena);
        RewriteExpr(maps, false, stmt->expr, shadows, arena);
        for(Expr* arg : stmt->arguments)
            RewriteExpr(maps, false, arg, shadows, arena);
        if(!stmt->name.empty())
            shadows.push_back(stmt->name);
        return;
    }
    if(stmt->kind == StmtKind::ForRange || stmt->kind == StmtKind::ParallelForRange){
        RewriteTypeRef(maps, stmt->varType, shadows, arena);
        RewriteExpr(maps, false, stmt->expr, shadows, arena);
        const usize savedShadowCount = shadows.size();
        if(!stmt->name.empty())
            shadows.push_back(stmt->name);
        RewriteStmtList(maps, stmt->statements, shadows, arena);
        shadows.resize(savedShadowCount);
        return;
    }

    const usize savedShadowCount = shadows.size();
    RewriteTypeRef(maps, stmt->varType, shadows, arena);
    RewriteTypeRef(maps, stmt->gpuForRangeElemType, shadows, arena);
    RewriteExpr(maps, false, stmt->gpuCommandExpr, shadows, arena);
    RewriteExpr(maps, false, stmt->gpuCpuThresholdExpr, shadows, arena);
    RewriteExpr(maps, false, stmt->gpuShaderVariantExpr, shadows, arena);
    RewriteExpr(maps, false, stmt->gpuForIndirectBuf, shadows, arena);
    RewriteExpr(maps, false, stmt->gpuForIndirectOffset, shadows, arena);
    RewriteExpr(maps, false, stmt->gpuForRangeExpr, shadows, arena);
    for(Expr* arg : stmt->arguments)
        RewriteExpr(maps, false, arg, shadows, arena);

    if(stmt->initStmt)
        RewriteStmt(maps, stmt->initStmt, shadows, arena);
    for(Stmt* gs : stmt->gpuForInitStmts)
        RewriteStmt(maps, gs, shadows, arena);

    RewriteExpr(maps, false, stmt->expr, shadows, arena);
    RewriteExpr(maps, false, stmt->condition, shadows, arena);
    RewriteExpr(maps, false, stmt->stepExpr, shadows, arena);
    for(Expr* e : stmt->gpuForCounts)
        RewriteExpr(maps, false, e, shadows, arena);
    for(Expr* e : stmt->gpuForStarts)
        RewriteExpr(maps, false, e, shadows, arena);
    for(Expr* e : stmt->gpuForSteps)
        RewriteExpr(maps, false, e, shadows, arena);
    for(Expr* e : stmt->gpuForConditions)
        RewriteExpr(maps, false, e, shadows, arena);
    for(Expr* e : stmt->gpuForStepExprs)
        RewriteExpr(maps, false, e, shadows, arena);
    for(TypeRef* axisType : stmt->gpuForAxisTypes)
        RewriteTypeRef(maps, axisType, shadows, arena);
    for(Expr* e : stmt->gpuNumThreadExprs)
        RewriteExpr(maps, false, e, shadows, arena);
    RewriteExpr(maps, false, stmt->gpuWaveSizeExpr, shadows, arena);

    RewriteStmtList(maps, stmt->statements, shadows, arena);
    RewriteStmtList(maps, stmt->elseStatements, shadows, arena);
    for(SwitchCase& sc : stmt->switchCases){
        RewriteExpr(maps, false, sc.matchExpr, shadows, arena);
        RewriteStmtList(maps, sc.statements, shadows, arena);
    }
    shadows.resize(savedShadowCount);
}

void RewriteMethodDecl(const ClassDecl* const ownerClass, const ModuleRenameMaps& maps, MethodDecl& method, MVector<MStringView>& shadows, MetaArena& arena){
    const usize savedShadowCount = shadows.size();
    if(ownerClass){
        for(const TemplateParamDecl& tp : ownerClass->templateParams){
            if(!tp.name.empty())
                shadows.push_back(tp.name);
        }
        for(const FieldDecl* f : ownerClass->fields){
            if(f && !f->name.empty())
                shadows.push_back(f->name);
        }
        for(const MethodDecl* m : ownerClass->methods){
            if(m && !m->name.empty() && !m->isConstructor && !m->isDestructor)
                shadows.push_back(m->name);
        }
    }
    else{
        RewriteTemplateParamsAndPushShadows(maps, method.ownerTemplateParamDecls, shadows, arena);
    }
    RewriteTemplateParamsAndPushShadows(maps, method.templateParams, shadows, arena);
    RewriteTypeRef(maps, method.returnType, shadows, arena);
    for(ParamDecl& p : method.params){
        RewriteTypeRef(maps, p.type, shadows, arena);
        if(!p.name.empty())
            shadows.push_back(p.name);
    }
    for(Expr* e : method.numThreadExprs)
        RewriteExpr(maps, false, e, shadows, arena);
    RewriteExpr(maps, false, method.waveSizeExpr, shadows, arena);
    RewriteExpr(maps, false, method.outputControlPointsExpr, shadows, arena);
    RewriteExpr(maps, false, method.maxTessFactorExpr, shadows, arena);
    RewriteExpr(maps, false, method.maxVertexCountExpr, shadows, arena);
    RewriteExpr(maps, false, method.geometryInstanceCountExpr, shadows, arena);
    RewriteStmtList(maps, method.body, shadows, arena);
    shadows.resize(savedShadowCount);
}

[[nodiscard]] b8 IsolateInjectedModulesAndBuildBindings(
    const Compiler::CompileOptions& options,
    Span<const u8> activeDispatchTableFlags,
    const HashMap<MStringView, MStringView, MetaArena, MStringViewHash>& origPathToResolvedKey,
    const Span<const FreshInjectedModule> freshInjectedModules,
    TranslationUnit& unit,
    MetaArena& arena,
    Alloc::ScratchArena& scratchArena,
    MVector<ParseError>& errors
){
    HashMap<MStringView, const FreshInjectedModule*, MetaArena, MStringViewHash> freshByKey(arena);
    for(const FreshInjectedModule& fim : freshInjectedModules)
        freshByKey.emplace(fim.resolvedKey, &fim);

    const auto findInjectedNs = [&](const b8 isImported, const MStringView sourceFile)noexcept -> MStringView{
        if(!isImported || sourceFile.empty())
            return {};
        if(const auto it = freshByKey.find(sourceFile); it != freshByKey.end())
            return it.value()->cppNamespace;
        return {};
    };

    for(EnumDecl* ed : unit.enums){
        if(!ed)
            continue;
        if(const MStringView ns = findInjectedNs(ed->isImported, ed->importedSourceFile); !ns.empty())
            ed->cppNamespace = ns;
    }
    for(InterfaceDecl* id : unit.interfaces){
        if(!id)
            continue;
        if(const MStringView ns = findInjectedNs(id->isImported, id->importedSourceFile); !ns.empty())
            id->cppNamespace = ns;
    }
    for(ClassDecl* cls : unit.classes){
        if(!cls)
            continue;
        if(const MStringView ns = findInjectedNs(cls->isImported, cls->importedSourceFile); !ns.empty()){
            cls->cppNamespace = ns;
            for(MethodDecl* m : cls->methods){
                if(m)
                    m->cppNamespace = ns;
            }
        }
    }
    for(TypeAliasDecl* ta : unit.typeAliases){
        if(!ta)
            continue;
        if(const MStringView ns = findInjectedNs(ta->isImported, ta->importedSourceFile); !ns.empty())
            ta->cppNamespace = ns;
    }
    for(Stmt* st : unit.globalConstants){
        if(!st)
            continue;
        if(const MStringView ns = findInjectedNs(st->isImported, st->importedSourceFile); !ns.empty())
            st->cppNamespace = ns;
    }
    for(MethodDecl* fn : unit.freeFunctions){
        if(!fn)
            continue;
        if(const MStringView ns = findInjectedNs(fn->isImported, fn->importedSourceFile); !ns.empty())
            fn->cppNamespace = ns;
    }
    for(MethodDecl* om : unit.outOfLineMethods){
        if(!om)
            continue;
        if(const MStringView ns = findInjectedNs(om->isImported, om->importedSourceFile); !ns.empty())
            om->cppNamespace = ns;
    }
    for(ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(!sg)
            continue;
        if(const MStringView ns = findInjectedNs(sg->isImported, sg->importedSourceFile); !ns.empty())
            sg->cppNamespace = ns;
    }
    for(GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst)
            continue;
        if(const MStringView ns = findInjectedNs(inst->isImported, inst->importedSourceFile); !ns.empty())
            inst->cppNamespace = ns;
    }

    HashSet<MStringView, MetaArena, MStringViewHash> takenTypeNames(arena);
    HashSet<MStringView, MetaArena, MStringViewHash> takenValueNames(arena);
    HashSet<MStringView, MetaArena, MStringViewHash> takenFreeFnNames(arena);
    const auto isFresh = [&](const b8 isImported, const MStringView sourceFile)noexcept -> b8{
        return isImported && !sourceFile.empty() && freshByKey.find(sourceFile) != freshByKey.end();
    };
    for(const EnumDecl* ed : unit.enums){
        if(ed && !isFresh(ed->isImported, ed->importedSourceFile) && !ed->name.empty())
            takenTypeNames.insert(ed->name);
    }
    for(const InterfaceDecl* id : unit.interfaces){
        if(id && !isFresh(id->isImported, id->importedSourceFile) && !id->name.empty())
            takenTypeNames.insert(id->name);
    }
    for(const ClassDecl* cls : unit.classes){
        if(cls && !isFresh(cls->isImported, cls->importedSourceFile) && !cls->name.empty())
            takenTypeNames.insert(cls->name);
    }
    for(const TypeAliasDecl* ta : unit.typeAliases){
        if(ta && !isFresh(ta->isImported, ta->importedSourceFile) && !ta->name.empty())
            takenTypeNames.insert(ta->name);
    }
    for(const Stmt* st : unit.globalConstants){
        if(st && !isFresh(st->isImported, st->importedSourceFile) && !st->name.empty())
            takenValueNames.insert(st->name);
    }
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && !isFresh(sg->isImported, sg->importedSourceFile) && !sg->name.empty())
            takenValueNames.insert(sg->name);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !isFresh(fn->isImported, fn->importedSourceFile) && !fn->name.empty())
            takenFreeFnNames.insert(fn->name);
    }

    HashMap<MStringView, HashMap<MStringView, const ClassDecl*, MetaArena, MStringViewHash>, MetaArena, MStringViewHash> classByResolvedKeyAndOrigName(arena);
    for(const ClassDecl* cls : unit.classes){
        if(!cls || isFresh(cls->isImported, cls->importedSourceFile) || cls->name.empty())
            continue;
        if(!cls->importedSourceFile.empty()){
            auto [it, inserted] = classByResolvedKeyAndOrigName.try_emplace(cls->importedSourceFile, HashMap<MStringView, const ClassDecl*, MetaArena, MStringViewHash>(arena));
            it.value().emplace(cls->name, cls);
        }
    }

    struct IsolatedModuleRenameEntry{
        MStringView resolvedKey;
        ModuleRenameMaps maps;

        IsolatedModuleRenameEntry(const MStringView inKey, MetaArena& inArena)noexcept
            : resolvedKey(inKey)
            , maps(inArena)
        {}
    };
    MVector<IsolatedModuleRenameEntry> moduleRenameEntries(arena);
    moduleRenameEntries.reserve(freshInjectedModules.size());

    for(const FreshInjectedModule& fim : freshInjectedModules){
        moduleRenameEntries.emplace_back(fim.resolvedKey, arena);
        ModuleRenameMaps& maps = moduleRenameEntries.back().maps;
        HashMap<MStringView, const ClassDecl*, MetaArena, MStringViewHash> localOrigClasses(arena);

        const auto allocateUniqueName = [&](HashSet<MStringView, MetaArena, MStringViewHash>& taken, const MStringView orig) -> MStringView{
            MStringView candidate = AllocPrefixedName(arena, fim.moduleIndex, orig);
            u32 attempt = 0u;
            while(taken.find(candidate) != taken.end()){
                ++attempt;
                char buf[40];
                const int n = ::std::snprintf(buf, sizeof(buf), "__m%u_%u_", fim.moduleIndex, attempt);
                MString s(arena);
                if(n > 0)
                    s.append(buf, static_cast<usize>(n));
                s.append(orig.data(), orig.size());
                candidate = InternArenaString(arena, MStringView(s.data(), s.size()));
            }
            taken.insert(candidate);
            return candidate;
        };

        const auto renameTypeIfNeeded = [&](MStringView& name){
            if(name.empty())
                return;
            if(const auto it = maps.typeRenames.find(name); it != maps.typeRenames.end()){
                name = it.value();
                return;
            }
            if(takenTypeNames.find(name) != takenTypeNames.end()){
                const MStringView newName = allocateUniqueName(takenTypeNames, name);
                maps.typeRenames.emplace(name, newName);
                name = newName;
            }
            else{
                takenTypeNames.insert(name);
            }
        };

        for(EnumDecl* ed : unit.enums){
            if(ed && ed->isImported && ed->importedSourceFile == fim.resolvedKey)
                renameTypeIfNeeded(ed->name);
        }
        for(InterfaceDecl* id : unit.interfaces){
            if(id && id->isImported && id->importedSourceFile == fim.resolvedKey)
                renameTypeIfNeeded(id->name);
        }
        for(ClassDecl* cls : unit.classes){
            if(!cls || !cls->isImported || cls->importedSourceFile != fim.resolvedKey)
                continue;
            const MStringView origName = cls->name;
            renameTypeIfNeeded(cls->name);
            if(!origName.empty())
                localOrigClasses.emplace(origName, cls);
            if(cls->name != origName){
                for(MethodDecl* m : cls->methods){
                    if(!m)
                        continue;
                    if((m->isConstructor || m->isDestructor) && m->name == origName)
                        m->name = cls->name;
                    if(m->ownerClassName == origName)
                        m->ownerClassName = cls->name;
                }
            }
        }
        for(TypeAliasDecl* ta : unit.typeAliases){
            if(ta && ta->isImported && ta->importedSourceFile == fim.resolvedKey)
                renameTypeIfNeeded(ta->name);
        }
        for(Stmt* st : unit.globalConstants){
            if(!st || !st->isImported || st->importedSourceFile != fim.resolvedKey || st->name.empty())
                continue;
            if(takenValueNames.find(st->name) != takenValueNames.end()){
                const MStringView newName = allocateUniqueName(takenValueNames, st->name);
                maps.valueRenames.emplace(st->name, newName);
                st->name = newName;
            }
            else{
                takenValueNames.insert(st->name);
            }
        }
        for(ShaderGlobalDecl* sg : unit.shaderGlobals){
            if(!sg || !sg->isImported || sg->importedSourceFile != fim.resolvedKey || sg->name.empty())
                continue;
            if(takenValueNames.find(sg->name) != takenValueNames.end()){
                const MStringView newName = allocateUniqueName(takenValueNames, sg->name);
                maps.valueRenames.emplace(sg->name, newName);
                sg->name = newName;
            }
            else{
                takenValueNames.insert(sg->name);
            }
        }
        for(MethodDecl* fn : unit.freeFunctions){
            if(!fn || !fn->isImported || fn->importedSourceFile != fim.resolvedKey || fn->name.empty())
                continue;
            if(const auto it = maps.freeFnRenames.find(fn->name); it != maps.freeFnRenames.end()){
                fn->name = it.value();
            }
            else if(takenFreeFnNames.find(fn->name) != takenFreeFnNames.end()){
                const MStringView newName = allocateUniqueName(takenFreeFnNames, fn->name);
                maps.freeFnRenames.emplace(fn->name, newName);
                fn->name = newName;
            }
            else{
                takenFreeFnNames.insert(fn->name);
            }
        }
        classByResolvedKeyAndOrigName.emplace(fim.resolvedKey, Move(localOrigClasses));

        if(!maps.typeRenames.empty() || !maps.valueRenames.empty() || !maps.freeFnRenames.empty()){
            MVector<MStringView> shadows(arena);
            for(EnumDecl* ed : unit.enums){
                if(!ed || !ed->isImported || ed->importedSourceFile != fim.resolvedKey)
                    continue;
                for(EnumEntry& ee : ed->entries)
                    RewriteExpr(maps, false, ee.valueExpr, shadows, arena);
            }
            for(InterfaceDecl* id : unit.interfaces){
                if(!id || !id->isImported || id->importedSourceFile != fim.resolvedKey)
                    continue;
                const usize savedShadowCount = shadows.size();
                RewriteTemplateParamsAndPushShadows(maps, id->templateParams, shadows, arena);
                for(TypeRef* base : id->baseInterfaces)
                    RewriteTypeRef(maps, base, shadows, arena);
                for(MethodDecl* m : id->methods){
                    if(m)
                        RewriteMethodDecl(nullptr, maps, *m, shadows, arena);
                }
                shadows.resize(savedShadowCount);
            }
            for(ClassDecl* cls : unit.classes){
                if(!cls || !cls->isImported || cls->importedSourceFile != fim.resolvedKey)
                    continue;
                for(MStringView& fc : cls->friendClasses){
                    if(const auto it = maps.typeRenames.find(fc); it != maps.typeRenames.end())
                        fc = it.value();
                }
                const usize savedShadowCount = shadows.size();
                RewriteTemplateParamsAndPushShadows(maps, cls->templateParams, shadows, arena);
                for(TypeRef* implIface : cls->implementedInterfaces)
                    RewriteTypeRef(maps, implIface, shadows, arena);
                RewriteExpr(maps, false, cls->gpuCpuThresholdExpr, shadows, arena);
                {
                    GpuPipelineStateDesc& ps = cls->pipelineState;
                    RewriteExpr(maps, false, ps.patchControlPointsExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.frontCounterClockwiseExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.depthClipEnableExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.depthBiasExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.depthBiasClampExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.slopeScaledDepthBiasExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.depthTestEnableExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.depthWriteEnableExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.stencilEnableExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.stencilReadMaskExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.stencilWriteMaskExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.stencilRefValueExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.dynamicStencilRefExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.alphaToCoverageEnableExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.sampleCountExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.maxRecursionDepthExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.allowOpacityMicromapsExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.allowClusterAccelerationStructuresExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.allowSpheresExpr, shadows, arena);
                    RewriteExpr(maps, false, ps.allowLinearSweptSpheresExpr, shadows, arena);
                    for(GpuPipelineBlendTargetState& bt : ps.blendTargets){
                        RewriteExpr(maps, false, bt.targetIndexExpr, shadows, arena);
                        RewriteExpr(maps, false, bt.blendEnableExpr, shadows, arena);
                        RewriteExpr(maps, false, bt.alphaToCoverageEnableExpr, shadows, arena);
                    }
                    for(GpuPipelineRayHitGroupState& hg : ps.rayHitGroups){
                        RewriteExpr(maps, false, hg.closestHitExpr, shadows, arena);
                        RewriteExpr(maps, false, hg.anyHitExpr, shadows, arena);
                        RewriteExpr(maps, false, hg.intersectionExpr, shadows, arena);
                    }
                }
                for(FieldDecl* f : cls->fields){
                    if(!f)
                        continue;
                    RewriteTypeRef(maps, f->type, shadows, arena);
                    RewriteExpr(maps, false, f->defaultExpr, shadows, arena);
                    for(Expr* arg : f->ctorArgs)
                        RewriteExpr(maps, false, arg, shadows, arena);
                }
                for(MethodDecl* m : cls->methods){
                    if(m)
                        RewriteMethodDecl(cls, maps, *m, shadows, arena);
                }
                shadows.resize(savedShadowCount);
            }
            for(TypeAliasDecl* ta : unit.typeAliases){
                if(ta && ta->isImported && ta->importedSourceFile == fim.resolvedKey){
                    const usize savedShadowCount = shadows.size();
                    RewriteTemplateParamsAndPushShadows(maps, ta->templateParams, shadows, arena);
                    RewriteTypeRef(maps, ta->aliasedType, shadows, arena);
                    shadows.resize(savedShadowCount);
                }
            }
            for(Stmt* st : unit.globalConstants){
                if(st && st->isImported && st->importedSourceFile == fim.resolvedKey)
                    RewriteStmt(maps, st, shadows, arena);
            }
            for(ShaderGlobalDecl* sg : unit.shaderGlobals){
                if(sg && sg->isImported && sg->importedSourceFile == fim.resolvedKey)
                    RewriteTypeRef(maps, sg->type, shadows, arena);
            }
            for(MethodDecl* fn : unit.freeFunctions){
                if(fn && fn->isImported && fn->importedSourceFile == fim.resolvedKey)
                    RewriteMethodDecl(nullptr, maps, *fn, shadows, arena);
            }
            for(MethodDecl* om : unit.outOfLineMethods){
                if(!om || !om->isImported || om->importedSourceFile != fim.resolvedKey)
                    continue;
                if(const auto it = maps.typeRenames.find(om->ownerClassName); it != maps.typeRenames.end())
                    om->ownerClassName = it.value();
                if(om->isConstructor || om->isDestructor){
                    if(const auto it = maps.typeRenames.find(om->name); it != maps.typeRenames.end())
                        om->name = it.value();
                }
                RewriteMethodDecl(nullptr, maps, *om, shadows, arena);
            }
            for(GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
                if(!inst || !inst->isImported || inst->importedSourceFile != fim.resolvedKey)
                    continue;
                if(const auto fnIt = maps.freeFnRenames.find(inst->targetName); fnIt != maps.freeFnRenames.end())
                    inst->targetName = fnIt.value();
                else if(const auto tyIt = maps.typeRenames.find(inst->targetName); tyIt != maps.typeRenames.end())
                    inst->targetName = tyIt.value();
                for(TypeArg& ta : inst->templateArgs){
                    RewriteTypeRef(maps, ta.type, shadows, arena);
                    RewriteExpr(maps, false, ta.constantExpr, shadows, arena);
                }
            }
        }
    }

    unit.emitOnlyProgrammaticGpuEntrypoints = options.emitOnlyProgrammaticGpuEntrypoints;

    const auto findModuleRenameMaps = [&](const MStringView resolvedKey)noexcept -> const ModuleRenameMaps*{
        for(const IsolatedModuleRenameEntry& entry : moduleRenameEntries){
            if(entry.resolvedKey == resolvedKey)
                return &entry.maps;
        }
        return nullptr;
    };

    for(const Compiler::ProgrammaticGpuInstantiation& pInst : options.programmaticGpuInstantiations){
        if(pInst.targetName.empty()){
            errors.push_back(ParseError{1u, 1u, MString("programmatic 'gpu_instantiate' target name must not be empty", arena)});
            return false;
        }
        MString argListText(arena);
        argListText.push_back('<');
        for(usize ai = 0u; ai < pInst.templateArgs.size(); ++ai){
            if(ai > 0u)
                argListText.append(", ");
            const MStringView rawArg = TrimView(MStringView(pInst.templateArgs[ai].data(), pInst.templateArgs[ai].size()));
            argListText.append(rawArg.data(), rawArg.size());
        }
        argListText.push_back('>');

        ScopedAstNodePool astScope(unit.astNodePool);
        const MStringView internedArgList = InternArenaString(arena, MStringView(argListText.data(), argListText.size()));
        ParserCursor argCursor(arena, scratchArena, errors, internedArgList, nullptr);
        TypeParser argTypeParser(argCursor);
        MVector<TypeArg> parsedArgs(arena);
        if(!argTypeParser.parseTypeArgList(parsedArgs) || argTypeParser.hasPendingRightAngles())
            return false;
        if(!argCursor.check(TokenType::EndOfFile)){
            errors.push_back(ParseError{1u, 1u, MString("unexpected trailing tokens in programmatic 'gpu_instantiate' template arguments", arena)});
            return false;
        }

        MStringView targetName = InternArenaString(arena, pInst.targetName);
        MVector<MStringView> emptyShadows(arena);
        for(const MString& modPath : pInst.extraModulePaths){
            const MStringView modPathView(modPath.data(), modPath.size());
            const auto keyIt = origPathToResolvedKey.find(modPathView);
            if(keyIt == origPathToResolvedKey.end())
                continue;
            const ModuleRenameMaps* modMaps = findModuleRenameMaps(keyIt.value());
            if(!modMaps)
                continue;
            if(const auto fnIt = modMaps->freeFnRenames.find(targetName); fnIt != modMaps->freeFnRenames.end())
                targetName = fnIt.value();
            else if(const auto tyIt = modMaps->typeRenames.find(targetName); tyIt != modMaps->typeRenames.end())
                targetName = tyIt.value();
            for(TypeArg& ta : parsedArgs){
                RewriteTypeRef(*modMaps, ta.type, emptyShadows, arena);
                RewriteExpr(*modMaps, false, ta.constantExpr, emptyShadows, arena);
            }
        }

        GpuTemplateInstantiation* inst = AllocateAstNode<GpuTemplateInstantiation>(arena);
        inst->targetName = targetName;
        inst->templateArgs = Move(parsedArgs);
        inst->shaderCustomName = InternArenaString(arena, pInst.shaderCustomName);
        inst->shaderOptLevel = InternArenaString(arena, pInst.shaderOptLevel);
        inst->hasShaderOpt = pInst.hasShaderOpt;
        inst->span = SourceSpan{1u, 1u, 0u};
        inst->isImported = false;
        inst->isProgrammatic = true;
        unit.gpuTemplateInstantiations.push_back(inst);
    }

    for(usize ti = 0u; ti < options.interfaceDispatchTables.size(); ++ti){
        if(ti < activeDispatchTableFlags.size() && activeDispatchTableFlags[ti] == 0u)
            continue;
        const Compiler::InterfaceDispatchTable& tableOpt = options.interfaceDispatchTables[ti];
        ResolvedInterfaceDispatchTable resolvedTable(arena);
        resolvedTable.interfaceName = InternArenaString(arena, tableOpt.interfaceName);
        for(const Compiler::InterfaceDispatchEntry& entryOpt : tableOpt.entries){
            const ClassDecl* foundCls = nullptr;
            if(!entryOpt.sourceFilePath.empty()){
                const auto keyIt = origPathToResolvedKey.find(entryOpt.sourceFilePath);
                if(keyIt != origPathToResolvedKey.end()){
                    if(const auto modMapIt = classByResolvedKeyAndOrigName.find(keyIt.value()); modMapIt != classByResolvedKeyAndOrigName.end()){
                        if(const auto clsIt = modMapIt.value().find(entryOpt.className); clsIt != modMapIt.value().end())
                            foundCls = clsIt.value();
                    }
                    if(!foundCls){
                        for(const ClassDecl* cls : unit.classes){
                            if(cls && cls->isImported && cls->importedSourceFile == keyIt.value() && cls->name == entryOpt.className){
                                foundCls = cls;
                                break;
                            }
                        }
                    }
                }
            }
            else{
                usize matchCount = 0u;
                for(const ClassDecl* cls : unit.classes){
                    if(cls && !isFresh(cls->isImported, cls->importedSourceFile) && cls->name == entryOpt.className){
                        foundCls = cls;
                        ++matchCount;
                    }
                }
                if(matchCount == 0u){
                    for(const ClassDecl* cls : unit.classes){
                        if(cls && cls->name == entryOpt.className){
                            foundCls = cls;
                            ++matchCount;
                        }
                    }
                }
                if(matchCount > 1u){
                    errors.push_back(ParseError{1u, 1u, MString("ambiguous interface dispatch implementation class name without sourceFilePath", arena)});
                    return false;
                }
            }
            if(!foundCls){
                errors.push_back(ParseError{1u, 1u, MString("failed to resolve interface dispatch implementation class", arena)});
                return false;
            }
            resolvedTable.entries.push_back(ResolvedInterfaceDispatchEntry{ entryOpt.dispatchId, foundCls });
        }
        unit.interfaceDispatchTables.push_back(Move(resolvedTable));
    }

    return true;
}

void CollectGpuDependencies(
    const TranslationUnit& unit,
    const Preprocessor& preprocessor,
    MetaArena& arena,
    MVector<MString>& outGpuDependencies
){
    outGpuDependencies.clear();

    MStringMap<u8> gpuDepSet(arena);
    MVector<MString> queue(arena);
    const auto seedDep = [&](const MStringView path){
        if(path.empty() || path == PreprocessorSemantics::s_RootFileKey)
            return;
        if(gpuDepSet.find(path) != gpuDepSet.end())
            return;
        gpuDepSet.emplace(MString(path.data(), path.size(), arena), 1u);
        queue.emplace_back(path.data(), path.size(), arena);
    };

    for(const EnumDecl* ed : unit.enums){
        if(ed && ed->isGpuReachable)
            seedDep(ed->importedSourceFile);
    }
    for(const TypeAliasDecl* ta : unit.typeAliases){
        if(ta && ta->isGpuReachable)
            seedDep(ta->importedSourceFile);
    }
    for(const Stmt* st : unit.globalConstants){
        if(st && st->isGpuReachable)
            seedDep(st->importedSourceFile);
    }
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && sg->isGpuReachable)
            seedDep(sg->importedSourceFile);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isGpuReachable)
            seedDep(fn->importedSourceFile);
    }
    for(const MethodDecl* m : unit.outOfLineMethods){
        if(m && m->isGpuReachable)
            seedDep(m->importedSourceFile);
    }
    for(const InterfaceDecl* id : unit.interfaces){
        if(!id)
            continue;
        if(id->isGpuReachable)
            seedDep(id->importedSourceFile);
        for(const MethodDecl* m : id->methods){
            if(m && m->isGpuReachable)
                seedDep(m->importedSourceFile);
        }
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls)
            continue;
        if(cls->isGpuReachable)
            seedDep(cls->importedSourceFile);
        for(const MethodDecl* m : cls->methods){
            if(m && m->isGpuReachable)
                seedDep(m->importedSourceFile);
        }
    }
    for(const ClassTemplateInstantiation* inst : unit.templateInstantiations){
        if(inst && inst->templateDecl && inst->templateDecl->isGpuReachable)
            seedDep(inst->templateDecl->importedSourceFile);
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst)
            continue;
        seedDep(inst->importedSourceFile);
        if(inst->templateKernel)
            seedDep(inst->templateKernel->importedSourceFile);
        if(inst->templatePipeline)
            seedDep(inst->templatePipeline->importedSourceFile);
        if(inst->concreteKernel)
            seedDep(inst->concreteKernel->importedSourceFile);
        if(inst->concretePipeline){
            seedDep(inst->concretePipeline->importedSourceFile);
            for(const MethodDecl* m : inst->concretePipeline->methods){
                if(m && m->isGpuReachable)
                    seedDep(m->importedSourceFile);
            }
        }
    }
    for(const ResolvedInterfaceDispatchTable& tbl : unit.interfaceDispatchTables){
        if(!tbl.iface || !tbl.iface->isGpuReachable)
            continue;
        seedDep(tbl.iface->importedSourceFile);
        for(const ResolvedInterfaceDispatchEntry& entry : tbl.entries){
            if(entry.implClass)
                seedDep(entry.implClass->importedSourceFile);
        }
    }

    for(const MString& key : unit.injectedModuleResolvedKeys)
        seedDep(MStringView(key.data(), key.size()));
    for(const MString& slangFile : unit.resolvedSlangFiles)
        seedDep(MStringView(slangFile.data(), slangFile.size()));
    for(const MString& macroFile : preprocessor.macroDefiningFiles())
        seedDep(MStringView(macroFile.data(), macroFile.size()));

    for(usize qIdx = 0u; qIdx < queue.size(); ++qIdx){
        const MStringView cur(queue[qIdx].data(), queue[qIdx].size());
        const Span<const MString> parents = preprocessor.includeParents(cur);
        b8 connected = false;
        for(const MString& p : parents){
            const MStringView pv(p.data(), p.size());
            if(pv.empty() || gpuDepSet.find(pv) != gpuDepSet.end()){
                connected = true;
                break;
            }
        }
        if(connected)
            continue;
        for(const MString& p : parents){
            const MStringView pv(p.data(), p.size());
            if(!pv.empty())
                seedDep(pv);
        }
    }

    outGpuDependencies.reserve(queue.size());
    for(MString& dep : queue)
        outGpuDependencies.push_back(Move(dep));
    Sort(outGpuDependencies.begin(), outGpuDependencies.end(), [](const MString& lhs, const MString& rhs)noexcept{
        return MStringView(lhs.data(), lhs.size()) < MStringView(rhs.data(), rhs.size());
    });
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


thread_local AstNodePool* AstNodePool::s_ActivePool = nullptr;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 Compiler::Compile(const CompileOptions& options, MetaArena& arena, CompileResult& outResult){
    const MStringView preludeError = BuiltinPreludeLoadError();
    if(!preludeError.empty()){
        outResult.errors.push_back(ParseError{1u, 1u, MString(preludeError.data(), preludeError.size(), arena)});
        return false;
    }

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);

    Preprocessor preprocessor(arena, scratchArena, outResult.errors, options.includeResolver, false);
    preprocessor.defineObjectMacros(options.macroDefinitions);
    preprocessor.defineObjectMacros(options.shaderVariantDefines);
    if(!preprocessor.process(options.source, outResult.preprocessedSource))
        return false;

    HashMap<MStringView, MStringView, MetaArena, MStringViewHash> origPathToResolvedKey(arena);
    MVector<__hidden_adhd_compiler::FreshInjectedModule> freshInjectedModules(arena);
    MVector<u8> activeDispatchTableFlags(arena);
    activeDispatchTableFlags.resize(options.interfaceDispatchTables.size(), 0u);
    {
        u32 nextInjectedIdx = 0u;
        const auto loadExternalModule = [&](const MStringView rawPath) -> b8{
            const MStringView modPath = TrimView(rawPath);
            if(modPath.empty())
                return true;
            if(origPathToResolvedKey.find(modPath) != origPathToResolvedKey.end())
                return true;
            MString resolvedKey(arena);
            b8 freshlyLoaded = false;
            if(!preprocessor.includeAdditionalModule(modPath, outResult.preprocessedSource, resolvedKey, freshlyLoaded))
                return false;
            const MStringView internedPath = InternArenaString(arena, modPath);
            const MStringView internedKey = InternArenaString(arena, MStringView(resolvedKey.data(), resolvedKey.size()));
            origPathToResolvedKey.emplace(internedPath, internedKey);
            if(freshlyLoaded){
                ++nextInjectedIdx;
                char nsBuf[32];
                const int n = ::std::snprintf(nsBuf, sizeof(nsBuf), "__adhd_mod_%u", nextInjectedIdx);
                MString nsStr(arena);
                if(n > 0)
                    nsStr.append(nsBuf, static_cast<usize>(n));
                const MStringView internedNs = InternArenaString(arena, MStringView(nsStr.data(), nsStr.size()));
                outResult.unit.injectedModuleNamespaces.emplace_back(internedNs.data(), internedNs.size(), arena);
                outResult.unit.injectedModuleResolvedKeys.emplace_back(internedKey.data(), internedKey.size(), arena);
                freshInjectedModules.push_back(__hidden_adhd_compiler::FreshInjectedModule{ nextInjectedIdx, internedKey, internedNs });
            }
            return true;
        };

        for(const ProgrammaticGpuInstantiation& instOpt : options.programmaticGpuInstantiations){
            for(const MString& extraMod : instOpt.extraModulePaths){
                if(!loadExternalModule(MStringView(extraMod.data(), extraMod.size())))
                    return false;
            }
        }
        if(!options.interfaceDispatchTables.empty()){
            b8 dispatchProgress = true;
            MVector<MString> detectedDispatchInterfaces(arena);
            while(dispatchProgress){
                dispatchProgress = false;
                detectedDispatchInterfaces.clear();
                const MStringView currentSourceView(outResult.preprocessedSource.data(), outResult.preprocessedSource.size());
                if(!ShaderMetadataExtractor::ScanInterfaceDispatchUsages(currentSourceView, arena, detectedDispatchInterfaces))
                    return false;
                for(usize ti = 0u; ti < options.interfaceDispatchTables.size(); ++ti){
                    if(activeDispatchTableFlags[ti] != 0u)
                        continue;
                    const InterfaceDispatchTable& tableOpt = options.interfaceDispatchTables[ti];
                    b8 matchedUsage = tableOpt.interfaceName.empty();
                    if(!matchedUsage){
                        for(const MString& usedIface : detectedDispatchInterfaces){
                            if(MStringView(usedIface.data(), usedIface.size()) == tableOpt.interfaceName){
                                matchedUsage = true;
                                break;
                            }
                        }
                    }
                    if(!matchedUsage)
                        continue;
                    activeDispatchTableFlags[ti] = 1u;
                    dispatchProgress = true;
                    for(const InterfaceDispatchEntry& entryOpt : tableOpt.entries){
                        if(!loadExternalModule(entryOpt.sourceFilePath))
                            return false;
                    }
                }
            }
        }
    }

    const Span<const MString> incFiles = preprocessor.includedFiles();
    const Span<const MString> incResolvedKeys = preprocessor.includedFileResolvedKeys();
    for(usize i = 0u; i < incFiles.size(); ++i){
        const MString& inc = incFiles[i];
        const MStringView incView(inc.data(), inc.size());
        if(!PreprocessorSemantics::IsAllowedIncludePath(incView, false)){
            outResult.errors.push_back(ParseError{1u, 1u, MString("#include in adhd may only include '.adhd' files; bind C++ headers via typed 'extern' declarations and separate '.h'/'.cpp' files", arena)});
            return false;
        }
        if(HasAdhdExtension(incView)){
            outResult.unit.includedAdhdFiles.push_back(inc);
            if(i < incResolvedKeys.size())
                outResult.unit.includedAdhdResolvedKeys.push_back(incResolvedKeys[i]);
            else
                outResult.unit.includedAdhdResolvedKeys.push_back(MString(arena));
        }
    }
    outResult.unit.sourceVirtualFilePath = InternArenaString(arena, options.virtualFilePath);
    outResult.unit.sourceFiles.clear();
    outResult.unit.sourceFiles.emplace_back(options.virtualFilePath.data(), options.virtualFilePath.size(), arena);

    const Span<const MString> resolvedIncludes = preprocessor.resolvedIncludedFiles();
    for(usize i = 0u; i < resolvedIncludes.size(); ++i){
        const MString& resInc = resolvedIncludes[i];
        outResult.unit.resolvedIncludedFiles.push_back(resInc);
        outResult.unit.sourceFiles.push_back(resInc);
        const MStringView resView(resInc.data(), resInc.size());
        if(HasAdhdExtension(resView)){
            MString canonical = options.includeResolver
                ? options.includeResolver->resolveCanonicalIncludePath(resView, arena)
                : MString(arena);
            if(canonical.empty()){
                const MStringView spelling = preprocessor.includeSpelling(i);
                canonical.assign(spelling.data(), spelling.size());
            }
            outResult.unit.resolvedAdhdIncludes.push_back(TranslationUnit::ResolvedAdhdInclude{ resInc, Move(canonical) });
        }
    }
    const Span<const MString> macroCustomizedFiles = preprocessor.macroCustomizedFiles();
    outResult.unit.macroCustomizedAdhdFiles.reserve(macroCustomizedFiles.size());
    for(const MString& customizedFile : macroCustomizedFiles)
        outResult.unit.macroCustomizedAdhdFiles.push_back(customizedFile);

    const MStringView activeSource(outResult.preprocessedSource.data(), outResult.preprocessedSource.size());
    ParserCursor cursor(arena, scratchArena, outResult.errors, activeSource, &preprocessor);
    DeclParser declParser(cursor, activeSource, &preprocessor);
    declParser.setReservedShaderDefines(options.reservedShaderDefines);

    if(!declParser.parseTranslationUnit(outResult.unit, options.includeResolver))
        return false;

    if(!__hidden_adhd_compiler::IsolateInjectedModulesAndBuildBindings(
        options,
        Span<const u8>(activeDispatchTableFlags.data(), activeDispatchTableFlags.size()),
        origPathToResolvedKey,
        Span<const __hidden_adhd_compiler::FreshInjectedModule>(freshInjectedModules.data(), freshInjectedModules.size()),
        outResult.unit,
        arena,
        scratchArena,
        outResult.errors
    ))
        return false;

    {
        MVector<MString> traitDefines(arena);
        MStringMap<u8> seenTraitDefines(arena);
        const auto addDefine = [&](const MString& def){
            if(!def.empty())
                CacheDetail::AddExistingUnique(traitDefines, seenTraitDefines, def);
        };
        for(const MString& def : options.cppDefines)
            addDefine(def);
        for(const MString& def : options.macroDefinitions)
            addDefine(def);

        MVector<MString> resolvedCppHeaders(arena);
        CppExternTraitResolveOptions traitOpts;
        traitOpts.includeDirectories = options.cppIncludeDirectories;
        traitOpts.defines = Span<const MString>(traitDefines.data(), traitDefines.size());
        traitOpts.compilerArgs = options.cppCompilerArgs;
        traitOpts.enableAutoProjectIncludes = options.enableAutoProjectCppIncludes;
        traitOpts.useDiskCache = true;
        traitOpts.outProjectIncludedFiles = &resolvedCppHeaders;
        CppExternTraitResolver::ResolveTranslationUnitTraits(traitOpts, arena, outResult.unit);

        if(!resolvedCppHeaders.empty()){
            MStringMap<u8> seenResolvedFiles(arena);
            for(const MString& existing : outResult.unit.resolvedIncludedFiles)
                seenResolvedFiles.emplace(existing, 1u);
            for(const MString& cppHdr : resolvedCppHeaders){
                const MStringView hdrView(cppHdr.data(), cppHdr.size());
                if(hdrView.empty() || hdrView.ends_with(ContractSemantics::s_GeneratedHeaderSuffix))
                    continue;
                CacheDetail::AddExistingUnique(outResult.unit.resolvedIncludedFiles, seenResolvedFiles, cppHdr);
            }
        }
    }

    {
        MVector<ImportedCppHeader> allCppHeaders(arena);
        for(const ImportedCppHeader& hdr : outResult.unit.importedCppHeaders)
            allCppHeaders.push_back(hdr);
        for(const MString& cliHdr : options.cppHeaders){
            if(cliHdr.empty())
                continue;
            ImportedCppHeader entry;
            entry.headerPath = MStringView(cliHdr.data(), cliHdr.size());
            entry.span = SourceSpan{ 1u, 1u };
            b8 isQuoted = false;
            const MStringView strippedPath = StripHeaderDelimiters(entry.headerPath, nullptr, &isQuoted);
            if(strippedPath.empty())
                continue;
            entry.isSystemHeader = !isQuoted;
            allCppHeaders.push_back(entry);
        }

        if(!allCppHeaders.empty()){
            CppHeaderImportOptions importOptions;
            importOptions.headers = Span<const ImportedCppHeader>(allCppHeaders.data(), allCppHeaders.size());
            importOptions.includeDirectories = options.cppIncludeDirectories;
            importOptions.defines = options.cppDefines;
            importOptions.compilerArgs = options.cppCompilerArgs;
            importOptions.enableAutoProjectIncludes = options.enableAutoProjectCppIncludes;

            if(!CppHeaderImporter::ImportHeaders(importOptions, arena, outResult.unit, outResult.errors))
                return false;
        }
    }

    if(options.outEmittedCppExterns)
        *options.outEmittedCppExterns = CppHeaderImporter::FormatExternAdhd(arena, outResult.unit, options.emittedCppSiblingHeader);

    {
        MVector<MString> slangSearchDirs(arena);
        SlangRuntime::BuildSearchDirectories(options.virtualFilePath, options.slangIncludeDirectories, arena, slangSearchDirs);

        MVector<MString> allSlangDefines(arena);
        MStringMap<u8> seenSlangDefines(arena);
        const auto addSlangDefine = [&](const MString& def){
            if(!def.empty())
                CacheDetail::AddExistingUnique(allSlangDefines, seenSlangDefines, def);
        };
        for(const MString& def : options.slangDefines)
            addSlangDefine(def);
        for(const MString& def : options.macroDefinitions)
            addSlangDefine(def);
        for(const MString& def : options.shaderVariantDefines)
            addSlangDefine(def);

        SlangExternResolveOptions slangResolveOpts;
        slangResolveOpts.searchDirectories = Span<const MString>(slangSearchDirs.data(), slangSearchDirs.size());
        slangResolveOpts.defines = Span<const MString>(allSlangDefines.data(), allSlangDefines.size());
        if(!SlangExternResolver::ResolveTranslationUnit(slangResolveOpts, arena, outResult.unit, outResult.errors))
            return false;

        MVector<ImportedSlangHeader> allSlangHeaders(arena);
        for(const ImportedSlangHeader& hdr : outResult.unit.importedSlangHeaders)
            allSlangHeaders.push_back(hdr);
        for(const MString& cliHdr : options.slangHeaders){
            if(cliHdr.empty())
                continue;
            ImportedSlangHeader entry;
            entry.headerPath = MStringView(cliHdr.data(), cliHdr.size());
            entry.span = SourceSpan{ 1u, 1u };
            b8 hasAngles = false;
            const MStringView strippedPath = StripHeaderDelimiters(entry.headerPath, &hasAngles, nullptr);
            if(strippedPath.empty())
                continue;
            entry.isSystemHeader = hasAngles;
            allSlangHeaders.push_back(entry);
        }

        if(!allSlangHeaders.empty()){
            SlangHeaderImportOptions slangImportOpts;
            slangImportOpts.headers = Span<const ImportedSlangHeader>(allSlangHeaders.data(), allSlangHeaders.size());
            slangImportOpts.searchDirectories = Span<const MString>(slangSearchDirs.data(), slangSearchDirs.size());
            slangImportOpts.defines = Span<const MString>(allSlangDefines.data(), allSlangDefines.size());

            if(!SlangHeaderImporter::ImportHeaders(slangImportOpts, arena, outResult.unit, outResult.errors))
                return false;
        }
    }

    if(options.outEmittedSlangExterns)
        *options.outEmittedSlangExterns = SlangHeaderImporter::FormatExternAdhd(outResult.unit, arena);

    const MString derivedNamespace = options.customNamespace.empty() ? DeriveNamespaceFromPath(options.virtualFilePath, arena) : MString(arena);
    const MStringView rawNamespacePath = options.customNamespace.empty() ? MStringView(derivedNamespace.data(), derivedNamespace.size()) : options.customNamespace;
    const MStringView namespacePath = InternArenaString(arena, rawNamespacePath);
    outResult.unit.shaderVirtualFilePath = InternArenaString(
        arena,
        options.shaderVirtualFilePath.empty() ? options.virtualFilePath : options.shaderVirtualFilePath
    );
    outResult.unit.cppNamespace = namespacePath;
    MaterializeBuiltinSlangStructs(arena, outResult.unit);

    TypeChecker typeChecker(arena, outResult.symbols);
    if(!typeChecker.checkTranslationUnit(outResult.unit, outResult.errors))
        return false;

    if(options.emitCpp){
        const MString headerFilename = DeriveHeaderFilename(options.virtualFilePath, arena);
        if(!CppBackend::Emit(
            arena,
            outResult.generatedHeader,
            outResult.generatedSource,
            outResult.errors,
            outResult.unit,
            outResult.symbols,
            namespacePath,
            MStringView(headerFilename.data(), headerFilename.size()),
            options.namespacePreambles,
            options.subsystemConfig
        )){
            return false;
        }
    }

    if(outResult.unit.hasGpuCode){
        if(options.emitSlang){
            if(!SlangBackend::Emit(outResult.unit, outResult.symbols, namespacePath, arena, outResult.generatedSlang, outResult.errors, &outResult.slangMetadata))
                return false;
            __hidden_adhd_compiler::CollectGpuDependencies(outResult.unit, preprocessor, arena, outResult.slangMetadata.gpuDependencies);
        }
        else{
            if(!SlangBackend::CheckPortability(outResult.unit, outResult.symbols, arena, outResult.errors))
                return false;
        }
    }

    return outResult.errors.empty();
}

MString Compiler::DeriveNamespaceFromPath(const MStringView virtualFilePath, MetaArena& arena){
    MString ns(arena);
    ns.append(ContractSemantics::s_DefaultRootNamespace.data(), ContractSemantics::s_DefaultRootNamespace.size());

    if(
        virtualFilePath.empty()
        || GlobalFilesystemPathDetail::IsSeparator(virtualFilePath[0])
        || GlobalFilesystemPathDetail::RootNameLength(virtualFilePath) != 0u
    )
        return ns;

    usize lastSlash = virtualFilePath.size();
    for(usize i = 0u; i < virtualFilePath.size(); ++i){
        if(GlobalFilesystemPathDetail::IsSeparator(virtualFilePath[i]))
            lastSlash = i;
    }

    if(lastSlash == virtualFilePath.size() || lastSlash == 0u)
        return ns;

    constexpr MStringView s_Sep = ContractSemantics::s_CppScopeSeparator;
    const MStringView dirPart = virtualFilePath.substr(0u, lastSlash);
    usize segStart = 0u;
    for(usize i = 0u; i <= dirPart.size(); ++i){
        if(i == dirPart.size() || GlobalFilesystemPathDetail::IsSeparator(dirPart[i])){
            if(i > segStart){
                const MStringView seg = dirPart.substr(segStart, i - segStart);
                if(seg != "." && seg != ".."){
                    const usize previousSize = ns.size();
                    ns.append(s_Sep.data(), s_Sep.size());
                    AppendPascalCaseIdentifierSegment(seg, ns);
                    if(ns.size() == previousSize + s_Sep.size())
                        ns.erase(previousSize);
                }
            }
            segStart = i + 1u;
        }
    }

    return ns;
}

MString Compiler::DeriveOutputFilename(const MStringView virtualFilePath, const MStringView suffix, MetaArena& arena){
    return DeriveGeneratedOutputName(virtualFilePath, suffix, arena);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

