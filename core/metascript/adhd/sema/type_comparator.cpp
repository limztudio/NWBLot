// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_comparator.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TypeComparator::areEquivalentWithSubst(const TypeRef* actual, const TypeRef* pattern, const Span<const TemplateParamDecl> ifaceParams, const Span<const TypeArg> ifaceArgs, const b8 ignoreTopLevelRefMode)const noexcept{
    actual = m_symbols.unwrapTypeAlias(actual);
    pattern = m_symbols.unwrapTypeAlias(pattern);
    if(actual == pattern)
        return true;
    if(!actual || !pattern)
        return IsVoidTypeRef(actual) && IsVoidTypeRef(pattern);

    if(!ifaceParams.empty() && !ifaceArgs.empty() && pattern->templateArgs.empty() && !pattern->isFuncType){
        const usize substCount = ifaceParams.size() < ifaceArgs.size() ? ifaceParams.size() : ifaceArgs.size();
        for(usize k = 0u; k < substCount; ++k){
            if(!ifaceParams[k].constValueType && ifaceParams[k].name == pattern->name && ifaceArgs[k].type){
                const TypeRef* subst = m_symbols.unwrapTypeAlias(ifaceArgs[k].type);
                if(!subst)
                    return false;
                if(ignoreTopLevelRefMode || pattern->refMode == ParamPassingMode::None || subst->refMode == pattern->refMode)
                    return areEquivalentWithSubst(actual, subst, {}, {}, ignoreTopLevelRefMode);
                if(actual->refMode != pattern->refMode)
                    return false;
                return areEquivalentWithSubst(actual, subst, {}, {}, true);
            }
        }
    }

    b8 namesMatch = (actual->name == pattern->name && actual->nestedMemberName == pattern->nestedMemberName);
    if(!namesMatch && !actual->isFuncType && !pattern->isFuncType && !actual->isAuto && !pattern->isAuto){
        if(const ClassDecl* ca = m_symbols.findClassForTypeRef(*actual); ca && ca == m_symbols.findClassForTypeRef(*pattern))
            namesMatch = true;
        else if(actual->nestedMemberName.empty() && pattern->nestedMemberName.empty()){
            if(const EnumDecl* ea = m_symbols.findEnum(actual->name); ea && ea == m_symbols.findEnum(pattern->name))
                namesMatch = true;
            else if(const InterfaceDecl* ia = m_symbols.findInterface(actual->name); ia && ia == m_symbols.findInterface(pattern->name))
                namesMatch = true;
        }
    }
    if(!namesMatch || (!ignoreTopLevelRefMode && actual->refMode != pattern->refMode) || actual->isAuto != pattern->isAuto || actual->isFuncType != pattern->isFuncType || actual->templateArgs.size() != pattern->templateArgs.size())
        return false;
    for(usize i = 0u; i < actual->templateArgs.size(); ++i){
        const TypeArg& ta = actual->templateArgs[i];
        const TypeArg& tb = pattern->templateArgs[i];
        if(ta.constantExpr || tb.constantExpr){
            if(!AreConstantTemplateArgsEquivalent(ta, tb, m_symbols))
                return false;
        }
        else if(!areEquivalentWithSubst(ta.type, tb.type, ifaceParams, ifaceArgs))
            return false;
    }
    if(actual->isFuncType){
        if(actual->funcCaptureBytes != pattern->funcCaptureBytes)
            return false;
        if(!areEquivalentWithSubst(actual->funcReturnType, pattern->funcReturnType, ifaceParams, ifaceArgs) || actual->funcParams.size() != pattern->funcParams.size())
            return false;
        for(usize i = 0u; i < actual->funcParams.size(); ++i){
            if(actual->funcParams[i].mode != pattern->funcParams[i].mode || !areEquivalentWithSubst(actual->funcParams[i].type, pattern->funcParams[i].type, ifaceParams, ifaceArgs))
                return false;
        }
    }
    return true;
}

b8 TypeComparator::hasEquivalentInPrefix(const Span<const TypeRef* const> types, const TypeRef* const target)const noexcept{
    for(const TypeRef* existing : types){
        if(existing && areEquivalent(existing, target))
            return true;
    }
    return false;
}

b8 TypeComparator::areTemplateArgListsEqual(const Span<const TypeArg> a, const Span<const TypeArg> b)const noexcept{
    if(a.size() != b.size())
        return false;
    for(usize i = 0u; i < a.size(); ++i){
        if(a[i].type && b[i].type){
            if(!areEquivalent(a[i].type, b[i].type))
                return false;
        }
        else{
            if(!AreConstantTemplateArgsEquivalent(a[i], b[i], m_symbols))
                return false;
        }
    }
    return true;
}

b8 TypeComparator::doTemplateParamHeaderMatch(const TemplateParamDecl& a, const TemplateParamDecl& b, const b8 checkName)const noexcept{
    return
        (!checkName || a.name == b.name)
        && (a.constValueType != nullptr) == (b.constValueType != nullptr)
        && (!a.constValueType || areEquivalent(a.constValueType, b.constValueType))
        && a.interfaceBounds.size() == b.interfaceBounds.size()
    ;
}

b8 TypeComparator::doTemplateParamBoundsMatch(const TemplateParamDecl& a, const TemplateParamDecl& b)const noexcept{
    if(a.interfaceBounds.size() != b.interfaceBounds.size())
        return false;
    for(usize bIdx = 0u; bIdx < a.interfaceBounds.size(); ++bIdx){
        if(!areEquivalent(a.interfaceBounds[bIdx], b.interfaceBounds[bIdx]))
            return false;
    }
    return true;
}

b8 TypeComparator::doParamListsMatchWithSubst(const Span<const ParamDecl> actual, const Span<const ParamDecl> pattern, const Span<const TemplateParamDecl> ifaceParams, const Span<const TypeArg> ifaceArgs, usize* const outMismatchIndex)const noexcept{
    if(actual.size() != pattern.size())
        return false;
    for(usize i = 0u; i < actual.size(); ++i){
        if(actual[i].mode != pattern[i].mode || !areEquivalentWithSubst(actual[i].type, pattern[i].type, ifaceParams, ifaceArgs)){
            if(outMismatchIndex)
                *outMismatchIndex = i;
            return false;
        }
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

