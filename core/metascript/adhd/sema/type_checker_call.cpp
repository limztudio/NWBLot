// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/builtin_type_semantics.h>

#include "type_checker.h"
#include "callable_argument_checker.h"
#include "callable_template_deduction.h"
#include "const_eval.h"

#include "borrow_lifetime_analyzer.h"
#include "gpu_partition_analyzer.h"
#include "lambda_capture_analyzer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_resolver.h"
#include "type_substitution.h"
#include "../material_metadata.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_checker_call{

[[nodiscard]] b8 DescribeRetiredSimdCall(const MStringView name, MString& msg){
    const usize dimension = name.starts_with("VectorDouble") ? MStringView("VectorDouble").size() : MStringView("Vector").size();
    if(name.size() <= dimension || name[dimension] < '2' || name[dimension] > '4')
        return false;
    const MStringView op = name.substr(dimension + 1u);
    const b8 binary = op == "Dot" || op == "Cross" || op == "Refract";
    if(!binary && op != "Length" && op != "LengthSq" && op != "Normalize" && op != "IsFinite" && op != "IsInfinite" && op != "IsNaN")
        return false;
    const MStringView mask = name[dimension] == '2' ? ".xy" : (name[dimension] == '3' ? ".xyz" : "");
    msg.append("'").append(name).append("' is retired in ADHD. Use '");
    msg.append(op == "IsInfinite" ? MStringView("IsInf") : op).append("(");
    if(binary){
        msg.append("lhs").append(mask).append(", rhs").append(mask);
        if(op == "Refract")
            msg.append(", eta");
    }
    else
        msg.append("value").append(mask);
    msg.append(")'");
    if(op == "Dot" || op == "Length" || op == "LengthSq" || (op == "Cross" && name[dimension] == '2'))
        msg.append(" for a scalar result");
    return true;
}

[[nodiscard]] b8 IsGpuDispatchInterfaceOuterCall(const Expr& expr)noexcept{
    return expr.kind == ExprKind::Call
        && expr.lhs
        && expr.lhs->kind == ExprKind::MemberAccess
        && expr.lhs->lhs
        && expr.lhs->lhs->kind == ExprKind::Call
        && expr.lhs->lhs->lhs
        && expr.lhs->lhs->lhs->kind == ExprKind::Identifier
        && expr.lhs->lhs->lhs->text == "GpuDispatchInterface";
}

[[nodiscard]] b8 HasPublicDefaultConstructor(const ClassDecl& cls)noexcept{
    b8 hasAnyCtor = false;
    for(const MethodDecl* m : cls.methods){
        if(!m || !m->isConstructor)
            continue;
        hasAnyCtor = true;
        if(m->access != AccessSpecifier::Private && m->access != AccessSpecifier::Protected && m->minArgCount == 0u)
            return true;
    }
    return !hasAnyCtor;
}

}


