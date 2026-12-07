// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_portability_checker.h"
#include "slang_semantics.h"
#include "slang_type_emitter.h"

#include "../../sema/gpu_partition_analyzer.h"
#include "../../sema/type_utils.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_portability_checker{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsSlangBuiltinReceiverMethod(const MStringView recvBase, const MStringView methodName)noexcept{
    if(methodName == "has_value" || methodName == "value" || methodName == "size" || methodName == "empty" || methodName == "valid")
        return true;
    if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(recvBase, methodName))
        return recvInfo->isShaderOnly;
    return false;
}

[[nodiscard]] b8 ReportGpuAbiMismatchIfInvalid(
    const ClassDecl& cls,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    const SourceSpan span,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    MString reason(arena);
    if(GpuPartitionAnalyzer::ValidateGpuStructAbiLayout(cls, symbols, layoutKind, reason))
        return true;
    ReportAdhdDiagnostic(arena, errors, span, MStringView(reason.data(), reason.size()));
    return false;
}

[[nodiscard]] GpuDataLayoutKind::Enum ResolveConstantBufferLayoutKind(const TypeRef& cbType, const SymbolTable& symbols)noexcept{
    if(cbType.templateArgs.size() >= 2u && cbType.templateArgs[1].type){
        const MStringView layoutName = symbols.resolveBaseTypeName(cbType.templateArgs[1].type->name);
        if(layoutName == "ScalarDataLayout")
            return GpuDataLayoutKind::Scalar;
        if(layoutName == "Std430DataLayout")
            return GpuDataLayoutKind::Std430;
    }
    return GpuDataLayoutKind::Std140;
}

