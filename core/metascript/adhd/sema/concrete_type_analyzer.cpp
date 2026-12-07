// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/builtin_type_semantics.h>

#include "concrete_type_analyzer.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ConcreteTypeAnalyzer::isKnownConcreteTypeName(const MStringView name)const noexcept{
    if(BuiltinTypeSemantics::IsVoidTypeName(name))
        return true;
    if(BuiltinTypeSemantics::IsScalarType(name) || SymbolTable::IsSimdType(name) || SymbolTable::IsUnalignedVectorType(name) || m_symbols.hasTypeSymbol(name))
        return true;
    if(FindBuiltinObjectType(name) != nullptr || FindBuiltinEnum(name) != nullptr)
        return true;
    if(FindBuiltinGenericType(name) != nullptr)
        return true;
    return false;
}

b8 ConcreteTypeAnalyzer::isConcreteTypeRef(const TypeRef& type)const noexcept{
    if(type.isAuto)
        return false;
    if(type.isFuncType){
        if(type.funcReturnType && !isConcreteTypeRef(*type.funcReturnType))
            return false;
        for(const FuncParamType& fp : type.funcParams){
            if(fp.type && fp.mode == ParamPassingMode::None && !isConcreteTypeRef(*fp.type))
                return false;
        }
        return true;
    }
    if(IsAssetHandleType(type.name))
        return type.templateArgs.size() == 1u && type.templateArgs[0].type != nullptr;
    if(!isKnownConcreteTypeName(type.name))
        return false;
    for(const TypeArg& arg : type.templateArgs){
        if(arg.type){
            Expr identExpr(m_symbols.arena());
            identExpr.kind = KeywordSemantics::IsBoolLiteralText(arg.type->name) ? ExprKind::BoolLiteral : ExprKind::Identifier;
            identExpr.text = arg.type->name;
            const b8 isConstFallback = arg.type->refMode == ParamPassingMode::None && arg.type->templateArgs.empty() && !arg.type->isFuncType
                && IsConcreteConstTemplateArgExpr(&identExpr, m_symbols);
            if(!isConstFallback && !isConcreteTypeRef(*arg.type))
                return false;
        }
        else if(arg.constantExpr){
            if(!IsConcreteConstTemplateArgExpr(arg.constantExpr, m_symbols))
                return false;
        }
    }
    return true;
}

b8 ConcreteTypeAnalyzer::isConcreteTemplateArgList(const Span<const TemplateParamDecl> params, const Span<const TypeArg> args)const noexcept{
    if(params.size() != args.size())
        return false;
    for(usize i = 0u; i < params.size(); ++i){
        if(params[i].constValueType){
            const Expr* expr = args[i].constantExpr;
            Expr identExpr(m_symbols.arena());
            if(!expr && args[i].type && args[i].type->templateArgs.empty() && !args[i].type->isFuncType && args[i].type->refMode == ParamPassingMode::None){
                identExpr.kind = KeywordSemantics::IsBoolLiteralText(args[i].type->name) ? ExprKind::BoolLiteral : ExprKind::Identifier;
                identExpr.text = args[i].type->name;
                expr = &identExpr;
            }
            if(!IsConcreteConstTemplateArgExpr(expr, m_symbols))
                return false;
        }
        else{
            if(!args[i].type || !isConcreteTypeRef(*args[i].type))
                return false;
        }
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

