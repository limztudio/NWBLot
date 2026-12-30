// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "gpu_partition_analyzer.h"
#include "const_eval.h"
#include "layout_optimizer.h"
#include "type_comparator.h"
#include "type_layout_analyzer.h"
#include "type_substitution.h"
#include "type_utils.h"
#include "../material_metadata.h"
#include "../../literal_decoder.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <core/metascript/adhd/ast/operator_semantics.h>

#include <global/algorithm.h>
#include <global/numeric_text.h>
#include <global/text_utils.h>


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
    constexpr auto disallowedStagesExcept = [](const u32 allowedStages)noexcept -> u32{
        return ShaderStageRequirementBit::AllStages & ~allowedStages;
    };
    if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
        const TypeRef* recvUnw = symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
        const TypeRef& recvEff = recvUnw ? *recvUnw : *expr.lhs->lhs->cachedTypeRef;
        const MStringView recvBase = symbols.resolveBaseTypeName(recvEff.name);
        if(IsGeometryStreamType(recvBase) && (expr.lhs->text == "Append" || expr.lhs->text == "RestartStrip"))
            return disallowedStagesExcept(ShaderStageRequirementBit::Geometry);
    }
    if(!expr.isBuiltinCall)
        return ShaderStageRequirementBit::None;
    if(expr.lhs->kind == ExprKind::Identifier){
        const MStringView fnName = expr.lhs->text;
        if(fnName == "TraceRay")
            return disallowedStagesExcept(ShaderStageRequirementBit::RayGen | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Miss);
        if(fnName == "CallShader")
            return disallowedStagesExcept(ShaderStageRequirementBit::RayGen | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Miss | ShaderStageRequirementBit::Callable);
        if(fnName == "ReportHit")
            return disallowedStagesExcept(ShaderStageRequirementBit::Intersection);
        if(fnName == "IgnoreHit" || fnName == "AcceptHitAndEndSearch")
            return disallowedStagesExcept(ShaderStageRequirementBit::AnyHit);
        if(fnName == "DispatchRaysIndex" || fnName == "DispatchRaysDimensions")
            return ShaderStageRequirementBit::NonRayTracing;
        if(fnName == "WorldRayOrigin" || fnName == "WorldRayDirection" || fnName == "RayTMin" || fnName == "RayTCurrent" || fnName == "RayFlags")
            return disallowedStagesExcept(ShaderStageRequirementBit::AnyHit | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Miss | ShaderStageRequirementBit::Intersection);
        if(fnName == "ObjectRayOrigin"
            || fnName == "ObjectRayDirection"
            || fnName == "InstanceIndex"
            || fnName == "InstanceID"
            || fnName == "GeometryIndex"
            || fnName == "PrimitiveIndex"
            || fnName == "ObjectToWorld3x4"
            || fnName == "WorldToObject3x4"
        )
            return disallowedStagesExcept(ShaderStageRequirementBit::AnyHit | ShaderStageRequirementBit::ClosestHit | ShaderStageRequirementBit::Intersection);
        if(fnName == "HitKind")
            return disallowedStagesExcept(ShaderStageRequirementBit::AnyHit | ShaderStageRequirementBit::ClosestHit);
        if(fnName == "ReorderThread")
            return disallowedStagesExcept(ShaderStageRequirementBit::RayGen);
        if(fnName == "SetMeshOutputCounts")
            return disallowedStagesExcept(ShaderStageRequirementBit::Mesh);
        if(fnName == "DispatchMesh")
            return disallowedStagesExcept(ShaderStageRequirementBit::Amplification);
        return ShaderStageRequirementBit::None;
    }
    if(expr.lhs->kind == ExprKind::ScopeAccess && expr.lhs->scopeChain.size() == 2u && expr.lhs->scopeChain[0] == "HitObject"){
        const MStringView memberName = expr.lhs->scopeChain[1];
        if(memberName == "MakeNop" || memberName == "MakeMiss" || memberName == "TraceRay" || memberName == "Invoke")
            return disallowedStagesExcept(ShaderStageRequirementBit::RayGen);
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
        if(BuiltinTypeSemantics::IsGpuRawBufferAtomic64MethodName(mName))
            return ShaderCapabilityBit::SpvInt64Atomics;
        return ShaderCapabilityBit::None;
    }
    if(
        BuiltinTypeSemantics::IsGpuIndexableHandleKind(hk)
        && BuiltinTypeSemantics::IsGpuAtomicMethodName(mName)
        && !recvEff.templateArgs.empty()
        && recvEff.templateArgs[0].type
    ){
        const TypeRef* elemUnw = symbols.unwrapTypeAlias(recvEff.templateArgs[0].type);
        const MStringView elemBase = symbols.resolveBaseTypeName(elemUnw ? elemUnw->name : recvEff.templateArgs[0].type->name);
        if(elemBase == "u64" || elemBase == "i64" || elemBase == "f64")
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
        return !simdInfo->isMixed && !simdInfo->isDoubleReg && (simdInfo->lanes >= 2u && simdInfo->lanes <= 4u) && isAllowedTexScalar(simdInfo->xyzScalarType);
    }
    if(const BuiltinUnalignedVectorInfo* unalignedInfo = FindBuiltinUnalignedVectorType(baseName)){
        return (unalignedInfo->lanes >= 2u && unalignedInfo->lanes <= 4u) && (unalignedInfo->isHalfFloat || isAllowedTexScalar(unalignedInfo->laneScalarType));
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


[[nodiscard]] const TypeRef* AggregateDefaultType(const Stmt& stmt)noexcept{
    if(stmt.kind != StmtKind::VarDecl || stmt.expr || (!stmt.resolvedConstructor && !stmt.arguments.empty()))
        return nullptr;
    return stmt.varType;
}

[[nodiscard]] const TypeRef* AggregateDefaultType(const Expr& expr)noexcept{
    if(expr.kind != ExprKind::Call || expr.isUserCallableCall || !expr.lhs || expr.lhs->kind != ExprKind::Identifier
        || (expr.resolvedCallee ? !expr.resolvedCallee->isConstructor : !expr.arguments.empty()))
        return nullptr;
    return expr.cachedTypeRef;
}

template<typename Pred>
[[nodiscard]] b8 AnyAggregateConstructor(
    const TypeRef* type,
    const SymbolTable& symbols,
    const Pred& pred,
    const u32 depth = 0u
)noexcept{
    if(!type || depth > 32u || symbols.resolveRefMode(type) != ParamPassingMode::None)
        return false;
    const TypeRef* element = UnwrapArrayElementType(symbols, type);
    const ClassDecl* cls = element ? symbols.findClassForTypeRef(*element) : nullptr;
    if(!cls || cls->isExtern)
        return false;
    if(depth != 0u){
        if(const MethodDecl* ctor = symbols.findClassConstructor(*cls, 0u); ctor && pred(*ctor))
            return true;
    }
    for(const FieldDecl* field : cls->fields){
        if(!field || field->isStatic || !field->type || field->defaultExpr || field->hasCtorInit)
            continue;
        const TypeRef* member = symbols.substituteTypeParams(field->type, cls->templateParams, element);
        if(AnyAggregateConstructor(member, symbols, pred, depth + 1u))
            return true;
    }
    return false;
}

class GpuAnalyzerState final{
private:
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


private:
    [[nodiscard]] static b8 IsCpuOnlyBuiltinType(const MStringView baseName)noexcept{
        if(baseName.empty() || baseName == "Array" || baseName == "Optional")
            return false;
        if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) != GpuHandleKind::None)
            return false;
        if(IsShaderOnlyBuiltinType(baseName))
            return false;
        if(BuiltinTypeSemantics::IsShaderBuiltinValueType(baseName))
            return false;
        if(const BuiltinEnumInfo* enumInfo = FindBuiltinEnum(baseName))
            return !enumInfo->isShaderOnly;
        return BuiltinTypeSemantics::IsBuiltinTypeName(baseName) || FindBuiltinObjectType(baseName) != nullptr || FindBuiltinGenericType(baseName) != nullptr;
    }


public:
    explicit GpuAnalyzerState(TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena)noexcept
        : m_unit(unit)
        , m_symbols(symbols)
        , m_arena(arena)
        , m_shaderOnlyDecls(arena)
        , m_cpuOnlyDecls(arena)
        , m_cpuReachableDecls(arena)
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

        m_unit.hasGpuCode = hasAnyGpuRoot;

        if(hasAnyGpuRoot)
            computeGpuReachability();
        computeImportedDefiningFileGpuReachability();
        if(hasAnyGpuRoot)
            computeDeducedCapabilitiesAndSemantics();
        computeIntrinsicallyCpuOnly();
        computeIntrinsicallyShaderOnly();
        computeCpuReachability();
        finalizeGpuOnly();
    }


