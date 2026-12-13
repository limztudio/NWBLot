// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "header_emitter.h"
#include "header_preamble_emitter.h"

#include "../codegen_common.h"
#include "../../material_metadata.h"
#include "../../shader_metadata.h"
#include "../../sema/const_eval.h"
#include "../../sema/declaration_dependency_analyzer.h"
#include "../../sema/gpu_partition_analyzer.h"
#include "../../sema/layout_optimizer.h"
#include "../../sema/type_comparator.h"
#include "../../sema/type_layout_analyzer.h"

#include <core/metascript/literal_decoder.h>

#include <global/hash_utils.h>
#include <global/numeric_text.h>

#include <bit>
#include <cstdio>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_header_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct GpuParamView final{
    ParamPassingMode::Enum mode = ParamPassingMode::In;
    const TypeRef* type = nullptr;
    MStringView name;
};

struct GpuPushConstantSimdStorage final{
    MStringView unalignedType;
    MStringView loadFn;
    MStringView storeFn;
};

void EmitThreadGroupSizeConstants(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const MStringView prefix,
    const Array<MStringView, 3u>& numThreads
){
    static constexpr char s_Axes[3] = { 'X', 'Y', 'Z' };
    static constexpr MStringView s_Fallbacks[3] = { "64", "1", "1" };
    for(usize axis = 0u; axis < 3u; ++axis){
        out.append("    static constexpr ::u32 ").append(prefix).push_back(s_Axes[axis]);
        out.append(" = static_cast<::u32>(");
        typeEmitter.emitConstantTokenCpp(out, numThreads[axis].empty() ? s_Fallbacks[axis] : numThreads[axis]);
        out.append(");\r\n");
    }
}

void EmitGpuVariantArgs(MString& out, const Span<const MString> variantEnums, const b8 withTypes){
    for(usize vi = 0u; vi < variantEnums.size(); ++vi){
        if(vi > 0u)
            out.append(", ");
        if(withTypes)
            out.append("const ").append(variantEnums[vi]).push_back(' ');
        out.append("v");
        AppendUnsignedDecimal(out, static_cast<u32>(vi));
    }
}

[[nodiscard]] constexpr u64 Fnv1a64MixBool(const u64 h, const b8 v)noexcept{
    return UpdateFnv64Byte(h, v ? 1u : 0u);
}

[[nodiscard]] inline u64 Fnv1a64MixF32(const u64 h, const f32 v)noexcept{
    const f32 norm = (v == 0.0f) ? 0.0f : v;
    return UpdateFnv64U32LittleEndian(h, std::bit_cast<u32>(norm));
}

[[nodiscard]] inline u64 Fnv1a64MixString(u64 h, const MStringView s)noexcept{
    h = UpdateFnv64U32LittleEndian(h, static_cast<u32>(s.size()));
    return UpdateFnv64TextExact(h, s);
}

void AppendHexU64LiteralCpp(MString& out, const u64 v){
    out.append("0x");
    AppendHexU64(v, out);
    out.append("ull");
}

void AppendSignedDecimalCpp(MString& out, const i32 v){
    AppendSignedI64Decimal(out, static_cast<i64>(v));
}

void AppendFloatLiteralCpp(MString& out, const f32 value){
    const f32 norm = (value == 0.0f) ? 0.0f : value;
    char buf[48];
    const int n = std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(norm));
    if(n <= 0){
        out.append("0.0f");
        return;
    }
    const usize len = static_cast<usize>(n);
    out.append(buf, len);
    b8 hasDotOrExp = false;
    for(usize i = 0u; i < len; ++i){
        if(buf[i] == '.' || buf[i] == 'e' || buf[i] == 'E'){
            hasDotOrExp = true;
            break;
        }
    }
    if(!hasDotOrExp)
        out.append(".0");
    out.push_back('f');
}

void EmitColorMaskCpp(MString& out, const MStringView maskType, const u8 mask){
    if(mask == 0u){
        out.append(maskType).append("::None");
        return;
    }
    if((mask & 0xFu) == 0xFu){
        out.append(maskType).append("::All");
        return;
    }
    out.append("static_cast<").append(maskType).append(">(");
    b8 first = true;
    struct BitName{ u8 bit; MStringView name; };
    static constexpr Array<BitName, 4u> s_Bits = {{
        { 1u << 0u, "Red" },
        { 1u << 1u, "Green" },
        { 1u << 2u, "Blue" },
        { 1u << 3u, "Alpha" },
    }};
    for(const BitName& bn : s_Bits){
        if((mask & bn.bit) == 0u)
            continue;
        if(!first)
            out.append(" | ");
        out.append("static_cast<::u32>(").append(maskType).append("::").append(bn.name).push_back(')');
        first = false;
    }
    out.push_back(')');
}

void EmitGpuPushConstantFieldCpp(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const TypeRef* type,
    const MStringView name
){
    if(!type || name.empty())
        return;
    const GpuPushConstantFieldInfo info = ClassifyGpuPushConstantField(*type, symbols);
    switch(info.kind){
    case GpuPushConstantKind::Span:
        out.append("        ::u32 ").append(name).append("_slot = 0xffffffffu;\r\n");
        out.append("        ::u32 ").append(name).append("_count = 0u;\r\n");
        out.append("        ::u32 ").append(name).append("_byteOffset = 0u;\r\n");
        return;
    case GpuPushConstantKind::Ptr:
        out.append("        ::u64 ").append(name).append("_addr = 0u;\r\n");
        return;
    case GpuPushConstantKind::OpaqueHandle:
        out.append("        ::u32 ").append(name).append("_slot = 0xffffffffu;\r\n");
        return;
    case GpuPushConstantKind::Bool32:
        out.append("        ::u32 ").append(name).append(" = 0u;\r\n");
        return;
    case GpuPushConstantKind::Regular:
        break;
    }
    MString ownedTypeBuf(out.get_allocator().arena());
    HeaderEmitter::GpuPushConstantSimdStorage simdStorage{};
    if(HeaderEmitter::TryResolveGpuPushConstantSimdStorage(info.baseName, ownedTypeBuf, simdStorage)){
        out.append("        ").append(simdStorage.unalignedType).push_back(' ');
        out.append(name.data(), name.size()).append("{};\r\n");
        return;
    }
    usize gpuSize = 0u;
    usize gpuAlign = 1u;
    usize cppSize = 0u;
    usize cppAlign = 1u;
    out.append("        ");
    if(GpuPartitionAnalyzer::ComputeGpuTypeLayout(*type, symbols, GpuDataLayoutKind::Scalar, gpuSize, gpuAlign)
        && gpuSize > 0u)
    {
        LayoutOptimizer(symbols.arena(), symbols).resolveTypeSizeAndAlign(*type, cppSize, cppAlign);
        const b8 useByteStorage = cppAlign > gpuAlign || cppSize != gpuSize;
        if(gpuAlign > 1u && (useByteStorage || cppAlign < gpuAlign)){
            out.append("alignas(");
            AppendUnsignedDecimal(out, static_cast<u32>(gpuAlign));
            out.append(") ");
        }
        if(useByteStorage){
            out.append("::u8 ").append(name.data(), name.size()).push_back('[');
            AppendUnsignedDecimal(out, static_cast<u32>(gpuSize));
            out.append("]{};\r\n");
            return;
        }
    }
    typeEmitter.emitTypeCpp(out, *type);
    out.push_back(' ');
    out.append(name.data(), name.size());
    out.append("{};\r\n");
}

void EmitGpuPushConstantPackStmtCpp(
    MString& out,
    const SymbolTable& symbols,
    const TypeRef* type,
    const MStringView name
){
    if(!type || name.empty())
        return;
    const GpuPushConstantFieldInfo info = ClassifyGpuPushConstantField(*type, symbols);
    switch(info.kind){
    case GpuPushConstantKind::Span:
        out.append("        __adhd_params.").append(name).append("_slot = ").append(name).append(".slot;\r\n");
        out.append("        __adhd_params.").append(name).append("_count = ").append(name).append(".count;\r\n");
        out.append("        __adhd_params.").append(name).append("_byteOffset = ").append(name).append(".byteOffset;\r\n");
        return;
    case GpuPushConstantKind::Ptr:
        out.append("        __adhd_params.").append(name).append("_addr = ").append(name).append(".address;\r\n");
        return;
    case GpuPushConstantKind::OpaqueHandle:
        out.append("        __adhd_params.").append(name).append("_slot = ").append(name).append(".slot;\r\n");
        return;
    case GpuPushConstantKind::Bool32:
        out.append("        __adhd_params.").append(name).append(" = ").append(name).append(" ? 1u : 0u;\r\n");
        return;
    case GpuPushConstantKind::Regular:
        break;
    }
    MString ownedTypeBuf(out.get_allocator().arena());
    HeaderEmitter::GpuPushConstantSimdStorage simdStorage{};
    if(HeaderEmitter::TryResolveGpuPushConstantSimdStorage(info.baseName, ownedTypeBuf, simdStorage)){
        out.append("        ").append(simdStorage.storeFn).push_back('(');
        if(!simdStorage.loadFn.empty())
            out.append(simdStorage.loadFn).append("(").append(name).append(")");
        else
            out.append(name.data(), name.size());
        out.append(", __adhd_params.").append(name).append(");\r\n");
        return;
    }
    usize gpuSize = 0u;
    usize gpuAlign = 1u;
    usize cppSize = 0u;
    usize cppAlign = 1u;
    if(GpuPartitionAnalyzer::ComputeGpuTypeLayout(*type, symbols, GpuDataLayoutKind::Scalar, gpuSize, gpuAlign)
        && gpuSize > 0u)
    {
        LayoutOptimizer(symbols.arena(), symbols).resolveTypeSizeAndAlign(*type, cppSize, cppAlign);
        if(cppSize != gpuSize){
            MString packBody(symbols.arena());
            if(HeaderEmitter::EmitGpuScalarFieldTransferCpp(
                packBody,
                symbols,
                *type,
                0u,
                {},
                name,
                "            ",
                true,
                0u,
                symbols.arena()
            )){
                out.append("        {\r\n            ::u8* const __adhd_base = __adhd_params.").append(name.data(), name.size()).append(";\r\n");
                out.append(packBody.data(), packBody.size());
                out.append("        }\r\n");
                return;
            }
            out.append("        static_assert(sizeof(").append(name.data(), name.size()).append(") == ");
            AppendUnsignedDecimal(out, static_cast<u32>(gpuSize));
            out.append("u, \"ADHD GPU push constant size mismatch\");\r\n");
            out.append("        ::std::memcpy(__adhd_params.").append(name.data(), name.size()).append(", &(").append(name.data(), name.size()).append("), ");
            AppendUnsignedDecimal(out, static_cast<u32>(gpuSize));
            out.append("u);\r\n");
            return;
        }
        if(cppAlign > gpuAlign){
            out.append("        static_assert(sizeof(__adhd_params.").append(name.data(), name.size()).append(") == ");
            AppendUnsignedDecimal(out, static_cast<u32>(gpuSize));
            out.append("u && sizeof(").append(name.data(), name.size()).append(") == ");
            AppendUnsignedDecimal(out, static_cast<u32>(gpuSize));
            out.append("u, \"ADHD GPU push constant byte layout mismatch\");\r\n");
            out.append("        ::std::memcpy(__adhd_params.").append(name.data(), name.size()).append(", &(").append(name.data(), name.size()).append("), ");
            AppendUnsignedDecimal(out, static_cast<u32>(gpuSize));
            out.append("u);\r\n");
            return;
        }
    }
    out.append("        __adhd_params.").append(name).append(" = ").append(name).append(";\r\n");
}

[[nodiscard]] MStringView MapGpuHandleResourceKindCpp(const GpuHandleKind::Enum kind)noexcept{
    switch(kind){
    case GpuHandleKind::Span:
    case GpuHandleKind::Buffer: return "Buffer";
    case GpuHandleKind::Constant: return "ConstantBuffer";
    case GpuHandleKind::Texture2D: return "Texture2D";
    case GpuHandleKind::RWTexture2D: return "RWTexture2D";
    case GpuHandleKind::Texture3D: return "Texture3D";
    case GpuHandleKind::RWTexture3D: return "RWTexture3D";
    case GpuHandleKind::Sampler: return "Sampler";
    case GpuHandleKind::Texture2DArray: return "Texture2DArray";
    case GpuHandleKind::RWTexture2DArray: return "RWTexture2DArray";
    case GpuHandleKind::TextureCube: return "TextureCube";
    case GpuHandleKind::Texture1D: return "Texture1D";
    case GpuHandleKind::RWTexture1D: return "RWTexture1D";
    case GpuHandleKind::Texture2DMS: return "Texture2DMS";
    case GpuHandleKind::TextureCubeArray: return "TextureCubeArray";
    case GpuHandleKind::SamplerComparison: return "SamplerComparison";
    case GpuHandleKind::RawBuffer: return "RawBuffer";
    case GpuHandleKind::RWRawBuffer: return "RWRawBuffer";
    case GpuHandleKind::AccelStruct: return "AccelStruct";
    case GpuHandleKind::Ptr: return "DeviceAddress";
    case GpuHandleKind::None:
    default: return "Buffer";
    }
}

template<typename Fn>
void WalkGpuParamHandleLeaves(
    const SymbolTable& symbols,
    const TypeRef* type,
    const MStringView exprPath,
    const ParamPassingMode::Enum topParamMode,
    Fn&& onLeaf,
    MetaArena& arena,
    const u32 depth = 0u
){
    if(!type || exprPath.empty() || depth > 16u || type->isFuncType)
        return;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const TypeRef& effective = unwrapped ? *unwrapped : *type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(hk != GpuHandleKind::None){
        onLeaf(exprPath, hk, topParamMode);
        return;
    }
    if(baseName == "Array" && effective.templateArgs.size() >= 2u && effective.templateArgs[0].type){
        u64 count = 0u;
        if(TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], symbols, count)){
            for(u64 i = 0u; i < count; ++i){
                MString elemPath(exprPath.data(), exprPath.size(), arena);
                elemPath.push_back('[');
                AppendUnsignedDecimal(elemPath, static_cast<u32>(i));
                elemPath.append("u]");
                WalkGpuParamHandleLeaves(
                    symbols,
                    effective.templateArgs[0].type,
                    MStringView(elemPath.data(), elemPath.size()),
                    topParamMode,
                    onLeaf,
                    arena,
                    depth + 1u
                );
            }
        }
        return;
    }
    if(const ClassDecl* cls = symbols.findClass(baseName); cls && (!cls->isExtern || cls->isSlangStruct) && !cls->isGpuPipeline){
        const auto& fields = !cls->orderedFields.empty() ? cls->orderedFields : cls->fields;
        for(const FieldDecl* f : fields){
            if(!f || f->isStatic || !f->type)
                continue;
            const TypeRef* fieldType = cls->templateParams.empty()
                ? f->type
                : symbols.substituteTypeParams(f->type, cls->templateParams, &effective);
            if(!fieldType)
                continue;
            MString fieldPath(exprPath.data(), exprPath.size(), arena);
            fieldPath.push_back('.');
            fieldPath.append(f->name.data(), f->name.size());
            WalkGpuParamHandleLeaves(
                symbols,
                fieldType,
                MStringView(fieldPath.data(), fieldPath.size()),
                f->isConst ? ParamPassingMode::In : topParamMode,
                onLeaf,
                arena,
                depth + 1u
            );
        }
    }
}

void EmitGpuResourceMetadataAndCollect(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    MetaArena& arena,
    u32& outResourceCount
){
    outResourceCount = 0u;
    for(const GpuParamView& p : params){
        WalkGpuParamHandleLeaves(symbols, p.type, p.name, p.mode, [&](MStringView, GpuHandleKind::Enum, ParamPassingMode::Enum){
            ++outResourceCount;
        }, arena);
    }
    out.append("    static constexpr ::u32 s_ResourceCount = ");
    AppendUnsignedDecimal(out, outResourceCount);
    out.append("u;\r\n\r\n");

    out.append("    [[nodiscard]] static ::GpuResourceBindings<s_ResourceCount> CollectResources(");
    u32 emittedArgCount = 0u;
    for(const GpuParamView& p : params){
        if(!p.type || GpuPartitionAnalyzer::CountGpuHandleLeaves(*p.type, symbols) == 0u)
            continue;
        if(emittedArgCount++ > 0u)
            out.append(", ");
        typeEmitter.emitParamTypeCpp(out, ParamPassingMode::In, *p.type, true, false);
        out.push_back(' ');
        out.append(p.name.data(), p.name.size());
    }
    out.append(")noexcept{\r\n");
    out.append("        ::GpuResourceBindings<s_ResourceCount> __adhd_bindings{};\r\n");
    u32 bindIdx = 0u;
    for(const GpuParamView& p : params){
        WalkGpuParamHandleLeaves(symbols, p.type, p.name, p.mode, [&](const MStringView leafPath, const GpuHandleKind::Enum hk, const ParamPassingMode::Enum mode){
            const MStringView kindName = MapGpuHandleResourceKindCpp(hk);
            const b8 isInherentlyWritable = (hk == GpuHandleKind::RWTexture2D || hk == GpuHandleKind::RWTexture3D || hk == GpuHandleKind::RWTexture2DArray || hk == GpuHandleKind::RWTexture1D || hk == GpuHandleKind::RWRawBuffer);
            const b8 isWritableBufOrSpan = (hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Span || hk == GpuHandleKind::Ptr);
            const char* accessName = "Read";
            if(mode == ParamPassingMode::Out && (isInherentlyWritable || isWritableBufOrSpan))
                accessName = "Write";
            else if(isInherentlyWritable || (isWritableBufOrSpan && mode == ParamPassingMode::Mut))
                accessName = "ReadWrite";
            out.append("        __adhd_bindings[");
            AppendUnsignedDecimal(out, bindIdx++);
            if(hk == GpuHandleKind::Ptr){
                out.append("u] = ::GpuResourceBinding{ ::Limit<::u32>::s_Max, ::GpuResourceKind::DeviceAddress, ::GpuResourceAccess::")
                    .append(accessName).append(", 0ull, 0ull, ").append(leafPath).append(".address };\r\n");
            }
            else if(hk == GpuHandleKind::Span){
                out.append("u] = ::GpuResourceBinding{ (").append(leafPath).append(".count != 0u ? ").append(leafPath).append(".slot : ::Limit<::u32>::s_Max), ::GpuResourceKind::")
                    .append(kindName).append(", ::GpuResourceAccess::")
                    .append(accessName).append(", static_cast<::u64>(").append(leafPath).append(".byteOffset), ").append(leafPath).append(".byteSize() };\r\n");
            }
            else{
                out.append("u] = ::GpuResourceBinding{ ").append(leafPath).append(".slot, ::GpuResourceKind::")
                    .append(kindName).append(", ::GpuResourceAccess::")
                    .append(accessName).append(" };\r\n");
            }
        }, arena);
    }
    out.append("        return __adhd_bindings;\r\n");
    out.append("    }\r\n\r\n");
}

void EmitGpuHandleArgNames(
    MString& out,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    MetaArena& arena
){
    (void)arena;
    u32 emitted = 0u;
    for(const GpuParamView& p : params){
        if(!p.type || GpuPartitionAnalyzer::CountGpuHandleLeaves(*p.type, symbols) == 0u)
            continue;
        if(emitted++ > 0u)
            out.append(", ");
        out.append(p.name.data(), p.name.size());
    }
}

void EmitGpuDeclareKernelResourcesCall(
    MString& out,
    const SymbolTable& symbols,
    const Span<const GpuParamView> params,
    const u32 resourceCount,
    MetaArena& arena
){
    if(resourceCount > 0u){
        out.append("        cmd.declareKernelResources(CollectResources(");
        EmitGpuHandleArgNames(out, symbols, params, arena);
        out.append("));\r\n");
    }
}

