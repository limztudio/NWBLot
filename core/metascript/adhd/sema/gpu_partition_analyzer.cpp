// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "gpu_partition_analyzer.h"
#include "const_eval.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_utils.h"
#include "../material_metadata.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>
#include <global/algorithm.h>
#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_gpu_partition{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsMeshStageOutputType(const MStringView baseName)noexcept{
    return baseName == "OutputVertices" || baseName == "OutputIndices" || baseName == "OutputPrimitives";
}

[[nodiscard]] b8 IsTessPatchType(const MStringView baseName)noexcept{
    return baseName == "InputPatch" || baseName == "OutputPatch";
}

[[nodiscard]] b8 IsGeometryStreamType(const MStringView baseName)noexcept{
    return baseName == "PointStream" || baseName == "LineStream" || baseName == "TriangleStream";
}

[[nodiscard]] b8 IsShaderGlobalDecl(const ShaderGlobalDecl* const sg)noexcept{
    return sg != nullptr && !sg->isImported;
}

[[nodiscard]] u32 LookupWaveIntrinsicCapabilities(const MStringView fnName)noexcept{
    if(fnName == "WaveIsFirstLane" || fnName == "WaveGetLaneIndex" || fnName == "WaveGetLaneCount")
        return ShaderCapabilityBit::SpvGroupNonUniform;
    if(fnName == "WavePrefixCountBits" || fnName == "WaveActiveCountBits" || fnName == "WaveActiveBallot" || fnName == "WaveReadLaneFirst")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformBallot;
    if(fnName == "WaveActiveSum" || fnName == "WaveActiveMin" || fnName == "WaveActiveMax"
        || fnName == "WaveActiveBitOr" || fnName == "WaveActiveBitAnd"
        || fnName == "WaveActiveBitXor" || fnName == "WaveActiveProduct"
        || fnName == "WavePrefixSum" || fnName == "WavePrefixProduct")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformArithmetic;
    if(fnName == "WaveActiveAllTrue" || fnName == "WaveActiveAnyTrue")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformVote;
    if(fnName == "WaveReadLaneAt")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformShuffle;
    if(fnName == "QuadReadAcrossX" || fnName == "QuadReadAcrossY" || fnName == "QuadReadAcrossDiagonal" || fnName == "QuadReadLaneAt")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformQuad;
    return ShaderCapabilityBit::None;
}

[[nodiscard]] u32 LookupRayTracingIntrinsicCapabilities(const Expr& expr)noexcept{
    if(expr.kind != ExprKind::Call || !expr.isBuiltinCall || !expr.lhs)
        return ShaderCapabilityBit::None;
    if(expr.lhs->kind == ExprKind::Identifier){
        const MStringView fnName = expr.lhs->text;
        if(fnName == "ReorderThread")
            return ShaderCapabilityBit::SpvRayTracingKHR | ShaderCapabilityBit::SpvShaderInvocationReorderEXT;
        if(fnName == "TraceRay"
            || fnName == "ReportHit"
            || fnName == "IgnoreHit"
            || fnName == "AcceptHitAndEndSearch"
            || fnName == "CallShader"
            || fnName == "DispatchRaysIndex"
            || fnName == "DispatchRaysDimensions"
            || fnName == "WorldRayOrigin"
            || fnName == "WorldRayDirection"
            || fnName == "ObjectRayOrigin"
            || fnName == "ObjectRayDirection"
            || fnName == "RayTMin"
            || fnName == "RayTCurrent"
            || fnName == "InstanceIndex"
            || fnName == "InstanceID"
            || fnName == "GeometryIndex"
            || fnName == "PrimitiveIndex"
            || fnName == "HitKind"
            || fnName == "RayFlags"
            || fnName == "ObjectToWorld3x4"
            || fnName == "WorldToObject3x4"
        )
            return ShaderCapabilityBit::SpvRayTracingKHR;
        return ShaderCapabilityBit::None;
    }
    if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u && expr.lhs->scopeChain[0] == "HitObject"){
        const MStringView memberName = expr.lhs->scopeChain[1];
        if(memberName == "MakeNop" || memberName == "MakeMiss" || memberName == "TraceRay" || memberName == "Invoke")
            return ShaderCapabilityBit::SpvRayTracingKHR | ShaderCapabilityBit::SpvShaderInvocationReorderEXT;
    }
    return ShaderCapabilityBit::None;
}

[[nodiscard]] u32 LookupShaderStageRequirements(const Expr& expr, const SymbolTable& symbols)noexcept{
    if(expr.kind != ExprKind::Call || !expr.lhs)
        return ShaderStageRequirementBit::None;
    constexpr auto DisallowAllExcept = [](const u32 allowedStages)noexcept -> u32{
        return ShaderStageRequirementBit::AllStages & ~allowedStages;
    };
    if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
        const TypeRef* recvUnw = symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
        const TypeRef& recvEff = recvUnw ? *recvUnw : *expr.lhs->lhs->cachedTypeRef;
        const MStringView recvBase = symbols.resolveBaseTypeName(recvEff.name);
        if(IsGeometryStreamType(recvBase) && (expr.lhs->text == "Append" || expr.lhs->text == "RestartStrip"))
            return DisallowAllExcept(ShaderStageRequirementBit::Geometry);
    }
    if(!expr.isBuiltinCall)
        return ShaderStageRequirementBit::None;
    if(expr.lhs->kind == ExprKind::Identifier){
        const MStringView fnName = expr.lhs->text;
        if(fnName == "TraceRay")
            return DisallowAllExcept(ShaderStageRequirementBit::RayGen | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Miss);
        if(fnName == "CallShader")
            return DisallowAllExcept(ShaderStageRequirementBit::RayGen | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Miss | ShaderStageRequirementBit::Callable);
        if(fnName == "ReportHit")
            return DisallowAllExcept(ShaderStageRequirementBit::Intersection);
        if(fnName == "IgnoreHit" || fnName == "AcceptHitAndEndSearch")
            return DisallowAllExcept(ShaderStageRequirementBit::AnyHit);
        if(fnName == "DispatchRaysIndex" || fnName == "DispatchRaysDimensions")
            return ShaderStageRequirementBit::NonRayTracing;
        if(fnName == "WorldRayOrigin" || fnName == "WorldRayDirection" || fnName == "RayTMin" || fnName == "RayTCurrent" || fnName == "RayFlags")
            return DisallowAllExcept(ShaderStageRequirementBit::AnyHit | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Miss | ShaderStageRequirementBit::Intersection);
        if(fnName == "ObjectRayOrigin"
            || fnName == "ObjectRayDirection"
            || fnName == "InstanceIndex"
            || fnName == "InstanceID"
            || fnName == "GeometryIndex"
            || fnName == "PrimitiveIndex"
            || fnName == "ObjectToWorld3x4"
            || fnName == "WorldToObject3x4"
        )
            return DisallowAllExcept(ShaderStageRequirementBit::AnyHit | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Intersection);
        if(fnName == "HitKind")
            return DisallowAllExcept(ShaderStageRequirementBit::AnyHit | ShaderStageRequirementBit::ClosestHit);
        if(fnName == "ReorderThread")
            return DisallowAllExcept(ShaderStageRequirementBit::RayGen);
        if(fnName == "SetMeshOutputCounts")
            return DisallowAllExcept(ShaderStageRequirementBit::Mesh);
        if(fnName == "DispatchMesh")
            return DisallowAllExcept(ShaderStageRequirementBit::Amplification);
        return ShaderStageRequirementBit::None;
    }
    if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u && expr.lhs->scopeChain[0] == "HitObject"){
        const MStringView memberName = expr.lhs->scopeChain[1];
        if(memberName == "MakeNop" || memberName == "MakeMiss" || memberName == "TraceRay" || memberName == "Invoke")
            return DisallowAllExcept(ShaderStageRequirementBit::RayGen);
    }
    return ShaderStageRequirementBit::None;
}

[[nodiscard]] u32 LookupAtomicCapabilities(const Expr& expr, const SymbolTable& symbols)noexcept{
    if(expr.kind != ExprKind::Call || !expr.lhs || expr.lhs->kind != ExprKind::MemberAccess || !expr.lhs->lhs)
        return ShaderCapabilityBit::None;
    const MStringView mName = expr.lhs->text;
    const TypeRef* recvRaw = expr.lhs->lhs->cachedTypeRef;
    if(!recvRaw)
        return ShaderCapabilityBit::None;
    const TypeRef* recvUnwrapped = symbols.unwrapTypeAlias(recvRaw);
    const TypeRef& recvEff = recvUnwrapped ? *recvUnwrapped : *recvRaw;
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(recvEff.name));
    if(hk == GpuHandleKind::RWRawBuffer){
        if(mName == "atomicAddF32")
            return ShaderCapabilityBit::SpvAtomicFloat32AddEXT;
        if(mName == "atomicMinF32" || mName == "atomicMaxF32")
            return ShaderCapabilityBit::SpvAtomicFloat32MinMaxEXT;
        if(mName == "atomicCompareExchangeF32")
            return ShaderCapabilityBit::None;
        if(mName.ends_with("64") && BuiltinTypeSemantics::IsGpuAtomicMethodName(mName.substr(0u, mName.size() - 2u)))
            return ShaderCapabilityBit::SpvInt64Atomics;
        return ShaderCapabilityBit::None;
    }
    if(
        (hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Ptr || hk == GpuHandleKind::RWTexture2D || hk == GpuHandleKind::RWTexture3D || hk == GpuHandleKind::RWTexture2DArray || hk == GpuHandleKind::RWTexture1D)
        && BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)
        && !recvEff.templateArgs.empty()
        && recvEff.templateArgs[0].type
    ){
        const TypeRef* elemUnw = symbols.unwrapTypeAlias(recvEff.templateArgs[0].type);
        const MStringView elemBase = symbols.resolveBaseTypeName(elemUnw ? elemUnw->name : recvEff.templateArgs[0].type->name);
        if(elemBase == "u64" || elemBase == "i64")
            return ShaderCapabilityBit::SpvInt64Atomics;
        if(elemBase == "f32"){
            if(mName == "atomicAdd")
                return ShaderCapabilityBit::SpvAtomicFloat32AddEXT;
            if(mName == "atomicMin" || mName == "atomicMax")
                return ShaderCapabilityBit::SpvAtomicFloat32MinMaxEXT;
        }
    }
    return ShaderCapabilityBit::None;
}

[[nodiscard]] u8 LookupKernelSemanticBits(const MStringView fnName)noexcept{
    if(fnName == "GpuIndex" || fnName == "GpuIndex2" || fnName == "GpuIndex3")
        return KernelSemanticBit::DispatchThreadId;
    if(fnName == "GpuLocalIndex" || fnName == "GpuLocalIndex2" || fnName == "GpuLocalIndex3")
        return KernelSemanticBit::GroupThreadId;
    if(fnName == "GpuGroupId" || fnName == "GpuGroupId2" || fnName == "GpuGroupId3")
        return KernelSemanticBit::GroupId;
    if(fnName == "GpuGroupIndex")
        return KernelSemanticBit::GroupIndex;
    return KernelSemanticBit::None;
}

[[nodiscard]] b8 IsValidTexturePixelElementType(const TypeRef& elemType, const SymbolTable& symbols)noexcept{
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&elemType);
    const TypeRef& effective = unwrapped ? *unwrapped : elemType;
    if(effective.refMode != ParamPassingMode::None || !effective.templateArgs.empty())
        return false;
    const auto isAllowedTexScalar = [](const MStringView s)noexcept -> b8{
        return s == "f32" || s == "i32" || s == "u32" || s == "f16" || s == "u8" || s == "i8" || s == "u16" || s == "i16";
    };
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    if(isAllowedTexScalar(baseName))
        return true;
    if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseName)){
        return !simdInfo->isMixed && !simdInfo->isDoubleReg && (simdInfo->lanes >= 2u && simdInfo->lanes <= 4u)
            && isAllowedTexScalar(simdInfo->xyzScalarType);
    }
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(baseName)){
        return (unalignedInfo->lanes >= 2u && unalignedInfo->lanes <= 4u)
            && (unalignedInfo->isHalfFloat || isAllowedTexScalar(unalignedInfo->laneScalarType));
    }
    return false;
}

namespace DeclKind{
    enum Enum : u8{
        EnumType,
        TypeAlias,
        GlobalConst,
        ShaderGlobal,
        Interface,
        Class,
        Method,
    };
};


