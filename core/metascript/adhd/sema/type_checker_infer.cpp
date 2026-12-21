// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "callable_template_deduction.h"
#include "gpu_partition_analyzer.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/contract_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>

#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_infer{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] const MethodDecl* ResolvePreCheckGpuDispatchInterfaceMethod(
    const SymbolTable& symbols,
    const Expr& expr,
    const TypeChecker& checker,
    const ClassDecl* ownerClass,
    const MethodDecl* method,
    const Span<const ScopedVarInfo> scope
)noexcept{
    if(expr.gpuKernelCallKind != Expr::GpuKernelCallKind::None)
        return nullptr;
    if(expr.kind != ExprKind::Call || !expr.lhs || expr.lhs->kind != ExprKind::MemberAccess || expr.lhs->text.empty())
        return nullptr;
    const Expr* innerCall = expr.lhs->lhs;
    if(!innerCall || innerCall->kind != ExprKind::Call || !innerCall->lhs || innerCall->lhs->kind != ExprKind::Identifier || innerCall->lhs->text != "GpuDispatchInterface")
        return nullptr;
    if(symbols.findFreeFunction("GpuDispatchInterface") || innerCall->callTemplateArgs.size() != 1u || !innerCall->callTemplateArgs[0].type)
        return nullptr;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(innerCall->callTemplateArgs[0].type);
    const MStringView ifaceBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : innerCall->callTemplateArgs[0].type->name);
    if(!symbols.findInterface(ifaceBase))
        return nullptr;
    const usize argCount = expr.arguments.size();
    MVector<MStringView> argTypes(checker.arena());
    MVector<u8> argIsMut(checker.arena());
    if(argCount > 0u)
        checker.buildCallArgHints(ownerClass, method, expr.arguments, scope, argTypes, argIsMut);
    return symbols.findInterfaceMethod(unwrapped ? *unwrapped : *innerCall->callTemplateArgs[0].type, expr.lhs->text, &argCount, 0u, argTypes, argIsMut);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] static MStringView ResolveGpuTextureGatherReturnTypeName(
    const BuiltinReceiverMethodInfo& recvMethod,
    const TypeRef* recvTypeRef,
    const SymbolTable& symbols
)noexcept{
    if(!BuiltinTypeSemantics::IsGpuTextureGatherMethodName(recvMethod.methodName))
        return recvMethod.returnTypeName;
    if(recvTypeRef && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type){
        const TypeRef* elemUnwrapped = symbols.unwrapTypeAlias(recvTypeRef->templateArgs[0].type);
        const MStringView elemBase = elemUnwrapped ? symbols.resolveBaseTypeName(elemUnwrapped->name) : MStringView{};
        return BuiltinTypeSemantics::ResolveGpuTextureGatherVectorTypeName(elemBase, recvMethod.returnTypeName, false);
    }
    return recvMethod.returnTypeName;
}


template<typename ArenaT>
static TypeRef* SynthesizeBuiltinReturnTypeRef(
    ArenaT& arena,
    const MStringView returnTypeName,
    const MStringView returnTypeArgName,
    const MStringView returnNestedTypeArgName,
    const MStringView returnErrorTypeName,
    const ParamPassingMode::Enum valueMode = ParamPassingMode::None,
    const ParamPassingMode::Enum returnRefMode = ParamPassingMode::None
)noexcept{
    TypeRef* synth = AllocateAstNode<TypeRef>(arena);
    synth->name = returnTypeName;
    synth->refMode = returnRefMode;
    if(!returnTypeArgName.empty()){
        TypeRef* valType = AllocateAstNode<TypeRef>(arena);
        valType->name = returnTypeArgName;
        valType->refMode = valueMode;
        if(!returnNestedTypeArgName.empty()){
            TypeRef* nestedType = AllocateAstNode<TypeRef>(arena);
            nestedType->name = returnNestedTypeArgName;
            TypeArg nestedArg;
            nestedArg.type = nestedType;
            valType->templateArgs.push_back(nestedArg);
        }
        TypeArg valArg;
        valArg.type = valType;
        synth->templateArgs.push_back(valArg);
    }
    if(!returnErrorTypeName.empty()){
        TypeRef* errType = AllocateAstNode<TypeRef>(arena);
        errType->name = returnErrorTypeName;
        TypeArg errArg;
        errArg.type = errType;
        synth->templateArgs.push_back(errArg);
    }
    return synth;
}

template<typename ArenaT>
static const TypeRef* SynthesizeCallTemplateArg0ReturnType(
    ArenaT& arena,
    const SymbolTable& symbols,
    const BuiltinFunctionInfo& fnInfo,
    const TypeArg& resolvedTArg
)noexcept{
    if(!resolvedTArg.type)
        return nullptr;
    if(fnInfo.returnTypeName.empty())
        return symbols.unwrapTypeAlias(resolvedTArg.type);
    TypeArg innerArg = resolvedTArg;
    if(!fnInfo.returnTypeArgName.empty()){
        TypeRef* innerType = AllocateAstNode<TypeRef>(arena);
        innerType->name = fnInfo.returnTypeArgName;
        innerType->templateArgs.push_back(resolvedTArg);
        innerArg.type = innerType;
    }
    TypeRef* synth = AllocateAstNode<TypeRef>(arena);
    synth->name = fnInfo.returnTypeName;
    synth->templateArgs.push_back(innerArg);
    if(!fnInfo.returnErrorTypeName.empty()){
        TypeRef* errType = AllocateAstNode<TypeRef>(arena);
        errType->name = fnInfo.returnErrorTypeName;
        TypeArg errArg;
        errArg.type = errType;
        synth->templateArgs.push_back(errArg);
    }
    return synth;
}

[[nodiscard]] static MStringView ResolveBuiltinFixedReturnOverride(
    const BuiltinFunctionInfo& fnInfo,
    const MStringView arg0Base
)noexcept{
    if(fnInfo.argRules[0] == BuiltinFunctionArgRule::HalfSource || fnInfo.argRules[0] == BuiltinFunctionArgRule::HalfBitPattern)
        return BuiltinTypeSemantics::HalfConversionVectorResult(arg0Base, fnInfo.argRules[0] == BuiltinFunctionArgRule::HalfSource);
    if(fnInfo.adhdName == "AsUInt" || fnInfo.adhdName == "AsInt" || fnInfo.adhdName == "AsFloat"){
        const b8 toUInt = (fnInfo.adhdName == "AsUInt");
        const b8 toInt = (fnInfo.adhdName == "AsInt");
        if(arg0Base == BuiltinTypeSemantics::VectorSingleTypeName() || arg0Base == "f32x4" || arg0Base == "u32x4" || arg0Base == "i32x4"){
            if(toUInt) return MStringView("u32x4");
            if(toInt) return MStringView("i32x4");
            return (arg0Base == BuiltinTypeSemantics::VectorSingleTypeName()) ? arg0Base : MStringView("f32x4");
        }
        if(arg0Base == "f32x4u" || arg0Base == "u32x4u" || arg0Base == "i32x4u"){
            if(toUInt) return MStringView("u32x4u");
            if(toInt) return MStringView("i32x4u");
            return MStringView("f32x4u");
        }
        if(arg0Base == "f32x3u" || arg0Base == "u32x3u" || arg0Base == "i32x3u"){
            if(toUInt) return MStringView("u32x3u");
            if(toInt) return MStringView("i32x3u");
            return MStringView("f32x3u");
        }
        if(arg0Base == "f32x2u" || arg0Base == "u32x2u" || arg0Base == "i32x2u"){
            if(toUInt) return MStringView("u32x2u");
            if(toInt) return MStringView("i32x2u");
            return MStringView("f32x2u");
        }
    }
    if(fnInfo.adhdName == "Determinant"){
        if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(arg0Base); matInfo && matInfo->isDoubleReg)
            return BuiltinTypeSemantics::Float64ScalarTypeName();
    }
    return {};
}

template<typename InferBaseFn>
[[nodiscard]] static const TypeRef* InferBuiltinFunctionReturnTypeRef(
    MetaArena& arena,
    const SymbolTable& symbols,
    const BuiltinFunctionInfo& fnInfo,
    const Expr& expr,
    InferBaseFn&& inferArg0Base
)noexcept{
    if(fnInfo.returnRule == BuiltinFunctionReturnRule::CallTemplateArg0OrFixedType && !expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
        return symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
    if(fnInfo.returnRule == BuiltinFunctionReturnRule::FixedType && !expr.arguments.empty() && expr.arguments[0]){
        const MStringView overridden = ResolveBuiltinFixedReturnOverride(fnInfo, inferArg0Base(*expr.arguments[0], nullptr));
        if(!overridden.empty())
            return SynthesizeBuiltinReturnTypeRef(arena, overridden, {}, {}, {});
    }
    if((fnInfo.returnRule == BuiltinFunctionReturnRule::FixedType || fnInfo.returnRule == BuiltinFunctionReturnRule::CallTemplateArg0OrFixedType) && !fnInfo.returnTypeName.empty())
        return SynthesizeBuiltinReturnTypeRef(arena, fnInfo.returnTypeName, fnInfo.returnTypeArgName, fnInfo.returnNestedTypeArgName, fnInfo.returnErrorTypeName);
    if(fnInfo.returnRule == BuiltinFunctionReturnRule::CallTemplateArg0){
        TypeArg resolvedTArg{};
        if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type){
            resolvedTArg = expr.callTemplateArgs[0];
        }
        else if(!fnInfo.requiresExplicitTypeArg && !expr.arguments.empty() && expr.arguments[0]){
            const TypeRef* arg0Ref = nullptr;
            const MStringView arg0Base = inferArg0Base(*expr.arguments[0], &arg0Ref);
            if(arg0Ref){
                resolvedTArg.type = CloneTypeRef(arena, arg0Ref);
            }
            else if(!arg0Base.empty()){
                TypeRef* deducedType = AllocateAstNode<TypeRef>(arena);
                deducedType->name = arg0Base;
                resolvedTArg.type = deducedType;
            }
        }
        if(const TypeRef* synth = SynthesizeCallTemplateArg0ReturnType(arena, symbols, fnInfo, resolvedTArg))
            return synth;
    }
    return nullptr;
}

