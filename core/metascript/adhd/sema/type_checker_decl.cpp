// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "const_eval.h"
#include "constructor_argument_checker.h"
#include "gpu_partition_analyzer.h"
#include "lambda_capture_analyzer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_resolver.h"
#include "../logic_field_utils.h"
#include "../material_metadata.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <core/metascript/adhd/sema/asset_type_analyzer.h>
#include <core/metascript/literal_decoder.h>

#include <cstdlib>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_type_checker_decl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void NormalizeAdhdCppTypeName(const MStringView raw, MetaArena& arena, MString& out){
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

[[nodiscard]] b8 ConstExprUsesTemplateParams(const Expr* const expr, const Span<const TemplateParamDecl> params, const u32 depth = 0u)noexcept{
    if(!expr || depth > 16u)
        return false;
    if(expr->kind == ExprKind::Identifier)
        return FindTemplateParamByName(params, expr->text) != nullptr;
    if(expr->lhs && ConstExprUsesTemplateParams(expr->lhs, params, depth + 1u))
        return true;
    if(expr->rhs && ConstExprUsesTemplateParams(expr->rhs, params, depth + 1u))
        return true;
    for(const Expr* arg : expr->arguments){
        if(arg && ConstExprUsesTemplateParams(arg, params, depth + 1u))
            return true;
    }
    return false;
}

[[nodiscard]] b8 TypeRefDependsOnTemplateParams(const TypeRef& tr, const Span<const TemplateParamDecl> params, const u32 depth = 0u)noexcept{
    if(params.empty() || depth > 16u)
        return false;
    if(FindTemplateParamByName(params, tr.name) != nullptr)
        return true;
    for(const TypeArg& ta : tr.templateArgs){
        if(ta.type && TypeRefDependsOnTemplateParams(*ta.type, params, depth + 1u))
            return true;
        if(ta.constantExpr && ConstExprUsesTemplateParams(ta.constantExpr, params))
            return true;
    }
    if(tr.isFuncType){
        if(tr.funcReturnType && TypeRefDependsOnTemplateParams(*tr.funcReturnType, params, depth + 1u))
            return true;
        for(const FuncParamType& fp : tr.funcParams){
            if(fp.type && TypeRefDependsOnTemplateParams(*fp.type, params, depth + 1u))
                return true;
        }
    }
    return false;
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
        return BuiltinTypeSemantics::IsGpuInherentWritableHandleKind(hk);
    }
    if(baseName == "RWStructuredBuffer"
        || baseName == "RWByteAddressBuffer"
        || baseName == "RWTexture2D"
        || baseName == "RWTexture3D"
        || baseName == "RWTexture2DArray"
        || baseName == "RWTexture1D")
        return true;
    if(baseName == "Array" && effective.templateArgs.size() >= 1u && effective.templateArgs[0].type)
        return IsValidGloballyCoherentTarget(*effective.templateArgs[0].type, mode, isParam, symbols, depth + 1u);
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline)
        return GpuPartitionAnalyzer::ContainsGpuHandleField(effective, symbols, true, depth + 1u);
    return false;
}

[[nodiscard]] b8 AreExternClassFieldsGpuPortable(
    const ClassDecl& cls,
    const SymbolTable& symbols,
    const u32 depth = 0u
)noexcept{
    if(depth > 16u || cls.fields.empty())
        return false;
    const auto isPortableType = [&](const TypeRef* const tr)noexcept -> b8{
        return IsTypeGpuPortableWith(
            tr,
            [&](const TypeRef* const t)noexcept{
                const TypeRef* unw = symbols.unwrapTypeAlias(t);
                return unw ? unw : t;
            },
            [&](const MStringView name)noexcept{ return symbols.resolveBaseTypeName(name); },
            [&](const MStringView baseName)noexcept{ return symbols.findEnum(baseName) != nullptr; },
            [&](const MStringView baseName)noexcept -> const ClassDecl*{
                const ClassDecl* const nested = symbols.findClass(baseName);
                if(!nested || (nested->isExtern && !nested->isSlangStruct) || nested->isGpuPipeline || !nested->templateParams.empty())
                    return nullptr;
                return nested;
            },
            depth + 1u
        );
    };
    for(const FieldDecl* f : cls.fields){
        if(!f || f->isStatic || !isPortableType(f->type))
            return false;
    }
    return true;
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
        NormalizeAdhdCppTypeName(rawCpp, arena, candidateName);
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
    const SymbolTable& symbols,
    const ClassDecl& ownerClass,
    MetaArena& arena,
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
            errors.push_back(ParseError{ ctor.span.line, ctor.span.column, MString("cannot auto-deduce external base constructor forwarding; expected matching 'mut' or 'const borrow' parameters", arena) });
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
    const SymbolTable& symbols,
    MethodDecl& method,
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

[[nodiscard]] b8 IsPerPrimitiveSystemSemantic(const MStringView semantic)noexcept{
    return
        KeywordSemantics::EqualsAsciiIgnoreCase(semantic, "sv_cullprimitive")
        || KeywordSemantics::EqualsAsciiIgnoreCase(semantic, "sv_primitiveid")
        || KeywordSemantics::EqualsAsciiIgnoreCase(semantic, "sv_rendertargetarrayindex")
        || KeywordSemantics::EqualsAsciiIgnoreCase(semantic, "sv_viewportarrayindex")
        || KeywordSemantics::EqualsAsciiIgnoreCase(semantic, "sv_shadingrate")
    ;
}

[[nodiscard]] b8 ValidateNoPerPrimitiveSemanticsInVertexStruct(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const SourceSpan errorSpan,
    const u32 depth,
    MetaArena& arena,
    HashSet<const ClassDecl*, MetaArena>& visited,
    MVector<ParseError>& errors
){
    if(depth > 16u)
        return true;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& eff = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
    if(baseName == "Array" && !eff.templateArgs.empty() && eff.templateArgs[0].type)
        return ValidateNoPerPrimitiveSemanticsInVertexStruct(*eff.templateArgs[0].type, symbols, errorSpan, depth + 1u, arena, visited, errors);
    const ClassDecl* cls = symbols.findClass(baseName);
    if(!cls || cls->isExtern || cls->isGpuPipeline)
        return true;
    if(!visited.insert(cls).second)
        return true;
    b8 ok = true;
    for(const FieldDecl* field : cls->fields){
        if(!field || field->isStatic)
            continue;
        if(!field->shaderSemantic.empty() && IsPerPrimitiveSystemSemantic(field->shaderSemantic)){
            ReportAdhdDiagnostic(arena, errors, errorSpan, "per-primitive system value semantic cannot be placed in 'OutputVertices'; move it to 'OutputPrimitives'");
            ok = false;
        }
        if(field->type && !ValidateNoPerPrimitiveSemanticsInVertexStruct(*field->type, symbols, errorSpan, depth + 1u, arena, visited, errors))
            ok = false;
    }
    return ok;
}

[[nodiscard]] b8 HasSharedNonIoParamWithOtherStages(
    const ClassDecl& pipeline,
    const MethodDecl& ownerStage,
    const MStringView paramName,
    const SymbolTable& symbols
)noexcept{
    if(paramName.empty())
        return false;
    const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(pipeline);
    for(const MethodDecl* other : pipeline.methods){
        const b8 isPublicStage = other && other->access == AccessSpecifier::Public && !other->isConstructor && !other->isDestructor && !other->isOperator && other->hasBody;
        const b8 isPatchConst = other && (other == patchConstMethod);
        if(!other || other == &ownerStage || (!isPublicStage && !isPatchConst))
            continue;
        for(usize oi = 0u; oi < other->params.size(); ++oi){
            const ParamDecl& op = other->params[oi];
            if(op.name == paramName && !GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *other, oi, op, symbols))
                return true;
        }
    }
    return false;
}

[[nodiscard]] b8 TryEvaluatePatchOrArrayCount(
    const TypeRef& wrapperType,
    const SymbolTable& symbols,
    u64& outCount
)noexcept{
    if(wrapperType.templateArgs.size() < 2u || !wrapperType.templateArgs[1].constantExpr)
        return false;
    i64 evalCount = 0;
    if(!TryEvaluateExprConstant(wrapperType.templateArgs[1].constantExpr, symbols, 0u, nullptr, evalCount) || evalCount <= 0)
        return false;
    outCount = static_cast<u64>(evalCount);
    return true;
}

[[nodiscard]] b8 TryDeduceGeometryInputPrimitiveFromCount(const u64 count, GeometryInputPrimitiveKind::Enum& outPrim)noexcept{
    switch(count){
    case 1u: outPrim = GeometryInputPrimitiveKind::Point; return true;
    case 2u: outPrim = GeometryInputPrimitiveKind::Line; return true;
    case 3u: outPrim = GeometryInputPrimitiveKind::Triangle; return true;
    case 4u: outPrim = GeometryInputPrimitiveKind::LineAdj; return true;
    case 6u: outPrim = GeometryInputPrimitiveKind::TriangleAdj; return true;
    default: return false;
    }
}

[[nodiscard]] b8 DeduceGeometryStageInputPrimitive(
    const ClassDecl* const pipeline,
    const SymbolTable& symbols,
    MethodDecl& gsMethod,
    MetaArena& arena,
    MVector<ParseError>* const errors
){
    const Span<const TemplateParamDecl> clsTmpl = pipeline
        ? Span<const TemplateParamDecl>(pipeline->templateParams.data(), pipeline->templateParams.size())
        : Span<const TemplateParamDecl>{};
    const Span<const TemplateParamDecl> fnTmpl(gsMethod.templateParams.data(), gsMethod.templateParams.size());
    b8 ok = true;
    for(usize pi = 0u; pi < gsMethod.params.size(); ++pi){
        ParamDecl& p = gsMethod.params[pi];
        p.geometryInputPrimitive = GeometryInputPrimitiveKind::None;
        if(p.mode != ParamPassingMode::Const || !p.type || !p.shaderSemantic.empty() || p.shaderInterpolationMask != 0u || p.isGloballyCoherent)
            continue;
        const TypeRef* unw = symbols.unwrapTypeAlias(p.type);
        const TypeRef& eff = unw ? *unw : *p.type;
        if(symbols.resolveBaseTypeName(eff.name) != "Array" || eff.templateArgs.size() < 2u || !eff.templateArgs[0].type || !eff.templateArgs[1].constantExpr)
            continue;
        const TypeRef* elemUnw = symbols.unwrapTypeAlias(eff.templateArgs[0].type);
        const TypeRef& elemEff = elemUnw ? *elemUnw : *eff.templateArgs[0].type;
        const MStringView elemBase = symbols.resolveBaseTypeName(elemEff.name);
        if(BuiltinTypeSemantics::IsGpuHandleType(elemBase))
            continue;
        const ClassDecl* elemCls = symbols.findClass(elemBase);
        const b8 isTemplateElem = (FindEnclosingTemplateParam(pipeline, &gsMethod, elemEff.name, false) != nullptr);
        if(!isTemplateElem && (!elemCls || elemCls->isExtern || elemCls->isGpuPipeline))
            continue;
        if(pipeline && HasSharedNonIoParamWithOtherStages(*pipeline, gsMethod, p.name, symbols))
            continue;
        if(ConstExprUsesTemplateParams(eff.templateArgs[1].constantExpr, clsTmpl)
            || ConstExprUsesTemplateParams(eff.templateArgs[1].constantExpr, fnTmpl))
            continue;
        u64 countVal = 0u;
        GeometryInputPrimitiveKind::Enum prim = GeometryInputPrimitiveKind::None;
        if(TryEvaluatePatchOrArrayCount(eff, symbols, countVal) && TryDeduceGeometryInputPrimitiveFromCount(countVal, prim)){
            p.geometryInputPrimitive = prim;
        }
        else if(errors){
            ReportAdhdDiagnostic(arena, *errors, p.span, "geometry input 'Array<T, N>' count must be 1 (point), 2 (line), 3 (triangle), 4 (lineadj), or 6 (triangleadj)");
            ok = false;
        }
    }
    return ok;
}

[[nodiscard]] b8 DeduceMeshOutputTopology(
    const ClassDecl* const pipeline,
    const SymbolTable& symbols,
    MethodDecl& meshMethod,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    meshMethod.outputTopology = "point";
    for(const ParamDecl& p : meshMethod.params){
        if(!p.type)
            continue;
        const TypeRef* pu = symbols.unwrapTypeAlias(p.type);
        const TypeRef& pe = pu ? *pu : *p.type;
        if(symbols.resolveBaseTypeName(pe.name) != "OutputIndices")
            continue;
        if(pe.templateArgs.empty() || !pe.templateArgs[0].type)
            return true;
        const TypeRef* eu = symbols.unwrapTypeAlias(pe.templateArgs[0].type);
        const TypeRef& ee = eu ? *eu : *pe.templateArgs[0].type;
        if(FindEnclosingTemplateParam(pipeline, &meshMethod, ee.name, false) != nullptr)
            return true;
        const MStringView elemBase = symbols.resolveBaseTypeName(ee.name);
        if(elemBase == "u32x3u"){
            meshMethod.outputTopology = "triangle";
            return true;
        }
        if(elemBase == "u32x2u"){
            meshMethod.outputTopology = "line";
            return true;
        }
        if(elemBase == "u32"){
            meshMethod.outputTopology = "point";
            return true;
        }
        ReportAdhdDiagnostic(arena, errors, p.span, "mesh stage 'OutputIndices<ElemT, N>' element type must be 'u32x3u' (triangle), 'u32x2u' (line), or 'u32' (point)");
        return false;
    }
    return true;
}

namespace TessDomainDeduceStatus{
    enum Enum : u8{
        NotFound = 0u,
        FoundValid,
        FoundInvalid,
    };
};

[[nodiscard]] TessDomainDeduceStatus::Enum TryDeduceTessDomainFromType(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const u32 depth,
    MStringView& outDomain,
    MStringView& outError
){
    if(depth > 16u)
        return TessDomainDeduceStatus::NotFound;
    const TypeRef* unw = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& eff = unw ? *unw : typeRef;
    const ClassDecl* cls = symbols.findClass(symbols.resolveBaseTypeName(eff.name));
    if(!cls || cls->isExtern || cls->isGpuPipeline)
        return TessDomainDeduceStatus::NotFound;
    for(const FieldDecl* f : cls->fields){
        if(!f || f->isStatic || !f->type)
            continue;
        if(!f->shaderSemantic.empty() && KeywordSemantics::EqualsAsciiIgnoreCase(f->shaderSemantic, "SV_TessFactor")){
            const TypeRef* fu = symbols.unwrapTypeAlias(f->type);
            const TypeRef& fe = fu ? *fu : *f->type;
            if(symbols.resolveBaseTypeName(fe.name) == "Array" && fe.templateArgs.size() >= 2u && fe.templateArgs[0].type && fe.templateArgs[1].constantExpr){
                const TypeRef* eu = symbols.unwrapTypeAlias(fe.templateArgs[0].type);
                const MStringView eBase = symbols.resolveBaseTypeName(eu ? eu->name : fe.templateArgs[0].type->name);
                u64 arrCount = 0u;
                if(eBase == "f32" && TryEvaluatePatchOrArrayCount(fe, symbols, arrCount)){
                    if(arrCount == 2u){ outDomain = "isoline"; return TessDomainDeduceStatus::FoundValid; }
                    if(arrCount == 3u){ outDomain = "tri"; return TessDomainDeduceStatus::FoundValid; }
                    if(arrCount == 4u){ outDomain = "quad"; return TessDomainDeduceStatus::FoundValid; }
                }
            }
            outError = "'SV_TessFactor' field must have type 'Array<f32, 2>' (isoline), 'Array<f32, 3>' (tri), or 'Array<f32, 4>' (quad)";
            return TessDomainDeduceStatus::FoundInvalid;
        }
        MStringView nestedDomain;
        MStringView nestedErr;
        const TessDomainDeduceStatus::Enum nestedStatus = TryDeduceTessDomainFromType(*f->type, symbols, depth + 1u, nestedDomain, nestedErr);
        if(nestedStatus != TessDomainDeduceStatus::NotFound){
            outDomain = nestedDomain;
            outError = nestedErr;
            return nestedStatus;
        }
    }
    return TessDomainDeduceStatus::NotFound;
}

[[nodiscard]] MethodDecl* FindAutoPipelinePatchConstantMethod(
    const MethodDecl* const dsMethod,
    const SymbolTable& symbols,
    ClassDecl& pipeline,
    u32& outMatchCount
){
    outMatchCount = 0u;
    MethodDecl* matched = nullptr;
    MStringView dummyDomain;
    MStringView dummyErr;
    for(MethodDecl* pm : pipeline.methods){
        if(!pm || pm->access != AccessSpecifier::Private || pm->isConstructor || pm->isDestructor || pm->isOperator || !pm->hasBody || !pm->returnType)
            continue;
        b8 isCandidate = (TryDeduceTessDomainFromType(*pm->returnType, symbols, 0u, dummyDomain, dummyErr) != TessDomainDeduceStatus::NotFound);
        if(!isCandidate && !pipeline.templateParams.empty() && dsMethod && FindEnclosingTemplateParam(&pipeline, pm, pm->returnType->name, false) != nullptr){
            for(const ParamDecl& dp : dsMethod->params){
                if(dp.mode == ParamPassingMode::Const && dp.type && TypeComparator(symbols).areEquivalent(pm->returnType, dp.type)){
                    isCandidate = true;
                    break;
                }
            }
        }
        if(isCandidate){
            if(!matched)
                matched = pm;
            ++outMatchCount;
        }
    }
    return matched;
}

