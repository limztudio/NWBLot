// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "type_checker.h"

#include "const_eval.h"
#include "constructor_argument_checker.h"
#include "gpu_partition_analyzer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_resolver.h"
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
        return hk == GpuHandleKind::RWRawBuffer
            || hk == GpuHandleKind::RWTexture2D
            || hk == GpuHandleKind::RWTexture3D
            || hk == GpuHandleKind::RWTexture2DArray
            || hk == GpuHandleKind::RWTexture1D;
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

[[nodiscard]] b8 IsValidConstFieldTarget(
    const TypeRef& typeRef,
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
        return hk == GpuHandleKind::Buffer
            || hk == GpuHandleKind::Span
            || hk == GpuHandleKind::Ptr;
    }
    if(baseName == "Array" && effective.templateArgs.size() >= 1u && effective.templateArgs[0].type)
        return IsValidConstFieldTarget(*effective.templateArgs[0].type, symbols, depth + 1u);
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

[[nodiscard]] b8 EqualsAsciiIgnoreCase(const MStringView a, const MStringView b)noexcept{
    if(a.size() != b.size())
        return false;
    for(usize i = 0u; i < a.size(); ++i){
        const MChar ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<MChar>(a[i] + ('a' - 'A')) : a[i];
        const MChar cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<MChar>(b[i] + ('a' - 'A')) : b[i];
        if(ca != cb)
            return false;
    }
    return true;
}

[[nodiscard]] b8 IsPerPrimitiveSystemSemantic(const MStringView semantic)noexcept{
    return EqualsAsciiIgnoreCase(semantic, "sv_cullprimitive")
        || EqualsAsciiIgnoreCase(semantic, "sv_primitiveid")
        || EqualsAsciiIgnoreCase(semantic, "sv_rendertargetarrayindex")
        || EqualsAsciiIgnoreCase(semantic, "sv_viewportarrayindex")
        || EqualsAsciiIgnoreCase(semantic, "sv_shadingrate");
}

[[nodiscard]] b8 ValidateNoPerPrimitiveSemanticsInVertexStruct(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    MetaArena& arena,
    HashSet<const ClassDecl*, MetaArena>& visited,
    MVector<ParseError>& errors,
    const SourceSpan errorSpan,
    const u32 depth = 0u
){
    if(depth > 16u)
        return true;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& eff = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
    if(baseName == "Array" && !eff.templateArgs.empty() && eff.templateArgs[0].type)
        return ValidateNoPerPrimitiveSemanticsInVertexStruct(*eff.templateArgs[0].type, symbols, arena, visited, errors, errorSpan, depth + 1u);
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
        if(field->type && !ValidateNoPerPrimitiveSemanticsInVertexStruct(*field->type, symbols, arena, visited, errors, errorSpan, depth + 1u))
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

[[nodiscard]] b8 IsAttributeTextTemplateParam(
    const MStringView text,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod
)noexcept{
    if(text.empty())
        return false;
    if(enclosingClass){
        for(const TemplateParamDecl& tp : enclosingClass->templateParams){
            if(tp.name == text)
                return true;
        }
    }
    if(enclosingMethod){
        for(const TemplateParamDecl& tp : enclosingMethod->templateParams){
            if(tp.name == text)
                return true;
        }
    }
    return false;
}

[[nodiscard]] b8 ValidateAttrPositiveU64InRange(
    const MStringView text,
    const u64 minVal,
    const u64 maxVal,
    const MStringView attrDisplayName,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& errors,
    const SourceSpan errSpan,
    u64* const outKnownVal = nullptr
){
    if(text.empty())
        return true;
    if(IsAttributeTextTemplateParam(text, enclosingClass, enclosingMethod))
        return true;

    u64 val = 0u;
    if(IsAsciiDigit(text[0])){
        if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(text, val)){
            ReportAdhdDiagnostic(arena, errors, errSpan, "invalid unsigned integer constant in shader stage attribute");
            return false;
        }
    }
    else{
        const Stmt* gc = symbols.findGlobalConstant(text);
        if(!gc || !gc->isConst){
            ReportAdhdDiagnostic(arena, errors, errSpan, "named constant in shader stage attribute must refer to a compile-time 'const' integer scalar");
            return false;
        }
        const TypeRef* effType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
        const TypeRef* unw = effType ? symbols.unwrapTypeAlias(effType) : nullptr;
        const MStringView baseType = symbols.resolveBaseTypeName(unw ? unw->name : (effType ? effType->name : MStringView{}));
        if(!BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
            ReportAdhdDiagnostic(arena, errors, errSpan, "named constant in shader stage attribute must refer to a 'const' integer scalar");
            return false;
        }
        if(!gc->expr)
            return true;
        i64 evalVal = 0;
        if(!TryEvaluateExprConstant(gc->expr, symbols, 0u, nullptr, evalVal))
            return true;
        if(evalVal <= 0){
            MString msg(arena);
            msg.append("'[").append(attrDisplayName).append("(...)]' constant must be >= ");
            AppendUnsignedDecimal(msg, static_cast<u32>(minVal));
            ReportAdhdDiagnostic(arena, errors, errSpan, MStringView(msg.data(), msg.size()));
            return false;
        }
        val = static_cast<u64>(evalVal);
    }
    if(val < minVal || val > maxVal){
        MString msg(arena);
        msg.append("'[").append(attrDisplayName).append("(...)]' value must be in range [");
        AppendUnsignedDecimal(msg, static_cast<u32>(minVal));
        msg.append(", ");
        AppendUnsignedDecimal(msg, static_cast<u32>(maxVal));
        msg.push_back(']');
        ReportAdhdDiagnostic(arena, errors, errSpan, MStringView(msg.data(), msg.size()));
        return false;
    }
    if(outKnownVal)
        *outKnownVal = val;
    return true;
}

