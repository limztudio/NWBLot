// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "type_comparator.h"
#include "type_layout_analyzer.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/keyword_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


const TemplateParamDecl* TypeChecker::FindTemplateParam(const ClassDecl* ownerClass, const MethodDecl* method, const MStringView name)noexcept{
    return FindEnclosingTemplateParam(ownerClass, method, name, false);
}

b8 TypeChecker::checkTemplateParamBounds(const Span<const TemplateParamDecl> params, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, MVector<ParseError>& errors){
    b8 ok = true;
    MethodDecl tempMethodScope(m_arena);
    if(!enclosingMethod){
        tempMethodScope.templateParams.reserve(params.size());
        for(const TemplateParamDecl& tp : params)
            tempMethodScope.templateParams.push_back(tp);
    }
    const MethodDecl* effectiveMethod = enclosingMethod ? enclosingMethod : &tempMethodScope;

    for(usize i = 0u; i < params.size(); ++i){
        const TemplateParamDecl& param = params[i];
        for(usize j = 0u; j < i; ++j){
            if(params[j].name == param.name){
                reportError(errors, param.span, "duplicate template parameter name");
                ok = false;
                break;
            }
        }
        if(param.constValueType){
            if(!checkTypeRef(*param.constValueType, errors, enclosingClass, effectiveMethod)){
                ok = false;
            }
            else{
                const TypeRef* unwrappedConstType = m_symbols.unwrapTypeAlias(param.constValueType);
                const MStringView baseConstName = unwrappedConstType ? m_symbols.resolveBaseTypeName(unwrappedConstType->name) : MStringView{};
                if(!unwrappedConstType || m_symbols.resolveRefMode(param.constValueType) != ParamPassingMode::None || !(BuiltinTypeSemantics::IsIntegralOrBoolScalarType(baseConstName) || m_symbols.findEnum(baseConstName) != nullptr || FindBuiltinEnum(baseConstName) != nullptr)){
                    reportError(errors, param.span, "non-type template parameter must have an integer, b8, enum, or flag value type");
                    ok = false;
                }
            }
        }
        for(usize bIdx = 0u; bIdx < param.interfaceBounds.size(); ++bIdx){
            TypeRef* boundRef = param.interfaceBounds[bIdx];
            if(!boundRef)
                continue;
            const TypeRef* resolvedBound = m_symbols.unwrapTypeAlias(boundRef);
            const MStringView boundName = resolvedBound ? resolvedBound->name : boundRef->name;
            if(TypeComparator(m_symbols).hasEquivalentInPrefix(Span<const TypeRef* const>(param.interfaceBounds.data(), bIdx), boundRef)){
                reportError(errors, param.span, "duplicate interface bound on template parameter");
                ok = false;
            }
            if(const ClassDecl* boundCls = m_symbols.findClass(boundName); boundCls && !(boundCls->isExtern && boundCls->isPolymorphicBase)){
                reportError(errors, param.span, "template parameter bound must be an 'interface', not a concrete 'class'");
                ok = false;
            }
            else if(!m_symbols.findClass(boundName) && !m_symbols.findInterface(boundName) && !m_symbols.isPolymorphicBaseBuiltinType(boundName)){
                reportError(errors, param.span, "unknown interface bound on template parameter");
                ok = false;
            }
            else if(!checkTypeRef(*boundRef, errors, enclosingClass, effectiveMethod)){
                ok = false;
            }
        }
    }
    return ok;
}

b8 TypeChecker::interfaceInheritsFrom(const TypeRef& ifaceRef, const TypeRef& requiredIface, const u32 depth)const noexcept{
    if(depth > 16u)
        return false;
    const TypeRef* unwrappedIface = m_symbols.unwrapTypeAlias(&ifaceRef);
    const TypeRef* unwrappedReq = m_symbols.unwrapTypeAlias(&requiredIface);
    if(!unwrappedIface || !unwrappedReq)
        return false;

    if(unwrappedIface->name == unwrappedReq->name){
        if(unwrappedReq->templateArgs.empty() || TypeComparator(m_symbols).areEquivalentIgnoringRefMode(unwrappedIface, unwrappedReq))
            return true;
    }

    if(const InterfaceDecl* ifaceDecl = m_symbols.findInterface(unwrappedIface->name)){
        const ClassRoleContractInfo* assetContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Asset);
        if(!ifaceDecl->assetTypeName.empty() && assetContract && m_symbols.resolveBaseTypeName(unwrappedReq->name) == assetContract->implicitInterfaceAdhdName)
            return true;
        for(const TypeRef* rawBase : ifaceDecl->baseInterfaces){
            if(!rawBase)
                continue;
            const TypeRef* subBase = m_symbols.substituteTypeParams(rawBase, ifaceDecl->templateParams, unwrappedIface);
            if(subBase && interfaceInheritsFrom(*subBase, *unwrappedReq, depth + 1u))
                return true;
        }
    }
    return false;
}

