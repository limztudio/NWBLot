// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "gpu_partition_analyzer.h"
#include "const_eval.h"
#include "type_layout_analyzer.h"
#include "type_utils.h"
#include "../material_metadata.h"

#include <core/metascript/adhd/ast/builtin_type_semantics.h>
#include <global/algorithm.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_gpu_partition{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] b8 IsMeshStageOutputType(const MStringView baseName)noexcept{
    return baseName == "OutputVertices" || baseName == "OutputIndices" || baseName == "OutputPrimitives";
}

[[nodiscard]] b8 IsShaderGlobalDecl(const ShaderGlobalDecl* const sg)noexcept{
    return sg != nullptr && !sg->isImported;
}

[[nodiscard]] b8 HasShaderFieldAttrs(const FieldDecl& field)noexcept{
    return !field.shaderSemantic.empty()
        || field.hasVkLocation
        || field.shaderInterpolationMask != 0u;
}

[[nodiscard]] b8 HasShaderParamAttrs(const ParamDecl& param)noexcept{
    return !param.shaderSemantic.empty()
        || param.hasVkLocation
        || param.isRowMajor
        || param.isGloballyCoherent
        || param.isShaderPayload
        || param.shaderInterpolationMask != 0u;
}

[[nodiscard]] b8 HasShaderMethodAttrs(const MethodDecl& method)noexcept{
    return SymbolTable::IsShaderEntrypoint(method)
        || method.hasNumThreads
        || !method.outputTopology.empty()
        || method.isEarlyDepthStencil
        || !method.returnSemantic.empty();
}

