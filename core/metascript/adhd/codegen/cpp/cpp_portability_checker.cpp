// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "cpp_portability_checker.h"
#include "../../material_metadata.h"
#include "../../sema/type_comparator.h"
#include "../../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 CppPortabilityChecker::checkTranslationUnit(const TranslationUnit& unit, MVector<ParseError>& errors)const{
    b8 ok = true;

    const TypeComparator comparator(m_symbols);
    const auto checkRegisterOverloads = [&](const auto& methods){
        const auto native = [](const MethodDecl* method)noexcept{
            return method && !method->isExtern && !method->isGpuOnly && !method->numericSpecialization;
        };
        const auto registerName = [&](const ParamDecl& param)noexcept{
            return param.type ? m_symbols.resolveBaseTypeName(param.type->name) : MStringView{};
        };
        for(const MethodDecl* method : methods){
            if(!native(method))
                continue;
            b8 hasVector = false;
            for(const ParamDecl& param : method->params){
                const MStringView name = registerName(param);
                if(name == "VectorHalf" || name == "VectorSingle"){
                    hasVector = true;
                    break;
                }
            }
            if(!hasVector)
                continue;
            for(const MethodDecl* other : methods){
                if(other == method)
                    break;
                if(!native(other) || (method->isImported && other->isImported)
                    || method->name != other->name || method->cppNamespace != other->cppNamespace
                    || method->isConst != other->isConst || method->params.size() != other->params.size()
                    || method->templateParams.size() != other->templateParams.size())
                    continue;
                b8 collision = false;
                for(usize i = 0u; i < method->params.size(); ++i){
                    const ParamDecl& a = method->params[i];
                    const ParamDecl& b = other->params[i];
                    if(a.mode == b.mode && comparator.areEquivalent(a.type, b.type))
                        continue;
                    const MStringView lhs = registerName(a);
                    const MStringView rhs = registerName(b);
                    const b8 halfToSingle = lhs == "VectorHalf" && rhs == "VectorSingle";
                    const b8 singleToHalf = lhs == "VectorSingle" && rhs == "VectorHalf";
                    if(a.mode != b.mode || !(halfToSingle || singleToHalf)){
                        collision = false;
                        break;
                    }
                    collision = true;
                }
                if(collision){
                    ReportAdhdDiagnostic(m_arena, errors, method->isImported ? other->span : method->span,
                        "CPU overloads cannot differ only by VectorHalf and VectorSingle parameters because both use the same native register type");
                    ok = false;
                }
            }
        }
    };
    checkRegisterOverloads(unit.freeFunctions);

    for(const TypeAliasDecl* alias : unit.typeAliases){
        if(!alias || alias->isImported || alias->isGpuOnly)
            continue;
        if(alias->aliasedType && !checkTypeRef(*alias->aliasedType, alias->span, errors))
            ok = false;
    }

    for(const Stmt* gc : unit.globalConstants){
        if(!gc || gc->isImported || gc->isExtern || gc->isGpuOnly)
            continue;
        if(gc->varType && !checkTypeRef(*gc->varType, gc->span, errors))
            ok = false;
        if(gc->expr && !checkExpr(*gc->expr, errors))
            ok = false;
        for(const Expr* arg : gc->arguments){
            if(arg && !checkExpr(*arg, errors))
                ok = false;
        }
    }

    for(const InterfaceDecl* iface : unit.interfaces){
        if(!iface || iface->isImported || iface->isExtern || iface->isGpuOnly)
            continue;
        checkRegisterOverloads(iface->methods);
        for(const MethodDecl* method : iface->methods){
            if(method && !method->isGpuOnly && !checkCallable(*method, errors))
                ok = false;
        }
    }

    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || cls->isGpuOnly)
            continue;
        checkRegisterOverloads(cls->methods);
        for(const FieldDecl* field : cls->fields){
            if(!field)
                continue;
            if(HasShaderFieldAttrs(*field)){
                ReportAdhdDiagnostic(m_arena, errors, field->span, "shader field attributes ('semantic', 'vertex_*', interpolation qualifiers) can only be used in GPU/shader types");
                ok = false;
            }
            if(field->type && !checkTypeRef(*field->type, field->span, errors))
                ok = false;
            if(field->defaultExpr && !checkExpr(*field->defaultExpr, errors))
                ok = false;
            for(const Expr* arg : field->ctorArgs){
                if(arg && !checkExpr(*arg, errors))
                    ok = false;
            }
        }
        for(const MethodDecl* method : cls->methods){
            if(method && !method->isImported && !method->isExtern && !method->isGpuOnly && !method->isSynthesizedMaterialMethod && !checkCallable(*method, errors))
                ok = false;
        }
    }

    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !fn->isImported && !fn->isExtern && !fn->isGpuOnly && !checkCallable(*fn, errors))
            ok = false;
    }

    for(const MethodDecl* method : unit.outOfLineMethods){
        if(method && !method->isImported && !method->isExtern && !method->isGpuOnly && !checkCallable(*method, errors))
            ok = false;
    }

    return ok;
}