class GpuAnalyzerState final{
public:
    explicit GpuAnalyzerState(TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena)noexcept
        : m_unit(unit)
        , m_symbols(symbols)
        , m_arena(arena)
        , m_shaderOnlyDecls(arena)
        , m_cpuReachableDecls(arena)
        , m_importedShaderOnlyFiles(arena)
    {}


public:
    void run(){
        resetFlags();

        b8 hasAnyGpuRoot = false;
        for(const ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(__hidden_adhd_gpu_partition::IsShaderGlobalDecl(sg)){
                hasAnyGpuRoot = true;
                break;
            }
        }
        if(!hasAnyGpuRoot && !m_unit.emitOnlyProgrammaticGpuEntrypoints){
            for(const MethodDecl* fn : m_unit.freeFunctions){
                if(fn && !fn->isImported && !fn->isExtern && fn->templateParams.empty() && SymbolTable::IsShaderEntrypoint(*fn)){
                    hasAnyGpuRoot = true;
                    break;
                }
            }
        }
        if(!hasAnyGpuRoot && !m_unit.emitOnlyProgrammaticGpuEntrypoints){
            for(const ClassDecl* cls : m_unit.classes){
                if(cls && !cls->isImported && !cls->isExtern && cls->templateParams.empty() && cls->isGpuPipeline){
                    hasAnyGpuRoot = true;
                    break;
                }
            }
        }
        if(!hasAnyGpuRoot){
            for(const GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
                if(!inst || inst->isImported || (!inst->concreteKernel && !inst->concretePipeline))
                    continue;
                if(m_unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
                    continue;
                hasAnyGpuRoot = true;
                break;
            }
        }

        if(!hasAnyGpuRoot){
            computeImportedDefiningFileGpuReachability();
            m_unit.hasGpuCode = false;
            populateCppIncludedAdhdFiles();
            return;
        }
        m_unit.hasGpuCode = true;

        computeGpuReachability();
        computeImportedDefiningFileGpuReachability();
        computeDeducedCapabilitiesAndSemantics();
        computeIntrinsicallyShaderOnly();
        computeCpuReachability();
        finalizeGpuOnly();
        populateCppIncludedAdhdFiles();
    }


private:
    void resetFlags(){
        for(EnumDecl* e : m_unit.enums){
            if(e){
                e->isGpuReachable = false;
                e->isGpuOnly = false;
            }
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(a){
                a->isGpuReachable = false;
                a->isGpuOnly = false;
            }
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(gc){
                gc->isGpuReachable = false;
                gc->isGpuOnly = false;
            }
        }
        for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg)
                sg->isGpuReachable = false;
        }
        for(InterfaceDecl* i : m_unit.interfaces){
            if(i){
                i->isGpuReachable = false;
                i->isGpuOnly = false;
            }
        }
        for(ClassDecl* c : m_unit.classes){
            if(!c)
                continue;
            c->isGpuReachable = false;
            c->isGpuReachableInDefiningFile = false;
            c->isGpuOnly = false;
            for(MethodDecl* m : c->methods){
                if(m){
                    m->isGpuReachable = false;
                    m->isGpuOnly = false;
                    m->deducedShaderCapabilityMask = ShaderCapabilityBit::None;
                    m->deducedStageRequirementMask = ShaderStageRequirementBit::None;
                    m->deducedKernelSemanticMask = KernelSemanticBit::None;
                }
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn){
                fn->isGpuReachable = false;
                fn->isGpuOnly = false;
                fn->deducedShaderCapabilityMask = ShaderCapabilityBit::None;
                fn->deducedStageRequirementMask = ShaderStageRequirementBit::None;
                fn->deducedKernelSemanticMask = KernelSemanticBit::None;
            }
        }
    }

    template<typename Action>
    void visitTypeRef(const TypeRef& typeRef, Action&& visitDecl, const u32 depth = 0u)const{
        if(depth > 32u)
            return;
        if(typeRef.isFuncType){
            if(typeRef.funcReturnType)
                visitTypeRef(*typeRef.funcReturnType, visitDecl, depth + 1u);
            for(const FuncParamType& fp : typeRef.funcParams){
                if(fp.type)
                    visitTypeRef(*fp.type, visitDecl, depth + 1u);
            }
            return;
        }

        const MStringView rawName = typeRef.name;
        if(const EnumDecl* enumDecl = m_symbols.findEnum(rawName)){
            visitDecl(enumDecl, DeclKind::EnumType);
            if(const GpuVariantEnumOwner* owner = m_symbols.findGpuVariantOwnerForEnum(enumDecl)){
                if(owner->pipeline)
                    visitDecl(owner->pipeline, DeclKind::Class);
                if(owner->kernel)
                    visitDecl(owner->kernel, DeclKind::Method);
            }
        }
        else if(const TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(rawName))
            visitDecl(aliasDecl, DeclKind::TypeAlias);
        else if(const InterfaceDecl* ifaceDecl = m_symbols.findInterface(rawName))
            visitDecl(ifaceDecl, DeclKind::Interface);
        else if(const ClassDecl* classDecl = m_symbols.findClass(rawName))
            visitDecl(classDecl, DeclKind::Class);
        else if(const Stmt* gc = m_symbols.findGlobalConstant(rawName))
            visitDecl(gc, DeclKind::GlobalConst);

        const MStringView baseName = m_symbols.resolveBaseTypeName(rawName);
        if(baseName != rawName){
            if(const EnumDecl* enumDecl = m_symbols.findEnum(baseName))
                visitDecl(enumDecl, DeclKind::EnumType);
            else if(const InterfaceDecl* ifaceDecl = m_symbols.findInterface(baseName))
                visitDecl(ifaceDecl, DeclKind::Interface);
            else if(const ClassDecl* classDecl = m_symbols.findClass(baseName))
                visitDecl(classDecl, DeclKind::Class);
            else if(const Stmt* gc = m_symbols.findGlobalConstant(baseName))
                visitDecl(gc, DeclKind::GlobalConst);
        }

        for(const TypeArg& targ : typeRef.templateArgs){
            if(targ.type)
                visitTypeRef(*targ.type, visitDecl, depth + 1u);
            else if(targ.constantExpr)
                visitExpr(*targ.constantExpr, false, visitDecl);
        }
    }

    template<typename Action>
    void visitTemplateParams(const Span<const TemplateParamDecl> params, Action&& visitDecl)const{
        for(const TemplateParamDecl& tp : params){
            if(tp.constValueType)
                visitTypeRef(*tp.constValueType, visitDecl);
            for(const TypeRef* bound : tp.interfaceBounds){
                if(bound)
                    visitTypeRef(*bound, visitDecl);
            }
        }
    }

    template<typename Action>
    void visitCallableSignature(const MethodDecl& method, Action&& visitDecl)const{
        visitTemplateParams(method.templateParams, visitDecl);
        if(method.returnType)
            visitTypeRef(*method.returnType, visitDecl);
        for(const ParamDecl& p : method.params){
            if(p.type)
                visitTypeRef(*p.type, visitDecl);
        }
    }

    template<typename Action>
    void visitExpr(
        const Expr& expr,
        const b8 skipCpuDispatchTarget,
        Action&& visitDecl,
        const ClassDecl* const enclosingClass = nullptr,
        const MethodDecl* const enclosingFn = nullptr
    )const{
        if(expr.targetType)
            visitTypeRef(*expr.targetType, visitDecl);
        if(expr.cachedTypeRef)
            visitTypeRef(*expr.cachedTypeRef, visitDecl);
        for(const TypeArg& ta : expr.callTemplateArgs){
            if(ta.type)
                visitTypeRef(*ta.type, visitDecl);
        }
        for(const TypeArg& ta : expr.deducedTemplateArgs){
            if(ta.type)
                visitTypeRef(*ta.type, visitDecl);
        }

        switch(expr.kind){
        case ExprKind::Identifier:{
            if(Stmt* gc = m_symbols.findGlobalConstant(expr.text))
                visitDecl(gc, DeclKind::GlobalConst);
            if(ShaderGlobalDecl* sg = m_symbols.findShaderGlobal(expr.text))
                visitDecl(sg, DeclKind::ShaderGlobal);
            break;
        }
        case ExprKind::ScopeAccess:{
            if(!expr.scopeChain.empty()){
                const MStringView head = expr.scopeChain[0];
                const MStringView resolvedHead = m_symbols.resolveBaseTypeName(head);
                if(expr.scopeChain.size() == 3u){
                    if(const EnumDecl* e = m_symbols.findGpuVariantEnum(head, expr.scopeChain[1])){
                        visitDecl(e, DeclKind::EnumType);
                        if(const GpuVariantEnumOwner* owner = m_symbols.findGpuVariantOwnerForEnum(e)){
                            if(owner->pipeline)
                                visitDecl(owner->pipeline, DeclKind::Class);
                            if(owner->kernel)
                                visitDecl(owner->kernel, DeclKind::Method);
                        }
                    }
                    break;
                }
                if(const GpuVariantTargetInfo* vt = m_symbols.findGpuVariantTarget(head)){
                    if(vt->pipeline)
                        visitDecl(vt->pipeline, DeclKind::Class);
                    if(vt->kernel)
                        visitDecl(vt->kernel, DeclKind::Method);
                }
                if(EnumDecl* e = m_symbols.findEnum(head) ? m_symbols.findEnum(head) : m_symbols.findEnum(resolvedHead))
                    visitDecl(e, DeclKind::EnumType);
                else if(ClassDecl* c = m_symbols.findClass(head) ? m_symbols.findClass(head) : m_symbols.findClass(resolvedHead)){
                    visitDecl(c, DeclKind::Class);
                    if(expr.scopeChain.size() >= 2u){
                        for(MethodDecl* m : c->methods){
                            if(m && m->isStatic && m->name == expr.scopeChain[1])
                                visitDecl(m, DeclKind::Method);
                        }
                    }
                }
                else if(Stmt* gc = m_symbols.findGlobalConstant(head))
                    visitDecl(gc, DeclKind::GlobalConst);
            }
            break;
        }
        case ExprKind::Call:{
            if(expr.isGpuHostIntrinsic() && skipCpuDispatchTarget){
                const usize targetArgIdx = expr.gpuTargetArgIndex();
                for(usize i = 0u; i < expr.arguments.size(); ++i){
                    if(i == targetArgIdx)
                        continue;
                    if(expr.arguments[i])
                        visitExpr(*expr.arguments[i], skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
                }
                return;
            }
            if(expr.isGpuLoadMaterial() && expr.resolvedMaterialInterface){
                (void)MaterialMetadataExtractor::VisitLoadMaterialDependencies(
                    *expr.resolvedMaterialInterface,
                    expr.arguments.size() == 1u,
                    false,
                    m_symbols,
                    m_arena,
                    [&](const ClassDecl* const c) -> b8{
                        if(c)
                            visitDecl(c, DeclKind::Class);
                        return true;
                    },
                    [&](const MethodDecl* const m) -> b8{
                        if(m)
                            visitDecl(m, DeclKind::Method);
                        return true;
                    }
                );
            }
            if(expr.isGpuDispatchInterface() && expr.resolvedDispatchInterface){
                visitDecl(expr.resolvedDispatchInterface, DeclKind::Interface);
                if(expr.resolvedCallee)
                    visitDecl(expr.resolvedCallee, DeclKind::Method);
                if(expr.lhs && expr.lhs->lhs){
                    for(const Expr* dispArg : expr.lhs->lhs->arguments){
                        if(dispArg)
                            visitExpr(*dispArg, skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
                    }
                }
                for(const Expr* arg : expr.arguments){
                    if(arg)
                        visitExpr(*arg, skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
                }
                for(const ResolvedInterfaceDispatchTable& table : m_unit.interfaceDispatchTables){
                    if(table.iface != expr.resolvedDispatchInterface)
                        continue;
                    for(const ResolvedInterfaceDispatchEntry& entry : table.entries){
                        if(!entry.implClass)
                            continue;
                        visitDecl(entry.implClass, DeclKind::Class);
                        if(expr.resolvedCallee){
                            for(const MethodDecl* cm : entry.implClass->methods){
                                if(cm && !cm->isConstructor && !cm->isDestructor
                                    && cm->name == expr.resolvedCallee->name
                                    && cm->params.size() == expr.resolvedCallee->params.size()){
                                    visitDecl(cm, DeclKind::Method);
                                }
                            }
                        }
                    }
                }
                return;
            }
            if(expr.resolvedCallee)
                visitDecl(expr.resolvedCallee, DeclKind::Method);
            if(expr.lhs){
                if(expr.lhs->kind == ExprKind::Identifier){
                    if(!expr.isBuiltinCall){
                        if(expr.resolvedCallee && !expr.resolvedCallee->declaringClass){
                            visitDecl(expr.resolvedCallee, DeclKind::Method);
                        }
                        else{
                            MVector<MethodDecl*> overloads(m_arena);
                            m_symbols.collectFreeFunctionOverloads(expr.lhs->text, overloads);
                            if(!overloads.empty()){
                                for(MethodDecl* fn : overloads){
                                    if(fn && fn->acceptsArgCount(expr.arguments.size()))
                                        visitDecl(fn, DeclKind::Method);
                                }
                            }
                            else if(!expr.isUserCallableCall){
                                const MStringView baseCallee = m_symbols.resolveBaseTypeName(expr.lhs->text);
                                if(const ClassDecl* cls = m_symbols.findClass(baseCallee)){
                                    visitDecl(cls, DeclKind::Class);
                                    for(const MethodDecl* m : cls->methods){
                                        if(m && m->isConstructor && m->acceptsArgCount(expr.arguments.size()))
                                            visitDecl(m, DeclKind::Method);
                                    }
                                }
                            }
                        }
                    }
                }
                else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
                    if(expr.resolvedCallee){
                        visitDecl(expr.resolvedCallee, DeclKind::Method);
                    }
                    else{
                        const Expr& recv = *expr.lhs->lhs;
                        MStringView recvBase;
                        if(recv.cachedTypeRef){
                            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(recv.cachedTypeRef);
                            recvBase = m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : recv.cachedTypeRef->name);
                        }
                        else if(enclosingClass || enclosingFn){
                            recvBase = resolveExprBaseTypeNameForShaderCheck(recv, enclosingClass, enclosingFn);
                        }
                        if(!recvBase.empty()){
                            if(const ClassDecl* recvCls = m_symbols.findClass(recvBase)){
                                for(const MethodDecl* m : recvCls->methods){
                                    if(m && !m->isConstructor && !m->isDestructor && m->name == expr.lhs->text && m->acceptsArgCount(expr.arguments.size()))
                                        visitDecl(m, DeclKind::Method);
                                }
                            }
                            else if(const InterfaceDecl* recvIface = m_symbols.findInterface(recvBase)){
                                for(const MethodDecl* m : recvIface->methods){
                                    if(m && m->name == expr.lhs->text && m->acceptsArgCount(expr.arguments.size()))
                                        visitDecl(m, DeclKind::Method);
                                }
                            }
                        }
                    }
                }
            }
            break;
        }
        case ExprKind::Lambda:{
            for(const ParamDecl& lp : expr.lambdaParams){
                if(lp.type)
                    visitTypeRef(*lp.type, visitDecl);
            }
            if(expr.lambdaReturnType)
                visitTypeRef(*expr.lambdaReturnType, visitDecl);
            for(const Stmt* s : expr.lambdaBody){
                if(s)
                    visitStmt(*s, skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
            }
            break;
        }
        case ExprKind::Binary:
        case ExprKind::Unary:
        case ExprKind::Index:{
            if(expr.resolvedCallee){
                visitDecl(expr.resolvedCallee, DeclKind::Method);
            }
            else if(expr.lhs){
                const MStringView opSym = (expr.kind == ExprKind::Index) ? OperatorSemantics::s_SubscriptSymbol : expr.text;
                const usize arity = (expr.kind == ExprKind::Unary) ? 0u : 1u;
                const OperatorTokenInfo* opInfo = (expr.kind == ExprKind::Index) ? nullptr : OperatorSemantics::FindOperatorBySymbol(opSym);
                if(expr.kind == ExprKind::Index || (opInfo && opInfo->isOverloadable)){
                    MStringView recvBase;
                    if(expr.lhs->cachedTypeRef)
                        recvBase = resolveBaseTypeNameFromTypeRef(expr.lhs->cachedTypeRef);
                    else if(enclosingClass || enclosingFn)
                        recvBase = resolveExprBaseTypeNameForShaderCheck(*expr.lhs, enclosingClass, enclosingFn);
                    if(!recvBase.empty()){
                        if(const ClassDecl* recvCls = m_symbols.findClass(recvBase)){
                            for(const MethodDecl* m : recvCls->methods){
                                if(m && m->isOperator && m->name == opSym && m->params.size() == arity)
                                    visitDecl(m, DeclKind::Method);
                            }
                        }
                        else if(const InterfaceDecl* recvIface = m_symbols.findInterface(recvBase)){
                            for(const MethodDecl* m : recvIface->methods){
                                if(m && m->isOperator && m->name == opSym && m->params.size() == arity)
                                    visitDecl(m, DeclKind::Method);
                            }
                        }
                    }
                }
            }
            break;
        }
        default:
            break;
        }

        if(expr.lhs)
            visitExpr(*expr.lhs, skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
        if(expr.rhs)
            visitExpr(*expr.rhs, skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
        for(const Expr* arg : expr.arguments){
            if(arg)
                visitExpr(*arg, skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
        }
    }

    template<typename Action>
    void visitStmt(
        const Stmt& stmt,
        const b8 skipGpuForBody,
        Action&& visitDecl,
        const ClassDecl* const enclosingClass = nullptr,
        const MethodDecl* const enclosingFn = nullptr
    )const{
        if(!stmt.loopUnrollCount.empty()){
            if(Stmt* gc = m_symbols.findGlobalConstant(stmt.loopUnrollCount))
                visitDecl(gc, DeclKind::GlobalConst);
        }
        if(stmt.varType)
            visitTypeRef(*stmt.varType, visitDecl);
        if(stmt.inferredAutoType)
            visitTypeRef(*stmt.inferredAutoType, visitDecl);
        if(stmt.kind == StmtKind::GpuFor){
            if(stmt.gpuCommandExpr)
                visitExpr(*stmt.gpuCommandExpr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            if(stmt.gpuCpuThresholdExpr)
                visitExpr(*stmt.gpuCpuThresholdExpr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            const u8 dim = stmt.effectiveGpuForDim();
            for(u8 axis = 0u; axis < dim; ++axis){
                if(const Expr* start = stmt.gpuForStarts[axis])
                    visitExpr(*start, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
                if(const Expr* step = stmt.gpuForSteps[axis])
                    visitExpr(*step, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
                if(const Expr* cnt = stmt.gpuForCounts[axis])
                    visitExpr(*cnt, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            }
            for(const Expr* arg : stmt.arguments){
                if(arg)
                    visitExpr(*arg, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            }
            if(!skipGpuForBody){
                for(const Stmt* child : stmt.statements){
                    if(child)
                        visitStmt(*child, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
                }
            }
            return;
        }
        if(stmt.initStmt)
            visitStmt(*stmt.initStmt, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
        if(stmt.condition)
            visitExpr(*stmt.condition, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
        if(stmt.stepExpr)
            visitExpr(*stmt.stepExpr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
        if(stmt.expr)
            visitExpr(*stmt.expr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
        for(const Expr* arg : stmt.arguments){
            if(arg)
                visitExpr(*arg, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
        }
        for(const Stmt* child : stmt.statements){
            if(child)
                visitStmt(*child, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
        }
        for(const Stmt* child : stmt.elseStatements){
            if(child)
                visitStmt(*child, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
        }
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr)
                visitExpr(*sc.matchExpr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            for(const Stmt* child : sc.statements){
                if(child)
                    visitStmt(*child, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            }
        }
    }

    void markClassThisCallsInExpr(const ClassDecl& ownerCls, const Expr& expr, const b8 skipCpuDispatchTarget, const auto& visitDecl)const{
        if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::ThisMember){
            if(expr.resolvedCallee && expr.resolvedCallee->declaringClass == &ownerCls){
                visitDecl(expr.resolvedCallee, DeclKind::Method);
            }
            else{
                for(const MethodDecl* m : ownerCls.methods){
                    if(m && !m->isConstructor && !m->isDestructor && m->name == expr.lhs->text && m->acceptsArgCount(expr.arguments.size()))
                        visitDecl(m, DeclKind::Method);
                }
            }
        }
        if(expr.lhs)
            markClassThisCallsInExpr(ownerCls, *expr.lhs, skipCpuDispatchTarget, visitDecl);
        if(expr.rhs)
            markClassThisCallsInExpr(ownerCls, *expr.rhs, skipCpuDispatchTarget, visitDecl);
        for(const Expr* arg : expr.arguments){
            if(arg)
                markClassThisCallsInExpr(ownerCls, *arg, skipCpuDispatchTarget, visitDecl);
        }
        for(const Stmt* s : expr.lambdaBody){
            if(s)
                markClassThisCallsInStmt(ownerCls, *s, skipCpuDispatchTarget, visitDecl);
        }
    }

    void markClassThisCallsInStmt(const ClassDecl& ownerCls, const Stmt& stmt, const b8 skipGpuForBody, const auto& visitDecl)const{
        if(stmt.kind == StmtKind::GpuFor){
            if(stmt.gpuCommandExpr)
                markClassThisCallsInExpr(ownerCls, *stmt.gpuCommandExpr, skipGpuForBody, visitDecl);
            if(stmt.gpuCpuThresholdExpr)
                markClassThisCallsInExpr(ownerCls, *stmt.gpuCpuThresholdExpr, skipGpuForBody, visitDecl);
            const u8 dim = stmt.effectiveGpuForDim();
            for(u8 axis = 0u; axis < dim; ++axis){
                if(const Expr* start = stmt.gpuForStarts[axis])
                    markClassThisCallsInExpr(ownerCls, *start, skipGpuForBody, visitDecl);
                if(const Expr* step = stmt.gpuForSteps[axis])
                    markClassThisCallsInExpr(ownerCls, *step, skipGpuForBody, visitDecl);
                if(const Expr* cnt = stmt.gpuForCounts[axis])
                    markClassThisCallsInExpr(ownerCls, *cnt, skipGpuForBody, visitDecl);
            }
            return;
        }
        if(stmt.initStmt) markClassThisCallsInStmt(ownerCls, *stmt.initStmt, skipGpuForBody, visitDecl);
        if(stmt.condition) markClassThisCallsInExpr(ownerCls, *stmt.condition, skipGpuForBody, visitDecl);
        if(stmt.stepExpr) markClassThisCallsInExpr(ownerCls, *stmt.stepExpr, skipGpuForBody, visitDecl);
        if(stmt.expr) markClassThisCallsInExpr(ownerCls, *stmt.expr, skipGpuForBody, visitDecl);
        for(const Expr* arg : stmt.arguments){
            if(arg) markClassThisCallsInExpr(ownerCls, *arg, skipGpuForBody, visitDecl);
        }
        for(const Stmt* s : stmt.statements){
            if(s) markClassThisCallsInStmt(ownerCls, *s, skipGpuForBody, visitDecl);
        }
        for(const Stmt* s : stmt.elseStatements){
            if(s) markClassThisCallsInStmt(ownerCls, *s, skipGpuForBody, visitDecl);
        }
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr) markClassThisCallsInExpr(ownerCls, *sc.matchExpr, skipGpuForBody, visitDecl);
            for(const Stmt* s : sc.statements){
                if(s) markClassThisCallsInStmt(ownerCls, *s, skipGpuForBody, visitDecl);
            }
        }
    }

    template<typename IsMarkedFn, typename MarkDeclFn>
    void runReachabilityFixpoint(IsMarkedFn&& isMarked, MarkDeclFn&& markDecl){
        b8 changed = true;
        while(changed){
            changed = false;
            auto visit = [&](const void* ptr, const DeclKind::Enum kind){
                markDecl(ptr, kind, changed);
            };
            const auto markConstIdent = [&](const MStringView name){
                if(name.empty())
                    return;
                if(Stmt* gc = m_symbols.findGlobalConstant(name))
                    markDecl(gc, DeclKind::GlobalConst, changed);
            };
            const auto markCallableAttrConsts = [&](const MethodDecl& m){
                if(m.hasNumThreads){
                    for(const MStringView dimText : m.numThreads)
                        markConstIdent(dimText);
                }
                if(m.hasWaveSize)
                    markConstIdent(m.waveSizeText);
                markConstIdent(m.outputControlPointsText);
                markConstIdent(m.maxTessFactorText);
                markConstIdent(m.maxVertexCountText);
                markConstIdent(m.geometryInstanceCountText);
                if(!m.patchConstantFunc.empty() && m.declaringClass == nullptr){
                    MVector<MethodDecl*> overloads(m_arena);
                    m_symbols.collectFreeFunctionOverloads(m.patchConstantFunc, overloads);
                    for(MethodDecl* fn : overloads){
                        if(fn && !fn->isExtern && fn->hasBody)
                            markDecl(fn, DeclKind::Method, changed);
                    }
                }
                for(const ParamDecl& p : m.params){
                    if(p.hasVkLocation)
                        markConstIdent(p.vkLocationText);
                }
            };

            for(EnumDecl* e : m_unit.enums){
                if(!e || !isMarked(e, DeclKind::EnumType))
                    continue;
                for(const EnumEntry& entry : e->entries){
                    if(entry.valueExpr)
                        visitExpr(*entry.valueExpr, false, visit);
                }
            }
            for(TypeAliasDecl* a : m_unit.typeAliases){
                if(!a || !isMarked(a, DeclKind::TypeAlias))
                    continue;
                visitTemplateParams(a->templateParams, visit);
                if(a->aliasedType)
                    visitTypeRef(*a->aliasedType, visit);
            }
            for(Stmt* gc : m_unit.globalConstants){
                if(gc && isMarked(gc, DeclKind::GlobalConst))
                    visitStmt(*gc, false, visit);
            }
            for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
                if(!sg || !isMarked(sg, DeclKind::ShaderGlobal))
                    continue;
                if(sg->kind == ShaderGlobalKind::Binding){
                    markConstIdent(sg->bindingText);
                    markConstIdent(sg->setText);
                }
                if(sg->type)
                    visitTypeRef(*sg->type, visit);
            }
            for(InterfaceDecl* iface : m_unit.interfaces){
                if(!iface || !isMarked(iface, DeclKind::Interface))
                    continue;
                visitTemplateParams(iface->templateParams, visit);
                for(const TypeRef* base : iface->baseInterfaces){
                    if(base)
                        visitTypeRef(*base, visit);
                }
                for(MethodDecl* m : iface->methods){
                    if(m){
                        markDecl(m, DeclKind::Method, changed);
                        markCallableAttrConsts(*m);
                        visitCallableSignature(*m, visit);
                    }
                }
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || !isMarked(cls, DeclKind::Class))
                    continue;
                visitTemplateParams(cls->templateParams, visit);
                for(const TypeRef* iface : cls->implementedInterfaces){
                    if(iface)
                        visitTypeRef(*iface, visit);
                }
                for(const FieldDecl* field : cls->fields){
                    if(!field || field->isStatic)
                        continue;
                    if(field->hasVkLocation)
                        markConstIdent(field->vkLocationText);
                    if(field->type)
                        visitTypeRef(*field->type, visit);
                    if(field->defaultExpr)
                        visitExpr(*field->defaultExpr, false, visit);
                    for(const Expr* arg : field->ctorArgs){
                        if(arg)
                            visitExpr(*arg, false, visit);
                    }
                }
                for(MethodDecl* m : cls->methods){
                    if(!m)
                        continue;
                    if(m->isConstructor && m->params.empty() && !isMarked(m, DeclKind::Method))
                        markDecl(m, DeclKind::Method, changed);
                    if(!m->isConstructor && !m->isDestructor && !isMarked(m, DeclKind::Method)){
                        const auto matchesGpuInterfaceMethod = [&](const auto& self, const InterfaceDecl& iface, const u32 depth)noexcept -> b8{
                            if(depth > 16u)
                                return false;
                            if(isMarked(&iface, DeclKind::Interface)){
                                for(const MethodDecl* im : iface.methods){
                                    if(im && isMarked(im, DeclKind::Method) && im->isConst == m->isConst && im->name == m->name && im->params.size() == m->params.size())
                                        return true;
                                }
                            }
                            for(const TypeRef* baseRef : iface.baseInterfaces){
                                if(!baseRef)
                                    continue;
                                if(const InterfaceDecl* baseIface = m_symbols.findInterface(m_symbols.resolveBaseTypeName(baseRef->name))){
                                    if(self(self, *baseIface, depth + 1u))
                                        return true;
                                }
                            }
                            return false;
                        };
                        for(const TypeRef* ifaceRef : cls->implementedInterfaces){
                            if(!ifaceRef)
                                continue;
                            if(const InterfaceDecl* iface = m_symbols.findInterface(m_symbols.resolveBaseTypeName(ifaceRef->name))){
                                if(matchesGpuInterfaceMethod(matchesGpuInterfaceMethod, *iface, 0u)){
                                    markDecl(m, DeclKind::Method, changed);
                                    break;
                                }
                            }
                        }
                    }
                    if(!isMarked(m, DeclKind::Method))
                        continue;
                    markCallableAttrConsts(*m);
                    visitCallableSignature(*m, visit);
                    if(m->hasBody){
                        for(const Stmt* s : m->body){
                            if(s){
                                visitStmt(*s, false, visit, cls, m);
                                markClassThisCallsInStmt(*cls, *s, false, visit);
                            }
                        }
                    }
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || !isMarked(fn, DeclKind::Method))
                    continue;
                markCallableAttrConsts(*fn);
                visitCallableSignature(*fn, visit);
                if(fn->hasBody){
                    for(const Stmt* s : fn->body){
                        if(s)
                            visitStmt(*s, false, visit, nullptr, fn);
                    }
                }
            }
        }
    }

    void computeGpuReachability(){
        HashSet<const void*, MetaArena> gpuVisited(m_arena);
        b8 unusedChanged = false;
        const auto markGpuVisited = [&](const void* const ptr, const DeclKind::Enum, b8& changed){
            if(ptr && gpuVisited.insert(ptr).second)
                changed = true;
        };
        for(Stmt* gc : m_unit.globalConstants){
            if(gc && !gc->isImported && gc->hasVkConstantId)
                markGpuVisited(gc, DeclKind::GlobalConst, unusedChanged);
        }
        for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg && !sg->isImported)
                markGpuVisited(sg, DeclKind::ShaderGlobal, unusedChanged);
        }
        if(!m_unit.emitOnlyProgrammaticGpuEntrypoints){
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(fn && !fn->isImported && !fn->isExtern && fn->templateParams.empty() && SymbolTable::IsShaderEntrypoint(*fn))
                    markGpuVisited(fn, DeclKind::Method, unusedChanged);
            }
            for(ClassDecl* cls : m_unit.classes){
                if(cls && !cls->isImported && !cls->isExtern && cls->templateParams.empty() && cls->isGpuPipeline){
                    markGpuVisited(cls, DeclKind::Class, unusedChanged);
                    for(MethodDecl* m : cls->methods){
                        if(m)
                            markGpuVisited(m, DeclKind::Method, unusedChanged);
                    }
                }
            }
        }
        auto visitGpuRoot = [&](const void* const ptr, const DeclKind::Enum kind){
            markGpuVisited(ptr, kind, unusedChanged);
        };
        for(GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
            if(!inst || inst->isImported || (!inst->concreteKernel && !inst->concretePipeline))
                continue;
            if(m_unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
                continue;
            for(const TypeArg& ta : inst->templateArgs){
                if(ta.type)
                    visitTypeRef(*ta.type, visitGpuRoot);
                if(ta.constantExpr)
                    visitExpr(*ta.constantExpr, true, visitGpuRoot);
            }
            if(inst->templateKernel)
                markGpuVisited(inst->templateKernel, DeclKind::Method, unusedChanged);
            if(inst->concreteKernel){
                inst->concreteKernel->isGpuReachable = true;
                if(inst->concreteKernel->hasNumThreads){
                    for(const MStringView dimText : inst->concreteKernel->numThreads){
                        if(!dimText.empty() && !IsAsciiDigit(dimText[0])){
                            if(const Stmt* gc = m_symbols.findGlobalConstant(dimText))
                                markGpuVisited(gc, DeclKind::GlobalConst, unusedChanged);
                        }
                    }
                }
                if(inst->concreteKernel->hasWaveSize && !inst->concreteKernel->waveSizeText.empty() && !IsAsciiDigit(inst->concreteKernel->waveSizeText[0])){
                    if(const Stmt* gc = m_symbols.findGlobalConstant(inst->concreteKernel->waveSizeText))
                        markGpuVisited(gc, DeclKind::GlobalConst, unusedChanged);
                }
                visitCallableSignature(*inst->concreteKernel, visitGpuRoot);
                for(const Stmt* s : inst->concreteKernel->body){
                    if(s)
                        visitStmt(*s, false, visitGpuRoot, nullptr, inst->concreteKernel);
                }
            }
            if(inst->templatePipeline){
                markGpuVisited(inst->templatePipeline, DeclKind::Class, unusedChanged);
                for(const MethodDecl* m : inst->templatePipeline->methods){
                    if(m)
                        markGpuVisited(m, DeclKind::Method, unusedChanged);
                }
            }
            if(inst->concretePipeline){
                inst->concretePipeline->isGpuReachable = true;
                for(MethodDecl* cm : inst->concretePipeline->methods){
                    if(!cm)
                        continue;
                    cm->isGpuReachable = true;
                    auto markMethodConstIdent = [&](const MStringView text){
                        if(!text.empty() && !IsAsciiDigit(text[0])){
                            if(const Stmt* gc = m_symbols.findGlobalConstant(text))
                                markGpuVisited(gc, DeclKind::GlobalConst, unusedChanged);
                        }
                    };
                    if(cm->hasNumThreads){
                        for(const MStringView dimText : cm->numThreads)
                            markMethodConstIdent(dimText);
                    }
                    if(cm->hasWaveSize)
                        markMethodConstIdent(cm->waveSizeText);
                    markMethodConstIdent(cm->outputControlPointsText);
                    markMethodConstIdent(cm->maxTessFactorText);
                    markMethodConstIdent(cm->maxVertexCountText);
                    markMethodConstIdent(cm->geometryInstanceCountText);
                    visitCallableSignature(*cm, visitGpuRoot);
                    for(const Stmt* s : cm->body){
                        if(s)
                            visitStmt(*s, false, visitGpuRoot, inst->concretePipeline, cm);
                    }
                }
            }
        }

        runReachabilityFixpoint(
            [&](const void* ptr, const DeclKind::Enum)noexcept -> b8{
                return ptr != nullptr && gpuVisited.find(ptr) != gpuVisited.end();
            },
            markGpuVisited
        );

        for(EnumDecl* e : m_unit.enums){
            if(e && gpuVisited.find(e) != gpuVisited.end())
                e->isGpuReachable = true;
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(a && gpuVisited.find(a) != gpuVisited.end())
                a->isGpuReachable = true;
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(gc && gpuVisited.find(gc) != gpuVisited.end())
                gc->isGpuReachable = true;
        }
        for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg && gpuVisited.find(sg) != gpuVisited.end())
                sg->isGpuReachable = true;
        }
        for(InterfaceDecl* iface : m_unit.interfaces){
            if(iface && gpuVisited.find(iface) != gpuVisited.end())
                iface->isGpuReachable = true;
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls)
                continue;
            if(gpuVisited.find(cls) != gpuVisited.end()){
                cls->isGpuReachable = true;
                if(!cls->isImported)
                    cls->isGpuReachableInDefiningFile = true;
            }
            for(MethodDecl* m : cls->methods){
                if(m && gpuVisited.find(m) != gpuVisited.end())
                    m->isGpuReachable = true;
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn && gpuVisited.find(fn) != gpuVisited.end())
                fn->isGpuReachable = true;
        }
        for(MethodDecl* ool : m_unit.outOfLineMethods){
            if(ool && gpuVisited.find(ool) != gpuVisited.end())
                ool->isGpuReachable = true;
        }
    }

    void computeImportedDefiningFileGpuReachability(){
        auto containsGpuFor = [&](const auto& self, const Span<const Stmt* const> stmts)noexcept -> b8{
            for(const Stmt* s : stmts){
                if(!s)
                    continue;
                if(s->kind == StmtKind::GpuFor)
                    return true;
                if(s->initStmt && self(self, Span<const Stmt* const>(&s->initStmt, 1u)))
                    return true;
                if(!s->statements.empty() && self(self, Span<const Stmt* const>(s->statements.data(), s->statements.size())))
                    return true;
                if(!s->elseStatements.empty() && self(self, Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size())))
                    return true;
                for(const SwitchCase& sc : s->switchCases){
                    if(!sc.statements.empty() && self(self, Span<const Stmt* const>(sc.statements.data(), sc.statements.size())))
                        return true;
                }
            }
            return false;
        };

        MStringMap<u8> seenRootFiles(m_arena);
        MVector<MStringView> rootFiles(m_arena);
        const auto addRootFile = [&](const MStringView srcFile){
            if(srcFile.empty())
                return;
            if(seenRootFiles.find(srcFile) == seenRootFiles.end()){
                seenRootFiles.emplace(MString(srcFile.data(), srcFile.size(), m_arena), 1u);
                rootFiles.push_back(srcFile);
            }
        };

        for(const Stmt* gc : m_unit.globalConstants){
            if(gc && gc->isImported && !gc->isExtern && gc->hasVkConstantId)
                addRootFile(gc->importedSourceFile);
        }
        for(const ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg && sg->isImported)
                addRootFile(sg->importedSourceFile);
        }
        for(const MethodDecl* fn : m_unit.freeFunctions){
            if(fn && fn->isImported && !fn->isExtern && (SymbolTable::IsShaderEntrypoint(*fn) || containsGpuFor(containsGpuFor, Span<const Stmt* const>(fn->body.data(), fn->body.size()))))
                addRootFile(fn->importedSourceFile);
        }
        for(const ClassDecl* cls : m_unit.classes){
            if(!cls || !cls->isImported || cls->isExtern)
                continue;
            if((cls->isGpuPipeline && cls->templateParams.empty()) || cls->isMaterialStruct()){
                addRootFile(cls->importedSourceFile);
                continue;
            }
            for(const MethodDecl* m : cls->methods){
                if(m && m->isImported && !m->isExtern && containsGpuFor(containsGpuFor, Span<const Stmt* const>(m->body.data(), m->body.size())))
                    addRootFile(m->importedSourceFile);
            }
        }
        for(const GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
            if(inst && inst->isImported && (inst->concreteKernel || inst->concretePipeline))
                addRootFile(inst->importedSourceFile);
        }

        for(const MStringView rootFile : rootFiles){
            HashSet<const void*, MetaArena> visited(m_arena);
            const auto markVisited = [&](const void* ptr, const DeclKind::Enum, b8& changed){
                if(!ptr)
                    return;
                if(visited.insert(ptr).second)
                    changed = true;
            };

            auto seedGpuForInStmts = [&](const auto& self, const ClassDecl* ownerCls, const MethodDecl* ownerFn, const Span<const Stmt* const> stmts) -> void{
                auto visitSeed = [&](const void* ptr, const DeclKind::Enum kind){
                    b8 unusedChanged = false;
                    markVisited(ptr, kind, unusedChanged);
                };
                for(const Stmt* s : stmts){
                    if(!s)
                        continue;
                    if(s->kind == StmtKind::GpuFor){
                        visitStmt(*s, false, visitSeed, ownerCls, ownerFn);
                        if(ownerCls)
                            markClassThisCallsInStmt(*ownerCls, *s, false, visitSeed);
                        continue;
                    }
                    if(s->initStmt)
                        self(self, ownerCls, ownerFn, Span<const Stmt* const>(&s->initStmt, 1u));
                    if(!s->statements.empty())
                        self(self, ownerCls, ownerFn, Span<const Stmt* const>(s->statements.data(), s->statements.size()));
                    if(!s->elseStatements.empty())
                        self(self, ownerCls, ownerFn, Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size()));
                    for(const SwitchCase& sc : s->switchCases){
                        if(!sc.statements.empty())
                            self(self, ownerCls, ownerFn, Span<const Stmt* const>(sc.statements.data(), sc.statements.size()));
                    }
                }
            };

            b8 unusedChanged = false;
            for(Stmt* gc : m_unit.globalConstants){
                if(gc && gc->isImported && !gc->isExtern && gc->hasVkConstantId && gc->importedSourceFile == rootFile)
                    markVisited(gc, DeclKind::GlobalConst, unusedChanged);
            }
            for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
                if(sg && sg->isImported && sg->importedSourceFile == rootFile)
                    markVisited(sg, DeclKind::ShaderGlobal, unusedChanged);
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || !fn->isImported || fn->isExtern || fn->importedSourceFile != rootFile)
                    continue;
                if(SymbolTable::IsShaderEntrypoint(*fn))
                    markVisited(fn, DeclKind::Method, unusedChanged);
                else if(containsGpuFor(containsGpuFor, Span<const Stmt* const>(fn->body.data(), fn->body.size())))
                    seedGpuForInStmts(seedGpuForInStmts, nullptr, fn, Span<const Stmt* const>(fn->body.data(), fn->body.size()));
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || !cls->isImported || cls->isExtern)
                    continue;
                if(((cls->isGpuPipeline && cls->templateParams.empty()) || cls->isMaterialStruct()) && cls->importedSourceFile == rootFile){
                    markVisited(cls, DeclKind::Class, unusedChanged);
                    for(MethodDecl* m : cls->methods){
                        if(m)
                            markVisited(m, DeclKind::Method, unusedChanged);
                    }
                }
                else{
                    for(MethodDecl* m : cls->methods){
                        if(m && m->isImported && !m->isExtern && m->importedSourceFile == rootFile && containsGpuFor(containsGpuFor, Span<const Stmt* const>(m->body.data(), m->body.size())))
                            seedGpuForInStmts(seedGpuForInStmts, cls, m, Span<const Stmt* const>(m->body.data(), m->body.size()));
                    }
                }
            }
            auto visitRootFileInst = [&](const void* const ptr, const DeclKind::Enum kind){
                markVisited(ptr, kind, unusedChanged);
            };
            for(const GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
                if(!inst || !inst->isImported || inst->importedSourceFile != rootFile)
                    continue;
                for(const TypeArg& ta : inst->templateArgs){
                    if(ta.type)
                        visitTypeRef(*ta.type, visitRootFileInst);
                    if(ta.constantExpr)
                        visitExpr(*ta.constantExpr, true, visitRootFileInst);
                }
                if(inst->templateKernel)
                    markVisited(inst->templateKernel, DeclKind::Method, unusedChanged);
                if(inst->concreteKernel){
                    if(inst->concreteKernel->hasNumThreads){
                        for(const MStringView dimText : inst->concreteKernel->numThreads){
                            if(!dimText.empty() && !IsAsciiDigit(dimText[0])){
                                if(const Stmt* gc = m_symbols.findGlobalConstant(dimText))
                                    markVisited(gc, DeclKind::GlobalConst, unusedChanged);
                            }
                        }
                    }
                    if(inst->concreteKernel->hasWaveSize && !inst->concreteKernel->waveSizeText.empty() && !IsAsciiDigit(inst->concreteKernel->waveSizeText[0])){
                        if(const Stmt* gc = m_symbols.findGlobalConstant(inst->concreteKernel->waveSizeText))
                            markVisited(gc, DeclKind::GlobalConst, unusedChanged);
                    }
                    visitCallableSignature(*inst->concreteKernel, visitRootFileInst);
                }
                if(inst->templatePipeline){
                    markVisited(inst->templatePipeline, DeclKind::Class, unusedChanged);
                    for(const MethodDecl* m : inst->templatePipeline->methods){
                        if(m)
                            markVisited(m, DeclKind::Method, unusedChanged);
                    }
                }
                if(inst->concretePipeline){
                    for(const MethodDecl* cm : inst->concretePipeline->methods){
                        if(cm){
                            auto markVisitedConstIdent = [&](const MStringView text){
                                if(!text.empty() && !IsAsciiDigit(text[0])){
                                    if(const Stmt* gc = m_symbols.findGlobalConstant(text))
                                        markVisited(gc, DeclKind::GlobalConst, unusedChanged);
                                }
                            };
                            if(cm->hasNumThreads){
                                for(const MStringView dimText : cm->numThreads)
                                    markVisitedConstIdent(dimText);
                            }
                            if(cm->hasWaveSize)
                                markVisitedConstIdent(cm->waveSizeText);
                            markVisitedConstIdent(cm->outputControlPointsText);
                            markVisitedConstIdent(cm->maxTessFactorText);
                            markVisitedConstIdent(cm->maxVertexCountText);
                            markVisitedConstIdent(cm->geometryInstanceCountText);
                            visitCallableSignature(*cm, visitRootFileInst);
                        }
                    }
                }
            }

            runReachabilityFixpoint(
                [&](const void* ptr, const DeclKind::Enum)noexcept -> b8{
                    return ptr != nullptr && visited.find(ptr) != visited.end();
                },
                markVisited
            );
            for(ClassDecl* cls : m_unit.classes){
                if(cls && cls->importedSourceFile == rootFile && visited.find(cls) != visited.end())
                    cls->isGpuReachableInDefiningFile = true;
            }
        }
    }

    [[nodiscard]] b8 typeRefDirectlyShaderOnly(const TypeRef& typeRef, const u32 depth = 0u)const noexcept{
        if(depth > 32u)
            return false;
        if(typeRef.isFuncType){
            if(typeRef.funcReturnType && typeRefDirectlyShaderOnly(*typeRef.funcReturnType, depth + 1u))
                return true;
            for(const FuncParamType& fp : typeRef.funcParams){
                if(fp.type && typeRefDirectlyShaderOnly(*fp.type, depth + 1u))
                    return true;
            }
            return false;
        }
        const MStringView baseName = m_symbols.resolveBaseTypeName(typeRef.name);
        if(IsShaderOnlyBuiltinType(typeRef.name) || IsShaderOnlyBuiltinType(baseName))
            return true;
        for(const TypeArg& targ : typeRef.templateArgs){
            if(targ.type && typeRefDirectlyShaderOnly(*targ.type, depth + 1u))
                return true;
        }
        return false;
    }

    [[nodiscard]] MStringView resolveBaseTypeNameFromTypeRef(const TypeRef* const typeRef)const noexcept{
        if(!typeRef)
            return {};
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(typeRef);
        return m_symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : typeRef->name);
    }

    [[nodiscard]] const Stmt* findLocalVarDeclStmtInStmts(
        const Span<const Stmt* const> stmts,
        const MStringView targetName
    )const noexcept{
        for(const Stmt* s : stmts){
            if(!s)
                continue;
            if(s->kind == StmtKind::VarDecl && s->name == targetName)
                return s;
            if(s->initStmt){
                const Stmt* initPtr = s->initStmt;
                if(const Stmt* found = findLocalVarDeclStmtInStmts(Span<const Stmt* const>(&initPtr, 1u), targetName))
                    return found;
            }
            if(!s->statements.empty()){
                if(const Stmt* found = findLocalVarDeclStmtInStmts(Span<const Stmt* const>(s->statements.data(), s->statements.size()), targetName))
                    return found;
            }
            if(!s->elseStatements.empty()){
                if(const Stmt* found = findLocalVarDeclStmtInStmts(Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size()), targetName))
                    return found;
            }
            for(const SwitchCase& sc : s->switchCases){
                if(!sc.statements.empty()){
                    if(const Stmt* found = findLocalVarDeclStmtInStmts(Span<const Stmt* const>(sc.statements.data(), sc.statements.size()), targetName))
                        return found;
                }
            }
        }
        return nullptr;
    }

    [[nodiscard]] b8 hasUserIdentBinding(
        const MStringView targetName,
        const ClassDecl* const enclosingClass,
        const MethodDecl* const enclosingFn
    )const noexcept{
        if(targetName.empty())
            return false;
        if(enclosingFn){
            for(const ParamDecl& p : enclosingFn->params){
                if(p.name == targetName)
                    return true;
            }
            if(findLocalVarDeclStmtInStmts(Span<const Stmt* const>(enclosingFn->body.data(), enclosingFn->body.size()), targetName) != nullptr)
                return true;
        }
        if(enclosingClass){
            for(const FieldDecl* f : enclosingClass->fields){
                if(f && f->name == targetName)
                    return true;
            }
        }
        return m_symbols.findGlobalConstant(targetName) != nullptr;
    }

    [[nodiscard]] MStringView resolveExprBaseTypeNameForShaderCheck(
        const Expr& expr,
        const ClassDecl* const enclosingClass,
        const MethodDecl* const enclosingFn,
        const u32 depth = 0u
    )const noexcept{
        if(expr.cachedTypeRef)
            return resolveBaseTypeNameFromTypeRef(expr.cachedTypeRef);
        if(depth > 8u)
            return {};
        if(expr.targetType)
            return resolveBaseTypeNameFromTypeRef(expr.targetType);
        if(expr.kind == ExprKind::Identifier){
            if(enclosingFn){
                for(const ParamDecl& p : enclosingFn->params){
                    if(p.name == expr.text && p.type)
                        return resolveBaseTypeNameFromTypeRef(p.type);
                }
                if(const Stmt* localVar = findLocalVarDeclStmtInStmts(Span<const Stmt* const>(enclosingFn->body.data(), enclosingFn->body.size()), expr.text)){
                    if(localVar->varType)
                        return resolveBaseTypeNameFromTypeRef(localVar->varType);
                    if(localVar->inferredAutoType)
                        return resolveBaseTypeNameFromTypeRef(localVar->inferredAutoType);
                    if(localVar->expr)
                        return resolveExprBaseTypeNameForShaderCheck(*localVar->expr, enclosingClass, enclosingFn, depth + 1u);
                }
            }
            if(enclosingClass){
                for(const FieldDecl* f : enclosingClass->fields){
                    if(f && f->name == expr.text && f->type)
                        return resolveBaseTypeNameFromTypeRef(f->type);
                }
            }
            if(const Stmt* gc = m_symbols.findGlobalConstant(expr.text)){
                if(gc->varType)
                    return resolveBaseTypeNameFromTypeRef(gc->varType);
                if(gc->expr)
                    return resolveExprBaseTypeNameForShaderCheck(*gc->expr, nullptr, nullptr, depth + 1u);
            }
            return {};
        }
        if(expr.kind == ExprKind::ThisMember && enclosingClass){
            if(expr.text.empty())
                return enclosingClass->name;
            for(const FieldDecl* f : enclosingClass->fields){
                if(f && f->name == expr.text && f->type)
                    return resolveBaseTypeNameFromTypeRef(f->type);
            }
            return {};
        }
        if(expr.kind == ExprKind::MemberAccess && expr.lhs){
            const MStringView ownerBase = resolveExprBaseTypeNameForShaderCheck(*expr.lhs, enclosingClass, enclosingFn, depth + 1u);
            if(const ClassDecl* cls = ownerBase.empty() ? nullptr : m_symbols.findClass(ownerBase)){
                for(const FieldDecl* f : cls->fields){
                    if(f && f->name == expr.text && f->type)
                        return resolveBaseTypeNameFromTypeRef(f->type);
                }
            }
            return {};
        }
        if(expr.kind == ExprKind::Call && expr.lhs){
            if(expr.lhs->kind == ExprKind::Identifier){
                const MStringView calleeName = expr.lhs->text;
                const usize argCount = expr.arguments.size();
                if(const MethodDecl* callee = m_symbols.findFreeFunction(calleeName, &argCount))
                    return resolveBaseTypeNameFromTypeRef(callee->returnType);
                if(const TypeAliasDecl* alias = m_symbols.findTypeAlias(calleeName); alias && alias->aliasedType)
                    return resolveBaseTypeNameFromTypeRef(alias->aliasedType);
                const MStringView ctorBase = m_symbols.resolveBaseTypeName(calleeName);
                if(BuiltinTypeSemantics::IsBuiltinTypeName(calleeName)
                    || BuiltinTypeSemantics::IsBuiltinTypeName(ctorBase)
                    || IsShaderOnlyBuiltinType(calleeName)
                    || IsShaderOnlyBuiltinType(ctorBase)
                    || m_symbols.findClass(ctorBase) != nullptr)
                    return ctorBase;
            }
            else if(expr.lhs->kind == ExprKind::ScopeAccess && !expr.lhs->scopeChain.empty()){
                if(expr.lhs->scopeChain.size() >= 2u){
                    const MStringView ownerBase = m_symbols.resolveBaseTypeName(expr.lhs->scopeChain[expr.lhs->scopeChain.size() - 2u]);
                    const MStringView memberName = expr.lhs->scopeChain.back();
                    if(const ClassDecl* cls = m_symbols.findClass(ownerBase)){
                        for(const MethodDecl* m : cls->methods){
                            if(m && m->name == memberName && m->params.size() == expr.arguments.size() && m->returnType)
                                return resolveBaseTypeNameFromTypeRef(m->returnType);
                        }
                    }
                }
                const MStringView tail = expr.lhs->scopeChain.back();
                if(const TypeAliasDecl* alias = m_symbols.findTypeAlias(tail); alias && alias->aliasedType)
                    return resolveBaseTypeNameFromTypeRef(alias->aliasedType);
                const MStringView ctorBase = m_symbols.resolveBaseTypeName(tail);
                if(BuiltinTypeSemantics::IsBuiltinTypeName(tail)
                    || BuiltinTypeSemantics::IsBuiltinTypeName(ctorBase)
                    || IsShaderOnlyBuiltinType(tail)
                    || IsShaderOnlyBuiltinType(ctorBase)
                    || m_symbols.findClass(ctorBase) != nullptr)
                    return ctorBase;
            }
            else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
                const MStringView ownerBase = resolveExprBaseTypeNameForShaderCheck(*expr.lhs->lhs, enclosingClass, enclosingFn, depth + 1u);
                if(const ClassDecl* cls = ownerBase.empty() ? nullptr : m_symbols.findClass(ownerBase)){
                    for(const MethodDecl* m : cls->methods){
                        if(m && m->name == expr.lhs->text && m->params.size() == expr.arguments.size() && m->returnType)
                            return resolveBaseTypeNameFromTypeRef(m->returnType);
                    }
                }
            }
        }
        return {};
    }

    [[nodiscard]] b8 exprDirectlyShaderOnly(
        const Expr& expr,
        const ClassDecl* const enclosingClass = nullptr,
        const MethodDecl* const enclosingFn = nullptr
    )const noexcept{
        if(expr.isGpuLoadMaterial()){
            if(!expr.resolvedMaterialInterface)
                return true;
            return !MaterialMetadataExtractor::VisitLoadMaterialDependencies(
                *expr.resolvedMaterialInterface,
                expr.arguments.size() == 1u,
                true,
                m_symbols,
                m_arena,
                [&](const ClassDecl* const c)noexcept -> b8{ return c != nullptr && !isShaderOnlyDeclPtr(c); },
                [&](const MethodDecl* const m)noexcept -> b8{ return m != nullptr && !isShaderOnlyDeclPtr(m); }
            );
        }
        if(expr.isGpuDispatchInterface()){
            if(!expr.resolvedDispatchInterface || !expr.resolvedCallee || isShaderOnlyDeclPtr(expr.resolvedDispatchInterface) || isShaderOnlyDeclPtr(expr.resolvedCallee))
                return true;
            if(expr.resolvedCallee->returnType && typeRefDirectlyShaderOnly(*expr.resolvedCallee->returnType))
                return true;
            for(const ParamDecl& p : expr.resolvedCallee->params){
                if(p.type && typeRefDirectlyShaderOnly(*p.type))
                    return true;
            }
            for(const ResolvedInterfaceDispatchTable& table : m_unit.interfaceDispatchTables){
                if(table.iface != expr.resolvedDispatchInterface)
                    continue;
                for(const ResolvedInterfaceDispatchEntry& entry : table.entries){
                    if(!entry.implClass || isShaderOnlyDeclPtr(entry.implClass))
                        return true;
                    for(const MethodDecl* cm : entry.implClass->methods){
                        if(cm && !cm->isConstructor && !cm->isDestructor
                            && cm->name == expr.resolvedCallee->name
                            && cm->params.size() == expr.resolvedCallee->params.size()
                            && isShaderOnlyDeclPtr(cm))
                            return true;
                    }
                }
            }
            return false;
        }
        if(expr.kind == ExprKind::Identifier && (expr.isBuiltinConstant || (!expr.cachedTypeRef && !hasUserIdentBinding(expr.text, enclosingClass, enclosingFn)))){
            if(const BuiltinGlobalConstantInfo* c = FindBuiltinGlobalConstant(expr.text); c && c->isShaderOnly)
                return true;
        }
        if(expr.kind == ExprKind::Call && expr.lhs && !expr.isGpuDispatchLike()){
            if(expr.lhs->kind == ExprKind::Identifier){
                if(IsShaderOnlyBuiltinType(expr.lhs->text) || IsShaderOnlyBuiltinType(m_symbols.resolveBaseTypeName(expr.lhs->text)))
                    return true;
            }
            const b8 allowBuiltinLookup = expr.isBuiltinCall
                || (!expr.cachedTypeRef && (expr.lhs->kind == ExprKind::ScopeAccess || (expr.lhs->kind == ExprKind::Identifier && !m_symbols.findFreeFunction(expr.lhs->text))));
            if(allowBuiltinLookup){
                const BuiltinFunctionInfo* fnInfo = nullptr;
                if(expr.lhs->kind == ExprKind::Identifier)
                    fnInfo = FindBuiltinFunction(expr.lhs->text);
                else if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u)
                    fnInfo = FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1]);
                if(fnInfo && fnInfo->isShaderOnly)
                    return true;
            }
        }
        if(expr.kind == ExprKind::Index && expr.lhs){
            const MStringView baseName = resolveExprBaseTypeNameForShaderCheck(*expr.lhs, enclosingClass, enclosingFn);
            if(!baseName.empty() && BuiltinTypeSemantics::IsGpuIndexableHandleKind(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName)))
                return true;
        }
        if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView recvBase = resolveExprBaseTypeNameForShaderCheck(*expr.lhs->lhs, enclosingClass, enclosingFn);
            if(!recvBase.empty() && !m_symbols.hasTypeSymbol(recvBase)){
                if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(recvBase, expr.lhs->text); recvInfo && recvInfo->isShaderOnly)
                    return true;
            }
        }
        if(expr.targetType && typeRefDirectlyShaderOnly(*expr.targetType))
            return true;
        for(const TypeArg& ta : expr.callTemplateArgs){
            if(ta.type && typeRefDirectlyShaderOnly(*ta.type))
                return true;
        }
        if(expr.isGpuHostIntrinsic()){
            const usize targetArgIdx = expr.gpuTargetArgIndex();
            for(usize i = 0u; i < expr.arguments.size(); ++i){
                if(i == targetArgIdx)
                    continue;
                if(expr.arguments[i] && exprDirectlyShaderOnly(*expr.arguments[i], enclosingClass, enclosingFn))
                    return true;
            }
            return false;
        }
        if(expr.lhs && exprDirectlyShaderOnly(*expr.lhs, enclosingClass, enclosingFn))
            return true;
        if(expr.rhs && exprDirectlyShaderOnly(*expr.rhs, enclosingClass, enclosingFn))
            return true;
        for(const Expr* arg : expr.arguments){
            if(arg && exprDirectlyShaderOnly(*arg, enclosingClass, enclosingFn))
                return true;
        }
        if(expr.kind == ExprKind::Lambda){
            for(const ParamDecl& lp : expr.lambdaParams){
                if(lp.type && typeRefDirectlyShaderOnly(*lp.type))
                    return true;
            }
            if(expr.lambdaReturnType && typeRefDirectlyShaderOnly(*expr.lambdaReturnType))
                return true;
            for(const Stmt* s : expr.lambdaBody){
                if(s && stmtDirectlyShaderOnly(*s, enclosingClass, enclosingFn))
                    return true;
            }
        }
        return false;
    }

    [[nodiscard]] b8 stmtDirectlyShaderOnly(
        const Stmt& stmt,
        const ClassDecl* const enclosingClass = nullptr,
        const MethodDecl* const enclosingFn = nullptr
    )const noexcept{
        if(stmt.isGroupShared || stmt.hasVkConstantId || stmt.loopHint != LoopHintKind::None || stmt.branchHint != BranchHintKind::None || stmt.kind == StmtKind::Discard)
            return true;
        if(stmt.varType && typeRefDirectlyShaderOnly(*stmt.varType))
            return true;
        if(stmt.kind == StmtKind::GpuFor){
            if(stmt.gpuCommandExpr && exprDirectlyShaderOnly(*stmt.gpuCommandExpr, enclosingClass, enclosingFn))
                return true;
            if(stmt.expr && exprDirectlyShaderOnly(*stmt.expr, enclosingClass, enclosingFn))
                return true;
            for(const Expr* arg : stmt.arguments){
                if(arg && exprDirectlyShaderOnly(*arg, enclosingClass, enclosingFn))
                    return true;
            }
            return false;
        }
        if(stmt.initStmt && stmtDirectlyShaderOnly(*stmt.initStmt, enclosingClass, enclosingFn))
            return true;
        if(stmt.condition && exprDirectlyShaderOnly(*stmt.condition, enclosingClass, enclosingFn))
            return true;
        if(stmt.stepExpr && exprDirectlyShaderOnly(*stmt.stepExpr, enclosingClass, enclosingFn))
            return true;
        if(stmt.expr && exprDirectlyShaderOnly(*stmt.expr, enclosingClass, enclosingFn))
            return true;
        for(const Expr* arg : stmt.arguments){
            if(arg && exprDirectlyShaderOnly(*arg, enclosingClass, enclosingFn))
                return true;
        }
        for(const Stmt* s : stmt.statements){
            if(s && stmtDirectlyShaderOnly(*s, enclosingClass, enclosingFn))
                return true;
        }
        for(const Stmt* s : stmt.elseStatements){
            if(s && stmtDirectlyShaderOnly(*s, enclosingClass, enclosingFn))
                return true;
        }
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr && exprDirectlyShaderOnly(*sc.matchExpr, enclosingClass, enclosingFn))
                return true;
            for(const Stmt* s : sc.statements){
                if(s && stmtDirectlyShaderOnly(*s, enclosingClass, enclosingFn))
                    return true;
            }
        }
        return false;
    }

    struct DirectGpuUsage{
        u32 capabilityMask = ShaderCapabilityBit::None;
        u32 stageRequirementMask = ShaderStageRequirementBit::None;
        u8 kernelSemanticMask = KernelSemanticBit::None;

        void mergeFrom(const DirectGpuUsage other)noexcept{
            capabilityMask |= other.capabilityMask;
            stageRequirementMask |= other.stageRequirementMask;
            kernelSemanticMask |= other.kernelSemanticMask;
        }
    };

    [[nodiscard]] DirectGpuUsage directGpuUsageInTypeRef(const TypeRef& typeRef, const u32 depth = 0u)const noexcept{
        DirectGpuUsage usage;
        if(depth > 32u)
            return usage;
        if(typeRef.isFuncType){
            if(typeRef.funcReturnType)
                usage.mergeFrom(directGpuUsageInTypeRef(*typeRef.funcReturnType, depth + 1u));
            for(const FuncParamType& fp : typeRef.funcParams){
                if(fp.type)
                    usage.mergeFrom(directGpuUsageInTypeRef(*fp.type, depth + 1u));
            }
            return usage;
        }
        const MStringView baseName = m_symbols.resolveBaseTypeName(typeRef.name);
        if(typeRef.name == "RayQuery" || baseName == "RayQuery")
            usage.capabilityMask |= ShaderCapabilityBit::SpvRayQueryKHR;
        if(typeRef.name == "HitObject" || baseName == "HitObject"){
            usage.capabilityMask |= ShaderCapabilityBit::SpvRayTracingKHR | ShaderCapabilityBit::SpvShaderInvocationReorderEXT;
            usage.stageRequirementMask |= ShaderStageRequirementBit::AllStages & ~ShaderStageRequirementBit::RayGen;
        }
        if(baseName == "CoopVec" || baseName == "CoopVecMatrixLayout" || baseName == "CoopVecComponentType")
            usage.capabilityMask |= ShaderCapabilityBit::SpvCooperativeVectorNV;
        for(const TypeArg& targ : typeRef.templateArgs){
            if(targ.type)
                usage.mergeFrom(directGpuUsageInTypeRef(*targ.type, depth + 1u));
        }
        return usage;
    }

    [[nodiscard]] DirectGpuUsage directGpuUsageInExpr(const Expr& expr)const noexcept{
        DirectGpuUsage usage;
        if(expr.targetType)
            usage.mergeFrom(directGpuUsageInTypeRef(*expr.targetType));
        if(expr.cachedTypeRef)
            usage.mergeFrom(directGpuUsageInTypeRef(*expr.cachedTypeRef));
        for(const TypeArg& ta : expr.callTemplateArgs){
            if(ta.type)
                usage.mergeFrom(directGpuUsageInTypeRef(*ta.type));
        }
        for(const TypeArg& ta : expr.deducedTemplateArgs){
            if(ta.type)
                usage.mergeFrom(directGpuUsageInTypeRef(*ta.type));
        }
        if(expr.kind == ExprKind::Call && !expr.isGpuDispatchLike()){
            if(expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::Identifier){
                const MStringView fnName = expr.lhs->text;
                usage.capabilityMask |= __hidden_adhd_gpu_partition::LookupWaveIntrinsicCapabilities(fnName);
                usage.kernelSemanticMask |= __hidden_adhd_gpu_partition::LookupKernelSemanticBits(fnName);
                if(fnName == "coopVecMatMul" || fnName == "coopVecMatMulAdd"
                    || fnName == "coopVecMatMulPacked" || fnName == "coopVecMatMulAddPacked")
                    usage.capabilityMask |= ShaderCapabilityBit::SpvCooperativeVectorNV;
                else if(fnName == "coopVecOuterProductAccumulate" || fnName == "coopVecReduceSumAccumulate")
                    usage.capabilityMask |= ShaderCapabilityBit::SpvCooperativeVectorNV | ShaderCapabilityBit::SpvCooperativeVectorTrainingNV;
            }
            if(expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::ScopeAccess
                && !expr.lhs->scopeChain.empty() && expr.lhs->scopeChain[0] == "CoopVec"){
                usage.capabilityMask |= ShaderCapabilityBit::SpvCooperativeVectorNV;
            }
            usage.capabilityMask |= __hidden_adhd_gpu_partition::LookupRayTracingIntrinsicCapabilities(expr);
            usage.stageRequirementMask |= __hidden_adhd_gpu_partition::LookupShaderStageRequirements(expr, m_symbols);
            usage.capabilityMask |= __hidden_adhd_gpu_partition::LookupAtomicCapabilities(expr, m_symbols);
        }
        if(expr.lhs)
            usage.mergeFrom(directGpuUsageInExpr(*expr.lhs));
        if(expr.rhs)
            usage.mergeFrom(directGpuUsageInExpr(*expr.rhs));
        for(const Expr* arg : expr.arguments){
            if(arg)
                usage.mergeFrom(directGpuUsageInExpr(*arg));
        }
        if(expr.kind == ExprKind::Lambda){
            for(const ParamDecl& lp : expr.lambdaParams){
                if(lp.type)
                    usage.mergeFrom(directGpuUsageInTypeRef(*lp.type));
            }
            if(expr.lambdaReturnType)
                usage.mergeFrom(directGpuUsageInTypeRef(*expr.lambdaReturnType));
            for(const Stmt* s : expr.lambdaBody){
                if(s)
                    usage.mergeFrom(directGpuUsageInStmt(*s));
            }
        }
        return usage;
    }

    [[nodiscard]] DirectGpuUsage directGpuUsageInStmt(const Stmt& stmt)const noexcept{
        DirectGpuUsage usage;
        if(stmt.varType)
            usage.mergeFrom(directGpuUsageInTypeRef(*stmt.varType));
        if(stmt.inferredAutoType)
            usage.mergeFrom(directGpuUsageInTypeRef(*stmt.inferredAutoType));
        if(stmt.kind == StmtKind::GpuFor){
            if(stmt.gpuCommandExpr)
                usage.capabilityMask |= directGpuUsageInExpr(*stmt.gpuCommandExpr).capabilityMask;
            if(stmt.gpuCpuThresholdExpr)
                usage.capabilityMask |= directGpuUsageInExpr(*stmt.gpuCpuThresholdExpr).capabilityMask;
            const u8 dim = stmt.effectiveGpuForDim();
            for(u8 axis = 0u; axis < dim; ++axis){
                if(const Expr* start = stmt.gpuForStarts[axis])
                    usage.capabilityMask |= directGpuUsageInExpr(*start).capabilityMask;
                if(const Expr* step = stmt.gpuForSteps[axis])
                    usage.capabilityMask |= directGpuUsageInExpr(*step).capabilityMask;
                if(const Expr* cnt = stmt.gpuForCounts[axis])
                    usage.capabilityMask |= directGpuUsageInExpr(*cnt).capabilityMask;
            }
            for(const Expr* arg : stmt.arguments){
                if(arg)
                    usage.capabilityMask |= directGpuUsageInExpr(*arg).capabilityMask;
            }
            return usage;
        }
        if(stmt.initStmt)
            usage.mergeFrom(directGpuUsageInStmt(*stmt.initStmt));
        if(stmt.condition)
            usage.mergeFrom(directGpuUsageInExpr(*stmt.condition));
        if(stmt.stepExpr)
            usage.mergeFrom(directGpuUsageInExpr(*stmt.stepExpr));
        if(stmt.expr)
            usage.mergeFrom(directGpuUsageInExpr(*stmt.expr));
        for(const Expr* arg : stmt.arguments){
            if(arg)
                usage.mergeFrom(directGpuUsageInExpr(*arg));
        }
        for(const Stmt* s : stmt.statements){
            if(s)
                usage.mergeFrom(directGpuUsageInStmt(*s));
        }
        for(const Stmt* s : stmt.elseStatements){
            if(s)
                usage.mergeFrom(directGpuUsageInStmt(*s));
        }
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr)
                usage.mergeFrom(directGpuUsageInExpr(*sc.matchExpr));
            for(const Stmt* s : sc.statements){
                if(s)
                    usage.mergeFrom(directGpuUsageInStmt(*s));
            }
        }
        return usage;
    }

    void computeDirectCapabilitiesAndSemantics(MethodDecl& method)const noexcept{
        DirectGpuUsage usage;
        const MStringView effectiveStage = !method.shaderStage.empty()
            ? method.shaderStage
            : ((method.declaringClass && method.declaringClass->isGpuPipeline) ? method.name : MStringView{});
        if(effectiveStage == "raygeneration" || effectiveStage == "miss" || effectiveStage == "closesthit"
            || effectiveStage == "anyhit" || effectiveStage == "intersection" || effectiveStage == "callable"){
            usage.capabilityMask |= ShaderCapabilityBit::SpvRayTracingKHR;
        }
        if(method.returnType)
            usage.mergeFrom(directGpuUsageInTypeRef(*method.returnType));
        for(const ParamDecl& p : method.params){
            if(p.type)
                usage.mergeFrom(directGpuUsageInTypeRef(*p.type));
        }
        if(method.hasBody){
            for(const Stmt* s : method.body){
                if(s)
                    usage.mergeFrom(directGpuUsageInStmt(*s));
            }
        }
        method.deducedShaderCapabilityMask = usage.capabilityMask;
        method.deducedStageRequirementMask = usage.stageRequirementMask;
        method.deducedKernelSemanticMask = usage.kernelSemanticMask;
    }

    void computeDeducedCapabilitiesAndSemantics(){
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn && fn->isGpuReachable)
                computeDirectCapabilitiesAndSemantics(*fn);
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || !cls->isGpuReachable)
                continue;
            for(MethodDecl* m : cls->methods){
                if(m && m->isGpuReachable)
                    computeDirectCapabilitiesAndSemantics(*m);
            }
        }
        for(GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
            if(!inst || inst->isImported)
                continue;
            if(inst->concreteKernel)
                computeDirectCapabilitiesAndSemantics(*inst->concreteKernel);
            if(inst->concretePipeline){
                for(MethodDecl* cm : inst->concretePipeline->methods){
                    if(cm)
                        computeDirectCapabilitiesAndSemantics(*cm);
                }
            }
        }

        const auto propagateMethod = [&](ClassDecl* ownerCls, MethodDecl& caller, b8& changed){
            auto visitCallee = [&](const void* const ptr, const DeclKind::Enum kind){
                if(kind != DeclKind::Method || !ptr)
                    return;
                const MethodDecl* callee = static_cast<const MethodDecl*>(ptr);
                const u32 mergedCaps = caller.deducedShaderCapabilityMask | callee->deducedShaderCapabilityMask;
                if(mergedCaps != caller.deducedShaderCapabilityMask){
                    caller.deducedShaderCapabilityMask = mergedCaps;
                    changed = true;
                }
                const u32 mergedStageReqs = caller.deducedStageRequirementMask | callee->deducedStageRequirementMask;
                if(mergedStageReqs != caller.deducedStageRequirementMask){
                    caller.deducedStageRequirementMask = mergedStageReqs;
                    changed = true;
                }
                if(!callee->isConstructor && !callee->isDestructor && !callee->isExtern){
                    const u8 mergedSem = caller.deducedKernelSemanticMask | callee->deducedKernelSemanticMask;
                    if(mergedSem != caller.deducedKernelSemanticMask){
                        caller.deducedKernelSemanticMask = mergedSem;
                        changed = true;
                    }
                }
            };
            if(caller.hasBody){
                for(const Stmt* s : caller.body){
                    if(!s)
                        continue;
                    visitStmt(*s, true, visitCallee);
                    if(ownerCls)
                        markClassThisCallsInStmt(*ownerCls, *s, true, visitCallee);
                }
            }
        };

        b8 changed = true;
        while(changed){
            changed = false;
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(fn && fn->isGpuReachable)
                    propagateMethod(nullptr, *fn, changed);
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || !cls->isGpuReachable)
                    continue;
                for(MethodDecl* m : cls->methods){
                    if(m && m->isGpuReachable)
                        propagateMethod(cls, *m, changed);
                }
            }
            for(GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
                if(!inst || inst->isImported)
                    continue;
                if(inst->concreteKernel)
                    propagateMethod(nullptr, *inst->concreteKernel, changed);
                if(inst->concretePipeline){
                    for(MethodDecl* cm : inst->concretePipeline->methods){
                        if(cm)
                            propagateMethod(inst->concretePipeline, *cm, changed);
                    }
                }
            }
        }
    }

    [[nodiscard]] b8 isShaderOnlyDeclPtr(const void* const ptr)const noexcept{
        return ptr != nullptr && m_shaderOnlyDecls.find(ptr) != m_shaderOnlyDecls.end();
    }

    void markIntrinsicShaderOnly(const void* const ptr, b8& changed){
        if(ptr && m_shaderOnlyDecls.insert(ptr).second)
            changed = true;
    }

    void computeIntrinsicallyShaderOnly(){
        m_importedShaderOnlyFiles.clear();
        MStringMap<u8> directSeamlessEntryFiles(m_arena);
        for(const ClassDecl* cls : m_unit.classes){
            if(!cls || !cls->isImported || cls->isExtern || cls->importedSourceFile.empty())
                continue;
            const b8 isSeamlessOrHostComponent = cls->isGpuPipeline
                || !cls->assetTypeName.empty()
                || !cls->componentTypeName.empty()
                || !cls->systemTypeName.empty()
                || !cls->subsystemTypeName.empty()
                || cls->isReflect
                || cls->isSerialize;
            if(isSeamlessOrHostComponent)
                directSeamlessEntryFiles.emplace(MString(cls->importedSourceFile.data(), cls->importedSourceFile.size(), m_arena), 1u);
        }
        for(const MethodDecl* fn : m_unit.freeFunctions){
            if(fn && fn->isImported && fn->isGpuKernel && !fn->importedSourceFile.empty())
                directSeamlessEntryFiles.emplace(MString(fn->importedSourceFile.data(), fn->importedSourceFile.size(), m_arena), 1u);
        }
        const auto recordImportedShaderOnlyFile = [&](const MStringView srcFile, b8& iterChanged){
            if(srcFile.empty() || directSeamlessEntryFiles.find(srcFile) != directSeamlessEntryFiles.end())
                return;
            if(m_importedShaderOnlyFiles.find(srcFile) == m_importedShaderOnlyFiles.end()){
                m_importedShaderOnlyFiles.emplace(MString(srcFile.data(), srcFile.size(), m_arena), 1u);
                iterChanged = true;
            }
        };
        const auto isFromImportedShaderOnlyFile = [&](const MStringView srcFile)noexcept -> b8{
            return !srcFile.empty() && m_importedShaderOnlyFiles.find(srcFile) != m_importedShaderOnlyFiles.end();
        };

        b8 changed = true;
        for(EnumDecl* e : m_unit.enums){
            if(e && e->isExtern && e->isSlangExtern && !e->isCppExtern())
                m_shaderOnlyDecls.insert(e);
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(a && a->isExtern && a->isSlangExtern && !a->isCppExtern())
                m_shaderOnlyDecls.insert(a);
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(gc && ((gc->isExtern && gc->isSlangExtern && !gc->isCppExtern()) || gc->hasVkConstantId))
                m_shaderOnlyDecls.insert(gc);
        }
        for(InterfaceDecl* i : m_unit.interfaces){
            if(i && i->isExtern && i->isSlangExtern && !i->isCppExtern())
                m_shaderOnlyDecls.insert(i);
        }
        for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg){
                m_shaderOnlyDecls.insert(sg);
                if(sg->isImported){
                    b8 unusedChanged = false;
                    recordImportedShaderOnlyFile(sg->importedSourceFile, unusedChanged);
                }
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(!fn)
                continue;
            if((fn->isExtern && fn->isSlangExtern && !fn->isCppExtern()) || (!fn->isImported && !fn->isExtern && SymbolTable::IsShaderEntrypoint(*fn)))
                m_shaderOnlyDecls.insert(fn);
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls)
                continue;
            const b8 slangOnlyExternCls = cls->isExtern && cls->isSlangExtern && !cls->isCppExtern();
            if(slangOnlyExternCls || (!cls->isImported && !cls->isExtern && cls->isGpuPipeline)){
                m_shaderOnlyDecls.insert(cls);
                for(MethodDecl* m : cls->methods){
                    if(m)
                        m_shaderOnlyDecls.insert(m);
                }
            }
            else if(cls->isExtern){
                for(MethodDecl* m : cls->methods){
                    if(m && m->isSlangExtern && !m->isCppExtern())
                        m_shaderOnlyDecls.insert(m);
                }
            }
        }

        auto checkReferencedShaderOnly = [&](const void* ptr, DeclKind::Enum) -> b8{
            return isShaderOnlyDeclPtr(ptr);
        };
        auto propagateAliasesAndConstants = [&](b8& iterChanged){
            for(TypeAliasDecl* a : m_unit.typeAliases){
                if(!a || a->isExtern || isShaderOnlyDeclPtr(a))
                    continue;
                b8 depShaderOnly = a->aliasedType && typeRefDirectlyShaderOnly(*a->aliasedType);
                if(!depShaderOnly && a->aliasedType){
                    visitTypeRef(*a->aliasedType, [&](const void* ptr, const DeclKind::Enum k){
                        if(checkReferencedShaderOnly(ptr, k))
                            depShaderOnly = true;
                    });
                }
                if(depShaderOnly)
                    markIntrinsicShaderOnly(a, iterChanged);
            }
            for(Stmt* gc : m_unit.globalConstants){
                if(!gc || gc->isExtern || isShaderOnlyDeclPtr(gc))
                    continue;
                b8 depShaderOnly = stmtDirectlyShaderOnly(*gc);
                if(!depShaderOnly){
                    visitStmt(*gc, true, [&](const void* ptr, const DeclKind::Enum k){
                        if(checkReferencedShaderOnly(ptr, k))
                            depShaderOnly = true;
                    });
                }
                if(depShaderOnly)
                    markIntrinsicShaderOnly(gc, iterChanged);
            }
        };

        while(changed){
            changed = false;
            propagateAliasesAndConstants(changed);

            for(InterfaceDecl* i : m_unit.interfaces){
                if(!i || i->isExtern || isShaderOnlyDeclPtr(i))
                    continue;
                b8 ifaceShaderOnly = false;
                auto checkIfaceRef = [&](const void* ptr, const DeclKind::Enum k){
                    if(checkReferencedShaderOnly(ptr, k))
                        ifaceShaderOnly = true;
                };
                for(const TypeRef* base : i->baseInterfaces){
                    if(!base)
                        continue;
                    if(typeRefDirectlyShaderOnly(*base)){
                        ifaceShaderOnly = true;
                        break;
                    }
                    visitTypeRef(*base, checkIfaceRef);
                    if(ifaceShaderOnly)
                        break;
                }
                for(const MethodDecl* m : i->methods){
                    if(ifaceShaderOnly)
                        break;
                    if(!m || m->isExtern)
                        continue;
                    if(HasShaderMethodAttrs(*m, true)
                        || (m->returnType && typeRefDirectlyShaderOnly(*m->returnType))){
                        ifaceShaderOnly = true;
                        break;
                    }
                    for(const ParamDecl& p : m->params){
                        if(HasShaderParamAttrs(p) || (p.type && typeRefDirectlyShaderOnly(*p.type))){
                            ifaceShaderOnly = true;
                            break;
                        }
                    }
                    if(!ifaceShaderOnly)
                        visitCallableSignature(*m, checkIfaceRef);
                }
                if(ifaceShaderOnly)
                    markIntrinsicShaderOnly(i, changed);
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isExtern)
                    continue;
                if(!isShaderOnlyDeclPtr(cls)){
                    b8 clsShaderOnly = false;
                    for(const TypeRef* iface : cls->implementedInterfaces){
                        if(!iface)
                            continue;
                        if(typeRefDirectlyShaderOnly(*iface)){
                            clsShaderOnly = true;
                            break;
                        }
                        visitTypeRef(*iface, [&](const void* ptr, const DeclKind::Enum k){
                            if(checkReferencedShaderOnly(ptr, k))
                                clsShaderOnly = true;
                        });
                        if(clsShaderOnly)
                            break;
                    }
                    for(const FieldDecl* field : cls->fields){
                        if(clsShaderOnly)
                            break;
                        if(!field)
                            continue;
                        if(HasShaderFieldAttrs(*field)
                            || (field->type && typeRefDirectlyShaderOnly(*field->type))
                            || (field->defaultExpr && exprDirectlyShaderOnly(*field->defaultExpr, cls, nullptr))){
                            clsShaderOnly = true;
                            break;
                        }
                        for(const Expr* arg : field->ctorArgs){
                            if(arg && exprDirectlyShaderOnly(*arg, cls, nullptr)){
                                clsShaderOnly = true;
                                break;
                            }
                        }
                        if(!clsShaderOnly && field->type){
                            visitTypeRef(*field->type, [&](const void* ptr, const DeclKind::Enum k){
                                if(checkReferencedShaderOnly(ptr, k))
                                    clsShaderOnly = true;
                            });
                        }
                        if(clsShaderOnly)
                            break;
                    }
                    if(cls->materialSourceClass && !cls->isExtern && isShaderOnlyDeclPtr(cls->materialSourceClass))
                        clsShaderOnly = true;
                    if(clsShaderOnly)
                        markIntrinsicShaderOnly(cls, changed);
                }
                b8 hasNonExternMethod = false;
                b8 allNonExternMethodsShaderOnly = true;
                b8 hasShaderOnlyOverrideMethod = false;
                for(MethodDecl* m : cls->methods){
                    if(!m || m->isExtern || m->isSynthesizedMaterialMethod)
                        continue;
                    hasNonExternMethod = true;
                    if(!isShaderOnlyDeclPtr(m)){
                        b8 methodShaderOnly = HasShaderMethodAttrs(*m, true)
                            || (m->returnType && typeRefDirectlyShaderOnly(*m->returnType));
                        for(const ParamDecl& p : m->params){
                            if(HasShaderParamAttrs(p) || (p.type && typeRefDirectlyShaderOnly(*p.type))){
                                methodShaderOnly = true;
                                break;
                            }
                        }
                        for(const Stmt* s : m->body){
                            if(s && stmtDirectlyShaderOnly(*s, cls, m)){
                                methodShaderOnly = true;
                                break;
                            }
                        }
                        if(!methodShaderOnly){
                            auto visitor = [&](const void* ptr, const DeclKind::Enum k){
                                if(checkReferencedShaderOnly(ptr, k))
                                    methodShaderOnly = true;
                            };
                            visitCallableSignature(*m, visitor);
                            for(const Stmt* s : m->body){
                                if(s){
                                    visitStmt(*s, true, visitor);
                                    markClassThisCallsInStmt(*cls, *s, true, visitor);
                                }
                            }
                        }
                        if(methodShaderOnly)
                            markIntrinsicShaderOnly(m, changed);
                    }
                    if(isShaderOnlyDeclPtr(m)){
                        if(m->isOverride)
                            hasShaderOnlyOverrideMethod = true;
                    }
                    else{
                        allNonExternMethodsShaderOnly = false;
                    }
                }
                if(!isShaderOnlyDeclPtr(cls) && hasNonExternMethod && (hasShaderOnlyOverrideMethod || allNonExternMethodsShaderOnly))
                    markIntrinsicShaderOnly(cls, changed);
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || fn->isExtern || isShaderOnlyDeclPtr(fn))
                    continue;
                b8 fnShaderOnly = fn->isSynthesizedGpuHelper
                    || HasShaderMethodAttrs(*fn, true)
                    || (fn->returnType && typeRefDirectlyShaderOnly(*fn->returnType));
                for(const ParamDecl& p : fn->params){
                    if(HasShaderParamAttrs(p) || (p.type && typeRefDirectlyShaderOnly(*p.type))){
                        fnShaderOnly = true;
                        break;
                    }
                }
                for(const Stmt* s : fn->body){
                    if(s && stmtDirectlyShaderOnly(*s, nullptr, fn)){
                        fnShaderOnly = true;
                        break;
                    }
                }
                if(!fnShaderOnly){
                    auto visitor = [&](const void* ptr, const DeclKind::Enum k){
                        if(checkReferencedShaderOnly(ptr, k))
                            fnShaderOnly = true;
                    };
                    visitCallableSignature(*fn, visitor);
                    for(const Stmt* s : fn->body){
                        if(s)
                            visitStmt(*s, true, visitor);
                    }
                }
                if(fnShaderOnly)
                    markIntrinsicShaderOnly(fn, changed);
            }

            for(const EnumDecl* e : m_unit.enums){
                if(e && e->isImported && !e->isExtern && isShaderOnlyDeclPtr(e))
                    recordImportedShaderOnlyFile(e->importedSourceFile, changed);
            }
            for(const TypeAliasDecl* a : m_unit.typeAliases){
                if(a && a->isImported && !a->isExtern && isShaderOnlyDeclPtr(a))
                    recordImportedShaderOnlyFile(a->importedSourceFile, changed);
            }
            for(const Stmt* gc : m_unit.globalConstants){
                if(gc && gc->isImported && !gc->isExtern && isShaderOnlyDeclPtr(gc))
                    recordImportedShaderOnlyFile(gc->importedSourceFile, changed);
            }
            for(const InterfaceDecl* i : m_unit.interfaces){
                if(i && i->isImported && !i->isExtern && isShaderOnlyDeclPtr(i))
                    recordImportedShaderOnlyFile(i->importedSourceFile, changed);
            }
            for(const ClassDecl* cls : m_unit.classes){
                if(!cls || !cls->isImported || cls->isExtern || cls->isGpuPipeline)
                    continue;
                if(isShaderOnlyDeclPtr(cls))
                    recordImportedShaderOnlyFile(cls->importedSourceFile, changed);
                for(const MethodDecl* m : cls->methods){
                    if(m && !m->isExtern && isShaderOnlyDeclPtr(m))
                        recordImportedShaderOnlyFile(cls->importedSourceFile, changed);
                }
            }
            for(const MethodDecl* fn : m_unit.freeFunctions){
                if(fn && fn->isImported && !fn->isExtern && isShaderOnlyDeclPtr(fn))
                    recordImportedShaderOnlyFile(fn->importedSourceFile, changed);
            }

            for(EnumDecl* e : m_unit.enums){
                if(e && e->isImported && !e->isExtern && !isShaderOnlyDeclPtr(e) && isFromImportedShaderOnlyFile(e->importedSourceFile))
                    markIntrinsicShaderOnly(e, changed);
            }
            for(TypeAliasDecl* a : m_unit.typeAliases){
                if(a && a->isImported && !a->isExtern && !isShaderOnlyDeclPtr(a) && isFromImportedShaderOnlyFile(a->importedSourceFile))
                    markIntrinsicShaderOnly(a, changed);
            }
            for(Stmt* gc : m_unit.globalConstants){
                if(gc && gc->isImported && !gc->isExtern && !isShaderOnlyDeclPtr(gc) && isFromImportedShaderOnlyFile(gc->importedSourceFile))
                    markIntrinsicShaderOnly(gc, changed);
            }
            for(InterfaceDecl* i : m_unit.interfaces){
                if(i && i->isImported && !i->isExtern && !isShaderOnlyDeclPtr(i) && isFromImportedShaderOnlyFile(i->importedSourceFile))
                    markIntrinsicShaderOnly(i, changed);
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || !cls->isImported || cls->isExtern || cls->isGpuPipeline || !isFromImportedShaderOnlyFile(cls->importedSourceFile))
                    continue;
                if(!isShaderOnlyDeclPtr(cls))
                    markIntrinsicShaderOnly(cls, changed);
                for(MethodDecl* m : cls->methods){
                    if(m && !m->isExtern && !isShaderOnlyDeclPtr(m))
                        markIntrinsicShaderOnly(m, changed);
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(fn && fn->isImported && !fn->isExtern && !isShaderOnlyDeclPtr(fn) && isFromImportedShaderOnlyFile(fn->importedSourceFile))
                    markIntrinsicShaderOnly(fn, changed);
            }
        }
    }

    void markCpuReachable(const void* const ptr, b8& changed){
        if(ptr && m_cpuReachableDecls.insert(ptr).second)
            changed = true;
    }

    [[nodiscard]] b8 isCpuReachable(const void* const ptr)const noexcept{
        return ptr != nullptr && m_cpuReachableDecls.find(ptr) != m_cpuReachableDecls.end();
    }

    void computeCpuReachability(){
        const auto isNonCpuRoot = [&](const void* const ptr, const b8 gpuReachable, const b8 explicitGpuOnly)noexcept -> b8{
            return explicitGpuOnly || (gpuReachable && isShaderOnlyDeclPtr(ptr));
        };

        for(EnumDecl* e : m_unit.enums){
            if(e && !e->isImported && !e->isExtern && !isNonCpuRoot(e, e->isGpuReachable, e->isGpuOnly))
                m_cpuReachableDecls.insert(e);
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(a && !a->isImported && !a->isExtern && !isNonCpuRoot(a, a->isGpuReachable, a->isGpuOnly))
                m_cpuReachableDecls.insert(a);
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(gc && !gc->isImported && !gc->isExtern && !gc->hasVkConstantId && !isNonCpuRoot(gc, gc->isGpuReachable, gc->isGpuOnly))
                m_cpuReachableDecls.insert(gc);
        }
        for(InterfaceDecl* i : m_unit.interfaces){
            if(i && !i->isImported && !i->isExtern && !isNonCpuRoot(i, i->isGpuReachable, i->isGpuOnly))
                m_cpuReachableDecls.insert(i);
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || cls->isImported || cls->isExtern || cls->isGpuPipeline)
                continue;
            if(!isNonCpuRoot(cls, cls->isGpuReachable, cls->isGpuOnly))
                m_cpuReachableDecls.insert(cls);
            for(MethodDecl* m : cls->methods){
                if(!m || m->isImported || m->isExtern)
                    continue;
                if(m->isCapturedByGpuFor && m->access == AccessSpecifier::Private && cls->friendClasses.empty())
                    continue;
                if(!isNonCpuRoot(m, m->isGpuReachable, SymbolTable::IsShaderEntrypoint(*m)))
                    m_cpuReachableDecls.insert(m);
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(!fn || fn->isImported || fn->isExtern)
                continue;
            if(!isNonCpuRoot(fn, fn->isGpuReachable, SymbolTable::IsShaderEntrypoint(*fn)))
                m_cpuReachableDecls.insert(fn);
        }

        b8 changed = true;
        while(changed){
            changed = false;
            auto visitCpu = [&](const void* const ptr, const DeclKind::Enum){
                markCpuReachable(ptr, changed);
            };

            for(TypeAliasDecl* a : m_unit.typeAliases){
                if(a && isCpuReachable(a) && a->aliasedType)
                    visitTypeRef(*a->aliasedType, visitCpu);
            }
            for(Stmt* gc : m_unit.globalConstants){
                if(gc && isCpuReachable(gc))
                    visitStmt(*gc, true, visitCpu);
            }
            for(InterfaceDecl* i : m_unit.interfaces){
                if(!i || !isCpuReachable(i))
                    continue;
                for(const TypeRef* base : i->baseInterfaces){
                    if(base)
                        visitTypeRef(*base, visitCpu);
                }
                for(const MethodDecl* m : i->methods){
                    if(m)
                        visitCallableSignature(*m, visitCpu);
                }
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isGpuPipeline)
                    continue;
                if(isCpuReachable(cls)){
                    for(const TypeRef* iface : cls->implementedInterfaces){
                        if(iface)
                            visitTypeRef(*iface, visitCpu);
                    }
                    for(const FieldDecl* field : cls->fields){
                        if(!field)
                            continue;
                        if(field->type)
                            visitTypeRef(*field->type, visitCpu);
                        if(field->defaultExpr)
                            visitExpr(*field->defaultExpr, true, visitCpu);
                        for(const Expr* arg : field->ctorArgs){
                            if(arg)
                                visitExpr(*arg, true, visitCpu);
                        }
                    }
                }
                for(MethodDecl* m : cls->methods){
                    if(!m || !isCpuReachable(m) || SymbolTable::IsShaderEntrypoint(*m))
                        continue;
                    visitCallableSignature(*m, visitCpu);
                    if(m->hasBody){
                        for(const Stmt* s : m->body){
                            if(s){
                                visitStmt(*s, true, visitCpu);
                                markClassThisCallsInStmt(*cls, *s, true, visitCpu);
                            }
                        }
                    }
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || !isCpuReachable(fn) || SymbolTable::IsShaderEntrypoint(*fn))
                    continue;
                visitCallableSignature(*fn, visitCpu);
                if(fn->hasBody){
                    for(const Stmt* s : fn->body){
                        if(s)
                            visitStmt(*s, true, visitCpu);
                    }
                }
            }
            for(const StaticAssertion& assertion : m_unit.staticAssertions){
                if(assertion.condition)
                    visitExpr(*assertion.condition, true, visitCpu);
            }
            for(const GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
                if(!inst || inst->isImported)
                    continue;
                for(const TypeArg& ta : inst->templateArgs){
                    if(ta.type)
                        visitTypeRef(*ta.type, visitCpu);
                    if(ta.constantExpr)
                        visitExpr(*ta.constantExpr, true, visitCpu);
                }
                if(inst->concreteKernel){
                    for(const ParamDecl& p : inst->concreteKernel->params){
                        if(p.type)
                            visitTypeRef(*p.type, visitCpu);
                    }
                }
                if(inst->concretePipeline){
                    for(const MethodDecl* cm : inst->concretePipeline->methods){
                        if(!cm || cm->access != AccessSpecifier::Public)
                            continue;
                        for(usize pi = 0u; pi < cm->params.size(); ++pi){
                            if(cm->params[pi].type && !GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*inst->concretePipeline, *cm, pi, cm->params[pi], m_symbols))
                                visitTypeRef(*cm->params[pi].type, visitCpu);
                        }
                    }
                }
            }
        }
    }

    void finalizeGpuOnly(){
        const auto isImportedFromShaderOnlyFile = [&](const MStringView srcFile)noexcept -> b8{
            return !srcFile.empty() && m_importedShaderOnlyFiles.find(srcFile) != m_importedShaderOnlyFiles.end();
        };
        for(EnumDecl* e : m_unit.enums){
            if(!e || e->isExtern)
                continue;
            if(e->isImported && (isShaderOnlyDeclPtr(e) || isImportedFromShaderOnlyFile(e->importedSourceFile)))
                e->isGpuOnly = true;
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(!a || a->isExtern)
                continue;
            if(a->isImported){
                if(isShaderOnlyDeclPtr(a) || isImportedFromShaderOnlyFile(a->importedSourceFile))
                    a->isGpuOnly = true;
            }
            else if(a->isGpuReachable && !isCpuReachable(a) && isShaderOnlyDeclPtr(a)){
                a->isGpuOnly = true;
            }
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(!gc || gc->isExtern)
                continue;
            if(gc->isImported){
                if(gc->hasVkConstantId || isShaderOnlyDeclPtr(gc) || isImportedFromShaderOnlyFile(gc->importedSourceFile))
                    gc->isGpuOnly = true;
            }
            else if(gc->hasVkConstantId || (gc->isGpuReachable && !isCpuReachable(gc) && isShaderOnlyDeclPtr(gc))){
                gc->isGpuOnly = true;
            }
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || cls->isExtern)
                continue;
            if(cls->isImported){
                if(cls->isGpuPipeline || isShaderOnlyDeclPtr(cls) || isImportedFromShaderOnlyFile(cls->importedSourceFile)){
                    cls->isGpuOnly = true;
                    for(MethodDecl* m : cls->methods){
                        if(m)
                            m->isGpuOnly = true;
                    }
                }
                else{
                    for(MethodDecl* m : cls->methods){
                        if(m && !m->isExtern && isShaderOnlyDeclPtr(m))
                            m->isGpuOnly = true;
                    }
                }
                continue;
            }
            if(cls->isGpuPipeline){
                cls->isGpuOnly = true;
                for(MethodDecl* m : cls->methods){
                    if(m)
                        m->isGpuOnly = true;
                }
                continue;
            }
            if(cls->isGpuReachable && !isCpuReachable(cls) && isShaderOnlyDeclPtr(cls))
                cls->isGpuOnly = true;
            for(MethodDecl* m : cls->methods){
                if(m && !m->isImported && !m->isExtern && !isCpuReachable(m)
                    && ((m->isGpuReachable && isShaderOnlyDeclPtr(m)) || m->isCapturedByGpuFor))
                    m->isGpuOnly = true;
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(!fn || fn->isExtern)
                continue;
            if(fn->isImported){
                if(SymbolTable::IsShaderEntrypoint(*fn) || isShaderOnlyDeclPtr(fn) || isImportedFromShaderOnlyFile(fn->importedSourceFile))
                    fn->isGpuOnly = true;
            }
            else if(SymbolTable::IsShaderEntrypoint(*fn) || fn->isSynthesizedGpuHelper){
                fn->isGpuOnly = true;
            }
            else if(fn->isGpuReachable && !isCpuReachable(fn) && isShaderOnlyDeclPtr(fn)){
                fn->isGpuOnly = true;
            }
        }
        for(MethodDecl* ool : m_unit.outOfLineMethods){
            if(!ool || ool->isImported || ool->isExtern)
                continue;
            const ClassDecl* ownerCls = m_symbols.findClass(ool->ownerClassName);
            if(!ownerCls)
                continue;
            for(const MethodDecl* cm : ownerCls->methods){
                if(!cm || cm->name != ool->name || cm->isConst != ool->isConst || cm->params.size() != ool->params.size())
                    continue;
                b8 paramsMatch = true;
                for(usize i = 0u; i < cm->params.size(); ++i){
                    if(cm->params[i].mode != ool->params[i].mode){
                        paramsMatch = false;
                        break;
                    }
                    if(cm->params[i].type && ool->params[i].type && cm->params[i].type->name != ool->params[i].type->name){
                        paramsMatch = false;
                        break;
                    }
                }
                if(paramsMatch){
                    ool->isGpuReachable = cm->isGpuReachable;
                    ool->isGpuOnly = cm->isGpuOnly;
                    break;
                }
            }
        }
    }

    void populateCppIncludedAdhdFiles(){
        m_unit.cppIncludedAdhdFiles.clear();
        if(m_unit.includedAdhdFiles.empty())
            return;

        const auto isImportedShaderOnlyFragment = [&](const MStringView resolvedKey) -> b8{
            return !resolvedKey.empty() && m_importedShaderOnlyFiles.find(resolvedKey) != m_importedShaderOnlyFiles.end();
        };
        const auto isInjectedModuleKey = [&](const MStringView resolvedKey)noexcept -> b8{
            if(resolvedKey.empty())
                return false;
            for(const MString& k : m_unit.injectedModuleResolvedKeys){
                if(MStringView(k.data(), k.size()) == resolvedKey)
                    return true;
            }
            return false;
        };

        const auto stmtContainsGpuFor = [](const auto& self, const Stmt& s)noexcept -> b8{
            if(s.kind == StmtKind::GpuFor)
                return true;
            if(s.initStmt && self(self, *s.initStmt))
                return true;
            for(const Stmt* sub : s.statements){
                if(sub && self(self, *sub))
                    return true;
            }
            for(const Stmt* sub : s.elseStatements){
                if(sub && self(self, *sub))
                    return true;
            }
            for(const SwitchCase& sc : s.switchCases){
                for(const Stmt* sub : sc.statements){
                    if(sub && self(self, *sub))
                        return true;
                }
            }
            return false;
        };

        b8 hasGpuEntrypoint = false;
        b8 hasHostCallable = false;
        for(const ClassDecl* c : m_unit.classes){
            if(!c || c->isImported || c->isExtern)
                continue;
            if(c->isGpuPipeline){
                hasGpuEntrypoint = true;
                continue;
            }
            if(c->isGpuOnly)
                continue;
            if(!c->assetTypeName.empty() || !c->systemTypeName.empty() || !c->subsystemTypeName.empty() || !c->componentTypeName.empty()){
                hasHostCallable = true;
                continue;
            }
            for(const MethodDecl* m : c->methods){
                if(m && !m->isImported && !m->isExtern && !m->isGpuOnly && m->hasBody){
                    hasHostCallable = true;
                    break;
                }
            }
        }
        for(const MethodDecl* fn : m_unit.freeFunctions){
            if(!fn || fn->isImported || fn->isExtern)
                continue;
            if(fn->isGpuKernel || SymbolTable::IsShaderEntrypoint(*fn))
                hasGpuEntrypoint = true;
            else if(!fn->isGpuOnly)
                hasHostCallable = true;
            for(const Stmt* s : fn->body){
                if(s && stmtContainsGpuFor(stmtContainsGpuFor, *s)){
                    hasHostCallable = true;
                    break;
                }
            }
        }
        for(const MethodDecl* ool : m_unit.outOfLineMethods){
            if(!ool || ool->isImported || ool->isExtern)
                continue;
            if(!ool->isGpuOnly)
                hasHostCallable = true;
        }
        for(const ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(__hidden_adhd_gpu_partition::IsShaderGlobalDecl(sg))
                hasGpuEntrypoint = true;
        }

        MStringMap<MStringView> canonicalByResolvedKey(m_arena);
        for(const TranslationUnit::ResolvedAdhdInclude& entry : m_unit.resolvedAdhdIncludes){
            if(!entry.resolvedKey.empty() && !entry.canonicalPath.empty()){
                const MStringView keyView(entry.resolvedKey.data(), entry.resolvedKey.size());
                if(canonicalByResolvedKey.find(keyView) == canonicalByResolvedKey.end())
                    canonicalByResolvedKey.emplace(MString(keyView.data(), keyView.size(), m_arena), MStringView(entry.canonicalPath.data(), entry.canonicalPath.size()));
            }
        }
        MStringMap<MStringView> topIncByResolvedKey(m_arena);
        MStringMap<MStringView> topResolvedKeyByTopInc(m_arena);
        for(usize i = 0u; i < m_unit.includedAdhdFiles.size() && i < m_unit.includedAdhdResolvedKeys.size(); ++i){
            const MString& key = m_unit.includedAdhdResolvedKeys[i];
            if(!key.empty()){
                const MStringView keyView(key.data(), key.size());
                const MStringView topView(m_unit.includedAdhdFiles[i].data(), m_unit.includedAdhdFiles[i].size());
                if(topIncByResolvedKey.find(keyView) == topIncByResolvedKey.end())
                    topIncByResolvedKey.emplace(MString(keyView.data(), keyView.size(), m_arena), topView);
                if(topResolvedKeyByTopInc.find(topView) == topResolvedKeyByTopInc.end())
                    topResolvedKeyByTopInc.emplace(MString(topView.data(), topView.size(), m_arena), keyView);
            }
        }
        MStringMap<u8> emittedCppIncludes(m_arena);
        const auto emitUniqueCppInclude = [&](const MStringView path){
            if(path.empty())
                return;
            if(emittedCppIncludes.find(path) != emittedCppIncludes.end())
                return;
            emittedCppIncludes.emplace(MString(path.data(), path.size(), m_arena), 1u);
            m_unit.cppIncludedAdhdFiles.push_back(MString(path.data(), path.size(), m_arena));
        };

        const b8 pruneUnusedGpuIncludes = hasGpuEntrypoint && !hasHostCallable;
        if(!pruneUnusedGpuIncludes){
            b8 skippedAnyShaderOnlyInclude = false;
            for(usize i = 0u; i < m_unit.includedAdhdFiles.size(); ++i){
                const MStringView resolvedKey = (i < m_unit.includedAdhdResolvedKeys.size())
                    ? MStringView(m_unit.includedAdhdResolvedKeys[i].data(), m_unit.includedAdhdResolvedKeys[i].size())
                    : MStringView{};
                if(isImportedShaderOnlyFragment(resolvedKey) || isInjectedModuleKey(resolvedKey)){
                    skippedAnyShaderOnlyInclude = true;
                    continue;
                }
                MStringView includePath(m_unit.includedAdhdFiles[i].data(), m_unit.includedAdhdFiles[i].size());
                if(!resolvedKey.empty()){
                    if(const auto canonIt = canonicalByResolvedKey.find(resolvedKey); canonIt != canonicalByResolvedKey.end())
                        includePath = canonIt.value();
                }
                emitUniqueCppInclude(includePath);
            }
            if(!skippedAnyShaderOnlyInclude)
                return;
        }

        MStringMap<u8> neededResolvedFiles(m_arena);
        MStringMap<MStringView> fallbackTopByResolvedFile(m_arena);
        HashSet<const void*, MetaArena> visitedDecls(m_arena);
        HashSet<const void*, MetaArena> inlinedCpuHelpers(m_arena);
        auto markNeededInclude = [&](const MStringView topInc, const MStringView srcFile){
            if(!srcFile.empty()){
                neededResolvedFiles.emplace(MString(srcFile.data(), srcFile.size(), m_arena), 1u);
                if(!topInc.empty() && fallbackTopByResolvedFile.find(srcFile) == fallbackTopByResolvedFile.end())
                    fallbackTopByResolvedFile.emplace(MString(srcFile.data(), srcFile.size(), m_arena), topInc);
            }
        };
        auto markConstIdentNeeded = [&](const auto& markDeclFn, const MStringView name) -> void{
            if(name.empty())
                return;
            if(Stmt* gc = m_symbols.findGlobalConstant(name))
                markDeclFn(markDeclFn, gc, DeclKind::GlobalConst);
        };
        auto markDeclNeeded = [&](const auto& self, const void* const ptr, const DeclKind::Enum kind) -> void{
            if(!ptr || !visitedDecls.insert(ptr).second)
                return;
            auto forward = [&](const void* const innerPtr, const DeclKind::Enum innerKind){
                self(self, innerPtr, innerKind);
            };
            switch(kind){
            case DeclKind::EnumType:{
                const EnumDecl* e = static_cast<const EnumDecl*>(ptr);
                if(e->isImported)
                    markNeededInclude(e->importedTopInclude, e->importedSourceFile);
                for(const EnumEntry& entry : e->entries){
                    if(entry.valueExpr)
                        visitExpr(*entry.valueExpr, false, forward);
                }
                break;
            }
            case DeclKind::TypeAlias:{
                const TypeAliasDecl* a = static_cast<const TypeAliasDecl*>(ptr);
                if(a->isImported)
                    markNeededInclude(a->importedTopInclude, a->importedSourceFile);
                visitTemplateParams(a->templateParams, forward);
                if(a->aliasedType)
                    visitTypeRef(*a->aliasedType, forward);
                break;
            }
            case DeclKind::GlobalConst:{
                const Stmt* gc = static_cast<const Stmt*>(ptr);
                if(gc->isImported)
                    markNeededInclude(gc->importedTopInclude, gc->importedSourceFile);
                visitStmt(*gc, false, forward);
                break;
            }
            case DeclKind::Interface:{
                const InterfaceDecl* iface = static_cast<const InterfaceDecl*>(ptr);
                if(iface->isImported)
                    markNeededInclude(iface->importedTopInclude, iface->importedSourceFile);
                visitTemplateParams(iface->templateParams, forward);
                for(const TypeRef* base : iface->baseInterfaces){
                    if(base) visitTypeRef(*base, forward);
                }
                for(const MethodDecl* m : iface->methods){
                    if(m) visitCallableSignature(*m, forward);
                }
                break;
            }
            case DeclKind::Class:{
                const ClassDecl* cls = static_cast<const ClassDecl*>(ptr);
                if(cls->isImported)
                    markNeededInclude(cls->importedTopInclude, cls->importedSourceFile);
                visitTemplateParams(cls->templateParams, forward);
                for(const FieldDecl* field : cls->fields){
                    if(!field || field->isStatic)
                        continue;
                    if(field->type)
                        visitTypeRef(*field->type, forward);
                    if(field->defaultExpr)
                        visitExpr(*field->defaultExpr, false, forward);
                    for(const Expr* arg : field->ctorArgs){
                        if(arg) visitExpr(*arg, false, forward);
                    }
                }
                break;
            }
            case DeclKind::Method:{
                const MethodDecl* fn = static_cast<const MethodDecl*>(ptr);
                if(fn->isImported && inlinedCpuHelpers.find(fn) == inlinedCpuHelpers.end())
                    markNeededInclude(fn->importedTopInclude, fn->importedSourceFile);
                visitCallableSignature(*fn, forward);
                for(const Stmt* s : fn->body){
                    if(s) visitStmt(*s, false, forward);
                }
                break;
            }
            case DeclKind::ShaderGlobal:{
                break;
            }
            }
        };

        auto visitNeeded = [&](const void* const ptr, const DeclKind::Enum kind){
            markDeclNeeded(markDeclNeeded, ptr, kind);
        };

        auto visitCpuRunnerBodyAndHelpers = [&](const MethodDecl& entry, const MVector<const MethodDecl*>& helpers){
            for(const MethodDecl* h : helpers){
                if(h)
                    inlinedCpuHelpers.insert(h);
            }
            for(const Stmt* s : entry.body){
                if(s) visitStmt(*s, false, visitNeeded);
            }
            for(const MethodDecl* h : helpers){
                if(!h)
                    continue;
                visitCallableSignature(*h, visitNeeded);
                for(const Stmt* hs : h->body){
                    if(hs) visitStmt(*hs, false, visitNeeded);
                }
            }
        };
        for(const MethodDecl* fn : m_unit.freeFunctions){
            if(!fn || fn->isImported || fn->isExtern)
                continue;
            if(fn->isGpuKernel){
                if(!fn->templateParams.empty())
                    continue;
                if(fn->hasNumThreads){
                    for(const MStringView dimText : fn->numThreads)
                        markConstIdentNeeded(markDeclNeeded, dimText);
                }
                if(fn->hasWaveSize)
                    markConstIdentNeeded(markDeclNeeded, fn->waveSizeText);
                visitCallableSignature(*fn, visitNeeded);
                MVector<const MethodDecl*> helpers(m_arena);
                if(GpuPartitionAnalyzer::SupportsCpuKernelRun(*fn, m_symbols, &helpers))
                    visitCpuRunnerBodyAndHelpers(*fn, helpers);
            }
            else if(!pruneUnusedGpuIncludes && !fn->isGpuOnly){
                visitCallableSignature(*fn, visitNeeded);
                for(const Stmt* s : fn->body){
                    if(s) visitStmt(*s, false, visitNeeded);
                }
            }
        }
        if(!pruneUnusedGpuIncludes){
            for(const ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isImported || cls->isExtern || cls->isGpuOnly || cls->isGpuPipeline)
                    continue;
                for(const MethodDecl* m : cls->methods){
                    if(!m || m->isImported || m->isExtern || m->isGpuOnly)
                        continue;
                    visitCallableSignature(*m, visitNeeded);
                    for(const Stmt* s : m->body){
                        if(s) visitStmt(*s, false, visitNeeded);
                    }
                }
            }
            for(const MethodDecl* ool : m_unit.outOfLineMethods){
                if(!ool || ool->isImported || ool->isExtern || ool->isGpuOnly)
                    continue;
                visitCallableSignature(*ool, visitNeeded);
                for(const Stmt* s : ool->body){
                    if(s) visitStmt(*s, false, visitNeeded);
                }
            }
        }
        for(const ClassDecl* cls : m_unit.classes){
            if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline || !cls->templateParams.empty())
                continue;
            for(const MethodDecl* m : cls->methods){
                if(!m || m->isExtern || m->access != AccessSpecifier::Public)
                    continue;
                if(m->name == "compute" && m->hasNumThreads){
                    for(const MStringView dimText : m->numThreads)
                        markConstIdentNeeded(markDeclNeeded, dimText);
                }
                if(m->name == "compute" && m->hasWaveSize)
                    markConstIdentNeeded(markDeclNeeded, m->waveSizeText);
                for(usize pi = 0u; pi < m->params.size(); ++pi){
                    if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*cls, *m, pi, m->params[pi], m_symbols))
                        continue;
                    if(m->params[pi].type)
                        visitTypeRef(*m->params[pi].type, visitNeeded);
                }
            }
            if(const MethodDecl* computeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*cls, "compute")){
                MVector<const MethodDecl*> helpers(m_arena);
                if(GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*cls, m_symbols, &helpers)){
                    visitCallableSignature(*computeMethod, visitNeeded);
                    visitCpuRunnerBodyAndHelpers(*computeMethod, helpers);
                }
            }
            if(const ClassDecl* vertIn = GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(*cls, m_symbols)){
                for(const FieldDecl* field : vertIn->fields){
                    if(field && !field->isStatic && field->type)
                        visitTypeRef(*field->type, visitNeeded);
                }
            }
        }
        for(const GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
            if(!inst || inst->isImported)
                continue;
            if(inst->templateKernel && inst->templateKernel->isImported)
                markNeededInclude(inst->templateKernel->importedTopInclude, inst->templateKernel->importedSourceFile);
            if(inst->templatePipeline && inst->templatePipeline->isImported)
                markNeededInclude(inst->templatePipeline->importedTopInclude, inst->templatePipeline->importedSourceFile);
            for(const TypeArg& ta : inst->templateArgs){
                if(ta.type)
                    visitTypeRef(*ta.type, visitNeeded);
                if(ta.constantExpr)
                    visitExpr(*ta.constantExpr, false, visitNeeded);
            }
            if(inst->concreteKernel && inst->templateKernel){
                if(inst->concreteKernel->hasNumThreads){
                    for(const MStringView dimText : inst->concreteKernel->numThreads)
                        markConstIdentNeeded(markDeclNeeded, dimText);
                }
                if(inst->concreteKernel->hasWaveSize)
                    markConstIdentNeeded(markDeclNeeded, inst->concreteKernel->waveSizeText);
                visitCallableSignature(*inst->concreteKernel, visitNeeded);
                MVector<const MethodDecl*> helpers(m_arena);
                if(GpuPartitionAnalyzer::SupportsCpuKernelRun(*inst->concreteKernel, m_symbols, &helpers, inst->templateKernel->templateParams, inst->templateArgs))
                    visitCpuRunnerBodyAndHelpers(*inst->concreteKernel, helpers);
            }
            if(inst->concretePipeline && inst->templatePipeline){
                for(const MethodDecl* cm : inst->concretePipeline->methods){
                    if(!cm || cm->isExtern || cm->access != AccessSpecifier::Public)
                        continue;
                    if(cm->name == "compute" && cm->hasNumThreads){
                        for(const MStringView dimText : cm->numThreads)
                            markConstIdentNeeded(markDeclNeeded, dimText);
                    }
                    if(cm->name == "compute" && cm->hasWaveSize)
                        markConstIdentNeeded(markDeclNeeded, cm->waveSizeText);
                    for(usize pi = 0u; pi < cm->params.size(); ++pi){
                        if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*inst->concretePipeline, *cm, pi, cm->params[pi], m_symbols))
                            continue;
                        if(cm->params[pi].type)
                            visitTypeRef(*cm->params[pi].type, visitNeeded);
                    }
                }
                if(const MethodDecl* computeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*inst->concretePipeline, "compute")){
                    MVector<const MethodDecl*> helpers(m_arena);
                    if(GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*inst->concretePipeline, m_symbols, &helpers, inst->templatePipeline->templateParams, inst->templateArgs)){
                        visitCallableSignature(*computeMethod, visitNeeded);
                        visitCpuRunnerBodyAndHelpers(*computeMethod, helpers);
                    }
                }
                if(const ClassDecl* vertIn = GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(*inst->concretePipeline, m_symbols)){
                    markDeclNeeded(markDeclNeeded, vertIn, DeclKind::Class);
                    for(const FieldDecl* field : vertIn->fields){
                        if(field && !field->isStatic && field->type)
                            visitTypeRef(*field->type, visitNeeded);
                    }
                }
            }
        }
        for(EnumDecl* e : m_unit.enums){
            if(e && !e->isImported && !e->isExtern && !e->isGpuOnly)
                markDeclNeeded(markDeclNeeded, e, DeclKind::EnumType);
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(a && !a->isImported && !a->isExtern && !a->isGpuOnly)
                markDeclNeeded(markDeclNeeded, a, DeclKind::TypeAlias);
        }
        for(InterfaceDecl* iface : m_unit.interfaces){
            if(iface && !iface->isImported && !iface->isExtern && !iface->isGpuOnly)
                markDeclNeeded(markDeclNeeded, iface, DeclKind::Interface);
        }
        for(ClassDecl* cls : m_unit.classes){
            if(cls && !cls->isImported && !cls->isExtern && !cls->isGpuOnly && !cls->isGpuPipeline)
                markDeclNeeded(markDeclNeeded, cls, DeclKind::Class);
        }
        for(const Stmt* gc : m_unit.globalConstants){
            if(gc && !gc->isImported && !gc->isExtern && !gc->isGpuOnly)
                visitStmt(*gc, false, visitNeeded);
        }
        if(!m_unit.injectedModuleNamespaces.empty()){
            const auto isInjectedNs = [&](const MStringView ns)noexcept -> b8{
                if(ns.empty())
                    return false;
                for(const MString& injNs : m_unit.injectedModuleNamespaces){
                    if(MStringView(injNs.data(), injNs.size()) == ns)
                        return true;
                }
                return false;
            };
            for(EnumDecl* e : m_unit.enums){
                if(e && e->isImported && !e->isExtern && !e->isGpuOnly && isInjectedNs(e->cppNamespace))
                    markDeclNeeded(markDeclNeeded, e, DeclKind::EnumType);
            }
            for(TypeAliasDecl* a : m_unit.typeAliases){
                if(a && a->isImported && !a->isExtern && !a->isGpuOnly && isInjectedNs(a->cppNamespace))
                    markDeclNeeded(markDeclNeeded, a, DeclKind::TypeAlias);
            }
            for(InterfaceDecl* iface : m_unit.interfaces){
                if(iface && iface->isImported && !iface->isExtern && !iface->isGpuOnly && isInjectedNs(iface->cppNamespace))
                    markDeclNeeded(markDeclNeeded, iface, DeclKind::Interface);
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || !cls->isImported || cls->isExtern || cls->isGpuOnly || cls->isGpuPipeline || !isInjectedNs(cls->cppNamespace))
                    continue;
                markDeclNeeded(markDeclNeeded, cls, DeclKind::Class);
                for(MethodDecl* m : cls->methods){
                    if(m && !m->isExtern && !m->isGpuOnly)
                        markDeclNeeded(markDeclNeeded, m, DeclKind::Method);
                }
            }
            for(const Stmt* gc : m_unit.globalConstants){
                if(gc && gc->isImported && !gc->isExtern && !gc->isGpuOnly && isInjectedNs(gc->cppNamespace))
                    visitStmt(*gc, false, visitNeeded);
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(fn && fn->isImported && !fn->isExtern && !fn->isGpuOnly && isInjectedNs(fn->cppNamespace))
                    markDeclNeeded(markDeclNeeded, fn, DeclKind::Method);
            }
        }
        for(const StaticAssertion& assertion : m_unit.staticAssertions){
            if(assertion.condition)
                visitExpr(*assertion.condition, false, visitNeeded);
            if(assertion.message)
                visitExpr(*assertion.message, false, visitNeeded);
        }

        for(const TranslationUnit::ResolvedAdhdInclude& entry : m_unit.resolvedAdhdIncludes){
            const MStringView resolvedKey(entry.resolvedKey.data(), entry.resolvedKey.size());
            if(isImportedShaderOnlyFragment(resolvedKey) || isInjectedModuleKey(resolvedKey))
                continue;
            if(neededResolvedFiles.find(resolvedKey) == neededResolvedFiles.end())
                continue;
            MStringView includePath(entry.canonicalPath.data(), entry.canonicalPath.size());
            if(includePath.empty()){
                if(const auto topIt = topIncByResolvedKey.find(resolvedKey); topIt != topIncByResolvedKey.end())
                    includePath = topIt.value();
                else if(const auto fallbackIt = fallbackTopByResolvedFile.find(resolvedKey); fallbackIt != fallbackTopByResolvedFile.end()){
                    const MStringView fbTop = fallbackIt.value();
                    const auto topKeyIt = topResolvedKeyByTopInc.find(fbTop);
                    if(topKeyIt == topResolvedKeyByTopInc.end() || (!isImportedShaderOnlyFragment(topKeyIt.value()) && !isInjectedModuleKey(topKeyIt.value())))
                        includePath = fbTop;
                    else
                        includePath = resolvedKey;
                }
                else
                    includePath = resolvedKey;
            }
            emitUniqueCppInclude(includePath);
        }
    }