[[nodiscard]] static const TypeRef* ResolveSubstitutedOperatorReturnType(
    const SymbolTable& symbols,
    const MethodDecl& opMethod,
    const ClassDecl* const declaringCls,
    const TypeRef* const receiverTypeRef
)noexcept{
    if(!opMethod.returnType)
        return nullptr;
    const TypeRef* rt = declaringCls
        ? symbols.substituteTypeParams(opMethod.returnType, declaringCls->templateParams, receiverTypeRef)
        : opMethod.returnType;
    return symbols.unwrapTypeAlias(rt);
}

[[nodiscard]] static const TypeRef* SubstituteCallableReturnType(
    MetaArena& arena,
    const SymbolTable& symbols,
    const ClassDecl* ownerClass,
    const MethodDecl* method,
    const MethodDecl& callee,
    const ClassDecl* calleeOwnerCls,
    const TypeRef* recvTypeRef,
    const Expr& callExpr,
    const Span<const ScopedVarInfo> scope,
    const CallableTemplateDeduction& deducer
)noexcept{
    if(!callee.returnType)
        return nullptr;
    const TypeRef* rt = calleeOwnerCls
        ? symbols.substituteTypeParams(callee.returnType, calleeOwnerCls->templateParams, recvTypeRef)
        : callee.returnType;
    if(rt && !callee.templateParams.empty()){
        if(!callExpr.callTemplateArgs.empty()){
            rt = symbols.substituteTypeParams(*rt, callee.templateParams, callExpr.callTemplateArgs);
        }
        else{
            MVector<TypeArg> deducedArgs(arena);
            deducer.deduce(ownerClass, method, callee, callExpr.arguments, scope, deducedArgs);
            if(FindIf(deducedArgs.begin(), deducedArgs.end(), [](const TypeArg& arg)noexcept{ return arg.type != nullptr; }) != deducedArgs.end())
                rt = symbols.substituteTypeParams(*rt, callee.templateParams, deducedArgs);
        }
    }
    return symbols.unwrapTypeAlias(rt);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MStringView TypeChecker::inferExprTypeNameFastPrefix(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(!expr.resolvedSimdType.empty())
        return expr.resolvedSimdType;
    if(!expr.resolvedUnalignedType.empty())
        return expr.resolvedUnalignedType;
    if(expr.kind == ExprKind::Identifier){
        if(const ScopedVarInfo* local = FindScopedVar(scope, expr.text))
            return resolveScopedVarBaseType(*local);
        if(!m_symbols.findGlobalConstant(expr.text) && !m_symbols.findShaderGlobal(expr.text) && !HasConstValueTemplateParam(ownerClass, method, expr.text)){
            if(const BuiltinGlobalConstantInfo* builtinConst = FindBuiltinGlobalConstant(expr.text))
                return builtinConst->adhdTypeName;
        }
    }
    else if(expr.kind == ExprKind::MemberAccess && expr.lhs){
        if(expr.lhs->kind == ExprKind::Identifier && expr.lhs->callTemplateArgs.empty() && isUnshadowedTypeScopeAccess(scope, expr.lhs->text)){
            const MStringView resolvedBaseType = m_symbols.resolveBaseTypeName(expr.lhs->text);
            if(BuiltinTypeSemantics::IsNumericScalarType(resolvedBaseType) && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text))
                return resolvedBaseType;
            if(FindTemplateParam(ownerClass, method, expr.lhs->text) != nullptr && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text))
                return expr.lhs->text;
        }
        const MStringView lhsType = inferExprTypeName(ownerClass, method, *expr.lhs, scope);
        if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(lhsType)){
            if(expr.text.size() == 1u){
                u32 lane = 0u;
                return (TryMapSwizzleCharToLane(expr.text[0], lane) && lane == 3u) ? simdInfo->wScalarType : simdInfo->xyzScalarType;
            }
            b8 isPattern = false;
            b8 validLanes = true;
            if(expr.isSwizzle || (SymbolTable::IsSimdRegisterVectorType(lhsType)
                && CheckSwizzlePattern(expr.text, simdInfo->lanes, isPattern, validLanes) && isPattern && validLanes))
                return lhsType;
        }
        if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(lhsType)){
            if(expr.text.size() == 1u)
                return unalignedInfo->laneScalarType;
        }
    }
    else if(expr.kind == ExprKind::Index && expr.lhs){
        const MStringView lhsType = inferExprTypeName(ownerClass, method, *expr.lhs, scope);
        if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(lhsType))
            return simdInfo->xyzScalarType;
        if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(lhsType))
            return unalignedInfo->laneScalarType;
        if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(lhsType))
            return matInfo->rowVectorType;
        if(!m_symbols.hasTypeSymbol(lhsType)){
            if(const BuiltinReceiverMethodInfo* builtinOpIdx = FindBuiltinReceiverMethod(lhsType, OperatorSemantics::s_SubscriptSymbol))
                return builtinOpIdx->returnTypeName;
        }
    }

    if(expr.kind == ExprKind::Unary && expr.lhs)
        return inferExprBaseType(ownerClass, method, expr, scope, nullptr);
    if(expr.kind == ExprKind::Binary)
        return inferExprBaseType(ownerClass, method, expr, scope, nullptr);

    return {};
}