b8 CppPortabilityChecker::checkTypeRef(const TypeRef& typeRef, const SourceSpan& span, MVector<ParseError>& errors)const{
    b8 ok = true;
    if(typeRef.isFuncType){
        if(typeRef.funcReturnType && !checkTypeRef(*typeRef.funcReturnType, span, errors))
            ok = false;
        for(const FuncParamType& fp : typeRef.funcParams){
            if(fp.type && !checkTypeRef(*fp.type, span, errors))
                ok = false;
        }
        return ok;
    }

    const MStringView baseName = m_symbols.resolveBaseTypeName(typeRef.name);
    if(IsShaderOnlyBuiltinType(typeRef.name) || IsShaderOnlyBuiltinType(baseName)){
        ReportAdhdDiagnostic(m_arena, errors, span, "shader-only type (textures/buffers/raytracing handles) cannot be used in CPU code");
        ok = false;
    }

    if(
        IsDeclSlangOnly(m_symbols.findClass(baseName))
        || IsDeclSlangOnly(m_symbols.findEnum(baseName))
        || IsDeclSlangOnly(m_symbols.findInterface(baseName))
        || IsDeclSlangOnly(m_symbols.findTypeAlias(typeRef.name))
    ){
        ReportAdhdDiagnostic(m_arena, errors, span, "Slang-only 'extern' type cannot be used in CPU code; add '[cpp_header]' / '[cpp_name]' to bind a C++ peer");
        ok = false;
    }

    for(const TypeArg& arg : typeRef.templateArgs){
        if(arg.type && !checkTypeRef(*arg.type, span, errors))
            ok = false;
    }
    return ok;
}

b8 CppPortabilityChecker::checkCallable(const MethodDecl& method, MVector<ParseError>& errors)const{
    b8 ok = true;

    if(HasShaderMethodAttrs(method)){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "shader stage and entrypoint attributes cannot be compiled as normal CPU callables");
        ok = false;
    }

    for(const TemplateParamDecl& tp : method.templateParams){
        for(const TypeRef* bound : tp.interfaceBounds){
            if(bound && !checkTypeRef(*bound, method.span, errors))
                ok = false;
        }
        if(tp.constValueType && !checkTypeRef(*tp.constValueType, method.span, errors))
            ok = false;
    }

    if(method.returnType && !checkTypeRef(*method.returnType, method.span, errors))
        ok = false;

    for(const ParamDecl& param : method.params){
        if(HasShaderParamAttrs(param)){
            ReportAdhdDiagnostic(m_arena, errors, param.span, "shader parameter attributes ('semantic', 'globallycoherent', interpolation qualifiers) can only be used in GPU/shader callables");
            ok = false;
        }
        if(param.type && !checkTypeRef(*param.type, param.span, errors))
            ok = false;
    }

    for(const Stmt* s : method.body){
        if(s && !checkStmt(*s, errors))
            ok = false;
    }

    return ok;
}