private:
    void resetFlags(){
        m_shaderOnlyDecls.clear();
        m_cpuOnlyDecls.clear();
        m_cpuReachableDecls.clear();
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
    void visitTypeRef(const TypeRef& typeRef, Action&& visitDecl, const u32 depth = 0u, const b8 skipGpuVariantOwner = false)const{
        if(depth > 32u)
            return;
        if(typeRef.isFuncType){
            if(typeRef.funcReturnType)
                visitTypeRef(*typeRef.funcReturnType, visitDecl, depth + 1u, skipGpuVariantOwner);
            for(const FuncParamType& fp : typeRef.funcParams){
                if(fp.type)
                    visitTypeRef(*fp.type, visitDecl, depth + 1u, skipGpuVariantOwner);
            }
            return;
        }

        const MStringView rawName = typeRef.name;
        if(const EnumDecl* enumDecl = m_symbols.findEnum(rawName)){
            visitDecl(enumDecl, DeclKind::EnumType);
            if(!skipGpuVariantOwner){
                if(const GpuVariantEnumOwner* owner = m_symbols.findGpuVariantOwnerForEnum(enumDecl)){
                    if(owner->pipeline)
                        visitDecl(owner->pipeline, DeclKind::Class);
                    if(owner->kernel)
                        visitDecl(owner->kernel, DeclKind::Method);
                }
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
                visitTypeRef(*targ.type, visitDecl, depth + 1u, skipGpuVariantOwner);
            else if(targ.constantExpr)
                visitExpr(*targ.constantExpr, skipGpuVariantOwner, visitDecl);
        }
    }

    template<typename Action>
    void visitTemplateParams(const Span<const TemplateParamDecl> params, Action&& visitDecl, const b8 skipGpuVariantOwner = false)const{
        for(const TemplateParamDecl& tp : params){
            if(tp.constValueType)
                visitTypeRef(*tp.constValueType, visitDecl, 0u, skipGpuVariantOwner);
            for(const TypeRef* bound : tp.interfaceBounds){
                if(bound)
                    visitTypeRef(*bound, visitDecl, 0u, skipGpuVariantOwner);
            }
        }
    }

    template<typename Action>
    void visitCallableSignature(const MethodDecl& method, Action&& visitDecl, const b8 skipGpuVariantOwner = false)const{
        visitTemplateParams(method.templateParams, visitDecl, skipGpuVariantOwner);
        if(method.returnType)
            visitTypeRef(*method.returnType, visitDecl, 0u, skipGpuVariantOwner);
        for(const ParamDecl& p : method.params){
            if(p.type)
                visitTypeRef(*p.type, visitDecl, 0u, skipGpuVariantOwner);
        }
    }

    template<typename Action>
    void visitAggregateConstructors(const TypeRef* type, Action& visitDecl)const{
        if(AnyAggregateConstructor(type, m_symbols, [&](const MethodDecl& ctor){
            visitDecl(&ctor, DeclKind::Method);
            return false;
        })){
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
            visitTypeRef(*expr.targetType, visitDecl, 0u, skipCpuDispatchTarget);
        if(expr.cachedTypeRef)
            visitTypeRef(*expr.cachedTypeRef, visitDecl, 0u, skipCpuDispatchTarget);
        const auto visitCallArgs = [&](const Span<const TypeArg> args){
            for(const TypeArg& ta : args){
                if(ta.type)
                    visitTypeRef(*ta.type, visitDecl, 0u, skipCpuDispatchTarget);
                else if(ta.constantExpr)
                    visitExpr(*ta.constantExpr, skipCpuDispatchTarget, visitDecl, enclosingClass, enclosingFn);
            }
        };
        visitCallArgs(expr.callTemplateArgs);
        visitCallArgs(expr.deducedTemplateArgs);
        visitAggregateConstructors(AggregateDefaultType(expr), visitDecl);

        switch(expr.kind){
        case ExprKind::Identifier:{
            if(Stmt* gc = m_symbols.findGlobalConstant(expr.text))
                visitDecl(gc, DeclKind::GlobalConst);
            if(ShaderGlobalDecl* sg = m_symbols.findShaderGlobal(expr.text))
                visitDecl(sg, DeclKind::ShaderGlobal);
            if(expr.resolvedCallee)
                visitDecl(expr.resolvedCallee, DeclKind::Method);
            if(expr.wrapInFuncType)
                visitTypeRef(*expr.wrapInFuncType, visitDecl, 0u, skipCpuDispatchTarget);
            break;
        }
        case ExprKind::ScopeAccess:{
            if(!expr.scopeChain.empty()){
                const usize scSize = expr.scopeChain.size();
                if(scSize >= 3u){
                    const MStringView varQual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), scSize - 3u), expr.hasLeadingScope, m_arena);
                    if(const EnumDecl* e = m_symbols.findGpuVariantEnumQualified(varQual, expr.scopeChain[scSize - 3u], expr.scopeChain[scSize - 2u])){
                        visitDecl(e, DeclKind::EnumType);
                        if(!skipCpuDispatchTarget){
                            if(const GpuVariantEnumOwner* owner = m_symbols.findGpuVariantOwnerForEnum(e)){
                                if(owner->pipeline)
                                    visitDecl(owner->pipeline, DeclKind::Class);
                                if(owner->kernel)
                                    visitDecl(owner->kernel, DeclKind::Method);
                            }
                        }
                        break;
                    }
                }
                if(!skipCpuDispatchTarget && scSize >= 2u){
                    const MStringView vtQual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), scSize - 2u), expr.hasLeadingScope, m_arena);
                    if(const GpuVariantTargetInfo* vt = m_symbols.findGpuVariantTargetQualified(vtQual, expr.scopeChain[scSize - 2u])){
                        if(vt->pipeline)
                            visitDecl(vt->pipeline, DeclKind::Class);
                        if(vt->kernel)
                            visitDecl(vt->kernel, DeclKind::Method);
                    }
                }
                if(scSize >= 2u){
                    const MStringView qual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), scSize - 2u), expr.hasLeadingScope, m_arena);
                    const MStringView typeName = (scSize == 2u && !expr.hasLeadingScope)
                        ? m_symbols.resolveBaseTypeName(expr.scopeChain[0])
                        : expr.scopeChain[scSize - 2u];
                    if(EnumDecl* e = m_symbols.findEnumQualified(qual, typeName))
                        visitDecl(e, DeclKind::EnumType);
                    if(ClassDecl* nestedCls = m_symbols.findClassQualified(qual, JoinScopedCppName(m_arena, expr.scopeChain[scSize - 2u], expr.scopeChain.back())))
                        visitDecl(nestedCls, DeclKind::Class);
                    if(ClassDecl* c = m_symbols.findClassQualified(qual, typeName)){
                        visitDecl(c, DeclKind::Class);
                        for(MethodDecl* m : c->methods){
                            if(m && m->isStatic && m->name == expr.scopeChain.back())
                                visitDecl(m, DeclKind::Method);
                        }
                    }
                    const MStringView constQual = SymbolTable::JoinScopeQualifier(Span<const MStringView>(expr.scopeChain.data(), scSize - 1u), expr.hasLeadingScope, m_arena);
                    if(Stmt* gc = m_symbols.findGlobalConstantQualified(constQual, expr.scopeChain.back()))
                        visitDecl(gc, DeclKind::GlobalConst);
                }
                else{
                    const MStringView head = expr.scopeChain[0];
                    const MStringView resolvedHead = m_symbols.resolveBaseTypeName(head);
                    if(EnumDecl* e = m_symbols.findEnum(head) ? m_symbols.findEnum(head) : m_symbols.findEnum(resolvedHead))
                        visitDecl(e, DeclKind::EnumType);
                    else if(ClassDecl* c = m_symbols.findClass(head) ? m_symbols.findClass(head) : m_symbols.findClass(resolvedHead))
                        visitDecl(c, DeclKind::Class);
                    else if(Stmt* gc = m_symbols.findGlobalConstant(head))
                        visitDecl(gc, DeclKind::GlobalConst);
                }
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
                if(!MaterialMetadataExtractor::VisitLoadMaterialDependencies(
                    *expr.resolvedMaterialInterface,
                    expr.arguments.size() == 1u,
                    false,
                    m_symbols,
                    [&](const ClassDecl* const c) -> b8{
                        if(c)
                            visitDecl(c, DeclKind::Class);
                        return true;
                    },
                    [&](const MethodDecl* const m) -> b8{
                        if(m)
                            visitDecl(m, DeclKind::Method);
                        return true;
                    },
                    m_arena))
                    return;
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
                        if(expr.resolvedCallee){
                            if(expr.resolvedCallee->isConstructor && expr.resolvedCallee->declaringClass)
                                visitDecl(expr.resolvedCallee->declaringClass, DeclKind::Class);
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
            for(const LambdaCapture& cap : expr.lambdaCaptures){
                if(cap.capturedType)
                    visitTypeRef(*cap.capturedType, visitDecl, 0u, skipCpuDispatchTarget);
            }
            for(const ParamDecl& lp : expr.lambdaParams){
                if(lp.type)
                    visitTypeRef(*lp.type, visitDecl, 0u, skipCpuDispatchTarget);
            }
            if(expr.lambdaReturnType)
                visitTypeRef(*expr.lambdaReturnType, visitDecl, 0u, skipCpuDispatchTarget);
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
            visitTypeRef(*stmt.varType, visitDecl, 0u, skipGpuForBody);
        if(stmt.resolvedConstructor)
            visitDecl(stmt.resolvedConstructor, DeclKind::Method);
        visitAggregateConstructors(AggregateDefaultType(stmt), visitDecl);
        if(stmt.inferredAutoType)
            visitTypeRef(*stmt.inferredAutoType, visitDecl, 0u, skipGpuForBody);
        if(stmt.kind == StmtKind::GpuFor){
            if(stmt.gpuCommandExpr)
                visitExpr(*stmt.gpuCommandExpr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            if(stmt.gpuCpuThresholdExpr)
                visitExpr(*stmt.gpuCpuThresholdExpr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            if(stmt.gpuForIndirectBuf)
                visitExpr(*stmt.gpuForIndirectBuf, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            if(stmt.gpuForIndirectOffset)
                visitExpr(*stmt.gpuForIndirectOffset, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
            if(stmt.gpuForRangeExpr)
                visitExpr(*stmt.gpuForRangeExpr, skipGpuForBody, visitDecl, enclosingClass, enclosingFn);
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
            if(stmt.gpuForIndirectBuf)
                markClassThisCallsInExpr(ownerCls, *stmt.gpuForIndirectBuf, skipGpuForBody, visitDecl);
            if(stmt.gpuForIndirectOffset)
                markClassThisCallsInExpr(ownerCls, *stmt.gpuForIndirectOffset, skipGpuForBody, visitDecl);
            if(stmt.gpuForRangeExpr)
                markClassThisCallsInExpr(ownerCls, *stmt.gpuForRangeExpr, skipGpuForBody, visitDecl);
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
                    if(field->type)
                        visitTypeRef(*field->type, visit);
                    if(field->defaultExpr)
                        visitExpr(*field->defaultExpr, false, visit);
                    if(field->resolvedConstructor)
                        visit(field->resolvedConstructor, DeclKind::Method);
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
                    if(m->hasBody && (!cls->isGpuPipeline || cls->templateParams.empty())){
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
                if(fn->hasBody && (!fn->isGpuKernel || fn->templateParams.empty())){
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
            if(gc && !gc->isImported && gc->isSpecConst)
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
        auto exprContainsGpuFor = [&](const auto& selfExpr, const auto& selfStmt, const Expr& e)noexcept -> b8{
            if(e.kind == ExprKind::Lambda && !e.lambdaBody.empty()
                && selfStmt(selfStmt, Span<const Stmt* const>(e.lambdaBody.data(), e.lambdaBody.size())))
                return true;
            if(e.lhs && selfExpr(selfExpr, selfStmt, *e.lhs))
                return true;
            if(e.rhs && selfExpr(selfExpr, selfStmt, *e.rhs))
                return true;
            for(const Expr* a : e.arguments){
                if(a && selfExpr(selfExpr, selfStmt, *a))
                    return true;
            }
            return false;
        };
        auto containsGpuFor = [&](const auto& self, const Span<const Stmt* const> stmts)noexcept -> b8{
            for(const Stmt* s : stmts){
                if(!s)
                    continue;
                if(s->kind == StmtKind::GpuFor)
                    return true;
                if(s->condition && exprContainsGpuFor(exprContainsGpuFor, self, *s->condition))
                    return true;
                if(s->stepExpr && exprContainsGpuFor(exprContainsGpuFor, self, *s->stepExpr))
                    return true;
                if(s->expr && exprContainsGpuFor(exprContainsGpuFor, self, *s->expr))
                    return true;
                for(const Expr* a : s->arguments){
                    if(a && exprContainsGpuFor(exprContainsGpuFor, self, *a))
                        return true;
                }
                if(s->initStmt && self(self, Span<const Stmt* const>(&s->initStmt, 1u)))
                    return true;
                if(!s->statements.empty() && self(self, Span<const Stmt* const>(s->statements.data(), s->statements.size())))
                    return true;
                if(!s->elseStatements.empty() && self(self, Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size())))
                    return true;
                for(const SwitchCase& sc : s->switchCases){
                    if(sc.matchExpr && exprContainsGpuFor(exprContainsGpuFor, self, *sc.matchExpr))
                        return true;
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
            if(gc && gc->isImported && !gc->isExtern && gc->isSpecConst)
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
        for(const MethodDecl* ool : m_unit.outOfLineMethods){
            if(ool && ool->isImported && !ool->isExtern && (SymbolTable::IsShaderEntrypoint(*ool) || containsGpuFor(containsGpuFor, Span<const Stmt* const>(ool->body.data(), ool->body.size()))))
                addRootFile(ool->importedSourceFile);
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

            auto seedGpuForInExpr = [&](const auto& selfExpr, const auto& selfStmt, const ClassDecl* ownerCls, const MethodDecl* ownerFn, const Expr& e) -> void{
                if(e.kind == ExprKind::Lambda && !e.lambdaBody.empty())
                    selfStmt(selfStmt, ownerCls, ownerFn, Span<const Stmt* const>(e.lambdaBody.data(), e.lambdaBody.size()));
                if(e.lhs) selfExpr(selfExpr, selfStmt, ownerCls, ownerFn, *e.lhs);
                if(e.rhs) selfExpr(selfExpr, selfStmt, ownerCls, ownerFn, *e.rhs);
                for(const Expr* a : e.arguments){
                    if(a) selfExpr(selfExpr, selfStmt, ownerCls, ownerFn, *a);
                }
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
                    if(s->condition)
                        seedGpuForInExpr(seedGpuForInExpr, self, ownerCls, ownerFn, *s->condition);
                    if(s->stepExpr)
                        seedGpuForInExpr(seedGpuForInExpr, self, ownerCls, ownerFn, *s->stepExpr);
                    if(s->expr)
                        seedGpuForInExpr(seedGpuForInExpr, self, ownerCls, ownerFn, *s->expr);
                    for(const Expr* a : s->arguments){
                        if(a)
                            seedGpuForInExpr(seedGpuForInExpr, self, ownerCls, ownerFn, *a);
                    }
                    if(s->initStmt)
                        self(self, ownerCls, ownerFn, Span<const Stmt* const>(&s->initStmt, 1u));
                    if(!s->statements.empty())
                        self(self, ownerCls, ownerFn, Span<const Stmt* const>(s->statements.data(), s->statements.size()));
                    if(!s->elseStatements.empty())
                        self(self, ownerCls, ownerFn, Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size()));
                    for(const SwitchCase& sc : s->switchCases){
                        if(sc.matchExpr)
                            seedGpuForInExpr(seedGpuForInExpr, self, ownerCls, ownerFn, *sc.matchExpr);
                        if(!sc.statements.empty())
                            self(self, ownerCls, ownerFn, Span<const Stmt* const>(sc.statements.data(), sc.statements.size()));
                    }
                }
            };

            b8 unusedChanged = false;
            for(Stmt* gc : m_unit.globalConstants){
                if(gc && gc->isImported && !gc->isExtern && gc->isSpecConst && gc->importedSourceFile == rootFile)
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
            for(MethodDecl* ool : m_unit.outOfLineMethods){
                if(!ool || !ool->isImported || ool->isExtern || ool->importedSourceFile != rootFile)
                    continue;
                if(SymbolTable::IsShaderEntrypoint(*ool)){
                    markVisited(ool, DeclKind::Method, unusedChanged);
                    if(ool->declaringClass)
                        markVisited(ool->declaringClass, DeclKind::Class, unusedChanged);
                }
                else if(containsGpuFor(containsGpuFor, Span<const Stmt* const>(ool->body.data(), ool->body.size()))){
                    seedGpuForInStmts(seedGpuForInStmts, ool->declaringClass, ool, Span<const Stmt* const>(ool->body.data(), ool->body.size()));
                }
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
                    for(const Stmt* s : inst->concreteKernel->body){
                        if(s)
                            visitStmt(*s, false, visitRootFileInst, nullptr, inst->concreteKernel);
                    }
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
                            for(const Stmt* s : cm->body){
                                if(s)
                                    visitStmt(*s, false, visitRootFileInst, inst->concretePipeline, cm);
                            }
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
                [&](const ClassDecl* const c)noexcept -> b8{ return c != nullptr && !isShaderOnlyDeclPtr(c); },
                [&](const MethodDecl* const m)noexcept -> b8{ return m != nullptr && !isShaderOnlyDeclPtr(m); },
                m_arena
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
        if(expr.kind == ExprKind::ScopeAccess && !expr.scopeChain.empty()){
            if(const BuiltinEnumInfo* builtinEnum = FindBuiltinEnum(expr.scopeChain[0]); builtinEnum && builtinEnum->isShaderOnly)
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
                if(fnInfo && !GpuBuiltinSupport(*fnInfo, expr.lhs->text).host)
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
                if(!GpuReceiverSupport(recvBase, expr.lhs->text).host)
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
        if(stmt.isGroupShared || stmt.isSpecConst || stmt.loopHint != LoopHintKind::None || stmt.branchHint != BranchHintKind::None || stmt.kind == StmtKind::Discard)
            return true;
        if(stmt.varType && typeRefDirectlyShaderOnly(*stmt.varType))
            return true;
        if(stmt.inferredAutoType && typeRefDirectlyShaderOnly(*stmt.inferredAutoType))
            return true;
        if(stmt.kind == StmtKind::GpuFor){
            if(stmt.gpuCommandExpr && exprDirectlyShaderOnly(*stmt.gpuCommandExpr, enclosingClass, enclosingFn))
                return true;
            if(stmt.gpuForIndirectBuf && exprDirectlyShaderOnly(*stmt.gpuForIndirectBuf, enclosingClass, enclosingFn))
                return true;
            if(stmt.gpuForIndirectOffset && exprDirectlyShaderOnly(*stmt.gpuForIndirectOffset, enclosingClass, enclosingFn))
                return true;
            if(stmt.gpuForRangeExpr && exprDirectlyShaderOnly(*stmt.gpuForRangeExpr, enclosingClass, enclosingFn))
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
            if(stmt.gpuForIndirectBuf)
                usage.capabilityMask |= directGpuUsageInExpr(*stmt.gpuForIndirectBuf).capabilityMask;
            if(stmt.gpuForIndirectOffset)
                usage.capabilityMask |= directGpuUsageInExpr(*stmt.gpuForIndirectOffset).capabilityMask;
            if(stmt.gpuForRangeExpr)
                usage.capabilityMask |= directGpuUsageInExpr(*stmt.gpuForRangeExpr).capabilityMask;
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
                if(!callee->isDestructor && !callee->isExtern){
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

        auto updateLambdaSemanticsExpr = [&](const auto& selfExpr, const auto& selfStmts, const ClassDecl* cls, Expr& expr) -> void{
            if(expr.kind == ExprKind::Lambda){
                DirectGpuUsage direct = directGpuUsageInExpr(expr);
                u8 semMask = direct.kernelSemanticMask;
                auto visitLambdaCallee = [&](const void* const ptr, const DeclKind::Enum kind){
                    if(kind != DeclKind::Method || !ptr)
                        return;
                    const MethodDecl* callee = static_cast<const MethodDecl*>(ptr);
                    if(!callee->isDestructor && !callee->isExtern)
                        semMask |= callee->deducedKernelSemanticMask;
                };
                for(const Stmt* ls : expr.lambdaBody){
                    if(ls){
                        visitStmt(*ls, true, visitLambdaCallee, cls, nullptr);
                        if(cls)
                            markClassThisCallsInStmt(*cls, *ls, true, visitLambdaCallee);
                    }
                }
                expr.lambdaKernelSemanticMask = semMask;
            }
            if(expr.lhs) selfExpr(selfExpr, selfStmts, cls, *expr.lhs);
            if(expr.rhs) selfExpr(selfExpr, selfStmts, cls, *expr.rhs);
            for(Expr* a : expr.arguments){
                if(a) selfExpr(selfExpr, selfStmts, cls, *a);
            }
            for(Stmt* ls : expr.lambdaBody){
                if(ls){
                    Stmt* arr[1] = { ls };
                    selfStmts(selfStmts, selfExpr, cls, Span<Stmt* const>(arr, 1u));
                }
            }
        };
        auto updateLambdaSemanticsStmts = [&](const auto& selfStmts, const auto& selfExpr, const ClassDecl* cls, const Span<Stmt* const> stmts) -> void{
            for(Stmt* s : stmts){
                if(!s) continue;
                if(s->initStmt){
                    Stmt* arr[1] = { s->initStmt };
                    selfStmts(selfStmts, selfExpr, cls, Span<Stmt* const>(arr, 1u));
                }
                if(s->condition) selfExpr(selfExpr, selfStmts, cls, *s->condition);
                if(s->stepExpr) selfExpr(selfExpr, selfStmts, cls, *s->stepExpr);
                if(s->expr) selfExpr(selfExpr, selfStmts, cls, *s->expr);
                for(Expr* a : s->arguments){
                    if(a) selfExpr(selfExpr, selfStmts, cls, *a);
                }
                if(!s->statements.empty())
                    selfStmts(selfStmts, selfExpr, cls, s->statements);
                if(!s->elseStatements.empty())
                    selfStmts(selfStmts, selfExpr, cls, s->elseStatements);
                for(SwitchCase& sc : s->switchCases){
                    if(sc.matchExpr) selfExpr(selfExpr, selfStmts, cls, *sc.matchExpr);
                    if(!sc.statements.empty())
                        selfStmts(selfStmts, selfExpr, cls, sc.statements);
                }
            }
        };
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn && fn->isGpuReachable && fn->hasBody)
                updateLambdaSemanticsStmts(updateLambdaSemanticsStmts, updateLambdaSemanticsExpr, nullptr, fn->body);
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || !cls->isGpuReachable)
                continue;
            for(MethodDecl* m : cls->methods){
                if(m && m->isGpuReachable && m->hasBody)
                    updateLambdaSemanticsStmts(updateLambdaSemanticsStmts, updateLambdaSemanticsExpr, cls, m->body);
            }
        }
        for(MethodDecl* ool : m_unit.outOfLineMethods){
            if(ool && ool->isGpuReachable && ool->hasBody)
                updateLambdaSemanticsStmts(updateLambdaSemanticsStmts, updateLambdaSemanticsExpr, ool->declaringClass, ool->body);
        }
        for(GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
            if(!inst || inst->isImported)
                continue;
            if(inst->concreteKernel && inst->concreteKernel->hasBody)
                updateLambdaSemanticsStmts(updateLambdaSemanticsStmts, updateLambdaSemanticsExpr, nullptr, inst->concreteKernel->body);
            if(inst->concretePipeline){
                for(MethodDecl* cm : inst->concretePipeline->methods){
                    if(cm && cm->hasBody)
                        updateLambdaSemanticsStmts(updateLambdaSemanticsStmts, updateLambdaSemanticsExpr, inst->concretePipeline, cm->body);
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
            if(gc && ((gc->isExtern && gc->isSlangExtern && !gc->isCppExtern()) || gc->isSpecConst))
                m_shaderOnlyDecls.insert(gc);
        }
        for(InterfaceDecl* i : m_unit.interfaces){
            if(i && i->isExtern && i->isSlangExtern && !i->isCppExtern())
                m_shaderOnlyDecls.insert(i);
        }
        for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg)
                m_shaderOnlyDecls.insert(sg);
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
                    }, 0u, true);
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
                    visitTypeRef(*base, checkIfaceRef, 0u, true);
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
                        visitCallableSignature(*m, checkIfaceRef, true);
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
                        }, 0u, true);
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
                            || isShaderOnlyDeclPtr(field->resolvedConstructor)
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
                            }, 0u, true);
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
                b8 hasShaderOnlyRequiredMethod = false;
                b8 hasConstructor = false;
                b8 hasHostConstructor = false;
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
                            visitCallableSignature(*m, visitor, true);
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
                    hasConstructor |= m->isConstructor;
                    if(isShaderOnlyDeclPtr(m)){
                        hasShaderOnlyRequiredMethod |= m->isOverride || m->isDestructor;
                    }
                    else{
                        hasHostConstructor |= m->isConstructor;
                        allNonExternMethodsShaderOnly = false;
                    }
                }
                if(!isShaderOnlyDeclPtr(cls) && hasNonExternMethod && (hasShaderOnlyRequiredMethod || (hasConstructor && !hasHostConstructor)
                    || (cls->fields.empty() && allNonExternMethodsShaderOnly)))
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
                    visitCallableSignature(*fn, visitor, true);
                    for(const Stmt* s : fn->body){
                        if(s)
                            visitStmt(*s, true, visitor);
                    }
                }
                if(fnShaderOnly)
                    markIntrinsicShaderOnly(fn, changed);
            }
        }
    }

    [[nodiscard]] b8 isCpuOnlyDeclPtr(const void* const ptr)const noexcept{
        return ptr != nullptr && m_cpuOnlyDecls.find(ptr) != m_cpuOnlyDecls.end();
    }

    void markIntrinsicCpuOnly(const void* const ptr, b8& changed){
        if(ptr && m_cpuOnlyDecls.insert(ptr).second)
            changed = true;
    }

    [[nodiscard]] b8 typeRefDirectlyCpuOnly(const TypeRef& typeRef, const u32 depth = 0u)const noexcept{
        if(depth > 32u)
            return false;
        if(typeRef.isFuncType)
            return true;
        if(const EnumDecl* e = m_symbols.findEnum(typeRef.name); e && m_symbols.findGpuVariantOwnerForEnum(e) != nullptr)
            return true;
        const MStringView baseName = m_symbols.resolveBaseTypeName(typeRef.name);
        if(baseName == "Optional"){
            if(!typeRef.templateArgs.empty() && typeRef.templateArgs[0].type
                && m_symbols.resolveRefMode(typeRef.templateArgs[0].type) != ParamPassingMode::None)
                return true;
        }
        if(!m_symbols.hasTypeSymbol(typeRef.name) && !m_symbols.hasTypeSymbol(baseName)){
            if(IsCpuOnlyBuiltinType(baseName))
                return true;
        }
        for(const TypeArg& targ : typeRef.templateArgs){
            if(targ.type && typeRefDirectlyCpuOnly(*targ.type, depth + 1u))
                return true;
        }
        return false;
    }

    [[nodiscard]] b8 exprDirectlyCpuOnly(
        const Expr& expr,
        const ClassDecl* const enclosingClass = nullptr,
        const MethodDecl* const enclosingFn = nullptr
    )const noexcept{
        if(
            expr.hasCpuOnlyLowering()
            || expr.isGpuHostIntrinsic()
            || expr.materialIntrinsicKind != Expr::MaterialIntrinsicKind::None
        )
            return true;
        if(expr.isGpuLoadMaterial()){
            for(const Expr* arg : expr.arguments){
                if(arg && exprDirectlyCpuOnly(*arg, enclosingClass, enclosingFn))
                    return true;
            }
            return false;
        }
        if(expr.isGpuDispatchInterface()){
            if(expr.lhs && expr.lhs->lhs){
                for(const Expr* dispArg : expr.lhs->lhs->arguments){
                    if(dispArg && exprDirectlyCpuOnly(*dispArg, enclosingClass, enclosingFn))
                        return true;
                }
            }
            for(const Expr* arg : expr.arguments){
                if(arg && exprDirectlyCpuOnly(*arg, enclosingClass, enclosingFn))
                    return true;
            }
            return false;
        }
        if(expr.kind == ExprKind::Lambda){
            if(expr.hasMutLocalCapture
                || expr.hasMutContainerCapture
                || expr.lambdaUsesScratchArena
                || expr.lambdaUsesTaskScope
                || expr.lambdaInjectsCallerArena)
                return true;
            for(const LambdaCapture& cap : expr.lambdaCaptures){
                if(cap.mode == ParamPassingMode::Mut)
                    return true;
                if(cap.capturedType && typeRefDirectlyCpuOnly(*cap.capturedType))
                    return true;
            }
            if(expr.lambdaReturnType && typeRefDirectlyCpuOnly(*expr.lambdaReturnType))
                return true;
            for(const ParamDecl& lp : expr.lambdaParams){
                if(lp.type && typeRefDirectlyCpuOnly(*lp.type))
                    return true;
            }
            for(const Stmt* s : expr.lambdaBody){
                if(s && stmtDirectlyCpuOnly(*s, enclosingClass, enclosingFn))
                    return true;
            }
            return false;
        }
        if(expr.kind == ExprKind::StringLiteral)
            return true;
        if(expr.kind == ExprKind::LayoutQuery && expr.layoutQuery != LayoutQueryKind::Size && expr.layoutQuery != LayoutQueryKind::Alignment)
            return true;
        if(expr.kind == ExprKind::Identifier && expr.isBuiltinConstant){
            if(const BuiltinGlobalConstantInfo* c = FindBuiltinGlobalConstant(expr.text); !c || !c->isShaderOnly)
                return true;
        }
        if(expr.kind == ExprKind::ScopeAccess){
            if(expr.isBuiltinConstant)
                return true;
            if(!expr.scopeChain.empty()){
                if(expr.scopeChain.size() == 3u && m_symbols.findGpuVariantEnum(expr.scopeChain[0], expr.scopeChain[1]) != nullptr)
                    return true;
                if(expr.scopeChain.size() == 2u){
                    if(const GpuVariantTargetInfo* vt = m_symbols.findGpuVariantTarget(expr.scopeChain[0])){
                        if(expr.scopeChain[1] == "VariantName" || m_symbols.findGpuVariantStage(*vt, expr.scopeChain[1]) != nullptr)
                            return true;
                    }
                }
                if(const BuiltinEnumInfo* builtinEnum = FindBuiltinEnum(expr.scopeChain[0]); builtinEnum && !builtinEnum->isShaderOnly)
                    return true;
            }
        }
        if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const MStringView recvBase = resolveExprBaseTypeNameForShaderCheck(*expr.lhs->lhs, enclosingClass, enclosingFn);
            const MStringView mName = expr.lhs->text;
            if(recvBase == "Array"){
                if(!BuiltinTypeSemantics::IsShaderSupportedArrayMethod(mName))
                    return true;
            }
        }
        if(expr.kind == ExprKind::Call && expr.isBuiltinCall && expr.lhs){
            if(expr.lhs->kind == ExprKind::Identifier){
                const MStringView callee = expr.lhs->text;
                const MStringView baseCallee = m_symbols.resolveBaseTypeName(callee);
                if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee) == GpuHandleKind::None
                    && !BuiltinTypeSemantics::IsShaderBuiltinValueType(baseCallee)
                    && !BuiltinTypeSemantics::IsShaderSupportedGenericOrObjectType(baseCallee)
                    && FindBuiltinNumericInfo(callee).kind == SlangBuiltinCallKind::Unsupported
                    && FindShaderBuiltinFunctionSlangName(callee).empty())
                    return true;
            }
            else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
                const MStringView recvBase = resolveExprBaseTypeNameForShaderCheck(*expr.lhs->lhs, enclosingClass, enclosingFn);
                const MStringView mName = expr.lhs->text;
                const BuiltinReceiverMethodInfo* recvInfo = recvBase.empty() ? nullptr : FindBuiltinReceiverMethod(recvBase, mName);
                if(!BuiltinTypeSemantics::IsShaderSupportedGenericMethod(mName)
                    && (!recvInfo || !recvInfo->isShaderOnly))
                    return true;
            }
            else if(expr.lhs->kind == ExprKind::ScopeAccess){
                const BuiltinFunctionInfo* scopedBuiltin = (expr.lhs->scopeChain.size() == 2u)
                    ? FindBuiltinScopedFunction(expr.lhs->scopeChain[0], expr.lhs->scopeChain[1])
                    : nullptr;
                if(!scopedBuiltin || !scopedBuiltin->isShaderOnly)
                    return true;
            }
        }
        if(expr.targetType && typeRefDirectlyCpuOnly(*expr.targetType))
            return true;
        if(expr.cachedTypeRef && typeRefDirectlyCpuOnly(*expr.cachedTypeRef))
            return true;
        for(const TypeArg& ta : expr.callTemplateArgs){
            if(ta.type && typeRefDirectlyCpuOnly(*ta.type))
                return true;
        }
        for(const TypeArg& ta : expr.deducedTemplateArgs){
            if(ta.type && typeRefDirectlyCpuOnly(*ta.type))
                return true;
        }
        if(expr.lhs && exprDirectlyCpuOnly(*expr.lhs, enclosingClass, enclosingFn))
            return true;
        if(expr.rhs && exprDirectlyCpuOnly(*expr.rhs, enclosingClass, enclosingFn))
            return true;
        for(const Expr* arg : expr.arguments){
            if(arg && exprDirectlyCpuOnly(*arg, enclosingClass, enclosingFn))
                return true;
        }
        return false;
    }

    [[nodiscard]] b8 stmtDirectlyCpuOnly(
        const Stmt& stmt,
        const ClassDecl* const enclosingClass = nullptr,
        const MethodDecl* const enclosingFn = nullptr
    )const noexcept{
        if(stmt.usesScratchArena || stmt.isExtern)
            return true;
        switch(stmt.kind){
        case StmtKind::ParallelForRange:
        case StmtKind::ParallelForIndex:
        case StmtKind::ParallelBlock:
        case StmtKind::ParallelCall:
        case StmtKind::GpuFor:
            return true;
        case StmtKind::Diagnostic:{
            const b8 isAssert = stmt.diagnosticKind == DiagnosticKind::Assert;
            if(isAssert && !stmt.arguments.empty() && stmt.arguments[0] && exprDirectlyCpuOnly(*stmt.arguments[0], enclosingClass, enclosingFn))
                return true;
            const usize fmtIdx = isAssert ? 1u : 0u;
            for(usize i = fmtIdx + 1u; i < stmt.arguments.size(); ++i){
                if(stmt.arguments[i] && exprDirectlyCpuOnly(*stmt.arguments[i], enclosingClass, enclosingFn))
                    return true;
            }
            return false;
        }
        case StmtKind::VarDecl:
            if(stmt.varType){
                const ParamPassingMode::Enum localMode = m_symbols.resolveRefMode(stmt.varType);
                if(localMode == ParamPassingMode::Mut || (localMode == ParamPassingMode::Const && stmt.isExplicitBorrow))
                    return true;
            }
            break;
        case StmtKind::ForRange:
            break;
        default:
            break;
        }
        if(stmt.varType && typeRefDirectlyCpuOnly(*stmt.varType))
            return true;
        if(stmt.inferredAutoType && typeRefDirectlyCpuOnly(*stmt.inferredAutoType))
            return true;
        if(stmt.initStmt && stmtDirectlyCpuOnly(*stmt.initStmt, enclosingClass, enclosingFn))
            return true;
        if(stmt.condition && exprDirectlyCpuOnly(*stmt.condition, enclosingClass, enclosingFn))
            return true;
        if(stmt.stepExpr && exprDirectlyCpuOnly(*stmt.stepExpr, enclosingClass, enclosingFn))
            return true;
        if(stmt.expr && exprDirectlyCpuOnly(*stmt.expr, enclosingClass, enclosingFn))
            return true;
        for(const Expr* arg : stmt.arguments){
            if(arg && exprDirectlyCpuOnly(*arg, enclosingClass, enclosingFn))
                return true;
        }
        for(const Stmt* s : stmt.statements){
            if(s && stmtDirectlyCpuOnly(*s, enclosingClass, enclosingFn))
                return true;
        }
        for(const Stmt* s : stmt.elseStatements){
            if(s && stmtDirectlyCpuOnly(*s, enclosingClass, enclosingFn))
                return true;
        }
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr && exprDirectlyCpuOnly(*sc.matchExpr, enclosingClass, enclosingFn))
                return true;
            for(const Stmt* s : sc.statements){
                if(s && stmtDirectlyCpuOnly(*s, enclosingClass, enclosingFn))
                    return true;
            }
        }
        return false;
    }

    void computeIntrinsicallyCpuOnly(){
        for(EnumDecl* e : m_unit.enums){
            if(e && e->isCppExtern() && !e->isSlangExtern)
                m_cpuOnlyDecls.insert(e);
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(a && a->isCppExtern() && !a->isSlangExtern)
                m_cpuOnlyDecls.insert(a);
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(gc && gc->isCppExtern() && !gc->isSlangExtern && !gc->isSpecConst)
                m_cpuOnlyDecls.insert(gc);
        }
        for(InterfaceDecl* i : m_unit.interfaces){
            if(i && ((i->isCppExtern() && !i->isSlangExtern) || !i->assetTypeName.empty()))
                m_cpuOnlyDecls.insert(i);
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || cls->isGpuPipeline)
                continue;
            const b8 cppOnlyExternCls = cls->isCppExtern() && !cls->isSlangExtern && !cls->isSlangStruct;
            const b8 cpuOnlyRoleOrTrait = !cls->isExtern && (
                cls->isLogic
                || !cls->assetTypeName.empty()
                || !cls->componentTypeName.empty()
                || !cls->systemTypeName.empty()
                || cls->isSubsystem
                || cls->isArenaOwner
                || cls->needsClassArena
                || cls->isExtensible
                || cls->concreteBase != nullptr
                || cls->hasExplicitDestructor
                || !cls->friendClasses.empty()
                || cls->isReflect
                || cls->isSerialize
            );
            b8 hasStaticField = false;
            if(!cls->isExtern){
                for(const FieldDecl* field : cls->fields){
                    if(field && (field->isStatic || field->usesClassArena)){
                        hasStaticField = true;
                        break;
                    }
                }
            }
            if(cppOnlyExternCls || cpuOnlyRoleOrTrait || hasStaticField){
                m_cpuOnlyDecls.insert(cls);
                for(MethodDecl* m : cls->methods){
                    if(m)
                        m_cpuOnlyDecls.insert(m);
                }
            }
            else if(cls->isExtern){
                for(MethodDecl* m : cls->methods){
                    if(m && m->isCppExtern() && !m->isSlangExtern)
                        m_cpuOnlyDecls.insert(m);
                }
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn && fn->isCppExtern() && !fn->isSlangExtern && !SymbolTable::IsShaderEntrypoint(*fn) && !fn->isSynthesizedGpuHelper)
                m_cpuOnlyDecls.insert(fn);
        }
        for(MethodDecl* ool : m_unit.outOfLineMethods){
            if(ool && ool->isCppExtern() && !ool->isSlangExtern && !SymbolTable::IsShaderEntrypoint(*ool))
                m_cpuOnlyDecls.insert(ool);
        }

        auto checkReferencedCpuOnly = [&](const void* const ptr, const DeclKind::Enum)noexcept -> b8{
            return isCpuOnlyDeclPtr(ptr);
        };
        const auto callableUsesCpuOnlyParamOrMode = [&](const MethodDecl& m)noexcept -> b8{
            if(
                m.isDestructor
                || m.usesScratchArena
                || m.usesTaskScope
                || m.injectsCallerArena
                || m.returnsFromOwnerArena
                || m.hasSynthesizedArenaParams
                || m.isVariadic
                || (m.returnsReference && !(m.isOperator && m.name == OperatorSemantics::s_SubscriptSymbol))
                || m.returnsBorrowedView
            )
                return true;
            if(m.returnType && typeRefDirectlyCpuOnly(*m.returnType))
                return true;
            for(const ParamDecl& p : m.params){
                if(p.retainsBorrow || p.forwardsArgument || p.copiesArgument)
                    return true;
                if(p.type){
                    const TypeRef* unwParam = m_symbols.unwrapTypeAlias(p.type);
                    if(unwParam && unwParam->isFuncType){
                        const b8 isEntry = SymbolTable::IsShaderEntrypoint(m)
                            || (m.declaringClass && m.declaringClass->isGpuPipeline && m.access == AccessSpecifier::Public);
                        if(isEntry || p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out)
                            return true;
                        if(unwParam->funcReturnType && typeRefDirectlyCpuOnly(*unwParam->funcReturnType))
                            return true;
                        for(const FuncParamType& fp : unwParam->funcParams){
                            if(fp.type && typeRefDirectlyCpuOnly(*fp.type))
                                return true;
                        }
                        continue;
                    }
                    if(typeRefDirectlyCpuOnly(*p.type))
                        return true;
                }
            }
            return false;
        };

        b8 changed = true;
        while(changed){
            changed = false;
            for(TypeAliasDecl* a : m_unit.typeAliases){
                if(!a || a->isExtern || isCpuOnlyDeclPtr(a))
                    continue;
                b8 depCpuOnly = a->aliasedType && typeRefDirectlyCpuOnly(*a->aliasedType);
                if(!depCpuOnly && a->aliasedType){
                    visitTypeRef(*a->aliasedType, [&](const void* ptr, const DeclKind::Enum k){
                        if(checkReferencedCpuOnly(ptr, k))
                            depCpuOnly = true;
                    });
                }
                if(depCpuOnly)
                    markIntrinsicCpuOnly(a, changed);
            }
            for(Stmt* gc : m_unit.globalConstants){
                if(!gc || gc->isExtern || gc->isSpecConst || isCpuOnlyDeclPtr(gc))
                    continue;
                b8 depCpuOnly = stmtDirectlyCpuOnly(*gc);
                if(!depCpuOnly){
                    visitStmt(*gc, false, [&](const void* ptr, const DeclKind::Enum k){
                        if(checkReferencedCpuOnly(ptr, k))
                            depCpuOnly = true;
                    });
                }
                if(depCpuOnly)
                    markIntrinsicCpuOnly(gc, changed);
            }
            for(InterfaceDecl* i : m_unit.interfaces){
                if(!i || i->isExtern || isCpuOnlyDeclPtr(i))
                    continue;
                b8 ifaceCpuOnly = false;
                auto checkIfaceRef = [&](const void* ptr, const DeclKind::Enum k){
                    if(checkReferencedCpuOnly(ptr, k))
                        ifaceCpuOnly = true;
                };
                for(const TypeRef* base : i->baseInterfaces){
                    if(!base)
                        continue;
                    if(typeRefDirectlyCpuOnly(*base)){
                        ifaceCpuOnly = true;
                        break;
                    }
                    visitTypeRef(*base, checkIfaceRef);
                    if(ifaceCpuOnly)
                        break;
                }
                for(const MethodDecl* m : i->methods){
                    if(ifaceCpuOnly)
                        break;
                    if(!m || m->isExtern)
                        continue;
                    if(callableUsesCpuOnlyParamOrMode(*m)){
                        ifaceCpuOnly = true;
                        break;
                    }
                    visitCallableSignature(*m, checkIfaceRef);
                }
                if(ifaceCpuOnly)
                    markIntrinsicCpuOnly(i, changed);
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isExtern || cls->isGpuPipeline)
                    continue;
                if(!isCpuOnlyDeclPtr(cls)){
                    b8 clsCpuOnly = false;
                    for(const TypeRef* iface : cls->implementedInterfaces){
                        if(!iface)
                            continue;
                        if(typeRefDirectlyCpuOnly(*iface)){
                            clsCpuOnly = true;
                            break;
                        }
                        visitTypeRef(*iface, [&](const void* ptr, const DeclKind::Enum k){
                            if(checkReferencedCpuOnly(ptr, k))
                                clsCpuOnly = true;
                        });
                        if(clsCpuOnly)
                            break;
                    }
                    for(const FieldDecl* field : cls->fields){
                        if(clsCpuOnly)
                            break;
                        if(!field)
                            continue;
                        if((field->type && typeRefDirectlyCpuOnly(*field->type))
                            || isCpuOnlyDeclPtr(field->resolvedConstructor)
                            || (field->defaultExpr && exprDirectlyCpuOnly(*field->defaultExpr, cls, nullptr))){
                            clsCpuOnly = true;
                            break;
                        }
                        for(const Expr* arg : field->ctorArgs){
                            if(arg && exprDirectlyCpuOnly(*arg, cls, nullptr)){
                                clsCpuOnly = true;
                                break;
                            }
                        }
                        if(!clsCpuOnly && field->type){
                            visitTypeRef(*field->type, [&](const void* ptr, const DeclKind::Enum k){
                                if(checkReferencedCpuOnly(ptr, k))
                                    clsCpuOnly = true;
                            });
                        }
                    }
                    if(clsCpuOnly)
                        markIntrinsicCpuOnly(cls, changed);
                }
                for(MethodDecl* m : cls->methods){
                    if(!m || m->isExtern || m->isSynthesizedMaterialMethod || isCpuOnlyDeclPtr(m) || SymbolTable::IsShaderEntrypoint(*m))
                        continue;
                    b8 methodCpuOnly = isCpuOnlyDeclPtr(cls) || callableUsesCpuOnlyParamOrMode(*m);
                    for(const Stmt* s : m->body){
                        if(methodCpuOnly)
                            break;
                        if(s && stmtDirectlyCpuOnly(*s, cls, m))
                            methodCpuOnly = true;
                    }
                    if(!methodCpuOnly){
                        auto visitor = [&](const void* ptr, const DeclKind::Enum k){
                            if(checkReferencedCpuOnly(ptr, k))
                                methodCpuOnly = true;
                        };
                        visitCallableSignature(*m, visitor);
                        for(const Stmt* s : m->body){
                            if(s){
                                visitStmt(*s, false, visitor, cls, m);
                                markClassThisCallsInStmt(*cls, *s, false, visitor);
                            }
                        }
                    }
                    if(methodCpuOnly)
                        markIntrinsicCpuOnly(m, changed);
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || fn->isExtern || isCpuOnlyDeclPtr(fn) || SymbolTable::IsShaderEntrypoint(*fn) || fn->isSynthesizedGpuHelper)
                    continue;
                b8 fnCpuOnly = callableUsesCpuOnlyParamOrMode(*fn);
                for(const Stmt* s : fn->body){
                    if(fnCpuOnly)
                        break;
                    if(s && stmtDirectlyCpuOnly(*s, nullptr, fn))
                        fnCpuOnly = true;
                }
                if(!fnCpuOnly){
                    auto visitor = [&](const void* ptr, const DeclKind::Enum k){
                        if(checkReferencedCpuOnly(ptr, k))
                            fnCpuOnly = true;
                    };
                    visitCallableSignature(*fn, visitor);
                    for(const Stmt* s : fn->body){
                        if(s)
                            visitStmt(*s, false, visitor, nullptr, fn);
                    }
                }
                if(fnCpuOnly)
                    markIntrinsicCpuOnly(fn, changed);
            }
            for(MethodDecl* ool : m_unit.outOfLineMethods){
                if(!ool || ool->isExtern || isCpuOnlyDeclPtr(ool) || SymbolTable::IsShaderEntrypoint(*ool))
                    continue;
                b8 oolCpuOnly = isCpuOnlyDeclPtr(ool->declaringClass) || callableUsesCpuOnlyParamOrMode(*ool);
                for(const Stmt* s : ool->body){
                    if(oolCpuOnly)
                        break;
                    if(s && stmtDirectlyCpuOnly(*s, ool->declaringClass, ool))
                        oolCpuOnly = true;
                }
                if(!oolCpuOnly){
                    auto visitor = [&](const void* ptr, const DeclKind::Enum k){
                        if(checkReferencedCpuOnly(ptr, k))
                            oolCpuOnly = true;
                    };
                    visitCallableSignature(*ool, visitor);
                    for(const Stmt* s : ool->body){
                        if(s){
                            visitStmt(*s, false, visitor, ool->declaringClass, ool);
                            if(ool->declaringClass)
                                markClassThisCallsInStmt(*ool->declaringClass, *s, false, visitor);
                        }
                    }
                }
                if(oolCpuOnly)
                    markIntrinsicCpuOnly(ool, changed);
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
        const auto isNonCpuRoot = [&](const void* const ptr, const b8 explicitGpuOnly)noexcept -> b8{
            return explicitGpuOnly || (isShaderOnlyDeclPtr(ptr) && !isCpuOnlyDeclPtr(ptr));
        };

        for(EnumDecl* e : m_unit.enums){
            if(e && !e->isImported && !e->isExtern && !isNonCpuRoot(e, e->isGpuOnly))
                m_cpuReachableDecls.insert(e);
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(a && !a->isImported && !a->isExtern && !isNonCpuRoot(a, a->isGpuOnly))
                m_cpuReachableDecls.insert(a);
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(gc && !gc->isImported && !gc->isExtern && !gc->isSpecConst && !isNonCpuRoot(gc, gc->isGpuOnly))
                m_cpuReachableDecls.insert(gc);
        }
        for(InterfaceDecl* i : m_unit.interfaces){
            if(i && !i->isImported && !i->isExtern && !isNonCpuRoot(i, i->isGpuOnly))
                m_cpuReachableDecls.insert(i);
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || cls->isImported || cls->isExtern || cls->isGpuPipeline)
                continue;
            if(!isNonCpuRoot(cls, cls->isGpuOnly))
                m_cpuReachableDecls.insert(cls);
            for(MethodDecl* m : cls->methods){
                if(!m || m->isImported || m->isExtern)
                    continue;
                if(m->isCapturedByGpuFor && m->access == AccessSpecifier::Private && cls->friendClasses.empty())
                    continue;
                if(!isNonCpuRoot(m, SymbolTable::IsShaderEntrypoint(*m)))
                    m_cpuReachableDecls.insert(m);
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(!fn || fn->isImported || fn->isExtern)
                continue;
            if(!isNonCpuRoot(fn, SymbolTable::IsShaderEntrypoint(*fn)))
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
                        if(field->resolvedConstructor)
                            visitCpu(field->resolvedConstructor, DeclKind::Method);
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
            for(const MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel || !fn->templateParams.empty())
                    continue;
                for(const ParamDecl& p : fn->params){
                    if(p.type)
                        visitTypeRef(*p.type, visitCpu);
                }
            }
            for(const ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline || !cls->templateParams.empty())
                    continue;
                for(const MethodDecl* cm : cls->methods){
                    if(!cm || cm->isExtern || cm->access != AccessSpecifier::Public)
                        continue;
                    for(usize pi = 0u; pi < cm->params.size(); ++pi){
                        if(cm->params[pi].type && !GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*cls, *cm, pi, cm->params[pi], m_symbols))
                            visitTypeRef(*cm->params[pi].type, visitCpu);
                    }
                }
                for(const ClassDecl::GpuPipelineStageBorrow& borrow : cls->borrowedStages){
                    if(!borrow.resolvedTarget || !borrow.resolvedMethod)
                        continue;
                    for(usize pi = 0u; pi < borrow.resolvedMethod->params.size(); ++pi){
                        if(borrow.resolvedMethod->params[pi].type && !GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*borrow.resolvedTarget, *borrow.resolvedMethod, pi, borrow.resolvedMethod->params[pi], m_symbols))
                            visitTypeRef(*borrow.resolvedMethod->params[pi].type, visitCpu);
                    }
                }
            }
        }
    }

    void finalizeGpuOnly(){
        for(EnumDecl* e : m_unit.enums){
            if(!e || e->isExtern)
                continue;
            if(e->isImported && isShaderOnlyDeclPtr(e))
                e->isGpuOnly = true;
        }
        for(TypeAliasDecl* a : m_unit.typeAliases){
            if(!a || a->isExtern)
                continue;
            if(a->isImported){
                if(isShaderOnlyDeclPtr(a))
                    a->isGpuOnly = true;
            }
            else if(!isCpuReachable(a) && isShaderOnlyDeclPtr(a) && !isCpuOnlyDeclPtr(a)){
                a->isGpuOnly = true;
            }
        }
        for(Stmt* gc : m_unit.globalConstants){
            if(!gc || gc->isExtern)
                continue;
            if(gc->isImported){
                if(gc->isSpecConst || isShaderOnlyDeclPtr(gc))
                    gc->isGpuOnly = true;
            }
            else if(gc->isSpecConst || (!isCpuReachable(gc) && isShaderOnlyDeclPtr(gc) && !isCpuOnlyDeclPtr(gc))){
                gc->isGpuOnly = true;
            }
        }
        for(InterfaceDecl* i : m_unit.interfaces){
            if(!i || i->isExtern)
                continue;
            if(i->isImported){
                if(isShaderOnlyDeclPtr(i)){
                    i->isGpuOnly = true;
                    for(MethodDecl* m : i->methods){
                        if(m)
                            m->isGpuOnly = true;
                    }
                }
            }
            else if(!isCpuReachable(i) && isShaderOnlyDeclPtr(i) && !isCpuOnlyDeclPtr(i)){
                i->isGpuOnly = true;
                for(MethodDecl* m : i->methods){
                    if(m)
                        m->isGpuOnly = true;
                }
            }
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || cls->isExtern)
                continue;
            if(cls->isImported){
                if(cls->isGpuPipeline || isShaderOnlyDeclPtr(cls)){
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
            if(!isCpuReachable(cls) && isShaderOnlyDeclPtr(cls) && !isCpuOnlyDeclPtr(cls))
                cls->isGpuOnly = true;
            for(MethodDecl* m : cls->methods){
                if(m && !m->isImported && !m->isExtern && !isCpuReachable(m)
                    && ((isShaderOnlyDeclPtr(m) && !isCpuOnlyDeclPtr(m)) || m->isCapturedByGpuFor))
                    m->isGpuOnly = true;
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(!fn || fn->isExtern)
                continue;
            if(fn->isImported){
                if(SymbolTable::IsShaderEntrypoint(*fn) || isShaderOnlyDeclPtr(fn))
                    fn->isGpuOnly = true;
            }
            else if(SymbolTable::IsShaderEntrypoint(*fn) || fn->isSynthesizedGpuHelper){
                fn->isGpuOnly = true;
            }
            else if(!isCpuReachable(fn) && isShaderOnlyDeclPtr(fn) && !isCpuOnlyDeclPtr(fn)){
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


public:
    void populateCppIncludedAdhdFiles(){
        m_unit.cppIncludedAdhdFiles.clear();
        if(m_unit.includedAdhdFiles.empty())
            return;

        MStringMap<b8> shaderOnlyFragments(m_arena);
        b8 importsMayPruneIncludes = !m_unit.injectedModuleResolvedKeys.empty();
        const auto recordFragment = [&](const MStringView key, const b8 gpuOnly, const b8 hostEntry = false){
            if(key.empty())
                return;
            importsMayPruneIncludes |= gpuOnly;
            const b8 shaderOnly = gpuOnly && !hostEntry;
            const auto it = shaderOnlyFragments.find(key);
            if(it == shaderOnlyFragments.end())
                shaderOnlyFragments.emplace(MString(key.data(), key.size(), m_arena), shaderOnly);
            else if(!shaderOnly)
                it.value() = false;
        };
        const auto recordDeclarations = [&](const auto& declarations){
            for(const auto* decl : declarations){
                if(decl && decl->isImported && !decl->isExtern)
                    recordFragment(decl->importedSourceFile, decl->isGpuOnly);
            }
        };
        recordDeclarations(m_unit.enums);
        recordDeclarations(m_unit.typeAliases);
        recordDeclarations(m_unit.globalConstants);
        recordDeclarations(m_unit.interfaces);
        for(const ClassDecl* cls : m_unit.classes){
            if(!cls || !cls->isImported || cls->isExtern)
                continue;
            recordFragment(cls->importedSourceFile, cls->isGpuOnly, cls->isGpuPipeline);
            if(!importsMayPruneIncludes){
                for(const MethodDecl* method : cls->methods){
                    if(method && method->isGpuOnly){
                        importsMayPruneIncludes = true;
                        break;
                    }
                }
            }
        }
        for(const MethodDecl* fn : m_unit.freeFunctions){
            if(fn && fn->isImported && !fn->isExtern)
                recordFragment(fn->importedSourceFile, fn->isGpuOnly, fn->isGpuKernel);
        }
        for(const ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg && sg->isImported)
                recordFragment(sg->importedSourceFile, true);
        }
        const auto isImportedShaderOnlyFragment = [&](const MStringView resolvedKey) -> b8{
            const auto it = shaderOnlyFragments.find(resolvedKey);
            return it != shaderOnlyFragments.end() && it.value();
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
        b8 hasLocalGpuOnly = false;
        b8 hasHostCallable = false;
        for(const InterfaceDecl* i : m_unit.interfaces){
            if(i && !i->isImported && !i->isExtern && i->isGpuOnly)
                hasLocalGpuOnly = true;
        }
        for(const TypeAliasDecl* a : m_unit.typeAliases){
            if(a && !a->isImported && !a->isExtern && a->isGpuOnly)
                hasLocalGpuOnly = true;
        }
        for(const Stmt* gc : m_unit.globalConstants){
            if(gc && !gc->isImported && !gc->isExtern && gc->isGpuOnly)
                hasLocalGpuOnly = true;
        }
        for(const ClassDecl* c : m_unit.classes){
            if(!c || c->isImported || c->isExtern)
                continue;
            if(c->isGpuPipeline){
                hasGpuEntrypoint = true;
                continue;
            }
            if(c->isGpuOnly){
                hasLocalGpuOnly = true;
                continue;
            }
            if(c->isLogic || c->isSubsystem || !c->assetTypeName.empty() || !c->systemTypeName.empty() || !c->componentTypeName.empty()){
                hasHostCallable = true;
                continue;
            }
            for(const MethodDecl* m : c->methods){
                if(!m || m->isImported || m->isExtern)
                    continue;
                if(m->isGpuOnly){
                    hasLocalGpuOnly = true;
                    continue;
                }
                if(m->hasBody){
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
            else if(fn->isGpuOnly)
                hasLocalGpuOnly = true;
            else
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
            if(ool->isGpuOnly)
                hasLocalGpuOnly = true;
            else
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
        MStringMap<u8> emittedCppIncludes(m_arena);
        const auto emitUniqueCppInclude = [&](const MStringView path){
            if(path.empty())
                return;
            if(emittedCppIncludes.find(path) != emittedCppIncludes.end())
                return;
            emittedCppIncludes.emplace(MString(path.data(), path.size(), m_arena), 1u);
            m_unit.cppIncludedAdhdFiles.push_back(MString(path.data(), path.size(), m_arena));
        };

        const b8 pruneUnusedGpuIncludes = (hasGpuEntrypoint || hasLocalGpuOnly) && !hasHostCallable;
        if(!pruneUnusedGpuIncludes){
            for(usize i = 0u; i < m_unit.includedAdhdFiles.size(); ++i){
                const MStringView resolvedKey = (i < m_unit.includedAdhdResolvedKeys.size())
                    ? MStringView(m_unit.includedAdhdResolvedKeys[i].data(), m_unit.includedAdhdResolvedKeys[i].size())
                    : MStringView{};
                if(isImportedShaderOnlyFragment(resolvedKey) || isInjectedModuleKey(resolvedKey))
                    continue;
                MStringView includePath(m_unit.includedAdhdFiles[i].data(), m_unit.includedAdhdFiles[i].size());
                if(!resolvedKey.empty()){
                    if(const auto canonIt = canonicalByResolvedKey.find(resolvedKey); canonIt != canonicalByResolvedKey.end())
                        includePath = canonIt.value();
                }
                emitUniqueCppInclude(includePath);
            }
            if(!importsMayPruneIncludes)
                return;
        }

        MStringMap<u8> neededResolvedFiles(m_arena);
        HashSet<const void*, MetaArena> visitedDecls(m_arena);
        HashSet<const void*, MetaArena> inlinedCpuHelpers(m_arena);
        auto markNeededInclude = [&](const MStringView srcFile){
            if(!srcFile.empty() && neededResolvedFiles.find(srcFile) == neededResolvedFiles.end())
                neededResolvedFiles.emplace(MString(srcFile.data(), srcFile.size(), m_arena), 1u);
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
                    markNeededInclude(e->importedSourceFile);
                for(const EnumEntry& entry : e->entries){
                    if(entry.valueExpr)
                        visitExpr(*entry.valueExpr, false, forward);
                }
                break;
            }
            case DeclKind::TypeAlias:{
                const TypeAliasDecl* a = static_cast<const TypeAliasDecl*>(ptr);
                if(a->isImported)
                    markNeededInclude(a->importedSourceFile);
                visitTemplateParams(a->templateParams, forward);
                if(a->aliasedType)
                    visitTypeRef(*a->aliasedType, forward);
                break;
            }
            case DeclKind::GlobalConst:{
                const Stmt* gc = static_cast<const Stmt*>(ptr);
                if(gc->isImported)
                    markNeededInclude(gc->importedSourceFile);
                visitStmt(*gc, false, forward);
                break;
            }
            case DeclKind::Interface:{
                const InterfaceDecl* iface = static_cast<const InterfaceDecl*>(ptr);
                if(iface->isImported)
                    markNeededInclude(iface->importedSourceFile);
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
                    markNeededInclude(cls->importedSourceFile);
                for(const ClassDecl::GpuPipelineStageBorrow& borrow : cls->borrowedStages){
                    if(borrow.resolvedTarget)
                        self(self, borrow.resolvedTarget, DeclKind::Class);
                }
                visitTemplateParams(cls->templateParams, forward);
                for(const TypeRef* iface : cls->implementedInterfaces){
                    if(iface)
                        visitTypeRef(*iface, forward);
                }
                for(const MethodDecl* method : cls->methods){
                    if(method && !method->isExtern && !method->isGpuOnly && !method->hasBody)
                        visitCallableSignature(*method, forward);
                }
                for(const FieldDecl* field : cls->fields){
                    if(!field || field->isStatic)
                        continue;
                    if(field->type)
                        visitTypeRef(*field->type, forward);
                    if(field->defaultExpr)
                        visitExpr(*field->defaultExpr, false, forward);
                    if(field->resolvedConstructor)
                        forward(field->resolvedConstructor, DeclKind::Method);
                    for(const Expr* arg : field->ctorArgs){
                        if(arg) visitExpr(*arg, false, forward);
                    }
                }
                break;
            }
            case DeclKind::Method:{
                const MethodDecl* fn = static_cast<const MethodDecl*>(ptr);
                if(fn->isImported && inlinedCpuHelpers.find(fn) == inlinedCpuHelpers.end() && !fn->importedSourceFile.empty()
                    && !isInjectedModuleKey(fn->importedSourceFile) && !isImportedShaderOnlyFragment(fn->importedSourceFile)){
                    markNeededInclude(fn->importedSourceFile);
                    break;
                }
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

        const auto visitTemplateArgs = [&](const Span<const TypeArg> args){
            for(const TypeArg& arg : args){
                if(arg.type)
                    visitTypeRef(*arg.type, visitNeeded);
                if(arg.constantExpr)
                    visitExpr(*arg.constantExpr, false, visitNeeded);
            }
        };
        const auto visitBody = [&](const MethodDecl& method){
            for(const Stmt* stmt : method.body){
                if(stmt)
                    visitStmt(*stmt, false, visitNeeded);
            }
        };
        const auto visitHostCallable = [&](const MethodDecl& method){
            visitCallableSignature(method, visitNeeded);
            visitBody(method);
        };
        const auto visitCpuRunnerBodyAndHelpers = [&](const MethodDecl& entry, const MVector<CpuRunnerHelperSpec>& helpers){
            for(const CpuRunnerHelperSpec& spec : helpers){
                if(spec.method)
                    inlinedCpuHelpers.insert(spec.method);
                visitTemplateArgs(spec.templateArgs);
            }
            visitBody(entry);
            for(const CpuRunnerHelperSpec& spec : helpers){
                if(spec.method)
                    visitHostCallable(*spec.method);
            }
        };
        const auto visitComputeConstants = [&](const MethodDecl& method){
            if(method.hasNumThreads){
                for(const MStringView dimText : method.numThreads)
                    markConstIdentNeeded(markDeclNeeded, dimText);
            }
            if(method.hasWaveSize)
                markConstIdentNeeded(markDeclNeeded, method.waveSizeText);
        };
        const auto visitKernel = [&](const MethodDecl& kernel, const Span<const TemplateParamDecl> params, const Span<const TypeArg> args){
            visitComputeConstants(kernel);
            visitCallableSignature(kernel, visitNeeded);
            MVector<CpuRunnerHelperSpec> helpers(m_arena);
            if(GpuPartitionAnalyzer::SupportsCpuKernelRun(kernel, m_symbols, params, args, &helpers))
                visitCpuRunnerBodyAndHelpers(kernel, helpers);
        };
        const auto visitStageParams = [&](const ClassDecl& pipeline, const MethodDecl& method){
            for(usize pi = 0u; pi < method.params.size(); ++pi){
                const ParamDecl& param = method.params[pi];
                if(param.type && !GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, param, m_symbols))
                    visitTypeRef(*param.type, visitNeeded);
            }
        };
        const auto visitPipelineMethods = [&](const ClassDecl& pipeline){
            for(const MethodDecl* method : pipeline.methods){
                if(!method || method->isExtern || method->access != AccessSpecifier::Public)
                    continue;
                if(method->name == "compute")
                    visitComputeConstants(*method);
                visitStageParams(pipeline, *method);
            }
        };
        const auto visitBorrowedStages = [&](const ClassDecl& pipeline){
            for(const ClassDecl::GpuPipelineStageBorrow& borrow : pipeline.borrowedStages){
                if(!borrow.resolvedTarget)
                    continue;
                visitNeeded(borrow.resolvedTarget, DeclKind::Class);
                if(borrow.resolvedMethod)
                    visitStageParams(*borrow.resolvedTarget, *borrow.resolvedMethod);
            }
        };
        const auto visitPipeline = [&](const ClassDecl& pipeline, const GpuTemplateInstantiation* inst){
            if(inst)
                visitBorrowedStages(pipeline);
            visitPipelineMethods(pipeline);
            if(!inst)
                visitBorrowedStages(pipeline);
            if(const MethodDecl* compute = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "compute")){
                const Span<const TemplateParamDecl> params = inst ? Span<const TemplateParamDecl>(inst->templatePipeline->templateParams) : Span<const TemplateParamDecl>{};
                const Span<const TypeArg> args = inst ? Span<const TypeArg>(inst->templateArgs) : Span<const TypeArg>{};
                MVector<CpuRunnerHelperSpec> helpers(m_arena);
                if(GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(pipeline, m_symbols, params, args, &helpers)){
                    visitCallableSignature(*compute, visitNeeded);
                    visitCpuRunnerBodyAndHelpers(*compute, helpers);
                }
            }
            if(const ClassDecl* vertIn = GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(pipeline, m_symbols)){
                if(inst)
                    visitNeeded(vertIn, DeclKind::Class);
                for(const FieldDecl* field : vertIn->fields){
                    if(field && !field->isStatic && field->type)
                        visitTypeRef(*field->type, visitNeeded);
                }
            }
        };

        for(const MethodDecl* fn : m_unit.freeFunctions){
            if(!fn || fn->isImported || fn->isExtern)
                continue;
            if(fn->isGpuKernel){
                if(fn->templateParams.empty())
                    visitKernel(*fn, {}, {});
            }
            else if(!pruneUnusedGpuIncludes && !fn->isGpuOnly)
                visitHostCallable(*fn);
        }
        if(!pruneUnusedGpuIncludes){
            for(const ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isImported || cls->isExtern || cls->isGpuOnly || cls->isGpuPipeline)
                    continue;
                for(const MethodDecl* method : cls->methods){
                    if(method && !method->isImported && !method->isExtern && !method->isGpuOnly)
                        visitHostCallable(*method);
                }
            }
            for(const MethodDecl* method : m_unit.outOfLineMethods){
                if(method && !method->isImported && !method->isExtern && !method->isGpuOnly)
                    visitHostCallable(*method);
            }
        }
        for(const ClassDecl* cls : m_unit.classes){
            if(cls && !cls->isImported && !cls->isExtern && cls->isGpuPipeline && cls->templateParams.empty())
                visitPipeline(*cls, nullptr);
        }
        for(const ClassTemplateInstantiation* inst : m_unit.templateInstantiations){
            if(!inst || inst->isImported || !inst->templateDecl || inst->templateDecl->isGpuOnly)
                continue;
            visitNeeded(inst->templateDecl, DeclKind::Class);
            visitTemplateArgs(inst->templateArgs);
        }
        for(const GpuTemplateInstantiation* inst : m_unit.gpuTemplateInstantiations){
            if(!inst || inst->isImported)
                continue;
            if(inst->templateKernel && inst->templateKernel->isImported)
                markNeededInclude(inst->templateKernel->importedSourceFile);
            if(inst->templatePipeline && inst->templatePipeline->isImported)
                markNeededInclude(inst->templatePipeline->importedSourceFile);
            visitTemplateArgs(inst->templateArgs);
            if(inst->concreteKernel && inst->templateKernel)
                visitKernel(*inst->concreteKernel, inst->templateKernel->templateParams, inst->templateArgs);
            if(inst->concretePipeline && inst->templatePipeline)
                visitPipeline(*inst->concretePipeline, inst);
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
            emitUniqueCppInclude(entry.canonicalPath);
        }
    }


private:
    TranslationUnit& m_unit;
    const SymbolTable& m_symbols;
    MetaArena& m_arena;
    HashSet<const void*, MetaArena> m_shaderOnlyDecls;
    HashSet<const void*, MetaArena> m_cpuOnlyDecls;
    HashSet<const void*, MetaArena> m_cpuReachableDecls;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct PushConstVisitFrame{
    const TypeRef& type;
    const PushConstVisitFrame* prev = nullptr;
};

[[nodiscard]] b8 IsPushConstClassVisited(const PushConstVisitFrame* frame, const TypeRef& type, const SymbolTable& symbols)noexcept{
    const TypeComparator comparator(symbols);
    while(frame){
        if(comparator.areEquivalentIgnoringRefMode(&frame->type, &type))
            return true;
        frame = frame->prev;
    }
    return false;
}

[[nodiscard]] Expected<void, MStringView> ValidatePushConstantType(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    u32 depth,
    const PushConstVisitFrame* visitedClasses
)noexcept;

[[nodiscard]] Expected<void, MStringView> ValidateGpuHandleTypeRef(
    const TypeRef& effective,
    const GpuHandleKind::Enum handleKind,
    const SymbolTable& symbols,
    const PushConstVisitFrame* visitedClasses = nullptr,
    const u32 depth = 0u
)noexcept{
    if(BuiltinTypeSemantics::IsGpuTypedBufferHandle(handleKind)){
        if(effective.templateArgs.size() != 1u || !effective.templateArgs[0].type){
            return MakeUnexpected(MStringView((handleKind == GpuHandleKind::Ptr)
                ? "'Ptr<T>' requires exactly one pointee element type"
                : "GPU buffer or constant handle requires exactly one element type"));
        }
        const TypeRef& elemType = *effective.templateArgs[0].type;
        if(symbols.resolveRefMode(&elemType) != ParamPassingMode::None || TypeLayoutAnalyzer(symbols).containsSimdRegisterType(elemType)){
            return MakeUnexpected(MStringView("GPU buffer or constant handle requires a plain memory-layout element type"));
        }
        if(IsPushConstClassVisited(visitedClasses, elemType, symbols)){
            if(handleKind == GpuHandleKind::Ptr)
                return {};
            return MakeUnexpected(MStringView("recursive GPU buffer or constant element type requires a 'Ptr<T>' for the recursive link"));
        }
        return ValidatePushConstantType(elemType, symbols, depth, visitedClasses);
    }

    if(BuiltinTypeSemantics::IsGpuHandleCpuTextureCompatible(handleKind)){
        if(effective.templateArgs.size() != 1u || !effective.templateArgs[0].type){
            return MakeUnexpected(MStringView("'GpuTexture*' requires one scalar or 2/4-lane float/int texel type"));
        }
        if(!IsValidTexturePixelElementType(*effective.templateArgs[0].type, symbols)){
            return MakeUnexpected(MStringView("'GpuTexture*' element type must be a scalar or 2/3/4-lane 'f32', 'f16', 'i8/u8', 'i16/u16', or 'i32/u32' texel type"));
        }
        return {};
    }

    if(!effective.templateArgs.empty()){
        return MakeUnexpected(MStringView("non-generic GPU handle does not accept template arguments"));
    }
    return {};
}

};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void GpuPartitionAnalyzer::Analyze(TranslationUnit& unit, MetaArena& arena, const SymbolTable& symbols){
    __hidden_adhd_gpu_partition::GpuAnalyzerState state(unit, symbols, arena);
    state.run();
}

void GpuPartitionAnalyzer::CollectCppIncludes(TranslationUnit& unit, MetaArena& arena, const SymbolTable& symbols){
    __hidden_adhd_gpu_partition::GpuAnalyzerState state(unit, symbols, arena);
    state.populateCppIncludedAdhdFiles();
}

////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_gpu_partition{

[[nodiscard]] Expected<void, MStringView> ValidatePushConstantType(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const u32 depth,
    const PushConstVisitFrame* const visitedClasses
)noexcept{
    if(depth > 16u){
        return MakeUnexpected(MStringView("type nesting depth exceeded in GPU parameter"));
    }
    if(typeRef.isAuto || typeRef.isFuncType){
        return MakeUnexpected(MStringView("GPU parameter type cannot be 'auto' or a function type"));
    }
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    if(effective.refMode != ParamPassingMode::None){
        return MakeUnexpected(MStringView("GPU push-constant parameter cannot contain reference members"));
    }
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind != GpuHandleKind::None)
        return ValidateGpuHandleTypeRef(effective, handleKind, symbols, visitedClasses, depth);
    if(baseName == "void" || baseName == "usize" || baseName == "isize"){
        return MakeUnexpected(MStringView("GPU parameters cannot use 'void', 'usize', or 'isize' (use fixed-width 'u32' or 'u64')"));
    }
    if(baseName == "VectorHalf"){
        return MakeUnexpected(MStringView("use 'f16x4' storage for a 'VectorHalf' parameter across the CPU/GPU boundary"));
    }
    if(IsShaderOnlyBuiltinType(baseName) || IsShaderOnlyBuiltinType(effective.name)){
        return MakeUnexpected(MStringView("shader-only types (textures/buffers/raytracing handles) cannot be passed across the CPU/GPU boundary"));
    }
    if(BuiltinTypeSemantics::IsScalarType(baseName))
        return {};
    if(SymbolTable::IsSimdType(baseName) || SymbolTable::IsUnalignedVectorType(baseName))
        return {};
    if(symbols.findEnum(baseName) != nullptr)
        return {};
    if(baseName == "Array"){
        if(effective.templateArgs.size() < 2u || !effective.templateArgs[0].type){
            return MakeUnexpected(MStringView("GPU parameter 'Array<T, N>' requires element type and positive constant extent"));
        }
        u64 count = 0u;
        if(!TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count)){
            return MakeUnexpected(MStringView("GPU parameter 'Array<T, N>' extent must be a compile-time constant in [1, 1024]"));
        }
        if(const auto element = ValidatePushConstantType(*effective.templateArgs[0].type, symbols, depth + 1u, visitedClasses); !element)
            return element;
        if(depth == 0u && GpuPartitionAnalyzer::CountGpuHandleLeaves(effective, symbols, 0u) > s_MaxGpuHandleArrayExtent){
            return MakeUnexpected(MStringView("GPU parameter handle leaf count exceeds maximum supported limit (1024)"));
        }
        return {};
    }
    if(const ClassDecl* cls = symbols.findClass(baseName)){
        if((cls->isExtern && !cls->isSlangStruct) || cls->isGpuPipeline || cls->isArenaOwner || cls->needsClassArena
            || cls->isAbstract || cls->isExtensible || cls->concreteBase != nullptr || cls->hasExplicitDestructor
            || !cls->implementedInterfaces.empty()
            || cls->isLogic || cls->isSubsystem || !cls->assetTypeName.empty() || !cls->systemTypeName.empty() || !cls->componentTypeName.empty()){
            return MakeUnexpected(MStringView("GPU parameter class must be a plain value class without arena, inheritance, destructors, or interfaces"));
        }
        if(!cls->templateParams.empty() && effective.templateArgs.empty()){
            return MakeUnexpected(MStringView("GPU parameter template class requires concrete type arguments"));
        }
        const PushConstVisitFrame nextFrame{ effective, visitedClasses };
        for(const FieldDecl* f : cls->fields){
            if(!f || f->isStatic)
                continue;
            const TypeRef* fieldType = f->type;
            if(fieldType && !cls->templateParams.empty())
                fieldType = symbols.substituteTypeParams(*fieldType, cls->templateParams, effective.templateArgs);
            if(!fieldType)
                return MakeUnexpected(MStringView("GPU parameter field must have a concrete type"));
            if(const auto field = ValidatePushConstantType(*fieldType, symbols, depth + 1u, &nextFrame); !field)
                return field;
        }
        if(depth == 0u && GpuPartitionAnalyzer::CountGpuHandleLeaves(effective, symbols, 0u) > s_MaxGpuHandleArrayExtent){
            return MakeUnexpected(MStringView("GPU parameter handle leaf count exceeds maximum supported limit (1024)"));
        }
        return {};
    }
    return MakeUnexpected(MStringView("GPU push-constant parameter type is not portable between CPU and GPU"));
}

};


GpuPipelineMergedParam::GpuPipelineMergedParam(const ParamDecl& param, const SymbolTable& symbols)noexcept
    : mode(param.mode)
    , name(param.name)
    , span(param.span)
    , isGloballyCoherent(param.isGloballyCoherent)
{
    setType(param.type, symbols);
}

void GpuPipelineMergedParam::setType(const TypeRef* const resolvedType, const SymbolTable& symbols)noexcept{
    type = resolvedType;
    const TypeRef* const unwrapped = type ? symbols.unwrapTypeAlias(type) : nullptr;
    const TypeRef* const effective = unwrapped ? unwrapped : type;
    handleKind = effective
        ? BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(effective->name))
        : GpuHandleKind::None;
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
    if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(pSize, pAlign, type, symbols, GpuDataLayoutKind::Scalar))
        return false;
    inOutOffset = ::AlignUp(inOutOffset, pAlign);
    inOutOffset += pSize;
    if(pAlign > inOutMaxAlign)
        inOutMaxAlign = pAlign;
    return true;
}

};


