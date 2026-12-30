// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_extern_resolver.h"
#include "slang_type_mapper.h"

#include "../ast/keyword_semantics.h"
#include "../cache_utils.h"
#include "../sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_slang_extern_resolver{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct LoadedHeaderEntry{
    MString key;
    SlangLoadedModule mod;


public:
    explicit LoadedHeaderEntry(MetaArena& arena)noexcept
        : key(arena)
        , mod(arena)
    {}
};

[[nodiscard]] MStringView LookupExportOrName(const MStringView exportName, const MStringView declName)noexcept{
    return !exportName.empty() ? exportName : declName;
}

[[nodiscard]] slang::DeclReflection* FindChildDeclByScopedName(
    slang::DeclReflection* root,
    const MStringView targetName
){
    if(!root || targetName.empty())
        return nullptr;

    const usize sepPos = targetName.find(ContractSemantics::s_CppScopeSeparator);
    const MStringView head = (sepPos == MStringView::npos) ? targetName : targetName.substr(0u, sepPos);
    const MStringView tail = (sepPos == MStringView::npos) ? MStringView{} : targetName.substr(sepPos + ContractSemantics::s_CppScopeSeparator.size());

    const u32 count = SlangApi::GetDeclarationChildCount(root);
    for(u32 i = 0u; i < count; ++i){
        slang::DeclReflection* child = SlangApi::GetDeclarationChild(root, i);
        if(!child)
            continue;
        const slang::DeclReflection::Kind kind = SlangApi::GetDeclarationKind(child);
        if(kind == slang::DeclReflection::Kind::Module){
            if(slang::DeclReflection* found = FindChildDeclByScopedName(child, targetName))
                return found;
            continue;
        }
        const char* childName = SlangApi::GetDeclarationName(child);
        if(!childName)
            continue;
        if(MStringView(childName) != head)
            continue;
        if(tail.empty())
            return child;
        if(kind == slang::DeclReflection::Kind::Namespace || kind == slang::DeclReflection::Kind::Struct)
            return FindChildDeclByScopedName(child, tail);
        if(kind == slang::DeclReflection::Kind::Generic){
            if(slang::GenericReflection* g = SlangApi::AsGenericDeclaration(child))
                return FindChildDeclByScopedName(SlangApi::GetGenericInnerDeclaration(g), tail);
        }
    }
    return nullptr;
}

[[nodiscard]] b8 DoesSingleSlangFunctionMatch(
    slang::FunctionReflection* fn,
    const MethodDecl& decl,
    const SymbolTable& symbols
){
    if(!fn)
        return false;
    const u32 slangParamCount = SlangApi::GetFunctionParameterCount(fn);
    if(decl.params.size() > slangParamCount)
        return false;

    u32 requiredCount = 0u;
    for(u32 i = 0u; i < slangParamCount; ++i){
        if(!SlangApi::VariableHasDefaultValue(SlangApi::GetFunctionParameter(fn, i)))
            ++requiredCount;
    }
    if(decl.params.size() < requiredCount)
        return false;

    for(usize i = 0u; i < decl.params.size(); ++i){
        const ParamDecl& p = decl.params[i];
        slang::VariableReflection* sv = SlangApi::GetFunctionParameter(fn, static_cast<u32>(i));
        const ParamPassingMode::Enum expectedMode = SlangApi::VariableHasModifier(sv, slang::Modifier::Out)
            ? ParamPassingMode::Out
            : (SlangApi::VariableHasModifier(sv, slang::Modifier::InOut) ? ParamPassingMode::Mut : ParamPassingMode::Const);
        if(p.mode != expectedMode)
            return false;
        if(p.type && !AreAdhdAndSlangTypesCompatible(*p.type, symbols, SlangApi::GetVariableType(sv)))
            return false;
    }
    if(decl.returnType && !AreAdhdAndSlangTypesCompatible(*decl.returnType, symbols, SlangApi::GetFunctionReturnType(fn)))
        return false;
    return true;
}

