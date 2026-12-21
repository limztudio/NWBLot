// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "symbol_table.h"

#include "type_substitution.h"
#include "type_comparator.h"
#include "callable_overload_selector.h"
#include "type_utils.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/material_metadata.h>
#include <core/metascript/adhd/shader_metadata.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_symbol_table{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename EntryT, typename FnFilter, typename FnEffNs, typename FnIsLocal, typename FnResult>
[[nodiscard]] auto FindNamespaceChainedEntry(
    const HashMap<MStringView, usize, MetaArena, MStringViewHash>& headMap,
    const MVector<usize>& nextVec,
    const MVector<EntryT>& entries,
    const MStringView unitNs,
    const MStringView qualifier,
    const MStringView name,
    b8* const outAmbiguous,
    FnFilter&& filter,
    FnEffNs&& getEffNs,
    FnIsLocal&& isLocalEntry,
    FnResult&& getResult
)noexcept -> decltype(getResult(entries[0])){
    using ResultT = decltype(getResult(entries[0]));
    if(outAmbiguous)
        *outAmbiguous = false;
    const auto headIt = headMap.find(name);
    if(headIt == headMap.end())
        return ResultT{};
    ResultT singleMatch{};
    ResultT localMatch{};
    usize matchCount = 0u;
    for(usize idx = headIt->second; idx != Limit<usize>::s_Max; idx = nextVec[idx]){
        if(idx >= entries.size())
            continue;
        const EntryT& entry = entries[idx];
        if(!filter(entry))
            continue;
        const MStringView effNs = getEffNs(entry);
        if(!qualifier.empty() && !SymbolTable::NamespaceMatchesSuffix(effNs, qualifier))
            continue;
        if(!localMatch && (isLocalEntry(entry) || effNs == unitNs))
            localMatch = getResult(entry);
        singleMatch = getResult(entry);
        ++matchCount;
    }
    if(matchCount == 1u)
        return singleMatch;
    if(qualifier.empty() && localMatch)
        return localMatch;
    if(matchCount > 1u && outAmbiguous)
        *outAmbiguous = true;
    return ResultT{};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static b8 IsSelfDefaultedClassImpl(const ClassDecl& cls, const ClassDecl* callerClass)noexcept{
    if(cls.isExtern && cls.isAbstract)
        return false;
    if(cls.isExtern && cls.isSelfDefaulted)
        return true;
    b8 hasAnyCtor = false;
    for(const MethodDecl* m : cls.methods){
        if(m && m->isConstructor){
            hasAnyCtor = true;
            const b8 allowsZeroArgs = m->params.empty() || (m->hasDefaultArgs && m->minArgCount == 0u);
            if(allowsZeroArgs && (callerClass == &cls || m->access == AccessSpecifier::Public))
                return true;
        }
    }
    return !hasAnyCtor;
}

b8 SymbolTable::IsArenaBackedContainer(const MStringView typeName)noexcept{
    return MatchObjectOrGenericType(
        typeName,
        [](const BuiltinObjectTypeInfo& obj)noexcept{ return obj.isArenaBacked; },
        [](const BuiltinGenericTypeInfo& info)noexcept{ return info.isArenaBacked; }
    );
}

b8 SymbolTable::IsSimdRegisterVectorType(const MStringView typeName)noexcept{
    if(const BuiltinSimdVectorInfo* info = FindBuiltinSimdVectorType(typeName))
        return info->cppExportName == info->regCppType;
    return false;
}

b8 SymbolTable::IsSimdRegisterMatrixType(const MStringView typeName)noexcept{
    if(const BuiltinSimdMatrixInfo* info = FindBuiltinSimdMatrixType(typeName))
        return info->cppExportName == info->regCppType;
    return false;
}

b8 SymbolTable::IsSimdRegisterType(const MStringView typeName)noexcept{
    return IsSimdRegisterVectorType(typeName) || IsSimdRegisterMatrixType(typeName);
}

b8 SymbolTable::IsSimdStorageVectorType(const MStringView typeName, u32& outLanes)noexcept{
    return !IsSimdRegisterVectorType(typeName) && IsSimdVectorType(typeName, outLanes);
}

b8 SymbolTable::IsSimdStorageMatrixType(const MStringView typeName)noexcept{
    return !IsSimdRegisterMatrixType(typeName) && IsSimdMatrixType(typeName);
}

b8 SymbolTable::IsSimdStorageType(const MStringView typeName)noexcept{
    return !IsSimdRegisterType(typeName) && IsSimdType(typeName);
}

b8 SymbolTable::IsSimdVectorType(const MStringView typeName, u32& outLanes)noexcept{
    if(const BuiltinSimdVectorInfo* info = FindBuiltinSimdVectorType(typeName)){
        outLanes = info->lanes;
        return true;
    }
    return false;
}

b8 SymbolTable::IsUnalignedVectorType(const MStringView typeName, u32& outLanes)noexcept{
    if(const BuiltinUnalignedVectorInfo* info = FindBuiltinUnalignedVectorType(typeName)){
        outLanes = info->lanes;
        return true;
    }
    return false;
}

b8 SymbolTable::IsUnalignedVectorType(const MStringView typeName)noexcept{
    u32 lanes = 0;
    return IsUnalignedVectorType(typeName, lanes);
}

b8 SymbolTable::IsSimdMatrixType(const MStringView typeName)noexcept{
    return FindBuiltinSimdMatrixType(typeName) != nullptr;
}

b8 SymbolTable::IsSimdType(const MStringView typeName)noexcept{
    u32 lanes = 0u;
    return IsSimdVectorType(typeName, lanes) || IsSimdMatrixType(typeName);
}

b8 SymbolTable::IsSimdOrUnalignedStorageType(const MStringView typeName)noexcept{
    return IsSimdStorageType(typeName) || IsUnalignedVectorType(typeName);
}

b8 SymbolTable::IsSimdStorageOrUnalignedVectorType(const MStringView typeName, u32& outLanes)noexcept{
    return IsSimdStorageVectorType(typeName, outLanes) || IsUnalignedVectorType(typeName, outLanes);
}

b8 SymbolTable::IsStringSwitchType(const MStringView typeName)noexcept{
    if(const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(typeName))
        return objInfo->isStringSwitch;
    return false;
}

b8 SymbolTable::IsShaderEntrypoint(const MethodDecl& method)noexcept{
    return !method.shaderStage.empty() || method.isGpuKernel;
}

b8 SymbolTable::IsValidShaderStageName(const MStringView stage)noexcept{
    return ShaderMetadataExtractor::IsValidStageName(stage);
}

b8 SymbolTable::IsShaderOpaqueHandleType(const MStringView baseTypeName)noexcept{
    if(baseTypeName.empty())
        return false;
    return
        IsShaderOnlyBuiltinType(baseTypeName)
        && !BuiltinTypeSemantics::IsScalarType(baseTypeName)
        && !IsUnalignedVectorType(baseTypeName)
        && baseTypeName != "RayDesc"
        && baseTypeName != "BuiltInTriangleIntersectionAttributes"
    ;
}

b8 SymbolTable::NamespaceMatchesSuffix(const MStringView declNs, MStringView qualifier)noexcept{
    if(qualifier.empty())
        return true;
    if(qualifier == ContractSemantics::s_CppScopeSeparator)
        return declNs.empty();
    if(qualifier.starts_with(ContractSemantics::s_CppScopeSeparator)){
        qualifier.remove_prefix(ContractSemantics::s_CppScopeSeparator.size());
        return declNs == qualifier;
    }
    if(declNs == qualifier)
        return true;
    if(declNs.size() > qualifier.size() && declNs.ends_with(qualifier)){
        const MStringView prefix = declNs.substr(0u, declNs.size() - qualifier.size());
        return prefix.size() > ContractSemantics::s_CppScopeSeparator.size() && prefix.ends_with(ContractSemantics::s_CppScopeSeparator);
    }
    return false;
}

MStringView SymbolTable::JoinScopeQualifier(const Span<const MStringView> segments, const b8 hasLeadingScope, MetaArena& arena){
    if(segments.empty())
        return hasLeadingScope ? MStringView("::") : MStringView{};
    MString qualBuf(arena);
    if(hasLeadingScope)
        qualBuf.append("::");
    for(usize i = 0u; i < segments.size(); ++i){
        if(i > 0u)
            qualBuf.append("::");
        qualBuf.append(segments[i].data(), segments[i].size());
    }
    return InternArenaString(arena, MStringView(qualBuf.data(), qualBuf.size()));
}

b8 SymbolTable::TryExtractGpuTargetExpr(const Expr& arg, MStringView& outQualifier, MStringView& outName, MetaArena& arena){
    outQualifier = {};
    outName = {};
    if(arg.kind == ExprKind::Identifier && !arg.text.empty()){
        outName = arg.text;
        return true;
    }
    if(arg.kind == ExprKind::ScopeAccess && !arg.lhs && arg.text.empty() && !arg.scopeChain.empty()){
        outName = arg.scopeChain.back();
        const usize qualCount = arg.scopeChain.size() - 1u;
        outQualifier = JoinScopeQualifier(Span<const MStringView>(arg.scopeChain.data(), qualCount), arg.hasLeadingScope, arena);
        return !outName.empty();
    }
    return false;
}

ShaderGlobalDecl* SymbolTable::findShaderGlobal(const MStringView name)const noexcept{
    return findShaderGlobalQualified({}, name);
}

ShaderGlobalDecl* SymbolTable::findShaderGlobalQualified(const MStringView qualifier, const MStringView name, b8* const outAmbiguous)const noexcept{
    return __hidden_adhd_symbol_table::FindNamespaceChainedEntry(
        m_shaderGlobalHead,
        m_shaderGlobalNext,
        m_shaderGlobalEntries,
        m_unit.cppNamespace,
        qualifier,
        name,
        outAmbiguous,
        [](const ShaderGlobalEntry&)noexcept{ return true; },
        [](const ShaderGlobalEntry& e)noexcept{ return e.cppNamespace; },
        [](const ShaderGlobalEntry& e)noexcept{ return !e.isImported; },
        [](const ShaderGlobalEntry& e)noexcept -> ShaderGlobalDecl*{ return e.decl; }
    );
}

const FieldDecl* SymbolTable::FindClassField(const ClassDecl& classDecl, const MStringView name)noexcept{
    for(auto* owner = &classDecl; owner; owner = owner->concreteBase){
        for(const FieldDecl* field : owner->fields){
            if(field && field->name == name)
                return field;
        }
    }
    return nullptr;
}

b8 SymbolTable::canAccessMember(const ClassDecl& receiver, const ClassDecl* caller, const ClassDecl* declaringClass, const AccessSpecifier::Enum access)const noexcept{
    const ClassDecl& owner = declaringClass ? *declaringClass : receiver;
    if(access == AccessSpecifier::Public || canAccessPrivateMembers(owner, caller))
        return true;
    if(access == AccessSpecifier::Protected && caller){
        for(auto* object = &receiver; object; object = object->concreteBase){
            if(object == caller){
                for(auto* base = caller->concreteBase; base; base = base->concreteBase){
                    if(base == &owner)
                        return true;
                }
                break;
            }
        }
    }
    return false;
}

b8 SymbolTable::canAccessPrivateMembers(const ClassDecl& target, const ClassDecl* const caller)const noexcept{
    if(caller == &target)
        return true;
    if(!caller || target.friendClasses.empty() || !caller->templateParams.empty())
        return false;
    const MStringView targetNamespace = target.isImported ? target.cppNamespace : m_unit.cppNamespace;
    const MStringView callerNamespace = caller->isImported ? caller->cppNamespace : m_unit.cppNamespace;
    return targetNamespace == callerNamespace && ContainsStringView(target.friendClasses, caller->name);
}

b8 SymbolTable::HasCustomAssignOperator(const ClassDecl& classDecl)noexcept{
    for(const MethodDecl* m : classDecl.methods){
        if(m && m->isOperator && OperatorSemantics::MapOperatorSymbolToTokenType(m->name) == TokenType::Equal)
            return true;
    }
    return false;
}

b8 SymbolTable::build(TranslationUnit& unit, MVector<ParseError>& errors, const b8 synthesizeMaterialHostTypes){
    FOUNDATION_ASSERT(&unit == &m_unit);
    b8 ok = true;

    m_typeEntries.clear();
    m_typeHead.clear();
    m_typeNext.clear();
    m_globalConstantEntries.clear();
    m_globalConstantHead.clear();
    m_globalConstantNext.clear();
    m_shaderGlobalEntries.clear();
    m_shaderGlobalHead.clear();
    m_shaderGlobalNext.clear();
    m_freeFunctions.clear();
    m_freeFunctionHead.clear();
    m_freeFunctionNext.clear();
    m_indexedClasses.clear();
    m_classMethods.clear();
    m_classMethodHead.clear();
    m_classMethodNext.clear();
    m_gpuVariantTargets.clear();
    m_gpuVariantTargetMap.clear();
    m_gpuVariantTargetNext.clear();
    m_gpuVariantEnumOwners.clear();

    const usize totalTypes = unit.enums.size() + unit.interfaces.size() + unit.classes.size() + unit.typeAliases.size();
    m_typeEntries.reserve(totalTypes + 16u);
    m_typeNext.reserve(totalTypes + 16u);
    m_typeHead.reserve(totalTypes + 16u);

    const auto insertTypeEntry = [&](const MStringView name, const TypeSymbolEntry& newEntry) -> b8{
        const MStringView newEffNs = newEntry.isImported ? newEntry.cppNamespace : m_unit.cppNamespace;
        const auto headIt = m_typeHead.find(name);
        if(headIt != m_typeHead.end()){
            for(usize idx = headIt->second; idx != s_InvalidCallableIndex; idx = m_typeNext[idx]){
                const TypeSymbolEntry& prev = m_typeEntries[idx];
                const MStringView prevEffNs = prev.isImported ? prev.cppNamespace : m_unit.cppNamespace;
                if((!prev.isImported && !newEntry.isImported) || prevEffNs == newEffNs)
                    return false;
            }
        }
        const usize newIdx = m_typeEntries.size();
        m_typeEntries.push_back(newEntry);
        m_typeNext.push_back(headIt != m_typeHead.end() ? headIt->second : s_InvalidCallableIndex);
        if(headIt != m_typeHead.end())
            headIt.value() = newIdx;
        else
            m_typeHead.emplace(name, newIdx);
        return true;
    };

    const auto registerTypeSymbols = [&](const auto& decls, const TypeSymbolKind::Enum kind){
        for(auto* decl : decls){
            if(!insertTypeEntry(decl->name, TypeSymbolEntry{ kind, decl, decl->cppNamespace, decl->isImported })){
                ReportAdhdDiagnostic(m_arena, errors, decl->span, "duplicate type symbol name");
                ok = false;
            }
        }
    };

    registerTypeSymbols(unit.enums, TypeSymbolKind::EnumDeclKind);
    registerTypeSymbols(unit.interfaces, TypeSymbolKind::InterfaceDeclKind);
    registerTypeSymbols(unit.classes, TypeSymbolKind::ClassDeclKind);
    registerTypeSymbols(unit.typeAliases, TypeSymbolKind::TypeAliasDeclKind);

    const usize authoredClassCount = unit.classes.size();
    if(ok)
        ResolveMaterialTypes(m_arena, unit, *this, synthesizeMaterialHostTypes);
    if(unit.classes.size() > authoredClassCount)
        registerTypeSymbols(Span<ClassDecl* const>(unit.classes.data() + authoredClassCount, unit.classes.size() - authoredClassCount), TypeSymbolKind::ClassDeclKind);

    m_indexedClasses.reserve(unit.classes.size());
    usize totalClassMethods = 0u;
    for(const ClassDecl* cls : unit.classes)
        totalClassMethods += cls->methods.size();
    m_classMethods.reserve(totalClassMethods);
    m_classMethodNext.reserve(totalClassMethods);
    m_classMethodHead.reserve(totalClassMethods);
    HashMap<ClassMethodKey, usize, MetaArena, ClassMethodKeyHash> classMethodTail(m_arena);
    classMethodTail.reserve(totalClassMethods);

    for(ClassDecl* cls : unit.classes){
        cls->concreteBase = nullptr;
        m_indexedClasses.insert(cls);
        for(FieldDecl* field : cls->fields)
            field->declaringClass = cls;
        for(MethodDecl* method : cls->methods){
            method->declaringClass = cls;
            if(method->isConstructor || method->isDestructor)
                continue;
            const usize idx = m_classMethods.size();
            m_classMethods.push_back(method);
            m_classMethodNext.push_back(s_InvalidCallableIndex);
            const ClassMethodKey key{ cls, method->name };
            auto [tailIt, inserted] = classMethodTail.emplace(key, idx);
            if(inserted){
                m_classMethodHead.emplace(key, idx);
            }
            else{
                m_classMethodNext[tailIt->second] = idx;
                tailIt.value() = idx;
            }
        }
        for(const TypeRef* baseRef : cls->implementedInterfaces){
            const auto* base = baseRef ? findClass(resolveBaseTypeName(baseRef->name)) : nullptr;
            if(!base || !base->isExtensible)
                continue;
            if(cls->concreteBase){
                ReportAdhdDiagnostic(m_arena, errors, cls->span, "only one authored concrete base is supported");
                ok = false;
                break;
            }
            cls->concreteBase = base;
        }
    }
    for(ClassDecl* cls : unit.classes){
        const ClassDecl* current = cls->concreteBase;
        for(usize depth = 0u; current; ++depth, current = current->concreteBase){
            if(current == cls || depth >= unit.classes.size()){
                ReportAdhdDiagnostic(m_arena, errors, cls->span, "cyclic concrete class inheritance is prohibited");
                cls->concreteBase = nullptr;
                ok = false;
                break;
            }
        }
    }

    m_freeFunctions.reserve(unit.freeFunctions.size());
    m_freeFunctionNext.reserve(unit.freeFunctions.size());
    HashMap<MStringView, usize, MetaArena, MStringViewHash> freeFunctionTail(m_arena);
    freeFunctionTail.reserve(unit.freeFunctions.size());
    m_freeFunctionHead.reserve(unit.freeFunctions.size());
    for(MethodDecl* fn : unit.freeFunctions){
        const usize idx = m_freeFunctions.size();
        m_freeFunctions.push_back(fn);
        m_freeFunctionNext.push_back(s_InvalidCallableIndex);
        if(!fn)
            continue;
        if(fn->isGpuKernel){
            const MStringView effNs = fn->isImported ? fn->cppNamespace : m_unit.cppNamespace;
            const auto existingIt = m_freeFunctionHead.find(fn->name);
            if(existingIt != m_freeFunctionHead.end()){
                for(usize pi = existingIt->second; pi != s_InvalidCallableIndex; pi = m_freeFunctionNext[pi]){
                    const MethodDecl* const prevFn = m_freeFunctions[pi];
                    if(!prevFn || !prevFn->isGpuKernel)
                        continue;
                    const MStringView prevNs = prevFn->isImported ? prevFn->cppNamespace : m_unit.cppNamespace;
                    if((!prevFn->isImported && !fn->isImported) || prevNs == effNs){
                        ReportAdhdDiagnostic(m_arena, errors, fn->span, "duplicate '[gpu_kernel]' name");
                        ok = false;
                        break;
                    }
                }
            }
        }
        auto [tailIt, inserted] = freeFunctionTail.emplace(fn->name, idx);
        if(inserted){
            m_freeFunctionHead.emplace(fn->name, idx);
        }
        else{
            m_freeFunctionNext[tailIt->second] = idx;
            tailIt.value() = idx;
        }
    }

    m_globalConstantEntries.reserve(unit.globalConstants.size());
    m_globalConstantNext.reserve(unit.globalConstants.size());
    m_globalConstantHead.reserve(unit.globalConstants.size());
    for(Stmt* c : unit.globalConstants){
        if(!c)
            continue;
        const MStringView effNs = c->isImported ? c->cppNamespace : m_unit.cppNamespace;
        const auto headIt = m_globalConstantHead.find(c->name);
        b8 duplicateConst = false;
        if(headIt != m_globalConstantHead.end()){
            for(usize idx = headIt->second; idx != s_InvalidCallableIndex; idx = m_globalConstantNext[idx]){
                const GlobalConstantEntry& prev = m_globalConstantEntries[idx];
                if((!prev.isImported && !c->isImported) || prev.cppNamespace == effNs){
                    duplicateConst = true;
                    break;
                }
            }
        }
        if(duplicateConst){
            ReportAdhdDiagnostic(m_arena, errors, c->span, "duplicate file-level 'const' name");
            ok = false;
            continue;
        }
        const usize newIdx = m_globalConstantEntries.size();
        m_globalConstantEntries.push_back(GlobalConstantEntry{ c, effNs, c->isImported });
        m_globalConstantNext.push_back(headIt != m_globalConstantHead.end() ? headIt->second : s_InvalidCallableIndex);
        if(headIt != m_globalConstantHead.end())
            headIt.value() = newIdx;
        else
            m_globalConstantHead.emplace(c->name, newIdx);
    }

    m_shaderGlobalEntries.reserve(unit.shaderGlobals.size());
    m_shaderGlobalNext.reserve(unit.shaderGlobals.size());
    m_shaderGlobalHead.reserve(unit.shaderGlobals.size());
    for(ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(!sg)
            continue;
        const MStringView sgNs = sg->isImported ? sg->cppNamespace : m_unit.cppNamespace;
        const MStringView lookupSgNs = sgNs.empty() ? MStringView("::") : sgNs;
        if(findGlobalConstantQualified(lookupSgNs, sg->name) != nullptr || findShaderGlobalQualified(lookupSgNs, sg->name) != nullptr){
            ReportAdhdDiagnostic(m_arena, errors, sg->span, "duplicate file-level 'const' or shader global name");
            ok = false;
            continue;
        }
        const auto headIt = m_shaderGlobalHead.find(sg->name);
        const usize newIdx = m_shaderGlobalEntries.size();
        m_shaderGlobalEntries.push_back(ShaderGlobalEntry{ sg, sgNs, sg->isImported });
        m_shaderGlobalNext.push_back(headIt != m_shaderGlobalHead.end() ? headIt->second : s_InvalidCallableIndex);
        if(headIt != m_shaderGlobalHead.end())
            headIt.value() = newIdx;
        else
            m_shaderGlobalHead.emplace(sg->name, newIdx);
    }

    const auto registerGpuVariantTarget = [&](
        const MStringView targetName,
        const MStringView cppStructSimpleName,
        const MStringView cppNamespace,
        const MStringView requiredHeader,
        const ClassDecl* const pipeline,
        const MethodDecl* const kernel,
        const Span<const ShaderDefineAxis> unionDefines
    ){
        MString qualStruct(m_arena);
        if(!cppNamespace.empty()){
            qualStruct.append("::");
            qualStruct.append(cppNamespace.data(), cppNamespace.size());
            qualStruct.append("::");
        }
        qualStruct.append(cppStructSimpleName.data(), cppStructSimpleName.size());
        const MStringView cppStructQualName = InternArenaString(m_arena, MStringView(qualStruct.data(), qualStruct.size()));

        MVector<PreparedVariantAxisInfo> preparedAxes(m_arena);
        b8 overflow = false;
        ShaderMetadataExtractor::CollectPreparedVariantAxes(unionDefines, m_arena, preparedAxes, &overflow);

        GpuVariantTargetInfo info(m_arena);
        info.targetName = targetName;
        info.cppStructQualName = cppStructQualName;
        info.cppNamespace = cppNamespace;
        info.requiredHeader = requiredHeader;
        info.pipeline = pipeline;
        info.kernel = kernel;
        info.overflow = overflow;
        info.axisEntries.reserve(preparedAxes.size());
        info.sortedAxisEnums.reserve(preparedAxes.size());

        for(const PreparedVariantAxisInfo& pax : preparedAxes){
            const MStringView enumSimpleName = InternArenaString(m_arena, MStringView(pax.enumName.data(), pax.enumName.size()));
            const MStringView fullEnumAdhdName = JoinScopedCppName(m_arena, targetName, enumSimpleName);
            const MStringView fullCppExportName = JoinScopedCppName(m_arena, cppStructQualName, enumSimpleName);

            EnumDecl* ed = AllocateAstNode<EnumDecl>(m_arena);
            ed->name = fullEnumAdhdName;
            ed->sizeTypeName = "u32";
            ed->underlyingSize = 4u;
            ed->underlyingAlign = 4u;
            ed->cppNamespace = cppNamespace;
            ed->cppExportName = fullCppExportName;
            ed->requiredHeader = requiredHeader;
            ed->isDirectCppEnum = true;
            ed->isImported = true;
            ed->isFlag = false;
            ed->entries.reserve(pax.memberNames.size());
            for(usize vi = 0u; vi < pax.memberNames.size(); ++vi){
                EnumEntry entry;
                entry.name = InternArenaString(m_arena, MStringView(pax.memberNames[vi].data(), pax.memberNames[vi].size()));
                ed->entries.push_back(Move(entry));
            }

            const b8 isImportedEnum = (pipeline ? pipeline->isImported : (kernel ? kernel->isImported : true));
            if(!insertTypeEntry(fullEnumAdhdName, TypeSymbolEntry{ TypeSymbolKind::EnumDeclKind, ed, cppNamespace, isImportedEnum })){
                ok = false;
                continue;
            }
            m_gpuVariantEnumOwners.emplace(ed, GpuVariantEnumOwner{ pipeline, kernel });
            info.axisEntries.push_back(GpuVariantAxisEntry{ pax.defineName, enumSimpleName, ed });
            info.sortedAxisEnums.push_back(ed);
        }

        if(pipeline){
            for(const MethodDecl* method : pipeline->methods){
                if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
                    continue;
                MString selectorBuf(m_arena);
                ShaderMetadataExtractor::AppendCapitalizedStageName(selectorBuf, method->name);
                selectorBuf.append("VariantName");

                MVector<ShaderDefineAxis> stageDefines(m_arena);
                ShaderMetadataExtractor::CollectPipelineStageDefines(*pipeline, method->name, stageDefines);
                MVector<PreparedVariantAxisInfo> stageAxes(m_arena);
                b8 stageOverflow = false;
                ShaderMetadataExtractor::CollectPreparedVariantAxes(Span<const ShaderDefineAxis>(stageDefines.data(), stageDefines.size()), m_arena, stageAxes, &stageOverflow);

                GpuVariantStageInfo stInfo(m_arena);
                stInfo.stageName = method->name;
                stInfo.selectorMethodName = InternArenaString(m_arena, MStringView(selectorBuf.data(), selectorBuf.size()));
                stInfo.overflow = stageOverflow;
                stInfo.sortedAxisEnums.reserve(stageAxes.size());
                for(const PreparedVariantAxisInfo& sax : stageAxes){
                    for(const GpuVariantAxisEntry& unionAx : info.axisEntries){
                        if(unionAx.defineName == sax.defineName){
                            stInfo.sortedAxisEnums.push_back(unionAx.enumDecl);
                            break;
                        }
                    }
                }
                info.stages.push_back(Move(stInfo));
            }
        }

        const usize targetIdx = m_gpuVariantTargets.size();
        m_gpuVariantTargets.push_back(Move(info));
        const auto vtHeadIt = m_gpuVariantTargetMap.find(targetName);
        m_gpuVariantTargetNext.push_back(vtHeadIt != m_gpuVariantTargetMap.end() ? vtHeadIt->second : s_InvalidCallableIndex);
        if(vtHeadIt != m_gpuVariantTargetMap.end())
            vtHeadIt.value() = targetIdx;
        else
            m_gpuVariantTargetMap.emplace(targetName, targetIdx);
    };

    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuPipeline)
            continue;
        MVector<ShaderDefineAxis> unionDefines(m_arena);
        ShaderMetadataExtractor::CollectPipelineUnionDefines(*cls, unionDefines);
        MStringView variantStructName = cls->name;
        if(!cls->templateParams.empty()){
            MString buf(m_arena);
            buf.append(cls->name.data(), cls->name.size());
            buf.append("Variants");
            variantStructName = InternArenaString(m_arena, MStringView(buf.data(), buf.size()));
        }
        registerGpuVariantTarget(
            cls->name,
            variantStructName,
            cls->cppNamespace,
            cls->requiredHeader,
            cls,
            nullptr,
            Span<const ShaderDefineAxis>(unionDefines.data(), unionDefines.size())
        );
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isGpuKernel || fn->shaderDefines.empty())
            continue;
        MString kernelStructBuf(m_arena);
        kernelStructBuf.append(fn->name.data(), fn->name.size());
        kernelStructBuf.append(fn->templateParams.empty() ? "GpuKernel" : "GpuKernelVariants");
        const MStringView kernelStructName = InternArenaString(m_arena, MStringView(kernelStructBuf.data(), kernelStructBuf.size()));
        registerGpuVariantTarget(
            fn->name,
            kernelStructName,
            fn->cppNamespace,
            fn->requiredHeader,
            nullptr,
            fn,
            Span<const ShaderDefineAxis>(fn->shaderDefines.data(), fn->shaderDefines.size())
        );
    }

    return ok;
}