b8 TypeChecker::classImplementsInterface(const ClassDecl& cls, const TypeRef* implClassRef, const TypeRef& requiredIface)const noexcept{
    const TypeRef* unwrappedReq = m_symbols.unwrapTypeAlias(&requiredIface);
    if(!unwrappedReq)
        return false;

    const MStringView reqBaseName = m_symbols.resolveBaseTypeName(unwrappedReq->name);
    if(cls.concreteBase && classImplementsInterface(*cls.concreteBase, nullptr, requiredIface))
        return true;
    const ClassRoleContractInfo* assetContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Asset);
    const ClassRoleContractInfo* subsystemContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Subsystem);
    if(!cls.subsystemTypeName.empty() && subsystemContract && reqBaseName == subsystemContract->implicitInterfaceAdhdName)
        return true;
    const ClassRoleContractInfo* sysContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::System);
    const ClassRoleContractInfo* logicContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::Logic);
    if((!cls.assetTypeName.empty() || !cls.subsystemTypeName.empty()) && assetContract && reqBaseName == assetContract->implicitInterfaceAdhdName)
        return true;
    if(!cls.systemTypeName.empty() && sysContract && reqBaseName == sysContract->implicitInterfaceAdhdName)
        return true;
    if(cls.isLogic && logicContract && reqBaseName == logicContract->implicitInterfaceAdhdName)
        return true;

    const TypeRef* unwrappedImplCls = implClassRef ? m_symbols.unwrapTypeAlias(implClassRef) : nullptr;
    for(const TypeRef* rawImpl : cls.implementedInterfaces){
        if(!rawImpl)
            continue;
        const TypeRef* subImpl = m_symbols.substituteTypeParams(rawImpl, cls.templateParams, unwrappedImplCls);
        if(subImpl && interfaceInheritsFrom(*subImpl, *unwrappedReq))
            return true;
    }
    return false;
}

