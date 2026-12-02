// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "codegen_common.h"

#include "../sema/declaration_dependency_analyzer.h"
#include "../sema/symbol_table.h"
#include "../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SplitNamespacePath(const MStringView namespacePath, MVector<MStringView>& outSegments){
    outSegments.clear();
    if(namespacePath.empty())
        return;

    constexpr MStringView s_Sep = ContractSemantics::s_CppScopeSeparator;
    usize segStart = 0u;
    while(segStart < namespacePath.size()){
        const usize sepPos = namespacePath.find(s_Sep, segStart);
        if(sepPos == MStringView::npos){
            const MStringView seg = namespacePath.substr(segStart);
            if(!seg.empty())
                outSegments.push_back(seg);
            break;
        }
        const MStringView seg = namespacePath.substr(segStart, sepPos - segStart);
        if(!seg.empty())
            outSegments.push_back(seg);
        segStart = sepPos + s_Sep.size();
    }
}

void PartitionUnitDeclarations(const TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena, PartitionedUnitDecls& out){
    const auto typeRefUsesAnyName = [&](const auto& self, const TypeRef& type, const HashMap<MStringView, u8, MetaArena, MStringViewHash>& names, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        if(names.find(type.name) != names.end())
            return true;
        if(type.isFuncType){
            if(type.funcReturnType && self(self, *type.funcReturnType, names, depth + 1u))
                return true;
            for(const FuncParamType& fp : type.funcParams){
                if(fp.type && self(self, *fp.type, names, depth + 1u))
                    return true;
            }
        }
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && self(self, *targ.type, names, depth + 1u))
                return true;
        }
        return false;
    };

    const auto typeRefUsesAnyClassByValue = [&](const auto& self, const TypeRef& type, const HashMap<MStringView, u8, MetaArena, MStringViewHash>& classNames, const u32 depth)noexcept -> b8{
        if(depth > 16u || type.isFuncType || symbols.resolveRefMode(&type) != ParamPassingMode::None)
            return false;
        if(classNames.find(type.name) != classNames.end())
            return true;
        if(const TypeRef* unwrapped = symbols.unwrapTypeAlias(&type)){
            if(unwrapped != &type && self(self, *unwrapped, classNames, depth + 1u))
                return true;
        }
        if(IsAssetHandleType(symbols.resolveBaseTypeName(type.name)))
            return false;
        if(const ClassDecl* cls = symbols.findClass(type.name); cls && !cls->templateParams.empty()){
            if(cls->concreteBase && classNames.find(cls->concreteBase->name) != classNames.end())
                return true;
            for(const FieldDecl* field : cls->fields){
                if(field && field->type && self(self, *field->type, classNames, depth + 1u))
                    return true;
            }
        }
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && self(self, *targ.type, classNames, depth + 1u))
                return true;
        }
        return false;
    };

    MVector<const TypeAliasDecl*> localAliases(arena);
    for(const TypeAliasDecl* aliasDecl : unit.typeAliases){
        if(aliasDecl && !aliasDecl->isImported && !aliasDecl->isExtern){
            out.localAliasNames.emplace(aliasDecl->name, 1u);
            localAliases.push_back(aliasDecl);
        }
    }

    MVector<const ClassDecl*> localClasses(arena);
    for(const ClassDecl* classDecl : unit.classes){
        if(classDecl && !classDecl->isImported && !classDecl->isExtern){
            out.localClassNames.emplace(classDecl->name, 1u);
            localClasses.push_back(classDecl);
        }
    }

    for(const Stmt* c : unit.globalConstants){
        if(!c || c->isImported || c->isExtern)
            continue;
        const TypeRef* effectiveType = (c->varType && !c->varType->isAuto) ? c->varType : c->inferredAutoType;
        if(!effectiveType)
            continue;
        if(!out.localClassNames.empty() && typeRefUsesAnyClassByValue(typeRefUsesAnyClassByValue, *effectiveType, out.localClassNames, 0u)){
            out.postClassConsts.push_back(c);
            continue;
        }
        if(!out.localAliasNames.empty() && typeRefUsesAnyName(typeRefUsesAnyName, *effectiveType, out.localAliasNames, 0u)){
            out.preClassConsts.push_back(c);
            continue;
        }
        out.preAliasConsts.push_back(c);
    }

    const DeclarationDependencyAnalyzer declarationDependencies(arena, symbols);
    if(!localAliases.empty())
        declarationDependencies.sortTypeAliasesTopologically(localAliases, out.sortedAliases);

    MVector<const InterfaceDecl*> localInterfaces(arena);
    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(ifaceDecl && !ifaceDecl->isImported && !ifaceDecl->isExtern)
            localInterfaces.push_back(ifaceDecl);
    }
    if(!localInterfaces.empty())
        declarationDependencies.sortInterfacesTopologically(localInterfaces, out.sortedInterfaces);

    if(!localClasses.empty())
        declarationDependencies.sortClassesTopologically(localClasses, out.sortedClasses);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