namespace __hidden_adhd_gpu_partition{

[[nodiscard]] Expected<void, MString> ValidateFieldListGpuAbiLayout(
    const MStringView structName,
    const Span<const FieldDecl* const> declOrderFields,
    const usize cppTotalSize,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    const b8 checkTailStride,
    const u32 depth
){
    if(depth > 16u)
        return {};

    usize gpuOffset = 0u;
    usize maxGpuAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 1u;
    usize nonStaticCount = 0u;
    for(const FieldDecl* f : declOrderFields){
        if(!f || f->isStatic || !f->type)
            continue;
        ++nonStaticCount;
        usize fGpuSize = 0u;
        usize fGpuAlign = 1u;
        if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(fGpuSize, fGpuAlign, *f->type, symbols, layoutKind)){
            MString reason("GPU ABI layout cannot be verified on '", symbols.arena());
            reason.append(structName.data(), structName.size());
            reason.push_back('.');
            reason.append(f->name.data(), f->name.size());
            reason.append("': unsupported GPU field type");
            return MakeUnexpected(Move(reason));
        }
        gpuOffset = ::AlignUp(gpuOffset, fGpuAlign);
        if(f->resolvedOffset != gpuOffset){
            MString reason("GPU ABI mismatch on '", symbols.arena());
            reason.append(structName.data(), structName.size());
            reason.push_back('.');
            reason.append(f->name.data(), f->name.size());
            reason.append("': C++ field offset (");
            AppendUnsignedDecimal(reason, f->resolvedOffset);
            reason.append(") diverges from GPU layout offset (");
            AppendUnsignedDecimal(reason, gpuOffset);
            reason.append(")");
            return MakeUnexpected(Move(reason));
        }
        if(f->resolvedSize != fGpuSize){
            MString reason("GPU ABI mismatch on '", symbols.arena());
            reason.append(structName.data(), structName.size());
            reason.push_back('.');
            reason.append(f->name.data(), f->name.size());
            reason.append("': C++ field size (");
            AppendUnsignedDecimal(reason, f->resolvedSize);
            reason.append(") diverges from GPU layout size (");
            AppendUnsignedDecimal(reason, fGpuSize);
            reason.append(")");
            return MakeUnexpected(Move(reason));
        }
        if(auto nested = GpuPartitionAnalyzer::ValidateGpuTypeAbiLayout(*f->type, symbols, layoutKind, false, depth + 1u); !nested)
            return nested;
        gpuOffset += fGpuSize;
        if(fGpuAlign > maxGpuAlign)
            maxGpuAlign = fGpuAlign;
    }