[[nodiscard]] b8 ValidateTessGeomStageIoParam(
    const ParamDecl& p,
    const MStringView stageName,
    const b8 isPatchConstFn,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const SymbolTable& symbols,
    const SourceSpan errSpan,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    b8 ok = true;
    const Span<const TemplateParamDecl> clsTmpl = enclosingClass
        ? Span<const TemplateParamDecl>(enclosingClass->templateParams.data(), enclosingClass->templateParams.size())
        : Span<const TemplateParamDecl>{};
    const Span<const TemplateParamDecl> fnTmpl = enclosingMethod
        ? Span<const TemplateParamDecl>(enclosingMethod->templateParams.data(), enclosingMethod->templateParams.size())
        : Span<const TemplateParamDecl>{};

    const TypeRef* unw = p.type ? symbols.unwrapTypeAlias(p.type) : nullptr;
    const TypeRef* pEff = unw ? unw : p.type;
    const MStringView baseName = pEff ? symbols.resolveBaseTypeName(pEff->name) : MStringView{};

    if(baseName == "InputPatch"){
        if(stageName != "hull" && !isPatchConstFn){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'InputPatch<T, N>' parameter is only valid in 'hull' shader stages or 'patchconstantfunc'");
            ok = false;
        }
        else if(p.mode != ParamPassingMode::Const){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'InputPatch<T, N>' parameter must use 'const' passing mode");
            ok = false;
        }
        else if(pEff && pEff->templateArgs.size() >= 2u && pEff->templateArgs[1].constantExpr
            && !ConstExprUsesTemplateParams(pEff->templateArgs[1].constantExpr, clsTmpl)
            && !ConstExprUsesTemplateParams(pEff->templateArgs[1].constantExpr, fnTmpl))
        {
            u64 countVal = 0u;
            if(!TryEvaluatePatchOrArrayCount(*pEff, symbols, countVal) || countVal == 0u || countVal > 32u){
                ReportAdhdDiagnostic(arena, errors, errSpan, "'InputPatch<T, N>' control-point count N must be in range [1, 32]");
                ok = false;
            }
        }
    }
    else if(baseName == "OutputPatch"){
        if(stageName != "domain" && !isPatchConstFn){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'OutputPatch<T, N>' parameter is only valid in 'domain' shader stages or 'patchconstantfunc'");
            ok = false;
        }
        else if(p.mode != ParamPassingMode::Const){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'OutputPatch<T, N>' parameter must use 'const' passing mode");
            ok = false;
        }
        else if(pEff && pEff->templateArgs.size() >= 2u && pEff->templateArgs[1].constantExpr
            && !ConstExprUsesTemplateParams(pEff->templateArgs[1].constantExpr, clsTmpl)
            && !ConstExprUsesTemplateParams(pEff->templateArgs[1].constantExpr, fnTmpl))
        {
            u64 countVal = 0u;
            if(!TryEvaluatePatchOrArrayCount(*pEff, symbols, countVal) || countVal == 0u || countVal > 32u){
                ReportAdhdDiagnostic(arena, errors, errSpan, "'OutputPatch<T, N>' control-point count N must be in range [1, 32]");
                ok = false;
            }
        }
    }
    else if(baseName == "PointStream" || baseName == "LineStream" || baseName == "TriangleStream"){
        if(stageName != "geometry"){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'PointStream', 'LineStream', and 'TriangleStream' parameters are only valid in 'geometry' shader stages");
            ok = false;
        }
        else if(p.mode != ParamPassingMode::Mut){
            ReportAdhdDiagnostic(arena, errors, errSpan, "geometry output stream parameter must use 'mut' passing mode");
            ok = false;
        }
    }
    return ok;
}

[[nodiscard]] b8 DeduceIntegerInterpolation(
    const TypeRef& type,
    const MStringView semantic,
    const SymbolTable& symbols,
    const SourceSpan span,
    u8& interpolationMask,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    if(KeywordSemantics::IsSystemValueSemantic(semantic) || interpolationMask == ShaderInterpolationFlags::DeducedNoInterpolation)
        return true;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&type);
    const MStringView name = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : type.name);
    b8 isInteger = BuiltinTypeSemantics::IsIntegerScalarType(name);
    if(const BuiltinUnalignedVectorInfo* vec = FindBuiltinUnalignedVectorType(name))
        isInteger = BuiltinTypeSemantics::IsIntegerScalarType(vec->laneScalarType);
    else if(const BuiltinSimdVectorInfo* simd = FindBuiltinSimdVectorType(name))
        isInteger = simd->isIntReg && !simd->isMixed;
    if(!isInteger)
        return true;
    const u8 authoredMask = interpolationMask;
    interpolationMask = ShaderInterpolationFlags::DeducedNoInterpolation;
    if(authoredMask != ShaderInterpolationFlags::None){
        ReportAdhdDiagnostic(arena, errors, span, authoredMask == ShaderInterpolationFlags::NoInterpolation
            ? "'[nointerpolation]' is redundant on integer raster stage I/O; flat interpolation is decided automatically"
            : "integer raster stage I/O requires flat interpolation; remove the interpolation qualifier");
        return false;
    }
    return true;
}

[[nodiscard]] b8 DeduceRasterInterpolation(
    const SymbolTable& symbols,
    ClassDecl& cls,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    b8 ok = true;
    for(FieldDecl* field : cls.fields){
        if(field && !field->isStatic && field->type
            && !DeduceIntegerInterpolation(*field->type, field->shaderSemantic, symbols, field->span, field->shaderInterpolationMask, arena, errors))
        {
            ok = false;
        }
    }
    return ok;
}

[[nodiscard]] b8 IsCandidateMeshPayloadParam(
    const ParamDecl& param,
    const SymbolTable& symbols,
    const Span<const TemplateParamDecl> pipeTmplParams
)noexcept{
    if(param.mode != ParamPassingMode::Const || !param.type || !param.shaderSemantic.empty() || param.shaderInterpolationMask != 0u)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(param.type);
    const TypeRef& eff = unwrapped ? *unwrapped : *param.type;
    const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
    if(baseName == "OutputVertices" || baseName == "OutputIndices" || baseName == "OutputPrimitives" || BuiltinTypeSemantics::IsGpuHandleType(baseName))
        return false;
    if(FindTemplateParamByName(pipeTmplParams, eff.name) != nullptr)
        return true;
    const ClassDecl* cls = symbols.findClass(baseName);
    return cls && !cls->isExtern && !cls->isGpuPipeline && !cls->isAbstract;
}

struct DispatchMeshCallSite{
    const TypeRef* payloadType = nullptr;
    SourceSpan span;
};

void CollectDispatchMeshCallsInMethod(
    const ClassDecl* const ownerPipeline,
    const MethodDecl& startMethod,
    MetaArena& arena,
    MVector<DispatchMeshCallSite>& outCalls
){
    if(!startMethod.hasBody)
        return;
    struct Walker{
        const ClassDecl* ownerPipeline;
        HashSet<const MethodDecl*, MetaArena> visitedMethods;
        MVector<DispatchMeshCallSite>& outCalls;

        void walkExpr(const Expr* const expr){
            if(!expr)
                return;
            if(expr->kind == ExprKind::Call){
                if(expr->isBuiltinCall && expr->lhs && expr->lhs->kind == ExprKind::Identifier && expr->lhs->text == "DispatchMesh" && expr->arguments.size() == 4u && expr->arguments[3]){
                    outCalls.push_back(DispatchMeshCallSite{ expr->arguments[3]->cachedTypeRef, expr->span });
                }
                else if(expr->resolvedCallee && expr->resolvedCallee->hasBody && visitedMethods.insert(expr->resolvedCallee).second){
                    walkMethod(*expr->resolvedCallee);
                }
                else if(!expr->resolvedCallee && ownerPipeline && expr->lhs && expr->lhs->kind == ExprKind::ThisMember){
                    for(const MethodDecl* pm : ownerPipeline->methods){
                        if(pm && pm->hasBody && !pm->isConstructor && !pm->isDestructor && !pm->isOperator && pm->name == expr->lhs->text){
                            if(visitedMethods.insert(pm).second)
                                walkMethod(*pm);
                        }
                    }
                }
            }
            walkExpr(expr->lhs);
            walkExpr(expr->rhs);
            for(const Expr* arg : expr->arguments)
                walkExpr(arg);
            for(const Stmt* ls : expr->lambdaBody)
                walkStmt(ls);
        }

        void walkStmt(const Stmt* const stmt){
            if(!stmt)
                return;
            walkExpr(stmt->expr);
            walkExpr(stmt->condition);
            walkExpr(stmt->stepExpr);
            walkExpr(stmt->gpuCommandExpr);
            walkExpr(stmt->gpuForIndirectBuf);
            walkExpr(stmt->gpuForIndirectOffset);
            walkExpr(stmt->gpuForRangeExpr);
            for(const Expr* arg : stmt->arguments)
                walkExpr(arg);
            if(stmt->initStmt)
                walkStmt(stmt->initStmt);
            for(const Stmt* s : stmt->statements)
                walkStmt(s);
            for(const Stmt* es : stmt->elseStatements)
                walkStmt(es);
            for(const SwitchCase& sc : stmt->switchCases){
                walkExpr(sc.matchExpr);
                for(const Stmt* cs : sc.statements)
                    walkStmt(cs);
            }
        }

        void walkMethod(const MethodDecl& fn){
            for(const Stmt* s : fn.body)
                walkStmt(s);
        }
    };
    Walker walker{ ownerPipeline, HashSet<const MethodDecl*, MetaArena>(arena), outCalls };
    walker.visitedMethods.insert(&startMethod);
    walker.walkMethod(startMethod);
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
        if(!checkTypeRef(*baseType, errors, nullptr, &ifaceScope))
            ok = false;
    }
    for(usize i = 0u; i < iface.methods.size(); ++i){
        MethodDecl* m = iface.methods[i];
        if(!m)
            continue;
        for(const ParamDecl& param : m->params){
            if(param.retainsBorrow){
                reportError(errors, param.span, "'const borrow' cannot change an interface contract");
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

b8 TypeChecker::validateThreadgroupDimensions(
    const Array<Expr*, 3u>& dimExprs,
    const SourceSpan span,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    MVector<ParseError>& errors,
    Array<u32, 3u>* const outResolvedDims,
    b8* const outAllKnown
)const{
    if(outResolvedDims)
        *outResolvedDims = Array<u32, 3u>{ 1u, 1u, 1u };
    if(outAllKnown)
        *outAllKnown = true;
    b8 ok = true;
    u64 totalThreads = 1u;
    b8 allKnown = true;
    for(usize d = 0u; d < 3u; ++d){
        const Expr* const dimExpr = dimExprs[d];
        if(!dimExpr)
            continue;
        i64 evalVal = 0;
        b8 isDependent = false;
        if(!evaluateAttrIntExpr(dimExpr, enclosingClass, enclosingMethod, {}, {}, span, evalVal, isDependent, errors)){
            ok = false;
            allKnown = false;
            continue;
        }
        if(isDependent){
            allKnown = false;
            continue;
        }
        if(evalVal <= 0){
            reportError(errors, span, "threadgroup dimension must be a positive integer >= 1");
            ok = false;
            continue;
        }
        if(outResolvedDims)
            (*outResolvedDims)[d] = static_cast<u32>(evalVal);
        const u64 uval = static_cast<u64>(evalVal);
        totalThreads = (uval > 1024u || totalThreads > 1024u / uval) ? 1025u : (totalThreads * uval);
    }
    if(outAllKnown)
        *outAllKnown = ok && allKnown;
    if(ok && allKnown && totalThreads > 1024u){
        reportError(errors, span, "total threadgroup size exceeds maximum of 1024 threads");
        ok = false;
        if(outAllKnown)
            *outAllKnown = false;
    }
    return ok;
}

b8 TypeChecker::validateWaveSizeAttribute(
    u32& outWaveSize,
    MVector<ParseError>& errors,
    const Expr* const waveSizeExpr,
    const SourceSpan span,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod
)const{
    outWaveSize = 0u;
    if(!waveSizeExpr){
        reportError(errors, span, "'[wavesize(N)]' requires a wave size in {4, 8, 16, 32, 64, 128}");
        return false;
    }
    const auto isAllowedWaveSize = [](const i64 val)noexcept -> b8{
        return val == 4 || val == 8 || val == 16 || val == 32 || val == 64 || val == 128;
    };
    i64 evalVal = 0;
    b8 isDependent = false;
    if(!evaluateAttrIntExpr(waveSizeExpr, enclosingClass, enclosingMethod, {}, {}, span, evalVal, isDependent, errors))
        return false;
    if(isDependent)
        return true;
    if(!isAllowedWaveSize(evalVal)){
        reportError(errors, span, "'[wavesize(N)]' value must be in {4, 8, 16, 32, 64, 128}");
        return false;
    }
    outWaveSize = static_cast<u32>(evalVal);
    return true;
}

b8 TypeChecker::checkCallableSignature(const ClassDecl* enclosingClass, MethodDecl& method, MVector<ParseError>& errors){
    b8 ok = checkTemplateParamBounds(method.templateParams, enclosingClass, &method, errors);
    if(method.returnType && !checkReturnTypeRef(*method.returnType, errors, enclosingClass, &method, method.span))
        ok = false;
    if(enclosingClass && method.isConstructor && !__hidden_adhd_type_checker_decl::DeduceExternalBaseConstructorInits(m_symbols, *enclosingClass, m_arena, method, errors))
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
            reportError(errors, method.params[0].span, "operator overload parameter must be passed by 'const', not 'mut'");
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
            reportError(errors, p.span, "'const borrow' cannot change an imposed callable contract");
            ok = false;
        }
        if(p.isShaderRecord){
            const b8 isPipelineRtStage = enclosingClass && enclosingClass->isGpuPipeline
                && method.access == AccessSpecifier::Public
                && !method.isConstructor && !method.isDestructor && !method.isOperator
                && GpuPartitionAnalyzer::IsRayTracingStageName(GpuPartitionAnalyzer::EffectivePipelineStageName(method));
            if(!isPipelineRtStage){
                reportError(errors, p.span, "'[shader_record]' parameter is only permitted on ray-tracing stage methods inside '[gpu_pipeline]'");
                ok = false;
            }
        }
        if(p.type){
            if(!checkTypeRef(*p.type, errors, enclosingClass, &method))
                ok = false;
            if(!method.isExtern){
                const MStringView paramBase = m_symbols.resolveBaseTypeName(p.type->name);
                if(!p.type->isFuncType && !m_symbols.hasTypeSymbol(paramBase) && SymbolTable::IsSimdStorageType(paramBase) && IsOverAlignedBuiltinType(paramBase)){
                    reportError(errors, p.span, "SIMD memory-layout type cannot be used as a parameter; use 'VectorHalf', 'VectorSingle', 'VectorDouble', 'MatrixSingle', or 'MatrixDouble' instead");
                    ok = false;
                }
                if(p.isGloballyCoherent && !__hidden_adhd_type_checker_decl::IsValidGloballyCoherentTarget(*p.type, p.mode, true, m_symbols)){
                    reportError(errors, p.span, "'[globallycoherent]' requires a writable GPU buffer/RWTexture handle ('mut'/'out' 'GpuBuffer<T>'/'GpuSpan<T>', 'GpuRWRawBuffer', 'GpuRWTexture*', 'RWStructuredBuffer<T>', 'RWByteAddressBuffer', 'RWTexture*') or struct containing writable GPU handles");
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
        if(method.hasDefaultArgs || method.isVariadic){
            reportError(errors, method.span, "'[gpu_kernel]' cannot use default or variadic arguments");
            ok = false;
        }
        const MStringView retBase = method.returnType ? m_symbols.resolveBaseTypeName(method.returnType->name) : MStringView{};
        if(method.returnsReference || (method.returnType && retBase != "void")){
            reportError(errors, method.span, "'[gpu_kernel]' must return 'void'");
            ok = false;
        }
        const Span<const TemplateParamDecl> methodTmplParams(method.templateParams.data(), method.templateParams.size());
        for(const ParamDecl& p : method.params){
            if(p.retainsBorrow || p.forwardsArgument || p.copiesArgument){
                reportError(errors, p.span, "'[gpu_kernel]' parameters cannot use 'borrow', 'forward', or 'copy'");
                ok = false;
            }
            if(!p.shaderSemantic.empty() || p.shaderInterpolationMask != 0u){
                reportError(errors, p.span, "'[gpu_kernel]' parameters cannot use low-level shader IO attributes");
                ok = false;
            }
            if(p.type && !__hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*p.type, methodTmplParams)){
                MStringView gpuParamErr;
                if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*p.type, p.mode, m_symbols, gpuParamErr)){
                    reportError(errors, p.span, gpuParamErr);
                    ok = false;
                }
            }
        }
    }
    if(method.hasNumThreads && !validateThreadgroupDimensions(method.numThreadExprs, method.span, enclosingClass, &method, errors, &method.resolvedNumThreads, &method.hasResolvedNumThreads))
        ok = false;
    if(method.hasWaveSize){
        const b8 isEntry = method.isGpuKernel
            || (enclosingClass && enclosingClass->isGpuPipeline && SymbolTable::IsValidShaderStageName(method.name));
        if(!isEntry){
            reportError(errors, method.span, "'[wavesize(N)]' is only permitted on '[gpu_kernel]' functions or '[gpu_pipeline]' stage methods");
            ok = false;
        }
        else if(!validateWaveSizeAttribute(method.waveSize, errors, method.waveSizeExpr, method.span, enclosingClass, &method)){
            ok = false;
        }
    }
    if(!enclosingClass && method.ownerClassName.empty() && !method.isGpuKernel){
        for(ParamDecl& p : method.params){
            if((p.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u){
                reportError(errors, p.span, "'[perprimitive]' is only valid on 'fragment' shader input parameters");
                ok = false;
            }
            if(!__hidden_adhd_type_checker_decl::ValidateTessGeomStageIoParam(p, MStringView{}, false, nullptr, &method, m_symbols, p.span, m_arena, errors))
                ok = false;
        }
    }
    else if(enclosingClass && enclosingClass->isGpuPipeline && method.access == AccessSpecifier::Public && method.name == "mesh"){
        for(ParamDecl& p : method.params)
            p.isShaderPayload = false;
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
        || m_symbols.isSelfDefaultedType(*field.type, &classDecl)
        || FindTemplateParam(&classDecl, nullptr, field.type->name) != nullptr
    );
    return (field.defaultExpr != nullptr) || field.hasCtorInit || isAutoDefaultField;
}

b8 TypeChecker::validateClassImplementsInterfaceMethods(
    const ClassDecl& classDecl,
    const TypeRef& ifaceRef,
    const MStringView missingMethodMessage,
    MVector<const MethodDecl*>& outMatchedImpls,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    MVector<MethodDecl*> requiredInterfaceMethods(m_arena);
    m_symbols.collectAllInterfaceMethods(ifaceRef, requiredInterfaceMethods);
    const TypeRef* resolvedIfaceType = m_symbols.unwrapTypeAlias(&ifaceRef);
    const MStringView ifaceName = m_symbols.resolveBaseTypeName(ifaceRef.name);
    const InterfaceDecl* directIfaceDecl = m_symbols.findInterface(ifaceName);
    const Span<const TemplateParamDecl> ifaceParams = directIfaceDecl
        ? Span<const TemplateParamDecl>(directIfaceDecl->templateParams)
        : Span<const TemplateParamDecl>{};
    const Span<const TypeArg> ifaceArgs = resolvedIfaceType
        ? Span<const TypeArg>(resolvedIfaceType->templateArgs)
        : Span<const TypeArg>(ifaceRef.templateArgs);

    for(const MethodDecl* req : requiredInterfaceMethods){
        if(!req)
            continue;
        const MethodDecl* impl = nullptr;
        for(MethodDecl* m : classDecl.methods){
            if(!m || m->isConstructor || m->isDestructor || !m->templateParams.empty() || m->isOperator != req->isOperator || m->name != req->name || m->params.size() != req->params.size())
                continue;
            if(m->isConst == req->isConst && TypeComparator(m_symbols).doParamListsMatchWithSubst(m->params, req->params, ifaceParams, ifaceArgs)){
                impl = m;
                break;
            }
            b8 alreadyMatched = false;
            for(const MethodDecl* prevMatched : outMatchedImpls){
                if(prevMatched == m){
                    alreadyMatched = true;
                    break;
                }
            }
            if(!alreadyMatched && (!impl || m->isConst == req->isConst))
                impl = m;
        }
        if(!impl){
            reportError(errors, classDecl.span, missingMethodMessage);
            ok = false;
            continue;
        }
        outMatchedImpls.push_back(impl);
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
            reportError(errors, impl->params[mismatchIdx].span, "override method parameter 'const'/'mut' mode or type does not match interface contract");
            ok = false;
        }
    }
    return ok;
}

b8 TypeChecker::checkClassFieldInitializers(ClassDecl& classDecl, MVector<ParseError>& errors){
    b8 ok = true;
    ConstructorArgumentChecker ctorChecker(*this);
    for(FieldDecl* field : classDecl.fields){
        if(!field)
            continue;
        const TypeRef* ctorType = field->hasCtorInit ? field->type : nullptr;
        if(!field->hasCtorInit && !field->defaultExpr && !classDecl.isExtern && !field->isStatic)
            ctorType = ctorChecker.defaultClassType(field->type, &classDecl);
        if(field->defaultExpr || ctorType){
            MethodDecl fieldInitDummy(m_arena);
            MVector<ScopedVarInfo> emptyScope(m_arena);
            const ParamPassingMode::Enum fieldRefMode = field->type ? m_symbols.resolveRefMode(field->type) : ParamPassingMode::None;
            const b8 savedClassArenaCtx = m_inClassArenaContext;
            m_inClassArenaContext = true;
            if(field->defaultExpr){
                if(!LambdaCaptureAnalyzer(m_arena, emptyScope, m_symbols).bindFuncTarget(field->type, field->defaultExpr, errors))
                    ok = false;
                if(!checkExpr(fieldRefMode == ParamPassingMode::Mut, &classDecl, emptyScope, fieldInitDummy, *field->defaultExpr, errors))
                    ok = false;
                if(fieldRefMode == ParamPassingMode::Const && isRvalueTemporaryExpr(&classDecl, &fieldInitDummy, *field->defaultExpr, emptyScope)){
                    reportError(errors, field->span, "cannot bind 'const' reference member default initializer to a literal or rvalue temporary");
                    ok = false;
                }
            }
            if(ctorType && !ctorChecker.check(ctorType, field->span, &classDecl, emptyScope, fieldInitDummy, field->ctorArgs, errors, &field->resolvedConstructor))
                ok = false;
            else
                adaptSimdStorageInitializer(field->type, field->span, field->defaultExpr, field->hasCtorInit, field->ctorArgs);
            m_inClassArenaContext = savedClassArenaCtx;
        }
    }
    return ok;
}

b8 TypeChecker::IsValidConstFieldTarget(const TypeRef& typeRef, const SymbolTable& symbols, const u32 depth)noexcept{
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None)
        return BuiltinTypeSemantics::IsGpuBufferSpanOrPtr(hk);
    if(baseName == "Array" && effective.templateArgs.size() >= 1u && effective.templateArgs[0].type)
        return IsValidConstFieldTarget(*effective.templateArgs[0].type, symbols, depth + 1u);
    return false;
}

