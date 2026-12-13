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

namespace DispatchInterfaceStatefulMode{
    enum Enum : u8{
        Stateless = 0u,
        ReadOnlyRaw = 1u,
        ReadWriteRawConst = 2u,
        ReadWriteRawMut = 3u
    };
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
    void setInjectedNamespaces(const Span<const MString> injected)const noexcept{ m_injectedNamespaces = injected; }
    void setActiveEmitNamespace(const MStringView ns)const noexcept{ m_activeEmitNamespace = ns; }
    [[nodiscard]] MStringView activeEmitNamespace()const noexcept{ return m_activeEmitNamespace; }
    [[nodiscard]] b8 isInjectedNamespace(const MStringView ns)const noexcept{
        if(ns.empty())
            return false;
        for(const MString& inj : m_injectedNamespaces){
            if(MStringView(inj.data(), inj.size()) == ns)
                return true;
        }
        return false;
    }
    void setActiveTemplateContext(
        const Span<const TemplateParamDecl> params,
        const Span<const TypeArg> args
    )const noexcept{
        m_activeTemplateParams = params;
        m_activeTemplateArgs = args;
    }
    void clearActiveTemplateContext()const noexcept{
        m_activeTemplateParams = {};
        m_activeTemplateArgs = {};
    }
    [[nodiscard]] Span<const TemplateParamDecl> activeTemplateParams()const noexcept{ return m_activeTemplateParams; }
    [[nodiscard]] Span<const TypeArg> activeTemplateArgs()const noexcept{ return m_activeTemplateArgs; }
    [[nodiscard]] const TypeArg* findActiveTemplateArg(MStringView name)const noexcept;
    [[nodiscard]] static b8 HasExplicitDefaultCtor(const ClassDecl& decl)noexcept;
    [[nodiscard]] static b8 HasSynthesizedDefaultCtor(const ClassDecl& decl)noexcept;
    [[nodiscard]] static MStringView GpuHandleDefaultInitArgs(GpuHandleKind::Enum hk)noexcept;
    static void EmitGpuHandleDefaultInitializer(MString& out, GpuHandleKind::Enum hk);
    [[nodiscard]] static MString FormatDispatchInterfaceHelperName(const InterfaceDecl& iface, const MethodDecl& method, const SymbolTable& symbols, MetaArena& arena, DispatchInterfaceStatefulMode::Enum statefulMode = DispatchInterfaceStatefulMode::Stateless);
    [[nodiscard]] static DispatchInterfaceStatefulMode::Enum ResolveDispatchInterfaceStatefulMode(const Expr& expr, const SymbolTable& symbols)noexcept;

    void appendGpuHandleMangledSuffix(MString& out, const TypeRef& elemType)const;
    void emitGpuHandleType(MString& out, GpuHandleKind::Enum kind, ParamPassingMode::Enum mode, const TypeRef* elemType, MStringView qualifyNamespace = {}, b8 isGloballyCoherent = false)const;

    void emitCleanNumericLiteral(MString& out, MStringView text)const;
    void emitConstantToken(MString& out, MStringView text, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitConstantExpr(MString& out, const Expr& expr, MStringView qualifyNamespace = {}, b8 atGlobalScope = false, u8 parentPrecedence = 0u, b8 isRightChild = false)const;
    void emitType(MString& out, const TypeRef& type, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeForAccess(MString& out, const TypeRef& type, ParamPassingMode::Enum mode, b8 isGloballyCoherent, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeArg(MString& out, const TypeArg& arg, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeArgList(MString& out, Span<const TypeArg> args, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTemplateParams(MString& out, Span<const TemplateParamDecl> params, MStringView extraParams = {}, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTemplateWhereClauses(MString& out, Span<const TemplateParamDecl> params)const;
    void emitParamList(MString& out, Span<const ParamDecl> params, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitShaderFieldOrParamQualifiers(MString& out, u8 interpMask)const;
    void emitTypeDefaultValue(MString& out, const TypeRef& type)const;


private:
    const SymbolTable& m_symbols;
    mutable MStringView m_defaultNamespace;
    mutable Span<const MString> m_injectedNamespaces;
    mutable MStringView m_activeEmitNamespace;
    mutable Span<const TemplateParamDecl> m_activeTemplateParams;
    mutable Span<const TypeArg> m_activeTemplateArgs;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