    if(nonStaticCount == 0u){
        MString reason("GPU ABI mismatch on '", symbols.arena());
        reason.append(structName.data(), structName.size());
        reason.append("': empty struct has 1-byte C++ sizeof vs 0-byte GPU layout");
        return MakeUnexpected(Move(reason));
    }

    if(checkTailStride){
        const usize effectiveAlign = (layoutKind == GpuDataLayoutKind::Std140)
            ? ::AlignUp(maxGpuAlign, static_cast<usize>(16u))
            : maxGpuAlign;
        const usize gpuTotalSize = (gpuOffset == 0u) ? 0u : ::AlignUp(gpuOffset, effectiveAlign);
        if(gpuOffset > 0u && cppTotalSize != gpuTotalSize){
            MString reason("GPU ABI size/stride mismatch on '", symbols.arena());
            reason.append(structName.data(), structName.size());
            reason.append("': C++ sizeof is ");
            AppendUnsignedDecimal(reason, cppTotalSize);
            reason.append(" bytes, but GPU layout stride is ");
            AppendUnsignedDecimal(reason, gpuTotalSize);
            reason.append(" bytes (check tail padding or alignment)");
            return MakeUnexpected(Move(reason));
        }
    }
    return {};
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

[[nodiscard]] Expected<void, MString> ValidateGpuStructAbiLayout(
    const ClassDecl& cls,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    const b8 checkTailStride = true,
    const u32 depth = 0u
){
    if(depth > 16u || (cls.isExtern && (!cls.isSlangStruct || cls.hasExplicitLayout)) || cls.isGpuPipeline || !cls.templateParams.empty() || cls.isMaterialStruct() || cls.isMaterialPatch())
        return {};
    if(cls.isGpuOnly && cls.totalSize == 0u && !cls.fields.empty())
        return {};

    const auto& fields = !cls.orderedFields.empty() ? cls.orderedFields : cls.fields;
    return ValidateFieldListGpuAbiLayout(
        cls.name,
        Span<const FieldDecl* const>(fields.data(), fields.size()),
        cls.totalSize,
        symbols,
        layoutKind,
        checkTailStride,
        depth
    );
}

};