b8 TypeChecker::checkClassDecl(ClassDecl& classDecl, MVector<ParseError>& errors){
    if(classDecl.isExtern){
        b8 ok = true;
        if(!classDecl.hasExplicitLayout
            && !classDecl.isSlangExtern
            && !classDecl.isSlangStruct
            && !classDecl.isExternLayoutResolved
            && classDecl.templateParams.empty()
            && classDecl.implementedInterfaces.empty()
            && !classDecl.concreteBase
            && classDecl.methods.empty()
            && !classDecl.fields.empty()
            && !classDecl.isArenaOwner
            && !classDecl.isAbstract
            && !classDecl.isPolymorphicBase
            && __hidden_adhd_type_checker_decl::AreExternClassFieldsGpuPortable(classDecl, m_symbols))
        {
            classDecl.isSlangStruct = true;
        }
        return ok;
    }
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
        || classDecl.isReflect || classDecl.recordAlignment || hasMoveOnlyBase || classDecl.isLogic || classDecl.isSubsystem || !classDecl.assetTypeName.empty()
        || !classDecl.componentTypeName.empty() || !classDecl.systemTypeName.empty())){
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
    if(!classDecl.isExtern && !classDecl.isLogic && !classDecl.isSubsystem && classDecl.assetTypeName.empty() && classDecl.systemTypeName.empty()){
        b8 hasUserCtor = false;
        for(MethodDecl* m : classDecl.methods){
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
        if(classDecl.isArenaOwner || classDecl.isSerialize || classDecl.recordAlignment || classDecl.isLogic || classDecl.isSubsystem || !classDecl.assetTypeName.empty()
            || !classDecl.systemTypeName.empty() || !classDecl.componentTypeName.empty()){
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
        if(!classDecl.assetTypeName.empty() || classDecl.isSubsystem || !classDecl.componentTypeName.empty()){
            reportError(errors, classDecl.span, "'[system(\"...\")]' cannot be combined with asset, subsystem, or component attributes");
            ok = false;
        }
        if(!classDecl.templateParams.empty()){
            reportError(errors, classDecl.span, "'[system(\"...\")]' class cannot be a template");
            ok = false;
        }
    }

    if(classDecl.isSubsystem){
        if(classDecl.isSerialize){
            reportError(errors, classDecl.span, "'[subsystem]' class cannot be marked '[serialize]'");
            ok = false;
        }
        if(!classDecl.templateParams.empty()){
            reportError(errors, classDecl.span, "'[subsystem]' class cannot be a template");
            ok = false;
        }
        b8 inheritsISubsystem = false;
        for(const TypeRef* ifaceType : classDecl.implementedInterfaces){
            if(ifaceType && m_symbols.resolveBaseTypeName(ifaceType->name) == "ISubsystem"){
                inheritsISubsystem = true;
                break;
            }
        }
        if(!inheritsISubsystem){
            reportError(errors, classDecl.span, "'[subsystem]' class must inherit from 'ISubsystem' (e.g. 'class MySubsystem : ISubsystem')");
            ok = false;
        }
        if(!IsValidScriptNickname(classDecl.subsystemTypeName)){
            reportError(errors, classDecl.span, "'[subsystem(\"...\")]' nickname must be an identifier (1..127 ASCII chars, [A-Za-z_][A-Za-z0-9_]*) and must not be a reserved .nwb keyword");
            ok = false;
        }
        for(const MStringView parentName : classDecl.subsystemParentTypeNames){
            if(!IsValidScriptNickname(parentName)){
                reportError(errors, classDecl.span, "'[subsystem_depends(\"...\")]' nickname must be an identifier (1..127 ASCII chars, [A-Za-z_][A-Za-z0-9_]*) and must not be a reserved .nwb keyword");
                ok = false;
            }
            else if(parentName == classDecl.subsystemTypeName){
                reportError(errors, classDecl.span, "'[subsystem_depends(\"...\")]' cannot depend on itself");
                ok = false;
            }
        }
        b8 hasAnyCtor = false;
        b8 hasAccessibleDefaultCtor = false;
        for(const MethodDecl* m : classDecl.methods){
            if(!m)
                continue;
            if(m->isConstructor){
                hasAnyCtor = true;
                if(m->params.empty() && m->access != AccessSpecifier::Private)
                    hasAccessibleDefaultCtor = true;
            }
            else if(!m->isDestructor && (
                m->name == "subsystemTypeName"
                || m->name == "subsystemClassName"
                || m->name == "parentSubsystemTypeNames"
                || m->name == "hasUpdate"
                || m->name == "hasPostUpdate"
                || m->name == "subsystemFieldCount"
                || m->name == "subsystemFieldDescriptor"
                || m->name == "readSubsystemField"
                || m->name == "writeSubsystemField"
                || m->name == "readSubsystemAssetRefListCount"
                || m->name == "readSubsystemAssetRefListItem"
                || m->name == "writeSubsystemAssetRefList"
            )){
                reportError(errors, m->span, "'[subsystem]' reflection/identity method is generated automatically by the compiler and cannot be declared manually");
                ok = false;
            }
            else if(!m->isDestructor && (m->name == "initialize" || m->name == "deinitialize")){
                const b8 isInit = (m->name == "initialize");
                const b8 validReturn = m->returnType && (isInit ? m_symbols.resolveBaseTypeName(m->returnType->name) == "b8" : m_symbols.resolveBaseTypeName(m->returnType->name) == "void");
                const b8 validParam = m->params.size() == 1u
                    && m->params[0].type
                    && (m->params[0].mode == ParamPassingMode::Mut || m_symbols.resolveRefMode(m->params[0].type) == ParamPassingMode::Mut)
                    && m_symbols.resolveBaseTypeName(m->params[0].type->name) == "SubsystemContext";
                if(!m->isOverride || m->isStatic || m->isConst || m->access != AccessSpecifier::Public || !m->templateParams.empty() || !validReturn || !validParam){
                    reportError(
                        errors,
                        m->span,
                        isInit
                            ? "'[subsystem]' method 'initialize' must be 'public b8 initialize(mut SubsystemContext context)override'"
                            : "'[subsystem]' method 'deinitialize' must be 'public void deinitialize(mut SubsystemContext context)override'"
                    );
                    ok = false;
                }
            }
            else if(!m->isDestructor && (m->name == "onUpdate" || m->name == "onPostUpdate")){
                const b8 validReturn = m->returnType && m_symbols.resolveBaseTypeName(m->returnType->name) == "b8";
                const b8 validCtx = m->params.size() == 2u
                    && m->params[0].type
                    && (m->params[0].mode == ParamPassingMode::Mut || m_symbols.resolveRefMode(m->params[0].type) == ParamPassingMode::Mut)
                    && m_symbols.resolveBaseTypeName(m->params[0].type->name) == "SubsystemContext";
                const b8 validDelta = m->params.size() == 2u
                    && m->params[1].type
                    && m_symbols.resolveBaseTypeName(m->params[1].type->name) == "f32"
                    && m->params[1].mode != ParamPassingMode::Mut
                    && m_symbols.resolveRefMode(m->params[1].type) == ParamPassingMode::None;
                if(!m->isOverride || m->isStatic || m->isConst || m->access != AccessSpecifier::Public || !m->templateParams.empty() || !validReturn || !validCtx || !validDelta){
                    reportError(
                        errors,
                        m->span,
                        m->name == "onUpdate"
                            ? "'[subsystem]' method 'onUpdate' must be 'public b8 onUpdate(mut SubsystemContext context, const f32 delta)override'"
                            : "'[subsystem]' method 'onPostUpdate' must be 'public b8 onPostUpdate(mut SubsystemContext context, const f32 delta)override'"
                    );
                    ok = false;
                }
            }
        }
        if(hasAnyCtor && !hasAccessibleDefaultCtor){
            reportError(errors, classDecl.span, "'[subsystem]' class must be default-constructible (define an accessible 0-argument constructor or omit custom constructors)");
            ok = false;
        }
    }

    if(!classDecl.componentTypeName.empty()){
        if(classDecl.isSerialize || classDecl.isLogic || classDecl.isSubsystem || !classDecl.assetTypeName.empty() || !classDecl.systemTypeName.empty()){
            reportError(errors, classDecl.span, "'[component(\"...\")]' cannot be combined with '[serialize]', '[logic]', '[subsystem]', '[asset(\"...\")]', or '[system(\"...\")]'");
            ok = false;
        }
    }

    if(classDecl.isLogic){
        if(classDecl.isSerialize){
            reportError(errors, classDecl.span, "'[logic]' class cannot be marked '[serialize]'");
            ok = false;
        }
        if(!classDecl.templateParams.empty()){
            reportError(errors, classDecl.span, "'[logic]' class cannot be a template");
            ok = false;
        }
        if(!IsValidScriptNickname(classDecl.logicTypeName)){
            reportError(errors, classDecl.span, "'[logic(\"...\")]' nickname must be an identifier (1..127 ASCII chars, [A-Za-z_][A-Za-z0-9_]*) and must not be a reserved .nwb keyword");
            ok = false;
        }
        b8 inheritsILogic = false;
        for(const TypeRef* ifaceType : classDecl.implementedInterfaces){
            if(ifaceType && m_symbols.resolveBaseTypeName(ifaceType->name) == "ILogic"){
                inheritsILogic = true;
                break;
            }
        }
        if(!inheritsILogic){
            reportError(errors, classDecl.span, "'[logic]' class must inherit from 'ILogic' (e.g. 'class MyLogic : ILogic')");
            ok = false;
        }
        b8 hasAnyCtor = false;
        b8 hasAccessibleDefaultCtor = false;
        for(const MethodDecl* m : classDecl.methods){
            if(!m)
                continue;
            if(m->isConstructor){
                hasAnyCtor = true;
                if(m->params.empty() && m->access != AccessSpecifier::Private)
                    hasAccessibleDefaultCtor = true;
            }
            else if(!m->isDestructor && (
                m->name == "logicTypeName"
                || m->name == "logicClassName"
                || m->name == "hasUpdate"
                || m->name == "hasFixedUpdate"
                || m->name == "logicFieldCount"
                || m->name == "logicFieldDescriptor"
                || m->name == "readLogicField"
                || m->name == "writeLogicField"
            )){
                reportError(errors, m->span, "'[logic]' reflection/identity method is generated automatically by the compiler and cannot be declared manually");
                ok = false;
            }
            else if(!m->isDestructor && (m->name == "onStart" || m->name == "onUpdate" || m->name == "onFixedUpdate" || m->name == "onDestroy")){
                const b8 needsDelta = (m->name == "onUpdate" || m->name == "onFixedUpdate");
                const b8 validReturn = m->returnType && m_symbols.resolveBaseTypeName(m->returnType->name) == "void";
                const b8 validCtx = !m->params.empty()
                    && m->params[0].type
                    && (m->params[0].mode == ParamPassingMode::Mut || m_symbols.resolveRefMode(m->params[0].type) == ParamPassingMode::Mut)
                    && m_symbols.resolveBaseTypeName(m->params[0].type->name) == "LogicContext";
                b8 validParams = validCtx && m->params.size() == (needsDelta ? 2u : 1u);
                if(validParams && needsDelta){
                    validParams = m->params[1].type
                        && m_symbols.resolveBaseTypeName(m->params[1].type->name) == "f32"
                        && m->params[1].mode != ParamPassingMode::Mut
                        && m_symbols.resolveRefMode(m->params[1].type) == ParamPassingMode::None;
                }
                if(!m->isOverride || m->isStatic || m->isConst || m->access != AccessSpecifier::Public || !m->templateParams.empty() || !validReturn || !validParams){
                    reportError(
                        errors,
                        m->span,
                        m->name == "onStart"
                            ? "'[logic]' method 'onStart' must be 'public void onStart(mut LogicContext context)override'"
                            : (m->name == "onUpdate"
                                ? "'[logic]' method 'onUpdate' must be 'public void onUpdate(mut LogicContext context, const f32 delta)override'"
                                : (m->name == "onFixedUpdate"
                                    ? "'[logic]' method 'onFixedUpdate' must be 'public void onFixedUpdate(mut LogicContext context, const f32 fixedDelta)override'"
                                    : "'[logic]' method 'onDestroy' must be 'public void onDestroy(mut LogicContext context)override'"))
                    );
                    ok = false;
                }
            }
        }
        if(hasAnyCtor && !hasAccessibleDefaultCtor){
            reportError(errors, classDecl.span, "'[logic]' class must be default-constructible (define an accessible 0-argument constructor or omit custom constructors)");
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
            else if(!checkTypeRef(*ifaceType, errors, &classDecl, nullptr)){
                ok = false;
            }
            continue;
        }
        if(!checkTypeRef(*ifaceType, errors, &classDecl, nullptr))
            ok = false;
        if(classDecl.isExtern)
            continue;
        if(!validateClassImplementsInterfaceMethods(classDecl, *ifaceType, "class does not implement required interface method", matchedOverrideImpls, errors))
            ok = false;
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
                    __hidden_adhd_type_checker_decl::MatchPolymorphicSdkOverride(*sdk, m_symbols, *m, matchesInterface);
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
                        __hidden_adhd_type_checker_decl::MatchPolymorphicSdkOverride(*sdk, m_symbols, *m, matchesInterface);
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
                    if((!classDecl.concreteBase || classDecl.concreteBase->name != ifaceName) && ifaceName != "ISubsystem" && ifaceName != "ILogic" && !m_symbols.findInterface(ifaceName) && !IsNonCopyableBaseInterfaceName(ifaceName)){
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
            if(!checkTypeRef(*field->type, errors, &classDecl, nullptr))
                ok = false;
            if(!classDecl.isExtern && !classDecl.isImported){
                const MStringView baseFieldType = m_symbols.resolveBaseTypeName(field->type->name);
                if(m_symbols.resolveRefMode(field->type) == ParamPassingMode::None && (m_symbols.findInterface(baseFieldType) || m_symbols.isAbstractBuiltinType(baseFieldType))){
                    reportError(errors, field->span, "class member of 'interface' type must specify 'const' or 'mut'; interfaces cannot be stored by value");
                    ok = false;
                }
                if(TypeLayoutAnalyzer(m_symbols).containsSimdRegisterType(*field->type)){
                    reportError(errors, field->span, "class member cannot hold SIMD calculation type ('VectorHalf', 'VectorSingle', 'VectorDouble', 'MatrixSingle', 'MatrixDouble'); use memory-layout types instead");
                    ok = false;
                }
                if(field->isGloballyCoherent && !__hidden_adhd_type_checker_decl::IsValidGloballyCoherentTarget(*field->type, ParamPassingMode::Mut, false, m_symbols)){
                    reportError(errors, field->span, "'[globallycoherent]' on a field requires a writable GPU handle ('GpuBuffer<T>', 'GpuSpan<T>', 'GpuRWRawBuffer', 'GpuRWTexture*', 'RWStructuredBuffer<T>', 'RWByteAddressBuffer', 'RWTexture*') or struct containing writable GPU handles");
                    ok = false;
                }
                if(field->isConst && (field->isReflect || field->isTransient || (classDecl.isReflect && field->access == AccessSpecifier::Public))){
                    reportError(errors, field->span, "'const' GPU handle fields cannot be combined with '[reflect]' or '[transient]'");
                    ok = false;
                }
                if(!field->isStatic && (!field->vertexFormat.empty() || field->hasVertexBufferIndex || field->isVertexInstanced) && field->shaderSemantic.empty()){
                    reportError(errors, field->span, "vertex layout attributes ('vertex_format', 'vertex_stream', 'vertex_instanced') require '[semantic(\"...\")]'");
                    ok = false;
                }
                if(!field->isStatic && !field->vertexFormat.empty()){
                    const TypeRef* vfUnw = m_symbols.unwrapTypeAlias(field->type);
                    const MStringView vfBase = vfUnw ? m_symbols.resolveBaseTypeName(vfUnw->name) : baseFieldType;
                    const MStringView naturalFmt = BuiltinTypeSemantics::TryMapAdhdVertexTypeToRhiFormat(vfBase);
                    if(!naturalFmt.empty() && field->vertexFormat == naturalFmt){
                        reportError(errors, field->span, "'[vertex_format(...)]' is prohibited when it matches the field's natural format; vertex format is decided automatically from the field type");
                        ok = false;
                    }
                }
                if(classDecl.isLogic && !field->isStatic && IsFieldReflected(*field)){
                    if(field->name == "enabled"){
                        reportError(errors, field->span, "'[logic]' class cannot declare a reflected field named 'enabled' (reserved for logic component enabled state)");
                        ok = false;
                    }
                    ClassifiedLogicFieldType classified;
                    if(!ClassifyLogicReflectedFieldType(*field->type, m_symbols, classified)){
                        reportError(errors, field->span, "reflected field type on '[logic]' class is not supported; mark internal fields 'private' or '[transient]'");
                        ok = false;
                    }
                }
                if(classDecl.isSubsystem && !field->isStatic && IsFieldReflected(*field)){
                    ClassifiedLogicFieldType classified;
                    if(!ClassifyLogicReflectedFieldType(*field->type, m_symbols, classified, true)){
                        reportError(errors, field->span, "reflected field type on '[subsystem]' class is not supported; mark internal fields 'private' or '[transient]'");
                        ok = false;
                    }
                }
            }
        }
        if(!classDecl.isExtern && !classDecl.isImported && !field->isStatic && !hasFieldInlineOrAutoDefault(classDecl, *field) && !hasConstructor){
            reportError(errors, field->span, "class member has no inline default value and class defines no constructor to initialize it");
            ok = false;
        }
    }

    if(!checkClassFieldInitializers(classDecl, errors))
        ok = false;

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
        if(m->isSynthesizedMaterialMethod)
            continue;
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
        const b8 prevRecordHeaders = m_recordGlobalHeaders;
        m_recordGlobalHeaders = true;
        if(!m_parallelValidator.validateMethod(*m, errors))
            ok = false;
        if(!checkMethodBody(&classDecl, *m, errors))
            ok = false;
        m_recordGlobalHeaders = prevRecordHeaders;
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
        prepareGpuPipelineStageIoParams(classDecl);
        MVector<MStringView> seenStages(m_arena);
        struct SeenPushParam{
            const ParamDecl* param;
        };
        MVector<SeenPushParam> seenPushParams(m_arena);
        for(const ClassDecl::GpuPipelineStageBorrow& borrow : classDecl.borrowedStages){
            if(!borrow.resolvedMethod || !borrow.resolvedTarget || borrow.resolvedStageName.empty())
                continue;
            seenStages.push_back(borrow.resolvedStageName);
            for(usize pi = 0u; pi < borrow.resolvedMethod->params.size(); ++pi){
                const ParamDecl& bp = borrow.resolvedMethod->params[pi];
                if(!GpuPartitionAnalyzer::IsGpuPipelinePushParam(*borrow.resolvedTarget, *borrow.resolvedMethod, pi, bp, m_symbols))
                    continue;
                seenPushParams.push_back(SeenPushParam{ &bp });
            }
        }
        const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(classDecl);

        for(MethodDecl* m : classDecl.methods){
            if(!m)
                continue;
            if(m->isConstructor || m->isDestructor || m->isOperator || !m->templateParams.empty()){
                reportError(errors, m->span, "'[gpu_pipeline]' cannot declare constructors, destructors, operators, or template methods");
                ok = false;
                continue;
            }
            const b8 isPublicStage = (m->access == AccessSpecifier::Public);
            const b8 isPatchConst = (m == patchConstMethod);
            if(!isPublicStage && !isPatchConst)
                continue;
            if(isPublicStage){
                const MStringView effStage = GpuPartitionAnalyzer::EffectivePipelineStageName(*m);
                if(!SymbolTable::IsValidShaderStageName(effStage)){
                    reportError(errors, m->span, "'public' method in '[gpu_pipeline]' must be a shader stage name ('vertex', 'hull', 'domain', 'geometry', 'fragment', 'mesh', 'amplification', 'compute', etc.) or carry '[ray_stage(\"...\")]'");
                    ok = false;
                    continue;
                }
                const b8 allowMultiRtStage = GpuPartitionAnalyzer::IsRayTracingStageName(effStage) && effStage != "raygeneration";
                if(!allowMultiRtStage && ContainsStringView(seenStages, effStage)){
                    reportError(errors, m->span, "duplicate shader stage method in '[gpu_pipeline]'");
                    ok = false;
                    continue;
                }
                if(!ContainsStringView(seenStages, effStage))
                    seenStages.push_back(effStage);
                for(const ShaderDefineAxis& sd : m->shaderDefines){
                    for(const ShaderDefineAxis& cd : classDecl.shaderDefines){
                        if(cd.name == sd.name){
                            reportError(errors, m->span, "duplicate '[shader_define]' key already declared on enclosing '[gpu_pipeline]'");
                            ok = false;
                            break;
                        }
                    }
                }
                if(m->name == "compute" && !m->hasNumThreads){
                    m->numThreads[0] = "64";
                    m->numThreads[1] = "1";
                    m->numThreads[2] = "1";
                    m->resolvedNumThreads = Array<u32, 3u>{ 64u, 1u, 1u };
                    m->hasResolvedNumThreads = true;
                    m->hasNumThreads = true;
                }
                if(!validateGpuPipelineStageAttrs(&classDecl, effStage, m->span, *m, errors))
                    ok = false;
            }

            const Span<const TemplateParamDecl> classTmplParams(classDecl.templateParams.data(), classDecl.templateParams.size());
            u32 shaderRecordCount = 0u;
            for(usize pi = 0u; pi < m->params.size(); ++pi){
                ParamDecl& p = m->params[pi];
                if(!validateGpuPipelineStageParamAttribute(classDecl, *m, p.span, p, errors))
                    ok = false;
                if(p.isShaderRecord){
                    ++shaderRecordCount;
                    if(shaderRecordCount > 1u){
                        reportError(errors, p.span, "RT stage method in '[gpu_pipeline]' can have at most one '[shader_record]' parameter");
                        ok = false;
                    }
                    continue;
                }
                if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(classDecl, *m, pi, p, m_symbols))
                    continue;
                if(!p.type)
                    continue;
                if(!__hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*p.type, classTmplParams)){
                    MStringView gpuParamErr;
                    if(!GpuPartitionAnalyzer::IsValidGpuKernelParam(*p.type, p.mode, m_symbols, gpuParamErr)){
                        reportError(errors, p.span, gpuParamErr);
                        ok = false;
                        continue;
                    }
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
                        reportError(errors, p.span, "shared parameter across '[gpu_pipeline]' stages must have matching 'const'/'mut' mode and type");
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
        else{
            MVector<ShaderDefineAxis> unionStageDefines(m_arena);
            GpuPartitionAnalyzer::ForEachGpuPipelineStage(classDecl, [&](const ClassDecl&, const MethodDecl& m, MStringView){
                if(!m.hasBody)
                    return;
                for(const ShaderDefineAxis& sd : m.shaderDefines){
                    const ShaderDefineAxis* seenDef = nullptr;
                    for(const ShaderDefineAxis& ud : unionStageDefines){
                        if(ud.name == sd.name){
                            seenDef = &ud;
                            break;
                        }
                    }
                    if(!seenDef){
                        unionStageDefines.push_back(sd);
                        continue;
                    }
                    b8 valuesMatch = (seenDef->values.size() == sd.values.size());
                    for(usize vi = 0u; valuesMatch && vi < sd.values.size(); ++vi){
                        if(seenDef->values[vi] != sd.values[vi])
                            valuesMatch = false;
                    }
                    if(!valuesMatch){
                        reportError(errors, m.span, "conflicting '[shader_define]' value lists for the same key across '[gpu_pipeline]' stages");
                        ok = false;
                    }
                }
            });
        }

        if(!validateGpuPipelineGraphicsChain(classDecl, errors))
            ok = false;
        if(!validateGpuPipelineMeshAndFragment(classDecl, errors))
            ok = false;
        if(!validateGpuPipelineState(classDecl, errors))
            ok = false;

        if(!classDecl.borrowedStages.empty()){
            MVector<GpuPipelineMergedParam> selfMerged(m_arena);
            GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(classDecl, m_symbols, selfMerged);
            MVector<usize> selfOffsets(m_arena);
            GpuPipelineParamLayout selfLayout;
            const b8 selfOffsetsOk = GpuPartitionAnalyzer::ComputeGpuPipelineParamLayout(selfMerged, m_symbols, selfLayout, &selfOffsets);
            const b8 selfUsesSpill = !selfOffsetsOk || selfLayout.byteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes;

            const TypeComparator comparator(m_symbols);
            for(const ClassDecl::GpuPipelineStageBorrow& borrow : classDecl.borrowedStages){
                if(!borrow.resolvedTarget || !borrow.resolvedMethod)
                    continue;
                b8 borrowHasNonIoParams = false;
                for(usize pi = 0u; pi < borrow.resolvedMethod->params.size(); ++pi){
                    const ParamDecl& bp = borrow.resolvedMethod->params[pi];
                    if(GpuPartitionAnalyzer::IsGpuPipelinePushParam(*borrow.resolvedTarget, *borrow.resolvedMethod, pi, bp, m_symbols)){
                        borrowHasNonIoParams = true;
                        break;
                    }
                }
                if(!borrowHasNonIoParams)
                    continue;
                MVector<GpuPipelineMergedParam> targetMerged(m_arena);
                GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(*borrow.resolvedTarget, m_symbols, targetMerged);
                MVector<usize> targetOffsets(m_arena);
                GpuPipelineParamLayout targetLayout;
                const b8 targetOffsetsOk = GpuPartitionAnalyzer::ComputeGpuPipelineParamLayout(targetMerged, m_symbols, targetLayout, &targetOffsets);
                const b8 targetUsesSpill = !targetOffsetsOk || targetLayout.byteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes;
                if(targetUsesSpill != selfUsesSpill){
                    reportError(errors, borrow.span, "'[use_stage(...)]' parameter spill mode (<= 128 bytes vs spill buffer) mismatches target pipeline");
                    ok = false;
                    continue;
                }
                for(usize pi = 0u; pi < borrow.resolvedMethod->params.size(); ++pi){
                    const ParamDecl& bp = borrow.resolvedMethod->params[pi];
                    if(!GpuPartitionAnalyzer::IsGpuPipelinePushParam(*borrow.resolvedTarget, *borrow.resolvedMethod, pi, bp, m_symbols))
                        continue;
                    usize targetIdx = usize(-1);
                    usize selfIdx = usize(-1);
                    for(usize ti = 0u; ti < targetMerged.size(); ++ti){
                        if(targetMerged[ti].name == bp.name){ targetIdx = ti; break; }
                    }
                    for(usize si = 0u; si < selfMerged.size(); ++si){
                        if(selfMerged[si].name == bp.name){ selfIdx = si; break; }
                    }
                    if(targetIdx == usize(-1) || selfIdx == usize(-1)
                        || !selfOffsetsOk || !targetOffsetsOk
                        || selfOffsets[selfIdx] != targetOffsets[targetIdx]
                        || !comparator.areEquivalent(selfMerged[selfIdx].type, targetMerged[targetIdx].type))
                    {
                        reportError(errors, borrow.span, "'[use_stage(...)]' borrowed stage parameter offset or type mismatches target pipeline push-constant layout");
                        ok = false;
                        break;
                    }
                }
            }
        }
    }

    return ok;
}

void TypeChecker::prepareGpuPipelineStageIoParams(ClassDecl& pipeline)const{
    MethodDecl* ampMethod = nullptr;
    MethodDecl* msMethod = nullptr;
    MethodDecl* hsMethod = nullptr;
    MethodDecl* dsMethod = nullptr;
    MethodDecl* gsMethod = nullptr;
    MethodDecl* fsMethod = nullptr;
    for(MethodDecl* pm : pipeline.methods){
        if(!pm || pm->access != AccessSpecifier::Public || pm->isConstructor || pm->isDestructor || pm->isOperator || !pm->hasBody)
            continue;
        if(pm->name == "amplification")
            ampMethod = pm;
        else if(pm->name == "mesh")
            msMethod = pm;
        else if(pm->name == "hull")
            hsMethod = pm;
        else if(pm->name == "domain")
            dsMethod = pm;
        else if(pm->name == "geometry")
            gsMethod = pm;
        else if(pm->name == "fragment")
            fsMethod = pm;
    }
    const Span<const TemplateParamDecl> pipeTmplParams(pipeline.templateParams.data(), pipeline.templateParams.size());
    if(msMethod){
        for(ParamDecl& p : msMethod->params)
            p.isShaderPayload = false;
        if(ampMethod){
            MVector<__hidden_adhd_type_checker_decl::DispatchMeshCallSite> calls(m_arena);
            __hidden_adhd_type_checker_decl::CollectDispatchMeshCallsInMethod(&pipeline, *ampMethod, m_arena, calls);
            const TypeRef* knownAmpPayloadType = nullptr;
            b8 hasConflictingOrUnknownCalls = false;
            for(const __hidden_adhd_type_checker_decl::DispatchMeshCallSite& cs : calls){
                if(!cs.payloadType){
                    hasConflictingOrUnknownCalls = true;
                    break;
                }
                const TypeRef* unw = m_symbols.unwrapTypeAlias(cs.payloadType);
                const TypeRef* eff = unw ? unw : cs.payloadType;
                if(!knownAmpPayloadType)
                    knownAmpPayloadType = eff;
                else if(!TypeComparator(m_symbols).areEquivalent(knownAmpPayloadType, eff)){
                    hasConflictingOrUnknownCalls = true;
                    break;
                }
            }
            if(!hasConflictingOrUnknownCalls && knownAmpPayloadType){
                ParamDecl* unsharedMatch = nullptr;
                ParamDecl* firstMatch = nullptr;
                for(ParamDecl& p : msMethod->params){
                    if(!__hidden_adhd_type_checker_decl::IsCandidateMeshPayloadParam(p, m_symbols, pipeTmplParams))
                        continue;
                    if(!TypeComparator(m_symbols).areEquivalent(knownAmpPayloadType, p.type))
                        continue;
                    if(!firstMatch)
                        firstMatch = &p;
                    if(!__hidden_adhd_type_checker_decl::HasSharedNonIoParamWithOtherStages(pipeline, *msMethod, p.name, m_symbols)){
                        unsharedMatch = &p;
                        break;
                    }
                }
                if(ParamDecl* chosen = unsharedMatch ? unsharedMatch : firstMatch)
                    chosen->isShaderPayload = true;
            }
            else if(calls.empty()){
                for(ParamDecl& p : msMethod->params){
                    if(!__hidden_adhd_type_checker_decl::IsCandidateMeshPayloadParam(p, m_symbols, pipeTmplParams))
                        continue;
                    if(!__hidden_adhd_type_checker_decl::HasSharedNonIoParamWithOtherStages(pipeline, *msMethod, p.name, m_symbols)){
                        p.isShaderPayload = true;
                        break;
                    }
                }
            }
        }
    }
    if(hsMethod && dsMethod){
        u32 pcMatchCount = 0u;
        const MethodDecl* const autoPatchConstMethod = __hidden_adhd_type_checker_decl::FindAutoPipelinePatchConstantMethod(dsMethod, m_symbols, pipeline, pcMatchCount);
        if(pcMatchCount == 1u && autoPatchConstMethod){
            hsMethod->patchConstantFunc = autoPatchConstMethod->name;
            if(autoPatchConstMethod->returnType){
                MStringView deducedDomain;
                MStringView domainErr;
                if(__hidden_adhd_type_checker_decl::TryDeduceTessDomainFromType(*autoPatchConstMethod->returnType, m_symbols, 0u, deducedDomain, domainErr)
                    == __hidden_adhd_type_checker_decl::TessDomainDeduceStatus::FoundValid)
                {
                    hsMethod->tessDomain = deducedDomain;
                    dsMethod->tessDomain = deducedDomain;
                }
            }
        }
        for(const ParamDecl& dp : dsMethod->params){
            if(!dp.type)
                continue;
            const TypeRef* dpu = m_symbols.unwrapTypeAlias(dp.type);
            const TypeRef& dpe = dpu ? *dpu : *dp.type;
            if(m_symbols.resolveBaseTypeName(dpe.name) != "OutputPatch")
                continue;
            u64 outPatchCp = 0u;
            if(dpe.templateArgs.size() >= 2u
                && dpe.templateArgs[1].constantExpr
                && !__hidden_adhd_type_checker_decl::ConstExprUsesTemplateParams(dpe.templateArgs[1].constantExpr, pipeTmplParams)
                && __hidden_adhd_type_checker_decl::TryEvaluatePatchOrArrayCount(dpe, m_symbols, outPatchCp)
                && outPatchCp > 0u)
            {
                hsMethod->outputControlPointsExpr = dpe.templateArgs[1].constantExpr;
                MString cpText(m_arena);
                AppendUnsignedDecimal(cpText, static_cast<u32>(outPatchCp));
                hsMethod->outputControlPointsText = InternArenaString(m_arena, MStringView(cpText.data(), cpText.size()));
            }
            break;
        }
    }
    if(dsMethod){
        for(ParamDecl& p : dsMethod->params)
            p.isPatchConstantInput = false;
        const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(pipeline);
        if(patchConstMethod && patchConstMethod->returnType){
            const TypeRef* pcRetUnw = m_symbols.unwrapTypeAlias(patchConstMethod->returnType);
            const TypeRef* pcRetEff = pcRetUnw ? pcRetUnw : patchConstMethod->returnType;
            const MStringView pcRetBase = m_symbols.resolveBaseTypeName(pcRetEff->name);
            if(pcRetBase != "void"){
                ParamDecl* unsharedMatch = nullptr;
                ParamDecl* firstMatch = nullptr;
                for(ParamDecl& p : dsMethod->params){
                    if(p.mode != ParamPassingMode::Const || !p.type || !p.shaderSemantic.empty() || p.shaderInterpolationMask != 0u)
                        continue;
                    const TypeRef* pUnw = m_symbols.unwrapTypeAlias(p.type);
                    const TypeRef* pEff = pUnw ? pUnw : p.type;
                    const MStringView pBase = m_symbols.resolveBaseTypeName(pEff->name);
                    if(pBase == "InputPatch" || pBase == "OutputPatch" || BuiltinTypeSemantics::IsGpuHandleType(pBase))
                        continue;
                    if(!TypeComparator(m_symbols).areEquivalent(pcRetEff, pEff))
                        continue;
                    if(!firstMatch)
                        firstMatch = &p;
                    if(!__hidden_adhd_type_checker_decl::HasSharedNonIoParamWithOtherStages(pipeline, *dsMethod, p.name, m_symbols)){
                        unsharedMatch = &p;
                        break;
                    }
                }
                if(ParamDecl* chosen = unsharedMatch ? unsharedMatch : firstMatch)
                    chosen->isPatchConstantInput = true;
            }
        }
    }
    if(gsMethod){
        if(!__hidden_adhd_type_checker_decl::DeduceGeometryStageInputPrimitive(&pipeline, m_symbols, *gsMethod, m_arena, nullptr))
            return;
    }
    if(msMethod && fsMethod){
        const TypeRef* meshVertType = GpuPartitionAnalyzer::FindGpuPipelineMeshOutputElementType(pipeline, "OutputVertices", m_symbols);
        const TypeRef* meshPrimType = GpuPartitionAnalyzer::FindGpuPipelineMeshOutputElementType(pipeline, "OutputPrimitives", m_symbols);
        if(meshPrimType){
            const TypeComparator comp(m_symbols);
            const b8 sameAsVert = meshVertType && comp.areEquivalent(meshVertType, meshPrimType);
            b8 skippedVert = !sameAsVert;
            for(ParamDecl& p : fsMethod->params){
                if(p.mode != ParamPassingMode::Const || !p.type || !p.shaderSemantic.empty() || p.shaderInterpolationMask != 0u)
                    continue;
                if(!comp.areEquivalent(meshPrimType, p.type))
                    continue;
                if(__hidden_adhd_type_checker_decl::HasSharedNonIoParamWithOtherStages(pipeline, *fsMethod, p.name, m_symbols))
                    continue;
                if(!skippedVert){
                    skippedVert = true;
                    continue;
                }
                p.shaderInterpolationMask |= ShaderInterpolationFlags::PerPrimitive;
                break;
            }
        }
    }
}

b8 TypeChecker::validateGpuPipelineStageAttrs(
    const ClassDecl* const pipeline,
    const MStringView stageName,
    const SourceSpan errorSpan,
    MethodDecl& method,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    const ClassDecl* const tmplClass = (pipeline && !pipeline->templateParams.empty()) ? pipeline : nullptr;
    const MethodDecl* const tmplMethod = !method.templateParams.empty() ? &method : nullptr;

    if(stageName == "mesh" && !__hidden_adhd_type_checker_decl::DeduceMeshOutputTopology(pipeline, m_symbols, method, m_arena, errors))
        ok = false;

    if(!method.outputTopology.empty()){
        if(stageName == "hull"){
            if(method.outputTopology != "triangle_cw" && method.outputTopology != "triangle_ccw" && method.outputTopology != "line" && method.outputTopology != "point"){
                reportError(errors, errorSpan, "'[outputtopology(\"...\")]' in 'hull' stage expects \"triangle_cw\", \"triangle_ccw\", \"line\", or \"point\"");
                ok = false;
            }
        }
        else if(stageName != "mesh"){
            reportError(errors, errorSpan, "'[outputtopology(...)]' is only valid in 'hull' shader stages");
            ok = false;
        }
    }

    if(!method.tessPartitioning.empty() && stageName != "hull"){
        reportError(errors, errorSpan, "'[partitioning(...)]' is only valid in 'hull' shader stages");
        ok = false;
    }
    if(!method.outputControlPointsText.empty() && stageName != "hull"){
        reportError(errors, errorSpan, "'[outputcontrolpoints(...)]' is only valid in 'hull' shader stages");
        ok = false;
    }
    if(!method.maxTessFactorText.empty() && stageName != "hull"){
        reportError(errors, errorSpan, "'[maxtessfactor(...)]' is only valid in 'hull' shader stages");
        ok = false;
    }
    if(!method.maxVertexCountText.empty() && stageName != "geometry"){
        reportError(errors, errorSpan, "'[maxvertexcount(...)]' is only valid in 'geometry' shader stages");
        ok = false;
    }
    if(!method.geometryInstanceCountText.empty() && stageName != "geometry"){
        reportError(errors, errorSpan, "'[instance(...)]' is only valid in 'geometry' shader stages");
        ok = false;
    }

    const auto validatePositiveIntAttr = [&](const Expr* const attrExpr, const i64 minVal, const i64 maxVal, const MStringView attrDisplayName) -> b8{
        if(!attrExpr)
            return true;
        i64 val = 0;
        b8 dep = false;
        if(!evaluateAttrIntExpr(attrExpr, tmplClass, tmplMethod, {}, {}, errorSpan, val, dep, errors))
            return false;
        if(dep)
            return true;
        if(val < minVal || val > maxVal){
            MString msg(m_arena);
            msg.append("'[").append(attrDisplayName).append("(...)]' value must be in range [");
            AppendUnsignedDecimal(msg, static_cast<u32>(minVal));
            msg.append(", ");
            AppendUnsignedDecimal(msg, static_cast<u32>(maxVal));
            msg.push_back(']');
            reportError(errors, errorSpan, MStringView(msg.data(), msg.size()));
            return false;
        }
        return true;
    };
    if(!validatePositiveIntAttr(method.outputControlPointsExpr, 1, 32, "outputcontrolpoints"))
        ok = false;
    if(!validatePositiveIntAttr(method.maxVertexCountExpr, 1, 1024, "maxvertexcount"))
        ok = false;
    if(!validatePositiveIntAttr(method.geometryInstanceCountExpr, 1, 32, "instance"))
        ok = false;
    if(method.maxTessFactorExpr){
        f32 tessVal = 0.0f;
        b8 dep = false;
        if(!evaluateAttrFloatExpr(method.maxTessFactorExpr, tmplClass, tmplMethod, {}, {}, errorSpan, tessVal, dep, errors))
            ok = false;
        else if(!dep && !(tessVal > 0.0f)){
            reportError(errors, errorSpan, "'[maxtessfactor(F)]' value must be > 0");
            ok = false;
        }
    }

    if(stageName == "hull"){
        if(method.tessPartitioning.empty() || method.outputTopology.empty()){
            reportError(errors, errorSpan, "'hull' stage in '[gpu_pipeline]' requires '[partitioning(...)]' and '[outputtopology(...)]'");
            ok = false;
        }
    }
    else if(stageName == "domain"){
    }
    else if(stageName == "mesh"){
    }
    else if(stageName == "geometry"){
        if(method.maxVertexCountText.empty()){
            reportError(errors, errorSpan, "'geometry' stage requires '[maxvertexcount(N)]'");
            ok = false;
        }
        const TypeRef* retUnw = method.returnType ? m_symbols.unwrapTypeAlias(method.returnType) : nullptr;
        const MStringView retBase = retUnw ? m_symbols.resolveBaseTypeName(retUnw->name) : MStringView{};
        if(method.returnsReference || (method.returnType && retBase != "void")){
            reportError(errors, errorSpan, "'geometry' stage must return 'void'; emit vertices through a 'mut PointStream/LineStream/TriangleStream' parameter");
            ok = false;
        }
    }
    return ok;
}

b8 TypeChecker::validateGpuPipelineStageParamAttribute(
    const ClassDecl& pipeline,
    const MethodDecl& stageMethod,
    const SourceSpan errorSpan,
    ParamDecl& param,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    const b8 isPatchConstFn = (GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(pipeline) == &stageMethod);
    const MStringView stageName = isPatchConstFn ? MStringView{} : GpuPartitionAnalyzer::EffectivePipelineStageName(stageMethod);
    if(stageName == "fragment" && param.mode == ParamPassingMode::Const && param.type && !param.shaderSemantic.empty()
        && !__hidden_adhd_type_checker_decl::DeduceIntegerInterpolation(*param.type, param.shaderSemantic, m_symbols, errorSpan, param.shaderInterpolationMask, m_arena, errors))
    {
        ok = false;
    }
    if(SymbolTable::StageSupportsThreadGroupSemantics(stageName) && !param.shaderSemantic.empty()){
        MStringView replacement;
        if(KeywordSemantics::EqualsAsciiIgnoreCase(param.shaderSemantic, "SV_DispatchThreadID"))
            replacement = "GpuIndex(), GpuIndex2(), or GpuIndex3()";
        else if(KeywordSemantics::EqualsAsciiIgnoreCase(param.shaderSemantic, "SV_GroupThreadID"))
            replacement = "GpuLocalIndex(), GpuLocalIndex2(), or GpuLocalIndex3()";
        else if(KeywordSemantics::EqualsAsciiIgnoreCase(param.shaderSemantic, "SV_GroupID"))
            replacement = "GpuGroupId(), GpuGroupId2(), or GpuGroupId3()";
        else if(KeywordSemantics::EqualsAsciiIgnoreCase(param.shaderSemantic, "SV_GroupIndex"))
            replacement = "GpuGroupIndex()";
        if(!replacement.empty()){
            MString msg(m_arena);
            msg.append("'[semantic(\"").append(param.shaderSemantic).append("\")]' is retired on '").append(stageName)
                .append("' stage inputs; remove the parameter and use ").append(replacement);
            reportError(errors, errorSpan, MStringView(msg.data(), msg.size()));
            ok = false;
        }
    }
    if(param.isShaderRecord){
        if(!GpuPartitionAnalyzer::IsRayTracingStageName(stageName)){
            reportError(errors, errorSpan, "'[shader_record]' is only permitted on ray-tracing stage methods in '[gpu_pipeline]'");
            ok = false;
        }
        else if(param.mode != ParamPassingMode::Const){
            reportError(errors, errorSpan, "'[shader_record]' parameter must use 'const' passing mode");
            ok = false;
        }
        else if(param.type){
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(param.type);
            const TypeRef& effType = unwrapped ? *unwrapped : *param.type;
            const MStringView baseName = m_symbols.resolveBaseTypeName(effType.name);
            const Span<const TemplateParamDecl> pipeTmplParams(pipeline.templateParams.data(), pipeline.templateParams.size());
            if(!__hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(effType, pipeTmplParams)){
                if(BuiltinTypeSemantics::IsGpuHandleType(baseName) || GpuPartitionAnalyzer::ContainsGpuHandleField(effType, m_symbols, false)){
                    reportError(errors, errorSpan, "'[shader_record]' type cannot contain GPU resource handles");
                    ok = false;
                }
            }
        }
    }
    if((param.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u){
        if(stageName != "fragment"){
            reportError(errors, errorSpan, "'[perprimitive]' is only valid on 'fragment' stage input parameters");
            ok = false;
        }
        else if(param.mode != ParamPassingMode::Const){
            reportError(errors, errorSpan, "'[perprimitive]' parameter must use 'const' passing mode");
            ok = false;
        }
        else if(param.type){
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(param.type);
            const MStringView baseName = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : param.type->name);
            if(BuiltinTypeSemantics::IsGpuHandleType(baseName)){
                reportError(errors, errorSpan, "'[perprimitive]' parameter cannot be a GPU handle type");
                ok = false;
            }
        }
    }
    if(param.type){
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(param.type);
        const MStringView baseName = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : param.type->name);
        if((baseName == "OutputVertices" || baseName == "OutputIndices" || baseName == "OutputPrimitives") && stageName != "mesh"){
            reportError(errors, errorSpan, "'OutputVertices', 'OutputIndices', and 'OutputPrimitives' parameters are only valid in 'mesh' shader stages");
            ok = false;
        }
    }
    if(!__hidden_adhd_type_checker_decl::ValidateTessGeomStageIoParam(param, stageName, isPatchConstFn, &pipeline, &stageMethod, m_symbols, errorSpan, m_arena, errors))
        ok = false;
    return ok;
}

b8 TypeChecker::resolveGpuPipelineBorrowedStages(ClassDecl& pipeline, MVector<ParseError>& errors, MVector<const ClassDecl*>& visiting)const{
    if(!pipeline.isGpuPipeline || pipeline.borrowedStages.empty())
        return true;
    for(const ClassDecl* v : visiting){
        if(v == &pipeline){
            reportError(errors, pipeline.borrowedStages[0].span, "cyclic '[use_stage(...)]' dependency between '[gpu_pipeline]' classes");
            return false;
        }
    }
    visiting.push_back(&pipeline);
    b8 ok = true;

    for(usize bi = 0u; bi < pipeline.borrowedStages.size(); ++bi){
        ClassDecl::GpuPipelineStageBorrow& borrow = pipeline.borrowedStages[bi];
        borrow.resolvedTarget = nullptr;
        borrow.resolvedMethod = nullptr;
        borrow.resolvedStageName = {};

        MStringView rawTarget = borrow.targetPipelineName;
        MStringView qualNs;
        MStringView leafName = rawTarget;
        if(const usize sep = rawTarget.rfind(ContractSemantics::s_CppScopeSeparator); sep != MStringView::npos){
            qualNs = (sep == 0u) ? ContractSemantics::s_CppScopeSeparator : rawTarget.substr(0u, sep);
            leafName = rawTarget.substr(sep + ContractSemantics::s_CppScopeSeparator.size());
        }

        b8 targetAmbiguous = false;
        ClassDecl* target = !leafName.empty() ? m_symbols.findClassQualified(qualNs, leafName, &targetAmbiguous) : nullptr;
        if(targetAmbiguous){
            reportError(errors, borrow.span, "ambiguous '[use_stage(...)]' target pipeline across namespaces; qualify with 'Namespace::'");
            ok = false;
            continue;
        }
        if(!target || !target->isGpuPipeline || target->isExtern){
            reportError(errors, borrow.span, "'[use_stage(...)]' target must be an existing '[gpu_pipeline]' class");
            ok = false;
            continue;
        }
        if(!target->templateParams.empty()){
            reportError(errors, borrow.span, "'[use_stage(...)]' target pipeline cannot be an uninstantiated template");
            ok = false;
            continue;
        }
        b8 inCycle = (target == &pipeline);
        for(const ClassDecl* v : visiting){
            if(v == target){ inCycle = true; break; }
        }
        if(inCycle){
            reportError(errors, borrow.span, "self-referential or cyclic '[use_stage(...)]' between '[gpu_pipeline]' classes");
            ok = false;
            continue;
        }
        if(!target->borrowedStages.empty()){
            if(!resolveGpuPipelineBorrowedStages(*target, errors, visiting))
                ok = false;
        }

        MStringView stageName = borrow.explicitStageName;
        MVector<MStringView> targetStages(m_arena);
        for(const MethodDecl* tm : target->methods){
            if(!tm || tm->access != AccessSpecifier::Public || tm->isConstructor || tm->isDestructor || tm->isOperator || !tm->hasBody)
                continue;
            const MStringView stage = GpuPartitionAnalyzer::EffectivePipelineStageName(*tm);
            if(SymbolTable::IsValidShaderStageName(stage) && !ContainsStringView(targetStages, stage))
                targetStages.push_back(stage);
        }
        for(const ClassDecl::GpuPipelineStageBorrow& tb : target->borrowedStages){
            if(!tb.resolvedStageName.empty() && !ContainsStringView(targetStages, tb.resolvedStageName))
                targetStages.push_back(tb.resolvedStageName);
        }
        if(!stageName.empty() && targetStages.size() == 1u && stageName == targetStages[0]){
            reportError(errors, borrow.span, "redundant stage name in '[use_stage(...)]'; the target has only one stage");
            ok = false;
            continue;
        }
        if(stageName.empty()){
            if(targetStages.size() != 1u){
                reportError(errors, borrow.span, "'[use_stage(TargetPipeline)]' without explicit stage name requires target pipeline to have exactly one stage");
                ok = false;
                continue;
            }
            stageName = targetStages[0];
            if(stageName == "compute"){
                reportError(errors, borrow.span, "'[use_stage(...)]' cannot borrow a 'compute' stage");
                ok = false;
                continue;
            }
        }

        const ClassDecl* defTarget = nullptr;
        const MethodDecl* defMethod = nullptr;
        for(const MethodDecl* tm : target->methods){
            if(tm && tm->access == AccessSpecifier::Public && !tm->isConstructor && !tm->isDestructor && !tm->isOperator && tm->hasBody
                && GpuPartitionAnalyzer::EffectivePipelineStageName(*tm) == stageName){
                defTarget = target;
                defMethod = tm;
                break;
            }
        }
        if(!defMethod){
            for(const ClassDecl::GpuPipelineStageBorrow& tb : target->borrowedStages){
                if(tb.resolvedStageName == stageName && tb.resolvedTarget && tb.resolvedMethod){
                    defTarget = tb.resolvedTarget;
                    defMethod = tb.resolvedMethod;
                    break;
                }
            }
        }
        if(!defTarget || !defMethod){
            reportError(errors, borrow.span, "'[use_stage(...)]' stage does not exist on target '[gpu_pipeline]'");
            ok = false;
            continue;
        }

        b8 hasLocalSameStage = false;
        for(const MethodDecl* pm : pipeline.methods){
            if(pm && pm->access == AccessSpecifier::Public && !pm->isConstructor && !pm->isDestructor && !pm->isOperator && pm->hasBody
                && GpuPartitionAnalyzer::EffectivePipelineStageName(*pm) == stageName){
                hasLocalSameStage = true;
                break;
            }
        }
        if(hasLocalSameStage){
            reportError(errors, borrow.span, "'[use_stage(...)]' conflicts with a stage of the same name declared locally on this '[gpu_pipeline]'");
            ok = false;
            continue;
        }
        b8 dupBorrow = false;
        for(usize prev = 0u; prev < bi; ++prev){
            if(pipeline.borrowedStages[prev].resolvedStageName == stageName){
                dupBorrow = true;
                break;
            }
        }
        if(dupBorrow){
            reportError(errors, borrow.span, "duplicate borrowed stage in '[use_stage(...)]'");
            ok = false;
            continue;
        }

        borrow.resolvedTarget = defTarget;
        borrow.resolvedMethod = defMethod;
        borrow.resolvedStageName = stageName;
    }

    visiting.pop_back();
    return ok;
}

b8 TypeChecker::validateGpuPipelineGraphicsChain(ClassDecl& pipeline, MVector<ParseError>& errors)const{
    b8 ok = true;
    const MethodDecl* vsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "vertex");
    const MethodDecl* hsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "hull");
    const MethodDecl* dsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "domain");
    const MethodDecl* gsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "geometry");
    const MethodDecl* fsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "fragment");
    const MethodDecl* msMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "mesh");
    const MethodDecl* ampMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "amplification");
    const MethodDecl* csMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "compute");
    const MethodDecl* rgenMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "raygeneration");

    if((hsMethod != nullptr) != (dsMethod != nullptr)){
        reportError(errors, (hsMethod ? hsMethod : dsMethod)->span, "'hull' and 'domain' stages in '[gpu_pipeline]' must be declared together");
        ok = false;
    }
    if(hsMethod || dsMethod || gsMethod){
        if(!vsMethod){
            reportError(errors, (hsMethod ? hsMethod : (dsMethod ? dsMethod : gsMethod))->span, "'hull', 'domain', and 'geometry' stages in '[gpu_pipeline]' require a 'vertex' stage");
            ok = false;
        }
        if(msMethod || ampMethod || csMethod || rgenMethod){
            reportError(errors, (hsMethod ? hsMethod : (dsMethod ? dsMethod : gsMethod))->span, "'hull', 'domain', and 'geometry' stages cannot be combined with 'mesh', 'amplification', 'compute', or ray-tracing stages");
            ok = false;
        }
    }

    if(fsMethod && KeywordSemantics::EqualsAsciiIgnoreCase(fsMethod->returnSemantic, "SV_Target0") && fsMethod->returnType){
        const TypeRef* retUnw = m_symbols.unwrapTypeAlias(fsMethod->returnType);
        const MStringView retBase = retUnw ? m_symbols.resolveBaseTypeName(retUnw->name) : MStringView{};
        if(BuiltinTypeSemantics::IsSingleTargetFragmentReturnType(retBase)){
            reportError(errors, fsMethod->span, "'[return_semantic(\"SV_Target0\")]' is prohibited on a 'fragment' stage returning a single scalar/vector target type; 'SV_Target0' is decided automatically");
            ok = false;
        }
    }

    const Span<const TemplateParamDecl> pipeTmplParams(pipeline.templateParams.data(), pipeline.templateParams.size());
    auto markStageIoClassIfConcrete = [&](const TypeRef* const tr, const b8 rasterVarying = false) -> void{
        const TypeRef* unw = tr ? m_symbols.unwrapTypeAlias(tr) : nullptr;
        const TypeRef* eff = unw ? unw : tr;
        if(!eff || __hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*eff, pipeTmplParams))
            return;
        const MStringView baseName = m_symbols.resolveBaseTypeName(eff->name);
        if(ClassDecl* cls = !baseName.empty() ? m_symbols.findClass(baseName) : nullptr;
            cls && !cls->isExtern && !cls->isGpuPipeline && !BuiltinTypeSemantics::IsGpuHandleType(baseName))
        {
            cls->isGpuStageIo = true;
            if(rasterVarying && !__hidden_adhd_type_checker_decl::DeduceRasterInterpolation(m_symbols, *cls, m_arena, errors))
                ok = false;
        }
    };
    if(fsMethod){
        if(!fsMethod->params.empty() && fsMethod->params[0].type && fsMethod->params[0].mode == ParamPassingMode::Const
            && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *fsMethod, 0u, fsMethod->params[0], m_symbols)
            && fsMethod->params[0].shaderSemantic.empty()){
            markStageIoClassIfConcrete(fsMethod->params[0].type, true);
        }
        for(const ParamDecl& p : fsMethod->params){
            if((p.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u && p.type)
                markStageIoClassIfConcrete(p.type);
        }
        if(fsMethod->returnType)
            markStageIoClassIfConcrete(fsMethod->returnType);
    }

    if(!vsMethod)
        return ok;

    const TypeComparator comparator(m_symbols);
    auto ensureStageIoClass = [&](const TypeRef* const tr, const MStringView errMsg, const SourceSpan span) -> const TypeRef*{
        const TypeRef* unw = tr ? m_symbols.unwrapTypeAlias(tr) : nullptr;
        const TypeRef* eff = unw ? unw : tr;
        if(!eff)
            return nullptr;
        if(__hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*eff, pipeTmplParams))
            return eff;
        const MStringView baseName = m_symbols.resolveBaseTypeName(eff->name);
        ClassDecl* cls = !baseName.empty() ? m_symbols.findClass(baseName) : nullptr;
        if(!cls || cls->isExtern || cls->isGpuPipeline || BuiltinTypeSemantics::IsGpuHandleType(baseName)){
            reportError(errors, span, errMsg);
            ok = false;
            return nullptr;
        }
        cls->isGpuStageIo = true;
        return eff;
    };

    if(!vsMethod->params.empty() && vsMethod->params[0].type && vsMethod->params[0].mode == ParamPassingMode::Const
        && !__hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*vsMethod->params[0].type, pipeTmplParams)
        && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *vsMethod, 0u, vsMethod->params[0], m_symbols)
        && vsMethod->params[0].shaderSemantic.empty())
    {
        markStageIoClassIfConcrete(vsMethod->params[0].type);
    }

    const TypeRef* activeOutputType = ensureStageIoClass(vsMethod->returnType, "'vertex' stage in '[gpu_pipeline]' must return a stage output class", vsMethod->span);
    MStringView activeOutputStageName = "vertex";

    if(hsMethod && dsMethod){
        u32 pcMatchCount = 0u;
        const MethodDecl* patchConstMethod = __hidden_adhd_type_checker_decl::FindAutoPipelinePatchConstantMethod(dsMethod, m_symbols, pipeline, pcMatchCount);
        if(pcMatchCount == 0u){
            reportError(errors, hsMethod->span, "tessellated '[gpu_pipeline]' requires a 'private' patch-constant method returning a class with '[semantic(\"SV_TessFactor\")]'");
            ok = false;
            patchConstMethod = nullptr;
        }
        else if(pcMatchCount > 1u){
            reportError(errors, hsMethod->span, "tessellated '[gpu_pipeline]' has multiple 'private' methods returning a 'SV_TessFactor' class; only one patch-constant method is allowed");
            ok = false;
        }
        else if(patchConstMethod && patchConstMethod->returnType && pipeline.templateParams.empty()){
            MStringView deducedDomain;
            MStringView domainErr;
            const auto domStatus = __hidden_adhd_type_checker_decl::TryDeduceTessDomainFromType(*patchConstMethod->returnType, m_symbols, 0u, deducedDomain, domainErr);
            if(domStatus == __hidden_adhd_type_checker_decl::TessDomainDeduceStatus::FoundInvalid){
                reportError(errors, patchConstMethod->span, domainErr);
                ok = false;
            }
        }

        const TypeRef* hsPatchType = nullptr;
        u32 inPatchParamCount = 0u;
        for(const ParamDecl& p : hsMethod->params){
            const TypeRef* pu = p.type ? m_symbols.unwrapTypeAlias(p.type) : nullptr;
            const TypeRef* pe = pu ? pu : p.type;
            if(pe && m_symbols.resolveBaseTypeName(pe->name) == "InputPatch"){
                ++inPatchParamCount;
                if(!hsPatchType)
                    hsPatchType = pe;
            }
        }
        u64 inputPatchCpCount = 0u;
        b8 hasKnownInputPatchCpCount = false;
        if(inPatchParamCount != 1u || !hsPatchType || hsPatchType->templateArgs.size() < 2u || !hsPatchType->templateArgs[0].type){
            reportError(errors, hsMethod->span, "'hull' stage in '[gpu_pipeline]' requires exactly one 'const InputPatch<VertexOut, N>' parameter");
            ok = false;
        }
        else{
            if(activeOutputType && !comparator.areEquivalent(activeOutputType, hsPatchType->templateArgs[0].type)){
                reportError(errors, hsMethod->span, "'hull' stage 'InputPatch' element type must match 'vertex' stage output class");
                ok = false;
            }
            hasKnownInputPatchCpCount = __hidden_adhd_type_checker_decl::TryEvaluatePatchOrArrayCount(*hsPatchType, m_symbols, inputPatchCpCount);
        }

        const TypeRef* hullOutputType = ensureStageIoClass(hsMethod->returnType, "'hull' stage in '[gpu_pipeline]' must return a stage output class", hsMethod->span);
        const TypeRef* patchConstType = nullptr;
        if(patchConstMethod){
            patchConstType = ensureStageIoClass(patchConstMethod->returnType, "'patchconstantfunc' method in '[gpu_pipeline]' must return a patch constant class", patchConstMethod->span);
            if(hsPatchType && hsPatchType->templateArgs.size() >= 2u){
                for(const ParamDecl& pcp : patchConstMethod->params){
                    const TypeRef* pcu = pcp.type ? m_symbols.unwrapTypeAlias(pcp.type) : nullptr;
                    const TypeRef* pce = pcu ? pcu : pcp.type;
                    if(!pce || m_symbols.resolveBaseTypeName(pce->name) != "InputPatch")
                        continue;
                    if(pce->templateArgs.size() < 2u || !pce->templateArgs[0].type || !comparator.areEquivalent(hsPatchType->templateArgs[0].type, pce->templateArgs[0].type)){
                        reportError(errors, pcp.span, "'patchconstantfunc' 'InputPatch' element type must match 'hull' stage 'InputPatch'");
                        ok = false;
                    }
                    else if(hasKnownInputPatchCpCount){
                        u64 pcPatchCp = 0u;
                        if(__hidden_adhd_type_checker_decl::TryEvaluatePatchOrArrayCount(*pce, m_symbols, pcPatchCp) && pcPatchCp != inputPatchCpCount){
                            reportError(errors, pcp.span, "'patchconstantfunc' 'InputPatch' count must match 'hull' stage 'InputPatch'");
                            ok = false;
                        }
                    }
                }
            }
        }

        const TypeRef* dsPatchType = nullptr;
        u32 outPatchParamCount = 0u;
        u32 patchConstParamCount = 0u;
        const ParamDecl* domainLocParam = nullptr;
        for(const ParamDecl& p : dsMethod->params){
            if(p.isPatchConstantInput)
                ++patchConstParamCount;
            const TypeRef* pu = p.type ? m_symbols.unwrapTypeAlias(p.type) : nullptr;
            const TypeRef* pe = pu ? pu : p.type;
            if(pe && m_symbols.resolveBaseTypeName(pe->name) == "OutputPatch"){
                ++outPatchParamCount;
                if(!dsPatchType)
                    dsPatchType = pe;
            }
            if(p.shaderSemantic == "SV_DomainLocation")
                domainLocParam = &p;
        }
        if(outPatchParamCount != 1u || !dsPatchType || dsPatchType->templateArgs.size() < 2u || !dsPatchType->templateArgs[0].type){
            reportError(errors, dsMethod->span, "'domain' stage in '[gpu_pipeline]' requires exactly one 'const OutputPatch<HullOut, N>' parameter");
            ok = false;
        }
        else{
            if(hullOutputType && !comparator.areEquivalent(hullOutputType, dsPatchType->templateArgs[0].type)){
                reportError(errors, dsMethod->span, "'domain' stage 'OutputPatch' element type must match 'hull' stage output class");
                ok = false;
            }
            u64 outPatchCp = 0u;
            i64 hullOutCpVal = 0;
            b8 hasHullOutCp = false;
            if(hsMethod->outputControlPointsExpr){
                if(!HasDependentConstTemplateParam(hsMethod->outputControlPointsExpr, !pipeline.templateParams.empty() ? &pipeline : nullptr, hsMethod)){
                    hasHullOutCp = TryEvaluateExprConstant(hsMethod->outputControlPointsExpr, m_symbols, 0u, nullptr, hullOutCpVal) && hullOutCpVal > 0;
                }
            }
            else if(!hsMethod->outputControlPointsText.empty() && IsAsciiDigit(hsMethod->outputControlPointsText[0])){
                u64 parsedCp = 0u;
                if(LiteralDecoder::TryParseUnsignedIntegerLiteral(hsMethod->outputControlPointsText, parsedCp) && parsedCp > 0u){
                    hullOutCpVal = static_cast<i64>(parsedCp);
                    hasHullOutCp = true;
                }
            }
            if(hasHullOutCp
                && __hidden_adhd_type_checker_decl::TryEvaluatePatchOrArrayCount(*dsPatchType, m_symbols, outPatchCp)
                && outPatchCp != static_cast<u64>(hullOutCpVal))
            {
                reportError(errors, dsMethod->span, "'domain' stage 'OutputPatch' control-point count must match 'hull' '[outputcontrolpoints(N)]'");
                ok = false;
            }
        }
        if(patchConstType && patchConstParamCount != 1u){
            reportError(errors, dsMethod->span, "'domain' stage in '[gpu_pipeline]' must accept a 'const' parameter matching the return class of 'patchconstantfunc'");
            ok = false;
        }
        if(domainLocParam && domainLocParam->type && !dsMethod->tessDomain.empty()){
            const TypeRef* locUnw = m_symbols.unwrapTypeAlias(domainLocParam->type);
            const MStringView locBase = locUnw ? m_symbols.resolveBaseTypeName(locUnw->name) : MStringView{};
            const MStringView expectedLocType = (dsMethod->tessDomain == "tri") ? MStringView("f32x3u") : MStringView("f32x2u");
            if(locBase != expectedLocType){
                reportError(errors, domainLocParam->span, (dsMethod->tessDomain == "tri")
                    ? "'SV_DomainLocation' in tri domain must be 'f32x3u'"
                    : "'SV_DomainLocation' in quad or isoline domain must be 'f32x2u'");
                ok = false;
            }
        }

        if(pipeline.pipelineState.hasTopology){
            reportError(errors, pipeline.span, "'[topology(...)]' attribute is prohibited on a tessellated '[gpu_pipeline]'; 'PatchList' and patch control-point count are decided automatically from 'hull' stage 'InputPatch<T, N>'");
            ok = false;
        }
        if(hasKnownInputPatchCpCount && inputPatchCpCount > 0u && inputPatchCpCount <= 32u){
            pipeline.pipelineState.primitiveType = "PatchList";
            pipeline.pipelineState.patchControlPoints = static_cast<u32>(inputPatchCpCount);
        }

        activeOutputType = ensureStageIoClass(dsMethod->returnType, "'domain' stage in '[gpu_pipeline]' must return a stage output class", dsMethod->span);
        activeOutputStageName = "domain";
    }

    if(gsMethod){
        MethodDecl* mutGsMethod = nullptr;
        for(MethodDecl* pm : pipeline.methods){
            if(pm == gsMethod){
                mutGsMethod = pm;
                break;
            }
        }
        b8 geomArrayValid = true;
        if(mutGsMethod && !__hidden_adhd_type_checker_decl::DeduceGeometryStageInputPrimitive(&pipeline, m_symbols, *mutGsMethod, m_arena, &errors)){
            geomArrayValid = false;
            ok = false;
        }
        const ParamDecl* geomInParam = nullptr;
        u32 geomInCount = 0u;
        const TypeRef* geomOutStreamType = nullptr;
        u32 geomStreamCount = 0u;
        for(const ParamDecl& p : gsMethod->params){
            if(p.geometryInputPrimitive != GeometryInputPrimitiveKind::None){
                ++geomInCount;
                if(!geomInParam)
                    geomInParam = &p;
            }
            const TypeRef* pu = p.type ? m_symbols.unwrapTypeAlias(p.type) : nullptr;
            const TypeRef* pe = pu ? pu : p.type;
            if(pe){
                const MStringView pb = m_symbols.resolveBaseTypeName(pe->name);
                if(pb == "PointStream" || pb == "LineStream" || pb == "TriangleStream"){
                    ++geomStreamCount;
                    if(!geomOutStreamType)
                        geomOutStreamType = pe;
                }
            }
        }
        if(geomInCount != 1u || !geomInParam || !geomInParam->type){
            if(geomArrayValid){
                reportError(errors, gsMethod->span, "'geometry' stage in '[gpu_pipeline]' requires one geometry input array parameter ('const Array<T, N>' with N in {1, 2, 3, 4, 6})");
                ok = false;
            }
        }
        else{
            const TypeRef* giUnw = m_symbols.unwrapTypeAlias(geomInParam->type);
            const TypeRef* giEff = giUnw ? giUnw : geomInParam->type;
            if(giEff && m_symbols.resolveBaseTypeName(giEff->name) == "Array" && !giEff->templateArgs.empty() && giEff->templateArgs[0].type){
                if(activeOutputType && !comparator.areEquivalent(activeOutputType, giEff->templateArgs[0].type)){
                    MString msg(m_arena);
                    msg.append("'geometry' stage input array element type must match '").append(activeOutputStageName).append("' stage output class");
                    reportError(errors, geomInParam->span, MStringView(msg.data(), msg.size()));
                    ok = false;
                }
            }
        }
        if(geomStreamCount != 1u || !geomOutStreamType || geomOutStreamType->templateArgs.empty() || !geomOutStreamType->templateArgs[0].type){
            reportError(errors, gsMethod->span, "'geometry' stage in '[gpu_pipeline]' requires exactly one 'mut PointStream/LineStream/TriangleStream<OutT>' parameter");
            ok = false;
        }
        else{
            activeOutputType = ensureStageIoClass(geomOutStreamType->templateArgs[0].type, "'geometry' stream element type in '[gpu_pipeline]' must be a stage output class", gsMethod->span);
            activeOutputStageName = "geometry";
        }
    }

    if(activeOutputType)
        markStageIoClassIfConcrete(activeOutputType, true);
    if(fsMethod && activeOutputType){
        const TypeRef* fsInUnw = (!fsMethod->params.empty() && fsMethod->params[0].type) ? m_symbols.unwrapTypeAlias(fsMethod->params[0].type) : nullptr;
        const TypeRef* fsInEff = fsInUnw ? fsInUnw : (!fsMethod->params.empty() ? fsMethod->params[0].type : nullptr);
        if(fsMethod->params.empty() || fsMethod->params[0].mode != ParamPassingMode::Const || !fsInEff
            || !comparator.areEquivalent(activeOutputType, fsInEff))
        {
            MString msg(m_arena);
            msg.append("'fragment' stage first parameter must match the 'const' output class from '").append(activeOutputStageName).push_back('\'');
            reportError(errors, fsMethod->span, MStringView(msg.data(), msg.size()));
            ok = false;
        }
    }

    return ok;
}

