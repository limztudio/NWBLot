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
void AppendEscapedLineDirectivePath(MString& out, AStringView path);
[[nodiscard]] MString DeriveGeneratedOutputName(MStringView virtualFilePath, MStringView suffix, MetaArena& arena);


class LineDirectiveTracker final{
public:
    void begin(const TranslationUnit* const unit, const MStringView generatedFilename = {})noexcept{
        m_unit = unit;
        m_generatedFilename = generatedFilename;
        m_lastFileIndex = Limit<u32>::s_Max;
        m_lastLine = 0u;
        m_inGeneratedCode = true;
        m_hasEmittedUserLine = false;
        m_countedOffset = 0u;
        m_physicalLine = 1u;
    }

    void emitLine(MString& out, SourceSpan span)const;
    void resetToGenerated(MString& out)const;
    [[nodiscard]] const TranslationUnit* unit()const noexcept{ return m_unit; }


private:
    void advancePhysicalLineCounter(const MString& out)const noexcept;


private:
    const TranslationUnit* m_unit = nullptr;
    MStringView m_generatedFilename{};
    mutable u32 m_lastFileIndex = Limit<u32>::s_Max;
    mutable u32 m_lastLine = 0u;
    mutable b8 m_inGeneratedCode = true;
    mutable b8 m_hasEmittedUserLine = false;
    mutable usize m_countedOffset = 0u;
    mutable u32 m_physicalLine = 1u;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

