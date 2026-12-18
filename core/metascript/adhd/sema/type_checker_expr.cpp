// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "binary_expression_checker.h"
#include "borrow_lifetime_analyzer.h"
#include "concrete_type_analyzer.h"
#include "const_eval.h"
#include "lambda_capture_analyzer.h"
#include "lambda_expression_checker.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TypeChecker::checkExpr(const b8 isMutationTarget, ClassDecl* ownerClass, const Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors){
    return checkExprImpl(isMutationTarget, false, ownerClass, scope, method, expr, errors);
}

b8 TypeChecker::checkCallTargetExpr(ClassDecl* ownerClass, const Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors){
    return checkExprImpl(false, true, ownerClass, scope, method, expr, errors);
}

b8 TypeChecker::checkExprImpl(const b8 isMutationTarget, const b8 isCallTarget, ClassDecl* ownerClass, const Span<ScopedVarInfo> scope, MethodDecl& method, Expr& expr, MVector<ParseError>& errors){
    expr.semanticChecked = false;
    expr.hasCachedTypeRef = false;
    b8 ok = true;
    b8 isMethodAccess = false;

    switch(expr.kind){
    case ExprKind::IntegerLiteral:
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
    case ExprKind::BoolLiteral:
    case ExprKind::StringLiteral:{
        if(isMutationTarget){
            reportError(errors, expr.span, "cannot pass literal or temporary to a 'mut' target");
            ok = false;
        }
        break;
    }
    case ExprKind::Identifier:{
        const ScopedVarInfo* local = FindScopedVar(scope, expr.text);
        expr.resolvedLocalDecl = local ? local->declStmt : nullptr;
        const Stmt* globalConstDecl = (!local && !HasConstValueTemplateParam(ownerClass, &method, expr.text))
            ? m_symbols.findGlobalConstant(expr.text)
            : nullptr;
        if(globalConstDecl){
            expr.isNamespaceScopedSymbol = true;
            expr.resolvedCppNamespace = globalConstDecl->cppNamespace;
            expr.resolvedCppExportName = globalConstDecl->cppExportName;
            recordRequiredHeader(globalConstDecl->requiredHeader);
            if(globalConstDecl->varType)
                recordBuiltinTypeHeader(globalConstDecl->varType->name);
        }
        const ShaderGlobalDecl* shaderGlobalDecl = !local ? m_symbols.findShaderGlobal(expr.text) : nullptr;
        if(shaderGlobalDecl){
            expr.isNamespaceScopedSymbol = true;
            expr.resolvedCppNamespace = shaderGlobalDecl->cppNamespace;
            if(shaderGlobalDecl->type)
                recordBuiltinTypeHeader(shaderGlobalDecl->type->name);
        }
        const BuiltinGlobalConstantInfo* builtinConst = (!local && !globalConstDecl && !shaderGlobalDecl && !HasConstValueTemplateParam(ownerClass, &method, expr.text))
            ? FindBuiltinGlobalConstant(expr.text)
            : nullptr;
        expr.isBuiltinConstant = (builtinConst != nullptr);
        if(builtinConst){
            recordRequiredHeader(builtinConst->requiredHeader);
            recordBuiltinTypeHeader(builtinConst->adhdTypeName);
        }
        if(local){
            const ParamPassingMode::Enum resolvedLocalRefMode = m_symbols.resolveRefMode(local->type);
            if(((!local->isParam && local->mode != ParamPassingMode::None) || resolvedLocalRefMode != ParamPassingMode::None) && !m_symbols.isMutableGenericBorrowView(local->type))
                expr.derefNotNull = true;

            if(isMutationTarget){
                if(local->mode == ParamPassingMode::Const || (local->isParam && resolvedLocalRefMode == ParamPassingMode::Const)){
                    reportError(errors, expr.span, "cannot mutate 'const' parameter or read-only borrow");
                    ok = false;
                }
                else if(local->isConst){
                    reportError(errors, expr.span, "cannot mutate 'const' variable");
                    ok = false;
                }
                else if(m_parallelDepth > 0u && local->declaredParallelDepth < m_parallelDepth){
                    if(m_symbols.isNonThreadSafeContainer(resolveScopedVarBaseType(*local))){
                        reportError(errors, expr.span, "shared 'mut' access to non-thread-safe container inside 'parallel' or 'parallel_for' is prohibited; use Parallel* containers or disjoint element indexing");
                        ok = false;
                    }
                }
            }
        }
        else{
            b8 reportedUnqualifiedMember = false;
            if(ownerClass && (SymbolTable::FindClassField(*ownerClass, expr.text) || m_symbols.findClassMethod(*ownerClass, expr.text))){
                reportError(errors, expr.span, "class member must be accessed explicitly via 'this.member' in adhd");
                ok = false;
                reportedUnqualifiedMember = true;
            }
            if(!reportedUnqualifiedMember && isMutationTarget){
                if(shaderGlobalDecl){
                }
                else if(m_symbols.findGlobalConstant(expr.text) || HasConstValueTemplateParam(ownerClass, &method, expr.text)){
                    reportError(errors, expr.span, "cannot mutate 'const' variable");
                    ok = false;
                }
                else{
                    reportError(errors, expr.span, "cannot mutate non-variable identifier");
                    ok = false;
                }
            }
        }
        break;
    }
    case ExprKind::ThisMember:{
        if(!validateThisAccess(ownerClass, expr.span, scope, errors)){
            ok = false;
            if(!ownerClass)
                break;
        }
        const b8 isConstThis = isThisConstInScope(method, scope);
        if(expr.text.empty()){
            if(isMutationTarget && isConstThis){
                reportError(errors, expr.span, "cannot mutate 'this' inside a 'const' method or 'const this' lambda");
                ok = false;
            }
            break;
        }
        const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, expr.text);
        const MethodDecl* memberMethod = m_symbols.findClassMethod(*ownerClass, expr.text);
        const b8 isInheritedBuiltinMethod = m_symbols.findInheritedBuiltinReceiverMethod(ownerClass, nullptr, expr.text) != nullptr;
        if((field && !m_symbols.canAccessMember(*ownerClass, ownerClass, field->declaringClass, field->access))
            || (memberMethod && !m_symbols.canAccessMember(*ownerClass, ownerClass, memberMethod->declaringClass, memberMethod->access))){
            reportError(errors, expr.span, "cannot access an inherited private member");
            ok = false;
        }
        if(!field && !memberMethod && !isInheritedBuiltinMethod){
            reportError(errors, expr.span, "unknown member on 'this'");
            ok = false;
            break;
        }
        isMethodAccess = !field;
        const ParamPassingMode::Enum fieldRefMode = field ? m_symbols.resolveRefMode(field->type) : ParamPassingMode::None;
        if(fieldRefMode != ParamPassingMode::None && !m_symbols.isMutableGenericBorrowView(field->type))
            expr.derefNotNull = true;

        if(isMutationTarget){
            if(isConstThis && fieldRefMode != ParamPassingMode::Mut){
                reportError(errors, expr.span, "cannot mutate 'this.member' inside a 'const' method or 'const this' lambda");
                ok = false;
            }
            else if(fieldRefMode == ParamPassingMode::Const){
                reportError(errors, expr.span, "cannot mutate 'const' reference member");
                ok = false;
            }
            else if(field && field->type && m_symbols.isNonThreadSafeContainer(m_symbols.resolveBaseTypeName(field->type->name))){
                if(m_inLambda)
                    m_activeLambdaMutatesContainer = true;
                if(m_parallelDepth > 0u){
                    reportError(errors, expr.span, "shared 'mut' access to non-thread-safe member container inside 'parallel' or 'parallel_for' is prohibited; use Parallel* containers or disjoint element indexing");
                    ok = false;
                }
            }
        }
        break;
    }
    case ExprKind::ScopeAccess:{
        if(isMutationTarget){
            reportError(errors, expr.span, "cannot mutate or pass scope-qualified constant/enumerator to a 'mut' target");
            ok = false;
        }
        if(!expr.scopeChain.empty()){
            if(KeywordSemantics::IsThisKeyword(expr.text)){
                if(!validateThisAccess(ownerClass, expr.span, scope, errors))
                    ok = false;
            }
            else if(expr.lhs && !checkExpr(false, ownerClass, scope, method, *expr.lhs, errors)){
                ok = false;
            }
            const b8 hadVarOrMemberLhs = KeywordSemantics::IsThisKeyword(expr.text) || (expr.lhs != nullptr);
            if(!hadVarOrMemberLhs && expr.scopeChain.size() >= 3u){
                const usize scSize = expr.scopeChain.size();
                const MStringView varQual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), scSize - 3u), expr.hasLeadingScope, m_arena);
                b8 varAmbiguous = false;
                const EnumDecl* variantEnum = m_symbols.findGpuVariantEnumQualified(varQual, expr.scopeChain[scSize - 3u], expr.scopeChain[scSize - 2u], &varAmbiguous);
                if(variantEnum){
                    expr.resolvedCppNamespace = variantEnum->cppNamespace;
                    recordRequiredHeader(variantEnum->requiredHeader);
                    const MStringView entryName = expr.scopeChain[scSize - 1u];
                    const EnumEntry* matchedEntry = nullptr;
                    for(const EnumEntry& entry : variantEnum->entries){
                        if(entry.name == entryName){
                            matchedEntry = &entry;
                            break;
                        }
                    }
                    if(!matchedEntry){
                        reportError(errors, expr.span, "unknown enumerator in GPU shader variant enum");
                        ok = false;
                    }
                    else if(!variantEnum->cppExportName.empty()){
                        expr.resolvedCppExportName = JoinScopedCppName(m_arena, variantEnum->cppExportName, entryName);
                    }
                    expr.text = {};
                    expr.lhs = nullptr;
                    break;
                }
                if(varAmbiguous){
                    reportError(errors, expr.span, "ambiguous GPU shader variant enum axis across namespaces; qualify with 'Namespace::'");
                    ok = false;
                    expr.text = {};
                    expr.lhs = nullptr;
                    break;
                }
            }
            const ClassDecl* accessedCls = nullptr;
            const FieldDecl* accessedField = nullptr;
            const MStringView resolvedEnumName = resolveScopeAccessEnumTypeName(ownerClass, &method, expr, scope, &accessedCls, &accessedField);
            if(accessedCls && accessedField && !m_symbols.canAccessMember(*accessedCls, ownerClass, accessedField->declaringClass, accessedField->access)){
                reportError(errors, expr.span, "cannot access 'private' or 'protected' field outside of its declaring class");
                ok = false;
            }
            if(!resolvedEnumName.empty())
                expr.scopeChain[0] = resolvedEnumName;
            expr.text = {};
            expr.lhs = nullptr;

            const EnumDecl* qualifiedEnumDecl = nullptr;
            if(!hadVarOrMemberLhs && expr.scopeChain.size() >= 2u){
                const usize scSize = expr.scopeChain.size();
                if(scSize == 2u && !expr.hasLeadingScope)
                    qualifiedEnumDecl = m_symbols.findEnum(expr.scopeChain[0]);
                else
                    qualifiedEnumDecl = m_symbols.findEnumQualified(
                        SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), scSize - 2u), expr.hasLeadingScope, m_arena),
                        expr.scopeChain[scSize - 2u]
                    );
            }
            else if(expr.scopeChain.size() >= 1u){
                qualifiedEnumDecl = m_symbols.findEnum(expr.scopeChain[0]);
            }

            if(qualifiedEnumDecl){
                const EnumDecl* const enumDecl = qualifiedEnumDecl;
                expr.resolvedCppNamespace = enumDecl->cppNamespace;
                recordRequiredHeader(enumDecl->requiredHeader);
                if(expr.scopeChain.size() < 2u){
                    reportError(errors, expr.span, "invalid enum/flag scope access; expected 'TypeName::Entry'");
                    ok = false;
                }
                else{
                    const MStringView entryName = expr.scopeChain.back();
                    const EnumEntry* matchedEntry = nullptr;
                    for(const EnumEntry& entry : enumDecl->entries){
                        if(entry.name == entryName){
                            matchedEntry = &entry;
                            break;
                        }
                    }
                    if(!matchedEntry){
                        reportError(errors, expr.span, "unknown enumerator in enum/flag scope access");
                        ok = false;
                    }
                    else if(!enumDecl->cppExportName.empty()){
                        MStringView enumScope = enumDecl->cppExportName;
                        if(!enumDecl->isDirectCppEnum)
                            enumScope = ContractSemantics::StripWrappedNwbEnumSuffix(enumScope);
                        expr.resolvedCppExportName = JoinScopedCppName(m_arena, enumScope, entryName);
                    }
                }
            }
            else if(!m_symbols.hasTypeSymbol(expr.scopeChain[0]) && FindBuiltinEnum(expr.scopeChain[0]) != nullptr){
                const BuiltinEnumInfo* builtinEnum = FindBuiltinEnum(expr.scopeChain[0]);
                recordRequiredHeader(builtinEnum->requiredHeader);
                if(expr.scopeChain.size() != 2u){
                    reportError(errors, expr.span, "invalid enum/flag scope access; expected 'TypeName::Entry'");
                    ok = false;
                }
                else if(!HasBuiltinEnumEntry(builtinEnum->adhdName, expr.scopeChain[1])){
                    if(const BuiltinGlobalConstantInfo* scopedConst = FindBuiltinScopedConstant(builtinEnum->adhdName, expr.scopeChain[1])){
                        expr.isBuiltinConstant = true;
                        recordRequiredHeader(scopedConst->requiredHeader);
                        recordBuiltinTypeHeader(scopedConst->adhdTypeName);
                    }
                    else if(const BuiltinFunctionInfo* scopedFn = FindBuiltinScopedFunction(builtinEnum->adhdName, expr.scopeChain[1])){
                        recordRequiredHeader(scopedFn->requiredHeader);
                    }
                    else{
                        reportError(errors, expr.span, "unknown enumerator in enum/flag scope access");
                        ok = false;
                    }
                }
            }
            else if(
                !hadVarOrMemberLhs
                && expr.scopeChain.size() == 2u
                && isUnshadowedTypeScopeAccess(scope, expr.scopeChain[0])
                && !m_symbols.hasTypeSymbol(expr.scopeChain[0])
                && FindBuiltinScopedConstant(expr.scopeChain[0], expr.scopeChain[1]) != nullptr
            ){
                const BuiltinGlobalConstantInfo* scopedConst = FindBuiltinScopedConstant(expr.scopeChain[0], expr.scopeChain[1]);
                expr.isBuiltinConstant = true;
                recordBuiltinTypeHeader(expr.scopeChain[0]);
                recordRequiredHeader(scopedConst->requiredHeader);
                recordBuiltinTypeHeader(scopedConst->adhdTypeName);
            }
            else if(
                !hadVarOrMemberLhs
                && expr.scopeChain.size() == 2u
                && isUnshadowedTypeScopeAccess(scope, expr.scopeChain[0])
                && !m_symbols.hasTypeSymbol(expr.scopeChain[0])
                && FindBuiltinScopedFunction(expr.scopeChain[0], expr.scopeChain[1]) != nullptr
            ){
                const BuiltinFunctionInfo* scopedFn = FindBuiltinScopedFunction(expr.scopeChain[0], expr.scopeChain[1]);
                recordBuiltinTypeHeader(expr.scopeChain[0]);
                recordRequiredHeader(scopedFn->requiredHeader);
            }
            else if(
                !hadVarOrMemberLhs
                && expr.scopeChain.size() == 2u
                && !m_symbols.resolveRoleScopeMemberType(expr.scopeChain[0], expr.scopeChain[1], true).empty()
            ){
                expr.resolvedCppNamespace = m_symbols.findTypeNamespace(expr.scopeChain[0]);
            }
            else if(
                const GpuVariantTargetInfo* vt = (!hadVarOrMemberLhs && expr.scopeChain.size() >= 2u
                    && (expr.scopeChain.size() > 2u || expr.hasLeadingScope || isUnshadowedTypeScopeAccess(scope, expr.scopeChain[0])))
                    ? m_symbols.findGpuVariantTargetQualified(
                        SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), expr.scopeChain.size() - 2u), expr.hasLeadingScope, m_arena),
                        expr.scopeChain[expr.scopeChain.size() - 2u])
                    : nullptr;
                vt && (
                    expr.scopeChain.back() == "VariantName"
                    || m_symbols.findGpuVariantStage(*vt, expr.scopeChain.back()) != nullptr
                )
            ){
                const MStringView memberName = expr.scopeChain.back();
                recordRequiredHeader(vt->requiredHeader);
                expr.resolvedCppNamespace = vt->cppNamespace;
                expr.resolvedCppExportName = JoinScopedCppName(m_arena, vt->cppStructQualName, memberName);
                if(memberName == "VariantName"){
                    if(vt->sortedAxisEnums.empty()){
                        reportError(errors, expr.span, "GPU shader target does not declare any '[shader_define]' variant axes");
                        ok = false;
                    }
                    else if(vt->overflow){
                        recordBuiltinTypeHeader("GpuVariantString");
                    }
                }
                else if(const GpuVariantStageInfo* st = m_symbols.findGpuVariantStage(*vt, memberName); st && st->overflow){
                    recordBuiltinTypeHeader("GpuVariantString");
                }
            }
            else if(
                const ClassDecl* scopedTypeCls = (!hadVarOrMemberLhs && expr.scopeChain.size() >= 2u
                    && (expr.scopeChain.size() > 2u || expr.hasLeadingScope || isUnshadowedTypeScopeAccess(scope, expr.scopeChain[0])))
                    ? m_symbols.findClassQualified(
                        SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), expr.scopeChain.size() - 2u), expr.hasLeadingScope, m_arena),
                        JoinScopedCppName(m_arena, expr.scopeChain[expr.scopeChain.size() - 2u], expr.scopeChain.back()))
                    : nullptr;
                scopedTypeCls != nullptr
            ){
                recordRequiredHeader(scopedTypeCls->requiredHeader);
                expr.resolvedCppNamespace = scopedTypeCls->cppNamespace;
                expr.resolvedExportClass = scopedTypeCls;
                if(!scopedTypeCls->cppExportName.empty())
                    expr.resolvedCppExportName = scopedTypeCls->cppExportName;
            }
            else if(
                const ClassDecl* staticCls = (!hadVarOrMemberLhs && expr.scopeChain.size() >= 2u
                    && (expr.scopeChain.size() > 2u || expr.hasLeadingScope || isUnshadowedTypeScopeAccess(scope, expr.scopeChain[0])))
                    ? m_symbols.findClassQualified(
                        SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), expr.scopeChain.size() - 2u), expr.hasLeadingScope, m_arena),
                        expr.scopeChain.size() == 2u && !expr.hasLeadingScope ? m_symbols.resolveBaseTypeName(expr.scopeChain[0]) : expr.scopeChain[expr.scopeChain.size() - 2u])
                    : nullptr;
                staticCls && (
                    [&]()noexcept{
                        if(const FieldDecl* sf = SymbolTable::FindClassField(*staticCls, expr.scopeChain.back()); sf && sf->isStatic)
                            return true;
                        return m_symbols.findClassMethod(*staticCls, expr.scopeChain.back(), nullptr, false, false, {}, {}, true) != nullptr;
                    }()
                )
            ){
                recordRequiredHeader(staticCls->requiredHeader);
                expr.resolvedCppNamespace = staticCls->cppNamespace;
                if(const FieldDecl* staticField = SymbolTable::FindClassField(*staticCls, expr.scopeChain.back()); staticField && staticField->isStatic){
                    if(!m_symbols.canAccessMember(*staticCls, ownerClass, staticField->declaringClass, staticField->access)){
                        reportError(errors, expr.span, "cannot access 'private' or 'protected' field outside of its declaring class");
                        ok = false;
                    }
                    if(staticField->type)
                        recordBuiltinTypeHeader(staticField->type->name);
                    if(!staticCls->cppExportName.empty())
                        expr.resolvedCppExportName = JoinScopedCppName(m_arena, staticCls->cppExportName, staticField->name);
                    else if(expr.scopeChain.size() > 2u || expr.hasLeadingScope){
                        const MStringView effNs = staticCls->isImported ? staticCls->cppNamespace : m_symbols.unitCppNamespace();
                        MString fq(m_arena);
                        if(!effNs.empty()){
                            fq.append("::");
                            fq.append(effNs.data(), effNs.size());
                            fq.append("::");
                        }
                        fq.append(staticCls->name.data(), staticCls->name.size());
                        fq.append("::");
                        fq.append(staticField->name.data(), staticField->name.size());
                        expr.resolvedCppExportName = InternArenaString(m_arena, MStringView(fq.data(), fq.size()));
                    }
                }
            }
            else if(
                const Stmt* scopedConst = (!hadVarOrMemberLhs && expr.scopeChain.size() >= 2u)
                    ? m_symbols.findGlobalConstantQualified(
                        SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), expr.scopeChain.size() - 1u), expr.hasLeadingScope, m_arena),
                        expr.scopeChain.back())
                    : nullptr;
                scopedConst != nullptr
            ){
                recordRequiredHeader(scopedConst->requiredHeader);
                expr.resolvedCppNamespace = scopedConst->cppNamespace;
                if(!scopedConst->cppExportName.empty())
                    expr.resolvedCppExportName = scopedConst->cppExportName;
            }
            else{
                reportError(errors, expr.span, "invalid scope resolution '::'; only 'enum' and 'flag' types and variables support '::' access in adhd");
                ok = false;
            }
        }
        break;
    }
    case ExprKind::MemberAccess:{
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && isUnshadowedTypeScopeAccess(scope, expr.lhs->text)){
            const MStringView resolvedBaseType = m_symbols.resolveBaseTypeName(expr.lhs->text);
            const TemplateParamDecl* const scalarTp = FindTemplateParam(ownerClass, &method, expr.lhs->text);
            const b8 isDeferredScalarLimit = scalarTp && canDeferTemplateOperator(ownerClass, method, *scalarTp);
            if((BuiltinTypeSemantics::IsNumericScalarType(resolvedBaseType) || isDeferredScalarLimit)
                && expr.lhs->callTemplateArgs.empty()
                && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text)){
                if(isMutationTarget){
                    reportError(errors, expr.span, "cannot mutate a scalar type limit constant");
                    ok = false;
                }
                break;
            }
            if(m_symbols.hasTypeSymbol(resolvedBaseType) || BuiltinTypeSemantics::IsBuiltinTypeName(resolvedBaseType)){
                reportError(errors, expr.span, "cannot use '.' member access on a type name; use 'TypeName::Entry' for enum/flag values or an instance variable");
                ok = false;
                break;
            }
        }
        const b8 writesThroughBorrow = isMutationTarget
            && m_symbols.resolveRefMode(inferExprTypeRef(ownerClass, &method, expr, scope)) == ParamPassingMode::Mut;
        if(expr.lhs && expr.lhs->kind == ExprKind::Call && expr.lhs->lhs && expr.lhs->lhs->kind == ExprKind::Identifier && expr.lhs->lhs->text == "GpuDispatchInterface"){
            reportError(errors, expr.span, "'GpuDispatchInterface<IInterface>(dispatchId, fallback).method' must be invoked as a method call");
            return false;
        }
        if(expr.lhs && !checkExpr(isMutationTarget && !writesThroughBorrow, ownerClass, scope, method, *expr.lhs, errors))
            ok = false;

        if(expr.lhs){
            if(expr.lhs->derefNotNull){
                expr.lhs->derefNotNull = false;
                expr.isPointerMemberAccess = true;
            }
            const TypeRef* lhsTypeRef = nullptr;
            const MStringView baseType = inferExprBaseType(ownerClass, &method, *expr.lhs, scope, &lhsTypeRef);
            if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseType)){
                b8 isSwizzlePattern = false;
                b8 validLanes = true;
                const u32 width = expr.lhs->isSwizzle ? static_cast<u32>(expr.lhs->text.size()) : simdInfo->lanes;
                if(CheckSwizzlePattern(expr.text, width, isSwizzlePattern, validLanes) && isSwizzlePattern){
                    if(!validLanes){
                        reportError(errors, expr.span, "invalid SIMD swizzle component for vector width or mixed xyzw/rgba set");
                        ok = false;
                    }
                    else if(expr.text.size() > 1u && simdInfo->isMixed){
                        reportError(errors, expr.span, "multi-lane SIMD swizzling is not supported on mixed float/integer vector types");
                        ok = false;
                    }
                    else if(expr.text.size() > 1u && !SymbolTable::IsSimdRegisterVectorType(baseType)){
                        reportError(errors, expr.span, "multi-lane SIMD swizzling requires 'VectorHalf', 'VectorSingle' or 'VectorDouble'. Memory-layout vector types only support single-lane access");
                        ok = false;
                    }
                    else if(expr.isMutArg && SymbolTable::IsSimdRegisterVectorType(baseType)){
                        reportError(errors, expr.span, "cannot pass a SIMD lane or swizzle to a 'mut' parameter. Use a temporary variable");
                        ok = false;
                    }
                    else{
                        if(expr.lhs->isSwizzle){
                            Array<MChar, 4> composed{};
                            for(usize i = 0u; i < expr.text.size(); ++i){
                                u32 lane = 0u;
                                if(!TryMapSwizzleCharToLane(expr.text[i], lane))
                                    return false;
                                composed[i] = expr.lhs->text[lane];
                            }
                            expr.text = InternArenaString(m_arena, MStringView(composed.data(), expr.text.size()));
                            expr.lhs = expr.lhs->lhs;
                        }
                        expr.isSwizzle = expr.text.size() > 1u;
                        if(isMutationTarget && expr.isSwizzle){
                            for(usize i = 0u; i < expr.text.size(); ++i){
                                if(expr.text.find(expr.text[i]) != i){
                                    reportError(errors, expr.span, "SIMD swizzle assignment requires distinct destination lanes");
                                    ok = false;
                                    break;
                                }
                            }
                        }
                    }
                }
                else if(SymbolTable::IsSimdRegisterVectorType(baseType)){
                    reportError(errors, expr.span, "invalid SIMD swizzle component, expected one to four xyzw or rgba lanes");
                    ok = false;
                }
            }
            else if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(baseType)){
                b8 isSwizzlePattern = false;
                b8 validLanes = true;
                if(!CheckSwizzlePattern(expr.text, unalignedInfo->lanes, isSwizzlePattern, validLanes) || !isSwizzlePattern || !validLanes || expr.text.size() != 1u){
                    reportError(errors, expr.span, "invalid component access on unaligned vector type; only .x/.y/.z/.w or .r/.g/.b/.a within vector width is supported");
                    ok = false;
                }
            }
            else if(const ClassDecl* foundCls = (!lhsTypeRef || lhsTypeRef->nestedMemberName.empty()) ? m_symbols.findClass(baseType) : m_symbols.findClassForTypeRef(*lhsTypeRef);
                foundCls || (baseType == "ConstantBuffer" && lhsTypeRef && !lhsTypeRef->templateArgs.empty() && lhsTypeRef->templateArgs[0].type)){
                const TypeRef* effectiveLhsTypeRef = lhsTypeRef;
                const ClassDecl* targetCls = foundCls;
                if(!targetCls && lhsTypeRef && !lhsTypeRef->templateArgs.empty() && lhsTypeRef->templateArgs[0].type){
                    const TypeRef* innerType = m_symbols.unwrapTypeAlias(lhsTypeRef->templateArgs[0].type);
                    if(innerType){
                        targetCls = m_symbols.findClass(m_symbols.resolveBaseTypeName(innerType->name));
                        effectiveLhsTypeRef = innerType;
                    }
                }
                if(!targetCls){
                    reportError(errors, expr.span, "unknown member on class");
                    ok = false;
                    break;
                }
                const FieldDecl* field = SymbolTable::FindClassField(*targetCls, expr.text);
                const MethodDecl* memberMethod = m_symbols.findClassMethod(*targetCls, expr.text);
                const b8 isInheritedBuiltinMethod = m_symbols.findInheritedBuiltinReceiverMethod(targetCls, nullptr, expr.text) != nullptr;
                if(!field && !memberMethod && !isInheritedBuiltinMethod){
                    reportError(errors, expr.span, "unknown member on class");
                    ok = false;
                }
                else if(!field)
                    isMethodAccess = true;
                else if(!memberMethod){
                    if(!m_symbols.canAccessMember(*targetCls, ownerClass, field->declaringClass, field->access)){
                        reportError(errors, expr.span, "cannot access 'private' or 'protected' field outside of its declaring class");
                        ok = false;
                    }
                    const TypeRef* ft = m_symbols.substituteTypeParams(field->type, targetCls->templateParams, effectiveLhsTypeRef);
                    const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(ft);
                    if(fieldRefMode != ParamPassingMode::None && !m_symbols.isMutableGenericBorrowView(ft))
                        expr.derefNotNull = true;
                    if(isMutationTarget && fieldRefMode == ParamPassingMode::Const){
                        reportError(errors, expr.span, "cannot mutate 'const' reference member");
                        ok = false;
                    }
                    else if(isMutationTarget && m_parallelDepth > 0u && ft && m_symbols.isNonThreadSafeContainer(m_symbols.resolveBaseTypeName(ft->name))){
                        if(!isTaskLocalIdentifierExpr(*expr.lhs, scope)){
                            reportError(errors, expr.span, "shared 'mut' access to non-thread-safe member container inside 'parallel' or 'parallel_for' is prohibited; use Parallel* containers or disjoint element indexing");
                            ok = false;
                        }
                    }
                }
            }
            else if(const InterfaceDecl* iface = m_symbols.findInterface(baseType)){
                if(!isCallTarget && lhsTypeRef)
                    isMethodAccess = m_symbols.findInterfaceMethod(*lhsTypeRef, expr.text) || m_symbols.findInheritedBuiltinReceiverMethod(nullptr, iface, expr.text);
            }
            else if(!m_symbols.hasTypeSymbol(baseType)){
                if(const BuiltinFieldInfo* bf = FindBuiltinField(baseType, expr.text)){
                    recordBuiltinTypeHeader(bf->fieldTypeName);
                    recordBuiltinTypeHeader(bf->elemTypeName);
                }
                else if(!isCallTarget && !FindTemplateParam(ownerClass, &method, baseType)){
                    isMethodAccess = FindBuiltinReceiverMethod(baseType, expr.text)
                        || (FindBuiltinMemberMethod(expr.text) && (IsReflectedLinearContainerType(baseType) || IsReflectedMapContainerType(baseType)
                            || IsOptionalOrExpectedGenericType(baseType) || IsStringLikeType(baseType)));
                }
            }
        }
        break;
    }
    case ExprKind::Index:{
        const u32 savedParallelDepth = m_parallelDepth;
        const TypeRef* indexedElemType = inferExprTypeRef(ownerClass, &method, expr, scope);
        const ParamPassingMode::Enum elemRefMode = m_symbols.resolveRefMode(indexedElemType);
        b8 lhsNeedsMut = isMutationTarget && elemRefMode != ParamPassingMode::Mut;
        b8 rhsNeedsMut = false;
        const TypeRef* containerTypeRef = nullptr;
        const MStringView lhsBaseType = expr.lhs
            ? inferExprBaseType(ownerClass, &method, *expr.lhs, scope, &containerTypeRef)
            : MStringView{};
        expr.isGpuHandleIndex = BuiltinTypeSemantics::IsGpuIndexableHandleKind(BuiltinTypeSemantics::ClassifyGpuHandleType(lhsBaseType));
        const BuiltinGenericTypeInfo* genericInfo = m_symbols.hasTypeSymbol(lhsBaseType) ? nullptr : FindBuiltinGenericType(lhsBaseType);
        const BuiltinReceiverMethodInfo* builtinOpIdx = m_symbols.hasTypeSymbol(lhsBaseType) ? nullptr : FindBuiltinReceiverMethod(lhsBaseType, OperatorSemantics::s_SubscriptSymbol);
        if(builtinOpIdx)
            recordBuiltinTypeHeader(builtinOpIdx->returnTypeName);
        if(!(genericInfo && genericInfo->isReflectedMap && genericInfo->isNonThreadSafeContainer))
            m_parallelDepth = 0u;
        u32 vecIdxLanes = 0u;
        if(const BuiltinSimdVectorInfo* simdVecInfo = FindBuiltinSimdVectorType(lhsBaseType); simdVecInfo && simdVecInfo->isMixed){
            reportError(errors, expr.span, "dynamic indexing '[]' is not supported on mixed float/integer SIMD vector types; use explicit .x/.y/.z/.w lane access");
            ok = false;
        }
        else if(SymbolTable::IsSimdMatrixType(lhsBaseType))
            expr.isMatrixRowIndex = true;
        else if(SymbolTable::IsSimdStorageOrUnalignedVectorType(lhsBaseType, vecIdxLanes))
            expr.isVectorRawIndex = true;
        else if(SymbolTable::IsSimdRegisterVectorType(lhsBaseType) && expr.isMutArg){
            reportError(errors, expr.span, "cannot pass an indexed lane of 'VectorSingle' or 'VectorDouble' to a 'mut' parameter");
            ok = false;
        }
        const b8 recvIsConst = expr.lhs ? isReceiverConst(ownerClass, method, *expr.lhs, scope) : false;
        const ClassDecl* opDeclCls = nullptr;
        expr.resolvedCallee = resolveCustomOperator(ownerClass, &method, containerTypeRef, lhsBaseType, OperatorSemantics::s_SubscriptSymbol, 1u, recvIsConst, &opDeclCls);
        const MethodDecl* customOpIdx = expr.resolvedCallee;
        if(!customOpIdx){
            if(opDeclCls || m_symbols.findInterface(lhsBaseType)){
                reportError(errors, expr.span, "indexing custom class, interface, or template parameter requires 'operator[]' to be defined");
                ok = false;
            }
            else if(const TemplateParamDecl* lhsTp = FindTemplateParam(ownerClass, &method, lhsBaseType)){
                if(!canDeferTemplateOperator(ownerClass, method, *lhsTp)){
                    reportError(errors, expr.span, "indexing custom class, interface, or template parameter requires 'operator[]' to be defined");
                    ok = false;
                }
            }
            else if(!lhsBaseType.empty() && ConcreteTypeAnalyzer(m_symbols).isKnownConcreteTypeName(lhsBaseType)){
                const b8 isBuiltinIndexable = builtinOpIdx != nullptr
                    || (genericInfo && (genericInfo->isIndexableSequence || genericInfo->isReflectedMap))
                    || IsStringLikeType(lhsBaseType)
                    || SymbolTable::IsSimdType(lhsBaseType)
                    || SymbolTable::IsUnalignedVectorType(lhsBaseType);
                if(isMutationTarget && builtinOpIdx && builtinOpIdx->isMutating)
                    lhsNeedsMut = true;
                if(!isBuiltinIndexable){
                    reportError(errors, expr.span, "type does not support subscripting with 'operator[]'");
                    ok = false;
                }
            }
        }
        else if(customOpIdx){
            if(opDeclCls && !m_symbols.canAccessMember(*opDeclCls, ownerClass, customOpIdx->declaringClass, customOpIdx->access)){
                reportError(errors, expr.span, "cannot call 'private' or 'protected' operator outside of its declaring class");
                ok = false;
            }
            lhsNeedsMut = !customOpIdx->isConst;
            if(!customOpIdx->params.empty() && customOpIdx->params[0].mode == ParamPassingMode::Mut)
                rhsNeedsMut = true;
        }
        if(expr.lhs && !checkExpr(lhsNeedsMut, ownerClass, scope, method, *expr.lhs, errors))
            ok = false;
        m_parallelDepth = savedParallelDepth;
        if(ok && expr.lhs && expr.lhs->isSwizzle && expr.rhs){
            const MStringView lanes = expr.lhs->text;
            i64 index = 0;
            if(expr.rhs->kind == ExprKind::IntegerLiteral && TryEvaluateExprConstant(expr.rhs, m_symbols, index)){
                if(index < 0 || static_cast<u64>(index) >= lanes.size()){
                    reportError(errors, expr.rhs->span, "SIMD swizzle index exceeds the selected lane count");
                    return false;
                }
                u32 lane = 0u;
                if(!TryMapSwizzleCharToLane(lanes[static_cast<usize>(index)], lane))
                    return false;
                expr.rhs = MakeUnsignedLiteralExpr(m_arena, lane, expr.rhs->span, true);
            }
            else{
                const MStringView tableType = lanes.size() == 2u ? "u32x2u" : (lanes.size() == 3u ? "u32x3u" : "u32x4u");
                Expr* table = AllocateAstNode<Expr>(m_arena);
                table->kind = ExprKind::Call;
                table->span = expr.lhs->span;
                table->lhs = MakeIdentifierExpr(m_arena, tableType, table->span);
                for(const MChar component : lanes){
                    u32 lane = 0u;
                    if(!TryMapSwizzleCharToLane(component, lane))
                        return false;
                    table->arguments.push_back(MakeUnsignedLiteralExpr(m_arena, lane, table->span, true));
                }
                Expr* lookup = AllocateAstNode<Expr>(m_arena);
                lookup->kind = ExprKind::Index;
                lookup->span = expr.rhs->span;
                lookup->lhs = table;
                lookup->rhs = expr.rhs;
                expr.rhs = lookup;
            }
            expr.lhs = expr.lhs->lhs;
        }
        if(expr.rhs && !checkExpr(rhsNeedsMut, ownerClass, scope, method, *expr.rhs, errors))
            ok = false;

        if(!customOpIdx && elemRefMode != ParamPassingMode::None)
            expr.derefNotNull = true;
        if(!customOpIdx && genericInfo && genericInfo->isReflectedMap && !recvIsConst)
            expr.useAdhdMapIndex = true;
        if(!customOpIdx && IsStringLikeType(lhsBaseType)){
            if(isMutationTarget){
                if(!HasMutableStringElements(lhsBaseType)){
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
        if(isMutationTarget){
            if(expr.isGpuHandleIndex && expr.lhs && isConstGpuHandleFieldExpr(ownerClass, method, *expr.lhs, scope)){
                reportError(errors, expr.span, "cannot write through a 'const' GPU handle field");
                ok = false;
            }
            else if(expr.isGpuHandleIndex && expr.lhs && expr.lhs->kind == ExprKind::Call
                && expr.lhs->lhs && expr.lhs->lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs->text == "subspan"){
                reportError(errors, expr.span, "bind the GPU subspan to a mutable variable before writing through its index");
                ok = false;
            }
            if(elemRefMode == ParamPassingMode::Const){
                reportError(errors, expr.span, "cannot mutate 'const' parameter or read-only borrow");
                ok = false;
            }
            else if((customOpIdx && customOpIdx->returnType && elemRefMode == ParamPassingMode::None) || (builtinOpIdx && !builtinOpIdx->isMutating)){
                reportError(errors, expr.span, "cannot mutate or pass temporary rvalue return value to a 'mut' target");
                ok = false;
            }
        }
        break;
    }
    case ExprKind::Call:
        if(!checkCallExpr(isMutationTarget, ownerClass, scope, method, expr, errors))
            ok = false;
        break;
    case ExprKind::Unary:{
        b8 mutates = OperatorSemantics::IsIncrementOrDecrementOperatorToken(expr.op);
        if(expr.lhs){
            const TypeRef* lhsTypeRef = nullptr;
            const MStringView lhsType = inferExprBaseType(ownerClass, &method, *expr.lhs, scope, &lhsTypeRef);
            const MStringView opSym = OperatorSemantics::MapTokenTypeToOperatorSymbol(expr.op);
            const b8 recvIsConst = isReceiverConst(ownerClass, method, *expr.lhs, scope);
            const ClassDecl* opDeclCls = nullptr;
            expr.resolvedCallee = resolveCustomOperator(ownerClass, &method, lhsTypeRef, lhsType, opSym, 0u, recvIsConst, &opDeclCls);
            const MethodDecl* opMethod = expr.resolvedCallee;
            b8 isEnumOrFlag = false;
            b8 isFlag = false;
            if(const EnumDecl* lhsEnum = m_symbols.findEnum(lhsType)){
                isEnumOrFlag = true;
                isFlag = lhsEnum->isFlag;
            }
            else if(const BuiltinEnumInfo* lhsBuiltinEnum = m_symbols.hasTypeSymbol(lhsType) ? nullptr : FindBuiltinEnum(lhsType)){
                isEnumOrFlag = true;
                isFlag = lhsBuiltinEnum->isFlag;
            }
            if(isEnumOrFlag){
                if(expr.op == TokenType::Tilde && !isFlag){
                    reportError(errors, expr.span, "bitwise '~' is only supported on 'flag' types, not 'enum' types");
                    ok = false;
                }
                else if(OperatorSemantics::IsIncrementOrDecrementOperatorToken(expr.op)){
                    reportError(errors, expr.span, "increment and decrement operators are not supported on 'enum' or 'flag' types");
                    ok = false;
                }
            }
            if(!opMethod){
                if((opDeclCls && !opDeclCls->isExtern) || m_symbols.findInterface(lhsType)){
                    reportError(errors, expr.span, "unary operator is not defined on operand type");
                    ok = false;
                }
                else if(const TemplateParamDecl* lhsTp = FindTemplateParam(ownerClass, &method, lhsType)){
                    if(!canDeferTemplateOperator(ownerClass, method, *lhsTp)){
                        reportError(errors, expr.span, "unary operator is not defined on operand type");
                        ok = false;
                    }
                }
                else if((expr.op == TokenType::Minus || expr.op == TokenType::Tilde) && SymbolTable::IsSimdOrUnalignedStorageType(lhsType)){
                    reportError(errors, expr.span, "SIMD unary operators require 'VectorHalf', 'VectorSingle', 'VectorDouble', 'MatrixSingle', or 'MatrixDouble'; load memory-layout values first");
                    ok = false;
                }
                else if(expr.op == TokenType::Bang && (lhsType == "b8x2" || lhsType == "b8x3" || lhsType == "b8x4")){
                    expr.isVectorBoolOp = true;
                }
                else if(expr.op == TokenType::Minus && !lhsType.empty() && lhsType != "CoopVec" && !BuiltinTypeSemantics::IsNumericScalarType(lhsType) && !SymbolTable::IsSimdRegisterType(lhsType) && ConcreteTypeAnalyzer(m_symbols).isKnownConcreteTypeName(lhsType)){
                    reportError(errors, expr.span, "unary '-' requires a numeric scalar or SIMD operand");
                    ok = false;
                }
                else if((expr.op == TokenType::PlusPlus || expr.op == TokenType::MinusMinus) && !lhsType.empty() && !BuiltinTypeSemantics::IsNumericScalarType(lhsType) && ConcreteTypeAnalyzer(m_symbols).isKnownConcreteTypeName(lhsType)){
                    reportError(errors, expr.span, "increment and decrement operators require a numeric scalar operand");
                    ok = false;
                }
                else if(expr.op == TokenType::Tilde && !lhsType.empty() && !m_symbols.findEnum(lhsType) && !FindBuiltinEnum(lhsType) && !BuiltinTypeSemantics::IsIntegerScalarType(lhsType) && !SymbolTable::IsSimdRegisterVectorType(lhsType) && ConcreteTypeAnalyzer(m_symbols).isKnownConcreteTypeName(lhsType)){
                    reportError(errors, expr.span, "bitwise '~' requires an integer, SIMD, or 'flag' operand");
                    ok = false;
                }
            }
            else if(opMethod){
                if(opDeclCls && !m_symbols.canAccessMember(*opDeclCls, ownerClass, opMethod->declaringClass, opMethod->access)){
                    reportError(errors, expr.span, "cannot call 'private' or 'protected' operator outside of its declaring class");
                    ok = false;
                }
                if(!opMethod->isConst)
                    mutates = true;
            }
            if(!checkExpr(mutates, ownerClass, scope, method, *expr.lhs, errors))
                ok = false;
        }
        const TypeRef* unaryRetType = inferExprTypeRef(ownerClass, &method, expr, scope);
        const ParamPassingMode::Enum unaryRetRefMode = m_symbols.resolveRefMode(unaryRetType);
        if(isMutationTarget && unaryRetRefMode != ParamPassingMode::Mut){
            reportError(errors, expr.span, "cannot pass unary expression result to a 'mut' target");
            ok = false;
        }
        break;
    }
    case ExprKind::Binary:
        if(isMutationTarget && !OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op)){
            reportError(errors, expr.span, "cannot pass temporary or rvalue expression to a 'mut' target");
            ok = false;
        }
        if(!BinaryExpressionChecker(*this).check(ownerClass, scope, method, expr, errors))
            ok = false;
        break;
    case ExprKind::LayoutQuery:{
        if(isMutationTarget){
            reportError(errors, expr.span, "a layout query cannot be a mutable target");
            ok = false;
        }
        if(expr.targetType && !checkTypeRef(*expr.targetType, errors, ownerClass, &method))
            ok = false;
        for(usize index = 0u; index < expr.callTemplateArgs.size(); ++index){
            if(!checkTypeRef(*expr.callTemplateArgs[index].type, errors, ownerClass, &method, false))
                ok = false;
        }
        if(expr.layoutQuery == LayoutQueryKind::NothrowCall){
            const usize arity = expr.callTemplateArgs.size();
            const MethodDecl* callable = m_symbols.findFreeFunction(expr.text, &arity);
            if(!callable){
                reportError(errors, expr.span, "is_nothrow_call requires a declared free function");
                ok = false;
            }
            else{
                expr.isNamespaceScopedSymbol = true;
                expr.resolvedCppNamespace = callable->cppNamespace;
                expr.resolvedCppExportName = callable->cppExportName;
                recordRequiredHeader(callable->requiredHeader);
            }
        }
        if(expr.layoutQuery == LayoutQueryKind::Offset){
            const ClassDecl* cls = m_symbols.findClass(m_symbols.resolveBaseTypeName(expr.targetType->name));
            if(cls && !cls->isExtern){
                const FieldDecl* field = SymbolTable::FindClassField(*cls, expr.text);
                if(!field || field->isStatic || (!m_symbols.canAccessMember(*cls, ownerClass, field->declaringClass, field->access))){
                    reportError(errors, expr.span, "offset_of requires an accessible instance field");
                    ok = false;
                }
            }
        }
        break;
    }
    case ExprKind::Cast:
    case ExprKind::BitCast:{
        if(isMutationTarget){
            reportError(errors, expr.span, "cannot pass cast result (rvalue) to a 'mut' target");
            ok = false;
        }
        if(expr.targetType){
            if(!checkTypeRef(*expr.targetType, errors, ownerClass, &method))
                ok = false;
            if(m_symbols.findInterface(m_symbols.resolveBaseTypeName(expr.targetType->name))){
                reportError(errors, expr.span, "casting to an 'interface' type is prohibited in adhd");
                ok = false;
            }
        }
        if(expr.lhs){
            if(!checkExpr(false, ownerClass, scope, method, *expr.lhs, errors))
                ok = false;
            const MStringView srcType = inferExprTypeName(ownerClass, &method, *expr.lhs, scope);
            if(!srcType.empty() && m_symbols.findInterface(srcType)){
                reportError(errors, expr.span, "downcasting from an 'interface' type is prohibited in adhd");
                ok = false;
            }
            if(expr.kind == ExprKind::BitCast && expr.targetType && !srcType.empty()){
                const MStringView dstType = m_symbols.resolveBaseTypeName(expr.targetType->name);
                const auto hasKnownFixedLayout = [&](const MStringView baseName)noexcept -> b8{
                    if(baseName.empty() || FindTemplateParam(ownerClass, &method, baseName))
                        return false;
                    return BuiltinTypeSemantics::IsScalarType(baseName) || SymbolTable::IsSimdType(baseName) || SymbolTable::IsUnalignedVectorType(baseName) || m_symbols.isEnumType(baseName);
                };
                if(m_symbols.resolveRefMode(expr.targetType) == ParamPassingMode::None && hasKnownFixedLayout(dstType) && hasKnownFixedLayout(srcType)){
                    TypeRef srcTypeRef(m_arena);
                    srcTypeRef.name = srcType;
                    usize dstSize = 0u;
                    usize dstAlign = 0u;
                    usize srcSize = 0u;
                    usize srcAlign = 0u;
                    m_layoutOptimizer.resolveTypeSizeAndAlign(*expr.targetType, dstSize, dstAlign);
                    m_layoutOptimizer.resolveTypeSizeAndAlign(srcTypeRef, srcSize, srcAlign);
                    if(dstSize != srcSize){
                        reportError(errors, expr.span, "bit_cast requires source and target types to have identical byte sizes");
                        ok = false;
                    }
                }
            }
        }
        break;
    }
    case ExprKind::Lambda:
        if(isMutationTarget){
            reportError(errors, expr.span, "cannot pass lambda temporary to a 'mut' target");
            ok = false;
        }
        if(!LambdaExpressionChecker(*this).check(ownerClass, scope, method, expr, errors))
            ok = false;
        break;
    default:
        break;
    }

    if(isMethodAccess && !isCallTarget){
        reportError(errors, expr.span, "member method must be invoked with parentheses");
        return false;
    }

    const MStringView inferredType = inferExprTypeName(ownerClass, &method, expr, scope);
    if(SymbolTable::IsSimdType(inferredType))
        expr.resolvedSimdType = inferredType;
    else if(u32 unalignedLanes = 0u; SymbolTable::IsUnalignedVectorType(inferredType, unalignedLanes))
        expr.resolvedUnalignedType = inferredType;

    expr.resolvedScalarType = {};
    if(expr.kind == ExprKind::Binary && expr.lhs && expr.rhs && !OperatorSemantics::IsBoolReturnOperatorToken(expr.op)){
        const MStringView lhsType = expr.lhs->resolvedScalarType;
        const MStringView rhsType = expr.rhs->resolvedScalarType;
        if(BuiltinTypeSemantics::IsScalarType(lhsType) && BuiltinTypeSemantics::IsScalarType(rhsType)){
            if(OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op))
                expr.resolvedScalarType = lhsType;
            else if(const MStringView promotedFloat = BuiltinTypeSemantics::PromoteFloatScalarTypes(lhsType, rhsType); !promotedFloat.empty())
                expr.resolvedScalarType = promotedFloat;
            else
                expr.resolvedScalarType = inferredType;
        }
    }
    else if(expr.kind == ExprKind::Call && expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::Identifier
        && !expr.arguments.empty() && expr.arguments[0] && !expr.arguments[0]->resolvedScalarType.empty()
        && FindBuiltinFunction(expr.lhs->text) && FindBuiltinFunction(expr.lhs->text)->returnRule == BuiltinFunctionReturnRule::PromoteSimd){
        expr.resolvedScalarType = expr.arguments[0]->resolvedScalarType;
        const SpecialFunctionKind::Enum specialFn = FindSpecialFunctionKind(expr.lhs->text);
        if(specialFn == SpecialFunctionKind::Lerp){
            for(const Expr* argument : expr.arguments){
                if(!argument || !BuiltinTypeSemantics::IsScalarType(argument->resolvedScalarType)){
                    expr.resolvedScalarType = {};
                    break;
                }
                if(const MStringView promotedFloat = BuiltinTypeSemantics::PromoteFloatScalarTypes(expr.resolvedScalarType, argument->resolvedScalarType); !promotedFloat.empty())
                    expr.resolvedScalarType = promotedFloat;
            }
        }
        else if(specialFn != SpecialFunctionKind::Rsqrt && !expr.callTemplateArgs.empty() && expr.callTemplateArgs[0].type)
            expr.resolvedScalarType = m_symbols.resolveBaseTypeName(expr.callTemplateArgs[0].type->name);
    }
    else if(BuiltinTypeSemantics::IsNumericScalarType(inferredType) || BuiltinTypeSemantics::IsBoolScalarType(inferredType))
        expr.resolvedScalarType = inferredType;

    expr.semanticChecked = true;
    if(ok && expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall){
        const MStringView target = m_symbols.resolveBaseTypeName(expr.lhs->text);
        const ClassDecl* cls = m_symbols.findClass(target);
        if(target == "Array" || (cls && !cls->isExtern && !cls->templateParams.empty())){
            const TypeRef* constructedType = inferExprTypeRef(ownerClass, &method, expr, scope);
            if(expr.arguments.empty() && constructedType && !m_symbols.isSelfDefaultedType(*constructedType, ownerClass)){
                reportError(errors, expr.span, "aggregate requires default-constructible members");
                ok = false;
            }
            if(target == "Array" && expr.arguments.empty() && constructedType){
                const TypeRef* element = UnwrapArrayElementType(m_symbols, constructedType);
                if(const ClassDecl* item = element ? m_symbols.findClassForTypeRef(*element) : nullptr)
                    expr.resolvedCallee = m_symbols.findClassConstructor(*item, 0u);
            }
        }
    }
    return ok;
}