void EmitGpuSpecConstantsBlockCpp(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const MethodDecl* const kernel,
    const ClassDecl* const pipeline,
    MetaArena& arena,
    b8* const outHasSpecConsts = nullptr
){
    MVector<const Stmt*> specConsts(arena);
    GpuPartitionAnalyzer::CollectReferencedSpecConstDecls(kernel, pipeline, symbols, arena, specConsts);
    if(outHasSpecConsts)
        *outHasSpecConsts = !specConsts.empty();

    out.append("    static constexpr ::u32 s_SpecConstCount = ");
    AppendUnsignedDecimal(out, static_cast<u32>(specConsts.size()));
    out.append("u;\r\n");
    out.append("    struct SpecConstants final{\r\n");
    for(const Stmt* gc : specConsts){
        const TypeRef* effType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
        out.append("        ");
        if(effType)
            typeEmitter.emitTypeCpp(out, *effType);
        out.push_back(' ');
        out.append(gc->name.data(), gc->name.size());
        out.append(" = ");
        if(gc->expr)
            typeEmitter.emitConstantExprCpp(out, *gc->expr);
        else
            out.append("{}");
        out.append(";\r\n");
    }
    out.append("    };\r\n");
    out.append(specConsts.empty() ? "    template<typename SpecEntryT>\r\n" : "    template<typename SpecEntryT = ::NWB::Core::ShaderSpecialization>\r\n");
    out.append("    [[nodiscard]] static ::Array<SpecEntryT, s_SpecConstCount> BuildSpecializations(const SpecConstants& spec)noexcept{\r\n");
    if(specConsts.empty()){
        out.append("        (void)spec;\r\n");
        out.append("        return ::Array<SpecEntryT, s_SpecConstCount>{};\r\n");
    }
    else{
        out.append("        ::Array<SpecEntryT, s_SpecConstCount> result{};\r\n");
        for(usize si = 0u; si < specConsts.size(); ++si){
            const Stmt* const gc = specConsts[si];
            const TypeRef* effType = (gc->varType && !gc->varType->isAuto) ? gc->varType : gc->inferredAutoType;
            out.append("        result[");
            AppendUnsignedDecimal(out, static_cast<u32>(si));
            out.append("u] = SpecEntryT::");
            out.append(MapVkSpecConstFactoryName(effType, symbols));
            out.append("(");
            AppendUnsignedDecimal(out, gc->specConstId);
            out.append("u, spec.");
            out.append(gc->name.data(), gc->name.size());
            out.append(");\r\n");
        }
        out.append("        return result;\r\n");
    }
    out.append("    }\r\n");
    out.append("    template<typename SpecEntryT>\r\n");
    out.append("    [[nodiscard]] static ::Array<SpecEntryT, s_SpecConstCount> BuildSpecializations()noexcept{\r\n");
    out.append("        return BuildSpecializations<SpecEntryT>(SpecConstants{});\r\n");
    out.append("    }\r\n");
}

struct CpuMaterialLoadRequest{
    const ClassDecl* ifaceClass = nullptr;
    b8 need1Arg = false;
    b8 need2Arg = false;
};

void CollectCpuMaterialLoadRequests(
    const TranslationUnit& unit,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<CpuMaterialLoadRequest>& outRequests
){
    auto recordExpr = [&](const Expr& e){
        if(!e.isGpuLoadMaterial() || !e.resolvedMaterialInterface)
            return;
        const ClassDecl* iface = e.resolvedMaterialInterface;
        MVector<ParseError> unusedErrors(arena);
        ExtractedMaterialInterface extracted(arena);
        MaterialMetadataExtractor::ResolvedMaterialBindings bindings;
        const b8 hasTwoArgs = (e.arguments.size() == 2u);
        auto isDirectCppLoader = [&](const MethodDecl* const fn) -> b8{
            if(!fn || fn->isGpuOnly)
                return false;
            if(fn->isExtern)
                return fn->isCppExtern();
            return !GpuPartitionAnalyzer::CallableNeedsWrappedCpuHelper(*fn, symbols);
        };
        if(!MaterialMetadataExtractor::VisitLoadMaterialDependencies(
            *iface,
            !hasTwoArgs,
            true,
            symbols,
            arena,
            [](const ClassDecl* const c)noexcept -> b8{ return c != nullptr; },
            [&](const MethodDecl* const fn) -> b8{ return isDirectCppLoader(fn); },
            &extracted,
            &bindings
        ))
            return;

        const b8 want2Arg = hasTwoArgs && extracted.hasMutableBlocks;
        const b8 want1Arg = !want2Arg;
        for(CpuMaterialLoadRequest& req : outRequests){
            if(req.ifaceClass == iface){
                req.need1Arg = req.need1Arg || want1Arg;
                req.need2Arg = req.need2Arg || want2Arg;
                return;
            }
        }
        outRequests.push_back(CpuMaterialLoadRequest{ iface, want1Arg, want2Arg });
    };

    const auto walkExpr = [&](const auto& selfExpr, const auto& selfStmt, const Expr* expr) -> void{
        if(!expr)
            return;
        recordExpr(*expr);
        selfExpr(selfExpr, selfStmt, expr->lhs);
        selfExpr(selfExpr, selfStmt, expr->rhs);
        for(const Expr* arg : expr->arguments)
            selfExpr(selfExpr, selfStmt, arg);
        for(const Stmt* s : expr->lambdaBody)
            selfStmt(selfExpr, selfStmt, s);
    };
    const auto walkStmt = [&](const auto& selfExpr, const auto& selfStmt, const Stmt* stmt) -> void{
        if(!stmt)
            return;
        selfStmt(selfExpr, selfStmt, stmt->initStmt);
        selfExpr(selfExpr, selfStmt, stmt->condition);
        selfExpr(selfExpr, selfStmt, stmt->stepExpr);
        selfExpr(selfExpr, selfStmt, stmt->expr);
        for(const Expr* arg : stmt->arguments)
            selfExpr(selfExpr, selfStmt, arg);
        selfExpr(selfExpr, selfStmt, stmt->gpuCommandExpr);
        selfExpr(selfExpr, selfStmt, stmt->gpuForIndirectBuf);
        selfExpr(selfExpr, selfStmt, stmt->gpuForIndirectOffset);
        selfExpr(selfExpr, selfStmt, stmt->gpuForRangeExpr);
        for(const Expr* s : stmt->gpuForStarts)
            selfExpr(selfExpr, selfStmt, s);
        for(const Expr* s : stmt->gpuForSteps)
            selfExpr(selfExpr, selfStmt, s);
        for(const Expr* c : stmt->gpuForCounts)
            selfExpr(selfExpr, selfStmt, c);
        selfExpr(selfExpr, selfStmt, stmt->gpuCpuThresholdExpr);
        for(const Stmt* s : stmt->statements)
            selfStmt(selfExpr, selfStmt, s);
        for(const Stmt* s : stmt->elseStatements)
            selfStmt(selfExpr, selfStmt, s);
        for(const SwitchCase& sc : stmt->switchCases){
            selfExpr(selfExpr, selfStmt, sc.matchExpr);
            for(const Stmt* s : sc.statements)
                selfStmt(selfExpr, selfStmt, s);
        }
    };
    auto walkCallable = [&](const MethodDecl& m){
        for(const Stmt* s : m.body)
            walkStmt(walkExpr, walkStmt, s);
    };

    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern)
            continue;
        if(!cls->isGpuOnly){
            for(const FieldDecl* f : cls->fields){
                if(!f)
                    continue;
                walkExpr(walkExpr, walkStmt, f->defaultExpr);
                for(const Expr* a : f->ctorArgs)
                    walkExpr(walkExpr, walkStmt, a);
            }
            for(const MethodDecl* m : cls->methods){
                if(m && !m->isImported && !m->isExtern && !m->isGpuOnly && m->hasBody)
                    walkCallable(*m);
            }
        }
        if(cls->isGpuPipeline && cls->templateParams.empty() && GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*cls, symbols)){
            if(const MethodDecl* cm = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*cls, "compute"))
                walkCallable(*cm);
        }
    }
    for(const MethodDecl* ool : unit.outOfLineMethods){
        if(ool && !ool->isImported && !ool->isExtern && !ool->isGpuOnly && ool->hasBody)
            walkCallable(*ool);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern)
            continue;
        if(fn->isGpuKernel){
            if(fn->templateParams.empty() && GpuPartitionAnalyzer::SupportsCpuKernelRun(*fn, symbols))
                walkCallable(*fn);
        }
        else if(!fn->isGpuOnly && fn->hasBody){
            walkCallable(*fn);
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel && inst->templateKernel
            && GpuPartitionAnalyzer::SupportsCpuKernelRun(*inst->concreteKernel, symbols, nullptr, inst->templateKernel->templateParams, inst->templateArgs))
            walkCallable(*inst->concreteKernel);
        if(inst->concretePipeline && inst->templatePipeline
            && GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*inst->concretePipeline, symbols, nullptr, inst->templatePipeline->templateParams, inst->templateArgs)){
            if(const MethodDecl* cm = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*inst->concretePipeline, "compute"))
                walkCallable(*cm);
        }
    }
}

void EmitCpuMaterialInterfaceLoadHelperCpp(
    MString& out,
    const CppTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    MetaArena& arena,
    const CpuMaterialLoadRequest& req
){
    if(!req.ifaceClass || (!req.need1Arg && !req.need2Arg))
        return;
    MVector<ParseError> unusedErrors(arena);
    ExtractedMaterialInterface extracted(arena);
    if(!MaterialMetadataExtractor::ExtractInterface(*req.ifaceClass, symbols, arena, extracted, unusedErrors))
        return;
    MaterialMetadataExtractor::ResolvedMaterialBindings bindings;
    if(!MaterialMetadataExtractor::ResolveMaterialBindings(symbols, bindings) || !bindings.contextClass)
        return;
    if(extracted.hasMutableBlocks && !bindings.instanceClass)
        return;

    auto appendDeclQualified = [&](MString& dst, const MStringView declNs, const MStringView name, const MStringView exportName = {}){
        if(!exportName.empty()){
            dst.append(exportName.data(), exportName.size());
            return;
        }
        typeEmitter.appendQualifiedName(dst, declNs, name);
    };

    MString ifaceType(arena);
    appendDeclQualified(ifaceType, req.ifaceClass->cppNamespace, req.ifaceClass->name, req.ifaceClass->cppExportName);
    MString matCtxType(arena);
    appendDeclQualified(matCtxType, bindings.contextClass->cppNamespace, bindings.contextClass->name, bindings.contextClass->cppExportName);
    MString instType(arena);
    if(bindings.instanceClass)
        appendDeclQualified(instType, bindings.instanceClass->cppNamespace, bindings.instanceClass->name, bindings.instanceClass->cppExportName);

    auto emitBody = [&](const b8 hasInstanceParam){
        out.append("    ").append(ifaceType).append(" __adhd_mat{};\r\n");
        for(const ExtractedMaterialBlock& blk : extracted.blocks){
            MString blkType(arena);
            if(blk.blockClassDecl)
                appendDeclQualified(blkType, blk.blockClassDecl->cppNamespace, blk.blockClassDecl->name, blk.blockClassDecl->cppExportName);
            else
                blkType.assign(blk.className.data(), blk.className.size());
            out.append("    ").append(blkType).append(" __adhd_blk_").append(blk.name).append("{};\r\n");
            for(const ExtractedMaterialField& field : blk.fields){
                const b8 isConstBlk = (blk.blockClass == MaterialBlockClassKind::MaterialConstant);
                const MethodDecl* loadFn = MaterialMetadataExtractor::FindMaterialFieldLoader(symbols, bindings, blk.blockClass, field.fieldType);
                if(!loadFn)
                    continue;
                MString qualLoadFn(arena);
                appendDeclQualified(qualLoadFn, loadFn->cppNamespace, loadFn->name, loadFn->cppExportName);
                const u32 absOffset = blk.storageByteBegin + field.offset;

                out.append("    __adhd_blk_").append(blk.name).push_back('.');
                out.append(field.name.data(), field.name.size()).append(" = ");
                if(MaterialMetadataExtractor::IsResourceFieldType(field.fieldType) && field.decl && field.decl->type){
                    typeEmitter.emitTypeCpp(out, *field.decl->type);
                    out.push_back('(');
                    out.append(qualLoadFn).append("(material, ");
                    AppendUnsignedDecimal(out, absOffset);
                    out.append("u));\r\n");
                }
                else{
                    out.append(qualLoadFn).append("(material, ");
                    if(!isConstBlk && hasInstanceParam)
                        out.append("instance, ");
                    AppendUnsignedDecimal(out, absOffset);
                    out.append("u);\r\n");
                }
            }
            out.append("    __adhd_mat.").append(blk.name).append(" = __adhd_blk_").append(blk.name).append(";\r\n");
        }
        out.append("    return __adhd_mat;\r\n");
    };

    if(req.need2Arg && extracted.hasMutableBlocks){
        out.append("[[nodiscard]] inline ").append(ifaceType)
            .append(" __adhd_material_load_").append(req.ifaceClass->name)
            .append("(const ").append(matCtxType).append("& material, const ").append(instType).append("& instance){\r\n");
        emitBody(true);
        out.append("}\r\n\r\n");
    }
    if(req.need1Arg){
        out.append("[[nodiscard]] inline ").append(ifaceType)
            .append(" __adhd_material_load_").append(req.ifaceClass->name)
            .append("(const ").append(matCtxType).append("& material){\r\n");
        if(extracted.hasMutableBlocks && bindings.instanceLoader){
            MString qualLoadInst(arena);
            appendDeclQualified(qualLoadInst, bindings.instanceLoader->cppNamespace, bindings.instanceLoader->name, bindings.instanceLoader->cppExportName);
            out.append("    const ").append(instType).append(" instance = ").append(qualLoadInst).append("(material);\r\n");
            emitBody(true);
        }
        else{
            emitBody(false);
        }
        out.append("}\r\n\r\n");
    }
}

enum class PipelineBindKind : u8{
    Compute = 0u,
    Graphics = 1u,
    Meshlet = 2u,
    RayTracing = 3u,
};

void EmitGpuBindKernelCallCpp(
    MString& out,
    const MStringView assetIdExpr,
    const MStringView variantExpr,
    const MStringView waveSizeExpr
){
    out.append("        cmd.bindKernel(").append(assetIdExpr).append(", ").append(variantExpr).append(", ").append(waveSizeExpr).append(");\r\n");
}

void EmitGpuBindPushConstantsCall(MString& out){
    out.append("        if constexpr (s_UsesParamSpill){\r\n");
    out.append("            const auto __adhd_spill = cmd.uploadKernelParams(__adhd_params);\r\n");
    out.append("            cmd.setPushConstants(__adhd_spill);\r\n");
    out.append("        }\r\n");
    out.append("        else{\r\n");
    out.append("            cmd.setPushConstants(__adhd_params);\r\n");
    out.append("        }\r\n");
}
void EmitGpuReturnLaunchStatusCpp(MString& out){
    out.append("        return cmd.lastBindSucceeded() && !cmd.hasCommandRecordingFailed();\r\n");
}
void EmitGpuBailIfBindFailedCpp(MString& out){
    out.append("        if(!cmd.lastBindSucceeded() || cmd.hasCommandRecordingFailed())\r\n");
    out.append("            return false;\r\n");
}

template<typename EmitSigFn, typename EmitFwdFn>
void EmitGpuLaunchWrapperFamilyCpp(
    MString& out,
    const MStringView extraTemplateParams,
    const MStringView targetTemplateParam,
    const MStringView targetArgName,
    const MStringView returnType,
    const MStringView fnName,
    const MStringView variantFnName,
    const Span<const MString> variantEnumNames,
    const b8 hasSpecConsts,
    const EmitSigFn& emitSigParamsFn,
    const EmitFwdFn& emitForwardArgsFn
){
    const b8 emitTypedVariants = !variantEnumNames.empty();
    const auto emitVariantExpr = [&](const b8 hasVariants){
        if(!hasVariants){
            out.append("::StringView(\"default\")");
            return;
        }
        out.append("VariantName(");
        EmitGpuVariantArgs(out, variantEnumNames, false);
        out.push_back(')');
    };

    out.append("    template<typename ").append(targetTemplateParam).append(extraTemplateParams).append(">\r\n");
    out.append("    static ").append(returnType).append(" ").append(fnName).append("(").append(targetTemplateParam).append("& ").append(targetArgName).append(", ");
    emitSigParamsFn();
    out.append("){\r\n        return ").append(variantFnName).append("(").append(targetArgName).append(", ");
    emitVariantExpr(false);
    out.append(", ");
    emitForwardArgsFn();
    out.append(");\r\n    }\r\n");

    if(emitTypedVariants){
        out.append("\r\n    template<typename ").append(targetTemplateParam).append(extraTemplateParams).append(">\r\n");
        out.append("    static ").append(returnType).append(" ").append(fnName).append("(").append(targetTemplateParam).append("& ").append(targetArgName).append(", ");
        EmitGpuVariantArgs(out, variantEnumNames, true);
        out.append(", ");
        emitSigParamsFn();
        out.append("){\r\n        return ").append(variantFnName).append("(").append(targetArgName).append(", ");
        emitVariantExpr(true);
        out.append(", ");
        emitForwardArgsFn();
        out.append(");\r\n    }\r\n");
    }

    if(!hasSpecConsts)
        return;

    const auto emitSpecGuardOverload = [&](const b8 hasVariants){
        out.append("\r\n    template<typename ").append(targetTemplateParam).append(extraTemplateParams).append(">\r\n");
        out.append("    static ").append(returnType).append(" ").append(fnName).append("(").append(targetTemplateParam).append("& ").append(targetArgName).append(", ");
        if(hasVariants){
            EmitGpuVariantArgs(out, variantEnumNames, true);
            out.append(", ");
        }
        out.append("const SpecConstants& spec, ");
        emitSigParamsFn();
        out.append("){\r\n");
        out.append("        auto __adhd_specs = BuildSpecializations<::NWB::Core::ShaderSpecialization>(spec);\r\n");
        out.append("        [[maybe_unused]] auto __adhd_specGuard = ").append(targetArgName).append(".pushSpecializations(::Span<::NWB::Core::ShaderSpecialization>(__adhd_specs.data(), __adhd_specs.size()));\r\n");
        out.append("        return ").append(variantFnName).append("(").append(targetArgName).append(", ");
        emitVariantExpr(hasVariants);
        out.append(", ");
        emitForwardArgsFn();
        out.append(");\r\n    }\r\n");
    };
    emitSpecGuardOverload(false);
    if(emitTypedVariants)
        emitSpecGuardOverload(true);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};

MStringView MapVkSpecConstBaseTypeName(const TypeRef* const tr, const SymbolTable& symbols)noexcept{
    const TypeRef* unw = tr ? symbols.unwrapTypeAlias(tr) : nullptr;
    return symbols.resolveBaseTypeName(unw ? unw->name : (tr ? tr->name : MStringView{}));
}

MStringView MapVkSpecConstFactoryName(const TypeRef* const tr, const SymbolTable& symbols)noexcept{
    const MStringView baseName = MapVkSpecConstBaseTypeName(tr, symbols);
    if(baseName == "b8")
        return "FromBool";
    if(baseName == "i32")
        return "FromI32";
    if(baseName == "f32")
        return "FromF32";
    return "FromU32";
}

