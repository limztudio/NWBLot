// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "constructor_argument_checker.h"
#include "callable_argument_checker.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 ConstructorArgumentChecker::markRetainedParameters(const ClassDecl& owner, const Span<const Stmt* const> statements, MethodDecl& ctor, MVector<ParseError>& errors)const{
    b8 ok = true;
    for(const Stmt* stmt : statements){
        if(!stmt)
            continue;
        if(IsThisMemberSimpleAssignStmt(*stmt)){
            const FieldDecl* field = SymbolTable::FindClassField(owner, stmt->expr->lhs->text);
            const Expr* source = stmt->expr->rhs;
            if(field && m_checker.m_symbols.resolveRefMode(field->type) == ParamPassingMode::Const){
                while(source && (source->kind == ExprKind::MemberAccess || source->kind == ExprKind::Index))
                    source = source->lhs;
                if(source && source->kind == ExprKind::Identifier){
                    for(ParamDecl& param : ctor.params){
                        if(param.name != source->text || param.mode != ParamPassingMode::Const || param.retainsBorrow)
                            continue;
                        if(ctor.isOutOfLine){
                            m_checker.reportError(errors, param.span, "declare the retained constructor parameter as 'const borrow' on the class declaration");
                            ok = false;
                        }
                        else
                            param.retainsBorrow = true;
                    }
                }
            }
        }
        if(!markRetainedParameters(owner, stmt->statements, ctor, errors))
            ok = false;
        if(!markRetainedParameters(owner, stmt->elseStatements, ctor, errors))
            ok = false;
        for(const SwitchCase& arm : stmt->switchCases){
            if(!markRetainedParameters(owner, arm.statements, ctor, errors))
                ok = false;
        }
    }
    return ok;
}

const TypeRef* ConstructorArgumentChecker::defaultClassType(const TypeRef* type, const ClassDecl* ownerClass)const noexcept{
    if(!type || m_checker.m_symbols.resolveRefMode(type) != ParamPassingMode::None)
        return nullptr;
    const TypeRef* const element = UnwrapArrayElementType(m_checker.m_symbols, type);
    if(!element || !m_checker.m_symbols.findClassForTypeRef(*element) || !m_checker.m_symbols.isSelfDefaultedType(*element, ownerClass))
        return nullptr;
    return element;
}

b8 ConstructorArgumentChecker::check(
    const TypeRef* targetType,
    const SourceSpan errorSpan,
    ClassDecl* ownerClass,
    const Span<ScopedVarInfo> scope,
    MethodDecl& method,
    MVector<Expr*>& arguments,
    MVector<ParseError>& errors,
    const MethodDecl** outConstructor
){
    b8 ok = true;
    const TypeRef* resolvedTargetType = targetType ? m_checker.m_symbols.unwrapTypeAlias(targetType) : nullptr;
    if(resolvedTargetType && resolvedTargetType->name == "Array" && arguments.empty()){
        if(const TypeRef* element = defaultClassType(resolvedTargetType, ownerClass))
            resolvedTargetType = element;
    }
    const MStringView baseTargetName = resolvedTargetType
        ? m_checker.m_symbols.resolveBaseTypeName(resolvedTargetType->name)
        : MStringView{};
    const ClassDecl* ctorCls = !baseTargetName.empty()
        ? m_checker.m_symbols.findClassForTypeRef(*resolvedTargetType)
        : nullptr;
    const MethodDecl* matchedCtor = nullptr;
    if(ctorCls){
        MVector<MStringView> argTypeHints(m_checker.m_arena);
        MVector<u8> argIsMutHints(m_checker.m_arena);
        m_checker.buildCallArgHints(ownerClass, &method, arguments, scope, argTypeHints, argIsMutHints);
        matchedCtor = m_checker.m_symbols.findClassConstructor(*ctorCls, arguments.size(), !m_checker.m_symbols.canAccessPrivateMembers(*ctorCls, ownerClass), argTypeHints, argIsMutHints);
        if(matchedCtor && !m_checker.m_symbols.canAccessPrivateMembers(*ctorCls, ownerClass) && matchedCtor->access != AccessSpecifier::Public){
            m_checker.reportError(errors, errorSpan, "cannot call 'private' or 'protected' constructor outside of its declaring class");
            ok = false;
        }
    }
    else if(resolvedTargetType && !baseTargetName.empty()){
        if(!m_checker.checkBuiltinVectorOrMatrixCtorCall(ownerClass, method, baseTargetName, scope, errorSpan, true, arguments, errors))
            ok = false;
    }
    if(outConstructor)
        *outConstructor = matchedCtor;
    if(!CallableArgumentChecker(m_checker).check(
        ownerClass,
        scope,
        method,
        arguments,
        errors,
        matchedCtor,
        ctorCls,
        resolvedTargetType,
        nullptr,
        false,
        true,
        {},
        nullptr,
        nullptr,
        MStringView{}
    )){
        ok = false;
    }
    if(resolvedTargetType && m_checker.wrappedReferenceType(resolvedTargetType) && arguments.size() == 1u && arguments[0]){
        if(!m_checker.checkWrappedReferenceArgument(ownerClass, method, *resolvedTargetType, scope, *arguments[0], errors))
            ok = false;
    }
    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

