// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_expr_emitter.h"
#include "slang_semantics.h"
#include "../../ast/operator_semantics.h"
#include "../../sema/const_eval.h"
#include "../../sema/gpu_partition_analyzer.h"
#include "../../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_expr_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SlangValueShape{
    MStringView scalarType{};
    u32 lanes = 0u;
    b8 isVector = false;
    b8 isMatrix = false;
    b8 isDouble = false;
    b8 isHalf = false;
    b8 isInt = false;
    b8 isMixed = false;
    b8 isSimdReg = false;
    u32 matRows = 0u;
    u32 matCols = 0u;
};

[[nodiscard]] b8 IsPackedHalfVector(const MStringView typeName)noexcept{
    const BuiltinUnalignedVectorInfo* info = FindBuiltinUnalignedVectorType(typeName);
    return info && info->isHalfFloat && info->laneScalarType == "u16";
}

[[nodiscard]] b8 IsVectorExpr(const Expr& expr, const SymbolTable& symbols)noexcept{
    u32 lanes = 0u;
    if(!expr.resolvedSimdType.empty() && SymbolTable::IsSimdVectorType(expr.resolvedSimdType, lanes))
        return true;
    if(!expr.resolvedUnalignedType.empty() && SymbolTable::IsUnalignedVectorType(expr.resolvedUnalignedType))
        return true;
    if(expr.cachedTypeRef){
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.cachedTypeRef);
        const MStringView baseName = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.cachedTypeRef->name);
        return SymbolTable::IsSimdVectorType(baseName, lanes) || SymbolTable::IsUnalignedVectorType(baseName);
    }
    return false;
}

[[nodiscard]] SlangValueShape InferSlangBaseTypeShape(const MStringView baseName)noexcept{
    SlangValueShape shape{};
    if(baseName.empty())
        return shape;
    if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseName)){
        shape.isVector = true;
        shape.scalarType = simdInfo->xyzScalarType;
        shape.lanes = simdInfo->lanes;
        shape.isDouble = simdInfo->isDoubleReg;
        shape.isHalf = (simdInfo->xyzScalarType == BuiltinTypeSemantics::Float16ScalarTypeName());
        shape.isInt = simdInfo->isIntReg;
        shape.isMixed = simdInfo->isMixed;
        shape.isSimdReg = SymbolTable::IsSimdRegisterVectorType(baseName);
        return shape;
    }
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(baseName)){
        shape.isVector = true;
        shape.scalarType = unalignedInfo->laneScalarType;
        shape.lanes = unalignedInfo->lanes;
        shape.isDouble = (unalignedInfo->laneScalarType == BuiltinTypeSemantics::Float64ScalarTypeName()
            || unalignedInfo->laneScalarType == BuiltinTypeSemantics::Int64ScalarTypeName()
            || unalignedInfo->laneScalarType == BuiltinTypeSemantics::UInt64ScalarTypeName());
        shape.isHalf = unalignedInfo->isHalfFloat;
        shape.isInt = BuiltinTypeSemantics::IsIntegerScalarType(unalignedInfo->laneScalarType);
        return shape;
    }
    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseName)){
        shape.isMatrix = true;
        shape.isDouble = matInfo->isDoubleReg;
        shape.isSimdReg = SymbolTable::IsSimdRegisterMatrixType(baseName);
        if(matInfo->elemCount == 9u){
            shape.matRows = 3u;
            shape.matCols = 3u;
        }
        else if(matInfo->elemCount == 12u){
            shape.matRows = 3u;
            shape.matCols = 4u;
        }
        else{
            shape.matRows = 4u;
            shape.matCols = 4u;
        }
        return shape;
    }
    if(baseName == BuiltinTypeSemantics::Float64ScalarTypeName() || baseName == BuiltinTypeSemantics::Int64ScalarTypeName() || baseName == BuiltinTypeSemantics::UInt64ScalarTypeName())
        shape.isDouble = true;
    else if(baseName == BuiltinTypeSemantics::Float16ScalarTypeName())
        shape.isHalf = true;
    return shape;
}

[[nodiscard]] MStringView ResolveExprBaseType(const Expr& expr, const SymbolTable& symbols, const SlangTypeEmitter* const typeEmitter)noexcept{
    const TypeRef* ref = expr.cachedTypeRef;
    if(!ref)
        return expr.resolvedScalarType;
    if(typeEmitter && !typeEmitter->activeTemplateParams().empty()){
        if(const TypeRef* subRef = symbols.substituteTypeParams(*ref, typeEmitter->activeTemplateParams(), typeEmitter->activeTemplateArgs()))
            ref = subRef;
    }
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(ref);
    return symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : ref->name);
}

[[nodiscard]] const TypeRef* ResolveFallbackTypeRef(
    const Expr& target,
    const MethodDecl* const activeMethod,
    const ClassDecl* const ownerClass,
    const SymbolTable& symbols,
    const SlangTypeEmitter& typeEmitter,
    const u32 depth = 0u
)noexcept{
    if(depth >= 8u)
        return nullptr;
    if(target.cachedTypeRef)
        return target.cachedTypeRef;
    if(target.kind == ExprKind::Identifier && !target.isBuiltinConstant){
        if(target.resolvedLocalDecl)
            return (target.resolvedLocalDecl->varType && !target.resolvedLocalDecl->varType->isAuto)
                ? target.resolvedLocalDecl->varType
                : target.resolvedLocalDecl->inferredAutoType;
        if(activeMethod){
            for(const ParamDecl& p : activeMethod->params){
                if(p.name == target.text)
                    return p.type;
            }
        }
        return nullptr;
    }
    if(target.kind == ExprKind::ThisMember && ownerClass && !target.text.empty()){
        if(const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, target.text))
            return field->type;
        return nullptr;
    }
    if(target.kind == ExprKind::MemberAccess && target.lhs && !target.text.empty()){
        const ClassDecl* baseCls = nullptr;
        if(target.lhs->kind == ExprKind::ThisMember && target.lhs->text.empty()){
            baseCls = ownerClass;
        }
        else if(const TypeRef* rawBase = ResolveFallbackTypeRef(*target.lhs, activeMethod, ownerClass, symbols, typeEmitter, depth + 1u)){
            if(!typeEmitter.activeTemplateParams().empty()){
                if(const TypeRef* sub = symbols.substituteTypeParams(*rawBase, typeEmitter.activeTemplateParams(), typeEmitter.activeTemplateArgs()))
                    rawBase = sub;
            }
            const TypeRef* unw = symbols.unwrapTypeAlias(rawBase);
            const TypeRef* eff = unw ? unw : rawBase;
            if(const TypeArg* targ = typeEmitter.findActiveTemplateArg(eff->name); targ && targ->type){
                const TypeRef* tUnw = symbols.unwrapTypeAlias(targ->type);
                eff = tUnw ? tUnw : targ->type;
            }
            baseCls = symbols.findClass(symbols.resolveBaseTypeName(eff->name));
        }
        if(baseCls){
            if(const FieldDecl* field = SymbolTable::FindClassField(*baseCls, target.text))
                return field->type;
        }
        return nullptr;
    }
    if(target.kind == ExprKind::Call && target.resolvedCallee)
        return target.resolvedCallee->returnType;
    return nullptr;
}

[[nodiscard]] SlangValueShape InferSlangExprShape(
    const Expr& expr,
    const SymbolTable& symbols,
    const SlangTypeEmitter* const typeEmitter = nullptr
)noexcept{
    MStringView exprType = !expr.resolvedSimdType.empty() ? expr.resolvedSimdType : expr.resolvedUnalignedType;
    if(exprType.empty() && expr.cachedTypeRef)
        exprType = ResolveExprBaseType(expr, symbols, typeEmitter);
    if(exprType.empty() && expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isBuiltinCall && !expr.isUserCallableCall){
        MStringView calleeName = expr.lhs->text;
        if(typeEmitter){
            if(const TypeArg* targ = typeEmitter->findActiveTemplateArg(calleeName); targ && targ->type){
                const TypeRef* unw = symbols.unwrapTypeAlias(targ->type);
                calleeName = unw ? unw->name : targ->type->name;
            }
        }
        exprType = symbols.resolveBaseTypeName(calleeName);
    }
    SlangValueShape shape = InferSlangBaseTypeShape(exprType);
    if(expr.kind == ExprKind::MemberAccess && expr.isSwizzle && expr.lhs){
        const SlangValueShape lhsShape = InferSlangExprShape(*expr.lhs, symbols, typeEmitter);
        if(expr.text.size() >= 1u && expr.text.size() <= 4u){
            shape.isVector = true;
            shape.lanes = static_cast<u32>(expr.text.size());
            shape.scalarType = lhsShape.scalarType;
            shape.isDouble = lhsShape.isDouble;
            shape.isHalf = lhsShape.isHalf;
            shape.isInt = lhsShape.isInt;
            shape.isSimdReg = lhsShape.isSimdReg;
        }
    }
    return shape;
}

[[nodiscard]] b8 IsPureArrayReceiverExpr(const Expr* e)noexcept{
    while(e){
        if(e->kind == ExprKind::Identifier || e->kind == ExprKind::ThisMember)
            return true;
        if(e->kind == ExprKind::MemberAccess){
            e = e->lhs;
            continue;
        }
        return false;
    }
    return false;
}

[[nodiscard]] MStringView HalfUpdateName(const Expr& expr, const SymbolTable& symbols)noexcept{
    for(const auto& update : SlangHelperNeeds::s_HalfUpdates){
        if(expr.op != update.token)
            continue;
        if(expr.lhs && expr.rhs && (expr.lhs->resolvedSimdType == "VectorHalf" || ResolveExprBaseType(*expr.lhs, symbols, nullptr) == BuiltinTypeSemantics::Float16ScalarTypeName()))
            return update.name;
        break;
    }
    return {};
}

void AppendSlangZeroPadArgs(MString& out, const u32 count, const b8 isDouble, const b8 isInt, const b8 isHalf = false){
    const MStringView lit = isInt ? MStringView("0") : (isHalf ? MStringView("0.0h") : (isDouble ? MStringView("0.0") : MStringView("0.0f")));
    for(u32 i = 0u; i < count; ++i){
        out.append(", ");
        out.append(lit.data(), lit.size());
    }
}

