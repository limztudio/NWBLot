// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "source_emitter.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class HeaderEmitter final{
public:
    HeaderEmitter(
        MetaArena& arena,
        const SymbolTable& symbols,
        const Span<const NamespacePreambleConfig> namespacePreambles = {},
        const MStringView logicVirtualPath = {},
        const MStringView subsystemVirtualPath = {}
    )noexcept
        : m_arena(arena)
        , m_symbols(symbols)
        , m_namespacePreambles(namespacePreambles)
        , m_logicVirtualPath(logicVirtualPath)
        , m_subsystemVirtualPath(subsystemVirtualPath)
        , m_typeEmitter(symbols)
        , m_sourceEmitter(arena, symbols, logicVirtualPath, subsystemVirtualPath)
    {}


public:
    struct GpuPushConstantSimdStorage final{
        MStringView unalignedType;
        MStringView loadFn;
        MStringView storeFn;
    };

    [[nodiscard]] static b8 TryResolveGpuPushConstantSimdStorage(
        MStringView baseName,
        MString& ownedTypeBuf,
        GpuPushConstantSimdStorage& out
    );

    [[nodiscard]] static b8 EmitGpuScalarFieldTransferCpp(
        const SymbolTable& symbols,
        const TypeRef& typeRef,
        usize constOff,
        MStringView dynOffExpr,
        MStringView fieldExpr,
        MStringView indentStr,
        b8 isPack,
        u32 depth,
        MString& out,
        MetaArena& arena
    );

    [[nodiscard]] MString emitHeader(const TranslationUnit& unit, MStringView namespacePath)const;


private:
    void emitEnumDecl(MString& out, const EnumDecl& decl)const;
    void emitTypeAliasDecl(MString& out, const TypeAliasDecl& decl)const;
    void emitInterfaceDecl(MString& out, const InterfaceDecl& decl)const;
    void emitGlobalConstDecl(MString& out, GlobalInitializerAnalysis& initializers, const Stmt& decl)const;
    void emitClassDecl(MString& out, const ClassDecl& decl)const;
    void emitClassTemplateSpecialization(MString& out, const ClassTemplateInstantiation& inst, MStringView localNamespace)const;
    void emitClassMethodsCpp(MString& out, const ClassDecl& decl, Span<const FieldDecl* const> orderedFields, b8 forceInlineBody, b8 classNeedsArena)const;
    void emitClassFieldsCpp(MString& out, const ClassDecl& decl, Span<const FieldDecl* const> orderedFields)const;
    void emitMaterialHostHelpersCpp(MString& out, const ClassDecl& decl)const;
    void emitInterfaceStateHelpersCpp(MString& out, const ClassDecl& decl)const;
    void emitGpuKernelStruct(MString& out, const MethodDecl& kernel, MStringView shaderVirtualPath, const GpuTemplateInstantiation* gpuTemplateInst = nullptr)const;
    void emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline, MStringView shaderVirtualPath, const GpuTemplateInstantiation* gpuTemplateInst = nullptr, Span<const ClassTemplateInstantiation* const> classInstantiations = {})const;
    void emitTemplateSpecializationBindings(MString& out, Span<const TemplateParamDecl> params, Span<const TypeArg> args, MStringView trailingText)const;
    [[nodiscard]] static b8 ShouldDeferMethodBody(const MethodDecl& method)noexcept;


private:
    MetaArena& m_arena;
    const SymbolTable& m_symbols;
    Span<const NamespacePreambleConfig> m_namespacePreambles;
    MStringView m_logicVirtualPath;
    MStringView m_subsystemVirtualPath;
    CppTypeEmitter m_typeEmitter;
    SourceEmitter m_sourceEmitter;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