b8 TypeChecker::checkTemplateArgBounds(const Span<const TemplateParamDecl> params, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, const SourceSpan span, const Span<TypeArg> args, MVector<ParseError>& errors){
    b8 ok = true;
    if(args.size() != params.size()){
        reportError(errors, span, "template argument count does not match template parameter list");
        ok = false;
    }
    const usize count = params.size() < args.size() ? params.size() : args.size();
    for(usize i = 0u; i < count; ++i){
        const TemplateParamDecl& param = params[i];
        TypeArg& arg = args[i];
        if(param.constValueType){
            b8 deferred = false;
            if(!NormalizeConstantTemplateArg(enclosingClass, enclosingMethod, m_symbols, arg, m_arena, &deferred)){
                reportError(errors, span, "expected constant value argument for template value parameter");
                ok = false;
                continue;
            }
            const Expr* const cexpr = arg.constantExpr;
            const MStringView paramConstBase = m_symbols.resolveBaseTypeName(param.constValueType->name);
            const b8 isBool = IsBoolValuedConstExpr(cexpr, m_symbols);
            const b8 dependent = HasDependentConstTemplateParam(cexpr, enclosingClass, enclosingMethod);
            if(BuiltinTypeSemantics::IsBoolScalarType(paramConstBase) && !isBool && !dependent){
                reportError(errors, span, "expected boolean constant value argument for 'const b8' template parameter");
                ok = false;
            }
            else if(!BuiltinTypeSemantics::IsBoolScalarType(paramConstBase) && isBool){
                reportError(errors, span, "cannot pass boolean constant for non-'b8' template value parameter");
                ok = false;
            }
            else if(dependent || deferred)
                continue;
            else if(const auto* type = BuiltinTypeSemantics::FindBuiltinScalarType(paramConstBase); type && type->isInteger){
                GpuSpanDetail::LaunchInteger value;
                if(!TryEvaluateLaunchInteger(cexpr, m_symbols, {}, value)){
                    reportError(errors, span, "integer template argument must evaluate to compile-time integer value");
                    ok = false;
                }
                else if(!value.fits(type->minIntValue, static_cast<u64>(type->maxIntValue))){
                    reportError(errors, span, "integer template argument does not fit its declared type");
                    ok = false;
                }
            }
            else{
                const EnumDecl* expectedEnum = m_symbols.findEnum(paramConstBase);
                const EnumDecl* argEnum = nullptr;
                i64 value = 0;
                if(expectedEnum && IsValidScopedEnumTemplateArg(cexpr, m_symbols, &argEnum) && argEnum != expectedEnum){
                    reportError(errors, span, "enum/flag template value argument does not match template parameter type");
                    ok = false;
                }
                else if((expectedEnum || isBool) && !TryEvaluateExprConstant(cexpr, m_symbols, value)){
                    reportError(errors, span, "template argument must evaluate to compile-time boolean or enum value");
                    ok = false;
                }
            }
            continue;
        }
        if(!arg.type){
            reportError(errors, span, "expected type argument for template type parameter");
            ok = false;
            continue;
        }
        if(param.interfaceBounds.empty())
            continue;

        const MStringView argTypeName = m_symbols.resolveBaseTypeName(arg.type->name);
        const TemplateParamDecl* dependentTp = FindTemplateParam(enclosingClass, enclosingMethod, arg.type->name);
        if(!dependentTp && argTypeName != arg.type->name)
            dependentTp = FindTemplateParam(enclosingClass, enclosingMethod, argTypeName);
        if(dependentTp){
            for(const TypeRef* boundRef : param.interfaceBounds){
                if(!boundRef)
                    continue;
                const TypeRef* subBound = m_symbols.substituteTypeParams(*boundRef, params, args);
                if(!subBound)
                    continue;
                b8 boundSatisfied = false;
                for(const TypeRef* tpBound : dependentTp->interfaceBounds){
                    if(tpBound && interfaceInheritsFrom(*tpBound, *subBound)){
                        boundSatisfied = true;
                        break;
                    }
                }
                if(!boundSatisfied){
                    reportError(errors, span, "dependent template type argument does not satisfy required interface bound");
                    ok = false;
                }
            }
            continue;
        }

        const ClassDecl* argClass = m_symbols.findClass(argTypeName);
        const TypeRef* resolvedArgType = m_symbols.unwrapTypeAlias(arg.type);
        for(const TypeRef* boundRef : param.interfaceBounds){
            if(!boundRef)
                continue;
            const TypeRef* subBound = m_symbols.substituteTypeParams(*boundRef, params, args);
            if(!argClass || !subBound || !classImplementsInterface(*argClass, resolvedArgType, *subBound)){
                reportError(errors, span, "template type argument does not implement required interface bound");
                ok = false;
            }
        }
    }
    return ok;
}