MStringView TypeChecker::inferExprTypeNameFallbackSuffix(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(expr.kind == ExprKind::Call && expr.lhs){
        if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView recvBase = inferExprTypeName(ownerClass, method, *expr.lhs->lhs, scope);
            const MStringView mName = expr.lhs->text;
            if(!m_symbols.hasTypeSymbol(recvBase) && !FindTemplateParam(ownerClass, method, recvBase)){
                if(const BuiltinReceiverMethodInfo* recvMethod = FindBuiltinReceiverMethod(recvBase, mName)){
                    if(recvMethod->returnsFirstTypeArg){
                        if(!recvMethod->returnTypeName.empty())
                            return recvMethod->returnTypeName;
                        const TypeRef* recvTypeRef = nullptr;
                        const MStringView inferredBase = inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope, &recvTypeRef);
                        if(!inferredBase.empty() && recvTypeRef && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type)
                            return m_symbols.resolveBaseTypeName(recvTypeRef->templateArgs[0].type->name);
                    }
                    if(BuiltinTypeSemantics::IsGpuTextureGatherMethodName(recvMethod->methodName)){
                        const TypeRef* recvTypeRef = nullptr;
                        if(inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope, &recvTypeRef).empty())
                            return recvMethod->returnTypeName;
                        return __hidden_adhd_type_infer::ResolveGpuTextureGatherReturnTypeName(*recvMethod, recvTypeRef, m_symbols);
                    }
                    if(recvMethod->returnTypeName.empty() && !expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                        return m_symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
                    return recvMethod->returnTypeName;
                }
                if(const BuiltinMemberMethodInfo* memberInfo = FindBuiltinMemberMethod(mName)){
                    if(memberInfo->returnRule == BuiltinMemberReturnRule::FixedType)
                        return memberInfo->returnTypeName;
                }
            }
        }
        if(const TypeRef* gpuRet = inferGpuKernelCallTypeRef(ownerClass, method, expr, scope))
            return m_symbols.resolveBaseTypeName(gpuRet->name);
        if(const MethodDecl* preDispMethod = __hidden_adhd_type_infer::ResolvePreCheckGpuDispatchInterfaceMethod(m_symbols, expr, *this, ownerClass, method, scope)){
            if(preDispMethod->returnType)
                return m_symbols.resolveBaseTypeName(preDispMethod->returnType->name);
        }
        const BuiltinFunctionInfo* fnInfo = nullptr;
        if(expr.lhs->kind == ExprKind::Identifier && !m_symbols.hasTypeSymbol(m_symbols.resolveBaseTypeName(expr.lhs->text)))
            fnInfo = FindBuiltinFunction(expr.lhs->text);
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
            if(allowedScope){
                if(const GpuVariantScopeCallMatch variantMatch = resolveGpuVariantScopeCall(qual, targetName, memberName))
                    return variantMatch.overflow() ? MStringView("GpuVariantString") : BuiltinTypeSemantics::StringViewTypeName();
                if(const ClassDecl* scopedTypeCls = m_symbols.findClassQualified(qual, JoinScopedCppName(m_arena, targetName, memberName)))
                    return scopedTypeCls->name;
            }
            if(expr.lhs->scopeChain.size() == 2u && isUnshadowedTypeScopeAccess(scope, expr.lhs->scopeChain[0])){
                if(const MStringView roleMemberType = m_symbols.resolveRoleScopeMemberType(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1], false); !roleMemberType.empty())
                    return roleMemberType;
                if(!m_symbols.hasTypeSymbol(expr.lhs->scopeChain[0]))
                    fnInfo = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]);
            }
        }
        if(fnInfo){
            if(fnInfo->returnRule == BuiltinFunctionReturnRule::FixedType){
                if(!expr.arguments.empty() && expr.arguments[0]){
                    const MStringView overridden = __hidden_adhd_type_infer::ResolveBuiltinFixedReturnOverride(*fnInfo, inferExprTypeName(ownerClass, method, *expr.arguments[0], scope));
                    if(!overridden.empty())
                        return overridden;
                }
                return fnInfo->returnTypeName;
            }
            if(fnInfo->returnRule == BuiltinFunctionReturnRule::CallTemplateArg0OrFixedType){
                if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                    return m_symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
                return fnInfo->returnTypeName;
            }
            if(fnInfo->returnRule == BuiltinFunctionReturnRule::CallTemplateArg0){
                if(!fnInfo->returnTypeName.empty())
                    return fnInfo->returnTypeName;
                if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                    return m_symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
                if(!fnInfo->requiresExplicitTypeArg && !expr.arguments.empty() && expr.arguments[0])
                    return inferExprBaseType(ownerClass, method, *expr.arguments[0], scope);
                return {};
            }
            if(!expr.arguments.empty() && expr.arguments[0]){
                if(fnInfo->returnRule == BuiltinFunctionReturnRule::LaneScalar || (expr.lhs->text == "Cross" && SimdMathCallLanes(expr) == 2u)){
                    const MStringView argType = inferExprTypeName(ownerClass, method, *expr.arguments[0], scope);
                    if(const BuiltinSimdVectorInfo* vecInfo = FindBuiltinSimdVectorType(argType))
                        return vecInfo->xyzScalarType;
                    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(argType))
                        return unalignedInfo->isHalfFloat ? BuiltinTypeSemantics::Float16ScalarTypeName() : unalignedInfo->laneScalarType;
                    return argType;
                }
                if(fnInfo->returnRule == BuiltinFunctionReturnRule::MatrixMultiply){
                    const MStringView lhsT = inferExprTypeName(ownerClass, method, *expr.arguments[0], scope);
                    if(expr.arguments.size() == 2u && expr.arguments[1]){
                        const MStringView rhsT = inferExprTypeName(ownerClass, method, *expr.arguments[1], scope);
                        u32 rhsLanes = 0u;
                        if(SymbolTable::IsSimdMatrixType(lhsT) && (SymbolTable::IsSimdVectorType(rhsT, rhsLanes) || SymbolTable::IsUnalignedVectorType(rhsT, rhsLanes))){
                            if(lhsT == "f32x3x4" || lhsT == "f32x3x4u")
                                return "f32x3u";
                            if(lhsT == "f64x3x4" || lhsT == "f64x3x4u")
                                return "f64x3";
                            if(lhsT == "f32x3x3u")
                                return "f32x3u";
                            if(lhsT == "f64x3x3" || lhsT == "f64x3x3u")
                                return "f64x3";
                            return rhsT;
                        }
                    }
                    return lhsT;
                }
                if(fnInfo->returnRule == BuiltinFunctionReturnRule::PromoteSimd){
                    MStringView firstArgType;
                    b8 haveFirst = false;
                    MStringView promoted;
                    b8 allScalar = true;
                    for(const Expr* arg : expr.arguments){
                        const MStringView argT = arg ? inferExprTypeName(ownerClass, method, *arg, scope) : MStringView{};
                        if(!haveFirst){
                            firstArgType = argT;
                            haveFirst = true;
                        }
                        if(arg && (SymbolTable::IsSimdType(argT) || SymbolTable::IsUnalignedVectorType(argT)))
                            return argT;
                        if(allScalar){
                            if(!BuiltinTypeSemantics::IsScalarType(argT))
                                allScalar = false;
                            else if(const MStringView next = BuiltinTypeSemantics::PromoteFloatScalarTypes(promoted, argT); !next.empty())
                                promoted = next;
                        }
                    }
                    const SpecialFunctionKind::Enum specialFn = FindSpecialFunctionKind(expr.lhs->text);
                    if(specialFn == SpecialFunctionKind::Lerp){
                        if(allScalar && !promoted.empty())
                            return promoted;
                    }
                    else if(specialFn != SpecialFunctionKind::Rsqrt && !expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type){
                        return m_symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
                    }
                    return firstArgType;
                }
            }
        }
    }
    else if(expr.kind == ExprKind::ScopeAccess && !expr.scopeChain.empty()){
        if(
            !expr.lhs
            && expr.text.empty()
            && expr.scopeChain.size() == 2u
            && isUnshadowedTypeScopeAccess(scope, expr.scopeChain[0])
        ){
            if(const ClassDecl* scopedCls = m_symbols.findClass(m_symbols.resolveBaseTypeName(expr.scopeChain[0]))){
                const MStringView member = expr.scopeChain[1];
                if(
                    (!scopedCls->assetTypeName.empty() && ContractSemantics::IsClassRoleTypeNameStaticField(ClassRoleKind::Asset, member))
                    || (!scopedCls->systemTypeName.empty() && ContractSemantics::IsClassRoleTypeNameStaticField(ClassRoleKind::System, member))
                    || (!scopedCls->componentTypeName.empty() && ContractSemantics::IsClassRoleTypeNameStaticField(ClassRoleKind::Component, member))
                    || (scopedCls->isSubsystem && ContractSemantics::IsClassRoleTypeNameStaticField(ClassRoleKind::Subsystem, member))
                    || (scopedCls->isLogic && ContractSemantics::IsClassRoleTypeNameStaticField(ClassRoleKind::Logic, member))
                )
                    return BuiltinTypeSemantics::NameTypeName();
                if(
                    (!scopedCls->assetTypeName.empty() && ContractSemantics::IsClassRoleTypeTextStaticField(ClassRoleKind::Asset, member))
                    || (!scopedCls->systemTypeName.empty() && ContractSemantics::IsClassRoleTypeTextStaticField(ClassRoleKind::System, member))
                    || (!scopedCls->componentTypeName.empty() && ContractSemantics::IsClassRoleTypeTextStaticField(ClassRoleKind::Component, member))
                    || (scopedCls->isSubsystem && ContractSemantics::IsClassRoleTypeTextStaticField(ClassRoleKind::Subsystem, member))
                    || (scopedCls->isLogic && ContractSemantics::IsClassRoleTypeTextStaticField(ClassRoleKind::Logic, member))
                )
                    return BuiltinTypeSemantics::StringViewTypeName();
            }
            if(const InterfaceDecl* scopedIface = m_symbols.findInterface(m_symbols.resolveBaseTypeName(expr.scopeChain[0]))){
                if(!scopedIface->assetTypeName.empty() && ContractSemantics::IsClassRoleTypeNameStaticField(ClassRoleKind::Asset, expr.scopeChain[1]))
                    return BuiltinTypeSemantics::NameTypeName();
                if(!scopedIface->assetTypeName.empty() && ContractSemantics::IsClassRoleTypeTextStaticField(ClassRoleKind::Asset, expr.scopeChain[1]))
                    return BuiltinTypeSemantics::StringViewTypeName();
            }
            if(!m_symbols.hasTypeSymbol(expr.scopeChain[0]) && !HasBuiltinEnumEntry(expr.scopeChain[0], expr.scopeChain[1])){
                if(const BuiltinGlobalConstantInfo* scopedConst = FindBuiltinScopedConstant(expr.scopeChain[0], expr.scopeChain[1]))
                    return scopedConst->adhdTypeName;
            }
        }
        return resolveScopeAccessEnumTypeName(ownerClass, method, expr, scope);
    }
    else if(expr.kind == ExprKind::LayoutQuery){
        return s_LayoutQueries[expr.layoutQuery].booleanResult ? BuiltinTypeSemantics::BoolScalarTypeName() : BuiltinTypeSemantics::UsizeScalarTypeName();
    }
    else if(const MStringView fixedLitType = LookupFixedLiteralExprTypeName(expr.kind); !fixedLitType.empty()){
        return fixedLitType;
    }
    else if(expr.kind == ExprKind::IntegerLiteral)
        return IntegerLiteralTypeName(expr.text);
    return {};
}