void SymbolTable::registerFreeFunction(MethodDecl* const fn){
    if(!fn)
        return;
    const usize idx = m_freeFunctions.size();
    m_freeFunctions.push_back(fn);
    m_freeFunctionNext.push_back(s_InvalidCallableIndex);
    const auto headIt = m_freeFunctionHead.find(fn->name);
    if(headIt == m_freeFunctionHead.end()){
        m_freeFunctionHead.emplace(fn->name, idx);
        return;
    }
    usize tail = headIt->second;
    while(m_freeFunctionNext[tail] != s_InvalidCallableIndex)
        tail = m_freeFunctionNext[tail];
    m_freeFunctionNext[tail] = idx;
}

EnumDecl* SymbolTable::findEnum(const MStringView name)const noexcept{
    const TypeSymbolKind::Enum kind = TypeSymbolKind::EnumDeclKind;
    const TypeSymbolEntry* entry = findTypeEntry({}, name, &kind);
    return entry ? static_cast<EnumDecl*>(entry->decl) : nullptr;
}

EnumDecl* SymbolTable::findEnumQualified(const MStringView qualifier, const MStringView name, b8* const outAmbiguous)const noexcept{
    const TypeSymbolKind::Enum kind = TypeSymbolKind::EnumDeclKind;
    const TypeSymbolEntry* entry = findTypeEntry(qualifier, name, &kind, outAmbiguous);
    return entry ? static_cast<EnumDecl*>(entry->decl) : nullptr;
}