[[nodiscard]] b8 ValidateFunctionMatch(
    const MethodDecl& decl,
    const SymbolTable& symbols,
    const b8 isStructMethod,
    slang::DeclReflection* targetDecl,
    MetaArena& arena,
    MString& outReason
){
    slang::DeclReflection* resolvedDecl = targetDecl;
    if(SlangApi::GetDeclarationKind(resolvedDecl) == slang::DeclReflection::Kind::Generic){
        if(slang::GenericReflection* g = SlangApi::AsGenericDeclaration(resolvedDecl))
            resolvedDecl = SlangApi::GetGenericInnerDeclaration(g);
    }
    slang::FunctionReflection* fn = SlangApi::AsFunctionDeclaration(resolvedDecl);
    if(!fn){
        outReason.assign("Slang declaration '");
        outReason.append(decl.name.data(), decl.name.size());
        outReason.append("' is not a function");
        return false;
    }

    if(isStructMethod){
        const b8 slangStatic = SlangApi::FunctionHasModifier(fn, slang::Modifier::Static);
        if(decl.isStatic != slangStatic){
            outReason.assign("Slang method '");
            outReason.append(decl.name.data(), decl.name.size());
            outReason.append("' static modifier mismatch");
            return false;
        }
        if(!decl.isStatic && !decl.isConstructor){
            const b8 slangMutating = SlangApi::FunctionHasModifier(fn, slang::Modifier::Mutating);
            if(decl.isConst == slangMutating){
                outReason.assign("Slang method '");
                outReason.append(decl.name.data(), decl.name.size());
                outReason.append("' const/mutating qualifier mismatch");
                return false;
            }
        }
    }

    if(SlangApi::IsFunctionOverloaded(fn)){
        const u32 ovCount = SlangApi::GetFunctionOverloadCount(fn);
        for(u32 oi = 0u; oi < ovCount; ++oi){
            if(DoesSingleSlangFunctionMatch(SlangApi::GetFunctionOverload(fn, oi), decl, symbols))
                return true;
        }
    }
    else if(DoesSingleSlangFunctionMatch(fn, decl, symbols)){
        return true;
    }

    outReason = MString("no matching Slang overload for '", arena);
    outReason.append(decl.name.data(), decl.name.size());
    outReason.append("' (check parameter count, passing modes 'const'/'mut'/'out', or parameter types)");
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SlangExternResolver::ResolveTranslationUnit(
    const SlangExternResolveOptions& options,
    MetaArena& arena,
    TranslationUnit& unit,
    MVector<ParseError>& outErrors
){
    MVector<MStringView> headersToLoad(arena);
    auto recordHeader = [&](const MStringView rawHdr){
        const MStringView stripped = StripHeaderDelimiters(rawHdr);
        if(stripped.empty())
            return;
        if(!ContainsStringView(Span<const MStringView>(headersToLoad.data(), headersToLoad.size()), stripped))
            headersToLoad.push_back(stripped);
    };

    for(const EnumDecl* e : unit.enums){
        if(e && e->isSlangExtern && !e->slangRequiredHeader.empty())
            recordHeader(e->slangRequiredHeader);
    }
    for(const Stmt* c : unit.globalConstants){
        if(c && c->isSlangExtern && !c->slangRequiredHeader.empty())
            recordHeader(c->slangRequiredHeader);
    }
    for(const InterfaceDecl* i : unit.interfaces){
        if(i && i->isSlangExtern && !i->slangRequiredHeader.empty())
            recordHeader(i->slangRequiredHeader);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isSlangExtern)
            continue;
        if(!cls->slangRequiredHeader.empty())
            recordHeader(cls->slangRequiredHeader);
        for(const MethodDecl* m : cls->methods){
            if(m && !m->slangRequiredHeader.empty())
                recordHeader(m->slangRequiredHeader);
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isSlangExtern && !fn->isResolvedExtern && !fn->slangRequiredHeader.empty())
            recordHeader(fn->slangRequiredHeader);
    }

    if(headersToLoad.empty())
        return true;

    MVector<__hidden_slang_extern_resolver::LoadedHeaderEntry> loadedHeaders(arena);
    MStringMap<u8> seenResolvedFiles(arena);
    for(const MString& existing : unit.resolvedIncludedFiles)
        seenResolvedFiles.emplace(existing, 1u);
    MStringMap<u8> seenSlangFiles(arena);
    for(const MString& existing : unit.resolvedSlangFiles)
        seenSlangFiles.emplace(existing, 1u);

    for(const MStringView hdr : headersToLoad){
        __hidden_slang_extern_resolver::LoadedHeaderEntry entry(arena);
        entry.key.assign(hdr.data(), hdr.size());
        MString errMsg(arena);
        if(!SlangRuntime::LoadModuleFromFile(hdr, options.searchDirectories, options.defines, arena, entry.mod, errMsg)){
            outErrors.push_back(ParseError{ 1u, 1u, Move(errMsg) });
            return false;
        }
        for(const MString& dep : entry.mod.dependencies){
            CacheDetail::AddExistingUnique(unit.resolvedIncludedFiles, seenResolvedFiles, dep);
            CacheDetail::AddExistingUnique(unit.resolvedSlangFiles, seenSlangFiles, dep);
        }
        loadedHeaders.push_back(Move(entry));
    }

    SymbolTable tmpSymbols(arena, unit);
    auto findLoadedModule = [&](const MStringView rawHdr) -> slang::DeclReflection*{
        const MStringView key = StripHeaderDelimiters(rawHdr);
        for(const __hidden_slang_extern_resolver::LoadedHeaderEntry& e : loadedHeaders){
            if(MStringView(e.key.data(), e.key.size()) == key && e.mod.module)
                return e.mod.module->getModuleReflection();
        }
        return nullptr;
    };

    b8 ok = true;
    auto reportErr = [&](const SourceSpan& span, const MStringView msg){
        outErrors.push_back(ParseError{ span.line, span.column, MString(msg.data(), msg.size(), arena) });
        ok = false;
    };

    for(const EnumDecl* e : unit.enums){
        if(!e || !e->isSlangExtern || e->slangRequiredHeader.empty())
            continue;
        slang::DeclReflection* root = findLoadedModule(e->slangRequiredHeader);
        const MStringView target = __hidden_slang_extern_resolver::LookupExportOrName(e->slangExportName, e->name);
        slang::DeclReflection* found = __hidden_slang_extern_resolver::FindChildDeclByScopedName(root, target);
        if(!found || SlangApi::GetDeclarationKind(found) != slang::DeclReflection::Kind::Enum){
            MString msg("Slang extern enum '", arena);
            msg.append(target.data(), target.size());
            msg.append("' was not found in '");
            msg.append(e->slangRequiredHeader.data(), e->slangRequiredHeader.size());
            msg.push_back('\'');
            reportErr(e->span, MStringView(msg.data(), msg.size()));
        }
    }

    for(const Stmt* c : unit.globalConstants){
        if(!c || !c->isSlangExtern || c->slangRequiredHeader.empty())
            continue;
        slang::DeclReflection* root = findLoadedModule(c->slangRequiredHeader);
        const MStringView target = __hidden_slang_extern_resolver::LookupExportOrName(c->slangExportName, c->name);
        slang::DeclReflection* found = __hidden_slang_extern_resolver::FindChildDeclByScopedName(root, target);
        if(!found || SlangApi::GetDeclarationKind(found) != slang::DeclReflection::Kind::Variable){
            MString msg("Slang extern constant '", arena);
            msg.append(target.data(), target.size());
            msg.append("' was not found in '");
            msg.append(c->slangRequiredHeader.data(), c->slangRequiredHeader.size());
            msg.push_back('\'');
            reportErr(c->span, MStringView(msg.data(), msg.size()));
            continue;
        }
        if(c->varType){
            if(slang::VariableReflection* v = SlangApi::AsVariableDeclaration(found)){
                if(!AreAdhdAndSlangTypesCompatible(*c->varType, tmpSymbols, SlangApi::GetVariableType(v))){
                    MString msg("Slang extern constant '", arena);
                    msg.append(c->name.data(), c->name.size());
                    msg.append("' has incompatible type in Slang header");
                    reportErr(c->span, MStringView(msg.data(), msg.size()));
                }
            }
        }
    }

    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isSlangExtern || cls->slangRequiredHeader.empty())
            continue;
        slang::DeclReflection* root = findLoadedModule(cls->slangRequiredHeader);
        const MStringView target = __hidden_slang_extern_resolver::LookupExportOrName(cls->slangExportName, cls->name);
        slang::DeclReflection* found = __hidden_slang_extern_resolver::FindChildDeclByScopedName(root, target);
        slang::DeclReflection* structDecl = found;
        if(structDecl && SlangApi::GetDeclarationKind(structDecl) == slang::DeclReflection::Kind::Generic){
            if(slang::GenericReflection* g = SlangApi::AsGenericDeclaration(structDecl))
                structDecl = SlangApi::GetGenericInnerDeclaration(g);
        }
        if(!structDecl || SlangApi::GetDeclarationKind(structDecl) != slang::DeclReflection::Kind::Struct){
            MString msg("Slang extern class '", arena);
            msg.append(target.data(), target.size());
            msg.append("' was not found as a struct in '");
            msg.append(cls->slangRequiredHeader.data(), cls->slangRequiredHeader.size());
            msg.push_back('\'');
            reportErr(cls->span, MStringView(msg.data(), msg.size()));
            continue;
        }

        if(slang::TypeReflection* structType = SlangApi::GetDeclarationType(structDecl)){
            const u32 fieldCount = SlangApi::GetTypeFieldCount(structType);
            for(const FieldDecl* f : cls->fields){
                if(!f || f->isStatic)
                    continue;
                slang::VariableReflection* matchedField = nullptr;
                for(u32 fi = 0u; fi < fieldCount; ++fi){
                    slang::VariableReflection* cand = SlangApi::GetTypeField(structType, fi);
                    const char* candName = SlangApi::GetVariableName(cand);
                    if(candName && MStringView(candName) == f->name){
                        matchedField = cand;
                        break;
                    }
                }
                if(!matchedField){
                    MString msg("Slang extern field '", arena);
                    msg.append(f->name.data(), f->name.size());
                    msg.append("' was not found on Slang struct '");
                    msg.append(target.data(), target.size());
                    msg.push_back('\'');
                    reportErr(f->span, MStringView(msg.data(), msg.size()));
                }
                else if(f->type && !AreAdhdAndSlangTypesCompatible(*f->type, tmpSymbols, SlangApi::GetVariableType(matchedField))){
                    MString msg("Slang extern field '", arena);
                    msg.append(f->name.data(), f->name.size());
                    msg.append("' has incompatible type in Slang struct '");
                    msg.append(target.data(), target.size());
                    msg.push_back('\'');
                    reportErr(f->span, MStringView(msg.data(), msg.size()));
                }
            }
        }

        for(MethodDecl* m : cls->methods){
            if(!m || m->isResolvedExtern || m->isConstructor)
                continue;
            const MStringView mTarget = __hidden_slang_extern_resolver::LookupExportOrName(
                StripScopePrefix(m->slangExportName),
                m->name
            );
            slang::DeclReflection* mDecl = __hidden_slang_extern_resolver::FindChildDeclByScopedName(structDecl, mTarget);
            if(!mDecl){
                MString msg("Slang extern method '", arena);
                msg.append(mTarget.data(), mTarget.size());
                msg.append("' was not found on Slang struct '");
                msg.append(target.data(), target.size());
                msg.push_back('\'');
                reportErr(m->span, MStringView(msg.data(), msg.size()));
                continue;
            }
            MString reason(arena);
            if(!__hidden_slang_extern_resolver::ValidateFunctionMatch(*m, tmpSymbols, true, mDecl, arena, reason))
                reportErr(m->span, MStringView(reason.data(), reason.size()));
            else
                m->isResolvedExtern = true;
        }
    }

    for(MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isSlangExtern || fn->isResolvedExtern || fn->slangRequiredHeader.empty())
            continue;
        slang::DeclReflection* root = findLoadedModule(fn->slangRequiredHeader);
        const MStringView target = __hidden_slang_extern_resolver::LookupExportOrName(fn->slangExportName, fn->name);
        slang::DeclReflection* found = __hidden_slang_extern_resolver::FindChildDeclByScopedName(root, target);
        if(!found){
            MString msg("Slang extern function '", arena);
            msg.append(target.data(), target.size());
            msg.append("' was not found in '");
            msg.append(fn->slangRequiredHeader.data(), fn->slangRequiredHeader.size());
            msg.push_back('\'');
            reportErr(fn->span, MStringView(msg.data(), msg.size()));
            continue;
        }
        MString reason(arena);
        if(!__hidden_slang_extern_resolver::ValidateFunctionMatch(*fn, tmpSymbols, false, found, arena, reason))
            reportErr(fn->span, MStringView(reason.data(), reason.size()));
        else
            fn->isResolvedExtern = true;
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

