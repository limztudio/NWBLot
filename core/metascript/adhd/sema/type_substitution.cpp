// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_substitution.h"
#include "type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


static TypeRef* SubstituteAliasTypeOwned(const TypeRef& origType, const Span<const TemplateParamDecl> templateParams, const Span<const TypeArg> templateArgs, MetaArena& arena);

[[nodiscard]] static Expr* SubstituteConstArgReplacement(const TypeArg& replacementArg, const SourceSpan span, MetaArena& arena){
    if(replacementArg.constantExpr)
        return CloneConstantExpr(arena, replacementArg.constantExpr);
    if(replacementArg.type)
        return MakeIdentifierExpr(arena, replacementArg.type->name, span);
    return nullptr;
}

[[nodiscard]] static Expr* SubstituteConstantExpr(const Expr* const expr, const Span<const TemplateParamDecl> templateParams, const Span<const TypeArg> templateArgs, MetaArena& arena){
    if(!expr)
        return nullptr;
    const usize count = templateParams.size() < templateArgs.size() ? templateParams.size() : templateArgs.size();
    if(expr->kind == ExprKind::Identifier){
        for(usize p = 0u; p < count; ++p){
            if(templateParams[p].constValueType && expr->text == templateParams[p].name){
                if(Expr* replaced = SubstituteConstArgReplacement(templateArgs[p], expr->span, arena))
                    return replaced;
            }
        }
        return CloneConstantExpr(arena, expr);
    }
    Expr* dst = AllocateAstNode<Expr>(arena);
    dst->kind = expr->kind;
    dst->layoutQuery = expr->layoutQuery;
    dst->op = expr->op;
    dst->span = expr->span;
    dst->text = expr->text;
    dst->isPostfix = expr->isPostfix;
    dst->lhs = SubstituteConstantExpr(expr->lhs, templateParams, templateArgs, arena);
    dst->rhs = SubstituteConstantExpr(expr->rhs, templateParams, templateArgs, arena);
    dst->targetType = expr->targetType ? SubstituteAliasTypeOwned(*expr->targetType, templateParams, templateArgs, arena) : nullptr;
    dst->scopeChain = expr->scopeChain;
    for(const Expr* const arg : expr->arguments)
        dst->arguments.push_back(SubstituteConstantExpr(arg, templateParams, templateArgs, arena));
    return dst;
}

TypeArg TypeSubstitution::SubstituteTemplateArg(const TypeArg& arg, const Span<const TemplateParamDecl> templateParams, const Span<const TypeArg> templateArgs, MetaArena& arena){
    TypeArg resolved;
    if(arg.type){
        const usize count = templateParams.size() < templateArgs.size() ? templateParams.size() : templateArgs.size();
        for(usize p = 0u; p < count; ++p){
            if(templateParams[p].constValueType && arg.type->name == templateParams[p].name){
                resolved.constantExpr = SubstituteConstArgReplacement(templateArgs[p], arg.type->span, arena);
                return resolved;
            }
        }
        resolved.type = SubstituteAliasTypeOwned(*arg.type, templateParams, templateArgs, arena);
    }
    else if(arg.constantExpr)
        resolved.constantExpr = SubstituteConstantExpr(arg.constantExpr, templateParams, templateArgs, arena);
    return resolved;
}

const TypeRef* TypeSubstitution::SubstituteAliasType(const TypeRef& origType, const Span<const TemplateParamDecl> templateParams, const Span<const TypeArg> templateArgs, MetaArena& arena){
    const usize count = templateParams.size() < templateArgs.size() ? templateParams.size() : templateArgs.size();
    for(usize p = 0u; p < count; ++p){
        if(!templateParams[p].constValueType && origType.name == templateParams[p].name && origType.templateArgs.empty() && templateArgs[p].type){
            if(origType.refMode != ParamPassingMode::None && templateArgs[p].type->refMode == ParamPassingMode::None)
                return CloneTypeRefWithMode(arena, *templateArgs[p].type, origType.refMode);
            return templateArgs[p].type;
        }
    }

    if(origType.templateArgs.empty() && !origType.isFuncType)
        return &origType;

    TypeRef* cloned = AllocateAstNode<TypeRef>(arena);
    cloned->name = origType.name;
    cloned->refMode = origType.refMode;
    cloned->funcReturnType = origType.funcReturnType ? SubstituteAliasTypeOwned(*origType.funcReturnType, templateParams, templateArgs, arena) : nullptr;
    cloned->funcCaptureBytes = origType.funcCaptureBytes;
    cloned->span = origType.span;
    cloned->isFuncType = origType.isFuncType;
    cloned->isAuto = origType.isAuto;
    for(const FuncParamType& fp : origType.funcParams){
        FuncParamType subFp = fp;
        if(fp.type)
            subFp.type = SubstituteAliasTypeOwned(*fp.type, templateParams, templateArgs, arena);
        cloned->funcParams.push_back(subFp);
    }
    for(const TypeArg& arg : origType.templateArgs)
        cloned->templateArgs.push_back(SubstituteTemplateArg(arg, templateParams, templateArgs, arena));
    return cloned;
}

static TypeRef* SubstituteAliasTypeOwned(const TypeRef& origType, const Span<const TemplateParamDecl> templateParams, const Span<const TypeArg> templateArgs, MetaArena& arena){
    const TypeRef* resolved = TypeSubstitution::SubstituteAliasType(origType, templateParams, templateArgs, arena);
    return CloneTypeRef(arena, resolved);
}

[[nodiscard]] MethodDecl* TypeSubstitution::SubstituteInterfaceMethod(const SymbolTable& symbols, MethodDecl* method, const b8 hasSubst, const Span<const TemplateParamDecl> templateParams, const Span<const TypeArg> templateArgs, MetaArena& arena){
    if(!method || !hasSubst)
        return method;
    MethodDecl* cloned = AllocateAstNode<MethodDecl>(arena);
    cloned->access = method->access;
    cloned->name = method->name;
    cloned->returnType = method->returnType ? CloneTypeRef(arena, symbols.substituteTypeParams(*method->returnType, templateParams, templateArgs)) : nullptr;
    for(const ParamDecl& p : method->params){
        ParamDecl subP = p;
        if(p.type)
            subP.type = CloneTypeRef(arena, symbols.substituteTypeParams(*p.type, templateParams, templateArgs));
        cloned->params.push_back(subP);
    }
    cloned->span = method->span;
    cloned->isOperator = method->isOperator;
    cloned->isConst = method->isConst;
    cloned->allowsCppUnwind = method->allowsCppUnwind;
    cloned->forceNothrowContract = method->forceNothrowContract;
    cloned->isOpenVirtualContract = method->isOpenVirtualContract;
    return cloned;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