b8 TypeChecker::checkCallExpr(ClassDecl* ownerClass, const Span<ScopedVarInfo> scope, const b8 isMutationTarget, MethodDecl& method, Expr& expr, MVector<ParseError>& errors){
    if(__hidden_adhd_type_checker_call::IsGpuDispatchInterfaceOuterCall(expr)
        && !m_symbols.findFreeFunction("GpuDispatchInterface")
        && !FindScopedVar(scope, "GpuDispatchInterface"))
        return checkGpuDispatchInterfaceCall(ownerClass, scope, isMutationTarget, method, expr, errors);

    b8 ok = true;
    expr.isBuiltinCall = false;

    if(expr.lhs && !checkExpr(ownerClass, scope, false, method, *expr.lhs, errors))
        ok = false;

    MethodDecl* targetCallable = nullptr;
    const ClassDecl* targetOwnerCls = nullptr;
    const TypeRef* recvTypeRef = nullptr;
    const BuiltinReceiverSignatureInfo* builtinReceiverSignature = nullptr;
    b8 builtinReceiverIsConst = false;
    b8 calleeSignatureKnown = false;
    MStringView calledMemberName;
    const BuiltinReceiverMethodInfo* targetBuiltinRecvInfo = nullptr;
    const BuiltinMemberMethodInfo* targetBuiltinMemberInfo = nullptr;
    MStringView targetBuiltinRecvObjType;
    const ScopedVarInfo* localCallable = nullptr;
    ScopedVarInfo tempInlineLambdaVar;
    const TypeRef* invokedFuncType = nullptr;
    const usize callArgCount = expr.arguments.size();
    MVector<MStringView> argTypeHints(m_arena);
    MVector<u8> argIsMutHints(m_arena);
    buildCallArgHints(ownerClass, &method, expr.arguments, scope, argTypeHints, argIsMutHints);
    auto injectActiveArena = [&]()noexcept{
        if((m_inClassArenaContext || (ownerClass && !ownerClass->assetTypeName.empty())) && ownerClass){
            expr.injectClassArena = true;
            ownerClass->needsClassArena = true;
        }
        else{
            expr.injectScratchArena = true;
            markScratchArenaUsed(method);
        }
    };
    const auto isBuiltinFnArityInvalid = [callArgCount](const BuiltinFunctionInfo& fnInfo)noexcept{
        return fnInfo.isVariadic
            ? (callArgCount < fnInfo.minArity)
            : (callArgCount < fnInfo.minArity || callArgCount > fnInfo.arity);
    };
    const auto applyBuiltinFunctionCall = [&](const BuiltinFunctionInfo& fnInfo, const MStringView memberName, const b8 badArity){
        expr.isBuiltinCall = true;
        calledMemberName = memberName;
        recordBuiltinReturnTypeHeaders(fnInfo.returnTypeName, fnInfo.returnTypeArgName, fnInfo.returnNestedTypeArgName, fnInfo.returnErrorTypeName);
        if(fnInfo.prependsScratchArena)
            injectActiveArena();
        if(badArity){
            reportError(errors, expr.span, "wrong number of arguments to built-in math/SIMD function");
            ok = false;
        }
        if(fnInfo.requiresExplicitTypeArg && (expr.callTemplateArgs.size() != 1u || !expr.callTemplateArgs[0].type)){
            reportError(errors, expr.span, "built-in function requires exactly 1 explicit type argument '<T>'");
            ok = false;
        }
    };
    if(expr.lhs){
        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView baseCallee = m_symbols.resolveBaseTypeName(expr.lhs->text);
            if(KeywordSemantics::IsParallelWaitKeyword(expr.lhs->text)){
                reportError(errors, expr.span, "'wait' can only be used as a standalone join statement");
                ok = false;
            }
            {
                if(expr.lhs->text == "GpuLoadMaterial" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkGpuLoadMaterialCall(ownerClass, scope, isMutationTarget, method, expr, errors);
                if(expr.lhs->text == "GpuDispatchInterface" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text)){
                    reportError(errors, expr.span, "'GpuDispatchInterface<IInterface>(dispatchId, fallback)' must be immediately followed by '.method(args...)'");
                    return false;
                }
                if(expr.lhs->text == "GpuRegisterCpuInterface" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkCpuInterfaceRegistryCall(ownerClass, scope, isMutationTarget, method, expr, Expr::GpuKernelCallKind::RegisterCpuInterface, errors);
                if(expr.lhs->text == "GpuUnregisterCpuInterface" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkCpuInterfaceRegistryCall(ownerClass, scope, isMutationTarget, method, expr, Expr::GpuKernelCallKind::UnregisterCpuInterface, errors);
                if(expr.lhs->text == "GpuClearCpuInterface" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkCpuInterfaceRegistryCall(ownerClass, scope, isMutationTarget, method, expr, Expr::GpuKernelCallKind::ClearCpuInterface, errors);
                if(expr.lhs->text == "GpuInterfaceStateByteSize" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkInterfaceStateIntrinsicCall(ownerClass, scope, isMutationTarget, method, expr, Expr::GpuKernelCallKind::InterfaceStateByteSize, errors);
                if(expr.lhs->text == "GpuPackInterfaceState" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkInterfaceStateIntrinsicCall(ownerClass, scope, isMutationTarget, method, expr, Expr::GpuKernelCallKind::PackInterfaceState, errors);
                if(expr.lhs->text == "GpuUnpackInterfaceState" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkInterfaceStateIntrinsicCall(ownerClass, scope, isMutationTarget, method, expr, Expr::GpuKernelCallKind::UnpackInterfaceState, errors);
                auto classifyMaterialIntrinsic = [](const MStringView fnName, Expr::MaterialIntrinsicKind& outKind)noexcept -> b8{
                    if(fnName == "MaterialLayoutHash"){ outKind = Expr::MaterialIntrinsicKind::LayoutHash; return true; }
                    if(fnName == "MaterialConstantByteSize"){ outKind = Expr::MaterialIntrinsicKind::ConstantByteSize; return true; }
                    if(fnName == "MaterialMutableByteSize"){ outKind = Expr::MaterialIntrinsicKind::MutableByteSize; return true; }
                    if(fnName == "MaterialPackConstant"){ outKind = Expr::MaterialIntrinsicKind::PackConstant; return true; }
                    if(fnName == "MaterialUnpackConstant"){ outKind = Expr::MaterialIntrinsicKind::UnpackConstant; return true; }
                    if(fnName == "MaterialPackMutable"){ outKind = Expr::MaterialIntrinsicKind::PackMutable; return true; }
                    if(fnName == "MaterialUnpackMutable"){ outKind = Expr::MaterialIntrinsicKind::UnpackMutable; return true; }
                    if(fnName == "MaterialPackMutablePatch"){ outKind = Expr::MaterialIntrinsicKind::PackMutablePatch; return true; }
                    return false;
                };
                Expr::MaterialIntrinsicKind matKind = Expr::MaterialIntrinsicKind::None;
                if(classifyMaterialIntrinsic(expr.lhs->text, matKind) && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkMaterialHostIntrinsicCall(ownerClass, scope, isMutationTarget, method, expr, matKind, errors);
                if(const GpuHostIntrinsicInfo* info = FindGpuHostIntrinsic(expr.lhs->text); info && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkGpuHostIntrinsicCall(ownerClass, scope, isMutationTarget, method, expr, info->kind, info->isGraph, errors);
            }
            targetCallable = m_symbols.findFreeFunction(expr.lhs->text, &callArgCount, argTypeHints, argIsMutHints);
            if(targetCallable && targetCallable->isGpuKernel){
                reportError(errors, expr.span, "cannot call '[gpu_kernel]' directly; launch it with 'GpuDispatch(cmd, ...)'");
                ok = false;
            }
            if(!targetCallable){
                localCallable = FindScopedVar(scope, expr.lhs->text);
                if(localCallable && localCallable->type)
                    invokedFuncType = m_symbols.unwrapTypeAlias(localCallable->type);
            }
            if(targetCallable){
                expr.lhs->resolvedCppNamespace = targetCallable->cppNamespace;
                expr.lhs->resolvedCppExportName = targetCallable->cppExportName;
                recordRequiredHeader(targetCallable->requiredHeader);
            }
            if(targetCallable || localCallable){
                expr.isUserCallableCall = true;
            }
            else if(const ClassDecl* abstractCls = m_symbols.findClass(baseCallee); abstractCls && abstractCls->isAbstract){
                recordRequiredHeader(abstractCls->requiredHeader);
                reportError(errors, expr.span, "cannot instantiate an abstract class");
                ok = false;
            }
            else if(m_symbols.isInterfaceOrAbstractType(baseCallee)){
                recordBuiltinTypeHeader(baseCallee);
                reportError(errors, expr.span, "cannot instantiate an 'interface' type directly");
                ok = false;
            }
            else if(const ClassDecl* ctorCls = m_symbols.findClass(baseCallee)){
                recordRequiredHeader(ctorCls->requiredHeader);
                targetOwnerCls = ctorCls;
                targetCallable = m_symbols.findClassConstructor(*ctorCls, callArgCount, !m_symbols.canAccessPrivateMembers(*ctorCls, ownerClass), argTypeHints, argIsMutHints);
                expr.lhs->resolvedCppNamespace = (targetCallable && !targetCallable->cppNamespace.empty()) ? targetCallable->cppNamespace : ctorCls->cppNamespace;
                if(!ctorCls->cppExportName.empty())
                    expr.lhs->resolvedCppExportName = ctorCls->cppExportName;
                if(targetCallable){
                    recordRequiredHeader(targetCallable->requiredHeader);
                    if(!m_symbols.canAccessMember(*ctorCls, ownerClass, targetCallable->declaringClass, targetCallable->access)){
                        reportError(errors, expr.span, "cannot call 'private' or 'protected' constructor outside of its declaring class");
                        ok = false;
                    }
                }
                if(!ctorCls->templateParams.empty() && !expr.callTemplateArgs.empty()){
                    TypeRef* tempClsRef = AllocateAstNode<TypeRef>(m_arena);
                    tempClsRef->name = baseCallee;
                    tempClsRef->templateArgs = expr.callTemplateArgs;
                    recvTypeRef = tempClsRef;
                }
                TypeRef constructedRef(m_arena);
                constructedRef.name = expr.lhs->text;
                constructedRef.templateArgs = expr.callTemplateArgs;
                if(TypeLayoutAnalyzer(m_symbols).isNonRootMotherArenaType(constructedRef)){
                    b8 callerPassedArena = false;
                    if(!targetCallable && !(ctorCls->isExtern && ctorCls->arenaCtorMode == ArenaCtorMode::First)){
                        if(DoesSynthesizedClassCtorPassArena(*ctorCls, baseCallee, callArgCount, argTypeHints.empty() ? MStringView{} : argTypeHints[0]))
                            callerPassedArena = true;
                    }
                    if(!callerPassedArena)
                        injectActiveArena();
                }
            }
            else if(!m_symbols.hasTypeSymbol(baseCallee) && FindBuiltinFunction(expr.lhs->text) != nullptr){
                const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(expr.lhs->text);
                recordRequiredHeader(fnInfo->requiredHeader);
                applyBuiltinFunctionCall(*fnInfo, expr.lhs->text, isBuiltinFnArityInvalid(*fnInfo));
                if(expr.lhs->text == "MatrixIdentity" && !expr.callTemplateArgs.empty()){
                    if(expr.callTemplateArgs.size() != 1u || !expr.callTemplateArgs[0].type){
                        reportError(errors, expr.span, "'MatrixIdentity<T>' requires a matrix type argument");
                        ok = false;
                    }
                    else{
                        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
                        const MStringView baseMat = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.callTemplateArgs[0].type->name);
                        if(!FindTemplateParam(ownerClass, &method, baseMat) && !FindBuiltinSimdMatrixType(baseMat)){
                            reportError(errors, expr.span, "'MatrixIdentity<T>' requires a matrix type argument");
                            ok = false;
                        }
                    }
                }
                if(expr.lhs->text == "coopVecMatMul" || expr.lhs->text == "coopVecMatMulAdd"
                    || expr.lhs->text == "coopVecMatMulPacked" || expr.lhs->text == "coopVecMatMulAddPacked"){
                    if(expr.callTemplateArgs.size() < 2u || !expr.callTemplateArgs[0].type
                        || !NormalizeConstantTemplateArg(expr.callTemplateArgs[1], m_arena, ownerClass, &method, m_symbols)){
                        reportError(errors, expr.span, "'coopVecMatMul*' requires explicit template arguments '<T, M>' (output scalar type and output dimension)");
                        ok = false;
                    }
                    else if(!checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false)){
                        ok = false;
                    }
                }
            }
            else{
                recordBuiltinTypeHeader(baseCallee);
                if(!m_symbols.hasTypeSymbol(baseCallee) && (SymbolTable::IsArenaBackedContainer(baseCallee) || IsArenaFirstCtorType(baseCallee)))
                    injectActiveArena();
                if(!checkBuiltinVectorOrMatrixCtorCall(ownerClass, method, baseCallee, expr.arguments, scope, expr.span, errors, false))
                    ok = false;
            }
            calleeSignatureKnown = (targetCallable != nullptr)
                || (invokedFuncType && invokedFuncType->isFuncType)
                || (localCallable && localCallable->lambdaExpr)
                || expr.isBuiltinCall
                || isConstructibleTypeName(expr.lhs->text, baseCallee);
        }
        else if(expr.lhs->kind == ExprKind::ThisMember && ownerClass){
            const b8 isConstThis = isThisConstInScope(method, scope);
            targetOwnerCls = ownerClass;
            targetCallable = m_symbols.findClassMethod(*ownerClass, expr.lhs->text, &callArgCount, isConstThis, false, argTypeHints, argIsMutHints);
            if(targetCallable && !m_symbols.canAccessMember(*ownerClass, ownerClass, targetCallable->declaringClass, targetCallable->access)){
                reportError(errors, expr.span, "cannot access an inherited private member");
                ok = false;
            }
            if(!targetCallable){
                const BuiltinReceiverMethodInfo* inheritedRecvInfo = m_symbols.findInheritedBuiltinReceiverMethod(ownerClass, nullptr, expr.lhs->text);
                if(inheritedRecvInfo){
                    calleeSignatureKnown = true;
                    recordBuiltinReturnTypeHeaders(inheritedRecvInfo->returnTypeName, inheritedRecvInfo->returnTypeArgName, inheritedRecvInfo->returnNestedTypeArgName, inheritedRecvInfo->returnErrorTypeName);
                    if(isConstThis && inheritedRecvInfo->isMutating){
                        reportError(errors, expr.span, "cannot call non-'const' method on 'this' inside a 'const' method or 'in this' lambda");
                        ok = false;
                    }
                }
                if(const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, expr.lhs->text)){
                    invokedFuncType = m_symbols.unwrapTypeAlias(field->type);
                    if(field->type && (!invokedFuncType || !invokedFuncType->isFuncType) && !FindTemplateParam(ownerClass, &method, field->type->name)){
                        reportError(errors, expr.span, "class member field is not a callable function");
                        ok = false;
                    }
                }
            }
            if(targetCallable || (invokedFuncType && invokedFuncType->isFuncType))
                calleeSignatureKnown = true;
            if(isConstThis && targetCallable && !targetCallable->isConst){
                reportError(errors, expr.span, "cannot call non-'const' method on 'this' inside a 'const' method or 'in this' lambda");
                ok = false;
            }
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView objType = inferExprBaseType(ownerClass, &method, *expr.lhs->lhs, scope, &recvTypeRef);
            const MStringView mName = expr.lhs->text;
            calledMemberName = mName;
            const b8 recvIsConst = isReceiverConst(ownerClass, method, *expr.lhs->lhs, scope);
            builtinReceiverIsConst = recvIsConst;
            const ClassDecl* targetCls = m_symbols.findClass(objType);
            const InterfaceDecl* targetIface = m_symbols.findInterface(objType);
            const MStringView targetCppExportName = targetCls ? targetCls->cppExportName : MStringView{};
            if(KeywordSemantics::IsCpuTaskSchedulerOrScopeType(objType, targetCppExportName) && KeywordSemantics::IsProhibitedManualCpuTaskMethod(mName)){
                reportError(errors, expr.span, KeywordSemantics::s_ProhibitedManualCpuTaskCallError);
                ok = false;
            }
            else if(mName == KeywordSemantics::s_ParallelEachMethod && (!targetCls || targetCls->isExtern)){
                reportError(errors, expr.span, KeywordSemantics::s_ProhibitedParallelEachCallError);
                ok = false;
            }
            const b8 isUserObjType = m_symbols.hasTypeSymbol(objType) || FindTemplateParam(ownerClass, &method, objType) != nullptr;
            const BuiltinReceiverMethodInfo* builtinRecvInfo = !isUserObjType
                ? FindBuiltinReceiverMethod(objType, mName)
                : m_symbols.findInheritedBuiltinReceiverMethod(targetCls, targetIface, mName);
            if(!isUserObjType && builtinRecvInfo)
                builtinReceiverSignature = FindBuiltinReceiverSignature(objType, mName, expr.arguments.size());
            const BuiltinMemberMethodInfo* builtinMemberInfo = isUserObjType ? nullptr : FindBuiltinMemberMethod(mName);
            const b8 isMutatingContainerOp = builtinRecvInfo ? builtinRecvInfo->isMutating : (builtinMemberInfo && builtinMemberInfo->isMutating);
            if(builtinRecvInfo){
                targetBuiltinRecvInfo = builtinRecvInfo;
                targetBuiltinRecvObjType = objType;
                recordBuiltinReturnTypeHeaders(builtinRecvInfo->returnTypeName, builtinRecvInfo->returnTypeArgName, builtinRecvInfo->returnNestedTypeArgName, builtinRecvInfo->returnErrorTypeName);
                if(objType == "HitObject" && mName == "GetAttributes" && (expr.callTemplateArgs.size() != 1u || !expr.callTemplateArgs[0].type)){
                    reportError(errors, expr.span, "'HitObject.GetAttributes<T>' requires exactly 1 explicit type argument '<T>'");
                    ok = false;
                }
                if(BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)){
                    const GpuHandleKind::Enum recvHk = BuiltinTypeSemantics::ClassifyGpuHandleType(objType);
                    if(
                        recvHk == GpuHandleKind::Span
                        || recvHk == GpuHandleKind::Buffer
                        || recvHk == GpuHandleKind::Ptr
                        || recvHk == GpuHandleKind::RWTexture2D
                        || recvHk == GpuHandleKind::RWTexture3D
                        || recvHk == GpuHandleKind::RWTexture2DArray
                        || recvHk == GpuHandleKind::RWTexture1D
                    ){
                        const TypeRef* elemRef = (recvTypeRef && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type)
                            ? m_symbols.unwrapTypeAlias(recvTypeRef->templateArgs[0].type)
                            : nullptr;
                        b8 isTemplateTypeParam = false;
                        if(elemRef){
                            for(const TemplateParamDecl& tp : method.templateParams){
                                if(tp.name == elemRef->name){
                                    isTemplateTypeParam = true;
                                    break;
                                }
                            }
                            if(!isTemplateTypeParam && ownerClass){
                                for(const TemplateParamDecl& tp : ownerClass->templateParams){
                                    if(tp.name == elemRef->name){
                                        isTemplateTypeParam = true;
                                        break;
                                    }
                                }
                            }
                        }
                        if(!isTemplateTypeParam){
                            const MStringView elemBase = elemRef ? m_symbols.resolveBaseTypeName(elemRef->name) : MStringView{};
                            const b8 isBufferOrPtr = (recvHk == GpuHandleKind::Span || recvHk == GpuHandleKind::Buffer || recvHk == GpuHandleKind::Ptr);
                            const b8 isIntAtomicElem = (elemBase == "u32" || elemBase == "i32" || elemBase == "u64" || elemBase == "i64");
                            const b8 isFloatAtomicElem = (elemBase == "f32" || (isBufferOrPtr && (elemBase == "f64" || elemBase == "f16")));
                            const b8 isFloatSupportedOp = (mName == "atomicAdd" || mName == "atomicMin" || mName == "atomicMax" || mName == "atomicExchange"
                                || (isBufferOrPtr && (mName == "atomicMul" || mName == "atomicCompareExchange")));
                            if(!isIntAtomicElem && !isFloatAtomicElem){
                                reportError(errors, expr.span, "'atomic*' on GPU buffer/texture handles requires 'u32', 'i32', 'u64', 'i64', 'f32' (or 'f16'/'f64' on buffers/ptrs)");
                                ok = false;
                            }
                            else if(!isBufferOrPtr && mName == "atomicMul"){
                                reportError(errors, expr.span, "'atomicMul' is only supported on GPU buffer and 'Ptr' handles");
                                ok = false;
                            }
                            else if(isFloatAtomicElem && !isFloatSupportedOp){
                                reportError(errors, expr.span, isBufferOrPtr
                                    ? "floating-point GPU buffer/ptr handles only support 'atomicAdd', 'atomicMul', 'atomicMin', 'atomicMax', 'atomicExchange', and 'atomicCompareExchange'"
                                    : "'f32' GPU texture handles only support 'atomicAdd', 'atomicMin', 'atomicMax', and 'atomicExchange'");
                                ok = false;
                            }
                        }
                        const usize expectedArgs = (mName == "atomicCompareExchange") ? 3u : 2u;
                        if(callArgCount != expectedArgs){
                            reportError(errors, expr.span, (mName == "atomicCompareExchange")
                                ? "'atomicCompareExchange' on GPU buffer/texture handles expects (indexOrCoord, compareValue, newValue)"
                                : "'atomic*' on GPU buffer/texture handles expects (indexOrCoord, value)");
                            ok = false;
                        }
                    }
                }
            }
            else if(!isUserObjType && builtinMemberInfo){
                targetBuiltinMemberInfo = builtinMemberInfo;
                targetBuiltinRecvObjType = objType;
            }
            const SpecialMethodKind::Enum specialMethod = FindSpecialMethodSemantics(mName);
            if(
                !targetCls
                && (specialMethod == SpecialMethodKind::EcsEmplaceSystem || (specialMethod == SpecialMethodKind::EcsEmplaceComponent && callArgCount > 0u))
                && !expr.callTemplateArgs.empty()
                && expr.callTemplateArgs[0].type
            ){
                const MStringView emplacedTypeName = m_symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
                if(const ClassDecl* emplacedCls = m_symbols.findClass(emplacedTypeName)){
                    targetOwnerCls = emplacedCls;
                    targetCallable = m_symbols.findClassConstructor(*emplacedCls, callArgCount, !m_symbols.canAccessPrivateMembers(*emplacedCls, ownerClass), argTypeHints, argIsMutHints);
                }
            }
            if(targetCls){
                targetOwnerCls = targetCls;
                recordRequiredHeader(targetCls->requiredHeader);
                targetCallable = m_symbols.findClassMethod(*targetCls, mName, &callArgCount, recvIsConst, !m_symbols.canAccessPrivateMembers(*targetCls, ownerClass), argTypeHints, argIsMutHints);
                if(targetCallable){
                    recordRequiredHeader(targetCallable->requiredHeader);
                    if(!targetCallable->cppExportName.empty()){
                        const usize lastSep = targetCallable->cppExportName.rfind(ContractSemantics::s_CppScopeSeparator);
                        expr.lhs->resolvedCppExportName = (lastSep != MStringView::npos)
                            ? targetCallable->cppExportName.substr(lastSep + ContractSemantics::s_CppScopeSeparator.size())
                            : targetCallable->cppExportName;
                    }
                    if(!m_symbols.canAccessMember(*targetCls, ownerClass, targetCallable->declaringClass, targetCallable->access)){
                        reportError(errors, expr.span, "cannot call 'private' or 'protected' method outside of its declaring class");
                        ok = false;
                    }
                }
                else if(const FieldDecl* field = SymbolTable::FindClassField(*targetCls, mName)){
                    if(!m_symbols.canAccessMember(*targetCls, ownerClass, field->declaringClass, field->access)){
                        reportError(errors, expr.span, "cannot access 'private' or 'protected' field outside of its declaring class");
                        ok = false;
                    }
                    const TypeRef* ft = m_symbols.substituteTypeParams(field->type, targetCls->templateParams, recvTypeRef);
                    invokedFuncType = m_symbols.unwrapTypeAlias(ft);
                    if(ft && (!invokedFuncType || !invokedFuncType->isFuncType) && !FindTemplateParam(ownerClass, &method, ft->name)){
                        reportError(errors, expr.span, "class member field is not a callable function");
                        ok = false;
                    }
                }
            }
            else if(recvTypeRef && targetIface){
                recordRequiredHeader(targetIface->requiredHeader);
                targetCallable = m_symbols.findInterfaceMethod(*recvTypeRef, mName, &callArgCount, 0u, argTypeHints, argIsMutHints);
                if(targetCallable)
                    recordRequiredHeader(targetCallable->requiredHeader);
                if(!targetCallable && !builtinRecvInfo){
                    reportError(errors, expr.span, "unknown method on interface");
                    ok = false;
                }
                else if(recvIsConst && ((targetCallable && !targetCallable->isConst) || (builtinRecvInfo && builtinRecvInfo->isMutating))){
                    reportError(errors, expr.span, "cannot call non-'const' method on 'in' or 'const' interface receiver");
                    ok = false;
                }
            }
            else if(const TemplateParamDecl* tp = FindTemplateParam(ownerClass, &method, objType)){
                for(const TypeRef* boundRef : tp->interfaceBounds){
                    if(!boundRef)
                        continue;
                    if(MethodDecl* boundMethod = m_symbols.findInterfaceMethod(*boundRef, mName, &callArgCount, 0u, argTypeHints, argIsMutHints)){
                        targetCallable = boundMethod;
                        break;
                    }
                }
                if(!targetCallable){
                    reportError(errors, expr.span, "method call on template parameter requires a matching interface bound ('<T : IInterface>')");
                    ok = false;
                }
                else if(recvIsConst && !targetCallable->isConst){
                    reportError(errors, expr.span, "cannot call non-'const' method on 'in' or 'const' bounded template parameter");
                    ok = false;
                }
            }
            else if(
                m_symbols.isNonThreadSafeContainer(objType)
                && m_parallelDepth > 0u
                && (isMutatingContainerOp || (!builtinRecvInfo && !targetBuiltinMemberInfo && !(invokedFuncType && invokedFuncType->isFuncType) && !recvIsConst))
            ){
                if(!isTaskLocalIdentifierExpr(*expr.lhs->lhs, scope)){
                    reportError(errors, expr.span, "mutating non-thread-safe container inside 'parallel' or 'parallel_for' is prohibited; use Parallel* containers");
                    ok = false;
                }
            }
            const b8 isKnownCalleeMember = (targetCallable != nullptr)
                || (invokedFuncType && invokedFuncType->isFuncType)
                || (builtinRecvInfo != nullptr)
                || (targetBuiltinMemberInfo != nullptr)
                || (targetCls != nullptr)
                || (targetIface != nullptr)
                || (FindTemplateParam(ownerClass, &method, objType) != nullptr);
            if(isKnownCalleeMember)
                calleeSignatureKnown = true;

            const b8 isStringFamily = !isUserObjType && IsStringLikeType(objType);
            if(isStringFamily && specialMethod == SpecialMethodKind::Substr){
                if(callArgCount > 2u){
                    reportError(errors, expr.span, "'substr' accepts at most 2 arguments");
                    ok = false;
                }
                if(SymbolTable::IsArenaBackedContainer(objType))
                    expr.isStringSubstr = true;
                if(isMutationTarget){
                    reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
                    ok = false;
                }
            }
            else if(!isUserObjType && mName == "swap" && callArgCount == 1u && SymbolTable::IsArenaBackedContainer(objType)){
                expr.useAdhdSwap = true;
            }
            else if(!isUserObjType && specialMethod == SpecialMethodKind::UnwrapValue && recvTypeRef && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type){
                if(IsOptionalOrExpectedGenericType(objType)){
                    const TypeRef* element = recvTypeRef->templateArgs[0].type;
                    const ParamPassingMode::Enum refMode = m_symbols.resolveRefMode(element);
                    if(refMode != ParamPassingMode::None){
                        expr.derefNotNull = true;
                        if(isMutationTarget && refMode == ParamPassingMode::In){
                            reportError(errors, expr.span, "cannot mutate 'in' parameter or read-only borrow");
                            ok = false;
                        }
                    }
                    else if(SymbolTable::IsSimdRegisterVectorType(m_symbols.resolveBaseTypeName(element->name)))
                        expr.unwrapSimdResultValue = true;
                }
            }
            else if(!isUserObjType && objType == "Array"){
                if(mName == "size" || mName == "empty" || mName == "front" || mName == "back"){
                    if(callArgCount != 0u){
                        reportError(errors, expr.span, "Array method takes no arguments");
                        ok = false;
                    }
                }
                else if(mName == "at" || mName == "fill"){
                    if(callArgCount != 1u){
                        reportError(errors, expr.span, "Array method expects 1 argument");
                        ok = false;
                    }
                }
            }
            else if(!isUserObjType && IsStringByteAccessorMethod(objType, mName)){
                if(callArgCount != 0u){
                    reportError(errors, expr.span, "'front' and 'back' do not accept arguments");
                    ok = false;
                }
                if(isMutationTarget){
                    if(!HasMutableStringElements(objType)){
                        reportError(errors, expr.span, "cannot mutate elements of 'StringView' or 'CompactString'");
                        ok = false;
                    }
                    else{
                        expr.isStringByteMutRef = true;
                    }
                }
                else{
                    expr.isStringByteRead = true;
                }
            }

            if(isMutatingContainerOp && expr.lhs->lhs && isConstGpuHandleFieldExpr(ownerClass, method, *expr.lhs->lhs, scope)){
                reportError(errors, expr.span, "cannot call mutating method on a 'const' GPU handle field");
                ok = false;
            }
            if(
                (targetCallable && !targetCallable->isConst)
                || isMutatingContainerOp
                || expr.isStringByteMutRef
                || (isMutationTarget && builtinRecvInfo && builtinRecvInfo->returnTypeName.empty())
                || (!isKnownCalleeMember && !recvIsConst && isPotentiallyMutableLvalueExpr(ownerClass, method, *expr.lhs->lhs, scope))
            ){
                const b8 savedDeref = expr.lhs->lhs->derefNotNull;
                if(!checkExpr(ownerClass, scope, true, method, *expr.lhs->lhs, errors))
                    ok = false;
                expr.lhs->lhs->derefNotNull = savedDeref;
            }
        }
        else if(expr.lhs->kind == ExprKind::Lambda){
            tempInlineLambdaVar.lambdaExpr = expr.lhs;
            tempInlineLambdaVar.declaredParallelDepth = m_parallelDepth;
            localCallable = &tempInlineLambdaVar;
            calleeSignatureKnown = true;
        }
        else if(
            expr.lhs->kind == ExprKind::ScopeAccess
            && !expr.lhs->lhs
            && expr.lhs->text.empty()
            && expr.lhs->scopeChain.size() >= 2u
        ){
            const usize scSize = expr.lhs->scopeChain.size();
            const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.lhs->scopeChain.data(), scSize - 2u), expr.lhs->hasLeadingScope, m_arena);
            const MStringView targetName = expr.lhs->scopeChain[scSize - 2u];
            const MStringView memberName = expr.lhs->scopeChain[scSize - 1u];
            const b8 allowedScope = !qual.empty() || isUnshadowedTypeScopeAccess(scope, targetName);
            if(const GpuVariantScopeCallMatch variantMatch = allowedScope ? resolveGpuVariantScopeCall(qual, targetName, memberName) : GpuVariantScopeCallMatch{}){
                const GpuVariantTargetInfo* const vt = variantMatch.target;
                const GpuVariantStageInfo* const st = variantMatch.stage;
                const Span<const EnumDecl* const> expectedAxes = st
                    ? Span<const EnumDecl* const>(st->sortedAxisEnums.data(), st->sortedAxisEnums.size())
                    : Span<const EnumDecl* const>(vt->sortedAxisEnums.data(), vt->sortedAxisEnums.size());
                recordRequiredHeader(vt->requiredHeader);
                recordBuiltinTypeHeader(variantMatch.overflow() ? MStringView("GpuVariantString") : BuiltinTypeSemantics::StringViewTypeName());
                expr.lhs->resolvedCppNamespace = vt->cppNamespace;
                expr.lhs->resolvedCppExportName = JoinScopedCppName(m_arena, vt->cppStructQualName, memberName);
                expr.isBuiltinCall = true;
                calleeSignatureKnown = true;
                if(!st && expectedAxes.empty()){
                    ok = false;
                }
                else if(expr.arguments.size() != expectedAxes.size()){
                    reportError(errors, expr.span, "wrong number of variant axis enum arguments in 'VariantName' call");
                    ok = false;
                }
                for(usize ai = 0u; ai < expr.arguments.size(); ++ai){
                    if(!expr.arguments[ai])
                        continue;
                    if(ai < expectedAxes.size() && expectedAxes[ai]){
                        const MStringView argBase = inferExprBaseType(ownerClass, &method, *expr.arguments[ai], scope);
                        if(!argBase.empty() && argBase != expectedAxes[ai]->name){
                            MString msg("variant axis argument mismatch; expected '", m_arena);
                            msg.append(expectedAxes[ai]->name.data(), expectedAxes[ai]->name.size()).push_back('\'');
                            reportError(errors, expr.arguments[ai]->span, MStringView(msg.data(), msg.size()));
                            ok = false;
                        }
                    }
                }
            }
            else if(
                const ClassDecl* ctorCls = allowedScope
                    ? m_symbols.findClassQualified(qual, JoinScopedCppName(m_arena, targetName, memberName))
                    : nullptr;
                ctorCls != nullptr
            ){
                recordRequiredHeader(ctorCls->requiredHeader);
                targetOwnerCls = ctorCls;
                calleeSignatureKnown = true;
                expr.lhs->resolvedCppNamespace = ctorCls->cppNamespace;
                if(!ctorCls->cppExportName.empty())
                    expr.lhs->resolvedCppExportName = ctorCls->cppExportName;
                if(!ctorCls->templateParams.empty() || !expr.lhs->callTemplateArgs.empty()){
                    if(!checkTemplateArgBounds(ctorCls->templateParams, expr.lhs->callTemplateArgs, ownerClass, &method, expr.span, errors))
                        ok = false;
                    if(!checkTemplateArgTypes(expr.lhs->callTemplateArgs, ownerClass, &method, expr.span, errors))
                        ok = false;
                }
                if(ctorCls->isGpuSpecConstants && callArgCount != 0u){
                    reportError(errors, expr.span, "'SpecConstants()' expects 0 arguments");
                    ok = false;
                }
            }
            else if(
                const ClassDecl* scopedCls = allowedScope
                    ? m_symbols.findClassQualified(qual, qual.empty() ? m_symbols.resolveBaseTypeName(targetName) : targetName)
                    : nullptr;
                scopedCls != nullptr
            ){
                targetOwnerCls = scopedCls;
                targetCallable = m_symbols.findClassMethod(*scopedCls, memberName, &callArgCount, false, !m_symbols.canAccessPrivateMembers(*scopedCls, ownerClass), argTypeHints, argIsMutHints, true);
                recordRequiredHeader(scopedCls->requiredHeader);
                if(targetCallable){
                    if(!m_symbols.canAccessMember(*scopedCls, ownerClass, targetCallable->declaringClass, targetCallable->access)){
                        reportError(errors, expr.span, "cannot call 'private' or 'protected' method outside of its declaring class");
                        ok = false;
                    }
                    recordRequiredHeader(targetCallable->requiredHeader);
                    expr.lhs->resolvedCppNamespace = !targetCallable->cppNamespace.empty() ? targetCallable->cppNamespace : scopedCls->cppNamespace;
                    if(!targetCallable->cppExportName.empty()){
                        if(targetCallable->cppExportName.find(ContractSemantics::s_CppScopeSeparator) != MStringView::npos || scopedCls->cppExportName.empty())
                            expr.lhs->resolvedCppExportName = targetCallable->cppExportName;
                        else
                            expr.lhs->resolvedCppExportName = JoinScopedCppName(m_arena, scopedCls->cppExportName, targetCallable->cppExportName);
                    }
                    else if(!scopedCls->cppExportName.empty()){
                        expr.lhs->resolvedCppExportName = JoinScopedCppName(m_arena, scopedCls->cppExportName, targetCallable->name);
                    }
                    else if(!qual.empty()){
                        const MStringView effNs = scopedCls->isImported ? scopedCls->cppNamespace : m_symbols.unitCppNamespace();
                        MString fq(m_arena);
                        if(!effNs.empty()){
                            fq.append("::");
                            fq.append(effNs.data(), effNs.size());
                            fq.append("::");
                        }
                        fq.append(scopedCls->name.data(), scopedCls->name.size());
                        fq.append("::");
                        fq.append(targetCallable->name.data(), targetCallable->name.size());
                        expr.lhs->resolvedCppExportName = InternArenaString(m_arena, MStringView(fq.data(), fq.size()));
                    }
                    calleeSignatureKnown = true;
                }
                else if(const FieldDecl* staticField = SymbolTable::FindClassField(*scopedCls, memberName); staticField && staticField->isStatic){
                    if(!m_symbols.canAccessMember(*scopedCls, ownerClass, staticField->declaringClass, staticField->access)){
                        reportError(errors, expr.span, "cannot access 'private' or 'protected' field outside of its declaring class");
                        ok = false;
                    }
                    if(!scopedCls->cppExportName.empty()){
                        expr.lhs->resolvedCppExportName = JoinScopedCppName(m_arena, scopedCls->cppExportName, staticField->name);
                    }
                    else if(!qual.empty()){
                        const MStringView effNs = scopedCls->isImported ? scopedCls->cppNamespace : m_symbols.unitCppNamespace();
                        MString fq(m_arena);
                        if(!effNs.empty()){
                            fq.append("::");
                            fq.append(effNs.data(), effNs.size());
                            fq.append("::");
                        }
                        fq.append(scopedCls->name.data(), scopedCls->name.size());
                        fq.append("::");
                        fq.append(staticField->name.data(), staticField->name.size());
                        expr.lhs->resolvedCppExportName = InternArenaString(m_arena, MStringView(fq.data(), fq.size()));
                    }
                    invokedFuncType = m_symbols.unwrapTypeAlias(staticField->type);
                    calleeSignatureKnown = (invokedFuncType && invokedFuncType->isFuncType);
                    if(staticField->type && (!invokedFuncType || !invokedFuncType->isFuncType) && !FindTemplateParam(ownerClass, &method, staticField->type->name)){
                        reportError(errors, expr.span, "class static member is not a callable function");
                        ok = false;
                    }
                }
            }
            else if(
                qual.empty()
                && isUnshadowedTypeScopeAccess(scope, targetName)
                && !m_symbols.hasTypeSymbol(targetName)
                && FindBuiltinScopedFunction(targetName, memberName) != nullptr
            ){
                const BuiltinFunctionInfo* fnInfo = FindBuiltinScopedFunction(targetName, memberName);
                recordBuiltinTypeHeader(targetName);
                recordRequiredHeader(fnInfo->requiredHeader);
                const b8 badArity = isBuiltinFnArityInvalid(*fnInfo);
                applyBuiltinFunctionCall(*fnInfo, fnInfo->adhdName, badArity);
                if(targetName == "CoopVec"){
                    if(expr.lhs->callTemplateArgs.size() != 2u || !expr.lhs->callTemplateArgs[0].type
                        || !NormalizeConstantTemplateArg(expr.lhs->callTemplateArgs[1], m_arena, ownerClass, &method, m_symbols)){
                        reportError(errors, expr.span, "'CoopVec<T, N>::*' requires scalar type 'T' and positive integer dimension 'N'");
                        ok = false;
                    }
                    else if(!checkTemplateArgTypes(expr.lhs->callTemplateArgs, ownerClass, &method, expr.span, errors, false)){
                        ok = false;
                    }
                }
                calleeSignatureKnown = expr.isBuiltinCall;
            }
            else{
                const TypeRef* lhsTypeRef = inferExprTypeRef(ownerClass, &method, *expr.lhs, scope);
                invokedFuncType = m_symbols.unwrapTypeAlias(lhsTypeRef);
                calleeSignatureKnown = (invokedFuncType && invokedFuncType->isFuncType);
            }
        }
        else{
            const TypeRef* lhsTypeRef = inferExprTypeRef(ownerClass, &method, *expr.lhs, scope);
            invokedFuncType = m_symbols.unwrapTypeAlias(lhsTypeRef);
            calleeSignatureKnown = (invokedFuncType && invokedFuncType->isFuncType);
        }
    }
    if(!calleeSignatureKnown && expr.lhs && (expr.lhs->kind == ExprKind::Identifier || expr.lhs->kind == ExprKind::ScopeAccess)){
        const MStringView name = expr.lhs->scopeChain.empty() ? expr.lhs->text : expr.lhs->scopeChain.back();
        if(name.starts_with("Vector")){
            MString msg(m_arena);
            if(__hidden_adhd_type_checker_call::DescribeRetiredSimdCall(name, msg)){
                reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
                return false;
            }
        }
    }
    if(m_parallelDepth > 0u && localCallable && localCallable->lambdaExpr && localCallable->lambdaExpr->hasMutContainerCapture && localCallable->declaredParallelDepth < m_parallelDepth){
        reportError(errors, expr.span, "calling lambda that captures outer non-thread-safe container as 'mut' inside 'parallel' or 'parallel_for' is prohibited");
        ok = false;
    }

    const TypeRef* callReturnType = nullptr;
    if(targetCallable && !targetCallable->isConstructor){
        expr.resolvedCallee = targetCallable;
        const TypeRef* mutableRetType = targetCallable->returnType;
        if(targetOwnerCls)
            mutableRetType = m_symbols.substituteTypeParams(mutableRetType, targetOwnerCls->templateParams, recvTypeRef);
        if(mutableRetType && !targetCallable->templateParams.empty() && !expr.callTemplateArgs.empty())
            mutableRetType = m_symbols.substituteTypeParams(*mutableRetType, targetCallable->templateParams, expr.callTemplateArgs);
        callReturnType = mutableRetType;
    }
    else if(invokedFuncType && invokedFuncType->isFuncType){
        expr.isFuncInvocation = true;
        callReturnType = invokedFuncType->funcReturnType;
    }
    else if(localCallable && localCallable->lambdaExpr){
        expr.isFuncInvocation = true;
        callReturnType = localCallable->lambdaExpr->lambdaReturnType;
    }
    else if(localCallable && localCallable->callableFunction){
        expr.isFuncInvocation = true;
        callReturnType = localCallable->callableFunction->returnType;
    }

    if(callReturnType){
        recordBuiltinTypeHeader(callReturnType->name);
        if(const TypeRef* unwrappedRet = m_symbols.unwrapTypeAlias(callReturnType))
            recordBuiltinTypeHeader(unwrappedRet->name);
    }

    if(targetCallable && targetCallable->returnsFromOwnerArena && expr.lhs){
        expr.returnsFromThisArena = expr.lhs->kind == ExprKind::ThisMember;
        if(ownerClass && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->kind == ExprKind::ThisMember){
            const FieldDecl* receiver = SymbolTable::FindClassField(*ownerClass, expr.lhs->lhs->text);
            expr.returnsFromThisArena = receiver && receiver->type && m_symbols.resolveRefMode(receiver->type) == ParamPassingMode::None;
        }
    }
    if(targetCallable && !targetCallable->isConstructor && targetCallable->injectsCallerArena){
        injectActiveArena();
    }
    else if(invokedFuncType && invokedFuncType->isFuncType && invokedFuncType->funcReturnType && m_symbols.resolveRefMode(invokedFuncType->funcReturnType) == ParamPassingMode::None && TypeLayoutAnalyzer(m_symbols).requiresMotherArena(*invokedFuncType->funcReturnType)){
        injectActiveArena();
    }
    else if(localCallable && localCallable->lambdaExpr && localCallable->lambdaExpr->lambdaInjectsCallerArena){
        injectActiveArena();
    }

    const ParamPassingMode::Enum callRetRefMode = m_symbols.resolveRefMode(callReturnType);

    if(isMutationTarget){
        const b8 isCtorOrTypeConstruction = (targetCallable && targetCallable->isConstructor && expr.lhs && expr.lhs->kind == ExprKind::Identifier)
            || (!targetCallable && !localCallable && expr.lhs && expr.lhs->kind == ExprKind::Identifier
                && isConstructibleTypeName(expr.lhs->text, m_symbols.resolveBaseTypeName(expr.lhs->text)));
        const BuiltinFunctionInfo* builtinFn = (expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::Identifier)
            ? FindBuiltinFunction(expr.lhs->text)
            : nullptr;
        const b8 isBuiltinFnRefReturn = (builtinFn && builtinFn->returnsReference);
        if(isCtorOrTypeConstruction || (expr.isBuiltinCall && !isBuiltinFnRefReturn)){
            reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
            ok = false;
        }
        else if(targetBuiltinRecvInfo && targetBuiltinRecvInfo->returnsReference && expr.lhs && expr.lhs->lhs && BorrowLifetimeAnalyzer(*this).isTemporaryOwnerExpr(ownerClass, &method, *expr.lhs->lhs, scope)){
            reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
            ok = false;
        }
        else if(
            targetBuiltinMemberInfo
            && FindSpecialMethodSemantics(targetBuiltinMemberInfo->methodName) == SpecialMethodKind::Deref
            && IsSmartPointerDerefType(targetBuiltinRecvObjType)
            && expr.lhs
            && expr.lhs->lhs
            && BorrowLifetimeAnalyzer(*this).isTemporaryOwnerExpr(ownerClass, &method, *expr.lhs->lhs, scope)
        ){
            reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
            ok = false;
        }
        else if(callReturnType){
            if(callRetRefMode == ParamPassingMode::In){
                reportError(errors, expr.span, "cannot mutate 'in' parameter or read-only borrow");
                ok = false;
            }
            else if(callRetRefMode == ParamPassingMode::None){
                reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
                ok = false;
            }
        }
    }

    if(!expr.callTemplateArgs.empty()){
        if(targetCallable && !targetCallable->isConstructor){
            if(!checkTemplateArgBounds(targetCallable->templateParams, expr.callTemplateArgs, ownerClass, &method, expr.span, errors))
                ok = false;
        }
        else if(expr.lhs && expr.lhs->kind == ExprKind::Identifier){
            if(const ClassDecl* targetCls = m_symbols.findClass(expr.lhs->text)){
                if(!checkTemplateArgBounds(targetCls->templateParams, expr.callTemplateArgs, ownerClass, &method, expr.span, errors))
                    ok = false;
            }
            else if(const TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(expr.lhs->text)){
                if(!checkTemplateArgBounds(aliasDecl->templateParams, expr.callTemplateArgs, ownerClass, &method, expr.span, errors))
                    ok = false;
            }
        }
    }
    b8 allowFirstVoidCallArg = false;
    if(!targetCallable && !localCallable && expr.lhs && expr.lhs->kind == ExprKind::Identifier){
        const MStringView baseCallee = m_symbols.resolveBaseTypeName(expr.lhs->text);
        if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(baseCallee); genericInfo && genericInfo->inlineLayoutKind == InlineLayoutKind::Expected)
            allowFirstVoidCallArg = true;
    }
    if(!checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, allowFirstVoidCallArg))
        ok = false;

    if(!CallableArgumentChecker(*this).check(
        ownerClass,
        scope,
        targetCallable,
        targetOwnerCls,
        recvTypeRef,
        builtinReceiverSignature,
        builtinReceiverIsConst,
        calleeSignatureKnown,
        expr.callTemplateArgs,
        invokedFuncType,
        localCallable,
        calledMemberName,
        method,
        expr.arguments,
        errors,
        targetBuiltinRecvInfo
    )){
        ok = false;
    }

    if(targetBuiltinRecvInfo && (targetBuiltinRecvObjType == "PointStream" || targetBuiltinRecvObjType == "LineStream" || targetBuiltinRecvObjType == "TriangleStream")){
        if(targetBuiltinRecvInfo->methodName == "RestartStrip"){
            if(expr.arguments.size() != 0u){
                reportError(errors, expr.span, "'RestartStrip' takes no arguments");
                ok = false;
            }
        }
        else if(targetBuiltinRecvInfo->methodName == "Append"){
            if(expr.arguments.size() != 1u || !expr.arguments[0]){
                reportError(errors, expr.span, "'Append' expects exactly 1 vertex element argument");
                ok = false;
            }
            else if(recvTypeRef && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type){
                const TypeRef* expectedElem = recvTypeRef->templateArgs[0].type;
                const TypeRef* argType = inferExprTypeRef(ownerClass, &method, *expr.arguments[0], scope);
                if(!argType)
                    argType = expr.arguments[0]->cachedTypeRef;
                const TypeRef* expUnw = m_symbols.unwrapTypeAlias(expectedElem);
                const TypeRef* expEff = expUnw ? expUnw : expectedElem;
                const b8 expIsTmplParam = FindTemplateParam(ownerClass, &method, expEff->name) != nullptr;
                if(argType && !expIsTmplParam){
                    const TypeRef* argUnw = m_symbols.unwrapTypeAlias(argType);
                    const TypeRef* argEff = argUnw ? argUnw : argType;
                    if(FindTemplateParam(ownerClass, &method, argEff->name) == nullptr
                        && !TypeComparator(m_symbols).areEquivalent(expEff, argEff))
                    {
                        reportError(errors, expr.arguments[0]->span, "'Append' argument type does not match stream element type");
                        ok = false;
                    }
                }
            }
        }
    }

    if(expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::Identifier && expr.lhs->text == "DispatchMesh" && expr.arguments.size() == 4u && expr.arguments[3]){
        Expr& payloadArg = *expr.arguments[3];
        const TypeRef* payloadType = inferExprTypeRef(ownerClass, &method, payloadArg, scope);
        if(!payloadType)
            payloadType = payloadArg.cachedTypeRef;
        if(payloadType && !payloadArg.cachedTypeRef)
            payloadArg.cachedTypeRef = payloadType;
        if(payloadType){
            const TypeRef* payloadUnwrapped = m_symbols.unwrapTypeAlias(payloadType);
            const TypeRef& payloadEff = payloadUnwrapped ? *payloadUnwrapped : *payloadType;
            const b8 isTemplateDependent = FindTemplateParam(ownerClass, &method, payloadEff.name) != nullptr;
            if(!isTemplateDependent){
                const MStringView payloadBase = m_symbols.resolveBaseTypeName(payloadEff.name);
                const ClassDecl* payloadCls = !BuiltinTypeSemantics::IsGpuHandleType(payloadBase)
                    ? m_symbols.findClass(payloadBase)
                    : nullptr;
                if(!payloadCls || payloadCls->isExtern || payloadCls->isGpuPipeline || payloadCls->isAbstract){
                    reportError(errors, payloadArg.span, "'DispatchMesh' payload argument must be a user-defined GPU struct class");
                    ok = false;
                }
                else{
                    MStringView payloadErr;
                    if(!GpuPartitionAnalyzer::IsGpuPushConstantPassableType(payloadEff, m_symbols, payloadErr, 0u)){
                        reportError(errors, payloadArg.span, payloadErr);
                        ok = false;
                    }
                }
            }
        }
        else{
            reportError(errors, payloadArg.span, "'DispatchMesh' payload argument must be a user-defined GPU struct class");
            ok = false;
        }
    }

    if(expr.isBuiltinCall && expr.lhs){
        const auto cacheRtArgType = [&](Expr& rtArg) -> void{
            const TypeRef* t = inferExprTypeRef(ownerClass, &method, rtArg, scope);
            if(!t)
                t = rtArg.cachedTypeRef;
            if(t && !rtArg.cachedTypeRef)
                rtArg.cachedTypeRef = t;
        };
        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView fn = expr.lhs->text;
            if(fn == "TraceRay" && expr.arguments.size() == 8u && expr.arguments[7])
                cacheRtArgType(*expr.arguments[7]);
            else if(fn == "CallShader" && expr.arguments.size() == 2u && expr.arguments[1])
                cacheRtArgType(*expr.arguments[1]);
            else if(fn == "ReportHit" && expr.arguments.size() == 3u && expr.arguments[2])
                cacheRtArgType(*expr.arguments[2]);
        }
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u && expr.lhs->scopeChain[0] == "HitObject"){
            const MStringView memberName = expr.lhs->scopeChain[1];
            if(memberName == "TraceRay" && expr.arguments.size() == 8u && expr.arguments[7])
                cacheRtArgType(*expr.arguments[7]);
            else if(memberName == "Invoke" && expr.arguments.size() == 3u && expr.arguments[2])
                cacheRtArgType(*expr.arguments[2]);
        }
    }

    if(!targetCallable && !localCallable && expr.lhs && expr.lhs->kind == ExprKind::Identifier && expr.arguments.size() == 1u && expr.arguments[0]){
        const MStringView baseCallee = m_symbols.resolveBaseTypeName(expr.lhs->text);
        if(IsOptionalOrExpectedGenericType(baseCallee)){
            TypeRef target(m_arena);
            target.name = expr.lhs->text;
            target.templateArgs = expr.callTemplateArgs;
            if(wrappedReferenceType(&target)){
                if(!checkWrappedReferenceArgument(ownerClass, method, target, *expr.arguments[0], scope, errors))
                    ok = false;
            }
            else if(SymbolTable::IsSimdRegisterVectorType(expr.arguments[0]->resolvedSimdType))
                expr.arguments[0]->wrapInSimdResult = true;
        }
    }

    if(targetCallable && expr.callTemplateArgs.empty() && !targetCallable->templateParams.empty())
        CallableTemplateDeduction(*this).deduce(ownerClass, &method, *targetCallable, expr.arguments, scope, expr.deducedTemplateArgs);

    if(m_hasGpuForTemplates && targetCallable && !targetCallable->isExtern
        && (!targetCallable->templateParams.empty() || (targetOwnerCls && !targetOwnerCls->templateParams.empty())))
    {
        const b8 isDependent = !method.templateParams.empty() || (ownerClass && !ownerClass->templateParams.empty());
        m_gpuForCalls.push_back(GpuForCall{
            isDependent ? &method : nullptr, ownerClass, targetCallable, targetOwnerCls ? m_symbols.findClass(targetOwnerCls->name) : nullptr, recvTypeRef, &expr
        });
    }

    return ok;
}

