// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../../sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class SlangTypeEmitter final{
public:
    explicit SlangTypeEmitter(const SymbolTable& symbols)noexcept
        : m_symbols(symbols)
    {}


public:
    [[nodiscard]] const SymbolTable& symbols()const noexcept{ return m_symbols; }
    void setDefaultNamespace(const MStringView ns)const noexcept{ m_defaultNamespace = ns; }
    [[nodiscard]] static b8 HasExplicitDefaultCtor(const ClassDecl& decl)noexcept;
    [[nodiscard]] static b8 HasSynthesizedDefaultCtor(const ClassDecl& decl)noexcept;

    void appendGpuHandleMangledSuffix(MString& out, const TypeRef& elemType)const;
    void emitGpuHandleType(MString& out, GpuHandleKind::Enum kind, ParamPassingMode::Enum mode, const TypeRef* elemType, MStringView qualifyNamespace = {}, b8 isGloballyCoherent = false)const;

    void emitCleanNumericLiteral(MString& out, MStringView text)const;
    void emitConstantText(MString& out, MStringView text, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitType(MString& out, const TypeRef& type, MStringView qualifyNamespace = {})const;
    void emitTypeArg(MString& out, const TypeArg& arg, MStringView qualifyNamespace = {})const;
    void emitTypeArgList(MString& out, Span<const TypeArg> args, MStringView qualifyNamespace = {})const;
    void emitTemplateParams(MString& out, Span<const TemplateParamDecl> params)const;
    void emitTemplateWhereClauses(MString& out, Span<const TemplateParamDecl> params)const;
    void emitParamList(MString& out, Span<const ParamDecl> params, MStringView qualifyNamespace = {})const;
    void emitShaderFieldOrParamQualifiers(MString& out, u8 interpMask, b8 isRowMajor)const;
    void emitTypeDefaultValue(MString& out, const TypeRef& type)const;


private:
    const SymbolTable& m_symbols;
    mutable MStringView m_defaultNamespace;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

