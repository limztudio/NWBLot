// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "header_emitter.h"
#include "header_preamble_emitter.h"

#include "../codegen_common.h"
#include "../../shader_metadata.h"
#include "../../sema/declaration_dependency_analyzer.h"
#include "../../sema/gpu_partition_analyzer.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_header_emitter{


struct GpuParamView final{
    ParamPassingMode::Enum mode = ParamPassingMode::In;
    const TypeRef* type = nullptr;
    MStringView name;
};

struct GpuPushConstantSimdStorage final{
    MStringView unalignedType;
    MStringView loadFn;
    MStringView storeFn;
};

[[nodiscard]] GpuHandleKind ClassifyGpuParamHandle(const SymbolTable& symbols, const TypeRef* type)noexcept{
    if(!type)
        return GpuHandleKind::None;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : type->name);
    return BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
}

[[nodiscard]] b8 TryResolveGpuPushConstantSimdStorage(
    const MStringView baseName,
    MString& ownedTypeBuf,
    GpuPushConstantSimdStorage& out
){
    if(baseName == "VectorSingle"){
        out = GpuPushConstantSimdStorage{ "::Float4U", {}, "::StoreFloat" };
        return true;
    }
    if(baseName == "VectorDouble"){
        out = GpuPushConstantSimdStorage{ "::Double4U", {}, "::StoreDouble" };
        return true;
    }
    if(baseName == "MatrixSingle"){
        out = GpuPushConstantSimdStorage{ "::Float44U", {}, "::StoreFloat" };
        return true;
    }
    if(baseName == "MatrixDouble"){
        out = GpuPushConstantSimdStorage{ "::Double44U", {}, "::StoreDouble" };
        return true;
    }
    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(baseName); vecInfo && !vecInfo->isMixed && !vecInfo->loadCppFunc.empty() && !vecInfo->storeCppFunc.empty()){
        ownedTypeBuf.assign("::");
        ownedTypeBuf.append(vecInfo->cppExportName.data(), vecInfo->cppExportName.size());
        ownedTypeBuf.push_back('U');
        out = GpuPushConstantSimdStorage{ MStringView(ownedTypeBuf.data(), ownedTypeBuf.size()), vecInfo->loadCppFunc, vecInfo->storeCppFunc };
        return true;
    }
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseName); matInfo && matInfo->byteAlign > 8u && !matInfo->loadCppFunc.empty() && !matInfo->storeCppFunc.empty()){
        ownedTypeBuf.assign("::");
        ownedTypeBuf.append(matInfo->cppExportName.data(), matInfo->cppExportName.size());
        ownedTypeBuf.push_back('U');
        out = GpuPushConstantSimdStorage{ MStringView(ownedTypeBuf.data(), ownedTypeBuf.size()), matInfo->loadCppFunc, matInfo->storeCppFunc };
        return true;
    }
    return false;
}

void EmitGpuPushConstantFieldCpp(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const TypeRef* type,
    const MStringView name
){
    if(!type || name.empty())
        return;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const TypeRef& effective = unwrapped ? *unwrapped : *type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind == GpuHandleKind::Span){
        out.append("        ::u32 ").append(name).append("_slot = 0xffffffffu;\r\n");
        out.append("        ::u32 ").append(name).append("_count = 0u;\r\n");
        out.append("        ::u32 ").append(name).append("_byteOffset = 0u;\r\n");
        return;
    }
    if(handleKind != GpuHandleKind::None){
        out.append("        ::u32 ").append(name).append("_slot = 0xffffffffu;\r\n");
        return;
    }
    if(baseName == "b8"){
        out.append("        ::u32 ").append(name).append(" = 0u;\r\n");
        return;
    }
    MString ownedTypeBuf(out.get_allocator().arena());
    GpuPushConstantSimdStorage simdStorage{};
    if(TryResolveGpuPushConstantSimdStorage(baseName, ownedTypeBuf, simdStorage)){
        out.append("        ").append(simdStorage.unalignedType).push_back(' ');
        out.append(name.data(), name.size()).append("{};\r\n");
        return;
    }
    out.append("        ");
    typeEmitter.emitTypeCpp(out, *type);
    out.push_back(' ');
    out.append(name.data(), name.size());
    out.append("{};\r\n");
}