[[nodiscard]] u32 LookupWaveIntrinsicCapabilities(const MStringView fnName)noexcept{
    if(fnName == "WaveIsFirstLane" || fnName == "WaveGetLaneIndex" || fnName == "WaveGetLaneCount")
        return ShaderCapabilityBit::SpvGroupNonUniform;
    if(fnName == "WavePrefixCountBits" || fnName == "WaveActiveCountBits" || fnName == "WaveReadLaneFirst")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformBallot;
    if(fnName == "WaveActiveSum" || fnName == "WaveActiveMin" || fnName == "WaveActiveMax" || fnName == "WaveActiveBitOr" || fnName == "WaveActiveBitAnd")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformArithmetic;
    if(fnName == "WaveActiveAllTrue" || fnName == "WaveActiveAnyTrue")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformVote;
    if(fnName == "WaveReadLaneAt")
        return ShaderCapabilityBit::SpvGroupNonUniform | ShaderCapabilityBit::SpvGroupNonUniformShuffle;
    return ShaderCapabilityBit::None;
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
            return ShaderCapabilityBit::SpvAtomicFloat32AddEXT | ShaderCapabilityBit::SpvAtomicFloat32MinMaxEXT;
        if(mName.ends_with("64") && BuiltinTypeSemantics::IsGpuAtomicMethodName(mName.substr(0u, mName.size() - 2u)))
            return ShaderCapabilityBit::SpvInt64Atomics;
        return ShaderCapabilityBit::None;
    }
    if(
        (hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer || hk == GpuHandleKind::RWTexture2D || hk == GpuHandleKind::RWTexture3D || hk == GpuHandleKind::RWTexture2DArray)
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
                return ShaderCapabilityBit::SpvAtomicFloat32AddEXT
                    | ((hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer) ? ShaderCapabilityBit::SpvAtomicFloat32MinMaxEXT : ShaderCapabilityBit::None);
            if((mName == "atomicMin" || mName == "atomicMax") && (hk == GpuHandleKind::RWTexture2D || hk == GpuHandleKind::RWTexture3D || hk == GpuHandleKind::RWTexture2DArray))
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
    [[nodiscard]] CookTimeDeferMode computeCookDeferredDeclarations(
        const CookTimeDeferMode requestedDeferMode,
        const b8 allowAutoDefer,
        const b8 isStandaloneShaderSource
    ){
        for(ClassDecl* cls : m_unit.classes){
            if(!cls)
                continue;
            cls->isCookDeferred = false;
            for(MethodDecl* m : cls->methods){
                if(m)
                    m->isCookDeferred = false;
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn)
                fn->isCookDeferred = false;
        }
        for(MethodDecl* ool : m_unit.outOfLineMethods){
            if(ool)
                ool->isCookDeferred = false;
        }

        if(
            requestedDeferMode == CookTimeDeferMode::StandaloneShaderAll
            || (requestedDeferMode == CookTimeDeferMode::None && allowAutoDefer && isStandaloneShaderSource && m_unit.skippedGeneratedInclude)
        ){
            m_unit.cookTimeDeferMode = CookTimeDeferMode::StandaloneShaderAll;
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isExtern)
                    continue;
                cls->isCookDeferred = true;
                for(MethodDecl* m : cls->methods){
                    if(m && !m->isExtern)
                        m->isCookDeferred = true;
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(fn && !fn->isExtern)
                    fn->isCookDeferred = true;
            }
            for(MethodDecl* ool : m_unit.outOfLineMethods){
                if(ool && !ool->isExtern)
                    ool->isCookDeferred = true;
            }
            return m_unit.cookTimeDeferMode;
        }

        if(
            requestedDeferMode == CookTimeDeferMode::GpuEntrypointsOnly
            || (requestedDeferMode == CookTimeDeferMode::None && allowAutoDefer && !isStandaloneShaderSource && m_unit.mainFileSkippedGeneratedInclude)
        ){
            m_unit.cookTimeDeferMode = CookTimeDeferMode::GpuEntrypointsOnly;
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline)
                    continue;
                cls->isCookDeferred = true;
                for(MethodDecl* m : cls->methods){
                    if(m && !m->isExtern)
                        m->isCookDeferred = true;
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || fn->isImported || fn->isExtern)
                    continue;
                if(fn->isGpuKernel || SymbolTable::IsShaderEntrypoint(*fn))
                    fn->isCookDeferred = true;
            }
            return m_unit.cookTimeDeferMode;
        }

        if(
            requestedDeferMode == CookTimeDeferMode::None
            && allowAutoDefer
            && !isStandaloneShaderSource
            && m_unit.skippedGeneratedInclude
            && !m_unit.skippedGeneratedIncludeFiles.empty()
        ){
            MStringMap<u8> directSkippedFiles(m_arena);
            for(const MString& file : m_unit.skippedGeneratedIncludeFiles){
                if(!file.empty())
                    directSkippedFiles.emplace(file, 1u);
            }
            const auto isFromDirectSkippedFile = [&](const MStringView srcFile)noexcept -> b8{
                return !srcFile.empty() && directSkippedFiles.find(srcFile) != directSkippedFiles.end();
            };

            HashSet<const void*, MetaArena> tainted(m_arena);
            for(const EnumDecl* e : m_unit.enums){
                if(e && e->isImported && !e->isExtern && isFromDirectSkippedFile(e->importedSourceFile))
                    tainted.insert(e);
            }
            for(const TypeAliasDecl* a : m_unit.typeAliases){
                if(a && a->isImported && !a->isExtern && isFromDirectSkippedFile(a->importedSourceFile))
                    tainted.insert(a);
            }
            for(const Stmt* gc : m_unit.globalConstants){
                if(gc && gc->isImported && !gc->isExtern && isFromDirectSkippedFile(gc->importedSourceFile))
                    tainted.insert(gc);
            }
            for(const InterfaceDecl* iface : m_unit.interfaces){
                if(iface && iface->isImported && !iface->isExtern && isFromDirectSkippedFile(iface->importedSourceFile))
                    tainted.insert(iface);
            }
            for(const ShaderGlobalDecl* sg : m_unit.shaderGlobals){
                if(sg && sg->isImported && isFromDirectSkippedFile(sg->importedSourceFile))
                    tainted.insert(sg);
            }
            for(const ClassDecl* cls : m_unit.classes){
                if(!cls || !cls->isImported || cls->isExtern)
                    continue;
                const b8 clsSkipped = isFromDirectSkippedFile(cls->importedSourceFile);
                if(clsSkipped)
                    tainted.insert(cls);
                for(const MethodDecl* m : cls->methods){
                    if(m && !m->isExtern && (clsSkipped || (m->isImported && isFromDirectSkippedFile(m->importedSourceFile))))
                        tainted.insert(m);
                }
            }
            for(const MethodDecl* fn : m_unit.freeFunctions){
                if(fn && fn->isImported && !fn->isExtern && isFromDirectSkippedFile(fn->importedSourceFile))
                    tainted.insert(fn);
            }

            b8 changed = true;
            while(changed){
                changed = false;
                b8 hit = false;
                auto visitCheck = [&](const void* const ptr, const DeclKind::Enum kind){
                    if(!ptr || hit)
                        return;
                    if(kind == DeclKind::Class && static_cast<const ClassDecl*>(ptr)->isGpuPipeline)
                        return;
                    if(tainted.find(ptr) != tainted.end())
                        hit = true;
                };
                const auto checkConstIdent = [&](const MStringView name){
                    if(name.empty() || hit)
                        return;
                    if(const Stmt* gc = m_symbols.findGlobalConstant(name))
                        visitCheck(gc, DeclKind::GlobalConst);
                };
                const auto checkCallableAttrConsts = [&](const MethodDecl& m){
                    if(m.hasNumThreads){
                        for(const MStringView dimText : m.numThreads)
                            checkConstIdent(dimText);
                    }
                    for(const ParamDecl& p : m.params){
                        if(p.hasVkLocation)
                            checkConstIdent(p.vkLocationText);
                    }
                };

                for(const TypeAliasDecl* a : m_unit.typeAliases){
                    if(!a || a->isExtern || tainted.find(a) != tainted.end())
                        continue;
                    hit = false;
                    visitTemplateParams(a->templateParams, visitCheck);
                    if(a->aliasedType)
                        visitTypeRef(*a->aliasedType, visitCheck);
                    if(hit){
                        tainted.insert(a);
                        changed = true;
                    }
                }
                for(const Stmt* gc : m_unit.globalConstants){
                    if(!gc || gc->isExtern || tainted.find(gc) != tainted.end())
                        continue;
                    hit = false;
                    visitStmt(*gc, true, visitCheck);
                    if(hit){
                        tainted.insert(gc);
                        changed = true;
                    }
                }
                for(const ShaderGlobalDecl* sg : m_unit.shaderGlobals){
                    if(!sg || tainted.find(sg) != tainted.end())
                        continue;
                    hit = false;
                    if(sg->kind == ShaderGlobalKind::Binding){
                        checkConstIdent(sg->bindingText);
                        checkConstIdent(sg->setText);
                    }
                    if(sg->type)
                        visitTypeRef(*sg->type, visitCheck);
                    if(hit){
                        tainted.insert(sg);
                        changed = true;
                    }
                }
                for(const InterfaceDecl* iface : m_unit.interfaces){
                    if(!iface || iface->isExtern || tainted.find(iface) != tainted.end())
                        continue;
                    hit = false;
                    visitTemplateParams(iface->templateParams, visitCheck);
                    for(const TypeRef* base : iface->baseInterfaces){
                        if(base)
                            visitTypeRef(*base, visitCheck);
                    }
                    for(const MethodDecl* m : iface->methods){
                        if(m){
                            checkCallableAttrConsts(*m);
                            visitCallableSignature(*m, visitCheck);
                        }
                    }
                    if(hit){
                        tainted.insert(iface);
                        changed = true;
                    }
                }
                for(const ClassDecl* cls : m_unit.classes){
                    if(!cls || cls->isExtern)
                        continue;
                    if(!cls->isGpuPipeline && tainted.find(cls) == tainted.end()){
                        hit = false;
                        if(cls->concreteBase)
                            visitCheck(cls->concreteBase, DeclKind::Class);
                        visitTemplateParams(cls->templateParams, visitCheck);
                        for(const TypeRef* iface : cls->implementedInterfaces){
                            if(iface)
                                visitTypeRef(*iface, visitCheck);
                        }
                        for(const FieldDecl* field : cls->fields){
                            if(!field || field->isStatic)
                                continue;
                            if(field->hasVkLocation)
                                checkConstIdent(field->vkLocationText);
                            if(field->type)
                                visitTypeRef(*field->type, visitCheck);
                            if(field->defaultExpr)
                                visitExpr(*field->defaultExpr, true, visitCheck, cls, nullptr);
                            for(const Expr* arg : field->ctorArgs){
                                if(arg)
                                    visitExpr(*arg, true, visitCheck, cls, nullptr);
                            }
                        }
                        if(hit){
                            tainted.insert(cls);
                            changed = true;
                        }
                    }
                    for(const MethodDecl* m : cls->methods){
                        if(!m || m->isExtern || tainted.find(m) != tainted.end())
                            continue;
                        hit = false;
                        checkCallableAttrConsts(*m);
                        visitCallableSignature(*m, visitCheck);
                        if(m->hasBody){
                            for(const Stmt* s : m->body){
                                if(s){
                                    visitStmt(*s, true, visitCheck, cls, m);
                                    markClassThisCallsInStmt(*cls, *s, true, visitCheck);
                                }
                            }
                        }
                        if(hit){
                            tainted.insert(m);
                            if(cls->isGpuPipeline)
                                tainted.insert(cls);
                            changed = true;
                        }
                    }
                }
                for(const MethodDecl* fn : m_unit.freeFunctions){
                    if(!fn || fn->isExtern || tainted.find(fn) != tainted.end())
                        continue;
                    hit = false;
                    checkCallableAttrConsts(*fn);
                    visitCallableSignature(*fn, visitCheck);
                    if(fn->hasBody){
                        for(const Stmt* s : fn->body){
                            if(s)
                                visitStmt(*s, true, visitCheck, nullptr, fn);
                        }
                    }
                    if(hit){
                        tainted.insert(fn);
                        changed = true;
                    }
                }
            }

            b8 anyDeferred = false;
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline)
                    continue;
                b8 deferPipe = (tainted.find(cls) != tainted.end());
                if(!deferPipe){
                    for(const MethodDecl* m : cls->methods){
                        if(m && tainted.find(m) != tainted.end()){
                            deferPipe = true;
                            break;
                        }
                    }
                }
                if(deferPipe){
                    cls->isCookDeferred = true;
                    for(MethodDecl* m : cls->methods){
                        if(m && !m->isExtern)
                            m->isCookDeferred = true;
                    }
                    anyDeferred = true;
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || fn->isImported || fn->isExtern)
                    continue;
                if((fn->isGpuKernel || SymbolTable::IsShaderEntrypoint(*fn)) && tainted.find(fn) != tainted.end()){
                    fn->isCookDeferred = true;
                    anyDeferred = true;
                }
            }

            m_unit.cookTimeDeferMode = anyDeferred ? CookTimeDeferMode::GpuEntrypointsOnly : CookTimeDeferMode::None;
            return m_unit.cookTimeDeferMode;
        }

        m_unit.cookTimeDeferMode = CookTimeDeferMode::None;
        return m_unit.cookTimeDeferMode;
    }

    void run(){
        resetFlags();

        b8 hasAnyGpuRoot = false;
        for(const ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(__hidden_adhd_gpu_partition::IsShaderGlobalDecl(sg)){
                hasAnyGpuRoot = true;
                break;
            }
        }
        if(!hasAnyGpuRoot){
            for(const MethodDecl* fn : m_unit.freeFunctions){
                if(fn && !fn->isImported && !fn->isExtern && SymbolTable::IsShaderEntrypoint(*fn)){
                    hasAnyGpuRoot = true;
                    break;
                }
            }
        }
        if(!hasAnyGpuRoot){
            for(const ClassDecl* cls : m_unit.classes){
                if(cls && !cls->isImported && !cls->isExtern && cls->isGpuPipeline){
                    hasAnyGpuRoot = true;
                    break;
                }
            }
        }

        if(!hasAnyGpuRoot){
            m_unit.hasGpuCode = false;
            populateCppIncludedAdhdFiles();
            return;
        }
        m_unit.hasGpuCode = true;

        computeGpuReachability();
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
            c->isGpuOnly = false;
            for(MethodDecl* m : c->methods){
                if(m){
                    m->isGpuReachable = false;
                    m->isGpuOnly = false;
                    m->deducedShaderCapabilityMask = ShaderCapabilityBit::None;
                    m->deducedKernelSemanticMask = KernelSemanticBit::None;
                }
            }
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn){
                fn->isGpuReachable = false;
                fn->isGpuOnly = false;
                fn->deducedShaderCapabilityMask = ShaderCapabilityBit::None;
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
        if(EnumDecl* enumDecl = m_symbols.findEnum(rawName))
            visitDecl(enumDecl, DeclKind::EnumType);
        else if(TypeAliasDecl* aliasDecl = m_symbols.findTypeAlias(rawName))
            visitDecl(aliasDecl, DeclKind::TypeAlias);
        else if(InterfaceDecl* ifaceDecl = m_symbols.findInterface(rawName))
            visitDecl(ifaceDecl, DeclKind::Interface);
        else if(ClassDecl* classDecl = m_symbols.findClass(rawName))
            visitDecl(classDecl, DeclKind::Class);
        else if(Stmt* gc = m_symbols.findGlobalConstant(rawName))
            visitDecl(gc, DeclKind::GlobalConst);

        const MStringView baseName = m_symbols.resolveBaseTypeName(rawName);
        if(baseName != rawName){
            if(EnumDecl* enumDecl = m_symbols.findEnum(baseName))
                visitDecl(enumDecl, DeclKind::EnumType);
            else if(InterfaceDecl* ifaceDecl = m_symbols.findInterface(baseName))
                visitDecl(ifaceDecl, DeclKind::Interface);
            else if(ClassDecl* classDecl = m_symbols.findClass(baseName))
                visitDecl(classDecl, DeclKind::Class);
            else if(Stmt* gc = m_symbols.findGlobalConstant(baseName))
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
                visitDecl(expr.resolvedMaterialInterface, DeclKind::Class);
                MVector<ParseError> unusedErrors(m_arena);
                ExtractedMaterialInterface extracted(m_arena);
                if(MaterialMetadataExtractor::ExtractInterface(*expr.resolvedMaterialInterface, m_symbols, m_arena, extracted, unusedErrors)){
                    MaterialMetadataExtractor::ResolvedMaterialBindings bindings;
                    (void)MaterialMetadataExtractor::ResolveMaterialBindings(m_symbols, bindings);
                    for(const ExtractedMaterialBlock& blk : extracted.blocks){
                        if(blk.blockClassDecl)
                            visitDecl(blk.blockClassDecl, DeclKind::Class);
                        for(const ExtractedMaterialField& field : blk.fields){
                            if(MethodDecl* loadFn = MaterialMetadataExtractor::FindMaterialFieldLoader(m_symbols, bindings, blk.blockClass, field.fieldType))
                                visitDecl(loadFn, DeclKind::Method);
                        }
                    }
                    if(bindings.contextClass)
                        visitDecl(bindings.contextClass, DeclKind::Class);
                    if(extracted.hasMutableBlocks){
                        if(bindings.instanceClass)
                            visitDecl(bindings.instanceClass, DeclKind::Class);
                        if(expr.arguments.size() == 1u && bindings.instanceLoader)
                            visitDecl(bindings.instanceLoader, DeclKind::Method);
                    }
                }
            }
            if(expr.resolvedCallee)
                visitDecl(expr.resolvedCallee, DeclKind::Method);
            if(expr.lhs){
                if(expr.lhs->kind == ExprKind::Identifier){
                    if(!expr.isBuiltinCall){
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
                            if(ClassDecl* cls = m_symbols.findClass(baseCallee)){
                                visitDecl(cls, DeclKind::Class);
                                for(MethodDecl* m : cls->methods){
                                    if(m && m->isConstructor && m->acceptsArgCount(expr.arguments.size()))
                                        visitDecl(m, DeclKind::Method);
                                }
                            }
                        }
                    }
                }
                else if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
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
                        if(ClassDecl* recvCls = m_symbols.findClass(recvBase)){
                            for(MethodDecl* m : recvCls->methods){
                                if(m && !m->isConstructor && !m->isDestructor && m->name == expr.lhs->text && m->acceptsArgCount(expr.arguments.size()))
                                    visitDecl(m, DeclKind::Method);
                            }
                        }
                        else if(InterfaceDecl* recvIface = m_symbols.findInterface(recvBase)){
                            for(MethodDecl* m : recvIface->methods){
                                if(m && m->name == expr.lhs->text && m->acceptsArgCount(expr.arguments.size()))
                                    visitDecl(m, DeclKind::Method);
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

    void markGpuReachableDecl(void* const ptr, const DeclKind::Enum kind, b8& changed){
        if(!ptr)
            return;
        switch(kind){
        case DeclKind::EnumType:{
            EnumDecl* e = static_cast<EnumDecl*>(ptr);
            if(!e->isGpuReachable){
                e->isGpuReachable = true;
                changed = true;
            }
            break;
        }
        case DeclKind::TypeAlias:{
            TypeAliasDecl* a = static_cast<TypeAliasDecl*>(ptr);
            if(!a->isGpuReachable){
                a->isGpuReachable = true;
                changed = true;
            }
            break;
        }
        case DeclKind::GlobalConst:{
            Stmt* gc = static_cast<Stmt*>(ptr);
            if(!gc->isGpuReachable){
                gc->isGpuReachable = true;
                changed = true;
            }
            break;
        }
        case DeclKind::ShaderGlobal:{
            ShaderGlobalDecl* sg = static_cast<ShaderGlobalDecl*>(ptr);
            if(!sg->isGpuReachable){
                sg->isGpuReachable = true;
                changed = true;
            }
            break;
        }
        case DeclKind::Interface:{
            InterfaceDecl* iface = static_cast<InterfaceDecl*>(ptr);
            if(!iface->isGpuReachable){
                iface->isGpuReachable = true;
                changed = true;
            }
            break;
        }
        case DeclKind::Class:{
            ClassDecl* cls = static_cast<ClassDecl*>(ptr);
            if(!cls->isGpuReachable){
                cls->isGpuReachable = true;
                changed = true;
            }
            break;
        }
        case DeclKind::Method:{
            MethodDecl* m = static_cast<MethodDecl*>(ptr);
            if(!m->isGpuReachable){
                m->isGpuReachable = true;
                changed = true;
            }
            break;
        }
        }
    }

    void markClassThisCallsInExpr(const ClassDecl& ownerCls, const Expr& expr, const b8 skipCpuDispatchTarget, const auto& visitDecl)const{
        if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::ThisMember){
            for(MethodDecl* m : ownerCls.methods){
                if(m && !m->isConstructor && !m->isDestructor && m->name == expr.lhs->text && m->acceptsArgCount(expr.arguments.size()))
                    visitDecl(m, DeclKind::Method);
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

    void computeGpuReachability(){
        for(Stmt* gc : m_unit.globalConstants){
            if(gc && !gc->isImported && gc->hasVkConstantId)
                gc->isGpuReachable = true;
        }
        for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
            if(sg && !sg->isImported)
                sg->isGpuReachable = true;
        }
        for(MethodDecl* fn : m_unit.freeFunctions){
            if(fn && !fn->isImported && !fn->isExtern && SymbolTable::IsShaderEntrypoint(*fn))
                fn->isGpuReachable = true;
        }
        for(ClassDecl* cls : m_unit.classes){
            if(cls && !cls->isImported && !cls->isExtern && cls->isGpuPipeline){
                cls->isGpuReachable = true;
                for(MethodDecl* m : cls->methods){
                    if(m)
                        m->isGpuReachable = true;
                }
            }
        }

        b8 changed = true;
        while(changed){
            changed = false;
            auto visit = [&](void* ptr, const DeclKind::Enum kind){
                markGpuReachableDecl(ptr, kind, changed);
            };
            const auto markConstIdent = [&](const MStringView name){
                if(name.empty())
                    return;
                if(Stmt* gc = m_symbols.findGlobalConstant(name))
                    markGpuReachableDecl(gc, DeclKind::GlobalConst, changed);
            };
            const auto markCallableAttrConsts = [&](const MethodDecl& m){
                if(m.hasNumThreads){
                    for(const MStringView dimText : m.numThreads)
                        markConstIdent(dimText);
                }
                for(const ParamDecl& p : m.params){
                    if(p.hasVkLocation)
                        markConstIdent(p.vkLocationText);
                }
            };

            for(EnumDecl* e : m_unit.enums){
                if(!e || !e->isGpuReachable)
                    continue;
                for(const EnumEntry& entry : e->entries){
                    if(entry.valueExpr)
                        visitExpr(*entry.valueExpr, false, visit);
                }
            }
            for(TypeAliasDecl* a : m_unit.typeAliases){
                if(!a || !a->isGpuReachable)
                    continue;
                visitTemplateParams(a->templateParams, visit);
                if(a->aliasedType)
                    visitTypeRef(*a->aliasedType, visit);
            }
            for(Stmt* gc : m_unit.globalConstants){
                if(gc && gc->isGpuReachable)
                    visitStmt(*gc, false, visit);
            }
            for(ShaderGlobalDecl* sg : m_unit.shaderGlobals){
                if(!sg || !sg->isGpuReachable)
                    continue;
                if(sg->kind == ShaderGlobalKind::Binding){
                    markConstIdent(sg->bindingText);
                    markConstIdent(sg->setText);
                }
                if(sg->type)
                    visitTypeRef(*sg->type, visit);
            }
            for(InterfaceDecl* iface : m_unit.interfaces){
                if(!iface || !iface->isGpuReachable)
                    continue;
                visitTemplateParams(iface->templateParams, visit);
                for(const TypeRef* base : iface->baseInterfaces){
                    if(base)
                        visitTypeRef(*base, visit);
                }
                for(MethodDecl* m : iface->methods){
                    if(m){
                        m->isGpuReachable = true;
                        markCallableAttrConsts(*m);
                        visitCallableSignature(*m, visit);
                    }
                }
            }
            for(ClassDecl* cls : m_unit.classes){
                if(!cls || !cls->isGpuReachable)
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
                    if(m->isConstructor && m->params.empty() && !m->isGpuReachable){
                        m->isGpuReachable = true;
                        changed = true;
                    }
                    if(m->isOverride && !m->isGpuReachable){
                        for(const TypeRef* ifaceRef : cls->implementedInterfaces){
                            if(!ifaceRef)
                                continue;
                            if(const InterfaceDecl* iface = m_symbols.findInterface(m_symbols.resolveBaseTypeName(ifaceRef->name)); iface && iface->isGpuReachable){
                                for(const MethodDecl* im : iface->methods){
                                    if(im && im->isGpuReachable && im->name == m->name && im->params.size() == m->params.size()){
                                        m->isGpuReachable = true;
                                        changed = true;
                                        break;
                                    }
                                }
                            }
                        }
                    }
                    if(!m->isGpuReachable)
                        continue;
                    markCallableAttrConsts(*m);
                    visitCallableSignature(*m, visit);
                    if(m->hasBody){
                        for(const Stmt* s : m->body){
                            if(s){
                                visitStmt(*s, false, visit);
                                markClassThisCallsInStmt(*cls, *s, false, visit);
                            }
                        }
                    }
                }
            }
            for(MethodDecl* fn : m_unit.freeFunctions){
                if(!fn || !fn->isGpuReachable)
                    continue;
                markCallableAttrConsts(*fn);
                visitCallableSignature(*fn, visit);
                if(fn->hasBody){
                    for(const Stmt* s : fn->body){
                        if(s)
                            visitStmt(*s, false, visit);
                    }
                }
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
        if(expr.isGpuLoadMaterial())
            return true;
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

    [[nodiscard]] u32 directShaderCapabilitiesInTypeRef(const TypeRef& typeRef, const u32 depth = 0u)const noexcept{
        if(depth > 32u)
            return ShaderCapabilityBit::None;
        u32 mask = ShaderCapabilityBit::None;
        if(typeRef.isFuncType){
            if(typeRef.funcReturnType)
                mask |= directShaderCapabilitiesInTypeRef(*typeRef.funcReturnType, depth + 1u);
            for(const FuncParamType& fp : typeRef.funcParams){
                if(fp.type)
                    mask |= directShaderCapabilitiesInTypeRef(*fp.type, depth + 1u);
            }
            return mask;
        }
        const MStringView baseName = m_symbols.resolveBaseTypeName(typeRef.name);
        if(typeRef.name == "RayQuery" || baseName == "RayQuery"
            || BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) == GpuHandleKind::AccelStruct)
            mask |= ShaderCapabilityBit::SpvRayQueryKHR;
        for(const TypeArg& targ : typeRef.templateArgs){
            if(targ.type)
                mask |= directShaderCapabilitiesInTypeRef(*targ.type, depth + 1u);
        }
        return mask;
    }

    struct DirectGpuUsage{
        u32 capabilityMask = ShaderCapabilityBit::None;
        u8 kernelSemanticMask = KernelSemanticBit::None;

        void mergeFrom(const DirectGpuUsage other)noexcept{
            capabilityMask |= other.capabilityMask;
            kernelSemanticMask |= other.kernelSemanticMask;
        }
    };

    [[nodiscard]] DirectGpuUsage directGpuUsageInExpr(const Expr& expr)const noexcept{
        DirectGpuUsage usage;
        if(expr.targetType)
            usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*expr.targetType);
        if(expr.cachedTypeRef)
            usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*expr.cachedTypeRef);
        for(const TypeArg& ta : expr.callTemplateArgs){
            if(ta.type)
                usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*ta.type);
        }
        for(const TypeArg& ta : expr.deducedTemplateArgs){
            if(ta.type)
                usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*ta.type);
        }
        if(expr.kind == ExprKind::Call && !expr.isGpuDispatchLike()){
            if(expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::Identifier){
                usage.capabilityMask |= __hidden_adhd_gpu_partition::LookupWaveIntrinsicCapabilities(expr.lhs->text);
                usage.kernelSemanticMask |= __hidden_adhd_gpu_partition::LookupKernelSemanticBits(expr.lhs->text);
            }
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
                    usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*lp.type);
            }
            if(expr.lambdaReturnType)
                usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*expr.lambdaReturnType);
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
            usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*stmt.varType);
        if(stmt.inferredAutoType)
            usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*stmt.inferredAutoType);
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
        if(method.returnType)
            usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*method.returnType);
        for(const ParamDecl& p : method.params){
            if(p.type)
                usage.capabilityMask |= directShaderCapabilitiesInTypeRef(*p.type);
        }
        if(method.hasBody){
            for(const Stmt* s : method.body){
                if(s)
                    usage.mergeFrom(directGpuUsageInStmt(*s));
            }
        }
        method.deducedShaderCapabilityMask = usage.capabilityMask;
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

        const auto propagateMethod = [&](ClassDecl* ownerCls, MethodDecl& caller, b8& changed){
            auto visitCallee = [&](void* const ptr, const DeclKind::Enum kind){
                if(kind != DeclKind::Method || !ptr)
                    return;
                const MethodDecl* callee = static_cast<const MethodDecl*>(ptr);
                const u32 mergedCaps = caller.deducedShaderCapabilityMask | callee->deducedShaderCapabilityMask;
                if(mergedCaps != caller.deducedShaderCapabilityMask){
                    caller.deducedShaderCapabilityMask = mergedCaps;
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
            if(slangOnlyExternCls || (!cls->isExtern && cls->isMaterialStruct()) || (!cls->isImported && !cls->isExtern && cls->isGpuPipeline)){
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
                    visitTypeRef(*a->aliasedType, [&](void* ptr, const DeclKind::Enum k){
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
                    visitStmt(*gc, true, [&](void* ptr, const DeclKind::Enum k){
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
                auto checkIfaceRef = [&](void* ptr, const DeclKind::Enum k){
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
                    if(__hidden_adhd_gpu_partition::HasShaderMethodAttrs(*m)
                        || (m->returnType && typeRefDirectlyShaderOnly(*m->returnType))){
                        ifaceShaderOnly = true;
                        break;
                    }
                    for(const ParamDecl& p : m->params){
                        if(__hidden_adhd_gpu_partition::HasShaderParamAttrs(p) || (p.type && typeRefDirectlyShaderOnly(*p.type))){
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
                        visitTypeRef(*iface, [&](void* ptr, const DeclKind::Enum k){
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
                        if(__hidden_adhd_gpu_partition::HasShaderFieldAttrs(*field)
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
                            visitTypeRef(*field->type, [&](void* ptr, const DeclKind::Enum k){
                                if(checkReferencedShaderOnly(ptr, k))
                                    clsShaderOnly = true;
                            });
                        }
                        if(clsShaderOnly)
                            break;
                    }
                    if(clsShaderOnly)
                        markIntrinsicShaderOnly(cls, changed);
                }
                b8 hasNonExternMethod = false;
                b8 allNonExternMethodsShaderOnly = true;
                b8 hasShaderOnlyOverrideMethod = false;
                for(MethodDecl* m : cls->methods){
                    if(!m || m->isExtern)
                        continue;
                    hasNonExternMethod = true;
                    if(!isShaderOnlyDeclPtr(m)){
                        b8 methodShaderOnly = __hidden_adhd_gpu_partition::HasShaderMethodAttrs(*m)
                            || (m->returnType && typeRefDirectlyShaderOnly(*m->returnType));
                        for(const ParamDecl& p : m->params){
                            if(__hidden_adhd_gpu_partition::HasShaderParamAttrs(p) || (p.type && typeRefDirectlyShaderOnly(*p.type))){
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
                            auto visitor = [&](void* ptr, const DeclKind::Enum k){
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
                    || __hidden_adhd_gpu_partition::HasShaderMethodAttrs(*fn)
                    || (fn->returnType && typeRefDirectlyShaderOnly(*fn->returnType));
                for(const ParamDecl& p : fn->params){
                    if(__hidden_adhd_gpu_partition::HasShaderParamAttrs(p) || (p.type && typeRefDirectlyShaderOnly(*p.type))){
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
                    auto visitor = [&](void* ptr, const DeclKind::Enum k){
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
                if(!cls || !cls->isImported || cls->isExtern || cls->isGpuPipeline || cls->isMaterialStruct())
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
                if(!cls || !cls->isImported || cls->isExtern || cls->isGpuPipeline || cls->isMaterialStruct() || !isFromImportedShaderOnlyFile(cls->importedSourceFile))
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
        const b8 allowUnreachedShaderOnly = (m_unit.cookTimeDeferMode != CookTimeDeferMode::None);
        const auto isNonCpuRoot = [&](const void* const ptr, const b8 gpuReachable, const b8 explicitGpuOnly)noexcept -> b8{
            return explicitGpuOnly || ((gpuReachable || allowUnreachedShaderOnly) && isShaderOnlyDeclPtr(ptr));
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
            if(!cls || cls->isImported || cls->isExtern || cls->isGpuPipeline || cls->isMaterialStruct())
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
            auto visitCpu = [&](void* const ptr, const DeclKind::Enum){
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
        }
    }

    void finalizeGpuOnly(){
        const b8 allowUnreachedShaderOnly = (m_unit.cookTimeDeferMode != CookTimeDeferMode::None);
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
            else if((a->isGpuReachable || allowUnreachedShaderOnly) && !isCpuReachable(a) && isShaderOnlyDeclPtr(a)){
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
            else if(gc->hasVkConstantId || ((gc->isGpuReachable || allowUnreachedShaderOnly) && !isCpuReachable(gc) && isShaderOnlyDeclPtr(gc))){
                gc->isGpuOnly = true;
            }
        }
        for(ClassDecl* cls : m_unit.classes){
            if(!cls || cls->isExtern)
                continue;
            if(cls->isImported){
                if(cls->isGpuPipeline || cls->isMaterialStruct() || isShaderOnlyDeclPtr(cls) || isImportedFromShaderOnlyFile(cls->importedSourceFile)){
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
            if(cls->isGpuPipeline || cls->isMaterialStruct()){
                cls->isGpuOnly = true;
                for(MethodDecl* m : cls->methods){
                    if(m)
                        m->isGpuOnly = true;
                }
                continue;
            }
            const b8 standaloneDeferred = (m_unit.cookTimeDeferMode == CookTimeDeferMode::StandaloneShaderAll);
            if(((cls->isGpuReachable || allowUnreachedShaderOnly) && !isCpuReachable(cls) && isShaderOnlyDeclPtr(cls))
                || (standaloneDeferred && (!cls->methods.empty() || isShaderOnlyDeclPtr(cls))))
                cls->isGpuOnly = true;
            for(MethodDecl* m : cls->methods){
                if(m && !m->isImported && !m->isExtern && !isCpuReachable(m)
                    && (((m->isGpuReachable || allowUnreachedShaderOnly) && isShaderOnlyDeclPtr(m)) || m->isCapturedByGpuFor || standaloneDeferred))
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
            else if(SymbolTable::IsShaderEntrypoint(*fn) || fn->isSynthesizedGpuHelper || m_unit.cookTimeDeferMode == CookTimeDeferMode::StandaloneShaderAll){
                fn->isGpuOnly = true;
            }
            else if((fn->isGpuReachable || allowUnreachedShaderOnly) && !isCpuReachable(fn) && isShaderOnlyDeclPtr(fn)){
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
                if(isImportedShaderOnlyFragment(resolvedKey)){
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
        auto markDeclNeeded = [&](const auto& self, void* const ptr, const DeclKind::Enum kind) -> void{
            if(!ptr || !visitedDecls.insert(ptr).second)
                return;
            auto forward = [&](void* const innerPtr, const DeclKind::Enum innerKind){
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

        auto visitNeeded = [&](void* const ptr, const DeclKind::Enum kind){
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
                if(fn->hasNumThreads){
                    for(const MStringView dimText : fn->numThreads)
                        markConstIdentNeeded(markDeclNeeded, dimText);
                }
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
                if(!cls || cls->isImported || cls->isExtern || cls->isGpuOnly || cls->isGpuPipeline || cls->isMaterialStruct())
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
            if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline)
                continue;
            for(const MethodDecl* m : cls->methods){
                if(!m || m->isExtern || m->access != AccessSpecifier::Public)
                    continue;
                if(m->name == "compute" && m->hasNumThreads){
                    for(const MStringView dimText : m->numThreads)
                        markConstIdentNeeded(markDeclNeeded, dimText);
                }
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
            if(cls && !cls->isImported && !cls->isExtern && !cls->isGpuOnly && !cls->isGpuPipeline && !cls->isMaterialStruct())
                markDeclNeeded(markDeclNeeded, cls, DeclKind::Class);
        }
        for(const Stmt* gc : m_unit.globalConstants){
            if(gc && !gc->isImported && !gc->isExtern && !gc->isGpuOnly)
                visitStmt(*gc, false, visitNeeded);
        }
        for(const StaticAssertion& assertion : m_unit.staticAssertions){
            if(assertion.condition)
                visitExpr(*assertion.condition, false, visitNeeded);
            if(assertion.message)
                visitExpr(*assertion.message, false, visitNeeded);
        }

        for(const TranslationUnit::ResolvedAdhdInclude& entry : m_unit.resolvedAdhdIncludes){
            const MStringView resolvedKey(entry.resolvedKey.data(), entry.resolvedKey.size());
            if(isImportedShaderOnlyFragment(resolvedKey))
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
                    if(topKeyIt == topResolvedKeyByTopInc.end() || !isImportedShaderOnlyFragment(topKeyIt.value()))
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


[[nodiscard]] b8 ValidateGpuHandleTypeRef(
    const TypeRef& effective,
    const GpuHandleKind::Enum handleKind,
    const SymbolTable& symbols,
    MStringView& outError
)noexcept{
    if(handleKind == GpuHandleKind::Span || handleKind == GpuHandleKind::Buffer || handleKind == GpuHandleKind::Constant){
        if(effective.templateArgs.size() != 1u || !effective.templateArgs[0].type){
            outError = "GPU buffer or constant handle requires exactly one element type";
            return false;
        }
        const TypeRef& elemType = *effective.templateArgs[0].type;
        if(symbols.resolveRefMode(&elemType) != ParamPassingMode::None || TypeLayoutAnalyzer(symbols).containsSimdRegisterType(elemType)){
            outError = "GPU buffer or constant handle requires a plain memory-layout element type";
            return false;
        }
        return GpuPartitionAnalyzer::IsGpuPushConstantPassableType(elemType, symbols, outError, 0u);
    }

    if(
        handleKind == GpuHandleKind::Texture2D
        || handleKind == GpuHandleKind::Texture3D
        || handleKind == GpuHandleKind::RWTexture2D
        || handleKind == GpuHandleKind::RWTexture3D
        || handleKind == GpuHandleKind::Texture2DArray
        || handleKind == GpuHandleKind::RWTexture2DArray
        || handleKind == GpuHandleKind::TextureCube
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


CookTimeDeferMode GpuPartitionAnalyzer::ComputeCookDeferredDeclarations(
    TranslationUnit& unit,
    const SymbolTable& symbols,
    MetaArena& arena,
    const CookTimeDeferMode requestedDeferMode,
    const b8 allowAutoDefer,
    const b8 isStandaloneShaderSource
){
    __hidden_adhd_gpu_partition::GpuAnalyzerState state(unit, symbols, arena);
    return state.computeCookDeferredDeclarations(requestedDeferMode, allowAutoDefer, isStandaloneShaderSource);
}

void GpuPartitionAnalyzer::Analyze(TranslationUnit& unit, const SymbolTable& symbols, MetaArena& arena){
    __hidden_adhd_gpu_partition::GpuAnalyzerState state(unit, symbols, arena);
    state.run();
}

b8 GpuPartitionAnalyzer::ContainsGpuHandleField(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    const b8 writableOnly,
    const u32 depth
)noexcept{
    if(depth > 16u || typeRef.isAuto || typeRef.isFuncType)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&typeRef);
    const TypeRef& effective = unwrapped ? *unwrapped : typeRef;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None)
        return writableOnly ? BuiltinTypeSemantics::IsGpuWritableHandleKind(hk) : true;
    if(baseName == "Array" && effective.templateArgs.size() >= 1u && effective.templateArgs[0].type)
        return ContainsGpuHandleField(*effective.templateArgs[0].type, symbols, writableOnly, depth + 1u);
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline){
        for(const FieldDecl* f : cls->fields){
            if(f && !f->isStatic && f->type && ContainsGpuHandleField(*f->type, symbols, writableOnly, depth + 1u))
                return true;
        }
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
        if(TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count))
            return static_cast<u32>(count) * CountGpuHandleLeaves(*effective.templateArgs[0].type, symbols, depth + 1u);
        return 0u;
    }
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline){
        const Span<const FieldDecl* const> fields = cls->orderedFields.empty()
            ? Span<const FieldDecl* const>(cls->fields.data(), cls->fields.size())
            : Span<const FieldDecl* const>(cls->orderedFields.data(), cls->orderedFields.size());
        u32 total = 0u;
        for(const FieldDecl* f : fields){
            if(f && !f->isStatic && f->type)
                total += CountGpuHandleLeaves(*f->type, symbols, depth + 1u);
        }
        return total;
    }
    return 0u;
}

b8 GpuPartitionAnalyzer::IsGpuPushConstantPassableType(
    const TypeRef& typeRef,
    const SymbolTable& symbols,
    MStringView& outError,
    const u32 depth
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
        return __hidden_adhd_gpu_partition::ValidateGpuHandleTypeRef(effective, handleKind, symbols, outError);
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
        if(!IsGpuPushConstantPassableType(*effective.templateArgs[0].type, symbols, outError, depth + 1u))
            return false;
        if(depth == 0u && CountGpuHandleLeaves(effective, symbols, 0u) > s_MaxGpuHandleArrayExtent){
            outError = "GPU parameter handle leaf count exceeds maximum supported limit (1024)";
            return false;
        }
        return true;
    }
    if(const ClassDecl* cls = symbols.findClass(baseName)){
        if(cls->isExtern || cls->isGpuPipeline || cls->isArenaOwner || cls->needsClassArena || cls->isSerialize
            || cls->isAbstract || cls->isExtensible || cls->concreteBase != nullptr || cls->hasExplicitDestructor
            || !cls->implementedInterfaces.empty()
            || !cls->assetTypeName.empty() || !cls->systemTypeName.empty() || !cls->subsystemTypeName.empty() || !cls->componentTypeName.empty()){
            outError = "GPU parameter class must be a plain value class without arena, serialization, inheritance, destructors, or interfaces";
            return false;
        }
        for(const FieldDecl* f : cls->fields){
            if(!f || f->isStatic)
                continue;
            if(!f->type || !IsGpuPushConstantPassableType(*f->type, symbols, outError, depth + 1u))
                return false;
        }
        if(depth == 0u && CountGpuHandleLeaves(effective, symbols, 0u) > s_MaxGpuHandleArrayExtent){
            outError = "GPU parameter handle leaf count exceeds maximum supported limit (1024)";
            return false;
        }
        return true;
    }
    outError = "GPU push-constant parameter type is not portable between CPU and GPU";
    return false;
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
    if(!param.shaderSemantic.empty() || param.hasVkLocation || param.isShaderPayload)
        return true;
    if(!param.type)
        return false;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(param.type);
    const TypeRef& effective = unwrapped ? *unwrapped : *param.type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    if(__hidden_adhd_gpu_partition::IsMeshStageOutputType(baseName))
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

    if(paramIndex == 0u && param.mode == ParamPassingMode::In && !BuiltinTypeSemantics::IsGpuHandleType(baseName)){
        const ClassDecl* paramCls = symbols.findClass(baseName);
        if(paramCls && !paramCls->isExtern && !paramCls->isGpuPipeline){
            if(stageMethod.name == "vertex" || stageMethod.name == "fragment"){
                (void)pipeline;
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

const ClassDecl* GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(const ClassDecl& pipeline, const SymbolTable& symbols)noexcept{
    const MethodDecl* vsMethod = FindGpuPipelineStageMethod(pipeline, "vertex");
    if(!vsMethod || vsMethod->params.empty() || vsMethod->params[0].mode != ParamPassingMode::In
        || !vsMethod->params[0].shaderSemantic.empty() || !vsMethod->params[0].type){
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
    for(const MethodDecl* m : pipeline.methods){
        if(!m || m->access != AccessSpecifier::Public || m->isConstructor || m->isDestructor || m->isOperator)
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
            outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? 8u : 16u;
            return true;
        }
        const usize elemSize = simdInfo->isDoubleReg ? 8u : 4u;
        outSize = 16u * (simdInfo->isDoubleReg ? 2u : 1u);
        if(simdInfo->lanes == 2u)
            outSize = elemSize * 2u;
        else if(simdInfo->lanes == 3u)
            outSize = simdInfo->isMixed ? (elemSize * 4u) : (elemSize * 3u);
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? elemSize : (simdInfo->lanes == 2u ? elemSize * 2u : 16u);
        return true;
    }

    if(baseName == "f16x2" || baseName == "b8x2"){
        outSize = (baseName == "f16x2") ? 4u : 8u;
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? (baseName == "f16x2" ? 2u : 4u) : 4u;
        return true;
    }
    if(baseName == "f16x3" || baseName == "b8x3"){
        outSize = (baseName == "f16x3") ? 6u : 12u;
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? (baseName == "f16x3" ? 2u : 4u) : 16u;
        return true;
    }
    if(baseName == "f16x4" || baseName == "b8x4"){
        outSize = (baseName == "f16x4") ? 8u : 16u;
        outAlign = (layoutKind == GpuDataLayoutKind::Scalar) ? (baseName == "f16x4" ? 2u : 4u) : 16u;
        return true;
    }

    if(const BuiltinUnalignedVectorInfo* uInfo = FindBuiltinUnalignedVectorType(baseName)){
        const usize elemSize = uInfo->isHalfFloat ? 2u : (uInfo->byteSize / uInfo->lanes);
        outSize = uInfo->byteSize;
        if(layoutKind == GpuDataLayoutKind::Scalar)
            outAlign = elemSize;
        else
            outAlign = (uInfo->lanes == 2u) ? (elemSize * 2u) : (uInfo->lanes == 4u && uInfo->isHalfFloat ? 8u : 16u);
        return true;
    }

    if(const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(baseName)){
        const usize elemSize = matInfo->isDoubleReg ? 8u : 4u;
        const usize vecSize = matInfo->byteSize;
        outSize = vecSize;
        if(layoutKind == GpuDataLayoutKind::Scalar)
            outAlign = elemSize;
        else
            outAlign = 16u;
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
        if(cls->isExtern || cls->isGpuPipeline)
            return false;
        usize offset = 0u;
        usize maxAlign = (layoutKind == GpuDataLayoutKind::Std140) ? 16u : 1u;
        for(const FieldDecl* f : cls->fields){
            if(!f || f->isStatic || !f->type)
                continue;
            usize fSize = 0u;
            usize fAlign = 1u;
            if(!ComputeGpuTypeLayout(*f->type, symbols, layoutKind, fSize, fAlign, depth + 1u))
                return false;
            offset = ::AlignUp(offset, fAlign);
            offset += fSize;
            if(fAlign > maxAlign)
                maxAlign = fAlign;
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

b8 GpuPartitionAnalyzer::ValidateGpuStructAbiLayout(
    const ClassDecl& cls,
    const SymbolTable& symbols,
    const GpuDataLayoutKind::Enum layoutKind,
    MString& outReason
){
    if(cls.isImported || cls.isExtern || cls.isGpuOnly || cls.isGpuPipeline || !cls.templateParams.empty())
        return true;

    usize gpuOffset = 0u;
    for(const FieldDecl* f : cls.orderedFields){
        if(!f || f->isStatic || !f->type)
            continue;
        usize fGpuSize = 0u;
        usize fGpuAlign = 1u;
        if(!ComputeGpuTypeLayout(*f->type, symbols, layoutKind, fGpuSize, fGpuAlign))
            return true;
        gpuOffset = ::AlignUp(gpuOffset, fGpuAlign);
        if(f->resolvedOffset != gpuOffset){
            outReason.assign("GPU ABI mismatch on '");
            outReason.append(cls.name.data(), cls.name.size());
            outReason.push_back('.');
            outReason.append(f->name.data(), f->name.size());
            outReason.append("': C++ and GPU field offsets diverge under target layout");
            return false;
        }
        gpuOffset += fGpuSize;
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
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline && cls->templateParams.empty()){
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

[[nodiscard]] b8 CallableNeedsWrappedCpuHelper(const MethodDecl& fn, const SymbolTable& symbols)noexcept{
    if(fn.isGpuOnly)
        return true;
    if(fn.returnType){
        const TypeRef* retUnw = symbols.unwrapTypeAlias(fn.returnType);
        const TypeRef& retEff = retUnw ? *retUnw : *fn.returnType;
        const MStringView retBase = symbols.resolveBaseTypeName(retEff.name);
        if(BuiltinTypeSemantics::ClassifyGpuHandleType(retBase) != GpuHandleKind::None
            || GpuPartitionAnalyzer::IsGpuHandleStructType(*fn.returnType, symbols))
            return true;
    }
    for(const ParamDecl& p : fn.params){
        if(!p.type)
            continue;
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(p.type);
        const TypeRef& eff = unwrapped ? *unwrapped : *p.type;
        const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
        if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) != GpuHandleKind::None
            || GpuPartitionAnalyzer::IsGpuHandleStructType(*p.type, symbols))
            return true;
    }
    auto stmtsHaveHandleLocal = [&](const auto& self, const Span<const Stmt* const> stmts)noexcept -> b8{
        for(const Stmt* s : stmts){
            if(!s)
                continue;
            if((s->kind == StmtKind::VarDecl || s->kind == StmtKind::ForRange) && s->varType){
                if(BuiltinTypeSemantics::ClassifyGpuHandleType(symbols.resolveBaseTypeName(s->varType->name)) != GpuHandleKind::None
                    || GpuPartitionAnalyzer::ContainsGpuHandleField(*s->varType, symbols, false))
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
    return GpuPartitionAnalyzer::CpuRunnerHasGroupShared(fn, symbols)
        || GpuPartitionAnalyzer::CpuRunnerUsesGroupSync(fn, symbols)
        || GpuPartitionAnalyzer::CpuRunnerUsesWaveSync(fn, symbols)
        || GpuPartitionAnalyzer::CpuRunnerUsesWorkgroupCoords(fn, symbols);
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
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(&tr);
        const TypeRef& effective = unwrapped ? *unwrapped : tr;
        const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
        if(baseName != "VectorHalf" && (IsShaderOnlyBuiltinType(effective.name) || IsShaderOnlyBuiltinType(baseName)))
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
                if(const BuiltinGlobalConstantInfo* c = FindBuiltinGlobalConstant(e.text); c && c->isShaderOnly)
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
                                : (callee == "WaveReadLaneAt" ? 2u : 1u);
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
                    const MethodDecl* fn = symbols.findFreeFunction(e.lhs->text, &argCount);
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
                    else if(CallableNeedsWrappedCpuHelper(*fn, symbols)){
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
                const MethodDecl* m = symbols.findClassMethod(*ownerPipeline, e.lhs->text, &argCount);
                if(!m)
                    m = symbols.findClassMethod(*ownerPipeline, e.lhs->text);
                if(!m || m->isExtern || m->access == AccessSpecifier::Public)
                    return false;
                if(!SupportsCpuKernelBodyImpl(ownerPipeline, *m, symbols, state, false, allowGroupSync))
                    return false;
                state.recordHelper(m);
            }
            else if(e.lhs->kind == ExprKind::MemberAccess && e.lhs->lhs && e.lhs->lhs->cachedTypeRef){
                const TypeRef* unwrapped = symbols.unwrapTypeAlias(e.lhs->lhs->cachedTypeRef);
                const MStringView recvBase = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : e.lhs->lhs->cachedTypeRef->name);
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
                    || ((recvHk == GpuHandleKind::Sampler || recvHk == GpuHandleKind::SamplerComparison) && mName == "valid");
                if(!isCpuHandleMethod){
                    if(const BuiltinReceiverMethodInfo* recvInfo = FindBuiltinReceiverMethod(recvBase, mName); recvInfo && recvInfo->isShaderOnly)
                        return false;
                }
                if(const ClassDecl* cls = symbols.findClass(recvBase)){
                    const usize argCount = e.arguments.size();
                    if(isSlangOnlyDecl(symbols.findClassMethod(*cls, mName, &argCount)))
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
    MVector<const MethodDecl*>* const outCpuHelpers
)noexcept{
    if(outCpuHelpers)
        outCpuHelpers->clear();
    if(!kernel.isGpuKernel || !kernel.hasBody || kernel.isCookDeferred)
        return false;
    __hidden_adhd_gpu_partition::CpuRunnerAnalysisState state(symbols.arena());
    state.outHelpers = outCpuHelpers;
    return __hidden_adhd_gpu_partition::SupportsCpuKernelBodyImpl(nullptr, kernel, symbols, state, false, true);
}

b8 GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(
    const ClassDecl& pipeline,
    const SymbolTable& symbols,
    MVector<const MethodDecl*>* const outCpuHelpers
)noexcept{
    if(outCpuHelpers)
        outCpuHelpers->clear();
    if(!pipeline.isGpuPipeline || pipeline.isCookDeferred)
        return false;
    const MethodDecl* computeMethod = FindGpuPipelineStageMethod(pipeline, "compute");
    if(!computeMethod || !computeMethod->hasBody)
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
                    calleeFn = symbols.findFreeFunction(e.lhs->text, &argCount);
                    if(!calleeFn)
                        calleeFn = symbols.findFreeFunction(e.lhs->text);
                }
                else if(e.lhs->kind == ExprKind::ThisMember && ownerPipeline){
                    calleeFn = symbols.findClassMethod(*ownerPipeline, e.lhs->text, &argCount);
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
        if(!m || !m->isGpuReachable || m->isExtern || !m->hasBody || m->isConstructor || m->isDestructor)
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

    auto collectEdgesFromMethod = [&](const MethodDecl& caller, MVector<Edge>& outEdges){
        const ClassDecl* callerOwner = nullptr;
        if(const auto it = ownerByMethod.find(&caller); it != ownerByMethod.end())
            callerOwner = it.value();

        auto pushUnique = [&](const MethodDecl* callee, const SourceSpan span){
            if(!callee || !callee->isGpuReachable || callee->isExtern || !callee->hasBody || callee->isConstructor || callee->isDestructor)
                return;
            for(const Edge& existing : outEdges){
                if(existing.callee == callee)
                    return;
            }
            outEdges.push_back(Edge{ callee, span });
        };

        auto scanStmt = [&](const auto& selfStmt, const Stmt& s) -> void{
            auto scanExpr = [&](const auto& selfExpr, const Expr& e) -> void{
                if(e.kind == ExprKind::Call && !e.isGpuDispatchLike()){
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
                if(e.lhs) selfExpr(selfExpr, *e.lhs);
                if(e.rhs) selfExpr(selfExpr, *e.rhs);
                for(const Expr* arg : e.arguments){
                    if(arg) selfExpr(selfExpr, *arg);
                }
                for(const Stmt* ls : e.lambdaBody){
                    if(ls) selfStmt(selfStmt, *ls);
                }
            };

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


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