void AppendSlangVecTypePrefix(MString& out, const u32 lanes, const b8 isDouble, const b8 isInt, const b8 isHalf = false){
    if(isInt)
        out.append(isDouble ? "int64_t" : "int");
    else if(isHalf)
        out.append("half");
    else
        out.append(isDouble ? "double" : "float");
    out.push_back(static_cast<char>('0' + lanes));
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SlangExprEmitter::emitCallableTypeName(MString& out, const Expr& initExpr)const{
    if(!m_callableRegistry)
        return;
    if(initExpr.kind == ExprKind::Lambda){
        const SlangLambdaFunctorEntry* entry = m_callableRegistry->findLambda(&initExpr, m_activeCallableInstIndex);
        if(!entry)
            return;
        if(!entry->declNamespace.empty() && MStringView(entry->declNamespace.data(), entry->declNamespace.size()) != m_typeEmitter.activeEmitNamespace()){
            out.append(entry->declNamespace.data(), entry->declNamespace.size());
            out.append("::");
        }
        out.append(entry->name.data(), entry->name.size());
        if(entry->instIndex == -1 && !entry->ownerTemplateParams.empty()){
            out.push_back('<');
            for(usize i = 0u; i < entry->ownerTemplateParams.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                const MStringView pname = entry->ownerTemplateParams[i].name;
                out.append(pname.data(), pname.size());
            }
            out.push_back('>');
        }
        return;
    }
    if(initExpr.kind == ExprKind::Identifier && initExpr.resolvedCallee){
        const SlangFreeFnWrapperEntry* entry = m_callableRegistry->findFreeFnWrapper(initExpr.resolvedCallee);
        if(!entry)
            return;
        if(!entry->declNamespace.empty() && MStringView(entry->declNamespace.data(), entry->declNamespace.size()) != m_typeEmitter.activeEmitNamespace()){
            out.append(entry->declNamespace.data(), entry->declNamespace.size());
            out.append("::");
        }
        out.append(entry->name.data(), entry->name.size());
    }
}

void SlangExprEmitter::emitExpr(MString& out, const Expr& expr, const b8 omitOuterBinaryParens)const{
    emitExprImpl(out, expr, { .omitOuterBinaryParens = omitOuterBinaryParens });
}

void SlangExprEmitter::emitStmtExpr(MString& out, const Expr& expr)const{
    emitExprImpl(out, expr, { .isStatementRoot = true });
}

void SlangExprEmitter::emitValueForType(MString& out, const Expr& expr, const TypeRef* destination)const{
    if(destination){
        if(const TypeArg* arg = m_typeEmitter.findActiveTemplateArg(destination->name); arg && arg->type)
            destination = arg->type;
    }
    const MStringView target = destination ? m_typeEmitter.symbols().resolveBaseTypeName(destination->name) : MStringView{};
    emitExprImpl(out, expr, {
        .narrowToHalf = __hidden_adhd_slang_expr_emitter::InferSlangBaseTypeShape(target).isHalf,
        .targetScalar = target
    });
}

b8 SlangExprEmitter::emitGpuTypedView(MString& out, const Span<const Expr* const> arguments)const{
    if(arguments.empty() || !arguments[0] || !arguments[0]->cachedTypeRef)
        return false;
    const SymbolTable& symbols = m_typeEmitter.symbols();
    const MStringView base = symbols.resolveBaseTypeName(arguments[0]->cachedTypeRef->name);
    if(!BuiltinTypeSemantics::IsGpuHandleType(base))
        return false;
    emitExpr(out, *arguments[0]);
    if(arguments.size() > 1u){
        out.append(".__view(");
        for(usize i = 1u; i < arguments.size(); ++i){
            if(i > 1u)
                out.append(", ");
            emitExpr(out, *arguments[i]);
        }
        out.push_back(')');
    }
    return true;
}

void SlangExprEmitter::emitArguments(MString& out, const Span<const Expr* const> arguments, const MethodDecl* const targetMethod, const TypeRef* const constructorType)const{
    b8 needArgComma = false;
    SlangKernelSemantics::AppendArgs(SlangKernelSemantics::CallableMask(targetMethod), out, needArgComma);
    if(constructorType && targetMethod && targetMethod->isConstructor)
        m_typeEmitter.appendGenericFieldDefaults(out, needArgComma, *constructorType);
    for(usize i = 0u; i < arguments.size(); ++i){
        if(needArgComma)
            out.append(", ");
        needArgComma = true;
        if(arguments[i]){
            const ParamDecl* param = targetMethod && i < targetMethod->params.size() ? &targetMethod->params[i] : nullptr;
            const b8 isLValueArg = (param && (param->mode == ParamPassingMode::Mut || param->mode == ParamPassingMode::Out))
                || arguments[i]->isMutArg;
            if(isLValueArg)
                emitExprImpl(out, *arguments[i], { .isLValue = true });
            else
                emitValueForType(out, *arguments[i], param && param->mode == ParamPassingMode::Const ? param->type : nullptr);
        }
    }
}

void SlangExprEmitter::emitBuiltinConstructExpr(MString& out, const MStringView baseType, const Span<const Expr* const> arguments)const{
    const SymbolTable& symbols = m_typeEmitter.symbols();
    const MStringView slangBuiltinType = SlangSemantics::MapBuiltinValueType(baseType);
    if(slangBuiltinType.empty())
        return;
    m_helpers.useBuiltinType(slangBuiltinType);

    const __hidden_adhd_slang_expr_emitter::SlangValueShape dstShape = __hidden_adhd_slang_expr_emitter::InferSlangBaseTypeShape(baseType);
    const ExpressionOptions componentOptions{ .padRegSwizzle = false, .narrowToHalf = dstShape.isHalf };
    const ExpressionOptions scalarOptions{ .narrowToHalf = dstShape.isHalf, .targetScalar = dstShape.isVector ? dstShape.scalarType : baseType };
    if(dstShape.isMatrix && arguments.size() == 1u && arguments[0]){
        const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols, &m_typeEmitter);
        if(!s0.isVector && !s0.isMatrix){
            m_helpers.needMatSplat = true;
            out.append(dstShape.isDouble ? "__adhd_mat_splat_d" : "__adhd_mat_splat_f");
            out.append(dstShape.matRows == 3u ? (dstShape.matCols == 3u ? "3x3(" : "3x4(") : "4x4(");
            emitExpr(out, *arguments[0]);
            out.push_back(')');
            return;
        }
        if(s0.isMatrix && dstShape.matRows == 4u && s0.matRows == 3u && (s0.matCols == 3u || s0.matCols == 4u)){
            m_helpers.needMatPromote4x4 = true;
            out.append(dstShape.isDouble ? "__adhd_mat_promote_d" : "__adhd_mat_promote_f");
            out.append(s0.matCols == 3u ? "3x3(" : "3x4(");
            emitExpr(out, *arguments[0]);
            out.push_back(')');
            return;
        }
    }

    if(!dstShape.isMixed && dstShape.isVector && dstShape.lanes == 4u && !arguments.empty() && arguments[0]){
        const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols, &m_typeEmitter);
        if(s0.isVector && s0.isMixed && arguments.size() <= 2u){
            const b8 sameVecType = (dstShape.isDouble == s0.isDouble && !dstShape.isInt && !dstShape.isHalf);
            if(!sameVecType){
                out.append(slangBuiltinType.data(), slangBuiltinType.size());
                out.push_back('(');
            }
            const b8 roundHalf = dstShape.isHalf && !m_constantInitializer;
            const b8 narrowDouble = s0.isDouble && !dstShape.isDouble && !dstShape.isInt;
            if(roundHalf){
                m_helpers.needHalfRounding = true;
                out.append("__adhd_round_half(");
            }
            if(narrowDouble)
                out.append("float4(");
            out.push_back('(');
            emitExprImpl(out, *arguments[0], { .padRegSwizzle = false });
            out.append(").__toVec4(");
            if(sameVecType && arguments.size() == 2u && arguments[1])
                emitExpr(out, *arguments[1]);
            out.push_back(')');
            if(narrowDouble)
                out.push_back(')');
            if(roundHalf)
                out.push_back(')');
            if(!sameVecType){
                if(arguments.size() == 2u && arguments[1]){
                    out.append(".xyz, ");
                    emitExprImpl(out, *arguments[1], scalarOptions);
                }
                out.push_back(')');
            }
            return;
        }
    }

    out.append(slangBuiltinType.data(), slangBuiltinType.size());
    out.push_back('(');

    if(dstShape.isMatrix){
        if(arguments.empty()){
            out.push_back('0');
        }
        else if(arguments.size() == 1u && arguments[0]){
            emitExpr(out, *arguments[0]);
        }
        else if(dstShape.matRows == 4u && arguments.size() == 3u && arguments[0] && __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols, &m_typeEmitter).isVector){
            for(usize i = 0u; i < 3u; ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    emitExpr(out, *arguments[i]);
            }
            out.append(", ");
            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, dstShape.isDouble, false);
            out.append(dstShape.isDouble ? "(0.0, 0.0, 0.0, 1.0)" : "(0.0f, 0.0f, 0.0f, 1.0f)");
        }
        else{
            for(usize i = 0u; i < arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    emitExpr(out, *arguments[i]);
            }
        }
        out.push_back(')');
        return;
    }

    if(const BuiltinSimdVectorInfo* mixed = FindBuiltinSimdVectorType(baseType); mixed && mixed->isMixed){
        for(usize i = 0u; i < arguments.size(); ++i){
            if(i > 0u)
                out.append(", ");
            if(!arguments[i])
                continue;
            if(arguments.size() == 1u){
                emitExpr(out, *arguments[i]);
                continue;
            }
            if(i == 0u && arguments.size() == 2u){
                emitBuiltinConstructExpr(out, FindFloatSimdRegisterTypeName(mixed->isDoubleReg), Span<const Expr* const>(arguments.data(), 1u));
                continue;
            }
            const b8 w = i + 1u == arguments.size();
            out.append(SlangSemantics::MapScalarType(w ? mixed->wScalarType : mixed->xyzScalarType));
            out.push_back('(');
            emitExpr(out, *arguments[i]);
            out.push_back(')');
        }
        out.push_back(')');
        return;
    }

    if(dstShape.isVector){
        const b8 packedHalf = dstShape.isHalf && __hidden_adhd_slang_expr_emitter::IsPackedHalfVector(baseType);
        const auto emitComponent = [&](const Expr& value, ExpressionOptions options){
            const b8 rawHalf = packedHalf && BuiltinTypeSemantics::IsIntegerScalarType(value.resolvedScalarType);
            if(rawHalf){
                options.narrowToHalf = false;
                out.append("::asfloat16(uint16_t(");
            }
            const auto shape = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(value, symbols, &m_typeEmitter);
            const MStringView scalar = shape.isVector ? shape.scalarType : __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(value, symbols, &m_typeEmitter);
            const b8 convertComponent = !dstShape.isHalf && !dstShape.scalarType.empty() && scalar != dstShape.scalarType
                && (arguments.size() > 1u || (shape.isVector && shape.lanes < dstShape.lanes));
            if(convertComponent){
                const MStringView target = SlangSemantics::MapScalarType(dstShape.scalarType);
                if(shape.isVector && shape.lanes > 1u){
                    out.append("vector<").append(target).append(", ");
                    AppendUnsignedDecimal(out, shape.lanes);
                    out.push_back('>');
                }
                else
                    out.append(target);
                out.push_back('(');
            }
            if(!rawHalf && !shape.isVector)
                options.targetScalar = dstShape.scalarType;
            emitExprImpl(out, value, options);
            if(convertComponent)
                out.push_back(')');
            if(rawHalf)
                out.append("))");
        };
        if(arguments.empty()){
            out.push_back('0');
        }
        else if(arguments.size() == 1u && arguments[0]){
            const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols, &m_typeEmitter);
            if(!s0.isVector && !s0.isMatrix){
                emitComponent(*arguments[0], scalarOptions);
            }
            else if(s0.lanes < dstShape.lanes){
                emitComponent(*arguments[0], componentOptions);
                __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, dstShape.lanes - s0.lanes, dstShape.isDouble, dstShape.isInt, dstShape.isHalf);
            }
            else if(s0.lanes > dstShape.lanes){
                out.push_back('(');
                emitComponent(*arguments[0], componentOptions);
                out.append(dstShape.lanes == 2u ? ").xy" : ").xyz");
            }
            else{
                emitComponent(*arguments[0], componentOptions);
            }
        }
        else if(arguments.size() == 2u && arguments[0] && arguments[1]){
            const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[0], symbols, &m_typeEmitter);
            const __hidden_adhd_slang_expr_emitter::SlangValueShape s1 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*arguments[1], symbols, &m_typeEmitter);
            if(dstShape.lanes == 4u && s0.isVector && s0.lanes == 4u && !s1.isVector){
                out.push_back('(');
                emitComponent(*arguments[0], componentOptions);
                out.append(").xyz, ");
                emitComponent(*arguments[1], scalarOptions);
            }
            else{
                emitComponent(*arguments[0], componentOptions);
                out.append(", ");
                emitComponent(*arguments[1], componentOptions);
            }
        }
        else{
            for(usize i = 0u; i < arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(arguments[i])
                    emitComponent(*arguments[i], componentOptions);
            }
        }
        out.push_back(')');
        return;
    }

    if(arguments.empty() && BuiltinTypeSemantics::IsScalarType(baseType))
        out.push_back('0');
    for(usize i = 0u; i < arguments.size(); ++i){
        if(i > 0u)
            out.append(", ");
        if(arguments[i])
            emitExprImpl(out, *arguments[i], scalarOptions);
    }
    out.push_back(')');
}

