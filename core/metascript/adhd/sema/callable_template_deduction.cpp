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

b8 CallableTemplateDeduction::deduceGpuTargetArgs(
    const ClassDecl* const ownerClass,
    const MethodDecl* const enclosingMethod,
    const Span<const TemplateParamDecl> tmplParams,
    const Span<const TypeRef* const> paramTypes,
    const Span<const Expr* const> arguments,
    const Span<const ScopedVarInfo> scope,
    MVector<TypeArg>& outDeducedArgs,
    MStringView& outErrorMsg
)const{
    outDeducedArgs.clear();
    outDeducedArgs.resize(tmplParams.size());
    outErrorMsg = {};

    const TypeComparator comparator(m_checker.m_symbols);
    const auto findTmplIndex = [&](const MStringView name)noexcept -> isize{
        for(usize i = 0u; i < tmplParams.size(); ++i){
            if(tmplParams[i].name == name)
                return static_cast<isize>(i);
        }
        return -1;
    };

    const auto recordDeducedType = [&](const usize idx, const TypeRef* const rawType) -> b8{
        if(!rawType)
            return true;
        TypeRef* cloned = CloneTypeRef(m_checker.m_arena, rawType);
        if(!cloned)
            return false;
        cloned->refMode = ParamPassingMode::None;
        if(!outDeducedArgs[idx].type){
            outDeducedArgs[idx].type = cloned;
            return true;
        }
        if(!comparator.areEquivalent(outDeducedArgs[idx].type, cloned)){
            outErrorMsg = "conflicting deduced type arguments at GPU call site; specify explicit '<...>'";
            return false;
        }
        return true;
    };

    const auto recordDeducedConst = [&](const usize idx, const Expr* const constExpr) -> b8{
        if(!constExpr)
            return true;
        Expr* cloned = CloneExprAst(m_checker.m_arena, *constExpr);
        if(!cloned)
            return false;
        if(!outDeducedArgs[idx].constantExpr){
            outDeducedArgs[idx].constantExpr = cloned;
            return true;
        }
        i64 vPrev = 0;
        i64 vNew = 0;
        if(TryEvaluateExprConstant(outDeducedArgs[idx].constantExpr, m_checker.m_symbols, 0u, nullptr, vPrev)
            && TryEvaluateExprConstant(cloned, m_checker.m_symbols, 0u, nullptr, vNew)){
            if(vPrev != vNew){
                outErrorMsg = "conflicting deduced constant template arguments at GPU call site; specify explicit '<...>'";
                return false;
            }
            return true;
        }
        TypeArg taPrev;
        taPrev.constantExpr = outDeducedArgs[idx].constantExpr;
        TypeArg taNew;
        taNew.constantExpr = cloned;
        if(!AreConstantTemplateArgsEquivalent(taPrev, taNew, m_checker.m_symbols)){
            outErrorMsg = "conflicting deduced constant template arguments at GPU call site; specify explicit '<...>'";
            return false;
        }
        return true;
    };

    const auto matchConstArg = [&](const TypeArg& pArg, const TypeArg& aArg) -> b8{
        MStringView constParamName;
        if(pArg.constantExpr && pArg.constantExpr->kind == ExprKind::Identifier)
            constParamName = pArg.constantExpr->text;
        else if(pArg.type && pArg.type->templateArgs.empty() && pArg.type->refMode == ParamPassingMode::None)
            constParamName = pArg.type->name;
        if(constParamName.empty())
            return true;
        const isize idx = findTmplIndex(constParamName);
        if(idx < 0 || !tmplParams[static_cast<usize>(idx)].constValueType)
            return true;
        if(aArg.constantExpr)
            return recordDeducedConst(static_cast<usize>(idx), aArg.constantExpr);
        if(aArg.type && aArg.type->templateArgs.empty() && aArg.type->refMode == ParamPassingMode::None){
            Expr identExpr(m_checker.m_arena);
            identExpr.kind = ExprKind::Identifier;
            identExpr.text = aArg.type->name;
            identExpr.span = aArg.type->span;
            return recordDeducedConst(static_cast<usize>(idx), &identExpr);
        }
        return true;
    };

    const auto matchType = [&](const auto& self, const TypeRef* const pType, const TypeRef* const aType, const u32 depth) -> b8{
        if(!pType || !aType || depth > 8u)
            return true;
        const TypeRef* const up = m_checker.m_symbols.unwrapTypeAlias(pType);
        const TypeRef* const ua = m_checker.m_symbols.unwrapTypeAlias(aType);
        if(!up || !ua)
            return true;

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

        if((upBase == "GpuPtr" || upHandle == GpuHandleKind::Ptr) && !up->templateArgs.empty()){
            if((uaBase == "GpuPtr" || uaHandle == GpuHandleKind::Ptr || BuiltinTypeSemantics::IsGpuCpuPtrTypeName(uaBase)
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
                if(!matchConstArg(up->templateArgs[k], ua->templateArgs[k]))
                    return false;
                if(up->templateArgs[k].type && ua->templateArgs[k].type){
                    if(!self(self, up->templateArgs[k].type, ua->templateArgs[k].type, depth + 1u))
                        return false;
                }
            }
        }
        return true;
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
        if(!matchType(matchType, pType, argRef, 0u))
            return false;
    }

    for(usize ti = 0u; ti < tmplParams.size(); ++ti){
        const b8 missing = tmplParams[ti].constValueType
            ? (outDeducedArgs[ti].constantExpr == nullptr)
            : (outDeducedArgs[ti].type == nullptr);
        if(missing){
            outErrorMsg = "could not deduce all template arguments for templated '[gpu_kernel]' or '[gpu_pipeline]' at call site; specify explicit '<...>'";
            return false;
        }
    }
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

