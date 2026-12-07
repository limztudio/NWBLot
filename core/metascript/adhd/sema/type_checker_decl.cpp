// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "constructor_argument_checker.h"
#include "gpu_partition_analyzer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_resolver.h"
#include "../material_metadata.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/sema/asset_type_analyzer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_checker_decl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void NormalizeAdhdCppTypeName(MetaArena& arena, const MStringView raw, MString& out){
    out.clear();
    out.reserve(raw.size() + 2u);
    b8 hasScope = false;
    for(const MChar ch : raw){
        if(ch == ':')
            hasScope = true;
        out.push_back(ch);
    }
    if(!out.empty() && !MStringView(out.data(), out.size()).starts_with("::")){
        if(hasScope || !BuiltinTypeSemantics::IsScalarType(raw)){
            MString prefixed("::", 2u, arena);
            prefixed.append(out.data(), out.size());
            out = Move(prefixed);
        }
    }
}

[[nodiscard]] b8 ExternBaseRequireUserConstructor(const ClassDecl& sdk)noexcept{
    if(sdk.externBaseConstructors.empty())
        return false;
    for(const ClassDecl::ExternBaseCtorInfo& bc : sdk.externBaseConstructors){
        if(bc.minArgs == 0u)
            return false;
    }
    return true;
}

[[nodiscard]] b8 IsValidGloballyCoherentTarget(
    const TypeRef& typeRef,
    const ParamPassingMode::Enum mode,
    const b8 isParam,
    const SymbolTable& symbols,
    const u32 depth = 0u
)noexcept{
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None){
        if(hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Span)
            return !isParam || mode == ParamPassingMode::Mut || mode == ParamPassingMode::Out;
        return hk == GpuHandleKind::RWRawBuffer
            || hk == GpuHandleKind::RWTexture2D
            || hk == GpuHandleKind::RWTexture3D
            || hk == GpuHandleKind::RWTexture2DArray;
    }
    if(baseName == "Array" && effective.templateArgs.size() >= 1u && effective.templateArgs[0].type)
        return IsValidGloballyCoherentTarget(*effective.templateArgs[0].type, mode, isParam, symbols, depth + 1u);
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline)
        return GpuPartitionAnalyzer::ContainsGpuHandleField(effective, symbols, true, depth + 1u);
    return false;
}

[[nodiscard]] b8 ParamMatchesExternBaseParam(
    MetaArena& arena,
    const SymbolTable& symbols,
    const ParamDecl& param,
    const ClassDecl::ExternBaseCtorParam& target
){
    if(param.forwardsArgument || param.copiesArgument || !param.type)
        return false;
    if(target.isReference){
        if(target.isConst){
            if(param.mode != ParamPassingMode::Mut && !param.retainsBorrow)
                return false;
        }
        else if(param.mode != ParamPassingMode::Mut){
            return false;
        }
    }

    const TypeRef* unwrapped = symbols.unwrapTypeAlias(param.type);
    if(!unwrapped || !unwrapped->templateArgs.empty() || unwrapped->isAuto)
        return false;
    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped->name);

    MString candidateName(arena);
    const auto matchesNormalizedCppName = [&](const MStringView rawCpp) -> b8{
        NormalizeAdhdCppTypeName(arena, rawCpp, candidateName);
        return MStringView(candidateName.data(), candidateName.size()) == target.canonicalType;
    };

    if(const ClassDecl* cls = symbols.findClass(baseName)){
        if(cls->isExtern){
            const MStringView rawCpp = !cls->cppExportName.empty() ? cls->cppExportName : cls->name;
            if(matchesNormalizedCppName(rawCpp))
                return true;
            for(const ClassDecl::ExternBaseCtorParam& conv : cls->externImplicitConversions){
                if(conv.canonicalType != target.canonicalType)
                    continue;
                if(!target.isReference || target.isConst || !conv.isConst)
                    return true;
            }
        }
        return false;
    }

    if(const BuiltinObjectTypeInfo* obj = FindBuiltinObjectType(baseName))
        return matchesNormalizedCppName(!obj->cppExportName.empty() ? obj->cppExportName : obj->adhdName);

    if(const BuiltinEnumInfo* en = FindBuiltinEnum(baseName))
        return matchesNormalizedCppName(!en->cppTypeName.empty() ? en->cppTypeName : en->adhdName);

    return baseName == target.canonicalType;
}

[[nodiscard]] b8 DeduceExternalBaseConstructorInits(
    MetaArena& arena,
    const SymbolTable& symbols,
    const ClassDecl& ownerClass,
    MethodDecl& ctor,
    MVector<ParseError>& errors
){
    ctor.deducedCppBaseInits.clear();
    if(ownerClass.isExtern || !ctor.isConstructor || ctor.isExtern)
        return true;

    usize paramOffset = 0u;
    for(const TypeRef* base : ownerClass.implementedInterfaces){
        if(!base)
            continue;
        const MStringView baseName = symbols.resolveBaseTypeName(base->name);
        const ClassDecl* sdk = symbols.findPolymorphicSdkInterface(baseName);
        if(!sdk || !ExternBaseRequireUserConstructor(*sdk))
            continue;

        const ClassDecl::ExternBaseCtorInfo* bestMatch = nullptr;
        usize bestMatchedCount = 0u;
        usize bestStartIdx = paramOffset;
        b8 ambiguousMatch = false;

        for(usize startIdx = paramOffset; startIdx < ctor.params.size(); ++startIdx){
            const ClassDecl::ExternBaseCtorInfo* sliceBest = nullptr;
            usize sliceMatchedCount = 0u;
            b8 sliceAmbiguous = false;

            for(const ClassDecl::ExternBaseCtorInfo& bc : sdk->externBaseConstructors){
                usize matched = 0u;
                for(usize j = 0u; j < bc.params.size() && (startIdx + j) < ctor.params.size(); ++j){
                    if(!ParamMatchesExternBaseParam(arena, symbols, ctor.params[startIdx + j], bc.params[j]))
                        break;
                    ++matched;
                }
                if(matched < bc.minArgs || matched == 0u)
                    continue;
                if(!sliceBest || matched > sliceMatchedCount){
                    sliceBest = &bc;
                    sliceMatchedCount = matched;
                    sliceAmbiguous = false;
                }
                else if(matched == sliceMatchedCount){
                    sliceAmbiguous = true;
                }
            }

            if(sliceAmbiguous){
                ambiguousMatch = true;
                break;
            }
            if(sliceBest){
                bestMatch = sliceBest;
                bestMatchedCount = sliceMatchedCount;
                bestStartIdx = startIdx;
                break;
            }
        }

        if(ambiguousMatch){
            errors.push_back(ParseError{ ctor.span.line, ctor.span.column, MString("ambiguous constructor parameter forwarding for external polymorphic base", arena) });
            return false;
        }
        if(!bestMatch){
            errors.push_back(ParseError{ ctor.span.line, ctor.span.column, MString("cannot auto-deduce external base constructor forwarding; expected matching 'mut' or 'in borrow' parameters", arena) });
            return false;
        }

        MethodDecl::DeducedCppBaseInit init(arena);
        init.baseName = base->name;
        init.isNothrow = bestMatch->isNothrow;
        init.argNames.reserve(bestMatchedCount);
        for(usize j = 0u; j < bestMatchedCount; ++j)
            init.argNames.push_back(ctor.params[bestStartIdx + j].name);
        ctor.deducedCppBaseInits.push_back(Move(init));
        paramOffset = bestStartIdx + bestMatchedCount;
    }
    return true;
}