MStringView MapVkSpecConstCppTypeName(const TypeRef* const tr, const SymbolTable& symbols)noexcept{
    const MStringView baseName = MapVkSpecConstBaseTypeName(tr, symbols);
    if(baseName == "b8")
        return "::b8";
    if(baseName == "i32")
        return "::i32";
    if(baseName == "f32")
        return "::f32";
    return "::u32";
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MString HeaderEmitter::emitHeader(const TranslationUnit& unit, const MStringView namespacePath)const{
    m_typeEmitter.setCurrentNamespace(namespacePath);
    m_sourceEmitter.setCurrentNamespace(namespacePath);
    const MString generatedHeaderName = DeriveGeneratedOutputName(unit.sourceVirtualFilePath, ContractSemantics::s_GeneratedHeaderSuffix, m_arena);
    m_sourceEmitter.beginLineTracking(&unit, MStringView(generatedHeaderName.data(), generatedHeaderName.size()));
    const DeclarationDependencyAnalyzer declarationDependencies(m_arena, m_symbols);
    MString out(m_arena);
    out.reserve(s_AdhdEmitReserveBytes);


    HeaderPreambleEmitter::Emit(out, unit, m_symbols, namespacePath, m_namespacePreambles, m_subsystemConfig);

    for(const EnumDecl* enumDecl : unit.enums){
        if(enumDecl && !enumDecl->isImported && !enumDecl->isExtern)
            emitEnumDecl(out, *enumDecl);
    }

    MVector<MStringView> externalForwardClasses(m_arena);
    const auto collectTypeForwardDecls = [&](const TypeRef& t, const Span<const TemplateParamDecl> outerTemplateParams, const Span<const TemplateParamDecl> innerTemplateParams, const b8 includeDirectRef){
        declarationDependencies.collectExternalForwardDeclClasses(t, outerTemplateParams, innerTemplateParams, includeDirectRef, 0u, externalForwardClasses);
    };
    const auto collectCallableForwardDeclClasses = [&](const MethodDecl& callable, const Span<const TemplateParamDecl> outerTemplateParams, const Span<const TemplateParamDecl> innerTemplateParams){
        if(callable.returnType)
            collectTypeForwardDecls(*callable.returnType, outerTemplateParams, innerTemplateParams, false);
        for(const ParamDecl& p : callable.params){
            if(p.type)
                collectTypeForwardDecls(*p.type, outerTemplateParams, innerTemplateParams, true);
        }
    };
    for(const TypeAliasDecl* aliasDecl : unit.typeAliases){
        if(aliasDecl && !aliasDecl->isImported && !aliasDecl->isExtern && !aliasDecl->isGpuOnly && aliasDecl->aliasedType)
            collectTypeForwardDecls(*aliasDecl->aliasedType, aliasDecl->templateParams, {}, false);
    }
    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(!ifaceDecl || ifaceDecl->isImported || ifaceDecl->isExtern || ifaceDecl->isGpuOnly)
            continue;
        for(const MethodDecl* m : ifaceDecl->methods){
            if(m && !m->isExtern && !m->isGpuOnly)
                collectCallableForwardDeclClasses(*m, ifaceDecl->templateParams, {});
        }
    }
    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || classDecl->isImported || classDecl->isExtern || classDecl->isGpuOnly)
            continue;
        for(const MStringView peer : classDecl->friendClasses){
            const ClassDecl* known = m_symbols.findClass(peer);
            if((!known || known->isImported) && !ContainsStringView(externalForwardClasses, peer))
                externalForwardClasses.push_back(peer);
        }
        for(const FieldDecl* f : classDecl->fields){
            if(f && !f->isStatic && f->type)
                collectTypeForwardDecls(*f->type, classDecl->templateParams, {}, false);
        }
        for(const MethodDecl* m : classDecl->methods){
            if(m && !m->isExtern && !m->isGpuOnly)
                collectCallableForwardDeclClasses(*m, classDecl->templateParams, m->templateParams);
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !fn->isImported && !fn->isExtern && !fn->isGpuOnly)
            collectCallableForwardDeclClasses(*fn, fn->templateParams, {});
    }

    b8 emittedForwardDecl = false;
    for(const MStringView extCls : externalForwardClasses){
        emittedForwardDecl = true;
        out.append("class ");
        out.append(extCls.data(), extCls.size());
        out.append(";\r\n");
    }
    for(const InterfaceDecl* ifaceDecl : unit.interfaces){
        if(!ifaceDecl || ifaceDecl->isImported || ifaceDecl->isExtern || ifaceDecl->isGpuOnly)
            continue;
        emittedForwardDecl = true;
        m_typeEmitter.emitTemplateHeaderCpp(out, ifaceDecl->templateParams);
        out.append("class ");
        out.append(ifaceDecl->name.data(), ifaceDecl->name.size());
        out.append(";\r\n");
    }
    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || classDecl->isImported || classDecl->isExtern || classDecl->isGpuOnly)
            continue;
        emittedForwardDecl = true;
        m_typeEmitter.emitTemplateHeaderCpp(out, classDecl->templateParams);
        out.append("class ");
        out.append(classDecl->name.data(), classDecl->name.size());
        out.append(";\r\n");
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isGpuForKernel && !fn->isImported && !fn->templateParams.empty()){
            m_typeEmitter.emitTemplateHeaderCpp(out, fn->templateParams);
            out.append("struct ").append(fn->name).append("GpuKernel;\r\n");
            emittedForwardDecl = true;
        }
    }
    if(emittedForwardDecl)
        out.append("\r\n");

    PartitionedUnitDecls decls(m_arena);
    PartitionUnitDeclarations(unit, m_symbols, m_arena, decls);

    const auto emitGlobalConstBucket = [&](const Span<const Stmt* const> bucket){
        b8 any = false;
        for(const Stmt* c : bucket){
            if(c && !c->isGpuOnly){
                emitGlobalConstDecl(out, *c);
                any = true;
            }
        }
        if(any)
            out.append("\r\n\r\n");
    };

    emitGlobalConstBucket(Span<const Stmt* const>(decls.preAliasConsts.data(), decls.preAliasConsts.size()));

    for(const TypeAliasDecl* aliasDecl : decls.sortedAliases){
        if(aliasDecl && !aliasDecl->isGpuOnly)
            emitTypeAliasDecl(out, *aliasDecl);
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.preClassConsts.data(), decls.preClassConsts.size()));

    for(const InterfaceDecl* ifaceDecl : decls.sortedInterfaces){
        if(ifaceDecl && !ifaceDecl->isGpuOnly)
            emitInterfaceDecl(out, *ifaceDecl);
    }

    const auto typeRefUsesLocalClass = [&](const auto& self, const TypeRef& type, const MStringView className, const u32 depth)noexcept -> b8{
        if(depth > 16u)
            return false;
        if(type.name == className)
            return true;
        if(const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type)){
            if(unwrapped != &type && self(self, *unwrapped, className, depth + 1u))
                return true;
        }
        if(type.isFuncType){
            if(type.funcReturnType && self(self, *type.funcReturnType, className, depth + 1u))
                return true;
            for(const FuncParamType& fp : type.funcParams){
                if(fp.type && self(self, *fp.type, className, depth + 1u))
                    return true;
            }
        }
        for(const TypeArg& targ : type.templateArgs){
            if(targ.type && self(self, *targ.type, className, depth + 1u))
                return true;
        }
        return false;
    };
    const auto fnDependsOnClass = [&](const MethodDecl& fn, const ClassDecl* const cls)noexcept -> b8{
        if(!cls || fn.synthesizedNoexceptClauses.empty())
            return false;
        if(fn.returnType && typeRefUsesLocalClass(typeRefUsesLocalClass, *fn.returnType, cls->name, 0u))
            return true;
        for(const ParamDecl& p : fn.params){
            if(p.type && typeRefUsesLocalClass(typeRefUsesLocalClass, *p.type, cls->name, 0u))
                return true;
        }
        for(const ClassDecl* const dep : fn.noexceptClassDeps){
            if(dep == cls)
                return true;
        }
        return false;
    };
    const auto fnNeedsPostClassConst = [&](const MethodDecl& fn)noexcept -> b8{
        if(fn.synthesizedNoexceptClauses.empty() || decls.postClassConsts.empty())
            return false;
        for(const Stmt* const dep : fn.noexceptConstDeps){
            for(const Stmt* const c : decls.postClassConsts){
                if(dep && dep == c)
                    return true;
            }
        }
        return false;
    };
    const auto fnDependsOnLocalGpuWrapper = [&](const MethodDecl& fn)noexcept -> b8{
        if(fn.returnType && TypeRefUsesLocalGpuVariantEnum(*fn.returnType, m_symbols))
            return true;
        for(const ParamDecl& p : fn.params){
            if(p.type && TypeRefUsesLocalGpuVariantEnum(*p.type, m_symbols))
                return true;
        }
        if(!fn.synthesizedNoexceptClauses.empty() && !decls.postGpuWrapperConsts.empty()){
            for(const Stmt* const dep : fn.noexceptConstDeps){
                for(const Stmt* const c : decls.postGpuWrapperConsts){
                    if(dep && dep == c)
                        return true;
                }
            }
        }
        return false;
    };
    const auto fnDependsOnOtherFreeFn = [&](const MethodDecl& fn, const MethodDecl* const otherFn)noexcept -> b8{
        if(fn.synthesizedNoexceptClauses.empty() || !otherFn || otherFn == &fn)
            return false;
        for(const MethodDecl* const dep : fn.noexceptFreeFnDeps){
            if(dep == otherFn)
                return true;
        }
        return false;
    };

    const b8 emitFreeFnPrototypesEarly = !unit.classes.empty() || unit.freeFunctions.size() > 1u;
    MVector<u8> freeFnPrototypeEmitted(unit.freeFunctions.size(), 0u, m_arena);
    if(emitFreeFnPrototypesEarly){
        for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
            const MethodDecl* fn = unit.freeFunctions[fnIdx];
            if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly){
                freeFnPrototypeEmitted[fnIdx] = 1u;
                continue;
            }
            b8 deferProto = fnNeedsPostClassConst(*fn) || fnDependsOnLocalGpuWrapper(*fn);
            if(!deferProto && !fn->synthesizedNoexceptClauses.empty()){
                for(const ClassDecl* cls : decls.sortedClasses){
                    if(cls && fnDependsOnClass(*fn, cls)){
                        deferProto = true;
                        break;
                    }
                }
            }
            if(!deferProto && !fn->synthesizedNoexceptClauses.empty()){
                for(const MethodDecl* otherFn : unit.freeFunctions){
                    if(otherFn && !otherFn->isImported && !otherFn->isExtern && !otherFn->isGpuOnly && !otherFn->synthesizedNoexceptClauses.empty()
                        && fnDependsOnOtherFreeFn(*fn, otherFn)){
                        deferProto = true;
                        break;
                    }
                }
            }
            if(!deferProto){
                m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, false, false, true);
                freeFnPrototypeEmitted[fnIdx] = 1u;
            }
        }
    }

    const auto emitReadyDeferredFreeFns = [&](
        const Span<const ClassDecl* const> sortedLocalClasses,
        const Span<const u8> localClassReady,
        const b8 postClassConstsReady,
        const b8 postGpuWrappersReady = false
    ){
        if(!emitFreeFnPrototypesEarly)
            return;
        b8 fnProgress = true;
        while(fnProgress){
            fnProgress = false;
            for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
                if(freeFnPrototypeEmitted[fnIdx] != 0u)
                    continue;
                const MethodDecl* fn = unit.freeFunctions[fnIdx];
                if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly){
                    freeFnPrototypeEmitted[fnIdx] = 1u;
                    continue;
                }
                if(!postClassConstsReady && fnNeedsPostClassConst(*fn))
                    continue;
                if(!postGpuWrappersReady && fnDependsOnLocalGpuWrapper(*fn))
                    continue;
                b8 depsReady = true;
                for(usize depIdx = 0u; depIdx < sortedLocalClasses.size(); ++depIdx){
                    if(localClassReady[depIdx] != 0u || !sortedLocalClasses[depIdx])
                        continue;
                    if(fnDependsOnClass(*fn, sortedLocalClasses[depIdx])){
                        depsReady = false;
                        break;
                    }
                }
                if(depsReady){
                    for(usize otherIdx = 0u; otherIdx < unit.freeFunctions.size(); ++otherIdx){
                        if(otherIdx == fnIdx || freeFnPrototypeEmitted[otherIdx] != 0u)
                            continue;
                        const MethodDecl* otherFn = unit.freeFunctions[otherIdx];
                        if(otherFn && !otherFn->isImported && !otherFn->isExtern && !otherFn->isGpuOnly && fnDependsOnOtherFreeFn(*fn, otherFn)){
                            depsReady = false;
                            break;
                        }
                    }
                }
                if(!depsReady)
                    continue;
                m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, false, false, true);
                freeFnPrototypeEmitted[fnIdx] = 1u;
                fnProgress = true;
            }
        }
    };

    if(!decls.sortedClasses.empty() || !unit.templateInstantiations.empty()){
        const Span<const ClassDecl* const> sortedLocalClasses(decls.sortedClasses.data(), decls.sortedClasses.size());

        MVector<u8> instEmitted(unit.templateInstantiations.size(), 0u, m_arena);
        MVector<u8> localClassReady(sortedLocalClasses.size(), 0u, m_arena);
        HashMap<const ClassDecl*, usize, MetaArena> localClassIndex(m_arena);
        localClassIndex.reserve(sortedLocalClasses.size());
        for(usize idx = 0u; idx < sortedLocalClasses.size(); ++idx){
            if(sortedLocalClasses[idx])
                localClassIndex.emplace(sortedLocalClasses[idx], idx);
        }

        const auto isClassReady = [&](const ClassDecl* target)noexcept -> b8{
            if(!target)
                return false;
            if(target->isImported || target->isExtern)
                return true;
            const auto it = localClassIndex.find(target);
            return it != localClassIndex.end() && localClassReady[it->second] != 0u;
        };

        const auto emitReadyInstantiations = [&](){
            if(unit.templateInstantiations.empty())
                return;
            b8 progress = true;
            while(progress){
                progress = false;
                for(usize idx = 0u; idx < unit.templateInstantiations.size(); ++idx){
                    if(instEmitted[idx] != 0u)
                        continue;
                    const ClassTemplateInstantiation* inst = unit.templateInstantiations[idx];
                    if(!inst || inst->isImported || !inst->templateDecl || inst->templateDecl->isGpuOnly){
                        instEmitted[idx] = 1u;
                        continue;
                    }
                    if(!isClassReady(inst->templateDecl))
                        continue;
                    b8 depsReady = true;
                    for(usize depIdx = 0u; depIdx < sortedLocalClasses.size(); ++depIdx){
                        if(localClassReady[depIdx] != 0u || !sortedLocalClasses[depIdx])
                            continue;
                        if(declarationDependencies.instantiationDependsOnClassByValue(*inst, sortedLocalClasses[depIdx]->name)){
                            depsReady = false;
                            break;
                        }
                    }
                    if(!depsReady)
                        continue;
                    instEmitted[idx] = 1u;
                    emitClassTemplateSpecialization(out, *inst, namespacePath);
                    progress = true;
                }
            }
        };

        emitReadyInstantiations();
        emitReadyDeferredFreeFns(
            Span<const ClassDecl* const>(sortedLocalClasses.data(), sortedLocalClasses.size()),
            Span<const u8>(localClassReady.data(), localClassReady.size()),
            false
        );
        for(usize idx = 0u; idx < sortedLocalClasses.size(); ++idx){
            const ClassDecl* classDecl = sortedLocalClasses[idx];
            if(!classDecl)
                continue;
            if(!classDecl->isGpuOnly)
                emitClassDecl(out, *classDecl);
            localClassReady[idx] = 1u;
            emitReadyInstantiations();
            emitReadyDeferredFreeFns(
                Span<const ClassDecl* const>(sortedLocalClasses.data(), sortedLocalClasses.size()),
                Span<const u8>(localClassReady.data(), localClassReady.size()),
                false
            );
        }
        for(usize idx = 0u; idx < unit.templateInstantiations.size(); ++idx){
            if(instEmitted[idx] == 0u && unit.templateInstantiations[idx] && !unit.templateInstantiations[idx]->isImported && unit.templateInstantiations[idx]->templateDecl && !unit.templateInstantiations[idx]->templateDecl->isGpuOnly)
                emitClassTemplateSpecialization(out, *unit.templateInstantiations[idx], namespacePath);
        }
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.postClassConsts.data(), decls.postClassConsts.size()));

    const Span<const ClassTemplateInstantiation* const> allClassInstantiations(
        unit.templateInstantiations.data(),
        unit.templateInstantiations.size()
    );
    MVector<const ClassDecl*> concretePipelines(m_arena);
    for(const ClassDecl* classDecl : decls.sortedClasses){
        if(!classDecl || classDecl->isImported || classDecl->isExtern || !classDecl->isGpuPipeline)
            continue;
        if(!classDecl->templateParams.empty()){
            MVector<ShaderDefineAxis> unionDefines(m_arena);
            ShaderMetadataExtractor::CollectPipelineUnionDefines(*classDecl, unionDefines);
            if(!unionDefines.empty()){
                out.append("struct ").append(classDecl->name).append("Variants{\r\n");
                ShaderMetadataExtractor::EmitPipelineVariantEnumsAndSelectorsCpp(out, *classDecl, m_arena);
                out.append("};\r\n\r\n");
            }
            m_typeEmitter.emitTemplateHeaderCpp(out, classDecl->templateParams);
            out.append("struct ").append(classDecl->name).append(";\r\n\r\n");
            continue;
        }
        concretePipelines.push_back(classDecl);
    }
    if(!concretePipelines.empty()){
        HashSet<const ClassDecl*, MetaArena> emittedPipelines(m_arena);
        HashSet<const ClassDecl*, MetaArena> activePipelines(m_arena);
        auto emitPipelineTopo = [&](auto& self, const ClassDecl* cls) -> void{
            if(!cls || emittedPipelines.find(cls) != emittedPipelines.end() || activePipelines.find(cls) != activePipelines.end())
                return;
            activePipelines.emplace(cls);
            for(const ClassDecl::GpuPipelineStageBorrow& borrow : cls->borrowedStages){
                if(borrow.resolvedTarget && !borrow.resolvedTarget->isImported && !borrow.resolvedTarget->isExtern)
                    self(self, borrow.resolvedTarget);
            }
            activePipelines.erase(cls);
            emittedPipelines.emplace(cls);
            emitGpuPipelineStruct(out, *cls, unit.shaderVirtualFilePath, nullptr, allClassInstantiations);
        };
        for(const ClassDecl* cls : concretePipelines)
            emitPipelineTopo(emitPipelineTopo, cls);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel)
            continue;
        if(!fn->templateParams.empty()){
            if(!fn->shaderDefines.empty()){
                out.append("struct ").append(fn->name).append("GpuKernelVariants{\r\n");
                ShaderMetadataExtractor::EmitVariantEnumsAndSelectorCpp(
                    out,
                    Span<const ShaderDefineAxis>(fn->shaderDefines.data(), fn->shaderDefines.size()),
                    m_arena
                );
                out.append("};\r\n\r\n");
            }
            if(!fn->isGpuForKernel){
                m_typeEmitter.emitTemplateHeaderCpp(out, fn->templateParams);
                out.append("struct ").append(fn->name).append("GpuKernel;\r\n\r\n");
            }
            continue;
        }
        emitGpuKernelStruct(out, *fn, unit.shaderVirtualFilePath);
    }
    if(!unit.injectedModuleNamespaces.empty()){
        const auto closeNamespace = [&](const MStringView ns){
            if(!ns.empty())
                out.append("}\r\n");
        };
        const auto openNamespace = [&](const MStringView ns){
            if(!ns.empty())
                out.append("namespace ").append(ns).append("{\r\n");
        };
        closeNamespace(namespacePath);
        for(const MString& injNsStr : unit.injectedModuleNamespaces){
            const MStringView injNs(injNsStr.data(), injNsStr.size());
            if(injNs.empty())
                continue;
            openNamespace(injNs);
            if(!namespacePath.empty())
                out.append("using namespace ").append(namespacePath).append(";\r\n");
            m_typeEmitter.setLocalNamespace(namespacePath);
            m_sourceEmitter.setLocalNamespace(namespacePath);
            m_typeEmitter.setCurrentNamespace(injNs);
            m_sourceEmitter.setCurrentNamespace(injNs);

            for(const ClassDecl* cls : unit.classes){
                if(cls && cls->isImported && !cls->isExtern && !cls->isGpuOnly && !cls->isGpuPipeline && cls->cppNamespace == injNs){
                    m_typeEmitter.emitTemplateHeaderCpp(out, cls->templateParams);
                    out.append("class ").append(cls->name).append(";\r\n");
                }
            }
            for(const EnumDecl* e : unit.enums){
                if(e && e->isImported && !e->isExtern && !e->isGpuOnly && e->cppNamespace == injNs)
                    emitEnumDecl(out, *e);
            }
            for(const Stmt* gc : unit.globalConstants){
                if(gc && gc->isImported && !gc->isExtern && !gc->isGpuOnly && gc->cppNamespace == injNs)
                    emitGlobalConstDecl(out, *gc);
            }
            for(const TypeAliasDecl* ta : unit.typeAliases){
                if(ta && ta->isImported && !ta->isExtern && !ta->isGpuOnly && ta->cppNamespace == injNs)
                    emitTypeAliasDecl(out, *ta);
            }
            for(const InterfaceDecl* iface : unit.interfaces){
                if(iface && iface->isImported && !iface->isExtern && !iface->isGpuOnly && iface->cppNamespace == injNs)
                    emitInterfaceDecl(out, *iface);
            }
            for(const MethodDecl* fn : unit.freeFunctions){
                if(fn && fn->isImported && !fn->isExtern && !fn->isGpuOnly && fn->cppNamespace == injNs)
                    m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, false, false, true);
            }
            for(const ClassDecl* cls : unit.classes){
                if(cls && cls->isImported && !cls->isExtern && !cls->isGpuOnly && !cls->isGpuPipeline && cls->cppNamespace == injNs)
                    emitClassDecl(out, *cls);
            }
            for(const ClassDecl* cls : unit.classes){
                if(!cls || !cls->isImported || cls->isExtern || cls->isGpuOnly || cls->isGpuPipeline || cls->cppNamespace != injNs)
                    continue;
                for(const MethodDecl* m : cls->methods){
                    if(m && !m->isExtern && !m->isGpuOnly && m->hasBody)
                        m_sourceEmitter.emitOutOfClassCallable(out, cls, *m, true, true, false);
                }
            }
            for(const MethodDecl* fn : unit.freeFunctions){
                if(fn && fn->isImported && !fn->isExtern && !fn->isGpuOnly && fn->hasBody && fn->cppNamespace == injNs)
                    m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, true, true, false);
            }

            closeNamespace(injNs);
        }
        openNamespace(namespacePath);
        m_typeEmitter.setLocalNamespace(namespacePath);
        m_sourceEmitter.setLocalNamespace(namespacePath);
        m_typeEmitter.setCurrentNamespace(namespacePath);
        m_sourceEmitter.setCurrentNamespace(namespacePath);
    }

    const auto emitGpuTemplateInOwnerNs = [&](
        const MStringView rawOwnerNs,
        const MStringView guardPrefix,
        const MStringView targetName,
        const Span<const TypeArg> tmplArgs,
        const auto& emitBodyFn
    ){
        const MStringView ownerNamespace = rawOwnerNs.empty() ? namespacePath : rawOwnerNs;
        CppTypeEmitter canonical(m_symbols);
        canonical.setLocalNamespace(namespacePath);
        canonical.useCanonicalTemplateArguments();
        MString identity(m_arena);
        canonical.appendQualifiedName(identity, ownerNamespace, targetName);
        canonical.emitTypeArgListCpp(identity, tmplArgs);
        MString guard(m_arena);
        guard.append(guardPrefix).append(targetName).append("_");
        AppendUnsignedDecimal(guard, ComputeFnv64Text(identity));
        out.append("#ifndef ").append(guard).append("\r\n#define ").append(guard).append("\r\n");

        if(ownerNamespace != namespacePath){
            if(!namespacePath.empty())
                out.append("}\r\n");
            if(!ownerNamespace.empty())
                out.append("namespace ").append(ownerNamespace).append("{\r\n");
            m_typeEmitter.setLocalNamespace(namespacePath);
            m_sourceEmitter.setLocalNamespace(namespacePath);
            m_typeEmitter.setCurrentNamespace(ownerNamespace);
            m_sourceEmitter.setCurrentNamespace(ownerNamespace);
        }

        emitBodyFn();

        if(ownerNamespace != namespacePath){
            if(!ownerNamespace.empty())
                out.append("}\r\n");
            if(!namespacePath.empty())
                out.append("namespace ").append(namespacePath).append("{\r\n");
            m_typeEmitter.setLocalNamespace(namespacePath);
            m_sourceEmitter.setLocalNamespace(namespacePath);
            m_typeEmitter.setCurrentNamespace(namespacePath);
            m_sourceEmitter.setCurrentNamespace(namespacePath);
        }
        out.append("#endif\r\n\r\n");
    };

    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel && inst->templateKernel){
            emitGpuTemplateInOwnerNs(
                inst->templateKernel->cppNamespace,
                "NWB_ADHD_GPU_SPECIALIZATION_",
                inst->templateKernel->name,
                Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
                [&](){
                    emitGpuKernelStruct(out, *inst->concreteKernel, unit.shaderVirtualFilePath, inst);
                }
            );
        }
        else if(inst->concretePipeline && inst->templatePipeline){
            emitGpuTemplateInOwnerNs(
                inst->templatePipeline->cppNamespace,
                "NWB_ADHD_GPU_SPECIALIZATION_",
                inst->templatePipeline->name,
                Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
                [&](){
                    emitGpuPipelineStruct(out, *inst->concretePipeline, unit.shaderVirtualFilePath, inst, allClassInstantiations);
                }
            );
        }
    }

    for(const ClassTemplateInstantiation* inst : unit.templateInstantiations){
        if(!inst || inst->isImported || !inst->templateDecl || inst->templateDecl->isExtern || inst->templateDecl->isGpuOnly)
            continue;
        const ClassDecl& owner = *inst->templateDecl;
        b8 hasLoop = false;
        for(const MethodDecl* method : owner.methods){
            if(method && method->containsGpuFor()){
                hasLoop = true;
                break;
            }
        }
        if(!hasLoop)
            continue;
        emitGpuTemplateInOwnerNs(owner.cppNamespace, "NWB_ADHD_GPU_FOR_METHODS_", owner.name, inst->templateArgs, [&](){
            m_sourceEmitter.setActiveOwnerClassContext(&owner, inst->needsClassArena);
            m_sourceEmitter.setActiveTemplateContext(owner.templateParams, inst->templateArgs, inst->orderedFields);
            for(const MethodDecl* method : owner.methods){
                if(!method || method->isGpuOnly || !method->containsGpuFor())
                    continue;
                m_typeEmitter.emitCallableTemplateHeaderCpp(out, *method, false);
                out.append("inline ");
                m_typeEmitter.emitMethodSignature(out, &owner, *method, false, inst->needsClassArena, inst->templateArgs);
                if(method->isConstructor)
                    m_sourceEmitter.emitConstructorNotNullInitializers(out, inst->orderedFields, *method);
                out.append("{\r\n");
                m_sourceEmitter.emitMethodBodyBlock(out, *method, 1u);
                out.append("}\r\n");
            }
            m_sourceEmitter.setActiveTemplateContext({}, {}, {});
            m_sourceEmitter.setActiveOwnerClassContext(nullptr, false);
        });
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.postGpuWrapperConsts.data(), decls.postGpuWrapperConsts.size()));

    if(emitFreeFnPrototypesEarly){
        emitReadyDeferredFreeFns({}, {}, true, true);
        for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
            if(freeFnPrototypeEmitted[fnIdx] != 0u)
                continue;
            const MethodDecl* fn = unit.freeFunctions[fnIdx];
            if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly)
                continue;
            m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, false, false, true);
            freeFnPrototypeEmitted[fnIdx] = 1u;
        }
    }

    MVector<__hidden_adhd_header_emitter::CpuMaterialLoadRequest> cpuMaterialLoads(m_arena);
    __hidden_adhd_header_emitter::CollectCpuMaterialLoadRequests(unit, m_symbols, m_arena, cpuMaterialLoads);
    for(const __hidden_adhd_header_emitter::CpuMaterialLoadRequest& req : cpuMaterialLoads)
        __hidden_adhd_header_emitter::EmitCpuMaterialInterfaceLoadHelperCpp(out, m_typeEmitter, m_symbols, m_arena, req);

    for(const ClassDecl* classDecl : decls.sortedClasses){
        if(!classDecl || !classDecl->templateParams.empty() || classDecl->isGpuOnly)
            continue;
        for(const MethodDecl* method : classDecl->methods){
            if(!method || method->isImported || method->isExtern || method->isGpuOnly || !method->hasBody)
                continue;
            if(!ShouldDeferMethodBody(*method))
                continue;
            m_sourceEmitter.emitOutOfClassCallable(out, classDecl, *method, true, true, false);
        }
    }

    for(const ClassDecl* classDecl : unit.classes){
        if(!classDecl || !classDecl->isImported || classDecl->isExtern || classDecl->isGpuOnly)
            continue;
        for(const MethodDecl* method : classDecl->methods){
            if(!method || method->isImported || method->isExtern || method->isGpuOnly || !ShouldEmitCallableInHeader(classDecl, *method))
                continue;
            m_sourceEmitter.emitOutOfClassCallable(out, classDecl, *method, true, true, false);
        }
    }

    for(usize fnIdx = 0u; fnIdx < unit.freeFunctions.size(); ++fnIdx){
        const MethodDecl* fn = unit.freeFunctions[fnIdx];
        if(!fn || fn->isImported || fn->isExtern || fn->isGpuOnly)
            continue;
        const b8 emitInlineBody = ShouldEmitCallableInHeader(nullptr, *fn);
        const b8 hasPrototype = (freeFnPrototypeEmitted[fnIdx] != 0u);
        if(hasPrototype && !emitInlineBody)
            continue;
        m_sourceEmitter.emitOutOfClassCallable(out, nullptr, *fn, emitInlineBody, true, !hasPrototype);
    }

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->isGpuKernel || !fn->templateParams.empty() || !GpuPartitionAnalyzer::SupportsCpuKernelRun(*fn, m_symbols))
            continue;
        m_sourceEmitter.emitGpuKernelCpuRunnerImpl(out, *fn);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isImported || cls->isExtern || !cls->isGpuPipeline || !cls->templateParams.empty()
            || !GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*cls, m_symbols))
            continue;
        if(const MethodDecl* computeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*cls, "compute"))
            m_sourceEmitter.emitGpuKernelCpuRunnerImpl(out, *computeMethod, cls);
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel && inst->templateKernel
            && GpuPartitionAnalyzer::SupportsCpuKernelRun(*inst->concreteKernel, m_symbols, nullptr, inst->templateKernel->templateParams, inst->templateArgs)){
            emitGpuTemplateInOwnerNs(
                inst->templateKernel->cppNamespace,
                "NWB_ADHD_GPU_CPURUN_SPECIALIZATION_",
                inst->templateKernel->name,
                Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
                [&](){
                    const Span<const TemplateParamDecl> prevParams = m_sourceEmitter.activeTemplateParams();
                    const Span<const TypeArg> prevArgs = m_sourceEmitter.activeTemplateArgs();
                    const Span<const FieldDecl* const> prevOrderedFields = m_sourceEmitter.activeOrderedFields();
                    m_sourceEmitter.setActiveTemplateContext(inst->templateKernel->templateParams, inst->templateArgs, {});
                    m_sourceEmitter.emitGpuKernelCpuRunnerImpl(out, *inst->concreteKernel, nullptr, inst);
                    m_sourceEmitter.setActiveTemplateContext(prevParams, prevArgs, prevOrderedFields);
                }
            );
        }
        else if(inst->concretePipeline && inst->templatePipeline
            && GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(*inst->concretePipeline, m_symbols, nullptr, inst->templatePipeline->templateParams, inst->templateArgs)){
            if(const MethodDecl* computeMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(*inst->concretePipeline, "compute")){
                emitGpuTemplateInOwnerNs(
                    inst->templatePipeline->cppNamespace,
                    "NWB_ADHD_GPU_CPURUN_SPECIALIZATION_",
                    inst->templatePipeline->name,
                    Span<const TypeArg>(inst->templateArgs.data(), inst->templateArgs.size()),
                    [&](){
                        const Span<const TemplateParamDecl> prevParams = m_sourceEmitter.activeTemplateParams();
                        const Span<const TypeArg> prevArgs = m_sourceEmitter.activeTemplateArgs();
                        const Span<const FieldDecl* const> prevOrderedFields = m_sourceEmitter.activeOrderedFields();
                        m_sourceEmitter.setActiveTemplateContext(inst->templatePipeline->templateParams, inst->templateArgs, {});
                        m_sourceEmitter.emitGpuKernelCpuRunnerImpl(out, *computeMethod, inst->concretePipeline, inst);
                        m_sourceEmitter.setActiveTemplateContext(prevParams, prevArgs, prevOrderedFields);
                    }
                );
            }
        }
    }

    m_sourceEmitter.resetLineTrackingToGenerated(out);
    for(const StaticAssertion& assertion : unit.staticAssertions){
        out.append("static_assert(");
        m_sourceEmitter.emitExpr(out, *assertion.condition);
        if(assertion.message){
            out.append(", ");
            m_sourceEmitter.emitExpr(out, *assertion.message);
        }
        out.append(");\r\n");
    }

    if(!namespacePath.empty()){
        out.append("};\r\n\r\n\r\n");
    }

    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void HeaderEmitter::emitGpuKernelStruct(MString& out, const MethodDecl& kernel, const MStringView shaderVirtualPath, const GpuTemplateInstantiation* const gpuTemplateInst)const{
    const u8 dim = kernel.gpuKernelDim >= 1u && kernel.gpuKernelDim <= 3u ? kernel.gpuKernelDim : 1u;
    const MString shaderAssetName = !kernel.shaderCustomName.empty()
        ? MString(kernel.shaderCustomName.data(), kernel.shaderCustomName.size(), m_arena)
        : ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(shaderVirtualPath, kernel.name, m_arena);
    const usize paramsByteSize = GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(kernel, m_symbols);
    const b8 useSpill = (paramsByteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes);
    const Span<const TemplateParamDecl> tmplParams = (gpuTemplateInst && gpuTemplateInst->templateKernel)
        ? Span<const TemplateParamDecl>(gpuTemplateInst->templateKernel->templateParams.data(), gpuTemplateInst->templateKernel->templateParams.size())
        : Span<const TemplateParamDecl>{};
    const Span<const TypeArg> tmplArgs = gpuTemplateInst
        ? Span<const TypeArg>(gpuTemplateInst->templateArgs.data(), gpuTemplateInst->templateArgs.size())
        : Span<const TypeArg>{};
    const b8 supportsCpuRun = GpuPartitionAnalyzer::SupportsCpuKernelRun(kernel, m_symbols, nullptr, tmplParams, tmplArgs);

    const Span<const ShaderDefineAxis> kernelDefines(kernel.shaderDefines.data(), kernel.shaderDefines.size());
    if(gpuTemplateInst && gpuTemplateInst->templateKernel){
        out.append("template<>\r\nstruct ").append(gpuTemplateInst->templateKernel->name).append("GpuKernel");
        m_typeEmitter.emitTypeArgListCpp(out, gpuTemplateInst->templateArgs);
        out.append(" final");
        if(!kernelDefines.empty())
            out.append(" : public ").append(gpuTemplateInst->templateKernel->name).append("GpuKernelVariants");
        out.append("{\r\n");

        emitTemplateSpecializationBindings(out, tmplParams, tmplArgs, "public:\r\n");
    }
    else{
        out.append("struct ").append(kernel.name).append("GpuKernel final{\r\n");
    }

    out.append("    static constexpr const char* s_EntryName = \"").append(kernel.name).append("\";\r\n");
    out.append("    static constexpr ::Name s_ShaderAssetId = ::Name(\"").append(shaderAssetName).append("\");\r\n");
    __hidden_adhd_header_emitter::EmitThreadGroupSizeConstants(out, m_typeEmitter, "s_ThreadGroupSize", kernel.numThreads);
    out.append("    static constexpr ::u32 s_WaveSize = ");
    AppendUnsignedDecimal(out, kernel.hasWaveSize ? kernel.waveSize : 0u);
    out.append("u;\r\n");
    out.append("    static constexpr ::u32 s_Dimension = ");
    AppendUnsignedDecimal(out, dim);
    out.append("u;\r\n");
    out.append("    static constexpr ::u32 s_ParamsByteSize = ");
    AppendUnsignedDecimal(out, static_cast<u32>(paramsByteSize));
    out.append("u;\r\n");
    out.append("    static constexpr ::b8 s_UsesParamSpill = ").append(useSpill ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_SupportsCpuRun = ").append(supportsCpuRun ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasDefaultCpuThreshold = ").append(kernel.hasGpuCpuThreshold ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::u64 s_DefaultCpuThreshold = ");
    if(kernel.hasGpuCpuThreshold && kernel.gpuCpuThresholdExpr){
        out.append("static_cast<::u64>(");
        m_typeEmitter.emitConstantExprCpp(out, *kernel.gpuCpuThresholdExpr);
        out.append(");\r\n");
    }
    else{
        out.append("0ull;\r\n");
    }
    out.append("    static constexpr ::b8 s_DefaultCpuThresholdParallel = ").append((kernel.hasGpuCpuThreshold && kernel.gpuCpuThresholdParallel) ? "true" : "false").append(";\r\n");
    b8 kernelHasSpecConsts = false;
    __hidden_adhd_header_emitter::EmitGpuSpecConstantsBlockCpp(out, m_typeEmitter, m_symbols, &kernel, nullptr, m_arena, &kernelHasSpecConsts);

    MVector<__hidden_adhd_header_emitter::GpuParamView> paramViews(m_arena);
    paramViews.reserve(kernel.params.size());
    for(const ParamDecl& p : kernel.params)
        paramViews.push_back(__hidden_adhd_header_emitter::GpuParamView{ p.mode, p.type, p.name });
    u32 resourceCount = 0u;
    __hidden_adhd_header_emitter::EmitGpuResourceMetadataAndCollect(
        out,
        m_typeEmitter,
        m_symbols,
        Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
        m_arena,
        resourceCount
    );

    MVector<MString> variantEnumNames(m_arena);
    if(gpuTemplateInst){
        MVector<PreparedVariantAxisInfo> preparedAxes(m_arena);
        ShaderMetadataExtractor::CollectPreparedVariantAxes(kernelDefines, m_arena, preparedAxes);
        variantEnumNames.reserve(preparedAxes.size());
        for(PreparedVariantAxisInfo& axis : preparedAxes)
            variantEnumNames.push_back(Move(axis.enumName));
    }
    else{
        ShaderMetadataExtractor::EmitVariantEnumsAndSelectorCpp(out, kernelDefines, m_arena, &variantEnumNames);
    }

    out.append("    struct Params final{\r\n");
    out.append("        ::u32 __adhd_count_x = 0u;\r\n");
    if(dim >= 2u)
        out.append("        ::u32 __adhd_count_y = 0u;\r\n");
    if(dim >= 3u)
        out.append("        ::u32 __adhd_count_z = 0u;\r\n");
    for(const ParamDecl& p : kernel.params)
        __hidden_adhd_header_emitter::EmitGpuPushConstantFieldCpp(out, m_typeEmitter, m_symbols, p.type, p.name);
    out.append("    };\r\n");
    out.append("    static_assert(sizeof(Params) == s_ParamsByteSize, \"ADHD GPU Params layout diverged from Slang ScalarDataLayout\");\r\n\r\n");

    const auto emitParamTail = [&](const b8 withTypes, const b8 leadingComma){
        for(usize pi = 0u; pi < kernel.params.size(); ++pi){
            const ParamDecl& p = kernel.params[pi];
            if(leadingComma || pi > 0u)
                out.append(", ");
            if(withTypes && p.type){
                m_typeEmitter.emitParamTypeCpp(out, ParamPassingMode::In, *p.type, true, false);
                out.push_back(' ');
            }
            out.append(p.name.data(), p.name.size());
        }
    };

    const auto emitPackSignatureArgs = [&](const b8 withTypes){
        out.append(withTypes ? "const ::u32 countX" : "countX");
        if(dim >= 2u)
            out.append(withTypes ? ", const ::u32 countY" : ", countY");
        if(dim >= 3u)
            out.append(withTypes ? ", const ::u32 countZ" : ", countZ");
        emitParamTail(withTypes, true);
    };

    out.append("    [[nodiscard]] static Params Pack(");
    emitPackSignatureArgs(true);
    out.append(")noexcept{\r\n");
    out.append("        Params __adhd_params{};\r\n");
    out.append("        __adhd_params.__adhd_count_x = countX;\r\n");
    if(dim >= 2u)
        out.append("        __adhd_params.__adhd_count_y = countY;\r\n");
    if(dim >= 3u)
        out.append("        __adhd_params.__adhd_count_z = countZ;\r\n");
    for(const ParamDecl& p : kernel.params)
        __hidden_adhd_header_emitter::EmitGpuPushConstantPackStmtCpp(out, m_symbols, p.type, p.name);
    out.append("        return __adhd_params;\r\n");
    out.append("    }\r\n\r\n");

    const auto emitDeclareKernelResources = [&](){
        __hidden_adhd_header_emitter::EmitGpuDeclareKernelResourcesCall(
            out,
            m_symbols,
            Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
            resourceCount,
            m_arena
        );
    };
    const auto emitWildcardPackAndBind = [&](){
        emitDeclareKernelResources();
        __hidden_adhd_header_emitter::EmitGpuBindKernelCallCpp(out, "s_ShaderAssetId", "variantName", "s_WaveSize");
        __hidden_adhd_header_emitter::EmitGpuBailIfBindFailedCpp(out);
        out.append("        const Params __adhd_params = Pack(0xffffffffu");
        if(dim >= 2u) out.append(", 0xffffffffu");
        if(dim >= 3u) out.append(", 0xffffffffu");
        emitParamTail(false, true);
        out.append(");\r\n");
        __hidden_adhd_header_emitter::EmitGpuBindPushConstantsCall(out);
    };
    const b8 isSyntheticGpuFor = kernel.isGpuForKernel;
    const auto emitKernelDefaultAndTypedOverloads = [&](
        const MStringView extraTemplateParams,
        const MStringView fnName,
        const MStringView variantFnName,
        const auto& emitArgsFn
    ){
        out.append("\r\n");
        __hidden_adhd_header_emitter::EmitGpuLaunchWrapperFamilyCpp(
            out,
            extraTemplateParams,
            "CommandListT",
            "cmd",
            "::b8",
            fnName,
            variantFnName,
            Span<const MString>(variantEnumNames.data(), variantEnumNames.size()),
            kernelHasSpecConsts,
            [&](){ emitArgsFn(true); },
            [&](){ emitArgsFn(false); }
        );
    };
    const auto emitKernelGraphOverloads = [&](
        const MStringView extraTemplateParams,
        const MStringView variantFnName,
        const MStringView fnName,
        const b8 isIndirect,
        const auto& emitArgsFn,
        const auto& emitLeadForwardArgsFn
    ){
        if(!isSyntheticGpuFor)
            out.append("\r\nprivate:\r\n");
        else
            out.append("\r\n");
        out.append("    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
        out.append("    static auto Graph").append(variantFnName).append("(GraphPassT& pass, const ::StringView variantName, ");
        emitArgsFn(true);
        if(isIndirect){
            out.append("){\r\n        return pass.submitWithIndirect(CollectResources(");
            __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
                out,
                m_symbols,
                Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
                m_arena
            );
            out.append("), __adhd_indirectBuffer, variantName, [=](auto& __adhd_cmd, const ::StringView __adhd_variant, const auto& __adhd_indirect){\r\n");
        }
        else{
            out.append("){\r\n        return pass.submit(CollectResources(");
            __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
                out,
                m_symbols,
                Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
                m_arena
            );
            out.append("), variantName, [=](auto& __adhd_cmd, const ::StringView __adhd_variant){\r\n");
        }
        out.append("            ").append(variantFnName).append("(__adhd_cmd, __adhd_variant, ");
        emitLeadForwardArgsFn();
        for(const ParamDecl& p : kernel.params){
            out.append(", ");
            out.append(p.name.data(), p.name.size());
        }
        out.append(");\r\n        });\r\n    }\r\n");

        if(!isSyntheticGpuFor)
            out.append("\r\npublic:\r\n");
        else
            out.append("\r\n");
        MString graphFnName(m_arena);
        graphFnName.append("Graph").append(fnName);
        MString graphVariantFnName(m_arena);
        graphVariantFnName.append("Graph").append(variantFnName);
        __hidden_adhd_header_emitter::EmitGpuLaunchWrapperFamilyCpp(
            out,
            extraTemplateParams,
            "GraphPassT",
            "pass",
            "auto",
            MStringView(graphFnName.data(), graphFnName.size()),
            MStringView(graphVariantFnName.data(), graphVariantFnName.size()),
            Span<const MString>(variantEnumNames.data(), variantEnumNames.size()),
            kernelHasSpecConsts,
            [&](){ emitArgsFn(true); },
            [&](){ emitArgsFn(false); }
        );
    };

    if(!isSyntheticGpuFor)
        out.append("private:\r\n");
    out.append("    template<typename CommandListT>\r\n");
    out.append("    static ::b8 DispatchVariant(CommandListT& cmd, const ::StringView variantName, ");
    emitPackSignatureArgs(true);
    out.append("){\r\n");
    out.append("        if(countX == 0u");
    if(dim >= 2u)
        out.append(" || countY == 0u");
    if(dim >= 3u)
        out.append(" || countZ == 0u");
    out.append(")\r\n            return true;\r\n");
    emitDeclareKernelResources();
    __hidden_adhd_header_emitter::EmitGpuBindKernelCallCpp(out, "s_ShaderAssetId", "variantName", "s_WaveSize");
    __hidden_adhd_header_emitter::EmitGpuBailIfBindFailedCpp(out);
    out.append("        const Params __adhd_params = Pack(");
    emitPackSignatureArgs(false);
    out.append(");\r\n");
    __hidden_adhd_header_emitter::EmitGpuBindPushConstantsCall(out);
    out.append("        const ::u32 groupX = ::DivideUp(countX, s_ThreadGroupSizeX);\r\n");
    out.append(dim >= 2u
        ? "        const ::u32 groupY = ::DivideUp(countY, s_ThreadGroupSizeY);\r\n"
        : "        constexpr ::u32 groupY = 1u;\r\n");
    out.append(dim >= 3u
        ? "        const ::u32 groupZ = ::DivideUp(countZ, s_ThreadGroupSizeZ);\r\n"
        : "        constexpr ::u32 groupZ = 1u;\r\n");
    out.append("        cmd.dispatch(groupX, groupY, groupZ);\r\n");
    __hidden_adhd_header_emitter::EmitGpuReturnLaunchStatusCpp(out);
    out.append("    }\r\n");
    if(!isSyntheticGpuFor)
        out.append("public:\r\n");
    emitKernelDefaultAndTypedOverloads({}, "Dispatch", "DispatchVariant", emitPackSignatureArgs);
    emitKernelGraphOverloads({}, "DispatchVariant", "Dispatch", false, emitPackSignatureArgs, [&](){
        out.append("countX");
        if(dim >= 2u) out.append(", countY");
        if(dim >= 3u) out.append(", countZ");
    });

    const auto emitIndirectArgs = [&](const b8 withTypes){
        out.append(withTypes ? "const IndirectBufferT& __adhd_indirectBuffer, const ::u32 byteOffset" : "__adhd_indirectBuffer, byteOffset");
        emitParamTail(withTypes, true);
    };
    if(!isSyntheticGpuFor)
        out.append("\r\nprivate:\r\n");
    else
        out.append("\r\n");
    out.append("    template<typename CommandListT, typename IndirectBufferT>\r\n");
    out.append("    static ::b8 DispatchIndirectVariant(CommandListT& cmd, const ::StringView variantName, ");
    emitIndirectArgs(true);
    out.append("){\r\n");
    out.append("        const auto __adhd_indirect = cmd.declareKernelResourcesWithIndirect(CollectResources(");
    __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
        out,
        m_symbols,
        Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
        m_arena
    );
    out.append("), __adhd_indirectBuffer);\r\n");
    __hidden_adhd_header_emitter::EmitGpuBindKernelCallCpp(out, "s_ShaderAssetId", "variantName", "s_WaveSize");
    __hidden_adhd_header_emitter::EmitGpuBailIfBindFailedCpp(out);
    out.append("        const Params __adhd_params = Pack(0xffffffffu");
    if(dim >= 2u) out.append(", 0xffffffffu");
    if(dim >= 3u) out.append(", 0xffffffffu");
    emitParamTail(false, true);
    out.append(");\r\n");
    __hidden_adhd_header_emitter::EmitGpuBindPushConstantsCall(out);
    out.append("        cmd.dispatchIndirect(__adhd_indirect, byteOffset);\r\n");
    __hidden_adhd_header_emitter::EmitGpuReturnLaunchStatusCpp(out);
    out.append("    }\r\n");
    if(!isSyntheticGpuFor)
        out.append("public:\r\n");
    emitKernelDefaultAndTypedOverloads(", typename IndirectBufferT", "DispatchIndirect", "DispatchIndirectVariant", emitIndirectArgs);
    emitKernelGraphOverloads(", typename IndirectBufferT", "DispatchIndirectVariant", "DispatchIndirect", true, emitIndirectArgs, [&](){
        out.append("__adhd_indirect, byteOffset");
    });

    const auto emitGroupArgs = [&](const b8 withTypes){
        out.append(withTypes ? "const ::u32 groupX" : "groupX");
        if(dim >= 2u)
            out.append(withTypes ? ", const ::u32 groupY" : ", groupY");
        if(dim >= 3u)
            out.append(withTypes ? ", const ::u32 groupZ" : ", groupZ");
        emitParamTail(withTypes, true);
    };
    if(!isSyntheticGpuFor)
        out.append("\r\nprivate:\r\n");
    else
        out.append("\r\n");
    out.append("    template<typename CommandListT>\r\n");
    out.append("    static ::b8 DispatchGroupsVariant(CommandListT& cmd, const ::StringView variantName, ");
    emitGroupArgs(true);
    out.append("){\r\n");
    out.append("        if(groupX == 0u");
    if(dim >= 2u)
        out.append(" || groupY == 0u");
    if(dim >= 3u)
        out.append(" || groupZ == 0u");
    out.append(")\r\n            return true;\r\n");
    emitWildcardPackAndBind();
    out.append("        cmd.dispatch(groupX, ");
    out.append(dim >= 2u ? "groupY, " : "1u, ");
    out.append(dim >= 3u ? "groupZ);\r\n" : "1u);\r\n");
    __hidden_adhd_header_emitter::EmitGpuReturnLaunchStatusCpp(out);
    out.append("    }\r\n");
    if(!isSyntheticGpuFor)
        out.append("public:\r\n");
    emitKernelDefaultAndTypedOverloads({}, "DispatchGroups", "DispatchGroupsVariant", emitGroupArgs);
    emitKernelGraphOverloads({}, "DispatchGroupsVariant", "DispatchGroups", false, emitGroupArgs, [&](){
        out.append("groupX");
        if(dim >= 2u) out.append(", groupY");
        if(dim >= 3u) out.append(", groupZ");
    });

    if(supportsCpuRun){
        out.append("\r\n");
        const Span<const TemplateParamDecl> prevParams = m_sourceEmitter.activeTemplateParams();
        const Span<const TypeArg> prevArgs = m_sourceEmitter.activeTemplateArgs();
        const Span<const FieldDecl* const> prevOrderedFields = m_sourceEmitter.activeOrderedFields();
        if(gpuTemplateInst && gpuTemplateInst->templateKernel)
            m_sourceEmitter.setActiveTemplateContext(gpuTemplateInst->templateKernel->templateParams, gpuTemplateInst->templateArgs, {});
        m_sourceEmitter.emitGpuKernelCpuRunnerSignature(out, kernel, SourceEmitter::CpuRunnerEmitKind::DeclRunCpu, nullptr, gpuTemplateInst);
        m_sourceEmitter.setActiveTemplateContext(prevParams, prevArgs, prevOrderedFields);
    }
    out.append("};\r\n\r\n");
}