InterfaceDecl* SymbolTable::findInterface(const MStringView name)const noexcept{
    const TypeSymbolKind::Enum kind = TypeSymbolKind::InterfaceDeclKind;
    const TypeSymbolEntry* entry = findTypeEntry({}, name, &kind);
    return entry ? static_cast<InterfaceDecl*>(entry->decl) : nullptr;
}

ClassDecl* SymbolTable::findClass(const MStringView name)const noexcept{
    const TypeSymbolKind::Enum kind = TypeSymbolKind::ClassDeclKind;
    const TypeSymbolEntry* entry = findTypeEntry({}, name, &kind);
    return entry ? static_cast<ClassDecl*>(entry->decl) : nullptr;
}

ClassDecl* SymbolTable::findClassQualified(const MStringView qualifier, const MStringView name, b8* const outAmbiguous)const noexcept{
    const TypeSymbolKind::Enum kind = TypeSymbolKind::ClassDeclKind;
    const TypeSymbolEntry* entry = findTypeEntry(qualifier, name, &kind, outAmbiguous);
    return entry ? static_cast<ClassDecl*>(entry->decl) : nullptr;
}

ClassDecl* SymbolTable::findClassForTypeRef(const TypeRef& typeRef)const noexcept{
    const MStringView baseName = typeRef.name;
    if(typeRef.nestedMemberName.empty())
        return findClass(baseName);
    const usize totalLen = baseName.size() + 2u + typeRef.nestedMemberName.size();
    if(totalLen <= 512u){
        MChar buf[512];
        for(usize i = 0u; i < baseName.size(); ++i)
            buf[i] = baseName[i];
        buf[baseName.size()] = ':';
        buf[baseName.size() + 1u] = ':';
        for(usize i = 0u; i < typeRef.nestedMemberName.size(); ++i)
            buf[baseName.size() + 2u + i] = typeRef.nestedMemberName[i];
        return findClass(MStringView(buf, totalLen));
    }
    MString fullName(m_arena);
    fullName.reserve(totalLen);
    fullName.append(baseName.data(), baseName.size());
    fullName.append("::");
    fullName.append(typeRef.nestedMemberName.data(), typeRef.nestedMemberName.size());
    return findClass(MStringView(fullName.data(), fullName.size()));
}