void EmitGpuPushConstantPackStmtCpp(
    MString& out,
    const SymbolTable& symbols,
    const TypeRef* type,
    const MStringView name
){
    if(!type || name.empty())
        return;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const TypeRef& effective = unwrapped ? *unwrapped : *type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind == GpuHandleKind::Span){
        out.append("        params.").append(name).append("_slot = ").append(name).append(".slot;\r\n");
        out.append("        params.").append(name).append("_count = ").append(name).append(".count;\r\n");
        out.append("        params.").append(name).append("_byteOffset = ").append(name).append(".byteOffset;\r\n");
        return;
    }
    if(handleKind != GpuHandleKind::None){
        out.append("        params.").append(name).append("_slot = ").append(name).append(".slot;\r\n");
        return;
    }
    if(baseName == "b8"){
        out.append("        params.").append(name).append(" = ").append(name).append(" ? 1u : 0u;\r\n");
        return;
    }
    MString ownedTypeBuf(out.get_allocator().arena());
    GpuPushConstantSimdStorage simdStorage{};
    if(TryResolveGpuPushConstantSimdStorage(baseName, ownedTypeBuf, simdStorage)){
        out.append("        ").append(simdStorage.storeFn).push_back('(');
        if(!simdStorage.loadFn.empty())
            out.append(simdStorage.loadFn).append("(").append(name).append(")");
        else
            out.append(name.data(), name.size());
        out.append(", params.").append(name).append(");\r\n");
        return;
    }
    out.append("        params.").append(name).append(" = ").append(name).append(";\r\n");
}

[[nodiscard]] MStringView MapGpuHandleResourceKindCpp(const GpuHandleKind kind)noexcept{
    switch(kind){
    case GpuHandleKind::Span:
    case GpuHandleKind::Buffer: return "Buffer";
    case GpuHandleKind::Constant: return "ConstantBuffer";
    case GpuHandleKind::Texture2D: return "Texture2D";
    case GpuHandleKind::RWTexture2D: return "RWTexture2D";
    case GpuHandleKind::Texture3D: return "Texture3D";
    case GpuHandleKind::RWTexture3D: return "RWTexture3D";
    case GpuHandleKind::Sampler: return "Sampler";
    case GpuHandleKind::None:
    default: return "Buffer";
    }
}

void EmitGpuResourceMetadataAndCollect(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    u32& outResourceCount
){
    outResourceCount = 0u;
    for(const GpuParamView& p : params){
        if(ClassifyGpuParamHandle(symbols, p.type) != GpuHandleKind::None)
            ++outResourceCount;
    }
    out.append("    static constexpr ::u32 s_ResourceCount = ");
    AppendUnsignedDecimal(out, outResourceCount);
    out.append("u;\r\n\r\n");

    out.append("    [[nodiscard]] static ::GpuResourceBindings<s_ResourceCount> CollectResources(");
    u32 emittedArgCount = 0u;
    for(const GpuParamView& p : params){
        if(ClassifyGpuParamHandle(symbols, p.type) == GpuHandleKind::None)
            continue;
        if(emittedArgCount++ > 0u)
            out.append(", ");
        typeEmitter.emitParamTypeCpp(out, ParamPassingMode::In, *p.type, true, false);
        out.push_back(' ');
        out.append(p.name.data(), p.name.size());
    }
    out.append(")noexcept{\r\n");
    out.append("        ::GpuResourceBindings<s_ResourceCount> bindings{};\r\n");
    u32 bindIdx = 0u;
    for(const GpuParamView& p : params){
        const GpuHandleKind hk = ClassifyGpuParamHandle(symbols, p.type);
        if(hk == GpuHandleKind::None)
            continue;
        const MStringView kindName = MapGpuHandleResourceKindCpp(hk);
        const b8 isWrite = BuiltinTypeSemantics::IsGpuWritableHandleKind(hk) && p.mode == ParamPassingMode::Mut;
        out.append("        bindings[");
        AppendUnsignedDecimal(out, bindIdx++);
        out.append("u] = ::GpuResourceBinding{ ").append(p.name).append(".slot, ::GpuResourceKind::")
            .append(kindName).append(", ::GpuResourceAccess::")
            .append(isWrite ? "ReadWrite" : "Read").append(" };\r\n");
    }
    out.append("        return bindings;\r\n");
    out.append("    }\r\n\r\n");
}

void EmitGpuHandleArgNames(
    MString& out,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params
){
    u32 emitted = 0u;
    for(const GpuParamView& p : params){
        if(ClassifyGpuParamHandle(symbols, p.type) == GpuHandleKind::None)
            continue;
        if(emitted++ > 0u)
            out.append(", ");
        out.append(p.name.data(), p.name.size());
    }
}

void EmitGpuBindResourcesAndParamsCall(
    MString& out,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    const u32 resourceCount
){
    if(resourceCount > 0u){
        out.append("        cmd.declareKernelResources(CollectResources(");
        EmitGpuHandleArgNames(out, symbols, params);
        out.append("));\r\n");
    }
    out.append("        if constexpr (s_UsesParamSpill){\r\n");
    out.append("            const auto __adhd_spill = cmd.uploadKernelParams(params);\r\n");
    out.append("            cmd.setPushConstants(__adhd_spill);\r\n");
    out.append("        }\r\n");
    out.append("        else{\r\n");
    out.append("            cmd.setPushConstants(params);\r\n");
    out.append("        }\r\n");
}


};