private:
    TranslationUnit& m_unit;
    const SymbolTable& m_symbols;
    MetaArena& m_arena;
    HashSet<const void*, MetaArena> m_shaderOnlyDecls;
    HashSet<const void*, MetaArena> m_cpuReachableDecls;
    MStringMap<u8> m_importedShaderOnlyFiles;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct PushConstVisitFrame{
    MStringView className;
    const PushConstVisitFrame* prev = nullptr;
};

[[nodiscard]] b8 IsPushConstClassVisited(const PushConstVisitFrame* frame, const MStringView name)noexcept{
    while(frame){
        if(frame->className == name)
            return true;
        frame = frame->prev;
    }
    return false;
}

[[nodiscard]] b8 IsGpuPushConstantPassableTypeImpl(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    MStringView& outError,
    u32 depth,
    const PushConstVisitFrame* visitedClasses
)noexcept;

[[nodiscard]] b8 ValidateGpuHandleTypeRef(
    const TypeRef& effective,
    const GpuHandleKind::Enum handleKind,
    const SymbolTable& symbols,
    MStringView& outError,
    const PushConstVisitFrame* visitedClasses = nullptr,
    const u32 depth = 0u
)noexcept{
    if(handleKind == GpuHandleKind::Span || handleKind == GpuHandleKind::Buffer || handleKind == GpuHandleKind::Constant || handleKind == GpuHandleKind::Ptr){
        if(effective.templateArgs.size() != 1u || !effective.templateArgs[0].type){
            outError = (handleKind == GpuHandleKind::Ptr)
                ? "'Ptr<T>' requires exactly one pointee element type"
                : "GPU buffer or constant handle requires exactly one element type";
            return false;
        }
        const TypeRef& elemType = *effective.templateArgs[0].type;
        if(symbols.resolveRefMode(&elemType) != ParamPassingMode::None || TypeLayoutAnalyzer(symbols).containsSimdRegisterType(elemType)){
            outError = "GPU buffer or constant handle requires a plain memory-layout element type";
            return false;
        }
        if(handleKind == GpuHandleKind::Ptr){
            const TypeRef* elemUnw = symbols.unwrapTypeAlias(&elemType);
            const MStringView elemBase = symbols.resolveBaseTypeName(elemUnw ? elemUnw->name : elemType.name);
            if(IsPushConstClassVisited(visitedClasses, elemBase))
                return true;
        }
        return IsGpuPushConstantPassableTypeImpl(elemType, symbols, outError, (handleKind == GpuHandleKind::Ptr) ? depth : 0u, visitedClasses);
    }

    if(
        handleKind == GpuHandleKind::Texture2D
        || handleKind == GpuHandleKind::Texture3D
        || handleKind == GpuHandleKind::RWTexture2D
        || handleKind == GpuHandleKind::RWTexture3D
        || handleKind == GpuHandleKind::Texture2DArray
        || handleKind == GpuHandleKind::RWTexture2DArray
        || handleKind == GpuHandleKind::TextureCube
        || handleKind == GpuHandleKind::Texture1D
        || handleKind == GpuHandleKind::RWTexture1D
        || handleKind == GpuHandleKind::Texture2DMS
        || handleKind == GpuHandleKind::TextureCubeArray
    ){
        if(effective.templateArgs.size() != 1u || !effective.templateArgs[0].type){
            outError = "'GpuTexture*' requires one scalar or 2/4-lane float/int texel type";
            return false;
        }
        if(!IsValidTexturePixelElementType(*effective.templateArgs[0].type, symbols)){
            outError = "'GpuTexture*' element type must be a scalar or 2/3/4-lane 'f32', 'f16', 'i8/u8', 'i16/u16', or 'i32/u32' texel type";
            return false;
        }
        return true;
    }

    if(!effective.templateArgs.empty()){
        outError = "non-generic GPU handle does not accept template arguments";
        return false;
    }
    return true;
}

};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuPartitionAnalyzer::Analyze(TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena){
    __hidden_adhd_gpu_partition::GpuAnalyzerState state(unit, symbols, arena);
    state.run();
}

