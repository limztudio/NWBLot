// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "header_emitter.h"
#include "header_preamble_emitter.h"

#include "../codegen_common.h"
#include "../../shader_metadata.h"
#include "../../sema/const_eval.h"
#include "../../sema/declaration_dependency_analyzer.h"
#include "../../sema/gpu_partition_analyzer.h"

#include <core/metascript/literal_decoder.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_header_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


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

void EmitThreadGroupSizeConstants(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const MStringView prefix,
    const Array<MStringView, 3u>& numThreads
){
    static constexpr char s_Axes[3] = { 'X', 'Y', 'Z' };
    static constexpr MStringView s_Fallbacks[3] = { "64", "1", "1" };
    for(usize axis = 0u; axis < 3u; ++axis){
        out.append("    static constexpr ::u32 ").append(prefix).push_back(s_Axes[axis]);
        out.append(" = static_cast<::u32>(");
        typeEmitter.emitConstantTokenCpp(out, numThreads[axis].empty() ? s_Fallbacks[axis] : numThreads[axis]);
        out.append(");\r\n");
    }
}

[[nodiscard]] GpuHandleKind::Enum ClassifyGpuParamHandle(const SymbolTable& symbols, const TypeRef* type)noexcept{
    if(!type)
        return GpuHandleKind::None;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : type->name);
    return BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
}

void EmitGpuVariantArgs(MString& out, const Span<const MString> variantEnums, const b8 withTypes){
    for(usize vi = 0u; vi < variantEnums.size(); ++vi){
        if(vi > 0u)
            out.append(", ");
        if(withTypes)
            out.append("const ").append(variantEnums[vi]).push_back(' ');
        out.append("v");
        AppendUnsignedDecimal(out, static_cast<u32>(vi));
    }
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
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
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
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind == GpuHandleKind::Span){
        out.append("        __adhd_params.").append(name).append("_slot = ").append(name).append(".slot;\r\n");
        out.append("        __adhd_params.").append(name).append("_count = ").append(name).append(".count;\r\n");
        out.append("        __adhd_params.").append(name).append("_byteOffset = ").append(name).append(".byteOffset;\r\n");
        return;
    }
    if(handleKind != GpuHandleKind::None){
        out.append("        __adhd_params.").append(name).append("_slot = ").append(name).append(".slot;\r\n");
        return;
    }
    if(baseName == "b8"){
        out.append("        __adhd_params.").append(name).append(" = ").append(name).append(" ? 1u : 0u;\r\n");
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
        out.append(", __adhd_params.").append(name).append(");\r\n");
        return;
    }
    out.append("        __adhd_params.").append(name).append(" = ").append(name).append(";\r\n");
}

[[nodiscard]] MStringView MapGpuHandleResourceKindCpp(const GpuHandleKind::Enum kind)noexcept{
    switch(kind){
    case GpuHandleKind::Span:
    case GpuHandleKind::Buffer: return "Buffer";
    case GpuHandleKind::Constant: return "ConstantBuffer";
    case GpuHandleKind::Texture2D: return "Texture2D";
    case GpuHandleKind::RWTexture2D: return "RWTexture2D";
    case GpuHandleKind::Texture3D: return "Texture3D";
    case GpuHandleKind::RWTexture3D: return "RWTexture3D";
    case GpuHandleKind::Sampler: return "Sampler";
    case GpuHandleKind::Texture2DArray: return "Texture2DArray";
    case GpuHandleKind::RWTexture2DArray: return "RWTexture2DArray";
    case GpuHandleKind::TextureCube: return "TextureCube";
    case GpuHandleKind::SamplerComparison: return "SamplerComparison";
    case GpuHandleKind::RawBuffer: return "RawBuffer";
    case GpuHandleKind::RWRawBuffer: return "RWRawBuffer";
    case GpuHandleKind::AccelStruct: return "AccelStruct";
    case GpuHandleKind::None:
    default: return "Buffer";
    }
}

template<typename Fn>
void WalkGpuParamHandleLeaves(
    const SymbolTable& symbols,
    const TypeRef* type,
    const MStringView exprPath,
    const ParamPassingMode::Enum topParamMode,
    Fn&& onLeaf,
    MetaArena& arena,
    const u32 depth = 0u
){
    if(!type || exprPath.empty() || depth > 16u || type->isFuncType)
        return;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const TypeRef& effective = unwrapped ? *unwrapped : *type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None){
        onLeaf(exprPath, hk, topParamMode);
        return;
    }
    if(baseName == "Array" && effective.templateArgs.size() >= 2u && effective.templateArgs[0].type){
        u64 count = 0u;
        if(TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count)){
            for(u64 i = 0u; i < count; ++i){
                MString elemPath(exprPath.data(), exprPath.size(), arena);
                elemPath.push_back('[');
                AppendUnsignedDecimal(elemPath, static_cast<u32>(i));
                elemPath.append("u]");
                WalkGpuParamHandleLeaves(
                    symbols,
                    effective.templateArgs[0].type,
                    MStringView(elemPath.data(), elemPath.size()),
                    topParamMode,
                    onLeaf,
                    arena,
                    depth + 1u
                );
            }
        }
        return;
    }
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline){
        for(const FieldDecl* f : cls->orderedFields){
            if(!f || f->isStatic || !f->type)
                continue;
            MString fieldPath(exprPath.data(), exprPath.size(), arena);
            fieldPath.push_back('.');
            fieldPath.append(f->name.data(), f->name.size());
            WalkGpuParamHandleLeaves(
                symbols,
                f->type,
                MStringView(fieldPath.data(), fieldPath.size()),
                topParamMode,
                onLeaf,
                arena,
                depth + 1u
            );
        }
    }
}

