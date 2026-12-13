// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "../codegen_common.h"
#include "../../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CppTypeEmitter final{
public:
    [[nodiscard]] static MStringView MapBuiltinCppType(MStringView typeName)noexcept;


public:
    explicit CppTypeEmitter(const SymbolTable& symbols)noexcept
        : m_symbols(symbols)
    {}


public:
    void setCurrentNamespace(MStringView namespacePath)const noexcept{ m_currentNamespace = namespacePath; }
    void setLocalNamespace(MStringView namespacePath)const noexcept{ m_localNamespace = namespacePath; }
    void useCanonicalTemplateArguments()noexcept{ m_canonicalTemplateArguments = true; }
    [[nodiscard]] const SymbolTable& symbols()const noexcept{ return m_symbols; }
    [[nodiscard]] MStringView resolveCrossNamespace(MStringView declNamespace)const noexcept{
        if(declNamespace.empty())
            declNamespace = m_localNamespace;
        if(declNamespace == m_currentNamespace)
            return {};
        return declNamespace;
    }
    void appendQualifiedName(MString& out, MStringView declNamespace, MStringView symbolName)const;
    template<typename Decl>
    void appendDeclName(MString& out, const Decl& decl)const{
        if(!decl.cppExportName.empty())
            out.append(decl.cppExportName.data(), decl.cppExportName.size());
        else
            appendQualifiedName(out, decl.cppNamespace, decl.name);
    }
    void emitConstantTokenCpp(MString& out, MStringView token)const;
    void emitConstantExprCpp(MString& out, const Expr& expr, u8 parentPrecedence = 0u, b8 isRightChild = false)const;
    void emitTypeArgCpp(MString& out, const TypeArg& arg)const;
    void emitTypeCpp(MString& out, const TypeRef& type, b8 ignoreRefMode = false)const;
    void emitReturnTypeCpp(MString& out, const TypeRef& type)const;
    void emitTypeWithCustomArenaCpp(MString& out, const TypeRef& type, MStringView arenaExpr)const;
    void emitTypeArgListCpp(MString& out, Span<const TypeArg> args)const;
    void emitParamTypeCpp(MString& out, ParamPassingMode::Enum mode, const TypeRef& type, b8 topLevelConst = true, b8 retainsBorrow = false)const;
    void emitParamListCpp(MString& out, Span<const ParamDecl> params, b8 injectCallerArena = false)const;
    void emitTemplateHeaderCpp(MString& out, Span<const TemplateParamDecl> params)const;
    void emitCallableTemplateHeaderCpp(MString& out, const MethodDecl& callable, b8 includeDefaults, MStringView indent = {})const;
    void emitMethodSignature(MString& out, const ClassDecl* ownerClass, const MethodDecl& method, b8 isDeclarationInClass)const;
    void emitMethodSignature(MString& out, const ClassDecl* ownerClass, const MethodDecl& method, b8 isDeclarationInClass, b8 ownerNeedsMotherArena, Span<const TypeArg> ownerArgs = {})const;
    void appendTemplateParamDeclCpp(MString& out, const TemplateParamDecl& param)const;


private:
    const SymbolTable& m_symbols;
    mutable MStringView m_currentNamespace;
    mutable MStringView m_localNamespace;
    b8 m_canonicalTemplateArguments = false;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