b8 TypeChecker::validateGpuPipelineMeshAndFragment(ClassDecl& pipeline, MVector<ParseError>& errors)const{
    b8 ok = true;
    const MethodDecl* ampMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "amplification");
    const MethodDecl* vsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "vertex");
    const MethodDecl* msMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "mesh");
    const MethodDecl* fsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "fragment");
    const Span<const TemplateParamDecl> pipeTmplParams(pipeline.templateParams.data(), pipeline.templateParams.size());

    if(ampMethod && !msMethod){
        reportError(errors, ampMethod->span, "'amplification' stage in '[gpu_pipeline]' requires a companion 'mesh' stage");
        ok = false;
    }

    MVector<const ParamDecl*> fsPerPrimParams(m_arena);
    if(fsMethod){
        for(const ParamDecl& p : fsMethod->params){
            if((p.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u)
                fsPerPrimParams.push_back(&p);
        }
    }

    if(vsMethod){
        if(!fsPerPrimParams.empty()){
            reportError(errors, fsPerPrimParams[0]->span, "'[perprimitive]' fragment input requires a 'mesh' stage with 'OutputPrimitives'");
            ok = false;
        }
        return ok;
    }

    if(msMethod){
        u32 vertOutCount = 0u;
        u32 idxOutCount = 0u;
        u32 primOutCount = 0u;
        for(const ParamDecl& p : msMethod->params){
            if(!p.type)
                continue;
            const TypeRef* pu = m_symbols.unwrapTypeAlias(p.type);
            const MStringView pb = pu ? m_symbols.resolveBaseTypeName(pu->name) : MStringView{};
            if(pb == "OutputVertices") ++vertOutCount;
            else if(pb == "OutputIndices") ++idxOutCount;
            else if(pb == "OutputPrimitives") ++primOutCount;
        }
        if(vertOutCount > 1u || idxOutCount > 1u || primOutCount > 1u){
            reportError(errors, msMethod->span, "duplicate 'OutputVertices', 'OutputIndices', or 'OutputPrimitives' parameter in 'mesh' stage");
            ok = false;
        }

        const TypeRef* meshVertType = GpuPartitionAnalyzer::FindGpuPipelineMeshOutputElementType(pipeline, "OutputVertices", m_symbols);
        const TypeRef* meshPrimType = GpuPartitionAnalyzer::FindGpuPipelineMeshOutputElementType(pipeline, "OutputPrimitives", m_symbols);

        const b8 meshVertDependent = meshVertType && __hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*meshVertType, pipeTmplParams);
        if(meshVertType && !meshVertDependent){
            HashSet<const ClassDecl*, MetaArena> visitedVerts(m_arena);
            if(!__hidden_adhd_type_checker_decl::ValidateNoPerPrimitiveSemanticsInVertexStruct(*meshVertType, m_symbols, msMethod->span, 0u, m_arena, visitedVerts, errors))
                ok = false;
        }
        if(meshVertDependent){
            if(fsMethod){
                if(fsMethod->params.empty() || fsMethod->params[0].mode != ParamPassingMode::Const || !fsMethod->params[0].type
                    || !TypeComparator(m_symbols).areEquivalent(meshVertType, fsMethod->params[0].type)){
                    reportError(errors, fsMethod->span, "'fragment' stage first parameter must match 'OutputVertices' vertex class of 'mesh'");
                    ok = false;
                }
            }
        }
        else{
            ClassDecl* meshVertCls = meshVertType ? m_symbols.findClass(m_symbols.resolveBaseTypeName(meshVertType->name)) : nullptr;
            if(meshVertCls && !meshVertCls->isExtern && !meshVertCls->isGpuPipeline){
                meshVertCls->isGpuStageIo = true;
                if(!__hidden_adhd_type_checker_decl::DeduceRasterInterpolation(m_symbols, *meshVertCls, m_arena, errors))
                    ok = false;
                if(fsMethod){
                    const TypeRef* fsInUnwrapped = (!fsMethod->params.empty() && fsMethod->params[0].type) ? m_symbols.unwrapTypeAlias(fsMethod->params[0].type) : nullptr;
                    const MStringView fsInBase = fsInUnwrapped ? m_symbols.resolveBaseTypeName(fsInUnwrapped->name) : MStringView{};
                    if(fsMethod->params.empty() || fsMethod->params[0].mode != ParamPassingMode::Const || m_symbols.findClass(fsInBase) != meshVertCls){
                        reportError(errors, fsMethod->span, "'fragment' stage first parameter must match 'OutputVertices' vertex class of 'mesh'");
                        ok = false;
                    }
                }
            }
        }

        const b8 meshPrimDependent = meshPrimType && __hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*meshPrimType, pipeTmplParams);
        if(meshPrimType && !meshPrimDependent){
            ClassDecl* meshPrimCls = m_symbols.findClass(m_symbols.resolveBaseTypeName(meshPrimType->name));
            if(meshPrimCls && !meshPrimCls->isExtern && !meshPrimCls->isGpuPipeline)
                meshPrimCls->isGpuStageIo = true;
        }

        if(fsMethod){
            if(fsPerPrimParams.size() > 1u){
                reportError(errors, fsPerPrimParams[1]->span, "'fragment' stage in '[gpu_pipeline]' may declare at most one '[perprimitive]' input parameter matching 'OutputPrimitives'");
                ok = false;
            }
            else if(fsPerPrimParams.size() == 1u){
                const ParamDecl& pp = *fsPerPrimParams[0];
                if(!meshPrimType){
                    reportError(errors, pp.span, "'[perprimitive]' fragment input requires 'mesh' stage to declare an 'OutputPrimitives<T, N>' parameter");
                    ok = false;
                }
                else if(!pp.type || !TypeComparator(m_symbols).areEquivalent(meshPrimType, pp.type)){
                    reportError(errors, pp.span, "'[perprimitive]' fragment parameter must match 'OutputPrimitives' primitive class of 'mesh'");
                    ok = false;
                }
            }
        }
        return ok;
    }

    return ok;
}

