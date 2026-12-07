// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "slang_stmt_emitter.h"
#include "../codegen_common.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct CompiledSlangMetadata;

class SlangDeclEmitter final{
public:
    SlangDeclEmitter(MetaArena& arena, const SymbolTable& symbols)noexcept
        : m_arena(arena)
        , m_symbols(symbols)
        , m_typeEmitter(symbols)
        , m_exprEmitter(arena, m_typeEmitter)
        , m_stmtEmitter(arena, m_typeEmitter, m_exprEmitter)
    {}


public:
    [[nodiscard]] MString emitSlang(const TranslationUnit& unit, MStringView namespacePath, CompiledSlangMetadata* outMetadata = nullptr)const;


private:
    void emitGlobalConstDecl(MString& out, const Stmt& decl, u32 indent)const;
    void emitShaderGlobalDecl(MString& out, const ShaderGlobalDecl& decl, b8 isAliasedBinding, u32 indent)const;
    void emitEnumDecl(MString& out, const EnumDecl& decl, u32 indent)const;
    void emitTypeAliasDecl(MString& out, const TypeAliasDecl& decl, u32 indent)const;
    void emitInterfaceDecl(MString& out, const InterfaceDecl& decl, u32 indent)const;
    void emitFieldDefaultInits(MString& out, const ClassDecl& decl, b8 onlyDefaulted, u32 indent)const;
    void emitClassDecl(MString& out, const ClassDecl& decl, u32 indent)const;
    void emitCoherentClassDecl(MString& out, const ClassDecl& decl, u32 indent)const;
    void emitMethodDecl(MString& out, const ClassDecl* ownerClass, const MethodDecl& method, b8 emitBody, u32 indent)const;
    void emitShaderEntrypoint(MString& out, const MethodDecl& method, MStringView namespacePath)const;
    void emitGpuKernel(MString& out, const MethodDecl& method, MStringView namespacePath)const;
    void emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline, u32 indent)const;
    void emitGpuPipelineEntrypoints(MString& out, const ClassDecl& pipeline, MStringView namespacePath)const;
    void emitMaterialInterfaceLoadHelper(MString& out, const ClassDecl& interfaceClass, MStringView activeNs, MStringView localNs, u32 indent)const;
    void recordCompiledEntrypoint(MStringView entryPoint, u32 capabilityMask)const;


private:
    MetaArena& m_arena;
    const SymbolTable& m_symbols;
    SlangTypeEmitter m_typeEmitter;
    SlangExprEmitter m_exprEmitter;
    SlangStmtEmitter m_stmtEmitter;
    mutable LineDirectiveTracker m_lineTracker;
    mutable b8 m_unitUsesBindlessHandles = false;
    mutable CompiledSlangMetadata* m_outMetadata = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