TypeAliasDecl* SymbolTable::findTypeAlias(const MStringView name)const noexcept{
    const TypeSymbolKind::Enum kind = TypeSymbolKind::TypeAliasDeclKind;
    const TypeSymbolEntry* entry = findTypeEntry({}, name, &kind);
    return entry ? static_cast<TypeAliasDecl*>(entry->decl) : nullptr;
}

MethodDecl* SymbolTable::findFreeFunction(const MStringView name, const usize* preferredArgCount, const Span<const MStringView> argTypeNames, const Span<const u8> argIsMut)const noexcept{
    const auto it = m_freeFunctionHead.find(name);
    if(it == m_freeFunctionHead.end())
        return nullptr;
    MethodDecl* bestMatch = nullptr;
    i32 bestScore = -1;
    for(usize idx = it->second; idx != s_InvalidCallableIndex; idx = m_freeFunctionNext[idx]){
        MethodDecl* const fn = m_freeFunctions[idx];
        if(CallableOverloadSelector::ConsiderScoredCallableCandidate(*this, preferredArgCount, argTypeNames, argIsMut, *fn, bestMatch, bestScore))
            return bestMatch;
    }
    return bestMatch;
}

void SymbolTable::collectFreeFunctionOverloads(const MStringView name, MVector<MethodDecl*>& outMethods)const{
    const auto it = m_freeFunctionHead.find(name);
    if(it == m_freeFunctionHead.end())
        return;
    for(usize idx = it->second; idx != s_InvalidCallableIndex; idx = m_freeFunctionNext[idx]){
        if(m_freeFunctions[idx])
            outMethods.push_back(m_freeFunctions[idx]);
    }
}

MethodDecl* SymbolTable::findUniqueFreeFunction(const MStringView name, b8& outAmbiguous)const noexcept{
    outAmbiguous = false;
    const auto it = m_freeFunctionHead.find(name);
    if(it == m_freeFunctionHead.end())
        return nullptr;
    MethodDecl* function = nullptr;
    const TypeComparator comparator(*this);
    for(usize idx = it->second; idx != s_InvalidCallableIndex; idx = m_freeFunctionNext[idx]){
        MethodDecl* const candidate = m_freeFunctions[idx];
        if(
            !candidate->templateParams.empty()
            || (function && (
                function->cppNamespace != candidate->cppNamespace
                || !comparator.doParamListsMatch(function->params, candidate->params)
                || !comparator.areEquivalent(function->returnType, candidate->returnType)
            ))
        ){
            outAmbiguous = true;
            return nullptr;
        }
        if(!function || candidate->hasBody)
            function = candidate;
    }
    return function;
}

