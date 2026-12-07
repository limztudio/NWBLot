// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include <core/metascript/adhd/ast/builtin_type_semantics.h>

#include "type_checker.h"
#include "callable_argument_checker.h"
#include "callable_template_deduction.h"

#include "borrow_lifetime_analyzer.h"
#include "gpu_partition_analyzer.h"
#include "lambda_capture_analyzer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_resolver.h"
#include "../material_metadata.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TypeChecker::checkCallExpr(ClassDecl* ownerClass, const Span<ScopedVarInfo> scope, const b8 isMutationTarget, MethodDecl& method, Expr& expr, MVector<ParseError>& errors){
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
                auto classifyGpuIntrinsic = [](const MStringView fnName, Expr::GpuKernelCallKind::Enum& outKind, b8& outIsGraph)noexcept -> b8{
                    outIsGraph = false;
                    MStringView effectiveName = fnName;
                    if(fnName.starts_with("GpuGraph")){
                        effectiveName = fnName.substr(8u);
                        auto classifyLaunchSuffix = [](const MStringView suffix, Expr::GpuKernelCallKind::Enum& kind)noexcept -> b8{
                            if(suffix == "Dispatch"){ kind = Expr::GpuKernelCallKind::Dispatch; return true; }
                            if(suffix == "DispatchVariant"){ kind = Expr::GpuKernelCallKind::DispatchVariant; return true; }
                            if(suffix == "DispatchIndirect"){ kind = Expr::GpuKernelCallKind::DispatchIndirect; return true; }
                            if(suffix == "DispatchIndirectVariant"){ kind = Expr::GpuKernelCallKind::DispatchIndirectVariant; return true; }
                            if(suffix == "DispatchGroups"){ kind = Expr::GpuKernelCallKind::DispatchGroups; return true; }
                            if(suffix == "DispatchGroupsVariant"){ kind = Expr::GpuKernelCallKind::DispatchGroupsVariant; return true; }
                            if(suffix == "Draw"){ kind = Expr::GpuKernelCallKind::Draw; return true; }
                            if(suffix == "DrawVariant"){ kind = Expr::GpuKernelCallKind::DrawVariant; return true; }
                            if(suffix == "DrawIndexed"){ kind = Expr::GpuKernelCallKind::DrawIndexed; return true; }
                            if(suffix == "DrawIndexedVariant"){ kind = Expr::GpuKernelCallKind::DrawIndexedVariant; return true; }
                            if(suffix == "DrawIndirect"){ kind = Expr::GpuKernelCallKind::DrawIndirect; return true; }
                            if(suffix == "DrawIndirectVariant"){ kind = Expr::GpuKernelCallKind::DrawIndirectVariant; return true; }
                            if(suffix == "DrawIndexedIndirect"){ kind = Expr::GpuKernelCallKind::DrawIndexedIndirect; return true; }
                            if(suffix == "DrawIndexedIndirectVariant"){ kind = Expr::GpuKernelCallKind::DrawIndexedIndirectVariant; return true; }
                            if(suffix == "DispatchMesh"){ kind = Expr::GpuKernelCallKind::DispatchMesh; return true; }
                            if(suffix == "DispatchMeshVariant"){ kind = Expr::GpuKernelCallKind::DispatchMeshVariant; return true; }
                            if(suffix == "DispatchMeshIndirect"){ kind = Expr::GpuKernelCallKind::DispatchMeshIndirect; return true; }
                            if(suffix == "DispatchMeshIndirectVariant"){ kind = Expr::GpuKernelCallKind::DispatchMeshIndirectVariant; return true; }
                            if(suffix == "DispatchRays"){ kind = Expr::GpuKernelCallKind::DispatchRays; return true; }
                            if(suffix == "DispatchRaysVariant"){ kind = Expr::GpuKernelCallKind::DispatchRaysVariant; return true; }
                            return false;
                        };
                        if(classifyLaunchSuffix(effectiveName, outKind)){
                            outIsGraph = true;
                            return true;
                        }
                        return false;
                    }
                    if(fnName == "GpuDispatch"){ outKind = Expr::GpuKernelCallKind::Dispatch; return true; }
                    if(fnName == "GpuDispatchVariant"){ outKind = Expr::GpuKernelCallKind::DispatchVariant; return true; }
                    if(fnName == "GpuDispatchIndirect"){ outKind = Expr::GpuKernelCallKind::DispatchIndirect; return true; }
                    if(fnName == "GpuDispatchIndirectVariant"){ outKind = Expr::GpuKernelCallKind::DispatchIndirectVariant; return true; }
                    if(fnName == "GpuDispatchGroups"){ outKind = Expr::GpuKernelCallKind::DispatchGroups; return true; }
                    if(fnName == "GpuDispatchGroupsVariant"){ outKind = Expr::GpuKernelCallKind::DispatchGroupsVariant; return true; }
                    if(fnName == "GpuDraw"){ outKind = Expr::GpuKernelCallKind::Draw; return true; }
                    if(fnName == "GpuDrawVariant"){ outKind = Expr::GpuKernelCallKind::DrawVariant; return true; }
                    if(fnName == "GpuDrawIndexed"){ outKind = Expr::GpuKernelCallKind::DrawIndexed; return true; }
                    if(fnName == "GpuDrawIndexedVariant"){ outKind = Expr::GpuKernelCallKind::DrawIndexedVariant; return true; }
                    if(fnName == "GpuDrawIndirect"){ outKind = Expr::GpuKernelCallKind::DrawIndirect; return true; }
                    if(fnName == "GpuDrawIndirectVariant"){ outKind = Expr::GpuKernelCallKind::DrawIndirectVariant; return true; }
                    if(fnName == "GpuDrawIndexedIndirect"){ outKind = Expr::GpuKernelCallKind::DrawIndexedIndirect; return true; }
                    if(fnName == "GpuDrawIndexedIndirectVariant"){ outKind = Expr::GpuKernelCallKind::DrawIndexedIndirectVariant; return true; }
                    if(fnName == "GpuDispatchMesh"){ outKind = Expr::GpuKernelCallKind::DispatchMesh; return true; }
                    if(fnName == "GpuDispatchMeshVariant"){ outKind = Expr::GpuKernelCallKind::DispatchMeshVariant; return true; }
                    if(fnName == "GpuDispatchMeshIndirect"){ outKind = Expr::GpuKernelCallKind::DispatchMeshIndirect; return true; }
                    if(fnName == "GpuDispatchMeshIndirectVariant"){ outKind = Expr::GpuKernelCallKind::DispatchMeshIndirectVariant; return true; }
                    if(fnName == "GpuDispatchRays"){ outKind = Expr::GpuKernelCallKind::DispatchRays; return true; }
                    if(fnName == "GpuDispatchRaysVariant"){ outKind = Expr::GpuKernelCallKind::DispatchRaysVariant; return true; }
                    if(fnName == "GpuPackParams"){ outKind = Expr::GpuKernelCallKind::PackParams; return true; }
                    if(fnName == "GpuParamsByteSize"){ outKind = Expr::GpuKernelCallKind::ParamsByteSize; return true; }
                    if(fnName == "GpuCollectResources"){ outKind = Expr::GpuKernelCallKind::CollectResources; return true; }
                    if(fnName == "GpuShaderId"){ outKind = Expr::GpuKernelCallKind::ShaderId; return true; }
                    if(fnName == "GpuBuildVertexAttributes"){ outKind = Expr::GpuKernelCallKind::BuildVertexAttributes; return true; }
                    if(fnName == "GpuRunCpu"){ outKind = Expr::GpuKernelCallKind::RunCpu; return true; }
                    if(fnName == "GpuRunCpuParallel"){ outKind = Expr::GpuKernelCallKind::RunCpuParallel; return true; }
                    return false;
                };
                if(expr.lhs->text == "GpuLoadMaterial" && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkGpuLoadMaterialCall(ownerClass, scope, isMutationTarget, method, expr, errors);
                Expr::GpuKernelCallKind::Enum callKind = Expr::GpuKernelCallKind::None;
                b8 isGraph = false;
                if(classifyGpuIntrinsic(expr.lhs->text, callKind, isGraph) && !m_symbols.findFreeFunction(expr.lhs->text) && !FindScopedVar(scope, expr.lhs->text))
                    return checkGpuHostIntrinsicCall(ownerClass, scope, isMutationTarget, method, expr, callKind, isGraph, errors);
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
            const b8 isUserObjType = m_symbols.hasTypeSymbol(objType) || FindTemplateParam(ownerClass, &method, objType) != nullptr;
            const BuiltinReceiverMethodInfo* builtinRecvInfo = !isUserObjType
                ? FindBuiltinReceiverMethod(objType, mName)
                : m_symbols.findInheritedBuiltinReceiverMethod(targetCls, targetIface, mName);
            if(!isUserObjType && builtinRecvInfo)
                builtinReceiverSignature = FindBuiltinReceiverSignature(objType, mName);
            const BuiltinMemberMethodInfo* builtinMemberInfo = isUserObjType ? nullptr : FindBuiltinMemberMethod(mName);
            const b8 isMutatingContainerOp = builtinRecvInfo ? builtinRecvInfo->isMutating : (builtinMemberInfo && builtinMemberInfo->isMutating);
            if(builtinRecvInfo){
                targetBuiltinRecvInfo = builtinRecvInfo;
                recordBuiltinReturnTypeHeaders(builtinRecvInfo->returnTypeName, builtinRecvInfo->returnTypeArgName, builtinRecvInfo->returnNestedTypeArgName, builtinRecvInfo->returnErrorTypeName);
                if(BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)){
                    const GpuHandleKind::Enum recvHk = BuiltinTypeSemantics::ClassifyGpuHandleType(objType);
                    if(
                        recvHk == GpuHandleKind::Span
                        || recvHk == GpuHandleKind::Buffer
                        || recvHk == GpuHandleKind::RWTexture2D
                        || recvHk == GpuHandleKind::RWTexture3D
                        || recvHk == GpuHandleKind::RWTexture2DArray
                    ){
                        const TypeRef* elemRef = (recvTypeRef && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type)
                            ? m_symbols.unwrapTypeAlias(recvTypeRef->templateArgs[0].type)
                            : nullptr;
                        const MStringView elemBase = elemRef ? m_symbols.resolveBaseTypeName(elemRef->name) : MStringView{};
                        const b8 isIntAtomicElem = (elemBase == "u32" || elemBase == "i32" || elemBase == "u64" || elemBase == "i64");
                        const b8 isFloatAtomicElem = (elemBase == "f32");
                        const b8 isFloatSupportedOp = (mName == "atomicAdd" || mName == "atomicMin" || mName == "atomicMax" || mName == "atomicExchange");
                        if(!isIntAtomicElem && !isFloatAtomicElem){
                            reportError(errors, expr.span, "'atomic*' on GPU buffer/texture handles requires 'u32', 'i32', 'u64', 'i64', or 'f32' element type");
                            ok = false;
                        }
                        else if(isFloatAtomicElem && !isFloatSupportedOp){
                            reportError(errors, expr.span, "'f32' GPU handles only support 'atomicAdd', 'atomicMin', 'atomicMax', and 'atomicExchange'");
                            ok = false;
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
            && expr.lhs->scopeChain.size() == 2u
            && isUnshadowedTypeScopeAccess(scope, expr.lhs->scopeChain[0])
            && m_symbols.findClass(m_symbols.resolveBaseTypeName(expr.lhs->scopeChain[0])) != nullptr
        ){
            const ClassDecl* scopedCls = m_symbols.findClass(m_symbols.resolveBaseTypeName(expr.lhs->scopeChain[0]));
            targetOwnerCls = scopedCls;
            targetCallable = m_symbols.findClassMethod(*scopedCls, expr.lhs->scopeChain[1], &callArgCount, false, !m_symbols.canAccessPrivateMembers(*scopedCls, ownerClass), argTypeHints, argIsMutHints, true);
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
                calleeSignatureKnown = true;
            }
            else if(const FieldDecl* staticField = SymbolTable::FindClassField(*scopedCls, expr.lhs->scopeChain[1]); staticField && staticField->isStatic){
                if(!m_symbols.canAccessMember(*scopedCls, ownerClass, staticField->declaringClass, staticField->access)){
                    reportError(errors, expr.span, "cannot access 'private' or 'protected' field outside of its declaring class");
                    ok = false;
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
            expr.lhs->kind == ExprKind::ScopeAccess
            && expr.lhs->scopeChain.size() == 2u
            && isUnshadowedTypeScopeAccess(scope, expr.lhs->scopeChain[0])
            && !m_symbols.hasTypeSymbol(expr.lhs->scopeChain[0])
            && FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]) != nullptr
        ){
            const BuiltinFunctionInfo* fnInfo = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]);
            recordBuiltinTypeHeader(expr.lhs->scopeChain[0]);
            recordRequiredHeader(fnInfo->requiredHeader);
            const b8 badArity = isBuiltinFnArityInvalid(*fnInfo);
            applyBuiltinFunctionCall(*fnInfo, fnInfo->adhdName, badArity);
            calleeSignatureKnown = expr.isBuiltinCall;
        }
        else{
            const TypeRef* lhsTypeRef = inferExprTypeRef(ownerClass, &method, *expr.lhs, scope);
            invokedFuncType = m_symbols.unwrapTypeAlias(lhsTypeRef);
            calleeSignatureKnown = (invokedFuncType && invokedFuncType->isFuncType);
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
    else if(invokedFuncType && invokedFuncType->isFuncType)
        callReturnType = invokedFuncType->funcReturnType;
    else if(localCallable && localCallable->lambdaExpr)
        callReturnType = localCallable->lambdaExpr->lambdaReturnType;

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
        errors
    )){
        ok = false;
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
        reportError(errors, expr.span, "'GpuLoadMaterial<MaterialInterface>(...)' requires exactly 1 '[material_interface]' type argument");
        return false;
    }

    const TypeRef* unwrappedIface = m_symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
    const MStringView ifaceBase = m_symbols.resolveBaseTypeName(unwrappedIface ? unwrappedIface->name : expr.callTemplateArgs[0].type->name);
    ClassDecl* ifaceClass = m_symbols.findClass(ifaceBase);
    if(!ifaceClass || !ifaceClass->isMaterialInterface || (unwrappedIface && !unwrappedIface->templateArgs.empty())){
        reportError(errors, expr.callTemplateArgs[0].type->span, "'GpuLoadMaterial<T>' type argument must name a non-generic '[material_interface]' class");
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
        reportError(errors, expr.span, "'GpuLoadMaterial<...>(material, instance)' 2-argument form requires a '[material_interface]' with at least one '[material_mutable]' block");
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
            if(MaterialMetadataExtractor::FindMaterialFieldLoader(m_symbols, bindings, blk.blockClass, field.fieldType) == nullptr){
                reportError(errors, expr.span, "'GpuLoadMaterial' requires a matching '[material_loader]' free function for each material block field");
                ok = false;
                break;
            }
        }
    }
    if(extracted.hasMutableBlocks && expr.arguments.size() == 1u && !bindings.instanceLoader){
        reportError(errors, expr.span, "'GpuLoadMaterial' 1-argument mutable load requires a '[material_loader]' free function returning '[material_instance]' from '[material_context]'");
        ok = false;
    }

    expr.resolvedMaterialInterface = ifaceClass;
    return ok;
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

    const b8 isValueReturning =
        isGraph
        || callKind == Expr::GpuKernelCallKind::PackParams
        || callKind == Expr::GpuKernelCallKind::ParamsByteSize
        || callKind == Expr::GpuKernelCallKind::CollectResources
        || callKind == Expr::GpuKernelCallKind::ShaderId
        || callKind == Expr::GpuKernelCallKind::BuildVertexAttributes;
    const b8 isCpuRun = (callKind == Expr::GpuKernelCallKind::RunCpu || callKind == Expr::GpuKernelCallKind::RunCpuParallel);
    const b8 isVariant =
        callKind == Expr::GpuKernelCallKind::DispatchVariant
        || callKind == Expr::GpuKernelCallKind::DispatchIndirectVariant
        || callKind == Expr::GpuKernelCallKind::DispatchGroupsVariant
        || callKind == Expr::GpuKernelCallKind::DrawVariant
        || callKind == Expr::GpuKernelCallKind::DrawIndexedVariant
        || callKind == Expr::GpuKernelCallKind::DrawIndirectVariant
        || callKind == Expr::GpuKernelCallKind::DrawIndexedIndirectVariant
        || callKind == Expr::GpuKernelCallKind::DispatchMeshVariant
        || callKind == Expr::GpuKernelCallKind::DispatchMeshIndirectVariant
        || callKind == Expr::GpuKernelCallKind::DispatchRaysVariant;
    const b8 isIndirectGraphics =
        callKind == Expr::GpuKernelCallKind::DrawIndirect
        || callKind == Expr::GpuKernelCallKind::DrawIndirectVariant
        || callKind == Expr::GpuKernelCallKind::DrawIndexedIndirect
        || callKind == Expr::GpuKernelCallKind::DrawIndexedIndirectVariant
        || callKind == Expr::GpuKernelCallKind::DispatchMeshIndirect
        || callKind == Expr::GpuKernelCallKind::DispatchMeshIndirectVariant;
    const b8 isComputeIndirect =
        callKind == Expr::GpuKernelCallKind::DispatchIndirect
        || callKind == Expr::GpuKernelCallKind::DispatchIndirectVariant;
    const b8 isIndirect = isComputeIndirect || isIndirectGraphics;
    const b8 isMeshLaunch =
        callKind == Expr::GpuKernelCallKind::DispatchMesh
        || callKind == Expr::GpuKernelCallKind::DispatchMeshVariant
        || callKind == Expr::GpuKernelCallKind::DispatchMeshIndirect
        || callKind == Expr::GpuKernelCallKind::DispatchMeshIndirectVariant;
    const b8 isRayLaunch =
        callKind == Expr::GpuKernelCallKind::DispatchRays
        || callKind == Expr::GpuKernelCallKind::DispatchRaysVariant;
    const b8 isPipelineOnlyLaunch =
        callKind == Expr::GpuKernelCallKind::Draw
        || callKind == Expr::GpuKernelCallKind::DrawVariant
        || callKind == Expr::GpuKernelCallKind::DrawIndexed
        || callKind == Expr::GpuKernelCallKind::DrawIndexedVariant
        || isIndirectGraphics
        || isMeshLaunch
        || isRayLaunch;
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
        if(
            expr.callTemplateArgs.size() != 2u
            || !expr.callTemplateArgs[0].type
            || !expr.callTemplateArgs[1].type
        ){
            reportError(errors, expr.span, "'GpuBuildVertexAttributes' requires two type arguments '<VertexAttributeDesc, Format>'");
            ok = false;
        }
        else if(!checkTemplateArgTypes(expr.callTemplateArgs, ownerClass, &method, expr.span, errors, false)){
            ok = false;
        }
        recordBuiltinTypeHeader("Array");
    }
    else if(!expr.callTemplateArgs.empty()){
        MString msg("'", m_arena);
        msg.append(callName.data(), callName.size()).append("' does not accept template arguments");
        reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
        ok = false;
    }

    if(callKind == Expr::GpuKernelCallKind::CollectResources || callKind == Expr::GpuKernelCallKind::BuildVertexAttributes || isGraph)
        recordRequiredHeader("<global/gpu_span.h>");
    if(isGraph){
        recordBuiltinTypeHeader("Expected");
        recordRequiredHeader("<core/task/gpu/types.h>");
    }
    if(callKind == Expr::GpuKernelCallKind::ShaderId)
        recordBuiltinTypeHeader(BuiltinTypeSemantics::NameTypeName());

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
        }
    }

    const Expr* targetIdent = expr.arguments[targetArgIdx];
    if(!targetIdent || targetIdent->kind != ExprKind::Identifier){
        reportError(errors, expr.span, "expected '[gpu_kernel]' function or '[gpu_pipeline]' class name argument");
        return false;
    }

    b8 kernelAmbiguous = false;
    const MethodDecl* kernel = m_symbols.findUniqueFreeFunction(targetIdent->text, kernelAmbiguous);
    if(kernelAmbiguous || !kernel || !kernel->isGpuKernel)
        kernel = nullptr;
    const ClassDecl* pipeline = nullptr;
    if(const ClassDecl* cls = m_symbols.findClass(targetIdent->text); cls && cls->isGpuPipeline)
        pipeline = cls;

    const b8 acceptsKernel = !isPipelineOnlyLaunch && callKind != Expr::GpuKernelCallKind::BuildVertexAttributes;
    const b8 acceptsPipeline =
        isPipelineOnlyLaunch
        || callKind == Expr::GpuKernelCallKind::DispatchGroups
        || callKind == Expr::GpuKernelCallKind::DispatchGroupsVariant
        || isComputeIndirect
        || isCpuRun
        || callKind == Expr::GpuKernelCallKind::PackParams
        || callKind == Expr::GpuKernelCallKind::ParamsByteSize
        || callKind == Expr::GpuKernelCallKind::CollectResources
        || callKind == Expr::GpuKernelCallKind::ShaderId
        || callKind == Expr::GpuKernelCallKind::BuildVertexAttributes;

    if(kernel && !acceptsKernel)
        kernel = nullptr;
    if(pipeline && !acceptsPipeline)
        pipeline = nullptr;

    if(!kernel && !pipeline){
        MString msg("argument '", m_arena);
        msg.append(targetIdent->text.data(), targetIdent->text.size()).append("' in '")
            .append(callName.data(), callName.size())
            .append(acceptsPipeline && acceptsKernel
                ? "' must name a '[gpu_kernel]' function or '[gpu_pipeline]' class"
                : (acceptsPipeline ? "' must name a '[gpu_pipeline]' class" : "' must name a '[gpu_kernel]' function"));
        reportError(errors, targetIdent->span, MStringView(msg.data(), msg.size()));
        return false;
    }

    expr.resolvedGpuKernel = kernel;
    expr.resolvedGpuPipeline = pipeline;

    auto checkGpuParamArg = [&](Expr* arg, const ParamPassingMode::Enum kpMode, const TypeRef* kpType) -> b8{
        if(!arg || !kpType)
            return true;
        b8 paramOk = true;
        const b8 paramNeedsMut = (kpMode == ParamPassingMode::Mut || kpMode == ParamPassingMode::Out);
        if(paramNeedsMut)
            arg->isMutArg = true;
        if(!checkExpr(ownerClass, scope, paramNeedsMut, method, *arg, errors))
            paramOk = false;

        const TypeRef* argTypeRef = inferExprTypeRef(ownerClass, &method, *arg, scope);
        const TypeRef* kpUnwrapped = m_symbols.unwrapTypeAlias(kpType);
        const MStringView kpBase = kpUnwrapped ? m_symbols.resolveBaseTypeName(kpUnwrapped->name) : MStringView{};
        const GpuHandleKind::Enum kpHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(kpBase);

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
                const TypeRef* actualElem = extractCpuBufferElemType(actualType);
                return actualElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualElem, expectedElem);
            }
            if(expHk == GpuHandleKind::Constant
                && expUnwrapped && expUnwrapped->templateArgs.size() == 1u && expUnwrapped->templateArgs[0].type){
                const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(expUnwrapped->templateArgs[0].type);
                return expectedElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualType, expectedElem);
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
                if((!BuiltinTypeSemantics::MatchesGpuCpuTextureType(expHk, actBase)
                        && !BuiltinTypeSemantics::MatchesGpuOwnedDualTextureType(expHk, actBase))
                    || !actUnwrapped || actUnwrapped->templateArgs.size() != 1u || !actUnwrapped->templateArgs[0].type)
                    return false;
                const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(expUnwrapped->templateArgs[0].type);
                const TypeRef* actualElem = m_symbols.unwrapTypeAlias(actUnwrapped->templateArgs[0].type);
                return expectedElem != nullptr && actualElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(actualElem, expectedElem);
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
                    if(!af || !af->type || !self(self, ef->type, af->type, depth + 1u))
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
        const b8 matchesDualRawForRawParam =
            (kpHandleKind == GpuHandleKind::RawBuffer || kpHandleKind == GpuHandleKind::RWRawBuffer)
            && (BuiltinTypeSemantics::IsGpuDualRawBufferTypeName(argBaseResolved) || isOwnedDualRawArg);
        const b8 matchesDualTexForTexParam = [&]() -> b8{
            if(!isOwnedDualTexArg || !BuiltinTypeSemantics::MatchesGpuOwnedDualTextureType(kpHandleKind, argBaseResolved))
                return false;
            if(!kpUnwrapped || kpUnwrapped->templateArgs.size() != 1u || !kpUnwrapped->templateArgs[0].type
                || !argUnwrapped || argUnwrapped->templateArgs.size() != 1u || !argUnwrapped->templateArgs[0].type)
                return false;
            const TypeRef* dualElem = m_symbols.unwrapTypeAlias(argUnwrapped->templateArgs[0].type);
            const TypeRef* expectedElem = m_symbols.unwrapTypeAlias(kpUnwrapped->templateArgs[0].type);
            return dualElem != nullptr && expectedElem != nullptr && TypeComparator(m_symbols).areEquivalentIgnoringRefMode(dualElem, expectedElem);
        }();
        const b8 canAutoStage = !isCpuRun && !isGraph && takesCmdArg && kpMode == ParamPassingMode::In && argTypeRef != nullptr;
        const b8 matchesAutoStageSpanOrBuffer =
            canAutoStage
            && (kpHandleKind == GpuHandleKind::Span || kpHandleKind == GpuHandleKind::Buffer)
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type
            && !matchesDualSpanForSpanParam
            && !isOwnedDualSpanArg
            && !BuiltinTypeSemantics::IsGpuDualSpanTypeName(argBaseResolved)
            && matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u);
        const b8 matchesAutoStageRaw =
            canAutoStage
            && kpHandleKind == GpuHandleKind::RawBuffer
            && !matchesDualRawForRawParam
            && argBaseResolved != "GpuRawBuffer"
            && argBaseResolved != "GpuRWRawBuffer"
            && matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u);
        const b8 matchesAutoStageConstant =
            canAutoStage
            && kpHandleKind == GpuHandleKind::Constant
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type
            && argBaseResolved != "GpuConstant"
            && matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u);

        if((matchesDualSpanForSpanParam && isOwnedDualSpanArg)
            || (matchesDualRawForRawParam && isOwnedDualRawArg)
            || (matchesDualTexForTexParam && isOwnedDualTexArg)){
            if((paramNeedsMut || (matchesDualTexForTexParam && BuiltinTypeSemantics::IsGpuWritableHandleKind(kpHandleKind)))
                && !isPotentiallyMutableLvalueExpr(ownerClass, method, *arg, scope)){
                reportError(errors, arg->span, "cannot pass read-only 'GpuOwnedDual*' resource to mutable GPU parameter");
                paramOk = false;
            }
        }

        if(isCpuRun && (kpHandleKind == GpuHandleKind::Span || kpHandleKind == GpuHandleKind::Buffer)
            && kpUnwrapped && kpUnwrapped->templateArgs.size() == 1u && kpUnwrapped->templateArgs[0].type){
            if(!matchesDualSpanForSpanParam && (!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u))){
                reportError(errors, arg->span, "CPU buffer argument to 'GpuRunCpu'/'GpuRunCpuParallel' must be a 'Span<T>'/'Vector<T>'/'Array<T, N>', 'GpuDualSpan<T>', or 'GpuOwnedDualBuffer<T>' matching the kernel buffer element type");
                paramOk = false;
            }
        }
        else if(matchesDualSpanForSpanParam
            || matchesDualRawForRawParam
            || matchesDualTexForTexParam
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
        else if(isCpuRun && BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(kpHandleKind)){
            if(!argTypeRef || !matchesCpuFieldType(matchesCpuFieldType, kpType, argTypeRef, 0u)){
                reportError(errors, arg->span, "CPU texture argument to 'GpuRunCpu'/'GpuRunCpuParallel' must be a matching 'GpuCpuTexture2D<T>', 'GpuCpuTexture3D<T>', 'GpuCpuTexture2DArray<T>', or 'GpuCpuTextureCube<T>'");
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
        return paramOk;
    };

    usize argCursor = targetArgIdx + 1u;
    if(isVariant){
        if(argCursor >= expr.arguments.size() || !expr.arguments[argCursor]){
            reportError(errors, expr.span, "variant launch intrinsic requires a variant name argument");
            return false;
        }
        if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[argCursor], errors))
            ok = false;
        const MStringView varBase = inferExprBaseType(ownerClass, &method, *expr.arguments[argCursor], scope);
        if(!varBase.empty() && !IsStringLikeType(varBase)){
            reportError(errors, expr.arguments[argCursor]->span, "variant name argument must be a string ('StringView', 'String', or string literal)");
            ok = false;
        }
        ++argCursor;
    }

    if(callKind == Expr::GpuKernelCallKind::ParamsByteSize){
        if(expr.arguments.size() != 1u){
            reportError(errors, expr.span, "'GpuParamsByteSize' expects exactly 1 '[gpu_kernel]' or '[gpu_pipeline]' argument");
            ok = false;
        }
        return ok;
    }

    if(callKind == Expr::GpuKernelCallKind::ShaderId){
        if(kernel){
            if(expr.arguments.size() != 1u){
                reportError(errors, expr.span, "'GpuShaderId' for a '[gpu_kernel]' expects exactly 1 argument");
                ok = false;
            }
            return ok;
        }
        if(expr.arguments.size() != 2u || !expr.arguments[1] || expr.arguments[1]->kind != ExprKind::StringLiteral || expr.arguments[1]->text.empty()){
            reportError(errors, expr.span, "'GpuShaderId' for a '[gpu_pipeline]' requires a stage name string literal (e.g. \"vertex\", \"fragment\")");
            return false;
        }
        if(!GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*pipeline, expr.arguments[1]->text)){
            reportError(errors, expr.arguments[1]->span, "'[gpu_pipeline]' does not define the named public shader stage");
            ok = false;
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
        const ClassDecl* vertCls = GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(*pipeline, m_symbols);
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
            if(f->shaderSemantic.empty()){
                reportError(errors, f->span, "vertex input struct field requires '[semantic(\"...\")]' for 'GpuBuildVertexAttributes'");
                ok = false;
            }
            const TypeRef* fUnwrapped = f->type ? m_symbols.unwrapTypeAlias(f->type) : nullptr;
            const MStringView fBase = fUnwrapped ? m_symbols.resolveBaseTypeName(fUnwrapped->name) : (f->type ? m_symbols.resolveBaseTypeName(f->type->name) : MStringView{});
            if(BuiltinTypeSemantics::TryMapAdhdVertexTypeToRhiFormat(fBase).empty()){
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

    if(callKind == Expr::GpuKernelCallKind::CollectResources){
        MVector<const TypeRef*> handleParamTypes(m_arena);
        u32 leafCount = 0u;
        if(kernel){
            for(const ParamDecl& p : kernel->params){
                if(p.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*p.type, m_symbols, false)){
                    handleParamTypes.push_back(p.type);
                    leafCount += GpuPartitionAnalyzer::CountGpuHandleLeaves(*p.type, m_symbols);
                }
            }
        }
        else{
            MVector<GpuPipelineMergedParam> merged(m_arena);
            GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(*pipeline, m_symbols, merged);
            for(const GpuPipelineMergedParam& mp : merged){
                if(mp.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*mp.type, m_symbols, false)){
                    handleParamTypes.push_back(mp.type);
                    leafCount += GpuPartitionAnalyzer::CountGpuHandleLeaves(*mp.type, m_symbols);
                }
            }
        }
        expr.resolvedGpuResourceCount = leafCount;
        if(expr.arguments.size() != argCursor + handleParamTypes.size()){
            reportError(errors, expr.span, "wrong number of resource arguments in 'GpuCollectResources'");
            ok = false;
        }
        for(usize i = 0u; i < handleParamTypes.size() && (argCursor + i) < expr.arguments.size(); ++i){
            if(!checkGpuParamArg(expr.arguments[argCursor + i], ParamPassingMode::In, handleParamTypes[i]))
                ok = false;
        }
        return ok;
    }

    if(kernel){
        if(isCpuRun && !GpuPartitionAnalyzer::SupportsCpuKernelRun(*kernel, m_symbols)){
            reportError(errors, targetIdent->span, "'[gpu_kernel]' uses shader-only intrinsics or unsupported resource types and cannot run on CPU");
            ok = false;
        }
        const usize dimCount = kernel->gpuKernelDim;
        const usize launchArgCount = isIndirect ? 2u : dimCount;
        const usize firstParamIdx = argCursor + launchArgCount;
        const usize expectedArgs = firstParamIdx + kernel->params.size();
        if(expr.arguments.size() != expectedArgs){
            MString msg("wrong number of arguments in '", m_arena);
            msg.append(callName.data(), callName.size()).append("' for '[gpu_kernel]'");
            reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
            ok = false;
        }

        if(isIndirect){
            if(argCursor < expr.arguments.size() && expr.arguments[argCursor] && !checkExpr(ownerClass, scope, false, method, *expr.arguments[argCursor], errors))
                ok = false;
            if(argCursor + 1u < expr.arguments.size() && expr.arguments[argCursor + 1u]){
                if(!checkExpr(ownerClass, scope, false, method, *expr.arguments[argCursor + 1u], errors))
                    ok = false;
                const MStringView offBase = inferExprBaseType(ownerClass, &method, *expr.arguments[argCursor + 1u], scope);
                if(!offBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(offBase)){
                    reportError(errors, expr.arguments[argCursor + 1u]->span, "indirect dispatch byte offset must be an integer scalar");
                    ok = false;
                }
            }
        }
        else{
            const usize countEndIdx = expr.arguments.size() < firstParamIdx ? expr.arguments.size() : firstParamIdx;
            for(usize i = argCursor; i < countEndIdx; ++i){
                Expr* cntArg = expr.arguments[i];
                if(!cntArg)
                    continue;
                if(!checkExpr(ownerClass, scope, false, method, *cntArg, errors))
                    ok = false;
                const MStringView cntBase = inferExprBaseType(ownerClass, &method, *cntArg, scope);
                if(!cntBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(cntBase)){
                    reportError(errors, cntArg->span, "dispatch thread/group count must be an integer scalar");
                    ok = false;
                }
            }
        }

        for(usize pi = 0u; pi < kernel->params.size() && (firstParamIdx + pi) < expr.arguments.size(); ++pi){
            if(!checkGpuParamArg(expr.arguments[firstParamIdx + pi], kernel->params[pi].mode, kernel->params[pi].type))
                ok = false;
        }
        return ok;
    }

    // Pipeline target: Draw*, DrawIndexed*, DrawIndirect*, DrawIndexedIndirect*, DispatchMesh*, DispatchMeshIndirect*, DispatchRays*, DispatchGroups*, DispatchIndirect*, RunCpu*, PackParams
    const b8 isPipelineComputeLaunch =
        callKind == Expr::GpuKernelCallKind::DispatchGroups
        || callKind == Expr::GpuKernelCallKind::DispatchGroupsVariant
        || isComputeIndirect;
    const MethodDecl* pipelineComputeMethod = nullptr;
    if(isPipelineOnlyLaunch){
        const MStringView reqStage = isRayLaunch ? MStringView("raygeneration") : (isMeshLaunch ? MStringView("mesh") : MStringView("vertex"));
        const b8 hasPrimary = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*pipeline, reqStage) != nullptr;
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
        pipelineComputeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*pipeline, "compute");
        if(!pipelineComputeMethod){
            reportError(errors, targetIdent->span, isCpuRun
                ? "'GpuRunCpu*' on a '[gpu_pipeline]' requires a 'compute' stage"
                : "'GpuDispatchGroups*'/'GpuDispatchIndirect*' on a '[gpu_pipeline]' requires a 'compute' stage");
            ok = false;
        }
        else if(isCpuRun && !GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*pipeline, m_symbols)){
            reportError(errors, targetIdent->span, "'[gpu_pipeline]' 'compute' stage uses shader-only intrinsics or unsupported resource types and cannot run on CPU");
            ok = false;
        }
    }

    MVector<GpuPipelineMergedParam> launchParams(m_arena);
    if(isCpuRun && pipelineComputeMethod){
        for(usize pi = 0u; pi < pipelineComputeMethod->params.size(); ++pi){
            const ParamDecl& p = pipelineComputeMethod->params[pi];
            if(!p.type || GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*pipeline, *pipelineComputeMethod, pi, p, m_symbols))
                continue;
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(p.type);
            const MStringView baseName = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : p.type->name);
            launchParams.push_back(GpuPipelineMergedParam{
                p.mode,
                p.type,
                p.name,
                p.span,
                BuiltinTypeSemantics::ClassifyGpuHandleType(baseName),
                p.isRowMajor,
                p.isGloballyCoherent
            });
        }
    }
    else{
        GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(*pipeline, m_symbols, launchParams);
    }

    if(callKind == Expr::GpuKernelCallKind::PackParams && launchParams.empty()){
        reportError(errors, targetIdent->span, "'GpuPackParams' requires a '[gpu_pipeline]' with at least one stage parameter");
        return false;
    }

    usize countArgCount = 0u;
    if(callKind == Expr::GpuKernelCallKind::Draw || callKind == Expr::GpuKernelCallKind::DrawVariant)
        countArgCount = 2u;
    else if(callKind == Expr::GpuKernelCallKind::DrawIndexed || callKind == Expr::GpuKernelCallKind::DrawIndexedVariant)
        countArgCount = 4u;
    else if(isIndirectGraphics)
        countArgCount = 3u;
    else if(isComputeIndirect)
        countArgCount = 2u;
    else if(isMeshLaunch || isRayLaunch
        || callKind == Expr::GpuKernelCallKind::DispatchGroups || callKind == Expr::GpuKernelCallKind::DispatchGroupsVariant
        || isCpuRun)
        countArgCount = 3u;

    const usize firstParamIdx = argCursor + countArgCount;
    const usize expectedArgs = firstParamIdx + launchParams.size();
    if(expr.arguments.size() != expectedArgs){
        MString msg("wrong number of arguments in '", m_arena);
        msg.append(callName.data(), callName.size()).append("' for '[gpu_pipeline]'");
        reportError(errors, expr.span, MStringView(msg.data(), msg.size()));
        ok = false;
    }

    if(isIndirect){
        const usize indirectScalarCount = isIndirectGraphics ? 2u : 1u;
        if(argCursor < expr.arguments.size() && expr.arguments[argCursor] && !checkExpr(ownerClass, scope, false, method, *expr.arguments[argCursor], errors))
            ok = false;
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
    }
    else{
        const usize countEndIdx = expr.arguments.size() < firstParamIdx ? expr.arguments.size() : firstParamIdx;
        for(usize i = argCursor; i < countEndIdx; ++i){
            Expr* cntArg = expr.arguments[i];
            if(!cntArg)
                continue;
            if(!checkExpr(ownerClass, scope, false, method, *cntArg, errors))
                ok = false;
            const MStringView cntBase = inferExprBaseType(ownerClass, &method, *cntArg, scope);
            if(!cntBase.empty() && !BuiltinTypeSemantics::IsIntegerScalarType(cntBase)){
                reportError(errors, cntArg->span, "draw or dispatch count must be an integer scalar");
                ok = false;
            }
        }
    }

    for(usize pi = 0u; pi < launchParams.size() && (firstParamIdx + pi) < expr.arguments.size(); ++pi){
        if(!checkGpuParamArg(expr.arguments[firstParamIdx + pi], launchParams[pi].mode, launchParams[pi].type))
            ok = false;
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