b8 GpuPartitionAnalyzer::ContainsGpuHandleFieldWithOptions(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const GpuHandleLeafOptions opts,
    const u32 depth
)noexcept{
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk == GpuHandleKind::Ptr)
        return opts.includePtr && !opts.writableOnly && !opts.bufferOrSpanOnly;
    if(hk != GpuHandleKind::None){
        if(opts.bufferOrSpanOnly)
            return hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Span;
        return opts.writableOnly ? BuiltinTypeSemantics::IsGpuWritableHandleKind(hk) : true;
    }
    if(baseName == "Array" && effective.templateArgs.size() >= 1u && effective.templateArgs[0].type){
        if(opts.bufferOrSpanOnly && effective.templateArgs.size() < 2u)
            return false;
        return ContainsGpuHandleFieldWithOptions(*effective.templateArgs[0].type, symbols, opts, depth + 1u);
    }
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && (!cls->isExtern || cls->isSlangStruct) && !cls->isGpuPipeline){
        const Span<const FieldDecl* const> fields = cls->orderedFields.empty()
            ? Span<const FieldDecl* const>(cls->fields.data(), cls->fields.size())
            : Span<const FieldDecl* const>(cls->orderedFields.data(), cls->orderedFields.size());
        for(const FieldDecl* f : fields){
            if(!f || f->isStatic || !f->type || (opts.skipConstFields && f->isConst))
                continue;
            const TypeRef* ft = cls->templateParams.empty()
                ? f->type
                : symbols.substituteTypeParams(f->type, cls->templateParams, &effective);
            if(ft && ContainsGpuHandleFieldWithOptions(*ft, symbols, opts, depth + 1u))
                return true;
        }
    }
    return false;
}