b8 TypeChecker::checkGpuLoadMaterialCall(
    ClassDecl* ownerClass,
    const Span<ScopedVarInfo> scope,
    const b8 isMutationTarget,
    MethodDecl& method,
    Expr& expr,
    MVector<ParseError>& errors
){
    expr.isBuiltinCall = true;
    expr.gpuKernelCallKind = Expr::GpuKernelCallKind::LoadMaterial;
    expr.isGpuGraphLaunch = false;
    expr.resolvedGpuKernel = nullptr;
    expr.resolvedGpuPipeline = nullptr;
    expr.resolvedMaterialInterface = nullptr;

    b8 ok = true;
    if(isMutationTarget){
        reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
        ok = false;
    }

    if(expr.callTemplateArgs.size() != 1u || !expr.callTemplateArgs[0].type){
        reportError(errors, expr.span, "'GpuLoadMaterial<MaterialInterface>(...)' requires exactly 1 material interface type argument");
        return false;
    }

    const TypeRef* unwrappedIface = m_symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
    const MStringView ifaceBase = m_symbols.resolveBaseTypeName(unwrappedIface ? unwrappedIface->name : expr.callTemplateArgs[0].type->name);
    ClassDecl* ifaceClass = m_symbols.findClass(ifaceBase);
    if(!ifaceClass || !ifaceClass->isMaterialInterface || (unwrappedIface && !unwrappedIface->templateArgs.empty())){
        reportError(errors, expr.callTemplateArgs[0].type->span, "'GpuLoadMaterial<T>' type argument must name a material interface: a plain, non-generic class containing only public '[material_constant]' or '[material_mutable]' block fields without initializers");
        return false;
    }

    ExtractedMaterialInterface extracted(m_arena);
    if(!MaterialMetadataExtractor::ExtractInterface(*ifaceClass, m_symbols, m_arena, extracted, errors))
        return false;

    if(expr.arguments.empty() || expr.arguments.size() > 2u){
        reportError(errors, expr.span, "'GpuLoadMaterial' expects 1 or 2 arguments: (material) or (material, instance)");
        return false;
    }
    if(expr.arguments.size() == 2u && !extracted.hasMutableBlocks){
        reportError(errors, expr.span, "'GpuLoadMaterial<...>(material, instance)' 2-argument form requires a material interface with at least one '[material_mutable]' block");
        ok = false;
    }

    for(Expr* arg : expr.arguments){
        if(!arg || !checkExpr(ownerClass, scope, false, method, *arg, errors))
            ok = false;
    }

    MaterialMetadataExtractor::ResolvedMaterialBindings bindings;
    MStringView bindErr;
    if(!MaterialMetadataExtractor::ResolveMaterialBindings(m_symbols, bindings, &bindErr)){
        reportError(errors, expr.span, bindErr);
        return false;
    }

    if(!expr.arguments.empty() && expr.arguments[0]){
        const MStringView arg0Base = inferExprBaseType(ownerClass, &method, *expr.arguments[0], scope);
        if(arg0Base != bindings.contextClass->name){
            MString msg("'GpuLoadMaterial' first argument must have '[material_context]' type '", m_arena);
            msg.append(bindings.contextClass->name.data(), bindings.contextClass->name.size()).push_back('\'');
            reportError(errors, expr.arguments[0]->span, MStringView(msg.data(), msg.size()));
            ok = false;
        }
    }
    if(expr.arguments.size() == 2u && expr.arguments[1]){
        if(!bindings.instanceClass){
            reportError(errors, expr.span, "'GpuLoadMaterial<...>(material, instance)' requires a '[material_instance]' class declaration in scope");
            ok = false;
        }
        else{
            const MStringView arg1Base = inferExprBaseType(ownerClass, &method, *expr.arguments[1], scope);
            if(arg1Base != bindings.instanceClass->name){
                MString msg("'GpuLoadMaterial' second argument must have '[material_instance]' type '", m_arena);
                msg.append(bindings.instanceClass->name.data(), bindings.instanceClass->name.size()).push_back('\'');
                reportError(errors, expr.arguments[1]->span, MStringView(msg.data(), msg.size()));
                ok = false;
            }
        }
    }

    for(const ExtractedMaterialBlock& blk : extracted.blocks){
        for(const ExtractedMaterialField& field : blk.fields){
            b8 ambiguous = false;
            MethodDecl* loader = MaterialMetadataExtractor::FindMaterialFieldLoader(m_symbols, bindings, blk.blockClass, field.fieldType, &ambiguous);
            if(!loader){
                MString msg(ambiguous ? "'GpuLoadMaterial' found ambiguous field loaders for '" : "'GpuLoadMaterial' requires a matching field loader for '", m_arena);
                msg.append(blk.name.data(), blk.name.size()).push_back('.');
                msg.append(field.name.data(), field.name.size()).push_back('\'');
                reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
                ok = false;
                break;
            }
            loader->isMaterialLoader = true;
        }
    }
    if(extracted.hasMutableBlocks && expr.arguments.size() == 1u){
        if(!bindings.instanceLoader){
            reportError(errors, expr.span, bindings.ambiguousInstanceLoader
                ? "'GpuLoadMaterial' found ambiguous instance loaders for '[material_context]' to '[material_instance]'"
                : "'GpuLoadMaterial' 1-argument mutable load requires a function returning '[material_instance]' from '[material_context]'");
            ok = false;
        }
        else
            bindings.instanceLoader->isMaterialLoader = true;
    }

    expr.resolvedMaterialInterface = ifaceClass;
    return ok;
}

b8 TypeChecker::validateInterfaceDispatchTables(TranslationUnit& unit, MVector<ParseError>& errors){
    b8 ok = true;
    for(ResolvedInterfaceDispatchTable& table : unit.interfaceDispatchTables){
        const InterfaceDecl* iface = m_symbols.findInterface(table.interfaceName);
        if(!iface || !iface->templateParams.empty()){
            reportError(errors, SourceSpan{1u, 1u, 0u}, "interface dispatch table target must name a non-generic declared 'interface'");
            ok = false;
            continue;
        }
        table.iface = iface;

        TypeRef ifaceRef(m_arena);
        ifaceRef.name = iface->name;

        HashSet<u32, MetaArena> seenDispatchIds(m_arena);
        for(const ResolvedInterfaceDispatchEntry& entry : table.entries){
            if(!seenDispatchIds.insert(entry.dispatchId).second){
                reportError(errors, entry.implClass ? entry.implClass->span : iface->span, "duplicate dispatch ID in interface dispatch table");
                ok = false;
            }
            const ClassDecl* cls = entry.implClass;
            if(!cls || cls->isAbstract || !cls->templateParams.empty()){
                reportError(errors, cls ? cls->span : iface->span, "interface dispatch implementation must be a concrete non-generic class");
                ok = false;
                continue;
            }
            TypeRef clsRef(m_arena);
            clsRef.name = cls->name;
            if(!classImplementsInterface(*cls, &clsRef, ifaceRef)){
                reportError(errors, cls->span, "class in interface dispatch table does not implement the target interface");
                ok = false;
            }
            else{
                MVector<const MethodDecl*> matchedOverrideImpls(m_arena);
                if(!validateClassImplementsInterfaceMethods(*cls, ifaceRef, "class in interface dispatch table does not implement required interface method", matchedOverrideImpls, errors))
                    ok = false;
            }
            if(!__hidden_adhd_type_checker_call::HasPublicDefaultConstructor(*cls)){
                reportError(errors, cls->span, "class in interface dispatch table must be default-constructible");
                ok = false;
            }
        }
    }
    return ok;
}

