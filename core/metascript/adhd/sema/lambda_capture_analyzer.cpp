// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "lambda_capture_analyzer.h"
#include "type_comparator.h"
#include "type_resolver.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 LambdaCaptureAnalyzer::bindFuncTarget(const TypeRef* const targetType, Expr* const rhs, MVector<ParseError>& errors)const{
    const TypeRef* const funcType = TypeResolver(m_symbols).extractUnderlyingFuncType(targetType);
    if(!funcType || !rhs)
        return true;

    if(rhs->kind == ExprKind::Lambda){
        if(!rhs->lambdaCaptures.empty() && funcType->funcCaptureBytes == 0u){
            ReportAdhdDiagnostic(m_arena, errors, rhs->span, "capturing lambda cannot bind to 'Func' with 0-byte capture capacity; declare an explicit non-zero 'Func<Bytes, ...>' capacity");
            return false;
        }
        rhs->wrapInFuncType = funcType;
        return true;
    }

    if(rhs->kind == ExprKind::Identifier){
        if(const ScopedVarInfo* const v = TypeChecker::FindScopedVar(m_scope, rhs->text)){
            if(v->lambdaExpr && !v->lambdaExpr->lambdaCaptures.empty() && funcType->funcCaptureBytes == 0u){
                ReportAdhdDiagnostic(m_arena, errors, rhs->span, "capturing lambda cannot bind to 'Func' with 0-byte capture capacity; declare an explicit non-zero 'Func<Bytes, ...>' capacity");
                return false;
            }
            if(const TypeRef* const rhsFunc = TypeResolver(m_symbols).extractUnderlyingFuncType(v->type)){
                if(rhsFunc->funcCaptureBytes > 0u && funcType->funcCaptureBytes == 0u){
                    ReportAdhdDiagnostic(m_arena, errors, rhs->span, "capturing 'Func' value cannot bind to 'Func' with 0-byte capture capacity");
                    return false;
                }
                if(rhsFunc->funcCaptureBytes != funcType->funcCaptureBytes){
                    ReportAdhdDiagnostic(m_arena, errors, rhs->span, "'Func' capture byte capacity mismatch between source and target");
                    return false;
                }
            }
            if(v->callableFunction && (!v->type || v->type->isAuto)){
                rhs->resolvedCallee = v->callableFunction;
                rhs->wrapInFuncType = funcType;
            }
        }
        else if(!m_symbols.findGlobalConstant(rhs->text)){
            b8 ambiguous = false;
            MethodDecl* fn = m_symbols.findUniqueFreeFunction(rhs->text, ambiguous);
            if(!fn && ambiguous){
                MVector<MethodDecl*> overloads(m_arena);
                m_symbols.collectFreeFunctionOverloads(rhs->text, overloads);
                const TypeComparator comparator(m_symbols);
                MVector<MethodDecl*> matches(m_arena);
                for(MethodDecl* const cand : overloads){
                    if(!cand || cand->params.size() != funcType->funcParams.size())
                        continue;
                    b8 match = true;
                    for(usize pi = 0u; pi < funcType->funcParams.size(); ++pi){
                        if(cand->params[pi].mode != funcType->funcParams[pi].mode
                            || !comparator.areEquivalentIgnoringRefMode(cand->params[pi].type, funcType->funcParams[pi].type)){
                            match = false;
                            break;
                        }
                    }
                    if(match && !comparator.areEquivalent(cand->returnType, funcType->funcReturnType))
                        match = false;
                    if(match)
                        matches.push_back(cand);
                }
                if(matches.size() == 1u){
                    fn = matches[0];
                }
                else{
                    ReportAdhdDiagnostic(
                        m_arena,
                        errors,
                        rhs->span,
                        matches.empty()
                            ? "no overload of free function matches target 'Func' signature"
                            : "ambiguous overloaded free function conversion to 'Func'"
                    );
                    return false;
                }
            }
            if(fn){
                rhs->resolvedCallee = fn;
                rhs->wrapInFuncType = funcType;
                rhs->isNamespaceScopedSymbol = true;
                rhs->resolvedCppNamespace = fn->cppNamespace;
            }
        }
        return true;
    }

    if(rhs->kind == ExprKind::Call){
        const TypeRef* const unwrappedTarget = m_symbols.unwrapTypeAlias(targetType);
        if(
            unwrappedTarget
            && unwrappedTarget != funcType
            && rhs->lhs
            && rhs->lhs->kind == ExprKind::Identifier
            && IsOptionalOrExpectedGenericType(m_symbols.resolveBaseTypeName(rhs->lhs->text))
        ){
            b8 ok = true;
            for(Expr* const arg : rhs->arguments){
                if(arg && !bindFuncTarget(targetType, arg, errors))
                    ok = false;
            }
            return ok;
        }
    }

    return true;
}

b8 LambdaCaptureAnalyzer::isEscapingMutCaptureLambda(const Expr* rhs)const noexcept{
    if(!rhs)
        return false;
    if(rhs->kind == ExprKind::Lambda)
        return rhs->hasMutLocalCapture;
    if(rhs->kind == ExprKind::Identifier){
        if(const ScopedVarInfo* v = TypeChecker::FindScopedVar(m_scope, rhs->text))
            return v->lambdaExpr && v->lambdaExpr->hasMutLocalCapture;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

