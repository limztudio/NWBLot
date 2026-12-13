// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast_decl.h"
#include "ast_expr.h"
#include "builtin_type_semantics.h"
#include "keyword_semantics.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void AppendAdhdExternAttributes(
    MString& out,
    const MStringView headerAttrName,
    const MStringView nameAttrName,
    const MStringView requiredHeader,
    const MStringView exportName,
    const MStringView indent,
    const b8 requireUnquotedHeader
){
    MStringView headerInner;
    if(!requiredHeader.empty()){
        b8 hadQuotes = false;
        const MStringView inner = StripHeaderDelimiters(requiredHeader, nullptr, &hadQuotes);
        if(!requireUnquotedHeader || (!hadQuotes && !inner.empty() && inner.find('"') == MStringView::npos))
            headerInner = inner;
    }
    if(headerInner.empty() && exportName.empty())
        return;

    out.append(indent.data(), indent.size());
    out.push_back('[');
    b8 hasAttr = false;
    if(!headerInner.empty()){
        out.append(headerAttrName.data(), headerAttrName.size());
        out.append("(\"");
        out.append(headerInner.data(), headerInner.size());
        out.append("\")");
        hasAttr = true;
    }
    if(!exportName.empty()){
        if(hasAttr)
            out.append(", ");
        out.append(nameAttrName.data(), nameAttrName.size());
        out.append("(\"");
        out.append(exportName.data(), exportName.size());
        out.append("\")");
    }
    out.append("]\r\n");
}

template<typename DeclT>
inline void AppendAdhdCppExternAttributes(
    MString& out,
    const DeclT& decl,
    const MStringView siblingHeader,
    const MStringView indent = "",
    const b8 includeHeader = true
){
    MStringView header = includeHeader ? decl.requiredHeader : MStringView{};
    MStringView name = decl.cppExportName;
    if(includeHeader && !siblingHeader.empty() && (header.empty() || StripHeaderDelimiters(header) == siblingHeader)){
        header = {};
        if(IsDefaultSiblingCppName(decl.name, name))
            name = {};
    }
    AppendAdhdExternAttributes(
        out,
        KeywordSemantics::s_ExternAttrCppHeader,
        KeywordSemantics::s_ExternAttrCppName,
        header,
        name,
        indent,
        true
    );
}

inline void AppendAdhdTypeRefText(MString& out, const TypeRef& type, const b8 includeRefMode){
    if(includeRefMode && type.refMode != ParamPassingMode::None){
        const MStringView refKeyword = KeywordSemantics::ParamPassingModeKeyword(type.refMode);
        if(!refKeyword.empty()){
            out.append(refKeyword.data(), refKeyword.size());
            out.push_back(' ');
        }
    }

    out.append(type.name.data(), type.name.size());
    if(!type.templateArgs.empty()){
        out.push_back('<');
        for(usize i = 0u; i < type.templateArgs.size(); ++i){
            if(i > 0u)
                out.append(", ");
            const TypeArg& targ = type.templateArgs[i];
            if(targ.type)
                AppendAdhdTypeRefText(out, *targ.type, includeRefMode);
            else if(targ.constantExpr)
                FormatConstantExprAdhd(out, *targ.constantExpr);
        }
        out.push_back('>');
    }
}

inline void AppendAdhdMethodExternDecl(
    MString& out,
    const MethodDecl& m,
    const MStringView indent,
    const b8 isFreeFunction,
    const b8 isSlang,
    const MStringView siblingHeader = {}
){
    if(isSlang){
        if(isFreeFunction){
            AppendAdhdExternAttributes(
                out,
                KeywordSemantics::s_ExternAttrSlangHeader,
                KeywordSemantics::s_ExternAttrSlangName,
                m.slangRequiredHeader,
                m.slangExportName,
                indent,
                false
            );
        }
    }
    else
        AppendAdhdCppExternAttributes(out, m, siblingHeader, indent, isFreeFunction);

    out.append(indent.data(), indent.size());
    if(isSlang && !isFreeFunction)
        out.append("public ");
    if(m.isConstructor){
        out.append(m.name.data(), m.name.size());
    }
    else{
        if(m.isStatic){
            out.append(KeywordSemantics::s_Static.data(), KeywordSemantics::s_Static.size());
            out.push_back(' ');
        }
        if(isFreeFunction){
            out.append(KeywordSemantics::s_Extern.data(), KeywordSemantics::s_Extern.size());
            out.push_back(' ');
        }
        if(m.returnType)
            AppendAdhdTypeRefText(out, *m.returnType, !isSlang);
        else{
            const MStringView voidName = BuiltinTypeSemantics::VoidTypeName();
            out.append(voidName.data(), voidName.size());
        }
        out.push_back(' ');
        if(!isSlang && m.isOperator){
            out.append(KeywordSemantics::s_Operator.data(), KeywordSemantics::s_Operator.size());
            out.append(m.name.data(), m.name.size());
        }
        else{
            out.append(m.name.data(), m.name.size());
        }
        if(!isSlang && !m.templateParams.empty()){
            out.push_back('<');
            for(usize i = 0u; i < m.templateParams.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                out.append(m.templateParams[i].name.data(), m.templateParams[i].name.size());
            }
            out.push_back('>');
        }
    }

    if(isSlang && !m.templateParams.empty()){
        out.push_back('<');
        for(usize i = 0u; i < m.templateParams.size(); ++i){
            if(i > 0u)
                out.append(", ");
            const TemplateParamDecl& tp = m.templateParams[i];
            if(tp.constValueType){
                out.append(KeywordSemantics::s_Const.data(), KeywordSemantics::s_Const.size());
                out.push_back(' ');
                AppendAdhdTypeRefText(out, *tp.constValueType, false);
                out.push_back(' ');
                out.append(tp.name.data(), tp.name.size());
            }
            else{
                out.append(tp.name.data(), tp.name.size());
                if(!tp.interfaceBounds.empty()){
                    out.append(" : ");
                    for(usize bi = 0u; bi < tp.interfaceBounds.size(); ++bi){
                        if(bi > 0u)
                            out.append(" + ");
                        if(tp.interfaceBounds[bi])
                            AppendAdhdTypeRefText(out, *tp.interfaceBounds[bi], false);
                    }
                }
            }
        }
        out.push_back('>');
    }

    out.push_back('(');
    for(usize i = 0u; i < m.params.size(); ++i){
        if(i > 0u)
            out.append(", ");
        const ParamDecl& p = m.params[i];
        if(!isSlang && !p.type)
            continue;
        const MStringView modeKeyword = (isSlang || p.type->refMode == ParamPassingMode::None)
            ? KeywordSemantics::ParamPassingModeKeyword(p.mode)
            : MStringView();
        if(!modeKeyword.empty()){
            out.append(modeKeyword.data(), modeKeyword.size());
            out.push_back(' ');
        }
        if(p.type)
            AppendAdhdTypeRefText(out, *p.type, !isSlang);
        out.push_back(' ');
        out.append(p.name.data(), p.name.size());
        if(m.hasDefaultArgs && i >= m.minArgCount)
            out.append(" = {}");
    }
    out.push_back(')');
    if(m.isConst)
        out.append(KeywordSemantics::s_Const.data(), KeywordSemantics::s_Const.size());
    out.append(";\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