b8 GpuPartitionAnalyzer::ContainsGpuHandleField(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const b8 writableOnly,
    const u32 depth
)noexcept{
    return ContainsGpuHandleFieldWithOptions(
        typeRef,
        symbols,
        GpuHandleLeafOptions{
            .writableOnly = writableOnly,
            .includePtr = !writableOnly,
            .skipConstFields = writableOnly,
        },
        depth
    );
}

b8 GpuPartitionAnalyzer::ContainsGpuBufferOrSpanHandle(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const u32 depth
)noexcept{
    return ContainsGpuHandleFieldWithOptions(
        typeRef,
        symbols,
        GpuHandleLeafOptions{
            .bufferOrSpanOnly = true,
            .includePtr = false,
            .skipConstFields = true,
        },
        depth
    );
}

u32 GpuPartitionAnalyzer::CountGpuHandleLeaves(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const u32 depth
)noexcept{
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType)
        return 0u;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk == GpuHandleKind::Ptr)
        return 0u;
    if(hk != GpuHandleKind::None)
        return 1u;
    if(baseName == "Array" && effective.templateArgs.size() >= 2u && effective.templateArgs[0].type){
        u64 count = 0u;
        if(TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count))
            return static_cast<u32>(count) * CountGpuHandleLeaves(*effective.templateArgs[0].type, symbols, depth + 1u);
        return 0u;
    }
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && (!cls->isExtern || cls->isSlangStruct) && !cls->isGpuPipeline){
        const Span<const FieldDecl* const> fields = cls->orderedFields.empty()
            ? Span<const FieldDecl* const>(cls->fields.data(), cls->fields.size())
            : Span<const FieldDecl* const>(cls->orderedFields.data(), cls->orderedFields.size());
        u32 total = 0u;
        for(const FieldDecl* f : fields){
            if(!f || f->isStatic || !f->type)
                continue;
            const TypeRef* ft = cls->templateParams.empty()
                ? f->type
                : symbols.substituteTypeParams(f->type, cls->templateParams, &effective);
            if(ft)
                total += CountGpuHandleLeaves(*ft, symbols, depth + 1u);
        }
        return total;
    }
    return 0u;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_gpu_partition{

[[nodiscard]] b8 IsGpuPushConstantPassableTypeImpl(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    MStringView& outError,
    const u32 depth,
    const PushConstVisitFrame* const visitedClasses
)noexcept{
    if(depth > 16u){
        outError = "type nesting depth exceeded in GPU parameter";
        return false;
    }
    if(typeRef.isAuto || typeRef.isFuncType){
        outError = "GPU parameter type cannot be 'auto' or a function type";
        return false;
    }
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    if(effective.refMode != ParamPassingMode::None){
        outError = "GPU push-constant parameter cannot contain reference members";
        return false;
    }
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind != GpuHandleKind::None)
        return ValidateGpuHandleTypeRef(effective, handleKind, symbols, outError, visitedClasses, depth);
    if(baseName == "void" || baseName == "usize" || baseName == "isize"){
        outError = "GPU parameters cannot use 'void', 'usize', or 'isize' (use fixed-width 'u32' or 'u64')";
        return false;
    }
    if(IsShaderOnlyBuiltinType(baseName) || IsShaderOnlyBuiltinType(effective.name)){
        outError = "shader-only types ('VectorHalf', textures/buffers/raytracing handles) cannot be passed across the CPU/GPU boundary";
        return false;
    }
    if(BuiltinTypeSemantics::IsScalarType(baseName))
        return true;
    if(SymbolTable::IsSimdType(baseName) || SymbolTable::IsUnalignedVectorType(baseName))
        return true;
    if(symbols.findEnum(baseName) != nullptr)
        return true;
    if(baseName == "Array"){
        if(effective.templateArgs.size() < 2u || !effective.templateArgs[0].type){
            outError = "GPU parameter 'Array<T, N>' requires element type and positive constant extent";
            return false;
        }
        u64 count = 0u;
        if(!TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count)){
            outError = "GPU parameter 'Array<T, N>' extent must be a compile-time constant in [1, 1024]";
            return false;
        }
        if(!IsGpuPushConstantPassableTypeImpl(*effective.templateArgs[0].type, symbols, outError, depth + 1u, visitedClasses))
            return false;
        if(depth == 0u && GpuPartitionAnalyzer::CountGpuHandleLeaves(effective, symbols, 0u) > s_MaxGpuHandleArrayExtent){
            outError = "GPU parameter handle leaf count exceeds maximum supported limit (1024)";
            return false;
        }
        return true;
    }
    if(const ClassDecl* cls = symbols.findClass(baseName)){
        if((cls->isExtern && !cls->isSlangStruct) || cls->isGpuPipeline || cls->isArenaOwner || cls->needsClassArena
            || cls->isAbstract || cls->isExtensible || cls->concreteBase != nullptr || cls->hasExplicitDestructor
            || !cls->implementedInterfaces.empty()
            || !cls->assetTypeName.empty() || !cls->systemTypeName.empty() || !cls->subsystemTypeName.empty() || !cls->componentTypeName.empty()){
            outError = "GPU parameter class must be a plain value class without arena, inheritance, destructors, or interfaces";
            return false;
        }
        if(!cls->templateParams.empty() && effective.templateArgs.empty()){
            outError = "GPU parameter template class requires concrete type arguments";
            return false;
        }
        const PushConstVisitFrame nextFrame{ baseName, visitedClasses };
        for(const FieldDecl* f : cls->fields){
            if(!f || f->isStatic)
                continue;
            const TypeRef* fieldType = f->type;
            if(fieldType && !cls->templateParams.empty())
                fieldType = symbols.substituteTypeParams(*fieldType, cls->templateParams, effective.templateArgs);
            if(!fieldType || !IsGpuPushConstantPassableTypeImpl(*fieldType, symbols, outError, depth + 1u, &nextFrame))
                return false;
        }
        if(depth == 0u && GpuPartitionAnalyzer::CountGpuHandleLeaves(effective, symbols, 0u) > s_MaxGpuHandleArrayExtent){
            outError = "GPU parameter handle leaf count exceeds maximum supported limit (1024)";
            return false;
        }
        return true;
    }
    outError = "GPU push-constant parameter type is not portable between CPU and GPU";
    return false;
}

};