MStringView TypeChecker::inferExprTypeName(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(const MStringView fast = inferExprTypeNameFastPrefix(ownerClass, method, expr, scope); !fast.empty())
        return fast;
    if(const TypeRef* resolvedRef = inferExprTypeRef(ownerClass, method, expr, scope))
        return m_symbols.resolveBaseTypeName(resolvedRef->name);
    return inferExprTypeNameFallbackSuffix(ownerClass, method, expr, scope);
}

const TypeRef* TypeChecker::inferExprTypeRef(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(expr.semanticChecked && expr.hasCachedTypeRef)
        return expr.cachedTypeRef;
    const TypeRef* const resolved = inferExprTypeRefUncached(ownerClass, method, expr, scope);
    if(expr.semanticChecked){
        expr.cachedTypeRef = resolved;
        expr.hasCachedTypeRef = true;
    }
    return resolved;
}

const TypeRef* TypeChecker::inferGpuKernelCallTypeRef(
    const ClassDecl* const ownerClass,
    const MethodDecl* const method,
    const Expr& expr,
    const Span<const ScopedVarInfo> scope
)const noexcept{
    const b8 isPreCheckAutoDispatch = expr.lhs && expr.lhs->kind == ExprKind::Identifier
        && (expr.lhs->text == "GpuDispatchAuto" || expr.lhs->text == "GpuDispatchAutoVariant")
        && !m_symbols.hasTypeSymbol(m_symbols.resolveBaseTypeName(expr.lhs->text));
    if((expr.isGpuGraphLaunch || isPreCheckAutoDispatch) && !expr.arguments.empty() && expr.arguments[0]){
        const MStringView receiver = inferExprBaseType(ownerClass, method, *expr.arguments[0], scope);
        if(BuiltinTypeSemantics::IsGpuGraphBatchTypeName(m_symbols.resolveBaseTypeName(receiver)))
            return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::BoolScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    }
    if(isPreCheckAutoDispatch
        || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::DispatchAuto
        || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::DispatchAutoVariant){
        const b8 isGraphAuto = expr.isGpuGraphLaunch
            || (!expr.arguments.empty() && expr.arguments[0] && isGpuGraphPassExpr(ownerClass, method, *expr.arguments[0], scope));
        if(isGraphAuto)
            return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, "Expected", "GpuTaskId", {}, {}, ParamPassingMode::None);
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::BoolScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    }
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::None)
        return nullptr;

    const auto resolveDescriptorTypeName = [&](const MStringView baseName)noexcept -> MStringView{
        if(m_symbols.findClass(baseName))
            return baseName;
        const MStringView qual = ContractSemantics::FindGpuRuntimeDescriptorQualifiedName(baseName);
        return !qual.empty() ? qual : baseName;
    };

    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::DispatchInterface && expr.resolvedCallee && expr.resolvedCallee->returnType)
        return m_symbols.unwrapTypeAlias(expr.resolvedCallee->returnType);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::LoadMaterial && expr.resolvedMaterialInterface){
        TypeRef* tr = AllocateAstNode<TypeRef>(m_arena);
        tr->name = expr.resolvedMaterialInterface->name;
        return tr;
    }
    if(expr.isGpuGraphLaunch)
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, "Expected", "GpuTaskId", {}, {}, ParamPassingMode::None);
    if(expr.isDirectGpuLaunch())
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::BoolScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::InterfaceStateByteSize)
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::UInt32ScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::PackInterfaceState
        || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::UnpackInterfaceState)
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::BoolScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::ParamsByteSize)
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::UInt32ScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::PipelineStateKey)
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::UInt64ScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildRenderState
        || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildPipelineDesc
        || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildFramebufferInfo
        || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildRayTracingStateConfig){
        if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
            return m_symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
        MStringView baseDefault;
        if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildRenderState)
            baseDefault = "RenderState";
        else if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildFramebufferInfo)
            baseDefault = "FramebufferInfo";
        else if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildRayTracingStateConfig)
            baseDefault = "GpuRayTracingPipelineStateConfig";
        else{
            const ClassDecl* targetPipe = expr.resolvedGpuPipeline;
            if(!targetPipe && !expr.arguments.empty() && expr.arguments[0]){
                MStringView targetQual{};
                MStringView targetName{};
                if(SymbolTable::TryExtractGpuTargetExpr(*expr.arguments[0], targetQual, targetName, m_arena))
                    targetPipe = m_symbols.findClassQualified(targetQual, targetName);
            }
            const b8 isMeshletDesc = targetPipe
                && GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*targetPipe, "mesh") != nullptr
                && GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*targetPipe, "vertex") == nullptr;
            baseDefault = isMeshletDesc ? MStringView("MeshletPipelineDesc") : MStringView("GraphicsPipelineDesc");
        }
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(
            m_arena,
            resolveDescriptorTypeName(baseDefault),
            {},
            {},
            {},
            ParamPassingMode::None
        );
    }
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::ShaderId)
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::NameTypeName(), {}, {}, {}, ParamPassingMode::None);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::WaveSize || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConstId)
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::UInt32ScalarTypeName(), {}, {}, {}, ParamPassingMode::None);
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConst){
        if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
            return m_symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(
            m_arena,
            resolveDescriptorTypeName("ShaderSpecialization"),
            {},
            {},
            {},
            ParamPassingMode::None
        );
    }
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildSpecializations){
        TypeRef* tr = AllocateAstNode<TypeRef>(m_arena);
        tr->name = "Array";
        TypeArg elemArg;
        elemArg.type = (!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
            ? expr.callTemplateArgs[0].type
            : __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(
                m_arena,
                resolveDescriptorTypeName("ShaderSpecialization"),
                {},
                {},
                {},
                ParamPassingMode::None
            );
        tr->templateArgs.push_back(Move(elemArg));
        TypeArg countArg;
        countArg.constantExpr = MakeUnsignedLiteralExpr(m_arena, expr.resolvedGpuSpecConstCount, expr.span, true);
        tr->templateArgs.push_back(Move(countArg));
        return tr;
    }
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::VariantName){
        b8 isOverflow = false;
        if(!expr.arguments.empty() && expr.arguments[0]){
            MStringView targetQual{};
            MStringView targetName{};
            if(SymbolTable::TryExtractGpuTargetExpr(*expr.arguments[0], targetQual, targetName, m_arena)){
                if(const GpuVariantTargetInfo* vt = m_symbols.findGpuVariantTargetQualified(targetQual, targetName)){
                    if(expr.arguments.size() >= 2u && expr.arguments[1] && expr.arguments[1]->kind == ExprKind::StringLiteral){
                        if(const GpuVariantStageInfo* st = m_symbols.findGpuVariantStage(*vt, expr.arguments[1]->text))
                            isOverflow = st->overflow;
                    }
                    else{
                        isOverflow = vt->overflow;
                    }
                }
            }
        }
        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, isOverflow ? MStringView("GpuVariantString") : BuiltinTypeSemantics::StringViewTypeName(), {}, {}, {}, ParamPassingMode::None);
    }
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::CollectResources){
        TypeRef* tr = AllocateAstNode<TypeRef>(m_arena);
        tr->name = resolveDescriptorTypeName("GpuResourceBindings");
        TypeArg countArg;
        countArg.constantExpr = MakeUnsignedLiteralExpr(m_arena, expr.resolvedGpuResourceCount, expr.span, true);
        tr->templateArgs.push_back(Move(countArg));
        return tr;
    }
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::BuildVertexAttributes){
        TypeRef* tr = AllocateAstNode<TypeRef>(m_arena);
        tr->name = "Array";
        TypeArg elemArg;
        elemArg.type = (!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
            ? expr.callTemplateArgs[0].type
            : __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(
                m_arena,
                resolveDescriptorTypeName("VertexAttributeDesc"),
                {},
                {},
                {},
                ParamPassingMode::None
            );
        tr->templateArgs.push_back(Move(elemArg));
        TypeArg countArg;
        countArg.constantExpr = MakeUnsignedLiteralExpr(m_arena, expr.resolvedGpuVertexAttrCount, expr.span, true);
        tr->templateArgs.push_back(Move(countArg));
        return tr;
    }
    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::PackParams){
        MString qualified(m_arena);
        MStringView ns;
        if(expr.resolvedGpuKernel)
            ns = expr.resolvedGpuKernel->cppNamespace;
        else if(expr.resolvedGpuPipeline)
            ns = expr.resolvedGpuPipeline->cppNamespace;
        if(!ns.empty()){
            qualified.append("::");
            qualified.append(ns.data(), ns.size());
        }
        qualified.append("::");
        if(expr.resolvedGpuKernel){
            qualified.append(expr.resolvedGpuKernel->name.data(), expr.resolvedGpuKernel->name.size());
            qualified.append("GpuKernel");
        }
        else if(expr.resolvedGpuPipeline){
            qualified.append(expr.resolvedGpuPipeline->name.data(), expr.resolvedGpuPipeline->name.size());
        }
        TypeRef* tr = AllocateAstNode<TypeRef>(m_arena);
        tr->name = InternArenaString(m_arena, MStringView(qualified.data(), qualified.size()));
        tr->nestedMemberName = "Params";
        if(!expr.arguments.empty() && expr.arguments[0] && !expr.arguments[0]->callTemplateArgs.empty()){
            tr->templateArgs.reserve(expr.arguments[0]->callTemplateArgs.size());
            for(const TypeArg& ta : expr.arguments[0]->callTemplateArgs)
                tr->templateArgs.push_back(ta);
        }
        return tr;
    }
    return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, BuiltinTypeSemantics::VoidTypeName(), {}, {}, {}, ParamPassingMode::None);
}