void SlangExprEmitter::emitExprImpl(MString& out, const Expr& expr, const ExpressionOptions options)const{
    const SymbolTable& symbols = m_typeEmitter.symbols();
    const b8 arithmetic = expr.kind == ExprKind::Binary
        && (expr.op == TokenType::Plus || expr.op == TokenType::Minus || expr.op == TokenType::Star || expr.op == TokenType::Slash);
    const SlangBuiltinCallKind::Enum mathKind = expr.kind == ExprKind::Call && expr.isBuiltinCall && expr.lhs
        ? FindBuiltinNumericInfo(expr.lhs->text).kind : SlangBuiltinCallKind::Unsupported;
    const b8 mathCall = mathKind != SlangBuiltinCallKind::Unsupported;
    const MStringView resultType = (arithmetic || mathCall || options.narrowToHalf || !options.targetScalar.empty())
        ? __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(expr, symbols, &m_typeEmitter) : MStringView{};
    const b8 halfVector = expr.resolvedSimdType == "VectorHalf" || resultType == "VectorHalf";
    const b8 halfOperation = (arithmetic || mathCall) && (halfVector || resultType == BuiltinTypeSemantics::Float16ScalarTypeName());
    const b8 widenHalfInputs = m_strictHalfRounding && halfOperation && (
        mathKind == SlangBuiltinCallKind::LaneScalar || mathKind == SlangBuiltinCallKind::LaneVectorPass || mathKind == SlangBuiltinCallKind::Cross
        || (mathKind == SlangBuiltinCallKind::DirectRename && halfVector && (expr.lhs->text == "Lerp" || expr.lhs->text == "SmoothStep"))
    );
    const auto sourceShape = options.narrowToHalf ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(expr, symbols, &m_typeEmitter)
        : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
    const b8 vectorToHalf = options.narrowToHalf && sourceShape.isVector && !sourceShape.isHalf;
    const b8 viaSingle = (vectorToHalf && (sourceShape.isDouble || sourceShape.isInt))
        || (options.narrowToHalf && (expr.kind == ExprKind::DoubleLiteral || expr.kind == ExprKind::IntegerLiteral
            || resultType == BuiltinTypeSemantics::Float64ScalarTypeName() || BuiltinTypeSemantics::IsIntegerScalarType(resultType)));
    const b8 halfConversion = viaSingle || vectorToHalf || (options.narrowToHalf
        && (expr.kind == ExprKind::FloatLiteral || resultType == BuiltinTypeSemantics::Float32ScalarTypeName()));
    const b8 promoteToDouble = options.targetScalar == BuiltinTypeSemantics::Float64ScalarTypeName()
        && (resultType == BuiltinTypeSemantics::Float32ScalarTypeName() || resultType == BuiltinTypeSemantics::Float16ScalarTypeName());
    if(promoteToDouble)
        out.append("double(");
    const b8 roundHalf = !m_constantInitializer && (halfOperation || halfConversion);
    if(roundHalf){
        m_helpers.needHalfRounding = true;
        out.append("__adhd_round_half(");
    }
    else if(widenHalfInputs)
        out.append(halfVector ? "half4(" : "half(");
    if(viaSingle){
        if(sourceShape.isVector && sourceShape.lanes > 1u){
            const u32 lanes = options.padRegSwizzle && sourceShape.isSimdReg ? 4u : sourceShape.lanes;
            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, lanes, false, false);
        }
        else
            out.append("float");
        out.push_back('(');
    }

    const b8 extendByte = (resultType == "u8" || resultType == "i8") && resultType != options.targetScalar
        && (options.narrowToHalf || BuiltinTypeSemantics::IsNumericScalarType(options.targetScalar));
    if(extendByte)
        out.append(resultType == "u8" ? "(uint(" : "((int(");
    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
        m_typeEmitter.emitNumericLiteral(out, expr);
        break;
    case ExprKind::BoolLiteral:
        out.append(expr.text.data(), expr.text.size());
        break;
    case ExprKind::Identifier:{
        if(!expr.isBuiltinConstant && expr.resolvedCallee && m_callableRegistry){
            if(m_callableRegistry->findFreeFnWrapper(expr.resolvedCallee)){
                emitCallableTypeName(out, expr);
                out.push_back('(');
                b8 needComma = false;
                SlangKernelSemantics::AppendArgs(SlangKernelSemantics::CallableMask(expr.resolvedCallee), out, needComma);
                out.push_back(')');
                break;
            }
        }
        if(!expr.isBuiltinConstant){
            if(const TypeArg* targ = m_typeEmitter.findActiveTemplateArg(expr.text)){
                const Span<const TemplateParamDecl> prevParams = m_typeEmitter.activeTemplateParams();
                const Span<const TypeArg> prevArgs = m_typeEmitter.activeTemplateArgs();
                m_typeEmitter.clearActiveTemplateContext();
                if(targ->constantExpr)
                    m_typeEmitter.emitConstantExpr(out, *targ->constantExpr, {}, false, 14u, false);
                else if(targ->type)
                    m_typeEmitter.emitType(out, *targ->type);
                m_typeEmitter.setActiveTemplateContext(prevParams, prevArgs);
                break;
            }
        }
        MStringView emittedIdent = expr.text;
        b8 remappedForRange = false;
        if(!expr.isBuiltinConstant && expr.resolvedLocalDecl){
            if(m_forRangeRemap){
                if(const auto frIt = m_forRangeRemap->find(expr.resolvedLocalDecl); frIt != m_forRangeRemap->end()){
                    emittedIdent = MStringView(frIt.value().data(), frIt.value().size());
                    remappedForRange = true;
                }
            }
            if(!remappedForRange && m_groupSharedRemap){
                if(const auto remapIt = m_groupSharedRemap->find(expr.resolvedLocalDecl); remapIt != m_groupSharedRemap->end())
                    emittedIdent = MStringView(remapIt.value().data(), remapIt.value().size());
            }
        }
        if(const Stmt* globalConst = symbols.findGlobalConstant(expr.text); globalConst && globalConst->isSlangExtern && !globalConst->slangExportName.empty())
            emittedIdent = globalConst->slangExportName;
        out.append(emittedIdent.data(), emittedIdent.size());
        break;
    }
    case ExprKind::ThisMember:
        if(m_inLambdaThisRemap){
            out.append("__adhd_this");
            if(!expr.text.empty()){
                out.push_back('.');
                out.append(expr.text.data(), expr.text.size());
            }
            break;
        }
        if(expr.text.empty()){
            out.append("this");
        }
        else{
            out.append("this.");
            out.append(expr.text.data(), expr.text.size());
        }
        break;
    case ExprKind::MemberAccess:{
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && expr.lhs->callTemplateArgs.empty() && !expr.isPointerMemberAccess && !symbols.findGlobalConstant(expr.lhs->text)){
            MStringView targetTypeName = expr.lhs->text;
            if(const TypeArg* targ = m_typeEmitter.findActiveTemplateArg(targetTypeName); targ && targ->type){
                const TypeRef* unw = symbols.unwrapTypeAlias(targ->type);
                targetTypeName = unw ? unw->name : targ->type->name;
            }
            const MStringView resolvedBaseType = symbols.resolveBaseTypeName(targetTypeName);
            if(BuiltinTypeSemantics::IsNumericScalarType(resolvedBaseType) && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text)){
                const MStringView limitLit = SlangSemantics::MapScalarLimitLiteral(resolvedBaseType, expr.text);
                out.append(limitLit.data(), limitLit.size());
                break;
            }
        }
        const b8 wrapShortRegSwizzle = options.padRegSwizzle
            && expr.isSwizzle
            && expr.lhs != nullptr
            && SymbolTable::IsSimdRegisterVectorType(expr.resolvedSimdType)
            && expr.text.size() >= 2u
            && expr.text.size() <= 3u;
        const __hidden_adhd_slang_expr_emitter::SlangValueShape swizShape = wrapShortRegSwizzle
            ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(expr, symbols, &m_typeEmitter)
            : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
        if(wrapShortRegSwizzle){
            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, swizShape.isDouble, swizShape.isInt, swizShape.isHalf);
            out.push_back('(');
        }
        b8 emittedLazyBufferIndex = false;
        if(!options.isLValue
            && !expr.isPointerMemberAccess
            && expr.lhs
            && expr.lhs->kind == ExprKind::Index
            && expr.lhs->lhs
            && expr.lhs->rhs
            && !expr.lhs->isSwizzle
            && resolveGpuHandleKind(*expr.lhs->lhs) == GpuHandleKind::Buffer)
        {
            b8 isLazyMember = expr.isSwizzle;
            if(!isLazyMember){
                const TypeRef* rawElemType = expr.lhs->cachedTypeRef;
                if(rawElemType && !m_typeEmitter.activeTemplateParams().empty()){
                    if(const TypeRef* sub = symbols.substituteTypeParams(*rawElemType, m_typeEmitter.activeTemplateParams(), m_typeEmitter.activeTemplateArgs()))
                        rawElemType = sub;
                }
                const TypeRef* unwElem = rawElemType ? symbols.unwrapTypeAlias(rawElemType) : nullptr;
                const TypeRef* effElem = unwElem ? unwElem : rawElemType;
                if(effElem){
                    if(const TypeArg* targ = m_typeEmitter.findActiveTemplateArg(effElem->name); targ && targ->type){
                        const TypeRef* tUnw = symbols.unwrapTypeAlias(targ->type);
                        effElem = tUnw ? tUnw : targ->type;
                    }
                    if(const ClassDecl* elemCls = symbols.findClass(symbols.resolveBaseTypeName(effElem->name)))
                        isLazyMember = SymbolTable::FindClassField(*elemCls, expr.text) != nullptr;
                }
            }
            if(isLazyMember){
                const b8 uniformHandle = m_uniformityInfo
                    && m_uniformityInfo->isExprUniform(*expr.lhs->lhs, m_activeMethod, m_ownerClass, symbols, m_typeEmitter);
                emitUniformHandleReceiver(out, *expr.lhs->lhs);
                out.append(uniformHandle ? ".asStructuredBufferUniform()[" : ".asStructuredBuffer()[");
                emitExpr(out, *expr.lhs->rhs);
                out.push_back(']');
                emittedLazyBufferIndex = true;
            }
        }
        if(!emittedLazyBufferIndex && expr.lhs)
            emitExprImpl(out, *expr.lhs, { .padRegSwizzle = false, .isLValue = options.isLValue });
        out.push_back('.');
        out.append(expr.text.data(), expr.text.size());
        if(wrapShortRegSwizzle){
            __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, 4u - static_cast<u32>(expr.text.size()), swizShape.isDouble, swizShape.isInt, swizShape.isHalf);
            out.push_back(')');
        }
        break;
    }
    case ExprKind::ScopeAccess:{
        if(!expr.scopeChain.empty()){
            if(const EnumDecl* e = symbols.findEnum(expr.scopeChain[0]); e && e->isSlangExtern && !e->slangExportName.empty()){
                out.append(e->slangExportName.data(), e->slangExportName.size());
                for(usize i = 1u; i < expr.scopeChain.size(); ++i){
                    out.append("::");
                    out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
                }
                break;
            }
            if(const ClassDecl* c = symbols.findClass(expr.scopeChain[0]); c && c->isSlangExtern && !c->slangExportName.empty()){
                out.append(c->slangExportName.data(), c->slangExportName.size());
                for(usize i = 1u; i < expr.scopeChain.size(); ++i){
                    out.append("::");
                    out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
                }
                break;
            }
            if(expr.scopeChain.size() >= 2u){
                if(const TypeArg* targ = m_typeEmitter.findActiveTemplateArg(expr.scopeChain[0]); targ && targ->type){
                    const Span<const TemplateParamDecl> prevParams = m_typeEmitter.activeTemplateParams();
                    const Span<const TypeArg> prevArgs = m_typeEmitter.activeTemplateArgs();
                    m_typeEmitter.clearActiveTemplateContext();
                    m_typeEmitter.emitType(out, *targ->type);
                    m_typeEmitter.setActiveTemplateContext(prevParams, prevArgs);
                    for(usize i = 1u; i < expr.scopeChain.size(); ++i){
                        out.append("::");
                        out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
                    }
                    break;
                }
            }
            const MStringView typeNs = symbols.findTypeNamespace(expr.scopeChain[0]);
            if(!typeNs.empty() && typeNs != m_typeEmitter.activeEmitNamespace() && m_typeEmitter.isInjectedNamespace(typeNs)){
                out.append(typeNs.data(), typeNs.size());
                out.append("::");
            }
        }
        for(usize i = 0u; i < expr.scopeChain.size(); ++i){
            if(i > 0u)
                out.append("::");
            out.append(expr.scopeChain[i].data(), expr.scopeChain[i].size());
            if(i == 0u && !expr.callTemplateArgs.empty())
                m_typeEmitter.emitTypeArgList(out, expr.callTemplateArgs);
        }
        break;
    }
    case ExprKind::Index:{
        if(m_uniformityInfo && expr.lhs && expr.rhs){
            const GpuHandleKind::Enum recvKind = resolveGpuHandleKind(*expr.lhs);
            if(!options.isLValue){
                const b8 supportsUniformSubscript =
                    recvKind == GpuHandleKind::Buffer
                    || recvKind == GpuHandleKind::Span
                    || recvKind == GpuHandleKind::RWTexture1D
                    || recvKind == GpuHandleKind::RWTexture2D
                    || recvKind == GpuHandleKind::RWTexture3D
                    || recvKind == GpuHandleKind::RWTexture2DArray;
                if(supportsUniformSubscript && m_uniformityInfo->isExprUniform(*expr.lhs, m_activeMethod, m_ownerClass, symbols, m_typeEmitter)){
                    emitUniformHandleReceiver(out, *expr.lhs);
                    out.append(".loadUniform(");
                    emitExpr(out, *expr.rhs);
                    out.push_back(')');
                    break;
                }
            }
            else if(m_uniformityInfo->isExprUniform(*expr.lhs, m_activeMethod, m_ownerClass, symbols, m_typeEmitter)){
                if(recvKind == GpuHandleKind::Buffer){
                    emitUniformHandleReceiver(out, *expr.lhs);
                    out.append(".asStructuredBufferUniform()[");
                    emitExpr(out, *expr.rhs);
                    out.push_back(']');
                    break;
                }
                if(
                    recvKind == GpuHandleKind::RWTexture1D
                    || recvKind == GpuHandleKind::RWTexture2D
                    || recvKind == GpuHandleKind::RWTexture3D
                    || recvKind == GpuHandleKind::RWTexture2DArray
                ){
                    emitUniformHandleReceiver(out, *expr.lhs);
                    out.append(".rawTextureUniform()[");
                    emitExpr(out, *expr.rhs);
                    out.push_back(']');
                    break;
                }
            }
        }
        if(expr.lhs)
            emitExprImpl(out, *expr.lhs, { .isLValue = options.isLValue });
        out.push_back('[');
        if(expr.rhs)
            emitExpr(out, *expr.rhs);
        out.push_back(']');
        break;
    }
    case ExprKind::Unary:{
        const b8 mutatesOperand = expr.op == TokenType::PlusPlus || expr.op == TokenType::MinusMinus;
        if(expr.isPostfix){
            if(expr.lhs)
                emitExprImpl(out, *expr.lhs, { .padRegSwizzle = options.padRegSwizzle, .isLValue = mutatesOperand });
            out.append(expr.text.data(), expr.text.size());
        }
        else if(expr.lhs){
            const auto* operand = BuiltinTypeSemantics::FindBuiltinScalarType(__hidden_adhd_slang_expr_emitter::ResolveExprBaseType(*expr.lhs, symbols, &m_typeEmitter));
            const b8 promote = operand && operand->isInteger && operand->byteSize < sizeof(i32)
                && (expr.op == TokenType::Plus || expr.op == TokenType::Minus || expr.op == TokenType::Tilde);
            const b8 complement = promote && expr.op == TokenType::Tilde;
            if(complement)
                out.append("(-1 - ");
            else
                out.append(expr.text);
            const MStringView target = promote ? BuiltinTypeSemantics::PromoteIntegralOperands(operand)->adhdName : MStringView{};
            if(promote)
                out.append(SlangSemantics::MapScalarType(target));
            const b8 wrapPrefixChild = promote || (expr.lhs->kind == ExprKind::Unary && !expr.lhs->isPostfix);
            if(wrapPrefixChild)
                out.push_back('(');
            emitExprImpl(out, *expr.lhs, { .padRegSwizzle = options.padRegSwizzle, .isLValue = mutatesOperand, .targetScalar = target });
            if(wrapPrefixChild)
                out.push_back(')');
            if(complement)
                out.push_back(')');
        }
        break;
    }
    case ExprKind::Binary:{
        const MStringView update = __hidden_adhd_slang_expr_emitter::HalfUpdateName(expr, symbols);
        if(expr.lhs && expr.rhs && expr.lhs->isSwizzle && OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op)){
            const auto shape = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.lhs, symbols, &m_typeEmitter);
            const b8 padResult = !options.omitOuterBinaryParens && options.padRegSwizzle && shape.lanes < 4u;
            if(padResult){
                __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, shape.isDouble, shape.isInt, shape.isHalf);
                out.push_back('(');
            }
            if(!update.empty()){
                m_helpers.needHalfUpdate = true;
                out.append(update);
            }
            out.push_back('(');
            emitExprImpl(out, *expr.lhs, { .padRegSwizzle = false, .isLValue = true });
            if(update.empty())
                out.append(" ").append(expr.text).push_back(' ');
            else
                out.append(", ");
            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, shape.isDouble, shape.isInt, shape.isHalf && (!m_strictHalfRounding || update.empty()));
            out.push_back('(');
            emitExprImpl(out, *expr.rhs, { .narrowToHalf = shape.isHalf && (!m_strictHalfRounding || update.empty()) });
            out.push_back(')');
            if(shape.lanes < 4u)
                out.append(shape.lanes == 2u ? ".xy" : ".xyz");
            out.push_back(')');
            if(padResult){
                __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, 4u - shape.lanes, shape.isDouble, shape.isInt, shape.isHalf);
                out.push_back(')');
            }
            break;
        }
        if(!update.empty()){
            m_helpers.needHalfUpdate = true;
            const b8 keepHalf = !m_strictHalfRounding;
            out.append(update).push_back('(');
            emitExprImpl(out, *expr.lhs, { .padRegSwizzle = false, .isLValue = true });
            out.append(expr.lhs->resolvedSimdType == "VectorHalf" ? (keepHalf ? ", half4(" : ", float4(") : (keepHalf ? ", half(" : ", float("));
            emitExprImpl(out, *expr.rhs, { .narrowToHalf = keepHalf });
            out.append("))");
            break;
        }
        b8 rhsPadRegSwizzle = options.padRegSwizzle;
        b8 rhsToHalf = false;
        if(expr.op == TokenType::Equal && expr.lhs){
            const __hidden_adhd_slang_expr_emitter::SlangValueShape lhsShape = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.lhs, symbols, &m_typeEmitter);
            rhsToHalf = lhsShape.isHalf || __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(*expr.lhs, symbols, &m_typeEmitter) == BuiltinTypeSemantics::Float16ScalarTypeName();
            if(lhsShape.isVector && lhsShape.lanes < 4u)
                rhsPadRegSwizzle = false;
        }
        if(options.isStatementRoot
            && expr.op == TokenType::Equal
            && expr.lhs
            && expr.rhs
            && expr.lhs->kind == ExprKind::Index
            && expr.lhs->lhs
            && expr.lhs->rhs
            && !expr.lhs->isSwizzle
            && !expr.isVectorBoolOp
            && m_uniformityInfo)
        {
            const GpuHandleKind::Enum recvKind = resolveGpuHandleKind(*expr.lhs->lhs);
            const b8 supportsUniformSubscript =
                recvKind == GpuHandleKind::Buffer
                || recvKind == GpuHandleKind::Span
                || recvKind == GpuHandleKind::RWTexture1D
                || recvKind == GpuHandleKind::RWTexture2D
                || recvKind == GpuHandleKind::RWTexture3D
                || recvKind == GpuHandleKind::RWTexture2DArray;
            if(supportsUniformSubscript && m_uniformityInfo->isExprUniform(*expr.lhs->lhs, m_activeMethod, m_ownerClass, symbols, m_typeEmitter)){
                const MStringView lhsScalarType = !expr.resolvedCallee
                    ? __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(*expr.lhs, symbols, &m_typeEmitter)
                    : MStringView{};
                emitUniformHandleReceiver(out, *expr.lhs->lhs);
                out.append(".storeUniform(");
                emitExpr(out, *expr.lhs->rhs);
                out.append(", ");
                emitExprImpl(out, *expr.rhs, {
                    .padRegSwizzle = rhsPadRegSwizzle,
                    .narrowToHalf = rhsToHalf,
                    .targetScalar = lhsScalarType
                });
                out.push_back(')');
                break;
            }
        }
        const u32 maskLanes = expr.isVectorBoolOp ? SimdMathOperandLanes(expr) : 4u;
        const b8 narrowMask = maskLanes < 4u;
        if(!options.omitOuterBinaryParens || narrowMask)
            out.push_back('(');
        const auto scalarType = [&](const Expr* operand){
            return operand && !expr.resolvedCallee ? __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(*operand, symbols, &m_typeEmitter) : MStringView{};
        };
        const MStringView lhsType = scalarType(expr.lhs);
        const MStringView rhsType = scalarType(expr.rhs);
        const b8 assignment = OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op);
        const b8 shift = expr.op == TokenType::LessLess || expr.op == TokenType::GreaterGreater;
        const MStringView promoted = assignment ? MStringView{} : BuiltinTypeSemantics::PromoteIntegerScalarTypes(lhsType, rhsType, shift);
        const auto emitOperand = [&](const Expr& operand, const b8 convert, const ExpressionOptions settings){
            if(convert)
                out.append(SlangSemantics::MapScalarType(promoted)).push_back('(');
            emitExprImpl(out, operand, settings);
            if(convert)
                out.push_back(')');
        };
        if(expr.lhs){
            const MStringView target = promoted.empty() ? rhsType : promoted;
            emitOperand(*expr.lhs, !promoted.empty() && lhsType != promoted, {
                .padRegSwizzle = options.padRegSwizzle || narrowMask,
                .isLValue = assignment,
                .targetScalar = assignment ? MStringView{} : target
            });
        }
        out.push_back(' ');
        out.append(expr.text.data(), expr.text.size());
        out.push_back(' ');
        if(expr.rhs){
            emitOperand(*expr.rhs, !promoted.empty() && !shift && rhsType != promoted, {
                .padRegSwizzle = rhsPadRegSwizzle || narrowMask, .narrowToHalf = rhsToHalf, .targetScalar = promoted.empty() || shift ? lhsType : promoted
            });
        }
        if(!options.omitOuterBinaryParens || narrowMask)
            out.push_back(')');
        if(narrowMask)
            out.append(maskLanes == 2u ? ".xy" : ".xyz");
        break;
    }
    case ExprKind::Cast:
        if(expr.targetType)
            m_typeEmitter.emitType(out, *expr.targetType);
        out.push_back('(');
        if(expr.lhs)
            emitValueForType(out, *expr.lhs, expr.targetType);
        out.push_back(')');
        break;
    case ExprKind::BitCast:
        out.append("bit_cast<");
        if(expr.targetType)
            m_typeEmitter.emitType(out, *expr.targetType);
        out.append(">(");
        if(expr.lhs)
            emitExpr(out, *expr.lhs);
        out.push_back(')');
        break;
    case ExprKind::LayoutQuery:
        out.append(expr.layoutQuery == LayoutQueryKind::Alignment ? "alignof(" : "sizeof(");
        if(expr.targetType)
            m_typeEmitter.emitType(out, *expr.targetType);
        out.push_back(')');
        break;
    case ExprKind::Call:
        emitCallExpr(out, expr, widenHalfInputs);
        break;
    case ExprKind::Lambda:{
        emitCallableTypeName(out, expr);
        out.push_back('(');
        b8 needComma = false;
        for(const LambdaCapture& cap : expr.lambdaCaptures){
            if(cap.isGlobalConstant)
                continue;
            if(needComma)
                out.append(", ");
            needComma = true;
            if(cap.isThisCapture){
                out.append(m_inLambdaThisRemap ? "__adhd_this" : "this");
                continue;
            }
            MStringView capIdent = cap.name;
            b8 foundRemap = false;
            if(cap.resolvedDecl && m_forRangeRemap){
                if(const auto it = m_forRangeRemap->find(cap.resolvedDecl); it != m_forRangeRemap->end()){
                    capIdent = MStringView(it.value().data(), it.value().size());
                    foundRemap = true;
                }
            }
            if(!foundRemap && cap.resolvedDecl && m_groupSharedRemap){
                if(const auto it = m_groupSharedRemap->find(cap.resolvedDecl); it != m_groupSharedRemap->end())
                    capIdent = MStringView(it.value().data(), it.value().size());
            }
            out.append(capIdent.data(), capIdent.size());
        }
        SlangKernelSemantics::AppendArgs(expr.lambdaKernelSemanticMask, out, needComma);
        out.push_back(')');
        break;
    }
    default:
        break;
    }
    if((expr.kind == ExprKind::Index || (expr.kind == ExprKind::MemberAccess && expr.text.size() == 1u))
        && expr.lhs && __hidden_adhd_slang_expr_emitter::IsPackedHalfVector(expr.lhs->resolvedUnalignedType)){
        m_helpers.needPackedHalfBits = true;
        out.append(".__adhd_bits");
    }
    if(extendByte)
        out.append(resultType == "u8" ? ") & 0xffu)" : ") << 24u) >> 24u)");
    if(viaSingle)
        out.push_back(')');
    if(roundHalf || widenHalfInputs)
        out.push_back(')');
    if(promoteToDouble)
        out.push_back(')');
}

