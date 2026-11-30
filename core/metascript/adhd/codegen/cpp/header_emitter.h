// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "source_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class HeaderEmitter final{
public:
    HeaderEmitter(MetaArena& arena, const SymbolTable& symbols)noexcept
        : m_arena(arena)
        , m_symbols(symbols)
        , m_typeEmitter(symbols)
        , m_sourceEmitter(arena, symbols)
    {}


public:
    [[nodiscard]] MString emitHeader(const TranslationUnit& unit, MStringView namespacePath)const;


private:
    void emitEnumDecl(MString& out, const EnumDecl& decl)const;
    void emitTypeAliasDecl(MString& out, const TypeAliasDecl& decl)const;
    void emitInterfaceDecl(MString& out, const InterfaceDecl& decl)const;
    void emitGlobalConstDecl(MString& out, const Stmt& decl)const;
    void emitClassDecl(MString& out, const ClassDecl& decl)const;
    void emitClassTemplateSpecialization(MString& out, const ClassTemplateInstantiation& inst, MStringView localNamespace)const;
    void emitClassMethodsCpp(MString& out, const ClassDecl& decl, Span<const FieldDecl* const> orderedFields, b8 forceInlineBody, b8 classNeedsArena)const;
    void emitClassCppTypeAliases(MString& out, const ClassDecl& decl)const;
    void emitClassFieldsCpp(MString& out, const ClassDecl& decl, Span<const FieldDecl* const> orderedFields)const;
    void emitGpuKernelStruct(MString& out, const MethodDecl& kernel)const;
    void emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline)const;


private:
    MetaArena& m_arena;
    const SymbolTable& m_symbols;
    CppTypeEmitter m_typeEmitter;
    SourceEmitter m_sourceEmitter;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