b8 GpuPartitionAnalyzer::IsGpuPushConstantPassableType(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    MStringView& outError,
    const u32 depth
)noexcept{
    return __hidden_adhd_gpu_partition::IsGpuPushConstantPassableTypeImpl(typeRef, symbols, outError, depth, nullptr);
}

b8 GpuPartitionAnalyzer::IsValidGpuKernelParam(
    const TypeRef& typeRef,
    const ParamPassingMode::Enum mode,
    const SymbolTable& symbols,
    MStringView& outError
)noexcept{
    if(typeRef.isAuto || typeRef.isFuncType){
        outError = "GPU parameter must have a concrete value or GPU handle type";
        return false;
    }
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);

    if(handleKind != GpuHandleKind::None){
        const b8 writable = BuiltinTypeSemantics::IsGpuWritableHandleKind(handleKind);
        if(writable && mode != ParamPassingMode::In && mode != ParamPassingMode::Mut && mode != ParamPassingMode::Out){
            outError = "writable GPU handle parameter must specify 'in', 'mut', or 'out'";
            return false;
        }
        if(!writable && mode != ParamPassingMode::In){
            outError = "read-only GPU handle parameter must use 'in'";
            return false;
        }
        return __hidden_adhd_gpu_partition::ValidateGpuHandleTypeRef(effective, handleKind, symbols, outError);
    }

    if(mode == ParamPassingMode::Out && !ContainsGpuHandleField(effective, symbols, true)){
        outError = "GPU value parameters cannot use 'out'; write outputs to a 'mut' or 'out' GPU handle";
        return false;
    }
    if(mode != ParamPassingMode::In && !((mode == ParamPassingMode::Mut || mode == ParamPassingMode::Out) && ContainsGpuHandleField(effective, symbols, true))){
        outError = "scalar/value parameters to GPU kernels must use 'in'; pass writable buffers as 'mut GpuSpan<T>', 'mut GpuBuffer<T>', or a struct with writable handle fields";
        return false;
    }
    return IsGpuPushConstantPassableType(effective, symbols, outError, 0u);
}

b8 GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(
    const ClassDecl& pipeline,
    const MethodDecl& stageMethod,
    const usize paramIndex,
    const ParamDecl& param,
    const SymbolTable& symbols
)noexcept{
    if(!param.shaderSemantic.empty()
        || param.hasVkLocation
        || param.isShaderPayload
        || param.isPatchConstantInput
        || param.geometryInputPrimitive != GeometryInputPrimitiveKind::None
        || (param.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u)
        return true;
    if(!param.type)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(param.type);
    const TypeRef& effective = unwrapped ? *unwrapped : *param.type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    if(__hidden_adhd_gpu_partition::IsMeshStageOutputType(baseName)
        || __hidden_adhd_gpu_partition::IsTessPatchType(baseName)
        || __hidden_adhd_gpu_partition::IsGeometryStreamType(baseName))
        return true;
    if((stageMethod.name == "miss" || stageMethod.name == "closesthit" || stageMethod.name == "anyhit" || stageMethod.name == "callable")
        && paramIndex == 0u
        && param.mode == ParamPassingMode::Mut
        && !BuiltinTypeSemantics::IsGpuHandleType(baseName))
    {
        return true;
    }
    if((stageMethod.name == "closesthit" || stageMethod.name == "anyhit")
        && (baseName == "BuiltInTriangleIntersectionAttributes"
            || (paramIndex == 1u && param.mode == ParamPassingMode::In && !BuiltinTypeSemantics::IsGpuHandleType(baseName) && symbols.findClass(baseName) != nullptr)))
    {
        return true;
    }

    if(paramIndex == 0u && param.mode == ParamPassingMode::In
        && !BuiltinTypeSemantics::IsGpuHandleType(baseName)
        && !ContainsGpuHandleField(effective, symbols, true)){
        const ClassDecl* paramCls = symbols.findClass(baseName);
        if(paramCls && (!paramCls->isExtern || paramCls->isSlangStruct) && !paramCls->isGpuPipeline){
            const auto hasStageIoFieldAttrs = [](const ClassDecl& cls)noexcept -> b8{
                for(const FieldDecl* f : cls.fields){
                    if(!f || f->isStatic)
                        continue;
                    if(!f->shaderSemantic.empty() || f->hasVkLocation || !f->vertexFormat.empty() || f->hasVertexBufferIndex || f->isVertexInstanced)
                        return true;
                }
                return false;
            };
            const auto resolvesToClass = [&](const TypeRef* const tr, const ClassDecl* const targetCls)noexcept -> b8{
                if(!tr || !targetCls)
                    return false;
                const TypeRef* unw = symbols.unwrapTypeAlias(tr);
                const TypeRef& eff = unw ? *unw : *tr;
                return symbols.findClass(symbols.resolveBaseTypeName(eff.name)) == targetCls;
            };
            if(stageMethod.name == "fragment"){
                if(hasStageIoFieldAttrs(*paramCls))
                    return true;
                if(const MethodDecl* gs = FindGpuPipelineStageMethod(pipeline, "geometry")){
                    for(const ParamDecl& gp : gs->params){
                        if(!gp.type)
                            continue;
                        const TypeRef* gu = symbols.unwrapTypeAlias(gp.type);
                        const TypeRef& gEff = gu ? *gu : *gp.type;
                        if(__hidden_adhd_gpu_partition::IsGeometryStreamType(symbols.resolveBaseTypeName(gEff.name))
                            && !gEff.templateArgs.empty() && resolvesToClass(gEff.templateArgs[0].type, paramCls)){
                            return true;
                        }
                    }
                }
                if(const TypeRef* meshVert = FindGpuPipelineMeshOutputElementType(pipeline, "OutputVertices", symbols)){
                    if(resolvesToClass(meshVert, paramCls))
                        return true;
                }
                if(const MethodDecl* ds = FindGpuPipelineStageMethod(pipeline, "domain")){
                    if(resolvesToClass(ds->returnType, paramCls))
                        return true;
                }
                if(const MethodDecl* vs = FindGpuPipelineStageMethod(pipeline, "vertex")){
                    if(resolvesToClass(vs->returnType, paramCls))
                        return true;
                }
                return false;
            }
            if(stageMethod.name == "vertex"){
                if(hasStageIoFieldAttrs(*paramCls))
                    return true;
                if(paramCls->isSlangStruct)
                    return false;
                for(const ParamDecl& vp : stageMethod.params){
                    if(vp.shaderSemantic == "SV_VertexID" || vp.shaderSemantic == "SV_InstanceID")
                        return false;
                }
                return true;
            }
        }
    }
    return false;
}

const MethodDecl* GpuPartitionAnalyzer::FindGpuPipelineStageMethod(const ClassDecl& pipeline, const MStringView stageName)noexcept{
    for(const MethodDecl* pm : pipeline.methods){
        if(pm && pm->access == AccessSpecifier::Public && !pm->isConstructor && !pm->isDestructor && !pm->isOperator && pm->hasBody && pm->name == stageName)
            return pm;
    }
    return nullptr;
}

const MethodDecl* GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(const ClassDecl& pipeline)noexcept{
    const MethodDecl* hsMethod = FindGpuPipelineStageMethod(pipeline, "hull");
    if(!hsMethod || hsMethod->patchConstantFunc.empty())
        return nullptr;
    for(const MethodDecl* pm : pipeline.methods){
        if(pm && pm->access == AccessSpecifier::Private && !pm->isConstructor && !pm->isDestructor && !pm->isOperator && pm->hasBody && pm->name == hsMethod->patchConstantFunc)
            return pm;
    }
    return nullptr;
}

const TypeRef* GpuPartitionAnalyzer::FindGpuPipelineMeshOutputElementType(
    const ClassDecl& pipeline,
    const MStringView outputWrapperName,
    const SymbolTable& symbols
)noexcept{
    const MethodDecl* msMethod = FindGpuPipelineStageMethod(pipeline, "mesh");
    if(!msMethod)
        return nullptr;
    for(const ParamDecl& p : msMethod->params){
        if(!p.type)
            continue;
        const TypeRef* pu = symbols.unwrapTypeAlias(p.type);
        const TypeRef& pEff = pu ? *pu : *p.type;
        if(symbols.resolveBaseTypeName(pEff.name) == outputWrapperName && pEff.templateArgs.size() >= 2u && pEff.templateArgs[0].type){
            const TypeRef* unwrappedElem = symbols.unwrapTypeAlias(pEff.templateArgs[0].type);
            return unwrappedElem ? unwrappedElem : pEff.templateArgs[0].type;
        }
    }
    return nullptr;
}

const ClassDecl* GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(const ClassDecl& pipeline, const SymbolTable& symbols)noexcept{
    const MethodDecl* vsMethod = FindGpuPipelineStageMethod(pipeline, "vertex");
    if(!vsMethod || vsMethod->params.empty() || vsMethod->params[0].mode != ParamPassingMode::In
        || !vsMethod->params[0].shaderSemantic.empty() || !vsMethod->params[0].type
        || !IsGpuPipelineStageIoParam(pipeline, *vsMethod, 0u, vsMethod->params[0], symbols)){
        return nullptr;
    }
    const TypeRef* vsInUnwrapped = symbols.unwrapTypeAlias(vsMethod->params[0].type);
    const MStringView vsInBase = symbols.resolveBaseTypeName(vsInUnwrapped ? vsInUnwrapped->name : vsMethod->params[0].type->name);
    const ClassDecl* cls = symbols.findClass(vsInBase);
    return (cls && !cls->isExtern && !cls->isGpuPipeline) ? cls : nullptr;
}

void GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(
    const ClassDecl& pipeline,
    const SymbolTable& symbols,
    MVector<GpuPipelineMergedParam>& outParams
){
    outParams.clear();
    const MethodDecl* const patchConstMethod = FindGpuPipelinePatchConstantMethod(pipeline);
    for(const MethodDecl* m : pipeline.methods){
        const b8 isPublicStage = m && m->access == AccessSpecifier::Public && !m->isConstructor && !m->isDestructor && !m->isOperator;
        const b8 isPatchConst = m && (m == patchConstMethod);
        if(!isPublicStage && !isPatchConst)
            continue;
        for(usize pi = 0u; pi < m->params.size(); ++pi){
            const ParamDecl& p = m->params[pi];
            if(!p.type || IsGpuPipelineStageIoParam(pipeline, *m, pi, p, symbols))
                continue;
            b8 alreadyPresent = false;
            for(GpuPipelineMergedParam& existing : outParams){
                if(existing.name == p.name){
                    if(existing.mode != p.mode)
                        existing.mode = ParamPassingMode::Mut;
                    existing.isGloballyCoherent = existing.isGloballyCoherent || p.isGloballyCoherent;
                    alreadyPresent = true;
                    break;
                }
            }
            if(alreadyPresent)
                continue;
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(p.type);
            const MStringView baseName = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : p.type->name);
            outParams.push_back(GpuPipelineMergedParam{
                p.mode,
                p.type,
                p.name,
                p.span,
                BuiltinTypeSemantics::ClassifyGpuHandleType(baseName),
                p.isRowMajor,
                p.isGloballyCoherent
            });
        }
    }
}

b8 GpuPartitionAnalyzer::ComputeGpuTypeLayout(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    usize& outSize,
    usize& outAlign,
    const u32 depth
)noexcept{
    outSize = 0u;
    outAlign = 1u;
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType || typeRef.refMode != ParamPassingMode::None)
        return false;

    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    if(effective.refMode != ParamPassingMode::None)
        return false;

    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind == GpuHandleKind::Span){
        outSize = 12u;
        outAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 4u;
        return true;
    }
    if(handleKind == GpuHandleKind::Ptr){
        outSize = 8u;
        outAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 8u;
        return true;
    }
    if(handleKind != GpuHandleKind::None){
        outSize = 4u;
        outAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 4u;
        return true;
    }

    if(baseName == "b8"){
        outSize = 4u;
        outAlign = 4u;
        return true;
    }
    if(baseName == "f16"){
        outSize = 2u;
        outAlign = 2u;
        return true;
    }
    if(const BuiltinScalarTypeInfo* scalarInfo = BuiltinTypeSemantics::FindBuiltinScalarType(baseName)){
        if(!scalarInfo->isFixedWidthInt && !scalarInfo->isFloat)
            return false;
        outSize = scalarInfo->byteSize;
        outAlign = scalarInfo->byteAlign;
        return true;
    }

    if(const EnumDecl* enumDecl = symbols.findEnum(baseName)){
        if(const BuiltinScalarTypeInfo* scalarInfo = BuiltinTypeSemantics::FindBuiltinScalarType(enumDecl->sizeTypeName)){
            outSize = scalarInfo->byteSize;
            outAlign = scalarInfo->byteAlign;
            return true;
        }
        outSize = 4u;
        outAlign = 4u;
        return true;
    }

    if(const BuiltinSimdVectorInfo* simdInfo = FindBuiltinSimdVectorType(baseName)){
        if(baseName == "VectorSingle"){
            outSize = 16u;
            outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? 4u : 16u;
            return true;
        }
        if(baseName == "VectorDouble"){
            outSize = 32u;
            outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? 8u : 32u;
            return true;
        }
        const usize elemSize = simdInfo->isDoubleReg ? 8u : 4u;
        outSize = 16u * (simdInfo->isDoubleReg ? 2u : 1u);
        if(simdInfo->lanes == 2u)
            outSize = elemSize * 2u;
        else if(simdInfo->lanes == 3u)
            outSize = simdInfo->isMixed ? (elemSize * 4u) : (elemSize * 3u);
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar)
            ? elemSize
            : ((simdInfo->lanes == 2u ? 2u : 4u) * elemSize);
        return true;
    }

    if(baseName == "f16x2" || baseName == "b8x2"){
        outSize = (baseName == "f16x2") ? 4u : 8u;
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? (baseName == "f16x2" ? 2u : 4u) : (baseName == "f16x2" ? 4u : 8u);
        return true;
    }
    if(baseName == "f16x3" || baseName == "b8x3"){
        outSize = (baseName == "f16x3") ? 6u : 12u;
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? (baseName == "f16x3" ? 2u : 4u) : (baseName == "f16x3" ? 8u : 16u);
        return true;
    }
    if(baseName == "f16x4" || baseName == "b8x4"){
        outSize = (baseName == "f16x4") ? 8u : 16u;
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? (baseName == "f16x4" ? 2u : 4u) : (baseName == "f16x4" ? 8u : 16u);
        return true;
    }

    if(const BuiltinUnalignedVectorInfo* uInfo = FindBuiltinUnalignedVectorType(baseName)){
        const usize elemSize = uInfo->isHalfFloat ? 2u : (uInfo->byteSize / uInfo->lanes);
        outSize = uInfo->byteSize;
        if(layoutKind == GpuDataLayoutKind::Scalar)
            outAlign = elemSize;
        else
            outAlign = (uInfo->lanes == 2u ? 2u : 4u) * elemSize;
        return true;
    }

    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseName)){
        const usize elemSize = matInfo->isDoubleReg ? 8u : 4u;
        const usize rows = (matInfo->elemCount == 9u || matInfo->elemCount == 12u) ? 3u : 4u;
        const usize cols = (matInfo->elemCount == 9u) ? 3u : 4u;
        if(layoutKind == GpuDataLayoutKind::Scalar){
            outAlign = elemSize;
            outSize = elemSize * rows * cols;
        }
        else{
            const usize rowAlign = 4u * elemSize;
            outAlign = rowAlign;
            outSize = rows * rowAlign;
        }
        return true;
    }

    if(baseName == "Array" && effective.templateArgs.size() >= 2u && effective.templateArgs[0].type){
        usize elemSize = 0u;
        usize elemAlign = 1u;
        if(!ComputeGpuTypeLayout(*effective.templateArgs[0].type, symbols, layoutKind, elemSize, elemAlign, depth + 1u))
            return false;
        u64 count = 0u;
        if(!TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count))
            return false;
        if(layoutKind == GpuDataLayoutKind::Std140)
            elemAlign = ::AlignUp(elemAlign, static_cast<usize>(16u));
        const usize stride = ::AlignUp(elemSize, elemAlign);
        outSize = stride * static_cast<usize>(count);
        outAlign = elemAlign;
        return true;
    }

    if(const ClassDecl* cls = symbols.findClass(baseName)){
        if((cls->isExtern && !cls->isSlangStruct) || cls->isGpuPipeline)
            return false;
        usize offset = 0u;
        usize maxAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 1u;
        const auto accumulateField = [&](const TypeRef& fieldType)noexcept -> b8{
            usize fSize = 0u;
            usize fAlign = 1u;
            if(!ComputeGpuTypeLayout(fieldType, symbols, layoutKind, fSize, fAlign, depth + 1u))
                return false;
            offset = ::AlignUp(offset, fAlign);
            offset += fSize;
            if(fAlign > maxAlign)
                maxAlign = fAlign;
            return true;
        };

        if(!cls->templateParams.empty()){
            if(effective.templateArgs.empty())
                return false;
            const ClassTemplateInstantiation* matchedInst = nullptr;
            const TypeComparator comparator(symbols);
            for(const ClassTemplateInstantiation* inst : symbols.translationUnit().templateInstantiations){
                if(inst && inst->templateDecl == cls && comparator.areTemplateArgListsEqual(inst->templateArgs, effective.templateArgs)){
                    matchedInst = inst;
                    break;
                }
            }
            if(matchedInst){
                u32 nextOrder = 0u;
                for(usize visitedCnt = 0u; visitedCnt < matchedInst->orderedFields.size(); ++visitedCnt){
                    const FieldDecl* nextF = nullptr;
                    for(const FieldDecl* f : matchedInst->orderedFields){
                        if(!f || f->originalIndex < nextOrder)
                            continue;
                        if(!nextF || f->originalIndex < nextF->originalIndex)
                            nextF = f;
                    }
                    if(!nextF)
                        break;
                    nextOrder = nextF->originalIndex + 1u;
                    if(nextF->isStatic || !nextF->type)
                        continue;
                    if(!accumulateField(*nextF->type))
                        return false;
                }
            }
            else{
                for(const FieldDecl* f : cls->fields){
                    if(!f || f->isStatic || !f->type)
                        continue;
                    const TypeRef* subType = symbols.substituteTypeParams(*f->type, cls->templateParams, effective.templateArgs);
                    if(!subType || !accumulateField(*subType))
                        return false;
                }
            }
        }
        else{
            for(const FieldDecl* f : cls->fields){
                if(!f || f->isStatic || !f->type)
                    continue;
                if(!accumulateField(*f->type))
                    return false;
            }
        }
        outAlign = maxAlign;
        outSize = ::AlignUp(offset, maxAlign);
        return true;
    }

    return false;
}

namespace __hidden_adhd_gpu_partition{

[[nodiscard]] b8 AccumulateGpuParamLayout(
    const TypeRef& type,
    const SymbolTable& symbols,
    usize& inOutOffset,
    usize& inOutMaxAlign
)noexcept{
    usize pSize = 0u;
    usize pAlign = 1u;
    if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(type, symbols, GpuDataLayoutKind::Scalar, pSize, pAlign))
        return false;
    inOutOffset = ::AlignUp(inOutOffset, pAlign);
    inOutOffset += pSize;
    if(pAlign > inOutMaxAlign)
        inOutMaxAlign = pAlign;
    return true;
}

}

usize GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(
    const MethodDecl& kernel,
    const SymbolTable& symbols
)noexcept{
    const u8 dim = (kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u) ? kernel.gpuKernelDim : 1u;
    usize offset = 4u * static_cast<usize>(dim);
    usize maxAlign = 4u;
    for(const ParamDecl& p : kernel.params){
        if(!p.type)
            continue;
        if(!__hidden_adhd_gpu_partition::AccumulateGpuParamLayout(*p.type, symbols, offset, maxAlign))
            return s_MaxGpuPushConstantBytes + 1u;
    }
    return ::AlignUp(offset, maxAlign);
}

usize GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(
    const ClassDecl& pipeline,
    const SymbolTable& symbols,
    MetaArena& arena
){
    MVector<GpuPipelineMergedParam> merged(arena);
    CollectGpuPipelineMergedParams(pipeline, symbols, merged);
    usize offset = 0u;
    usize maxAlign = 1u;
    for(const GpuPipelineMergedParam& mp : merged){
        if(!mp.type)
            continue;
        if(!__hidden_adhd_gpu_partition::AccumulateGpuParamLayout(*mp.type, symbols, offset, maxAlign))
            return s_MaxGpuPushConstantBytes + 1u;
    }
    return ::AlignUp(offset, maxAlign);
}

namespace __hidden_adhd_gpu_partition{

[[nodiscard]] b8 ValidateFieldListGpuAbiLayout(
    const MStringView structName,
    const Span<const FieldDecl* const> declOrderFields,
    const usize cppTotalSize,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    MString& outReason,
    const b8 checkTailStride,
    const u32 depth
){
    if(depth > 16u)
        return true;

    usize gpuOffset = 0u;
    usize maxGpuAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 1u;
    for(const FieldDecl* f : declOrderFields){
        if(!f || f->isStatic || !f->type)
            continue;
        usize fGpuSize = 0u;
        usize fGpuAlign = 1u;
        if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(*f->type, symbols, layoutKind, fGpuSize, fGpuAlign)){
            outReason.assign("GPU ABI layout cannot be verified on '");
            outReason.append(structName.data(), structName.size());
            outReason.push_back('.');
            outReason.append(f->name.data(), f->name.size());
            outReason.append("': unsupported GPU field type");
            return false;
        }
        gpuOffset = ::AlignUp(gpuOffset, fGpuAlign);
        if(f->resolvedOffset != gpuOffset){
            outReason.assign("GPU ABI mismatch on '");
            outReason.append(structName.data(), structName.size());
            outReason.push_back('.');
            outReason.append(f->name.data(), f->name.size());
            outReason.append("': C++ field offset (");
            AppendUnsignedDecimal(outReason, f->resolvedOffset);
            outReason.append(") diverges from GPU layout offset (");
            AppendUnsignedDecimal(outReason, gpuOffset);
            outReason.append(")");
            return false;
        }
        if(!GpuPartitionAnalyzer::ValidateGpuTypeAbiLayout(*f->type, symbols, layoutKind, outReason, true, depth + 1u))
            return false;
        gpuOffset += fGpuSize;
        if(fGpuAlign > maxGpuAlign)
            maxGpuAlign = fGpuAlign;
    }

    if(checkTailStride){
        const usize effectiveAlign = (layoutKind == GpuDataLayoutKind::Std140)
            ? ::AlignUp(maxGpuAlign, static_cast<usize>(16u))
            : maxGpuAlign;
        const usize gpuTotalSize = (gpuOffset == 0u) ? 0u : ::AlignUp(gpuOffset, effectiveAlign);
        if(gpuOffset > 0u && cppTotalSize != gpuTotalSize){
            outReason.assign("GPU ABI size/stride mismatch on '");
            outReason.append(structName.data(), structName.size());
            outReason.append("': C++ sizeof is ");
            AppendUnsignedDecimal(outReason, cppTotalSize);
            outReason.append(" bytes, but GPU layout stride is ");
            AppendUnsignedDecimal(outReason, gpuTotalSize);
            outReason.append(" bytes (check tail padding or alignment)");
            return false;
        }
    }
    return true;
}

[[nodiscard]] b8 HasUnresolvedTemplateTypeArg(const TypeRef& tr, const SymbolTable& symbols, const u32 depth = 0u)noexcept{
    if(depth > 16u)
        return false;
    for(const TypeArg& ta : tr.templateArgs){
        if(!ta.type)
            continue;
        const TypeRef* unw = symbols.unwrapTypeAlias(ta.type);
        const TypeRef& eff = unw ? *unw : *ta.type;
        const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
        if(!BuiltinTypeSemantics::IsBuiltinTypeName(baseName) && !symbols.hasTypeSymbol(baseName))
            return true;
        if(HasUnresolvedTemplateTypeArg(eff, symbols, depth + 1u))
            return true;
    }
    return false;
}