[[nodiscard]] b8 IsSlangConstructibleBuiltinType(const MStringView typeName)noexcept{
    if(BuiltinTypeSemantics::ClassifyGpuHandleType(typeName) != GpuHandleKind::None)
        return true;
    if(!SlangSemantics::MapScalarType(typeName).empty() && typeName != "void")
        return true;
    if(!SlangSemantics::MapVectorType(typeName).empty())
        return true;
    if(!SlangSemantics::MapMatrixType(typeName).empty())
        return true;
    return typeName == "Optional" || typeName == "Array" || typeName == "RayDesc" || typeName == "BuiltInTriangleIntersectionAttributes";
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 SlangPortabilityChecker::checkTranslationUnit(const TranslationUnit& unit, MVector<ParseError>& errors)const{
    b8 ok = true;

    for(const EnumDecl* enumDecl : unit.enums){
        if(!enumDecl || !enumDecl->isGpuReachable)
            continue;
        if(enumDecl->isExtern && !enumDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, enumDecl->span, "'extern' enum without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(enumDecl->isImported || enumDecl->isExtern)
            continue;
        if(SlangSemantics::MapScalarType(enumDecl->sizeTypeName).empty()){
            ReportAdhdDiagnostic(m_arena, errors, enumDecl->span, "enum underlying type is not portable to Slang output");
            ok = false;
        }
        for(const EnumEntry& entry : enumDecl->entries){
            if(entry.valueExpr && !checkExpr(*entry.valueExpr, {}, {}, errors))
                ok = false;
        }
    }

    for(const TypeAliasDecl* aliasDecl : unit.typeAliases){
        if(!aliasDecl || !aliasDecl->isGpuReachable)
            continue;
        if(aliasDecl->isExtern && !aliasDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, aliasDecl->span, "'extern' type alias without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(aliasDecl->isImported || aliasDecl->isExtern)
            continue;
        if(!checkTemplateParams(aliasDecl->templateParams, aliasDecl->templateParams, {}, errors))
            ok = false;
        if(aliasDecl->aliasedType && !checkTypeRef(*aliasDecl->aliasedType, aliasDecl->templateParams, {}, errors))
            ok = false;
    }

    for(const Stmt* globalConst : unit.globalConstants){
        if(!globalConst || !globalConst->isGpuReachable)
            continue;
        if(globalConst->isExtern && !globalConst->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, globalConst->span, "'extern' global constant without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(globalConst->isImported || globalConst->isExtern)
            continue;
        if(!checkStmt(*globalConst, {}, {}, errors))
            ok = false;
    }

    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(!sg || !sg->isGpuReachable || sg->isImported)
            continue;
        if(sg->type && !checkTypeRef(*sg->type, {}, {}, errors))
            ok = false;
        if(sg->type){
            const TypeRef* sgUnwrapped = m_symbols.unwrapTypeAlias(sg->type);
            const TypeRef* checkCb = sgUnwrapped;
            if(checkCb && m_symbols.resolveBaseTypeName(checkCb->name) == "UnboundedArray" && !checkCb->templateArgs.empty() && checkCb->templateArgs[0].type)
                checkCb = m_symbols.unwrapTypeAlias(checkCb->templateArgs[0].type);
            if(checkCb && m_symbols.resolveBaseTypeName(checkCb->name) == "ConstantBuffer" && !checkCb->templateArgs.empty() && checkCb->templateArgs[0].type){
                const TypeRef* innerType = m_symbols.unwrapTypeAlias(checkCb->templateArgs[0].type);
                const GpuDataLayoutKind::Enum cbLayout = __hidden_adhd_slang_portability_checker::ResolveConstantBufferLayoutKind(*checkCb, m_symbols);
                if(innerType){
                    if(sg->kind == ShaderGlobalKind::PushConstant){
                        usize pcSize = 0u;
                        usize pcAlign = 1u;
                        if(GpuPartitionAnalyzer::ComputeGpuTypeLayout(*innerType, m_symbols, cbLayout, pcSize, pcAlign) && pcSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes){
                            ReportAdhdDiagnostic(m_arena, errors, sg->span, "'[push_constant]' struct exceeds 128-byte push-constant limit");
                            ok = false;
                        }
                    }
                    const MStringView innerClsName = m_symbols.resolveBaseTypeName(innerType->name);
                    if(const ClassDecl* innerCls = m_symbols.findClass(innerClsName)){
                        if(!__hidden_adhd_slang_portability_checker::ReportGpuAbiMismatchIfInvalid(*innerCls, m_symbols, cbLayout, sg->span, m_arena, errors))
                            ok = false;
                    }
                }
            }
        }
    }

    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(!ifaceDecl || !ifaceDecl->isGpuReachable)
            continue;
        if(ifaceDecl->isExtern && !ifaceDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, ifaceDecl->span, "'extern' interface without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(ifaceDecl->isImported || ifaceDecl->isExtern)
            continue;
        if(!ifaceDecl->assetTypeName.empty()){
            ReportAdhdDiagnostic(m_arena, errors, ifaceDecl->span, "'[asset]' interface is not portable to Slang output");
            ok = false;
        }
        if(!checkTemplateParams(ifaceDecl->templateParams, ifaceDecl->templateParams, {}, errors))
            ok = false;
        for(const TypeRef* baseIface : ifaceDecl->baseInterfaces){
            if(baseIface && !checkTypeRef(*baseIface, ifaceDecl->templateParams, {}, errors))
                ok = false;
        }
        for(const MethodDecl* method : ifaceDecl->methods){
            if(method && method->isGpuReachable && !checkCallable(*method, nullptr, ifaceDecl->templateParams, true, errors))
                ok = false;
        }
    }

    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || !classDecl->isGpuReachable)
            continue;
        if(classDecl->isExtern && !classDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'extern' class without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(classDecl->isImported || classDecl->isExtern)
            continue;
        if(classDecl->isArenaOwner || classDecl->needsClassArena){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'[arena]' or arena-backed class is not portable to Slang output");
            ok = false;
        }
        if(classDecl->isReflect || classDecl->isSerialize){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'[reflect]' and '[serialize]' classes are not portable to Slang output");
            ok = false;
        }
        if(classDecl->isExtensible || classDecl->concreteBase != nullptr){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'[extensible]' and concrete class inheritance are not portable to Slang output");
            ok = false;
        }
        if(
            !classDecl->assetTypeName.empty()
            || !classDecl->systemTypeName.empty()
            || !classDecl->subsystemTypeName.empty()
            || !classDecl->componentTypeName.empty()
        ){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "'[asset]', '[system]', '[subsystem]', and '[component]' classes are not portable to Slang output");
            ok = false;
        }
        if(classDecl->hasExplicitDestructor){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "destructors are not portable to Slang output");
            ok = false;
        }
        if(!classDecl->friendClasses.empty()){
            ReportAdhdDiagnostic(m_arena, errors, classDecl->span, "C++ friend declarations are not portable to Slang output");
            ok = false;
        }
        if(!checkTemplateParams(classDecl->templateParams, classDecl->templateParams, {}, errors))
            ok = false;
        for(const TypeRef* iface : classDecl->implementedInterfaces){
            if(iface && !checkTypeRef(*iface, classDecl->templateParams, {}, errors))
                ok = false;
        }
        for(const FieldDecl* field : classDecl->fields){
            if(!field)
                continue;
            if(field->isStatic || field->isReflect || field->isTransient || field->usesClassArena){
                ReportAdhdDiagnostic(m_arena, errors, field->span, "static, '[reflect]', '[transient]', and arena-backed fields are not portable to Slang output");
                ok = false;
            }
            if(field->type && !checkTypeRef(*field->type, classDecl->templateParams, {}, errors))
                ok = false;
            if(field->defaultExpr && !checkExpr(*field->defaultExpr, classDecl->templateParams, {}, errors))
                ok = false;
            for(const Expr* ctorArg : field->ctorArgs){
                if(ctorArg && !checkExpr(*ctorArg, classDecl->templateParams, {}, errors))
                    ok = false;
            }
        }
        for(const MethodDecl* method : classDecl->methods){
            if(method && method->isGpuReachable && !checkCallable(*method, classDecl, classDecl->templateParams, false, errors))
                ok = false;
        }
    }

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isGpuReachable)
            continue;
        if(fn->isExtern && !fn->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, fn->span, "'extern' function without '[slang_header]' is not portable to Slang output");
            ok = false;
            continue;
        }
        if(fn->isImported || fn->isExtern)
            continue;
        if(!checkCallable(*fn, nullptr, fn->templateParams, !fn->hasBody, errors))
            ok = false;
    }

    if(!GpuPartitionAnalyzer::ValidateGpuRecursion(unit, m_symbols, m_arena, errors))
        ok = false;

    return ok;
}