b8 TypeChecker::checkTemplateArgTypes(MVector<ParseError>& errors, const Span<TypeArg> templateArgs, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, const SourceSpan fallbackSpan, const b8 allowFirstVoidArg, const b8 allowInterfaceArgs){
    b8 ok = true;
    for(usize i = 0u; i < templateArgs.size(); ++i){
        TypeArg& targ = templateArgs[i];
        if(targ.constantExpr){
            const auto recordConstExprHeaders = [&](const auto& self, const Expr* const expr) -> void{
                if(!expr)
                    return;
                if(expr->kind == ExprKind::Identifier){
                    if(const Stmt* constant = m_symbols.findGlobalConstant(expr->text))
                        recordRequiredHeader(constant->requiredHeader);
                }
                else if(expr->kind == ExprKind::ScopeAccess && expr->scopeChain.size() >= 3u){
                    const usize n = expr->scopeChain.size();
                    const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr->scopeChain.data(), n - 3u), expr->hasLeadingScope, m_arena);
                    if(const EnumDecl* enumDecl = m_symbols.findGpuVariantEnumQualified(qual, expr->scopeChain[n - 3u], expr->scopeChain[n - 2u]))
                        recordRequiredHeader(enumDecl->requiredHeader);
                    else if(const EnumDecl* e2 = m_symbols.findEnum(m_symbols.resolveBaseTypeName(SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr->scopeChain.data(), n - 1u), expr->hasLeadingScope, m_arena))))
                        recordRequiredHeader(e2->requiredHeader);
                }
                else if(expr->kind == ExprKind::ScopeAccess && !expr->scopeChain.empty()){
                    if(const EnumDecl* enumDecl = m_symbols.findEnum(m_symbols.resolveBaseTypeName(expr->scopeChain[0])))
                        recordRequiredHeader(enumDecl->requiredHeader);
                }
                self(self, expr->lhs);
                self(self, expr->rhs);
                for(const Expr* const arg : expr->arguments)
                    self(self, arg);
            };
            recordConstExprHeaders(recordConstExprHeaders, targ.constantExpr);
        }
        if(targ.type){
            if(!checkTypeRef(*targ.type, errors, enclosingClass, enclosingMethod, allowFirstVoidArg && i == 0u))
                ok = false;
            const ParamPassingMode::Enum argRefMode = m_symbols.resolveRefMode(targ.type);
            const MStringView argBaseName = m_symbols.resolveBaseTypeName(targ.type->name);
            const InterfaceDecl* argIface = m_symbols.findInterface(argBaseName);
            if(!allowInterfaceArgs && argRefMode == ParamPassingMode::None && ((argIface && argIface->assetTypeName.empty()) || m_symbols.isAbstractBuiltinType(argBaseName))){
                reportError(errors, targ.type->span.line > 0u ? targ.type->span : fallbackSpan, "template type argument of 'interface' type must specify 'const' or 'mut'; interfaces cannot be stored or instantiated by value");
                ok = false;
            }
        }
    }
    return ok;
}

