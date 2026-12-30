// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "callable_template_deduction.h"
#include "const_eval.h"
#include "type_comparator.h"
#include "type_resolver.h"

#include <core/metascript/adhd/ast/ast_clone.h>
#include <core/metascript/adhd/ast/builtin_type_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void CallableTemplateDeduction::deduce(
    const ClassDecl* ownerClass,
    const MethodDecl* enclosingMethod,
    const MethodDecl& targetCallable,
    const Span<const Expr* const> arguments,
    const Span<const ScopedVarInfo> scope,
    MVector<TypeArg>& outDeducedArgs
)const{
    outDeducedArgs.clear();
    outDeducedArgs.reserve(targetCallable.templateParams.size());
    for(const TemplateParamDecl& tp : targetCallable.templateParams){
        TypeArg dArg;
        if(!tp.constValueType){
            for(usize k = 0u; k < arguments.size() && k < targetCallable.params.size(); ++k){
                const Expr* arg = arguments[k];
                const TypeRef* pType = targetCallable.params[k].type;
                if(!arg || !pType)
                    continue;
                if(pType->name == tp.name && pType->templateArgs.empty()){
                    const TypeRef* argRef = nullptr;
                    const MStringView argBase = m_checker.inferExprBaseType(ownerClass, enclosingMethod, *arg, scope, &argRef);
                    if(argRef){
                        dArg.type = CloneTypeRef(m_checker.m_arena, argRef);
                        break;
                    }
                    if(!argBase.empty()){
                        TypeRef* synth = AllocateAstNode<TypeRef>(m_checker.m_arena);
                        synth->name = argBase;
                        dArg.type = synth;
                        break;
                    }
                }
                else if(!pType->templateArgs.empty()){
                    const TypeRef* argRef = m_checker.inferExprTypeRef(ownerClass, enclosingMethod, *arg, scope);
                    if(const TypeRef* sub = TypeResolver(m_checker.m_symbols).deduceTemplateParamTypeRef(pType, argRef, tp.name)){
                        dArg.type = CloneTypeRef(m_checker.m_arena, sub);
                        break;
                    }
                }
            }
        }
        outDeducedArgs.push_back(dArg);
    }
}