void HeaderEmitter::emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline, const MStringView shaderVirtualPath, const GpuTemplateInstantiation* const gpuTemplateInst, const Span<const ClassTemplateInstantiation* const> classInstantiations)const{
    const Span<const TemplateParamDecl> pipeTmplParams = (gpuTemplateInst && gpuTemplateInst->templatePipeline)
        ? Span<const TemplateParamDecl>(gpuTemplateInst->templatePipeline->templateParams.data(), gpuTemplateInst->templatePipeline->templateParams.size())
        : Span<const TemplateParamDecl>{};
    const Span<const TypeArg> pipeTmplArgs = gpuTemplateInst
        ? Span<const TypeArg>(gpuTemplateInst->templateArgs.data(), gpuTemplateInst->templateArgs.size())
        : Span<const TypeArg>{};
    if(gpuTemplateInst && gpuTemplateInst->templatePipeline){
        MVector<ShaderDefineAxis> unionDefines(m_arena);
        ShaderMetadataExtractor::CollectPipelineUnionDefines(pipeline, unionDefines);
        out.append("template<>\r\nstruct ").append(gpuTemplateInst->templatePipeline->name);
        m_typeEmitter.emitTypeArgListCpp(out, gpuTemplateInst->templateArgs);
        out.append(" final");
        if(!unionDefines.empty())
            out.append(" : public ").append(gpuTemplateInst->templatePipeline->name).append("Variants");
        out.append("{\r\n");
        out.append("    using SelfT = ").append(gpuTemplateInst->templatePipeline->name).append(";\r\n");

        emitTemplateSpecializationBindings(out, pipeTmplParams, pipeTmplArgs, "public:\r\n");
    }
    else{
        out.append("struct ").append(pipeline.name).append(" final{\r\n");
        out.append("    using SelfT = ").append(pipeline.name).append(";\r\n");
    }

    b8 hasVertexStage = false;
    b8 hasHullStage = false;
    b8 hasDomainStage = false;
    b8 hasGeometryStage = false;
    b8 hasFragmentStage = false;
    b8 hasMeshStage = false;
    b8 hasAmplificationStage = false;
    b8 hasComputeStage = false;
    b8 hasRayGenerationStage = false;
    b8 hasClosestHitStage = false;
    b8 hasAnyHitStage = false;
    b8 hasMissStage = false;
    b8 hasIntersectionStage = false;
    b8 hasCallableStage = false;
    const MethodDecl* computeStageMethod = nullptr;

    const auto markPipelineStageFlag = [&](const MStringView stageName)noexcept -> void{
        if(stageName == "vertex") hasVertexStage = true;
        else if(stageName == "hull") hasHullStage = true;
        else if(stageName == "domain") hasDomainStage = true;
        else if(stageName == "geometry") hasGeometryStage = true;
        else if(stageName == "fragment") hasFragmentStage = true;
        else if(stageName == "mesh") hasMeshStage = true;
        else if(stageName == "amplification") hasAmplificationStage = true;
        else if(stageName == "raygeneration") hasRayGenerationStage = true;
        else if(stageName == "closesthit") hasClosestHitStage = true;
        else if(stageName == "anyhit") hasAnyHitStage = true;
        else if(stageName == "miss") hasMissStage = true;
        else if(stageName == "intersection") hasIntersectionStage = true;
        else if(stageName == "callable") hasCallableStage = true;
    };

    struct EmittedPipelineStageMeta final{
        MStringView methodName;
        MStringView effStage;
        MString capName;
        MString entryName;
        MString assetName;
        u32 waveSize = 0u;
    };
    MVector<EmittedPipelineStageMeta> emittedStages(m_arena);
    const auto hasNamedMethod = [&](const MStringView methodName)noexcept -> b8{
        for(const EmittedPipelineStageMeta& s : emittedStages){
            if(s.methodName == methodName)
                return true;
        }
        return false;
    };
    const auto findStageMeta = [&](const MStringView methodName, const MStringView fallbackEffStage)noexcept -> const EmittedPipelineStageMeta*{
        if(!methodName.empty()){
            for(const EmittedPipelineStageMeta& s : emittedStages){
                if(s.methodName == methodName)
                    return &s;
            }
        }
        if(!fallbackEffStage.empty()){
            for(const EmittedPipelineStageMeta& s : emittedStages){
                if(s.effStage == fallbackEffStage)
                    return &s;
            }
        }
        return nullptr;
    };

    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;
        const MStringView effStage = GpuPartitionAnalyzer::EffectivePipelineStageName(*method);
        if(method->name == "compute"){ hasComputeStage = true; computeStageMethod = method; }
        else markPipelineStageFlag(effStage);

        MString entryName(m_arena);
        entryName.append(pipeline.name.data(), pipeline.name.size());
        entryName.push_back('_');
        entryName.append(method->name.data(), method->name.size());
        MString assetName(m_arena);
        if(!method->shaderCustomName.empty()){
            assetName.assign(method->shaderCustomName.data(), method->shaderCustomName.size());
        }
        else{
            assetName = ShaderMetadataExtractor::ComputeDefaultVirtualShaderName(
                shaderVirtualPath,
                MStringView(entryName.data(), entryName.size()),
                m_arena
            );
        }

        MString capName(m_arena);
        ShaderMetadataExtractor::AppendCapitalizedStageName(capName, method->name);
        const u32 waveSize = method->hasWaveSize ? method->waveSize : 0u;
        out.append("    static constexpr const char* s_").append(capName).append("EntryName = \"").append(entryName).append("\";\r\n");
        out.append("    static constexpr ::Name s_").append(capName).append("ShaderAssetId = ::Name(\"").append(assetName).append("\");\r\n");
        out.append("    static constexpr ::u32 s_").append(capName).append("WaveSize = ");
        AppendUnsignedDecimal(out, waveSize);
        out.append("u;\r\n");
        for(const ParamDecl& p : method->params){
            if(p.isShaderRecord && p.type){
                out.append("    using ").append(capName).append("Record = ");
                m_typeEmitter.emitTypeCpp(out, *p.type);
                out.append(";\r\n");
                break;
            }
        }

        emittedStages.push_back(EmittedPipelineStageMeta{
            method->name,
            effStage,
            Move(capName),
            Move(entryName),
            Move(assetName),
            waveSize
        });
    }

    for(const ClassDecl::GpuPipelineStageBorrow& borrow : pipeline.borrowedStages){
        if(!borrow.resolvedTarget || borrow.resolvedStageName.empty())
            continue;
        if(borrow.resolvedStageName == "compute"){
            hasComputeStage = true;
            computeStageMethod = borrow.resolvedMethod;
        }
        else{
            markPipelineStageFlag(borrow.resolvedStageName);
        }
        MString qualTarget(m_arena);
        m_typeEmitter.appendQualifiedName(qualTarget, borrow.resolvedTarget->cppNamespace, borrow.resolvedTarget->name);
        MString capName(m_arena);
        ShaderMetadataExtractor::AppendCapitalizedStageName(capName, borrow.resolvedStageName);
        out.append("    static constexpr const char* s_").append(capName).append("EntryName = ").append(qualTarget).append("::s_").append(capName).append("EntryName;\r\n");
        out.append("    static constexpr ::Name s_").append(capName).append("ShaderAssetId = ").append(qualTarget).append("::s_").append(capName).append("ShaderAssetId;\r\n");
        out.append("    static constexpr ::u32 s_").append(capName).append("WaveSize = ").append(qualTarget).append("::s_").append(capName).append("WaveSize;\r\n");
    }

    out.append("    static constexpr ::b8 s_HasVertexStage = ").append(hasVertexStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasHullStage = ").append(hasHullStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasDomainStage = ").append(hasDomainStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasGeometryStage = ").append(hasGeometryStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasFragmentStage = ").append(hasFragmentStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasMeshStage = ").append(hasMeshStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasAmplificationStage = ").append(hasAmplificationStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasComputeStage = ").append(hasComputeStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasRayGenerationStage = ").append(hasRayGenerationStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasClosestHitStage = ").append(hasClosestHitStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasAnyHitStage = ").append(hasAnyHitStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasMissStage = ").append(hasMissStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasIntersectionStage = ").append(hasIntersectionStage ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasCallableStage = ").append(hasCallableStage ? "true" : "false").append(";\r\n");
    if(!hasVertexStage) out.append("    static constexpr ::Name s_VertexShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_VertexWaveSize = 0u;\r\n");
    if(!hasHullStage) out.append("    static constexpr ::Name s_HullShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_HullWaveSize = 0u;\r\n");
    if(!hasDomainStage) out.append("    static constexpr ::Name s_DomainShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_DomainWaveSize = 0u;\r\n");
    if(!hasGeometryStage) out.append("    static constexpr ::Name s_GeometryShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_GeometryWaveSize = 0u;\r\n");
    if(!hasFragmentStage) out.append("    static constexpr ::Name s_FragmentShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_FragmentWaveSize = 0u;\r\n");
    if(!hasAmplificationStage) out.append("    static constexpr ::Name s_AmplificationShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_AmplificationWaveSize = 0u;\r\n");
    if(!hasMeshStage) out.append("    static constexpr ::Name s_MeshShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_MeshWaveSize = 0u;\r\n");
    if(!hasComputeStage) out.append("    static constexpr ::u32 s_ComputeWaveSize = 0u;\r\n");
    if(!hasRayGenerationStage) out.append("    static constexpr ::Name s_RaygenerationShaderAssetId = ::Name();\r\n    static constexpr ::u32 s_RaygenerationWaveSize = 0u;\r\n");
    const auto emitRtCanonicalFallback = [&](const b8 hasStage, const MStringView canonicalMethodName, const MStringView canonicalCap){
        if(!hasStage){
            out.append("    static constexpr ::Name s_").append(canonicalCap).append("ShaderAssetId = ::Name();\r\n");
            out.append("    static constexpr ::u32 s_").append(canonicalCap).append("WaveSize = 0u;\r\n");
        }
        else if(!hasNamedMethod(canonicalMethodName)){
            if(const EmittedPipelineStageMeta* firstMeta = findStageMeta({}, canonicalMethodName)){
                out.append("    static constexpr ::Name s_").append(canonicalCap).append("ShaderAssetId = s_").append(firstMeta->capName).append("ShaderAssetId;\r\n");
                out.append("    static constexpr ::u32 s_").append(canonicalCap).append("WaveSize = s_").append(firstMeta->capName).append("WaveSize;\r\n");
            }
        }
    };
    emitRtCanonicalFallback(hasMissStage, "miss", "Miss");
    emitRtCanonicalFallback(hasClosestHitStage, "closesthit", "Closesthit");
    emitRtCanonicalFallback(hasAnyHitStage, "anyhit", "Anyhit");
    emitRtCanonicalFallback(hasIntersectionStage, "intersection", "Intersection");
    emitRtCanonicalFallback(hasCallableStage, "callable", "Callable");
    const b8 supportsComputeCpuRun = hasComputeStage && computeStageMethod && GpuPartitionAnalyzer::SupportsCpuPipelineComputeRun(pipeline, m_symbols, nullptr, pipeTmplParams, pipeTmplArgs);
    if(hasComputeStage)
        out.append("    static constexpr ::b8 s_SupportsCpuRun = ").append(supportsComputeCpuRun ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::b8 s_HasDefaultCpuThreshold = ").append(pipeline.hasGpuCpuThreshold ? "true" : "false").append(";\r\n");
    out.append("    static constexpr ::u64 s_DefaultCpuThreshold = ");
    if(pipeline.hasGpuCpuThreshold && pipeline.gpuCpuThresholdExpr){
        out.append("static_cast<::u64>(");
        m_typeEmitter.emitConstantExprCpp(out, *pipeline.gpuCpuThresholdExpr);
        out.append(");\r\n");
    }
    else{
        out.append("0ull;\r\n");
    }
    out.append("    static constexpr ::b8 s_DefaultCpuThresholdParallel = ").append((pipeline.hasGpuCpuThreshold && pipeline.gpuCpuThresholdParallel) ? "true" : "false").append(";\r\n");
    const u8 computeDim = computeStageMethod ? GpuPartitionAnalyzer::ComputeThreadgroupDim(*computeStageMethod) : 1u;
    if(computeStageMethod){
        __hidden_adhd_header_emitter::EmitThreadGroupSizeConstants(out, m_typeEmitter, "s_ComputeThreadGroupSize", computeStageMethod->numThreads);
        out.append("    static constexpr ::u32 s_ComputeDimension = ");
        AppendUnsignedDecimal(out, computeDim);
        out.append("u;\r\n");
    }

    MVector<GpuPipelineMergedParam> mergedParams(m_arena);
    GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(pipeline, m_symbols, mergedParams);

    GpuPipelineParamLayout layout;
    const usize paramsByteSize = GpuPartitionAnalyzer::ComputeGpuPipelineParamLayout(mergedParams, m_symbols, layout) ? layout.byteSize : GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes + 1u;
    const b8 useSpill = !mergedParams.empty() && (paramsByteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes);
    out.append("    static constexpr ::u32 s_ParamsByteSize = ");
    AppendUnsignedDecimal(out, static_cast<u32>(paramsByteSize));
    out.append("u;\r\n");
    out.append("    static constexpr ::b8 s_UsesParamSpill = ").append(useSpill ? "true" : "false").append(";\r\n");
    b8 pipeHasSpecConsts = false;
    __hidden_adhd_header_emitter::EmitGpuSpecConstantsBlockCpp(out, m_typeEmitter, m_symbols, nullptr, &pipeline, m_arena, &pipeHasSpecConsts);

    MVector<__hidden_adhd_header_emitter::GpuParamView> paramViews(m_arena);
    paramViews.reserve(mergedParams.size());
    for(const GpuPipelineMergedParam& mp : mergedParams)
        paramViews.push_back(__hidden_adhd_header_emitter::GpuParamView{ mp.mode, mp.type, mp.name });
    u32 resourceCount = 0u;
    __hidden_adhd_header_emitter::EmitGpuResourceMetadataAndCollect(
        out,
        m_typeEmitter,
        m_symbols,
        Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
        m_arena,
        resourceCount
    );

    MVector<MString> pipeVariantEnums(m_arena);
    if(gpuTemplateInst){
        MVector<PreparedVariantAxisInfo> preparedAxes(m_arena);
        ShaderMetadataExtractor::CollectPipelinePreparedVariantAxes(pipeline, m_arena, preparedAxes);
        pipeVariantEnums.reserve(preparedAxes.size());
        for(PreparedVariantAxisInfo& axis : preparedAxes)
            pipeVariantEnums.push_back(Move(axis.enumName));
    }
    else{
        ShaderMetadataExtractor::EmitPipelineVariantEnumsAndSelectorsCpp(out, pipeline, m_arena, &pipeVariantEnums);
    }

    struct VertAttrEntry final{
        MStringView semantic;
        MStringView rhiFormat;
        usize resolvedOffset = 0u;
        u32 elementStride = 0u;
        u32 bufferIndex = 0u;
        b8 hasExplicitBufferIndex = false;
        b8 isInstanced = false;
    };
    MVector<VertAttrEntry> vertAttrs(m_arena);
    usize vertTotalSize = 0u;
    if(const ClassDecl* vertCls = GpuPartitionAnalyzer::FindGpuPipelineVertexInputClass(pipeline, m_symbols)){
        const ClassTemplateInstantiation* vertInst = nullptr;
        if(!vertCls->templateParams.empty()){
            const MethodDecl* vsMethod = GpuPartitionAnalyzer::FindGpuPipelineStageMethod(pipeline, "vertex");
            const TypeRef* vsInType = (vsMethod && !vsMethod->params.empty() && vsMethod->params[0].type)
                ? m_symbols.unwrapTypeAlias(vsMethod->params[0].type)
                : nullptr;
            if(vsInType && !vsInType->templateArgs.empty()){
                const TypeComparator comparator(m_symbols);
                for(const ClassTemplateInstantiation* ci : classInstantiations){
                    if(ci && ci->templateDecl == vertCls && comparator.areTemplateArgListsEqual(ci->templateArgs, vsInType->templateArgs)){
                        vertInst = ci;
                        break;
                    }
                }
            }
        }
        vertTotalSize = vertInst ? vertInst->totalSize : vertCls->totalSize;
        const Span<const FieldDecl* const> vertFields = vertInst
            ? Span<const FieldDecl* const>(vertInst->orderedFields.data(), vertInst->orderedFields.size())
            : (vertCls->orderedFields.empty()
                ? Span<const FieldDecl* const>(vertCls->fields.data(), vertCls->fields.size())
                : Span<const FieldDecl* const>(vertCls->orderedFields.data(), vertCls->orderedFields.size()));
        b8 hasExplicitVertexLayout = false;
        for(const FieldDecl* f : vertFields){
            if(f && !f->isStatic && (!f->vertexFormat.empty() || f->hasVertexBufferIndex || f->isVertexInstanced)){
                hasExplicitVertexLayout = true;
                break;
            }
        }
        u32 streamOffsets[s_MaxGpuVertexStreams] = {};
        b8 allValid = true;
        for(const FieldDecl* f : vertFields){
            if(!f || f->isStatic)
                continue;
            const TypeRef* fSubType = (f->type && vertInst && !vertCls->templateParams.empty())
                ? m_symbols.substituteTypeParams(*f->type, vertCls->templateParams, vertInst->templateArgs)
                : f->type;
            const TypeRef* fUnwrapped = fSubType ? m_symbols.unwrapTypeAlias(fSubType) : nullptr;
            const MStringView fBase = fUnwrapped ? m_symbols.resolveBaseTypeName(fUnwrapped->name) : (fSubType ? m_symbols.resolveBaseTypeName(fSubType->name) : MStringView{});
            const MStringView fmt = !f->vertexFormat.empty()
                ? f->vertexFormat
                : BuiltinTypeSemantics::TryMapAdhdVertexTypeToRhiFormat(fBase);
            u32 fieldBytes = 0u;
            if(fmt.empty() || (hasExplicitVertexLayout && !BuiltinTypeSemantics::TryGetRhiVertexFormatByteSize(fmt, fieldBytes))){
                allValid = false;
                break;
            }
            const MStringView semanticName = f->shaderSemantic.empty() ? f->name : f->shaderSemantic;
            const u32 streamIdx = f->hasVertexBufferIndex ? f->vertexBufferIndex : 0u;
            usize offsetVal = f->resolvedOffset;
            if(hasExplicitVertexLayout){
                offsetVal = static_cast<usize>(streamOffsets[streamIdx]);
                streamOffsets[streamIdx] += fieldBytes;
            }
            vertAttrs.push_back(VertAttrEntry{ semanticName, fmt, offsetVal, static_cast<u32>(vertTotalSize), streamIdx, f->hasVertexBufferIndex, f->isVertexInstanced });
        }
        if(!allValid){
            vertAttrs.clear();
        }
        else if(hasExplicitVertexLayout && !vertAttrs.empty()){
            for(VertAttrEntry& entry : vertAttrs)
                entry.elementStride = streamOffsets[entry.bufferIndex];
            vertTotalSize = streamOffsets[vertAttrs[0].bufferIndex];
        }
    }

    if(!vertAttrs.empty()){
        out.append("    static constexpr ::u32 s_VertexAttributeCount = ");
        AppendUnsignedDecimal(out, static_cast<u32>(vertAttrs.size()));
        out.append("u;\r\n");
        out.append("    static constexpr ::u32 s_VertexStride = ");
        AppendUnsignedDecimal(out, static_cast<u32>(vertTotalSize));
        out.append("u;\r\n");
        out.append("    struct VertexAttributeInfo final{\r\n");
        out.append("        const char* semantic;\r\n");
        out.append("        ::u32 offset;\r\n");
        out.append("        ::u32 stride;\r\n");
        out.append("        ::u32 bufferIndex;\r\n");
        out.append("        ::b8 hasExplicitBufferIndex;\r\n");
        out.append("        ::b8 isInstanced;\r\n");
        out.append("    };\r\n");
        out.append("    static constexpr VertexAttributeInfo s_VertexAttributes[s_VertexAttributeCount] = {\r\n");
        for(usize ai = 0u; ai < vertAttrs.size(); ++ai){
            out.append("        VertexAttributeInfo{ \"").append(vertAttrs[ai].semantic).append("\", ");
            AppendUnsignedDecimal(out, static_cast<u32>(vertAttrs[ai].resolvedOffset));
            out.append("u, ");
            AppendUnsignedDecimal(out, vertAttrs[ai].elementStride);
            out.append("u, ");
            AppendUnsignedDecimal(out, vertAttrs[ai].bufferIndex);
            out.append("u, ");
            out.append(vertAttrs[ai].hasExplicitBufferIndex ? "true" : "false");
            out.append(", ");
            out.append(vertAttrs[ai].isInstanced ? "true" : "false");
            out.append(" }");
            if(ai + 1u < vertAttrs.size())
                out.push_back(',');
            out.append("\r\n");
        }
        out.append("    };\r\n");
        out.append("    template<typename VertexAttributeDescT, typename FormatEnumT>\r\n");
        out.append("    [[nodiscard]] static ::Array<VertexAttributeDescT, s_VertexAttributeCount> BuildVertexAttributes(const ::u32 bufferIndex = 0u)noexcept{\r\n");
        out.append("        ::Array<VertexAttributeDescT, s_VertexAttributeCount> result{};\r\n");
        for(usize ai = 0u; ai < vertAttrs.size(); ++ai){
            out.append("        result[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].setFormat(FormatEnumT::").append(vertAttrs[ai].rhiFormat)
                .append(").setBufferIndex(s_VertexAttributes[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].hasExplicitBufferIndex ? s_VertexAttributes[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].bufferIndex : bufferIndex).setOffset(s_VertexAttributes[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].offset).setElementStride(s_VertexAttributes[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].stride).setName(s_VertexAttributes[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].semantic);\r\n");
            out.append("        if constexpr (requires { result[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].isInstanced = false; }){\r\n");
            out.append("            result[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].isInstanced = s_VertexAttributes[");
            AppendUnsignedDecimal(out, static_cast<u32>(ai));
            out.append("u].isInstanced;\r\n");
            out.append("        }\r\n");
        }
        out.append("        return result;\r\n");
        out.append("    }\r\n\r\n");
    }

    const GpuPipelineStateDesc& ps = pipeline.pipelineState;
    const b8 isGraphicsOrMeshlet = !hasRayGenerationStage && (hasVertexStage || hasMeshStage || hasFragmentStage);
    if(isGraphicsOrMeshlet){
        const b8 hasDeclaredGfxState = ps.hasTopology || ps.hasRaster || ps.hasDepthStencil || ps.hasBlend || ps.hasDeclaredFramebufferInfo;
        u64 stateHash = s_Fnv64OffsetBasis;
        stateHash = UpdateFnv64U32LittleEndian(stateHash, 1u);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.primitiveType);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.patchControlPoints);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.fillMode);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.cullMode);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.frontCounterClockwise);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.depthClipEnable);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(ps.depthBias));
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixF32(stateHash, ps.depthBiasClamp);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixF32(stateHash, ps.slopeScaledDepthBias);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.depthTestEnable);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.depthWriteEnable);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.depthFunc);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.stencilEnable);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.stencilReadMask);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.stencilWriteMask);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.stencilRefValue);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.dynamicStencilRef);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.frontFaceStencil.failOp);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.frontFaceStencil.depthFailOp);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.frontFaceStencil.passOp);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.frontFaceStencil.stencilFunc);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.backFaceStencil.failOp);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.backFaceStencil.depthFailOp);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.backFaceStencil.passOp);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.backFaceStencil.stencilFunc);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.alphaToCoverageEnable);

        MVector<GpuPipelineBlendTargetState> sortedBlend(m_arena);
        sortedBlend.reserve(ps.blendTargets.size());
        for(const GpuPipelineBlendTargetState& bt : ps.blendTargets)
            sortedBlend.push_back(bt);
        for(usize bi = 0u; bi < sortedBlend.size(); ++bi){
            for(usize bj = bi + 1u; bj < sortedBlend.size(); ++bj){
                if(sortedBlend[bj].targetIndex < sortedBlend[bi].targetIndex){
                    const GpuPipelineBlendTargetState tmp = sortedBlend[bi];
                    sortedBlend[bi] = sortedBlend[bj];
                    sortedBlend[bj] = tmp;
                }
            }
        }
        stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(sortedBlend.size()));
        for(const GpuPipelineBlendTargetState& bt : sortedBlend){
            stateHash = UpdateFnv64U32LittleEndian(stateHash, bt.targetIndex);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, bt.blendEnable);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, bt.srcBlend);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, bt.destBlend);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, bt.blendOp);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, bt.srcBlendAlpha);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, bt.destBlendAlpha);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, bt.blendOpAlpha);
            stateHash = UpdateFnv64U32LittleEndian(stateHash, bt.colorMask);
        }
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.hasDeclaredFramebufferInfo);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(ps.rtFormats.size()));
        for(const MStringView fmt : ps.rtFormats)
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, fmt);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.hasDepthFormat);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ps.depthFormat);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.sampleCount);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(vertAttrs.size()));
        for(const VertAttrEntry& va : vertAttrs){
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, va.semantic);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, va.rhiFormat);
            stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(va.resolvedOffset));
            stateHash = UpdateFnv64U32LittleEndian(stateHash, va.elementStride);
            stateHash = UpdateFnv64U32LittleEndian(stateHash, va.bufferIndex);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, va.hasExplicitBufferIndex);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, va.isInstanced);
        }

        out.append("    static constexpr ::b8 s_HasDeclaredPipelineState = ").append(hasDeclaredGfxState ? "true" : "false").append(";\r\n");
        out.append("    static constexpr ::b8 s_HasDeclaredFramebufferInfo = ").append(ps.hasDeclaredFramebufferInfo ? "true" : "false").append(";\r\n");
        out.append("    static constexpr ::u64 s_StateKey = ");
        __hidden_adhd_header_emitter::AppendHexU64LiteralCpp(out, stateHash);
        out.append(";\r\n");
        out.append("    static constexpr const char* s_PrimitiveTypeName = \"").append(ps.primitiveType).append("\";\r\n");
        out.append("    static constexpr ::u32 s_PatchControlPoints = ");
        AppendUnsignedDecimal(out, ps.patchControlPoints);
        out.append("u;\r\n");
        out.append("    static constexpr ::u32 s_DeclaredColorTargetCount = ");
        AppendUnsignedDecimal(out, static_cast<u32>(ps.rtFormats.size()));
        out.append("u;\r\n");
        out.append("    static constexpr ::u32 s_DeclaredSampleCount = ");
        AppendUnsignedDecimal(out, ps.sampleCount);
        out.append("u;\r\n");
        out.append("    static constexpr ::b8 s_HasDeclaredDepthFormat = ").append(ps.hasDepthFormat ? "true" : "false").append(";\r\n\r\n");

        out.append("    template<typename RenderStateT>\r\n");
        out.append("    static constexpr void ApplyRenderState(RenderStateT& state)noexcept{\r\n");
        out.append("        using FillModeT = ::std::remove_cvref_t<decltype(state.rasterState.fillMode)>;\r\n");
        out.append("        using CullModeT = ::std::remove_cvref_t<decltype(state.rasterState.cullMode)>;\r\n");
        out.append("        using ComparisonFuncT = ::std::remove_cvref_t<decltype(state.depthStencilState.depthFunc)>;\r\n");
        if(!sortedBlend.empty()){
            out.append("        using BlendFactorT = ::std::remove_cvref_t<decltype(state.blendState.targets[0u].srcBlend)>;\r\n");
            out.append("        using BlendOpT = ::std::remove_cvref_t<decltype(state.blendState.targets[0u].blendOp)>;\r\n");
            out.append("        using ColorMaskT = ::std::remove_cvref_t<decltype(state.blendState.targets[0u].colorWriteMask)>;\r\n");
        }
        out.append("        state.rasterState.fillMode = FillModeT::").append(ps.fillMode).append(";\r\n");
        out.append("        state.rasterState.cullMode = CullModeT::").append(ps.cullMode).append(";\r\n");
        out.append("        state.rasterState.frontCounterClockwise = ").append(ps.frontCounterClockwise ? "true" : "false").append(";\r\n");
        out.append("        state.rasterState.depthClipEnable = ").append(ps.depthClipEnable ? "true" : "false").append(";\r\n");
        out.append("        state.rasterState.depthBias = ");
        __hidden_adhd_header_emitter::AppendSignedDecimalCpp(out, ps.depthBias);
        out.append(";\r\n");
        out.append("        state.rasterState.depthBiasClamp = ");
        __hidden_adhd_header_emitter::AppendFloatLiteralCpp(out, ps.depthBiasClamp);
        out.append(";\r\n");
        out.append("        state.rasterState.slopeScaledDepthBias = ");
        __hidden_adhd_header_emitter::AppendFloatLiteralCpp(out, ps.slopeScaledDepthBias);
        out.append(";\r\n");
        out.append("        state.depthStencilState.depthTestEnable = ").append(ps.depthTestEnable ? "true" : "false").append(";\r\n");
        out.append("        state.depthStencilState.depthWriteEnable = ").append(ps.depthWriteEnable ? "true" : "false").append(";\r\n");
        out.append("        state.depthStencilState.depthFunc = ComparisonFuncT::").append(ps.depthFunc).append(";\r\n");
        out.append("        if constexpr (requires { state.depthStencilState.stencilEnable = false; state.depthStencilState.stencilReadMask = 0u; state.depthStencilState.stencilWriteMask = 0u; state.depthStencilState.stencilRefValue = 0u; state.depthStencilState.dynamicStencilRef = false; }){\r\n");
        out.append("            state.depthStencilState.stencilEnable = ").append(ps.stencilEnable ? "true" : "false").append(";\r\n");
        out.append("            state.depthStencilState.stencilReadMask = static_cast<::u8>(");
        AppendUnsignedDecimal(out, ps.stencilReadMask);
        out.append("u);\r\n");
        out.append("            state.depthStencilState.stencilWriteMask = static_cast<::u8>(");
        AppendUnsignedDecimal(out, ps.stencilWriteMask);
        out.append("u);\r\n");
        out.append("            state.depthStencilState.stencilRefValue = static_cast<::u8>(");
        AppendUnsignedDecimal(out, ps.stencilRefValue);
        out.append("u);\r\n");
        out.append("            state.depthStencilState.dynamicStencilRef = ").append(ps.dynamicStencilRef ? "true" : "false").append(";\r\n");
        out.append("        }\r\n");
        out.append("        if constexpr (requires { state.depthStencilState.frontFaceStencil.failOp; state.depthStencilState.backFaceStencil.stencilFunc; }){\r\n");
        out.append("            using StencilOpT = ::std::remove_cvref_t<decltype(state.depthStencilState.frontFaceStencil.failOp)>;\r\n");
        out.append("            using StencilFuncT = ::std::remove_cvref_t<decltype(state.depthStencilState.frontFaceStencil.stencilFunc)>;\r\n");
        out.append("            state.depthStencilState.frontFaceStencil.failOp = StencilOpT::").append(ps.frontFaceStencil.failOp).append(";\r\n");
        out.append("            state.depthStencilState.frontFaceStencil.depthFailOp = StencilOpT::").append(ps.frontFaceStencil.depthFailOp).append(";\r\n");
        out.append("            state.depthStencilState.frontFaceStencil.passOp = StencilOpT::").append(ps.frontFaceStencil.passOp).append(";\r\n");
        out.append("            state.depthStencilState.frontFaceStencil.stencilFunc = StencilFuncT::").append(ps.frontFaceStencil.stencilFunc).append(";\r\n");
        out.append("            state.depthStencilState.backFaceStencil.failOp = StencilOpT::").append(ps.backFaceStencil.failOp).append(";\r\n");
        out.append("            state.depthStencilState.backFaceStencil.depthFailOp = StencilOpT::").append(ps.backFaceStencil.depthFailOp).append(";\r\n");
        out.append("            state.depthStencilState.backFaceStencil.passOp = StencilOpT::").append(ps.backFaceStencil.passOp).append(";\r\n");
        out.append("            state.depthStencilState.backFaceStencil.stencilFunc = StencilFuncT::").append(ps.backFaceStencil.stencilFunc).append(";\r\n");
        out.append("        }\r\n");
        out.append("        if constexpr (requires { state.blendState.alphaToCoverageEnable = false; })\r\n");
        out.append("            state.blendState.alphaToCoverageEnable = ").append(ps.alphaToCoverageEnable ? "true" : "false").append(";\r\n");
        for(const GpuPipelineBlendTargetState& bt : sortedBlend){
            out.append("        state.blendState.targets[").append(MStringView{});
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].blendEnable = ").append(bt.blendEnable ? "true" : "false").append(";\r\n");
            out.append("        state.blendState.targets[");
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].srcBlend = BlendFactorT::").append(bt.srcBlend).append(";\r\n");
            out.append("        state.blendState.targets[");
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].destBlend = BlendFactorT::").append(bt.destBlend).append(";\r\n");
            out.append("        state.blendState.targets[");
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].blendOp = BlendOpT::").append(bt.blendOp).append(";\r\n");
            out.append("        state.blendState.targets[");
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].srcBlendAlpha = BlendFactorT::").append(bt.srcBlendAlpha).append(";\r\n");
            out.append("        state.blendState.targets[");
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].destBlendAlpha = BlendFactorT::").append(bt.destBlendAlpha).append(";\r\n");
            out.append("        state.blendState.targets[");
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].blendOpAlpha = BlendOpT::").append(bt.blendOpAlpha).append(";\r\n");
            out.append("        state.blendState.targets[");
            AppendUnsignedDecimal(out, bt.targetIndex);
            out.append("u].colorWriteMask = ");
            __hidden_adhd_header_emitter::EmitColorMaskCpp(out, "ColorMaskT", bt.colorMask);
            out.append(";\r\n");
        }
        out.append("    }\r\n\r\n");

        out.append("    template<typename RenderStateT>\r\n");
        out.append("    [[nodiscard]] static constexpr RenderStateT BuildRenderState()noexcept{\r\n");
        out.append("        RenderStateT state{};\r\n");
        out.append("        ApplyRenderState(state);\r\n");
        out.append("        return state;\r\n");
        out.append("    }\r\n\r\n");

        out.append("    template<typename PipelineDescT>\r\n");
        out.append("    static constexpr void ApplyPipelineDesc(PipelineDescT& desc)noexcept{\r\n");
        out.append("        using PrimTypeT = ::std::remove_cvref_t<decltype(desc.primType)>;\r\n");
        out.append("        desc.primType = PrimTypeT::").append(ps.primitiveType).append(";\r\n");
        out.append("        if constexpr (requires { desc.patchControlPoints = 0u; })\r\n");
        out.append("            desc.patchControlPoints = s_PatchControlPoints;\r\n");
        out.append("        ApplyRenderState(desc.renderState);\r\n");
        out.append("    }\r\n\r\n");

        out.append("    template<typename PipelineDescT>\r\n");
        out.append("    [[nodiscard]] static PipelineDescT BuildPipelineDesc()noexcept{\r\n");
        out.append("        PipelineDescT desc{};\r\n");
        out.append("        ApplyPipelineDesc(desc);\r\n");
        out.append("        return desc;\r\n");
        out.append("    }\r\n\r\n");

        if(ps.hasDeclaredFramebufferInfo){
            out.append("    template<typename FramebufferInfoT>\r\n");
            out.append("    static constexpr void ApplyFramebufferInfo(FramebufferInfoT& fbInfo)noexcept{\r\n");
            if(!ps.rtFormats.empty() || ps.hasDepthFormat)
                out.append("        using FormatT = ::std::remove_cvref_t<decltype(fbInfo.depthFormat)>;\r\n");
            for(const MStringView fmt : ps.rtFormats)
                out.append("        fbInfo.addColorFormat(FormatT::").append(fmt).append(");\r\n");
            if(ps.hasDepthFormat)
                out.append("        fbInfo.depthFormat = FormatT::").append(ps.depthFormat).append(";\r\n");
            if(ps.hasSampleCount){
                out.append("        fbInfo.sampleCount = ");
                AppendUnsignedDecimal(out, ps.sampleCount);
                out.append("u;\r\n");
            }
            out.append("    }\r\n\r\n");

            out.append("    template<typename FramebufferInfoT>\r\n");
            out.append("    [[nodiscard]] static FramebufferInfoT BuildFramebufferInfo()noexcept{\r\n");
            out.append("        FramebufferInfoT fbInfo{};\r\n");
            out.append("        ApplyFramebufferInfo(fbInfo);\r\n");
            out.append("        return fbInfo;\r\n");
            out.append("    }\r\n\r\n");
        }
        else{
            out.append("    template<typename FramebufferInfoT>\r\n");
            out.append("    [[nodiscard]] static FramebufferInfoT BuildFramebufferInfo()noexcept{\r\n");
            out.append("        return FramebufferInfoT{};\r\n");
            out.append("    }\r\n\r\n");
        }
        if(vertAttrs.empty()){
            out.append("    static constexpr ::u32 s_VertexAttributeCount = 0u;\r\n");
            out.append("    static constexpr ::u32 s_VertexStride = 0u;\r\n");
            out.append("    template<typename InputLayoutHandleT, typename VertexAttributeDescT, typename FormatEnumT, typename DeviceT>\r\n");
            out.append("    [[nodiscard]] static InputLayoutHandleT CreateInputLayout(DeviceT&)noexcept{\r\n");
            out.append("        return InputLayoutHandleT{};\r\n");
            out.append("    }\r\n\r\n");
        }
        else{
            out.append("    template<typename InputLayoutHandleT, typename VertexAttributeDescT, typename FormatEnumT, typename DeviceT>\r\n");
            out.append("    [[nodiscard]] static InputLayoutHandleT CreateInputLayout(DeviceT& device)noexcept{\r\n");
            out.append("        const auto attrs = BuildVertexAttributes<VertexAttributeDescT, FormatEnumT>();\r\n");
            out.append("        const auto ilRes = device.createInputLayout(attrs.data(), static_cast<::u32>(attrs.size()));\r\n");
            out.append("        return ilRes.has_value() ? ilRes.value() : InputLayoutHandleT{};\r\n");
            out.append("    }\r\n\r\n");
        }
    }
    else if(hasRayGenerationStage){
        MVector<const EmittedPipelineStageMeta*> missStages(m_arena);
        MVector<const EmittedPipelineStageMeta*> callableStages(m_arena);
        for(const EmittedPipelineStageMeta& st : emittedStages){
            if(st.effStage == "miss")
                missStages.push_back(&st);
            else if(st.effStage == "callable")
                callableStages.push_back(&st);
        }

        MVector<GpuPipelineRayHitGroupState> effectiveHitGroups(m_arena);
        if(!ps.rayHitGroups.empty()){
            effectiveHitGroups.reserve(ps.rayHitGroups.size());
            for(GpuPipelineRayHitGroupState hg : ps.rayHitGroups){
                if(hg.hasClosestHit && hg.closestHitMethod.empty()){
                    if(const EmittedPipelineStageMeta* m = findStageMeta({}, "closesthit"))
                        hg.closestHitMethod = m->methodName;
                }
                if(hg.hasAnyHit && hg.anyHitMethod.empty()){
                    if(const EmittedPipelineStageMeta* m = findStageMeta({}, "anyhit"))
                        hg.anyHitMethod = m->methodName;
                }
                if(hg.hasIntersection && hg.intersectionMethod.empty()){
                    if(const EmittedPipelineStageMeta* m = findStageMeta({}, "intersection"))
                        hg.intersectionMethod = m->methodName;
                }
                hg.isProcedural = hg.hasIntersection || !hg.intersectionMethod.empty();
                effectiveHitGroups.push_back(hg);
            }
        }
        else if(hasClosestHitStage || hasAnyHitStage || hasIntersectionStage){
            GpuPipelineRayHitGroupState defHg;
            defHg.exportName = "hitGroup";
            defHg.hasClosestHit = hasClosestHitStage;
            defHg.hasAnyHit = hasAnyHitStage;
            defHg.hasIntersection = hasIntersectionStage;
            defHg.isProcedural = hasIntersectionStage;
            if(const EmittedPipelineStageMeta* m = findStageMeta({}, "closesthit"))
                defHg.closestHitMethod = m->methodName;
            if(const EmittedPipelineStageMeta* m = findStageMeta({}, "anyhit"))
                defHg.anyHitMethod = m->methodName;
            if(const EmittedPipelineStageMeta* m = findStageMeta({}, "intersection"))
                defHg.intersectionMethod = m->methodName;
            effectiveHitGroups.push_back(defHg);
        }

        const b8 hasDeclaredRtState = ps.hasRayTracing || !ps.rayHitGroups.empty();
        u64 stateHash = s_Fnv64OffsetBasis;
        stateHash = UpdateFnv64U32LittleEndian(stateHash, 2u);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.maxPayloadSize);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.maxAttributeSize);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, ps.maxRecursionDepth);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.allowOpacityMicromaps);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.allowClusterAccelerationStructures);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.allowSpheres);
        stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, ps.allowLinearSweptSpheres);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(missStages.size()));
        for(const EmittedPipelineStageMeta* ms : missStages)
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, ms->methodName);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(callableStages.size()));
        for(const EmittedPipelineStageMeta* cs : callableStages)
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, cs->methodName);
        stateHash = UpdateFnv64U32LittleEndian(stateHash, static_cast<u32>(effectiveHitGroups.size()));
        for(const GpuPipelineRayHitGroupState& hg : effectiveHitGroups){
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, hg.exportName);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, hg.hasClosestHit);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, hg.hasAnyHit);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, hg.hasIntersection);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixBool(stateHash, hg.isProcedural);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, hg.closestHitMethod);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, hg.anyHitMethod);
            stateHash = __hidden_adhd_header_emitter::Fnv1a64MixString(stateHash, hg.intersectionMethod);
        }

        out.append("    static constexpr ::b8 s_HasDeclaredPipelineState = ").append(hasDeclaredRtState ? "true" : "false").append(";\r\n");
        out.append("    static constexpr ::u64 s_StateKey = ");
        __hidden_adhd_header_emitter::AppendHexU64LiteralCpp(out, stateHash);
        out.append(";\r\n");
        out.append("    static constexpr ::u32 s_MaxPayloadSize = ");
        AppendUnsignedDecimal(out, ps.maxPayloadSize);
        out.append("u;\r\n");
        out.append("    static constexpr ::u32 s_MaxAttributeSize = ");
        AppendUnsignedDecimal(out, ps.maxAttributeSize);
        out.append("u;\r\n");
        out.append("    static constexpr ::u32 s_MaxRecursionDepth = ");
        AppendUnsignedDecimal(out, ps.maxRecursionDepth);
        out.append("u;\r\n");
        out.append("    static constexpr ::b8 s_AllowOpacityMicromaps = ").append(ps.allowOpacityMicromaps ? "true" : "false").append(";\r\n");
        out.append("    static constexpr ::b8 s_AllowClusterAccelerationStructures = ").append(ps.allowClusterAccelerationStructures ? "true" : "false").append(";\r\n");
        out.append("    static constexpr ::b8 s_AllowSpheres = ").append(ps.allowSpheres ? "true" : "false").append(";\r\n");
        out.append("    static constexpr ::b8 s_AllowLinearSweptSpheres = ").append(ps.allowLinearSweptSpheres ? "true" : "false").append(";\r\n");
        out.append("    struct RayShaderEntry final{\r\n");
        out.append("        const char* exportName;\r\n");
        out.append("        ::Name assetId;\r\n");
        out.append("        ::u32 waveSize;\r\n");
        out.append("    };\r\n");
        out.append("    static constexpr ::u32 s_MissShaderCount = ");
        AppendUnsignedDecimal(out, static_cast<u32>(missStages.size()));
        out.append("u;\r\n");
        if(!missStages.empty()){
            out.append("    static constexpr RayShaderEntry s_MissShaders[s_MissShaderCount] = {\r\n");
            for(usize mi = 0u; mi < missStages.size(); ++mi){
                const EmittedPipelineStageMeta* ms = missStages[mi];
                out.append("        RayShaderEntry{ \"").append(ms->methodName).append("\", s_").append(ms->capName).append("ShaderAssetId, s_").append(ms->capName).append("WaveSize }");
                if(mi + 1u < missStages.size())
                    out.push_back(',');
                out.append("\r\n");
            }
            out.append("    };\r\n");
        }
        out.append("    static constexpr ::u32 s_CallableShaderCount = ");
        AppendUnsignedDecimal(out, static_cast<u32>(callableStages.size()));
        out.append("u;\r\n");
        if(!callableStages.empty()){
            out.append("    static constexpr RayShaderEntry s_CallableShaders[s_CallableShaderCount] = {\r\n");
            for(usize ci = 0u; ci < callableStages.size(); ++ci){
                const EmittedPipelineStageMeta* cs = callableStages[ci];
                out.append("        RayShaderEntry{ \"").append(cs->methodName).append("\", s_").append(cs->capName).append("ShaderAssetId, s_").append(cs->capName).append("WaveSize }");
                if(ci + 1u < callableStages.size())
                    out.push_back(',');
                out.append("\r\n");
            }
            out.append("    };\r\n");
        }
        out.append("    struct HitGroupInfo final{\r\n");
        out.append("        const char* exportName;\r\n");
        out.append("        ::b8 hasClosestHit;\r\n");
        out.append("        ::b8 hasAnyHit;\r\n");
        out.append("        ::b8 hasIntersection;\r\n");
        out.append("        ::b8 isProcedural;\r\n");
        out.append("        ::Name closestHitShaderId;\r\n");
        out.append("        ::Name anyHitShaderId;\r\n");
        out.append("        ::Name intersectionShaderId;\r\n");
        out.append("        ::u32 closestHitWaveSize;\r\n");
        out.append("        ::u32 anyHitWaveSize;\r\n");
        out.append("        ::u32 intersectionWaveSize;\r\n");
        out.append("    };\r\n");
        out.append("    static constexpr ::u32 s_HitGroupCount = ");
        AppendUnsignedDecimal(out, static_cast<u32>(effectiveHitGroups.size()));
        out.append("u;\r\n");
        if(!effectiveHitGroups.empty()){
            out.append("    static constexpr HitGroupInfo s_HitGroups[s_HitGroupCount] = {\r\n");
            for(usize hi = 0u; hi < effectiveHitGroups.size(); ++hi){
                const GpuPipelineRayHitGroupState& hg = effectiveHitGroups[hi];
                const EmittedPipelineStageMeta* chitMeta = hg.hasClosestHit ? findStageMeta(hg.closestHitMethod, "closesthit") : nullptr;
                const EmittedPipelineStageMeta* ahitMeta = hg.hasAnyHit ? findStageMeta(hg.anyHitMethod, "anyhit") : nullptr;
                const EmittedPipelineStageMeta* isectMeta = hg.hasIntersection ? findStageMeta(hg.intersectionMethod, "intersection") : nullptr;
                out.append("        HitGroupInfo{ \"").append(hg.exportName).append("\", ")
                    .append(hg.hasClosestHit ? "true" : "false").append(", ")
                    .append(hg.hasAnyHit ? "true" : "false").append(", ")
                    .append(hg.hasIntersection ? "true" : "false").append(", ")
                    .append(hg.isProcedural ? "true" : "false").append(", ");
                if(chitMeta) out.append("s_").append(chitMeta->capName).append("ShaderAssetId, "); else out.append("::Name(), ");
                if(ahitMeta) out.append("s_").append(ahitMeta->capName).append("ShaderAssetId, "); else out.append("::Name(), ");
                if(isectMeta) out.append("s_").append(isectMeta->capName).append("ShaderAssetId, "); else out.append("::Name(), ");
                if(chitMeta) out.append("s_").append(chitMeta->capName).append("WaveSize, "); else out.append("0u, ");
                if(ahitMeta) out.append("s_").append(ahitMeta->capName).append("WaveSize, "); else out.append("0u, ");
                if(isectMeta) out.append("s_").append(isectMeta->capName).append("WaveSize"); else out.append("0u");
                out.append(" }");
                if(hi + 1u < effectiveHitGroups.size())
                    out.push_back(',');
                out.append("\r\n");
            }
            out.append("    };\r\n");
        }
        out.append("    template<typename RayTracingDescT>\r\n");
        out.append("    static constexpr void ApplyRayTracingPipelineDesc(RayTracingDescT& desc)noexcept{\r\n");
        out.append("        desc.maxPayloadSize = s_MaxPayloadSize;\r\n");
        out.append("        desc.maxAttributeSize = s_MaxAttributeSize;\r\n");
        out.append("        desc.maxRecursionDepth = s_MaxRecursionDepth;\r\n");
        out.append("        if constexpr (requires { desc.allowOpacityMicromaps = false; desc.allowClusterAccelerationStructures = false; desc.allowSpheres = false; desc.allowLinearSweptSpheres = false; }){\r\n");
        out.append("            desc.allowOpacityMicromaps = s_AllowOpacityMicromaps;\r\n");
        out.append("            desc.allowClusterAccelerationStructures = s_AllowClusterAccelerationStructures;\r\n");
        out.append("            desc.allowSpheres = s_AllowSpheres;\r\n");
        out.append("            desc.allowLinearSweptSpheres = s_AllowLinearSweptSpheres;\r\n");
        out.append("        }\r\n");
        out.append("    }\r\n\r\n");
        out.append("    template<typename ConfigT>\r\n");
        out.append("    [[nodiscard]] static ConfigT BuildRayTracingStateConfig()noexcept{\r\n");
        out.append("        ConfigT cfg{};\r\n");
        out.append("        ApplyRayTracingPipelineDesc(cfg);\r\n");
        if(!effectiveHitGroups.empty()){
            out.append("        for(::u32 i = 0u; i < s_HitGroupCount; ++i)\r\n");
            out.append("            cfg.addHitGroup(s_HitGroups[i].exportName, s_HitGroups[i].hasClosestHit, s_HitGroups[i].hasAnyHit, s_HitGroups[i].hasIntersection, s_HitGroups[i].isProcedural);\r\n");
        }
        out.append("        return cfg;\r\n");
        out.append("    }\r\n\r\n");
    }

    const auto emitMergedArgs = [&](const b8 withTypes, const b8 leadingComma){
        for(usize i = 0u; i < mergedParams.size(); ++i){
            if(leadingComma || i > 0u)
                out.append(", ");
            const GpuPipelineMergedParam& mp = mergedParams[i];
            if(withTypes && mp.type){
                m_typeEmitter.emitParamTypeCpp(out, ParamPassingMode::In, *mp.type, true, false);
                out.push_back(' ');
            }
            out.append(mp.name.data(), mp.name.size());
        }
    };

    if(!mergedParams.empty()){
        out.append(layout.fieldAlignment < sizeof(u32) ? "    struct alignas(4) Params final{\r\n" : "    struct Params final{\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_header_emitter::EmitGpuPushConstantFieldCpp(out, m_typeEmitter, m_symbols, mp.type, mp.name);
        out.append("    };\r\n");
        out.append("    static_assert(sizeof(Params) == s_ParamsByteSize, \"ADHD GPU Params layout diverged from Slang ScalarDataLayout\");\r\n\r\n");

        out.append("    [[nodiscard]] static Params Pack(");
        emitMergedArgs(true, false);
        out.append(")noexcept{\r\n");
        out.append("        Params __adhd_params{};\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_header_emitter::EmitGpuPushConstantPackStmtCpp(out, m_symbols, mp.type, mp.name);
        out.append("        return __adhd_params;\r\n");
        out.append("    }\r\n\r\n");

        out.append("    template<typename CommandListT>\r\n");
        out.append("    static void BindPushConstants(CommandListT& cmd, ");
        emitMergedArgs(true, false);
        out.append("){\r\n");
        out.append("        const Params __adhd_params = Pack(");
        emitMergedArgs(false, false);
        out.append(");\r\n");
        __hidden_adhd_header_emitter::EmitGpuBindPushConstantsCall(out);
        out.append("    }\r\n\r\n");
    }

    const auto emitPipelineLaunchPair = [&](
        const MStringView extraTemplateParams,
        const MStringView variantFn,
        const MStringView defaultFn,
        const __hidden_adhd_header_emitter::PipelineBindKind bindKind,
        const b8 isIndirect,
        const MStringView typedLeadParams,
        const MStringView directForwardLeadArgs,
        const MStringView graphForwardLeadArgs,
        const MStringView drawCallStmt,
        const MStringView preZeroCheckStmt = {}
    ){
        out.append("private:\r\n    template<typename CommandListT").append(extraTemplateParams).append(">\r\n");
        out.append("    static ::b8 ").append(variantFn).append("(CommandListT& cmd, const ::StringView variantName, ").append(typedLeadParams);
        emitMergedArgs(true, true);
        out.append("){\r\n");
        if(!preZeroCheckStmt.empty())
            out.append("        ").append(preZeroCheckStmt).append("\r\n");
        if(isIndirect){
            out.append("        const auto __adhd_indirect = cmd.declareKernelResourcesWithIndirect(CollectResources(");
            __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
                out,
                m_symbols,
                Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
                m_arena
            );
            out.append("), __adhd_indirectBuffer);\r\n");
        }
        else if(resourceCount > 0u){
            out.append("        cmd.declareKernelResources(CollectResources(");
            __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
                out,
                m_symbols,
                Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
                m_arena
            );
            out.append("));\r\n");
        }
        switch(bindKind){
        case __hidden_adhd_header_emitter::PipelineBindKind::Compute:
            __hidden_adhd_header_emitter::EmitGpuBindKernelCallCpp(out, "s_ComputeShaderAssetId", "variantName", "s_ComputeWaveSize");
            break;
        case __hidden_adhd_header_emitter::PipelineBindKind::Graphics:
            out.append("        cmd.template bindDeclaredGraphicsPipeline<SelfT>(variantName);\r\n");
            break;
        case __hidden_adhd_header_emitter::PipelineBindKind::Meshlet:
            out.append("        cmd.template bindDeclaredMeshletPipeline<SelfT>(variantName);\r\n");
            break;
        case __hidden_adhd_header_emitter::PipelineBindKind::RayTracing:
            out.append("        cmd.template bindDeclaredRayTracingPipeline<SelfT>(variantName);\r\n");
            break;
        }
        __hidden_adhd_header_emitter::EmitGpuBailIfBindFailedCpp(out);
        if(!mergedParams.empty()){
            out.append("        BindPushConstants(cmd");
            emitMergedArgs(false, true);
            out.append(");\r\n");
        }
        out.append("        ").append(drawCallStmt).append("\r\n");
        __hidden_adhd_header_emitter::EmitGpuReturnLaunchStatusCpp(out);
        out.append("    }\r\n\r\n");

        out.append("public:\r\n");
        __hidden_adhd_header_emitter::EmitGpuLaunchWrapperFamilyCpp(
            out,
            extraTemplateParams,
            "CommandListT",
            "cmd",
            "::b8",
            defaultFn,
            variantFn,
            Span<const MString>(pipeVariantEnums.data(), pipeVariantEnums.size()),
            pipeHasSpecConsts,
            [&](){
                out.append(typedLeadParams);
                emitMergedArgs(true, true);
            },
            [&](){
                out.append(directForwardLeadArgs);
                emitMergedArgs(false, true);
            }
        );
        out.append("\r\n");

        out.append("private:\r\n    template<typename GraphPassT").append(extraTemplateParams).append(">\r\n");
        out.append("    static auto Graph").append(variantFn).append("(GraphPassT& pass, const ::StringView variantName, ").append(typedLeadParams);
        emitMergedArgs(true, true);
        if(isIndirect){
            out.append("){\r\n        return pass.submitWithIndirect(CollectResources(");
            __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
                out,
                m_symbols,
                Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
                m_arena
            );
            out.append("), __adhd_indirectBuffer, variantName, [=](auto& __adhd_cmd, const ::StringView __adhd_variant, const auto& __adhd_indirect){\r\n");
        }
        else{
            out.append("){\r\n        return pass.submit(CollectResources(");
            __hidden_adhd_header_emitter::EmitGpuHandleArgNames(
                out,
                m_symbols,
                Span<const __hidden_adhd_header_emitter::GpuParamView>(paramViews.data(), paramViews.size()),
                m_arena
            );
            out.append("), variantName, [=](auto& __adhd_cmd, const ::StringView __adhd_variant){\r\n");
        }
        out.append("            ").append(variantFn).append("(__adhd_cmd, __adhd_variant, ");
        out.append(graphForwardLeadArgs);
        for(const GpuPipelineMergedParam& mp : mergedParams){
            out.append(", ");
            out.append(mp.name.data(), mp.name.size());
        }
        out.append(");\r\n        });\r\n    }\r\n\r\n");

        out.append("public:\r\n");
        MString graphDefaultFn(m_arena);
        graphDefaultFn.append("Graph").append(defaultFn);
        MString graphVariantFn(m_arena);
        graphVariantFn.append("Graph").append(variantFn);
        __hidden_adhd_header_emitter::EmitGpuLaunchWrapperFamilyCpp(
            out,
            extraTemplateParams,
            "GraphPassT",
            "pass",
            "auto",
            MStringView(graphDefaultFn.data(), graphDefaultFn.size()),
            MStringView(graphVariantFn.data(), graphVariantFn.size()),
            Span<const MString>(pipeVariantEnums.data(), pipeVariantEnums.size()),
            pipeHasSpecConsts,
            [&](){
                out.append(typedLeadParams);
                emitMergedArgs(true, true);
            },
            [&](){
                out.append(directForwardLeadArgs);
                emitMergedArgs(false, true);
            }
        );
        out.append("\r\n");
    };

    if(hasVertexStage){
        emitPipelineLaunchPair(
            {},
            "DrawVariant",
            "Draw",
            __hidden_adhd_header_emitter::PipelineBindKind::Graphics,
            false,
            "const ::u32 __adhd_vertexCount, const ::u32 __adhd_instanceCount, const ::u32 __adhd_startVertex, const ::u32 __adhd_startInstance",
            "__adhd_vertexCount, __adhd_instanceCount, __adhd_startVertex, __adhd_startInstance",
            "__adhd_vertexCount, __adhd_instanceCount, __adhd_startVertex, __adhd_startInstance",
            "cmd.draw(__adhd_vertexCount, __adhd_instanceCount, __adhd_startVertex, __adhd_startInstance);",
            "if(__adhd_vertexCount == 0u || __adhd_instanceCount == 0u) return true;"
        );
        emitPipelineLaunchPair(
            {},
            "DrawIndexedVariant",
            "DrawIndexed",
            __hidden_adhd_header_emitter::PipelineBindKind::Graphics,
            false,
            "const ::u32 __adhd_indexCount, const ::u32 __adhd_instanceCount, const ::u32 __adhd_startIndex, const ::i32 __adhd_baseVertex, const ::u32 __adhd_startInstance",
            "__adhd_indexCount, __adhd_instanceCount, __adhd_startIndex, __adhd_baseVertex, __adhd_startInstance",
            "__adhd_indexCount, __adhd_instanceCount, __adhd_startIndex, __adhd_baseVertex, __adhd_startInstance",
            "cmd.drawIndexed(__adhd_indexCount, __adhd_instanceCount, __adhd_startIndex, __adhd_baseVertex, __adhd_startInstance);",
            "if(__adhd_indexCount == 0u || __adhd_instanceCount == 0u) return true;"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DrawIndirectVariant",
            "DrawIndirect",
            __hidden_adhd_header_emitter::PipelineBindKind::Graphics,
            true,
            "const IndirectBufferT& __adhd_indirectBuffer, const ::u32 __adhd_byteOffset, const ::u32 __adhd_drawCount",
            "__adhd_indirectBuffer, __adhd_byteOffset, __adhd_drawCount",
            "__adhd_indirect, __adhd_byteOffset, __adhd_drawCount",
            "cmd.drawIndirect(__adhd_indirect, __adhd_byteOffset, __adhd_drawCount);"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DrawIndexedIndirectVariant",
            "DrawIndexedIndirect",
            __hidden_adhd_header_emitter::PipelineBindKind::Graphics,
            true,
            "const IndirectBufferT& __adhd_indirectBuffer, const ::u32 __adhd_byteOffset, const ::u32 __adhd_drawCount",
            "__adhd_indirectBuffer, __adhd_byteOffset, __adhd_drawCount",
            "__adhd_indirect, __adhd_byteOffset, __adhd_drawCount",
            "cmd.drawIndexedIndirect(__adhd_indirect, __adhd_byteOffset, __adhd_drawCount);"
        );
    }

    if(hasMeshStage){
        emitPipelineLaunchPair(
            {},
            "DispatchMeshVariant",
            "DispatchMesh",
            __hidden_adhd_header_emitter::PipelineBindKind::Meshlet,
            false,
            "const ::u32 __adhd_groupX, const ::u32 __adhd_groupY, const ::u32 __adhd_groupZ",
            "__adhd_groupX, __adhd_groupY, __adhd_groupZ",
            "__adhd_groupX, __adhd_groupY, __adhd_groupZ",
            "cmd.dispatchMesh(__adhd_groupX, __adhd_groupY, __adhd_groupZ);",
            "if(__adhd_groupX == 0u || __adhd_groupY == 0u || __adhd_groupZ == 0u) return true;"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DispatchMeshIndirectVariant",
            "DispatchMeshIndirect",
            __hidden_adhd_header_emitter::PipelineBindKind::Meshlet,
            true,
            "const IndirectBufferT& __adhd_indirectBuffer, const ::u32 __adhd_byteOffset, const ::u32 __adhd_drawCount",
            "__adhd_indirectBuffer, __adhd_byteOffset, __adhd_drawCount",
            "__adhd_indirect, __adhd_byteOffset, __adhd_drawCount",
            "cmd.dispatchMeshIndirect(__adhd_indirect, __adhd_byteOffset, __adhd_drawCount);"
        );
    }

    if(hasRayGenerationStage){
        emitPipelineLaunchPair(
            {},
            "DispatchRaysVariant",
            "DispatchRays",
            __hidden_adhd_header_emitter::PipelineBindKind::RayTracing,
            false,
            "const ::u32 __adhd_width, const ::u32 __adhd_height, const ::u32 __adhd_depth",
            "__adhd_width, __adhd_height, __adhd_depth",
            "__adhd_width, __adhd_height, __adhd_depth",
            "cmd.dispatchRays(__adhd_width, __adhd_height, __adhd_depth);",
            "if(__adhd_width == 0u || __adhd_height == 0u || __adhd_depth == 0u) return true;"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DispatchRaysIndirectVariant",
            "DispatchRaysIndirect",
            __hidden_adhd_header_emitter::PipelineBindKind::RayTracing,
            true,
            "const IndirectBufferT& __adhd_indirectBuffer, const ::u32 __adhd_byteOffset",
            "__adhd_indirectBuffer, __adhd_byteOffset",
            "__adhd_indirect, __adhd_byteOffset",
            "cmd.dispatchRaysIndirect(__adhd_indirect, __adhd_byteOffset);"
        );
    }

    if(hasComputeStage){
        MString elemTypedParams(m_arena);
        MString elemForwardArgs(m_arena);
        MString elemZeroCheck(m_arena);
        MString elemDispatchStmt(m_arena);
        elemTypedParams.append("const ::u32 __adhd_countX");
        elemForwardArgs.append("__adhd_countX");
        elemZeroCheck.append("if(__adhd_countX == 0u");
        elemDispatchStmt.append("const ::u32 __adhd_groupX = ::DivideUp(__adhd_countX, s_ComputeThreadGroupSizeX); ");
        if(computeDim >= 2u){
            elemTypedParams.append(", const ::u32 __adhd_countY");
            elemForwardArgs.append(", __adhd_countY");
            elemZeroCheck.append(" || __adhd_countY == 0u");
            elemDispatchStmt.append("const ::u32 __adhd_groupY = ::DivideUp(__adhd_countY, s_ComputeThreadGroupSizeY); ");
        }
        else{
            elemDispatchStmt.append("constexpr ::u32 __adhd_groupY = 1u; ");
        }
        if(computeDim >= 3u){
            elemTypedParams.append(", const ::u32 __adhd_countZ");
            elemForwardArgs.append(", __adhd_countZ");
            elemZeroCheck.append(" || __adhd_countZ == 0u");
            elemDispatchStmt.append("const ::u32 __adhd_groupZ = ::DivideUp(__adhd_countZ, s_ComputeThreadGroupSizeZ); ");
        }
        else{
            elemDispatchStmt.append("constexpr ::u32 __adhd_groupZ = 1u; ");
        }
        elemZeroCheck.append(") return true;");
        elemDispatchStmt.append("cmd.dispatch(__adhd_groupX, __adhd_groupY, __adhd_groupZ);");
        emitPipelineLaunchPair(
            {},
            "DispatchVariant",
            "Dispatch",
            __hidden_adhd_header_emitter::PipelineBindKind::Compute,
            false,
            MStringView(elemTypedParams.data(), elemTypedParams.size()),
            MStringView(elemForwardArgs.data(), elemForwardArgs.size()),
            MStringView(elemForwardArgs.data(), elemForwardArgs.size()),
            MStringView(elemDispatchStmt.data(), elemDispatchStmt.size()),
            MStringView(elemZeroCheck.data(), elemZeroCheck.size())
        );
        emitPipelineLaunchPair(
            {},
            "DispatchGroupsVariant",
            "DispatchGroups",
            __hidden_adhd_header_emitter::PipelineBindKind::Compute,
            false,
            "const ::u32 __adhd_groupX, const ::u32 __adhd_groupY, const ::u32 __adhd_groupZ",
            "__adhd_groupX, __adhd_groupY, __adhd_groupZ",
            "__adhd_groupX, __adhd_groupY, __adhd_groupZ",
            "cmd.dispatch(__adhd_groupX, __adhd_groupY, __adhd_groupZ);",
            "if(__adhd_groupX == 0u || __adhd_groupY == 0u || __adhd_groupZ == 0u) return true;"
        );
        emitPipelineLaunchPair(
            ", typename IndirectBufferT",
            "DispatchIndirectVariant",
            "DispatchIndirect",
            __hidden_adhd_header_emitter::PipelineBindKind::Compute,
            true,
            "const IndirectBufferT& __adhd_indirectBuffer, const ::u32 __adhd_byteOffset",
            "__adhd_indirectBuffer, __adhd_byteOffset",
            "__adhd_indirect, __adhd_byteOffset",
            "cmd.dispatchIndirect(__adhd_indirect, __adhd_byteOffset);"
        );
        if(supportsComputeCpuRun){
            out.append("\r\n");
            const Span<const TemplateParamDecl> prevParams = m_sourceEmitter.activeTemplateParams();
            const Span<const TypeArg> prevArgs = m_sourceEmitter.activeTemplateArgs();
            const Span<const FieldDecl* const> prevOrderedFields = m_sourceEmitter.activeOrderedFields();
            if(gpuTemplateInst && gpuTemplateInst->templatePipeline)
                m_sourceEmitter.setActiveTemplateContext(gpuTemplateInst->templatePipeline->templateParams, gpuTemplateInst->templateArgs, {});
            m_sourceEmitter.emitGpuKernelCpuRunnerSignature(out, *computeStageMethod, SourceEmitter::CpuRunnerEmitKind::DeclRunCpu, &pipeline, gpuTemplateInst);
            m_sourceEmitter.setActiveTemplateContext(prevParams, prevArgs, prevOrderedFields);
        }
    }

    out.append("};\r\n\r\n");
}