b8 TypeChecker::checkTypeRef(TypeRef& typeRef, MVector<ParseError>& errors, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, const b8 allowVoid){
    b8 ok = true;
    if(!FindTemplateParam(enclosingClass, enclosingMethod, typeRef.name))
        recordBuiltinTypeHeader(typeRef.name);
    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&typeRef);
    if(unwrapped && unwrapped != &typeRef && unwrapped->name != typeRef.name){
        if(!FindTemplateParam(enclosingClass, enclosingMethod, unwrapped->name))
            recordBuiltinTypeHeader(unwrapped->name);
    }
    const TypeAliasDecl* targetAlias = m_symbols.findTypeAlias(typeRef.name);
    const b8 isVoid = IsVoidTypeRef(&typeRef) || IsVoidTypeRef(unwrapped);
    if(isVoid){
        if(typeRef.refMode != ParamPassingMode::None || (unwrapped && unwrapped->refMode != ParamPassingMode::None)){
            reportError(errors, typeRef.span, "'void' cannot be qualified with 'const' or 'mut'");
            ok = false;
        }
        else if(!allowVoid){
            reportError(errors, typeRef.span, "'void' is a return-only type and cannot be used for variables, fields, parameters, casts, or template arguments");
            ok = false;
        }
    }
    else if(typeRef.refMode != ParamPassingMode::None && targetAlias){
        if(m_symbols.resolveRefMode(targetAlias->aliasedType) != ParamPassingMode::None){
            reportError(errors, typeRef.span, "cannot apply 'const' or 'mut' to a 'type' alias that already specifies a reference mode");
            ok = false;
        }
    }
    if(typeRef.isFuncType){
        if(typeRef.funcReturnType && !checkReturnTypeRef(*typeRef.funcReturnType, errors, enclosingClass, enclosingMethod, typeRef.span))
            ok = false;
        for(const FuncParamType& fp : typeRef.funcParams){
            if(fp.type){
                if(!checkTypeRef(*fp.type, errors, enclosingClass, enclosingMethod))
                    ok = false;
                if(!fp.type->isFuncType && SymbolTable::IsSimdStorageType(m_symbols.resolveBaseTypeName(fp.type->name))){
                    reportError(errors, fp.type->span, "SIMD memory-layout type cannot be used as a parameter; use 'VectorHalf', 'VectorSingle', 'VectorDouble', 'MatrixSingle', or 'MatrixDouble' instead");
                    ok = false;
                }
            }
        }
    }
    const ClassDecl* targetCls = m_symbols.findClassForTypeRef(typeRef);
    if(!targetCls && !typeRef.nestedMemberName.empty())
        targetCls = m_symbols.findClass(typeRef.name);
    const InterfaceDecl* targetIface = targetCls ? nullptr : m_symbols.findInterface(typeRef.name);
    const b8 hasTypeSym = (targetCls != nullptr) || (targetIface != nullptr) || (targetAlias != nullptr) || (m_symbols.findEnum(typeRef.name) != nullptr);
    const BuiltinGenericTypeInfo* genericInfo = hasTypeSym ? nullptr : FindBuiltinGenericType(typeRef.name);
    if(targetCls){
        if(!targetCls->templateParams.empty() || !typeRef.templateArgs.empty()){
            if(!checkTemplateArgBounds(targetCls->templateParams, enclosingClass, enclosingMethod, typeRef.span, typeRef.templateArgs, errors))
                ok = false;
        }
    }
    else if(targetIface){
        if(!targetIface->templateParams.empty() || !typeRef.templateArgs.empty()){
            if(!checkTemplateArgBounds(targetIface->templateParams, enclosingClass, enclosingMethod, typeRef.span, typeRef.templateArgs, errors))
                ok = false;
        }
    }
    else if(targetAlias){
        if(!targetAlias->templateParams.empty() || !typeRef.templateArgs.empty()){
            if(!checkTemplateArgBounds(targetAlias->templateParams, enclosingClass, enclosingMethod, typeRef.span, typeRef.templateArgs, errors))
                ok = false;
        }
    }
    else if(genericInfo){
        switch(genericInfo->paramKind){
        case GenericParamKind::SingleType:{
            if(typeRef.templateArgs.size() != 1u || !typeRef.templateArgs[0].type){
                reportError(errors, typeRef.span, "built-in generic type requires exactly 1 type argument");
                ok = false;
            }
            break;
        }
        case GenericParamKind::TwoType:{
            if(typeRef.templateArgs.size() != 2u || !typeRef.templateArgs[0].type || !typeRef.templateArgs[1].type){
                reportError(errors, typeRef.span, "built-in generic type requires exactly 2 type arguments");
                ok = false;
            }
            break;
        }
        case GenericParamKind::OneOrTwoType:{
            if(
                (typeRef.templateArgs.size() != 1u && typeRef.templateArgs.size() != 2u)
                || !typeRef.templateArgs[0].type
                || (typeRef.templateArgs.size() == 2u && !typeRef.templateArgs[1].type)
            ){
                reportError(errors, typeRef.span, "built-in generic type requires 1 or 2 type arguments");
                ok = false;
            }
            else if(
                typeRef.templateArgs.size() == 2u
                && (typeRef.name == "ConstantBuffer" || typeRef.name == "StructuredBuffer" || typeRef.name == "RWStructuredBuffer")
            ){
                const MStringView layoutBase = m_symbols.resolveBaseTypeName(typeRef.templateArgs[1].type->name);
                if(layoutBase != "Std430DataLayout" && layoutBase != "Std140DataLayout" && layoutBase != "ScalarDataLayout"){
                    reportError(errors, typeRef.span, "second template argument on GPU buffer must be 'Std430DataLayout', 'Std140DataLayout', or 'ScalarDataLayout'");
                    ok = false;
                }
            }
            break;
        }
        case GenericParamKind::TypeAndCount:{
            b8 validCapacity = typeRef.templateArgs.size() == 2u
                && typeRef.templateArgs[0].type != nullptr
                && NormalizeConstantTemplateArg(enclosingClass, enclosingMethod, m_symbols, typeRef.templateArgs[1], m_arena);
            if(validCapacity){
                const Expr* const capExpr = typeRef.templateArgs[1].constantExpr;
                if(!capExpr || IsBoolValuedConstExpr(capExpr, m_symbols) || IsValidScopedEnumTemplateArg(capExpr, m_symbols)){
                    validCapacity = false;
                }
                else if(HasDependentConstTemplateParam(capExpr, enclosingClass, enclosingMethod)){
                    if(capExpr->kind == ExprKind::Unary && capExpr->op == TokenType::Minus)
                        validCapacity = false;
                }
                else{
                    i64 capVal = 0;
                    if(TryEvaluateExprConstant(capExpr, m_symbols, capVal) && capVal <= 0)
                        validCapacity = false;
                }
            }
            if(!validCapacity){
                reportError(errors, typeRef.span, "built-in bounded container requires 1 element type argument and 1 positive integer compile-time constant capacity argument");
                ok = false;
            }
            else if(typeRef.name == "CoopVec" && typeRef.templateArgs[0].type && !FindTemplateParam(enclosingClass, enclosingMethod, typeRef.templateArgs[0].type->name)){
                const TypeRef* elemUnw = m_symbols.unwrapTypeAlias(typeRef.templateArgs[0].type);
                const MStringView elemBase = m_symbols.resolveBaseTypeName(elemUnw ? elemUnw->name : typeRef.templateArgs[0].type->name);
                const b8 isScalarArith = (elemBase == "f16" || elemBase == "f32" || elemBase == "f64"
                    || elemBase == "i8" || elemBase == "u8"
                    || elemBase == "i16" || elemBase == "u16"
                    || elemBase == "i32" || elemBase == "u32"
                    || elemBase == "i64" || elemBase == "u64");
                if(!isScalarArith){
                    reportError(errors, typeRef.templateArgs[0].type->span, "'CoopVec<T, N>' element type 'T' must be an arithmetic scalar ('f16', 'f32', 'f64', or fixed-width integer)");
                    ok = false;
                }
            }
            break;
        }
        case GenericParamKind::SingleConst:{
            const b8 validConstArg = typeRef.templateArgs.size() == 1u
                && NormalizeConstantTemplateArg(enclosingClass, enclosingMethod, m_symbols, typeRef.templateArgs[0], m_arena);
            if(!validConstArg){
                reportError(errors, typeRef.span, "built-in shader type requires 1 compile-time constant argument");
                ok = false;
            }
            break;
        }
        }
    }
    else if(const BuiltinObjectTypeInfo* obj = hasTypeSym ? nullptr : FindBuiltinObjectType(typeRef.name); obj && !obj->templateParams.empty()){
        if(!checkTemplateArgBounds(obj->templateParams, enclosingClass, enclosingMethod, typeRef.span, typeRef.templateArgs, errors))
            ok = false;
    }
    else if(!typeRef.templateArgs.empty()){
        reportError(errors, typeRef.span, "type does not accept template arguments");
        ok = false;
    }

    if(!typeRef.templateArgs.empty()){
        const b8 allowFirstVoidArg = genericInfo && genericInfo->inlineLayoutKind == InlineLayoutKind::Expected;
        const usize nsSep = typeRef.name.rfind(ContractSemantics::s_CppScopeSeparator);
        const MStringView outerBaseName = (nsSep == MStringView::npos) ? typeRef.name : typeRef.name.substr(nsSep + ContractSemantics::s_CppScopeSeparator.size());
        const b8 allowInterfaceArgs = (genericInfo && genericInfo->isAssetHandle)
            || IsAssetHandleType(typeRef.name)
            || AllowsInterfaceTypeArg(outerBaseName);
        if(!checkTemplateArgTypes(errors, typeRef.templateArgs, enclosingClass, enclosingMethod, typeRef.span, allowFirstVoidArg, allowInterfaceArgs))
            ok = false;
        const b8 allowsDirectSimdValueArg = genericInfo && (genericInfo->inlineLayoutKind == InlineLayoutKind::Expected || genericInfo->inlineLayoutKind == InlineLayoutKind::Optional);
        for(usize argIdx = 0u; argIdx < typeRef.templateArgs.size(); ++argIdx){
            const TypeRef* argType = typeRef.templateArgs[argIdx].type;
            if(!argType)
                continue;
            const TypeRef* unwrappedArg = m_symbols.unwrapTypeAlias(argType);
            b8 invalidSimdHold = false;
            if(allowsDirectSimdValueArg && argIdx == 0u){
                if(unwrappedArg){
                    for(const TypeArg& nestedArg : unwrappedArg->templateArgs){
                        if(nestedArg.type && TypeLayoutAnalyzer(m_symbols).containsSimdRegisterType(*nestedArg.type)){
                            invalidSimdHold = true;
                            break;
                        }
                    }
                }
            }
            else if(TypeLayoutAnalyzer(m_symbols).containsSimdRegisterType(*argType)){
                invalidSimdHold = true;
            }
            if(invalidSimdHold){
                reportError(errors, argType->span.line > 0u ? argType->span : typeRef.span, "containers and generic types cannot hold SIMD calculation types ('VectorHalf', 'VectorSingle', 'VectorDouble', 'MatrixSingle', 'MatrixDouble'); use memory-layout types instead");
                ok = false;
            }
        }
    }
    if(!typeRef.isAuto && !typeRef.isFuncType && !typeRef.name.empty()){
        if((!hasTypeSym && m_symbols.findGlobalConstant(typeRef.name) != nullptr) || HasConstValueTemplateParam(enclosingClass, enclosingMethod, typeRef.name)){
            reportError(errors, typeRef.span, "compile-time constant cannot be used as a type");
            ok = false;
        }
    }
    return ok;
}

