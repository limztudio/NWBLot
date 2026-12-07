// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../../sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangPrintfValueInfo{
    u8 lanes = 1u;
    MStringView specifier;
    MStringView castPrefix;
    MStringView castSuffix;
    MStringView slangVectorType;
};

class SlangTypeEmitter final{
public:
    explicit SlangTypeEmitter(const SymbolTable& symbols)noexcept
        : m_symbols(symbols)
    {}


public:
    [[nodiscard]] const SymbolTable& symbols()const noexcept{ return m_symbols; }
    [[nodiscard]] static b8 TryClassifyPrintfValue(const Expr& expr, const SymbolTable& symbols, SlangPrintfValueInfo& outInfo)noexcept;
    [[nodiscard]] static b8 FormatPrintfMessage(MStringView rawText, Span<const SlangPrintfValueInfo> valueInfos, MString* outFmt, usize& outPlaceholderCount);
    void setDefaultNamespace(const MStringView ns)const noexcept{ m_defaultNamespace = ns; }
    [[nodiscard]] static b8 HasExplicitDefaultCtor(const ClassDecl& decl)noexcept;
    [[nodiscard]] static b8 HasSynthesizedDefaultCtor(const ClassDecl& decl)noexcept;

    void appendGpuHandleMangledSuffix(MString& out, const TypeRef& elemType)const;
    void emitGpuHandleType(MString& out, GpuHandleKind::Enum kind, ParamPassingMode::Enum mode, const TypeRef* elemType, MStringView qualifyNamespace = {}, b8 isGloballyCoherent = false)const;

    void emitCleanNumericLiteral(MString& out, MStringView text)const;
    void emitConstantToken(MString& out, MStringView text, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitConstantExpr(MString& out, const Expr& expr, MStringView qualifyNamespace = {}, b8 atGlobalScope = false, u8 parentPrecedence = 0u, b8 isRightChild = false)const;
    void emitType(MString& out, const TypeRef& type, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeForAccess(MString& out, const TypeRef& type, ParamPassingMode::Enum mode, b8 isGloballyCoherent, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeArg(MString& out, const TypeArg& arg, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeArgList(MString& out, Span<const TypeArg> args, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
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