b8 CppPortabilityChecker::checkStmt(const Stmt& stmt, MVector<ParseError>& errors)const{
    b8 ok = true;

    if(stmt.isGroupShared){
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "'[groupshared]' local variable can only be used inside GPU/shader code");
        ok = false;
    }
    if(stmt.loopHint != LoopHintKind::None){
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "shader loop attributes ('unroll', 'loop') can only be used inside GPU/shader code");
        ok = false;
    }
    if(stmt.branchHint != BranchHintKind::None){
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "shader branch attributes ('branch', 'flatten') can only be used inside GPU/shader code");
        ok = false;
    }
    if(stmt.kind == StmtKind::Discard){
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "'discard' statement can only be used inside a shader");
        ok = false;
    }
    if(stmt.kind == StmtKind::GpuFor){
        if(stmt.gpuCommandExpr && !checkExpr(*stmt.gpuCommandExpr, errors))
            ok = false;
        if(stmt.gpuForIndirectBuf && !checkExpr(*stmt.gpuForIndirectBuf, errors))
            ok = false;
        if(stmt.gpuForIndirectOffset && !checkExpr(*stmt.gpuForIndirectOffset, errors))
            ok = false;
        if(stmt.gpuForRangeExpr && !checkExpr(*stmt.gpuForRangeExpr, errors))
            ok = false;
        const u8 dim = stmt.effectiveGpuForDim();
        for(u8 axis = 0u; axis < dim; ++axis){
            if(const Expr* start = stmt.gpuForStarts[axis]; start && !checkExpr(*start, errors))
                ok = false;
            if(const Expr* step = stmt.gpuForSteps[axis]; step && !checkExpr(*step, errors))
                ok = false;
            if(const Expr* cnt = stmt.gpuForCounts[axis]; cnt && !checkExpr(*cnt, errors))
                ok = false;
        }
        if(stmt.gpuCpuThresholdExpr && !checkExpr(*stmt.gpuCpuThresholdExpr, errors))
            ok = false;
        for(const Expr* arg : stmt.arguments){
            if(arg && !checkExpr(*arg, errors))
                ok = false;
        }
        return ok;
    }

    if(stmt.varType && !checkTypeRef(*stmt.varType, stmt.span, errors))
        ok = false;
    if(stmt.initStmt && !checkStmt(*stmt.initStmt, errors))
        ok = false;
    if(stmt.condition && !checkExpr(*stmt.condition, errors))
        ok = false;
    if(stmt.stepExpr && !checkExpr(*stmt.stepExpr, errors))
        ok = false;
    if(stmt.expr && !checkExpr(*stmt.expr, errors))
        ok = false;
    for(const Expr* arg : stmt.arguments){
        if(arg && !checkExpr(*arg, errors))
            ok = false;
    }
    for(const Stmt* s : stmt.statements){
        if(s && !checkStmt(*s, errors))
            ok = false;
    }
    for(const Stmt* s : stmt.elseStatements){
        if(s && !checkStmt(*s, errors))
            ok = false;
    }
    for(const SwitchCase& sc : stmt.switchCases){
        if(sc.matchExpr && !checkExpr(*sc.matchExpr, errors))
            ok = false;
        for(const Stmt* s : sc.statements){
            if(s && !checkStmt(*s, errors))
                ok = false;
        }
    }

    return ok;
}