b8 TypeChecker::checkGpuDispatchInterfaceCall(
    ClassDecl* ownerClass,
    const Span<ScopedVarInfo> scope,
    const b8 isMutationTarget,
    MethodDecl& method,
    Expr& expr,
    MVector<ParseError>& errors
){
    expr.isBuiltinCall = true;
    expr.gpuKernelCallKind = Expr::GpuKernelCallKind::DispatchInterface;
    expr.isGpuGraphLaunch = false;
    expr.resolvedDispatchInterface = nullptr;
    expr.resolvedDispatchImplClass = nullptr;
    expr.resolvedCallee = nullptr;

    b8 ok = true;
    if(isMutationTarget){
        reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
        ok = false;
    }

    Expr* memberExpr = expr.lhs;
    Expr* innerCall = memberExpr ? memberExpr->lhs : nullptr;
    if(!memberExpr || !innerCall || memberExpr->text.empty()){
        reportError(errors, expr.span, "invalid 'GpuDispatchInterface' call syntax");
        return false;
    }

    if(innerCall->callTemplateArgs.size() != 1u || !innerCall->callTemplateArgs[0].type){
        reportError(errors, innerCall->span, "'GpuDispatchInterface<IInterface>(dispatchId, fallback)' requires exactly 1 non-generic 'interface' type argument");
        return false;
    }

    const TypeRef* unwrappedIface = m_symbols.unwrapTypeAlias(innerCall->callTemplateArgs[0].type);
    const MStringView ifaceBase = m_symbols.resolveBaseTypeName(unwrappedIface ? unwrappedIface->name : innerCall->callTemplateArgs[0].type->name);
    const InterfaceDecl* ifaceDecl = m_symbols.findInterface(ifaceBase);
    if(!ifaceDecl || (unwrappedIface && !unwrappedIface->templateArgs.empty()) || !ifaceDecl->templateParams.empty()){
        reportError(errors, innerCall->callTemplateArgs[0].type->span, "'GpuDispatchInterface<T>' type argument must name a non-generic declared 'interface'");
        return false;
    }
    recordRequiredHeader("<global/gpu_interface_dispatch.h>");
    if(m_activeUnit)
        m_activeUnit->usesGpuInterfaceDispatch = true;
    recordRequiredHeader(ifaceDecl->requiredHeader);

    const usize methodArgCount = expr.arguments.size();
    MVector<MStringView> argTypeHints(m_arena);
    MVector<u8> argIsMutHints(m_arena);
    buildCallArgHints(ownerClass, &method, expr.arguments, scope, argTypeHints, argIsMutHints);

    MethodDecl* targetMethod = m_symbols.findInterfaceMethod(
        unwrappedIface ? *unwrappedIface : *innerCall->callTemplateArgs[0].type,
        memberExpr->text,
        &methodArgCount,
        0u,
        argTypeHints,
        argIsMutHints
    );
    if(!targetMethod){
        reportError(errors, memberExpr->span, "unknown method on interface in 'GpuDispatchInterface'");
        return false;
    }
    recordRequiredHeader(targetMethod->requiredHeader);

    const b8 isVoidReturn = !targetMethod->returnType || targetMethod->returnType->name == BuiltinTypeSemantics::VoidTypeName();
    const usize argCount = innerCall->arguments.size();
    b8 isStateful = false;
    if(isVoidReturn){
        if(argCount == 3u){
            isStateful = true;
        }
        else if(argCount != 1u || !innerCall->arguments[0]){
            reportError(errors, innerCall->span, "'GpuDispatchInterface<IInterface>(dispatchId)' or '(dispatchId, stateBuf, byteOffset)' for 'void' methods expects 1 or 3 arguments");
            return false;
        }
    }
    else{
        if(argCount == 4u){
            isStateful = true;
        }
        else if(argCount != 2u || !innerCall->arguments[0] || !innerCall->arguments[1]){
            reportError(errors, innerCall->span, "'GpuDispatchInterface<IInterface>(dispatchId, fallback)' or '(dispatchId, stateBuf, byteOffset, fallback)' for value-returning methods expects 2 or 4 arguments");
            return false;
        }
    }

    if(!isStateful && !targetMethod->isConst){
        reportError(errors, memberExpr->span, "stateless 'GpuDispatchInterface' requires a 'const' interface method; pass a mutable state buffer for mutating methods");
        ok = false;
    }

    if(!checkExpr(ownerClass, scope, false, method, *innerCall->arguments[0], errors))
        ok = false;
    const MStringView idBase = inferExprBaseType(ownerClass, &method, *innerCall->arguments[0], scope);
    if(!idBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idBase) && FindTemplateParam(ownerClass, &method, idBase) == nullptr){
        reportError(errors, innerCall->arguments[0]->span, "'GpuDispatchInterface' dispatchId must be an integer scalar");
        ok = false;
    }

    expr.isGpuDispatchInterfaceStateful = isStateful;
    expr.isGpuDispatchInterfaceMutable = false;

    if(isStateful){
        Expr* stateBufArg = innerCall->arguments[1];
        Expr* byteOffsetArg = innerCall->arguments[2];
        const b8 needsMutState = !targetMethod->isConst;
        if(!stateBufArg || !checkExpr(ownerClass, scope, needsMutState, method, *stateBufArg, errors))
            ok = false;
        if(!byteOffsetArg || !checkExpr(ownerClass, scope, false, method, *byteOffsetArg, errors))
            ok = false;
        if(byteOffsetArg){
            const MStringView offBase = inferExprBaseType(ownerClass, &method, *byteOffsetArg, scope);
            if(!offBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(offBase) && FindTemplateParam(ownerClass, &method, offBase) == nullptr){
                reportError(errors, byteOffsetArg->span, "'GpuDispatchInterface' state byteOffset must be an integer scalar");
                ok = false;
            }
        }
        if(stateBufArg){
            const TypeRef* sbTypeRef = nullptr;
            const MStringView sbBase = inferExprBaseType(ownerClass, &method, *stateBufArg, scope, &sbTypeRef);
            const TypeRef* sbUnwrapped = sbTypeRef ? m_symbols.unwrapTypeAlias(sbTypeRef) : nullptr;
            const MStringView effSbBase = sbUnwrapped ? m_symbols.resolveBaseTypeName(sbUnwrapped->name) : sbBase;
            const b8 isRawRo = (effSbBase == "GpuRawBuffer");
            const b8 isRawRw = (effSbBase == "GpuRWRawBuffer");
            b8 isByteSeq = false;
            if(effSbBase == "Span" || DoesImplicitConversionPropagateFirstTypeArg(effSbBase, "Span")){
                const TypeRef* elemType = (sbUnwrapped && !sbUnwrapped->templateArgs.empty() && sbUnwrapped->templateArgs[0].type)
                    ? m_symbols.unwrapTypeAlias(sbUnwrapped->templateArgs[0].type)
                    : nullptr;
                const MStringView elemBase = elemType ? m_symbols.resolveBaseTypeName(elemType->name) : MStringView{};
                isByteSeq = (elemBase == BuiltinTypeSemantics::ByteScalarTypeName());
            }
            if(!isRawRo && !isRawRw && !isByteSeq){
                reportError(errors, stateBufArg->span, "'GpuDispatchInterface' stateBuf must be 'GpuRawBuffer', 'GpuRWRawBuffer', 'Span<u8>', or a contiguous 'u8' sequence");
                ok = false;
            }
            if(isRawRo || isRawRw)
                recordRequiredHeader("<global/gpu_span.h>");
            if(needsMutState){
                if(isRawRo){
                    reportError(errors, stateBufArg->span, "calling non-'const' method via 'GpuDispatchInterface' requires a mutable 'GpuRWRawBuffer', 'Span<u8>', or 'Vector<u8>' state buffer");
                    ok = false;
                }
                else if(isRawRw && isConstGpuHandleFieldExpr(ownerClass, method, *stateBufArg, scope)){
                    reportError(errors, stateBufArg->span, "cannot mutate interface state through a 'const' 'GpuRWRawBuffer' field");
                    ok = false;
                }
                expr.isGpuDispatchInterfaceMutable = true;
            }
        }
    }

    if(!isVoidReturn){
        Expr* fallbackArg = isStateful ? innerCall->arguments[3] : innerCall->arguments[1];
        if(!fallbackArg){
            reportError(errors, innerCall->span, "'GpuDispatchInterface' fallback argument is required");
            return false;
        }
        MethodDecl fallbackWrapper(m_arena);
        fallbackWrapper.name = targetMethod->name;
        fallbackWrapper.span = targetMethod->span;
        ParamDecl fbParam;
        fbParam.mode = ParamPassingMode::In;
        fbParam.type = targetMethod->returnType;
        fbParam.name = "__fallback";
        fbParam.span = fallbackArg->span;
        fallbackWrapper.params.push_back(fbParam);
        fallbackWrapper.minArgCount = 1u;

        MVector<Expr*> fbArgs(m_arena);
        fbArgs.push_back(fallbackArg);
        if(!CallableArgumentChecker(*this).check(
            ownerClass,
            scope,
            &fallbackWrapper,
            nullptr,
            nullptr,
            nullptr,
            true,
            true,
            {},
            nullptr,
            nullptr,
            memberExpr->text,
            method,
            fbArgs,
            errors
        ))
            ok = false;
    }

    if(!CallableArgumentChecker(*this).check(
        ownerClass,
        scope,
        targetMethod,
        nullptr,
        unwrappedIface ? unwrappedIface : innerCall->callTemplateArgs[0].type,
        nullptr,
        true,
        true,
        expr.callTemplateArgs,
        nullptr,
        nullptr,
        memberExpr->text,
        method,
        expr.arguments,
        errors
    ))
        ok = false;

    expr.resolvedDispatchInterface = ifaceDecl;
    expr.resolvedCallee = targetMethod;
    expr.cachedTypeRef = targetMethod->returnType;
    expr.hasCachedTypeRef = true;
    return ok;
}

b8 TypeChecker::checkCpuInterfaceRegistryCall(
    ClassDecl* ownerClass,
    const Span<ScopedVarInfo> scope,
    const b8 isMutationTarget,
    MethodDecl& method,
    Expr& expr,
    const Expr::GpuKernelCallKind::Enum callKind,
    MVector<ParseError>& errors
){
    expr.isBuiltinCall = true;
    expr.gpuKernelCallKind = callKind;
    expr.isGpuGraphLaunch = false;
    expr.resolvedDispatchInterface = nullptr;
    expr.resolvedDispatchImplClass = nullptr;

    b8 ok = true;
    if(isMutationTarget){
        reportError(errors, expr.span, "cannot mutate 'void' result");
        ok = false;
    }

    const usize expectedTargs = (callKind == Expr::GpuKernelCallKind::RegisterCpuInterface) ? 2u : 1u;
    if(expr.callTemplateArgs.size() != expectedTargs || !expr.callTemplateArgs[0].type || (expectedTargs == 2u && !expr.callTemplateArgs[1].type)){
        reportError(
            errors,
            expr.span,
            callKind == Expr::GpuKernelCallKind::RegisterCpuInterface
                ? "'GpuRegisterCpuInterface<IInterface, ConcreteImpl>(dispatchId)' requires 2 type arguments"
                : "CPU interface registry call requires 1 '<IInterface>' type argument"
        );
        return false;
    }

    const TypeRef* unwrappedIface = m_symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
    const MStringView ifaceBase = m_symbols.resolveBaseTypeName(unwrappedIface ? unwrappedIface->name : expr.callTemplateArgs[0].type->name);
    const InterfaceDecl* ifaceDecl = m_symbols.findInterface(ifaceBase);
    if(!ifaceDecl || (unwrappedIface && !unwrappedIface->templateArgs.empty()) || !ifaceDecl->templateParams.empty()){
        reportError(errors, expr.callTemplateArgs[0].type->span, "CPU interface registry call requires a non-generic declared 'interface'");
        return false;
    }
    if(ifaceDecl->isGpuOnly){
        reportError(errors, expr.span, "cannot register a '[gpu_only]' interface in CPU dispatch registry");
        ok = false;
    }
    recordRequiredHeader("<global/gpu_interface_dispatch.h>");
    if(m_activeUnit)
        m_activeUnit->usesGpuInterfaceDispatch = true;
    recordRequiredHeader(ifaceDecl->requiredHeader);
    expr.resolvedDispatchInterface = ifaceDecl;

    if(callKind == Expr::GpuKernelCallKind::RegisterCpuInterface){
        const TypeRef* unwrappedImpl = m_symbols.unwrapTypeAlias(expr.callTemplateArgs[1].type);
        const MStringView implBase = m_symbols.resolveBaseTypeName(unwrappedImpl ? unwrappedImpl->name : expr.callTemplateArgs[1].type->name);
        const ClassDecl* implCls = m_symbols.findClass(implBase);
        if(!implCls || implCls->isAbstract || !implCls->templateParams.empty() || (unwrappedImpl && !unwrappedImpl->templateArgs.empty())){
            reportError(errors, expr.callTemplateArgs[1].type->span, "'GpuRegisterCpuInterface' implementation type must be a concrete non-generic class");
            return false;
        }
        if(!classImplementsInterface(*implCls, unwrappedImpl ? unwrappedImpl : expr.callTemplateArgs[1].type, unwrappedIface ? *unwrappedIface : *expr.callTemplateArgs[0].type)){
            reportError(errors, expr.callTemplateArgs[1].type->span, "'GpuRegisterCpuInterface' implementation class does not implement the specified interface");
            ok = false;
        }
        const b8 hasInstanceArg = (expr.arguments.size() == 2u);
        if(!hasInstanceArg && !__hidden_adhd_type_checker_call::HasPublicDefaultConstructor(*implCls)){
            reportError(errors, expr.callTemplateArgs[1].type->span, "'GpuRegisterCpuInterface' implementation class must be default-constructible when called without an instance");
            ok = false;
        }
        if(implCls->isGpuOnly){
            reportError(errors, expr.span, "cannot register a '[gpu_only]' implementation class in CPU dispatch registry");
            ok = false;
        }
        recordRequiredHeader(implCls->requiredHeader);
        expr.resolvedDispatchImplClass = implCls;
    }

    if(callKind == Expr::GpuKernelCallKind::RegisterCpuInterface){
        if((expr.arguments.size() != 1u && expr.arguments.size() != 2u) || !expr.arguments[0] || (expr.arguments.size() == 2u && !expr.arguments[1])){
            reportError(errors, expr.span, "'GpuRegisterCpuInterface<IInterface, ConcreteImpl>(dispatchId[, instance])' expects 1 or 2 arguments");
            return false;
        }
        if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[0], errors))
            return false;
        const MStringView idBase = inferExprBaseType(ownerClass, &method, *expr.arguments[0], scope);
        if(!idBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idBase) && FindTemplateParam(ownerClass, &method, idBase) == nullptr){
            reportError(errors, expr.arguments[0]->span, "CPU interface dispatchId must be an integer scalar");
            ok = false;
        }
        if(expr.arguments.size() == 2u){
            if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[1], errors))
                return false;
            if(expr.resolvedDispatchImplClass){
                const MStringView instBase = inferExprBaseType(ownerClass, &method, *expr.arguments[1], scope);
                if(!instBase.empty() && m_symbols.findClass(instBase) != expr.resolvedDispatchImplClass){
                    reportError(errors, expr.arguments[1]->span, "'GpuRegisterCpuInterface' instance argument type does not match ConcreteImpl");
                    ok = false;
                }
            }
        }
    }
    else{
        const usize expectedArgs = (callKind == Expr::GpuKernelCallKind::ClearCpuInterface) ? 0u : 1u;
        if(expr.arguments.size() != expectedArgs){
            reportError(
                errors,
                expr.span,
                expectedArgs == 1u ? "expected 1 argument (dispatchId)" : "'GpuClearCpuInterface' takes 0 arguments"
            );
            return false;
        }
        if(expectedArgs == 1u){
            if(!expr.arguments[0] || !checkExpr(ownerClass, scope, false, method, *expr.arguments[0], errors))
                return false;
            const MStringView idBase = inferExprBaseType(ownerClass, &method, *expr.arguments[0], scope);
            if(!idBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idBase) && FindTemplateParam(ownerClass, &method, idBase) == nullptr){
                reportError(errors, expr.arguments[0]->span, "CPU interface dispatchId must be an integer scalar");
                ok = false;
            }
        }
    }

    return ok;
}

b8 TypeChecker::checkInterfaceStateIntrinsicCall(
    ClassDecl* ownerClass,
    const Span<ScopedVarInfo> scope,
    const b8 isMutationTarget,
    MethodDecl& method,
    Expr& expr,
    const Expr::GpuKernelCallKind::Enum callKind,
    MVector<ParseError>& errors
){
    expr.isBuiltinCall = true;
    expr.gpuKernelCallKind = callKind;
    expr.isGpuGraphLaunch = false;
    expr.resolvedDispatchInterface = nullptr;
    expr.resolvedDispatchImplClass = nullptr;

    recordRequiredHeader("<global/span.h>");

    b8 ok = true;
    if(isMutationTarget){
        reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
        ok = false;
    }

    auto resolveValidStateImpl = [&](const TypeRef* const rawRef, const SourceSpan span) -> const ClassDecl*{
        if(!rawRef)
            return nullptr;
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(rawRef);
        const TypeRef& eff = unwrapped ? *unwrapped : *rawRef;
        const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
        if(FindTemplateParam(ownerClass, &method, baseName) != nullptr)
            return nullptr;
        const ClassDecl* implCls = m_symbols.findClass(baseName);
        if(!implCls || !eff.templateArgs.empty() || !GpuPartitionAnalyzer::CanEmitInterfaceStateHelpers(*implCls, m_symbols)){
            reportError(errors, span, "interface state intrinsic requires a concrete non-generic class implementing a GPU-compatible 'interface' with valid GPU scalar state fields");
            ok = false;
            return nullptr;
        }
        recordRequiredHeader(implCls->requiredHeader);
        return implCls;
    };

    auto checkByteSeq = [&](Expr& arg, const b8 requireMut){
        if(!checkExpr(ownerClass, scope, requireMut, method, arg, errors))
            ok = false;
        const TypeRef* actualRef = nullptr;
        const MStringView actualBase = inferExprBaseType(ownerClass, &method, arg, scope, &actualRef);
        if(actualBase.empty() || FindTemplateParam(ownerClass, &method, actualBase) != nullptr)
            return;
        const b8 validSeq = (actualBase == "Span") || DoesImplicitConversionPropagateFirstTypeArg(actualBase, "Span");
        const TypeRef* seqUnwrapped = actualRef ? m_symbols.unwrapTypeAlias(actualRef) : nullptr;
        const TypeRef* elemType = (seqUnwrapped && !seqUnwrapped->templateArgs.empty() && seqUnwrapped->templateArgs[0].type)
            ? m_symbols.unwrapTypeAlias(seqUnwrapped->templateArgs[0].type)
            : nullptr;
        const MStringView elemBase = elemType ? m_symbols.resolveBaseTypeName(elemType->name) : MStringView{};
        if(!validSeq || elemBase != BuiltinTypeSemantics::ByteScalarTypeName()){
            reportError(
                errors,
                arg.span,
                requireMut
                    ? "interface state pack requires a mutable 'Span<u8>' or contiguous 'u8' sequence"
                    : "interface state unpack requires a 'Span<u8>' or contiguous 'u8' sequence"
            );
            ok = false;
        }
    };

    auto checkByteOffsetArg = [&](Expr& arg){
        if(!checkExpr(ownerClass, scope, false, method, arg, errors))
            ok = false;
        const MStringView offBase = inferExprBaseType(ownerClass, &method, arg, scope);
        if(!offBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(offBase) && FindTemplateParam(ownerClass, &method, offBase) == nullptr){
            reportError(errors, arg.span, "interface state byteOffset must be an integer scalar");
            ok = false;
        }
    };

    if(callKind == Expr::GpuKernelCallKind::InterfaceStateByteSize){
        if(expr.callTemplateArgs.size() != 1u || !expr.callTemplateArgs[0].type){
            reportError(errors, expr.span, "'GpuInterfaceStateByteSize<Impl>()' requires 1 template type argument");
            return false;
        }
        if(!expr.arguments.empty()){
            reportError(errors, expr.span, "'GpuInterfaceStateByteSize<Impl>()' expects 0 arguments");
            ok = false;
        }
        if(!checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false))
            ok = false;
        expr.resolvedDispatchImplClass = resolveValidStateImpl(expr.callTemplateArgs[0].type, expr.callTemplateArgs[0].type->span);
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::PackInterfaceState){
        if(expr.arguments.size() != 2u && expr.arguments.size() != 3u){
            reportError(errors, expr.span, "'GpuPackInterfaceState(instance, outBytes[, byteOffset])' expects 2 or 3 arguments");
            return false;
        }
        if(!expr.arguments[0] || !checkExpr(ownerClass, scope, false, method, *expr.arguments[0], errors))
            ok = false;
        if(expr.arguments[0]){
            const TypeRef* argRef = nullptr;
            (void)inferExprBaseType(ownerClass, &method, *expr.arguments[0], scope, &argRef);
            const TypeRef* instRef = argRef;
            if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type){
                const TypeRef* const explicitRef = expr.callTemplateArgs[0].type;
                if(argRef && !TypeComparator(m_symbols).areEquivalentIgnoringRefMode(argRef, explicitRef)){
                    reportError(errors, expr.arguments[0]->span, "'GpuPackInterfaceState<ConcreteImpl>' instance argument type does not match explicit template argument");
                    ok = false;
                }
                instRef = explicitRef;
            }
            expr.resolvedDispatchImplClass = resolveValidStateImpl(instRef, expr.arguments[0]->span);
        }
        if(expr.arguments[1])
            checkByteSeq(*expr.arguments[1], true);
        if(expr.arguments.size() == 3u && expr.arguments[2])
            checkByteOffsetArg(*expr.arguments[2]);
        return ok;
    }

    if(expr.arguments.size() != 3u || !expr.arguments[0] || !expr.arguments[1] || !expr.arguments[2]){
        reportError(errors, expr.span, "'GpuUnpackInterfaceState(inBytes, byteOffset, out instance)' expects 3 arguments");
        return false;
    }
    checkByteSeq(*expr.arguments[0], false);
    checkByteOffsetArg(*expr.arguments[1]);
    if(!checkExpr(ownerClass, scope, true, method, *expr.arguments[2], errors))
        ok = false;
    const TypeRef* outRef = nullptr;
    (void)inferExprBaseType(ownerClass, &method, *expr.arguments[2], scope, &outRef);
    expr.resolvedDispatchImplClass = resolveValidStateImpl(outRef, expr.arguments[2]->span);
    return ok;
}