void MatchPolymorphicSdkOverride(
    const ClassDecl& sdk,
    MethodDecl& method,
    const SymbolTable& symbols,
    b8& outMatched
){
    for(const MethodDecl* candidate : sdk.methods){
        if(!candidate || candidate->name != method.name || candidate->isConst != method.isConst)
            continue;
        if(!TypeComparator(symbols).areEquivalent(method.returnType, candidate->returnType))
            continue;
        if(!candidate->isVariadic && !TypeComparator(symbols).doParamListsMatchWithSubst(method.params, candidate->params, {}, {}))
            continue;
        outMatched = true;
        for(usize pi = 0u; pi < method.params.size() && pi < candidate->params.size(); ++pi)
            method.params[pi].cppConstReference |= candidate->params[pi].cppConstReference;
        break;
    }
}

void CollectAssignedThisMembers(const Span<const Stmt* const> stmts, MVector<MStringView>& outMembers, MVector<SourceSpan>& outSpans){
    for(const Stmt* stmt : stmts){
        if(!stmt)
            continue;
        if(IsThisMemberSimpleAssignStmt(*stmt)){
            outMembers.push_back(stmt->expr->lhs->text);
            outSpans.push_back(stmt->expr->lhs->span);
        }
        if(!stmt->statements.empty())
            CollectAssignedThisMembers(stmt->statements, outMembers, outSpans);
        if(!stmt->elseStatements.empty())
            CollectAssignedThisMembers(stmt->elseStatements, outMembers, outSpans);
        for(const SwitchCase& sc : stmt->switchCases)
            CollectAssignedThisMembers(sc.statements, outMembers, outSpans);
    }
}

[[nodiscard]] b8 IsMemberDefinitelyInitializedInStmts(Span<const Stmt* const> stmts, MStringView fieldName)noexcept;

[[nodiscard]] b8 StmtListMayReturnWithoutInit(const Span<const Stmt* const> stmts, const MStringView fieldName)noexcept{
    for(const Stmt* stmt : stmts){
        if(!stmt)
            continue;
        if(stmt->kind == StmtKind::Return)
            return true;
        if(IsThisMemberSimpleAssignStmt(*stmt, fieldName))
            return false;
        if(stmt->kind == StmtKind::Block || stmt->kind == StmtKind::ParallelBlock){
            if(StmtListMayReturnWithoutInit(stmt->statements, fieldName))
                return true;
            if(IsMemberDefinitelyInitializedInStmts(stmt->statements, fieldName))
                return false;
        }
        else if(stmt->kind == StmtKind::If){
            if(StmtListMayReturnWithoutInit(stmt->statements, fieldName) || StmtListMayReturnWithoutInit(stmt->elseStatements, fieldName))
                return true;
            if(!stmt->elseStatements.empty() && IsMemberDefinitelyInitializedInStmts(stmt->statements, fieldName) && IsMemberDefinitelyInitializedInStmts(stmt->elseStatements, fieldName))
                return false;
        }
        else if(stmt->kind == StmtKind::Switch){
            for(const SwitchCase& sc : stmt->switchCases){
                if(StmtListMayReturnWithoutInit(sc.statements, fieldName))
                    return true;
            }
        }
        else if(IsSequentialLoopStmtKind(stmt->kind)){
            if(StmtListMayReturnWithoutInit(stmt->statements, fieldName))
                return true;
        }
    }
    return false;
}