[[nodiscard]] b8 ValidateAttrPositiveFloatText(
    const MStringView text,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& errors,
    const SourceSpan errSpan
){
    if(text.empty())
        return true;
    if(IsAttributeTextTemplateParam(text, enclosingClass, enclosingMethod))
        return true;

    if(IsAsciiDigit(text[0])){
        MStringView cleaned = text;
        if(!cleaned.empty() && (cleaned.back() == 'f' || cleaned.back() == 'F' || cleaned.back() == 'h' || cleaned.back() == 'H'))
            cleaned.remove_suffix(1u);
        char buf[96];
        usize len = 0u;
        for(const MChar ch : cleaned){
            if(ch == '\'')
                continue;
            if(len + 1u >= sizeof(buf))
                return true;
            buf[len++] = ch;
        }
        buf[len] = '\0';
        char* endPtr = nullptr;
        const f64 parsed = std::strtod(buf, &endPtr);
        if(endPtr == buf || *endPtr != '\0' || !(parsed > 0.0)){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'[maxtessfactor(F)]' value must be > 0");
            return false;
        }
        return true;
    }

    const Stmt* gc = symbols.findGlobalConstant(text);
    if(!gc || !gc->isConst){
        ReportAdhdDiagnostic(arena, errors, errSpan, "'[maxtessfactor(...)]' named constant must refer to a compile-time 'const' scalar");
        return false;
    }
    const TypeRef* effType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
    const TypeRef* unw = effType ? symbols.unwrapTypeAlias(effType) : nullptr;
    const MStringView baseType = symbols.resolveBaseTypeName(unw ? unw->name : (effType ? effType->name : MStringView{}));
    if(!BuiltinTypeSemantics::IsFloatScalarType(baseType) && !BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
        ReportAdhdDiagnostic(arena, errors, errSpan, "'[maxtessfactor(...)]' named constant must be a float or integer scalar");
        return false;
    }
    return true;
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

[[nodiscard]] b8 IsStandalonePatchConstantFunc(const TranslationUnit* const unit, const MStringView fnName)noexcept{
    if(!unit || fnName.empty())
        return false;
    for(const MethodDecl* fn : unit->freeFunctions){
        if(fn && !fn->isExtern && fn->shaderStage == "hull" && fn->patchConstantFunc == fnName)
            return true;
    }
    return false;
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
    MethodDecl& gsMethod,
    const ClassDecl* const pipeline,
    const SymbolTable& symbols,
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
        if(p.mode != ParamPassingMode::In || !p.type || !p.shaderSemantic.empty() || p.hasVkLocation || p.shaderInterpolationMask != 0u || p.isRowMajor || p.isGloballyCoherent)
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
    MethodDecl& meshMethod,
    const ClassDecl* const pipeline,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>* const errors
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
        if(elemBase == "u32x3u" || elemBase == "u32x3"){
            meshMethod.outputTopology = "triangle";
            return true;
        }
        if(elemBase == "u32x2u" || elemBase == "u32x2"){
            meshMethod.outputTopology = "line";
            return true;
        }
        if(elemBase == "u32"){
            meshMethod.outputTopology = "point";
            return true;
        }
        if(errors)
            ReportAdhdDiagnostic(arena, *errors, p.span, "mesh stage 'OutputIndices<ElemT, N>' element type must be 'u32x3u'/'u32x3' (triangle), 'u32x2u'/'u32x2' (line), or 'u32' (point)");
        return false;
    }
    return true;
}

enum class TessDomainDeduceStatus : u8{
    NotFound = 0u,
    FoundValid,
    FoundInvalid,
};

[[nodiscard]] TessDomainDeduceStatus TryDeduceTessDomainFromType(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    MStringView& outDomain,
    MStringView& outError,
    const u32 depth = 0u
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
        if(!f->shaderSemantic.empty() && EqualsAsciiIgnoreCase(f->shaderSemantic, "SV_TessFactor")){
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
        const TessDomainDeduceStatus nestedStatus = TryDeduceTessDomainFromType(*f->type, symbols, nestedDomain, nestedErr, depth + 1u);
        if(nestedStatus != TessDomainDeduceStatus::NotFound){
            outDomain = nestedDomain;
            outError = nestedErr;
            return nestedStatus;
        }
    }
    return TessDomainDeduceStatus::NotFound;
}