[[nodiscard]] b8 GpuParamContainsHandles(
    const SymbolTable& symbols,
    const TypeRef* type,
    MetaArena& arena
){
    b8 found = false;
    WalkGpuParamHandleLeaves(symbols, type, "_", ParamPassingMode::In, [&](MStringView, GpuHandleKind::Enum, ParamPassingMode::Enum){
        found = true;
    }, arena);
    return found;
}

void EmitGpuResourceMetadataAndCollect(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    MetaArena& arena,
    u32& outResourceCount
){
    outResourceCount = 0u;
    for(const GpuParamView& p : params){
        WalkGpuParamHandleLeaves(symbols, p.type, p.name, p.mode, [&](MStringView, GpuHandleKind::Enum, ParamPassingMode::Enum){
            ++outResourceCount;
        }, arena);
    }
    out.append("    static constexpr ::u32 s_ResourceCount = ");
    AppendUnsignedDecimal(out, outResourceCount);
    out.append("u;\r\n\r\n");

    out.append("    [[nodiscard]] static ::GpuResourceBindings<s_ResourceCount> CollectResources(");
    u32 emittedArgCount = 0u;
    for(const GpuParamView& p : params){
        if(!GpuParamContainsHandles(symbols, p.type, arena))
            continue;
        if(emittedArgCount++ > 0u)
            out.append(", ");
        typeEmitter.emitParamTypeCpp(out, ParamPassingMode::In, *p.type, true, false);
        out.push_back(' ');
        out.append(p.name.data(), p.name.size());
    }
    out.append(")noexcept{\r\n");
    out.append("        ::GpuResourceBindings<s_ResourceCount> __adhd_bindings{};\r\n");
    u32 bindIdx = 0u;
    for(const GpuParamView& p : params){
        WalkGpuParamHandleLeaves(symbols, p.type, p.name, p.mode, [&](const MStringView leafPath, const GpuHandleKind::Enum hk, const ParamPassingMode::Enum mode){
            const MStringView kindName = MapGpuHandleResourceKindCpp(hk);
            const b8 isInherentlyWritable = (hk == GpuHandleKind::RWTexture2D || hk == GpuHandleKind::RWTexture3D || hk == GpuHandleKind::RWTexture2DArray || hk == GpuHandleKind::RWRawBuffer);
            const b8 isWritableBufOrSpan = (hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Span);
            const char* accessName = "Read";
            if(mode == ParamPassingMode::Out && (isInherentlyWritable || isWritableBufOrSpan))
                accessName = "Write";
            else if(isInherentlyWritable || (isWritableBufOrSpan && mode == ParamPassingMode::Mut))
                accessName = "ReadWrite";
            out.append("        __adhd_bindings[");
            AppendUnsignedDecimal(out, bindIdx++);
            out.append("u] = ::GpuResourceBinding{ ").append(leafPath).append(".slot, ::GpuResourceKind::")
                .append(kindName).append(", ::GpuResourceAccess::")
                .append(accessName);
            if(hk == GpuHandleKind::Span)
                out.append(", static_cast<::u64>(").append(leafPath).append(".byteOffset), ").append(leafPath).append(".byteSize()");
            out.append(" };\r\n");
        }, arena);
    }
    out.append("        return __adhd_bindings;\r\n");
    out.append("    }\r\n\r\n");
}

void EmitGpuHandleArgNames(
    MString& out,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    MetaArena& arena
){
    u32 emitted = 0u;
    for(const GpuParamView& p : params){
        if(!GpuParamContainsHandles(symbols, p.type, arena))
            continue;
        if(emitted++ > 0u)
            out.append(", ");
        out.append(p.name.data(), p.name.size());
    }
}

void EmitGpuDeclareKernelResourcesCall(
    MString& out,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    const u32 resourceCount,
    MetaArena& arena
){
    if(resourceCount > 0u){
        out.append("        cmd.declareKernelResources(CollectResources(");
        EmitGpuHandleArgNames(out, symbols, params, arena);
        out.append("));\r\n");
    }
}