b8 TypeChecker::checkMaterialHostIntrinsicCall(
    ClassDecl* ownerClass,
    const Span<ScopedVarInfo> scope,
    const b8 isMutationTarget,
    MethodDecl& method,
    Expr& expr,
    const Expr::MaterialIntrinsicKind intrinsicKind,
    MVector<ParseError>& errors
){
    expr.isBuiltinCall = true;
    expr.materialIntrinsicKind = intrinsicKind;
    expr.resolvedGpuKernel = nullptr;
    expr.resolvedGpuPipeline = nullptr;
    expr.resolvedMaterialInterface = nullptr;

    recordRequiredHeader("<global/span.h>");
    recordRequiredHeader("<global/optional.h>");

    b8 ok = true;
    if(isMutationTarget){
        reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
        ok = false;
    }

    auto resolveConcreteMaterialClass = [&](const TypeRef* const rawTypeRef, const SourceSpan span, const b8 allowPatch, const b8 requirePatchOnly) -> ClassDecl*{
        if(!rawTypeRef)
            return nullptr;
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(rawTypeRef);
        const TypeRef& eff = unwrapped ? *unwrapped : *rawTypeRef;
        const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
        if(FindTemplateParam(ownerClass, &method, baseName) != nullptr)
            return nullptr;
        ClassDecl* cls = m_symbols.findClass(baseName);
        const b8 validKind = cls && eff.templateArgs.empty() && (
            requirePatchOnly
                ? cls->isMaterialInterfacePatch
                : (cls->isMaterialInterface || (allowPatch && cls->isMaterialInterfacePatch))
        );
        if(!validKind){
            reportError(
                errors,
                span,
                requirePatchOnly
                    ? "material intrinsic requires a non-generic generated '<MaterialInterface>Patch' type"
                    : (allowPatch
                        ? "material intrinsic requires a material interface or '<MaterialInterface>Patch' type"
                        : "material intrinsic requires a material interface type")
            );
            ok = false;
            return nullptr;
        }
        return cls;
    };

    auto checkByteSpanArg = [&](Expr& arg, const b8 requireMut){
        if(!checkExpr(ownerClass, scope, requireMut, method, arg, errors))
            ok = false;
        const TypeRef* actualRef = nullptr;
        const MStringView actualBase = inferExprBaseType(ownerClass, &method, arg, scope, &actualRef);
        if(actualBase.empty() || FindTemplateParam(ownerClass, &method, actualBase) != nullptr)
            return;
        const b8 validSeq = (actualBase == "Span") || DoesImplicitConversionPropagateFirstTypeArg(actualBase, "Span");
        const TypeRef* seqUnwrapped = actualRef ? m_symbols.unwrapTypeAlias(actualRef) : nullptr;
        const TypeRef* elemType = (seqUnwrapped && !seqUnwrapped->templateArgs.empty() && seqUnwrapped->templateArgs[0].type)
            ? m_symbols.unwrapTypeAlias(seqUnwrapped->templateArgs[0].type)
            : nullptr;
        const MStringView elemBase = elemType ? m_symbols.resolveBaseTypeName(elemType->name) : MStringView{};
        if(!validSeq || elemBase != "u8"){
            reportError(
                errors,
                arg.span,
                requireMut
                    ? "material packing intrinsic requires a mutable 'Span<u8>' or contiguous 'u8' sequence"
                    : "material unpacking intrinsic requires a 'Span<u8>' or contiguous 'u8' sequence"
            );
            ok = false;
        }
    };

    switch(intrinsicKind){
    case Expr::MaterialIntrinsicKind::LayoutHash:
    case Expr::MaterialIntrinsicKind::ConstantByteSize:
    case Expr::MaterialIntrinsicKind::MutableByteSize:{
        if(expr.callTemplateArgs.size() != 1u || !expr.callTemplateArgs[0].type){
            reportError(errors, expr.span, "material layout query intrinsic requires exactly 1 template type argument");
            return false;
        }
        if(!expr.arguments.empty()){
            reportError(errors, expr.span, "material layout query intrinsic expects 0 arguments");
            ok = false;
        }
        if(!checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false))
            ok = false;
        const b8 allowPatch = (intrinsicKind != Expr::MaterialIntrinsicKind::ConstantByteSize);
        expr.resolvedMaterialInterface = resolveConcreteMaterialClass(expr.callTemplateArgs[0].type, expr.callTemplateArgs[0].type->span, allowPatch, false);
        return ok;
    }
    case Expr::MaterialIntrinsicKind::PackConstant:
    case Expr::MaterialIntrinsicKind::PackMutable:{
        if(!expr.callTemplateArgs.empty()){
            reportError(errors, expr.span, "material packing intrinsic does not take explicit template arguments");
            ok = false;
        }
        if(expr.arguments.size() != 2u || !expr.arguments[0] || !expr.arguments[1]){
            reportError(errors, expr.span, "material packing intrinsic expects 2 arguments: (material, outBytes)");
            return false;
        }
        if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[0], errors))
            ok = false;
        const TypeRef* matTypeRef = nullptr;
        (void)inferExprBaseType(ownerClass, &method, *expr.arguments[0], scope, &matTypeRef);
        expr.resolvedMaterialInterface = resolveConcreteMaterialClass(matTypeRef, expr.arguments[0]->span, false, false);
        checkByteSpanArg(*expr.arguments[1], true);
        return ok;
    }
    case Expr::MaterialIntrinsicKind::UnpackConstant:
    case Expr::MaterialIntrinsicKind::UnpackMutable:{
        if(!expr.callTemplateArgs.empty()){
            reportError(errors, expr.span, "material unpacking intrinsic does not take explicit template arguments");
            ok = false;
        }
        if(expr.arguments.size() != 2u || !expr.arguments[0] || !expr.arguments[1]){
            reportError(errors, expr.span, "material unpacking intrinsic expects 2 arguments: (inBytes, mut material)");
            return false;
        }
        checkByteSpanArg(*expr.arguments[0], false);
        if(!checkExpr(ownerClass, scope, true, method, *expr.arguments[1], errors))
            ok = false;
        const TypeRef* matTypeRef = nullptr;
        (void)inferExprBaseType(ownerClass, &method, *expr.arguments[1], scope, &matTypeRef);
        expr.resolvedMaterialInterface = resolveConcreteMaterialClass(matTypeRef, expr.arguments[1]->span, false, false);
        return ok;
    }
    case Expr::MaterialIntrinsicKind::PackMutablePatch:{
        if(!expr.callTemplateArgs.empty()){
            reportError(errors, expr.span, "'MaterialPackMutablePatch' does not take explicit template arguments");
            ok = false;
        }
        if(expr.arguments.size() != 3u || !expr.arguments[0] || !expr.arguments[1] || !expr.arguments[2]){
            reportError(errors, expr.span, "'MaterialPackMutablePatch' expects 3 arguments: (patch, outBytes, outMask)");
            return false;
        }
        if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[0], errors))
            ok = false;
        const TypeRef* patchTypeRef = nullptr;
        (void)inferExprBaseType(ownerClass, &method, *expr.arguments[0], scope, &patchTypeRef);
        expr.resolvedMaterialInterface = resolveConcreteMaterialClass(patchTypeRef, expr.arguments[0]->span, true, true);
        checkByteSpanArg(*expr.arguments[1], true);
        checkByteSpanArg(*expr.arguments[2], true);
        return ok;
    }
    default:
        return false;
    }
}