b8 TypeChecker::finalizeGpuPipelineAmplificationPayloads(TranslationUnit& unit, MVector<ParseError>& errors)const{
    b8 ok = true;
    const auto verifyPipeline = [&](ClassDecl& pipeline, const ClassDecl* const templatePipeline, const Span<const TypeArg> templateArgs) -> void{
        if(!pipeline.isGpuPipeline || !pipeline.templateParams.empty())
            return;
        MethodDecl* ampMethod = nullptr;
        MethodDecl* msMethod = nullptr;
        for(MethodDecl* pm : pipeline.methods){
            if(!pm || pm->access != AccessSpecifier::Public || pm->isConstructor || pm->isDestructor || pm->isOperator || !pm->hasBody)
                continue;
            if(pm->name == "amplification")
                ampMethod = pm;
            else if(pm->name == "mesh")
                msMethod = pm;
        }
        if(!ampMethod || !msMethod)
            return;

        MVector<__hidden_adhd_type_checker_decl::DispatchMeshCallSite> calls(m_arena);
        __hidden_adhd_type_checker_decl::CollectDispatchMeshCallsInMethod(templatePipeline ? templatePipeline : &pipeline, *ampMethod, m_arena, calls);
        if(calls.empty()){
            reportError(errors, ampMethod->span, "'amplification' stage in '[gpu_pipeline]' must call 'DispatchMesh'");
            ok = false;
            return;
        }

        const TypeRef* expectedPayloadType = nullptr;
        for(const __hidden_adhd_type_checker_decl::DispatchMeshCallSite& cs : calls){
            if(!cs.payloadType)
                continue;
            const TypeRef* resolved = cs.payloadType;
            if(templatePipeline && !templatePipeline->templateParams.empty())
                resolved = m_symbols.substituteTypeParams(*resolved, templatePipeline->templateParams, templateArgs);
            const TypeRef* unw = resolved ? m_symbols.unwrapTypeAlias(resolved) : nullptr;
            const TypeRef* eff = unw ? unw : resolved;
            if(!expectedPayloadType)
                expectedPayloadType = eff;
            else if(!TypeComparator(m_symbols).areEquivalent(expectedPayloadType, eff)){
                reportError(errors, cs.span, "'amplification' stage calls 'DispatchMesh' with inconsistent payload types");
                ok = false;
                return;
            }
        }
        if(!expectedPayloadType)
            return;

        for(ParamDecl& p : msMethod->params)
            p.isShaderPayload = false;

        const Span<const TemplateParamDecl> emptyTmplParams{};
        ParamDecl* unsharedMatch = nullptr;
        ParamDecl* firstMatch = nullptr;
        b8 hasOtherUnsharedClassInParam = false;
        for(ParamDecl& p : msMethod->params){
            if(!__hidden_adhd_type_checker_decl::IsCandidateMeshPayloadParam(p, m_symbols, emptyTmplParams))
                continue;
            if(TypeComparator(m_symbols).areEquivalent(expectedPayloadType, p.type)){
                if(!firstMatch)
                    firstMatch = &p;
                if(!__hidden_adhd_type_checker_decl::HasSharedNonIoParamWithOtherStages(pipeline, *msMethod, p.name, m_symbols)){
                    unsharedMatch = &p;
                    break;
                }
            }
            else if(!__hidden_adhd_type_checker_decl::HasSharedNonIoParamWithOtherStages(pipeline, *msMethod, p.name, m_symbols)){
                hasOtherUnsharedClassInParam = true;
            }
        }

        if(ParamDecl* matched = unsharedMatch ? unsharedMatch : firstMatch){
            matched->isShaderPayload = true;
        }
        else if(hasOtherUnsharedClassInParam){
            reportError(errors, msMethod->span, "'mesh' stage payload parameter type does not match the payload type passed to 'DispatchMesh' in 'amplification'");
            ok = false;
        }
        else{
            reportError(errors, msMethod->span, "'mesh' stage in '[gpu_pipeline]' with 'amplification' must accept a 'const' payload parameter matching the payload type passed to 'DispatchMesh'");
            ok = false;
        }
    };

    for(ClassDecl* cls : unit.classes){
        if(cls && !cls->isImported && !cls->isExtern)
            verifyPipeline(*cls, nullptr, {});
    }
    for(GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(inst && !inst->isImported && inst->concretePipeline && inst->templatePipeline)
            verifyPipeline(*inst->concretePipeline, inst->templatePipeline, Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()));
    }
    return ok;
}