b8 TypeChecker::checkReturnTypeRef(TypeRef& returnType, MVector<ParseError>& errors, const ClassDecl* enclosingClass, const MethodDecl* enclosingMethod, const SourceSpan errorSpan){
    b8 ok = checkTypeRef(returnType, errors, enclosingClass, enclosingMethod, true);
    const MStringView retBaseName = m_symbols.resolveBaseTypeName(returnType.name);
    if(m_symbols.resolveRefMode(&returnType) == ParamPassingMode::None && (m_symbols.findInterface(retBaseName) || m_symbols.isAbstractBuiltinType(retBaseName))){
        reportError(errors, errorSpan, "cannot return an 'interface' type by value");
        ok = false;
    }
    return ok;
}

void TypeChecker::markStringToPathAdaptation(const ClassDecl* ownerClass, const MethodDecl* method, const Span<const ScopedVarInfo> scope, Expr& expr)const noexcept{
    const MStringView exprType = inferExprTypeName(ownerClass, method, expr, scope);
    if(expr.kind == ExprKind::StringLiteral || IsStringLikeType(exprType))
        expr.adaptToTChar = true;
}

b8 TypeChecker::verifyConcreteClassImplementsInterface(
    const ClassDecl* ownerClass,
    const MethodDecl& method,
    const Expr& rhsExpr,
    const TypeRef* expectedInterfaceType,
    const Span<const ScopedVarInfo> scope,
    const SourceSpan errorSpan,
    const MStringView errorMessage,
    MVector<ParseError>& errors
){
    const TypeRef* resolvedExpected = m_symbols.unwrapTypeAlias(expectedInterfaceType);
    if(!resolvedExpected)
        return true;

    const TypeRef* rhsTypeRef = nullptr;
    const MStringView rhsType = inferExprBaseType(ownerClass, &method, rhsExpr, scope, &rhsTypeRef);
    if(rhsType.empty())
        return true;

    if(const ClassDecl* rhsCls = m_symbols.findClass(rhsType)){
        if(!classImplementsInterface(*rhsCls, rhsTypeRef, *resolvedExpected)){
            reportError(errors, errorSpan, errorMessage);
            return false;
        }
        return true;
    }

    if(m_symbols.findInterface(rhsType)){
        TypeRef fallbackRhsRef(m_arena);
        fallbackRhsRef.name = rhsType;
        const TypeRef& activeRhsRef = rhsTypeRef ? *rhsTypeRef : fallbackRhsRef;
        if(!interfaceInheritsFrom(activeRhsRef, *resolvedExpected)){
            reportError(errors, errorSpan, errorMessage);
            return false;
        }
        return true;
    }

    if(const TemplateParamDecl* tp = FindTemplateParam(ownerClass, &method, rhsType)){
        for(const TypeRef* bound : tp->interfaceBounds){
            if(bound && interfaceInheritsFrom(*bound, *resolvedExpected))
                return true;
        }
        reportError(errors, errorSpan, errorMessage);
        return false;
    }

    reportError(errors, errorSpan, errorMessage);
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