Expected<MVector<TypeArg>, MStringView> CallableTemplateDeduction::deduceGpuTargetArgs(
    const ClassDecl* const ownerClass,
    const MethodDecl* const enclosingMethod,
    const Span<const TemplateParamDecl> tmplParams,
    const Span<const TypeRef* const> paramTypes,
    const Span<const Expr* const> arguments,
    const Span<const ScopedVarInfo> scope
)const{
    MVector<TypeArg> deducedArgs(m_checker.m_arena);
    deducedArgs.resize(tmplParams.size());

    const TypeComparator comparator(m_checker.m_symbols);
    const auto findTmplIndex = [&](const MStringView name)noexcept -> isize{
        for(usize i = 0u; i < tmplParams.size(); ++i){
            if(tmplParams[i].name == name)
                return static_cast<isize>(i);
        }
        return -1;
    };

    const auto recordDeducedType = [&](const usize idx, const TypeRef* const rawType) -> Expected<void, MStringView>{
        if(!rawType)
            return {};
        TypeRef* cloned = CloneTypeRef(m_checker.m_arena, rawType);
        if(!cloned)
            return MakeUnexpected(MStringView("templated '[gpu_kernel]' or '[gpu_pipeline]' requires explicit template arguments"));
        cloned->refMode = ParamPassingMode::None;
        if(!deducedArgs[idx].type){
            deducedArgs[idx].type = cloned;
            return {};
        }
        if(!comparator.areEquivalent(deducedArgs[idx].type, cloned)){
            return MakeUnexpected(MStringView("conflicting deduced type arguments at GPU call site; specify explicit '<...>'"));
        }
        return {};
    };

    const auto recordDeducedConst = [&](const usize idx, const Expr* const constExpr) -> Expected<void, MStringView>{
        if(!constExpr)
            return {};
        Expr* cloned = CloneExprAst(m_checker.m_arena, *constExpr);
        if(!cloned)
            return MakeUnexpected(MStringView("templated '[gpu_kernel]' or '[gpu_pipeline]' requires explicit template arguments"));
        if(!deducedArgs[idx].constantExpr){
            deducedArgs[idx].constantExpr = cloned;
            return {};
        }
        i64 vPrev = 0;
        i64 vNew = 0;
        if(TryEvaluateExprConstant(deducedArgs[idx].constantExpr, m_checker.m_symbols, 0u, nullptr, vPrev)
            && TryEvaluateExprConstant(cloned, m_checker.m_symbols, 0u, nullptr, vNew)){
            if(vPrev != vNew){
                return MakeUnexpected(MStringView("conflicting deduced constant template arguments at GPU call site; specify explicit '<...>'"));
            }
            return {};
        }
        TypeArg taPrev;
        taPrev.constantExpr = deducedArgs[idx].constantExpr;
        TypeArg taNew;
        taNew.constantExpr = cloned;
        if(!AreConstantTemplateArgsEquivalent(taPrev, taNew, m_checker.m_symbols)){
            return MakeUnexpected(MStringView("conflicting deduced constant template arguments at GPU call site; specify explicit '<...>'"));
        }
        return {};
    };

    const auto matchConstArg = [&](const TypeArg& pArg, const TypeArg& aArg) -> Expected<void, MStringView>{
        MStringView constParamName;
        if(pArg.constantExpr && pArg.constantExpr->kind == ExprKind::Identifier)
            constParamName = pArg.constantExpr->text;
        else if(pArg.type && pArg.type->templateArgs.empty() && pArg.type->refMode == ParamPassingMode::None)
            constParamName = pArg.type->name;
        if(constParamName.empty())
            return {};
        const isize idx = findTmplIndex(constParamName);
        if(idx < 0 || !tmplParams[static_cast<usize>(idx)].constValueType)
            return {};
        if(aArg.constantExpr)
            return recordDeducedConst(static_cast<usize>(idx), aArg.constantExpr);
        if(aArg.type && aArg.type->templateArgs.empty() && aArg.type->refMode == ParamPassingMode::None){
            Expr identExpr(m_checker.m_arena);
            identExpr.kind = ExprKind::Identifier;
            identExpr.text = aArg.type->name;
            identExpr.span = aArg.type->span;
            return recordDeducedConst(static_cast<usize>(idx), &identExpr);
        }
        return {};
    };

    const auto matchType = [&](const auto& self, const TypeRef* const pType, const TypeRef* const aType, const u32 depth) -> Expected<void, MStringView>{
        if(!pType || !aType || depth > 8u)
            return {};
        const TypeRef* const up = m_checker.m_symbols.unwrapTypeAlias(pType);
        const TypeRef* const ua = m_checker.m_symbols.unwrapTypeAlias(aType);
        if(!up || !ua)
            return {};

        if(up->templateArgs.empty() && !up->isFuncType){
            const isize idx = findTmplIndex(up->name);
            if(idx >= 0 && !tmplParams[static_cast<usize>(idx)].constValueType)
                return recordDeducedType(static_cast<usize>(idx), ua);
        }

        const MStringView upBase = m_checker.m_symbols.resolveBaseTypeName(up->name);
        const MStringView uaBase = m_checker.m_symbols.resolveBaseTypeName(ua->name);
        const GpuHandleKind::Enum upHandle = BuiltinTypeSemantics::ClassifyGpuHandleType(upBase);
        const GpuHandleKind::Enum uaHandle = BuiltinTypeSemantics::ClassifyGpuHandleType(uaBase);

        if((upHandle == GpuHandleKind::Span || upHandle == GpuHandleKind::Buffer) && !up->templateArgs.empty()){
            const b8 compatibleSeq = (
                uaHandle == GpuHandleKind::Span
                || uaHandle == GpuHandleKind::Buffer
                || BuiltinTypeSemantics::IsGpuDualSpanTypeName(uaBase)
                || BuiltinTypeSemantics::IsGpuDualBufferTypeName(uaBase)
                || BuiltinTypeSemantics::IsGpuOwnedDualBufferTypeName(uaBase)
                || uaBase == "Vector"
                || uaBase == "Span"
                || uaBase == "FixedVector"
                || uaBase == "Array"
            );
            if(compatibleSeq && !ua->templateArgs.empty())
                return self(self, up->templateArgs[0].type, ua->templateArgs[0].type, depth + 1u);
        }

        if(upHandle == GpuHandleKind::Ptr && !up->templateArgs.empty()){
            if((uaHandle == GpuHandleKind::Ptr || BuiltinTypeSemantics::IsGpuCpuPtrTypeName(uaBase)
                    || uaBase == "Vector" || uaBase == "Span" || uaBase == "FixedVector" || uaBase == "Array")
                && !ua->templateArgs.empty())
                return self(self, up->templateArgs[0].type, ua->templateArgs[0].type, depth + 1u);
        }

        if(upHandle == GpuHandleKind::Constant && !up->templateArgs.empty()){
            if(uaHandle == GpuHandleKind::Constant && !ua->templateArgs.empty())
                return self(self, up->templateArgs[0].type, ua->templateArgs[0].type, depth + 1u);
            return self(self, up->templateArgs[0].type, ua, depth + 1u);
        }

        if(upHandle != GpuHandleKind::None && !up->templateArgs.empty() && !ua->templateArgs.empty()){
            const b8 textureMatch =
                BuiltinTypeSemantics::MatchesGpuOwnedDualTextureType(upHandle, uaBase)
                || BuiltinTypeSemantics::MatchesGpuCpuTextureType(upHandle, uaBase)
                || (upHandle == GpuHandleKind::TextureCube && BuiltinTypeSemantics::IsGpuDualTextureCubeTypeName(uaBase))
                || BuiltinTypeSemantics::IsGpuTextureReadWriteCompatible(upHandle, uaHandle);
            if(textureMatch)
                return self(self, up->templateArgs[0].type, ua->templateArgs[0].type, depth + 1u);
        }

        if(upBase == uaBase && up->templateArgs.size() == ua->templateArgs.size()){
            for(usize k = 0u; k < up->templateArgs.size(); ++k){
                if(const auto matched = matchConstArg(up->templateArgs[k], ua->templateArgs[k]); !matched)
                    return matched;
                if(up->templateArgs[k].type && ua->templateArgs[k].type){
                    if(const auto matched = self(self, up->templateArgs[k].type, ua->templateArgs[k].type, depth + 1u); !matched)
                        return matched;
                }
            }
        }
        return {};
    };

    const usize pairCount = (paramTypes.size() < arguments.size()) ? paramTypes.size() : arguments.size();
    for(usize pi = 0u; pi < pairCount; ++pi){
        const Expr* const arg = arguments[pi];
        const TypeRef* const pType = paramTypes[pi];
        if(!arg || !pType)
            continue;
        const TypeRef* argRef = m_checker.inferExprTypeRef(ownerClass, enclosingMethod, *arg, scope);
        if(!argRef){
            const MStringView argBase = m_checker.inferExprBaseType(ownerClass, enclosingMethod, *arg, scope, &argRef);
            if(!argRef && !argBase.empty()){
                TypeRef* synth = AllocateAstNode<TypeRef>(m_checker.m_arena);
                synth->name = argBase;
                argRef = synth;
            }
        }
        if(const auto matched = matchType(matchType, pType, argRef, 0u); !matched)
            return MakeUnexpected(matched.error());
    }

    for(usize ti = 0u; ti < tmplParams.size(); ++ti){
        const b8 missing = tmplParams[ti].constValueType
            ? (deducedArgs[ti].constantExpr == nullptr)
            : (deducedArgs[ti].type == nullptr);
        if(missing){
            return MakeUnexpected(MStringView("could not deduce all template arguments for templated '[gpu_kernel]' or '[gpu_pipeline]' at call site; specify explicit '<...>'"));
        }
    }
    return deducedArgs;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