void SlangExprEmitter::emitCallExpr(MString& out, const Expr& expr, const b8 widenHalfInputs)const{
    const SymbolTable& symbols = m_typeEmitter.symbols();
    const auto emitCallSuffix = [&](const MethodDecl* targetMethod = nullptr){
        const b8 inferred = targetMethod && !targetMethod->templateParams.empty() && expr.deducedTemplateArgs.size() == targetMethod->templateParams.size();
        m_typeEmitter.emitTypeArgList(out, inferred ? EffectiveCallTemplateArgs(expr) : Span<const TypeArg>(expr.callTemplateArgs));
        out.push_back('(');
        emitArguments(out, expr.arguments, targetMethod, expr.cachedTypeRef);
        out.push_back(')');
    };

    if(expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
        const TypeRef* rawRecvType = expr.lhs->lhs->cachedTypeRef;
        if(rawRecvType && !m_typeEmitter.activeTemplateParams().empty()){
            if(const TypeRef* subRecv = symbols.substituteTypeParams(*rawRecvType, m_typeEmitter.activeTemplateParams(), m_typeEmitter.activeTemplateArgs()))
                rawRecvType = subRecv;
        }
        const TypeRef* recvType = rawRecvType ? symbols.unwrapTypeAlias(rawRecvType) : nullptr;
        const MStringView recvBase = recvType ? symbols.resolveBaseTypeName(recvType->name) : MStringView{};
        if(recvBase == "Optional" && expr.arguments.empty()){
            if(expr.lhs->text == "has_value"){
                out.push_back('(');
                emitExpr(out, *expr.lhs->lhs);
                out.append(".hasValue)");
                return;
            }
            if(expr.lhs->text == "value"){
                out.push_back('(');
                emitExpr(out, *expr.lhs->lhs);
                out.append(".value)");
                return;
            }
        }
        else if(recvBase == "Array" && recvType->templateArgs.size() >= 2u){
            const auto emitArrayCount = [&](){
                u64 count = 0u;
                if(TryEvaluatePositiveArrayExtent(recvType->templateArgs[1], symbols, count)){
                    AppendUnsignedDecimal(out, count);
                    out.push_back('u');
                }
                else{
                    out.append("uint(");
                    m_typeEmitter.emitTypeArg(out, recvType->templateArgs[1]);
                    out.push_back(')');
                }
            };
            const auto emitArrayMaxIndex = [&](){
                u64 count = 0u;
                if(TryEvaluatePositiveArrayExtent(recvType->templateArgs[1], symbols, count) && count > 0u){
                    AppendUnsignedDecimal(out, count - 1u);
                    out.push_back('u');
                }
                else{
                    out.append("(uint(");
                    m_typeEmitter.emitTypeArg(out, recvType->templateArgs[1]);
                    out.append(") - 1u)");
                }
            };
            if(expr.lhs->text == "size" && expr.arguments.empty()){
                if(!__hidden_adhd_slang_expr_emitter::IsPureArrayReceiverExpr(expr.lhs->lhs)){
                    m_helpers.needArraySize = true;
                    out.append("__adhd_array_size(");
                    emitExpr(out, *expr.lhs->lhs);
                    out.push_back(')');
                }
                else{
                    emitArrayCount();
                }
                return;
            }
            if(expr.lhs->text == "empty" && expr.arguments.empty()){
                if(!__hidden_adhd_slang_expr_emitter::IsPureArrayReceiverExpr(expr.lhs->lhs)){
                    m_helpers.needArraySize = true;
                    out.append("(__adhd_array_size(");
                    emitExpr(out, *expr.lhs->lhs);
                    out.append(") == 0u)");
                }
                else{
                    u64 count = 0u;
                    if(TryEvaluatePositiveArrayExtent(recvType->templateArgs[1], symbols, count))
                        out.append("false");
                    else{
                        out.append("(");
                        emitArrayCount();
                        out.append(" == 0u)");
                    }
                }
                return;
            }
            if(expr.lhs->text == "front" && expr.arguments.empty()){
                out.append("((");
                emitExpr(out, *expr.lhs->lhs);
                out.append(")[0u])");
                return;
            }
            if(expr.lhs->text == "back" && expr.arguments.empty()){
                out.append("((");
                emitExpr(out, *expr.lhs->lhs);
                out.append(")[");
                emitArrayMaxIndex();
                out.append("])");
                return;
            }
            if(expr.lhs->text == "at" && expr.arguments.size() == 1u && expr.arguments[0]){
                out.append("((");
                emitExpr(out, *expr.lhs->lhs);
                out.append(")[min(uint(");
                emitExpr(out, *expr.arguments[0]);
                out.append("), ");
                emitArrayMaxIndex();
                out.append(")])");
                return;
            }
            if(expr.lhs->text == "fill" && expr.arguments.size() == 1u && expr.arguments[0]){
                m_helpers.needArrayFill = true;
                out.append("__adhd_array_fill(");
                emitExpr(out, *expr.lhs->lhs);
                out.append(", ");
                emitExpr(out, *expr.arguments[0]);
                out.push_back(')');
                return;
            }
        }
        if(m_uniformityInfo){
            const GpuHandleKind::Enum recvKind = resolveGpuHandleKind(*expr.lhs->lhs);
            if(recvKind != GpuHandleKind::None && m_uniformityInfo->isExprUniform(*expr.lhs->lhs, m_activeMethod, m_ownerClass, symbols, m_typeEmitter)){
                const MStringView mName = expr.lhs->text;
                const auto isBufferAtomicName = [](const MStringView name)noexcept -> b8{
                    return name == "atomicAdd" || name == "atomicSub" || name == "atomicAnd" || name == "atomicOr"
                        || name == "atomicXor" || name == "atomicMin" || name == "atomicMax"
                        || name == "atomicExchange" || name == "atomicMul" || name == "atomicCompareExchange";
                };
                const auto isRawAtomicName = [](const MStringView name)noexcept -> b8{
                    return name == "atomicAdd" || name == "atomicSub" || name == "atomicAnd" || name == "atomicOr"
                        || name == "atomicXor" || name == "atomicMin" || name == "atomicMax" || name == "atomicExchange"
                        || name == "atomicCompareExchange" || name == "atomicAdd64" || name == "atomicSub64"
                        || name == "atomicAnd64" || name == "atomicOr64" || name == "atomicXor64"
                        || name == "atomicMin64" || name == "atomicMax64" || name == "atomicExchange64"
                        || name == "atomicCompareExchange64" || name == "atomicAddF32" || name == "atomicMinF32"
                        || name == "atomicMaxF32" || name == "atomicCompareExchangeF32";
                };
                const auto isTexSampleName = [](const MStringView name)noexcept -> b8{
                    return name == "sample" || name == "sampleBias" || name == "sampleLevel"
                        || name == "sampleGrad" || name == "sampleCmpLevelZero"
                        || name == "gatherRed" || name == "gatherGreen" || name == "gatherBlue" || name == "gatherAlpha";
                };
                b8 useUniformMethod = false;
                switch(recvKind){
                case GpuHandleKind::Buffer:
                    useUniformMethod = mName == "rawBuffer" || mName == "asStructuredBuffer" || isBufferAtomicName(mName);
                    break;
                case GpuHandleKind::Span:
                    useUniformMethod = isBufferAtomicName(mName);
                    break;
                case GpuHandleKind::RawBuffer:
                case GpuHandleKind::RWRawBuffer:
                    useUniformMethod = mName == "get" || mName == "sizeBytes" || mName == "load" || mName == "store"
                        || mName == "loadU32" || mName == "loadU32x2" || mName == "loadU32x3" || mName == "loadU32x4"
                        || mName == "storeU32" || mName == "storeU32x2" || mName == "storeU32x3" || mName == "storeU32x4"
                        || isRawAtomicName(mName);
                    break;
                case GpuHandleKind::Constant:
                    useUniformMethod = mName == "load";
                    break;
                case GpuHandleKind::AccelStruct:
                    useUniformMethod = mName == "get";
                    break;
                case GpuHandleKind::RWTexture1D:
                case GpuHandleKind::RWTexture2D:
                case GpuHandleKind::RWTexture3D:
                case GpuHandleKind::RWTexture2DArray:
                    useUniformMethod = mName == "getDimensions" || mName == "load" || mName == "store"
                        || (isBufferAtomicName(mName) && mName != "atomicMul");
                    break;
                case GpuHandleKind::Texture1D:
                case GpuHandleKind::Texture2D:
                case GpuHandleKind::Texture3D:
                case GpuHandleKind::Texture2DArray:
                case GpuHandleKind::TextureCube:
                case GpuHandleKind::TextureCubeArray:
                case GpuHandleKind::Texture2DMS:
                    if(mName == "getDimensions" || mName == "load")
                        useUniformMethod = true;
                    else if(isTexSampleName(mName))
                        useUniformMethod = !expr.arguments.empty() && expr.arguments[0]
                            && m_uniformityInfo->isExprUniform(*expr.arguments[0], m_activeMethod, m_ownerClass, symbols, m_typeEmitter);
                    break;
                default:
                    break;
                }
                if(useUniformMethod){
                    emitUniformHandleReceiver(out, *expr.lhs->lhs);
                    out.push_back('.');
                    out.append(mName.data(), mName.size());
                    out.append("Uniform");
                    emitCallSuffix(expr.resolvedCallee);
                    return;
                }
            }
        }
    }

    if(expr.isGpuLoadMaterial() && expr.resolvedMaterialInterface){
        const ClassDecl& iface = *expr.resolvedMaterialInterface;
        if(iface.isImported && !iface.cppNamespace.empty()){
            out.append(iface.cppNamespace.data(), iface.cppNamespace.size());
            out.append("::");
        }
        out.append("__adhd_material_load_");
        out.append(iface.name.data(), iface.name.size());
        out.push_back('(');
        for(usize i = 0u; i < expr.arguments.size(); ++i){
            if(i > 0u)
                out.append(", ");
            if(expr.arguments[i])
                emitExprImpl(out, *expr.arguments[i], { .padRegSwizzle = false });
        }
        out.push_back(')');
        return;
    }

    if(expr.isGpuDispatchInterface() && expr.resolvedDispatchInterface && expr.resolvedCallee){
        const MString helperName = SlangTypeEmitter::FormatDispatchInterfaceHelperName(
            m_arena,
            *expr.resolvedDispatchInterface,
            *expr.resolvedCallee,
            m_typeEmitter.symbols(),
            SlangTypeEmitter::ResolveDispatchInterfaceStatefulMode(expr, m_typeEmitter.symbols())
        );
        out.append(helperName.data(), helperName.size());
        out.push_back('(');
        b8 needComma = false;
        if(expr.lhs && expr.lhs->lhs){
            for(const Expr* dispArg : expr.lhs->lhs->arguments){
                if(needComma)
                    out.append(", ");
                if(dispArg)
                    emitExprImpl(out, *dispArg, { .padRegSwizzle = false });
                needComma = true;
            }
        }
        for(const Expr* arg : expr.arguments){
            if(needComma)
                out.append(", ");
            if(arg)
                emitExprImpl(out, *arg, { .padRegSwizzle = false });
            needComma = true;
        }
        out.push_back(')');
        return;
    }

    if(expr.gpuKernelCallKind == Expr::GpuKernelCallKind::InterfaceStateByteSize){
        usize totalStateSize = 0u;
        usize totalStateAlign = 1u;
        if(expr.callTemplateArgs.size() == 1u && expr.callTemplateArgs[0].type){
            if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(
                totalStateSize,
                totalStateAlign,
                *expr.callTemplateArgs[0].type,
                m_typeEmitter.symbols(),
                GpuDataLayoutKind::Scalar
            )){
                totalStateSize = 0u;
            }
        }
        AppendUnsignedDecimal(out, static_cast<u32>(totalStateSize));
        out.push_back('u');
        return;
    }

    if(expr.isBuiltinCall && expr.lhs){

        if(expr.lhs->kind == ExprKind::Identifier){
            const MStringView callee = expr.lhs->text;
            const BuiltinNumericInfo& builtinInfo = FindBuiltinNumericInfo(callee);
            const auto emitActiveLanes = [&](const Expr& arg, const u32 activeLanes){
                const u32 emittedLanes = arg.isSwizzle ? static_cast<u32>(arg.text.size()) : 4u;
                if(emittedLanes > activeLanes)
                    out.push_back('(');
                emitExprImpl(out, arg, { .padRegSwizzle = !arg.isSwizzle });
                if(emittedLanes > activeLanes)
                    out.append(activeLanes == 2u ? ").xy" : ").xyz");
            };
            const auto emitPredicateInput = [&](const Expr& arg){
                if(SymbolTable::IsSimdRegisterVectorType(arg.resolvedSimdType))
                    emitActiveLanes(arg, SimdMathOperandLanes(arg));
                else
                    emitExpr(out, arg);
            };
            const auto widenedIntegerType = [](const MStringView type){
                const BuiltinScalarTypeInfo* info = BuiltinTypeSemantics::FindBuiltinScalarType(type);
                if(!info || !info->isInteger || info->byteSize >= sizeof(i32))
                    return MStringView{};
                return info->isSigned ? BuiltinTypeSemantics::Int32ScalarTypeName() : BuiltinTypeSemantics::UInt32ScalarTypeName();
            };
            const auto emitIntegerArgument = [&](const Expr& arg, const MStringView widened){
                if(!widened.empty())
                    out.append(SlangSemantics::MapScalarType(widened)).push_back('(');
                emitExprImpl(out, arg, { .targetScalar = widened });
                if(!widened.empty())
                    out.push_back(')');
            };
            switch(builtinInfo.kind){
            case SlangBuiltinCallKind::DirectRename:{
                if(callee == "Abs" && expr.arguments.size() == 1u && expr.arguments[0]
                    && BuiltinTypeSemantics::IsUnsignedIntegerScalarType(__hidden_adhd_slang_expr_emitter::ResolveExprBaseType(*expr.arguments[0], symbols, &m_typeEmitter))){
                    emitExpr(out, *expr.arguments[0]);
                    return;
                }
                if(callee == "Remainder")
                    m_helpers.needRemainder = true;
                const b8 integerMath = (callee == "Mad" || callee == "Lerp" || callee == "Step" || callee == "Sign")
                    && expr.resolvedSimdType.empty() && BuiltinTypeSemantics::IsIntegerScalarType(expr.resolvedScalarType);
                m_helpers.needIntegerMath |= integerMath;
                const MStringView widened = (callee == "Min" || callee == "Max" || callee == "Clamp") && expr.resolvedSimdType.empty()
                    ? widenedIntegerType(expr.resolvedScalarType) : MStringView{};
                if(!widened.empty())
                    out.append(SlangSemantics::MapScalarType(expr.resolvedScalarType)).push_back('(');
                out.append(integerMath ? "::__adhd_" : "::").append(builtinInfo.slangName);
                out.push_back('(');
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(!expr.arguments[i])
                        continue;
                    if(callee == "All" || callee == "Any"){
                        emitPredicateInput(*expr.arguments[i]);
                        continue;
                    }
                    const MStringView maskType = i == 0u && callee == "Select" && SymbolTable::IsSimdRegisterVectorType(expr.resolvedSimdType)
                        ? expr.arguments[i]->resolvedUnalignedType : MStringView{};
                    const b8 padMask = maskType == "b8x2" || maskType == "b8x3";
                    if(padMask)
                        out.append("bool4(");
                    if(widenHalfInputs)
                        out.append("float4(");
                    if(widened.empty())
                        emitExpr(out, *expr.arguments[i]);
                    else
                        emitIntegerArgument(*expr.arguments[i], widened);
                    if(widenHalfInputs)
                        out.push_back(')');
                    if(padMask)
                        out.append(maskType == "b8x2" ? ", false, false)" : ", false)");
                }
                out.push_back(')');
                if(!widened.empty())
                    out.push_back(')');
                return;
            }
            case SlangBuiltinCallKind::IsFinite:
            case SlangBuiltinCallKind::IsNaN:
            case SlangBuiltinCallKind::IsInf:{
                const b8 isVec = !expr.arguments.empty() && expr.arguments[0] && __hidden_adhd_slang_expr_emitter::IsVectorExpr(*expr.arguments[0], symbols);
                if(builtinInfo.kind == SlangBuiltinCallKind::IsFinite)
                    out.append(isVec ? "::all(::isfinite(" : "::isfinite(");
                else if(builtinInfo.kind == SlangBuiltinCallKind::IsNaN)
                    out.append(isVec ? "::any(::isnan(" : "::isnan(");
                else
                    out.append(isVec ? "::any(::isinf(" : "::isinf(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitPredicateInput(*expr.arguments[0]);
                out.append(isVec ? "))" : ")");
                return;
            }
            case SlangBuiltinCallKind::Cross:
            case SlangBuiltinCallKind::LaneScalar:
            case SlangBuiltinCallKind::LaneVectorPass:{
                if(expr.arguments.empty() || !expr.arguments[0])
                    break;
                if(callee == "LengthSq")
                    m_helpers.needLengthSq = true;
                else if(callee == "Normalize")
                    m_helpers.needNormalize = true;
                const u32 lanes = SimdMathCallLanes(expr);
                const b8 cross2 = builtinInfo.kind == SlangBuiltinCallKind::Cross && lanes == 2u;
                const u32 argLanes = cross2 ? 3u : lanes;
                const b8 vectorResult = SymbolTable::IsSimdRegisterVectorType(expr.resolvedSimdType);
                const auto shape = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(vectorResult ? expr : *expr.arguments[0], symbols, &m_typeEmitter);
                const b8 halfLanes = shape.isHalf && !widenHalfInputs;
                const b8 wrapToReg4 = lanes < 4u && vectorResult;
                const b8 vectorEta = callee == "Refract" && expr.arguments.size() == 3u && expr.arguments[2]
                    && SymbolTable::IsSimdRegisterVectorType(expr.arguments[2]->resolvedSimdType);
                if(wrapToReg4){
                    __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, shape.isDouble, false, halfLanes);
                    out.push_back('(');
                }
                if(vectorEta){
                    m_helpers.needVectorRefract = true;
                    out.append("__adhd_refract_v");
                }
                else
                    out.append("::").append(builtinInfo.slangName);
                out.push_back('(');
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(!expr.arguments[i])
                        continue;
                    const Expr& arg = *expr.arguments[i];
                    if((!vectorResult && builtinInfo.kind == SlangBuiltinCallKind::LaneVectorPass) || (i >= 2u && !vectorEta)){
                        if(widenHalfInputs)
                            out.append("float(");
                        emitExpr(out, arg);
                        if(widenHalfInputs)
                            out.push_back(')');
                        continue;
                    }
                    if(vectorResult && !SymbolTable::IsSimdRegisterVectorType(arg.resolvedSimdType)){
                        __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, argLanes, shape.isDouble, false, halfLanes);
                        out.push_back('(');
                        emitExpr(out, arg);
                        out.push_back(')');
                        continue;
                    }
                    const u32 activeLanes = Min(argLanes, SimdMathOperandLanes(arg));
                    const b8 constructVector = activeLanes < argLanes || widenHalfInputs;
                    if(constructVector){
                        __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, argLanes, shape.isDouble, false, halfLanes);
                        out.push_back('(');
                    }
                    emitActiveLanes(arg, activeLanes);
                    if(constructVector){
                        __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, argLanes - activeLanes, shape.isDouble, false, halfLanes);
                        out.push_back(')');
                    }
                }
                out.push_back(')');
                if(cross2)
                    out.append(".z");
                if(wrapToReg4){
                    __hidden_adhd_slang_expr_emitter::AppendSlangZeroPadArgs(out, 4u - lanes, shape.isDouble, false, halfLanes);
                    out.push_back(')');
                }
                return;
            }
            case SlangBuiltinCallKind::Mul:{
                if(expr.arguments.size() == 2u && expr.arguments[0] && expr.arguments[1]){
                    const __hidden_adhd_slang_expr_emitter::SlangValueShape s0 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols, &m_typeEmitter);
                    const __hidden_adhd_slang_expr_emitter::SlangValueShape s1 = __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[1], symbols, &m_typeEmitter);
                    const auto emitMulVec = [&](const Expr& vecArg, const __hidden_adhd_slang_expr_emitter::SlangValueShape& vecShape, const __hidden_adhd_slang_expr_emitter::SlangValueShape& matShape){
                        if(matShape.matCols == 4u && vecShape.isVector && vecShape.lanes >= 2u && vecShape.lanes < 4u){
                            __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, matShape.isDouble, false);
                            out.push_back('(');
                            emitExprImpl(out, vecArg, { .padRegSwizzle = false });
                            if(vecShape.lanes == 2u)
                                out.append(matShape.isDouble ? ", 0.0, 1.0)" : ", 0.0f, 1.0f)");
                            else
                                out.append(matShape.isDouble ? ", 1.0)" : ", 1.0f)");
                        }
                        else{
                            emitExpr(out, vecArg);
                        }
                    };
                    out.append("::mul(");
                    if(!s0.isMatrix && s1.isMatrix){
                        emitExpr(out, *expr.arguments[1]);
                        out.append(", ");
                        emitMulVec(*expr.arguments[0], s0, s1);
                    }
                    else if(s0.isMatrix && !s1.isMatrix){
                        emitExpr(out, *expr.arguments[0]);
                        out.append(", ");
                        emitMulVec(*expr.arguments[1], s1, s0);
                    }
                    else{
                        emitExpr(out, *expr.arguments[0]);
                        out.append(", ");
                        emitExpr(out, *expr.arguments[1]);
                    }
                    out.push_back(')');
                    return;
                }
                break;
            }
            case SlangBuiltinCallKind::MatrixInverse:{
                const __hidden_adhd_slang_expr_emitter::SlangValueShape arg0Shape = (!expr.arguments.empty() && expr.arguments[0])
                    ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols, &m_typeEmitter)
                    : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
                if(arg0Shape.matRows == 3u && arg0Shape.matCols == 3u){
                    (arg0Shape.isDouble ? m_helpers.needDouble3x3Inverse : m_helpers.needFloat3x3Inverse) = true;
                    out.append(arg0Shape.isDouble ? "__adhd_matrix_inverse_d3(" : "__adhd_matrix_inverse_f3(");
                }
                else{
                    (arg0Shape.isDouble ? m_helpers.needDoubleInverse : m_helpers.needFloatInverse) = true;
                    out.append(arg0Shape.isDouble ? "__adhd_matrix_inverse_d(" : "__adhd_matrix_inverse_f(");
                }
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.push_back(')');
                return;
            }
            case SlangBuiltinCallKind::MatrixDeterminantVec:{
                const __hidden_adhd_slang_expr_emitter::SlangValueShape arg0Shape = (!expr.arguments.empty() && expr.arguments[0])
                    ? __hidden_adhd_slang_expr_emitter::InferSlangExprShape(*expr.arguments[0], symbols, &m_typeEmitter)
                    : __hidden_adhd_slang_expr_emitter::SlangValueShape{};
                const b8 isDouble = (callee == "MatrixDoubleDeterminant") || arg0Shape.isDouble;
                __hidden_adhd_slang_expr_emitter::AppendSlangVecTypePrefix(out, 4u, isDouble, false);
                out.append("(::determinant(");
                if(!expr.arguments.empty() && expr.arguments[0])
                    emitExpr(out, *expr.arguments[0]);
                out.append("))");
                return;
            }
            case SlangBuiltinCallKind::DivideUp:
            case SlangBuiltinCallKind::AlignUp:{
                const Expr* firstArg = expr.arguments.empty() ? nullptr : expr.arguments[0];
                const MStringView baseType = __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(!expr.cachedTypeRef && firstArg ? *firstArg : expr, symbols, &m_typeEmitter);
                const MStringView widened = widenedIntegerType(baseType);
                const MStringView operandType = widened.empty() ? baseType : widened;
                const BuiltinScalarTypeInfo* info = BuiltinTypeSemantics::FindBuiltinScalarType(operandType);
                const b8 wide = info && info->byteSize == sizeof(u64);
                const b8 isSigned = info && info->isSigned;
                const MStringView suffix = isSigned ? (wide ? "_i64" : "_i32") : (wide ? "_u64" : "_u32");
                if(!widened.empty())
                    out.append(SlangSemantics::MapScalarType(baseType)).push_back('(');
                const b8 divide = builtinInfo.kind == SlangBuiltinCallKind::DivideUp;
                (divide ? m_helpers.needDivideUp : m_helpers.needAlignUp) = true;
                out.append(divide ? "__adhd_divide_up" : "__adhd_align_up");
                out.append(suffix.data(), suffix.size());
                out.push_back('(');
                if(firstArg)
                    emitIntegerArgument(*firstArg, widened);
                out.append(", ");
                if(expr.arguments.size() >= 2u && expr.arguments[1])
                    emitIntegerArgument(*expr.arguments[1], widened);
                out.push_back(')');
                if(!widened.empty())
                    out.push_back(')');
                return;
            }
            case SlangBuiltinCallKind::FloorLog2:{
                if(expr.arguments.empty() || !expr.arguments[0])
                    break;
                const Expr& arg = *expr.arguments[0];
                const MStringView baseType = __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(arg, symbols, &m_typeEmitter);
                const MStringView resultType = SlangSemantics::MapScalarType(baseType);
                const b8 castResult = !resultType.empty() && baseType != BuiltinTypeSemantics::UInt32ScalarTypeName();
                if(castResult)
                    out.append(resultType).append("(int(");
                out.append("::").append(builtinInfo.slangName).push_back('(');
                emitIntegerArgument(arg, widenedIntegerType(baseType));
                out.push_back(')');
                if(castResult)
                    out.append("))");
                return;
            }
            case SlangBuiltinCallKind::LowestSetBit:
            case SlangBuiltinCallKind::CountTrailingZeros:
            case SlangBuiltinCallKind::CountSetBits:{
                const Expr* arg0 = (!expr.arguments.empty() && expr.arguments[0]) ? expr.arguments[0] : nullptr;
                const MStringView baseType = arg0 ? __hidden_adhd_slang_expr_emitter::ResolveExprBaseType(*arg0, symbols, &m_typeEmitter) : MStringView{};
                MStringView suffix = "_u32";
                MStringView unsignedCast = "uint";
                if(baseType == "u8" || baseType == "i8"){
                    suffix = "_u8";
                    unsignedCast = "uint8_t";
                }
                else if(baseType == "u16" || baseType == "i16"){
                    suffix = "_u16";
                    unsignedCast = "uint16_t";
                }
                else if(baseType == BuiltinTypeSemantics::UInt64ScalarTypeName() || baseType == BuiltinTypeSemantics::Int64ScalarTypeName()
                    || baseType == BuiltinTypeSemantics::UsizeScalarTypeName() || baseType == "isize"){
                    suffix = "_u64";
                    unsignedCast = "uint64_t";
                }
                if(builtinInfo.kind == SlangBuiltinCallKind::LowestSetBit){
                    m_helpers.needLowestSetBit = true;
                    out.append("__adhd_lowest_set_bit");
                }
                else if(builtinInfo.kind == SlangBuiltinCallKind::CountTrailingZeros){
                    m_helpers.needCountTrailingZeros = true;
                    out.append("__adhd_ctz");
                }
                else{
                    m_helpers.needCountSetBits = true;
                    out.append("__adhd_popcnt");
                }
                out.append(suffix.data(), suffix.size());
                out.push_back('(');
                if(arg0){
                    if(builtinInfo.kind != SlangBuiltinCallKind::LowestSetBit){
                        out.append(unsignedCast.data(), unsignedCast.size());
                        out.push_back('(');
                    }
                    emitExpr(out, *arg0);
                    if(builtinInfo.kind != SlangBuiltinCallKind::LowestSetBit)
                        out.push_back(')');
                }
                out.push_back(')');
                return;
            }
            case SlangBuiltinCallKind::MatrixIdentity:{
                MStringView targetMat = "float4x4";
                b8 is3x3 = false;
                b8 is3x4 = false;
                if(!expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type){
                    const TypeRef* resolvedMatType = !m_typeEmitter.activeTemplateParams().empty()
                        ? symbols.substituteTypeParams(*expr.callTemplateArgs[0].type, m_typeEmitter.activeTemplateParams(), m_typeEmitter.activeTemplateArgs())
                        : expr.callTemplateArgs[0].type;
                    const TypeRef* unwrappedMat = resolvedMatType ? symbols.unwrapTypeAlias(resolvedMatType) : nullptr;
                    const MStringView baseMat = symbols.resolveBaseTypeName(unwrappedMat ? unwrappedMat->name : (resolvedMatType ? resolvedMatType->name : MStringView{}));
                    if(const MStringView mappedMat = SlangSemantics::MapMatrixType(baseMat); !mappedMat.empty()){
                        targetMat = mappedMat;
                        is3x3 = (mappedMat == "float3x3" || mappedMat == "double3x3");
                        is3x4 = (mappedMat == "float3x4" || mappedMat == "double3x4");
                    }
                }
                out.append(targetMat.data(), targetMat.size());
                out.append(is3x3
                    ? "(1, 0, 0, 0, 1, 0, 0, 0, 1)"
                    : (is3x4 ? "(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0)" : "(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1)"));
                return;
            }
            case SlangBuiltinCallKind::Unsupported:{
                if(const MStringView shaderFn = FindShaderBuiltinFunctionSlangName(callee); !shaderFn.empty()){
                    out.append(shaderFn.data(), shaderFn.size());
                    if(IsShaderBuiltinVarExpr(callee))
                        return;
                    emitCallSuffix();
                    return;
                }
                break;
            }
            }
        }
    }

    if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall){
        if(const TypeArg* targ = m_typeEmitter.findActiveTemplateArg(expr.lhs->text); targ && targ->type){
            const TypeRef* unw = symbols.unwrapTypeAlias(targ->type);
            const MStringView targBase = symbols.resolveBaseTypeName(unw ? unw->name : targ->type->name);
            if(!SlangSemantics::MapBuiltinValueType(targBase).empty()){
                emitBuiltinConstructExpr(out, targBase, expr.arguments);
                return;
            }
            const Span<const TemplateParamDecl> prevParams = m_typeEmitter.activeTemplateParams();
            const Span<const TypeArg> prevArgs = m_typeEmitter.activeTemplateArgs();
            m_typeEmitter.clearActiveTemplateContext();
            m_typeEmitter.emitType(out, *targ->type);
            m_typeEmitter.setActiveTemplateContext(prevParams, prevArgs);
            out.push_back('(');
            emitArguments(out, expr.arguments);
            out.push_back(')');
            return;
        }
        const MStringView baseCallee = symbols.resolveBaseTypeName(expr.lhs->text);
        if(baseCallee == "Optional"){
            if(expr.arguments.empty()){
                out.append("none");
                return;
            }
            out.append("Optional");
            emitCallSuffix();
            return;
        }
        if(expr.cachedTypeRef && expr.arguments.empty()){
            const ClassDecl* cls = symbols.findClass(baseCallee);
            if(cls && (SlangTypeEmitter::HasGenericFieldDefaults(*cls) || SlangTypeEmitter::NeedsDefaultFactory(*cls, symbols))){
                m_typeEmitter.emitTypeDefaultValue(out, *expr.cachedTypeRef);
                return;
            }
            if(baseCallee == "Array"){
                out.append("((");
                m_typeEmitter.emitType(out, *expr.cachedTypeRef);
                out.append(")(");
                m_typeEmitter.emitTypeDefaultValue(out, *expr.cachedTypeRef);
                out.append("))");
                return;
            }
        }
        if(baseCallee == "Array" && expr.cachedTypeRef){
            m_typeEmitter.emitType(out, *expr.cachedTypeRef);
            out.push_back('(');
            emitArguments(out, expr.arguments);
            out.push_back(')');
            return;
        }
        if(!SlangSemantics::MapBuiltinValueType(baseCallee).empty()){
            emitBuiltinConstructExpr(out, baseCallee, expr.arguments);
            return;
        }
        const GpuHandleKind::Enum gpuHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee);
        if(gpuHandleKind != GpuHandleKind::None && emitGpuTypedView(out, expr.arguments))
            return;
        if(gpuHandleKind != GpuHandleKind::None){
            const TypeRef* elemType = (!expr.callTemplateArgs.empty() ? expr.callTemplateArgs[0].type : nullptr);
            const ParamPassingMode::Enum mode =
                BuiltinTypeSemantics::IsGpuWritableHandleKind(gpuHandleKind) ? ParamPassingMode::Mut : ParamPassingMode::Const;
            m_typeEmitter.emitGpuHandleType(out, gpuHandleKind, mode, elemType);
            out.append(".__make(");
            if(expr.arguments.empty()){
                const MStringView defArgs = SlangTypeEmitter::GpuHandleDefaultInitArgs(gpuHandleKind);
                out.append(defArgs.data(), defArgs.size());
            }
            else{
                emitArguments(out, expr.arguments);
            }
            out.push_back(')');
            return;
        }
        if(const ClassDecl* cls = symbols.findClass(baseCallee)){
            TypeRef calleeType(m_arena);
            calleeType.name = expr.lhs->text;
            if(expr.arguments.empty() && SlangTypeEmitter::NeedsDefaultFactory(*cls, symbols)){
                calleeType.templateArgs = expr.callTemplateArgs;
                m_typeEmitter.emitTypeDefaultValue(out, calleeType);
                return;
            }
            m_typeEmitter.emitType(out, calleeType);
            emitCallSuffix(expr.resolvedCallee);
            return;
        }
    }

    if(!expr.isBuiltinCall && expr.lhs){
        if(expr.isUserCallableCall && expr.lhs->kind == ExprKind::Identifier){
            const usize argCount = expr.arguments.size();
            const MethodDecl* fn = (expr.resolvedCallee && !expr.resolvedCallee->declaringClass)
                ? expr.resolvedCallee
                : symbols.findFreeFunction(expr.lhs->text, &argCount);
            if(!fn)
                fn = symbols.findFreeFunction(expr.lhs->text);
            if(fn && fn->isSlangExtern && !fn->slangExportName.empty()){
                out.append(fn->slangExportName.data(), fn->slangExportName.size());
                emitCallSuffix();
                return;
            }
        }
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
            const usize argCount = expr.arguments.size();
            if(const ClassDecl* cls = symbols.findClass(expr.lhs->scopeChain[0]); cls && cls->isSlangExtern){
                const MethodDecl* m = (expr.resolvedCallee && expr.resolvedCallee->declaringClass == cls)
                    ? expr.resolvedCallee
                    : symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
                if(m && m->isSlangExtern && !m->slangExportName.empty()){
                    if(m->slangExportName.find("::") != MStringView::npos || cls->slangExportName.empty()){
                        out.append(m->slangExportName.data(), m->slangExportName.size());
                    }
                    else{
                        out.append(cls->slangExportName.data(), cls->slangExportName.size());
                        out.append("::");
                        out.append(m->slangExportName.data(), m->slangExportName.size());
                    }
                    emitCallSuffix();
                    return;
                }
            }
        }
        else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
            const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
            const usize argCount = expr.arguments.size();
            if(!symbols.hasTypeSymbol(recvBase) && recvBase == "HitObject" && argCount == 0u){
                if(expr.lhs->text == "GetObjectToWorld3x4" || expr.lhs->text == "GetWorldToObject3x4"){
                    out.append("::transpose(");
                    emitExprImpl(out, *expr.lhs->lhs, { .padRegSwizzle = false });
                    out.push_back('.');
                    out.append(expr.lhs->text == "GetObjectToWorld3x4" ? "GetObjectToWorld()" : "GetWorldToObject()");
                    out.push_back(')');
                    return;
                }
                if(expr.lhs->text == "GetRayTMin" || expr.lhs->text == "GetRayTCurrent"){
                    emitExprImpl(out, *expr.lhs->lhs, { .padRegSwizzle = false });
                    out.append(expr.lhs->text == "GetRayTMin" ? ".GetRayDesc().TMin" : ".GetRayDesc().TMax");
                    return;
                }
            }
            if(const ClassDecl* cls = symbols.findClass(recvBase); cls && cls->isSlangExtern){
                const MethodDecl* m = (expr.resolvedCallee && expr.resolvedCallee->declaringClass == cls)
                    ? expr.resolvedCallee
                    : symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                if(m && m->isSlangExtern && !m->slangExportName.empty()){
                    const usize sep = m->slangExportName.rfind("::");
                    const MStringView leafName = (sep != MStringView::npos) ? m->slangExportName.substr(sep + 2u) : m->slangExportName;
                    emitExprImpl(out, *expr.lhs->lhs, { .padRegSwizzle = false });
                    out.push_back('.');
                    out.append(leafName.data(), leafName.size());
                    emitCallSuffix();
                    return;
                }
            }
        }
    }

    const MethodDecl* targetMethod = nullptr;
    if(!expr.isBuiltinCall){
        if(expr.resolvedCallee){
            targetMethod = expr.resolvedCallee;
        }
        else if(expr.lhs){
            const usize argCount = expr.arguments.size();
            if(expr.isUserCallableCall && expr.lhs->kind == ExprKind::Identifier){
                targetMethod = symbols.findFreeFunction(expr.lhs->text, &argCount);
                if(!targetMethod)
                    targetMethod = symbols.findFreeFunction(expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::ThisMember && m_ownerClass){
                targetMethod = symbols.findClassMethod(*m_ownerClass, expr.lhs->text, &argCount);
                if(!targetMethod)
                    targetMethod = symbols.findClassMethod(*m_ownerClass, expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
                const TypeRef* unwrapped = symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
                const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
                if(const ClassDecl* cls = symbols.findClass(recvBase)){
                    targetMethod = symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                    if(!targetMethod)
                        targetMethod = symbols.findClassMethod(*cls, expr.lhs->text);
                }
            }
            else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
                if(const ClassDecl* cls = symbols.findClass(symbols.resolveBaseTypeName(expr.lhs->scopeChain[0]))){
                    targetMethod = symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
                    if(!targetMethod)
                        targetMethod = symbols.findClassMethod(*cls, expr.lhs->scopeChain[1]);
                }
            }
        }
    }

    if(expr.isFuncInvocation){
        if(expr.lhs){
            const b8 wrapParen = (expr.lhs->kind == ExprKind::Lambda);
            if(wrapParen) out.push_back('(');
            emitExpr(out, *expr.lhs);
            if(wrapParen) out.push_back(')');
        }
        out.append(".__call(");
        emitArguments(out, expr.arguments);
        out.push_back(')');
        return;
    }

    if(targetMethod && targetMethod->numericSpecialization && expr.lhs){
        if(expr.lhs->lhs)
            emitExpr(out, *expr.lhs->lhs);
        else
            out.append("this");
        out.append(".").append(targetMethod->name).append("(");
        emitArguments(out, expr.arguments, targetMethod);
        out.push_back(')');
        return;
    }
    if(expr.lhs){
        const b8 mutatingMemberCall = expr.lhs->kind == ExprKind::MemberAccess && (!targetMethod || !targetMethod->isConst);
        emitExprImpl(out, *expr.lhs, { .isLValue = mutatingMemberCall });
    }
    emitCallSuffix(targetMethod);
}