MString HeaderEmitter::emitHeader(const TranslationUnit& unit, const MStringView namespacePath)const{
    m_typeEmitter.setCurrentNamespace(namespacePath);
    m_sourceEmitter.setCurrentNamespace(namespacePath);
    const DeclarationDependencyAnalyzer declarationDependencies(m_arena, m_symbols);
    MString out(m_arena);
    out.reserve(s_AdhdEmitReserveBytes);


    HeaderPreambleEmitter::Emit(out, unit, namespacePath);

    for(const EnumDecl* enumDecl : unit.enums){
        if(enumDecl && !enumDecl->isImported && !enumDecl->isExtern)
            emitEnumDecl(out, *enumDecl);
    }

    MVector<MStringView> externalForwardClasses(m_arena);
    const auto collectTypeForwardDecls = [&](const TypeRef& t, const Span<const TemplateParamDecl> outerTemplateParams, const Span<const TemplateParamDecl> innerTemplateParams, const b8 includeDirectRef){
        declarationDependencies.collectExternalForwardDeclClasses(t, outerTemplateParams, innerTemplateParams, includeDirectRef, 0u, externalForwardClasses);
    };
    const auto collectCallableForwardDeclClasses = [&](const MethodDecl& callable, const Span<const TemplateParamDecl> outerTemplateParams, const Span<const TemplateParamDecl> innerTemplateParams){
        if(callable.returnType)
            collectTypeForwardDecls(*callable.returnType, outerTemplateParams, innerTemplateParams, false);
        for(const ParamDecl& p : callable.params){
            if(p.type)
                collectTypeForwardDecls(*p.type, outerTemplateParams, innerTemplateParams, true);
        }
    };
    for(const TypeAliasDecl* aliasDecl : unit.typeAliases){
        if(aliasDecl && !aliasDecl->isImported && !aliasDecl->isExtern && !aliasDecl->isGpuOnly && aliasDecl->aliasedType)
            collectTypeForwardDecls(*aliasDecl->aliasedType, aliasDecl->templateParams, {}, false);
    }
    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(!ifaceDecl || ifaceDecl->isImported || ifaceDecl->isExtern || ifaceDecl->isGpuOnly)
            continue;
        for(const MethodDecl* m : ifaceDecl->methods){
            if(m && !m->isExtern && !m->isGpuOnly)
                collectCallableForwardDeclClasses(*m, ifaceDecl->templateParams, {});
        }
    }
    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || classDecl->isImported || classDecl->isExtern || classDecl->isGpuOnly)
            continue;
        for(const MStringView peer : classDecl->friendClasses){
            const ClassDecl* known = m_symbols.findClass(peer);
            if((!known || known->isImported) && !ContainsStringView(externalForwardClasses, peer))
                externalForwardClasses.push_back(peer);
        }
        for(const FieldDecl* f : classDecl->fields){
            if(f && !f->isStatic && f->type)
                collectTypeForwardDecls(*f->type, classDecl->templateParams, {}, false);
        }
        for(const MethodDecl* m : classDecl->methods){
            if(m && !m->isExtern && !m->isGpuOnly)
                collectCallableForwardDeclClasses(*m, classDecl->templateParams, m->templateParams);
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !fn->isImported && !fn->isExtern && !fn->isGpuOnly)
            collectCallableForwardDeclClasses(*fn, fn->templateParams, {});
    }

    b8 emittedForwardDecl = false;
    for(const MStringView extCls : externalForwardClasses){
        emittedForwardDecl = true;
        out.append("class ");
        out.append(extCls.data(), extCls.size());
        out.append(";\r\n");
    }
    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(!ifaceDecl || ifaceDecl->isImported || ifaceDecl->isExtern || ifaceDecl->isGpuOnly)
            continue;
        emittedForwardDecl = true;
        m_typeEmitter.emitTemplateHeaderCpp(out, ifaceDecl->templateParams);
        out.append("class ");
        out.append(ifaceDecl->name.data(), ifaceDecl->name.size());
        out.append(";\r\n");
    }
    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || classDecl->isImported || classDecl->isExtern || classDecl->isGpuOnly)
            continue;
        emittedForwardDecl = true;
        m_typeEmitter.emitTemplateHeaderCpp(out, classDecl->templateParams);
        out.append("class ");
        out.append(classDecl->name.data(), classDecl->name.size());
        out.append(";\r\n");
    }
    if(emittedForwardDecl)
        out.append("\r\n");

    PartitionedUnitDecls decls(m_arena);
    PartitionUnitDeclarations(unit, m_symbols, m_arena, decls);

    const auto emitGlobalConstBucket = [&](const Span<const Stmt* const> bucket){
        b8 any = false;
        for(const Stmt* c : bucket){
            if(c && !c->isGpuOnly){
                emitGlobalConstDecl(out, *c);
                any = true;
            }
        }
        if(any)
            out.append("\r\n\r\n");
    };

    emitGlobalConstBucket(Span<const Stmt* const>(decls.preAliasConsts.data(), decls.preAliasConsts.size()));

    for(const TypeAliasDecl* aliasDecl : decls.sortedAliases){
        if(aliasDecl && !aliasDecl->isGpuOnly)
            emitTypeAliasDecl(out, *aliasDecl);
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.preClassConsts.data(), decls.preClassConsts.size()));

    for(const InterfaceDecl* ifaceDecl : decls.sortedInterfaces){
        if(ifaceDecl && !ifaceDecl->isGpuOnly)
            emitInterfaceDecl(out, *ifaceDecl);
    }

    const auto isClauseIdentChar = [](const MChar ch)noexcept -> b8{
        return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
    };
    const auto clausesMentionIdentifier = [&](const Span<const MString> clauses, const MStringView ident)noexcept -> b8{
        if(ident.empty())
            return false;
        for(const MString& clause : clauses){
            const MStringView text(clause.data(), clause.size());
            usize pos = 0u;
            while(pos + ident.size() <= text.size()){
                const usize hit = text.find(ident, pos);
                if(hit == MStringView::npos)
                    break;
                const b8 leftOk = (hit == 0u) || !isClauseIdentChar(text[hit - 1u]);
                const usize endPos = hit + ident.size();
                const b8 rightOk = (endPos >= text.size()) || !isClauseIdentChar(text[endPos]);
                if(leftOk && rightOk)
                    return true;
                pos = hit + 1u;
            }
        }
        return false;
    };
    const auto typeRefUsesLocalClass = [&](const auto& self, const TypeRef& type, const MStringView className, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        if(type.name == className)
            return true;
        if(const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type)){
            if(unwrapped != &type && self(self, *unwrapped, className, depth + 1u))
                return true;
        }
        if(type.isFuncType){
            if(type.funcReturnType && self(self, *type.funcReturnType, className, depth + 1u))
                return true;
            for(const FuncParamType& fp : type.funcParams){
                if(fp.type && self(self, *fp.type, className, depth + 1u))
                    return true;
            }
        }
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && self(self, *targ.type, className, depth + 1u))
                return true;
        }
        return false;
    };
    const auto fnDependsOnClass = [&](const MethodDecl& fn, const MStringView className)noexcept -> b8{
        if(fn.synthesizedNoexceptClauses.empty())
            return false;
        if(fn.returnType && typeRefUsesLocalClass(typeRefUsesLocalClass, *fn.returnType, className, 0u))
            return true;
        for(const ParamDecl& p : fn.params){
            if(p.type && typeRefUsesLocalClass(typeRefUsesLocalClass, *p.type, className, 0u))
                return true;
        }
        return clausesMentionIdentifier(Span<const MString>(fn.synthesizedNoexceptClauses.data(), fn.synthesizedNoexceptClauses.size()), className);
    };
    const auto fnNeedsPostClassConst = [&](const MethodDecl& fn)noexcept -> b8{
        if(fn.synthesizedNoexceptClauses.empty() || decls.postClassConsts.empty())
            return false;
        const Span<const MString> clauses(fn.synthesizedNoexceptClauses.data(), fn.synthesizedNoexceptClauses.size());
        for(const Stmt* c : decls.postClassConsts){
            if(c && clausesMentionIdentifier(clauses, c->name))
                return true;
        }
        return false;
    };
    const auto fnDependsOnOtherFreeFn = [&](const MethodDecl& fn, const MStringView otherName)noexcept -> b8{
        if(fn.synthesizedNoexceptClauses.empty() || otherName.empty() || otherName == fn.name)
            return false;
        return clausesMentionIdentifier(Span<const MString>(fn.synthesizedNoexceptClauses.data(), fn.synthesizedNoexceptClauses.size()), otherName);
    };

    const b8 emitFreeFnPrototypesEarly = !unit.classes.empty() || unit.freeFunctions.size() > 1u;
    MVector<u8> freeFnPrototypeEmitted(unit.freeFunctions.size(), 0u, m_arena);
    if(emitFreeFnPrototypesEarly){
        for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
            const MethodDecl* fn = unit.freeFunctions[fnIdx];
            if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly){
                freeFnPrototypeEmitted[fnIdx] = 1u;
                continue;
            }
            b8 deferProto = fnNeedsPostClassConst(*fn);
            if(!deferProto && !fn->synthesizedNoexceptClauses.empty()){
                for(const ClassDecl* cls : decls.sortedClasses){
                    if(cls && fnDependsOnClass(*fn, cls->name)){
                        deferProto = true;
                        break;
                    }
                }
            }
            if(!deferProto && !fn->synthesizedNoexceptClauses.empty()){
                for(const MethodDecl* otherFn : unit.freeFunctions){
                    if(otherFn && !otherFn->isImported && !otherFn->isExtern && !otherFn->isGpuOnly && !otherFn->synthesizedNoexceptClauses.empty()
                        && fnDependsOnOtherFreeFn(*fn, otherFn->name)){
                        deferProto = true;
                        break;
                    }
                }
            }
            if(!deferProto){
                m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, false, false, true);
                freeFnPrototypeEmitted[fnIdx] = 1u;
            }
        }
    }

    const auto emitReadyDeferredFreeFns = [&](
        const Span<const ClassDecl* const> sortedLocalClasses,
        const Span<const u8> localClassReady,
        const b8 postClassConstsReady
    ){
        if(!emitFreeFnPrototypesEarly)
            return;
        b8 fnProgress = true;
        while(fnProgress){
            fnProgress = false;
            for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
                if(freeFnPrototypeEmitted[fnIdx] != 0u)
                    continue;
                const MethodDecl* fn = unit.freeFunctions[fnIdx];
                if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly){
                    freeFnPrototypeEmitted[fnIdx] = 1u;
                    continue;
                }
                if(!postClassConstsReady && fnNeedsPostClassConst(*fn))
                    continue;
                b8 depsReady = true;
                for(usize depIdx = 0u; depIdx < sortedLocalClasses.size(); ++depIdx){
                    if(localClassReady[depIdx] != 0u || !sortedLocalClasses[depIdx])
                        continue;
                    if(fnDependsOnClass(*fn, sortedLocalClasses[depIdx]->name)){
                        depsReady = false;
                        break;
                    }
                }
                if(depsReady){
                    for(usize otherIdx = 0u; otherIdx < unit.freeFunctions.size(); ++otherIdx){
                        if(otherIdx == fnIdx || freeFnPrototypeEmitted[otherIdx] != 0u)
                            continue;
                        const MethodDecl* otherFn = unit.freeFunctions[otherIdx];
                        if(otherFn && !otherFn->isImported && !otherFn->isExtern && !otherFn->isGpuOnly && fnDependsOnOtherFreeFn(*fn, otherFn->name)){
                            depsReady = false;
                            break;
                        }
                    }
                }
                if(!depsReady)
                    continue;
                m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, false, false, true);
                freeFnPrototypeEmitted[fnIdx] = 1u;
                fnProgress = true;
            }
        }
    };

    if(!decls.sortedClasses.empty() || !unit.templateInstantiations.empty()){
        const Span<const ClassDecl* const> sortedLocalClasses(decls.sortedClasses.data(), decls.sortedClasses.size());

        MVector<u8> instEmitted(unit.templateInstantiations.size(), 0u, m_arena);
        MVector<u8> localClassReady(sortedLocalClasses.size(), 0u, m_arena);
        HashMap<const ClassDecl*, usize, MetaArena> localClassIndex(m_arena);
        localClassIndex.reserve(sortedLocalClasses.size());
        for(usize idx = 0u; idx < sortedLocalClasses.size(); ++idx){
            if(sortedLocalClasses[idx])
                localClassIndex.emplace(sortedLocalClasses[idx], idx);
        }

        const auto isClassReady = [&](const ClassDecl* target)noexcept -> b8{
            if(!target)
                return false;
            if(target->isImported || target->isExtern)
                return true;
            const auto it = localClassIndex.find(target);
            return it != localClassIndex.end() && localClassReady[it->second] != 0u;
        };

        const auto emitReadyInstantiations = [&](){
            if(unit.templateInstantiations.empty())
                return;
            b8 progress = true;
            while(progress){
                progress = false;
                for(usize idx = 0u; idx < unit.templateInstantiations.size(); ++idx){
                    if(instEmitted[idx] != 0u)
                        continue;
                    const ClassTemplateInstantiation* inst = unit.templateInstantiations[idx];
                    if(!inst || inst->isImported || !inst->templateDecl){
                        instEmitted[idx] = 1u;
                        continue;
                    }
                    if(!isClassReady(inst->templateDecl))
                        continue;
                    b8 depsReady = true;
                    for(usize depIdx = 0u; depIdx < sortedLocalClasses.size(); ++depIdx){
                        if(localClassReady[depIdx] != 0u || !sortedLocalClasses[depIdx])
                            continue;
                        if(declarationDependencies.instantiationDependsOnClassByValue(*inst, sortedLocalClasses[depIdx]->name)){
                            depsReady = false;
                            break;
                        }
                    }
                    if(!depsReady)
                        continue;
                    instEmitted[idx] = 1u;
                    emitClassTemplateSpecialization(out, *inst, namespacePath);
                    progress = true;
                }
            }
        };

        emitReadyInstantiations();
        emitReadyDeferredFreeFns(
            Span<const ClassDecl* const>(sortedLocalClasses.data(), sortedLocalClasses.size()),
            Span<const u8>(localClassReady.data(), localClassReady.size()),
            false
        );
        for(usize idx = 0u; idx < sortedLocalClasses.size(); ++idx){
            const ClassDecl* classDecl = sortedLocalClasses[idx];
            if(!classDecl)
                continue;
            if(!classDecl->isGpuOnly)
                emitClassDecl(out, *classDecl);
            localClassReady[idx] = 1u;
            emitReadyInstantiations();
            emitReadyDeferredFreeFns(
                Span<const ClassDecl* const>(sortedLocalClasses.data(), sortedLocalClasses.size()),
                Span<const u8>(localClassReady.data(), localClassReady.size()),
                false
            );
        }
        for(usize idx = 0u; idx < unit.templateInstantiations.size(); ++idx){
            if(instEmitted[idx] == 0u && unit.templateInstantiations[idx] && !unit.templateInstantiations[idx]->isImported)
                emitClassTemplateSpecialization(out, *unit.templateInstantiations[idx], namespacePath);
        }
        for(const ClassDecl* classDecl : sortedLocalClasses){
            if(!classDecl || !classDecl->templateParams.empty() || classDecl->isGpuOnly)
                continue;
            for(const MethodDecl* method : classDecl->methods){
                if(!method || method->isImported || method->isExtern || method->isGpuOnly || !method->hasBody || !method->hasSynthesizedArenaParams)
                    continue;
                m_sourceEmitter.emitOutOfClassCallable(out, classDecl, *method, true, true, false);
            }
        }
    }

    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || !classDecl->isImported || classDecl->isExtern || classDecl->isGpuOnly)
            continue;
        for(const MethodDecl* method : classDecl->methods){
            if(!method || method->isImported || method->isExtern || method->isGpuOnly || !ShouldEmitCallableInHeader(classDecl, *method))
                continue;
            m_sourceEmitter.emitOutOfClassCallable(out, classDecl, *method, true, true, false);
        }
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.postClassConsts.data(), decls.postClassConsts.size()));

    for(const ClassDecl* classDecl : decls.sortedClasses){
        if(classDecl && !classDecl->isImported && !classDecl->isExtern && classDecl->isGpuPipeline)
            emitGpuPipelineStruct(out, *classDecl, unit.shaderVirtualFilePath);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !fn->isImported && !fn->isExtern && fn->isGpuKernel)
            emitGpuKernelStruct(out, *fn, unit.shaderVirtualFilePath);
    }

    if(emitFreeFnPrototypesEarly){
        emitReadyDeferredFreeFns({}, {}, true);
        for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
            if(freeFnPrototypeEmitted[fnIdx] != 0u)
                continue;
            const MethodDecl* fn = unit.freeFunctions[fnIdx];
            if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly)
                continue;
            m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, false, false, true);
            freeFnPrototypeEmitted[fnIdx] = 1u;
        }
    }

    for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
        const MethodDecl* fn = unit.freeFunctions[fnIdx];
        if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly)
            continue;
        const b8 emitInlineBody = ShouldEmitCallableInHeader(nullptr, *fn);
        const b8 hasPrototype = (freeFnPrototypeEmitted[fnIdx] != 0u);
        if(hasPrototype && !emitInlineBody)
            continue;
        m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, emitInlineBody, true, !hasPrototype);
    }

    for(const StaticAssertion& assertion : unit.staticAssertions){
        out.append("static_assert(");
        m_sourceEmitter.emitExpr(out, *assertion.condition);
        if(assertion.message){
            out.append(", ");
            m_sourceEmitter.emitExpr(out, *assertion.message);
        }
        out.append(");\r\n");
    }

    if(!namespacePath.empty()){
        out.append("};\r\n\r\n\r\n");
    }

    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void HeaderEmitter::emitGpuKernelStruct(MString& out, const MethodDecl& kernel, const MStringView shaderVirtualPath)const{
    const u8 dim = kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u;
    const MString shaderAssetName = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(shaderVirtualPath, kernel.name, m_arena);
    const usize paramsByteSize = GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(kernel, m_symbols);
    const b8 useSpill = (paramsByteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes);
    const b8 supportsCpuRun = GpuPartitionAnalyzer::SupportsCpuKernelRun(kernel, m_symbols);

    out.append("struct ").append(kernel.name).append("GpuKernel final{\r\n");
    out.append("    static constexpr const char* s_EntryName = \"").append(kernel.name).append("\";\r\n");
    out.append("    static constexpr const char* s_ShaderAssetName = \"").append(shaderAssetName).append("\";\r\n");
    out.append("    static constexpr ::u32 s_ThreadGroupSizeX = static_cast<::u32>(").append(kernel.numThreads[0].empty() ? MStringView("64") : kernel.numThreads[0]).append(");\r\n");
    out.append("    static constexpr ::u32 s_ThreadGroupSizeY = static_cast<::u32>(").append(kernel.numThreads[1].empty() ? MStringView("1") : kernel.numThreads[1]).append(");\r\n");
    out.append("    static constexpr ::u32 s_ThreadGroupSizeZ = static_cast<::u32>(").append(kernel.numThreads[2].empty() ? MStringView("1") : kernel.numThreads[2]).append(");\r\n");
    out.append("    static constexpr ::u32 s_Dimension = ");
    AppendUnsignedDecimal(out, dim);
    out.append("u;\r\n");
    out.append("    static constexpr ::u32 s_ParamsByteSize = ");
    AppendUnsignedDecimal(out, static_cast<u32>(paramsByteSize));
    out.append("u;\r\n");
    out.append("    static constexpr ::b8 s_UsesParamSpill = ").append(useSpill ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_SupportsCpuRun = ").append(supportsCpuRun ? "true" : "false").append(";\r\n");

    MVector<__hidden_adhd_header_emitter::GpuParamView> paramViews(m_arena);
    paramViews.reserve(kernel.params.size());
    for(const ParamDecl& p : kernel.params)
        paramViews.push_back(__hidden_adhd_header_emitter::GpuParamView{ p.mode, p.type, p.name });
    u32 resourceCount = 0u;
    __hidden_adhd_header_emitter::EmitGpuResourceMetadataAndCollect(
        out,
        m_typeEmitter,
        m_symbols,
        Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
        resourceCount
    );

    out.append("    struct Params final{\r\n");
    out.append("        ::u32 __adhd_count_x = 0u;\r\n");
    if(dim >= 2u)
        out.append("        ::u32 __adhd_count_y = 0u;\r\n");
    if(dim >= 3u)
        out.append("        ::u32 __adhd_count_z = 0u;\r\n");
    for(const ParamDecl& p : kernel.params)
        __hidden_adhd_header_emitter::EmitGpuPushConstantFieldCpp(out, m_typeEmitter, m_symbols, p.type, p.name);
    out.append("    };\r\n\r\n");

    const auto emitPackSignatureArgs = [&](const b8 withTypes){
        if(withTypes)
            out.append("const ::u32 countX");
        else
            out.append("countX");
        if(dim >= 2u)
            out.append(withTypes ? ", const ::u32 countY" : ", countY");
        if(dim >= 3u)
            out.append(withTypes ? ", const ::u32 countZ" : ", countZ");
        for(const ParamDecl& p : kernel.params){
            out.append(", ");
            if(withTypes && p.type){
                m_typeEmitter.emitParamTypeCpp(out, p.mode, *p.type, true, false);
                out.push_back(' ');
            }
            out.append(p.name.data(), p.name.size());
        }
    };

    out.append("    [[nodiscard]] static Params Pack(");
    emitPackSignatureArgs(true);
    out.append(")noexcept{\r\n");
    out.append("        Params params{};\r\n");
    out.append("        params.__adhd_count_x = countX;\r\n");
    if(dim >= 2u)
        out.append("        params.__adhd_count_y = countY;\r\n");
    if(dim >= 3u)
        out.append("        params.__adhd_count_z = countZ;\r\n");
    for(const ParamDecl& p : kernel.params)
        __hidden_adhd_header_emitter::EmitGpuPushConstantPackStmtCpp(out, m_symbols, p.type, p.name);
    out.append("        return params;\r\n");
    out.append("    }\r\n\r\n");

    out.append("    template<typename CommandListT>\r\n");
    out.append("    static void Dispatch(CommandListT& cmd, ");
    emitPackSignatureArgs(true);
    out.append("){\r\n");
    out.append("        if(countX == 0u");
    if(dim >= 2u)
        out.append(" || countY == 0u");
    if(dim >= 3u)
        out.append(" || countZ == 0u");
    out.append(")\r\n            return;\r\n");
    out.append("        cmd.bindKernel(s_ShaderAssetName);\r\n");
    out.append("        const Params params = Pack(");
    emitPackSignatureArgs(false);
    out.append(");\r\n");
    __hidden_adhd_header_emitter::EmitGpuBindResourcesAndParamsCall(
        out,
        m_symbols,
        Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
        resourceCount
    );
    out.append("        const ::u32 groupX = (countX + s_ThreadGroupSizeX - 1u) / s_ThreadGroupSizeX;\r\n");
    out.append(dim >= 2u
        ? "        const ::u32 groupY = (countY + s_ThreadGroupSizeY - 1u) / s_ThreadGroupSizeY;\r\n"
        : "        constexpr ::u32 groupY = 1u;\r\n");
    out.append(dim >= 3u
        ? "        const ::u32 groupZ = (countZ + s_ThreadGroupSizeZ - 1u) / s_ThreadGroupSizeZ;\r\n"
        : "        constexpr ::u32 groupZ = 1u;\r\n");
    out.append("        cmd.dispatch(groupX, groupY, groupZ);\r\n");
    out.append("    }\r\n");
    if(supportsCpuRun){
        out.append("\r\n");
        m_sourceEmitter.emitGpuKernelCpuRunnerSignature(out, kernel, false);
    }
    out.append("};\r\n\r\n");
}

void HeaderEmitter::emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline, const MStringView shaderVirtualPath)const{
    out.append("struct ").append(pipeline.name).append(" final{\r\n");

    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;
        MString entryName(m_arena);
        entryName.append(pipeline.name.data(), pipeline.name.size());
        entryName.push_back('_');
        entryName.append(method->name.data(), method->name.size());
        const MString assetName = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(
            shaderVirtualPath,
            MStringView(entryName.data(), entryName.size()),
            m_arena
        );

        MString capName(m_arena);
        if(!method->name.empty()){
            MChar first = method->name[0];
            if(first >= 'a' && first <= 'z')
                first = static_cast<MChar>(first - 'a' + 'A');
            capName.push_back(first);
            if(method->name.size() > 1u)
                capName.append(method->name.data() + 1u, method->name.size() - 1u);
        }
        out.append("    static constexpr const char* s_").append(capName).append("EntryName = \"").append(entryName).append("\";\r\n");
        out.append("    static constexpr const char* s_").append(capName).append("ShaderAssetName = \"").append(assetName).append("\";\r\n");
    }

    MVector<GpuPipelineMergedParam> mergedParams(m_arena);
    GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(pipeline, m_symbols, mergedParams);

    const usize paramsByteSize = mergedParams.empty() ? 0u : GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(pipeline, m_symbols, m_arena);
    const b8 useSpill = !mergedParams.empty() && (paramsByteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes);
    out.append("    static constexpr ::u32 s_ParamsByteSize = ");
    AppendUnsignedDecimal(out, static_cast<u32>(paramsByteSize));
    out.append("u;\r\n");
    out.append("    static constexpr ::b8 s_UsesParamSpill = ").append(useSpill ? "true" : "false").append(";\r\n");

    MVector<__hidden_adhd_header_emitter::GpuParamView> paramViews(m_arena);
    paramViews.reserve(mergedParams.size());
    for(const GpuPipelineMergedParam& mp : mergedParams)
        paramViews.push_back(__hidden_adhd_header_emitter::GpuParamView{ mp.mode, mp.type, mp.name });
    u32 resourceCount = 0u;
    __hidden_adhd_header_emitter::EmitGpuResourceMetadataAndCollect(
        out,
        m_typeEmitter,
        m_symbols,
        Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
        resourceCount
    );

    if(!mergedParams.empty()){
        out.append("    struct Params final{\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_header_emitter::EmitGpuPushConstantFieldCpp(out, m_typeEmitter, m_symbols, mp.type, mp.name);
        out.append("    };\r\n\r\n");

        const auto emitMergedArgs = [&](const b8 withTypes){
            for(usize i = 0u; i < mergedParams.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                const GpuPipelineMergedParam& mp = mergedParams[i];
                if(withTypes && mp.type){
                    m_typeEmitter.emitParamTypeCpp(out, mp.mode, *mp.type, true, false);
                    out.push_back(' ');
                }
                out.append(mp.name.data(), mp.name.size());
            }
        };

        out.append("    [[nodiscard]] static Params Pack(");
        emitMergedArgs(true);
        out.append(")noexcept{\r\n");
        out.append("        Params params{};\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_header_emitter::EmitGpuPushConstantPackStmtCpp(out, m_symbols, mp.type, mp.name);
        out.append("        return params;\r\n");
        out.append("    }\r\n\r\n");

        out.append("    template<typename CommandListT>\r\n");
        out.append("    static void BindParams(CommandListT& cmd, ");
        emitMergedArgs(true);
        out.append("){\r\n");
        out.append("        const Params params = Pack(");
        emitMergedArgs(false);
        out.append(");\r\n");
        __hidden_adhd_header_emitter::EmitGpuBindResourcesAndParamsCall(
            out,
            m_symbols,
            Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
            resourceCount
        );
        out.append("    }\r\n");
    }

    out.append("};\r\n\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