const TypeRef* SymbolTable::classConstructorType(const Expr& call)const{
    if(call.kind != ExprKind::Call || !call.lhs || call.lhs->kind != ExprKind::Identifier
        || call.isBuiltinCall || (call.resolvedCallee && !call.resolvedCallee->isConstructor))
        return nullptr;
    const MStringView name = call.lhs->text;
    if(!findClass(resolveBaseTypeName(name)))
        return nullptr;
    if(call.cachedTypeRef)
        return unwrapTypeAlias(call.cachedTypeRef);
    TypeRef* constructed = AllocateAstNode<TypeRef>(m_arena);
    constructed->name = name;
    constructed->templateArgs = call.callTemplateArgs;
    return unwrapTypeAlias(constructed);
}

const Stmt* SymbolTable::findGlobalConstantRef(const Expr& e)const noexcept{
    if(e.kind == ExprKind::Identifier && !e.isBuiltinConstant)
        return findGlobalConstant(e.text);
    if(e.kind == ExprKind::ScopeAccess && !e.scopeChain.empty()){
        if(e.scopeChain.size() == 1u && !e.hasLeadingScope)
            return findGlobalConstant(e.scopeChain[0]);
        const MStringView qual = SymbolTable::JoinScopeQualifier(
            Span<const MStringView>(e.scopeChain.data(), e.scopeChain.size() - 1u),
            e.hasLeadingScope,
            m_arena
        );
        return findGlobalConstantQualified(qual, e.scopeChain.back());
    }
    return nullptr;
}

Stmt* SymbolTable::findGlobalConstant(const MStringView name)const noexcept{
    return findGlobalConstantQualified({}, name);
}

Stmt* SymbolTable::findGlobalConstantQualified(const MStringView qualifier, const MStringView name, b8* const outAmbiguous)const noexcept{
    return __hidden_adhd_symbol_table::FindNamespaceChainedEntry(
        m_globalConstantHead,
        m_globalConstantNext,
        m_globalConstantEntries,
        m_unit.cppNamespace,
        qualifier,
        name,
        outAmbiguous,
        [](const GlobalConstantEntry&)noexcept{ return true; },
        [](const GlobalConstantEntry& e)noexcept{ return e.cppNamespace; },
        [](const GlobalConstantEntry& e)noexcept{ return !e.isImported; },
        [](const GlobalConstantEntry& e)noexcept -> Stmt*{ return e.decl; }
    );
}

b8 SymbolTable::hasMultipleFreeFunctions(const MStringView name)const noexcept{
    const auto it = m_freeFunctionHead.find(name);
    return it != m_freeFunctionHead.end() && m_freeFunctionNext[it->second] != s_InvalidCallableIndex;
}

b8 SymbolTable::hasMultipleClassMethods(const ClassDecl& classDecl, const MStringView name, const b8 staticOnly)const noexcept{
    for(auto* owner = &classDecl; owner; owner = owner->concreteBase){
        if(m_indexedClasses.find(owner) != m_indexedClasses.end()){
            const auto it = m_classMethodHead.find(ClassMethodKey{ owner, name });
            if(it == m_classMethodHead.end())
                continue;
            u32 matchCount = 0u;
            b8 anyNonOp = false;
            for(usize idx = it->second; idx != s_InvalidCallableIndex; idx = m_classMethodNext[idx]){
                const MethodDecl* m = m_classMethods[idx];
                if(m->isOperator)
                    continue;
                anyNonOp = true;
                if(staticOnly && !m->isStatic)
                    continue;
                ++matchCount;
                if(matchCount > 1u)
                    return true;
            }
            if(matchCount > 0u || anyNonOp)
                return false;
            continue;
        }
        u32 matchCount = 0u;
        b8 anyWithName = false;
        for(const MethodDecl* m : owner->methods){
            if(!m || m->isConstructor || m->isDestructor || m->isOperator || m->name != name)
                continue;
            anyWithName = true;
            if(staticOnly && !m->isStatic)
                continue;
            ++matchCount;
            if(matchCount > 1u)
                return true;
        }
        if(matchCount > 0u || anyWithName)
            return false;
    }
    return false;
}

b8 SymbolTable::hasMultipleInterfaceMethods(const TypeRef& ifaceType, const MStringView methodName, const u32 depth)const noexcept{
    u32 count = 0u;
    countInterfaceMethodsUpToTwo(ifaceType, methodName, depth, count);
    return count >= 2u;
}

MethodDecl* SymbolTable::findClassMethod(
    const ClassDecl& classDecl,
    const MStringView name,
    const usize* preferredArgCount,
    const b8 preferConst,
    const b8 requirePublic,
    const Span<const MStringView> argTypeNames,
    const Span<const u8> argIsMut,
    const b8 staticOnly
)const noexcept{
    for(auto* owner = &classDecl; owner; owner = owner->concreteBase){
        if(m_indexedClasses.find(owner) != m_indexedClasses.end()){
            const auto it = m_classMethodHead.find(ClassMethodKey{ owner, name });
            if(it != m_classMethodHead.end()){
                MethodDecl* bestMatch = nullptr;
                i32 bestScore = -1;
                for(usize idx = it->second; idx != s_InvalidCallableIndex; idx = m_classMethodNext[idx]){
                    MethodDecl* m = m_classMethods[idx];
                    if(m->isOperator || (staticOnly && !m->isStatic))
                        continue;
                    const i32 score = CallableOverloadSelector::ScoreClassCallableCandidate(*this, *m, preferredArgCount, preferConst, requirePublic, argTypeNames, argIsMut);
                    if(score > bestScore){
                        bestScore = score;
                        bestMatch = m;
                    }
                }
                return bestMatch;
            }
            if(name == owner->name){
                for(const MethodDecl* local : owner->methods){
                    if(local && local->name == name)
                        return nullptr;
                }
            }
            continue;
        }
        if(MethodDecl* method = CallableOverloadSelector::FindScoredClassCallable(*this, *owner, name, false, preferredArgCount, preferConst, requirePublic, argTypeNames, argIsMut, staticOnly))
            return method;
        for(const MethodDecl* local : owner->methods){
            if(local->name == name)
                return nullptr;
        }
    }
    return nullptr;
}

MethodDecl* SymbolTable::findClassOperator(
    const ClassDecl& classDecl,
    const MStringView opName,
    const usize* preferredArgCount,
    const b8 preferConst,
    const b8 requirePublic,
    const Span<const MStringView> argTypeNames,
    const Span<const u8> argIsMut
)const noexcept{
    if(m_indexedClasses.find(&classDecl) != m_indexedClasses.end()){
        const auto it = m_classMethodHead.find(ClassMethodKey{ &classDecl, opName });
        if(it == m_classMethodHead.end())
            return nullptr;
        MethodDecl* bestMatch = nullptr;
        i32 bestScore = -1;
        for(usize idx = it->second; idx != s_InvalidCallableIndex; idx = m_classMethodNext[idx]){
            MethodDecl* m = m_classMethods[idx];
            if(!m->isOperator)
                continue;
            const i32 score = CallableOverloadSelector::ScoreClassCallableCandidate(*this, *m, preferredArgCount, preferConst, requirePublic, argTypeNames, argIsMut);
            if(score > bestScore){
                bestScore = score;
                bestMatch = m;
            }
        }
        return bestMatch;
    }
    return CallableOverloadSelector::FindScoredClassCallable(*this, classDecl, opName, true, preferredArgCount, preferConst, requirePublic, argTypeNames, argIsMut);
}

MethodDecl* SymbolTable::findClassConstructor(const ClassDecl& classDecl, const usize argCount, const b8 requirePublic, const Span<const MStringView> argTypeNames, const Span<const u8> argIsMut)const noexcept{
    return CallableOverloadSelector::FindClassConstructor(*this, classDecl, argCount, requirePublic, argTypeNames, argIsMut);
}

MethodDecl* SymbolTable::findInterfaceMethod(const TypeRef& ifaceType, const MStringView methodName, const usize* preferredArgCount, const u32 depth, const Span<const MStringView> argTypeNames, const Span<const u8> argIsMut)const noexcept{
    if(depth > 16u)
        return nullptr;
    const TypeRef* resolvedIface = unwrapTypeAlias(&ifaceType);
    if(!resolvedIface)
        return nullptr;
    const InterfaceDecl* iface = findInterface(resolvedIface->name);
    if(!iface)
        return nullptr;

    const b8 hasSubst = !iface->templateParams.empty() && !resolvedIface->templateArgs.empty();

    MethodDecl* bestMatch = nullptr;
    i32 bestScore = -1;
    for(MethodDecl* method : iface->methods){
        if(method && method->name == methodName){
            MethodDecl* subMethod = TypeSubstitution::SubstituteInterfaceMethod(*this, hasSubst, iface->templateParams, resolvedIface->templateArgs, method, m_arena);
            if(CallableOverloadSelector::ConsiderScoredCallableCandidate(*this, preferredArgCount, argTypeNames, argIsMut, *subMethod, bestMatch, bestScore))
                return bestMatch;
        }
    }

    for(const TypeRef* baseType : iface->baseInterfaces){
        if(!baseType)
            continue;
        const TypeRef* subBase = substituteTypeParams(baseType, iface->templateParams, resolvedIface);
        if(!subBase)
            continue;
        MethodDecl* inherited = findInterfaceMethod(*subBase, methodName, preferredArgCount, depth + 1u, argTypeNames, argIsMut);
        if(inherited){
            if(CallableOverloadSelector::ConsiderScoredCallableCandidate(*this, preferredArgCount, argTypeNames, argIsMut, *inherited, bestMatch, bestScore))
                return bestMatch;
        }
    }

    return bestMatch;
}