GpuHandleKind::Enum SlangExprEmitter::resolveGpuHandleKind(const Expr& expr)const noexcept{
    const SymbolTable& symbols = m_typeEmitter.symbols();
    const TypeRef* rawType = __hidden_adhd_slang_expr_emitter::ResolveFallbackTypeRef(expr, m_activeMethod, m_ownerClass, symbols, m_typeEmitter);
    if(!rawType)
        return GpuHandleKind::None;
    if(!m_typeEmitter.activeTemplateParams().empty()){
        if(const TypeRef* sub = symbols.substituteTypeParams(*rawType, m_typeEmitter.activeTemplateParams(), m_typeEmitter.activeTemplateArgs()))
            rawType = sub;
    }
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(rawType);
    const TypeRef* eff = unwrapped ? unwrapped : rawType;
    if(const TypeArg* targ = m_typeEmitter.findActiveTemplateArg(eff->name); targ && targ->type){
        const TypeRef* tUnw = symbols.unwrapTypeAlias(targ->type);
        eff = tUnw ? tUnw : targ->type;
    }
    return BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(eff->name));
}

void SlangExprEmitter::emitUniformHandleReceiver(MString& out, const Expr& recv)const{
    const b8 needsParens =
        recv.kind != ExprKind::Identifier
        && recv.kind != ExprKind::MemberAccess
        && recv.kind != ExprKind::ThisMember
        && recv.kind != ExprKind::Call
        && recv.kind != ExprKind::Index;
    if(needsParens)
        out.push_back('(');
    emitExprImpl(out, recv, { .padRegSwizzle = false });
    if(needsParens)
        out.push_back(')');
}