namespace __hidden_adhd_gpu_partition{

struct CpuRunnerAnalysisState{
    MVector<CpuRunnerHelperSpec> active;
    MVector<CpuRunnerHelperSpec> validated;
    MString* failure = nullptr;

    MVector<CpuRunnerHelperSpec>* outHelpers = nullptr;
    Span<const TemplateParamDecl> activeTemplateParams;
    Span<const TypeArg> activeTemplateArgs;
    MetaArena& arena;

    CpuRunnerAnalysisState(MetaArena& inArena, MVector<CpuRunnerHelperSpec>* helpers, const Span<const TemplateParamDecl> params, const Span<const TypeArg> args)noexcept
        : active(inArena)
        , validated(inArena)
        , outHelpers(helpers)
        , activeTemplateParams(params)
        , activeTemplateArgs(args)
        , arena(inArena)
    {}

    [[nodiscard]] b8 reject(const MStringView type, const MStringView operation, const MStringView reason)const noexcept{
        if(failure && failure->empty()){
            for(const CpuRunnerHelperSpec& entry : active)
                failure->append(entry.method->name).append(" -> ");
            if(!type.empty())
                failure->append(type).push_back('.');
            failure->append(operation).push_back(' ');
            failure->append(reason);
        }
        return false;
    }

    [[nodiscard]] Span<const TypeArg> copyTypeArgs(const Span<const TypeArg> src)noexcept{
        if(src.empty())
            return {};
        void* mem = arena.allocate(alignof(TypeArg), sizeof(TypeArg) * src.size());
        TypeArg* dst = static_cast<TypeArg*>(mem);
        for(usize i = 0u; i < src.size(); ++i)
            ::new(dst + i) TypeArg(src[i]);
        return Span<const TypeArg>(dst, src.size());
    }

    [[nodiscard]] b8 containsSpec(
        const MVector<CpuRunnerHelperSpec>& list,
        const MethodDecl* const m,
        const Span<const TypeArg> args,
        const SymbolTable& symbols
    )const noexcept{
        for(const CpuRunnerHelperSpec& entry : list){
            if(entry.method == m && GpuPartitionAnalyzer::AreTemplateArgSpansEqual(entry.templateArgs, args, symbols))
                return true;
        }
        return false;
    }

    void recordHelper(
        const MethodDecl* const m,
        const Span<const TypeArg> args,
        const SymbolTable& symbols
    )noexcept{
        if(!outHelpers || !m)
            return;
        if(containsSpec(*outHelpers, m, args, symbols))
            return;
        outHelpers->push_back(CpuRunnerHelperSpec{ m, copyTypeArgs(args) });
    }
};

[[nodiscard]] b8 ContainsGpuHandleTypeRecursive(
    const TypeRef* const tr,
    const SymbolTable& symbols,
    const u32 depth = 0u
)noexcept{
    if(!tr || depth > 16u)
        return false;
    const TypeRef* unw = symbols.unwrapTypeAlias(tr);
    const TypeRef& eff = unw ? *unw : *tr;
    if(eff.isFuncType){
        if(eff.funcReturnType && ContainsGpuHandleTypeRecursive(eff.funcReturnType, symbols, depth + 1u))
            return true;
        for(const FuncParamType& fp : eff.funcParams){
            if(fp.type && ContainsGpuHandleTypeRecursive(fp.type, symbols, depth + 1u))
                return true;
        }
        return false;
    }
    const MStringView base = symbols.resolveBaseTypeName(eff.name);
    if(BuiltinTypeSemantics::ClassifyGpuHandleType(base) != GpuHandleKind::None
        || GpuPartitionAnalyzer::IsGpuHandleStructType(eff, symbols))
        return true;
    for(const TypeArg& ta : eff.templateArgs){
        if(ta.type && ContainsGpuHandleTypeRecursive(ta.type, symbols, depth + 1u))
            return true;
    }
    return false;
}

[[nodiscard]] b8 AreMethodParamsCpuRunnerCompatible(
    const ClassDecl* ownerClass,
    const MethodDecl& method,
    const SymbolTable& symbols,
    const b8 skipStageIo,
    const Span<const TemplateParamDecl> activeTemplateParams = {},
    const Span<const TypeArg> activeTemplateArgs = {}
)noexcept{
    for(usize pi = 0u; pi < method.params.size(); ++pi){
        const ParamDecl& p = method.params[pi];
        if(ownerClass && skipStageIo && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*ownerClass, method, pi, p, symbols))
            continue;
        if(!p.type)
            return false;
        const TypeRef* resolvedPType = (!activeTemplateParams.empty() && activeTemplateArgs.size() == activeTemplateParams.size())
            ? symbols.substituteTypeParams(*p.type, activeTemplateParams, activeTemplateArgs)
            : p.type;
        if(!resolvedPType)
            resolvedPType = p.type;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedPType);
        const TypeRef& effective = unwrapped ? *unwrapped : *resolvedPType;
        if(effective.isFuncType){
            if(p.mode != ParamPassingMode::Const)
                return false;
            if(effective.funcReturnType && ContainsGpuHandleTypeRecursive(effective.funcReturnType, symbols))
                return false;
            for(const FuncParamType& fp : effective.funcParams){
                if(fp.type && ContainsGpuHandleTypeRecursive(fp.type, symbols))
                    return false;
            }
            continue;
        }
        const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
        if(hk != GpuHandleKind::None){
            if(!BuiltinTypeSemantics::IsGpuHandleCpuKernelCompatible(hk))
                return false;
            if(BuiltinTypeSemantics::IsGpuTypedBufferHandle(hk)
                && !effective.templateArgs.empty() && effective.templateArgs[0].type
                && GpuPartitionAnalyzer::ContainsGpuHandleField(*effective.templateArgs[0].type, symbols, false)){
                if(BuiltinTypeSemantics::IsGpuBufferSpanOrPtr(hk) && p.mode != ParamPassingMode::Const)
                    return false;
                if(!GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(*effective.templateArgs[0].type, symbols))
                    return false;
            }
        }
        if(GpuPartitionAnalyzer::IsGpuHandleStructType(*resolvedPType, symbols)){
            if(baseName != "Array"){
                const ClassDecl* pCls = symbols.findClass(baseName);
                if(!pCls || pCls->isExtern || pCls->isGpuPipeline)
                    return false;
                if(!pCls->templateParams.empty() && effective.templateArgs.size() != pCls->templateParams.size())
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
    const b8 skipStageIo,
    const b8 allowGroupSync,
    CpuRunnerAnalysisState& state
)noexcept{
    if(!callable.hasBody)
        return false;
    const b8 hasActiveSub = (state.activeTemplateArgs.size() == state.activeTemplateParams.size());
    if(!callable.templateParams.empty() && (!hasActiveSub || state.activeTemplateParams.size() < callable.templateParams.size()))
        return false;
    if(state.containsSpec(state.validated, &callable, state.activeTemplateArgs, symbols))
        return true;
    if(!AreMethodParamsCpuRunnerCompatible(ownerPipeline, callable, symbols, skipStageIo, state.activeTemplateParams, state.activeTemplateArgs))
        return false;
    if((!ownerPipeline || !ownerPipeline->isGpuPipeline) && !callable.isGpuKernel && callable.returnType){
        const TypeRef* resolvedRet = (!state.activeTemplateParams.empty() && state.activeTemplateArgs.size() == state.activeTemplateParams.size())
            ? symbols.substituteTypeParams(*callable.returnType, state.activeTemplateParams, state.activeTemplateArgs)
            : callable.returnType;
        if(!resolvedRet)
            resolvedRet = callable.returnType;
        const TypeRef* retUnw = symbols.unwrapTypeAlias(resolvedRet);
        const TypeRef& retEff = retUnw ? *retUnw : *resolvedRet;
        if(GpuPartitionAnalyzer::IsGpuHandleStructType(*resolvedRet, symbols)
            && !GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(retEff, symbols))
            return false;
    }
    if(state.containsSpec(state.active, &callable, state.activeTemplateArgs, symbols))
        return false;
    state.active.push_back(CpuRunnerHelperSpec{ &callable, state.copyTypeArgs(state.activeTemplateArgs) });

    auto resolveTypeRef = [&](const TypeRef& tr)noexcept -> const TypeRef*{
        if(state.activeTemplateParams.empty() || state.activeTemplateArgs.size() != state.activeTemplateParams.size())
            return &tr;
        const TypeRef* sub = symbols.substituteTypeParams(tr, state.activeTemplateParams, state.activeTemplateArgs);
        return sub ? sub : &tr;
    };

    const auto isMacroCustomized = [&](const auto* d)noexcept -> b8{
        return d && d->isImported && !d->importedSourceFile.empty() && symbols.isMacroCustomizedSourceFile(d->importedSourceFile);
    };
    if(isMacroCustomized(&callable) || isMacroCustomized(ownerPipeline))
        return false;
    auto typeRefMacroCustomized = [&](const auto& self, const TypeRef& tr, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        const TypeRef* resolvedTr = resolveTypeRef(tr);
        if(const TypeAliasDecl* ta = symbols.findTypeAlias(resolvedTr->name); isMacroCustomized(ta))
            return true;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedTr);
        const TypeRef& effective = unwrapped ? *unwrapped : *resolvedTr;
        if(effective.isFuncType){
            if(effective.funcReturnType && self(self, *effective.funcReturnType, depth + 1u))
                return true;
            for(const FuncParamType& fp : effective.funcParams){
                if(fp.type && self(self, *fp.type, depth + 1u))
                    return true;
            }
            return false;
        }
        const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
        if(isMacroCustomized(symbols.findClass(baseName)) || isMacroCustomized(symbols.findEnum(baseName)))
            return true;
        for(const TypeArg& ta : effective.templateArgs){
            if(ta.type && self(self, *ta.type, depth + 1u))
                return true;
        }
        return false;
    };
    for(const ParamDecl& p : callable.params){
        if(p.type && typeRefMacroCustomized(typeRefMacroCustomized, *p.type, 0u))
            return false;
    }
    if(callable.returnType && typeRefMacroCustomized(typeRefMacroCustomized, *callable.returnType, 0u))
        return false;

    auto typeRefCpuOk = [&](const auto& self, const TypeRef& tr, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        const TypeRef* resolvedTr = resolveTypeRef(tr);
        if(const TypeAliasDecl* ta = symbols.findTypeAlias(resolvedTr->name); isMacroCustomized(ta))
            return false;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedTr);
        const TypeRef& effective = unwrapped ? *unwrapped : *resolvedTr;
        if(effective.isFuncType){
            if(effective.funcReturnType && (!self(self, *effective.funcReturnType, depth + 1u) || ContainsGpuHandleTypeRecursive(effective.funcReturnType, symbols)))
                return false;
            for(const FuncParamType& fp : effective.funcParams){
                if(fp.type && (!self(self, *fp.type, depth + 1u) || ContainsGpuHandleTypeRecursive(fp.type, symbols)))
                    return false;
            }
            return true;
        }
        const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
        if(baseName != "VectorHalf" && baseName != "RayDesc" && baseName != "RayQuery"
            && (IsShaderOnlyBuiltinType(effective.name) || IsShaderOnlyBuiltinType(baseName)))
            return false;
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
        if(hk != GpuHandleKind::None){
            if(!BuiltinTypeSemantics::IsGpuHandleCpuKernelCompatible(hk))
                return false;
            if(BuiltinTypeSemantics::IsGpuTypedBufferHandle(hk)
                && !effective.templateArgs.empty() && effective.templateArgs[0].type
                && GpuPartitionAnalyzer::ContainsGpuHandleField(*effective.templateArgs[0].type, symbols, false)){
                if(!GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(*effective.templateArgs[0].type, symbols))
                    return false;
            }
        }
        if(const ClassDecl* c = symbols.findClass(baseName); c){
            if(isMacroCustomized(c))
                return false;
            if(c->isGpuOnly){
                if(!c->isExtern && !c->isGpuPipeline
                    && GpuPartitionAnalyzer::NeedsCpuRunnerStruct(*resolvedTr, symbols)
                    && GpuPartitionAnalyzer::AreAllGpuHandleFieldsCpuCompatible(effective, symbols))
                    return true;
                return false;
            }
        }
        if(const EnumDecl* e = symbols.findEnum(baseName); e && (e->isGpuOnly || isMacroCustomized(e)))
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

    const auto resolveCallTemplateArgs = [&](const Span<const TypeArg> rawArgs)noexcept -> MVector<TypeArg>{
        MVector<TypeArg> outArgs(state.arena);
        outArgs.reserve(rawArgs.size());
        for(const TypeArg& ta : rawArgs)
            outArgs.push_back(state.activeTemplateParams.empty() ? ta : TypeSubstitution::SubstituteTemplateArg(ta, state.activeTemplateParams, state.activeTemplateArgs, state.arena));
        return outArgs;
    };

    const auto validateHelperCallee = [&](const ClassDecl* const calleeOwner, const MethodDecl& fn, const Span<const TypeArg> rawArgs, const b8 recordAlwaysIfNonWrapped) -> b8{
        if(isMacroCustomized(&fn))
            return false;
        if(fn.isExtern)
            return !fn.isSlangExtern || fn.isCppExtern();
        if(fn.isGpuKernel)
            return false;
        if(ownerPipeline && !ownerPipeline->isGpuPipeline && calleeOwner == nullptr
            && GpuPartitionAnalyzer::CallableNeedsWrappedCpuHelper(fn, symbols))
            return false;
        MVector<TypeArg> concreteArgs = resolveCallTemplateArgs(rawArgs);
        if(!fn.templateParams.empty() && concreteArgs.size() != fn.templateParams.size())
            return false;
        const Span<const TemplateParamDecl> prevParams = state.activeTemplateParams;
        const Span<const TypeArg> prevArgs = state.activeTemplateArgs;
        state.activeTemplateParams = fn.templateParams;
        state.activeTemplateArgs = concreteArgs;
        const b8 ok = SupportsCpuKernelBodyImpl(calleeOwner, fn, symbols, false, allowGroupSync, state);
        state.activeTemplateParams = prevParams;
        state.activeTemplateArgs = prevArgs;
        if(!ok)
            return false;
        if(recordAlwaysIfNonWrapped || !fn.templateParams.empty() || GpuPartitionAnalyzer::CallableNeedsWrappedCpuHelper(fn, symbols))
            state.recordHelper(&fn, concreteArgs, symbols);
        return true;
    };

    auto exprCpuOk = [&](const auto& self, const auto& stmtCheck, const Expr& e)noexcept -> b8{
        if(e.kind == ExprKind::Lambda){
            for(const LambdaCapture& cap : e.lambdaCaptures){
                if(cap.capturedType && !typeRefCpuOk(typeRefCpuOk, *cap.capturedType, 0u))
                    return false;
            }
            for(const ParamDecl& lp : e.lambdaParams){
                if(lp.type && !typeRefCpuOk(typeRefCpuOk, *lp.type, 0u))
                    return false;
            }
            if(e.lambdaReturnType && !typeRefCpuOk(typeRefCpuOk, *e.lambdaReturnType, 0u))
                return false;
            for(const Stmt* ls : e.lambdaBody){
                if(ls && !stmtCheck(stmtCheck, *ls))
                    return false;
            }
            return true;
        }
        if(e.kind == ExprKind::Identifier){
            if(e.resolvedCallee){
                const Span<const TypeArg> rawArgs(e.callTemplateArgs.data(), e.callTemplateArgs.size());
                if(!validateHelperCallee(nullptr, *e.resolvedCallee, rawArgs, false))
                    return false;
            }
            if(e.isBuiltinConstant){
                if(const BuiltinGlobalConstantInfo* c = FindBuiltinGlobalConstant(e.text);
                    c && c->isShaderOnly && !BuiltinTypeSemantics::IsGpuRayQueryCpuConstantName(e.text))
                    return false;
            }
            if(symbols.findShaderGlobal(e.text) != nullptr)
                return false;
            if(const Stmt* gc = symbols.findGlobalConstant(e.text); gc && !gc->isSpecConst && (isSlangOnlyDecl(gc) || isMacroCustomized(gc)))
                return false;
            if(e.resolvedCallee && isMacroCustomized(e.resolvedCallee))
                return false;
        }
        if(e.kind == ExprKind::ScopeAccess && !e.scopeChain.empty()){
            const EnumDecl* const scopeEnum = symbols.findEnum(e.scopeChain[0]);
            const ClassDecl* const scopeClass = symbols.findClass(e.scopeChain[0]);
            if(isSlangOnlyDecl(scopeEnum) || isSlangOnlyDecl(scopeClass) || isMacroCustomized(scopeEnum) || isMacroCustomized(scopeClass))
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
                    return validateHelperCallee(nullptr, *loadFn, {}, false);
                };
                if(!MaterialMetadataExtractor::VisitLoadMaterialDependencies(
                    *e.resolvedMaterialInterface,
                    e.arguments.size() == 1u,
                    true,
                    symbols,
                    checkMaterialClass,
                    checkMaterialLoader,
                    symbols.arena()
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
                const GpuHandleKind::Enum ctorHk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee);
                if(ctorHk != GpuHandleKind::None){
                    if(!BuiltinTypeSemantics::IsGpuHandleCpuKernelCompatible(ctorHk))
                        return false;
                    if(ctorHk == GpuHandleKind::Span){
                        if(e.arguments.size() != 0u && e.arguments.size() != 2u && e.arguments.size() != 3u)
                            return false;
                    }
                    else if(e.arguments.size() > 1u){
                        return false;
                    }
                }
                if(e.isBuiltinCall){
                    const MStringView callee = e.lhs->text;
                    const b8 isAllowedCpuQuery =
                        callee == "GpuIndex"
                        || callee == "GpuIndex2"
                        || callee == "GpuIndex3"
                        || BuiltinTypeSemantics::IsGpuWorkgroupIndexBuiltinName(callee)
                        || BuiltinTypeSemantics::IsGpuWaveQueryBuiltinName(callee);
                    if(isAllowedCpuQuery){
                        if(ownerPipeline && !ownerPipeline->isGpuPipeline)
                            return false;
                    }
                    else{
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
                        else if(const BuiltinFunctionInfo* fnInfo = FindBuiltinFunction(callee); fnInfo && !GpuBuiltinSupport(*fnInfo, callee).cpuRunner)
                            return state.reject({}, callee, "requires GPU execution");
                    }
                }
                else if(e.isUserCallableCall && !e.isFuncInvocation){
                    const usize argCount = e.arguments.size();
                    const MethodDecl* fn = (e.resolvedCallee && !e.resolvedCallee->declaringClass)
                        ? e.resolvedCallee
                        : symbols.findFreeFunction(e.lhs->text, &argCount);
                    if(!fn)
                        fn = symbols.findFreeFunction(e.lhs->text);
                    if(!fn)
                        return false;
                    if(!validateHelperCallee(nullptr, *fn, EffectiveCallTemplateArgs(e), false))
                        return false;
                }
            }
            else if(e.lhs->kind == ExprKind::ThisMember || (e.lhs->kind == ExprKind::MemberAccess && e.lhs->lhs && e.lhs->lhs->cachedTypeRef)){
                auto validateClassMethodCall = [&](
                    const ClassDecl& targetCls,
                    const Span<const TypeArg> clsArgs,
                    const MethodDecl& m,
                    const Span<const TypeArg> rawCallArgs,
                    const b8 methodAllowGroupSync,
                    const b8 allowGpuOnlyMethod
                ) -> b8{
                    if(isMacroCustomized(&targetCls) || isMacroCustomized(&m))
                        return false;
                    if(m.isGpuKernel || (m.isExtern && m.isSlangExtern && !m.isCppExtern()) || (m.isGpuOnly && !allowGpuOnlyMethod))
                        return false;
                    MVector<TemplateParamDecl> mergedParams(state.arena);
                    MVector<TypeArg> mergedArgs(state.arena);
                    if(!targetCls.templateParams.empty()){
                        MVector<TypeArg> resolvedClsArgs = resolveCallTemplateArgs(clsArgs);
                        if(resolvedClsArgs.size() != targetCls.templateParams.size())
                            return false;
                        for(const TemplateParamDecl& tp : targetCls.templateParams)
                            mergedParams.push_back(tp);
                        for(const TypeArg& ta : resolvedClsArgs)
                            mergedArgs.push_back(ta);
                    }
                    if(!m.templateParams.empty()){
                        MVector<TypeArg> resolvedCallArgs = resolveCallTemplateArgs(rawCallArgs);
                        if(resolvedCallArgs.size() != m.templateParams.size())
                            return false;
                        for(const TemplateParamDecl& tp : m.templateParams)
                            mergedParams.push_back(tp);
                        for(const TypeArg& ta : resolvedCallArgs)
                            mergedArgs.push_back(ta);
                    }
                    const Span<const TemplateParamDecl> prevP = state.activeTemplateParams;
                    const Span<const TypeArg> prevA = state.activeTemplateArgs;
                    state.activeTemplateParams = Span<const TemplateParamDecl>(mergedParams.data(), mergedParams.size());
                    state.activeTemplateArgs = Span<const TypeArg>(mergedArgs.data(), mergedArgs.size());
                    const b8 mOk = SupportsCpuKernelBodyImpl(&targetCls, m, symbols, false, methodAllowGroupSync, state);
                    state.activeTemplateParams = prevP;
                    state.activeTemplateArgs = prevA;
                    return mOk;
                };
                if(e.lhs->kind == ExprKind::ThisMember){
                    if(!ownerPipeline)
                        return false;
                    const usize argCount = e.arguments.size();
                    const MethodDecl* m = (e.resolvedCallee && e.resolvedCallee->declaringClass == ownerPipeline)
                        ? e.resolvedCallee
                        : symbols.findClassMethod(*ownerPipeline, e.lhs->text, &argCount);
                    if(!m)
                        m = symbols.findClassMethod(*ownerPipeline, e.lhs->text);
                    if(ownerPipeline->isGpuPipeline){
                        if(!m || m->isExtern || m->access == AccessSpecifier::Public)
                            return false;
                        const Span<const TypeArg> rawArgs = EffectiveCallTemplateArgs(e);
                        if(!validateHelperCallee(ownerPipeline, *m, rawArgs, true))
                            return false;
                    }
                    else{
                        if(!m || m->isExtern)
                            return false;
                        const Span<const TypeArg> ownerClsArgs = (!ownerPipeline->templateParams.empty() && state.activeTemplateArgs.size() >= ownerPipeline->templateParams.size())
                            ? state.activeTemplateArgs.subspan(0u, ownerPipeline->templateParams.size())
                            : Span<const TypeArg>{};
                        TypeRef ownerTr(state.arena);
                        ownerTr.name = ownerPipeline->name;
                        for(const TypeArg& ta : ownerClsArgs)
                            ownerTr.templateArgs.push_back(ta);
                        const b8 ownerIsHandleStruct = !ownerPipeline->isExtern && !ownerPipeline->isGpuPipeline
                            && GpuPartitionAnalyzer::NeedsCpuRunnerStruct(ownerTr, symbols);
                        const Span<const TypeArg> rawArgs = EffectiveCallTemplateArgs(e);
                        if(!validateClassMethodCall(*ownerPipeline, ownerClsArgs, *m, rawArgs, false, ownerIsHandleStruct))
                            return false;
                    }
                }
                else{
                    const TypeRef* resolvedRecv = resolveTypeRef(*e.lhs->lhs->cachedTypeRef);
                    const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedRecv);
                    const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : resolvedRecv->name);
                    const MStringView mName = e.lhs->text;
                    if(!GpuReceiverSupport(recvBase, mName).cpuRunner)
                        return state.reject(recvBase, mName, "requires GPU execution");
                    if(const ClassDecl* cls = symbols.findClass(recvBase)){
                        const usize argCount = e.arguments.size();
                        const MethodDecl* m = (e.resolvedCallee && e.resolvedCallee->declaringClass == cls)
                            ? e.resolvedCallee
                            : symbols.findClassMethod(*cls, mName, &argCount);
                        if(!m)
                            m = symbols.findClassMethod(*cls, mName);
                        const b8 recvIsHandleStruct = !cls->isExtern && !cls->isGpuPipeline
                            && GpuPartitionAnalyzer::NeedsCpuRunnerStruct(*resolvedRecv, symbols);
                        if(m && ((m->isExtern && m->isSlangExtern && !m->isCppExtern()) || (m->isGpuOnly && !recvIsHandleStruct)))
                            return false;
                        if(m && !m->isExtern && !cls->isExtern && !cls->isGpuPipeline
                            && (m->hasBody || !m->isImported || recvIsHandleStruct)){
                            const Span<const TypeArg> clsArgs = unwrapped
                                ? Span<const TypeArg>(unwrapped->templateArgs.data(), unwrapped->templateArgs.size())
                                : Span<const TypeArg>{};
                            const Span<const TypeArg> rawArgs = EffectiveCallTemplateArgs(e);
                            if(!validateClassMethodCall(*cls, clsArgs, *m, rawArgs, false, recvIsHandleStruct))
                                return false;
                        }
                    }
                }
            }
            else if(e.lhs->kind == ExprKind::ScopeAccess && e.lhs->scopeChain.size() == 2u){
                if(const BuiltinFunctionInfo* scopedBuiltin = FindBuiltinScopedFunction(e.lhs->scopeChain[0], e.lhs->scopeChain[1]); scopedBuiltin && scopedBuiltin->isShaderOnly)
                    return state.reject(e.lhs->scopeChain[0], e.lhs->scopeChain[1], "requires GPU execution");
            }
        }
        if((e.kind == ExprKind::Binary || e.kind == ExprKind::Unary || e.kind == ExprKind::Index) && e.lhs && e.lhs->cachedTypeRef){
            const MStringView opSym = (e.kind == ExprKind::Index) ? OperatorSemantics::s_SubscriptSymbol : e.text;
            const usize arity = (e.kind == ExprKind::Unary) ? 0u : 1u;
            const TypeRef* resolvedRecv = resolveTypeRef(*e.lhs->cachedTypeRef);
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedRecv);
            const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : resolvedRecv->name);
            if(const ClassDecl* cls = symbols.findClass(recvBase)){
                const MethodDecl* opMethod = (e.resolvedCallee && e.resolvedCallee->declaringClass == cls)
                    ? e.resolvedCallee
                    : symbols.findClassOperator(*cls, opSym, &arity);
                if(opMethod){
                    if(isMacroCustomized(cls) || isMacroCustomized(opMethod))
                        return false;
                    const b8 recvIsHandleStruct = !cls->isExtern && !cls->isGpuPipeline
                        && GpuPartitionAnalyzer::NeedsCpuRunnerStruct(*resolvedRecv, symbols);
                    if((opMethod->isExtern && opMethod->isSlangExtern && !opMethod->isCppExtern()) || (opMethod->isGpuOnly && !recvIsHandleStruct))
                        return false;
                    if(!opMethod->isExtern && !cls->isExtern && !cls->isGpuPipeline
                        && (opMethod->hasBody || !opMethod->isImported || recvIsHandleStruct)){
                        MVector<TemplateParamDecl> mergedParams(state.arena);
                        MVector<TypeArg> mergedArgs(state.arena);
                        if(!cls->templateParams.empty() && unwrapped && unwrapped->templateArgs.size() == cls->templateParams.size()){
                            MVector<TypeArg> resolvedClsArgs = resolveCallTemplateArgs(Span<const TypeArg>(unwrapped->templateArgs.data(), unwrapped->templateArgs.size()));
                            for(const TemplateParamDecl& tp : cls->templateParams)
                                mergedParams.push_back(tp);
                            for(const TypeArg& ta : resolvedClsArgs)
                                mergedArgs.push_back(ta);
                        }
                        const Span<const TemplateParamDecl> prevP = state.activeTemplateParams;
                        const Span<const TypeArg> prevA = state.activeTemplateArgs;
                        state.activeTemplateParams = Span<const TemplateParamDecl>(mergedParams.data(), mergedParams.size());
                        state.activeTemplateArgs = Span<const TypeArg>(mergedArgs.data(), mergedArgs.size());
                        const b8 opAllowSync = allowGroupSync && !GpuPartitionAnalyzer::NeedsCpuRunnerStruct(*resolvedRecv, symbols);
                        const b8 opOk = SupportsCpuKernelBodyImpl(cls, *opMethod, symbols, false, opAllowSync, state);
                        state.activeTemplateParams = prevP;
                        state.activeTemplateArgs = prevA;
                        if(!opOk)
                            return false;
                    }
                }
            }
        }
        if(e.kind == ExprKind::MemberAccess && e.lhs && e.lhs->cachedTypeRef && (e.text == "byteOffset" || e.text == "slot")){
            const TypeRef* resolvedRecv = resolveTypeRef(*e.lhs->cachedTypeRef);
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedRecv);
            const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : resolvedRecv->name);
            const GpuHandleKind::Enum kind = BuiltinTypeSemantics::ClassifyGpuHandleType(recvBase);
            if((kind == GpuHandleKind::Span && e.text == "byteOffset") || (kind != GpuHandleKind::None && e.text == "slot"))
                return state.reject(recvBase, e.text, "reads GPU descriptor metadata unavailable on the CPU");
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
            const TypeRef* resolvedVar = resolveTypeRef(*s.varType);
            const TypeRef* unwrapped = symbols.unwrapTypeAlias(resolvedVar);
            const TypeRef& eff = unwrapped ? *unwrapped : *resolvedVar;
            if(GpuPartitionAnalyzer::IsGpuHandleStructType(*resolvedVar, symbols)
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
    const CpuRunnerHelperSpec validatedSpec = state.active.back();
    state.active.pop_back();
    if(bodyOk)
        state.validated.push_back(validatedSpec);
    return bodyOk;
}

};


