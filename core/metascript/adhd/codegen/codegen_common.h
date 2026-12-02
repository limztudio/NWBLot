// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../ast/ast_decl.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SymbolTable;


inline constexpr MStringView s_AdhdGeneratedFileBanner = "// Compiled by ADHD Compiler " NWB_ADHD_COMPILER_VERSION "\r\n";
inline constexpr usize s_AdhdEmitReserveBytes = 4096u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct PartitionedUnitDecls{
    HashMap<MStringView, u8, MetaArena, MStringViewHash> localAliasNames;
    HashMap<MStringView, u8, MetaArena, MStringViewHash> localClassNames;
    MVector<const TypeAliasDecl*> sortedAliases;
    MVector<const InterfaceDecl*> sortedInterfaces;
    MVector<const ClassDecl*> sortedClasses;
    MVector<const Stmt*> preAliasConsts;
    MVector<const Stmt*> preClassConsts;
    MVector<const Stmt*> postClassConsts;


public:
    explicit PartitionedUnitDecls(MetaArena& arena)noexcept
        : localAliasNames(arena)
        , localClassNames(arena)
        , sortedAliases(arena)
        , sortedInterfaces(arena)
        , sortedClasses(arena)
        , preAliasConsts(arena)
        , preClassConsts(arena)
        , postClassConsts(arena)
    {}
};

inline void EmitCodegenIndent(MString& out, const u32 indent){
    for(u32 i = 0u; i < indent; ++i)
        out.append("    ");
}

inline void AppendCapitalizedStageName(MString& out, const MStringView stageName){
    if(stageName.empty())
        return;
    MChar first = stageName[0];
    if(first >= 'a' && first <= 'z')
        first = static_cast<MChar>(first - 'a' + 'A');
    out.push_back(first);
    if(stageName.size() > 1u)
        out.append(stageName.data() + 1u, stageName.size() - 1u);
}

void SplitNamespacePath(MStringView namespacePath, MVector<MStringView>& outSegments);
void PartitionUnitDeclarations(const TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena, PartitionedUnitDecls& out);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