void HeaderEmitter::emitTemplateSpecializationBindings(
    MString& out,
    const Span<const TemplateParamDecl> params,
    const Span<const TypeArg> args,
    const MStringView trailingText
)const{
    const usize aliasCount = params.size() < args.size() ? params.size() : args.size();
    if(aliasCount == 0u)
        return;

    out.append("private:\r\n");
    for(usize i = 0u; i < aliasCount; ++i){
        const TemplateParamDecl& param = params[i];
        const TypeArg& arg = args[i];
        if(param.constValueType){
            out.append("    static constexpr ");
            m_typeEmitter.emitTypeCpp(out, *param.constValueType);
            out.push_back(' ');
            out.append(param.name.data(), param.name.size());
            out.append(" = ");
            if(arg.constantExpr)
                m_typeEmitter.emitConstantExprCpp(out, *arg.constantExpr);
            else if(arg.type)
                m_typeEmitter.emitConstantTokenCpp(out, arg.type->name);
            out.append(";\r\n");
        }
        else if(arg.type){
            out.append("    using ");
            out.append(param.name.data(), param.name.size());
            out.append(" = ");
            m_typeEmitter.emitTypeCpp(out, *arg.type);
            out.append(";\r\n");
        }
    }
    out.append(trailingText.data(), trailingText.size());
}