b8 SlangPortabilityChecker::checkTypeRef(
    const TypeRef& type,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors,
    const u32 depth
)const{
    if(depth > 32u){
        ReportAdhdDiagnostic(m_arena, errors, type.span, "type recursion depth exceeded during Slang portability checking");
        return false;
    }

    if(type.isFuncType){
        ReportAdhdDiagnostic(m_arena, errors, type.span, "'Func<...>' function types are not portable to Slang output");
        return false;
    }

    if(type.isAuto)
        return true;

    if(FindTemplateParamByName(innerTemplateParams, type.name) || FindTemplateParamByName(outerTemplateParams, type.name)){
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    const MStringView baseName = m_symbols.resolveBaseTypeName(type.name);

    if(baseName == "Array"){
        if(type.templateArgs.size() < 2u || !type.templateArgs[0].type){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'Array<T, N>' requires element type and size argument in Slang output");
            return false;
        }
        return checkTypeRef(*type.templateArgs[0].type, outerTemplateParams, innerTemplateParams, errors, depth + 1u);
    }

    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind != GpuHandleKind::None){
        if(!BuiltinTypeSemantics::IsGpuTemplatedHandleKind(handleKind))
            return true;
        if(type.templateArgs.size() != 1u || !type.templateArgs[0].type){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "GPU handle type requires exactly one element type in Slang output");
            return false;
        }
        return checkTypeRef(*type.templateArgs[0].type, outerTemplateParams, innerTemplateParams, errors, depth + 1u);
    }

    if(baseName == "Optional"){
        if(type.templateArgs.size() != 1u || !type.templateArgs[0].type){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'Optional<T>' requires exactly one element type in Slang output");
            return false;
        }
        if(m_symbols.resolveRefMode(type.templateArgs[0].type) != ParamPassingMode::None){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "reference 'Optional<in/mut T>' is not portable to Slang output");
            return false;
        }
        return checkTypeRef(*type.templateArgs[0].type, outerTemplateParams, innerTemplateParams, errors, depth + 1u);
    }

    if(!SlangSemantics::MapBuiltinValueType(baseName).empty()){
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    if(IsShaderOnlyBuiltinType(baseName)){
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    if(const EnumDecl* enumDecl = m_symbols.findEnum(type.name)){
        if(enumDecl->isExtern && !enumDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' enum without '[slang_header]' is not portable to Slang output");
            return false;
        }
        return true;
    }

    if(const InterfaceDecl* ifaceDecl = m_symbols.findInterface(type.name)){
        if(ifaceDecl->isExtern && !ifaceDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' interface without '[slang_header]' is not portable to Slang output");
            return false;
        }
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    if(const ClassDecl* classDecl = m_symbols.findClass(type.name)){
        if(classDecl->isExtern && !classDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' class without '[slang_header]' is not portable to Slang output");
            return false;
        }
        b8 ok = true;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    if(const TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(type.name)){
        if(aliasDecl->isExtern && !aliasDecl->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, type.span, "'extern' type alias without '[slang_header]' is not portable to Slang output");
            return false;
        }
        b8 ok = true;
        if(aliasDecl->aliasedType && !aliasDecl->isExtern && !checkTypeRef(*aliasDecl->aliasedType, aliasDecl->templateParams, {}, errors, depth + 1u))
            ok = false;
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors, depth + 1u))
                ok = false;
        }
        return ok;
    }

    ReportAdhdDiagnostic(m_arena, errors, type.span, "type is not portable to Slang output");
    return false;
}