namespace __hidden_adhd_gpu_partition{

[[nodiscard]] const MethodDecl* ResolveCpuRunnerHelper(const Expr& expr, const SymbolTable& symbols, const ClassDecl* const ownerPipeline)noexcept{
    if(expr.isBuiltinCall)
        return nullptr;
    const MethodDecl* callee = expr.resolvedCallee;
    if(expr.kind == ExprKind::Call && expr.lhs){
        const usize argCount = expr.arguments.size();
        if(!callee && expr.lhs->kind == ExprKind::Identifier && expr.isUserCallableCall && !expr.isFuncInvocation){
            callee = symbols.findFreeFunction(expr.lhs->text, &argCount);
            if(!callee)
                callee = symbols.findFreeFunction(expr.lhs->text);
        }
        else if(!callee && expr.lhs->kind == ExprKind::ThisMember && ownerPipeline){
            callee = symbols.findClassMethod(*ownerPipeline, expr.lhs->text, &argCount);
            if(!callee)
                callee = symbols.findClassMethod(*ownerPipeline, expr.lhs->text);
        }
    }
    else if(expr.kind != ExprKind::Binary && expr.kind != ExprKind::Unary && expr.kind != ExprKind::Index)
        return nullptr;
    return callee && callee->hasBody && !callee->isExtern && !callee->isGpuKernel ? callee : nullptr;
}

};

namespace __hidden_adhd_gpu_partition{
struct NumericUsage{
    const SymbolTable& symbols;
    GpuNumericRequirements& requirements;
    mutable b8 usesUniformBuffer = false;
    mutable b8 usesStorage16 = false;
    mutable HashSet<const ClassDecl*, MetaArena> visitedClasses;
    mutable HashSet<const ClassDecl*, MetaArena> storageClasses;
    mutable HashSet<const ClassDecl*, MetaArena> initializedClasses;
    mutable HashSet<const Stmt*, MetaArena> visitedGlobals;

    NumericUsage(const SymbolTable& table, GpuNumericRequirements& result)
        : symbols(table)
        , requirements(result)
        , visitedClasses(table.arena())
        , storageClasses(table.arena())
        , initializedClasses(table.arena())
        , visitedGlobals(table.arena())
    {}

    [[nodiscard]] b8 operator()(const MethodDecl& method)const noexcept{
        if(method.isConstructor && initializers(method.declaringClass))
            return true;
        type(method.returnType);
        parameters(method, {});
        return complete();
    }

    [[nodiscard]] b8 operator()(const Expr& expr)const noexcept{
        if((expr.isNamespaceScopedSymbol || expr.kind == ExprKind::ScopeAccess) && globalInitializer(expr))
            return true;
        const TypeRef* constructed = AggregateDefaultType(expr);
        if(initializers(constructed ? constructed : symbols.classConstructorType(expr)))
            return true;
        observe(expr.resolvedScalarType);
        observe(expr.resolvedSimdType);
        observe(expr.resolvedUnalignedType);
        type(expr.targetType);
        type(expr.cachedTypeRef);
        const auto args = EffectiveCallTemplateArgs(expr);
        if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const TypeRef* receiver = symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef);
            if(receiver){
                const auto kind = BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(receiver->name));
                if(kind == GpuHandleKind::RawBuffer || kind == GpuHandleKind::RWRawBuffer){
                    arguments(args, true);
                    if(args.empty() && (expr.lhs->text == "store" || expr.lhs->text == "storeUniform") && expr.arguments.size() == 2u){
                        if(const Expr* value = expr.arguments[1]){
                            type(value->cachedTypeRef, true);
                            observe(value->resolvedScalarType, true);
                            observe(value->resolvedUnalignedType, true);
                        }
                    }
                    return complete();
                }
            }
        }
        arguments(args);
        if(!args.empty() && expr.resolvedCallee)
            parameters(*expr.resolvedCallee, args);
        return complete();
    }

    [[nodiscard]] b8 operator()(const Stmt& stmt)const noexcept{
        if(const TypeRef* constructed = AggregateDefaultType(stmt); constructed && initializers(constructed))
            return true;
        type(stmt.varType);
        type(stmt.inferredAutoType);
        return complete();
    }

    [[nodiscard]] b8 complete()const noexcept{
        return requirements.needsFloat64 && requirements.needsStorageBuffer8BitAccess && usesUniformBuffer && usesStorage16;
    }

    [[nodiscard]] b8 globalInitializer(const Expr& expr)const noexcept;

    [[nodiscard]] b8 initializers(const ClassDecl* cls)const noexcept;

    [[nodiscard]] b8 initializers(const TypeRef* ref)const noexcept;

    void observe(MStringView name, const b8 stored = false)const noexcept{
        if(name.empty())
            return;
        if(const auto* vector = FindBuiltinSimdVectorType(name))
            name = vector->xyzScalarType;
        else if(const auto* storage = FindBuiltinUnalignedVectorType(name))
            name = storage->laneScalarType;
        else if(const auto* matrix = FindBuiltinSimdMatrixType(name)){
            requirements.needsFloat64 |= matrix->isDoubleReg;
            return;
        }
        else if(const auto* decl = symbols.findEnum(name))
            name = decl->sizeTypeName;
        if(name == BuiltinTypeSemantics::Float64ScalarTypeName())
            requirements.needsFloat64 = true;
        else if(name == "i8" || name == "u8"){
            requirements.needsInt8 = true;
            requirements.needsStorageBuffer8BitAccess |= stored;
        }
        else if(stored && (name == "i16" || name == "u16" || name == "f16"))
            usesStorage16 = true;
    }

    void arguments(const Span<const TypeArg> args, const b8 stored = false)const noexcept{
        for(const TypeArg& arg : args)
            type(arg.type, stored);
    }

    void type(const TypeRef* ref, const b8 stored = false)const noexcept{
        if(!ref || complete())
            return;
        const TypeRef* resolved = symbols.unwrapTypeAlias(ref);
        const TypeRef& actual = resolved ? *resolved : *ref;
        const MStringView name = symbols.resolveBaseTypeName(actual.name);
        observe(name, stored);
        const auto kind = BuiltinTypeSemantics::ClassifyGpuHandleType(name);
        usesUniformBuffer |= kind == GpuHandleKind::Constant;
        const b8 inBuffer = stored || BuiltinTypeSemantics::IsGpuTypedBufferHandle(kind);
        arguments(actual.templateArgs, inBuffer);
        const ClassDecl* cls = symbols.findClass(name);
        if(!cls || cls->isExtern || !(inBuffer ? storageClasses : visitedClasses).insert(cls).second)
            return;
        for(const FieldDecl* field : cls->fields){
            if(field && !field->isStatic)
                type(field->type, inBuffer);
        }
    }

    void parameters(const MethodDecl& method, const Span<const TypeArg> args)const noexcept{
        for(const ParamDecl& param : method.params){
            if(!param.type)
                continue;
            type(!args.empty() && method.templateParams.size() == args.size()
                ? symbols.substituteTypeParams(*param.type, method.templateParams, args)
                : param.type);
        }
    }
};