b8 TypeChecker::isReceiverConst(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& recv, const Span<const ScopedVarInfo> scope)const noexcept{
    if(recv.isReadOnlyGpuView)
        return true;
    if(recv.kind == ExprKind::Identifier){
        if(const ScopedVarInfo* local = FindScopedVar(scope, recv.text)){
            if(local->mode == ParamPassingMode::Const || local->isConst)
                return true;
            const ParamPassingMode::Enum localRefMode = m_symbols.resolveRefMode(local->type);
            if(localRefMode != ParamPassingMode::None)
                return localRefMode == ParamPassingMode::Const;
            return false;
        }
        if(m_symbols.findShaderGlobal(recv.text))
            return false;
        if(m_symbols.findGlobalConstant(recv.text))
            return true;
    }
    else if(recv.kind == ExprKind::ThisMember && ownerClass){
        if(const FieldDecl* field = SymbolTable::FindClassField(*ownerClass, recv.text)){
            const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(field->type);
            if(fieldRefMode != ParamPassingMode::None)
                return fieldRefMode == ParamPassingMode::Const;
        }
        return isThisConstInScope(method, scope);
    }
    else if(recv.kind == ExprKind::MemberAccess && recv.lhs){
        if(const TypeRef* ft = inferExprTypeRef(ownerClass, &method, recv, scope)){
            const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(ft);
            if(fieldRefMode != ParamPassingMode::None)
                return fieldRefMode == ParamPassingMode::Const;
        }
        return isReceiverConst(ownerClass, method, *recv.lhs, scope);
    }
    else if(recv.kind == ExprKind::Index || recv.kind == ExprKind::Call){
        if(const TypeRef* rt = inferExprTypeRef(ownerClass, &method, recv, scope)){
            const ParamPassingMode::Enum refMode = m_symbols.resolveRefMode(rt);
            if(refMode != ParamPassingMode::None)
                return refMode == ParamPassingMode::Const;
        }
        if(recv.kind == ExprKind::Index && recv.lhs)
            return isReceiverConst(ownerClass, method, *recv.lhs, scope);
    }
    return false;
}