b8 SlangPortabilityChecker::checkTemplateParams(
    const Span<const TemplateParamDecl> params,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    for(const TemplateParamDecl& tp : params){
        if(tp.constValueType){
            const MStringView baseConstType = m_symbols.resolveBaseTypeName(tp.constValueType->name);
            if(SlangSemantics::MapScalarType(baseConstType).empty() || baseConstType == "void" || baseConstType == "f16" || baseConstType == "f32" || baseConstType == "f64"){
                ReportAdhdDiagnostic(m_arena, errors, tp.span, "non-type generic parameter must be a Slang-portable integral or bool type");
                ok = false;
            }
        }
        for(const TypeRef* bound : tp.interfaceBounds){
            if(bound && !checkTypeRef(*bound, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
    }
    return ok;
}

b8 SlangPortabilityChecker::checkCallable(
    const MethodDecl& method,
    const ClassDecl* ownerClass,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const b8 allowBodyless,
    MVector<ParseError>& errors
)const{
    if(method.isExtern && !method.isSlangExtern){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "'extern' callable without '[slang_header]' is not portable to Slang output");
        return false;
    }
    if(method.isImported || method.isExtern)
        return true;

    b8 ok = true;
    if(method.isDestructor || method.isOperator){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "destructors and custom operators are not portable to Slang output");
        ok = false;
    }
    if(
        method.usesScratchArena
        || method.usesTaskScope
        || method.injectsCallerArena
        || method.returnsFromOwnerArena
        || method.hasSynthesizedArenaParams
        || method.isReflect
        || method.isVariadic
        || method.returnsReference
        || method.returnsBorrowedView
    ){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "CPU-specific callable attributes, variadics, arenas, or reference/borrow returns are not portable to Slang output");
        ok = false;
    }
    if(!allowBodyless && !method.hasBody){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "bodyless method/function definition is not portable to Slang output");
        ok = false;
    }

    const b8 isNonComputeShaderStage =
        (SymbolTable::IsShaderEntrypoint(method) && !method.isGpuKernel && method.shaderStage != "compute")
        || (ownerClass && ownerClass->isGpuPipeline && method.access == AccessSpecifier::Public && method.name != "compute");
    if(isNonComputeShaderStage && method.deducedKernelSemanticMask != KernelSemanticBit::None){
        ReportAdhdDiagnostic(m_arena, errors, method.span, "compute-only built-in thread/group index functions ('GpuIndex', 'GpuLocalIndex', 'GpuGroupId', 'GpuGroupIndex') cannot be called from non-compute shader stages");
        ok = false;
    }

    if(!checkTemplateParams(method.templateParams, outerTemplateParams, method.templateParams, errors))
        ok = false;

    if(method.returnType && !checkTypeRef(*method.returnType, outerTemplateParams, method.templateParams, errors))
        ok = false;

    for(const ParamDecl& param : method.params){
        if(param.retainsBorrow || param.forwardsArgument || param.copiesArgument){
            ReportAdhdDiagnostic(m_arena, errors, param.span, "'borrow', 'forward', and 'copy' parameter modes are not portable to Slang output");
            ok = false;
        }
        if(param.type && !checkTypeRef(*param.type, outerTemplateParams, method.templateParams, errors))
            ok = false;
        if(param.type && (method.isGpuKernel || (ownerClass && ownerClass->isGpuPipeline && method.access == AccessSpecifier::Public))){
            const TypeRef* pUnwrapped = m_symbols.unwrapTypeAlias(param.type);
            const TypeRef& pEff = pUnwrapped ? *pUnwrapped : *param.type;
            const MStringView pBase = m_symbols.resolveBaseTypeName(pEff.name);
            const GpuHandleKind::Enum pHk = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
            const ClassDecl* abiCls = nullptr;
            constexpr GpuDataLayoutKind::Enum abiLayout = GpuDataLayoutKind::Scalar;
            if((pHk == GpuHandleKind::Span || pHk == GpuHandleKind::Buffer || pHk == GpuHandleKind::Constant)
                && pEff.templateArgs.size() == 1u && pEff.templateArgs[0].type){
                const TypeRef* inner = m_symbols.unwrapTypeAlias(pEff.templateArgs[0].type);
                const MStringView innerBase = m_symbols.resolveBaseTypeName(inner ? inner->name : pEff.templateArgs[0].type->name);
                abiCls = m_symbols.findClass(innerBase);
            }
            else if(pHk == GpuHandleKind::None){
                abiCls = m_symbols.findClass(pBase);
            }
            if(abiCls){
                if(!__hidden_adhd_slang_portability_checker::ReportGpuAbiMismatchIfInvalid(*abiCls, m_symbols, abiLayout, param.span, m_arena, errors))
                    ok = false;
            }
        }
    }

    if(method.hasBody){
        if(ownerClass){
            if(!checkStatementList(method.body, ownerClass->templateParams, method.templateParams, errors))
                ok = false;
        }
        else{
            if(!checkStatementList(method.body, outerTemplateParams, method.templateParams, errors))
                ok = false;
        }
    }

    return ok;
}