b8 CppPortabilityChecker::checkExpr(const Expr& expr, MVector<ParseError>& errors)const{
    b8 ok = true;

    if(expr.isGpuHandleIndex){
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "cannot dereference/index GPU buffer or RW texture handles on CPU; pass them to a '[gpu_kernel]' or 'gpu_for'");
        ok = false;
    }

    if(expr.isGpuLoadMaterial() && expr.resolvedMaterialInterface){
        const b8 loadCpuOk = MaterialMetadataExtractor::VisitLoadMaterialDependencies(
            *expr.resolvedMaterialInterface,
            expr.arguments.size() == 1u,
            true,
            m_symbols,
            m_arena,
            [](const ClassDecl* const d)noexcept -> b8{ return !IsDeclNonCpu(d); },
            [](const MethodDecl* const d)noexcept -> b8{ return !IsDeclNonCpu(d); }
        );
        if(!loadCpuOk){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'GpuLoadMaterial' cannot be called from CPU code because its loader or material type is GPU-only");
            ok = false;
        }
    }

    if(expr.isGpuDispatchInterface()){
        if(IsDeclNonCpu(expr.resolvedDispatchInterface) || IsDeclNonCpu(expr.resolvedCallee)){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'GpuDispatchInterface' cannot be called from CPU code because its interface or method is GPU-only");
            ok = false;
        }
        if(expr.lhs && expr.lhs->lhs){
            for(const Expr* dispArg : expr.lhs->lhs->arguments){
                if(dispArg && !checkExpr(*dispArg, errors))
                    ok = false;
            }
        }
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, errors))
                ok = false;
        }
        return ok;
    }

    if(expr.kind == ExprKind::Identifier && expr.isBuiltinConstant){
        if(const BuiltinGlobalConstantInfo* constInfo = FindBuiltinGlobalConstant(expr.text); constInfo && constInfo->isShaderOnly){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "shader-only intrinsic constant cannot be used in CPU code");
            ok = false;
        }
    }
    else if(expr.kind == ExprKind::Identifier && !expr.isBuiltinConstant && m_symbols.findShaderGlobal(expr.text) != nullptr){
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "cannot access shader global from CPU code");
        ok = false;
    }
    else if(expr.kind == ExprKind::Identifier && !expr.isBuiltinConstant){
        if(const Stmt* gc = m_symbols.findGlobalConstant(expr.text)){
            if(gc->isSpecConst){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "'[spec_const]' specialization constant cannot be used directly in CPU code; read via 'GpuSpecConst', 'GpuSpecConstId', or 'GpuRunCpu'");
                ok = false;
            }
            else if(gc->isExtern && gc->isSlangExtern && !gc->isCppExtern()){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "Slang-only 'extern' constant cannot be used in CPU code");
                ok = false;
            }
        }
    }
    else if(expr.kind == ExprKind::ScopeAccess && !expr.scopeChain.empty()){
        if(const EnumDecl* e = m_symbols.findEnum(expr.scopeChain[0]); e && e->isExtern && e->isSlangExtern && !e->isCppExtern()){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "Slang-only 'extern' enum cannot be used in CPU code");
            ok = false;
        }
        else if(const ClassDecl* c = m_symbols.findClass(expr.scopeChain[0]); c && c->isExtern && c->isSlangExtern && !c->isCppExtern()){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "Slang-only 'extern' class cannot be used in CPU code");
            ok = false;
        }
        else if(!m_symbols.hasTypeSymbol(expr.scopeChain[0])){
            if(const BuiltinEnumInfo* be = FindBuiltinEnum(expr.scopeChain[0]); be && be->isShaderOnly){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "shader-only enum cannot be used in CPU code");
                ok = false;
            }
        }
    }
    else if(expr.kind == ExprKind::Call && !(expr.isGpuHostIntrinsic()) && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
        const MStringView recvBase = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
        if(!m_symbols.hasTypeSymbol(recvBase)){
            if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(recvBase, expr.lhs->text); recvInfo && recvInfo->isShaderOnly){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "shader-only GPU handle or texture method cannot be called in CPU code");
                ok = false;
            }
        }
        else if(expr.isUserCallableCall){
            const usize argCount = expr.arguments.size();
            if(const ClassDecl* cls = m_symbols.findClass(recvBase); cls && cls->isExtern){
                const MethodDecl* m = (expr.resolvedCallee && expr.resolvedCallee->declaringClass == cls)
                    ? expr.resolvedCallee
                    : m_symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                if(m && m->isSlangExtern && !m->isCppExtern()){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "Slang-only 'extern' method cannot be called from CPU code");
                    ok = false;
                }
            }
        }
    }
    else if(expr.kind == ExprKind::Call && expr.isBuiltinCall && !(expr.isGpuHostIntrinsic()) && expr.lhs){
        const BuiltinFunctionInfo* fnInfo = nullptr;
        if(expr.lhs->kind == ExprKind::Identifier)
            fnInfo = FindBuiltinFunction(expr.lhs->text);
        else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u)
            fnInfo = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]);
        if(fnInfo && fnInfo->isShaderOnly){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "shader-only intrinsic function cannot be used in CPU code");
            ok = false;
        }
    }
    else if(expr.kind == ExprKind::Call && expr.isUserCallableCall && !(expr.isGpuHostIntrinsic()) && expr.lhs && expr.lhs->kind == ExprKind::Identifier){
        const usize argCount = expr.arguments.size();
        const MethodDecl* fn = (expr.resolvedCallee && !expr.resolvedCallee->declaringClass)
            ? expr.resolvedCallee
            : m_symbols.findFreeFunction(expr.lhs->text, &argCount);
        if(!fn)
            fn = m_symbols.findFreeFunction(expr.lhs->text);
        if(fn && (fn->isGpuOnly || (fn->isExtern && fn->isSlangExtern && !fn->isCppExtern()))){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, fn->isExtern ? "Slang-only 'extern' function cannot be called from CPU code" : "cannot call GPU-only function from CPU code");
            ok = false;
        }
    }
    else if(expr.kind == ExprKind::Call && expr.isUserCallableCall && !(expr.isGpuHostIntrinsic()) && expr.lhs && expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u){
        const usize argCount = expr.arguments.size();
        if(const ClassDecl* cls = m_symbols.findClass(expr.lhs->scopeChain[0]); cls && cls->isExtern){
            const MethodDecl* m = (expr.resolvedCallee && expr.resolvedCallee->declaringClass == cls)
                ? expr.resolvedCallee
                : m_symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
            if(m && m->isSlangExtern && !m->isCppExtern()){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "Slang-only 'extern' static method cannot be called from CPU code");
                ok = false;
            }
        }
    }

    if(expr.targetType && !checkTypeRef(*expr.targetType, expr.span, errors))
        ok = false;
    for(const TypeArg& ta : expr.callTemplateArgs){
        if(ta.type && !checkTypeRef(*ta.type, expr.span, errors))
            ok = false;
    }
    if(expr.lhs && !checkExpr(*expr.lhs, errors))
        ok = false;
    if(expr.rhs && !checkExpr(*expr.rhs, errors))
        ok = false;
    const b8 skipArg0 =
        expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConstId
        || expr.gpuKernelCallKind == Expr::GpuKernelCallKind::SpecConst;
    const b8 skipGpuTargetArg = expr.isGpuHostIntrinsic();
    const usize gpuTargetIdx = skipGpuTargetArg ? expr.gpuTargetArgIndex() : Limit<usize>::s_Max;
    for(usize ai = 0u; ai < expr.arguments.size(); ++ai){
        if((skipArg0 && ai == 0u) || (skipGpuTargetArg && ai == gpuTargetIdx))
            continue;
        if(expr.arguments[ai] && !checkExpr(*expr.arguments[ai], errors))
            ok = false;
    }
    if(expr.kind == ExprKind::Lambda){
        for(const ParamDecl& lp : expr.lambdaParams){
            if(lp.type && !checkTypeRef(*lp.type, lp.span, errors))
                ok = false;
        }
        if(expr.lambdaReturnType && !checkTypeRef(*expr.lambdaReturnType, expr.span, errors))
            ok = false;
        for(const Stmt* s : expr.lambdaBody){
            if(s && !checkStmt(*s, errors))
                ok = false;
        }
    }

    return ok;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

