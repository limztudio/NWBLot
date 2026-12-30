// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "type_checker.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CallableArgumentChecker final{
public:
    explicit CallableArgumentChecker(TypeChecker& checker)noexcept
        : m_checker(checker)
    {}


public:
    [[nodiscard]] b8 check(
        ClassDecl* ownerClass, Span<ScopedVarInfo> scope, MethodDecl& method, MVector<Expr*>& arguments, MVector<ParseError>& errors,
        const MethodDecl* targetCallable, const ClassDecl* targetOwnerCls,
        const TypeRef* recvTypeRef, const BuiltinReceiverSignatureInfo* builtinReceiverSignature, b8 builtinReceiverIsConst, b8 calleeSignatureKnown, Span<const TypeArg> callTemplateArgs,
        const TypeRef* invokedFuncType, const ScopedVarInfo* localCallable,
        MStringView calledMemberName,
        const BuiltinReceiverMethodInfo* builtinReceiverMethod = nullptr
    );


private:
    [[nodiscard]] b8 requiresRetainedClassTemporary(const TypeRef& expected, const TypeRef& actual)const noexcept;
    [[nodiscard]] b8 checkBuiltinVisitor(ClassDecl* ownerClass, MethodDecl& method, Expr& arg, MVector<ParseError>& errors, Span<const ScopedVarInfo> scope, const BuiltinVisitorRuleInfo& rule, b8 receiverIsConst);


private:
    TypeChecker& m_checker;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