void SymbolTable::collectAllInterfaceMethods(const TypeRef& ifaceType, const u32 depth, MVector<MethodDecl*>& outMethods)const{
    if(depth > 16u)
        return;
    const TypeRef* resolvedIface = unwrapTypeAlias(&ifaceType);
    if(!resolvedIface)
        return;
    const InterfaceDecl* iface = findInterface(resolvedIface->name);
    if(!iface)
        return;

    const b8 hasSubst = !iface->templateParams.empty() && !resolvedIface->templateArgs.empty();
    for(const TypeRef* baseType : iface->baseInterfaces){
        if(!baseType)
            continue;
        const TypeRef* subBase = substituteTypeParams(baseType, iface->templateParams, resolvedIface);
        if(subBase)
            collectAllInterfaceMethods(*subBase, depth + 1u, outMethods);
    }

    for(MethodDecl* method : iface->methods){
        if(!method)
            continue;
        outMethods.push_back(TypeSubstitution::SubstituteInterfaceMethod(*this, hasSubst, iface->templateParams, resolvedIface->templateArgs, method, m_arena));
    }
}

const TypeRef* SymbolTable::substituteTypeParams(const TypeRef& origType, const Span<const TemplateParamDecl> templateParams, const Span<const TypeArg> templateArgs)const{
    return TypeSubstitution::SubstituteAliasType(origType, templateParams, templateArgs, m_arena);
}

const TypeRef* SymbolTable::substituteTypeParams(const TypeRef* origType, const Span<const TemplateParamDecl> templateParams, const TypeRef* instanceTypeRef)const{
    if(!origType || !instanceTypeRef || templateParams.empty() || instanceTypeRef->templateArgs.empty())
        return origType;
    return substituteTypeParams(*origType, templateParams, instanceTypeRef->templateArgs);
}

const TypeRef* SymbolTable::unwrapTypeAlias(const TypeRef* type)const noexcept{
    if(!type)
        return nullptr;
    ParamPassingMode::Enum outerRefMode = type->refMode;
    const TypeRef* cur = type;
    for(u32 depth = 0u; cur && !cur->isFuncType && !cur->isAuto && depth < 16u; ++depth){
        const TypeAliasDecl* aliasDecl = findTypeAlias(cur->name);
        if(!aliasDecl || !aliasDecl->aliasedType)
            break;
        cur = substituteTypeParams(aliasDecl->aliasedType, aliasDecl->templateParams, cur);
        if(cur && outerRefMode == ParamPassingMode::None && cur->refMode != ParamPassingMode::None)
            outerRefMode = cur->refMode;
    }
    if(cur && outerRefMode != ParamPassingMode::None && cur->refMode != outerRefMode)
        return CloneTypeRefWithMode(m_arena, *cur, outerRefMode);
    return cur;
}

ParamPassingMode::Enum SymbolTable::resolveRefMode(const TypeRef* type)const noexcept{
    if(!type)
        return ParamPassingMode::None;
    if(type->refMode != ParamPassingMode::None)
        return type->refMode;
    const TypeRef* unwrapped = unwrapTypeAlias(type);
    return unwrapped ? unwrapped->refMode : ParamPassingMode::None;
}

MStringView SymbolTable::resolveBaseTypeName(MStringView typeName)const noexcept{
    for(u32 depth = 0u; !typeName.empty() && depth < 16u; ++depth){
        const TypeAliasDecl* aliasDecl = findTypeAlias(typeName);
        if(!aliasDecl || !aliasDecl->aliasedType || aliasDecl->aliasedType->isFuncType)
            break;
        typeName = aliasDecl->aliasedType->name;
    }
    return typeName;
}

b8 SymbolTable::isSelfDefaultedType(const MStringView typeName, const ClassDecl* callerClass)const noexcept{
    if(const TypeAliasDecl* aliasDecl = findTypeAlias(typeName)){
        if(aliasDecl->aliasedType && aliasDecl->aliasedType->isFuncType)
            return false;
    }
    const MStringView baseName = resolveBaseTypeName(typeName);
    if(const ClassDecl* cls = findClass(baseName))
        return IsSelfDefaultedClassImpl(*cls, callerClass);
    if(findInterface(baseName))
        return false;
    if(IsUnalignedVectorType(baseName) || findEnum(baseName) != nullptr)
        return true;
    if(!hasTypeSymbol(baseName)){
        if(FindBuiltinEnum(baseName) != nullptr)
            return true;
        return MatchObjectOrGenericType(
            baseName,
            [](const BuiltinObjectTypeInfo& obj)noexcept{ return obj.isSelfDefaulted; },
            [](const BuiltinGenericTypeInfo& info)noexcept{ return info.isSelfDefaulted; }
        );
    }
    return false;
}

b8 SymbolTable::isSelfDefaultedType(const TypeRef& typeRef, const ClassDecl* callerClass)const noexcept{
    const TypeRef* unwrapped = unwrapTypeAlias(&typeRef);
    const TypeRef& eff = unwrapped ? *unwrapped : typeRef;
    if(eff.isFuncType)
        return false;
    if(!eff.nestedMemberName.empty()){
        const ClassDecl* cls = findClassForTypeRef(eff);
        return cls != nullptr && IsSelfDefaultedClassImpl(*cls, callerClass);
    }
    if(!isSelfDefaultedType(eff.name, callerClass))
        return false;
    if(eff.templateArgs.empty())
        return true;
    const auto canInitialize = [&](const auto& self, const TypeRef* type, const ClassDecl* caller, const u32 depth) -> b8{
        if(!type || depth > 32u)
            return true;
        const TypeRef* element = UnwrapArrayElementType(*this, type);
        if(!element)
            return true;
        if(resolveRefMode(element) != ParamPassingMode::None)
            return false;
        const ClassDecl* cls = findClassForTypeRef(*element);
        if(!cls)
            return true;
        if(!IsSelfDefaultedClassImpl(*cls, caller))
            return false;
        if(cls->isExtern || element->templateArgs.empty() || findClassConstructor(*cls, 0u))
            return true;
        for(const FieldDecl* field : cls->fields){
            if(!field || field->isStatic || !field->type || field->defaultExpr || field->hasCtorInit)
                continue;
            const TypeRef* member = substituteTypeParams(field->type, cls->templateParams, element);
            if(!self(self, member, cls, depth + 1u))
                return false;
        }
        return true;
    };
    return canInitialize(canInitialize, &eff, callerClass, 0u);
}

b8 SymbolTable::isSmallValueType(MStringView typeName)const noexcept{
    typeName = resolveBaseTypeName(typeName);
    if(BuiltinTypeSemantics::IsScalarType(typeName) || IsSimdRegisterVectorType(typeName) || findEnum(typeName) != nullptr)
        return true;
    if(const ClassDecl* cls = findClass(typeName); cls && cls->isExtern)
        return cls->isSmallValue;
    if(!hasTypeSymbol(typeName)){
        if(FindBuiltinEnum(typeName) != nullptr)
            return true;
        return MatchObjectOrGenericType(
            typeName,
            [](const BuiltinObjectTypeInfo& obj)noexcept{ return obj.isSmallValue; },
            [](const BuiltinGenericTypeInfo& info)noexcept{ return info.isSmallValue; }
        );
    }
    return false;
}

b8 SymbolTable::isBorrowViewType(const MStringView name)const noexcept{
    const MStringView baseName = resolveBaseTypeName(name);
    if(const ClassDecl* cls = findClass(baseName); cls && cls->isExtern)
        return cls->isBorrowView;
    if(hasTypeSymbol(baseName))
        return false;
    return IsBorrowViewType(baseName);
}

b8 SymbolTable::isMutableGenericBorrowView(const TypeRef* const type)const noexcept{
    if(!type)
        return false;
    const ParamPassingMode::Enum refMode = resolveRefMode(type);
    if(refMode != ParamPassingMode::Mut && refMode != ParamPassingMode::Out)
        return false;
    const TypeRef* const unwrapped = unwrapTypeAlias(type);
    const TypeRef& target = unwrapped ? *unwrapped : *type;
    if(hasTypeSymbol(target.name) || target.templateArgs.size() != 1u || !target.templateArgs[0].type)
        return false;
    const BuiltinGenericTypeInfo* const genericInfo = FindBuiltinGenericType(target.name);
    return genericInfo != nullptr && genericInfo->isBorrowView;
}