b8 TypeChecker::checkGpuHostIntrinsicCall(
    ClassDecl* ownerClass,
    const Span<ScopedVarInfo> scope,
    const b8 isMutationTarget,
    MethodDecl& method,
    Expr& expr,
    const Expr::GpuKernelCallKind::Enum callKind,
    const b8 isGraph,
    MVector<ParseError>& errors
){
    b8 ok = true;
    const MStringView callName = (expr.lhs && expr.lhs->kind == ExprKind::Identifier) ? expr.lhs->text : MStringView("GpuDispatch");
    expr.isBuiltinCall = true;
    expr.gpuKernelCallKind = callKind;
    expr.isGpuGraphLaunch = isGraph;
    expr.resolvedGpuKernel = nullptr;
    expr.resolvedGpuPipeline = nullptr;
    expr.resolvedGpuResourceCount = 0u;
    expr.resolvedGpuVertexAttrCount = 0u;
    expr.resolvedGpuSpecConstCount = 0u;
    expr.gpuVariantAxisArgCount = 0u;
    expr.gpuVariantStageName = {};

    const Expr::GpuKernelCallKindDesc& kindDesc = Expr::GetGpuKernelCallKindDesc(callKind);
    const b8 isPipelineStateBuilder = kindDesc.isPipelineStateBuilder;
    const b8 isAutoDispatch = (callKind == Expr::GpuKernelCallKind::DispatchAuto || callKind == Expr::GpuKernelCallKind::DispatchAutoVariant);
    const b8 isValueReturning = isGraph || kindDesc.isValueReturning;
    const b8 isCpuRun = kindDesc.isCpuRun;
    const b8 isVariant = kindDesc.isVariant;
    const b8 isComputeIndirect = kindDesc.isComputeIndirect;
    const b8 isIndirect = kindDesc.isIndirect();
    const b8 isMeshLaunch = kindDesc.isMeshLaunch;
    const b8 isRayLaunch = kindDesc.isRayLaunch;
    const b8 isPipelineOnlyLaunch = kindDesc.isPipelineOnlyLaunch;
    const b8 takesCmdArg = !expr.isGpuTargetArg0();

    if(callKind == Expr::GpuKernelCallKind::RunCpuParallel)
        method.usesTaskScope = true;

    if(isMutationTarget){
        MString msg("'", m_arena);
        if(isValueReturning)
            msg.append(callName.data(), callName.size()).append("' returns a temporary rvalue and cannot be used as a 'mut' target");
        else
            msg.append(callName.data(), callName.size()).append("' returns 'void' and cannot be used as a 'mut' target");
        reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
        ok = false;
    }

    if(callKind == Expr::GpuKernelCallKind::BuildVertexAttributes){
        if(expr.callTemplateArgs.empty()){
            recordRequiredHeader("<core/graphics/rhi/resource.h>");
            recordRequiredHeader("<core/graphics/rhi/format.h>");
        }
        else if(
            expr.callTemplateArgs.size() != 2u
            || !expr.callTemplateArgs[0].type
            || !expr.callTemplateArgs[1].type
        ){
            reportError(errors, expr.span, "'GpuBuildVertexAttributes' accepts 0 or 2 type arguments '<VertexAttributeDesc, Format>'");
            ok = false;
        }
        else if(!checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false)){
            ok = false;
        }
        recordBuiltinTypeHeader("Array");
    }
    else if(callKind == Expr::GpuKernelCallKind::BuildSpecializations){
        if(expr.callTemplateArgs.size() > 1u || (expr.callTemplateArgs.size() == 1u && !expr.callTemplateArgs[0].type)){
            reportError(errors, expr.span, "'GpuBuildSpecializations' accepts at most one type argument '<SpecEntryT>'");
            ok = false;
        }
        else if(!expr.callTemplateArgs.empty() && !checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false)){
            ok = false;
        }
        if(expr.callTemplateArgs.empty())
            recordRequiredHeader("<core/graphics/rhi/shader.h>");
        recordBuiltinTypeHeader("Array");
    }
    else if(callKind == Expr::GpuKernelCallKind::SpecConst){
        if(expr.callTemplateArgs.size() > 1u || (expr.callTemplateArgs.size() == 1u && !expr.callTemplateArgs[0].type)){
            reportError(errors, expr.span, "'GpuSpecConst' accepts at most one type argument '<SpecEntryT>'");
            ok = false;
        }
        else if(!expr.callTemplateArgs.empty() && !checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false)){
            ok = false;
        }
        if(expr.callTemplateArgs.empty())
            recordRequiredHeader("<core/graphics/rhi/shader.h>");
    }
    else if(isPipelineStateBuilder){
        if(expr.callTemplateArgs.size() > 1u || (expr.callTemplateArgs.size() == 1u && !expr.callTemplateArgs[0].type)){
            MString msg("'", m_arena);
            msg.append(callName.data(), callName.size()).append("' accepts at most one type argument");
            reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
            ok = false;
        }
        else if(!expr.callTemplateArgs.empty()){
            if(!checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false))
                ok = false;
        }
        else{
            if(callKind == Expr::GpuKernelCallKind::BuildRenderState || callKind == Expr::GpuKernelCallKind::BuildPipelineDesc)
                recordRequiredHeader("<core/graphics/rhi/pipeline.h>");
            else if(callKind == Expr::GpuKernelCallKind::BuildFramebufferInfo)
                recordRequiredHeader("<core/graphics/rhi/framebuffer.h>");
        }
    }
    else if(!expr.callTemplateArgs.empty()){
        MString msg("'", m_arena);
        msg.append(callName.data(), callName.size()).append("' does not accept template arguments");
        reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
        ok = false;
    }

    auto validateSpecConstValueExpr = [&](const Stmt& gc, Expr& valExpr) -> b8{
        b8 valOk = checkExpr(ownerClass, scope, false, method, valExpr, errors);
        const TypeRef* gcType = (gc.varType && !gc.varType->isAuto) ? gc.varType : gc.inferredAutoType;
        const TypeRef* gcUnw = gcType ? m_symbols.unwrapTypeAlias(gcType) : nullptr;
        const MStringView expectedBase = m_symbols.resolveBaseTypeName(gcUnw ? gcUnw->name : (gcType ? gcType->name : MStringView{}));
        const MStringView valBase = inferExprBaseType(ownerClass, &method, valExpr, scope);
        if(!expectedBase.empty() && !valBase.empty()){
            b8 compatible = false;
            if(expectedBase == "b8")
                compatible = (valBase == "b8");
            else if(expectedBase == "i32" || expectedBase == "u32")
                compatible = BuiltinTypeSemantics::IsIntegerScalarType(valBase);
            else if(expectedBase == "f32")
                compatible = BuiltinTypeSemantics::IsNumericScalarType(valBase);
            if(!compatible){
                reportError(errors, valExpr.span, "specialization constant value expression type is incompatible with '[spec_const]' declaration");
                valOk = false;
            }
        }
        return valOk;
    };

    if(callKind == Expr::GpuKernelCallKind::SpecConstId || callKind == Expr::GpuKernelCallKind::SpecConst){
        const usize maxArgs = (callKind == Expr::GpuKernelCallKind::SpecConstId) ? 1u : 2u;
        if(expr.arguments.empty() || expr.arguments.size() > maxArgs){
            reportError(errors, expr.span, callKind == Expr::GpuKernelCallKind::SpecConstId
                ? "'GpuSpecConstId' expects 1 '[spec_const]' constant identifier argument"
                : "'GpuSpecConst' expects 1 or 2 arguments: (specConstIdent[, value])");
            return false;
        }
        const Expr* const specIdent = expr.arguments[0];
        MStringView specQual;
        MStringView specName;
        if(!specIdent || !SymbolTable::TryExtractGpuTargetExpr(*specIdent, specQual, specName, m_arena)){
            reportError(errors, expr.span, "first argument must name a '[spec_const]' global constant");
            return false;
        }
        b8 specAmb = false;
        const Stmt* const gc = m_symbols.findGlobalConstantQualified(specQual, specName, &specAmb);
        if(specAmb){
            reportError(errors, specIdent->span, "ambiguous '[spec_const]' constant across namespaces; qualify with 'Namespace::'");
            return false;
        }
        if(!gc || !gc->isSpecConst){
            reportError(errors, specIdent->span, "argument must name a global constant marked with '[spec_const]'");
            return false;
        }
        expr.resolvedSpecConstDecl = gc;
        if(expr.arguments.size() == 2u && expr.arguments[1]){
            if(!validateSpecConstValueExpr(*gc, *expr.arguments[1]))
                ok = false;
        }
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::CollectResources || callKind == Expr::GpuKernelCallKind::BuildVertexAttributes || isGraph)
        recordRequiredHeader("<global/gpu_span.h>");
    if(isGraph){
        recordBuiltinTypeHeader("Expected");
        recordRequiredHeader("<core/task/gpu/types.h>");
    }
    if(callKind == Expr::GpuKernelCallKind::ShaderId)
        recordBuiltinTypeHeader(BuiltinTypeSemantics::NameTypeName());
    if(callKind == Expr::GpuKernelCallKind::VariantName)
        recordBuiltinTypeHeader(BuiltinTypeSemantics::StringViewTypeName());

    const usize targetArgIdx = expr.gpuTargetArgIndex();
    if(expr.arguments.size() <= targetArgIdx){
        MString msg("'", m_arena);
        msg.append(callName.data(), callName.size()).append("' requires more arguments");
        reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
        return false;
    }

    if(takesCmdArg){
        if(!expr.arguments[0]){
            ok = false;
        }
        else{
            expr.arguments[0]->isMutArg = true;
            if(!checkExpr(ownerClass, scope, true, method, *expr.arguments[0], errors))
                ok = false;
            if(isAutoDispatch){
                MStringView cmdBase;
                const b8 detectedIsGraph = isGpuGraphPassExpr(ownerClass, &method, *expr.arguments[0], scope, &cmdBase);
                if(cmdBase == "GpuTaskGraph"){
                    reportError(errors, expr.arguments[0]->span, "raw 'GpuTaskGraph' cannot be passed directly to 'GpuDispatchAuto'; use 'GpuGraphComputeScope' or 'GpuGraphComputePass'");
                    ok = false;
                }
                expr.isGpuGraphLaunch = detectedIsGraph;
                recordRequiredHeader("<global/gpu_span.h>");
                if(detectedIsGraph){
                    recordBuiltinTypeHeader("Expected");
                    recordRequiredHeader("<core/task/gpu/types.h>");
                }
            }
        }
    }

    Expr* const targetIdent = expr.arguments[targetArgIdx];
    MStringView targetQual;
    MStringView targetName;
    if(!targetIdent || !SymbolTable::TryExtractGpuTargetExpr(*targetIdent, targetQual, targetName, m_arena)){
        reportError(errors, expr.span, "expected '[gpu_kernel]' function or '[gpu_pipeline]' class name argument");
        return false;
    }

    b8 kernelAmbiguous = false;
    b8 pipelineAmbiguous = false;
    MethodDecl* kernel = m_symbols.findGpuKernelQualified(targetQual, targetName, &kernelAmbiguous);
    ClassDecl* pipeline = nullptr;
    if(ClassDecl* cls = m_symbols.findClassQualified(targetQual, targetName, &pipelineAmbiguous); cls && cls->isGpuPipeline)
        pipeline = cls;

    const b8 acceptsKernel =
        !isPipelineOnlyLaunch
        && callKind != Expr::GpuKernelCallKind::BuildVertexAttributes
        && callKind != Expr::GpuKernelCallKind::PipelineStateKey
        && !isPipelineStateBuilder;
    const b8 acceptsPipeline =
        isPipelineOnlyLaunch
        || callKind == Expr::GpuKernelCallKind::Dispatch
        || callKind == Expr::GpuKernelCallKind::DispatchVariant
        || isAutoDispatch
        || callKind == Expr::GpuKernelCallKind::DispatchGroups
        || callKind == Expr::GpuKernelCallKind::DispatchGroupsVariant
        || isComputeIndirect
        || isCpuRun
        || callKind == Expr::GpuKernelCallKind::PackParams
        || callKind == Expr::GpuKernelCallKind::ParamsByteSize
        || callKind == Expr::GpuKernelCallKind::CollectResources
        || callKind == Expr::GpuKernelCallKind::ShaderId
        || callKind == Expr::GpuKernelCallKind::WaveSize
        || callKind == Expr::GpuKernelCallKind::SpecConst
        || callKind == Expr::GpuKernelCallKind::SpecConstId
        || callKind == Expr::GpuKernelCallKind::BuildSpecializations
        || callKind == Expr::GpuKernelCallKind::BuildVertexAttributes
        || callKind == Expr::GpuKernelCallKind::PipelineStateKey
        || isPipelineStateBuilder
        || callKind == Expr::GpuKernelCallKind::VariantName;

    if(kernel && !acceptsKernel)
        kernel = nullptr;
    if(pipeline && !acceptsPipeline)
        pipeline = nullptr;

    if((kernelAmbiguous && acceptsKernel) || (pipelineAmbiguous && acceptsPipeline)){
        MString msg("ambiguous GPU target '", m_arena);
        msg.append(targetName.data(), targetName.size()).append("' across namespaces; qualify with 'Namespace::'");
        reportError(errors, targetIdent->span, MStringView(msg.data(), msg.size()));
        return false;
    }
    if(!kernel && !pipeline){
        MString msg("argument '", m_arena);
        msg.append(targetName.data(), targetName.size()).append("' in '")
            .append(callName.data(), callName.size())
            .append(acceptsPipeline && acceptsKernel
                ? "' must name a '[gpu_kernel]' function or '[gpu_pipeline]' class"
                : (acceptsPipeline ? "' must name a '[gpu_pipeline]' class" : "' must name a '[gpu_kernel]' function"));
        reportError(errors, targetIdent->span, MStringView(msg.data(), msg.size()));
        return false;
    }

    const Span<const TemplateParamDecl> targetTmplParams = kernel
        ? Span<const TemplateParamDecl>(kernel->templateParams.data(), kernel->templateParams.size())
        : Span<const TemplateParamDecl>(pipeline->templateParams.data(), pipeline->templateParams.size());
    b8 isDependentOuterTemplateCall = false;
    expr.resolvedGpuTemplateInst = nullptr;

    auto typeRefUsesEnclosingTemplateParam = [&](const auto& self, const TypeRef* const tr, const u32 depth)noexcept -> b8{
        if(!tr || depth > 16u)
            return false;
        for(const TemplateParamDecl& tp : method.templateParams){
            if(tp.name == tr->name)
                return true;
        }
        if(ownerClass){
            for(const TemplateParamDecl& tp : ownerClass->templateParams){
                if(tp.name == tr->name)
                    return true;
            }
        }
        for(const TypeArg& ta : tr->templateArgs){
            if(ta.type && self(self, ta.type, depth + 1u))
                return true;
            if(ta.constantExpr && HasDependentConstTemplateParam(ta.constantExpr, ownerClass, &method))
                return true;
        }
        return false;
    };

    if(targetTmplParams.empty()){
        if(!targetIdent->callTemplateArgs.empty()){
            reportError(errors, targetIdent->span, "non-templated '[gpu_kernel]' or '[gpu_pipeline]' cannot be given template arguments");
            return false;
        }
    }
    else{
        if(targetIdent->callTemplateArgs.empty() && callKind != Expr::GpuKernelCallKind::VariantName){
            MVector<TypeArg> deducedArgs(m_arena);
            MStringView deduceErr;
            if(!deduceGpuHostIntrinsicTemplateArgs(
                ownerClass,
                method,
                scope,
                callKind,
                kindDesc,
                expr,
                targetArgIdx,
                targetQual,
                targetName,
                kernel,
                pipeline,
                targetTmplParams,
                deducedArgs,
                deduceErr
            )){
                reportError(errors, targetIdent->span, deduceErr);
                return false;
            }
            targetIdent->callTemplateArgs = Move(deducedArgs);
        }

        if(!targetIdent->callTemplateArgs.empty()){
            if(!checkTemplateArgBounds(targetTmplParams, Span<TypeArg>(targetIdent->callTemplateArgs.data(), targetIdent->callTemplateArgs.size()), ownerClass, &method, targetIdent->span, errors))
                return false;
            if(!checkTemplateArgTypes(Span<TypeArg>(targetIdent->callTemplateArgs.data(), targetIdent->callTemplateArgs.size()), ownerClass, &method, targetIdent->span, errors))
                return false;

            for(const TypeArg& ta : targetIdent->callTemplateArgs){
                if(ta.type && typeRefUsesEnclosingTemplateParam(typeRefUsesEnclosingTemplateParam, ta.type, 0u)){
                    isDependentOuterTemplateCall = true;
                    break;
                }
                if(ta.constantExpr && HasDependentConstTemplateParam(ta.constantExpr, ownerClass, &method)){
                    isDependentOuterTemplateCall = true;
                    break;
                }
            }
            if(!isDependentOuterTemplateCall){
                const GpuTemplateInstantiation* const inst = findOrSynthesizeGpuTemplateInstantiation(
                    kernel,
                    pipeline,
                    Span<const TypeArg>(targetIdent->callTemplateArgs.data(), targetIdent->callTemplateArgs.size()),
                    targetIdent->span,
                    errors
                );
                if(!inst || (kernel && !inst->concreteKernel) || (pipeline && !inst->concretePipeline))
                    return false;
                expr.resolvedGpuTemplateInst = inst;
                targetIdent->callTemplateArgs.clear();
                targetIdent->callTemplateArgs.reserve(inst->templateArgs.size());
                for(const TypeArg& canonTa : inst->templateArgs)
                    targetIdent->callTemplateArgs.push_back(canonTa);
            }
        }
    }

    const MethodDecl* const effectiveKernel = (expr.resolvedGpuTemplateInst && expr.resolvedGpuTemplateInst->concreteKernel)
        ? expr.resolvedGpuTemplateInst->concreteKernel
        : kernel;
    const ClassDecl* const effectivePipeline = (expr.resolvedGpuTemplateInst && expr.resolvedGpuTemplateInst->concretePipeline)
        ? expr.resolvedGpuTemplateInst->concretePipeline
        : pipeline;
    const Span<const TypeArg> targetTmplArgs(targetIdent->callTemplateArgs.data(), targetIdent->callTemplateArgs.size());
    const auto resolveEffectiveParamType = [&](const TypeRef* const kpType) -> const TypeRef*{
        if(!kpType || !isDependentOuterTemplateCall || targetTmplParams.empty() || targetTmplArgs.empty())
            return kpType;
        return m_symbols.substituteTypeParams(*kpType, targetTmplParams, targetTmplArgs);
    };

    expr.resolvedGpuKernel = kernel;
    expr.resolvedGpuPipeline = pipeline;

    auto checkGpuParamArg = [&](Expr* arg, const ParamPassingMode::Enum kpMode, const TypeRef* kpType) -> b8{
        if(!arg || !kpType)
            return true;
        b8 paramOk = true;
        const b8 isCollectResources = (callKind == Expr::GpuKernelCallKind::CollectResources);
        const b8 paramNeedsMut = (kpMode == ParamPassingMode::Mut || kpMode == ParamPassingMode::Out);
        if(paramNeedsMut && !isCollectResources){
            if(isConstGpuHandleFieldExpr(ownerClass, method, *arg, scope)){
                reportError(errors, arg->span, "cannot pass 'const' GPU handle field to a 'mut' or 'out' parameter");
                paramOk = false;
            }
        }
        const TypeRef* kpUnwrapped = m_symbols.unwrapTypeAlias(kpType);
        const MStringView kpBase = kpUnwrapped ? m_symbols.resolveBaseTypeName(kpUnwrapped->name) : MStringView{};
        const GpuHandleKind::Enum kpHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(kpBase);
        const TypeRef* preArgTypeRef = inferExprTypeRef(ownerClass, &method, *arg, scope);
        const TypeRef* preUnwrapped = preArgTypeRef ? m_symbols.unwrapTypeAlias(preArgTypeRef) : nullptr;
        const MStringView preArgBase = preUnwrapped ? m_symbols.resolveBaseTypeName(preUnwrapped->name) : MStringView{};
        const b8 kpIsHostAutoStageTarget = (
            kpHandleKind == GpuHandleKind::Span
            || kpHandleKind == GpuHandleKind::Buffer
            || kpHandleKind == GpuHandleKind::RawBuffer
            || kpHandleKind == GpuHandleKind::RWRawBuffer
        );
        const b8 isHostStatefulArg = preArgTypeRef != nullptr && (
            preArgBase == "Vector"
            || preArgBase == "Span"
            || preArgBase == "FixedVector"
            || (preArgBase == "Array" && (isCpuRun || kpIsHostAutoStageTarget))
            || BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuDualSpanTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuDualBufferTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuDualTextureCubeTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuDualAccelStructTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuCpuPtrTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuCpuTextureTypeName(preArgBase)
            || BuiltinTypeSemantics::IsGpuCpuAccelStructTypeName(preArgBase)
        );
        const b8 enforceLvalueMutation = paramNeedsMut && !isCollectResources && (isCpuRun || isHostStatefulArg);
        if(enforceLvalueMutation)
            arg->isMutArg = true;
        if(!checkExpr(ownerClass, scope, enforceLvalueMutation, method, *arg, errors))
            paramOk = false;

        const TypeRef* argTypeRef = inferExprTypeRef(ownerClass, &method, *arg, scope);

        const auto extractCpuBufferElemType = [&](const TypeRef* typeRef) -> const TypeRef*{
            const TypeRef* unwrapped = typeRef ? m_symbols.unwrapTypeAlias(typeRef) : nullptr;
            const MStringView baseName = unwrapped ? m_symbols.resolveBaseTypeName(unwrapped->name) : MStringView{};
            const b8 isBufferLike = (baseName == "Span" || baseName == "Vector" || baseName == "Array" || baseName == "FixedVector");
            if(!isBufferLike || !unwrapped || unwrapped->templateArgs.empty() || !unwrapped->templateArgs[0].type)
                return nullptr;
            return m_symbols.unwrapTypeAlias(unwrapped->templateArgs[0].type);
        };

        auto matchesCpuFieldType = [&](const auto& self, const TypeRef* expectedType, const TypeRef* actualType, const u32 depth) -> b8{
            if(!expectedType || !actualType || depth > 16u)
                return false;
            const TypeRef* expUnwrapped = m_symbols.unwrapTypeAlias(expectedType);
            const MStringView expBase = expUnwrapped ? m_symbols.resolveBaseTypeName(expUnwrapped->name) : MStringView{};
            const GpuHandleKind::Enum expHk = BuiltinTypeSemantics::ClassifyGpuHandleType(expBase);
            if((expHk == GpuHandleKind::Span || expHk == GpuHandleKind::Buffer)
                && expUnwrapped && expUnwrapped->templateArgs.size() == 1u && expUnwrapped->templateArgs[0].type){
                const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(expUnwrapped->templateArgs[0].type);
                const auto elemMatches = [&](const TypeRef* const actualElem) -> b8{
                    if(!actualElem || !expectedElem)
                        return false;
                    if(TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualElem, expectedElem))
                        return true;
                    if(GpuPartitionAnalyzer::ContainsGpuHandleField(*expectedElem, m_symbols, false))
                        return self(self, expectedElem, actualElem, depth + 1u);
                    return false;
                };
                if(expHk == GpuHandleKind::Buffer){
                    const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                    const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                    if((BuiltinTypeSemantics::IsGpuDualBufferTypeName(actBase) || BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(actBase))
                        && actUnwrapped && actUnwrapped->templateArgs.size() == 1u && actUnwrapped->templateArgs[0].type){
                        return elemMatches(m_symbols.unwrapTypeAlias(actUnwrapped->templateArgs[0].type));
                    }
                }
                if(const TypeRef* actualElem = extractCpuBufferElemType(actualType))
                    return elemMatches(actualElem);
                return false;
            }
            if(expHk == GpuHandleKind::Constant
                && expUnwrapped && expUnwrapped->templateArgs.size() == 1u && expUnwrapped->templateArgs[0].type){
                const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(expUnwrapped->templateArgs[0].type);
                if(!expectedElem)
                    return false;
                if(TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualType, expectedElem))
                    return true;
                if(GpuPartitionAnalyzer::ContainsGpuHandleField(*expectedElem, m_symbols, false))
                    return self(self, expectedElem, actualType, depth + 1u);
                return false;
            }
            if(expHk == GpuHandleKind::Ptr
                && expUnwrapped && expUnwrapped->templateArgs.size() == 1u && expUnwrapped->templateArgs[0].type){
                const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(expUnwrapped->templateArgs[0].type);
                if(!expectedElem)
                    return false;
                const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                if((BuiltinTypeSemantics::IsGpuCpuPtrTypeName(actBase) || BuiltinTypeSemantics::ClassifyGpuHandleType(actBase) == GpuHandleKind::Ptr)
                    && actUnwrapped && actUnwrapped->templateArgs.size() == 1u && actUnwrapped->templateArgs[0].type){
                    const TypeRef* actualElem = m_symbols.unwrapTypeAlias(actUnwrapped->templateArgs[0].type);
                    return actualElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualElem, expectedElem);
                }
                const TypeRef* actualElem = extractCpuBufferElemType(actualType);
                return actualElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualElem, expectedElem);
            }
            if(expHk == GpuHandleKind::RawBuffer || expHk == GpuHandleKind::RWRawBuffer){
                const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                if(BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(actBase)
                    || BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(actBase))
                    return true;
                const TypeRef* actualElem = extractCpuBufferElemType(actualType);
                const MStringView elemBase = actualElem ? m_symbols.resolveBaseTypeName(actualElem->name) : MStringView{};
                return actualElem != nullptr && elemBase == "u8";
            }
            if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(expHk)
                && expUnwrapped && expUnwrapped->templateArgs.size() == 1u && expUnwrapped->templateArgs[0].type){
                const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                const b8 matchesDualCube = (expHk == GpuHandleKind::TextureCube) && BuiltinTypeSemantics::IsGpuDualTextureCubeTypeName(actBase);
                if((!BuiltinTypeSemantics::MatchesGpuCpuTextureType(expHk, actBase)
                        && !BuiltinTypeSemantics::MatchesGpuOwnedDualTextureType(expHk, actBase)
                        && !matchesDualCube)
                    || !actUnwrapped || actUnwrapped->templateArgs.size() != 1u || !actUnwrapped->templateArgs[0].type)
                    return false;
                const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(expUnwrapped->templateArgs[0].type);
                const TypeRef* actualElem = m_symbols.unwrapTypeAlias(actUnwrapped->templateArgs[0].type);
                return expectedElem != nullptr && actualElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualElem, expectedElem);
            }
            if(expHk == GpuHandleKind::AccelStruct){
                const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                return BuiltinTypeSemantics::IsGpuDualAccelStructTypeName(actBase)
                    || BuiltinTypeSemantics::IsGpuCpuAccelStructTypeName(actBase);
            }
            if(expHk == GpuHandleKind::Sampler || expHk == GpuHandleKind::SamplerComparison){
                const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                if(BuiltinTypeSemantics::ClassifyGpuHandleType(actBase) == expHk)
                    return true;
                return (expHk == GpuHandleKind::Sampler && actBase == "GpuCpuSampler")
                    || (expHk == GpuHandleKind::SamplerComparison && actBase == "GpuCpuSamplerComparison");
            }
            if(expBase == "Array" && GpuPartitionAnalyzer::ContainsGpuHandleField(*expectedType, m_symbols, false)){
                const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                if(actBase != "Array" || !expUnwrapped || !actUnwrapped
                    || expUnwrapped->templateArgs.size() < 2u || actUnwrapped->templateArgs.size() < 2u
                    || !expUnwrapped->templateArgs[0].type || !actUnwrapped->templateArgs[0].type
                    || !AreConstantTemplateArgsEquivalent(expUnwrapped->templateArgs[1], actUnwrapped->templateArgs[1], m_symbols))
                    return false;
                return self(self, expUnwrapped->templateArgs[0].type, actUnwrapped->templateArgs[0].type, depth + 1u);
            }
            if(expHk == GpuHandleKind::None && GpuPartitionAnalyzer::ContainsGpuHandleField(*expectedType, m_symbols, false)){
                const ClassDecl* expCls = m_symbols.findClass(expBase);
                const TypeRef* actUnwrapped = m_symbols.unwrapTypeAlias(actualType);
                const MStringView actBase = actUnwrapped ? m_symbols.resolveBaseTypeName(actUnwrapped->name) : MStringView{};
                const ClassDecl* actCls = m_symbols.findClass(actBase);
                if(!expCls || !actCls || expCls->isExtern || actCls->isExtern)
                    return false;
                for(const FieldDecl* ef : expCls->fields){
                    if(!ef || ef->isStatic || !ef->type)
                        continue;
                    const FieldDecl* af = SymbolTable::FindClassField(*actCls, ef->name);
                    if(!af || !af->type || ef->access != AccessSpecifier::Public || af->access != AccessSpecifier::Public)
                        return false;
                    const TypeRef* efType = expCls->templateParams.empty()
                        ? ef->type
                        : m_symbols.substituteTypeParams(ef->type, expCls->templateParams, expUnwrapped);
                    const TypeRef* afType = actCls->templateParams.empty()
                        ? af->type
                        : m_symbols.substituteTypeParams(af->type, actCls->templateParams, actUnwrapped);
                    if(!efType || !afType || !self(self, efType, afType, depth + 1u))
                        return false;
                }
                return true;
            }
            return TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualType, expectedType);
        };

        const auto extractDualSpanElemType = [&](const TypeRef* typeRef) -> const TypeRef*{
            const TypeRef* unwrapped = typeRef ? m_symbols.unwrapTypeAlias(typeRef) : nullptr;
            const MStringView baseName = unwrapped ? m_symbols.resolveBaseTypeName(unwrapped->name) : MStringView{};
            const b8 isDual = BuiltinTypeSemantics::IsGpuDualSpanTypeName(baseName)
                || BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName);
            if(!isDual || !unwrapped || unwrapped->templateArgs.size() != 1u || !unwrapped->templateArgs[0].type)
                return nullptr;
            return m_symbols.unwrapTypeAlias(unwrapped->templateArgs[0].type);
        };
        const auto extractDualBufferElemType = [&](const TypeRef* typeRef) -> const TypeRef*{
            const TypeRef* unwrapped = typeRef ? m_symbols.unwrapTypeAlias(typeRef) : nullptr;
            const MStringView baseName = unwrapped ? m_symbols.resolveBaseTypeName(unwrapped->name) : MStringView{};
            const b8 isDual = BuiltinTypeSemantics::IsGpuDualBufferTypeName(baseName)
                || BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(baseName);
            if(!isDual || !unwrapped || unwrapped->templateArgs.size() != 1u || !unwrapped->templateArgs[0].type)
                return nullptr;
            return m_symbols.unwrapTypeAlias(unwrapped->templateArgs[0].type);
        };
        const TypeRef* argUnwrapped = argTypeRef ? m_symbols.unwrapTypeAlias(argTypeRef) : nullptr;
        const MStringView argBaseResolved = argUnwrapped ? m_symbols.resolveBaseTypeName(argUnwrapped->name) : MStringView{};
        const b8 isOwnedDualSpanArg = BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(argBaseResolved);
        const b8 isOwnedDualRawArg = BuiltinTypeSemantics::IsGpuOwnedDualRawBufferTypeName(argBaseResolved);
        const b8 isOwnedDualTexArg = BuiltinTypeSemantics::IsGpuOwnedDualTextureTypeName(argBaseResolved);
        const b8 matchesDualSpanForSpanParam = [&]() -> b8{
            if(kpHandleKind != GpuHandleKind::Span || !kpUnwrapped || kpUnwrapped->templateArgs.size() != 1u || !kpUnwrapped->templateArgs[0].type)
                return false;
            const TypeRef* dualElem = extractDualSpanElemType(argTypeRef);
            const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(kpUnwrapped->templateArgs[0].type);
            return dualElem != nullptr && expectedElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(dualElem, expectedElem);
        }();
        const b8 matchesDualBufferForBufferParam = [&]() -> b8{
            if(kpHandleKind != GpuHandleKind::Buffer || !kpUnwrapped || kpUnwrapped->templateArgs.size() != 1u || !kpUnwrapped->templateArgs[0].type)
                return false;
            const TypeRef* dualElem = extractDualBufferElemType(argTypeRef);
            const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(kpUnwrapped->templateArgs[0].type);
            return dualElem != nullptr && expectedElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(dualElem, expectedElem);
        }();
        const b8 matchesDualRawForRawParam =
            (kpHandleKind == GpuHandleKind::RawBuffer || kpHandleKind == GpuHandleKind::RWRawBuffer)
            && (BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(argBaseResolved) || isOwnedDualRawArg);
        const b8 matchesDualTexForTexParam = [&]() -> b8{
            const b8 isDualCube = (kpHandleKind == GpuHandleKind::TextureCube)
                && BuiltinTypeSemantics::IsGpuDualTextureCubeTypeName(argBaseResolved);
            if(!isDualCube && (!isOwnedDualTexArg || !BuiltinTypeSemantics::MatchesGpuOwnedDualTextureType(kpHandleKind, argBaseResolved)))
                return false;
            if(!kpUnwrapped || kpUnwrapped->templateArgs.size() != 1u || !kpUnwrapped->templateArgs[0].type
                || !argUnwrapped || argUnwrapped->templateArgs.size() != 1u || !argUnwrapped->templateArgs[0].type)
                return false;
            const TypeRef* dualElem = m_symbols.unwrapTypeAlias(argUnwrapped->templateArgs[0].type);
            const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(kpUnwrapped->templateArgs[0].type);
            return dualElem != nullptr && expectedElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(dualElem, expectedElem);
        }();
        const b8 matchesDualAccelForAccelParam =
            kpHandleKind == GpuHandleKind::AccelStruct
            && BuiltinTypeSemantics::IsGpuDualAccelStructTypeName(argBaseResolved);
        const b8 canAutoStageReadOnly = !isCpuRun && takesCmdArg && kpMode == ParamPassingMode::In && argTypeRef != nullptr;
        const b8 canAutoStageWriteBack = !isCpuRun && takesCmdArg && (kpMode == ParamPassingMode::Mut || kpMode == ParamPassingMode::Out) && argTypeRef != nullptr;
        const b8 matchesAutoStageSpanOrBuffer =
            (canAutoStageReadOnly || canAutoStageWriteBack)
            && (kpHandleKind == GpuHandleKind::Span || kpHandleKind == GpuHandleKind::Buffer)
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type
            && !matchesDualSpanForSpanParam
            && !matchesDualBufferForBufferParam
            && !isOwnedDualSpanArg
            && !BuiltinTypeSemantics::IsGpuDualSpanTypeName(argBaseResolved)
            && !BuiltinTypeSemantics::IsGpuDualBufferTypeName(argBaseResolved)
            && matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u);
        const b8 matchesAutoStageRaw =
            ((canAutoStageReadOnly && kpHandleKind == GpuHandleKind::RawBuffer)
                || (canAutoStageWriteBack && kpHandleKind == GpuHandleKind::RWRawBuffer))
            && !matchesDualRawForRawParam
            && argBaseResolved != "GpuRawBuffer"
            && argBaseResolved != "GpuRWRawBuffer"
            && matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u);
        const b8 matchesAutoStageConstant =
            canAutoStageReadOnly
            && kpHandleKind == GpuHandleKind::Constant
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type
            && argBaseResolved != "GpuConstant"
            && matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u);

        if(!isCollectResources
            && (matchesDualSpanForSpanParam
                || matchesDualBufferForBufferParam
                || matchesDualRawForRawParam
                || matchesDualTexForTexParam)){
            if((paramNeedsMut || (matchesDualTexForTexParam && BuiltinTypeSemantics::IsGpuWritableHandleKind(kpHandleKind)))
                && !isPotentiallyMutableLvalueExpr(ownerClass, method, *arg, scope)){
                const b8 isOwnedDualArg = isOwnedDualSpanArg || isOwnedDualRawArg || isOwnedDualTexArg;
                reportError(errors, arg->span, isOwnedDualArg
                    ? "cannot pass read-only 'GpuOwnedDual*' resource to mutable GPU parameter"
                    : "cannot pass read-only 'GpuDual*' resource to mutable GPU parameter");
                paramOk = false;
            }
        }
        if(canAutoStageWriteBack && (matchesAutoStageSpanOrBuffer || matchesAutoStageRaw)){
            const b8 isConstSpanElem = (argBaseResolved == "Span"
                && argUnwrapped
                && !argUnwrapped->templateArgs.empty()
                && argUnwrapped->templateArgs[0].type
                && argUnwrapped->templateArgs[0].type->refMode == ParamPassingMode::In);
            if(!isPotentiallyMutableLvalueExpr(ownerClass, method, *arg, scope) || isConstSpanElem){
                reportError(errors, arg->span, "cannot pass read-only host container to mutable GPU parameter");
                paramOk = false;
            }
        }

        if(isCpuRun && (kpHandleKind == GpuHandleKind::Span || kpHandleKind == GpuHandleKind::Buffer)
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type){
            if(!matchesDualSpanForSpanParam && !matchesDualBufferForBufferParam && (!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u))){
                reportError(errors, arg->span, "CPU buffer argument to 'GpuRunCpu'/'GpuRunCpuParallel' must be a 'Span<T>'/'Vector<T>'/'Array<T, N>', 'GpuDualSpan<T>', 'GpuDualBuffer<T>', or 'GpuOwnedDualBuffer<T>' matching the kernel buffer element type");
                paramOk = false;
            }
        }
        else if(matchesDualSpanForSpanParam
            || matchesDualBufferForBufferParam
            || matchesDualRawForRawParam
            || matchesDualTexForTexParam
            || matchesDualAccelForAccelParam
            || matchesAutoStageSpanOrBuffer
            || matchesAutoStageRaw
            || matchesAutoStageConstant){
            // Dual / owned dual buffers/textures and read-only host containers/constants seamlessly adapt between CPU and GPU launches.
        }
        else if(isCpuRun && kpHandleKind == GpuHandleKind::Constant
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type){
            if(argTypeRef && !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU argument for 'GpuConstant<T>' must match the constant buffer element type 'T'");
                paramOk = false;
            }
        }
        else if(isCpuRun && (kpHandleKind == GpuHandleKind::RawBuffer || kpHandleKind == GpuHandleKind::RWRawBuffer)){
            if(!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU buffer argument for 'GpuRawBuffer'/'GpuRWRawBuffer' must be a 'Span<u8>'/'Vector<u8>'/'Array<u8, N>', 'GpuDualRawBuffer', or 'GpuOwnedDualRawBuffer'");
                paramOk = false;
            }
        }
        else if(isCpuRun && kpHandleKind == GpuHandleKind::Ptr
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type){
            if(!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU pointer argument to 'GpuRunCpu'/'GpuRunCpuParallel' must be a 'GpuCpuPtr<T>', 'Ptr<T>', or matching 'Span<T>'/'Vector<T>'/'Array<T, N>'");
                paramOk = false;
            }
        }
        else if(isCpuRun && BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(kpHandleKind)){
            if(!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU texture argument to 'GpuRunCpu'/'GpuRunCpuParallel' must be a matching 'GpuCpuTexture1D<T>', 'GpuCpuTexture2D<T>', 'GpuCpuTexture3D<T>', 'GpuCpuTexture2DArray<T>', 'GpuCpuTexture2DMS<T>', 'GpuCpuTextureCube<T>', or 'GpuCpuTextureCubeArray<T>'");
                paramOk = false;
            }
        }
        else if(isCpuRun && kpHandleKind == GpuHandleKind::AccelStruct){
            if(!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU acceleration-structure argument to 'GpuRunCpu'/'GpuRunCpuParallel' must be a 'GpuCpuAccelStruct' or 'GpuDualAccelStruct'");
                paramOk = false;
            }
        }
        else if(isCpuRun && (kpHandleKind == GpuHandleKind::Sampler || kpHandleKind == GpuHandleKind::SamplerComparison)){
            if(!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU sampler argument to 'GpuRunCpu'/'GpuRunCpuParallel' must be a matching 'GpuSampler'/'GpuCpuSampler' or 'GpuSamplerComparison'/'GpuCpuSamplerComparison'");
                paramOk = false;
            }
        }
        else if(isCpuRun && GpuPartitionAnalyzer::IsGpuHandleStructType(*kpType, m_symbols)){
            if(!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU struct argument to 'GpuRunCpu'/'GpuRunCpuParallel' must provide matching fields for all GPU handles and values");
                paramOk = false;
            }
        }
        else if(argTypeRef){
            if(!TypeComparator(m_symbols).areEquivalentIgnoringRefMode(argTypeRef, kpType)){
                reportError(errors, arg->span, "argument type does not match GPU parameter type");
                paramOk = false;
            }
        }
        else if(!isCpuRun){
            const MStringView argBase = inferExprBaseType(ownerClass, &method, *arg, scope);
            if(!argBase.empty() && !kpBase.empty() && argBase != kpBase){
                reportError(errors, arg->span, "argument type does not match GPU parameter type");
                paramOk = false;
            }
        }
        if(paramOk && isAutoDispatch && (kpHandleKind != GpuHandleKind::None || GpuPartitionAnalyzer::IsGpuHandleStructType(*kpType, m_symbols))){
            const b8 hasAutoCpuView = matchesDualSpanForSpanParam
                || matchesDualBufferForBufferParam
                || matchesDualRawForRawParam
                || matchesDualTexForTexParam
                || matchesDualAccelForAccelParam
                || matchesAutoStageSpanOrBuffer
                || matchesAutoStageRaw
                || matchesAutoStageConstant
                || (kpHandleKind == GpuHandleKind::Sampler && argBaseResolved == "GpuSampler")
                || (kpHandleKind == GpuHandleKind::SamplerComparison && argBaseResolved == "GpuSamplerComparison");
            if(!hasAutoCpuView){
                const b8 explicitThreshold = effectiveKernel ? effectiveKernel->hasGpuCpuThreshold : effectivePipeline->hasGpuCpuThreshold;
                if(explicitThreshold){
                    reportError(errors, arg->span, "'GpuDispatchAuto' requires CPU-accessible resources ('GpuOwnedDual*', 'GpuDual*', host containers, or host constant values) for all GPU resource parameters");
                    paramOk = false;
                }
                else
                    expr.gpuKernelCallKind = isVariant ? Expr::GpuKernelCallKind::DispatchVariant : Expr::GpuKernelCallKind::Dispatch;
            }
        }
        return paramOk;
    };

    auto validateTypedVariantAxisArgs = [&](
        const usize startIdx,
        const Span<const EnumDecl* const> expectedAxes,
        const b8 firstAlreadyChecked
    ) -> b8{
        b8 axisOk = true;
        if(startIdx + expectedAxes.size() > expr.arguments.size()){
            MString msg("expected ", m_arena);
            AppendUnsignedDecimal(msg, static_cast<u32>(expectedAxes.size()));
            msg.append(" typed variant enum arguments");
            reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
            return false;
        }
        for(usize ai = 0u; ai < expectedAxes.size(); ++ai){
            Expr* argExpr = expr.arguments[startIdx + ai];
            if(!argExpr){
                axisOk = false;
                continue;
            }
            if(!(firstAlreadyChecked && ai == 0u)){
                if(!checkExpr(ownerClass, scope, false, method, *argExpr, errors))
                    axisOk = false;
            }
            const EnumDecl* expectedEnum = expectedAxes[ai];
            const MStringView argBase = inferExprBaseType(ownerClass, &method, *argExpr, scope);
            if(expectedEnum && !argBase.empty() && argBase != expectedEnum->name){
                MString msg("variant axis argument mismatch; expected '", m_arena);
                msg.append(expectedEnum->name.data(), expectedEnum->name.size()).push_back('\'');
                reportError(errors, argExpr->span, MStringView(msg.data(), msg.size()));
                axisOk = false;
            }
        }
        return axisOk;
    };

    if(callKind == Expr::GpuKernelCallKind::VariantName){
        const GpuVariantTargetInfo* vt = m_symbols.findGpuVariantTargetQualified(targetQual, targetName);
        if(pipeline && expr.arguments.size() >= 2u && expr.arguments[1] && expr.arguments[1]->kind == ExprKind::StringLiteral){
            const GpuVariantStageInfo* st = vt ? m_symbols.findGpuVariantStage(*vt, expr.arguments[1]->text) : nullptr;
            if(!st){
                reportError(errors, expr.arguments[1]->span, "'[gpu_pipeline]' does not define the named public shader stage");
                return false;
            }
            if(st->overflow)
                recordBuiltinTypeHeader("GpuVariantString");
            expr.gpuVariantStageName = st->selectorMethodName;
            const usize expectedCount = st->sortedAxisEnums.size();
            if(expr.arguments.size() != 2u + expectedCount){
                reportError(errors, expr.span, "wrong number of variant axis enum arguments in 'GpuVariantName'");
                ok = false;
            }
            if(!validateTypedVariantAxisArgs(2u, Span<const EnumDecl* const>(st->sortedAxisEnums.data(), st->sortedAxisEnums.size()), false))
                ok = false;
            return ok;
        }
        if(!vt || vt->sortedAxisEnums.empty()){
            reportError(errors, targetIdent->span, "target does not declare any '[shader_define]' variant axes for 'GpuVariantName'");
            return false;
        }
        if(vt->overflow)
            recordBuiltinTypeHeader("GpuVariantString");
        if(expr.arguments.size() != 1u + vt->sortedAxisEnums.size()){
            reportError(errors, expr.span, "wrong number of variant axis enum arguments in 'GpuVariantName'");
            ok = false;
        }
        if(!validateTypedVariantAxisArgs(1u, Span<const EnumDecl* const>(vt->sortedAxisEnums.data(), vt->sortedAxisEnums.size()), false))
            ok = false;
        return ok;
    }

    usize argCursor = targetArgIdx + 1u;
    if(isVariant){
        const GpuVariantTargetInfo* vt = m_symbols.findGpuVariantTargetQualified(targetQual, targetName);
        if(!vt || vt->sortedAxisEnums.empty()){
            reportError(errors, targetIdent->span, "target does not declare any '[shader_define]' variant axes for typed variant launch");
            return false;
        }
        if(argCursor >= expr.arguments.size() || !expr.arguments[argCursor]){
            reportError(errors, expr.span, "variant launch intrinsic requires typed variant enum arguments");
            return false;
        }
        if(!validateTypedVariantAxisArgs(argCursor, Span<const EnumDecl* const>(vt->sortedAxisEnums.data(), vt->sortedAxisEnums.size()), false)){
            if(argCursor + vt->sortedAxisEnums.size() > expr.arguments.size())
                return false;
            ok = false;
        }
        expr.gpuVariantAxisArgCount = static_cast<u32>(vt->sortedAxisEnums.size());
        argCursor += vt->sortedAxisEnums.size();
    }

    if(callKind == Expr::GpuKernelCallKind::ParamsByteSize){
        if(expr.arguments.size() != 1u){
            reportError(errors, expr.span, "'GpuParamsByteSize' expects exactly 1 '[gpu_kernel]' or '[gpu_pipeline]' argument");
            ok = false;
        }
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::ShaderId || callKind == Expr::GpuKernelCallKind::WaveSize){
        const b8 isWaveSize = (callKind == Expr::GpuKernelCallKind::WaveSize);
        if(kernel){
            if(expr.arguments.size() != 1u){
                reportError(errors, expr.span, isWaveSize ? "'GpuWaveSize' for a '[gpu_kernel]' expects exactly 1 argument" : "'GpuShaderId' for a '[gpu_kernel]' expects exactly 1 argument");
                ok = false;
            }
            return ok;
        }
        if(expr.arguments.size() != 2u || !expr.arguments[1] || expr.arguments[1]->kind != ExprKind::StringLiteral || expr.arguments[1]->text.empty()){
            reportError(errors, expr.span, isWaveSize ? "'GpuWaveSize' for a '[gpu_pipeline]' requires a stage name string literal (e.g. \"compute\", \"fragment\")" : "'GpuShaderId' for a '[gpu_pipeline]' requires a stage name string literal (e.g. \"vertex\", \"fragment\")");
            return false;
        }
        if(!GpuPartitionAnalyzer::FindGpuPipelineMethodByName(*effectivePipeline, expr.arguments[1]->text)
            && !GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, expr.arguments[1]->text)){
            reportError(errors, expr.arguments[1]->span, "'[gpu_pipeline]' does not define the named public shader stage");
            ok = false;
        }
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::BuildSpecializations){
        MVector<const Stmt*> specConsts(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(effectiveKernel, effectivePipeline, m_symbols, m_arena, specConsts);
        expr.resolvedGpuSpecConstCount = static_cast<u32>(specConsts.size());
        if(expr.arguments.size() != 1u && expr.arguments.size() != 1u + specConsts.size()){
            reportError(errors, expr.span, "'GpuBuildSpecializations' expects either 1 argument (target) or 1 + s_SpecConstCount specialization value arguments");
            ok = false;
        }
        for(usize si = 0u; si < specConsts.size() && (1u + si) < expr.arguments.size(); ++si){
            if(specConsts[si] && expr.arguments[1u + si]){
                if(!validateSpecConstValueExpr(*specConsts[si], *expr.arguments[1u + si]))
                    ok = false;
            }
        }
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::BuildVertexAttributes){
        if(expr.arguments.size() < 1u || expr.arguments.size() > 2u){
            reportError(errors, expr.span, "'GpuBuildVertexAttributes' expects 1 or 2 arguments: (Pipeline[, bufferIndex])");
            return false;
        }
        if(expr.arguments.size() == 2u && expr.arguments[1]){
            if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[1], errors))
                ok = false;
            const MStringView idxBase = inferExprBaseType(ownerClass, &method, *expr.arguments[1], scope);
            if(!idxBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(idxBase)){
                reportError(errors, expr.arguments[1]->span, "'GpuBuildVertexAttributes' bufferIndex must be an integer scalar");
                ok = false;
            }
        }
        const MethodDecl* vsStage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, "vertex");
        const TypeRef* vsInType = (vsStage && !vsStage->params.empty() && vsStage->params[0].mode == ParamPassingMode::In
            && vsStage->params[0].shaderSemantic.empty() && vsStage->params[0].type)
            ? m_symbols.unwrapTypeAlias(resolveEffectiveParamType(vsStage->params[0].type))
            : nullptr;
        const ClassDecl* vertCls = GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(*effectivePipeline, m_symbols);
        if(!vertCls){
            reportError(errors, targetIdent->span, "'[gpu_pipeline]' does not define a vertex input struct on its 'vertex' stage");
            return false;
        }
        u32 attrCount = 0u;
        const Span<const FieldDecl* const> vertFields = vertCls->orderedFields.empty()
            ? Span<const FieldDecl* const>(vertCls->fields.data(), vertCls->fields.size())
            : Span<const FieldDecl* const>(vertCls->orderedFields.data(), vertCls->orderedFields.size());
        for(const FieldDecl* f : vertFields){
            if(!f || f->isStatic)
                continue;
            const TypeRef* fSubType = (f->type && !vertCls->templateParams.empty() && vsInType && !vsInType->templateArgs.empty())
                ? m_symbols.substituteTypeParams(*f->type, vertCls->templateParams, vsInType->templateArgs)
                : f->type;
            const TypeRef* fUnwrapped = fSubType ? m_symbols.unwrapTypeAlias(fSubType) : nullptr;
            const MStringView fBase = fUnwrapped ? m_symbols.resolveBaseTypeName(fUnwrapped->name) : (fSubType ? m_symbols.resolveBaseTypeName(fSubType->name) : MStringView{});
            if(f->vertexFormat.empty()
                && !(isDependentOuterTemplateCall && typeRefUsesEnclosingTemplateParam(typeRefUsesEnclosingTemplateParam, fUnwrapped ? fUnwrapped : fSubType, 0u))
                && BuiltinTypeSemantics::TryMapAdhdVertexTypeToRhiFormat(fBase).empty()){
                reportError(errors, f->span, "unsupported vertex attribute field type in 'GpuBuildVertexAttributes'");
                ok = false;
            }
            ++attrCount;
        }
        if(attrCount == 0u){
            reportError(errors, targetIdent->span, "vertex input struct contains no attribute fields");
            ok = false;
        }
        expr.resolvedGpuVertexAttrCount = attrCount;
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::PipelineStateKey || isPipelineStateBuilder){
        if(expr.arguments.size() != 1u){
            MString msg("'", m_arena);
            msg.append(callName.data(), callName.size()).append("' expects exactly 1 '[gpu_pipeline]' argument");
            reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
            return false;
        }
        const b8 hasVertexStage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, "vertex") != nullptr;
        const b8 hasMeshStage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, "mesh") != nullptr;
        const b8 hasFragmentStage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, "fragment") != nullptr;
        const b8 hasRayGenStage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, "raygeneration") != nullptr;
        const b8 isGraphicsOrMeshletPipeline = !hasRayGenStage && (hasVertexStage || hasMeshStage || hasFragmentStage);

        if(callKind == Expr::GpuKernelCallKind::PipelineStateKey){
            if(!isGraphicsOrMeshletPipeline && !hasRayGenStage){
                reportError(errors, targetIdent->span, "'GpuPipelineStateKey' requires a graphics, meshlet, fragment, or ray-tracing '[gpu_pipeline]'");
                return false;
            }
            return ok;
        }
        if(callKind == Expr::GpuKernelCallKind::BuildRayTracingStateConfig){
            if(!hasRayGenStage){
                reportError(errors, targetIdent->span, "'GpuBuildRayTracingStateConfig' requires a ray-tracing '[gpu_pipeline]' with a 'raygeneration' stage");
                return false;
            }
            return ok;
        }
        if(!isGraphicsOrMeshletPipeline){
            MString msg("'", m_arena);
            msg.append(callName.data(), callName.size()).append("' requires a graphics, meshlet, or fragment '[gpu_pipeline]'");
            reportError(errors, targetIdent->span, MStringView(msg.data(), msg.size()));
            return false;
        }
        if(callKind == Expr::GpuKernelCallKind::BuildFramebufferInfo && !effectivePipeline->pipelineState.hasDeclaredFramebufferInfo){
            reportError(errors, targetIdent->span, "'GpuBuildFramebufferInfo' requires '[rt_formats(...)]', '[depth_format(...)]', or '[sample_count(...)]' on '[gpu_pipeline]'");
            return false;
        }
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::CollectResources){
        struct CollectParam{
            ParamPassingMode::Enum mode;
            const TypeRef* type;
        };
        MVector<CollectParam> handleParams(m_arena);
        u32 leafCount = 0u;
        if(effectiveKernel){
            for(const ParamDecl& p : effectiveKernel->params){
                const TypeRef* pt = resolveEffectiveParamType(p.type);
                if(pt && GpuPartitionAnalyzer::ContainsGpuHandleField(*pt, m_symbols, false)){
                    handleParams.push_back(CollectParam{ p.mode, pt });
                    leafCount += GpuPartitionAnalyzer::CountGpuHandleLeaves(*pt, m_symbols);
                }
            }
        }
        else{
            MVector<GpuPipelineMergedParam> merged(m_arena);
            GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(*effectivePipeline, m_symbols, merged);
            for(const GpuPipelineMergedParam& mp : merged){
                const TypeRef* mt = resolveEffectiveParamType(mp.type);
                if(mt && GpuPartitionAnalyzer::ContainsGpuHandleField(*mt, m_symbols, false)){
                    handleParams.push_back(CollectParam{ mp.mode, mt });
                    leafCount += GpuPartitionAnalyzer::CountGpuHandleLeaves(*mt, m_symbols);
                }
            }
        }
        expr.resolvedGpuResourceCount = leafCount;
        if(expr.arguments.size() != argCursor + handleParams.size()){
            reportError(errors, expr.span, "wrong number of resource arguments in 'GpuCollectResources'");
            ok = false;
        }
        for(usize i = 0u; i < handleParams.size() && (argCursor + i) < expr.arguments.size(); ++i){
            if(!checkGpuParamArg(expr.arguments[argCursor + i], handleParams[i].mode, handleParams[i].type))
                ok = false;
        }
        return ok;
    }

    b8 firstLaunchArgChecked = false;
    expr.hasGpuSpecConstArg = false;
    if(callKind != Expr::GpuKernelCallKind::PackParams
        && argCursor < expr.arguments.size()
        && expr.arguments[argCursor])
    {
        MVector<const Stmt*> targetSpecConsts(m_arena);
        GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(effectiveKernel, effectivePipeline, m_symbols, m_arena, targetSpecConsts);
        if(!targetSpecConsts.empty()){
            const MStringView targetSimpleName = kernel ? kernel->name : pipeline->name;
            const MStringView specClsName = JoinScopedCppName(m_arena, targetSimpleName, "SpecConstants");
            if(const ClassDecl* specCls = m_symbols.findClassQualified(targetQual, specClsName)){
                if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[argCursor], errors))
                    ok = false;
                firstLaunchArgChecked = true;
                const TypeRef* firstArgType = inferExprTypeRef(ownerClass, &method, *expr.arguments[argCursor], scope);
                const TypeRef* firstUnw = firstArgType ? m_symbols.unwrapTypeAlias(firstArgType) : nullptr;
                const MStringView rawFirstBase = firstUnw
                    ? m_symbols.resolveBaseTypeName(firstUnw->name)
                    : inferExprBaseType(ownerClass, &method, *expr.arguments[argCursor], scope);
                const MStringView firstArgBase = (firstUnw && !firstUnw->nestedMemberName.empty())
                    ? JoinScopedCppName(m_arena, rawFirstBase, firstUnw->nestedMemberName)
                    : rawFirstBase;
                if(firstArgBase == specCls->name
                    || m_symbols.findClass(firstArgBase) == specCls
                    || (firstUnw && !firstUnw->nestedMemberName.empty() && m_symbols.findClassQualified(targetQual, JoinScopedCppName(m_arena, targetSimpleName, firstUnw->nestedMemberName)) == specCls))
                {
                    if(!specCls->templateParams.empty()){
                        b8 tmplMatch = firstUnw != nullptr && firstUnw->templateArgs.size() == targetTmplArgs.size();
                        for(usize ti = 0u; tmplMatch && ti < targetTmplArgs.size(); ++ti){
                            const TypeArg& a = firstUnw->templateArgs[ti];
                            const TypeArg& b = targetTmplArgs[ti];
                            if(a.type && b.type)
                                tmplMatch = TypeComparator(m_symbols).areEquivalentIgnoringRefMode(a.type, b.type);
                            else if(a.constantExpr && b.constantExpr)
                                tmplMatch = AreConstantTemplateArgsEquivalent(a, b, m_symbols);
                            else
                                tmplMatch = false;
                        }
                        if(!tmplMatch){
                            reportError(errors, expr.arguments[argCursor]->span, "'SpecConstants' template arguments must match target kernel/pipeline template arguments");
                            ok = false;
                        }
                    }
                    expr.hasGpuSpecConstArg = true;
                    ++argCursor;
                    firstLaunchArgChecked = false;
                }
            }
        }
    }

    auto checkIndirectOrCountArgs = [&](const usize argCursor, const usize firstParamIdx, const usize indirectScalarCount, const MStringView directCountError){
        if(isIndirect){
            if(argCursor < expr.arguments.size() && expr.arguments[argCursor]){
                if(!firstLaunchArgChecked && !checkExpr(ownerClass, scope, false, method, *expr.arguments[argCursor], errors))
                    ok = false;
                const TypeRef* ibType = inferExprTypeRef(ownerClass, &method, *expr.arguments[argCursor], scope);
                const TypeRef* ibUnw = ibType ? m_symbols.unwrapTypeAlias(ibType) : nullptr;
                const MStringView ibBase = ibUnw
                    ? m_symbols.resolveBaseTypeName(ibUnw->name)
                    : inferExprBaseType(ownerClass, &method, *expr.arguments[argCursor], scope);
                if(!ibBase.empty() && !BuiltinTypeSemantics::IsValidGpuIndirectBufferTypeName(ibBase)){
                    reportError(errors, expr.arguments[argCursor]->span, "indirect buffer argument must be a 'BufferHandle', 'GpuBuffer', 'GpuSpan', 'GpuRawBuffer', 'GpuRWRawBuffer', 'Ptr', or a dual/owned-dual buffer");
                    ok = false;
                }
            }
            for(usize k = 1u; k <= indirectScalarCount && (argCursor + k) < expr.arguments.size(); ++k){
                Expr* scalarArg = expr.arguments[argCursor + k];
                if(!scalarArg)
                    continue;
                if(!checkExpr(ownerClass, scope, false, method, *scalarArg, errors))
                    ok = false;
                const MStringView scalarBase = inferExprBaseType(ownerClass, &method, *scalarArg, scope);
                if(!scalarBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(scalarBase)){
                    reportError(errors, scalarArg->span, (k == 1u)
                        ? "indirect dispatch/draw byte offset must be an integer scalar"
                        : "indirect draw count must be an integer scalar");
                    ok = false;
                }
            }
            return;
        }
        const usize countEndIdx = expr.arguments.size() < firstParamIdx ? expr.arguments.size() : firstParamIdx;
        for(usize i = argCursor; i < countEndIdx; ++i){
            Expr* cntArg = expr.arguments[i];
            if(!cntArg)
                continue;
            if(!(i == argCursor && firstLaunchArgChecked) && !checkExpr(ownerClass, scope, false, method, *cntArg, errors))
                ok = false;
            const MStringView cntBase = inferExprBaseType(ownerClass, &method, *cntArg, scope);
            if(!cntBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(cntBase)){
                reportError(errors, cntArg->span, directCountError);
                ok = false;
            }
        }
    };

    auto checkSameCallGpuAliasing = [&](const usize firstParamIdx, const auto& getParamAt){
        if(callKind == Expr::GpuKernelCallKind::PackParams)
            return;
        enum class PathRootKind : u8{ LocalOrParam, ThisMember, StaticField };
        enum class PathStepKind : u8{ Field, Index };
        struct PathStep{
            PathStepKind kind = PathStepKind::Field;
            MStringView name;
            i64 indexVal = 0;
        };
        struct ResourcePath{
            PathRootKind rootKind = PathRootKind::LocalOrParam;
            const void* rootDecl = nullptr;
            const ClassDecl* staticOwnerCls = nullptr;
            MStringView rootName;
            MVector<PathStep> steps;
            explicit ResourcePath(MetaArena& arena)noexcept : steps(arena){}
        };
        auto tryBuildResourcePath = [&](const Expr& rawExpr, ResourcePath& outPath) -> b8{
            const auto unwrapExpr = [](const Expr* e) -> const Expr*{
                while(e){
                    if(e->kind == ExprKind::Cast && e->lhs)
                        e = e->lhs;
                    else
                        break;
                }
                return e;
            };
            const auto build = [&](const auto& self, const Expr* e, ResourcePath& dst) -> b8{
                e = unwrapExpr(e);
                if(!e)
                    return false;
                if(e->kind == ExprKind::Identifier && !e->text.empty()){
                    if(const ScopedVarInfo* sv = FindScopedVar(scope, e->text)){
                        dst.rootKind = PathRootKind::LocalOrParam;
                        dst.rootDecl = sv->declStmt;
                        dst.rootName = sv->name;
                        return true;
                    }
                    if(ownerClass){
                        if(const FieldDecl* f = SymbolTable::FindClassField(*ownerClass, e->text)){
                            dst.rootKind = f->isStatic ? PathRootKind::StaticField : PathRootKind::ThisMember;
                            dst.rootDecl = f;
                            dst.staticOwnerCls = f->isStatic ? ownerClass : nullptr;
                            dst.rootName = f->name;
                            return true;
                        }
                    }
                    dst.rootKind = PathRootKind::LocalOrParam;
                    dst.rootDecl = nullptr;
                    dst.rootName = e->text;
                    return true;
                }
                if(e->kind == ExprKind::ThisMember){
                    dst.rootKind = PathRootKind::ThisMember;
                    dst.rootDecl = ownerClass ? SymbolTable::FindClassField(*ownerClass, e->text) : nullptr;
                    dst.rootName = e->text;
                    return true;
                }
                if(e->kind == ExprKind::ScopeAccess && e->scopeChain.size() >= 2u){
                    const usize scSize = e->scopeChain.size();
                    const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(e->scopeChain.data(), scSize - 2u), e->hasLeadingScope, m_arena);
                    if(const ClassDecl* scCls = m_symbols.findClassQualified(qual, e->scopeChain[scSize - 2u])){
                        if(const FieldDecl* sf = SymbolTable::FindClassField(*scCls, e->scopeChain[scSize - 1u]); sf && sf->isStatic){
                            dst.rootKind = PathRootKind::StaticField;
                            dst.rootDecl = sf;
                            dst.staticOwnerCls = scCls;
                            dst.rootName = sf->name;
                            return true;
                        }
                    }
                    return false;
                }
                if(e->kind == ExprKind::MemberAccess && e->lhs && !e->text.empty()){
                    const Expr* const lhsU = unwrapExpr(e->lhs);
                    if(lhsU && lhsU->kind == ExprKind::Identifier && lhsU->text == KeywordSemantics::s_This){
                        dst.rootKind = PathRootKind::ThisMember;
                        dst.rootDecl = ownerClass ? SymbolTable::FindClassField(*ownerClass, e->text) : nullptr;
                        dst.rootName = e->text;
                        return true;
                    }
                    if(!self(self, e->lhs, dst))
                        return false;
                    dst.steps.push_back(PathStep{ PathStepKind::Field, e->text, 0 });
                    return true;
                }
                if(e->kind == ExprKind::Index && e->lhs && e->rhs){
                    i64 idxVal = 0;
                    if(!TryEvaluateExprConstant(e->rhs, m_symbols, 0u, nullptr, idxVal))
                        return false;
                    if(!self(self, e->lhs, dst))
                        return false;
                    dst.steps.push_back(PathStep{ PathStepKind::Index, {}, idxVal });
                    return true;
                }
                return false;
            };
            outPath.steps.clear();
            return build(build, &rawExpr, outPath);
        };
        const auto pathsAlias = [](const ResourcePath& a, const ResourcePath& b)noexcept -> b8{
            if(a.rootKind != b.rootKind || a.staticOwnerCls != b.staticOwnerCls)
                return false;
            if(a.rootDecl && b.rootDecl){
                if(a.rootDecl != b.rootDecl)
                    return false;
            }
            else if(a.rootName != b.rootName){
                return false;
            }
            const usize minSteps = (a.steps.size() < b.steps.size()) ? a.steps.size() : b.steps.size();
            for(usize i = 0u; i < minSteps; ++i){
                if(a.steps[i].kind != b.steps[i].kind)
                    return false;
                if(a.steps[i].kind == PathStepKind::Field && a.steps[i].name != b.steps[i].name)
                    return false;
                if(a.steps[i].kind == PathStepKind::Index && a.steps[i].indexVal != b.steps[i].indexVal)
                    return false;
            }
            return true;
        };

        struct UsedResourceAccess{
            ResourcePath path;
            b8 isWrite = false;
            SourceSpan span{};
        };
        MVector<UsedResourceAccess> accesses(m_arena);
        if(isIndirect && argCursor < expr.arguments.size() && expr.arguments[argCursor]){
            ResourcePath path(m_arena);
            if(tryBuildResourcePath(*expr.arguments[argCursor], path))
                accesses.push_back(UsedResourceAccess{ Move(path), false, expr.arguments[argCursor]->span });
        }
        for(usize pi = 0u; (firstParamIdx + pi) < expr.arguments.size(); ++pi){
            const Expr* arg = expr.arguments[firstParamIdx + pi];
            if(!arg)
                continue;
            const Pair<ParamPassingMode::Enum, const TypeRef*> paramInfo = getParamAt(pi);
            const ParamPassingMode::Enum kpMode = paramInfo.first();
            const TypeRef* const kpType = paramInfo.second();
            if(!kpType || !GpuPartitionAnalyzer::ContainsGpuHandleField(*kpType, m_symbols, false))
                continue;
            const TypeRef* kpUnw = m_symbols.unwrapTypeAlias(kpType);
            const MStringView kpBase = m_symbols.resolveBaseTypeName(kpUnw ? kpUnw->name : kpType->name);
            const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(kpBase);
            const b8 isWrite = (kpMode == ParamPassingMode::Mut
                || kpMode == ParamPassingMode::Out
                || BuiltinTypeSemantics::IsGpuInherentWritableHandleKind(hk)
                || (hk == GpuHandleKind::None && GpuPartitionAnalyzer::ContainsGpuHandleField(*kpType, m_symbols, true)));
            ResourcePath path(m_arena);
            if(tryBuildResourcePath(*arg, path))
                accesses.push_back(UsedResourceAccess{ Move(path), isWrite, arg->span });
        }
        for(usize ai = 0u; ai < accesses.size(); ++ai){
            for(usize bi = ai + 1u; bi < accesses.size(); ++bi){
                if(!(accesses[ai].isWrite || accesses[bi].isWrite))
                    continue;
                if(pathsAlias(accesses[ai].path, accesses[bi].path)){
                    reportError(errors, accesses[bi].span, "aliased GPU resource passed to multiple parameters in the same launch with at least one writable access");
                    ok = false;
                }
            }
        }
    };

    if(effectiveKernel){
        if(isAutoDispatch && effectiveKernel->gpuCpuThresholdParallel)
            method.usesTaskScope = true;
        if((isCpuRun || (isAutoDispatch && effectiveKernel->hasGpuCpuThreshold)) && !isDependentOuterTemplateCall){
            MVector<TypeArg> argsCopy(m_arena);
            argsCopy.reserve(targetTmplArgs.size());
            for(const TypeArg& ta : targetTmplArgs)
                argsCopy.push_back(ta);
            m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{
                targetIdent->span,
                effectiveKernel,
                nullptr,
                targetTmplParams,
                Move(argsCopy),
                "'[gpu_kernel]' uses shader-only intrinsics or unsupported resource types and cannot run on CPU"
            });
        }
        const usize dimCount = effectiveKernel->gpuKernelDim;
        const usize launchArgCount = isIndirect ? 2u : dimCount;
        const usize firstParamIdx = argCursor + launchArgCount;
        const usize expectedArgs = firstParamIdx + effectiveKernel->params.size();
        if(expr.arguments.size() != expectedArgs){
            MString msg("wrong number of arguments in '", m_arena);
            msg.append(callName.data(), callName.size()).append("' for '[gpu_kernel]'");
            reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
            ok = false;
        }

        checkIndirectOrCountArgs(argCursor, firstParamIdx, 1u, "dispatch thread/group count must be an integer scalar");

        for(usize pi = 0u; pi < effectiveKernel->params.size() && (firstParamIdx + pi) < expr.arguments.size(); ++pi){
            if(!checkGpuParamArg(expr.arguments[firstParamIdx + pi], effectiveKernel->params[pi].mode, resolveEffectiveParamType(effectiveKernel->params[pi].type)))
                ok = false;
        }
        checkSameCallGpuAliasing(firstParamIdx, [&](const usize pi) -> Pair<ParamPassingMode::Enum, const TypeRef*>{
            if(pi >= effectiveKernel->params.size())
                return { ParamPassingMode::In, nullptr };
            return { effectiveKernel->params[pi].mode, resolveEffectiveParamType(effectiveKernel->params[pi].type) };
        });
        return ok;
    }

    // Pipeline target: Draw*, DrawIndexed*, DrawIndirect*, DrawIndexedIndirect*, DispatchMesh*, DispatchMeshIndirect*, DispatchRays*, Dispatch*, DispatchGroups*, DispatchIndirect*, RunCpu*, PackParams
    const b8 isPipelineComputeElementDispatch =
        callKind == Expr::GpuKernelCallKind::Dispatch
        || callKind == Expr::GpuKernelCallKind::DispatchVariant
        || isAutoDispatch;
    const b8 isPipelineComputeLaunch =
        isPipelineComputeElementDispatch
        || callKind == Expr::GpuKernelCallKind::DispatchGroups
        || callKind == Expr::GpuKernelCallKind::DispatchGroupsVariant
        || isComputeIndirect;
    const MethodDecl* pipelineComputeMethod = nullptr;
    if(isPipelineOnlyLaunch){
        const MStringView reqStage = isRayLaunch ? MStringView("raygeneration") : (isMeshLaunch ? MStringView("mesh") : MStringView("vertex"));
        const b8 hasPrimary = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, reqStage) != nullptr;
        if(!hasPrimary){
            reportError(errors, targetIdent->span, isRayLaunch
                ? "'GpuDispatchRays*' requires a '[gpu_pipeline]' with a 'raygeneration' stage"
                : (isMeshLaunch
                    ? "'GpuDispatchMesh*' requires a '[gpu_pipeline]' with a 'mesh' stage"
                    : "'GpuDraw*' requires a '[gpu_pipeline]' with a 'vertex' stage"));
            ok = false;
        }
    }
    else if(isPipelineComputeLaunch || isCpuRun){
        pipelineComputeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*effectivePipeline, "compute");
        if(!pipelineComputeMethod){
            reportError(errors, targetIdent->span, isCpuRun
                ? "'GpuRunCpu*' on a '[gpu_pipeline]' requires a 'compute' stage"
                : "'GpuDispatch*'/'GpuDispatchGroups*'/'GpuDispatchIndirect*' on a '[gpu_pipeline]' requires a 'compute' stage");
            ok = false;
        }
        else{
            if(isAutoDispatch && effectivePipeline->gpuCpuThresholdParallel)
                method.usesTaskScope = true;
            if((isCpuRun || (isAutoDispatch && effectivePipeline->hasGpuCpuThreshold)) && !isDependentOuterTemplateCall){
                MVector<TypeArg> argsCopy(m_arena);
                argsCopy.reserve(targetTmplArgs.size());
                for(const TypeArg& ta : targetTmplArgs)
                    argsCopy.push_back(ta);
                m_pendingCpuRunChecks.push_back(PendingCpuRunCheck{
                    targetIdent->span,
                    nullptr,
                    effectivePipeline,
                    targetTmplParams,
                    Move(argsCopy),
                    "'[gpu_pipeline]' 'compute' stage uses shader-only intrinsics or unsupported resource types and cannot run on CPU"
                });
            }
        }
    }

    MVector<GpuPipelineMergedParam> launchParams(m_arena);
    if(isCpuRun && pipelineComputeMethod){
        for(usize pi = 0u; pi < pipelineComputeMethod->params.size(); ++pi){
            const ParamDecl& p = pipelineComputeMethod->params[pi];
            if(!p.type || GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*effectivePipeline, *pipelineComputeMethod, pi, p, m_symbols))
                continue;
            const TypeRef* effParamType = resolveEffectiveParamType(p.type);
            const TypeRef* unwrapped = effParamType ? m_symbols.unwrapTypeAlias(effParamType) : nullptr;
            const MStringView baseName = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : (effParamType ? effParamType->name : MStringView{}));
            launchParams.push_back(GpuPipelineMergedParam{
                p.mode,
                effParamType,
                p.name,
                p.span,
                BuiltinTypeSemantics::ClassifyGpuHandleType(baseName),
                p.isGloballyCoherent
            });
        }
    }
    else{
        GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(*effectivePipeline, m_symbols, launchParams);
        for(GpuPipelineMergedParam& mp : launchParams){
            if(mp.type)
                mp.type = resolveEffectiveParamType(mp.type);
        }
    }

    if(callKind == Expr::GpuKernelCallKind::PackParams && launchParams.empty()){
        reportError(errors, targetIdent->span, "'GpuPackParams' requires a '[gpu_pipeline]' with at least one stage parameter");
        return false;
    }

    const usize pipelineComputeDim = pipelineComputeMethod
        ? static_cast<usize>(GpuPartitionAnalyzer::ComputeThreadgroupDim(*pipelineComputeMethod))
        : 1u;
    const usize countArgCount = isIndirect
        ? (1u + static_cast<usize>(kindDesc.indirectScalarCount))
        : (isPipelineComputeElementDispatch ? pipelineComputeDim : static_cast<usize>(kindDesc.pipelineTypedCastArgCount));

    const usize firstParamIdx = argCursor + countArgCount;
    const usize expectedArgs = firstParamIdx + launchParams.size();
    if(expr.arguments.size() != expectedArgs){
        MString msg("wrong number of arguments in '", m_arena);
        msg.append(callName.data(), callName.size()).append("' for '[gpu_pipeline]'");
        reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
        ok = false;
    }

    checkIndirectOrCountArgs(
        argCursor,
        firstParamIdx,
        isPipelineComputeElementDispatch ? pipelineComputeDim : static_cast<usize>(kindDesc.indirectScalarCount),
        "draw or dispatch count must be an integer scalar"
    );

    for(usize pi = 0u; pi < launchParams.size() && (firstParamIdx + pi) < expr.arguments.size(); ++pi){
        if(!checkGpuParamArg(expr.arguments[firstParamIdx + pi], launchParams[pi].mode, launchParams[pi].type))
            ok = false;
    }
    checkSameCallGpuAliasing(firstParamIdx, [&](const usize pi) -> Pair<ParamPassingMode::Enum, const TypeRef*>{
        if(pi >= launchParams.size())
            return { ParamPassingMode::In, nullptr };
        return { launchParams[pi].mode, launchParams[pi].type };
    });

    return ok;
}