b8 TypeChecker::validateGpuPipelineState(ClassDecl& pipeline, MVector<ParseError>& errors)const{
    b8 ok = true;
    const b8 isTemplatedPipeline = !pipeline.templateParams.empty();
    if(!evaluatePipelineStateExprs(&pipeline, {}, {}, pipeline.span, isTemplatedPipeline, pipeline.pipelineState, errors))
        ok = false;
    const GpuPipelineStateDesc& ps = pipeline.pipelineState;

    const b8 hasVertex = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "vertex") != nullptr;
    const b8 hasFragment = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "fragment") != nullptr;
    const b8 hasMesh = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "mesh") != nullptr;
    const b8 hasRayGen = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "raygeneration") != nullptr;

    const b8 hasGraphicsState = ps.hasTopology || ps.hasRaster || ps.hasDepthStencil || ps.hasBlend || ps.hasDeclaredFramebufferInfo;
    if(hasGraphicsState){
        if(hasRayGen || !(hasVertex || hasMesh || hasFragment)){
            reportError(errors, pipeline.span, "graphics/meshlet pipeline state attributes require a graphics, fragment, or meshlet '[gpu_pipeline]' (cannot be used on compute-only or ray-tracing pipelines)");
            ok = false;
        }
        if(hasMesh && !hasVertex){
            if(ps.primitiveType == "PatchList" || ps.primitiveType == "TriangleListWithAdjacency" || ps.primitiveType == "TriangleStripWithAdjacency"){
                reportError(errors, pipeline.span, "meshlet '[gpu_pipeline]' does not support 'PatchList' or adjacency primitive topologies");
                ok = false;
            }
            if(ps.patchControlPoints > 0u || ps.patchControlPointsExpr){
                reportError(errors, pipeline.span, "'patch_control_points' is not allowed on a meshlet '[gpu_pipeline]'");
                ok = false;
            }
        }
        if(ps.primitiveType == "PatchList"){
            if(!ps.patchControlPointsExpr && (ps.patchControlPoints == 0u || ps.patchControlPoints > 32u)){
                reportError(errors, pipeline.span, "'[topology(\"PatchList\", patch_control_points = N)]' requires 1 <= N <= 32");
                ok = false;
            }
        }
        else if(ps.patchControlPoints > 0u || ps.patchControlPointsExpr){
            reportError(errors, pipeline.span, "'patch_control_points' requires '[topology(\"PatchList\", ...)]'");
            ok = false;
        }
    }

    const b8 hasRtState = ps.hasRayTracing || !ps.rayHitGroups.empty();
    if(hasRtState){
        if(!hasRayGen){
            reportError(errors, pipeline.span, "'[ray_tracing]' and '[ray_hit_group]' attributes require a 'raygeneration' stage in '[gpu_pipeline]'");
            ok = false;
        }
        if(!ps.maxRecursionDepthExpr && ps.maxRecursionDepth == 0u){
            reportError(errors, pipeline.span, "'ray_tracing(max_recursion_depth = ...)' must be >= 1");
            ok = false;
        }
        for(usize hi = 0u; hi < ps.rayHitGroups.size(); ++hi){
            GpuPipelineRayHitGroupState& hg = pipeline.pipelineState.rayHitGroups[hi];
            for(usize hj = 0u; hj < hi; ++hj){
                if(ps.rayHitGroups[hj].exportName == hg.exportName){
                    reportError(errors, hg.span, "duplicate '[ray_hit_group(name = ...)]' export name");
                    ok = false;
                    break;
                }
            }
            const b8 hasDependentStageToggle = hg.closestHitExpr || hg.anyHitExpr || hg.intersectionExpr;
            if(!hasDependentStageToggle && !hg.hasClosestHit && !hg.hasAnyHit && !hg.hasIntersection){
                reportError(errors, hg.span, "'[ray_hit_group]' must enable at least one of 'closest_hit', 'any_hit', or 'intersection'");
                ok = false;
            }
            if(!hg.closestHitExpr && hg.hasClosestHit){
                if(!hg.closestHitMethod.empty()){
                    const MethodDecl* cm = GpuPartitionAnalyzer::FindGpuPipelineMethodByName(pipeline, hg.closestHitMethod);
                    if(!cm || GpuPartitionAnalyzer::EffectivePipelineStageName(*cm) != "closesthit"){
                        reportError(errors, hg.span, "'[ray_hit_group]' 'closest_hit' method name must refer to a 'public' closesthit stage method on this pipeline");
                        ok = false;
                    }
                }
                else{
                    const MethodDecl* defChit = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "closesthit");
                    if(!defChit){
                        reportError(errors, hg.span, "'[ray_hit_group]' enables 'closest_hit' but pipeline has no 'closesthit' stage");
                        ok = false;
                    }
                    else{
                        hg.closestHitMethod = defChit->name;
                    }
                }
            }
            if(!hg.anyHitExpr && hg.hasAnyHit){
                if(!hg.anyHitMethod.empty()){
                    const MethodDecl* am = GpuPartitionAnalyzer::FindGpuPipelineMethodByName(pipeline, hg.anyHitMethod);
                    if(!am || GpuPartitionAnalyzer::EffectivePipelineStageName(*am) != "anyhit"){
                        reportError(errors, hg.span, "'[ray_hit_group]' 'any_hit' method name must refer to a 'public' anyhit stage method on this pipeline");
                        ok = false;
                    }
                }
                else{
                    const MethodDecl* defAhit = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "anyhit");
                    if(!defAhit){
                        reportError(errors, hg.span, "'[ray_hit_group]' enables 'any_hit' but pipeline has no 'anyhit' stage");
                        ok = false;
                    }
                    else{
                        hg.anyHitMethod = defAhit->name;
                    }
                }
            }
            if(!hg.intersectionExpr && hg.hasIntersection){
                if(!hg.intersectionMethod.empty()){
                    const MethodDecl* im = GpuPartitionAnalyzer::FindGpuPipelineMethodByName(pipeline, hg.intersectionMethod);
                    if(!im || GpuPartitionAnalyzer::EffectivePipelineStageName(*im) != "intersection"){
                        reportError(errors, hg.span, "'[ray_hit_group]' 'intersection' method name must refer to a 'public' intersection stage method on this pipeline");
                        ok = false;
                    }
                }
                else{
                    const MethodDecl* defIsect = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "intersection");
                    if(!defIsect){
                        reportError(errors, hg.span, "'[ray_hit_group]' enables 'intersection' but pipeline has no 'intersection' stage");
                        ok = false;
                    }
                    else{
                        hg.intersectionMethod = defIsect->name;
                    }
                }
            }
            hg.isProcedural = hg.hasIntersection || !hg.intersectionMethod.empty();
        }
    }

    return ok;
}