[[nodiscard]] MethodDecl* FindAutoPipelinePatchConstantMethod(
    ClassDecl& pipeline,
    const MethodDecl* const dsMethod,
    const SymbolTable& symbols,
    u32& outMatchCount
){
    outMatchCount = 0u;
    MethodDecl* matched = nullptr;
    MStringView dummyDomain;
    MStringView dummyErr;
    for(MethodDecl* pm : pipeline.methods){
        if(!pm || pm->access != AccessSpecifier::Private || pm->isConstructor || pm->isDestructor || pm->isOperator || !pm->hasBody || !pm->returnType)
            continue;
        b8 isCandidate = (TryDeduceTessDomainFromType(*pm->returnType, symbols, dummyDomain, dummyErr) != TessDomainDeduceStatus::NotFound);
        if(!isCandidate && !pipeline.templateParams.empty() && dsMethod && FindEnclosingTemplateParam(&pipeline, pm, pm->returnType->name, false) != nullptr){
            for(const ParamDecl& dp : dsMethod->params){
                if(dp.mode == ParamPassingMode::In && dp.type && TypeComparator(symbols).areEquivalent(pm->returnType, dp.type)){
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
    MetaArena& arena,
    MVector<ParseError>& errors,
    const SourceSpan errSpan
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
        else if(p.mode != ParamPassingMode::In){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'InputPatch<T, N>' parameter must use 'in' passing mode");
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
        else if(p.mode != ParamPassingMode::In){
            ReportAdhdDiagnostic(arena, errors, errSpan, "'OutputPatch<T, N>' parameter must use 'in' passing mode");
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

[[nodiscard]] b8 IsCandidateMeshPayloadParam(
    const ParamDecl& param,
    const SymbolTable& symbols,
    const Span<const TemplateParamDecl> pipeTmplParams
)noexcept{
    if(param.mode != ParamPassingMode::In || !param.type || !param.shaderSemantic.empty() || param.hasVkLocation || param.shaderInterpolationMask != 0u)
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

b8 TypeChecker::validateThreadgroupDimensions(const Array<MStringView, 3u>& dims, const SourceSpan span, MVector<ParseError>& errors, const ClassDecl* const enclosingClass, const MethodDecl* const enclosingMethod)const{
    b8 ok = true;
    u64 totalThreads = 1u;
    b8 allKnown = true;
    for(const MStringView dimText : dims){
        if(dimText.empty())
            continue;
        if(IsAsciiDigit(dimText[0])){
            u64 val = 0u;
            if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(dimText, val) || val == 0u){
                reportError(errors, span, "threadgroup dimension must be a positive integer >= 1");
                ok = false;
            }
            else{
                totalThreads = (val > 1024u || totalThreads > 1024u / val) ? 1025u : (totalThreads * val);
            }
            continue;
        }
        const TemplateParamDecl* tmplParam = enclosingMethod
            ? FindTemplateParamByName(Span<const TemplateParamDecl>(enclosingMethod->templateParams.data(), enclosingMethod->templateParams.size()), dimText)
            : nullptr;
        if(!tmplParam && enclosingClass){
            tmplParam = FindTemplateParamByName(Span<const TemplateParamDecl>(enclosingClass->templateParams.data(), enclosingClass->templateParams.size()), dimText);
        }
        if(tmplParam){
            if(!tmplParam->constValueType){
                reportError(errors, span, "named threadgroup dimension must refer to a 'const' integer scalar, not a template type parameter");
                ok = false;
                allKnown = false;
                continue;
            }
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(tmplParam->constValueType);
            const MStringView baseType = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : tmplParam->constValueType->name);
            if(!BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
                reportError(errors, span, "named threadgroup dimension must refer to a 'const' integer scalar ('u32', 'i32', 'usize')");
                ok = false;
            }
            allKnown = false;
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

b8 TypeChecker::validateWaveSizeAttribute(
    const MStringView waveSizeText,
    const SourceSpan span,
    u32& outWaveSize,
    MVector<ParseError>& errors,
    const ClassDecl* const enclosingClass,
    const MethodDecl* const enclosingMethod
)const{
    outWaveSize = 0u;
    if(waveSizeText.empty()){
        reportError(errors, span, "'[wavesize(N)]' requires a wave size in {4, 8, 16, 32, 64, 128}");
        return false;
    }
    const auto isAllowedWaveSize = [](const u64 val)noexcept -> b8{
        return val == 4u || val == 8u || val == 16u || val == 32u || val == 64u || val == 128u;
    };
    if(IsAsciiDigit(waveSizeText[0])){
        u64 val = 0u;
        if(!LiteralDecoder::TryParseUnsignedIntegerLiteral(waveSizeText, val) || !isAllowedWaveSize(val)){
            reportError(errors, span, "'[wavesize(N)]' value must be an integer literal in {4, 8, 16, 32, 64, 128}");
            return false;
        }
        outWaveSize = static_cast<u32>(val);
        return true;
    }
    const TemplateParamDecl* tmplParam = enclosingMethod
        ? FindTemplateParamByName(Span<const TemplateParamDecl>(enclosingMethod->templateParams.data(), enclosingMethod->templateParams.size()), waveSizeText)
        : nullptr;
    if(!tmplParam && enclosingClass)
        tmplParam = FindTemplateParamByName(Span<const TemplateParamDecl>(enclosingClass->templateParams.data(), enclosingClass->templateParams.size()), waveSizeText);
    if(tmplParam){
        if(!tmplParam->constValueType){
            reportError(errors, span, "named '[wavesize(...)]' argument must refer to a 'const' integer scalar, not a template type parameter");
            return false;
        }
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(tmplParam->constValueType);
        const MStringView baseType = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : tmplParam->constValueType->name);
        if(!BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
            reportError(errors, span, "named '[wavesize(...)]' argument must refer to a 'const' integer scalar");
            return false;
        }
        return true;
    }
    const Stmt* gc = m_symbols.findGlobalConstant(waveSizeText);
    if(!gc || !gc->isConst){
        reportError(errors, span, "named '[wavesize(...)]' argument must refer to a compile-time 'const' integer scalar");
        return false;
    }
    const TypeRef* effectiveType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
    const TypeRef* unwrapped = effectiveType ? m_symbols.unwrapTypeAlias(effectiveType) : nullptr;
    const MStringView baseType = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : (effectiveType ? effectiveType->name : MStringView{}));
    if(!BuiltinTypeSemantics::IsIntegerScalarType(baseType)){
        reportError(errors, span, "named '[wavesize(...)]' argument must refer to a 'const' integer scalar");
        return false;
    }
    if(gc->expr){
        i64 evalVal = 0;
        if(TryEvaluateExprConstant(gc->expr, m_symbols, 0u, nullptr, evalVal)){
            if(evalVal <= 0 || !isAllowedWaveSize(static_cast<u64>(evalVal))){
                reportError(errors, span, "'[wavesize(N)]' constant must evaluate to 4, 8, 16, 32, 64, or 128");
                return false;
            }
            outWaveSize = static_cast<u32>(evalVal);
        }
    }
    return true;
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
            if(!p.shaderSemantic.empty() || p.hasVkLocation || p.shaderInterpolationMask != 0u){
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
    if(method.hasNumThreads && !validateThreadgroupDimensions(method.numThreads, method.span, errors, enclosingClass, &method))
        ok = false;
    if(method.hasWaveSize){
        const b8 isEntry = method.isGpuKernel
            || SymbolTable::IsShaderEntrypoint(method)
            || (enclosingClass && enclosingClass->isGpuPipeline && SymbolTable::IsValidShaderStageName(method.name));
        if(!isEntry){
            reportError(errors, method.span, "'[wavesize(N)]' is only permitted on '[gpu_kernel]', '[shader(...)]' functions, or '[gpu_pipeline]' stage methods");
            ok = false;
        }
        else if(!validateWaveSizeAttribute(method.waveSizeText, method.span, method.waveSize, errors, enclosingClass, &method)){
            ok = false;
        }
    }
    if(!enclosingClass && method.ownerClassName.empty() && !method.isGpuKernel){
        const MStringView fnStage = SymbolTable::IsShaderEntrypoint(method) ? method.shaderStage : MStringView{};
        if(SymbolTable::IsShaderEntrypoint(method)){
            if(fnStage == "geometry"){
                if(!__hidden_adhd_type_checker_decl::DeduceGeometryStageInputPrimitive(method, nullptr, m_symbols, m_arena, &errors))
                    ok = false;
            }
            else if(fnStage == "mesh"){
                if(!__hidden_adhd_type_checker_decl::DeduceMeshOutputTopology(method, nullptr, m_symbols, m_arena, &errors))
                    ok = false;
            }
            else if(fnStage == "hull" && !method.patchConstantFunc.empty()){
                MVector<MethodDecl*> overloads(m_arena);
                m_symbols.collectFreeFunctionOverloads(method.patchConstantFunc, overloads);
                for(const MethodDecl* fn : overloads){
                    if(fn && !fn->isExtern && fn->hasBody && fn->returnType){
                        MStringView deducedDomain;
                        MStringView domainErr;
                        const auto status = __hidden_adhd_type_checker_decl::TryDeduceTessDomainFromType(*fn->returnType, m_symbols, deducedDomain, domainErr);
                        if(status == __hidden_adhd_type_checker_decl::TessDomainDeduceStatus::FoundValid)
                            method.tessDomain = deducedDomain;
                        else if(status == __hidden_adhd_type_checker_decl::TessDomainDeduceStatus::FoundInvalid){
                            reportError(errors, fn->span, domainErr);
                            ok = false;
                        }
                        else{
                            reportError(errors, method.span, "'hull' stage '[patchconstantfunc(...)]' return struct must contain a '[semantic(\"SV_TessFactor\")]' 'Array<f32, 2|3|4>' field");
                            ok = false;
                        }
                        break;
                    }
                }
            }
            else if(fnStage == "domain"){
                MStringView deducedDomain;
                MStringView domainErr;
                u32 matchCount = 0u;
                for(const ParamDecl& dp : method.params){
                    if(dp.mode != ParamPassingMode::In || !dp.type || !dp.shaderSemantic.empty() || dp.hasVkLocation)
                        continue;
                    const auto status = __hidden_adhd_type_checker_decl::TryDeduceTessDomainFromType(*dp.type, m_symbols, deducedDomain, domainErr);
                    if(status == __hidden_adhd_type_checker_decl::TessDomainDeduceStatus::FoundValid){
                        method.tessDomain = deducedDomain;
                        ++matchCount;
                    }
                    else if(status == __hidden_adhd_type_checker_decl::TessDomainDeduceStatus::FoundInvalid){
                        reportError(errors, dp.span, domainErr);
                        ok = false;
                        ++matchCount;
                    }
                }
                if(matchCount == 0u){
                    reportError(errors, method.span, "'domain' stage requires an 'in' patch-constant struct parameter containing a '[semantic(\"SV_TessFactor\")]' 'Array<f32, 2|3|4>' field");
                    ok = false;
                }
                else if(matchCount > 1u){
                    reportError(errors, method.span, "'domain' stage has multiple 'SV_TessFactor' patch-constant parameters; only one is allowed");
                    ok = false;
                }
                if(!method.tessDomain.empty()){
                    for(const ParamDecl& dp : method.params){
                        if(dp.shaderSemantic == "SV_DomainLocation" && dp.type){
                            const TypeRef* locUnw = m_symbols.unwrapTypeAlias(dp.type);
                            const MStringView locBase = locUnw ? m_symbols.resolveBaseTypeName(locUnw->name) : MStringView{};
                            const MStringView expectedLocType = (method.tessDomain == "tri") ? MStringView("f32x3u") : MStringView("f32x2u");
                            if(locBase != expectedLocType){
                                reportError(errors, dp.span, (method.tessDomain == "tri")
                                    ? "'SV_DomainLocation' in tri domain must be 'f32x3u'"
                                    : "'SV_DomainLocation' in quad or isoline domain must be 'f32x2u'");
                                ok = false;
                            }
                        }
                    }
                }
            }
            else if(fnStage == "fragment" && method.returnSemantic == "SV_Target0" && method.returnType){
                const TypeRef* retUnw = m_symbols.unwrapTypeAlias(method.returnType);
                const MStringView retBase = retUnw ? m_symbols.resolveBaseTypeName(retUnw->name) : MStringView{};
                if(retBase == "f32x4"){
                    reportError(errors, method.span, "'[return_semantic(\"SV_Target0\")]' is prohibited on a 'fragment' stage returning 'f32x4'; 'SV_Target0' is decided automatically");
                    ok = false;
                }
            }
            if(!validateTessAndGeometryMethodAttrs(nullptr, method, fnStage, method.span, errors))
                ok = false;
        }
        else if(!method.outputTopology.empty() || !method.tessPartitioning.empty()
            || !method.patchConstantFunc.empty() || !method.outputControlPointsText.empty()
            || !method.maxTessFactorText.empty() || !method.maxVertexCountText.empty()
            || !method.geometryInstanceCountText.empty())
        {
            reportError(errors, method.span, "shader stage attributes are only permitted on '[shader(...)]' functions or '[gpu_pipeline]' stage methods");
            ok = false;
        }
        const b8 isPatchConstFn = !SymbolTable::IsShaderEntrypoint(method) && __hidden_adhd_type_checker_decl::IsStandalonePatchConstantFunc(m_activeUnit, method.name);
        u32 vertOutCount = 0u;
        u32 idxOutCount = 0u;
        u32 primOutCount = 0u;
        b8 seenPayload = false;
        for(ParamDecl& p : method.params){
            if((p.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u){
                if(fnStage != "fragment"){
                    reportError(errors, p.span, "'[perprimitive]' is only valid on 'fragment' shader input parameters");
                    ok = false;
                }
                else if(p.mode != ParamPassingMode::In){
                    reportError(errors, p.span, "'[perprimitive]' parameter must use 'in' passing mode");
                    ok = false;
                }
            }
            if(!__hidden_adhd_type_checker_decl::ValidateTessGeomStageIoParam(p, fnStage, isPatchConstFn, nullptr, &method, m_symbols, m_arena, errors, p.span))
                ok = false;
            if(!p.type)
                continue;
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(p.type);
            const TypeRef& pEff = unwrapped ? *unwrapped : *p.type;
            const MStringView baseName = m_symbols.resolveBaseTypeName(pEff.name);
            if(baseName == "OutputVertices" || baseName == "OutputIndices" || baseName == "OutputPrimitives"){
                if(fnStage != "mesh"){
                    reportError(errors, p.span, "'OutputVertices', 'OutputIndices', and 'OutputPrimitives' parameters are only valid in 'mesh' shader stages");
                    ok = false;
                    continue;
                }
                if(baseName == "OutputVertices"){
                    ++vertOutCount;
                    if(pEff.templateArgs.size() >= 2u && pEff.templateArgs[0].type){
                        HashSet<const ClassDecl*, MetaArena> visitedVerts(m_arena);
                        if(!__hidden_adhd_type_checker_decl::ValidateNoPerPrimitiveSemanticsInVertexStruct(*pEff.templateArgs[0].type, m_symbols, m_arena, visitedVerts, errors, p.span))
                            ok = false;
                    }
                }
                else if(baseName == "OutputIndices"){
                    ++idxOutCount;
                }
                else{
                    ++primOutCount;
                }
                continue;
            }
            if(fnStage == "mesh" && p.shaderSemantic.empty() && !p.hasVkLocation){
                p.isShaderPayload = false;
                if(p.mode == ParamPassingMode::In){
                    if(seenPayload){
                        reportError(errors, p.span, "mesh shader entrypoint may have at most one payload parameter");
                        ok = false;
                    }
                    else if(!BuiltinTypeSemantics::IsGpuHandleType(baseName)){
                        const ClassDecl* payCls = m_symbols.findClass(baseName);
                        if(!payCls || payCls->isExtern || payCls->isGpuPipeline || payCls->isAbstract){
                            reportError(errors, p.span, "mesh shader payload parameter must be a user-defined GPU struct class");
                            ok = false;
                        }
                        else{
                            MStringView payErr;
                            if(!GpuPartitionAnalyzer::IsGpuPushConstantPassableType(pEff, m_symbols, payErr, 0u)){
                                reportError(errors, p.span, payErr);
                                ok = false;
                            }
                            else{
                                seenPayload = true;
                                p.isShaderPayload = true;
                            }
                        }
                    }
                }
            }
        }
        if(vertOutCount > 1u || idxOutCount > 1u || primOutCount > 1u){
            reportError(errors, method.span, "duplicate 'OutputVertices', 'OutputIndices', or 'OutputPrimitives' parameter in 'mesh' stage");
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
        || m_symbols.isSelfDefaultedType(field.type->name, &classDecl)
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
        for(const MethodDecl* m : classDecl.methods){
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
            reportError(errors, impl->params[mismatchIdx].span, "override method parameter 'in'/'mut' mode or type does not match interface contract");
            ok = false;
        }
    }
    return ok;
}

b8 TypeChecker::checkClassDecl(ClassDecl& classDecl, MVector<ParseError>& errors){
    if(classDecl.isExtern){
        b8 ok = true;
        for(const FieldDecl* field : classDecl.fields){
            if(field && field->isConst && field->type && !__hidden_adhd_type_checker_decl::IsValidConstFieldTarget(*field->type, m_symbols)){
                reportError(errors, field->span, "'const' on a class field requires 'GpuBuffer<T>', 'GpuSpan<T>', 'GpuPtr<T>', or an 'Array' of them; use file-scope 'const' for compile-time constants");
                ok = false;
            }
        }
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
                    reportError(errors, field->span, "'[globallycoherent]' on a field requires a writable GPU handle ('GpuBuffer<T>', 'GpuSpan<T>', 'GpuRWRawBuffer', 'GpuRWTexture*', 'RWStructuredBuffer<T>', 'RWByteAddressBuffer', 'RWTexture*') or struct containing writable GPU handles");
                    ok = false;
                }
                if(field->isConst && !__hidden_adhd_type_checker_decl::IsValidConstFieldTarget(*field->type, m_symbols)){
                    reportError(errors, field->span, "'const' on a class field requires 'GpuBuffer<T>', 'GpuSpan<T>', 'GpuPtr<T>', or an 'Array' of them; use file-scope 'const' for compile-time constants");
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
        const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(classDecl);

        for(const MethodDecl* m : classDecl.methods){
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
                if(!SymbolTable::IsValidShaderStageName(m->name)){
                    reportError(errors, m->span, "'public' method in '[gpu_pipeline]' must be a shader stage name ('vertex', 'hull', 'domain', 'geometry', 'fragment', 'mesh', 'amplification', 'compute', etc.)");
                    ok = false;
                    continue;
                }
                if(ContainsStringView(seenStages, m->name)){
                    reportError(errors, m->span, "duplicate shader stage method in '[gpu_pipeline]'");
                    ok = false;
                    continue;
                }
                seenStages.push_back(m->name);
                for(const ShaderDefineAxis& sd : m->shaderDefines){
                    for(const ShaderDefineAxis& cd : classDecl.shaderDefines){
                        if(cd.name == sd.name){
                            reportError(errors, m->span, "duplicate '[shader_define]' key already declared on enclosing '[gpu_pipeline]'");
                            ok = false;
                            break;
                        }
                    }
                }
                if(!validateTessAndGeometryMethodAttrs(&classDecl, *m, m->name, m->span, errors))
                    ok = false;
            }

            const Span<const TemplateParamDecl> classTmplParams(classDecl.templateParams.data(), classDecl.templateParams.size());
            for(usize pi = 0u; pi < m->params.size(); ++pi){
                const ParamDecl& p = m->params[pi];
                if(!validateGpuPipelineStageParamAttribute(classDecl, *m, p, p.span, errors))
                    ok = false;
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
        else{
            MVector<ShaderDefineAxis> unionStageDefines(m_arena);
            MVector<MString> resolvedAssetNames(m_arena);
            for(const MethodDecl* m : classDecl.methods){
                if(!m || m->access != AccessSpecifier::Public || m->isConstructor || m->isDestructor || m->isOperator || !m->hasBody)
                    continue;
                for(const ShaderDefineAxis& sd : m->shaderDefines){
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
                        reportError(errors, m->span, "conflicting '[shader_define]' value lists for the same key across '[gpu_pipeline]' stages");
                        ok = false;
                    }
                }

                MString resolvedName(m_arena);
                if(!m->shaderCustomName.empty()){
                    resolvedName.assign(m->shaderCustomName.data(), m->shaderCustomName.size());
                }
                else if(!classDecl.shaderCustomName.empty()){
                    resolvedName.append(classDecl.shaderCustomName.data(), classDecl.shaderCustomName.size());
                    resolvedName.push_back('/');
                    resolvedName.append(m->name.data(), m->name.size());
                }
                else{
                    resolvedName.assign("default/");
                    resolvedName.append(classDecl.name.data(), classDecl.name.size());
                    resolvedName.push_back('_');
                    resolvedName.append(m->name.data(), m->name.size());
                }
                for(const MString& existing : resolvedAssetNames){
                    if(existing == resolvedName){
                        reportError(errors, m->span, "duplicate resolved shader virtual name across '[gpu_pipeline]' stages");
                        ok = false;
                        break;
                    }
                }
                resolvedAssetNames.push_back(Move(resolvedName));
            }
        }

        if(!validateGpuPipelineGraphicsChain(classDecl, errors))
            ok = false;
        if(!validateGpuPipelineMeshAndFragment(classDecl, errors))
            ok = false;
        if(!validateGpuPipelineState(classDecl, errors))
            ok = false;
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
        (void)__hidden_adhd_type_checker_decl::DeduceMeshOutputTopology(*msMethod, &pipeline, m_symbols, m_arena, nullptr);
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
        const MethodDecl* const autoPatchConstMethod = __hidden_adhd_type_checker_decl::FindAutoPipelinePatchConstantMethod(pipeline, dsMethod, m_symbols, pcMatchCount);
        if(pcMatchCount == 1u && autoPatchConstMethod){
            hsMethod->patchConstantFunc = autoPatchConstMethod->name;
            if(autoPatchConstMethod->returnType){
                MStringView deducedDomain;
                MStringView domainErr;
                if(__hidden_adhd_type_checker_decl::TryDeduceTessDomainFromType(*autoPatchConstMethod->returnType, m_symbols, deducedDomain, domainErr)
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
                    if(p.mode != ParamPassingMode::In || !p.type || !p.shaderSemantic.empty() || p.hasVkLocation || p.shaderInterpolationMask != 0u)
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
    if(gsMethod)
        (void)__hidden_adhd_type_checker_decl::DeduceGeometryStageInputPrimitive(*gsMethod, &pipeline, m_symbols, m_arena, nullptr);
    if(msMethod && fsMethod){
        const TypeRef* meshVertType = GpuPartitionAnalyzer::FindGpuPipelineMeshOutputElementType(pipeline, "OutputVertices", m_symbols);
        const TypeRef* meshPrimType = GpuPartitionAnalyzer::FindGpuPipelineMeshOutputElementType(pipeline, "OutputPrimitives", m_symbols);
        if(meshPrimType){
            const TypeComparator comp(m_symbols);
            const b8 sameAsVert = meshVertType && comp.areEquivalent(meshVertType, meshPrimType);
            b8 skippedVert = !sameAsVert;
            for(ParamDecl& p : fsMethod->params){
                if(p.mode != ParamPassingMode::In || !p.type || !p.shaderSemantic.empty() || p.hasVkLocation || p.shaderInterpolationMask != 0u)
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

b8 TypeChecker::validateTessAndGeometryMethodAttrs(
    const ClassDecl* const pipeline,
    const MethodDecl& method,
    const MStringView stageName,
    const SourceSpan errorSpan,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    const ClassDecl* const tmplClass = (pipeline && !pipeline->templateParams.empty()) ? pipeline : nullptr;
    const MethodDecl* const tmplMethod = !method.templateParams.empty() ? &method : nullptr;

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
    if(!method.patchConstantFunc.empty() && stageName != "hull"){
        reportError(errors, errorSpan, "'[patchconstantfunc(...)]' is only valid in 'hull' shader stages");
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

    if(!__hidden_adhd_type_checker_decl::ValidateAttrPositiveU64InRange(method.outputControlPointsText, 1u, 32u, "outputcontrolpoints", tmplClass, tmplMethod, m_symbols, m_arena, errors, errorSpan))
        ok = false;
    if(!__hidden_adhd_type_checker_decl::ValidateAttrPositiveU64InRange(method.maxVertexCountText, 1u, 1024u, "maxvertexcount", tmplClass, tmplMethod, m_symbols, m_arena, errors, errorSpan))
        ok = false;
    if(!__hidden_adhd_type_checker_decl::ValidateAttrPositiveU64InRange(method.geometryInstanceCountText, 1u, 32u, "instance", tmplClass, tmplMethod, m_symbols, m_arena, errors, errorSpan))
        ok = false;
    if(!__hidden_adhd_type_checker_decl::ValidateAttrPositiveFloatText(method.maxTessFactorText, tmplClass, tmplMethod, m_symbols, m_arena, errors, errorSpan))
        ok = false;

    if(stageName == "hull"){
        const b8 missingCommon = method.tessPartitioning.empty() || method.outputTopology.empty();
        const b8 missingStandalone = !pipeline && (method.outputControlPointsText.empty() || method.patchConstantFunc.empty());
        if(missingCommon || missingStandalone){
            reportError(
                errors,
                errorSpan,
                pipeline
                    ? "'hull' stage in '[gpu_pipeline]' requires '[partitioning(...)]' and '[outputtopology(...)]'"
                    : "'hull' stage requires '[partitioning(...)]', '[outputtopology(...)]', '[outputcontrolpoints(...)]', and '[patchconstantfunc(...)]'"
            );
            ok = false;
        }
        else if(!pipeline){
            MVector<MethodDecl*> overloads(m_arena);
            m_symbols.collectFreeFunctionOverloads(method.patchConstantFunc, overloads);
            const MethodDecl* pcFn = nullptr;
            for(const MethodDecl* fn : overloads){
                if(fn && !fn->isExtern && fn->hasBody){
                    pcFn = fn;
                    break;
                }
            }
            if(!pcFn){
                reportError(errors, errorSpan, "'[patchconstantfunc(\"...\")]' must name a defined free function");
                ok = false;
            }
            else if(SymbolTable::IsShaderEntrypoint(*pcFn)){
                reportError(errors, errorSpan, "'[patchconstantfunc(\"...\")]' cannot name another '[shader(...)]' entrypoint");
                ok = false;
            }
            else{
                const TypeRef* retUnw = pcFn->returnType ? m_symbols.unwrapTypeAlias(pcFn->returnType) : nullptr;
                const MStringView retBase = retUnw ? m_symbols.resolveBaseTypeName(retUnw->name) : MStringView{};
                if(retBase.empty() || retBase == "void"){
                    reportError(errors, errorSpan, "'[patchconstantfunc(\"...\")]' function must return a non-void patch constant struct");
                    ok = false;
                }
            }
        }
    }
    else if(stageName == "domain"){
    }
    else if(stageName == "mesh"){
        if(!pipeline && method.outputTopology.empty()){
            reportError(errors, errorSpan, "'mesh' stage failed to deduce output topology from 'OutputIndices'");
            ok = false;
        }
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
    const ParamDecl& param,
    const SourceSpan errorSpan,
    MVector<ParseError>& errors
)const{
    b8 ok = true;
    const b8 isPatchConstFn = (GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(pipeline) == &stageMethod);
    const MStringView stageName = isPatchConstFn ? MStringView{} : stageMethod.name;
    if((param.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u){
        if(stageName != "fragment"){
            reportError(errors, errorSpan, "'[perprimitive]' is only valid on 'fragment' stage input parameters");
            ok = false;
        }
        else if(param.mode != ParamPassingMode::In){
            reportError(errors, errorSpan, "'[perprimitive]' parameter must use 'in' passing mode");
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
    if(!__hidden_adhd_type_checker_decl::ValidateTessGeomStageIoParam(param, stageName, isPatchConstFn, &pipeline, &stageMethod, m_symbols, m_arena, errors, errorSpan))
        ok = false;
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

    if(fsMethod && fsMethod->returnSemantic == "SV_Target0" && fsMethod->returnType){
        const TypeRef* retUnw = m_symbols.unwrapTypeAlias(fsMethod->returnType);
        const MStringView retBase = retUnw ? m_symbols.resolveBaseTypeName(retUnw->name) : MStringView{};
        if(retBase == "f32x4"){
            reportError(errors, fsMethod->span, "'[return_semantic(\"SV_Target0\")]' is prohibited on a 'fragment' stage returning 'f32x4'; 'SV_Target0' is decided automatically");
            ok = false;
        }
    }

    if(!vsMethod)
        return ok;

    const Span<const TemplateParamDecl> pipeTmplParams(pipeline.templateParams.data(), pipeline.templateParams.size());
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
        if(pipeline.templateParams.empty())
            cls->isGpuStageIo = true;
        return eff;
    };

    if(pipeline.templateParams.empty()
        && !vsMethod->params.empty() && vsMethod->params[0].type && vsMethod->params[0].mode == ParamPassingMode::In
        && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *vsMethod, 0u, vsMethod->params[0], m_symbols)
        && vsMethod->params[0].shaderSemantic.empty())
    {
        const TypeRef* inUnw = m_symbols.unwrapTypeAlias(vsMethod->params[0].type);
        const MStringView inBase = inUnw ? m_symbols.resolveBaseTypeName(inUnw->name) : MStringView{};
        if(ClassDecl* inCls = m_symbols.findClass(inBase); inCls && !inCls->isExtern && !inCls->isGpuPipeline)
            inCls->isGpuStageIo = true;
    }

    const TypeRef* activeOutputType = ensureStageIoClass(vsMethod->returnType, "'vertex' stage in '[gpu_pipeline]' must return a stage output class", vsMethod->span);
    MStringView activeOutputStageName = "vertex";

    if(hsMethod && dsMethod){
        u32 pcMatchCount = 0u;
        const MethodDecl* patchConstMethod = __hidden_adhd_type_checker_decl::FindAutoPipelinePatchConstantMethod(pipeline, dsMethod, m_symbols, pcMatchCount);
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
            const auto domStatus = __hidden_adhd_type_checker_decl::TryDeduceTessDomainFromType(*patchConstMethod->returnType, m_symbols, deducedDomain, domainErr);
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
            reportError(errors, hsMethod->span, "'hull' stage in '[gpu_pipeline]' requires exactly one 'in InputPatch<VertexOut, N>' parameter");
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
            reportError(errors, dsMethod->span, "'domain' stage in '[gpu_pipeline]' requires exactly one 'in OutputPatch<HullOut, N>' parameter");
            ok = false;
        }
        else{
            if(hullOutputType && !comparator.areEquivalent(hullOutputType, dsPatchType->templateArgs[0].type)){
                reportError(errors, dsMethod->span, "'domain' stage 'OutputPatch' element type must match 'hull' stage output class");
                ok = false;
            }
            u64 outPatchCp = 0u;
            u64 hullOutCpAttr = 0u;
            if(!hsMethod->outputControlPointsText.empty()
                && !__hidden_adhd_type_checker_decl::IsAttributeTextTemplateParam(hsMethod->outputControlPointsText, !pipeline.templateParams.empty() ? &pipeline : nullptr, hsMethod)
                && IsAsciiDigit(hsMethod->outputControlPointsText[0])
                && LiteralDecoder::TryParseUnsignedIntegerLiteral(hsMethod->outputControlPointsText, hullOutCpAttr)
                && __hidden_adhd_type_checker_decl::TryEvaluatePatchOrArrayCount(*dsPatchType, m_symbols, outPatchCp)
                && outPatchCp != hullOutCpAttr)
            {
                reportError(errors, dsMethod->span, "'domain' stage 'OutputPatch' control-point count must match 'hull' '[outputcontrolpoints(N)]'");
                ok = false;
            }
            else if(!hsMethod->outputControlPointsText.empty() && !IsAsciiDigit(hsMethod->outputControlPointsText[0])){
                if(const Stmt* gc = m_symbols.findGlobalConstant(hsMethod->outputControlPointsText); gc && gc->expr){
                    i64 evalCp = 0;
                    if(TryEvaluateExprConstant(gc->expr, m_symbols, 0u, nullptr, evalCp) && evalCp > 0
                        && __hidden_adhd_type_checker_decl::TryEvaluatePatchOrArrayCount(*dsPatchType, m_symbols, outPatchCp)
                        && outPatchCp != static_cast<u64>(evalCp))
                    {
                        reportError(errors, dsMethod->span, "'domain' stage 'OutputPatch' control-point count must match 'hull' '[outputcontrolpoints(N)]'");
                        ok = false;
                    }
                }
            }
        }
        if(patchConstType && patchConstParamCount != 1u){
            reportError(errors, dsMethod->span, "'domain' stage in '[gpu_pipeline]' must accept an 'in' parameter matching the return class of 'patchconstantfunc'");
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
        if(mutGsMethod && !__hidden_adhd_type_checker_decl::DeduceGeometryStageInputPrimitive(*mutGsMethod, &pipeline, m_symbols, m_arena, &errors)){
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
                reportError(errors, gsMethod->span, "'geometry' stage in '[gpu_pipeline]' requires one geometry input array parameter ('in Array<T, N>' with N in {1, 2, 3, 4, 6})");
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

    if(fsMethod && activeOutputType){
        const TypeRef* fsInUnw = (!fsMethod->params.empty() && fsMethod->params[0].type) ? m_symbols.unwrapTypeAlias(fsMethod->params[0].type) : nullptr;
        const TypeRef* fsInEff = fsInUnw ? fsInUnw : (!fsMethod->params.empty() ? fsMethod->params[0].type : nullptr);
        if(fsMethod->params.empty() || fsMethod->params[0].mode != ParamPassingMode::In || !fsInEff
            || !comparator.areEquivalent(activeOutputType, fsInEff))
        {
            MString msg(m_arena);
            msg.append("'fragment' stage first parameter must match the 'in' output class from '").append(activeOutputStageName).push_back('\'');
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
            if(!__hidden_adhd_type_checker_decl::ValidateNoPerPrimitiveSemanticsInVertexStruct(*meshVertType, m_symbols, m_arena, visitedVerts, errors, msMethod->span))
                ok = false;
        }
        if(meshVertDependent){
            if(fsMethod){
                if(fsMethod->params.empty() || fsMethod->params[0].mode != ParamPassingMode::In || !fsMethod->params[0].type
                    || !TypeComparator(m_symbols).areEquivalent(meshVertType, fsMethod->params[0].type)){
                    reportError(errors, fsMethod->span, "'fragment' stage first parameter must match 'OutputVertices' vertex class of 'mesh'");
                    ok = false;
                }
            }
        }
        else{
            ClassDecl* meshVertCls = meshVertType ? m_symbols.findClass(m_symbols.resolveBaseTypeName(meshVertType->name)) : nullptr;
            if(meshVertCls && !meshVertCls->isExtern && !meshVertCls->isGpuPipeline){
                if(pipeline.templateParams.empty())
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

        const b8 meshPrimDependent = meshPrimType && __hidden_adhd_type_checker_decl::TypeRefDependsOnTemplateParams(*meshPrimType, pipeTmplParams);
        if(meshPrimType && !meshPrimDependent){
            ClassDecl* meshPrimCls = m_symbols.findClass(m_symbols.resolveBaseTypeName(meshPrimType->name));
            if(meshPrimCls && !meshPrimCls->isExtern && !meshPrimCls->isGpuPipeline && pipeline.templateParams.empty())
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

    if(pipeline.templateParams.empty() && fsMethod){
        if(!fsMethod->params.empty() && fsMethod->params[0].type && fsMethod->params[0].mode == ParamPassingMode::In
            && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *fsMethod, 0u, fsMethod->params[0], m_symbols)
            && fsMethod->params[0].shaderSemantic.empty()){
            const TypeRef* fsInUnwrapped = m_symbols.unwrapTypeAlias(fsMethod->params[0].type);
            const MStringView fsInBase = fsInUnwrapped ? m_symbols.resolveBaseTypeName(fsInUnwrapped->name) : MStringView{};
            if(ClassDecl* fsInCls = m_symbols.findClass(fsInBase); fsInCls && !fsInCls->isExtern && !fsInCls->isGpuPipeline)
                fsInCls->isGpuStageIo = true;
        }
        for(const ParamDecl* pp : fsPerPrimParams){
            if(!pp || !pp->type)
                continue;
            const TypeRef* ppUnwrapped = m_symbols.unwrapTypeAlias(pp->type);
            const MStringView ppBase = ppUnwrapped ? m_symbols.resolveBaseTypeName(ppUnwrapped->name) : MStringView{};
            if(ClassDecl* ppCls = m_symbols.findClass(ppBase); ppCls && !ppCls->isExtern && !ppCls->isGpuPipeline)
                ppCls->isGpuStageIo = true;
        }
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
            reportError(errors, msMethod->span, "'mesh' stage in '[gpu_pipeline]' with 'amplification' must accept an 'in' payload parameter matching the payload type passed to 'DispatchMesh'");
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
    const GpuPipelineStateDesc& ps = pipeline.pipelineState;

    const b8 hasVertex = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "vertex") != nullptr;
    const b8 hasFragment = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "fragment") != nullptr;
    const b8 hasMesh = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "mesh") != nullptr;
    const b8 hasRayGen = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "raygeneration") != nullptr;
    const b8 hasClosestHit = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "closesthit") != nullptr;
    const b8 hasAnyHit = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "anyhit") != nullptr;
    const b8 hasIntersection = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "intersection") != nullptr;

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
            if(ps.patchControlPoints > 0u){
                reportError(errors, pipeline.span, "'patch_control_points' is not allowed on a meshlet '[gpu_pipeline]'");
                ok = false;
            }
        }
        if(ps.primitiveType == "PatchList"){
            if(ps.patchControlPoints == 0u || ps.patchControlPoints > 32u){
                reportError(errors, pipeline.span, "'[topology(\"PatchList\", patch_control_points = N)]' requires 1 <= N <= 32");
                ok = false;
            }
        }
        else if(ps.patchControlPoints > 0u){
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
        if(ps.maxRecursionDepth == 0u){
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
            if(!hg.hasClosestHit && !hg.hasAnyHit && !hg.hasIntersection){
                reportError(errors, hg.span, "'[ray_hit_group]' must enable at least one of 'closest_hit', 'any_hit', or 'intersection'");
                ok = false;
            }
            if(hg.hasClosestHit && !hasClosestHit){
                reportError(errors, hg.span, "'[ray_hit_group]' enables 'closest_hit' but pipeline has no 'closesthit' stage");
                ok = false;
            }
            if(hg.hasAnyHit && !hasAnyHit){
                reportError(errors, hg.span, "'[ray_hit_group]' enables 'any_hit' but pipeline has no 'anyhit' stage");
                ok = false;
            }
            if(hg.hasIntersection && !hasIntersection){
                reportError(errors, hg.span, "'[ray_hit_group]' enables 'intersection' but pipeline has no 'intersection' stage");
                ok = false;
            }
            hg.isProcedural = hg.hasIntersection;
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
            if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(eff, m_symbols, GpuDataLayoutKind::Scalar, pSize, pAlign))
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

        static constexpr Array<MStringView, 4u> s_PayloadStages = {{
            "closesthit", "anyhit", "miss", "callable"
        }};
        for(const MStringView stageName : s_PayloadStages){
            const MethodDecl* stage = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, stageName);
            if(!stage)
                continue;
            const TypeRef* payloadType = nullptr;
            for(usize pi = 0u; pi < stage->params.size(); ++pi){
                const ParamDecl& p = stage->params[pi];
                if(!p.type)
                    continue;
                const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(p.type);
                const TypeRef& eff = unwrapped ? *unwrapped : *p.type;
                const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
                if((stageName == "closesthit" || stageName == "anyhit")
                    && (baseName == "BuiltInTriangleIntersectionAttributes"
                        || (pi == 1u && p.mode == ParamPassingMode::In && !BuiltinTypeSemantics::IsGpuHandleType(baseName) && m_symbols.findClass(baseName) != nullptr)))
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
        }

        static constexpr Array<MStringView, 6u> s_RtStages = {{
            "raygeneration", "closesthit", "anyhit", "miss", "intersection", "callable"
        }};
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
        for(const MStringView rtStageName : s_RtStages){
            const MethodDecl* st = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, rtStageName);
            if(st && st->hasBody && visited.insert(st).second){
                for(const Stmt* s : st->body)
                    walkStmt(walkStmt, walkExpr, s);
            }
        }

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

