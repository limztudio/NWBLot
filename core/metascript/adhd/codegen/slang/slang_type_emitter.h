// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../../sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangHelperNeeds{
    struct MixedVecEmitDesc{
        u8 bit;
        MStringView guard;
        MStringView structName;
        MStringView xyzScalar;
        MStringView wScalar;
        MStringView vec4Type;
        MStringView zeroLit;
    };

    struct HalfUpdate{
        TokenType::Enum token;
        MStringView name;
        char op;
    };

    static constexpr Array<MixedVecEmitDesc, 4> s_MixedDescs = {{
        { 1u, "__ADHD_F32X3_I32_DEFINED", "__AdhdF32x3I32", "float", "int", "float4", "0.0f" },
        { 2u, "__ADHD_F32X3_U32_DEFINED", "__AdhdF32x3U32", "float", "uint", "float4", "0.0f" },
        { 4u, "__ADHD_F64X3_I64_DEFINED", "__AdhdF64x3I64", "double", "int64_t", "double4", "0.0" },
        { 8u, "__ADHD_F64X3_U64_DEFINED", "__AdhdF64x3U64", "double", "uint64_t", "double4", "0.0" },
    }};

    static constexpr Array<HalfUpdate, 4> s_HalfUpdates = {{
        { TokenType::PlusEqual,  "__adhd_half_add", '+' },
        { TokenType::MinusEqual, "__adhd_half_sub", '-' },
        { TokenType::StarEqual,  "__adhd_half_mul", '*' },
        { TokenType::SlashEqual, "__adhd_half_div", '/' },
    }};

    b8 needFloatInverse = false;
    b8 needDoubleInverse = false;
    b8 needFloat3x3Inverse = false;
    b8 needDouble3x3Inverse = false;
    b8 needLengthSq = false;
    b8 needNormalize = false;
    b8 needVectorRefract = false;
    b8 needPackedHalfBits = false;
    b8 needRemainder = false;
    b8 needIntegerMath = false;
    b8 needDivideUp = false;
    b8 needAlignUp = false;
    b8 needLowestSetBit = false;
    b8 needCountTrailingZeros = false;
    b8 needCountSetBits = false;
    b8 needMatSplat = false;
    b8 needMatPromote4x4 = false;
    b8 needArrayFill = false;
    b8 needHalfRounding = false;
    b8 needHalfUpdate = false;
    b8 needArraySize = false;
    u8 mixedVecMask = 0u;

    void useBuiltinType(const MStringView name)noexcept{
        for(const auto& desc : s_MixedDescs){
            if(desc.structName == name)
                mixedVecMask |= desc.bit;
        }
    }
};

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
    [[nodiscard]] static b8 TryClassifyPrintfValue(const Expr& expr, const SymbolTable& symbols, SlangPrintfValueInfo& outInfo)noexcept;
    [[nodiscard]] static b8 FormatPrintfMessage(MStringView rawText, Span<const SlangPrintfValueInfo> valueInfos, MString* outFmt, usize& outPlaceholderCount);

    [[nodiscard]] static b8 HasExplicitDefaultCtor(const ClassDecl& decl)noexcept;
    [[nodiscard]] static b8 HasSynthesizedDefaultCtor(const ClassDecl& decl, const SymbolTable& symbols)noexcept;
    [[nodiscard]] static b8 HasZeroFieldDefaults(const ClassDecl& decl, const SymbolTable& symbols)noexcept;
    [[nodiscard]] static b8 NeedsDefaultFactory(const ClassDecl& decl, const SymbolTable& symbols)noexcept;
    [[nodiscard]] static b8 NeedsArrayFactory(const ClassDecl& decl, const SymbolTable& symbols)noexcept;
    [[nodiscard]] static MStringView GpuHandleDefaultInitArgs(GpuHandleKind::Enum hk)noexcept;
    static void EmitGpuHandleDefaultInitializer(MString& out, GpuHandleKind::Enum hk);
    [[nodiscard]] static MString FormatDispatchInterfaceHelperName(MetaArena& arena, const InterfaceDecl& iface, const MethodDecl& method, const SymbolTable& symbols, DispatchInterfaceStatefulMode::Enum statefulMode = DispatchInterfaceStatefulMode::Stateless);
    [[nodiscard]] static DispatchInterfaceStatefulMode::Enum ResolveDispatchInterfaceStatefulMode(const Expr& expr, const SymbolTable& symbols)noexcept;

    [[nodiscard]] static b8 HasGenericFieldDefaults(const ClassDecl& decl)noexcept;


public:
    SlangTypeEmitter(const SymbolTable& symbols, SlangHelperNeeds& helpers)noexcept
        : m_symbols(symbols)
        , m_helpers(helpers)
    {}


public:
    [[nodiscard]] const SymbolTable& symbols()const noexcept{ return m_symbols; }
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

    void appendGpuHandleMangledSuffix(MString& out, const TypeRef& elemType)const;
    void emitGpuHandleType(MString& out, GpuHandleKind::Enum kind, ParamPassingMode::Enum mode, const TypeRef* elemType, MStringView qualifyNamespace = {}, b8 isGloballyCoherent = false)const;

    void emitNumericLiteral(MString& out, const Expr& expr)const;
    void emitConstantToken(MString& out, MStringView text, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitConstantExpr(MString& out, const Expr& expr, MStringView qualifyNamespace = {}, b8 atGlobalScope = false, u8 parentPrecedence = 0u, b8 isRightChild = false)const;
    void emitType(MString& out, const TypeRef& type, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeForAccess(MString& out, const TypeRef& type, ParamPassingMode::Enum mode, b8 isGloballyCoherent, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeArg(MString& out, const TypeArg& arg, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTypeArgList(MString& out, Span<const TypeArg> args, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTemplateParams(MString& out, Span<const TemplateParamDecl> params, MStringView extraParams = {}, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitTemplateWhereClauses(MString& out, Span<const TemplateParamDecl> params)const;
    void appendParams(MString& out, b8& needComma, Span<const ParamDecl> params, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitParamList(MString& out, Span<const ParamDecl> params, MStringView qualifyNamespace = {}, b8 atGlobalScope = false)const;
    void emitShaderFieldOrParamQualifiers(MString& out, u8 interpMask)const;
    void appendGenericFieldDefaults(MString& out, b8& needComma, const TypeRef& type)const;
    void emitTypeDefaultValue(MString& out, const TypeRef& type)const;


private:
    const SymbolTable& m_symbols;
    SlangHelperNeeds& m_helpers;
    mutable MStringView m_defaultNamespace;
    mutable Span<const MString> m_injectedNamespaces;
    mutable MStringView m_activeEmitNamespace;
    mutable Span<const TemplateParamDecl> m_activeTemplateParams;
    mutable Span<const TypeArg> m_activeTemplateArgs;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