b8 SlangUniformityInfo::isParamUniform(const MethodDecl* const method, const MStringView name)const noexcept{
    if(!method || name.empty())
        return false;
    const auto it = uniformParamMasks.find(method);
    if(it == uniformParamMasks.end() || it.value() == 0ull)
        return false;
    for(usize pi = 0u; pi < method->params.size() && pi < 64u; ++pi){
        if(method->params[pi].name == name)
            return (it.value() & (1ull << pi)) != 0ull;
    }
    return false;
}

b8 SlangUniformityInfo::isExprUniform(
    const Expr& expr,
    const MethodDecl* const activeMethod,
    const ClassDecl* const ownerClass,
    const SymbolTable& symbols,
    const SlangTypeEmitter& typeEmitter
)const noexcept{
    const auto resolveGpuKindForExpr = [&](const Expr& target)noexcept -> GpuHandleKind::Enum{
        const TypeRef* rawType = __hidden_adhd_slang_expr_emitter::ResolveFallbackTypeRef(target, activeMethod, ownerClass, symbols, typeEmitter);
        if(!rawType)
            return GpuHandleKind::None;
        if(!typeEmitter.activeTemplateParams().empty()){
            if(const TypeRef* sub = symbols.substituteTypeParams(*rawType, typeEmitter.activeTemplateParams(), typeEmitter.activeTemplateArgs()))
                rawType = sub;
        }
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(rawType);
        const TypeRef* eff = unwrapped ? unwrapped : rawType;
        if(const TypeArg* targ = typeEmitter.findActiveTemplateArg(eff->name); targ && targ->type){
            const TypeRef* tUnw = symbols.unwrapTypeAlias(targ->type);
            eff = tUnw ? tUnw : targ->type;
        }
        return BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(eff->name));
    };
    const auto resolveClassForExpr = [&](const Expr& target)noexcept -> const ClassDecl*{
        const TypeRef* rawType = __hidden_adhd_slang_expr_emitter::ResolveFallbackTypeRef(target, activeMethod, ownerClass, symbols, typeEmitter);
        if(!rawType)
            return nullptr;
        if(!typeEmitter.activeTemplateParams().empty()){
            if(const TypeRef* sub = symbols.substituteTypeParams(*rawType, typeEmitter.activeTemplateParams(), typeEmitter.activeTemplateArgs()))
                rawType = sub;
        }
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(rawType);
        const TypeRef* eff = unwrapped ? unwrapped : rawType;
        if(const TypeArg* targ = typeEmitter.findActiveTemplateArg(eff->name); targ && targ->type){
            const TypeRef* tUnw = symbols.unwrapTypeAlias(targ->type);
            eff = tUnw ? tUnw : targ->type;
        }
        return symbols.findClass(symbols.resolveBaseTypeName(eff->name));
    };
    const auto allArgsUniform = [&](const Span<const Expr* const> args)noexcept -> b8{
        for(const Expr* arg : args){
            if(!arg || !isExprUniform(*arg, activeMethod, ownerClass, symbols, typeEmitter))
                return false;
        }
        return true;
    };

    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::StringLiteral:
    case ExprKind::LayoutQuery:
        return true;

    case ExprKind::Identifier:{
        if(expr.isBuiltinConstant)
            return true;
        if(typeEmitter.findActiveTemplateArg(expr.text))
            return true;
        if(expr.resolvedLocalDecl)
            return isLocalUniform(expr.resolvedLocalDecl);
        if(activeMethod){
            for(const ParamDecl& p : activeMethod->params){
                if(p.name == expr.text)
                    return isParamUniform(activeMethod, expr.text);
            }
        }
        if(symbols.findGlobalConstant(expr.text))
            return true;
        return false;
    }

    case ExprKind::ThisMember:{
        const b8 thisUniform = activeMethod && uniformThisMethods.find(activeMethod) != uniformThisMethods.end();
        if(expr.text.empty())
            return thisUniform;
        if(thisUniform)
            return true;
        if(activeMethod && uniformThisFields.find({ activeMethod, 0u, expr.text }) != uniformThisFields.end())
            return true;
        return ownerClass && uniformClassFields.find({ ownerClass, 0u, expr.text }) != uniformClassFields.end();
    }

    case ExprKind::ScopeAccess:{
        if(expr.isBuiltinConstant || expr.scopeChain.empty())
            return true;
        if(symbols.findEnum(expr.scopeChain[0]) || FindBuiltinEnum(expr.scopeChain[0]))
            return true;
        if(expr.scopeChain.size() == 2u && symbols.findGlobalConstant(expr.scopeChain[1]))
            return true;
        return false;
    }

    case ExprKind::MemberAccess:{
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && expr.lhs->callTemplateArgs.empty() && !expr.isPointerMemberAccess && !symbols.findGlobalConstant(expr.lhs->text)){
            MStringView targetTypeName = expr.lhs->text;
            if(const TypeArg* targ = typeEmitter.findActiveTemplateArg(targetTypeName); targ && targ->type){
                const TypeRef* unw = symbols.unwrapTypeAlias(targ->type);
                targetTypeName = unw ? unw->name : targ->type->name;
            }
            const MStringView resolvedBaseType = symbols.resolveBaseTypeName(targetTypeName);
            if(BuiltinTypeSemantics::IsNumericScalarType(resolvedBaseType) && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text))
                return true;
        }
        if(!expr.lhs)
            return false;
        if(isExprUniform(*expr.lhs, activeMethod, ownerClass, symbols, typeEmitter))
            return true;
        if(expr.lhs->kind == ExprKind::ThisMember && expr.lhs->text.empty()){
            if(activeMethod && uniformThisFields.find({ activeMethod, 0u, expr.text }) != uniformThisFields.end())
                return true;
        }
        if(expr.lhs->kind == ExprKind::Identifier && !expr.lhs->isBuiltinConstant){
            if(expr.lhs->resolvedLocalDecl){
                if(uniformLocalFields.find({ expr.lhs->resolvedLocalDecl, 0u, expr.text }) != uniformLocalFields.end())
                    return true;
            }
            else if(activeMethod){
                for(usize pi = 0u; pi < activeMethod->params.size(); ++pi){
                    if(activeMethod->params[pi].name == expr.lhs->text){
                        if(uniformParamFields.find({ activeMethod, static_cast<u32>(pi), expr.text }) != uniformParamFields.end())
                            return true;
                        break;
                    }
                }
            }
        }
        if(const ClassDecl* cls = resolveClassForExpr(*expr.lhs)){
            if(uniformClassFields.find({ cls, 0u, expr.text }) != uniformClassFields.end())
                return true;
        }
        if(expr.lhs->kind == ExprKind::Call && expr.lhs->lhs && !expr.lhs->isBuiltinCall && !expr.lhs->isFuncInvocation && !expr.lhs->isGpuLoadMaterial() && !expr.lhs->isGpuDispatchInterface()){
            const Expr& callExpr = *expr.lhs;
            const MethodDecl* callee = callExpr.resolvedCallee;
            if(!callee){
                const usize argCount = callExpr.arguments.size();
                if(callExpr.isUserCallableCall && callExpr.lhs->kind == ExprKind::Identifier){
                    callee = symbols.findFreeFunction(callExpr.lhs->text, &argCount);
                    if(!callee)
                        callee = symbols.findFreeFunction(callExpr.lhs->text);
                }
                else if(callExpr.lhs->kind == ExprKind::ThisMember && ownerClass){
                    callee = symbols.findClassMethod(*ownerClass, callExpr.lhs->text, &argCount);
                    if(!callee)
                        callee = symbols.findClassMethod(*ownerClass, callExpr.lhs->text);
                }
                else if(callExpr.lhs->kind == ExprKind::MemberAccess && callExpr.lhs->lhs){
                    if(const ClassDecl* recvCls = resolveClassForExpr(*callExpr.lhs->lhs)){
                        callee = symbols.findClassMethod(*recvCls, callExpr.lhs->text, &argCount);
                        if(!callee)
                            callee = symbols.findClassMethod(*recvCls, callExpr.lhs->text);
                    }
                }
                else if(callExpr.lhs->kind == ExprKind::ScopeAccess && callExpr.lhs->scopeChain.size() == 2u){
                    if(const ClassDecl* scopeCls = symbols.findClass(symbols.resolveBaseTypeName(callExpr.lhs->scopeChain[0]))){
                        callee = symbols.findClassMethod(*scopeCls, callExpr.lhs->scopeChain[1], &argCount);
                        if(!callee)
                            callee = symbols.findClassMethod(*scopeCls, callExpr.lhs->scopeChain[1]);
                    }
                }
            }
            if(callee && !callee->isExtern && !callee->isSlangExtern && callee->hasBody
                && uniformReturnFields.find({ callee, 0u, expr.text }) != uniformReturnFields.end())
            {
                return true;
            }
        }
        return false;
    }

    case ExprKind::Index:{
        if(!expr.lhs || !expr.rhs)
            return false;
        const GpuHandleKind::Enum recvKind = resolveGpuKindForExpr(*expr.lhs);
        if(recvKind != GpuHandleKind::None){
            if(recvKind != GpuHandleKind::Buffer)
                return false;
            const auto isProvenReadOnlyGpuBuffer = [&](const Expr& target)noexcept -> b8{
                if(target.isReadOnlyGpuView)
                    return true;
                if(target.kind == ExprKind::Identifier && !target.isBuiltinConstant){
                    if(target.resolvedLocalDecl)
                        return target.resolvedLocalDecl->isConst;
                    if(activeMethod){
                        for(const ParamDecl& p : activeMethod->params){
                            if(p.name == target.text)
                                return p.mode == ParamPassingMode::Const || p.mode == ParamPassingMode::None;
                        }
                    }
                    return false;
                }
                if(target.kind == ExprKind::ThisMember && ownerClass){
                    const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, target.text);
                    return field && field->isConst;
                }
                if(target.kind == ExprKind::MemberAccess && target.lhs){
                    const ClassDecl* cls = (target.lhs->kind == ExprKind::ThisMember && target.lhs->text.empty())
                        ? ownerClass
                        : resolveClassForExpr(*target.lhs);
                    const FieldDecl* field = cls ? SymbolTable::FindClassField(*cls, target.text) : nullptr;
                    return field && field->isConst;
                }
                if(target.kind == ExprKind::Call && target.lhs && !target.isFuncInvocation && !target.isGpuLoadMaterial() && !target.isGpuDispatchInterface()){
                    if(target.lhs->kind == ExprKind::Identifier && !target.isUserCallableCall){
                        const MStringView baseCallee = symbols.resolveBaseTypeName(target.lhs->text);
                        if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee) == GpuHandleKind::Buffer)
                            return true;
                    }
                    const MethodDecl* callee = target.resolvedCallee;
                    if(!callee && !target.isBuiltinCall){
                        const usize argCount = target.arguments.size();
                        if(target.isUserCallableCall && target.lhs->kind == ExprKind::Identifier){
                            callee = symbols.findFreeFunction(target.lhs->text, &argCount);
                            if(!callee)
                                callee = symbols.findFreeFunction(target.lhs->text);
                        }
                        else if(target.lhs->kind == ExprKind::ThisMember && ownerClass){
                            callee = symbols.findClassMethod(*ownerClass, target.lhs->text, &argCount);
                            if(!callee)
                                callee = symbols.findClassMethod(*ownerClass, target.lhs->text);
                        }
                        else if(target.lhs->kind == ExprKind::MemberAccess && target.lhs->lhs){
                            if(const ClassDecl* recvCls = resolveClassForExpr(*target.lhs->lhs)){
                                callee = symbols.findClassMethod(*recvCls, target.lhs->text, &argCount);
                                if(!callee)
                                    callee = symbols.findClassMethod(*recvCls, target.lhs->text);
                            }
                        }
                        else if(target.lhs->kind == ExprKind::ScopeAccess && target.lhs->scopeChain.size() == 2u){
                            if(const ClassDecl* scopeCls = symbols.findClass(symbols.resolveBaseTypeName(target.lhs->scopeChain[0]))){
                                callee = symbols.findClassMethod(*scopeCls, target.lhs->scopeChain[1], &argCount);
                                if(!callee)
                                    callee = symbols.findClassMethod(*scopeCls, target.lhs->scopeChain[1]);
                            }
                        }
                    }
                    if(callee && !callee->isExtern && !callee->isSlangExtern && callee->returnType && callee->returnType->refMode != ParamPassingMode::Mut){
                        const TypeRef* unw = symbols.unwrapTypeAlias(callee->returnType);
                        const TypeRef* eff = unw ? unw : callee->returnType;
                        if(BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(eff->name)) == GpuHandleKind::Buffer)
                            return true;
                    }
                }
                return false;
            };
            if(!isProvenReadOnlyGpuBuffer(*expr.lhs))
                return false;
        }
        return isExprUniform(*expr.lhs, activeMethod, ownerClass, symbols, typeEmitter)
            && isExprUniform(*expr.rhs, activeMethod, ownerClass, symbols, typeEmitter);
    }

    case ExprKind::Unary:
        return expr.op != TokenType::PlusPlus
            && expr.op != TokenType::MinusMinus
            && expr.lhs
            && isExprUniform(*expr.lhs, activeMethod, ownerClass, symbols, typeEmitter);

    case ExprKind::Binary:
        return !OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op)
            && expr.lhs
            && expr.rhs
            && isExprUniform(*expr.lhs, activeMethod, ownerClass, symbols, typeEmitter)
            && isExprUniform(*expr.rhs, activeMethod, ownerClass, symbols, typeEmitter);

    case ExprKind::Cast:
    case ExprKind::BitCast:
        return expr.lhs && isExprUniform(*expr.lhs, activeMethod, ownerClass, symbols, typeEmitter);

    case ExprKind::Call:{
        if(!expr.lhs)
            return false;
        if(expr.isFuncInvocation || expr.isGpuLoadMaterial() || expr.isGpuDispatchInterface())
            return false;

        if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const GpuHandleKind::Enum recvKind = resolveGpuKindForExpr(*expr.lhs->lhs);
            if(recvKind != GpuHandleKind::None){
                if(!isExprUniform(*expr.lhs->lhs, activeMethod, ownerClass, symbols, typeEmitter))
                    return false;
                const MStringView mName = expr.lhs->text;
                if(recvKind == GpuHandleKind::Constant)
                    return mName == "load" || mName == "loadUniform";
                if(recvKind == GpuHandleKind::RawBuffer){
                    if(mName == "sizeBytes" || mName == "sizeBytesUniform" || mName == "valid")
                        return expr.arguments.empty();
                    if(mName == "load" || mName == "loadUniform"
                        || mName == "loadU32" || mName == "loadU32x2" || mName == "loadU32x3" || mName == "loadU32x4")
                        return allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
                    return false;
                }
                if(recvKind == GpuHandleKind::RWRawBuffer)
                    return (mName == "sizeBytes" || mName == "sizeBytesUniform" || mName == "valid") && expr.arguments.empty();
                if(recvKind == GpuHandleKind::Buffer || recvKind == GpuHandleKind::Span){
                    if(mName == "valid" || mName == "size" || mName == "byteSize" || mName == "empty")
                        return expr.arguments.empty();
                    if(mName == "subspan")
                        return allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
                    return false;
                }
                if(recvKind == GpuHandleKind::Texture1D || recvKind == GpuHandleKind::Texture2D
                    || recvKind == GpuHandleKind::Texture3D || recvKind == GpuHandleKind::Texture2DArray
                    || recvKind == GpuHandleKind::TextureCube || recvKind == GpuHandleKind::TextureCubeArray
                    || recvKind == GpuHandleKind::Texture2DMS
                    || recvKind == GpuHandleKind::RWTexture1D || recvKind == GpuHandleKind::RWTexture2D
                    || recvKind == GpuHandleKind::RWTexture3D || recvKind == GpuHandleKind::RWTexture2DArray)
                {
                    if(mName == "valid")
                        return expr.arguments.empty();
                    if(mName == "getDimensions" || mName == "getDimensionsUniform")
                        return allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
                    return false;
                }
                if(recvKind == GpuHandleKind::Sampler || recvKind == GpuHandleKind::SamplerComparison)
                    return mName == "valid" && expr.arguments.empty();
                if(recvKind == GpuHandleKind::AccelStruct)
                    return (mName == "valid" || mName == "get" || mName == "getUniform") && expr.arguments.empty();
                return false;
            }
        }

        if(expr.isBuiltinCall && expr.lhs->kind == ExprKind::Identifier){
            const MStringView fnName = expr.lhs->text;
            const b8 isPureBuiltin =
                fnName == "Min" || fnName == "Max" || fnName == "Clamp" || fnName == "Saturate"
                || fnName == "Abs" || fnName == "Floor" || fnName == "Ceil" || fnName == "Round"
                || fnName == "Truncate" || fnName == "Trunc" || fnName == "Frac"
                || fnName == "Sqrt" || fnName == "Rsqrt" || fnName == "Rcp"
                || fnName == "Lerp" || fnName == "Select" || fnName == "SmoothStep" || fnName == "Step" || fnName == "Sign"
                || fnName == "Dot" || fnName == "Cross" || fnName == "Length" || fnName == "LengthSq" || fnName == "Normalize"
                || fnName == "Sin" || fnName == "Cos" || fnName == "Tan" || fnName == "Asin" || fnName == "Acos"
                || fnName == "Atan" || fnName == "Atan2" || fnName == "Sinh" || fnName == "Cosh" || fnName == "Tanh"
                || fnName == "Pow" || fnName == "Exp" || fnName == "Exp2" || fnName == "Log" || fnName == "Log2"
                || fnName == "FMod" || fnName == "Fma" || fnName == "Mad" || fnName == "Radians" || fnName == "Degrees"
                || fnName == "Reflect" || fnName == "Refract" || fnName == "LdExp"
                || fnName == "IsFinite" || fnName == "IsNaN" || fnName == "IsInf"
                || fnName == "AsUInt" || fnName == "AsInt" || fnName == "AsFloat" || fnName == "F16ToF32" || fnName == "F32ToF16"
                || fnName == "DivideUp" || fnName == "AlignUp" || fnName == "FloorLog2"
                || fnName == "LowestSetBit" || fnName == "CountTrailingZeros" || fnName == "CountSetBits" || fnName == "ReverseBits"
                || fnName == "Mul" || fnName == "Transpose" || fnName == "Determinant"
                || fnName == "MatrixInverse" || fnName == "MatrixDeterminant" || fnName == "MatrixDoubleDeterminant" || fnName == "MatrixIdentity"
                || fnName == "All" || fnName == "Any" || fnName == "GpuGroupId" || fnName == "GpuGroupId3";
            return isPureBuiltin && allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
        }

        if(expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall){
            const MStringView baseCallee = symbols.resolveBaseTypeName(expr.lhs->text);
            if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee) != GpuHandleKind::None
                || !SlangSemantics::MapBuiltinValueType(baseCallee).empty()
                || baseCallee == "Array"
                || baseCallee == "Optional")
            {
                return allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
            }
            if(typeEmitter.findActiveTemplateArg(expr.lhs->text))
                return allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
            if(const ClassDecl* cls = symbols.findClass(baseCallee); cls && !expr.resolvedCallee){
                return !cls->isExtern && allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size()));
            }
        }

        const MethodDecl* callee = expr.resolvedCallee;
        if(!callee && !expr.isBuiltinCall){
            const usize argCount = expr.arguments.size();
            if(expr.isUserCallableCall && expr.lhs->kind == ExprKind::Identifier){
                callee = symbols.findFreeFunction(expr.lhs->text, &argCount);
                if(!callee)
                    callee = symbols.findFreeFunction(expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::ThisMember && ownerClass){
                callee = symbols.findClassMethod(*ownerClass, expr.lhs->text, &argCount);
                if(!callee)
                    callee = symbols.findClassMethod(*ownerClass, expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
                if(const ClassDecl* cls = resolveClassForExpr(*expr.lhs->lhs)){
                    callee = symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                    if(!callee)
                        callee = symbols.findClassMethod(*cls, expr.lhs->text);
                }
            }
            else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
                if(const ClassDecl* cls = symbols.findClass(symbols.resolveBaseTypeName(expr.lhs->scopeChain[0]))){
                    callee = symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
                    if(!callee)
                        callee = symbols.findClassMethod(*cls, expr.lhs->scopeChain[1]);
                }
            }
        }
        if(callee && !callee->isExtern && !callee->isSlangExtern && callee->hasBody){
            if(returnsUniform.find(callee) != returnsUniform.end())
                return true;
            if(returnsUniformIfArgsUniform.find(callee) != returnsUniformIfArgsUniform.end()){
                if(!allArgsUniform(Span<const Expr* const>(expr.arguments.data(), expr.arguments.size())))
                    return false;
                if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && !isExprUniform(*expr.lhs->lhs, activeMethod, ownerClass, symbols, typeEmitter))
                    return false;
                return true;
            }
            return false;
        }
        return false;
    }

    default:
        return false;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