b8 SymbolTable::isNonThreadSafeContainer(const MStringView name)const noexcept{
    const MStringView baseName = resolveBaseTypeName(name);
    if(const ClassDecl* cls = findClass(baseName)){
        if(cls->isExtern)
            return cls->isNonThreadSafeContainer;
        return BuiltinTypeSemantics::IsNonThreadSafeGpuWrapperTypeName(baseName);
    }
    if(hasTypeSymbol(baseName))
        return false;
    return IsNonThreadSafeContainer(baseName);
}

MStringView SymbolTable::findTypeNamespace(const MStringView name)const noexcept{
    const TypeSymbolEntry* entry = findTypeEntry({}, name);
    return entry ? entry->cppNamespace : MStringView{};
}

b8 SymbolTable::hasTypeSymbol(const MStringView name)const noexcept{
    return findTypeEntry({}, name) != nullptr;
}

b8 SymbolTable::isEnumType(const MStringView name)const noexcept{
    return findEnum(name) != nullptr || (!hasTypeSymbol(name) && FindBuiltinEnum(name) != nullptr);
}

b8 SymbolTable::isInterfaceOrAbstractType(const MStringView name)const noexcept{
    return findInterface(name) != nullptr || isAbstractBuiltinType(name);
}

b8 SymbolTable::isAbstractBuiltinType(const MStringView name)const noexcept{
    const MStringView baseName = resolveBaseTypeName(name);
    if(const ClassDecl* cls = findClass(baseName); cls && cls->isAbstract)
        return true;
    if(hasTypeSymbol(baseName))
        return false;
    if(IsNonCopyableBaseInterfaceName(baseName))
        return true;
    const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(baseName);
    return objInfo && objInfo->isAbstract;
}

b8 SymbolTable::isPolymorphicBaseBuiltinType(const MStringView name)const noexcept{
    const MStringView baseName = resolveBaseTypeName(name);
    if(const ClassDecl* cls = findClass(baseName); cls && cls->isExtern && cls->isPolymorphicBase)
        return true;
    if(hasTypeSymbol(baseName))
        return false;
    const BuiltinObjectTypeInfo* objInfo = FindBuiltinObjectType(baseName);
    return objInfo && objInfo->isPolymorphicBase;
}

const ClassDecl* SymbolTable::findPolymorphicSdkInterface(const MStringView baseName)const noexcept{
    if(const ClassDecl* sdk = findClass(baseName); sdk && sdk->isExtern && sdk->isPolymorphicBase)
        return sdk;
    return FindBuiltinPolymorphicInterfaceDecl(baseName);
}

b8 SymbolTable::hasPolymorphicInterface(const ClassDecl& classDecl)const noexcept{
    for(const TypeRef* ifaceRef : classDecl.implementedInterfaces){
        if(!ifaceRef)
            continue;
        const MStringView baseName = resolveBaseTypeName(ifaceRef->name);
        if(!IsNonCopyableBaseInterfaceName(baseName))
            return true;
    }
    return false;
}

b8 SymbolTable::hasPolymorphicBase(const ClassDecl& classDecl)const noexcept{
    return hasPolymorphicInterface(classDecl) || classDecl.isLogic || classDecl.isSubsystem || !classDecl.assetTypeName.empty() || !classDecl.systemTypeName.empty();
}

const BuiltinReceiverMethodInfo* SymbolTable::findInheritedBuiltinReceiverMethod(const ClassDecl* const cls, const InterfaceDecl* const iface, const MStringView methodName)const noexcept{
    if(cls){
        const ClassRoleContractInfo* roleContract = nullptr;
        if(!cls->assetTypeName.empty())
            roleContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Asset);
        else if(!cls->systemTypeName.empty())
            roleContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::System);
        else if(cls->isSubsystem)
            roleContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Subsystem);
        else if(cls->isLogic)
            roleContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Logic);
        if(roleContract && !roleContract->implicitInterfaceAdhdName.empty()){
            if(const BuiltinReceiverMethodInfo* info = FindBuiltinReceiverMethod(roleContract->implicitInterfaceAdhdName, methodName))
                return info;
        }
        for(const TypeRef* ifaceRef : cls->implementedInterfaces){
            if(!ifaceRef)
                continue;
            const MStringView ifaceName = resolveBaseTypeName(ifaceRef->name);
            if(!findInterface(ifaceName)){
                if(const BuiltinReceiverMethodInfo* info = FindBuiltinReceiverMethod(ifaceName, methodName))
                    return info;
            }
        }
        return nullptr;
    }
    if(iface && !iface->assetTypeName.empty()){
        if(const ClassRoleContractInfo* assetContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Asset); assetContract && !assetContract->implicitInterfaceAdhdName.empty())
            return FindBuiltinReceiverMethod(assetContract->implicitInterfaceAdhdName, methodName);
    }
    return nullptr;
}

MStringView SymbolTable::resolveRoleScopeMemberType(const MStringView scopeName, const MStringView memberName, const b8 allowStaticFields)const noexcept{
    const MStringView baseName = resolveBaseTypeName(scopeName);
    const auto resolveForRole = [memberName, allowStaticFields](const ClassRoleKind::Enum role)noexcept -> MStringView{
        if(ContractSemantics::IsClassRoleTypeNameMethod(role, memberName))
            return BuiltinTypeSemantics::NameTypeName();
        if(allowStaticFields){
            if(ContractSemantics::IsClassRoleTypeNameStaticField(role, memberName))
                return BuiltinTypeSemantics::NameTypeName();
            if(ContractSemantics::IsClassRoleTypeTextStaticField(role, memberName))
                return BuiltinTypeSemantics::StringViewTypeName();
        }
        return {};
    };
    if(const ClassDecl* scopedCls = findClass(baseName)){
        if(!scopedCls->assetTypeName.empty()){
            if(const MStringView t = resolveForRole(ClassRoleKind::Asset); !t.empty())
                return t;
        }
        if(scopedCls->isSubsystem){
            if(const MStringView t = resolveForRole(ClassRoleKind::Subsystem); !t.empty())
                return t;
        }
        if(!scopedCls->systemTypeName.empty()){
            if(const MStringView t = resolveForRole(ClassRoleKind::System); !t.empty())
                return t;
        }
        if(!scopedCls->componentTypeName.empty()){
            if(const MStringView t = resolveForRole(ClassRoleKind::Component); !t.empty())
                return t;
        }
        if(scopedCls->isLogic){
            if(const MStringView t = resolveForRole(ClassRoleKind::Logic); !t.empty())
                return t;
        }
        return {};
    }
    if(const InterfaceDecl* scopedIface = findInterface(baseName); scopedIface && !scopedIface->assetTypeName.empty())
        return resolveForRole(ClassRoleKind::Asset);
    return {};
}

const GpuVariantTargetInfo* SymbolTable::findGpuVariantTarget(const MStringView targetName)const noexcept{
    return findGpuVariantTargetQualified({}, targetName);
}

const GpuVariantTargetInfo* SymbolTable::findGpuVariantTargetQualified(const MStringView qualifier, const MStringView targetName, b8* const outAmbiguous)const noexcept{
    return __hidden_adhd_symbol_table::FindNamespaceChainedEntry(
        m_gpuVariantTargetMap,
        m_gpuVariantTargetNext,
        m_gpuVariantTargets,
        m_unit.cppNamespace,
        qualifier,
        targetName,
        outAmbiguous,
        [](const GpuVariantTargetInfo&)noexcept{ return true; },
        [this](const GpuVariantTargetInfo& info)noexcept{
            const b8 isLocalTarget = (info.pipeline && !info.pipeline->isImported) || (info.kernel && !info.kernel->isImported);
            return isLocalTarget ? m_unit.cppNamespace : info.cppNamespace;
        },
        [](const GpuVariantTargetInfo& info)noexcept{
            return (info.pipeline && !info.pipeline->isImported) || (info.kernel && !info.kernel->isImported);
        },
        [](const GpuVariantTargetInfo& info)noexcept -> const GpuVariantTargetInfo*{ return &info; }
    );
}

EnumDecl* SymbolTable::findGpuVariantEnum(const MStringView targetName, const MStringView axisEnumName)const noexcept{
    return findGpuVariantEnumQualified({}, targetName, axisEnumName);
}

EnumDecl* SymbolTable::findGpuVariantEnumQualified(const MStringView qualifier, const MStringView targetName, const MStringView axisEnumName, b8* const outAmbiguous)const noexcept{
    const GpuVariantTargetInfo* target = findGpuVariantTargetQualified(qualifier, targetName, outAmbiguous);
    if(!target)
        return nullptr;
    for(const GpuVariantAxisEntry& ax : target->axisEntries){
        if(ax.enumName == axisEnumName)
            return ax.enumDecl;
    }
    return nullptr;
}

const GpuVariantStageInfo* SymbolTable::findGpuVariantStage(const GpuVariantTargetInfo& target, const MStringView stageOrSelector)const noexcept{
    for(const GpuVariantStageInfo& st : target.stages){
        if(st.stageName == stageOrSelector || st.selectorMethodName == stageOrSelector)
            return &st;
    }
    return nullptr;
}