const TypeRef* TypeChecker::inferExprTypeRefUncached(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(expr.kind == ExprKind::Identifier){
        if(const ScopedVarInfo* local = FindScopedVar(scope, expr.text)){
            const TypeRef* unwrappedLocal = m_symbols.unwrapTypeAlias(local->type);
            if(unwrappedLocal && unwrappedLocal->isAuto && !local->inferredTypeName.empty()){
                TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                synth->name = local->inferredTypeName;
                synth->refMode = local->mode;
                synth->span = unwrappedLocal->span;
                return m_symbols.unwrapTypeAlias(synth);
            }
            return unwrappedLocal;
        }
        if(const Stmt* gc = m_symbols.findGlobalConstant(expr.text))
            return m_symbols.unwrapTypeAlias(gc->varType);
        if(const ShaderGlobalDecl* sg = m_symbols.findShaderGlobal(expr.text))
            return m_symbols.unwrapTypeAlias(sg->type);
    }
    else if(expr.kind == ExprKind::ThisMember && ownerClass){
        if(method && method->numericSpecialization){
            const TypeRef& ownerType = method->numericSpecialization->owner;
            if(expr.text.empty())
                return &ownerType;
            if(const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, expr.text); field && field->type)
                return m_symbols.unwrapTypeAlias(m_symbols.substituteTypeParams(*field->type, ownerClass->templateParams, ownerType.templateArgs));
        }
        if(expr.text.empty()){
            TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
            synth->name = ownerClass->name;
            synth->span = expr.span;
            for(const TemplateParamDecl& tp : ownerClass->templateParams){
                TypeArg targ;
                if(tp.constValueType){
                    targ.constantExpr = MakeIdentifierExpr(m_arena, tp.name, expr.span);
                }
                else{
                    TypeRef* paramType = AllocateAstNode<TypeRef>(m_arena);
                    paramType->name = tp.name;
                    paramType->span = expr.span;
                    targ.type = paramType;
                }
                synth->templateArgs.push_back(targ);
            }
            return synth;
        }
        if(const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, expr.text))
            return m_symbols.unwrapTypeAlias(field->type);
    }
    else if(
        expr.kind == ExprKind::ScopeAccess
        && !expr.lhs
        && expr.text.empty()
        && expr.scopeChain.size() == 2u
        && isUnshadowedTypeScopeAccess(scope, expr.scopeChain[0])
    ){
        if(const ClassDecl* scopedCls = m_symbols.findClass(m_symbols.resolveBaseTypeName(expr.scopeChain[0]))){
            if(const FieldDecl* staticField = SymbolTable::FindClassField(*scopedCls, expr.scopeChain[1]); staticField && staticField->isStatic && staticField->type)
                return m_symbols.unwrapTypeAlias(staticField->type);
        }
    }
    else if(expr.kind == ExprKind::MemberAccess && expr.lhs){
        if(expr.lhs->kind == ExprKind::Identifier && (expr.text == "first" || expr.text == "second")){
            const ScopedVarInfo* entry = FindScopedVar(scope, expr.lhs->text);
            if(entry && entry->mapEntryContainer)
                return m_symbols.unwrapTypeAlias(entry->mapEntryContainer->templateArgs[expr.text == "first" ? 0u : 1u].type);
        }
        const TypeRef* lhsTypeRef = nullptr;
        const MStringView lhsType = inferExprBaseType(ownerClass, method, *expr.lhs, scope, &lhsTypeRef);
        const TypeRef* effectiveLhsTypeRef = lhsTypeRef;
        const ClassDecl* cls = (!lhsTypeRef || lhsTypeRef->nestedMemberName.empty()) ? m_symbols.findClass(lhsType) : m_symbols.findClassForTypeRef(*lhsTypeRef);
        if(!cls && lhsType == "ConstantBuffer" && lhsTypeRef && !lhsTypeRef->templateArgs.empty() && lhsTypeRef->templateArgs[0].type){
            const TypeRef* innerType = m_symbols.unwrapTypeAlias(lhsTypeRef->templateArgs[0].type);
            if(innerType){
                cls = m_symbols.findClass(m_symbols.resolveBaseTypeName(innerType->name));
                effectiveLhsTypeRef = innerType;
            }
        }
        if(cls){
            if(const FieldDecl* field = SymbolTable::FindClassField(*cls, expr.text)){
                if(!field->type)
                    return nullptr;
                const TypeRef* ft = m_symbols.substituteTypeParams(field->type, cls->templateParams, effectiveLhsTypeRef);
                return m_symbols.unwrapTypeAlias(ft);
            }
        }
        else if(!m_symbols.hasTypeSymbol(lhsType)){
            if((lhsType == "GpuDualSpan" || lhsType == "GpuDualBuffer" || lhsType == "GpuDualTextureCube")
                && effectiveLhsTypeRef && effectiveLhsTypeRef->templateArgs.size() == 1u
                && effectiveLhsTypeRef->templateArgs[0].type){
                MStringView resolvedFieldType;
                if(expr.text == "gpu"){
                    if(lhsType == "GpuDualSpan")
                        resolvedFieldType = "GpuSpan";
                    else if(lhsType == "GpuDualBuffer")
                        resolvedFieldType = "GpuBuffer";
                    else
                        resolvedFieldType = "GpuTextureCube";
                }
                else if(expr.text == "cpu"){
                    if(lhsType == "GpuDualTextureCube")
                        resolvedFieldType = "GpuCpuTextureCube";
                    else
                        resolvedFieldType = "Span";
                }
                if(!resolvedFieldType.empty()){
                    TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                    synth->name = resolvedFieldType;
                    TypeArg elemArg;
                    const TypeRef* innerElem = m_symbols.unwrapTypeAlias(effectiveLhsTypeRef->templateArgs[0].type);
                    elemArg.type = innerElem ? CloneTypeRef(m_arena, innerElem) : nullptr;
                    synth->templateArgs.push_back(elemArg);
                    return synth;
                }
            }
            if(const BuiltinFieldInfo* fieldInfo = FindBuiltinField(lhsType, expr.text)){
                TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                synth->name = fieldInfo->fieldTypeName;
                if(!fieldInfo->elemTypeName.empty()){
                    TypeRef* elemType = AllocateAstNode<TypeRef>(m_arena);
                    elemType->name = fieldInfo->elemTypeName;
                    TypeArg elemArg;
                    elemArg.type = elemType;
                    synth->templateArgs.push_back(elemArg);
                }
                if(fieldInfo->countExpr){
                    TypeArg countArg;
                    countArg.constantExpr = CloneConstantExpr(m_arena, fieldInfo->countExpr);
                    synth->templateArgs.push_back(countArg);
                }
                return synth;
            }
        }
    }
    else if(expr.kind == ExprKind::Index && expr.lhs){
        const TypeRef* containerType = nullptr;
        const MStringView lhsType = inferExprBaseType(ownerClass, method, *expr.lhs, scope, &containerType);
        if(!m_symbols.hasTypeSymbol(lhsType)){
            if(IsStringLikeType(lhsType)){
                TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                synth->name = BuiltinTypeSemantics::ByteScalarTypeName();
                return synth;
            }
            if(const BuiltinReceiverMethodInfo* builtinOpIdx = FindBuiltinReceiverMethod(lhsType, OperatorSemantics::s_SubscriptSymbol); builtinOpIdx && builtinOpIdx->synthesizeTypeRef){
                TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                synth->name = builtinOpIdx->returnTypeName;
                return synth;
            }
            if(containerType){
                if(const BuiltinGenericTypeInfo* genericInfo = FindBuiltinGenericType(lhsType)){
                    if(genericInfo->isReflectedMap && containerType->templateArgs.size() >= 2u && containerType->templateArgs[1].type)
                        return m_symbols.unwrapTypeAlias(containerType->templateArgs[1].type);
                    if(genericInfo->isIndexableSequence && !containerType->templateArgs.empty() && containerType->templateArgs[0].type)
                        return m_symbols.unwrapTypeAlias(containerType->templateArgs[0].type);
                }
            }
        }
        const b8 recvIsConst = method ? isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
        const ClassDecl* opDeclCls = nullptr;
        if(const MethodDecl* opIdx = resolveCustomOperator(ownerClass, method, containerType, lhsType, OperatorSemantics::s_SubscriptSymbol, 1u, recvIsConst, &opDeclCls))
            return __hidden_adhd_type_infer::ResolveSubstitutedOperatorReturnType(m_symbols, *opIdx, opDeclCls, containerType);
    }
    else if((expr.kind == ExprKind::Unary || expr.kind == ExprKind::Binary) && expr.lhs && expr.op != TokenType::Equal){
        if(!expr.resolvedSimdType.empty() || !expr.resolvedUnalignedType.empty())
            return nullptr;
        const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
        if(!opSym.empty()){
            const TypeRef* lhsTypeRef = nullptr;
            const MStringView lhsType = inferExprBaseType(ownerClass, method, *expr.lhs, scope, &lhsTypeRef);
            if(lhsType == "CoopVec" && lhsTypeRef)
                return lhsTypeRef;
            if(expr.kind == ExprKind::Binary && expr.rhs && !OperatorSemantics::IsBoolReturnOperatorToken(expr.op)){
                const TypeRef* rhsTypeRef = nullptr;
                const MStringView rhsType = inferExprBaseType(ownerClass, method, *expr.rhs, scope, &rhsTypeRef);
                if(rhsType == "CoopVec" && rhsTypeRef)
                    return rhsTypeRef;
            }
            if(m_symbols.findClass(lhsType) || m_symbols.findInterface(lhsType) || FindTemplateParam(ownerClass, method, lhsType)){
                const usize opArity = (expr.kind == ExprKind::Unary) ? 0u : 1u;
                const b8 recvIsConst = method ? isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
                const ClassDecl* opDeclCls = nullptr;
                if(const MethodDecl* opMethod = resolveCustomOperator(ownerClass, method, lhsTypeRef, lhsType, opSym, opArity, recvIsConst, &opDeclCls))
                    return __hidden_adhd_type_infer::ResolveSubstitutedOperatorReturnType(m_symbols, *opMethod, opDeclCls, lhsTypeRef);
            }
        }
    }
    else if(expr.kind == ExprKind::Call && expr.lhs){
        const usize callArgCount = expr.arguments.size();
        MVector<MStringView> argTypeHints(m_arena);
        MVector<u8> argIsMutHints(m_arena);
        b8 hintsBuilt = false;
        const auto ensureCallArgHints = [&](){
            if(!hintsBuilt && callArgCount > 0u){
                buildCallArgHints(ownerClass, method, expr.arguments, scope, argTypeHints, argIsMutHints);
                hintsBuilt = true;
            }
        };
        const CallableTemplateDeduction templateDeducer(*this);
        const auto inferArg0Base = [this, ownerClass, method, scope](const Expr& argExpr, const TypeRef** outRef)noexcept{
            return inferExprBaseType(ownerClass, method, argExpr, scope, outRef);
        };
        if(const MethodDecl* preDispMethod = __hidden_adhd_type_infer::ResolvePreCheckGpuDispatchInterfaceMethod(m_symbols, expr, *this, ownerClass, method, scope)){
            if(preDispMethod->returnType)
                return m_symbols.unwrapTypeAlias(preDispMethod->returnType);
        }
        if(const TypeRef* gpuRet = inferGpuKernelCallTypeRef(ownerClass, method, expr, scope))
            return gpuRet;
        if(expr.lhs->kind == ExprKind::Identifier){
            if(m_symbols.hasMultipleFreeFunctions(expr.lhs->text))
                ensureCallArgHints();
            if(const MethodDecl* fn = m_symbols.findFreeFunction(expr.lhs->text, &callArgCount, argTypeHints, argIsMutHints))
                return __hidden_adhd_type_infer::SubstituteCallableReturnType(m_arena, m_symbols, ownerClass, method, *fn, nullptr, nullptr, expr, scope, templateDeducer);
            if(const ScopedVarInfo* local = FindScopedVar(scope, expr.lhs->text)){
                if(const TypeRef* ft = m_symbols.unwrapTypeAlias(local->type); ft && ft->isFuncType && ft->funcReturnType)
                    return m_symbols.unwrapTypeAlias(ft->funcReturnType);
                if(local->lambdaExpr && local->lambdaExpr->lambdaReturnType)
                    return m_symbols.unwrapTypeAlias(local->lambdaExpr->lambdaReturnType);
            }
            const MStringView baseCallee = m_symbols.resolveBaseTypeName(expr.lhs->text);
            if(m_symbols.findClass(baseCallee) || m_symbols.findTypeAlias(expr.lhs->text)){
                if(isConstructibleTypeName(expr.lhs->text, baseCallee)){
                    TypeRef* constructed = AllocateAstNode<TypeRef>(m_arena);
                    constructed->name = expr.lhs->text;
                    constructed->templateArgs = expr.callTemplateArgs;
                    return m_symbols.unwrapTypeAlias(constructed);
                }
            }
            if(!m_symbols.hasTypeSymbol(baseCallee)){
                if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(expr.lhs->text)){
                    if((expr.lhs->text == "coopVecMatMul" || expr.lhs->text == "coopVecMatMulAdd"
                        || expr.lhs->text == "coopVecMatMulPacked" || expr.lhs->text == "coopVecMatMulAddPacked")
                        && !expr.callTemplateArgs.empty()){
                        TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                        synth->name = "CoopVec";
                        synth->templateArgs = expr.callTemplateArgs;
                        return synth;
                    }
                    if(fnInfo->returnRule == BuiltinFunctionReturnRule::Select && expr.arguments.size() == 3u && expr.arguments[0] && expr.arguments[1] && expr.arguments[2]){
                        const auto argType = [&](const usize i){ return inferExprTypeName(ownerClass, method, *expr.arguments[i], scope); };
                        const MStringView result = SelectResultType(argType(0u), argType(1u), argType(2u));
                        if(BuiltinTypeSemantics::IsScalarType(result) || SymbolTable::IsSimdRegisterVectorType(result)
                            || FindBuiltinUnalignedVectorType(result) || result == BuiltinTypeSemantics::StringViewTypeName())
                            return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, result, {}, {}, {});
                        return inferExprTypeRef(ownerClass, method, *expr.arguments[1], scope);
                    }
                    if(const TypeRef* builtinRet = __hidden_adhd_type_infer::InferBuiltinFunctionReturnTypeRef(m_arena, m_symbols, *fnInfo, expr, inferArg0Base))
                        return builtinRet;
                }
            }
            if(isConstructibleTypeName(expr.lhs->text, baseCallee)){
                TypeRef* constructed = AllocateAstNode<TypeRef>(m_arena);
                constructed->name = expr.lhs->text;
                constructed->templateArgs = expr.callTemplateArgs;
                return m_symbols.unwrapTypeAlias(constructed);
            }
        }
        else if(expr.lhs->kind == ExprKind::ThisMember && ownerClass){
            const b8 isConstThis = method ? isThisConstInScope(*method, scope) : false;
            if(m_symbols.hasMultipleClassMethods(*ownerClass, expr.lhs->text, false))
                ensureCallArgHints();
            if(const MethodDecl* m = m_symbols.findClassMethod(*ownerClass, expr.lhs->text, &callArgCount, isConstThis, false, argTypeHints, argIsMutHints))
                return __hidden_adhd_type_infer::SubstituteCallableReturnType(m_arena, m_symbols, ownerClass, method, *m, nullptr, nullptr, expr, scope, templateDeducer);
            if(const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, expr.lhs->text)){
                if(const TypeRef* ft = m_symbols.unwrapTypeAlias(field->type); ft && ft->isFuncType && ft->funcReturnType)
                    return m_symbols.unwrapTypeAlias(ft->funcReturnType);
            }
            if(const BuiltinReceiverMethodInfo* inheritedRecv = m_symbols.findInheritedBuiltinReceiverMethod(ownerClass, nullptr, expr.lhs->text); inheritedRecv && !inheritedRecv->returnTypeName.empty())
                return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, inheritedRecv->returnTypeName, inheritedRecv->returnTypeArgName, inheritedRecv->returnNestedTypeArgName, inheritedRecv->returnErrorTypeName, inheritedRecv->returnTypeArgRefMode, inheritedRecv->returnRefMode);
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const TypeRef* recvTypeRef = nullptr;
            const MStringView lhsType = inferExprBaseType(ownerClass, method, *expr.lhs->lhs, scope, &recvTypeRef);
            const MStringView mName = expr.lhs->text;
            if(const ClassDecl* cls = m_symbols.findClass(lhsType)){
                const b8 recvIsConst = method ? isReceiverConst(ownerClass, *method, *expr.lhs->lhs, scope) : false;
                if(m_symbols.hasMultipleClassMethods(*cls, mName, false))
                    ensureCallArgHints();
                if(const MethodDecl* m = m_symbols.findClassMethod(*cls, mName, &callArgCount, recvIsConst, !m_symbols.canAccessPrivateMembers(*cls, ownerClass), argTypeHints, argIsMutHints))
                    return __hidden_adhd_type_infer::SubstituteCallableReturnType(m_arena, m_symbols, ownerClass, method, *m, cls, recvTypeRef, expr, scope, templateDeducer);
                if(const FieldDecl* field = SymbolTable::FindClassField(*cls, mName)){
                    const TypeRef* ft = m_symbols.substituteTypeParams(field->type, cls->templateParams, recvTypeRef);
                    if(const TypeRef* uft = m_symbols.unwrapTypeAlias(ft); uft && uft->isFuncType && uft->funcReturnType)
                        return m_symbols.unwrapTypeAlias(uft->funcReturnType);
                }
                if(const BuiltinReceiverMethodInfo* inheritedRecv = m_symbols.findInheritedBuiltinReceiverMethod(cls, nullptr, mName); inheritedRecv && !inheritedRecv->returnTypeName.empty())
                    return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, inheritedRecv->returnTypeName, inheritedRecv->returnTypeArgName, inheritedRecv->returnNestedTypeArgName, inheritedRecv->returnErrorTypeName, inheritedRecv->returnTypeArgRefMode, inheritedRecv->returnRefMode);
            }
            else if(const InterfaceDecl* ifaceDecl = recvTypeRef ? m_symbols.findInterface(lhsType) : nullptr){
                if(m_symbols.hasMultipleInterfaceMethods(*recvTypeRef, mName))
                    ensureCallArgHints();
                if(const MethodDecl* m = m_symbols.findInterfaceMethod(*recvTypeRef, mName, &callArgCount, 0u, argTypeHints, argIsMutHints); m && m->returnType)
                    return m_symbols.unwrapTypeAlias(m->returnType);
                if(const BuiltinReceiverMethodInfo* inheritedRecv = m_symbols.findInheritedBuiltinReceiverMethod(nullptr, ifaceDecl, mName); inheritedRecv && !inheritedRecv->returnTypeName.empty())
                    return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, inheritedRecv->returnTypeName, inheritedRecv->returnTypeArgName, inheritedRecv->returnNestedTypeArgName, inheritedRecv->returnErrorTypeName, inheritedRecv->returnTypeArgRefMode, inheritedRecv->returnRefMode);
            }
            else if(const TemplateParamDecl* tp = FindTemplateParam(ownerClass, method, lhsType)){
                for(const TypeRef* boundRef : tp->interfaceBounds){
                    if(!boundRef)
                        continue;
                    if(m_symbols.hasMultipleInterfaceMethods(*boundRef, mName))
                        ensureCallArgHints();
                    if(const MethodDecl* m = m_symbols.findInterfaceMethod(*boundRef, mName, &callArgCount, 0u, argTypeHints, argIsMutHints))
                        return m->returnType ? m_symbols.unwrapTypeAlias(m->returnType) : nullptr;
                }
            }
            else if(!m_symbols.hasTypeSymbol(lhsType)){
                if(const BuiltinReceiverMethodInfo* recvMethod = FindBuiltinReceiverMethod(lhsType, mName); recvMethod && recvMethod->synthesizeTypeRef){
                    if(mName == "subspan" && recvTypeRef && (lhsType == "GpuSpan" || lhsType == "GpuBuffer")){
                        TypeRef* result = AllocateAstNode<TypeRef>(m_arena);
                        result->name = "GpuSpan";
                        result->templateArgs = recvTypeRef->templateArgs;
                        return result;
                    }
                    if(lhsType == "GpuBuffer" && (mName == "rawBuffer" || mName == "rawBufferUniform")){
                        const b8 recvIsConst = method ? isReceiverConst(ownerClass, *method, *expr.lhs->lhs, scope) : false;
                        return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, recvIsConst ? MStringView("ByteAddressBuffer") : MStringView("RWByteAddressBuffer"), {}, {}, {}, ParamPassingMode::None);
                    }
                    if(lhsType == "GpuBuffer" && (mName == "asStructuredBuffer" || mName == "asStructuredBufferUniform")){
                        const b8 recvIsConst = method ? isReceiverConst(ownerClass, *method, *expr.lhs->lhs, scope) : false;
                        TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                        synth->name = recvIsConst ? "StructuredBuffer" : "RWStructuredBuffer";
                        if(recvTypeRef && !recvTypeRef->templateArgs.empty())
                            synth->templateArgs = recvTypeRef->templateArgs;
                        return synth;
                    }
                    if(recvMethod->returnsFirstTypeArg && recvTypeRef && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type){
                        const TypeRef* arg0 = m_symbols.unwrapTypeAlias(recvTypeRef->templateArgs[0].type);
                        if(!recvMethod->returnTypeName.empty()){
                            TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                            synth->name = recvMethod->returnTypeName;
                            synth->refMode = recvMethod->returnRefMode;
                            if(arg0){
                                TypeArg valArg;
                                valArg.type = (recvMethod->returnTypeArgRefMode != ParamPassingMode::None && arg0->refMode == ParamPassingMode::None)
                                    ? CloneTypeRefWithMode(m_arena, *arg0, recvMethod->returnTypeArgRefMode)
                                    : CloneTypeRef(m_arena, arg0);
                                synth->templateArgs.push_back(valArg);
                            }
                            if(!recvMethod->returnErrorTypeName.empty()){
                                TypeRef* errType = AllocateAstNode<TypeRef>(m_arena);
                                errType->name = recvMethod->returnErrorTypeName;
                                TypeArg errArg;
                                errArg.type = errType;
                                synth->templateArgs.push_back(errArg);
                            }
                            return synth;
                        }
                        if(arg0 && recvMethod->returnRefMode != ParamPassingMode::None && arg0->refMode == ParamPassingMode::None)
                            return CloneTypeRefWithMode(m_arena, *arg0, recvMethod->returnRefMode);
                        return arg0;
                    }
                    if(recvMethod->returnsReceiverType && recvTypeRef)
                        return m_symbols.unwrapTypeAlias(recvTypeRef);
                    if(recvMethod->returnTypeName.empty() && !expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
                        return m_symbols.unwrapTypeAlias(expr.callTemplateArgs[0].type);
                    const MStringView effRetName = __hidden_adhd_type_infer::ResolveGpuTextureGatherReturnTypeName(*recvMethod, recvTypeRef, m_symbols);
                    return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, effRetName, recvMethod->returnTypeArgName, recvMethod->returnNestedTypeArgName, recvMethod->returnErrorTypeName, recvMethod->returnTypeArgRefMode, recvMethod->returnRefMode);
                }
                if(recvTypeRef && FindSpecialMethodSemantics(mName) == SpecialMethodKind::CheckedElementAccess){
                    const BuiltinGenericTypeInfo* container = FindBuiltinGenericType(lhsType);
                    if(container && (container->isReflectedMap || container->isIndexableSequence)){
                        const usize element = container->isReflectedMap ? 1u : 0u;
                        if(element < recvTypeRef->templateArgs.size())
                            return m_symbols.unwrapTypeAlias(recvTypeRef->templateArgs[element].type);
                    }
                }
                if(recvTypeRef && FindBuiltinGenericType(lhsType) && !recvTypeRef->templateArgs.empty() && recvTypeRef->templateArgs[0].type){
                    if(const BuiltinMemberMethodInfo* memberInfo = FindBuiltinMemberMethod(mName)){
                        if(memberInfo->returnRule == BuiltinMemberReturnRule::FirstTypeArg)
                            return m_symbols.unwrapTypeAlias(recvTypeRef->templateArgs[0].type);
                        if(memberInfo->returnRule == BuiltinMemberReturnRule::SecondTypeArgOrDefault){
                            if(recvTypeRef->templateArgs.size() >= 2u && recvTypeRef->templateArgs[1].type)
                                return m_symbols.unwrapTypeAlias(recvTypeRef->templateArgs[1].type);
                            TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                            synth->name = memberInfo->returnTypeName;
                            return synth;
                        }
                        if(memberInfo->returnRule == BuiltinMemberReturnRule::ReceiverType)
                            return m_symbols.unwrapTypeAlias(recvTypeRef);
                    }
                }
            }
        }
        else if(expr.lhs->kind == ExprKind::Lambda){
            if(expr.lhs->lambdaReturnType)
                return m_symbols.unwrapTypeAlias(expr.lhs->lambdaReturnType);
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
            if(allowedScope){
                if(const GpuVariantScopeCallMatch variantMatch = resolveGpuVariantScopeCall(qual, targetName, memberName))
                    return __hidden_adhd_type_infer::SynthesizeBuiltinReturnTypeRef(m_arena, variantMatch.overflow() ? MStringView("GpuVariantString") : BuiltinTypeSemantics::StringViewTypeName(), {}, {}, {}, ParamPassingMode::None);
                if(const ClassDecl* scopedTypeCls = m_symbols.findClassQualified(qual, JoinScopedCppName(m_arena, targetName, memberName))){
                    TypeRef* tr = AllocateAstNode<TypeRef>(m_arena);
                    if(!expr.lhs->callTemplateArgs.empty()){
                        tr->name = qual.empty() ? targetName : JoinScopedCppName(m_arena, qual, targetName);
                        tr->nestedMemberName = memberName;
                        tr->templateArgs = expr.lhs->callTemplateArgs;
                    }
                    else{
                        tr->name = scopedTypeCls->name;
                    }
                    return tr;
                }
            }
            if(expr.lhs->scopeChain.size() == 2u && isUnshadowedTypeScopeAccess(scope, expr.lhs->scopeChain[0])){
                if(const ClassDecl* scopedCls = m_symbols.findClass(m_symbols.resolveBaseTypeName(expr.lhs->scopeChain[0]))){
                    if(m_symbols.hasMultipleClassMethods(*scopedCls, expr.lhs->scopeChain[1], true))
                        ensureCallArgHints();
                    if(const MethodDecl* m = m_symbols.findClassMethod(*scopedCls, expr.lhs->scopeChain[1], &callArgCount, false, !m_symbols.canAccessPrivateMembers(*scopedCls, ownerClass), argTypeHints, argIsMutHints, true))
                        return __hidden_adhd_type_infer::SubstituteCallableReturnType(m_arena, m_symbols, ownerClass, method, *m, nullptr, nullptr, expr, scope, templateDeducer);
                    if(const FieldDecl* staticField = SymbolTable::FindClassField(*scopedCls, expr.lhs->scopeChain[1]); staticField && staticField->isStatic && staticField->type){
                        if(const TypeRef* uft = m_symbols.unwrapTypeAlias(staticField->type); uft && uft->isFuncType && uft->funcReturnType)
                            return m_symbols.unwrapTypeAlias(uft->funcReturnType);
                    }
                }
                if(!m_symbols.hasTypeSymbol(expr.lhs->scopeChain[0])){
                    if(expr.lhs->scopeChain[0] == "CoopVec" && !expr.lhs->callTemplateArgs.empty()
                        && (expr.lhs->scopeChain[1] == "load" || expr.lhs->scopeChain[1] == "loadCoherent" || expr.lhs->scopeChain[1] == "replicate")){
                        TypeRef* synth = AllocateAstNode<TypeRef>(m_arena);
                        synth->name = "CoopVec";
                        synth->templateArgs = expr.lhs->callTemplateArgs;
                        return synth;
                    }
                    if(const BuiltinFunctionInfo* fnInfo = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1])){
                        if(const TypeRef* builtinRet = __hidden_adhd_type_infer::InferBuiltinFunctionReturnTypeRef(m_arena, m_symbols, *fnInfo, expr, inferArg0Base))
                            return builtinRet;
                    }
                }
            }
        }
        else{
            if(const TypeRef* lhsTypeRef = inferExprTypeRef(ownerClass, method, *expr.lhs, scope)){
                if(const TypeRef* uft = m_symbols.unwrapTypeAlias(lhsTypeRef); uft && uft->isFuncType && uft->funcReturnType)
                    return m_symbols.unwrapTypeAlias(uft->funcReturnType);
            }
        }
    }
    else if((expr.kind == ExprKind::Cast || expr.kind == ExprKind::BitCast) && expr.targetType){
        return m_symbols.unwrapTypeAlias(expr.targetType);
    }
    return nullptr;
}