b8 TypeChecker::finalizeGpuPipelineRayTracingSizes(TranslationUnit& unit, MVector<ParseError>& errors)const{
    (void)errors;
    const auto updatePipelineRtSizes = [&](ClassDecl& pipeline) -> void{
        if(!pipeline.isGpuPipeline || !pipeline.templateParams.empty())
            return;
        if(GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "raygeneration") == nullptr)
            return;

        const auto measureGpuTypeSize = [&](const TypeRef* const rawType) -> usize{
            if(!rawType)
                return 0u;
            const TypeRef* unw = m_symbols.unwrapTypeAlias(rawType);
            const TypeRef& eff = unw ? *unw : *rawType;
            usize pSize = 0u;
            usize pAlign = 1u;
            if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(pSize, pAlign, eff, m_symbols, GpuDataLayoutKind::Scalar))
                m_layoutOptimizer.resolveTypeSizeAndAlign(eff, 0u, pSize, pAlign);
            return pSize;
        };

        usize maxPayloadSize = 0u;
        usize maxAttributeSize = 8u;
        const auto recordPayloadType = [&](const TypeRef* const rawType){
            const usize sz = measureGpuTypeSize(rawType);
            if(sz > maxPayloadSize)
                maxPayloadSize = sz;
        };
        const auto recordAttrType = [&](const TypeRef* const rawType){
            const usize sz = measureGpuTypeSize(rawType);
            if(sz > maxAttributeSize)
                maxAttributeSize = sz;
        };

        GpuPartitionAnalyzer::ForEachGpuPipelineStage(pipeline, [&](const ClassDecl&, const MethodDecl& stage, const MStringView stageName){
            if(!stage.hasBody || (stageName != "closesthit" && stageName != "anyhit" && stageName != "miss" && stageName != "callable"))
                return;
            const TypeRef* payloadType = nullptr;
            for(usize pi = 0u; pi < stage.params.size(); ++pi){
                const ParamDecl& p = stage.params[pi];
                if(!p.type || p.isShaderRecord)
                    continue;
                const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(p.type);
                const TypeRef& eff = unwrapped ? *unwrapped : *p.type;
                const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
                if((stageName == "closesthit" || stageName == "anyhit")
                    && (baseName == "BuiltInTriangleIntersectionAttributes"
                        || (pi == 1u && p.mode == ParamPassingMode::Const && !BuiltinTypeSemantics::IsGpuHandleType(baseName) && m_symbols.findClass(baseName) != nullptr)))
                {
                    recordAttrType(&eff);
                }
                if(!p.isShaderPayload && p.mode != ParamPassingMode::Mut)
                    continue;
                if(BuiltinTypeSemantics::IsGpuHandleType(baseName))
                    continue;
                if(!p.isShaderPayload && GpuPartitionAnalyzer::ContainsGpuHandleField(eff, m_symbols, false))
                    continue;
                if(p.isShaderPayload){
                    payloadType = &eff;
                    break;
                }
                if(!payloadType)
                    payloadType = &eff;
            }
            if(payloadType)
                recordPayloadType(payloadType);
        });

        HashSet<const MethodDecl*, MetaArena> visited(m_arena);
        const auto walkExpr = [&](const auto& selfExpr, const auto& selfStmt, const Expr* const expr) -> void{
            if(!expr)
                return;
            if(expr->kind == ExprKind::Call && expr->lhs){
                if(expr->lhs->kind == ExprKind::Identifier){
                    const MStringView fn = expr->lhs->text;
                    if(fn == "TraceRay" && expr->arguments.size() == 8u && expr->arguments[7])
                        recordPayloadType(expr->arguments[7]->cachedTypeRef);
                    else if(fn == "CallShader" && expr->arguments.size() == 2u && expr->arguments[1])
                        recordPayloadType(expr->arguments[1]->cachedTypeRef);
                    else if(fn == "ReportHit" && expr->arguments.size() == 3u && expr->arguments[2])
                        recordAttrType(expr->arguments[2]->cachedTypeRef);
                }
                else if(expr->lhs->kind == ExprKind::ScopeAccess && expr->lhs->scopeChain.size() == 2u && expr->lhs->scopeChain[0] == "HitObject"){
                    const MStringView memberName = expr->lhs->scopeChain[1];
                    if(memberName == "TraceRay" && expr->arguments.size() == 8u && expr->arguments[7])
                        recordPayloadType(expr->arguments[7]->cachedTypeRef);
                    else if(memberName == "Invoke" && expr->arguments.size() == 3u && expr->arguments[2])
                        recordPayloadType(expr->arguments[2]->cachedTypeRef);
                }
                else if(expr->lhs->kind == ExprKind::MemberAccess && expr->lhs->text == "GetAttributes" && !expr->callTemplateArgs.empty() && expr->callTemplateArgs[0].type){
                    recordAttrType(expr->callTemplateArgs[0].type);
                }
                if(expr->resolvedCallee && expr->resolvedCallee->hasBody && visited.insert(expr->resolvedCallee).second){
                    for(const Stmt* s : expr->resolvedCallee->body)
                        selfStmt(selfStmt, selfExpr, s);
                }
            }
            selfExpr(selfExpr, selfStmt, expr->lhs);
            selfExpr(selfExpr, selfStmt, expr->rhs);
            for(const Expr* arg : expr->arguments)
                selfExpr(selfExpr, selfStmt, arg);
            for(const Stmt* ls : expr->lambdaBody)
                selfStmt(selfStmt, selfExpr, ls);
        };
        const auto walkStmt = [&](const auto& selfStmt, const auto& selfExpr, const Stmt* const stmt) -> void{
            if(!stmt)
                return;
            selfExpr(selfExpr, selfStmt, stmt->expr);
            selfExpr(selfExpr, selfStmt, stmt->condition);
            selfExpr(selfExpr, selfStmt, stmt->stepExpr);
            selfStmt(selfStmt, selfExpr, stmt->initStmt);
            for(const Expr* arg : stmt->arguments)
                selfExpr(selfExpr, selfStmt, arg);
            for(const Stmt* s : stmt->statements)
                selfStmt(selfStmt, selfExpr, s);
            for(const Stmt* s : stmt->elseStatements)
                selfStmt(selfStmt, selfExpr, s);
            for(const SwitchCase& sc : stmt->switchCases){
                selfExpr(selfExpr, selfStmt, sc.matchExpr);
                for(const Stmt* s : sc.statements)
                    selfStmt(selfStmt, selfExpr, s);
            }
        };
        GpuPartitionAnalyzer::ForEachGpuPipelineStage(pipeline, [&](const ClassDecl&, const MethodDecl& st, const MStringView effStage){
            if(!st.hasBody)
                return;
            if(GpuPartitionAnalyzer::IsRayTracingStageName(effStage) && visited.insert(&st).second){
                for(const Stmt* s : st.body)
                    walkStmt(walkStmt, walkExpr, s);
            }
        });

        if(maxPayloadSize > 0u)
            pipeline.pipelineState.maxPayloadSize = static_cast<u32>(maxPayloadSize);
        pipeline.pipelineState.maxAttributeSize = static_cast<u32>(maxAttributeSize);
    };

    for(ClassDecl* cls : unit.classes){
        if(cls && !cls->isImported && !cls->isExtern)
            updatePipelineRtSizes(*cls);
    }
    for(GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(inst && !inst->isImported && inst->concretePipeline)
            updatePipelineRtSizes(*inst->concretePipeline);
    }
    return true;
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