[[nodiscard]] b8 ValidateGpuStructAbiLayout(
    const ClassDecl& cls,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    MString& outReason,
    const b8 checkTailStride = true,
    const u32 depth = 0u
){
    if(depth > 16u || (cls.isExtern && (!cls.isSlangStruct || cls.hasExplicitLayout)) || cls.isGpuPipeline || !cls.templateParams.empty() || cls.isMaterialStruct() || cls.isMaterialPatch())
        return true;
    if(cls.isGpuOnly && cls.totalSize == 0u && !cls.fields.empty())
        return true;

    return ValidateFieldListGpuAbiLayout(
        cls.name,
        Span<const FieldDecl* const>(cls.fields.data(), cls.fields.size()),
        cls.totalSize,
        symbols,
        layoutKind,
        outReason,
        checkTailStride,
        depth
    );
}

}

b8 GpuPartitionAnalyzer::ValidateGpuTypeAbiLayout(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    MString& outReason,
    const b8 checkTailStride,
    const u32 depth
){
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType || typeRef.refMode != ParamPassingMode::None)
        return true;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    if(effective.refMode != ParamPassingMode::None)
        return true;

    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    if(baseName == "Array" && !effective.templateArgs.empty() && effective.templateArgs[0].type)
        return ValidateGpuTypeAbiLayout(*effective.templateArgs[0].type, symbols, layoutKind, outReason, true, depth + 1u);

    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if((hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Span || hk == GpuHandleKind::Ptr || hk == GpuHandleKind::Constant)
        && !effective.templateArgs.empty() && effective.templateArgs[0].type){
        return ValidateGpuTypeAbiLayout(*effective.templateArgs[0].type, symbols, GpuDataLayoutKind::Scalar, outReason, true, depth + 1u);
    }

    if(const ClassDecl* cls = symbols.findClass(baseName)){
        if((cls->isExtern && (!cls->isSlangStruct || cls->hasExplicitLayout)) || cls->isGpuPipeline)
            return true;
        if(cls->templateParams.empty())
            return __hidden_adhd_gpu_partition::ValidateGpuStructAbiLayout(*cls, symbols, layoutKind, outReason, checkTailStride, depth);
        if(!effective.templateArgs.empty()){
            const TypeComparator comparator(symbols);
            for(const ClassTemplateInstantiation* inst : symbols.translationUnit().templateInstantiations){
                if(!inst || inst->templateDecl != cls || !comparator.areTemplateArgListsEqual(inst->templateArgs, effective.templateArgs))
                    continue;
                if(cls->isGpuOnly && inst->totalSize == 0u && !inst->orderedFields.empty())
                    return true;
                MVector<const FieldDecl*> declOrderFields(symbols.arena());
                declOrderFields.reserve(inst->orderedFields.size());
                u32 nextOrder = 0u;
                for(usize visitedCnt = 0u; visitedCnt < inst->orderedFields.size(); ++visitedCnt){
                    const FieldDecl* nextF = nullptr;
                    for(const FieldDecl* f : inst->orderedFields){
                        if(!f || f->originalIndex < nextOrder)
                            continue;
                        if(!nextF || f->originalIndex < nextF->originalIndex)
                            nextF = f;
                    }
                    if(!nextF)
                        break;
                    nextOrder = nextF->originalIndex + 1u;
                    declOrderFields.push_back(nextF);
                }
                return __hidden_adhd_gpu_partition::ValidateFieldListGpuAbiLayout(
                    cls->name,
                    Span<const FieldDecl* const>(declOrderFields.data(), declOrderFields.size()),
                    inst->totalSize,
                    symbols,
                    layoutKind,
                    outReason,
                    checkTailStride,
                    depth
                );
            }
            if(__hidden_adhd_gpu_partition::HasUnresolvedTemplateTypeArg(effective, symbols))
                return true;
            outReason.assign("GPU ABI layout cannot be verified on uninstantiated template struct '");
            outReason.append(cls->name.data(), cls->name.size());
            outReason.push_back('\'');
            return false;
        }
    }
    return true;
}

b8 GpuPartitionAnalyzer::IsGpuHandleStructType(
    const TypeRef& typeRef,
    const SymbolTable& symbols
)noexcept{
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    return BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) == GpuHandleKind::None
        && ContainsGpuHandleField(effective, symbols, false);
}

b8 GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const u32 depth
)noexcept{
    if(depth > 16u || typeRef.isFuncType)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None){
        if(!BuiltinTypeSemantics::IsGpuHandleCpuKernelCompatible(hk))
            return false;
        if((hk == GpuHandleKind::Constant || hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer)
            && !effective.templateArgs.empty() && effective.templateArgs[0].type
            && ContainsGpuHandleField(*effective.templateArgs[0].type, symbols, false))
            return false;
        return true;
    }
    if(baseName == "Array"){
        if(effective.templateArgs.size() < 2u || !effective.templateArgs[0].type)
            return false;
        u64 count = 0u;
        if(!TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count))
            return false;
        return AreAllGpuHandleFieldsCpuCompatible(*effective.templateArgs[0].type, symbols, depth + 1u);
    }
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && (!cls->isExtern || cls->isSlangStruct) && !cls->isGpuPipeline && cls->templateParams.empty()){
        for(const FieldDecl* f : cls->fields){
            if(f && !f->isStatic && f->type && !AreAllGpuHandleFieldsCpuCompatible(*f->type, symbols, depth + 1u))
                return false;
        }
        return true;
    }
    return true;
}

b8 GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(
    const MethodDecl& kernel,
    const SymbolTable& symbols
)noexcept{
    for(const ParamDecl& p : kernel.params){
        if(p.type && IsGpuHandleStructType(*p.type, symbols))
            return true;
    }
    return false;
}

b8 GpuPartitionAnalyzer::HasCpuRunnerTemplatedStructParam(
    const ClassDecl& pipeline,
    const SymbolTable& symbols
)noexcept{
    const MethodDecl* computeMethod = FindGpuPipelineStageMethod(pipeline, "compute");
    if(!computeMethod)
        return false;
    for(usize pi = 0u; pi < computeMethod->params.size(); ++pi){
        const ParamDecl& p = computeMethod->params[pi];
        if(IsGpuPipelineStageIoParam(pipeline, *computeMethod, pi, p, symbols))
            continue;
        if(p.type && IsGpuHandleStructType(*p.type, symbols))
            return true;
    }
    return false;
}

GpuComputeSemanticKind::Enum GpuPartitionAnalyzer::ClassifyGpuComputeSemantic(const MStringView semantic)noexcept{
    const auto asciiEqIgnoreCase = [](const MStringView a, const MStringView b)noexcept -> b8{
        if(a.size() != b.size())
            return false;
        for(usize i = 0u; i < a.size(); ++i){
            const MChar ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<MChar>(a[i] + ('a' - 'A')) : a[i];
            const MChar cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<MChar>(b[i] + ('a' - 'A')) : b[i];
            if(ca != cb)
                return false;
        }
        return true;
    };
    if(asciiEqIgnoreCase(semantic, "SV_DispatchThreadID"))
        return GpuComputeSemanticKind::DispatchThreadId;
    if(asciiEqIgnoreCase(semantic, "SV_GroupID"))
        return GpuComputeSemanticKind::GroupId;
    if(asciiEqIgnoreCase(semantic, "SV_GroupThreadID"))
        return GpuComputeSemanticKind::GroupThreadId;
    if(asciiEqIgnoreCase(semantic, "SV_GroupIndex"))
        return GpuComputeSemanticKind::GroupIndex;
    return GpuComputeSemanticKind::None;
}

namespace __hidden_adhd_gpu_partition{

struct CpuRunnerAnalysisState{
    HashSet<const MethodDecl*, MetaArena> active;
    HashSet<const MethodDecl*, MetaArena> validated;
    MVector<const MethodDecl*>* outHelpers = nullptr;
    Span<const TemplateParamDecl> activeTemplateParams;
    Span<const TypeArg> activeTemplateArgs;

    explicit CpuRunnerAnalysisState(MetaArena& arena)noexcept
        : active(arena)
        , validated(arena)
    {}

    void recordHelper(const MethodDecl* m)noexcept{
        if(!outHelpers || !m)
            return;
        for(const MethodDecl* existing : *outHelpers){
            if(existing == m)
                return;
        }
        outHelpers->push_back(m);
    }
};

[[nodiscard]] b8 AreMethodParamsCpuRunnerCompatible(
    const ClassDecl* ownerPipeline,
    const MethodDecl& method,
    const SymbolTable& symbols,
    const b8 skipStageIo
)noexcept{
    for(usize pi = 0u; pi < method.params.size(); ++pi){
        const ParamDecl& p = method.params[pi];
        if(ownerPipeline && skipStageIo && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerPipeline, method, pi, p, symbols))
            continue;
        if(!p.type)
            return false;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(p.type);
        const TypeRef& effective = unwrapped ? *unwrapped : *p.type;
        const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
        if(hk != GpuHandleKind::None){
            if(!BuiltinTypeSemantics::IsGpuHandleCpuKernelCompatible(hk))
                return false;
            if((hk == GpuHandleKind::Constant || hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer)
                && !effective.templateArgs.empty() && effective.templateArgs[0].type
                && GpuPartitionAnalyzer::ContainsGpuHandleField(*effective.templateArgs[0].type, symbols, false))
                return false;
        }
        if(GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, symbols)){
            if(baseName != "Array"){
                const ClassDecl* pCls = symbols.findClass(baseName);
                if(!pCls || pCls->isExtern || pCls->isGpuPipeline || !pCls->templateParams.empty())
                    return false;
            }
            if(!GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(effective, symbols))
                return false;
        }
    }
    return true;
}

[[nodiscard]] b8 SupportsCpuKernelBodyImpl(
    const ClassDecl* ownerPipeline,
    const MethodDecl& callable,
    const SymbolTable& symbols,
    CpuRunnerAnalysisState& state,
    const b8 skipStageIo,
    const b8 allowGroupSync
)noexcept{
    if(!callable.hasBody || !callable.templateParams.empty())
        return false;
    if(state.validated.find(&callable) != state.validated.end())
        return true;
    if(!AreMethodParamsCpuRunnerCompatible(ownerPipeline, callable, symbols, skipStageIo))
        return false;
    if(!ownerPipeline && !callable.isGpuKernel && callable.returnType){
        const TypeRef* retUnw = symbols.unwrapTypeAlias(callable.returnType);
        const TypeRef& retEff = retUnw ? *retUnw : *callable.returnType;
        if(GpuPartitionAnalyzer::IsGpuHandleStructType(*callable.returnType, symbols)
            && !GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(retEff, symbols))
            return false;
    }
    if(!state.active.insert(&callable).second)
        return false;

    auto typeRefCpuOk = [&](const auto& self, const TypeRef& tr, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        const TypeRef* resolvedTr = !state.activeTemplateParams.empty()
            ? symbols.substituteTypeParams(tr, state.activeTemplateParams, state.activeTemplateArgs)
            : &tr;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedTr ? resolvedTr : &tr);
        const TypeRef& effective = unwrapped ? *unwrapped : (resolvedTr ? *resolvedTr : tr);
        const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
        if(baseName != "VectorHalf" && baseName != "RayDesc" && baseName != "RayQuery"
            && (IsShaderOnlyBuiltinType(effective.name) || IsShaderOnlyBuiltinType(baseName)))
            return false;
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
        if(hk != GpuHandleKind::None){
            if(!BuiltinTypeSemantics::IsGpuHandleCpuKernelCompatible(hk))
                return false;
            if((hk == GpuHandleKind::Constant || hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer)
                && !effective.templateArgs.empty() && effective.templateArgs[0].type
                && GpuPartitionAnalyzer::ContainsGpuHandleField(*effective.templateArgs[0].type, symbols, false))
                return false;
        }
        if(const ClassDecl* c = symbols.findClass(baseName); c && c->isGpuOnly)
            return false;
        if(const EnumDecl* e = symbols.findEnum(baseName); e && e->isGpuOnly)
            return false;
        for(const TypeArg& ta : effective.templateArgs){
            if(ta.type && !self(self, *ta.type, depth + 1u))
                return false;
        }
        return true;
    };

    const auto isSlangOnlyDecl = [](const auto* d)noexcept -> b8{
        return d && (d->isGpuOnly || (d->isExtern && d->isSlangExtern && !d->isCppExtern()));
    };

    auto exprCpuOk = [&](const auto& self, const auto& stmtCheck, const Expr& e)noexcept -> b8{
        if(e.kind == ExprKind::Lambda)
            return false;
        if(e.kind == ExprKind::Identifier){
            if(e.isBuiltinConstant){
                if(const BuiltinGlobalConstantInfo* c = FindBuiltinGlobalConstant(e.text);
                    c && c->isShaderOnly && !BuiltinTypeSemantics::IsGpuRayQueryCpuConstantName(e.text))
                    return false;
            }
            if(symbols.findShaderGlobal(e.text) != nullptr)
                return false;
            if(const Stmt* gc = symbols.findGlobalConstant(e.text); isSlangOnlyDecl(gc) || (gc && gc->hasVkConstantId))
                return false;
        }
        if(e.kind == ExprKind::ScopeAccess && !e.scopeChain.empty()){
            if(isSlangOnlyDecl(symbols.findEnum(e.scopeChain[0])) || isSlangOnlyDecl(symbols.findClass(e.scopeChain[0])))
                return false;
        }
        if(e.kind == ExprKind::Call && e.lhs){
            if(e.isGpuLoadMaterial() && e.resolvedMaterialInterface){
                auto checkMaterialClass = [&](const ClassDecl* const c)noexcept -> b8{
                    return c != nullptr && !isSlangOnlyDecl(c);
                };
                auto checkMaterialLoader = [&](const MethodDecl* const loadFn) -> b8{
                    if(!loadFn || IsDeclSlangOnly(loadFn) || loadFn->isGpuKernel)
                        return false;
                    if(loadFn->isExtern)
                        return loadFn->isCppExtern();
                    if(!SupportsCpuKernelBodyImpl(nullptr, *loadFn, symbols, state, false, allowGroupSync))
                        return false;
                    if(GpuPartitionAnalyzer::CallableNeedsWrappedCpuHelper(*loadFn, symbols))
                        state.recordHelper(loadFn);
                    return true;
                };
                if(!MaterialMetadataExtractor::VisitLoadMaterialDependencies(
                    *e.resolvedMaterialInterface,
                    e.arguments.size() == 1u,
                    true,
                    symbols,
                    symbols.arena(),
                    checkMaterialClass,
                    checkMaterialLoader
                ))
                    return false;
            }
            if(e.isGpuDispatchInterface()){
                if(!e.resolvedDispatchInterface || !e.resolvedCallee || isSlangOnlyDecl(e.resolvedDispatchInterface) || isSlangOnlyDecl(e.resolvedCallee))
                    return false;
                if(e.resolvedCallee->returnType){
                    if(!typeRefCpuOk(typeRefCpuOk, *e.resolvedCallee->returnType, 0u))
                        return false;
                    if(GpuPartitionAnalyzer::ContainsGpuHandleField(*e.resolvedCallee->returnType, symbols, false))
                        return false;
                }
                for(const ParamDecl& p : e.resolvedCallee->params){
                    if(!p.type)
                        continue;
                    if(!typeRefCpuOk(typeRefCpuOk, *p.type, 0u))
                        return false;
                    if(GpuPartitionAnalyzer::ContainsGpuHandleField(*p.type, symbols, false))
                        return false;
                }
                if(e.lhs->lhs){
                    for(const Expr* dispArg : e.lhs->lhs->arguments){
                        if(dispArg && !self(self, stmtCheck, *dispArg))
                            return false;
                    }
                }
                for(const Expr* arg : e.arguments){
                    if(arg && !self(self, stmtCheck, *arg))
                        return false;
                }
                return true;
            }
            if(e.lhs->kind == ExprKind::Identifier){
                const MStringView baseCallee = symbols.resolveBaseTypeName(e.lhs->text);
                if(!e.arguments.empty() && BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee) != GpuHandleKind::None)
                    return false;
                if(e.isBuiltinCall){
                    const MStringView callee = e.lhs->text;
                    const b8 isAllowedCpuQuery =
                        callee == "GpuIndex"
                        || callee == "GpuIndex2"
                        || callee == "GpuIndex3"
                        || BuiltinTypeSemantics::IsGpuWorkgroupIndexBuiltinName(callee)
                        || BuiltinTypeSemantics::IsGpuWaveQueryBuiltinName(callee);
                    if(!isAllowedCpuQuery){
                        if(BuiltinTypeSemantics::IsGpuGroupSyncBuiltinName(callee)){
                            if(!allowGroupSync || !e.arguments.empty())
                                return false;
                        }
                        else if(BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(callee)){
                            const usize expectedArgs = (callee == "WaveIsFirstLane")
                                ? 0u
                                : ((callee == "WaveReadLaneAt" || callee == "QuadReadLaneAt") ? 2u : 1u);
                            if(!allowGroupSync || e.arguments.size() != expectedArgs)
                                return false;
                        }
                        else if(BuiltinTypeSemantics::IsGpuMemoryBarrierOnlyBuiltinName(callee)
                            || BuiltinTypeSemantics::IsGpuInterlockedBuiltinName(callee)
                            || BuiltinTypeSemantics::IsGpuCpuCompatUtilityBuiltinName(callee)){
                            // Emulated natively on CPU via atomic fences, atomic_ref, or scalar/vector reductions.
                        }
                        else if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(callee); fnInfo && fnInfo->isShaderOnly)
                            return false;
                    }
                }
                else if(e.isUserCallableCall){
                    const usize argCount = e.arguments.size();
                    const MethodDecl* fn = (e.resolvedCallee && !e.resolvedCallee->declaringClass)
                        ? e.resolvedCallee
                        : symbols.findFreeFunction(e.lhs->text, &argCount);
                    if(!fn)
                        fn = symbols.findFreeFunction(e.lhs->text);
                    if(!fn)
                        return false;
                    if(fn->isExtern){
                        if(fn->isSlangExtern && !fn->isCppExtern())
                            return false;
                    }
                    else if(fn->isGpuKernel){
                        return false;
                    }
                    else if(GpuPartitionAnalyzer::CallableNeedsWrappedCpuHelper(*fn, symbols)){
                        if(!SupportsCpuKernelBodyImpl(nullptr, *fn, symbols, state, false, allowGroupSync))
                            return false;
                        state.recordHelper(fn);
                    }
                    else{
                        if(!SupportsCpuKernelBodyImpl(nullptr, *fn, symbols, state, false, allowGroupSync))
                            return false;
                    }
                }
            }
            else if(e.lhs->kind == ExprKind::ThisMember){
                if(!ownerPipeline)
                    return false;
                const usize argCount = e.arguments.size();
                const MethodDecl* m = (e.resolvedCallee && e.resolvedCallee->declaringClass == ownerPipeline)
                    ? e.resolvedCallee
                    : symbols.findClassMethod(*ownerPipeline, e.lhs->text, &argCount);
                if(!m)
                    m = symbols.findClassMethod(*ownerPipeline, e.lhs->text);
                if(!m || m->isExtern || m->access == AccessSpecifier::Public)
                    return false;
                if(!SupportsCpuKernelBodyImpl(ownerPipeline, *m, symbols, state, false, allowGroupSync))
                    return false;
                state.recordHelper(m);
            }
            else if(e.lhs->kind == ExprKind::MemberAccess && e.lhs->lhs && e.lhs->lhs->cachedTypeRef){
                const TypeRef* resolvedRecv = !state.activeTemplateParams.empty()
                    ? symbols.substituteTypeParams(*e.lhs->lhs->cachedTypeRef, state.activeTemplateParams, state.activeTemplateArgs)
                    : e.lhs->lhs->cachedTypeRef;
                const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedRecv);
                const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : resolvedRecv->name);
                const GpuHandleKind::Enum recvHk = BuiltinTypeSemantics::ClassifyGpuHandleType(recvBase);
                const MStringView mName = e.lhs->text;
                const b8 isCpuHandleMethod =
                    ((recvHk == GpuHandleKind::Span || recvHk == GpuHandleKind::Buffer)
                        && (mName == "loadUniform" || mName == "storeUniform" || BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)))
                    || ((recvHk == GpuHandleKind::RawBuffer || recvHk == GpuHandleKind::RWRawBuffer)
                        && BuiltinTypeSemantics::IsGpuRawBufferMethodCpuCompatible(mName))
                    || (recvHk == GpuHandleKind::Constant && (mName == "load" || mName == "loadUniform" || mName == "valid"))
                    || (BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(recvHk)
                        && BuiltinTypeSemantics::IsGpuTextureMethodCpuCompatible(mName))
                    || ((recvHk == GpuHandleKind::Sampler || recvHk == GpuHandleKind::SamplerComparison) && mName == "valid")
                    || (recvHk == GpuHandleKind::AccelStruct && (mName == "get" || mName == "getUniform" || mName == "valid"))
                    || recvBase == "RayQuery";
                if(!isCpuHandleMethod){
                    if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(recvBase, mName); recvInfo && recvInfo->isShaderOnly)
                        return false;
                }
                if(const ClassDecl* cls = symbols.findClass(recvBase)){
                    const usize argCount = e.arguments.size();
                    const MethodDecl* m = (e.resolvedCallee && e.resolvedCallee->declaringClass == cls)
                        ? e.resolvedCallee
                        : symbols.findClassMethod(*cls, mName, &argCount);
                    if(isSlangOnlyDecl(m))
                        return false;
                }
            }
            else if(e.lhs->kind == ExprKind::ScopeAccess && e.lhs->scopeChain.size() == 2u){
                if(const BuiltinFunctionInfo* scopedBuiltin = FindBuiltinScopedFunction(e.lhs->scopeChain[0], e.lhs->scopeChain[1]); scopedBuiltin && scopedBuiltin->isShaderOnly)
                    return false;
            }
        }
        if((e.kind == ExprKind::Binary || e.kind == ExprKind::Unary || e.kind == ExprKind::Index) && e.lhs && e.lhs->cachedTypeRef){
            const MStringView opSym = (e.kind == ExprKind::Index) ? OperatorSemantics::s_SubscriptSymbol : e.text;
            const usize arity = (e.kind == ExprKind::Unary) ? 0u : 1u;
            const TypeRef* resolvedRecv = !state.activeTemplateParams.empty()
                ? symbols.substituteTypeParams(*e.lhs->cachedTypeRef, state.activeTemplateParams, state.activeTemplateArgs)
                : e.lhs->cachedTypeRef;
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedRecv);
            const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : resolvedRecv->name);
            if(const ClassDecl* cls = symbols.findClass(recvBase)){
                const MethodDecl* opMethod = (e.resolvedCallee && e.resolvedCallee->declaringClass == cls)
                    ? e.resolvedCallee
                    : symbols.findClassOperator(*cls, opSym, &arity);
                if(opMethod){
                    if(isSlangOnlyDecl(opMethod))
                        return false;
                    if(!opMethod->isExtern && !SupportsCpuKernelBodyImpl(cls, *opMethod, symbols, state, false, allowGroupSync))
                        return false;
                }
            }
        }
        if(e.targetType && !typeRefCpuOk(typeRefCpuOk, *e.targetType, 0u))
            return false;
        if(e.lhs && !self(self, stmtCheck, *e.lhs))
            return false;
        if(e.rhs && !self(self, stmtCheck, *e.rhs))
            return false;
        for(const Expr* arg : e.arguments){
            if(arg && !self(self, stmtCheck, *arg))
                return false;
        }
        return true;
    };

    auto stmtCpuOk = [&](const auto& self, const Stmt& s)noexcept -> b8{
        if((s.isGroupShared && (!allowGroupSync || s.kind != StmtKind::VarDecl)) || s.kind == StmtKind::Discard || s.kind == StmtKind::GpuFor)
            return false;
        if((s.kind == StmtKind::VarDecl || s.kind == StmtKind::ForRange) && s.varType){
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(s.varType);
            const TypeRef& eff = unwrapped ? *unwrapped : *s.varType;
            if(GpuPartitionAnalyzer::IsGpuHandleStructType(*s.varType, symbols)
                && !GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(eff, symbols))
                return false;
        }
        if(s.varType && !typeRefCpuOk(typeRefCpuOk, *s.varType, 0u))
            return false;
        if(s.initStmt && !self(self, *s.initStmt))
            return false;
        if(s.condition && !exprCpuOk(exprCpuOk, self, *s.condition))
            return false;
        if(s.stepExpr && !exprCpuOk(exprCpuOk, self, *s.stepExpr))
            return false;
        if(s.expr && !exprCpuOk(exprCpuOk, self, *s.expr))
            return false;
        for(const Expr* a : s.arguments){
            if(a && !exprCpuOk(exprCpuOk, self, *a))
                return false;
        }
        for(const Stmt* sub : s.statements){
            if(sub && !self(self, *sub))
                return false;
        }
        for(const Stmt* sub : s.elseStatements){
            if(sub && !self(self, *sub))
                return false;
        }
        for(const SwitchCase& sc : s.switchCases){
            if(sc.matchExpr && !exprCpuOk(exprCpuOk, self, *sc.matchExpr))
                return false;
            for(const Stmt* sub : sc.statements){
                if(sub && !self(self, *sub))
                    return false;
            }
        }
        return true;
    };

    b8 bodyOk = true;
    for(const Stmt* s : callable.body){
        if(s && !stmtCpuOk(stmtCpuOk, *s)){
            bodyOk = false;
            break;
        }
    }
    state.active.erase(&callable);
    if(bodyOk)
        state.validated.insert(&callable);
    return bodyOk;
}

};

b8 GpuPartitionAnalyzer::SupportsCpuKernelRun(
    const MethodDecl& kernel,
    const SymbolTable& symbols,
    MVector<const MethodDecl*>* const outCpuHelpers,
    const Span<const TemplateParamDecl> activeTemplateParams,
    const Span<const TypeArg> activeTemplateArgs
)noexcept{
    if(outCpuHelpers)
        outCpuHelpers->clear();
    if(!kernel.isGpuKernel || !kernel.hasBody)
        return false;
    if(kernel.hasWaveSize && kernel.waveSize > 64u)
        return false;
    __hidden_adhd_gpu_partition::CpuRunnerAnalysisState state(symbols.arena());
    state.outHelpers = outCpuHelpers;
    state.activeTemplateParams = activeTemplateParams;
    state.activeTemplateArgs = activeTemplateArgs;
    return __hidden_adhd_gpu_partition::SupportsCpuKernelBodyImpl(nullptr, kernel, symbols, state, false, true);
}

b8 GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(
    const ClassDecl& pipeline,
    const SymbolTable& symbols,
    MVector<const MethodDecl*>* const outCpuHelpers,
    const Span<const TemplateParamDecl> activeTemplateParams,
    const Span<const TypeArg> activeTemplateArgs
)noexcept{
    if(outCpuHelpers)
        outCpuHelpers->clear();
    if(!pipeline.isGpuPipeline)
        return false;
    const MethodDecl* computeMethod = FindGpuPipelineStageMethod(pipeline, "compute");
    if(!computeMethod || !computeMethod->hasBody)
        return false;
    if(computeMethod->hasWaveSize && computeMethod->waveSize > 64u)
        return false;

    for(usize pi = 0u; pi < computeMethod->params.size(); ++pi){
        const ParamDecl& p = computeMethod->params[pi];
        if(!IsGpuPipelineStageIoParam(pipeline, *computeMethod, pi, p, symbols))
            continue;
        const GpuComputeSemanticKind::Enum sem = ClassifyGpuComputeSemantic(p.shaderSemantic);
        if(sem == GpuComputeSemanticKind::None || !p.type)
            return false;
        const TypeRef* unw = symbols.unwrapTypeAlias(p.type);
        const MStringView baseName = symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
        if(sem == GpuComputeSemanticKind::GroupIndex){
            if(baseName != "u32")
                return false;
        }
        else if(baseName != "u32" && baseName != "u32x2u" && baseName != "u32x3u"){
            return false;
        }
    }

    __hidden_adhd_gpu_partition::CpuRunnerAnalysisState state(symbols.arena());
    state.outHelpers = outCpuHelpers;
    state.activeTemplateParams = activeTemplateParams;
    state.activeTemplateArgs = activeTemplateArgs;
    return __hidden_adhd_gpu_partition::SupportsCpuKernelBodyImpl(&pipeline, *computeMethod, symbols, state, true, true);
}