const GpuVariantEnumOwner* SymbolTable::findGpuVariantOwnerForEnum(const EnumDecl* const enumDecl)const noexcept{
    if(!enumDecl)
        return nullptr;
    const auto it = m_gpuVariantEnumOwners.find(enumDecl);
    return (it != m_gpuVariantEnumOwners.end()) ? &it->second : nullptr;
}

MethodDecl* SymbolTable::findGpuKernelQualified(const MStringView qualifier, const MStringView name, b8* const outAmbiguous)const noexcept{
    return __hidden_adhd_symbol_table::FindNamespaceChainedEntry(
        m_freeFunctionHead,
        m_freeFunctionNext,
        m_freeFunctions,
        m_unit.cppNamespace,
        qualifier,
        name,
        outAmbiguous,
        [](const MethodDecl* const fn)noexcept{ return fn && fn->isGpuKernel; },
        [this](const MethodDecl* const fn)noexcept{ return fn->isImported ? fn->cppNamespace : m_unit.cppNamespace; },
        [](const MethodDecl* const fn)noexcept{ return !fn->isImported; },
        [](MethodDecl* const fn)noexcept -> MethodDecl*{ return fn; }
    );
}

const GpuTemplateInstantiation* SymbolTable::findGpuTemplateInstantiationQualified(const MStringView qualifier, const MStringView targetName, const Span<const TypeArg> args)const noexcept{
    const TypeComparator comparator(*this);
    for(const GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
        if(!inst || inst->targetName != targetName)
            continue;
        if(!qualifier.empty()){
            MStringView targetNs;
            if(inst->templateKernel)
                targetNs = inst->templateKernel->isImported ? inst->templateKernel->cppNamespace : m_unit.cppNamespace;
            else if(inst->templatePipeline)
                targetNs = inst->templatePipeline->isImported ? inst->templatePipeline->cppNamespace : m_unit.cppNamespace;
            else if(inst->concreteKernel)
                targetNs = inst->concreteKernel->isImported ? inst->concreteKernel->cppNamespace : m_unit.cppNamespace;
            else if(inst->concretePipeline)
                targetNs = inst->concretePipeline->isImported ? inst->concretePipeline->cppNamespace : m_unit.cppNamespace;
            else
                targetNs = inst->targetQualifier;
            if(!NamespaceMatchesSuffix(targetNs, qualifier) && (inst->targetQualifier.empty() || !NamespaceMatchesSuffix(inst->targetQualifier, qualifier)))
                continue;
        }
        if(comparator.areTemplateArgListsEqual(Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()), args))
            return inst;
    }
    return nullptr;
}

void SymbolTable::registerGpuSpecConstantsClass(
    const MStringView targetName,
    const MStringView cppStructSimpleName,
    const MStringView cppNamespace,
    const b8 isImported,
    const MStringView requiredHeader,
    const Span<const Stmt* const> specConsts,
    const Span<const TemplateParamDecl> templateParams
){
    if(targetName.empty() || specConsts.empty())
        return;
    const MStringView specClassAdhdName = JoinScopedCppName(m_arena, targetName, "SpecConstants");
    const MStringView effNs = isImported ? cppNamespace : m_unit.cppNamespace;
    const auto headIt = m_typeHead.find(specClassAdhdName);
    if(headIt != m_typeHead.end()){
        for(usize idx = headIt->second; idx != s_InvalidCallableIndex; idx = m_typeNext[idx]){
            const TypeSymbolEntry& prev = m_typeEntries[idx];
            const MStringView prevEffNs = prev.isImported ? prev.cppNamespace : m_unit.cppNamespace;
            if(prevEffNs == effNs)
                return;
        }
    }

    MString qualStruct(m_arena);
    if(!effNs.empty()){
        qualStruct.append("::");
        qualStruct.append(effNs.data(), effNs.size());
        qualStruct.append("::");
    }
    qualStruct.append(cppStructSimpleName.data(), cppStructSimpleName.size());
    const MStringView cppStructQualName = InternArenaString(m_arena, MStringView(qualStruct.data(), qualStruct.size()));

    ClassDecl* specCls = AllocateAstNode<ClassDecl>(m_arena);
    specCls->name = specClassAdhdName;
    specCls->cppNamespace = effNs;
    specCls->cppExportName = JoinScopedCppName(m_arena, cppStructQualName, "SpecConstants");
    specCls->cppOwnerTemplateExportName = cppStructQualName;
    specCls->cppNestedMemberName = "SpecConstants";
    specCls->requiredHeader = requiredHeader;
    specCls->isImported = isImported;
    specCls->isGpuSpecConstants = true;
    specCls->isExtern = true;
    specCls->isSelfDefaulted = true;
    specCls->emitsBraceFieldInit = true;
    specCls->isBinarySerializable = true;
    specCls->templateParams.reserve(templateParams.size());
    for(const TemplateParamDecl& tp : templateParams)
        specCls->templateParams.push_back(tp);
    specCls->fields.reserve(specConsts.size());
    specCls->orderedFields.reserve(specConsts.size());
    for(const Stmt* gc : specConsts){
        if(!gc)
            continue;
        FieldDecl* f = AllocateAstNode<FieldDecl>(m_arena);
        f->declaringClass = specCls;
        f->access = AccessSpecifier::Public;
        f->name = gc->name;
        f->type = gc->varType;
        f->defaultExpr = gc->expr;
        f->span = gc->span;
        f->originalIndex = specCls->fields.size();
        specCls->fields.push_back(f);
        specCls->orderedFields.push_back(f);
    }
    const usize newIdx = m_typeEntries.size();
    m_typeEntries.push_back(TypeSymbolEntry{ TypeSymbolKind::ClassDeclKind, specCls, effNs, isImported });
    m_typeNext.push_back(headIt != m_typeHead.end() ? headIt->second : s_InvalidCallableIndex);
    if(headIt != m_typeHead.end())
        headIt.value() = newIdx;
    else
        m_typeHead.emplace(specClassAdhdName, newIdx);
}

void SymbolTable::countInterfaceMethodsUpToTwo(const TypeRef& ifaceType, const MStringView methodName, const u32 depth, u32& inOutCount)const noexcept{
    if(depth > 16u || inOutCount >= 2u)
        return;
    const TypeRef* resolvedIface = unwrapTypeAlias(&ifaceType);
    if(!resolvedIface)
        return;
    const InterfaceDecl* iface = findInterface(resolvedIface->name);
    if(!iface)
        return;
    for(const MethodDecl* method : iface->methods){
        if(method && method->name == methodName){
            ++inOutCount;
            if(inOutCount >= 2u)
                return;
        }
    }
    for(const TypeRef* baseType : iface->baseInterfaces){
        if(!baseType)
            continue;
        const TypeRef* subBase = substituteTypeParams(baseType, iface->templateParams, resolvedIface);
        if(!subBase)
            continue;
        countInterfaceMethodsUpToTwo(*subBase, methodName, depth + 1u, inOutCount);
        if(inOutCount >= 2u)
            return;
    }
}

const SymbolTable::TypeSymbolEntry* SymbolTable::findTypeEntry(
    const MStringView qualifier,
    const MStringView name,
    const TypeSymbolKind::Enum* const requiredKind,
    b8* const outAmbiguous
)const noexcept{
    const auto resolveInChain = [&](const MStringView lookupQual, const MStringView lookupName)noexcept -> const TypeSymbolEntry*{
        return __hidden_adhd_symbol_table::FindNamespaceChainedEntry(
            m_typeHead,
            m_typeNext,
            m_typeEntries,
            m_unit.cppNamespace,
            lookupQual,
            lookupName,
            outAmbiguous,
            [requiredKind](const TypeSymbolEntry& e)noexcept{ return !requiredKind || e.kind == *requiredKind; },
            [this](const TypeSymbolEntry& e)noexcept{ return e.isImported ? e.cppNamespace : m_unit.cppNamespace; },
            [](const TypeSymbolEntry& e)noexcept{ return !e.isImported; },
            [](const TypeSymbolEntry& e)noexcept -> const TypeSymbolEntry*{ return &e; }
        );
    };

    if(const TypeSymbolEntry* direct = resolveInChain(qualifier, name))
        return direct;

    if(qualifier.empty()){
        usize splitPos = name.rfind(ContractSemantics::s_CppScopeSeparator);
        while(splitPos != MStringView::npos){
            const MStringView splitQual = (splitPos == 0u) ? ContractSemantics::s_CppScopeSeparator : name.substr(0u, splitPos);
            const MStringView splitLeaf = name.substr(splitPos + ContractSemantics::s_CppScopeSeparator.size());
            if(const TypeSymbolEntry* qualifiedHit = resolveInChain(splitQual, splitLeaf))
                return qualifiedHit;
            if(splitPos == 0u)
                break;
            splitPos = name.substr(0u, splitPos).rfind(ContractSemantics::s_CppScopeSeparator);
        }
    }
    return nullptr;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