b8 SlangPortabilityChecker::checkStatementList(
    const Span<const Stmt* const> stmts,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    for(const Stmt* stmt : stmts){
        if(stmt && !checkStmt(*stmt, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
    }
    return ok;
}

b8 SlangPortabilityChecker::checkStmt(
    const Stmt& stmt,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    if(stmt.usesScratchArena || stmt.isExtern){
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "scratch arena or 'extern' statements are not portable to Slang output");
        return false;
    }

    switch(stmt.kind){
    case StmtKind::ParallelForRange:
    case StmtKind::ParallelForIndex:
    case StmtKind::ParallelBlock:
    case StmtKind::ParallelCall:
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "CPU task parallel constructs are not portable to Slang output");
        return false;
    case StmtKind::GpuFor:
        ReportAdhdDiagnostic(m_arena, errors, stmt.span, "'gpu_for' cannot be compiled inside GPU/Slang code");
        return false;
    case StmtKind::Diagnostic:{
        const b8 isAssert = stmt.diagnosticKind == DiagnosticKind::Assert;
        if(stmt.arguments.empty()){
            ReportAdhdDiagnostic(m_arena, errors, stmt.span, "GPU diagnostic statement requires at least one argument");
            return false;
        }
        b8 ok = true;
        if(isAssert){
            if(!stmt.arguments[0] || !checkExpr(*stmt.arguments[0], outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        const usize fmtIdx = isAssert ? 1u : 0u;
        if(stmt.arguments.size() > fmtIdx){
            const Expr* fmtExpr = stmt.arguments[fmtIdx];
            if(!fmtExpr || fmtExpr->kind != ExprKind::StringLiteral || fmtExpr->injectScratchArena || fmtExpr->useAdhdMapIndex || fmtExpr->formatArgWrapKind != 0u){
                ReportAdhdDiagnostic(m_arena, errors, fmtExpr ? fmtExpr->span : stmt.span, "GPU diagnostic format message must be a string literal");
                return false;
            }
            for(usize i = fmtIdx + 1u; i < stmt.arguments.size(); ++i){
                const Expr* arg = stmt.arguments[i];
                if(!arg){
                    ok = false;
                    continue;
                }
                if(!checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
                SlangPrintfValueInfo printfInfo{};
                if(!SlangTypeEmitter::TryClassifyPrintfValue(*arg, m_symbols, printfInfo)){
                    ReportAdhdDiagnostic(m_arena, errors, arg->span, "diagnostic argument type is not printable in Slang output");
                    ok = false;
                }
            }
            usize placeholderCount = 0u;
            if(!SlangTypeEmitter::FormatPrintfMessage(fmtExpr->text, {}, nullptr, placeholderCount)){
                ReportAdhdDiagnostic(m_arena, errors, fmtExpr->span, "unbalanced '{}' placeholder in GPU diagnostic format string");
                ok = false;
            }
            else if(placeholderCount != (stmt.arguments.size() - (fmtIdx + 1u))){
                ReportAdhdDiagnostic(m_arena, errors, fmtExpr->span, "GPU diagnostic format placeholder count does not match argument count");
                ok = false;
            }
        }
        return ok;
    }
    case StmtKind::Block:
        return checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors);
    case StmtKind::VarDecl:{
        b8 ok = true;
        if(stmt.varType && !stmt.varType->isAuto && !checkTypeRef(*stmt.varType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        else if(stmt.inferredAutoType && !checkTypeRef(*stmt.inferredAutoType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(stmt.varType && m_symbols.resolveRefMode(stmt.varType) != ParamPassingMode::None){
            ReportAdhdDiagnostic(m_arena, errors, stmt.span, "local reference variables are not portable to Slang output");
            ok = false;
        }
        if(stmt.expr && !checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        for(const Expr* arg : stmt.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        return ok;
    }
    case StmtKind::ExprStmt:
    case StmtKind::Return:
        return stmt.expr ? checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors) : true;
    case StmtKind::If:{
        b8 ok = true;
        if(stmt.condition && !checkExpr(*stmt.condition, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.elseStatements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::Switch:{
        b8 ok = true;
        if(stmt.expr && !checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr && !checkExpr(*sc.matchExpr, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
            if(!checkStatementList(sc.statements, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        return ok;
    }
    case StmtKind::ForRange:{
        b8 ok = true;
        if(stmt.rangeMode == ParamPassingMode::Mut){
            ReportAdhdDiagnostic(m_arena, errors, stmt.span, "'mut' range-based 'for' is not portable to Slang output; use an indexed 'for' loop");
            ok = false;
        }
        const TypeRef* containerType = stmt.expr ? m_symbols.unwrapTypeAlias(stmt.expr->cachedTypeRef) : nullptr;
        const MStringView containerBase = containerType ? m_symbols.resolveBaseTypeName(containerType->name) : MStringView{};
        const b8 validArray = (containerBase == "Array" && containerType->templateArgs.size() >= 2u);
        const b8 validGpuSpan = (containerBase == "GpuSpan" && !containerType->templateArgs.empty() && containerType->templateArgs[0].type != nullptr);
        if(!containerType || (!validArray && !validGpuSpan)){
            ReportAdhdDiagnostic(m_arena, errors, stmt.span, "range-based 'for' in Slang output only supports 'Array<T, N>' or 'GpuSpan<T>'");
            ok = false;
        }
        if(stmt.varType && !stmt.varType->isAuto && !checkTypeRef(*stmt.varType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(stmt.expr && !checkExpr(*stmt.expr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::ForIndex:{
        b8 ok = true;
        if(stmt.initStmt && !checkStmt(*stmt.initStmt, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(stmt.condition && !checkExpr(*stmt.condition, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(stmt.stepExpr && !checkExpr(*stmt.stepExpr, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::While:
    case StmtKind::DoWhile:{
        b8 ok = true;
        if(stmt.condition && !checkExpr(*stmt.condition, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(!checkStatementList(stmt.statements, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    }
    case StmtKind::Break:
    case StmtKind::Continue:
    case StmtKind::Discard:
        return true;
    }
    return true;
}

b8 SlangPortabilityChecker::checkExpr(
    const Expr& expr,
    const Span<const TemplateParamDecl> outerTemplateParams,
    const Span<const TemplateParamDecl> innerTemplateParams,
    MVector<ParseError>& errors
)const{
    if(
        expr.injectScratchArena
        || expr.injectClassArena
        || expr.returnsFromThisArena
        || expr.useAdhdMapIndex
        || expr.isStringSubstr
        || expr.adaptToTChar
        || expr.adaptToByteView
        || expr.formatArgWrapKind != 0u
    ){
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "CPU arena, string, or container operations are not portable to Slang output");
        return false;
    }

    if(expr.isGpuHostIntrinsic()){
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "GPU host launch and reflection intrinsics cannot be called from GPU/Slang code");
        return false;
    }

    if(expr.isGpuLoadMaterial()){
        b8 loadOk = true;
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                loadOk = false;
        }
        return loadOk;
    }

    b8 ok = true;
    switch(expr.kind){
    case ExprKind::Lambda:
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "lambda expressions are not portable to Slang output");
        return false;
    case ExprKind::StringLiteral:
        ReportAdhdDiagnostic(m_arena, errors, expr.span, "string literals are not portable to Slang output");
        return false;
    case ExprKind::LayoutQuery:
        if(expr.layoutQuery != LayoutQueryKind::Size){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "only 'size_of' layout queries are portable to Slang output");
            return false;
        }
        if(expr.targetType && !checkTypeRef(*expr.targetType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    case ExprKind::HalfLiteral:
        return true;
    case ExprKind::Identifier:
        if(expr.isBuiltinConstant){
            if(const BuiltinGlobalConstantInfo* constInfo = FindBuiltinGlobalConstant(expr.text); constInfo && constInfo->isShaderOnly)
                return true;
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ builtin global constant is not portable to Slang output");
            return false;
        }
        if(const Stmt* globalConst = m_symbols.findGlobalConstant(expr.text); globalConst && globalConst->isExtern && !globalConst->isSlangExtern){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' constant reference without '[slang_header]' is not portable to Slang output");
            return false;
        }
        return true;
    case ExprKind::ScopeAccess:{
        if(expr.isBuiltinConstant){
            ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ builtin scoped constant is not portable to Slang output");
            return false;
        }
        if(!expr.scopeChain.empty()){
            if(const EnumDecl* e = m_symbols.findEnum(expr.scopeChain[0])){
                if(e->isExtern && !e->isSlangExtern){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' enum without '[slang_header]' is not portable to Slang output");
                    return false;
                }
            }
            else if(const ClassDecl* c = m_symbols.findClass(expr.scopeChain[0])){
                if(c->isExtern && !c->isSlangExtern){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' class scope access without '[slang_header]' is not portable to Slang output");
                    return false;
                }
            }
            else if(FindBuiltinEnum(expr.scopeChain[0])){
                ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ builtin enum is not portable to Slang output");
                return false;
            }
        }
        return true;
    }
    case ExprKind::MemberAccess:
        if(expr.lhs && expr.lhs->kind == ExprKind::Identifier && !m_symbols.findGlobalConstant(expr.lhs->text)){
            const MStringView baseName = m_symbols.resolveBaseTypeName(expr.lhs->text);
            if(BuiltinTypeSemantics::IsNumericScalarType(baseName) && BuiltinTypeSemantics::TryMapScalarLimitMember(expr.text)){
                if(SlangSemantics::MapScalarLimitLiteral(baseName, expr.text).empty()){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "scalar limit member is not portable to Slang output");
                    return false;
                }
                return true;
            }
        }
        if(expr.lhs && !checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    case ExprKind::Call:{
        if(expr.lhs){
            if(expr.lhs->kind == ExprKind::Identifier){
                const MStringView callee = expr.lhs->text;
                if(expr.isBuiltinCall){
                    const MStringView baseCallee = m_symbols.resolveBaseTypeName(callee);
                    if(!__hidden_adhd_slang_portability_checker::IsSlangConstructibleBuiltinType(baseCallee)
                        && SlangSemantics::LookupBuiltinCall(callee).kind == SlangBuiltinCallKind::Unsupported
                        && FindShaderBuiltinFunctionSlangName(callee).empty()){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "builtin call is not supported in Slang output");
                        ok = false;
                    }
                }
                else if(expr.isUserCallableCall){
                    const usize argCount = expr.arguments.size();
                    const MethodDecl* fn = m_symbols.findFreeFunction(callee, &argCount);
                    if(!fn)
                        fn = m_symbols.findFreeFunction(callee);
                    if(fn && fn->isExtern && !fn->isSlangExtern){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' function call without '[slang_header]' is not portable to Slang output");
                        ok = false;
                    }
                }
                else{
                    const MStringView baseCallee = m_symbols.resolveBaseTypeName(callee);
                    if(const ClassDecl* cls = m_symbols.findClass(baseCallee); cls && cls->isExtern){
                        if(!cls->isSlangExtern){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' type construction without '[slang_header]' is not portable to Slang output");
                            ok = false;
                        }
                    }
                    else if(!m_symbols.hasTypeSymbol(callee)
                        && !FindTemplateParamByName(innerTemplateParams, callee)
                        && !FindTemplateParamByName(outerTemplateParams, callee)
                        && !__hidden_adhd_slang_portability_checker::IsSlangConstructibleBuiltinType(baseCallee)
                    ){
                        ReportAdhdDiagnostic(m_arena, errors, expr.span, "constructor or call target is not portable to Slang output");
                        ok = false;
                    }
                }
            }
            else if(expr.lhs->kind == ExprKind::MemberAccess){
                MStringView recvBase;
                if(expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
                    const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
                    recvBase = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : expr.lhs->lhs->cachedTypeRef->name);
                }
                if(expr.isBuiltinCall && !__hidden_adhd_slang_portability_checker::IsSlangBuiltinReceiverMethod(recvBase, expr.lhs->text)){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "builtin member call is not portable to Slang output");
                    ok = false;
                }
                else if(!expr.isBuiltinCall && !recvBase.empty()){
                    const usize argCount = expr.arguments.size();
                    if(const ClassDecl* cls = m_symbols.findClass(recvBase); cls && cls->isExtern){
                        const MethodDecl* m = m_symbols.findClassMethod(*cls, expr.lhs->text, &argCount);
                        if(m && m->isExtern && !m->isSlangExtern){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' method call without '[slang_header]' is not portable to Slang output");
                            ok = false;
                        }
                    }
                }
                if(!checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
            }
            else if(expr.lhs->kind == ExprKind::ScopeAccess){
                if(expr.isBuiltinCall){
                    ReportAdhdDiagnostic(m_arena, errors, expr.span, "C++ scoped builtin call is not portable to Slang output");
                    ok = false;
                }
                else if(!expr.isBuiltinCall && expr.lhs->scopeChain.size() == 2u){
                    const usize argCount = expr.arguments.size();
                    if(const ClassDecl* cls = m_symbols.findClass(expr.lhs->scopeChain[0]); cls && cls->isExtern){
                        const MethodDecl* m = m_symbols.findClassMethod(*cls, expr.lhs->scopeChain[1], &argCount);
                        if(m && m->isExtern && !m->isSlangExtern){
                            ReportAdhdDiagnostic(m_arena, errors, expr.span, "'extern' static method call without '[slang_header]' is not portable to Slang output");
                            ok = false;
                        }
                    }
                }
                if(!checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
            }
            else{
                if(!checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
                    ok = false;
            }
        }
        for(const TypeArg& targ : expr.callTemplateArgs){
            if(targ.type && !checkTypeRef(*targ.type, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        return ok;
    }
    case ExprKind::Cast:
    case ExprKind::BitCast:
        if(expr.targetType && !checkTypeRef(*expr.targetType, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(expr.lhs && !checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        return ok;
    default:
        if(expr.lhs && !checkExpr(*expr.lhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        if(expr.rhs && !checkExpr(*expr.rhs, outerTemplateParams, innerTemplateParams, errors))
            ok = false;
        for(const Expr* arg : expr.arguments){
            if(arg && !checkExpr(*arg, outerTemplateParams, innerTemplateParams, errors))
                ok = false;
        }
        return ok;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