b8 TypeChecker::isPotentiallyMutableLvalueExpr(const ClassDecl* ownerClass, const MethodDecl& method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    switch(expr.kind){
    case ExprKind::Identifier:{
        if(m_symbols.findShaderGlobal(expr.text))
            return true;
        const ScopedVarInfo* local = FindScopedVar(scope, expr.text);
        return local != nullptr && !isReceiverConst(ownerClass, method, expr, scope);
    }
    case ExprKind::ThisMember:{
        if(!ownerClass)
            return false;
        if(!expr.text.empty() && !SymbolTable::FindClassField(*ownerClass, expr.text))
            return false;
        return !isReceiverConst(ownerClass, method, expr, scope);
    }
    case ExprKind::MemberAccess:{
        if(!expr.lhs)
            return false;
        if(expr.lhs->kind == ExprKind::Identifier && isUnshadowedTypeScopeAccess(scope, expr.lhs->text))
            return false;
        const TypeRef* lhsTypeRef = nullptr;
        const MStringView baseType = inferExprBaseType(ownerClass, &method, *expr.lhs, scope, &lhsTypeRef);
        if(SymbolTable::IsSimdRegisterVectorType(baseType))
            return false;
        if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseType)){
            b8 isSwizzle = false;
            b8 validLanes = true;
            if(CheckSwizzlePattern(expr.text, simdInfo->lanes, isSwizzle, validLanes) && isSwizzle){
                if(!validLanes || expr.text.size() > 1u)
                    return false;
            }
        }
        else if(u32 unalignedLanes = 0u; SymbolTable::IsUnalignedVectorType(baseType, unalignedLanes)){
            b8 isSwizzle = false;
            b8 validLanes = true;
            if(!CheckSwizzlePattern(expr.text, unalignedLanes, isSwizzle, validLanes) || !isSwizzle || !validLanes || expr.text.size() != 1u)
                return false;
        }
        if(const ClassDecl* targetCls = m_symbols.findClass(baseType)){
            const FieldDecl* field = SymbolTable::FindClassField(*targetCls, expr.text);
            if(!field)
                return false;
            const TypeRef* ft = m_symbols.substituteTypeParams(field->type, targetCls->templateParams, lhsTypeRef);
            const ParamPassingMode::Enum fieldRefMode = m_symbols.resolveRefMode(ft);
            if(fieldRefMode == ParamPassingMode::Const)
                return false;
            if(fieldRefMode == ParamPassingMode::Mut)
                return true;
            return isPotentiallyMutableLvalueExpr(ownerClass, method, *expr.lhs, scope);
        }
        if(m_symbols.findInterface(baseType) || FindTemplateParam(ownerClass, &method, baseType))
            return false;
        return !isReceiverConst(ownerClass, method, expr, scope) && isPotentiallyMutableLvalueExpr(ownerClass, method, *expr.lhs, scope);
    }
    case ExprKind::Index:{
        if(!expr.lhs)
            return false;
        const TypeRef* indexedElemType = inferExprTypeRef(ownerClass, &method, expr, scope);
        const ParamPassingMode::Enum elemRefMode = m_symbols.resolveRefMode(indexedElemType);
        if(elemRefMode == ParamPassingMode::Mut)
            return true;
        if(elemRefMode == ParamPassingMode::Const)
            return false;
        const TypeRef* containerTypeRef = nullptr;
        const MStringView lhsBaseType = inferExprBaseType(ownerClass, &method, *expr.lhs, scope, &containerTypeRef);
        if(SymbolTable::IsSimdRegisterVectorType(lhsBaseType) || SymbolTable::IsSimdMatrixType(lhsBaseType))
            return false;
        if(!m_symbols.hasTypeSymbol(lhsBaseType) && IsStringLikeType(lhsBaseType) && !HasMutableStringElements(lhsBaseType))
            return false;
        const b8 recvIsConst = isReceiverConst(ownerClass, method, *expr.lhs, scope);
        if(const MethodDecl* customOpIdx = resolveCustomOperator(ownerClass, &method, containerTypeRef, lhsBaseType, OperatorSemantics::s_SubscriptSymbol, 1u, recvIsConst))
            return customOpIdx->returnType && m_symbols.resolveRefMode(customOpIdx->returnType) == ParamPassingMode::Mut;
        if(const BuiltinReceiverMethodInfo* builtinOpIdx = m_symbols.hasTypeSymbol(lhsBaseType) ? nullptr : FindBuiltinReceiverMethod(lhsBaseType, OperatorSemantics::s_SubscriptSymbol); builtinOpIdx && !builtinOpIdx->isMutating)
            return false;
        return !recvIsConst && isPotentiallyMutableLvalueExpr(ownerClass, method, *expr.lhs, scope);
    }
    case ExprKind::Call:{
        if(const TypeRef* retType = inferExprTypeRef(ownerClass, &method, expr, scope)){
            const ParamPassingMode::Enum refMode = m_symbols.resolveRefMode(retType);
            if(refMode != ParamPassingMode::None)
                return refMode == ParamPassingMode::Mut;
        }
        if(expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView objType = inferExprBaseType(ownerClass, &method, *expr.lhs->lhs, scope);
            if(!m_symbols.hasTypeSymbol(objType)){
                const b8 mutLhs = !isReceiverConst(ownerClass, method, *expr.lhs->lhs, scope) && isPotentiallyMutableLvalueExpr(ownerClass, method, *expr.lhs->lhs, scope);
                if(FindSpecialMethodSemantics(expr.lhs->text) == SpecialMethodKind::UnwrapValue && IsOptionalOrExpectedGenericType(objType))
                    return mutLhs;
                if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(objType, expr.lhs->text); recvInfo && recvInfo->returnsReference)
                    return recvInfo->isMutating && mutLhs;
                if(objType == "Array" && (expr.lhs->text == "front" || expr.lhs->text == "back" || expr.lhs->text == "at"))
                    return mutLhs;
                if(FindSpecialMethodSemantics(expr.lhs->text) == SpecialMethodKind::Deref && IsSmartPointerDerefType(objType))
                    return !isReceiverConst(ownerClass, method, *expr.lhs->lhs, scope) && !BorrowLifetimeAnalyzer(*this).isTemporaryOwnerExpr(ownerClass, &method, *expr.lhs->lhs, scope);
                if(IsStringByteAccessorMethod(objType, expr.lhs->text) && HasMutableStringElements(objType))
                    return mutLhs;
            }
        }
        else if(expr.lhs && expr.lhs->kind == ExprKind::Identifier){
            if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(expr.lhs->text); fnInfo && fnInfo->returnsReference)
                return !expr.arguments.empty() && expr.arguments[0] && isPotentiallyMutableLvalueExpr(ownerClass, method, *expr.arguments[0], scope);
        }
        return false;
    }
    case ExprKind::Unary:{
        const TypeRef* unaryRetType = inferExprTypeRef(ownerClass, &method, expr, scope);
        return m_symbols.resolveRefMode(unaryRetType) == ParamPassingMode::Mut;
    }
    case ExprKind::Binary:
        return OperatorSemantics::IsCompoundOrSimpleAssignment(expr.op);
    default:
        return false;
    }
}

b8 TypeChecker::isConstGpuHandleFieldExpr(const ClassDecl* const ownerClass, const MethodDecl& method, const Expr& expr, const Span<const ScopedVarInfo> scope)const noexcept{
    if(expr.isReadOnlyGpuView)
        return true;
    if(expr.kind == ExprKind::ThisMember && ownerClass){
        const FieldDecl* const field = SymbolTable::FindClassField(*ownerClass, expr.text);
        return field != nullptr && field->isConst;
    }
    if(expr.kind == ExprKind::MemberAccess && expr.lhs){
        const MStringView baseType = inferExprBaseType(ownerClass, &method, *expr.lhs, scope);
        if(const ClassDecl* const targetCls = m_symbols.findClass(baseType)){
            const FieldDecl* const field = SymbolTable::FindClassField(*targetCls, expr.text);
            return field != nullptr && field->isConst;
        }
        return false;
    }
    if(expr.kind == ExprKind::Index && expr.lhs){
        const MStringView lhsBase = inferExprBaseType(ownerClass, &method, *expr.lhs, scope);
        if(lhsBase == "Array")
            return isConstGpuHandleFieldExpr(ownerClass, method, *expr.lhs, scope);
        return false;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