b8 HeaderEmitter::ShouldDeferMethodBody(const MethodDecl& method)noexcept{
    if(method.hasSynthesizedArenaParams)
        return true;
    if(!method.isInline && method.templateParams.empty())
        return false;

    auto exprNeedsWrapper = [&](const auto& selfExpr, const auto& selfStmt, const Expr* const expr)noexcept -> b8{
        if(!expr)
            return false;
        if((expr->resolvedGpuKernel && !expr->resolvedGpuKernel->isImported)
            || (expr->resolvedGpuPipeline && !expr->resolvedGpuPipeline->isImported)
            || (expr->resolvedGpuTemplateInst && !expr->resolvedGpuTemplateInst->isImported))
            return true;
        if(expr->kind == ExprKind::Lambda){
            for(const Stmt* const s : expr->lambdaBody){
                if(selfStmt(selfStmt, s))
                    return true;
            }
        }
        if(selfExpr(selfExpr, selfStmt, expr->lhs))
            return true;
        if(selfExpr(selfExpr, selfStmt, expr->rhs))
            return true;
        for(const Expr* const a : expr->arguments){
            if(selfExpr(selfExpr, selfStmt, a))
                return true;
        }
        return false;
    };
    auto stmtNeedsWrapper = [&](const auto& self, const Stmt* const stmt)noexcept -> b8{
        if(!stmt)
            return false;
        if(stmt->kind == StmtKind::GpuFor)
            return true;
        if(self(self, stmt->initStmt))
            return true;
        if(exprNeedsWrapper(exprNeedsWrapper, self, stmt->expr))
            return true;
        if(exprNeedsWrapper(exprNeedsWrapper, self, stmt->condition))
            return true;
        if(exprNeedsWrapper(exprNeedsWrapper, self, stmt->stepExpr))
            return true;
        for(const Expr* const a : stmt->arguments){
            if(exprNeedsWrapper(exprNeedsWrapper, self, a))
                return true;
        }
        for(const Stmt* const s : stmt->statements){
            if(self(self, s))
                return true;
        }
        for(const Stmt* const s : stmt->elseStatements){
            if(self(self, s))
                return true;
        }
        for(const SwitchCase& c : stmt->switchCases){
            if(exprNeedsWrapper(exprNeedsWrapper, self, c.matchExpr))
                return true;
            for(const Stmt* const s : c.statements){
                if(self(self, s))
                    return true;
            }
        }
        return false;
    };
    for(const Stmt* const s : method.body){
        if(stmtNeedsWrapper(stmtNeedsWrapper, s))
            return true;
    }
    return false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