MStringView TypeChecker::inferExprBaseType(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& expr, const Span<const ScopedVarInfo> scope, const TypeRef** outTypeRef)const noexcept{
    if(!expr.resolvedSimdType.empty()){
        if(outTypeRef)
            *outTypeRef = nullptr;
        return expr.resolvedSimdType;
    }
    if(!expr.resolvedUnalignedType.empty()){
        if(outTypeRef)
            *outTypeRef = nullptr;
        return expr.resolvedUnalignedType;
    }
    if((expr.kind == ExprKind::Unary && expr.lhs) || expr.kind == ExprKind::Binary){
        const TypeRef* lhsTypeRef = nullptr;
        const MStringView lhsT = expr.lhs ? inferExprBaseType(ownerClass, method, *expr.lhs, scope, &lhsTypeRef) : MStringView{};
        if(expr.lhs && expr.op != TokenType::Equal){
            const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
            if(!opSym.empty() && (m_symbols.findClass(lhsT) || m_symbols.findInterface(lhsT) || FindTemplateParam(ownerClass, method, lhsT))){
                const usize opArity = (expr.kind == ExprKind::Unary) ? 0u : 1u;
                const b8 recvIsConst = method ? isReceiverConst(ownerClass, *method, *expr.lhs, scope) : false;
                const ClassDecl* opDeclCls = nullptr;
                if(const MethodDecl* opMethod = resolveCustomOperator(ownerClass, method, lhsTypeRef, lhsT, opSym, opArity, recvIsConst, &opDeclCls)){
                    const TypeRef* unwrapped = __hidden_adhd_type_infer::ResolveSubstitutedOperatorReturnType(m_symbols, *opMethod, opDeclCls, lhsTypeRef);
                    if(outTypeRef)
                        *outTypeRef = unwrapped;
                    return unwrapped ? m_symbols.resolveBaseTypeName(unwrapped->name) : MStringView{};
                }
            }
        }
        if(outTypeRef)
            *outTypeRef = nullptr;
        if(OperatorSemantics::IsBoolReturnOperatorToken(expr.op)){
            if(expr.isVectorBoolOp){
                if(lhsT == "b8x2" || lhsT == "b8x3" || lhsT == "b8x4")
                    return lhsT;
                const u32 lanes = SimdMathOperandLanes(expr);
                if(lanes == 2u)
                    return MStringView("b8x2");
                if(lanes == 3u)
                    return MStringView("b8x3");
                return MStringView("b8x4");
            }
            return BuiltinTypeSemantics::BoolScalarTypeName();
        }
        if(expr.kind == ExprKind::Unary){
            if(!OperatorSemantics::IsIncrementOrDecrementOperatorToken(expr.op)){
                if(const auto* type = BuiltinTypeSemantics::FindBuiltinScalarType(lhsT); type && type->isInteger)
                    return BuiltinTypeSemantics::PromoteIntegralOperands(type)->adhdName;
            }
            return lhsT;
        }
        if(SymbolTable::IsSimdType(lhsT))
            return lhsT;
        const MStringView rhsT = expr.rhs ? inferExprTypeName(ownerClass, method, *expr.rhs, scope) : MStringView{};
        if(SymbolTable::IsSimdType(rhsT) || rhsT == "CoopVec")
            return rhsT;
        if(m_symbols.isEnumType(lhsT))
            return lhsT;
        if(m_symbols.isEnumType(rhsT))
            return rhsT;
        if(!OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op)
            && BuiltinTypeSemantics::IsScalarType(lhsT) && BuiltinTypeSemantics::IsScalarType(rhsT)){
            if(const MStringView promotedFloat = BuiltinTypeSemantics::PromoteFloatScalarTypes(lhsT, rhsT); !promotedFloat.empty())
                return promotedFloat;
            const b8 shift = expr.op == TokenType::LessLess || expr.op == TokenType::GreaterGreater;
            if(const MStringView promotedInt = BuiltinTypeSemantics::PromoteIntegerScalarTypes(lhsT, rhsT, shift); !promotedInt.empty())
                return promotedInt;
        }
        return !lhsT.empty() ? lhsT : rhsT;
    }
    const TypeRef* typeRef = inferExprTypeRef(ownerClass, method, expr, scope);
    if(outTypeRef)
        *outTypeRef = typeRef;
    if(typeRef)
        return m_symbols.resolveBaseTypeName(typeRef->name);
    if(const MStringView fast = inferExprTypeNameFastPrefix(ownerClass, method, expr, scope); !fast.empty())
        return fast;
    return inferExprTypeNameFallbackSuffix(ownerClass, method, expr, scope);
}