template<typename PredT>
[[nodiscard]] b8 ExprMatchesImpl(
    const Expr& expr,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept;

template<typename PredT>
[[nodiscard]] b8 StmtMatchesImpl(
    const Stmt& stmt,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept;

template<typename PredT>
[[nodiscard]] b8 MethodMatchesImpl(
    const MethodDecl& m,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept{
    if(!visitedMethods.insert(&m).second)
        return false;
    if constexpr(requires{ pred(m); }){
        if(pred(m))
            return true;
    }
    for(const Stmt* s : m.body){
        if(s && StmtMatchesImpl(*s, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    return false;
}

template<typename PredT>
[[nodiscard]] b8 ExprMatchesImpl(
    const Expr& expr,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept{
    if constexpr(requires{ pred(expr); }){
        if(pred(expr))
            return true;
    }
    else if constexpr(requires{ pred(expr.text); }){
        if(expr.kind == ExprKind::Call && expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::Identifier && pred(expr.lhs->text))
            return true;
    }
    if(recurseHelpers){
        if(const MethodDecl* callee = ResolveCpuRunnerHelper(expr, symbols, ownerPipeline); callee && MethodMatchesImpl(*callee, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
        if(AnyAggregateConstructor(AggregateDefaultType(expr), symbols, [&](const MethodDecl& ctor){
            return MethodMatchesImpl(ctor, symbols, ctor.declaringClass, true, pred, visitedMethods);
        }))
            return true;
    }
    if(expr.lhs && ExprMatchesImpl(*expr.lhs, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(expr.rhs && ExprMatchesImpl(*expr.rhs, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    for(const Expr* arg : expr.arguments){
        if(arg && ExprMatchesImpl(*arg, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    for(const Stmt* ls : expr.lambdaBody){
        if(ls && StmtMatchesImpl(*ls, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    return false;
}

template<typename PredT>
[[nodiscard]] b8 StmtMatchesImpl(
    const Stmt& stmt,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const b8 recurseHelpers,
    const PredT& pred,
    HashSet<const MethodDecl*, MetaArena>& visitedMethods
)noexcept{
    if constexpr(requires{ pred(stmt); }){
        if(pred(stmt))
            return true;
    }
    if(recurseHelpers && stmt.resolvedConstructor && stmt.resolvedConstructor->hasBody && !stmt.resolvedConstructor->isExtern
        && MethodMatchesImpl(*stmt.resolvedConstructor, symbols, stmt.resolvedConstructor->declaringClass, recurseHelpers, pred, visitedMethods))
        return true;
    if(recurseHelpers && AnyAggregateConstructor(AggregateDefaultType(stmt), symbols, [&](const MethodDecl& ctor){
        return MethodMatchesImpl(ctor, symbols, ctor.declaringClass, true, pred, visitedMethods);
    }))
        return true;
    if(stmt.initStmt && StmtMatchesImpl(*stmt.initStmt, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(stmt.condition && ExprMatchesImpl(*stmt.condition, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(stmt.stepExpr && ExprMatchesImpl(*stmt.stepExpr, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    if(stmt.expr && ExprMatchesImpl(*stmt.expr, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
        return true;
    for(const Expr* a : stmt.arguments){
        if(a && ExprMatchesImpl(*a, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    for(const Stmt* sub : stmt.statements){
        if(sub && StmtMatchesImpl(*sub, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    for(const Stmt* sub : stmt.elseStatements){
        if(sub && StmtMatchesImpl(*sub, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
    }
    for(const SwitchCase& sc : stmt.switchCases){
        if(sc.matchExpr && ExprMatchesImpl(*sc.matchExpr, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
            return true;
        for(const Stmt* sub : sc.statements){
            if(sub && StmtMatchesImpl(*sub, symbols, ownerPipeline, recurseHelpers, pred, visitedMethods))
                return true;
        }
    }
    return false;
}

b8 NumericUsage::globalInitializer(const Expr& expr)const noexcept{
    const Stmt* constant = symbols.findGlobalConstantRef(expr);
    if(!constant || constant->isExtern || !visitedGlobals.insert(constant).second)
        return false;
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    return StmtMatchesImpl(*constant, symbols, nullptr, true, *this, visited);
}

b8 NumericUsage::initializers(const TypeRef* ref)const noexcept{
    const TypeRef* element = UnwrapArrayElementType(symbols, ref);
    const ClassDecl* cls = element ? symbols.findClassForTypeRef(*element) : nullptr;
    if(!cls || cls->isExtern)
        return false;
    if(initializers(cls))
        return true;
    if(cls->templateParams.empty() || element->templateArgs.empty())
        return false;
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    for(const FieldDecl* field : cls->fields){
        if(!field || field->isStatic || field->defaultExpr || field->hasCtorInit || !field->type)
            continue;
        const TypeRef* concrete = symbols.substituteTypeParams(field->type, cls->templateParams, element);
        const TypeRef* value = UnwrapArrayElementType(symbols, concrete);
        const ClassDecl* member = value ? symbols.findClassForTypeRef(*value) : nullptr;
        if(!member || member->isExtern)
            continue;
        if(const MethodDecl* ctor = symbols.findClassConstructor(*member, 0u)){
            if(MethodMatchesImpl(*ctor, symbols, member, true, *this, visited))
                return true;
        }
        else if(initializers(value))
            return true;
    }
    return false;
}

b8 NumericUsage::initializers(const ClassDecl* const cls)const noexcept{
    if(!cls || cls->isExtern || !initializedClasses.insert(cls).second)
        return false;
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    for(const FieldDecl* field : cls->fields){
        if(!field || field->isStatic)
            continue;
        if(field->defaultExpr && ExprMatchesImpl(*field->defaultExpr, symbols, nullptr, true, *this, visited))
            return true;
        if(field->resolvedConstructor && MethodMatchesImpl(*field->resolvedConstructor, symbols, nullptr, true, *this, visited))
            return true;
        if(!field->defaultExpr && !field->resolvedConstructor && field->type && initializers(field->type))
            return true;
        for(const Expr* arg : field->ctorArgs){
            if(arg && ExprMatchesImpl(*arg, symbols, nullptr, true, *this, visited))
                return true;
        }
    }
    return false;
}

template<typename PredT>
[[nodiscard]] b8 CpuRunnerBodyMatches(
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
    return MethodMatchesImpl(*target, symbols, ownerPipeline, recurseHelpers, pred, visited);
}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 GpuPartitionAnalyzer::ComputeGpuTypeLayout(
    usize& outSize,
    usize& outAlign,
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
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
        outSize = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 12u;
        outAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 4u;
        return true;
    }
    if(handleKind == GpuHandleKind::Ptr){
        outSize = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 8u;
        outAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 8u;
        return true;
    }
    if(handleKind != GpuHandleKind::None){
        outSize = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 4u;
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
        if(baseName == "VectorHalf"){
            outSize = 8u;
            outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? 2u : 8u;
            return true;
        }
        const usize elemSize = simdInfo->isDoubleReg ? 8u : 4u;
        if(simdInfo->isMixed){
            outSize = elemSize * 4u;
            outAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : elemSize;
            outSize = AlignUp(outSize, outAlign);
            return true;
        }
        outSize = 16u * (simdInfo->isDoubleReg ? 2u : 1u);
        if(simdInfo->lanes == 2u)
            outSize = elemSize * 2u;
        else if(simdInfo->lanes == 3u)
            outSize = elemSize * 3u;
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
        if(!ComputeGpuTypeLayout(elemSize, elemAlign, *effective.templateArgs[0].type, symbols, layoutKind, depth + 1u))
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
            if(!ComputeGpuTypeLayout(fSize, fAlign, fieldType, symbols, layoutKind, depth + 1u))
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
            const auto& fields = !cls->orderedFields.empty() ? cls->orderedFields : cls->fields;
            for(const FieldDecl* f : fields){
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
    GpuPipelineParamLayout layout;
    return ComputeGpuPipelineParamLayout(merged, symbols, layout) ? layout.byteSize : s_MaxGpuPushConstantBytes + 1u;
}

u8 GpuPartitionAnalyzer::ComputeThreadgroupDim(const MethodDecl& method)noexcept{
    if(method.isGpuKernel)
        return (method.gpuKernelDim >= 1u && method.gpuKernelDim <= 3u) ? method.gpuKernelDim : 1u;
    if(method.hasResolvedNumThreads){
        if(method.resolvedNumThreads[2] > 1u)
            return 3u;
        if(method.resolvedNumThreads[1] > 1u)
            return 2u;
        return 1u;
    }
    const auto isAxisGreaterThanOne = [&](const usize idx)noexcept -> b8{
        if(method.numThreadExprs[idx]){
            const Expr* e = method.numThreadExprs[idx];
            if(e->kind == ExprKind::IntegerLiteral && !e->text.empty()){
                u64 v = 0u;
                if(LiteralDecoder::TryParseUnsignedIntegerLiteral(e->text, v))
                    return v > 1u;
            }
        }
        const MStringView text = method.numThreads[idx];
        if(text.empty())
            return false;
        u64 v = 0u;
        if(LiteralDecoder::TryParseUnsignedIntegerLiteral(text, v))
            return v > 1u;
        return text != "1";
    };
    if(isAxisGreaterThanOne(2u))
        return 3u;
    if(isAxisGreaterThanOne(1u))
        return 2u;
    return 1u;
}

Expected<void, MString> GpuPartitionAnalyzer::ValidateGpuTypeAbiLayout(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    const b8 checkTailStride,
    const u32 depth
){
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType || typeRef.refMode != ParamPassingMode::None)
        return {};
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    if(effective.refMode != ParamPassingMode::None)
        return {};

    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    if(baseName == "Array" && !effective.templateArgs.empty() && effective.templateArgs[0].type){
        const TypeRef& elemType = *effective.templateArgs[0].type;
        if(auto nested = ValidateGpuTypeAbiLayout(elemType, symbols, layoutKind, true, depth + 1u); !nested)
            return nested;
        usize cppElemSize = 0u;
        usize cppElemAlign = 1u;
        usize gpuElemSize = 0u;
        usize gpuElemAlign = 1u;
        LayoutOptimizer(symbols.arena(), symbols).resolveTypeSizeAndAlign(elemType, cppElemSize, cppElemAlign);
        if(cppElemSize > 0u
            && ComputeGpuTypeLayout(gpuElemSize, gpuElemAlign, elemType, symbols, layoutKind)){
            if(layoutKind == GpuDataLayoutKind::Std140)
                gpuElemAlign = ::AlignUp(gpuElemAlign, static_cast<usize>(16u));
            const usize cppStride = ::AlignUp(cppElemSize, cppElemAlign);
            const usize gpuStride = ::AlignUp(gpuElemSize, gpuElemAlign);
            if(cppStride != gpuStride){
                MString reason("GPU ABI mismatch on 'Array' element stride: C++ stride is ", symbols.arena());
                AppendUnsignedDecimal(reason, cppStride);
                reason.append(" bytes, but GPU stride is ");
                AppendUnsignedDecimal(reason, gpuStride);
                reason.append(" bytes");
                return MakeUnexpected(Move(reason));
            }
        }
        return {};
    }

    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(BuiltinTypeSemantics::IsGpuTypedBufferHandle(hk)
        && !effective.templateArgs.empty() && effective.templateArgs[0].type){
        return ValidateGpuTypeAbiLayout(*effective.templateArgs[0].type, symbols, GpuDataLayoutKind::Scalar, true, depth + 1u);
    }
    if(hk != GpuHandleKind::None)
        return {};

    if(const ClassDecl* cls = symbols.findClass(baseName)){
        if((cls->isExtern && (!cls->isSlangStruct || cls->hasExplicitLayout)) || cls->isGpuPipeline)
            return {};
        if(cls->templateParams.empty())
            return __hidden_adhd_gpu_partition::ValidateGpuStructAbiLayout(*cls, symbols, layoutKind, checkTailStride, depth);
        if(!effective.templateArgs.empty()){
            const TypeComparator comparator(symbols);
            for(const ClassTemplateInstantiation* inst : symbols.translationUnit().templateInstantiations){
                if(!inst || inst->templateDecl != cls || !comparator.areTemplateArgListsEqual(inst->templateArgs, effective.templateArgs))
                    continue;
                if(cls->isGpuOnly && inst->totalSize == 0u && !inst->orderedFields.empty())
                    return {};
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
                    checkTailStride,
                    depth
                );
            }
            if(__hidden_adhd_gpu_partition::HasUnresolvedTemplateTypeArg(effective, symbols))
                return {};
            MString reason("GPU ABI layout cannot be verified on uninstantiated template struct '", symbols.arena());
            reason.append(cls->name.data(), cls->name.size());
            reason.push_back('\'');
            return MakeUnexpected(Move(reason));
        }
        return {};
    }

    usize cppSize = 0u;
    usize cppAlign = 1u;
    usize gpuSize = 0u;
    usize gpuAlign = 1u;
    LayoutOptimizer(symbols.arena(), symbols).resolveTypeSizeAndAlign(effective, cppSize, cppAlign);
    if(cppSize > 0u
        && ComputeGpuTypeLayout(gpuSize, gpuAlign, effective, symbols, layoutKind)){
        if(cppSize != gpuSize){
            MString reason("GPU ABI size mismatch on '", symbols.arena());
            reason.append(baseName.data(), baseName.size());
            reason.append("': C++ sizeof is ");
            AppendUnsignedDecimal(reason, cppSize);
            reason.append(" bytes, but GPU layout size is ");
            AppendUnsignedDecimal(reason, gpuSize);
            reason.append(" bytes");
            return MakeUnexpected(Move(reason));
        }
        if(checkTailStride && layoutKind != GpuDataLayoutKind::Scalar){
            const usize effGpuAlign = (layoutKind == GpuDataLayoutKind::Std140)
                ? ::AlignUp(gpuAlign, static_cast<usize>(16u))
                : gpuAlign;
            const usize cppStride = ::AlignUp(cppSize, cppAlign);
            const usize gpuStride = ::AlignUp(gpuSize, effGpuAlign);
            if(cppStride != gpuStride){
                MString reason("GPU ABI stride mismatch on '", symbols.arena());
                reason.append(baseName.data(), baseName.size());
                reason.append("': C++ stride is ");
                AppendUnsignedDecimal(reason, cppStride);
                reason.append(" bytes, but GPU layout stride is ");
                AppendUnsignedDecimal(reason, gpuStride);
                reason.append(" bytes");
                return MakeUnexpected(Move(reason));
            }
        }
    }
    return {};
}

b8 GpuPartitionAnalyzer::CanEmitInterfaceStateHelpers(
    const ClassDecl& decl,
    const SymbolTable& symbols
)noexcept{
    if(decl.isExtern
        || decl.isGpuOnly
        || decl.isGpuPipeline
        || decl.isAbstract
        || !decl.templateParams.empty()
        || decl.implementedInterfaces.empty()
        || decl.isMaterialBlock()
        || decl.isMaterialInterface
        || decl.isMaterialPatch()
        || decl.needsClassArena)
        return false;

    b8 hasPortableInterface = false;
    for(const TypeRef* ifaceRef : decl.implementedInterfaces){
        if(!ifaceRef)
            continue;
        const TypeRef* unw = symbols.unwrapTypeAlias(ifaceRef);
        const MStringView baseIface = symbols.resolveBaseTypeName(unw ? unw->name : ifaceRef->name);
        if(const InterfaceDecl* ifaceDecl = symbols.findInterface(baseIface); ifaceDecl && !ifaceDecl->isExtern && !ifaceDecl->isGpuOnly){
            hasPortableInterface = true;
            break;
        }
    }
    if(!hasPortableInterface)
        return false;

    auto checkStructFieldsModifiable = [&](const auto& self, const ClassDecl& cls, const b8 requirePublic, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        for(const FieldDecl* f : cls.fields){
            if(!f || f->isStatic || !f->type)
                continue;
            if(f->isConst)
                return false;
            if(requirePublic && f->access != AccessSpecifier::Public)
                return false;
            auto checkTypeNested = [&](const auto& selfT, const TypeRef* tr, const u32 tDepth)noexcept -> b8{
                if(!tr || tDepth > 16u)
                    return true;
                const TypeRef* unw = symbols.unwrapTypeAlias(tr);
                const TypeRef& eff = unw ? *unw : *tr;
                const MStringView bn = symbols.resolveBaseTypeName(eff.name);
                if(bn == "Array" && !eff.templateArgs.empty() && eff.templateArgs[0].type)
                    return selfT(selfT, eff.templateArgs[0].type, tDepth + 1u);
                if(const ClassDecl* nested = symbols.findClass(bn))
                    return self(self, *nested, true, depth + 1u);
                return true;
            };
            if(!checkTypeNested(checkTypeNested, f->type, 0u))
                return false;
        }
        return true;
    };
    if(!checkStructFieldsModifiable(checkStructFieldsModifiable, decl, false, 0u))
        return false;

    TypeRef selfRef(symbols.arena());
    selfRef.name = decl.name;
    usize stateSize = 0u;
    usize stateAlign = 1u;
    return ComputeGpuTypeLayout(stateSize, stateAlign, selfRef, symbols, GpuDataLayoutKind::Scalar);
}

b8 GpuPartitionAnalyzer::IsCpuRunnerTemplatedParamType(
    const TypeRef& typeRef,
    const SymbolTable& symbols
)noexcept{
    if(IsGpuHandleStructType(typeRef, symbols))
        return true;
    const TypeRef* unw = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& eff = unw ? *unw : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk == GpuHandleKind::Ptr)
        return true;
    if((hk == GpuHandleKind::Constant || hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer)
        && !eff.templateArgs.empty() && eff.templateArgs[0].type
        && ContainsGpuHandleField(*eff.templateArgs[0].type, symbols, false))
        return true;
    return false;
}

b8 GpuPartitionAnalyzer::AreTemplateArgSpansEqual(
    const Span<const TypeArg> a,
    const Span<const TypeArg> b,
    const SymbolTable& symbols
)noexcept{
    if(a.size() != b.size())
        return false;
    const TypeComparator cmp(symbols);
    for(usize i = 0u; i < a.size(); ++i){
        if(a[i].constantExpr != nullptr || b[i].constantExpr != nullptr){
            if(!AreConstantTemplateArgsEquivalent(a[i], b[i], symbols))
                return false;
        }
        else if(a[i].type != nullptr || b[i].type != nullptr){
            if(!a[i].type || !b[i].type || !cmp.areEquivalentIgnoringRefMode(a[i].type, b[i].type))
                return false;
        }
    }
    return true;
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
        return opts.includePtr && !opts.bufferOrSpanOnly;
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
            .includePtr = true,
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

b8 GpuPartitionAnalyzer::IsGpuHandleStructType(
    const TypeRef& typeRef,
    const SymbolTable& symbols
)noexcept{
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    return BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) == GpuHandleKind::None && ContainsGpuHandleField(effective, symbols, false);
}

b8 GpuPartitionAnalyzer::GpuHelperReturnsMutable(
    const MethodDecl& helper,
    const ClassDecl* const ownerPipeline,
    const SymbolTable& symbols
)noexcept{
    const auto isExprMutable = [&](const auto& selfExpr, const Expr& e)noexcept -> b8{
        if(e.isReadOnlyGpuView)
            return false;
        switch(e.kind){
        case ExprKind::Identifier:{
            for(const ParamDecl& p : helper.params){
                if(p.name != e.text)
                    continue;
                if(p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out)
                    return true;
                if(p.type){
                    const TypeRef* unw = symbols.unwrapTypeAlias(p.type);
                    const MStringView bn = symbols.resolveBaseTypeName(unw ? unw->name : p.type->name);
                    if(BuiltinTypeSemantics::ClassifyGpuHandleType(bn) == GpuHandleKind::Constant)
                        return true;
                }
                return false;
            }
            if(const Stmt* d = e.resolvedLocalDecl){
                if(d->kind == StmtKind::ForRange || d->kind == StmtKind::ParallelForRange)
                    return d->rangeMode != ParamPassingMode::Const;
                return !d->isConst;
            }
            if(symbols.findGlobalConstant(e.text) != nullptr)
                return false;
            return true;
        }
        case ExprKind::ThisMember:{
            if(helper.isConst)
                return false;
            if(ownerPipeline){
                if(const FieldDecl* f = SymbolTable::FindClassField(*ownerPipeline, e.text))
                    return !f->isConst;
            }
            return true;
        }
        case ExprKind::MemberAccess:{
            if(!e.lhs)
                return true;
            if(e.lhs->cachedTypeRef){
                const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->cachedTypeRef);
                const MStringView baseName = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->cachedTypeRef->name);
                if(const ClassDecl* cls = symbols.findClass(baseName)){
                    if(const FieldDecl* f = SymbolTable::FindClassField(*cls, e.text); f && f->isConst)
                        return false;
                }
            }
            return selfExpr(selfExpr, *e.lhs);
        }
        case ExprKind::Index:
            return !e.lhs || selfExpr(selfExpr, *e.lhs);
        case ExprKind::Cast:
            return !e.lhs || selfExpr(selfExpr, *e.lhs);
        case ExprKind::Call:{
            if(e.lhs && e.lhs->kind == ExprKind::MemberAccess && e.lhs->lhs){
                if(e.lhs->lhs->cachedTypeRef){
                    const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->lhs->cachedTypeRef);
                    const MStringView baseName = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->lhs->cachedTypeRef->name);
                    if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) == GpuHandleKind::Constant)
                        return true;
                }
                return selfExpr(selfExpr, *e.lhs->lhs);
            }
            return true;
        }
        default:
            return true;
        }
    };

    b8 sawReturnExpr = false;
    b8 allMutable = true;
    const auto visitStmts = [&](const auto& selfStmt, const Span<const Stmt* const> stmts)noexcept -> void{
        for(const Stmt* const s : stmts){
            if(!s || !allMutable)
                continue;
            if(s->kind == StmtKind::Return && s->expr){
                sawReturnExpr = true;
                if(!isExprMutable(isExprMutable, *s->expr)){
                    allMutable = false;
                    return;
                }
            }
            if(s->initStmt){
                const Stmt* const p = s->initStmt;
                selfStmt(selfStmt, Span<const Stmt* const>(&p, 1u));
            }
            selfStmt(selfStmt, Span<const Stmt* const>(s->statements.data(), s->statements.size()));
            selfStmt(selfStmt, Span<const Stmt* const>(s->elseStatements.data(), s->elseStatements.size()));
            for(const SwitchCase& sc : s->switchCases)
                selfStmt(selfStmt, Span<const Stmt* const>(sc.statements.data(), sc.statements.size()));
        }
    };
    visitStmts(visitStmts, Span<const Stmt* const>(helper.body.data(), helper.body.size()));
    return !sawReturnExpr || allMutable;
}

b8 GpuPartitionAnalyzer::NeedsCpuRunnerStruct(const TypeRef& typeRef, const SymbolTable& symbols)noexcept{
    if(IsGpuHandleStructType(typeRef, symbols))
        return true;
    const ClassDecl* cls = symbols.findClass(symbols.resolveBaseTypeName(typeRef.name));
    if(!cls || cls->isExtern || cls->isGpuPipeline)
        return false;
    for(const MethodDecl* method : cls->methods){
        if(!method || !method->numericSpecialization || !method->isGpuReachable)
            continue;
        for(const ParamDecl& p : method->params){
            if(p.type && BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(p.type->name)) != GpuHandleKind::None)
                return true;
        }
    }
    return false;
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
            return AreAllGpuHandleFieldsCpuCompatible(*effective.templateArgs[0].type, symbols, depth + 1u);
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
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && (!cls->isExtern || cls->isSlangStruct) && !cls->isGpuPipeline){
        if(!cls->templateParams.empty() && effective.templateArgs.size() != cls->templateParams.size())
            return false;
        for(const FieldDecl* f : cls->fields){
            if(!f || f->isStatic || !f->type)
                continue;
            const TypeRef* fieldType = cls->templateParams.empty()
                ? f->type
                : symbols.substituteTypeParams(*f->type, cls->templateParams, effective.templateArgs);
            if(!fieldType || !AreAllGpuHandleFieldsCpuCompatible(*fieldType, symbols, depth + 1u))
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
        if(p.type && IsCpuRunnerTemplatedParamType(*p.type, symbols))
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
        if(p.type && IsCpuRunnerTemplatedParamType(*p.type, symbols))
            return true;
    }
    return false;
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
    if(hk != GpuHandleKind::None)
        return 1u;
    if(baseName == "Array" && effective.templateArgs.size() >= 2u && effective.templateArgs[0].type){
        u64 count = 0u;
        if(TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count)){
            const u64 total = count * CountGpuHandleLeaves(*effective.templateArgs[0].type, symbols, depth + 1u);
            return static_cast<u32>(Min(total, s_MaxGpuHandleArrayExtent + 1u));
        }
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
            if(total > s_MaxGpuHandleArrayExtent)
                return static_cast<u32>(s_MaxGpuHandleArrayExtent + 1u);
        }
        return total;
    }
    return 0u;
}

b8 GpuPartitionAnalyzer::SupportsCpuKernelRun(
    const MethodDecl& kernel,
    const SymbolTable& symbols,
    const Span<const TemplateParamDecl> activeTemplateParams,
    const Span<const TypeArg> activeTemplateArgs,
    MVector<CpuRunnerHelperSpec>* const outCpuHelpers,
    MString* const failure
)noexcept{
    if(outCpuHelpers)
        outCpuHelpers->clear();
    if(!kernel.isGpuKernel || !kernel.hasBody)
        return false;
    if(kernel.hasWaveSize && kernel.waveSize > 64u)
        return false;
    __hidden_adhd_gpu_partition::CpuRunnerAnalysisState state(symbols.arena(), outCpuHelpers, activeTemplateParams, activeTemplateArgs);
    state.failure = failure;
    return __hidden_adhd_gpu_partition::SupportsCpuKernelBodyImpl(nullptr, kernel, symbols, false, true, state);
}

b8 GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(
    const ClassDecl& pipeline,
    const SymbolTable& symbols,
    const Span<const TemplateParamDecl> activeTemplateParams,
    const Span<const TypeArg> activeTemplateArgs,
    MVector<CpuRunnerHelperSpec>* const outCpuHelpers,
    MString* const failure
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
        if(IsGpuPipelineStageIoParam(pipeline, *computeMethod, pi, p, symbols))
            return false;
    }

    __hidden_adhd_gpu_partition::CpuRunnerAnalysisState state(symbols.arena(), outCpuHelpers, activeTemplateParams, activeTemplateArgs);
    state.failure = failure;
    return __hidden_adhd_gpu_partition::SupportsCpuKernelBodyImpl(&pipeline, *computeMethod, symbols, true, true, state);
}

b8 GpuPartitionAnalyzer::SupportsCpuMethodBody(
    const ClassDecl& ownerClass,
    const MethodDecl& method,
    const SymbolTable& symbols,
    const Span<const TemplateParamDecl> activeTemplateParams,
    const Span<const TypeArg> activeTemplateArgs
)noexcept{
    if(!method.hasBody || method.isExtern || method.isGpuKernel)
        return false;
    __hidden_adhd_gpu_partition::CpuRunnerAnalysisState state(symbols.arena(), nullptr, activeTemplateParams, activeTemplateArgs);
    return __hidden_adhd_gpu_partition::SupportsCpuKernelBodyImpl(&ownerClass, method, symbols, false, false, state);
}

b8 GpuPartitionAnalyzer::CpuRunnerHasGroupShared(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyMatches(
        callable, symbols, ownerPipeline, true, true,
        [](const Stmt& stmt)noexcept{ return stmt.kind == StmtKind::VarDecl && stmt.isGroupShared; }
    );
}

GpuNumericRequirements GpuPartitionAnalyzer::CpuRunnerNumericRequirements(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline,
    const Span<const TypeArg> templateArgs
)noexcept{
    GpuNumericRequirements requirements;
    __hidden_adhd_gpu_partition::NumericUsage usage(symbols, requirements);
    if(!templateArgs.empty()){
        usage.arguments(templateArgs);
        usage.parameters(callable, templateArgs);
    }
    if(__hidden_adhd_gpu_partition::CpuRunnerBodyMatches(callable, symbols, ownerPipeline, true, true, usage)){
    }
    if(usage.usesUniformBuffer){
        requirements.needsUniformAndStorageBuffer8BitAccess = requirements.needsStorageBuffer8BitAccess;
        requirements.needsUniformAndStorageBuffer16BitAccess = usage.usesStorage16;
    }
    return requirements;
}

b8 GpuPartitionAnalyzer::CpuRunnerUsesGroupSync(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyMatches(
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
    return __hidden_adhd_gpu_partition::CpuRunnerBodyMatches(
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
        if(s && __hidden_adhd_gpu_partition::StmtMatchesImpl(*s, symbols, ownerPipeline, true, pred, visited))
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
    return __hidden_adhd_gpu_partition::StmtMatchesImpl(stmt, symbols, ownerPipeline, true, pred, visited);
}

b8 GpuPartitionAnalyzer::ExprContainsWaveSync(
    const Expr& expr,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    const auto pred = [](const MStringView name)noexcept{ return BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(name); };
    return __hidden_adhd_gpu_partition::ExprMatchesImpl(expr, symbols, ownerPipeline, true, pred, visited);
}

b8 GpuPartitionAnalyzer::InitializerUsesKernelIndices(
    const TypeRef* type, const MethodDecl* ctor, const Expr* initializer, Span<const Expr* const> args, const SymbolTable& symbols
)noexcept{
    const auto needsIndices = [](const MethodDecl& method){ return method.deducedKernelSemanticMask != KernelSemanticBit::None; };
    if(ctor && needsIndices(*ctor))
        return true;
    if(!initializer && __hidden_adhd_gpu_partition::AnyAggregateConstructor(type, symbols, needsIndices))
        return true;
    if(!initializer && args.empty())
        return false;
    HashSet<const MethodDecl*, MetaArena> visited(symbols.arena());
    const auto pred = [](const MStringView name)noexcept{ return __hidden_adhd_gpu_partition::LookupKernelSemanticBits(name) != KernelSemanticBit::None; };
    const auto usesIndices = [&](const Expr* expr){
        return expr && __hidden_adhd_gpu_partition::ExprMatchesImpl(*expr, symbols, nullptr, true, pred, visited);
    };
    if(usesIndices(initializer))
        return true;
    for(const Expr* arg : args){
        if(usesIndices(arg))
            return true;
    }
    return false;
}

b8 GpuPartitionAnalyzer::CpuRunnerUsesWaves(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyMatches(
        callable,
        symbols,
        ownerPipeline,
        true,
        true,
        [](const MStringView name)noexcept{
            return BuiltinTypeSemantics::IsGpuWaveBuiltinName(name);
        });
}

b8 GpuPartitionAnalyzer::CpuRunnerUsesWorkgroupCoords(
    const MethodDecl& callable,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyMatches(
        callable,
        symbols,
        ownerPipeline,
        true,
        true,
        [](const MStringView name)noexcept{
            return BuiltinTypeSemantics::IsGpuWorkgroupIndexBuiltinName(name) || BuiltinTypeSemantics::IsGpuWaveBuiltinName(name);
        });
}

b8 GpuPartitionAnalyzer::CpuHelperNeedsCoroutine(
    const MethodDecl& helper,
    const SymbolTable& symbols,
    const ClassDecl* const ownerPipeline
)noexcept{
    return __hidden_adhd_gpu_partition::CpuRunnerBodyMatches(
        helper,
        symbols,
        ownerPipeline,
        false,
        true,
        [](const MStringView name)noexcept{
            return BuiltinTypeSemantics::IsGpuGroupSyncBuiltinName(name) || BuiltinTypeSemantics::IsGpuWaveSyncBuiltinName(name);
        });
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
    return CpuRunnerHasGroupShared(fn, symbols) || CpuRunnerUsesGroupSync(fn, symbols) || CpuRunnerUsesWaveSync(fn, symbols) || CpuRunnerUsesWorkgroupCoords(fn, symbols);
}

Expected<void, MStringView> GpuPartitionAnalyzer::ValidateGpuPushConstantType(
    const TypeRef& typeRef,
    const SymbolTable& symbols
)noexcept{
    return __hidden_adhd_gpu_partition::ValidatePushConstantType(typeRef, symbols, 0u, nullptr);
}

Expected<void, MStringView> GpuPartitionAnalyzer::ValidateGpuKernelParam(
    const TypeRef& typeRef,
    const ParamPassingMode::Enum mode,
    const SymbolTable& symbols
)noexcept{
    if(typeRef.isAuto || typeRef.isFuncType){
        return MakeUnexpected(MStringView("GPU parameter must have a concrete value or GPU handle type"));
    }
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);

    if(handleKind != GpuHandleKind::None){
        const b8 writable = BuiltinTypeSemantics::IsGpuWritableHandleKind(handleKind);
        if(writable && mode != ParamPassingMode::Const && mode != ParamPassingMode::Mut && mode != ParamPassingMode::Out){
            return MakeUnexpected(MStringView("writable GPU handle parameter must specify 'const', 'mut', or 'out'"));
        }
        if(!writable && mode != ParamPassingMode::Const){
            return MakeUnexpected(MStringView("read-only GPU handle parameter must use 'const'"));
        }
        return __hidden_adhd_gpu_partition::ValidateGpuHandleTypeRef(effective, handleKind, symbols);
    }

    if(mode == ParamPassingMode::Out && !ContainsGpuHandleField(effective, symbols, true)){
        return MakeUnexpected(MStringView("GPU value parameters cannot use 'out'; write outputs to a 'mut' or 'out' GPU handle"));
    }
    if(mode != ParamPassingMode::Const && !((mode == ParamPassingMode::Mut || mode == ParamPassingMode::Out) && ContainsGpuHandleField(effective, symbols, true))){
        return MakeUnexpected(MStringView("scalar/value parameters to GPU kernels must use 'const'; pass writable buffers as 'mut GpuSpan<T>', 'mut GpuBuffer<T>', or a struct with writable handle fields"));
    }
    return ValidateGpuPushConstantType(effective, symbols);
}

b8 GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(
    const ClassDecl& pipeline,
    const MethodDecl& stageMethod,
    const usize paramIndex,
    const ParamDecl& param,
    const SymbolTable& symbols
)noexcept{
    if(param.isShaderRecord)
        return false;
    if(!param.shaderSemantic.empty()
        || param.isShaderPayload
        || param.isPatchConstantInput
        || param.geometryInputPrimitive != GeometryInputPrimitiveKind::None
        || (param.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u)
        return true;
    if(!param.type)
        return false;
    const MStringView effStage = EffectivePipelineStageName(stageMethod);
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(param.type);
    const TypeRef& effective = unwrapped ? *unwrapped : *param.type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    if(__hidden_adhd_gpu_partition::IsMeshStageOutputType(baseName)
        || __hidden_adhd_gpu_partition::IsTessPatchType(baseName)
        || __hidden_adhd_gpu_partition::IsGeometryStreamType(baseName))
        return true;
    if((effStage == "miss" || effStage == "closesthit" || effStage == "anyhit" || effStage == "callable")
        && paramIndex == 0u
        && param.mode == ParamPassingMode::Mut
        && !BuiltinTypeSemantics::IsGpuHandleType(baseName))
    {
        return true;
    }
    if((effStage == "closesthit" || effStage == "anyhit")
        && (baseName == "BuiltInTriangleIntersectionAttributes"
            || (paramIndex == 1u && param.mode == ParamPassingMode::Const && !BuiltinTypeSemantics::IsGpuHandleType(baseName) && symbols.findClass(baseName) != nullptr)))
    {
        return true;
    }

    if(paramIndex == 0u && param.mode == ParamPassingMode::Const
        && !BuiltinTypeSemantics::IsGpuHandleType(baseName)
        && !ContainsGpuHandleField(effective, symbols, true)){
        const ClassDecl* paramCls = symbols.findClass(baseName);
        if(paramCls && (!paramCls->isExtern || paramCls->isSlangStruct) && !paramCls->isGpuPipeline){
            const auto hasStageIoFieldAttrs = [](const ClassDecl& cls)noexcept -> b8{
                for(const FieldDecl* f : cls.fields){
                    if(!f || f->isStatic)
                        continue;
                    if(!f->shaderSemantic.empty() || !f->vertexFormat.empty() || f->hasVertexBufferIndex || f->isVertexInstanced)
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
            if(effStage == "fragment"){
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
            if(effStage == "vertex"){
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

const MethodDecl* GpuPartitionAnalyzer::FindGpuPipelineMethodByName(const ClassDecl& pipeline, const MStringView methodName)noexcept{
    for(const MethodDecl* pm : pipeline.methods){
        if(pm && pm->access == AccessSpecifier::Public && !pm->isConstructor && !pm->isDestructor && !pm->isOperator && pm->hasBody && pm->name == methodName)
            return pm;
    }
    return nullptr;
}

const MethodDecl* GpuPartitionAnalyzer::FindGpuPipelineStageMethod(const ClassDecl& pipeline, const MStringView stageName)noexcept{
    for(const MethodDecl* pm : pipeline.methods){
        if(pm && pm->access == AccessSpecifier::Public && !pm->isConstructor && !pm->isDestructor && !pm->isOperator && pm->hasBody && pm->name == stageName)
            return pm;
    }
    for(const MethodDecl* pm : pipeline.methods){
        if(pm && pm->access == AccessSpecifier::Public && !pm->isConstructor && !pm->isDestructor && !pm->isOperator && pm->hasBody && EffectivePipelineStageName(*pm) == stageName)
            return pm;
    }
    for(const ClassDecl::GpuPipelineStageBorrow& borrow : pipeline.borrowedStages){
        if(borrow.resolvedStageName == stageName && borrow.resolvedMethod)
            return borrow.resolvedMethod;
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
    const ClassDecl* vsOwner = &pipeline;
    if(vsMethod){
        for(const ClassDecl::GpuPipelineStageBorrow& borrow : pipeline.borrowedStages){
            if(borrow.resolvedStageName == "vertex" && borrow.resolvedTarget){
                vsOwner = borrow.resolvedTarget;
                break;
            }
        }
    }
    if(!vsMethod || vsMethod->params.empty() || vsMethod->params[0].mode != ParamPassingMode::Const
        || !vsMethod->params[0].shaderSemantic.empty() || !vsMethod->params[0].type
        || !IsGpuPipelineStageIoParam(*vsOwner, *vsMethod, 0u, vsMethod->params[0], symbols)){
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
    ForEachGpuPipelineStage(pipeline, [&](const ClassDecl& ownerPipeline, const MethodDecl& stageMethod, MStringView){
        for(usize pi = 0u; pi < stageMethod.params.size(); ++pi){
            const ParamDecl& p = stageMethod.params[pi];
            if(!IsGpuPipelinePushParam(ownerPipeline, stageMethod, pi, p, symbols))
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
            outParams.emplace_back(p, symbols);
        }
    }, true);
}

void GpuPartitionAnalyzer::CollectGpuLaunchParams(
    MVector<GpuPipelineMergedParam>& outParams,
    const MethodDecl* const kernel,
    const ClassDecl* const pipeline,
    const Expr::GpuKernelCallKind::Enum kind,
    const SymbolTable& symbols,
    const Span<const TemplateParamDecl> templateParams,
    const Span<const TypeArg> templateArgs
){
    if(pipeline && !Expr::GetGpuKernelCallKindDesc(kind).isCpuRun)
        CollectGpuPipelineMergedParams(*pipeline, symbols, outParams);
    else{
        outParams.clear();
        const MethodDecl* const method = pipeline ? FindGpuPipelineStageMethod(*pipeline, "compute") : kernel;
        if(!method)
            return;
        outParams.reserve(method->params.size());
        for(usize i = 0u; i < method->params.size(); ++i){
            const ParamDecl& param = method->params[i];
            if(pipeline && (!param.type || IsGpuPipelineStageIoParam(*pipeline, *method, i, param, symbols)))
                continue;
            outParams.emplace_back(param, symbols);
        }
    }

    if(!templateParams.empty() && !templateArgs.empty()){
        for(GpuPipelineMergedParam& param : outParams){
            if(param.type)
                param.setType(symbols.substituteTypeParams(*param.type, templateParams, templateArgs), symbols);
        }
    }
    if(kind == Expr::GpuKernelCallKind::CollectResources){
        usize resourceCount = 0u;
        for(const GpuPipelineMergedParam& param : outParams){
            if(param.type && ContainsGpuHandleField(*param.type, symbols, false))
                outParams[resourceCount++] = param;
        }
        outParams.resize(resourceCount);
    }
}

b8 GpuPartitionAnalyzer::ComputeGpuPipelineParamLayout(
    const Span<const GpuPipelineMergedParam> params,
    const SymbolTable& symbols,
    GpuPipelineParamLayout& outLayout,
    MVector<usize>* const outOffsets
){
    if(outOffsets){
        outOffsets->clear();
        outOffsets->reserve(params.size());
    }
    usize offset = 0u;
    usize maxAlign = 1u;
    for(const GpuPipelineMergedParam& mp : params){
        usize pSize = 0u;
        usize pAlign = 1u;
        if(mp.type && !ComputeGpuTypeLayout(pSize, pAlign, *mp.type, symbols, GpuDataLayoutKind::Scalar))
            return false;
        offset = ::AlignUp(offset, pAlign);
        if(outOffsets)
            outOffsets->push_back(offset);
        offset += pSize;
        if(pAlign > maxAlign)
            maxAlign = pAlign;
    }
    outLayout.fieldAlignment = maxAlign;
    outLayout.byteSize = ::AlignUp(offset, Max(maxAlign, sizeof(u32)));
    return true;
}

void GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(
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
                if(gc->isSpecConst && collectedSet.insert(gc).second)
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

        if(method.name == "hull" && !method.patchConstantFunc.empty() && ownerCls){
            for(const MethodDecl* cm : ownerCls->methods){
                if(cm && cm->name == method.patchConstantFunc)
                    selfMethod(selfMethod, *cm, ownerCls);
            }
        }

        MVector<MStringView> methodLocals(arena);
        for(const ParamDecl& p : method.params){
            if(!p.name.empty())
                methodLocals.push_back(p.name);
        }
        auto isLocalName = [&](const MStringView name)noexcept -> b8{
            for(const MStringView ln : methodLocals){
                if(ln == name)
                    return true;
            }
            return false;
        };

        auto scanStmt = [&](const auto& selfStmt, const Stmt& s) -> void{
            auto scanExpr = [&](const auto& selfExpr, const Expr& e) -> void{
                if(const Stmt* gc = symbols.findGlobalConstantRef(e)){
                    if(gc->isSpecConst){
                        if(collectedSet.insert(gc).second)
                            outDecls.push_back(gc);
                    }
                    else if(visitedGlobals.insert(gc).second && gc->expr){
                        selfExpr(selfExpr, *gc->expr);
                    }
                }
                if(e.kind == ExprKind::Call && e.lhs){
                    if(e.isGpuLoadMaterial() && e.resolvedMaterialInterface){
                        auto allowAll = [](const ClassDecl* const c)noexcept -> b8{ return c != nullptr; };
                        auto scanLoader = [&](const MethodDecl* const loadFn) -> b8{
                            if(loadFn && !loadFn->isExtern && loadFn->hasBody)
                                selfMethod(selfMethod, *loadFn, loadFn->declaringClass);
                            return true;
                        };
                        if(!MaterialMetadataExtractor::VisitLoadMaterialDependencies(
                            *e.resolvedMaterialInterface,
                            e.arguments.size() == 1u,
                            true,
                            symbols,
                            allowAll,
                            scanLoader,
                            arena
                        ))
                            return;
                    }
                    if(e.isGpuDispatchInterface() && e.resolvedDispatchInterface && e.resolvedCallee){
                        auto classImplementsInterfaceTree = [&](const ClassDecl& implCls) -> b8{
                            HashSet<const InterfaceDecl*, MetaArena> seenIfaces(arena);
                            auto ifaceMatches = [&](const auto& selfIface, const TypeRef* ifaceRef) -> b8{
                                if(!ifaceRef)
                                    return false;
                                const TypeRef* unw = symbols.unwrapTypeAlias(ifaceRef);
                                const MStringView baseIface = symbols.resolveBaseTypeName(unw ? unw->name : ifaceRef->name);
                                const InterfaceDecl* ifaceDecl = symbols.findInterface(baseIface);
                                if(!ifaceDecl || !seenIfaces.insert(ifaceDecl).second)
                                    return false;
                                if(ifaceDecl == e.resolvedDispatchInterface)
                                    return true;
                                for(const TypeRef* baseRef : ifaceDecl->baseInterfaces){
                                    if(selfIface(selfIface, baseRef))
                                        return true;
                                }
                                return false;
                            };
                            for(const TypeRef* ifaceRef : implCls.implementedInterfaces){
                                if(ifaceMatches(ifaceMatches, ifaceRef))
                                    return true;
                            }
                            return false;
                        };
                        for(const ClassDecl* implCls : symbols.unit().classes){
                            if(!implCls || implCls->isExtern || implCls->isAbstract || implCls->implementedInterfaces.empty())
                                continue;
                            if(!classImplementsInterfaceTree(*implCls))
                                continue;
                            const usize argCount = e.resolvedCallee->params.size();
                            if(
                                const MethodDecl* implMethod = symbols.findClassMethod(*implCls, e.resolvedCallee->name, &argCount);
                                implMethod && !implMethod->isExtern && implMethod->hasBody
                            ){
                                selfMethod(selfMethod, *implMethod, implCls);
                            }
                        }
                    }
                }
                if(e.kind == ExprKind::Call && !e.isGpuDispatchLike()){
                    if(e.resolvedCallee && !e.resolvedCallee->isExtern && e.resolvedCallee->hasBody){
                        selfMethod(selfMethod, *e.resolvedCallee, e.resolvedCallee->declaringClass);
                    }
                    else if(!e.isBuiltinCall && !e.isFuncInvocation && e.lhs){
                        const usize argCount = e.arguments.size();
                        if(e.lhs->kind == ExprKind::Identifier && (e.isUserCallableCall || !isLocalName(e.lhs->text))){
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
                if((e.kind == ExprKind::Binary || e.kind == ExprKind::Unary || e.kind == ExprKind::Index) && e.lhs && e.lhs->cachedTypeRef){
                    const MStringView opSym = (e.kind == ExprKind::Index) ? OperatorSemantics::s_SubscriptSymbol : e.text;
                    const usize opArity = (e.kind == ExprKind::Unary) ? 0u : 1u;
                    const TypeRef* unw = symbols.unwrapTypeAlias(e.lhs->cachedTypeRef);
                    const MStringView recvBase = symbols.resolveBaseTypeName(unw ? unw->name : e.lhs->cachedTypeRef->name);
                    if(const ClassDecl* cls = symbols.findClass(recvBase)){
                        const MethodDecl* opMethod = (e.resolvedCallee && e.resolvedCallee->declaringClass == cls)
                            ? e.resolvedCallee
                            : symbols.findClassOperator(*cls, opSym, &opArity);
                        if(opMethod && !opMethod->isExtern && opMethod->hasBody)
                            selfMethod(selfMethod, *opMethod, cls);
                    }
                }
                if(e.lhs) selfExpr(selfExpr, *e.lhs);
                if(e.rhs) selfExpr(selfExpr, *e.rhs);
                for(const Expr* arg : e.arguments){
                    if(arg) selfExpr(selfExpr, *arg);
                }
                if(!e.lambdaParams.empty() || !e.lambdaBody.empty()){
                    const usize savedLambdaLocals = methodLocals.size();
                    for(const ParamDecl& lp : e.lambdaParams){
                        if(!lp.name.empty())
                            methodLocals.push_back(lp.name);
                    }
                    for(const Stmt* ls : e.lambdaBody){
                        if(ls) selfStmt(selfStmt, *ls);
                    }
                    methodLocals.resize(savedLambdaLocals);
                }
            };

            if(s.kind == StmtKind::VarDecl){
                if(s.expr) scanExpr(scanExpr, *s.expr);
                for(const Expr* a : s.arguments){
                    if(a) scanExpr(scanExpr, *a);
                }
                if(!s.name.empty())
                    methodLocals.push_back(s.name);
                return;
            }
            if(s.kind == StmtKind::ForRange || s.kind == StmtKind::ParallelForRange){
                const usize savedScope = methodLocals.size();
                if(s.expr) scanExpr(scanExpr, *s.expr);
                if(!s.name.empty())
                    methodLocals.push_back(s.name);
                for(const Stmt* sub : s.statements){
                    if(sub) selfStmt(selfStmt, *sub);
                }
                methodLocals.resize(savedScope);
                return;
            }

            const usize savedScope = methodLocals.size();
            if(s.initStmt) selfStmt(selfStmt, *s.initStmt);
            if(s.condition) scanExpr(scanExpr, *s.condition);
            if(s.stepExpr) scanExpr(scanExpr, *s.stepExpr);
            if(s.expr) scanExpr(scanExpr, *s.expr);
            for(const Expr* a : s.arguments){
                if(a) scanExpr(scanExpr, *a);
            }
            {
                const usize savedThenScope = methodLocals.size();
                for(const Stmt* sub : s.statements){
                    if(sub) selfStmt(selfStmt, *sub);
                }
                methodLocals.resize(savedThenScope);
            }
            {
                const usize savedElseScope = methodLocals.size();
                for(const Stmt* sub : s.elseStatements){
                    if(sub) selfStmt(selfStmt, *sub);
                }
                methodLocals.resize(savedElseScope);
            }
            for(const SwitchCase& sc : s.switchCases){
                if(sc.matchExpr) scanExpr(scanExpr, *sc.matchExpr);
                const usize savedCaseScope = methodLocals.size();
                for(const Stmt* sub : sc.statements){
                    if(sub) selfStmt(selfStmt, *sub);
                }
                methodLocals.resize(savedCaseScope);
            }
            methodLocals.resize(savedScope);
        };

        for(const Stmt* s : method.body){
            if(s)
                scanStmt(scanStmt, *s);
        }
    };

    if(kernel)
        visitMethod(visitMethod, *kernel, nullptr);
    if(pipeline){
        for(const ClassDecl::GpuPipelineStageBorrow& borrow : pipeline->borrowedStages){
            if(!borrow.resolvedTarget)
                continue;
            const MethodDecl* bm = borrow.resolvedMethod
                ? borrow.resolvedMethod
                : FindGpuPipelineStageMethod(*borrow.resolvedTarget, borrow.resolvedStageName);
            if(bm && !bm->isExtern && bm->hasBody)
                visitMethod(visitMethod, *bm, borrow.resolvedTarget);
        }
        for(const MethodDecl* pm : pipeline->methods){
            if(pm && pm->access == AccessSpecifier::Public && !pm->isExtern && pm->hasBody && !pm->isConstructor && !pm->isDestructor && !pm->isOperator)
                visitMethod(visitMethod, *pm, pipeline);
        }
    }

    for(usize i = 1u; i < outDecls.size(); ++i){
        const Stmt* key = outDecls[i];
        usize j = i;
        while(j > 0u && (outDecls[j - 1u]->name > key->name
            || (outDecls[j - 1u]->name == key->name && outDecls[j - 1u]->specConstId > key->specConstId))){
            outDecls[j] = outDecls[j - 1u];
            --j;
        }
        outDecls[j] = key;
    }
}

b8 GpuPartitionAnalyzer::GlobalConstDependsOnSpecConst(
    const Stmt& gc,
    const SymbolTable& symbols,
    MetaArena& arena
)noexcept{
    if(gc.isSpecConst)
        return true;
    if(!gc.expr)
        return false;
    HashSet<const Stmt*, MetaArena> visited(arena);
    visited.insert(&gc);
    auto checkExpr = [&](const auto& self, const Expr& e)noexcept -> b8{
        const Stmt* ref = symbols.findGlobalConstantRef(e);
        if(ref){
            if(ref->isSpecConst)
                return true;
            if(visited.insert(ref).second && ref->expr && self(self, *ref->expr))
                return true;
        }
        if(e.lhs && self(self, *e.lhs))
            return true;
        if(e.rhs && self(self, *e.rhs))
            return true;
        for(const Expr* a : e.arguments){
            if(a && self(self, *a))
                return true;
        }
        return false;
    };
    return checkExpr(checkExpr, *gc.expr);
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
                if(s.gpuForIndirectBuf) scanExpr(scanExpr, *s.gpuForIndirectBuf);
                if(s.gpuForIndirectOffset) scanExpr(scanExpr, *s.gpuForIndirectOffset);
                if(s.gpuForRangeExpr) scanExpr(scanExpr, *s.gpuForRangeExpr);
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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