void EmitGpuBindPushConstantsCall(MString& out){
    out.append("        if constexpr (s_UsesParamSpill){\r\n");
    out.append("            const auto __adhd_spill = cmd.uploadKernelParams(__adhd_params);\r\n");
    out.append("            cmd.setPushConstants(__adhd_spill);\r\n");
    out.append("        }\r\n");
    out.append("        else{\r\n");
    out.append("            cmd.setPushConstants(__adhd_params);\r\n");
    out.append("        }\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MString HeaderEmitter::emitHeader(const TranslationUnit& unit, const MStringView namespacePath)const{
    m_typeEmitter.setCurrentNamespace(namespacePath);
    m_sourceEmitter.setCurrentNamespace(namespacePath);
    const MString generatedHeaderName = DeriveGeneratedOutputName(unit.sourceVirtualFilePath, ContractSemantics::s_GeneratedHeaderSuffix, m_arena);
    m_sourceEmitter.beginLineTracking(&unit, MStringView(generatedHeaderName.data(), generatedHeaderName.size()));
    const DeclarationDependencyAnalyzer declarationDependencies(m_arena, m_symbols);
    MString out(m_arena);
    out.reserve(s_AdhdEmitReserveBytes);


    HeaderPreambleEmitter::Emit(out, unit, namespacePath, m_namespacePreambles, m_subsystemConfig);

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
    const auto fnDependsOnClass = [&](const MethodDecl& fn, const ClassDecl* const cls)noexcept -> b8{
        if(!cls || fn.synthesizedNoexceptClauses.empty())
            return false;
        if(fn.returnType && typeRefUsesLocalClass(typeRefUsesLocalClass, *fn.returnType, cls->name, 0u))
            return true;
        for(const ParamDecl& p : fn.params){
            if(p.type && typeRefUsesLocalClass(typeRefUsesLocalClass, *p.type, cls->name, 0u))
                return true;
        }
        for(const ClassDecl* const dep : fn.noexceptClassDeps){
            if(dep == cls)
                return true;
        }
        return false;
    };
    const auto fnNeedsPostClassConst = [&](const MethodDecl& fn)noexcept -> b8{
        if(fn.synthesizedNoexceptClauses.empty() || decls.postClassConsts.empty())
            return false;
        for(const Stmt* const dep : fn.noexceptConstDeps){
            for(const Stmt* const c : decls.postClassConsts){
                if(dep && dep == c)
                    return true;
            }
        }
        return false;
    };
    const auto fnDependsOnOtherFreeFn = [&](const MethodDecl& fn, const MethodDecl* const otherFn)noexcept -> b8{
        if(fn.synthesizedNoexceptClauses.empty() || !otherFn || otherFn == &fn)
            return false;
        for(const MethodDecl* const dep : fn.noexceptFreeFnDeps){
            if(dep == otherFn)
                return true;
        }
        return false;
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
                    if(cls && fnDependsOnClass(*fn, cls)){
                        deferProto = true;
                        break;
                    }
                }
            }
            if(!deferProto && !fn->synthesizedNoexceptClauses.empty()){
                for(const MethodDecl* otherFn : unit.freeFunctions){
                    if(otherFn && !otherFn->isImported && !otherFn->isExtern && !otherFn->isGpuOnly && !otherFn->synthesizedNoexceptClauses.empty()
                        && fnDependsOnOtherFreeFn(*fn, otherFn)){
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
                    if(fnDependsOnClass(*fn, sortedLocalClasses[depIdx])){
                        depsReady = false;
                        break;
                    }
                }
                if(depsReady){
                    for(usize otherIdx = 0u; otherIdx < unit.freeFunctions.size(); ++otherIdx){
                        if(otherIdx == fnIdx || freeFnPrototypeEmitted[otherIdx] != 0u)
                            continue;
                        const MethodDecl* otherFn = unit.freeFunctions[otherIdx];
                        if(otherFn && !otherFn->isImported && !otherFn->isExtern && !otherFn->isGpuOnly && fnDependsOnOtherFreeFn(*fn, otherFn)){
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

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel || !GpuPartitionAnalyzer::SupportsCpuKernelRun(*fn, m_symbols))
            continue;
        m_sourceEmitter.emitGpuKernelCpuRunnerImpl(out, *fn);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline
            || !GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*cls, m_symbols))
            continue;
        if(const MethodDecl* computeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*cls, "compute"))
            m_sourceEmitter.emitGpuKernelCpuRunnerImpl(out, *computeMethod, cls);
    }

    m_sourceEmitter.resetLineTrackingToGenerated(out);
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
    const MString shaderAssetName = !kernel.shaderCustomName.empty()
        ? MString(kernel.shaderCustomName.data(), kernel.shaderCustomName.size(), m_arena)
        : ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(shaderVirtualPath, kernel.name, m_arena);
    const usize paramsByteSize = GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(kernel, m_symbols);
    const b8 useSpill = (paramsByteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes);
    const b8 supportsCpuRun = GpuPartitionAnalyzer::SupportsCpuKernelRun(kernel, m_symbols);

    out.append("struct ").append(kernel.name).append("GpuKernel final{\r\n");
    out.append("    static constexpr const char* s_EntryName = \"").append(kernel.name).append("\";\r\n");
    out.append("    static constexpr ::Name s_ShaderAssetId = ::Name(\"").append(shaderAssetName).append("\");\r\n");
    __hidden_adhd_header_emitter::EmitThreadGroupSizeConstants(out, m_typeEmitter, "s_ThreadGroupSize", kernel.numThreads);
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
        m_arena,
        resourceCount
    );

    const Span<const ShaderDefineAxis> kernelDefines(kernel.shaderDefines.data(), kernel.shaderDefines.size());
    MVector<MString> variantEnumNames(m_arena);
    b8 variantOverflow = false;
    ShaderMetadataExtractor::EmitVariantEnumsAndSelectorCpp(out, kernelDefines, m_arena, &variantEnumNames, &variantOverflow);
    const b8 emitTypedVariantOverloads = !variantEnumNames.empty() && !variantOverflow;

    out.append("    struct Params final{\r\n");
    out.append("        ::u32 __adhd_count_x = 0u;\r\n");
    if(dim >= 2u)
        out.append("        ::u32 __adhd_count_y = 0u;\r\n");
    if(dim >= 3u)
        out.append("        ::u32 __adhd_count_z = 0u;\r\n");
    for(const ParamDecl& p : kernel.params)
        __hidden_adhd_header_emitter::EmitGpuPushConstantFieldCpp(out, m_typeEmitter, m_symbols, p.type, p.name);
    out.append("    };\r\n\r\n");

    const auto emitParamTail = [&](const b8 withTypes, const b8 leadingComma){
        for(usize pi = 0u; pi < kernel.params.size(); ++pi){
            const ParamDecl& p = kernel.params[pi];
            if(leadingComma || pi > 0u)
                out.append(", ");
            if(withTypes && p.type){
                m_typeEmitter.emitParamTypeCpp(out, p.mode, *p.type, true, false);
                out.push_back(' ');
            }
            out.append(p.name.data(), p.name.size());
        }
    };

    const auto emitPackSignatureArgs = [&](const b8 withTypes){
        out.append(withTypes ? "const ::u32 countX" : "countX");
        if(dim >= 2u)
            out.append(withTypes ? ", const ::u32 countY" : ", countY");
        if(dim >= 3u)
            out.append(withTypes ? ", const ::u32 countZ" : ", countZ");
        emitParamTail(withTypes, true);
    };

    out.append("    [[nodiscard]] static Params Pack(");
    emitPackSignatureArgs(true);
    out.append(")noexcept{\r\n");
    out.append("        Params __adhd_params{};\r\n");
    out.append("        __adhd_params.__adhd_count_x = countX;\r\n");
    if(dim >= 2u)
        out.append("        __adhd_params.__adhd_count_y = countY;\r\n");
    if(dim >= 3u)
        out.append("        __adhd_params.__adhd_count_z = countZ;\r\n");
    for(const ParamDecl& p : kernel.params)
        __hidden_adhd_header_emitter::EmitGpuPushConstantPackStmtCpp(out, m_symbols, p.type, p.name);
    out.append("        return __adhd_params;\r\n");
    out.append("    }\r\n\r\n");

    const auto emitDeclareKernelResources = [&](){
        __hidden_adhd_header_emitter::EmitGpuDeclareKernelResourcesCall(
            out,
            m_symbols,
            Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
            resourceCount,
            m_arena
        );
    };
    const auto emitWildcardPackAndBind = [&](){
        emitDeclareKernelResources();
        out.append("        cmd.bindKernel(s_ShaderAssetId, variantName);\r\n");
        out.append("        const Params __adhd_params = Pack(0xffffffffu");
        if(dim >= 2u) out.append(", 0xffffffffu");
        if(dim >= 3u) out.append(", 0xffffffffu");
        emitParamTail(false, true);
        out.append(");\r\n");
        __hidden_adhd_header_emitter::EmitGpuBindPushConstantsCall(out);
    };
    const auto emitKernelDefaultAndTypedOverloads = [&](
        const MStringView extraTemplateParams,
        const MStringView fnName,
        const MStringView variantFnName,
        const auto& emitArgsFn
    ){
        out.append("\r\n    template<typename CommandListT").append(extraTemplateParams).append(">\r\n");
        out.append("    static void ").append(fnName).append("(CommandListT& cmd, ");
        emitArgsFn(true);
        out.append("){\r\n        ").append(variantFnName).append("(cmd, ::StringView(\"default\"), ");
        emitArgsFn(false);
        out.append(");\r\n    }\r\n");

        if(emitTypedVariantOverloads){
            out.append("\r\n    template<typename CommandListT").append(extraTemplateParams).append(">\r\n");
            out.append("    static void ").append(fnName).append("(CommandListT& cmd, ");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(variantEnumNames.data(), variantEnumNames.size()), true);
            out.append(", ");
            emitArgsFn(true);
            out.append("){\r\n        ").append(variantFnName).append("(cmd, VariantName(");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(variantEnumNames.data(), variantEnumNames.size()), false);
            out.append("), ");
            emitArgsFn(false);
            out.append(");\r\n    }\r\n");
        }
    };
    const auto emitKernelGraphOverloads = [&](
        const MStringView extraTemplateParams,
        const MStringView variantFnName,
        const MStringView fnName,
        const auto& emitArgsFn,
        const auto& emitLeadForwardArgsFn
    ){
        out.append("\r\n    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
        out.append("    static auto Graph").append(variantFnName).append("(GraphPassT& pass, const ::StringView variantName, ");
        emitArgsFn(true);
        out.append("){\r\n        return pass.submit(CollectResources(");
        __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
            out,
            m_symbols,
            Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
            m_arena
        );
        out.append("), variantName, [=](auto& __adhd_cmd, const ::StringView __adhd_variant){\r\n");
        for(const ParamDecl& p : kernel.params){
            if(p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out)
                out.append("            auto __adhd_m_").append(p.name).append(" = ").append(p.name).append(";\r\n");
        }
        out.append("            ").append(variantFnName).append("(__adhd_cmd, __adhd_variant, ");
        emitLeadForwardArgsFn();
        for(const ParamDecl& p : kernel.params){
            out.append(", ");
            if(p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out)
                out.append("__adhd_m_");
            out.append(p.name.data(), p.name.size());
        }
        out.append(");\r\n        });\r\n    }\r\n");

        out.append("\r\n    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
        out.append("    static auto Graph").append(fnName).append("(GraphPassT& pass, ");
        emitArgsFn(true);
        out.append("){\r\n        return Graph").append(variantFnName).append("(pass, ::StringView(\"default\"), ");
        emitArgsFn(false);
        out.append(");\r\n    }\r\n");

        if(emitTypedVariantOverloads){
            out.append("\r\n    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
            out.append("    static auto Graph").append(fnName).append("(GraphPassT& pass, ");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(variantEnumNames.data(), variantEnumNames.size()), true);
            out.append(", ");
            emitArgsFn(true);
            out.append("){\r\n        return Graph").append(variantFnName).append("(pass, VariantName(");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(variantEnumNames.data(), variantEnumNames.size()), false);
            out.append("), ");
            emitArgsFn(false);
            out.append(");\r\n    }\r\n");
        }
    };

    out.append("    template<typename CommandListT>\r\n");
    out.append("    static void DispatchVariant(CommandListT& cmd, const ::StringView variantName, ");
    emitPackSignatureArgs(true);
    out.append("){\r\n");
    out.append("        if(countX == 0u");
    if(dim >= 2u)
        out.append(" || countY == 0u");
    if(dim >= 3u)
        out.append(" || countZ == 0u");
    out.append(")\r\n            return;\r\n");
    emitDeclareKernelResources();
    out.append("        cmd.bindKernel(s_ShaderAssetId, variantName);\r\n");
    out.append("        const Params __adhd_params = Pack(");
    emitPackSignatureArgs(false);
    out.append(");\r\n");
    __hidden_adhd_header_emitter::EmitGpuBindPushConstantsCall(out);
    out.append("        const ::u32 groupX = (countX + s_ThreadGroupSizeX - 1u) / s_ThreadGroupSizeX;\r\n");
    out.append(dim >= 2u
        ? "        const ::u32 groupY = (countY + s_ThreadGroupSizeY - 1u) / s_ThreadGroupSizeY;\r\n"
        : "        constexpr ::u32 groupY = 1u;\r\n");
    out.append(dim >= 3u
        ? "        const ::u32 groupZ = (countZ + s_ThreadGroupSizeZ - 1u) / s_ThreadGroupSizeZ;\r\n"
        : "        constexpr ::u32 groupZ = 1u;\r\n");
    out.append("        cmd.dispatch(groupX, groupY, groupZ);\r\n");
    out.append("    }\r\n");
    emitKernelDefaultAndTypedOverloads({}, "Dispatch", "DispatchVariant", emitPackSignatureArgs);
    emitKernelGraphOverloads({}, "DispatchVariant", "Dispatch", emitPackSignatureArgs, [&](){
        out.append("countX");
        if(dim >= 2u) out.append(", countY");
        if(dim >= 3u) out.append(", countZ");
    });

    const auto emitIndirectArgs = [&](const b8 withTypes){
        out.append(withTypes ? "const IndirectBufferT& indirectBuffer, const ::u32 byteOffset" : "indirectBuffer, byteOffset");
        emitParamTail(withTypes, true);
    };
    out.append("\r\n    template<typename CommandListT, typename IndirectBufferT>\r\n");
    out.append("    static void DispatchIndirectVariant(CommandListT& cmd, const ::StringView variantName, ");
    emitIndirectArgs(true);
    out.append("){\r\n");
    emitWildcardPackAndBind();
    out.append("        cmd.dispatchIndirect(indirectBuffer, byteOffset);\r\n");
    out.append("    }\r\n");
    emitKernelDefaultAndTypedOverloads(", typename IndirectBufferT", "DispatchIndirect", "DispatchIndirectVariant", emitIndirectArgs);
    emitKernelGraphOverloads(", typename IndirectBufferT", "DispatchIndirectVariant", "DispatchIndirect", emitIndirectArgs, [&](){
        out.append("indirectBuffer, byteOffset");
    });

    const auto emitGroupArgs = [&](const b8 withTypes){
        out.append(withTypes ? "const ::u32 groupX" : "groupX");
        if(dim >= 2u)
            out.append(withTypes ? ", const ::u32 groupY" : ", groupY");
        if(dim >= 3u)
            out.append(withTypes ? ", const ::u32 groupZ" : ", groupZ");
        emitParamTail(withTypes, true);
    };
    out.append("\r\n    template<typename CommandListT>\r\n");
    out.append("    static void DispatchGroupsVariant(CommandListT& cmd, const ::StringView variantName, ");
    emitGroupArgs(true);
    out.append("){\r\n");
    out.append("        if(groupX == 0u");
    if(dim >= 2u)
        out.append(" || groupY == 0u");
    if(dim >= 3u)
        out.append(" || groupZ == 0u");
    out.append(")\r\n            return;\r\n");
    emitWildcardPackAndBind();
    out.append("        cmd.dispatch(groupX, ");
    out.append(dim >= 2u ? "groupY, " : "1u, ");
    out.append(dim >= 3u ? "groupZ);\r\n" : "1u);\r\n");
    out.append("    }\r\n");
    emitKernelDefaultAndTypedOverloads({}, "DispatchGroups", "DispatchGroupsVariant", emitGroupArgs);
    emitKernelGraphOverloads({}, "DispatchGroupsVariant", "DispatchGroups", emitGroupArgs, [&](){
        out.append("groupX");
        if(dim >= 2u) out.append(", groupY");
        if(dim >= 3u) out.append(", groupZ");
    });

    if(supportsCpuRun){
        out.append("\r\n");
        m_sourceEmitter.emitGpuKernelCpuRunnerSignature(out, kernel, SourceEmitter::CpuRunnerEmitKind::DeclRunCpu);
    }
    out.append("};\r\n\r\n");
}