b8 TypeChecker::isGpuGraphPassExpr(const ClassDecl* ownerClass, const MethodDecl* method, const Expr& arg0, const Span<const ScopedVarInfo> scope, MStringView* const outCmdBase)const noexcept{
    const TypeRef* cmdType = inferExprTypeRef(ownerClass, method, arg0, scope);
    const TypeRef* cmdUnw = cmdType ? m_symbols.unwrapTypeAlias(cmdType) : nullptr;
    const MStringView cmdBase = cmdUnw
        ? m_symbols.resolveBaseTypeName(cmdUnw->name)
        : inferExprBaseType(ownerClass, method, arg0, scope);
    if(outCmdBase)
        *outCmdBase = cmdBase;
    if(BuiltinTypeSemantics::IsGpuGraphPassTypeName(cmdBase))
        return true;
    if(const ClassDecl* cmdCls = m_symbols.findClass(cmdBase)){
        for(const TypeRef* ifaceRef : cmdCls->implementedInterfaces){
            if(ifaceRef && m_symbols.resolveBaseTypeName(ifaceRef->name) == "IGpuGraphPass")
                return true;
        }
        const usize submitArity = 3u;
        const MethodDecl* submitMethod = m_symbols.findClassMethod(*cmdCls, "submit", &submitArity, false, true);
        if(submitMethod && !submitMethod->isStatic && !submitMethod->templateParams.empty() && submitMethod->params.size() == 3u){
            const TypeRef* p0 = submitMethod->params[0].type ? m_symbols.unwrapTypeAlias(submitMethod->params[0].type) : nullptr;
            const TypeRef* p1 = submitMethod->params[1].type ? m_symbols.unwrapTypeAlias(submitMethod->params[1].type) : nullptr;
            const MStringView p0Base = p0 ? m_symbols.resolveBaseTypeName(p0->name) : MStringView{};
            const MStringView p1Base = p1 ? m_symbols.resolveBaseTypeName(p1->name) : MStringView{};
            if(p0Base == "GpuResourceBindings" && p1Base == "StringView")
                return true;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

