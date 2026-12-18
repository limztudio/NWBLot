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
    SlangDeclEmitter(MetaArena& arena, const SymbolTable& symbols, const b8 strictHalfRounding = true, const b8 strictRawBufferBounds = true)noexcept
        : m_arena(arena)
        , m_symbols(symbols)
        , m_typeEmitter(symbols, m_helpers)
        , m_exprEmitter(arena, m_typeEmitter, m_helpers, strictHalfRounding)
        , m_stmtEmitter(arena, m_typeEmitter, m_exprEmitter)
        , m_strictHalfRounding(strictHalfRounding)
        , m_strictRawBufferBounds(strictRawBufferBounds)
    {}


public:
    [[nodiscard]] MString emitSlang(const TranslationUnit& unit, MStringView namespacePath, CompiledSlangMetadata* outMetadata = nullptr)const;


private:
    void emitGlobalConstDecl(MString& out, GlobalInitializerAnalysis& initializers, const Stmt& decl, u32 indent)const;
    void emitShaderGlobalDecl(MString& out, const ShaderGlobalDecl& decl, u32 indent)const;
    void emitEnumDecl(MString& out, const EnumDecl& decl, u32 indent)const;
    void emitTypeAliasDecl(MString& out, const TypeAliasDecl& decl, u32 indent)const;
    void emitInterfaceDecl(MString& out, const InterfaceDecl& decl, u32 indent)const;
    void emitDefaultArrayFactories(MString& out, const ClassDecl& decl, u8 mask, u32 indent)const;
    void emitFieldDefaultInits(MString& out, const ClassDecl& decl, b8 onlyDefaulted, u32 indent, MStringView receiver = "this")const;
    void emitClassOperatorWrappers(MString& out, const ClassDecl& decl, MStringView emittedStructName, u32 indent)const;
    void emitClassDecl(MString& out, const ClassDecl& decl, u32 indent, b8 isCoherentVariant = false)const;
    void emitCallableBodyOrDecl(MString& out, const ClassDecl* ownerClass, const MethodDecl& method, b8 emitBody, b8 trailingBlankLine, u32 indent)const;
    void emitMethodDecl(MString& out, const ClassDecl* ownerClass, const MethodDecl& method, b8 emitBody, u32 indent)const;
    void emitShaderStageHeader(MString& out, const MethodDecl& method, MStringView stageName, MStringView patchConstOverride, MStringView namespacePath)const;
    void emitGpuKernel(MString& out, const MethodDecl& method, MStringView namespacePath)const;
    void emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline, u32 indent)const;
    void emitGpuPipelineEntrypoints(MString& out, const ClassDecl& pipeline, MStringView namespacePath)const;
    void emitMaterialInterfaceLoadHelper(MString& out, const ClassDecl& interfaceClass, MStringView activeNs, MStringView localNs, u32 indent)const;
    void emitDispatchInterfaceHelpers(MString& out, const TranslationUnit& unit, MStringView namespacePath)const;
    void buildCallableRegistry(const TranslationUnit& unit, MStringView namespacePath, SlangCallableRegistry& outRegistry)const;
    void buildUniformityInfo(const TranslationUnit& unit, const SlangCallableRegistry& callableRegistry, SlangUniformityInfo& outInfo)const;
    void emitGlobalFuncSigInterfaces(MString& out, const SlangCallableRegistry& registry, MStringView rootNamespacePath)const;
    void emitCallableDeclsForNamespace(MString& out, const SlangCallableRegistry& registry, MStringView targetNs, u32 indent)const;
    void recordCompiledEntrypoint(MStringView entryPoint, u32 capabilityMask)const;


private:
    MetaArena& m_arena;
    const SymbolTable& m_symbols;
    mutable SlangHelperNeeds m_helpers;
    SlangTypeEmitter m_typeEmitter;
    SlangExprEmitter m_exprEmitter;
    SlangStmtEmitter m_stmtEmitter;
    mutable LineDirectiveTracker m_lineTracker;
    mutable b8 m_unitUsesBindlessHandles = false;
    mutable CompiledSlangMetadata* m_outMetadata = nullptr;
    b8 m_strictHalfRounding = true;
    b8 m_strictRawBufferBounds = true;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