void HeaderEmitter::emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline, const MStringView shaderVirtualPath)const{
    out.append("struct ").append(pipeline.name).append(" final{\r\n");

    b8 hasVertexStage = false;
    b8 hasFragmentStage = false;
    b8 hasMeshStage = false;
    b8 hasAmplificationStage = false;
    b8 hasComputeStage = false;
    b8 hasRayGenerationStage = false;
    b8 hasClosestHitStage = false;
    b8 hasAnyHitStage = false;
    b8 hasMissStage = false;
    b8 hasIntersectionStage = false;
    b8 hasCallableStage = false;
    const MethodDecl* computeStageMethod = nullptr;

    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;
        if(method->name == "vertex"){ hasVertexStage = true; }
        else if(method->name == "fragment") hasFragmentStage = true;
        else if(method->name == "mesh") hasMeshStage = true;
        else if(method->name == "amplification") hasAmplificationStage = true;
        else if(method->name == "compute"){ hasComputeStage = true; computeStageMethod = method; }
        else if(method->name == "raygeneration") hasRayGenerationStage = true;
        else if(method->name == "closesthit") hasClosestHitStage = true;
        else if(method->name == "anyhit") hasAnyHitStage = true;
        else if(method->name == "miss") hasMissStage = true;
        else if(method->name == "intersection") hasIntersectionStage = true;
        else if(method->name == "callable") hasCallableStage = true;

        MString entryName(m_arena);
        entryName.append(pipeline.name.data(), pipeline.name.size());
        entryName.push_back('_');
        entryName.append(method->name.data(), method->name.size());
        MString assetName(m_arena);
        if(!pipeline.shaderCustomName.empty()){
            assetName.append(pipeline.shaderCustomName.data(), pipeline.shaderCustomName.size());
            assetName.push_back('/');
            assetName.append(method->name.data(), method->name.size());
        }
        else{
            assetName = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(
                shaderVirtualPath,
                MStringView(entryName.data(), entryName.size()),
                m_arena
            );
        }

        MString capName(m_arena);
        AppendCapitalizedStageName(capName, method->name);
        out.append("    static constexpr const char* s_").append(capName).append("EntryName = \"").append(entryName).append("\";\r\n");
        out.append("    static constexpr ::Name s_").append(capName).append("ShaderAssetId = ::Name(\"").append(assetName).append("\");\r\n");
    }

    out.append("    static constexpr ::b8 s_HasVertexStage = ").append(hasVertexStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasFragmentStage = ").append(hasFragmentStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasMeshStage = ").append(hasMeshStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasAmplificationStage = ").append(hasAmplificationStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasComputeStage = ").append(hasComputeStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasRayGenerationStage = ").append(hasRayGenerationStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasClosestHitStage = ").append(hasClosestHitStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasAnyHitStage = ").append(hasAnyHitStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasMissStage = ").append(hasMissStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasIntersectionStage = ").append(hasIntersectionStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasCallableStage = ").append(hasCallableStage ? "true" : "false").append(";\r\n");
    const b8 supportsComputeCpuRun = hasComputeStage && computeStageMethod && GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(pipeline, m_symbols);
    if(hasComputeStage)
        out.append("    static constexpr ::b8 s_SupportsCpuRun = ").append(supportsComputeCpuRun ? "true" : "false").append(";\r\n");
    if(computeStageMethod)
        __hidden_adhd_header_emitter::EmitThreadGroupSizeConstants(out, m_typeEmitter, "s_ComputeThreadGroupSize", computeStageMethod->numThreads);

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
        m_arena,
        resourceCount
    );

    const Span<const ShaderDefineAxis> pipeDefines(pipeline.shaderDefines.data(), pipeline.shaderDefines.size());
    MVector<MString> pipeVariantEnums(m_arena);
    b8 pipeVariantOverflow = false;
    ShaderMetadataExtractor::EmitVariantEnumsAndSelectorCpp(out, pipeDefines, m_arena, &pipeVariantEnums, &pipeVariantOverflow);
    const b8 emitTypedPipeVariants = !pipeVariantEnums.empty() && !pipeVariantOverflow;

    if(const ClassDecl* vertCls = GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(pipeline, m_symbols)){
            struct VertAttrEntry final{
                MStringView semantic;
                MStringView rhiFormat;
                usize resolvedOffset = 0u;
            };
            MVector<VertAttrEntry> attrs(m_arena);
            b8 allValid = true;
            const Span<const FieldDecl* const> vertFields = vertCls->orderedFields.empty()
                ? Span<const FieldDecl* const>(vertCls->fields.data(), vertCls->fields.size())
                : Span<const FieldDecl* const>(vertCls->orderedFields.data(), vertCls->orderedFields.size());
            for(const FieldDecl* f : vertFields){
                if(!f || f->isStatic)
                    continue;
                const TypeRef* fUnwrapped = f->type ? m_symbols.unwrapTypeAlias(f->type) : nullptr;
                const MStringView fBase = fUnwrapped ? m_symbols.resolveBaseTypeName(fUnwrapped->name) : (f->type ? m_symbols.resolveBaseTypeName(f->type->name) : MStringView{});
                const MStringView fmt = BuiltinTypeSemantics::TryMapAdhdVertexTypeToRhiFormat(fBase);
                if(f->shaderSemantic.empty() || fmt.empty()){
                    allValid = false;
                    break;
                }
                attrs.push_back(VertAttrEntry{ f->shaderSemantic, fmt, f->resolvedOffset });
            }
            if(allValid && !attrs.empty()){
                out.append("    static constexpr ::u32 s_VertexAttributeCount = ");
                AppendUnsignedDecimal(out, static_cast<u32>(attrs.size()));
                out.append("u;\r\n");
                out.append("    static constexpr ::u32 s_VertexStride = ");
                AppendUnsignedDecimal(out, static_cast<u32>(vertCls->totalSize));
                out.append("u;\r\n");
                out.append("    struct VertexAttributeInfo final{\r\n");
                out.append("        const char* semantic;\r\n");
                out.append("        ::u32 offset;\r\n");
                out.append("    };\r\n");
                out.append("    static constexpr VertexAttributeInfo s_VertexAttributes[s_VertexAttributeCount] = {\r\n");
                for(usize ai = 0u; ai < attrs.size(); ++ai){
                    out.append("        VertexAttributeInfo{ \"").append(attrs[ai].semantic).append("\", ");
                    AppendUnsignedDecimal(out, static_cast<u32>(attrs[ai].resolvedOffset));
                    out.append("u }");
                    if(ai + 1u < attrs.size())
                        out.push_back(',');
                    out.append("\r\n");
                }
                out.append("    };\r\n");
                out.append("    template<typename VertexAttributeDescT, typename FormatEnumT>\r\n");
                out.append("    [[nodiscard]] static ::Array<VertexAttributeDescT, s_VertexAttributeCount> BuildVertexAttributes(const ::u32 bufferIndex = 0u)noexcept{\r\n");
                out.append("        ::Array<VertexAttributeDescT, s_VertexAttributeCount> result{};\r\n");
                for(usize ai = 0u; ai < attrs.size(); ++ai){
                    out.append("        result[");
                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                    out.append("u].setFormat(FormatEnumT::").append(attrs[ai].rhiFormat)
                        .append(").setBufferIndex(bufferIndex).setOffset(s_VertexAttributes[");
                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                    out.append("u].offset).setElementStride(s_VertexStride).setName(s_VertexAttributes[");
                    AppendUnsignedDecimal(out, static_cast<u32>(ai));
                    out.append("u].semantic);\r\n");
                }
                out.append("        return result;\r\n");
                out.append("    }\r\n\r\n");
            }
        }

    const auto emitMergedArgs = [&](const b8 withTypes, const b8 leadingComma){
        for(usize i = 0u; i < mergedParams.size(); ++i){
            if(leadingComma || i > 0u)
                out.append(", ");
            const GpuPipelineMergedParam& mp = mergedParams[i];
            if(withTypes && mp.type){
                m_typeEmitter.emitParamTypeCpp(out, mp.mode, *mp.type, true, false);
                out.push_back(' ');
            }
            out.append(mp.name.data(), mp.name.size());
        }
    };

    if(!mergedParams.empty()){
        out.append("    struct Params final{\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_header_emitter::EmitGpuPushConstantFieldCpp(out, m_typeEmitter, m_symbols, mp.type, mp.name);
        out.append("    };\r\n\r\n");

        out.append("    [[nodiscard]] static Params Pack(");
        emitMergedArgs(true, false);
        out.append(")noexcept{\r\n");
        out.append("        Params __adhd_params{};\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_header_emitter::EmitGpuPushConstantPackStmtCpp(out, m_symbols, mp.type, mp.name);
        out.append("        return __adhd_params;\r\n");
        out.append("    }\r\n\r\n");

        out.append("    template<typename CommandListT>\r\n");
        out.append("    static void BindPushConstants(CommandListT& cmd, ");
        emitMergedArgs(true, false);
        out.append("){\r\n");
        out.append("        const Params __adhd_params = Pack(");
        emitMergedArgs(false, false);
        out.append(");\r\n");
        __hidden_adhd_header_emitter::EmitGpuBindPushConstantsCall(out);
        out.append("    }\r\n\r\n");

        out.append("    template<typename CommandListT>\r\n");
        out.append("    static void BindParams(CommandListT& cmd, ");
        emitMergedArgs(true, false);
        out.append("){\r\n");
        __hidden_adhd_header_emitter::EmitGpuDeclareKernelResourcesCall(
            out,
            m_symbols,
            Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
            resourceCount,
            m_arena
        );
        out.append("        BindPushConstants(cmd");
        emitMergedArgs(false, true);
        out.append(");\r\n");
        out.append("    }\r\n\r\n");
    }

    const auto emitPipelineLaunchPair = [&](
        const MStringView extraTemplateParams,
        const MStringView variantFn,
        const MStringView defaultFn,
        const MStringView bindFn,
        const MStringView bindLeadArgs,
        const MStringView typedLeadParams,
        const MStringView forwardLeadArgs,
        const MStringView drawCallStmt
    ){
        out.append("    template<typename CommandListT").append(extraTemplateParams).append(">\r\n");
        out.append("    static void ").append(variantFn).append("(CommandListT& cmd, const ::StringView variantName, ").append(typedLeadParams);
        emitMergedArgs(true, true);
        out.append("){\r\n");
        if(resourceCount > 0u){
            out.append("        cmd.declareKernelResources(CollectResources(");
            __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
                out,
                m_symbols,
                Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
                m_arena
            );
            out.append("));\r\n");
        }
        out.append("        cmd.").append(bindFn).append("(").append(bindLeadArgs).append(", variantName);\r\n");
        if(!mergedParams.empty()){
            out.append("        BindPushConstants(cmd");
            emitMergedArgs(false, true);
            out.append(");\r\n");
        }
        out.append("        ").append(drawCallStmt).append("\r\n    }\r\n\r\n");

        out.append("    template<typename CommandListT").append(extraTemplateParams).append(">\r\n");
        out.append("    static void ").append(defaultFn).append("(CommandListT& cmd, ").append(typedLeadParams);
        emitMergedArgs(true, true);
        out.append("){\r\n        ").append(variantFn).append("(cmd, ::StringView(\"default\"), ").append(forwardLeadArgs);
        emitMergedArgs(false, true);
        out.append(");\r\n    }\r\n\r\n");

        if(emitTypedPipeVariants){
            out.append("    template<typename CommandListT").append(extraTemplateParams).append(">\r\n");
            out.append("    static void ").append(defaultFn).append("(CommandListT& cmd, ");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(pipeVariantEnums.data(), pipeVariantEnums.size()), true);
            out.append(", ").append(typedLeadParams);
            emitMergedArgs(true, true);
            out.append("){\r\n        ").append(variantFn).append("(cmd, VariantName(");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(pipeVariantEnums.data(), pipeVariantEnums.size()), false);
            out.append("), ").append(forwardLeadArgs);
            emitMergedArgs(false, true);
            out.append(");\r\n    }\r\n\r\n");
        }

        out.append("    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
        out.append("    static auto Graph").append(variantFn).append("(GraphPassT& pass, const ::StringView variantName, ").append(typedLeadParams);
        emitMergedArgs(true, true);
        out.append("){\r\n        return pass.submit(CollectResources(");
        __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
            out,
            m_symbols,
            Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
            m_arena
        );
        out.append("), variantName, [=](auto& __adhd_cmd, const ::StringView __adhd_variant){\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams){
            if(mp.mode == ParamPassingMode::Mut || mp.mode == ParamPassingMode::Out)
                out.append("            auto __adhd_m_").append(mp.name).append(" = ").append(mp.name).append(";\r\n");
        }
        out.append("            ").append(variantFn).append("(__adhd_cmd, __adhd_variant, ").append(forwardLeadArgs);
        for(const GpuPipelineMergedParam& mp : mergedParams){
            out.append(", ");
            if(mp.mode == ParamPassingMode::Mut || mp.mode == ParamPassingMode::Out)
                out.append("__adhd_m_");
            out.append(mp.name.data(), mp.name.size());
        }
        out.append(");\r\n        });\r\n    }\r\n\r\n");

        out.append("    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
        out.append("    static auto Graph").append(defaultFn).append("(GraphPassT& pass, ").append(typedLeadParams);
        emitMergedArgs(true, true);
        out.append("){\r\n        return Graph").append(variantFn).append("(pass, ::StringView(\"default\"), ").append(forwardLeadArgs);
        emitMergedArgs(false, true);
        out.append(");\r\n    }\r\n\r\n");

        if(emitTypedPipeVariants){
            out.append("    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
            out.append("    static auto Graph").append(defaultFn).append("(GraphPassT& pass, ");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(pipeVariantEnums.data(), pipeVariantEnums.size()), true);
            out.append(", ").append(typedLeadParams);
            emitMergedArgs(true, true);
            out.append("){\r\n        return Graph").append(variantFn).append("(pass, VariantName(");
            __hidden_adhd_header_emitter::EmitGpuVariantArgs(out, Span<const MString>(pipeVariantEnums.data(), pipeVariantEnums.size()), false);
            out.append("), ").append(forwardLeadArgs);
            emitMergedArgs(false, true);
            out.append(");\r\n    }\r\n\r\n");
        }
    };

    if(hasVertexStage){
        const MStringView gfxBindLeadArgs = hasFragmentStage
            ? MStringView("s_VertexShaderAssetId, s_FragmentShaderAssetId")
            : MStringView("s_VertexShaderAssetId, ::Name()");
        emitPipelineLaunchPair(
            {},
            "DrawVariant",
            "Draw",
            "bindGraphicsPipeline",
            gfxBindLeadArgs,
            "const ::u32 vertexCount, const ::u32 instanceCount",
            "vertexCount, instanceCount",
            "cmd.draw(vertexCount, instanceCount, 0u, 0u);"
        );
        emitPipelineLaunchPair(
            {},
            "DrawIndexedVariant",
            "DrawIndexed",
            "bindGraphicsPipeline",
            gfxBindLeadArgs,
            "const ::u32 indexCount, const ::u32 instanceCount, const ::u32 startIndex, const ::i32 baseVertex",
            "indexCount, instanceCount, startIndex, baseVertex",
            "cmd.drawIndexed(indexCount, instanceCount, startIndex, baseVertex, 0u);"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DrawIndirectVariant",
            "DrawIndirect",
            "bindGraphicsPipeline",
            gfxBindLeadArgs,
            "const IndirectBufferT& indirectBuffer, const ::u32 byteOffset, const ::u32 drawCount",
            "indirectBuffer, byteOffset, drawCount",
            "cmd.drawIndirect(indirectBuffer, byteOffset, drawCount);"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DrawIndexedIndirectVariant",
            "DrawIndexedIndirect",
            "bindGraphicsPipeline",
            gfxBindLeadArgs,
            "const IndirectBufferT& indirectBuffer, const ::u32 byteOffset, const ::u32 drawCount",
            "indirectBuffer, byteOffset, drawCount",
            "cmd.drawIndexedIndirect(indirectBuffer, byteOffset, drawCount);"
        );
    }

    if(hasMeshStage){
        MString meshBindLeadArgs(m_arena);
        meshBindLeadArgs
            .append(hasAmplificationStage ? "s_AmplificationShaderAssetId" : "::Name()")
            .append(", s_MeshShaderAssetId, ")
            .append(hasFragmentStage ? "s_FragmentShaderAssetId" : "::Name()");
        emitPipelineLaunchPair(
            {},
            "DispatchMeshVariant",
            "DispatchMesh",
            "bindMeshletPipeline",
            MStringView(meshBindLeadArgs.data(), meshBindLeadArgs.size()),
            "const ::u32 groupX, const ::u32 groupY, const ::u32 groupZ",
            "groupX, groupY, groupZ",
            "cmd.dispatchMesh(groupX, groupY, groupZ);"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DispatchMeshIndirectVariant",
            "DispatchMeshIndirect",
            "bindMeshletPipeline",
            MStringView(meshBindLeadArgs.data(), meshBindLeadArgs.size()),
            "const IndirectBufferT& indirectBuffer, const ::u32 byteOffset, const ::u32 drawCount",
            "indirectBuffer, byteOffset, drawCount",
            "cmd.dispatchMeshIndirect(indirectBuffer, byteOffset, drawCount);"
        );
    }

    if(hasRayGenerationStage){
        MString rtBindLeadArgs(m_arena);
        rtBindLeadArgs
            .append("s_RaygenerationShaderAssetId, ")
            .append(hasMissStage ? "s_MissShaderAssetId" : "::Name()")
            .append(", ")
            .append(hasClosestHitStage ? "s_ClosesthitShaderAssetId" : "::Name()")
            .append(", ")
            .append(hasAnyHitStage ? "s_AnyhitShaderAssetId" : "::Name()")
            .append(", ")
            .append(hasIntersectionStage ? "s_IntersectionShaderAssetId" : "::Name()")
            .append(", ")
            .append(hasCallableStage ? "s_CallableShaderAssetId" : "::Name()");
        emitPipelineLaunchPair(
            {},
            "DispatchRaysVariant",
            "DispatchRays",
            "bindRayTracingPipeline",
            MStringView(rtBindLeadArgs.data(), rtBindLeadArgs.size()),
            "const ::u32 width, const ::u32 height, const ::u32 depth",
            "width, height, depth",
            "if(width != 0u && height != 0u && depth != 0u) cmd.dispatchRays(width, height, depth);"
        );
    }

    if(hasComputeStage){
        emitPipelineLaunchPair(
            {},
            "DispatchGroupsVariant",
            "DispatchGroups",
            "bindKernel",
            "s_ComputeShaderAssetId",
            "const ::u32 groupX, const ::u32 groupY, const ::u32 groupZ",
            "groupX, groupY, groupZ",
            "if(groupX != 0u && groupY != 0u && groupZ != 0u) cmd.dispatch(groupX, groupY, groupZ);"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DispatchIndirectVariant",
            "DispatchIndirect",
            "bindKernel",
            "s_ComputeShaderAssetId",
            "const IndirectBufferT& indirectBuffer, const ::u32 byteOffset",
            "indirectBuffer, byteOffset",
            "cmd.dispatchIndirect(indirectBuffer, byteOffset);"
        );
        if(supportsComputeCpuRun){
            out.append("\r\n");
            m_sourceEmitter.emitGpuKernelCpuRunnerSignature(out, *computeStageMethod, SourceEmitter::CpuRunnerEmitKind::DeclRunCpu, &pipeline);
        }
    }

    out.append("};\r\n\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