[[nodiscard]] b8 IsMemberDefinitelyInitializedInStmts(const Span<const Stmt* const> stmts, const MStringView fieldName)noexcept{
    for(const Stmt* stmt : stmts){
        if(!stmt)
            continue;
        if(IsTerminalJumpStmtKind(stmt->kind))
            return false;
        if(IsThisMemberSimpleAssignStmt(*stmt, fieldName))
            return true;
        else if(stmt->kind == StmtKind::Block || stmt->kind == StmtKind::ParallelBlock){
            if(IsMemberDefinitelyInitializedInStmts(stmt->statements, fieldName))
                return true;
            if(StmtListMayReturnWithoutInit(stmt->statements, fieldName))
                return false;
        }
        else if(stmt->kind == StmtKind::If){
            if(!stmt->elseStatements.empty() && IsMemberDefinitelyInitializedInStmts(stmt->statements, fieldName) && IsMemberDefinitelyInitializedInStmts(stmt->elseStatements, fieldName))
                return true;
            if(StmtListMayReturnWithoutInit(stmt->statements, fieldName) || StmtListMayReturnWithoutInit(stmt->elseStatements, fieldName))
                return false;
        }
        else if(stmt->kind == StmtKind::Switch){
            b8 hasDefault = false;
            b8 allCasesInit = !stmt->switchCases.empty();
            for(const SwitchCase& sc : stmt->switchCases){
                if(sc.isDefault)
                    hasDefault = true;
                if(!IsMemberDefinitelyInitializedInStmts(sc.statements, fieldName)){
                    allCasesInit = false;
                    break;
                }
            }
            if(hasDefault && allCasesInit)
                return true;
            for(const SwitchCase& sc : stmt->switchCases){
                if(StmtListMayReturnWithoutInit(sc.statements, fieldName))
                    return false;
            }
        }
        else if(IsSequentialLoopStmtKind(stmt->kind)){
            if(StmtListMayReturnWithoutInit(stmt->statements, fieldName))
                return false;
        }
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 TypeChecker::checkInterfaceDecl(InterfaceDecl& iface, MVector<ParseError>& errors){
    if(iface.isImported || iface.isExtern)
        return true;

    MethodDecl ifaceScope(m_arena);
    ifaceScope.templateParams = iface.templateParams;
    MVector<MethodDecl*> inheritedMethods(m_arena);
    b8 ok = checkTemplateParamBounds(iface.templateParams, nullptr, &ifaceScope, errors);
    for(usize i = 0u; i < iface.baseInterfaces.size(); ++i){
        TypeRef* baseType = iface.baseInterfaces[i];
        if(!baseType)
            continue;
        const MStringView baseName = m_symbols.resolveBaseTypeName(baseType->name);
        if(TypeComparator(m_symbols).hasEquivalentInPrefix(Span<const TypeRef* const>(iface.baseInterfaces.data(), i), baseType)){
            reportError(errors, iface.span, "duplicate base interface in interface declaration");
            ok = false;
        }
        if(m_symbols.findClass(baseName)){
            reportError(errors, iface.span, "'interface' cannot inherit from a concrete 'class'");
            ok = false;
        }
        else if(m_symbols.findInterface(baseName)){
            TypeRef selfRef(m_arena);
            selfRef.name = iface.name;
            if(interfaceInheritsFrom(*baseType, selfRef)){
                reportError(errors, iface.span, "cyclic interface inheritance is prohibited");
                ok = false;
            }
            else
                m_symbols.collectAllInterfaceMethods(*baseType, inheritedMethods);
        }
        else if(IsNonCopyableBaseInterfaceName(baseName)){
            if(IsMoveOnlyBaseInterfaceName(baseName)){
                reportError(errors, iface.span, "'MoveOnly' cannot be used as a base of an 'interface'; use 'NoCopy'");
                ok = false;
            }
        }
        else{
            reportError(errors, iface.span, "unknown base interface name");
            ok = false;
        }
        if(!checkTypeRef(*baseType, nullptr, &ifaceScope, errors))
            ok = false;
    }
    for(usize i = 0u; i < iface.methods.size(); ++i){
        MethodDecl* m = iface.methods[i];
        if(!m)
            continue;
        for(const ParamDecl& param : m->params){
            if(param.retainsBorrow){
                reportError(errors, param.span, "'in borrow' cannot change an interface contract");
                ok = false;
            }
        }
        if(!iface.isExtern && !m->isExtern){
            if(!m->isOperator && !m->name.empty() && !IsAsciiLower(m->name[0])){
                reportError(errors, m->span, "member function name must start with a lowercase letter");
                ok = false;
            }
            for(usize j = 0u; j < i; ++j){
                const MethodDecl* prev = iface.methods[j];
                if(prev && prev->isOperator == m->isOperator && prev->name == m->name && prev->isConst == m->isConst && TypeComparator(m_symbols).doParamListsMatch(prev->params, m->params)){
                    reportError(errors, m->span, "duplicate interface method declaration with identical signature");
                    ok = false;
                    break;
                }
            }
        }
        if(!checkCallableSignature(nullptr, *m, errors))
            ok = false;
    }
    return ok;
}

b8 TypeChecker::validateThreadgroupDimensions(const Array<MStringView, 3u>& dims, const SourceSpan span, MVector<ParseError>& errors)const{
    b8 ok = true;
    u64 totalThreads = 1u;
    b8 allKnown = true;
    for(const MStringView dimText : dims){
        if(dimText.empty())
            continue;
        if(IsAsciiDigit(dimText[0])){
            u64 val = 0u;
            b8 parsed = false;
            for(const MChar ch : dimText){
                if(!IsAsciiDigit(ch))
                    break;
                val = val * 10u + static_cast<u64>(ch - '0');
                parsed = true;
            }
            if(!parsed || val == 0u){
                reportError(errors, span, "threadgroup dimension must be a positive integer >= 1");
                ok = false;
            }
            else{
                totalThreads = (val > 1024u || totalThreads > 1024u / val) ? 1025u : (totalThreads * val);
            }
            continue;
        }
        const Stmt* gc = m_symbols.findGlobalConstant(dimText);
        if(!gc || !gc->isConst){
            reportError(errors, span, "named threadgroup dimension must refer to a compile-time 'const' integer scalar");
            ok = false;
            allKnown = false;
            continue;
        }
        const TypeRef* effectiveType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
        const TypeRef* unwrapped = effectiveType ? m_symbols.unwrapTypeAlias(effectiveType) : nullptr;
        const MStringView baseType = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : (effectiveType ? effectiveType->name : MStringView{}));
        if(!BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
            reportError(errors, span, "named threadgroup dimension must refer to a 'const' integer scalar ('u32', 'i32', 'usize')");
            ok = false;
            allKnown = false;
            continue;
        }
        if(gc->expr){
            i64 evalVal = 0;
            if(TryEvaluateExprConstant(gc->expr, m_symbols, 0u, nullptr, evalVal)){
                if(evalVal <= 0){
                    reportError(errors, span, "threadgroup dimension constant must evaluate to >= 1");
                    ok = false;
                }
                else{
                    const u64 uval = static_cast<u64>(evalVal);
                    totalThreads = (uval > 1024u || totalThreads > 1024u / uval) ? 1025u : (totalThreads * uval);
                }
            }
            else{
                allKnown = false;
            }
        }
        else{
            allKnown = false;
        }
    }
    if(ok && allKnown && totalThreads > 1024u){
        reportError(errors, span, "total threadgroup size exceeds maximum of 1024 threads");
        ok = false;
    }
    return ok;
}

b8 TypeChecker::checkCallableSignature(const ClassDecl* enclosingClass, MethodDecl& method, MVector<ParseError>& errors){
    b8 ok = checkTemplateParamBounds(method.templateParams, enclosingClass, &method, errors);
    if(method.returnType && !checkReturnTypeRef(*method.returnType, enclosingClass, &method, method.span, errors))
        ok = false;
    if(enclosingClass && method.isConstructor && !__hidden_adhd_type_checker_decl::DeduceExternalBaseConstructorInits(m_arena, m_symbols, *enclosingClass, method, errors))
        return false;
    if(method.returnsFromOwnerArena){
        TypeRef ownerType(m_arena);
        if(enclosingClass)
            ownerType.name = enclosingClass->name;
        const TypeLayoutAnalyzer layout(m_symbols);
        if(!enclosingClass || method.isConstructor || method.isDestructor || method.isOverride || method.isStatic || method.isOperator
            || !(enclosingClass->isArenaOwner || layout.isNonRootMotherArenaType(ownerType))
            || !method.returnType || !layout.requiresMotherArena(*method.returnType)){
            reportError(errors, method.span, "'[owner_result]' requires an arena-backed result and an instance method with a mother arena");
            return false;
        }
    }
    if(method.isOperator && !method.isExtern){
        if(!method.templateParams.empty()){
            reportError(errors, method.span, "operator overload cannot declare template parameters");
            ok = false;
        }
        if(method.params.size() == 1u && method.params[0].mode == ParamPassingMode::Mut){
            reportError(errors, method.params[0].span, "operator overload parameter must be passed by 'in', not 'mut'");
            ok = false;
        }
        if(OperatorSemantics::IsBoolReturnOperatorSymbol(method.name)){
            const MStringView retBase = method.returnType ? m_symbols.resolveBaseTypeName(method.returnType->name) : MStringView{};
            if(!method.returnType || !BuiltinTypeSemantics::IsBoolScalarType(retBase) || m_symbols.resolveRefMode(method.returnType) != ParamPassingMode::None){
                reportError(errors, method.span, "comparison and logical '!' operator overloads must return 'b8' by value");
                ok = false;
            }
        }
    }
    for(usize pIdx = 0u; pIdx < method.params.size(); ++pIdx){
        const ParamDecl& p = method.params[pIdx];
        if(p.forwardsArgument || p.copiesArgument){
            b8 typeParameter = false;
            for(const TemplateParamDecl& param : method.templateParams){
                if(!param.constValueType && p.type && p.type->name == param.name && p.type->templateArgs.empty())
                    typeParameter = true;
            }
            if(method.returnsReference || (method.returnType && m_symbols.isBorrowViewType(method.returnType->name))){
                reportError(errors, p.span, "a generic function with a forwarded or copied parameter cannot return a reference or borrowed view");
                return false;
            }
            if((!typeParameter && !(p.copiesArgument && p.type && BuiltinTypeSemantics::IsIntegerScalarType(p.type->name)))
                || method.templateParams.empty() || enclosingClass || !method.ownerClassName.empty() || !method.hasBody){
                reportError(errors, p.span, "'mut forward' requires an unwrapped type parameter, and 'mut copy' requires a type parameter or integer on a generic free function definition");
                return false;
            }
        }
        if(p.retainsBorrow && (method.isOverride || method.isOperator)){
            reportError(errors, p.span, "'in borrow' cannot change an imposed callable contract");
            ok = false;
        }
        if(p.type){
            if(!checkTypeRef(*p.type, enclosingClass, &method, errors))
                ok = false;
            if(!method.isExtern){
                const MStringView paramBase = m_symbols.resolveBaseTypeName(p.type->name);
                if(!p.type->isFuncType && !m_symbols.hasTypeSymbol(paramBase) && SymbolTable::IsSimdStorageType(paramBase) && IsOverAlignedBuiltinType(paramBase)){
                    reportError(errors, p.span, "SIMD memory-layout type cannot be used as a parameter; use 'VectorSingle', 'VectorDouble', 'MatrixSingle', or 'MatrixDouble' instead");
                    ok = false;
                }
                if(p.isRowMajor && !SymbolTable::IsSimdMatrixType(paramBase) && !FindTemplateParam(enclosingClass, &method, p.type->name)){
                    reportError(errors, p.span, "'[row_major]' requires a matrix type");
                    ok = false;
                }
                if(p.isGloballyCoherent && !__hidden_adhd_type_checker_decl::IsValidGloballyCoherentTarget(*p.type, p.mode, true, m_symbols)){
                    reportError(errors, p.span, "'[globallycoherent]' requires a writable GPU buffer/RWTexture handle ('mut'/'out' 'GpuBuffer<T>'/'GpuSpan<T>', 'GpuRWRawBuffer', 'GpuRWTexture*') or struct containing writable GPU handles");
                    ok = false;
                }
            }
        }
        if(!method.hasBody && !method.isExtern && !p.name.empty()){
            for(usize prevP = 0u; prevP < pIdx; ++prevP){
                if(method.params[prevP].name == p.name){
                    reportError(errors, p.span, "duplicate parameter name");
                    ok = false;
                    break;
                }
            }
        }
    }
    if(method.isGpuKernel){
        if(enclosingClass || !method.ownerClassName.empty()){
            reportError(errors, method.span, "'[gpu_kernel]' is only permitted on free functions");
            ok = false;
        }
        if(!method.templateParams.empty()){
            reportError(errors, method.span, "'[gpu_kernel]' cannot declare template parameters");
            ok = false;
        }
        if(method.hasDefaultArgs || method.isVariadic){
            reportError(errors, method.span, "'[gpu_kernel]' cannot use default or variadic arguments");
            ok = false;
        }
        const MStringView retBase = method.returnType ? m_symbols.resolveBaseTypeName(method.returnType->name) : MStringView{};
        if(method.returnsReference || (method.returnType && retBase != "void")){
            reportError(errors, method.span, "'[gpu_kernel]' must return 'void'");
            ok = false;
        }
        for(const ParamDecl& p : method.params){
            if(p.retainsBorrow || p.forwardsArgument || p.copiesArgument){
                reportError(errors, p.span, "'[gpu_kernel]' parameters cannot use 'borrow', 'forward', or 'copy'");
                ok = false;
            }
            if(!p.shaderSemantic.empty() || p.hasVkLocation || p.shaderInterpolationMask != 0u){
                reportError(errors, p.span, "'[gpu_kernel]' parameters cannot use low-level shader IO attributes");
                ok = false;
            }
            if(p.type){
                MStringView gpuParamErr;
                if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*p.type, p.mode, m_symbols, gpuParamErr)){
                    reportError(errors, p.span, gpuParamErr);
                    ok = false;
                }
            }
        }
    }
    if(method.hasNumThreads && !validateThreadgroupDimensions(method.numThreads, method.span, errors))
        ok = false;
    if(!enclosingClass && method.ownerClassName.empty() && method.shaderStage == "mesh"){
        b8 seenPayload = false;
        for(ParamDecl& p : method.params){
            p.isShaderPayload = false;
            if(!p.type || !p.shaderSemantic.empty() || p.hasVkLocation)
                continue;
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(p.type);
            const MStringView baseName = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : p.type->name);
            if(baseName == "OutputVertices" || baseName == "OutputIndices" || baseName == "OutputPrimitives")
                continue;
            if(p.mode == ParamPassingMode::In){
                if(seenPayload){
                    reportError(errors, p.span, "mesh shader entrypoint may have at most one payload parameter");
                    ok = false;
                }
                else{
                    seenPayload = true;
                    p.isShaderPayload = true;
                }
            }
        }
    }
    else if(enclosingClass && enclosingClass->isGpuPipeline && method.access == AccessSpecifier::Public && method.name == "mesh"){
        for(ParamDecl& p : method.params)
            p.isShaderPayload = false;
        if(GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*enclosingClass, "amplification") != nullptr){
            for(ParamDecl& p : method.params){
                if(p.mode != ParamPassingMode::In || !p.type || !p.shaderSemantic.empty() || p.hasVkLocation)
                    continue;
                const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(p.type);
                const MStringView baseName = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : p.type->name);
                if(baseName == "OutputVertices" || baseName == "OutputIndices" || baseName == "OutputPrimitives" || BuiltinTypeSemantics::IsGpuHandleType(baseName))
                    continue;
                const ClassDecl* cls = m_symbols.findClass(baseName);
                if(cls && !cls->isExtern && !cls->isGpuPipeline){
                    p.isShaderPayload = true;
                    break;
                }
            }
        }
    }
    return ok;
}