b8 GpuPartitionAnalyzer::CpuRunnerHasGroupShared(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* ownerPipeline
)noexcept{
    const MethodDecl* target = ownerPipeline ? FindGpuPipelineStageMethod(*ownerPipeline, "compute") : &callable;
    if(!target)
        return false;
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    auto scanMethod = [&](const auto& selfMethod, const MethodDecl& m)noexcept -> b8{
        if(!visited.insert(&m).second)
            return false;
        auto hasInExpr = [&](const auto& selfExpr, const Expr& e)noexcept -> b8{
            if(e.kind == ExprKind::Call && e.lhs && e.isUserCallableCall){
                const usize argCount = e.arguments.size();
                const MethodDecl* calleeFn = nullptr;
                if(e.lhs->kind == ExprKind::Identifier && !e.isBuiltinCall){
                    calleeFn = (e.resolvedCallee && !e.resolvedCallee->declaringClass)
                        ? e.resolvedCallee
                        : symbols.findFreeFunction(e.lhs->text, &argCount);
                    if(!calleeFn)
                        calleeFn = symbols.findFreeFunction(e.lhs->text);
                }
                else if(e.lhs->kind == ExprKind::ThisMember && ownerPipeline){
                    calleeFn = (e.resolvedCallee && e.resolvedCallee->declaringClass == ownerPipeline)
                        ? e.resolvedCallee
                        : symbols.findClassMethod(*ownerPipeline, e.lhs->text, &argCount);
                    if(!calleeFn)
                        calleeFn = symbols.findClassMethod(*ownerPipeline, e.lhs->text);
                }
                if(calleeFn && calleeFn->hasBody && !calleeFn->isExtern && !calleeFn->isGpuKernel && selfMethod(selfMethod, *calleeFn))
                    return true;
            }
            if(e.lhs && selfExpr(selfExpr, *e.lhs))
                return true;
            if(e.rhs && selfExpr(selfExpr, *e.rhs))
                return true;
            for(const Expr* arg : e.arguments){
                if(arg && selfExpr(selfExpr, *arg))
                    return true;
            }
            return false;
        };
        auto hasInStmt = [&](const auto& selfStmt, const Stmt& s)noexcept -> b8{
            if(s.kind == StmtKind::VarDecl && s.isGroupShared)
                return true;
            if(s.initStmt && selfStmt(selfStmt, *s.initStmt))
                return true;
            if(s.condition && hasInExpr(hasInExpr, *s.condition))
                return true;
            if(s.stepExpr && hasInExpr(hasInExpr, *s.stepExpr))
                return true;
            if(s.expr && hasInExpr(hasInExpr, *s.expr))
                return true;
            for(const Expr* a : s.arguments){
                if(a && hasInExpr(hasInExpr, *a))
                    return true;
            }
            for(const Stmt* sub : s.statements){
                if(sub && selfStmt(selfStmt, *sub))
                    return true;
            }
            for(const Stmt* sub : s.elseStatements){
                if(sub && selfStmt(selfStmt, *sub))
                    return true;
            }
            for(const SwitchCase& sc : s.switchCases){
                if(sc.matchExpr && hasInExpr(hasInExpr, *sc.matchExpr))
                    return true;
                for(const Stmt* sub : sc.statements){
                    if(sub && selfStmt(selfStmt, *sub))
                        return true;
                }
            }
            return false;
        };
        for(const Stmt* s : m.body){
            if(s && hasInStmt(hasInStmt, *s))
                return true;
        }
        return false;
    };
    return scanMethod(scanMethod, *target);
}

namespace __hidden_adhd_gpu_partition{
template<typename PredT>
[[nodiscard]] b8 ExprContainsBuiltinImpl(
    const Expr& expr,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept;

template<typename PredT>
[[nodiscard]] b8 StmtContainsBuiltinImpl(
    const Stmt& stmt,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept;

template<typename PredT>
[[nodiscard]] b8 MethodContainsBuiltinImpl(
    const MethodDecl& m,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept{
    if(!visitedMethods.insert(&m).second)
        return false;
    for(const Stmt* s : m.body){
        if(s && StmtContainsBuiltinImpl(*s, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    return false;
}

template<typename PredT>
[[nodiscard]] b8 ExprContainsBuiltinImpl(
    const Expr& expr,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept{
    if(expr.kind == ExprKind::Call && expr.lhs){
        if(expr.isBuiltinCall && expr.lhs->kind == ExprKind::Identifier){
            if(pred(expr.lhs->text))
                return true;
        }
        else if(recurseHelpers && expr.isUserCallableCall){
            const usize argCount = expr.arguments.size();
            const MethodDecl* calleeFn = nullptr;
            if(expr.lhs->kind == ExprKind::Identifier){
                calleeFn = symbols.findFreeFunction(expr.lhs->text, &argCount);
                if(!calleeFn)
                    calleeFn = symbols.findFreeFunction(expr.lhs->text);
            }
            else if(expr.lhs->kind == ExprKind::ThisMember && ownerPipeline){
                calleeFn = symbols.findClassMethod(*ownerPipeline, expr.lhs->text, &argCount);
                if(!calleeFn)
                    calleeFn = symbols.findClassMethod(*ownerPipeline, expr.lhs->text);
            }
            if(calleeFn && calleeFn->hasBody && !calleeFn->isExtern && !calleeFn->isGpuKernel
                && MethodContainsBuiltinImpl(*calleeFn, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
                return true;
        }
    }
    if(expr.lhs && ExprContainsBuiltinImpl(*expr.lhs, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(expr.rhs && ExprContainsBuiltinImpl(*expr.rhs, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    for(const Expr* arg : expr.arguments){
        if(arg && ExprContainsBuiltinImpl(*arg, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    return false;
}

template<typename PredT>
[[nodiscard]] b8 StmtContainsBuiltinImpl(
    const Stmt& stmt,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept{
    if(stmt.initStmt && StmtContainsBuiltinImpl(*stmt.initStmt, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(stmt.condition && ExprContainsBuiltinImpl(*stmt.condition, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(stmt.stepExpr && ExprContainsBuiltinImpl(*stmt.stepExpr, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(stmt.expr && ExprContainsBuiltinImpl(*stmt.expr, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    for(const Expr* a : stmt.arguments){
        if(a && ExprContainsBuiltinImpl(*a, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    for(const Stmt* sub : stmt.statements){
        if(sub && StmtContainsBuiltinImpl(*sub, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    for(const Stmt* sub : stmt.elseStatements){
        if(sub && StmtContainsBuiltinImpl(*sub, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    for(const SwitchCase& sc : stmt.switchCases){
        if(sc.matchExpr && ExprContainsBuiltinImpl(*sc.matchExpr, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
        for(const Stmt* sub : sc.statements){
            if(sub && StmtContainsBuiltinImpl(*sub, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
                return true;
        }
    }
    return false;
}

template<typename PredT>
[[nodiscard]] b8 CpuRunnerBodyContainsBuiltin(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 usePipelineComputeStage,
    const b8 recurseHelpers,
    const PredT& pred
)noexcept{
    const MethodDecl* target = (usePipelineComputeStage && ownerPipeline) ? GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*ownerPipeline, "compute") : &callable;
    if(!target)
        return false;
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    return MethodContainsBuiltinImpl(*target, symbols, ownerPipeline, recurseHelpers, pred, visited);
}
}

b8 GpuPartitionAnalyzer::CpuRunnerUsesGroupSync(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyContainsBuiltin(
        callable,
        symbols,
        ownerPipeline,
        true,
        true,
        [](const MStringView name)noexcept{ return BuiltinTypeSemantics::IsGpuGroupSyncBuiltinName(name); }
    );
}

b8 GpuPartitionAnalyzer::CpuRunnerUsesWaveSync(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyContainsBuiltin(
        callable,
        symbols,
        ownerPipeline,
        true,
        true,
        [](const MStringView name)noexcept{ return BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(name); }
    );
}

b8 GpuPartitionAnalyzer::StatementsContainWaveSync(
    const Span<const Stmt* const> stmts,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    const auto pred = [](const MStringView name)noexcept{ return BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(name); };
    for(const Stmt* s : stmts){
        if(s && __hidden_adhd_gpu_partition::StmtContainsBuiltinImpl(*s, symbols, ownerPipeline, true, pred, visited))
            return true;
    }
    return false;
}

b8 GpuPartitionAnalyzer::StmtContainsWaveSync(
    const Stmt& stmt,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    const auto pred = [](const MStringView name)noexcept{ return BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(name); };
    return __hidden_adhd_gpu_partition::StmtContainsBuiltinImpl(stmt, symbols, ownerPipeline, true, pred, visited);
}

b8 GpuPartitionAnalyzer::ExprContainsWaveSync(
    const Expr& expr,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    const auto pred = [](const MStringView name)noexcept{ return BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(name); };
    return __hidden_adhd_gpu_partition::ExprContainsBuiltinImpl(expr, symbols, ownerPipeline, true, pred, visited);
}

b8 GpuPartitionAnalyzer::CpuRunnerUsesWorkgroupCoords(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyContainsBuiltin(
        callable,
        symbols,
        ownerPipeline,
        true,
        true,
        [](const MStringView name)noexcept{
            return BuiltinTypeSemantics::IsGpuWorkgroupIndexBuiltinName(name)
                || BuiltinTypeSemantics::IsGpuWaveBuiltinName(name);
        }
    );
}

b8 GpuPartitionAnalyzer::CpuHelperNeedsCoroutine(
    const MethodDecl& helper,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyContainsBuiltin(
        helper,
        symbols,
        ownerPipeline,
        false,
        true,
        [](const MStringView name)noexcept{
            return BuiltinTypeSemantics::IsGpuGroupSyncBuiltinName(name)
                || BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(name);
        }
    );
}

b8 GpuPartitionAnalyzer::CallableNeedsWrappedCpuHelper(const MethodDecl& fn, const SymbolTable& symbols)noexcept{
    if(fn.isGpuOnly)
        return true;
    if(fn.returnType){
        const TypeRef* retUnw = symbols.unwrapTypeAlias(fn.returnType);
        const TypeRef& retEff = retUnw ? *retUnw : *fn.returnType;
        const MStringView retBase = symbols.resolveBaseTypeName(retEff.name);
        if(BuiltinTypeSemantics::ClassifyGpuHandleType(retBase) != GpuHandleKind::None
            || IsGpuHandleStructType(*fn.returnType, symbols))
            return true;
    }
    for(const ParamDecl& p : fn.params){
        if(!p.type)
            continue;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(p.type);
        const TypeRef& eff = unwrapped ? *unwrapped : *p.type;
        const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
        if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) != GpuHandleKind::None
            || IsGpuHandleStructType(*p.type, symbols))
            return true;
    }
    auto stmtsHaveHandleLocal = [&](const auto& self, const Span<const Stmt* const> stmts)noexcept -> b8{
        for(const Stmt* s : stmts){
            if(!s)
                continue;
            if((s->kind == StmtKind::VarDecl || s->kind == StmtKind::ForRange) && s->varType){
                if(BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(s->varType->name)) != GpuHandleKind::None
                    || ContainsGpuHandleField(*s->varType, symbols, false))
                    return true;
            }
            if(!s->statements.empty() && self(self, s->statements))
                return true;
            if(!s->elseStatements.empty() && self(self, s->elseStatements))
                return true;
            for(const SwitchCase& sc : s->switchCases){
                if(!sc.statements.empty() && self(self, sc.statements))
                    return true;
            }
        }
        return false;
    };
    if(fn.hasBody && stmtsHaveHandleLocal(stmtsHaveHandleLocal, fn.body))
        return true;
    return CpuRunnerHasGroupShared(fn, symbols)
        || CpuRunnerUsesGroupSync(fn, symbols)
        || CpuRunnerUsesWaveSync(fn, symbols)
        || CpuRunnerUsesWorkgroupCoords(fn, symbols);
}

b8 GpuPartitionAnalyzer::ValidateGpuRecursion(
    const TranslationUnit& unit,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& errors
){
    struct Edge{
        const MethodDecl* callee = nullptr;
        SourceSpan span;
    };

    MVector<const MethodDecl*> nodes(arena);
    HashMap<const MethodDecl*, const ClassDecl*, MetaArena> ownerByMethod(arena);
    HashMap<const MethodDecl*, u8, MetaArena> visitState(arena);

    const auto registerMethod = [&](const MethodDecl* m, const ClassDecl* owner){
        if(!m || !m->isGpuReachable || m->isExtern || !m->hasBody || m->isDestructor)
            return;
        if(visitState.emplace(m, 0u).second){
            nodes.push_back(m);
            if(owner)
                ownerByMethod.emplace(m, owner);
        }
    };

    for(const MethodDecl* fn : unit.freeFunctions)
        registerMethod(fn, nullptr);
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable || cls->isExtern)
            continue;
        for(const MethodDecl* m : cls->methods)
            registerMethod(m, cls);
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel)
            registerMethod(inst->concreteKernel, nullptr);
        if(inst->concretePipeline && inst->concretePipeline->isGpuReachable){
            for(const MethodDecl* cm : inst->concretePipeline->methods)
                registerMethod(cm, inst->concretePipeline);
        }
    }

    auto collectEdgesFromMethod = [&](const MethodDecl& caller, MVector<Edge>& outEdges){
        const ClassDecl* callerOwner = nullptr;
        if(const auto it = ownerByMethod.find(&caller); it != ownerByMethod.end())
            callerOwner = it.value();

        auto pushUnique = [&](const MethodDecl* callee, const SourceSpan span){
            if(!callee || !callee->isGpuReachable || callee->isExtern || !callee->hasBody || callee->isDestructor)
                return;
            for(const Edge& existing : outEdges){
                if(existing.callee == callee)
                    return;
            }
            outEdges.push_back(Edge{ callee, span });
        };

        auto scanStmt = [&](const auto& selfStmt, const Stmt& s) -> void{
            auto scanExpr = [&](const auto& selfExpr, const Expr& e) -> void{
                if(e.kind == ExprKind::Call && e.isGpuDispatchInterface() && e.resolvedDispatchInterface){
                    for(const ResolvedInterfaceDispatchTable& table : unit.interfaceDispatchTables){
                        if(table.iface != e.resolvedDispatchInterface)
                            continue;
                        for(const ResolvedInterfaceDispatchEntry& entry : table.entries){
                            if(!entry.implClass || !e.resolvedCallee)
                                continue;
                            for(const MethodDecl* cm : entry.implClass->methods){
                                if(cm && !cm->isConstructor && !cm->isDestructor
                                    && cm->name == e.resolvedCallee->name
                                    && cm->params.size() == e.resolvedCallee->params.size()){
                                    pushUnique(cm, e.span);
                                }
                            }
                        }
                    }
                }
                else if(e.kind == ExprKind::Call && !e.isGpuDispatchLike()){
                    if(e.resolvedCallee){
                        pushUnique(e.resolvedCallee, e.span);
                    }
                    else if(!e.isBuiltinCall && e.lhs){
                        const usize argCount = e.arguments.size();
                        if(e.lhs->kind == ExprKind::Identifier && e.isUserCallableCall){
                            MVector<MethodDecl*> overloads(arena);
                            symbols.collectFreeFunctionOverloads(e.lhs->text, overloads);
                            for(const MethodDecl* fn : overloads){
                                if(fn && fn->acceptsArgCount(argCount))
                                    pushUnique(fn, e.span);
                            }
                        }
                        else if(e.lhs->kind == ExprKind::Identifier && !e.isUserCallableCall){
                            const MStringView baseCallee = symbols.resolveBaseTypeName(e.lhs->text);
                            if(const ClassDecl* cls = symbols.findClass(baseCallee)){
                                for(const MethodDecl* m : cls->methods){
                                    if(m && m->isConstructor && m->acceptsArgCount(argCount))
                                        pushUnique(m, e.span);
                                }
                            }
                        }
                        else if(e.lhs->kind == ExprKind::ThisMember && callerOwner){
                            for(const MethodDecl* m : callerOwner->methods){
                                if(m && !m->isConstructor && !m->isDestructor && m->name == e.lhs->text && m->acceptsArgCount(argCount))
                                    pushUnique(m, e.span);
                            }
                        }
                        else if(e.lhs->kind == ExprKind::MemberAccess && e.lhs->lhs && e.lhs->lhs->cachedTypeRef){
                            const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->lhs->cachedTypeRef);
                            const MStringView recvBase = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->lhs->cachedTypeRef->name);
                            if(const ClassDecl* recvCls = symbols.findClass(recvBase)){
                                for(const MethodDecl* m : recvCls->methods){
                                    if(m && !m->isConstructor && !m->isDestructor && m->name == e.lhs->text && m->acceptsArgCount(argCount))
                                        pushUnique(m, e.span);
                                }
                            }
                        }
                        else if(e.lhs->kind == ExprKind::ScopeAccess && e.lhs->scopeChain.size() == 2u){
                            if(const ClassDecl* cls = symbols.findClass(symbols.resolveBaseTypeName(e.lhs->scopeChain[0]))){
                                for(const MethodDecl* m : cls->methods){
                                    if(m && m->isStatic && m->name == e.lhs->scopeChain[1] && m->acceptsArgCount(argCount))
                                        pushUnique(m, e.span);
                                }
                            }
                        }
                    }
                }
                else if(e.kind == ExprKind::Binary || e.kind == ExprKind::Unary || e.kind == ExprKind::Index){
                    if(e.resolvedCallee){
                        pushUnique(e.resolvedCallee, e.span);
                    }
                    else if(!e.isBuiltinCall && e.lhs && e.lhs->cachedTypeRef){
                        const MStringView opSym = (e.kind == ExprKind::Index) ? OperatorSemantics::s_SubscriptSymbol : e.text;
                        const usize arity = (e.kind == ExprKind::Unary) ? 0u : 1u;
                        const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->cachedTypeRef);
                        const MStringView recvBase = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->cachedTypeRef->name);
                        if(const ClassDecl* recvCls = symbols.findClass(recvBase)){
                            if(const MethodDecl* opM = symbols.findClassOperator(*recvCls, opSym, &arity))
                                pushUnique(opM, e.span);
                        }
                    }
                }
                if(e.lhs) selfExpr(selfExpr, *e.lhs);
                if(e.rhs) selfExpr(selfExpr, *e.rhs);
                for(const Expr* arg : e.arguments){
                    if(arg) selfExpr(selfExpr, *arg);
                }
                for(const Stmt* ls : e.lambdaBody){
                    if(ls) selfStmt(selfStmt, *ls);
                }
            };

            if(s.kind == StmtKind::VarDecl && s.isCtorInit && s.varType){
                const TypeRef* unw = symbols.unwrapTypeAlias(s.varType);
                const MStringView clsBase = symbols.resolveBaseTypeName(unw ? unw->name : s.varType->name);
                if(const ClassDecl* cls = symbols.findClass(clsBase)){
                    for(const MethodDecl* m : cls->methods){
                        if(m && m->isConstructor && m->acceptsArgCount(s.arguments.size()))
                            pushUnique(m, s.span);
                    }
                }
            }

            if(s.kind == StmtKind::GpuFor){
                if(s.gpuCommandExpr) scanExpr(scanExpr, *s.gpuCommandExpr);
                if(s.gpuCpuThresholdExpr) scanExpr(scanExpr, *s.gpuCpuThresholdExpr);
                for(const Expr* a : s.arguments){
                    if(a) scanExpr(scanExpr, *a);
                }
                return;
            }
            if(s.initStmt) selfStmt(selfStmt, *s.initStmt);
            if(s.condition) scanExpr(scanExpr, *s.condition);
            if(s.stepExpr) scanExpr(scanExpr, *s.stepExpr);
            if(s.expr) scanExpr(scanExpr, *s.expr);
            for(const Expr* a : s.arguments){
                if(a) scanExpr(scanExpr, *a);
            }
            for(const Stmt* sub : s.statements){
                if(sub) selfStmt(selfStmt, *sub);
            }
            for(const Stmt* sub : s.elseStatements){
                if(sub) selfStmt(selfStmt, *sub);
            }
            for(const SwitchCase& sc : s.switchCases){
                if(sc.matchExpr) scanExpr(scanExpr, *sc.matchExpr);
                for(const Stmt* sub : sc.statements){
                    if(sub) selfStmt(selfStmt, *sub);
                }
            }
        };

        for(const Stmt* s : caller.body){
            if(s)
                scanStmt(scanStmt, *s);
        }
    };

    b8 ok = true;
    auto dfs = [&](const auto& self, const MethodDecl* caller) -> void{
        visitState[caller] = 1u;
        MVector<Edge> edges(arena);
        collectEdgesFromMethod(*caller, edges);
        for(const Edge& edge : edges){
            const auto stIt = visitState.find(edge.callee);
            if(stIt == visitState.end())
                continue;
            if(stIt.value() == 1u){
                ReportAdhdDiagnostic(arena, errors, edge.span, "recursion is not supported in GPU/shader code");
                ok = false;
            }
            else if(stIt.value() == 0u){
                self(self, edge.callee);
            }
        }
        visitState[caller] = 2u;
    };

    for(const MethodDecl* m : nodes){
        if(visitState[m] == 0u)
            dfs(dfs, m);
    }

    return ok;
}

void GpuPartitionAnalyzer::CollectReferencedVkConstantDecls(
    const MethodDecl* const kernel,
    const ClassDecl* const pipeline,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<const Stmt*>& outDecls
){
    outDecls.clear();
    HashSet<const MethodDecl*, MetaArena> visitedMethods(arena);
    HashSet<const Stmt*, MetaArena> visitedGlobals(arena);
    HashSet<const Stmt*, MetaArena> collectedSet(arena);

    auto visitMethod = [&](const auto& selfMethod, const MethodDecl& method, const ClassDecl* ownerCls) -> void{
        if(!visitedMethods.insert(&method).second)
            return;

        auto markConstIdent = [&](const MStringView text) -> void{
            if(text.empty() || IsAsciiDigit(text[0]))
                return;
            if(const Stmt* gc = symbols.findGlobalConstant(text); gc && visitedGlobals.insert(gc).second){
                if(gc->hasVkConstantId && collectedSet.insert(gc).second)
                    outDecls.push_back(gc);
            }
        };

        if(method.hasWaveSize)
            markConstIdent(method.waveSizeText);
        if(method.hasNumThreads){
            for(const MStringView dimText : method.numThreads)
                markConstIdent(dimText);
        }
        markConstIdent(method.outputControlPointsText);
        markConstIdent(method.maxTessFactorText);
        markConstIdent(method.maxVertexCountText);
        markConstIdent(method.geometryInstanceCountText);

        if(method.name == "hull" && !method.patchConstantFunc.empty()){
            if(ownerCls){
                for(const MethodDecl* cm : ownerCls->methods){
                    if(cm && cm->name == method.patchConstantFunc)
                        selfMethod(selfMethod, *cm, ownerCls);
                }
            }
            MVector<MethodDecl*> overloads(arena);
            symbols.collectFreeFunctionOverloads(method.patchConstantFunc, overloads);
            for(const MethodDecl* fn : overloads){
                if(fn)
                    selfMethod(selfMethod, *fn, nullptr);
            }
        }

        auto scanStmt = [&](const auto& selfStmt, const Stmt& s) -> void{
            auto scanExpr = [&](const auto& selfExpr, const Expr& e) -> void{
                if(e.kind == ExprKind::Identifier && !e.isBuiltinConstant){
                    if(const Stmt* gc = symbols.findGlobalConstant(e.text)){
                        if(gc->hasVkConstantId){
                            if(collectedSet.insert(gc).second)
                                outDecls.push_back(gc);
                        }
                        else if(visitedGlobals.insert(gc).second && gc->expr){
                            selfExpr(selfExpr, *gc->expr);
                        }
                    }
                }
                if(e.kind == ExprKind::Call && !e.isGpuDispatchLike()){
                    if(e.resolvedCallee && !e.resolvedCallee->isExtern && e.resolvedCallee->hasBody){
                        selfMethod(selfMethod, *e.resolvedCallee, e.resolvedCallee->declaringClass);
                    }
                    else if(!e.isBuiltinCall && e.lhs){
                        const usize argCount = e.arguments.size();
                        if(e.lhs->kind == ExprKind::Identifier && e.isUserCallableCall){
                            MVector<MethodDecl*> overloads(arena);
                            symbols.collectFreeFunctionOverloads(e.lhs->text, overloads);
                            for(const MethodDecl* fn : overloads){
                                if(fn && !fn->isExtern && fn->hasBody && fn->acceptsArgCount(argCount))
                                    selfMethod(selfMethod, *fn, nullptr);
                            }
                        }
                        else if(e.lhs->kind == ExprKind::ThisMember && ownerCls){
                            for(const MethodDecl* m : ownerCls->methods){
                                if(m && !m->isExtern && m->hasBody && !m->isConstructor && !m->isDestructor && m->name == e.lhs->text && m->acceptsArgCount(argCount))
                                    selfMethod(selfMethod, *m, ownerCls);
                            }
                        }
                        else if(e.lhs->kind == ExprKind::MemberAccess && e.lhs->lhs && e.lhs->lhs->cachedTypeRef){
                            const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->lhs->cachedTypeRef);
                            const MStringView recvBase = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->lhs->cachedTypeRef->name);
                            if(const ClassDecl* recvCls = symbols.findClass(recvBase)){
                                for(const MethodDecl* m : recvCls->methods){
                                    if(m && !m->isExtern && m->hasBody && !m->isConstructor && !m->isDestructor && m->name == e.lhs->text && m->acceptsArgCount(argCount))
                                        selfMethod(selfMethod, *m, recvCls);
                                }
                            }
                        }
                        else if(e.lhs->kind == ExprKind::ScopeAccess && e.lhs->scopeChain.size() == 2u){
                            if(const ClassDecl* cls = symbols.findClass(symbols.resolveBaseTypeName(e.lhs->scopeChain[0]))){
                                for(const MethodDecl* m : cls->methods){
                                    if(m && !m->isExtern && m->hasBody && m->isStatic && m->name == e.lhs->scopeChain[1] && m->acceptsArgCount(argCount))
                                        selfMethod(selfMethod, *m, cls);
                                }
                            }
                        }
                    }
                }
                if(e.lhs) selfExpr(selfExpr, *e.lhs);
                if(e.rhs) selfExpr(selfExpr, *e.rhs);
                for(const Expr* arg : e.arguments){
                    if(arg) selfExpr(selfExpr, *arg);
                }
                for(const Stmt* ls : e.lambdaBody){
                    if(ls) selfStmt(selfStmt, *ls);
                }
            };

            if(s.initStmt) selfStmt(selfStmt, *s.initStmt);
            if(s.condition) scanExpr(scanExpr, *s.condition);
            if(s.stepExpr) scanExpr(scanExpr, *s.stepExpr);
            if(s.expr) scanExpr(scanExpr, *s.expr);
            for(const Expr* a : s.arguments){
                if(a) scanExpr(scanExpr, *a);
            }
            for(const Stmt* sub : s.statements){
                if(sub) selfStmt(selfStmt, *sub);
            }
            for(const Stmt* sub : s.elseStatements){
                if(sub) selfStmt(selfStmt, *sub);
            }
            for(const SwitchCase& sc : s.switchCases){
                if(sc.matchExpr) scanExpr(scanExpr, *sc.matchExpr);
                for(const Stmt* sub : sc.statements){
                    if(sub) selfStmt(selfStmt, *sub);
                }
            }
        };

        for(const Stmt* s : method.body){
            if(s)
                scanStmt(scanStmt, *s);
        }
    };

    if(kernel)
        visitMethod(visitMethod, *kernel, nullptr);
    if(pipeline){
        for(const MethodDecl* pm : pipeline->methods){
            if(pm && pm->access == AccessSpecifier::Public && !pm->isExtern && pm->hasBody && !pm->isConstructor && !pm->isDestructor && !pm->isOperator)
                visitMethod(visitMethod, *pm, pipeline);
        }
    }

    for(usize i = 1u; i < outDecls.size(); ++i){
        const Stmt* key = outDecls[i];
        usize j = i;
        while(j > 0u && outDecls[j - 1u]->vkConstantId > key->vkConstantId){
            outDecls[j] = outDecls[j - 1u];
            --j;
        }
        outDecls[j] = key;
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