TypeChecker::GpuVariantScopeCallMatch TypeChecker::resolveGpuVariantScopeCall(
    const MStringView qual,
    const MStringView targetName,
    const MStringView memberName
)const noexcept{
    const GpuVariantTargetInfo* const vt = m_symbols.findGpuVariantTargetQualified(qual, targetName);
    if(!vt)
        return {};
    if(memberName == "VariantName")
        return { vt, nullptr };
    const GpuVariantStageInfo* const st = m_symbols.findGpuVariantStage(*vt, memberName);
    if(!st)
        return {};
    return { vt, st };
}

b8 TypeChecker::deduceGpuHostIntrinsicTemplateArgs(
    const ClassDecl* const ownerClass,
    const MethodDecl& enclosingMethod,
    const Span<const ScopedVarInfo> scope,
    const Expr::GpuKernelCallKind::Enum callKind,
    const Expr::GpuKernelCallKindDesc& kindDesc,
    const Expr& callExpr,
    const usize targetArgIdx,
    const MStringView targetQual,
    const MStringView targetName,
    MethodDecl* const kernel,
    ClassDecl* const pipeline,
    const Span<const TemplateParamDecl> targetTmplParams,
    MVector<TypeArg>& outDeducedArgs,
    MStringView& outErrorMsg
)const{
    const b8 isMetadataNoParamCall = (
        callKind == Expr::GpuKernelCallKind::ShaderId
        || callKind == Expr::GpuKernelCallKind::WaveSize
        || callKind == Expr::GpuKernelCallKind::ParamsByteSize
        || callKind == Expr::GpuKernelCallKind::PipelineStateKey
        || callKind == Expr::GpuKernelCallKind::BuildSpecializations
        || callKind == Expr::GpuKernelCallKind::BuildVertexAttributes
        || kindDesc.isPipelineStateBuilder
    );
    if(isMetadataNoParamCall){
        outErrorMsg = "templated '[gpu_kernel]' or '[gpu_pipeline]' requires explicit template arguments";
        return false;
    }

    usize deduceCursor = targetArgIdx + 1u;
    if(kindDesc.isVariant){
        if(const GpuVariantTargetInfo* const vt = m_symbols.findGpuVariantTargetQualified(targetQual, targetName))
            deduceCursor += vt->sortedAxisEnums.size();
    }
    if(deduceCursor < callExpr.arguments.size() && callExpr.arguments[deduceCursor]){
        const TypeRef* const argType = inferExprTypeRef(ownerClass, &enclosingMethod, *callExpr.arguments[deduceCursor], scope);
        const TypeRef* const argUnw = argType ? m_symbols.unwrapTypeAlias(argType) : nullptr;
        const MStringView rawBase = argUnw
            ? m_symbols.resolveBaseTypeName(argUnw->name)
            : inferExprBaseType(ownerClass, &enclosingMethod, *callExpr.arguments[deduceCursor], scope);
        const MStringView argSpecName = (argUnw && !argUnw->nestedMemberName.empty())
            ? JoinScopedCppName(m_arena, rawBase, argUnw->nestedMemberName)
            : rawBase;
        const ClassDecl* argSpecCls = m_symbols.findClass(argSpecName);
        if(!argSpecCls && argUnw && !argUnw->nestedMemberName.empty())
            argSpecCls = m_symbols.findClassQualified(targetQual, JoinScopedCppName(m_arena, targetName, argUnw->nestedMemberName));
        if(argSpecCls && argSpecCls->isGpuSpecConstants)
            ++deduceCursor;
    }
    if(callKind != Expr::GpuKernelCallKind::CollectResources && callKind != Expr::GpuKernelCallKind::PackParams){
        const b8 isDispatchGroupsCall = (
            callKind == Expr::GpuKernelCallKind::DispatchGroups
            || callKind == Expr::GpuKernelCallKind::DispatchGroupsVariant
        );
        const b8 isIndirect = kindDesc.isIndirect();
        if(kernel){
            const usize kDim = (kernel->gpuKernelDim >= 1u && kernel->gpuKernelDim <= 3u) ? kernel->gpuKernelDim : 1u;
            deduceCursor += isIndirect ? 2u : (isDispatchGroupsCall ? 3u : kDim);
        }
        else if(pipeline){
            if(kindDesc.isPipelineOnlyLaunch)
                deduceCursor += isIndirect ? (1u + kindDesc.indirectScalarCount) : kindDesc.pipelineTypedCastArgCount;
            else if(isIndirect)
                deduceCursor += 2u;
            else if(isDispatchGroupsCall)
                deduceCursor += 3u;
            else{
                const MethodDecl* cs = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*pipeline, "compute");
                const usize pDim = cs ? static_cast<usize>(GpuPartitionAnalyzer::ComputeThreadgroupDim(*cs)) : 1u;
                deduceCursor += pDim;
            }
        }
    }

    MVector<const TypeRef*> paramTypes(m_arena);
    if(kernel){
        paramTypes.reserve(kernel->params.size());
        for(const ParamDecl& kp : kernel->params){
            if(callKind == Expr::GpuKernelCallKind::CollectResources
                && (!kp.type || !GpuPartitionAnalyzer::ContainsGpuHandleField(*kp.type, m_symbols, false))){
                continue;
            }
            paramTypes.push_back(kp.type);
        }
    }
    else if(pipeline){
        prepareGpuPipelineStageIoParams(*pipeline);
        MVector<GpuPipelineMergedParam> merged(m_arena);
        GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(*pipeline, m_symbols, merged);
        paramTypes.reserve(merged.size());
        for(const GpuPipelineMergedParam& mp : merged){
            if(callKind == Expr::GpuKernelCallKind::CollectResources
                && (!mp.type || !GpuPartitionAnalyzer::ContainsGpuHandleField(*mp.type, m_symbols, false))){
                continue;
            }
            paramTypes.push_back(mp.type);
        }
    }

    const Span<const Expr* const> paramArgs = (deduceCursor < callExpr.arguments.size())
        ? Span<const Expr* const>(callExpr.arguments.data() + deduceCursor, callExpr.arguments.size() - deduceCursor)
        : Span<const Expr* const>{};
    if(!CallableTemplateDeduction(*this).deduceGpuTargetArgs(
        ownerClass,
        &enclosingMethod,
        targetTmplParams,
        Span<const TypeRef* const>(paramTypes.data(), paramTypes.size()),
        paramArgs,
        scope,
        outDeducedArgs,
        outErrorMsg
    )){
        if(outErrorMsg.empty())
            outErrorMsg = "templated '[gpu_kernel]' or '[gpu_pipeline]' requires explicit template arguments";
        return false;
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