b8 TypeChecker::hasFieldInlineOrAutoDefault(const ClassDecl& classDecl, const FieldDecl& field)const noexcept{
    if(classDecl.isMaterialStruct())
        return true;
    const TypeRef* unwrappedFieldType = field.type ? m_symbols.unwrapTypeAlias(field.type) : nullptr;
    const b8 isAutoDefaultField = field.type && m_symbols.resolveRefMode(field.type) == ParamPassingMode::None && (
        field.type->isFuncType
        || (unwrappedFieldType && unwrappedFieldType->isFuncType)
        || m_symbols.isSelfDefaultedType(field.type->name, &classDecl)
        || FindTemplateParam(&classDecl, nullptr, field.type->name) != nullptr
    );
    return (field.defaultExpr != nullptr) || field.hasCtorInit || isAutoDefaultField;
}

b8 TypeChecker::checkClassDecl(ClassDecl& classDecl, MVector<ParseError>& errors){
    if(classDecl.isExtern)
        return true;
    if(classDecl.isImported){
        b8 ok = true;
        if(!classDecl.systemTypeName.empty()){
            for(MethodDecl* m : classDecl.methods){
                if(!m->isConstructor && !m->isDestructor && m->templateParams.empty() && ContractSemantics::IsAutoOverrideMethod(ClassRoleKind::System, m->name))
                    m->isOverride = true;
            }
        }
        for(MethodDecl* m : classDecl.methods){
            if(!m)
                continue;
            const b8 isLocalMethod = !m->isImported && !m->isExtern && m->hasBody;
            if(m->isOverride && m->templateParams.empty() && (classDecl.isExtensible || isLocalMethod)){
                if(classDecl.concreteBase){
                    const usize arity = m->params.size();
                    const MethodDecl* inherited = m_symbols.findClassMethod(*classDecl.concreteBase, m->name, &arity, m->isConst);
                    if(inherited && inherited->isOverride && m->isConst == inherited->isConst
                        && TypeComparator(m_symbols).areEquivalent(m->returnType, inherited->returnType)
                        && TypeComparator(m_symbols).doParamListsMatchWithSubst(m->params, inherited->params, {}, {})){
                        for(usize index = 0u; index < arity; ++index)
                            m->params[index].cppConstReference |= inherited->params[index].cppConstReference;
                    }
                }
                for(const TypeRef* baseType : classDecl.implementedInterfaces){
                    if(!baseType)
                        continue;
                    const MStringView baseName = m_symbols.resolveBaseTypeName(baseType->name);
                    if(const ClassDecl* sdk = m_symbols.findClass(baseName); sdk && sdk->isExtern && sdk->isPolymorphicBase){
                        for(const MethodDecl* candidate : sdk->methods){
                            if(candidate->name != m->name || candidate->isConst != m->isConst
                                || !TypeComparator(m_symbols).areEquivalent(m->returnType, candidate->returnType)
                                || !TypeComparator(m_symbols).doParamListsMatchWithSubst(m->params, candidate->params, {}, {}))
                                continue;
                            for(usize pi = 0u; pi < m->params.size(); ++pi)
                                m->params[pi].cppConstReference |= candidate->params[pi].cppConstReference;
                            break;
                        }
                        continue;
                    }
                    const auto* signature = FindBuiltinReceiverSignature(baseName, m->name);
                    if(!signature || signature->arity != m->params.size())
                        continue;
                    for(usize pi = 0u; pi < m->params.size(); ++pi)
                        m->params[pi].cppConstReference |= (signature->cppConstReferenceMask & (1u << pi)) != 0u;
                }
            }
            if(!isLocalMethod)
                continue;
            if(m->isConstructor && !checkConstructorInitialization(classDecl, *m, errors))
                ok = false;
            if(!checkCallableSignature(&classDecl, *m, errors))
                ok = false;
            const b8 prevRecordHeaders = m_recordGlobalHeaders;
            m_recordGlobalHeaders = true;
            if(!m_parallelValidator.validateMethod(*m, errors))
                ok = false;
            if(!checkMethodBody(&classDecl, *m, errors))
                ok = false;
            m_recordGlobalHeaders = prevRecordHeaders;
        }
        return ok;
    }

    b8 ok = checkTemplateParamBounds(classDecl.templateParams, &classDecl, nullptr, errors);
    const TypeLayoutAnalyzer layoutAnalyzer(m_symbols);
    const b8 hasMoveOnlyBase = layoutAnalyzer.classInheritsMoveOnly(classDecl);
    if((classDecl.isExtensible || classDecl.concreteBase) && (classDecl.isExtern || !classDecl.templateParams.empty() || classDecl.isSerialize
        || classDecl.isReflect || classDecl.recordAlignment || hasMoveOnlyBase || !classDecl.assetTypeName.empty()
        || !classDecl.subsystemTypeName.empty() || !classDecl.componentTypeName.empty() || !classDecl.systemTypeName.empty())){
        reportError(errors, classDecl.span, "authored concrete bases require ordinary non-template classes");
        return false;
    }
    if(classDecl.concreteBase){
        b8 hasConstructor = false;
        b8 hasAccessibleDefault = false;
        for(const MethodDecl* ctor : classDecl.concreteBase->methods){
            if(ctor->isConstructor){
                hasConstructor = true;
                hasAccessibleDefault |= ctor->params.empty() && ctor->access != AccessSpecifier::Private;
            }
        }
        if(hasConstructor && !hasAccessibleDefault){
            reportError(errors, classDecl.span, "a derived class requires an accessible default constructor on its concrete base");
            return false;
        }
    }
    if(classDecl.concreteBase && classDecl.isArenaOwner){
        reportError(errors, classDecl.span, "a derived class must use the caller's storage for its concrete base");
        return false;
    }
    if(!classDecl.isExtern && classDecl.assetTypeName.empty() && classDecl.subsystemTypeName.empty() && classDecl.systemTypeName.empty()){
        b8 hasUserCtor = false;
        for(const MethodDecl* m : classDecl.methods){
            if(m && m->isConstructor){
                hasUserCtor = true;
                break;
            }
        }
        if(!hasUserCtor){
            for(const TypeRef* base : classDecl.implementedInterfaces){
                if(!base)
                    continue;
                const ClassDecl* sdk = m_symbols.findPolymorphicSdkInterface(m_symbols.resolveBaseTypeName(base->name));
                if(sdk && __hidden_adhd_type_checker_decl::ExternBaseRequireUserConstructor(*sdk)){
                    reportError(errors, classDecl.span, "a class deriving from an external polymorphic base with required constructor parameters must define a forwarding constructor");
                    return false;
                }
            }
        }
    }
    for(const MStringView peer : classDecl.friendClasses){
        const ClassDecl* known = m_symbols.findClass(peer);
        if(BuiltinTypeSemantics::IsReservedPrimitiveOrContainerTypeName(peer) || (m_symbols.hasTypeSymbol(peer) && (!known || !known->templateParams.empty()))){
            reportError(errors, classDecl.span, "a friend must name a non-template peer class");
            ok = false;
        }
    }


    if(classDecl.isArenaOwner && classDecl.isSerialize){
        reportError(errors, classDecl.span, "'[arena]' class cannot be marked '[serialize]' (binary-serialized structs cannot own an arena)");
        ok = false;
    }
    if(!classDecl.isExtern && hasMoveOnlyBase){
        if(classDecl.isArenaOwner || classDecl.isSerialize || classDecl.recordAlignment || !classDecl.assetTypeName.empty()
            || !classDecl.systemTypeName.empty() || !classDecl.subsystemTypeName.empty() || !classDecl.componentTypeName.empty()){
            reportError(errors, classDecl.span, "'MoveOnly' requires an ordinary value class");
            ok = false;
        }
        for(const TypeRef* iface : classDecl.implementedInterfaces){
            if(iface && layoutAnalyzer.interfaceInheritsNoCopy(*iface)){
                reportError(errors, classDecl.span, "class cannot inherit from both 'NoCopy' and 'MoveOnly'");
                ok = false;
                break;
            }
        }
    }

    if(!classDecl.assetTypeName.empty()){
        if(classDecl.isSerialize){
            reportError(errors, classDecl.span, "'[asset(\"...\")]' class cannot be marked '[serialize]' (assets implement 'TypedAsset<T>' with 'loadBinary')");
            ok = false;
        }
        if(!classDecl.templateParams.empty()){
            reportError(errors, classDecl.span, "'[asset(\"...\")]' class cannot be a template");
            ok = false;
        }
    }

    if(!classDecl.systemTypeName.empty()){
        if(classDecl.isSerialize){
            reportError(errors, classDecl.span, "'[system(\"...\")]' class cannot be marked '[serialize]' (systems implement 'ISystem')");
            ok = false;
        }
        if(!classDecl.assetTypeName.empty() || !classDecl.subsystemTypeName.empty() || !classDecl.componentTypeName.empty()){
            reportError(errors, classDecl.span, "'[system(\"...\")]' cannot be combined with asset, subsystem, or component attributes");
            ok = false;
        }
        if(!classDecl.templateParams.empty()){
            reportError(errors, classDecl.span, "'[system(\"...\")]' class cannot be a template");
            ok = false;
        }
    }

    if(!classDecl.subsystemTypeName.empty()){
        if(classDecl.isSerialize || !classDecl.assetTypeName.empty() || !classDecl.componentTypeName.empty() || !classDecl.templateParams.empty() || !classDecl.implementedInterfaces.empty() || !classDecl.methods.empty()){
            reportError(errors, classDecl.span, "'[subsystem(\"...\")]' class may only declare 'public' AssetRef<T> or Vector<AssetRef<T>> fields");
            ok = false;
        }
        for(const FieldDecl* field : classDecl.fields){
            if(!field)
                continue;
            if(field->access != AccessSpecifier::Public || field->defaultExpr || field->hasCtorInit || !field->type){
                reportError(errors, field->span, "'[subsystem(\"...\")]' field must be 'public' without an inline initializer");
                ok = false;
                continue;
            }
            MStringView assetName;
            b8 isVectorField = false;
            if(!AssetTypeAnalyzer(m_symbols).tryResolveSubsystemFieldAssetType(*field, assetName, isVectorField)){
                reportError(errors, field->span, "'[subsystem(\"...\")]' field must have type 'AssetRef<TAsset>' or 'Vector<AssetRef<TAsset>>'");
                ok = false;
            }
        }
    }

    if(!classDecl.componentTypeName.empty()){
        if(classDecl.isSerialize || !classDecl.assetTypeName.empty() || !classDecl.subsystemTypeName.empty() || !classDecl.systemTypeName.empty()){
            reportError(errors, classDecl.span, "'[component(\"...\")]' cannot be combined with '[serialize]', '[asset(\"...\")]', '[subsystem(\"...\")]', or '[system(\"...\")]'");
            ok = false;
        }
    }

    MVector<const MethodDecl*> matchedOverrideImpls(m_arena);
    for(usize i = 0u; i < classDecl.implementedInterfaces.size(); ++i){
        TypeRef* ifaceType = classDecl.implementedInterfaces[i];
        if(!ifaceType)
            continue;
        if(TypeComparator(m_symbols).hasEquivalentInPrefix(Span<const TypeRef* const>(classDecl.implementedInterfaces.data(), i), ifaceType)){
            reportError(errors, classDecl.span, "duplicate implemented interface in class declaration");
            ok = false;
        }
        const MStringView ifaceName = m_symbols.resolveBaseTypeName(ifaceType->name);
        if(const ClassDecl* baseCls = m_symbols.findClass(ifaceName)){
            if(!classDecl.isExtern && !baseCls->isExtensible && !(baseCls->isExtern && (baseCls->isPolymorphicBase || baseCls->isEmptyBase))){
                reportError(errors, classDecl.span, "concrete class inheritance is prohibited in adhd; classes are implicitly final and may only implement interfaces");
                ok = false;
            }
            recordRequiredHeader(baseCls->requiredHeader);
            continue;
        }
        if(!m_symbols.findInterface(ifaceName)){
            const BuiltinObjectTypeInfo* builtinObj = FindBuiltinObjectType(ifaceName);
            const b8 isBuiltinInterface = IsNonCopyableBaseInterfaceName(ifaceName) || (builtinObj && (builtinObj->isPolymorphicBase || builtinObj->isEmptyBase));
            if(
                (!classDecl.isExtern && !isBuiltinInterface)
                || m_symbols.findEnum(ifaceName)
                || FindBuiltinEnum(ifaceName)
                || BuiltinTypeSemantics::IsScalarType(ifaceName)
                || (builtinObj && !builtinObj->isPolymorphicBase && !builtinObj->isEmptyBase)
                || FindBuiltinGenericType(ifaceName)
                || SymbolTable::IsSimdType(ifaceName)
                || SymbolTable::IsUnalignedVectorType(ifaceName)
            ){
                reportError(errors, ifaceType->span, "unknown interface in class implementation list; classes may only implement declared 'interface' types");
                ok = false;
            }
            else if(!checkTypeRef(*ifaceType, &classDecl, nullptr, errors)){
                ok = false;
            }
            continue;
        }
        if(!checkTypeRef(*ifaceType, &classDecl, nullptr, errors))
            ok = false;
        if(classDecl.isExtern)
            continue;
        MVector<MethodDecl*> requiredInterfaceMethods(m_arena);
        m_symbols.collectAllInterfaceMethods(*ifaceType, requiredInterfaceMethods);
        const TypeRef* resolvedIfaceType = m_symbols.unwrapTypeAlias(ifaceType);
        const InterfaceDecl* directIfaceDecl = m_symbols.findInterface(ifaceName);
        const Span<const TemplateParamDecl> ifaceParams = directIfaceDecl ? Span<const TemplateParamDecl>(directIfaceDecl->templateParams) : Span<const TemplateParamDecl>{};
        const Span<const TypeArg> ifaceArgs = resolvedIfaceType ? Span<const TypeArg>(resolvedIfaceType->templateArgs) : Span<const TypeArg>(ifaceType->templateArgs);

        for(MethodDecl* req : requiredInterfaceMethods){
            MethodDecl* impl = nullptr;
            for(MethodDecl* m : classDecl.methods){
                if(!m->isConstructor && !m->isDestructor && m->templateParams.empty() && m->isOperator == req->isOperator && m->name == req->name && m->params.size() == req->params.size()){
                    const b8 exactParamsMatch = (m->isConst == req->isConst)
                        && TypeComparator(m_symbols).doParamListsMatchWithSubst(m->params, req->params, ifaceParams, ifaceArgs);
                    if(exactParamsMatch){
                        impl = m;
                        break;
                    }
                    b8 alreadyMatched = false;
                    for(const MethodDecl* prevMatched : matchedOverrideImpls){
                        if(prevMatched == m){
                            alreadyMatched = true;
                            break;
                        }
                    }
                    if(!alreadyMatched && (!impl || m->isConst == req->isConst))
                        impl = m;
                }
            }
            if(!impl){
                reportError(errors, classDecl.span, "class does not implement required interface method");
                ok = false;
            }
            else{
                matchedOverrideImpls.push_back(impl);
                if(!impl->isOverride){
                    reportError(errors, impl->span, "method implementing an interface contract must be explicitly marked 'override'");
                    ok = false;
                }
                if(impl->access != AccessSpecifier::Public){
                    reportError(errors, impl->span, "method implementing an interface contract must be 'public'");
                    ok = false;
                }
                if(impl->isConst != req->isConst){
                    reportError(errors, impl->span, "override method 'const' qualifier does not match interface contract");
                    ok = false;
                }
                if(!TypeComparator(m_symbols).areEquivalentWithSubst(impl->returnType, req->returnType, ifaceParams, ifaceArgs)){
                    reportError(errors, impl->span, "override method return type does not match interface contract");
                    ok = false;
                }
                if(usize mismatchIdx = 0u; !TypeComparator(m_symbols).doParamListsMatchWithSubst(impl->params, req->params, ifaceParams, ifaceArgs, &mismatchIdx)){
                    reportError(errors, impl->params[mismatchIdx].span, "override method parameter 'in'/'mut' mode or type does not match interface contract");
                    ok = false;
                }
            }
        }
    }

    for(MethodDecl* m : classDecl.methods){
        if(
            !classDecl.systemTypeName.empty()
            && !m->isConstructor
            && !m->isDestructor
            && m->templateParams.empty()
            && ContractSemantics::IsAutoOverrideMethod(ClassRoleKind::System, m->name)
        ){
            m->isOverride = true;
        }
        if(m->isOverride){
            if(!m->templateParams.empty()){
                reportError(errors, m->span, "templated methods cannot be marked 'override'");
                ok = false;
                continue;
            }
            b8 matchesInterface = false;
            for(const MethodDecl* matchedImpl : matchedOverrideImpls){
                if(matchedImpl == m){
                    matchesInterface = true;
                    break;
                }
            }
            if(!matchesInterface && classDecl.concreteBase){
                const usize arity = m->params.size();
                const MethodDecl* inherited = m_symbols.findClassMethod(*classDecl.concreteBase, m->name, &arity, m->isConst);
                if(inherited && inherited->isOverride && m->isConst == inherited->isConst
                    && TypeComparator(m_symbols).areEquivalent(m->returnType, inherited->returnType)
                    && TypeComparator(m_symbols).doParamListsMatchWithSubst(m->params, inherited->params, {}, {})){
                    matchesInterface = true;
                    for(usize index = 0u; index < arity; ++index)
                        m->params[index].cppConstReference |= inherited->params[index].cppConstReference;
                }
            }
            for(const TypeRef* baseType : classDecl.implementedInterfaces){
                if(!baseType)
                    continue;
                const MStringView baseName = m_symbols.resolveBaseTypeName(baseType->name);
                if(const ClassDecl* sdk = m_symbols.findPolymorphicSdkInterface(baseName)){
                    __hidden_adhd_type_checker_decl::MatchPolymorphicSdkOverride(*sdk, *m, m_symbols, matchesInterface);
                    continue;
                }
                const auto* signature = FindBuiltinReceiverSignature(baseName, m->name);
                if(!signature || signature->arity != m->params.size())
                    continue;
                for(usize pi = 0u; pi < m->params.size(); ++pi)
                    m->params[pi].cppConstReference |= (signature->cppConstReferenceMask & (1u << pi)) != 0u;
            }
            if(!matchesInterface && !classDecl.systemTypeName.empty()){
                const ClassRoleContractInfo* sysContract = ContractSemantics::FindClassRoleContract(ClassRoleKind::System);
                if(sysContract){
                    if(const ClassDecl* sdk = m_symbols.findPolymorphicSdkInterface(sysContract->implicitInterfaceAdhdName)){
                        __hidden_adhd_type_checker_decl::MatchPolymorphicSdkOverride(*sdk, *m, m_symbols, matchesInterface);
                    }
                    else if(FindBuiltinReceiverMethod(sysContract->implicitInterfaceAdhdName, m->name)){
                        matchesInterface = true;
                    }
                }
            }
            if(!matchesInterface){
                for(const TypeRef* ifaceType : classDecl.implementedInterfaces){
                    if(!ifaceType)
                        continue;
                    const MStringView ifaceName = m_symbols.resolveBaseTypeName(ifaceType->name);
                    if((!classDecl.concreteBase || classDecl.concreteBase->name != ifaceName) && !m_symbols.findInterface(ifaceName) && !IsNonCopyableBaseInterfaceName(ifaceName)){
                        matchesInterface = true;
                        break;
                    }
                }
            }
            if(!matchesInterface){
                reportError(errors, m->span, "method marked 'override' does not match any method in an implemented interface");
                ok = false;
            }
        }
    }

    b8 hasConstructor = false;
    for(MethodDecl* m : classDecl.methods){
        if(m->isConstructor){
            hasConstructor = true;
            if(m->hasBody && !m->isImported && !checkConstructorInitialization(classDecl, *m, errors))
                ok = false;
        }
    }

    for(usize i = 0u; i < classDecl.fields.size(); ++i){
        FieldDecl* field = classDecl.fields[i];
        if(!field)
            continue;
        for(usize j = 0u; j < i; ++j){
            if(classDecl.fields[j] && classDecl.fields[j]->name == field->name){
                reportError(errors, field->span, "duplicate class member field name");
                ok = false;
                break;
            }
        }
        if(field->type){
            if(!checkTypeRef(*field->type, &classDecl, nullptr, errors))
                ok = false;
            if(!classDecl.isExtern && !classDecl.isImported){
                const MStringView baseFieldType = m_symbols.resolveBaseTypeName(field->type->name);
                if(m_symbols.resolveRefMode(field->type) == ParamPassingMode::None && (m_symbols.findInterface(baseFieldType) || m_symbols.isAbstractBuiltinType(baseFieldType))){
                    reportError(errors, field->span, "class member of 'interface' type must specify 'in' or 'mut'; interfaces cannot be stored by value");
                    ok = false;
                }
                if(TypeLayoutAnalyzer(m_symbols).containsSimdRegisterType(*field->type)){
                    reportError(errors, field->span, "class member cannot hold SIMD calculation type ('VectorSingle', 'VectorDouble', 'MatrixSingle', 'MatrixDouble'); use memory-layout types instead");
                    ok = false;
                }
                if(field->isRowMajor && !SymbolTable::IsSimdMatrixType(baseFieldType) && !FindTemplateParam(&classDecl, nullptr, field->type->name)){
                    reportError(errors, field->span, "'[row_major]' requires a matrix type");
                    ok = false;
                }
                if(field->isGloballyCoherent && !__hidden_adhd_type_checker_decl::IsValidGloballyCoherentTarget(*field->type, ParamPassingMode::Mut, false, m_symbols)){
                    reportError(errors, field->span, "'[globallycoherent]' on a field requires a writable GPU handle ('GpuBuffer<T>', 'GpuSpan<T>', 'GpuRWRawBuffer', 'GpuRWTexture*') or struct containing writable GPU handles");
                    ok = false;
                }
            }
        }
        const TypeRef* unwrappedFieldType = field->type ? m_symbols.unwrapTypeAlias(field->type) : nullptr;
        MethodDecl fieldInitDummy(m_arena);
        MVector<ScopedVarInfo> emptyScope(m_arena);
        if(field->defaultExpr || field->hasCtorInit){
            const ParamPassingMode::Enum fieldRefMode = field->type ? m_symbols.resolveRefMode(field->type) : ParamPassingMode::None;
            const b8 savedClassArenaCtx = m_inClassArenaContext;
            m_inClassArenaContext = true;
            if(field->defaultExpr){
                if(!LambdaCaptureAnalyzer(m_arena, emptyScope, m_symbols).bindFuncTarget(field->type, field->defaultExpr, errors))
                    ok = false;
                if(!checkExpr(&classDecl, emptyScope, fieldRefMode == ParamPassingMode::Mut, fieldInitDummy, *field->defaultExpr, errors))
                    ok = false;
                if(fieldRefMode == ParamPassingMode::In && isRvalueTemporaryExpr(&classDecl, &fieldInitDummy, *field->defaultExpr, emptyScope)){
                    reportError(errors, field->span, "cannot bind 'in' reference member default initializer to a literal or rvalue temporary");
                    ok = false;
                }
            }
            if(field->hasCtorInit){
                if(!ConstructorArgumentChecker(*this).check(&classDecl, unwrappedFieldType, emptyScope, field->span, fieldInitDummy, field->ctorArgs, errors))
                    ok = false;
            }
            m_inClassArenaContext = savedClassArenaCtx;
        }

        if(!classDecl.isExtern && !classDecl.isImported && !field->isStatic && !hasFieldInlineOrAutoDefault(classDecl, *field) && !hasConstructor){
            reportError(errors, field->span, "class member has no inline default value and class defines no constructor to initialize it");
            ok = false;
        }
    }

    for(usize i = 0u; i < classDecl.methods.size(); ++i){
        MethodDecl* m = classDecl.methods[i];
        if(!m)
            continue;
        if(!classDecl.isExtern && !m->isExtern){
            if(!m->isConstructor && !m->isDestructor && !m->isOperator && !m->name.empty() && !IsAsciiLower(m->name[0])){
                reportError(errors, m->span, "member function name must start with a lowercase letter");
                ok = false;
            }
            for(usize j = 0u; j < i; ++j){
                const MethodDecl* prev = classDecl.methods[j];
                if(
                    prev
                    && prev->isConstructor == m->isConstructor
                    && prev->isDestructor == m->isDestructor
                    && prev->isOperator == m->isOperator
                    && prev->name == m->name
                    && prev->isConst == m->isConst
                    && prev->templateParams.size() == m->templateParams.size()
                    && TypeComparator(m_symbols).doParamListsMatch(prev->params, m->params)
                ){
                    reportError(errors, m->span, "duplicate class method declaration with identical signature");
                    ok = false;
                    break;
                }
            }
        }
        if(!checkCallableSignature(&classDecl, *m, errors))
            ok = false;
        if(!m->hasBody){
            if(!classDecl.isImported && !classDecl.isExtern && !m->isExtern){
                if(!classDecl.templateParams.empty() || !m->templateParams.empty() || m->hasSynthesizedArenaParams){
                    reportError(errors, m->span, "templated or arena-polymorphic class method must define its body in the declaring class file");
                    ok = false;
                }
            }
            continue;
        }
        if(m->isImported || m->isExtern || classDecl.isExtern)
            continue;
        const b8 deferMethodBody = classDecl.isCookDeferred || m->isCookDeferred;
        if(!deferMethodBody){
            const b8 prevRecordHeaders = m_recordGlobalHeaders;
            m_recordGlobalHeaders = true;
            if(!m_parallelValidator.validateMethod(*m, errors))
                ok = false;
            if(!checkMethodBody(&classDecl, *m, errors))
                ok = false;
            m_recordGlobalHeaders = prevRecordHeaders;
        }
    }

    if(classDecl.isMaterialBlock()){
        if(!MaterialMetadataExtractor::ValidateMaterialBlockClass(classDecl, m_symbols, m_arena, errors))
            ok = false;
    }
    if(classDecl.isMaterialInterface){
        if(!MaterialMetadataExtractor::ValidateMaterialInterfaceClass(classDecl, m_symbols, m_arena, errors))
            ok = false;
    }

    if(classDecl.isGpuPipeline){
        if(!classDecl.fields.empty()){
            reportError(errors, classDecl.fields[0]->span, "'[gpu_pipeline]' class cannot declare fields; pass parameters to stage methods");
            ok = false;
        }
        MVector<MStringView> seenStages(m_arena);
        const MethodDecl* vsMethod = nullptr;
        const MethodDecl* msMethod = nullptr;
        const MethodDecl* fsMethod = nullptr;
        struct SeenPushParam{
            const ParamDecl* param;
        };
        MVector<SeenPushParam> seenPushParams(m_arena);

        for(const MethodDecl* m : classDecl.methods){
            if(!m)
                continue;
            if(m->isConstructor || m->isDestructor || m->isOperator || !m->templateParams.empty()){
                reportError(errors, m->span, "'[gpu_pipeline]' cannot declare constructors, destructors, operators, or template methods");
                ok = false;
                continue;
            }
            if(m->access != AccessSpecifier::Public)
                continue;
            if(!SymbolTable::IsValidShaderStageName(m->name)){
                reportError(errors, m->span, "'public' method in '[gpu_pipeline]' must be a shader stage name ('vertex', 'fragment', 'mesh', 'amplification', 'compute', etc.)");
                ok = false;
                continue;
            }
            if(ContainsStringView(seenStages, m->name)){
                reportError(errors, m->span, "duplicate shader stage method in '[gpu_pipeline]'");
                ok = false;
                continue;
            }
            seenStages.push_back(m->name);
            if(m->name == "vertex")
                vsMethod = m;
            else if(m->name == "mesh")
                msMethod = m;
            else if(m->name == "fragment")
                fsMethod = m;

            for(usize pi = 0u; pi < m->params.size(); ++pi){
                const ParamDecl& p = m->params[pi];
                if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(classDecl, *m, pi, p, m_symbols))
                    continue;
                if(!p.type)
                    continue;
                MStringView gpuParamErr;
                if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*p.type, p.mode, m_symbols, gpuParamErr)){
                    reportError(errors, p.span, gpuParamErr);
                    ok = false;
                    continue;
                }
                const SeenPushParam* prevPush = nullptr;
                for(const SeenPushParam& existing : seenPushParams){
                    if(existing.param->name == p.name){
                        prevPush = &existing;
                        break;
                    }
                }
                if(prevPush){
                    if(prevPush->param->mode != p.mode || !TypeComparator(m_symbols).areEquivalent(prevPush->param->type, p.type)){
                        reportError(errors, p.span, "shared parameter across '[gpu_pipeline]' stages must have matching 'in'/'mut' mode and type");
                        ok = false;
                    }
                }
                else{
                    seenPushParams.push_back(SeenPushParam{ &p });
                }
            }
        }

        if(seenStages.empty()){
            reportError(errors, classDecl.span, "'[gpu_pipeline]' must define at least one 'public' shader stage method");
            ok = false;
        }

        if(vsMethod){
            if(!vsMethod->params.empty() && vsMethod->params[0].type && vsMethod->params[0].mode == ParamPassingMode::In
                && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(classDecl, *vsMethod, 0u, vsMethod->params[0], m_symbols)
                && vsMethod->params[0].shaderSemantic.empty()){
                const TypeRef* inUnwrapped = m_symbols.unwrapTypeAlias(vsMethod->params[0].type);
                const MStringView inBase = m_symbols.resolveBaseTypeName(inUnwrapped ? inUnwrapped->name : vsMethod->params[0].type->name);
                if(ClassDecl* inCls = m_symbols.findClass(inBase); inCls && !inCls->isExtern && !inCls->isGpuPipeline)
                    inCls->isGpuStageIo = true;
            }
            const TypeRef* vsRetUnwrapped = vsMethod->returnType ? m_symbols.unwrapTypeAlias(vsMethod->returnType) : nullptr;
            const MStringView vsRetBase = vsRetUnwrapped ? m_symbols.resolveBaseTypeName(vsRetUnwrapped->name) : MStringView{};
            ClassDecl* vsOutCls = !vsRetBase.empty() ? m_symbols.findClass(vsRetBase) : nullptr;
            if(!vsOutCls || vsOutCls->isExtern || vsOutCls->isGpuPipeline){
                reportError(errors, vsMethod->span, "'vertex' stage in '[gpu_pipeline]' must return a stage output class");
                ok = false;
            }
            else{
                vsOutCls->isGpuStageIo = true;
                if(fsMethod){
                    const TypeRef* fsInUnwrapped = (!fsMethod->params.empty() && fsMethod->params[0].type) ? m_symbols.unwrapTypeAlias(fsMethod->params[0].type) : nullptr;
                    const MStringView fsInBase = fsInUnwrapped ? m_symbols.resolveBaseTypeName(fsInUnwrapped->name) : MStringView{};
                    if(fsMethod->params.empty() || fsMethod->params[0].mode != ParamPassingMode::In || fsInBase != vsOutCls->name){
                        reportError(errors, fsMethod->span, "'fragment' stage first parameter must match the 'in' output class returned by 'vertex'");
                        ok = false;
                    }
                }
            }
        }
        else if(msMethod){
            const TypeRef* meshVertType = nullptr;
            for(const ParamDecl& p : msMethod->params){
                if(!p.type)
                    continue;
                const TypeRef* pu = m_symbols.unwrapTypeAlias(p.type);
                const MStringView pb = pu ? m_symbols.resolveBaseTypeName(pu->name) : MStringView{};
                if(pb == "OutputVertices" && pu->templateArgs.size() >= 2u && pu->templateArgs[0].type){
                    meshVertType = m_symbols.unwrapTypeAlias(pu->templateArgs[0].type);
                    break;
                }
            }
            ClassDecl* meshVertCls = meshVertType ? m_symbols.findClass(m_symbols.resolveBaseTypeName(meshVertType->name)) : nullptr;
            if(meshVertCls && !meshVertCls->isExtern && !meshVertCls->isGpuPipeline){
                meshVertCls->isGpuStageIo = true;
                if(fsMethod){
                    const TypeRef* fsInUnwrapped = (!fsMethod->params.empty() && fsMethod->params[0].type) ? m_symbols.unwrapTypeAlias(fsMethod->params[0].type) : nullptr;
                    const MStringView fsInBase = fsInUnwrapped ? m_symbols.resolveBaseTypeName(fsInUnwrapped->name) : MStringView{};
                    if(fsMethod->params.empty() || fsMethod->params[0].mode != ParamPassingMode::In || fsInBase != meshVertCls->name){
                        reportError(errors, fsMethod->span, "'fragment' stage first parameter must match 'OutputVertices' vertex class of 'mesh'");
                        ok = false;
                    }
                }
            }
        }
        else if(fsMethod && !fsMethod->params.empty() && fsMethod->params[0].type && fsMethod->params[0].mode == ParamPassingMode::In
            && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(classDecl, *fsMethod, 0u, fsMethod->params[0], m_symbols)
            && fsMethod->params[0].shaderSemantic.empty()){
            const TypeRef* fsInUnwrapped = m_symbols.unwrapTypeAlias(fsMethod->params[0].type);
            const MStringView fsInBase = fsInUnwrapped ? m_symbols.resolveBaseTypeName(fsInUnwrapped->name) : MStringView{};
            if(ClassDecl* fsInCls = m_symbols.findClass(fsInBase); fsInCls && !fsInCls->isExtern && !fsInCls->isGpuPipeline)
                fsInCls->isGpuStageIo = true;
        }
    }

    return ok;
}

b8 TypeChecker::checkConstructorInitialization(ClassDecl& classDecl, MethodDecl& ctor, MVector<ParseError>& errors){
    b8 ok = true;
    MVector<MStringView> assignedMembers(m_arena);
    MVector<SourceSpan> assignedSpans(m_arena);
    __hidden_adhd_type_checker_decl::CollectAssignedThisMembers(ctor.body, assignedMembers, assignedSpans);

    for(usize i = 0u; i < assignedMembers.size(); ++i){
        const FieldDecl* field = SymbolTable::FindClassField(classDecl, assignedMembers[i]);
        if(!field || field->declaringClass != &classDecl)
            continue;
        if(field->defaultExpr != nullptr || field->hasCtorInit){
            reportError(errors, assignedSpans[i], "double-initialization is prohibited in adhd; member already has an inline default value");
            ok = false;
        }
    }

    for(const FieldDecl* field : classDecl.fields){
        if(hasFieldInlineOrAutoDefault(classDecl, *field))
            continue;

        if(!__hidden_adhd_type_checker_decl::IsMemberDefinitelyInitializedInStmts(ctor.body, field->name)){
            reportError(errors, ctor.span, "constructor must initialize all class members that do not have an inline default value");
            ok = false;
        }
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

