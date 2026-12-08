// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_decl_emitter.h"
#include "slang_semantics.h"
#include "../codegen_common.h"

#include "../../sema/const_eval.h"
#include "../../sema/declaration_dependency_analyzer.h"
#include "../../sema/gpu_partition_analyzer.h"
#include "../../compiler.h"
#include "../../material_metadata.h"
#include "../../shader_metadata.h"

#include <core/graphics/rhi/gpu_descriptor_heap.h>
#include <core/metascript/adhd/ast/operator_semantics.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_slang_decl_emitter{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MString NormalizeVkBindingValue(const MStringView raw, const SymbolTable& symbols, MetaArena& arena){
    MStringView effective = raw;
    if(!effective.empty()){
        const Stmt* gc = symbols.findGlobalConstant(effective);
        if(gc && gc->expr){
            i64 val = 0;
            if(TryEvaluateExprConstant(gc->expr, symbols, 0u, nullptr, val) && val >= 0){
                MString dec(arena);
                AppendUnsignedDecimal(dec, static_cast<u32>(val));
                return dec;
            }
        }
        if(effective.size() > 1u && (effective.back() == 'u' || effective.back() == 'U')){
            b8 allDigits = true;
            for(usize i = 0u; i + 1u < effective.size(); ++i){
                const char ch = effective[i];
                if(ch < '0' || ch > '9'){
                    allDigits = false;
                    break;
                }
            }
            if(allDigits)
                effective = effective.substr(0u, effective.size() - 1u);
        }
    }
    return MString(effective.data(), effective.size(), arena);
}

void EmitShaderCapabilityRequireAttr(MString& out, const u32 deducedShaderCapabilityMask, const b8 usesBindlessHandles){
    struct CapabilityNameMapping{
        u32 bit;
        MStringView name;
    };
    static constexpr CapabilityNameMapping s_RequireMappings[] = {
        { ShaderCapabilityBit::SpvGroupNonUniform,           "spvGroupNonUniform" },
        { ShaderCapabilityBit::SpvGroupNonUniformBallot,     "spvGroupNonUniformBallot" },
        { ShaderCapabilityBit::SpvGroupNonUniformArithmetic, "spvGroupNonUniformArithmetic" },
        { ShaderCapabilityBit::SpvGroupNonUniformVote,       "spvGroupNonUniformVote" },
        { ShaderCapabilityBit::SpvGroupNonUniformShuffle,    "spvGroupNonUniformShuffle" },
        { ShaderCapabilityBit::SpvInt64Atomics,              "spvInt64Atomics" },
        { ShaderCapabilityBit::SpvAtomicFloat32AddEXT,       "spvAtomicFloat32AddEXT" },
        { ShaderCapabilityBit::SpvAtomicFloat32MinMaxEXT,    "spvAtomicFloat32MinMaxEXT" },
    };
    const u32 requireMask = deducedShaderCapabilityMask & ~ShaderCapabilityBit::SpvRayQueryKHR;
    if(requireMask == ShaderCapabilityBit::None)
        return;
    out.append("[require(");
    b8 firstCap = true;
    const auto appendCap = [&](const MStringView capName){
        if(!firstCap)
            out.append(", ");
        firstCap = false;
        out.append(capName.data(), capName.size());
    };
    if(usesBindlessHandles){
        appendCap(s_Spirv15TargetProfile);
        for(const MStringView cap : s_Spirv15BaselineCapabilities)
            appendCap(cap);
        appendCap(s_SpvShaderNonUniformCapability);
    }
    for(const CapabilityNameMapping& mapping : s_RequireMappings){
        if((requireMask & mapping.bit) != 0u)
            appendCap(mapping.name);
    }
    out.append(")]\r\n");
}

void ScanStmtForMatrixInverse(const Stmt& stmt, b8& outNeedFloat, b8& outNeedDouble)noexcept;

void ScanExprForMatrixInverse(const Expr& expr, b8& outNeedFloat, b8& outNeedDouble)noexcept{
    if(expr.kind == ExprKind::Call && expr.isBuiltinCall && expr.lhs && expr.lhs->kind == ExprKind::Identifier && expr.lhs->text == "Inverse" && !expr.arguments.empty() && expr.arguments[0]){
        const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(expr.arguments[0]->resolvedSimdType);
        if(matInfo && matInfo->isDoubleReg)
            outNeedDouble = true;
        else
            outNeedFloat = true;
    }
    if(expr.lhs)
        ScanExprForMatrixInverse(*expr.lhs, outNeedFloat, outNeedDouble);
    if(expr.rhs)
        ScanExprForMatrixInverse(*expr.rhs, outNeedFloat, outNeedDouble);
    for(const Expr* arg : expr.arguments){
        if(arg)
            ScanExprForMatrixInverse(*arg, outNeedFloat, outNeedDouble);
    }
    for(const Stmt* s : expr.lambdaBody){
        if(s)
            ScanStmtForMatrixInverse(*s, outNeedFloat, outNeedDouble);
    }
}

void ScanStmtForMatrixInverse(const Stmt& stmt, b8& outNeedFloat, b8& outNeedDouble)noexcept{
    if(stmt.initStmt) ScanStmtForMatrixInverse(*stmt.initStmt, outNeedFloat, outNeedDouble);
    if(stmt.condition) ScanExprForMatrixInverse(*stmt.condition, outNeedFloat, outNeedDouble);
    if(stmt.stepExpr) ScanExprForMatrixInverse(*stmt.stepExpr, outNeedFloat, outNeedDouble);
    if(stmt.expr) ScanExprForMatrixInverse(*stmt.expr, outNeedFloat, outNeedDouble);
    for(const Expr* arg : stmt.arguments){
        if(arg) ScanExprForMatrixInverse(*arg, outNeedFloat, outNeedDouble);
    }
    for(const Stmt* s : stmt.statements){
        if(s) ScanStmtForMatrixInverse(*s, outNeedFloat, outNeedDouble);
    }
    for(const Stmt* s : stmt.elseStatements){
        if(s) ScanStmtForMatrixInverse(*s, outNeedFloat, outNeedDouble);
    }
    for(const SwitchCase& sc : stmt.switchCases){
        if(sc.matchExpr) ScanExprForMatrixInverse(*sc.matchExpr, outNeedFloat, outNeedDouble);
        for(const Stmt* s : sc.statements){
            if(s) ScanStmtForMatrixInverse(*s, outNeedFloat, outNeedDouble);
        }
    }
}

void EmitSlangMatrixInverseHelper(
    MString& out,
    const MStringView guard,
    const MStringView fnName,
    const MStringView scalarType,
    const MStringView matType,
    const MStringView oneLiteral
){
    out.append("#ifndef ");
    out.append(guard.data(), guard.size());
    out.append("\r\n#define ");
    out.append(guard.data(), guard.size());
    out.append("\r\nstatic ");
    out.append(matType.data(), matType.size());
    out.push_back(' ');
    out.append(fnName.data(), fnName.size());
    out.append("(in ");
    out.append(matType.data(), matType.size());
    out.append(" m){\r\n");
    const auto line = [&](const MStringView text){
        out.append("    ");
        out.append(text.data(), text.size());
        out.append("\r\n");
    };
    const auto declVars = [&](const MStringView vars){
        out.append("    ");
        out.append(scalarType.data(), scalarType.size());
        out.push_back(' ');
        out.append(vars.data(), vars.size());
        out.append("\r\n");
    };
    declVars("n11 = m[0][0], n12 = m[0][1], n13 = m[0][2], n14 = m[0][3];");
    declVars("n21 = m[1][0], n22 = m[1][1], n23 = m[1][2], n24 = m[1][3];");
    declVars("n31 = m[2][0], n32 = m[2][1], n33 = m[2][2], n34 = m[2][3];");
    declVars("n41 = m[3][0], n42 = m[3][1], n43 = m[3][2], n44 = m[3][3];");
    declVars("t11 = n23 * n34 * n42 - n24 * n33 * n42 + n24 * n32 * n43 - n22 * n34 * n43 - n23 * n32 * n44 + n22 * n33 * n44;");
    declVars("t12 = n14 * n33 * n42 - n13 * n34 * n42 - n14 * n32 * n43 + n12 * n34 * n43 + n13 * n32 * n44 - n12 * n33 * n44;");
    declVars("t13 = n13 * n24 * n42 - n14 * n23 * n42 + n14 * n22 * n43 - n12 * n24 * n43 - n13 * n22 * n44 + n12 * n23 * n44;");
    declVars("t14 = n14 * n23 * n32 - n13 * n24 * n32 - n14 * n22 * n33 + n12 * n24 * n33 + n13 * n22 * n34 - n12 * n23 * n34;");
    declVars("det = n11 * t11 + n21 * t12 + n31 * t13 + n41 * t14;");
    out.append("    ");
    out.append(scalarType.data(), scalarType.size());
    out.append(" idet = ");
    out.append(oneLiteral.data(), oneLiteral.size());
    out.append(" / det;\r\n    ");
    out.append(matType.data(), matType.size());
    out.append(" ret;\r\n");
    line("ret[0][0] = t11 * idet;");
    line("ret[0][1] = t12 * idet;");
    line("ret[0][2] = t13 * idet;");
    line("ret[0][3] = t14 * idet;");
    line("ret[1][0] = (n24 * n33 * n41 - n23 * n34 * n41 - n24 * n31 * n43 + n21 * n34 * n43 + n23 * n31 * n44 - n21 * n33 * n44) * idet;");
    line("ret[1][1] = (n13 * n34 * n41 - n14 * n33 * n41 + n14 * n31 * n43 - n11 * n34 * n43 - n13 * n31 * n44 + n11 * n33 * n44) * idet;");
    line("ret[1][2] = (n14 * n23 * n41 - n13 * n24 * n41 - n14 * n21 * n43 + n11 * n24 * n43 + n13 * n21 * n44 - n11 * n23 * n44) * idet;");
    line("ret[1][3] = (n13 * n24 * n31 - n14 * n23 * n31 + n14 * n21 * n33 - n11 * n24 * n33 - n13 * n21 * n34 + n11 * n23 * n34) * idet;");
    line("ret[2][0] = (n22 * n34 * n41 - n24 * n32 * n41 + n24 * n31 * n42 - n21 * n34 * n42 - n22 * n31 * n44 + n21 * n32 * n44) * idet;");
    line("ret[2][1] = (n14 * n32 * n41 - n12 * n34 * n41 - n14 * n31 * n42 + n11 * n34 * n42 + n12 * n31 * n44 - n11 * n32 * n44) * idet;");
    line("ret[2][2] = (n12 * n24 * n41 - n14 * n22 * n41 + n14 * n21 * n42 - n11 * n24 * n42 - n12 * n21 * n44 + n11 * n22 * n44) * idet;");
    line("ret[2][3] = (n14 * n22 * n31 - n12 * n24 * n31 - n14 * n21 * n32 + n11 * n24 * n32 + n12 * n21 * n34 - n11 * n22 * n34) * idet;");
    line("ret[3][0] = (n23 * n32 * n41 - n22 * n33 * n41 - n23 * n31 * n42 + n21 * n33 * n42 + n22 * n31 * n43 - n21 * n32 * n43) * idet;");
    line("ret[3][1] = (n12 * n33 * n41 - n13 * n32 * n41 + n13 * n31 * n42 - n11 * n33 * n42 - n12 * n31 * n43 + n11 * n32 * n43) * idet;");
    line("ret[3][2] = (n13 * n22 * n41 - n12 * n23 * n41 - n13 * n21 * n42 + n11 * n23 * n42 + n12 * n21 * n43 - n11 * n22 * n43) * idet;");
    line("ret[3][3] = (n12 * n23 * n31 - n13 * n22 * n31 + n13 * n21 * n32 - n11 * n23 * n32 - n12 * n21 * n33 + n11 * n22 * n33) * idet;");
    line("return ret;");
    out.append("}\r\n#endif\r\n\r\n");
}

void EmitNumThreadsAttr(
    MString& out,
    const SlangTypeEmitter& typeEmitter,
    const Array<MStringView, 3u>& numThreads,
    const MStringView namespacePath
){
    out.append("[numthreads(");
    for(usize i = 0u; i < 3u; ++i){
        if(i > 0u)
            out.append(", ");
        typeEmitter.emitConstantToken(out, numThreads[i], namespacePath, true);
    }
    out.append(")]\r\n");
}

void AppendKernelSemanticParams(MString& out, const u8 mask, b8& needComma){
    const auto appendParam = [&](const u8 bit, const MStringView decl){
        if((mask & bit) == 0u)
            return;
        if(needComma)
            out.append(", ");
        needComma = true;
        out.append(decl.data(), decl.size());
    };
    appendParam(KernelSemanticBit::DispatchThreadId, "uint3 __adhd_tid");
    appendParam(KernelSemanticBit::GroupThreadId,    "uint3 __adhd_gtid");
    appendParam(KernelSemanticBit::GroupId,          "uint3 __adhd_gid");
    appendParam(KernelSemanticBit::GroupIndex,       "uint __adhd_gidx");
}

void AppendKernelSemanticArgs(MString& out, const u8 mask, b8& needComma){
    const auto appendArg = [&](const u8 bit, const MStringView name){
        if((mask & bit) == 0u)
            return;
        if(needComma)
            out.append(", ");
        needComma = true;
        out.append(name.data(), name.size());
    };
    appendArg(KernelSemanticBit::DispatchThreadId, "__adhd_tid");
    appendArg(KernelSemanticBit::GroupThreadId,    "__adhd_gtid");
    appendArg(KernelSemanticBit::GroupId,          "__adhd_gid");
    appendArg(KernelSemanticBit::GroupIndex,       "__adhd_gidx");
}

struct TypedGpuHandleEntry{
    GpuHandleKind::Enum kind = GpuHandleKind::None;
    MString suffix;
    const TypeRef* elemType = nullptr;
    b8 usesStandard = false;
    b8 usesCoherent = false;
    b8 emitted = false;
};

struct UnitGpuHandleUsages{
    b8 usesSpan = false;
    b8 usesBuffer = false;
    b8 usesStructRwBuffers = false;
    b8 usesRawBuffer = false;
    b8 usesRWRawBuffer = false;
    b8 usesCoherentRwBuffers = false;
    b8 usesParamSpill = false;
    b8 usesSampler = false;
    b8 usesSamplerCmp = false;
    b8 usesAccelStruct = false;
    MVector<TypedGpuHandleEntry> typedHandles;
    MVector<const ClassDecl*> coherentStructs;

    explicit UnitGpuHandleUsages(MetaArena& arena)noexcept
        : typedHandles(arena)
        , coherentStructs(arena)
    {}
};

void RecordClassifiedGpuHandle(
    const GpuHandleKind::Enum hk,
    const TypeRef* const elemType,
    const SlangTypeEmitter& typeEmitter,
    MetaArena& arena,
    UnitGpuHandleUsages& out,
    const b8 fromFieldOrLocal,
    const b8 isGloballyCoherent = false
){
    if(hk == GpuHandleKind::Span){
        out.usesSpan = true;
        if(fromFieldOrLocal)
            out.usesStructRwBuffers = true;
        if(isGloballyCoherent)
            out.usesCoherentRwBuffers = true;
    }
    else if(hk == GpuHandleKind::Buffer){
        out.usesBuffer = true;
        if(fromFieldOrLocal)
            out.usesStructRwBuffers = true;
        if(isGloballyCoherent)
            out.usesCoherentRwBuffers = true;
    }
    else if(hk == GpuHandleKind::RawBuffer){
        out.usesRawBuffer = true;
    }
    else if(hk == GpuHandleKind::RWRawBuffer){
        out.usesRWRawBuffer = true;
        if(fromFieldOrLocal)
            out.usesStructRwBuffers = true;
        if(isGloballyCoherent)
            out.usesCoherentRwBuffers = true;
    }
    else if(hk == GpuHandleKind::Sampler){
        out.usesSampler = true;
    }
    else if(hk == GpuHandleKind::SamplerComparison){
        out.usesSamplerCmp = true;
    }
    else if(hk == GpuHandleKind::AccelStruct){
        out.usesAccelStruct = true;
    }
    else if(hk != GpuHandleKind::None && elemType){
        if(hk == GpuHandleKind::Texture2D || hk == GpuHandleKind::Texture3D || hk == GpuHandleKind::Texture2DArray || hk == GpuHandleKind::TextureCube)
            out.usesSampler = true;
        MString suffix(arena);
        typeEmitter.appendGpuHandleMangledSuffix(suffix, *elemType);
        const b8 markCoherent = isGloballyCoherent
            && (hk == GpuHandleKind::RWTexture2D || hk == GpuHandleKind::RWTexture3D || hk == GpuHandleKind::RWTexture2DArray);
        for(TypedGpuHandleEntry& prev : out.typedHandles){
            if(prev.kind == hk && prev.suffix == suffix){
                if(markCoherent)
                    prev.usesCoherent = true;
                else
                    prev.usesStandard = true;
                return;
            }
        }
        out.typedHandles.push_back(TypedGpuHandleEntry{ hk, Move(suffix), elemType, !markCoherent, markCoherent, false });
    }
}

void RecordGpuHandleTypeRef(
    const TypeRef* type,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    MetaArena& arena,
    UnitGpuHandleUsages& out,
    const b8 fromFieldOrLocal = false,
    const b8 isGloballyCoherent = false,
    const u32 depth = 0u
){
    if(!type || depth > 16u || type->isFuncType)
        return;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const TypeRef& effective = unwrapped ? *unwrapped : *type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    const TypeRef* elemType = (!effective.templateArgs.empty() ? effective.templateArgs[0].type : nullptr);
    RecordClassifiedGpuHandle(hk, elemType, typeEmitter, arena, out, fromFieldOrLocal, isGloballyCoherent);
    for(const TypeArg& targ : effective.templateArgs){
        if(targ.type)
            RecordGpuHandleTypeRef(targ.type, typeEmitter, symbols, arena, out, fromFieldOrLocal, isGloballyCoherent, depth + 1u);
    }
    if(hk == GpuHandleKind::None){
        if(const ClassDecl* cls = symbols.findClass(baseName); cls && !cls->isExtern && !cls->isGpuPipeline){
            if(isGloballyCoherent && GpuPartitionAnalyzer::ContainsGpuHandleField(effective, symbols, true)){
                b8 seenCls = false;
                for(const ClassDecl* prev : out.coherentStructs){
                    if(prev == cls){
                        seenCls = true;
                        break;
                    }
                }
                if(!seenCls)
                    out.coherentStructs.push_back(cls);
            }
            for(const FieldDecl* f : cls->fields){
                if(f && !f->isStatic && f->type)
                    RecordGpuHandleTypeRef(f->type, typeEmitter, symbols, arena, out, true, isGloballyCoherent || f->isGloballyCoherent, depth + 1u);
            }
        }
    }
}

void RecordGpuHandleStmt(
    const Stmt& stmt,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    MetaArena& arena,
    UnitGpuHandleUsages& out
);

void RecordGpuHandleExpr(
    const Expr& expr,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    MetaArena& arena,
    UnitGpuHandleUsages& out
){
    if(expr.targetType)
        RecordGpuHandleTypeRef(expr.targetType, typeEmitter, symbols, arena, out, true);
    if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall){
        const MStringView baseCallee = symbols.resolveBaseTypeName(expr.lhs->text);
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee);
        if(hk != GpuHandleKind::None){
            const TypeRef* elemType = (!expr.callTemplateArgs.empty() ? expr.callTemplateArgs[0].type : nullptr);
            RecordClassifiedGpuHandle(hk, elemType, typeEmitter, arena, out, true);
        }
        for(const TypeArg& targ : expr.callTemplateArgs){
            if(targ.type)
                RecordGpuHandleTypeRef(targ.type, typeEmitter, symbols, arena, out, true);
        }
    }
    if(expr.lhs)
        RecordGpuHandleExpr(*expr.lhs, typeEmitter, symbols, arena, out);
    if(expr.rhs)
        RecordGpuHandleExpr(*expr.rhs, typeEmitter, symbols, arena, out);
    for(const Expr* arg : expr.arguments){
        if(arg)
            RecordGpuHandleExpr(*arg, typeEmitter, symbols, arena, out);
    }
    for(const Stmt* s : expr.lambdaBody){
        if(s)
            RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
    }
}

void RecordGpuHandleStmt(
    const Stmt& stmt,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    MetaArena& arena,
    UnitGpuHandleUsages& out
){
    if(stmt.varType)
        RecordGpuHandleTypeRef(stmt.varType, typeEmitter, symbols, arena, out, true);
    if(stmt.inferredAutoType)
        RecordGpuHandleTypeRef(stmt.inferredAutoType, typeEmitter, symbols, arena, out, true);
    if(stmt.initStmt)
        RecordGpuHandleStmt(*stmt.initStmt, typeEmitter, symbols, arena, out);
    if(stmt.condition)
        RecordGpuHandleExpr(*stmt.condition, typeEmitter, symbols, arena, out);
    if(stmt.stepExpr)
        RecordGpuHandleExpr(*stmt.stepExpr, typeEmitter, symbols, arena, out);
    if(stmt.expr)
        RecordGpuHandleExpr(*stmt.expr, typeEmitter, symbols, arena, out);
    for(const Expr* arg : stmt.arguments){
        if(arg)
            RecordGpuHandleExpr(*arg, typeEmitter, symbols, arena, out);
    }
    for(const Stmt* s : stmt.statements){
        if(s)
            RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
    }
    for(const Stmt* s : stmt.elseStatements){
        if(s)
            RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
    }
    for(const SwitchCase& sc : stmt.switchCases){
        if(sc.matchExpr)
            RecordGpuHandleExpr(*sc.matchExpr, typeEmitter, symbols, arena, out);
        for(const Stmt* s : sc.statements){
            if(s)
                RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
        }
    }
}

void CollectUnitGpuHandleUsages(
    const TranslationUnit& unit,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    MetaArena& arena,
    UnitGpuHandleUsages& out
){
    for(const TypeAliasDecl* a : unit.typeAliases){
        if(a && a->isGpuReachable)
            RecordGpuHandleTypeRef(a->aliasedType, typeEmitter, symbols, arena, out, false);
    }
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && sg->isGpuReachable && sg->type)
            RecordGpuHandleTypeRef(sg->type, typeEmitter, symbols, arena, out, true);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable)
            continue;
        if(cls->isGpuPipeline && GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(*cls, symbols, arena) > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
            out.usesParamSpill = true;
        for(const FieldDecl* f : cls->fields){
            if(f)
                RecordGpuHandleTypeRef(f->type, typeEmitter, symbols, arena, out, true, f->isGloballyCoherent);
        }
        for(const MethodDecl* m : cls->methods){
            if(!m || !m->isGpuReachable)
                continue;
            RecordGpuHandleTypeRef(m->returnType, typeEmitter, symbols, arena, out, false);
            for(const ParamDecl& p : m->params)
                RecordGpuHandleTypeRef(p.type, typeEmitter, symbols, arena, out, false, p.isGloballyCoherent);
            if(!m->isExtern && m->hasBody){
                for(const Stmt* s : m->body){
                    if(s)
                        RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
                }
            }
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isGpuReachable)
            continue;
        if(fn->isGpuKernel && GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(*fn, symbols) > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
            out.usesParamSpill = true;
        RecordGpuHandleTypeRef(fn->returnType, typeEmitter, symbols, arena, out, false);
        for(const ParamDecl& p : fn->params)
            RecordGpuHandleTypeRef(p.type, typeEmitter, symbols, arena, out, false, p.isGloballyCoherent);
        if(!fn->isExtern && fn->hasBody){
            for(const Stmt* s : fn->body){
                if(s)
                    RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
            }
        }
    }
}

void AppendVkBindingDecl(
    MString& out,
    const b8 isAliasedBinding,
    const u32 binding,
    const u32 set,
    const MStringView declSuffix
){
    if(isAliasedBinding)
        out.append("[allow(\"parameter-bindings-overlap\")]\r\n");
    out.append("[[vk::binding(");
    AppendUnsignedDecimal(out, binding);
    out.append(", ");
    AppendUnsignedDecimal(out, set);
    out.append(")]] ");
    out.append(declSuffix);
}

void EmitBindlessBufferPreamble(
    MString& out,
    const b8 emitSpan,
    const b8 emitBuffer,
    const b8 emitRawBuffer,
    const b8 emitRWRawBuffer,
    const b8 needRoBuffers,
    const b8 needRwBuffers,
    const b8 coherentRwBuffers,
    const b8 isAliasedBinding
){
    const u32 storageBinding = Core::s_DefaultBindlessHeapAbi.storageBufferBinding;
    const u32 resourceSet = Core::s_DefaultBindlessHeapAbi.resourceSetIndex;
    if(needRwBuffers){
        AppendVkBindingDecl(out, isAliasedBinding, storageBinding, resourceSet, "RWByteAddressBuffer __adhd_gpu_rw_buffers[];\r\n");
        if(coherentRwBuffers)
            AppendVkBindingDecl(out, isAliasedBinding, storageBinding, resourceSet, "globallycoherent RWByteAddressBuffer __adhd_gpu_rw_buffers_coherent[];\r\n");
    }
    if(needRoBuffers)
        AppendVkBindingDecl(out, isAliasedBinding, storageBinding, resourceSet, "ByteAddressBuffer __adhd_gpu_ro_buffers[];\r\n");
    out.append("\r\n");

    const auto emitTypedBufferAtomicExtensions = [&](const MStringView structName, const MStringView arrName, const b8 hasSpanFields){
        const MStringView offsetPrefix = hasSpanFields ? MStringView("byteOffset + ") : MStringView("");
        struct AtomicOpPair{ MStringView method; MStringView intrinsic; };
        static constexpr AtomicOpPair kAllIntOps[] = {
            { "atomicAdd",      "InterlockedAdd" },
            { "atomicMin",      "InterlockedMin" },
            { "atomicMax",      "InterlockedMax" },
            { "atomicAnd",      "InterlockedAnd" },
            { "atomicOr",       "InterlockedOr" },
            { "atomicXor",      "InterlockedXor" },
            { "atomicExchange", "InterlockedExchange" },
        };
        static constexpr AtomicOpPair kBitwiseAndAddOps[] = {
            { "atomicAdd",      "InterlockedAdd" },
            { "atomicAnd",      "InterlockedAnd" },
            { "atomicOr",       "InterlockedOr" },
            { "atomicXor",      "InterlockedXor" },
            { "atomicExchange", "InterlockedExchange" },
        };

        // uint specialization
        out.append("extension ").append(structName).append("<uint>\r\n{\r\n");
        for(const AtomicOpPair& op : kAllIntOps){
            out.append("    uint ").append(op.method).append("(uint i, uint value) { uint prev = 0u; ")
                .append(arrName).append("[NonUniformResourceIndex(slot)].").append(op.intrinsic)
                .append("(").append(offsetPrefix).append("i * 4u, value, prev); return prev; }\r\n");
        }
        out.append("    uint atomicCompareExchange(uint i, uint compareValue, uint newValue) { uint prev = 0u; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange(")
            .append(offsetPrefix).append("i * 4u, compareValue, newValue, prev); return prev; }\r\n};\r\n\r\n");

        // int specialization
        out.append("extension ").append(structName).append("<int>\r\n{\r\n");
        for(const AtomicOpPair& op : kBitwiseAndAddOps){
            out.append("    int ").append(op.method).append("(uint i, int value) { uint prev = 0u; ")
                .append(arrName).append("[NonUniformResourceIndex(slot)].").append(op.intrinsic)
                .append("(").append(offsetPrefix).append("i * 4u, asuint(value), prev); return asint(prev); }\r\n");
        }
        out.append("    int atomicCompareExchange(uint i, int compareValue, int newValue) { uint prev = 0u; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange(")
            .append(offsetPrefix).append("i * 4u, asuint(compareValue), asuint(newValue), prev); return asint(prev); }\r\n");
        const auto emitCasCmp32 = [&](const MStringView methodName, const MStringView elemT, const MStringView cmpOp, const MStringView loadCast, const MStringView toU32, const MStringView fromU32){
            out.append("    ").append(elemT).append(" ").append(methodName).append("(uint i, ").append(elemT).append(" value) { uint off = ")
                .append(offsetPrefix).append("i * 4u; uint slotIdx = NonUniformResourceIndex(slot); for(;;) { ")
                .append(elemT).append(" cur = ").append(loadCast).append("(").append(arrName).append("[slotIdx].Load(off)); if(!(value ")
                .append(cmpOp).append(" cur)) return cur; uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, ")
                .append(toU32).append("(cur), ").append(toU32).append("(value), prev); if(prev == ").append(toU32).append("(cur)) return ")
                .append(fromU32).append("(prev); } }\r\n");
        };
        emitCasCmp32("atomicMin", "int", "<", "asint", "asuint", "asint");
        emitCasCmp32("atomicMax", "int", ">", "asint", "asuint", "asint");
        out.append("};\r\n\r\n");

        // uint64_t specialization
        out.append("extension ").append(structName).append("<uint64_t>\r\n{\r\n");
        for(const AtomicOpPair& op : kAllIntOps){
            out.append("    uint64_t ").append(op.method).append("(uint i, uint64_t value) { uint64_t prev = 0ull; ")
                .append(arrName).append("[NonUniformResourceIndex(slot)].").append(op.intrinsic)
                .append("64(").append(offsetPrefix).append("i * 8u, value, prev); return prev; }\r\n");
        }
        out.append("    uint64_t atomicCompareExchange(uint i, uint64_t compareValue, uint64_t newValue) { uint64_t prev = 0ull; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange64(")
            .append(offsetPrefix).append("i * 8u, compareValue, newValue, prev); return prev; }\r\n};\r\n\r\n");

        // int64_t specialization
        out.append("extension ").append(structName).append("<int64_t>\r\n{\r\n");
        for(const AtomicOpPair& op : kBitwiseAndAddOps){
            out.append("    int64_t ").append(op.method).append("(uint i, int64_t value) { uint64_t prev = 0ull; ")
                .append(arrName).append("[NonUniformResourceIndex(slot)].").append(op.intrinsic)
                .append("64(").append(offsetPrefix).append("i * 8u, uint64_t(value), prev); return int64_t(prev); }\r\n");
        }
        out.append("    int64_t atomicCompareExchange(uint i, int64_t compareValue, int64_t newValue) { uint64_t prev = 0ull; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange64(")
            .append(offsetPrefix).append("i * 8u, uint64_t(compareValue), uint64_t(newValue), prev); return int64_t(prev); }\r\n");
        for(const MStringView methodName : Array<MStringView, 2>{{"atomicMin", "atomicMax"}}){
            const MStringView cmpOp = (methodName == "atomicMin") ? MStringView("<") : MStringView(">");
            out.append("    int64_t ").append(methodName).append("(uint i, int64_t value) { uint off = ")
                .append(offsetPrefix).append("i * 8u; uint slotIdx = NonUniformResourceIndex(slot); for(;;) { int64_t cur = int64_t(")
                .append(arrName).append("[slotIdx].Load<uint64_t>(off)); if(!(value ").append(cmpOp)
                .append(" cur)) return cur; uint64_t prev = 0ull; ").append(arrName)
                .append("[slotIdx].InterlockedCompareExchange64(off, uint64_t(cur), uint64_t(value), prev); if(prev == uint64_t(cur)) return int64_t(prev); } }\r\n");
        }
        out.append("};\r\n\r\n");

        // float specialization
        out.append("extension ").append(structName).append("<float>\r\n{\r\n");
        out.append("    float atomicAdd(uint i, float value) { float prev = 0.0f; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedAddF32(")
            .append(offsetPrefix).append("i * 4u, value, prev); return prev; }\r\n");
        out.append("    float atomicExchange(uint i, float value) { uint prev = 0u; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedExchange(")
            .append(offsetPrefix).append("i * 4u, asuint(value), prev); return asfloat(prev); }\r\n");
        emitCasCmp32("atomicMin", "float", "<", "asfloat", "asuint", "asfloat");
        emitCasCmp32("atomicMax", "float", ">", "asfloat", "asuint", "asfloat");
        out.append("};\r\n\r\n");
    };

    const auto emitRawAtomicMethods = [&](const MStringView arrName){
        struct AtomicOpPair{ MStringView method; MStringView intrinsic; };
        static constexpr AtomicOpPair kBinaryAtomics[] = {
            { "atomicAdd", "InterlockedAdd" },
            { "atomicMin", "InterlockedMin" },
            { "atomicMax", "InterlockedMax" },
            { "atomicAnd", "InterlockedAnd" },
            { "atomicOr", "InterlockedOr" },
            { "atomicXor", "InterlockedXor" },
            { "atomicExchange", "InterlockedExchange" },
        };
        for(const AtomicOpPair& op : kBinaryAtomics){
            out.append("    uint ").append(op.method).append("(uint byteOffset, uint value) { uint prev = 0u; ")
                .append(arrName).append("[NonUniformResourceIndex(slot)].")
                .append(op.intrinsic).append("(byteOffset, value, prev); return prev; }\r\n");
        }
        out.append("    uint atomicCompareExchange(uint byteOffset, uint compareValue, uint newValue) { uint prev = 0u; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange(byteOffset, compareValue, newValue, prev); return prev; }\r\n");
        for(const AtomicOpPair& op : kBinaryAtomics){
            out.append("    uint64_t ").append(op.method).append("64(uint byteOffset, uint64_t value) { uint64_t prev = 0ull; ")
                .append(arrName).append("[NonUniformResourceIndex(slot)].")
                .append(op.intrinsic).append("64(byteOffset, value, prev); return prev; }\r\n");
        }
        out.append("    uint64_t atomicCompareExchange64(uint byteOffset, uint64_t compareValue, uint64_t newValue) { uint64_t prev = 0ull; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange64(byteOffset, compareValue, newValue, prev); return prev; }\r\n");
        out.append("    float atomicAddF32(uint byteOffset, float value) { float prev = 0.0f; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedAddF32(byteOffset, value, prev); return prev; }\r\n");
    };

    const auto emitBufStruct = [&](const MStringView structName, const b8 hasSpanFields, const b8 isRw, const b8 isCoherent){
        const MStringView arrName = isRw
            ? (isCoherent ? MStringView("__adhd_gpu_rw_buffers_coherent") : MStringView("__adhd_gpu_rw_buffers"))
            : MStringView("__adhd_gpu_ro_buffers");
        const MStringView offsetPrefix = hasSpanFields ? MStringView("byteOffset + ") : MStringView("");
        out.append("struct ").append(structName).append("<T>\r\n{\r\n");
        out.append("    uint slot;\r\n");
        if(hasSpanFields){
            out.append("    uint count;\r\n");
            out.append("    uint byteOffset;\r\n");
            out.append("    static ").append(structName).append("<T> __make(uint inSlot, uint inCount, uint inByteOffset = 0u) { ")
                .append(structName).append("<T> r; r.slot = inSlot; r.count = inCount; r.byteOffset = inByteOffset; return r; }\r\n");
            out.append("    uint size() { return count; }\r\n");
            out.append("    bool empty() { return count == 0u; }\r\n");
        }
        else{
            out.append("    static ").append(structName).append("<T> __make(uint inSlot) { ")
                .append(structName).append("<T> r; r.slot = inSlot; return r; }\r\n");
        }
        out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
        out.append("    T loadUniform(uint i) { return ").append(arrName).append("[slot].Load<T>(").append(offsetPrefix).append("i * sizeof(T)); }\r\n");
        if(isRw)
            out.append("    void storeUniform(uint i, T value) { ").append(arrName).append("[slot].Store<T>(").append(offsetPrefix).append("i * sizeof(T), value); }\r\n");
        out.append("    __subscript(uint i) -> T\r\n    {\r\n");
        out.append("        get { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load<T>(").append(offsetPrefix).append("i * sizeof(T)); }\r\n");
        if(isRw)
            out.append("        set { ").append(arrName).append("[NonUniformResourceIndex(slot)].Store<T>(").append(offsetPrefix).append("i * sizeof(T), newValue); }\r\n");
        out.append("    }\r\n};\r\n\r\n");
        if(isRw)
            emitTypedBufferAtomicExtensions(structName, arrName, hasSpanFields);
    };
    if(emitSpan){
        emitBufStruct("__AdhdGpuSpanRO", true, false, false);
        emitBufStruct("__AdhdGpuSpanRW", true, true, false);
        if(coherentRwBuffers)
            emitBufStruct("__AdhdGpuSpanRWCoherent", true, true, true);
        out.append("extension<T> __AdhdGpuSpanRO<T>\r\n{\r\n");
        out.append("    __implicit_conversion(0)\r\n    __init(__AdhdGpuSpanRW<T> src) { slot = src.slot; count = src.count; byteOffset = src.byteOffset; }\r\n");
        if(coherentRwBuffers)
            out.append("    __implicit_conversion(0)\r\n    __init(__AdhdGpuSpanRWCoherent<T> src) { slot = src.slot; count = src.count; byteOffset = src.byteOffset; }\r\n");
        out.append("};\r\n\r\n");
    }
    if(emitBuffer){
        emitBufStruct("__AdhdGpuBufferRO", false, false, false);
        emitBufStruct("__AdhdGpuBufferRW", false, true, false);
        if(coherentRwBuffers)
            emitBufStruct("__AdhdGpuBufferRWCoherent", false, true, true);
        out.append("extension<T> __AdhdGpuBufferRO<T>\r\n{\r\n");
        out.append("    __implicit_conversion(0)\r\n    __init(__AdhdGpuBufferRW<T> src) { slot = src.slot; }\r\n");
        if(coherentRwBuffers)
            out.append("    __implicit_conversion(0)\r\n    __init(__AdhdGpuBufferRWCoherent<T> src) { slot = src.slot; }\r\n");
        out.append("};\r\n\r\n");
    }

    const auto emitRawStruct = [&](const MStringView structName, const b8 isRw, const b8 isCoherent){
        const MStringView arrName = isRw
            ? (isCoherent ? MStringView("__adhd_gpu_rw_buffers_coherent") : MStringView("__adhd_gpu_rw_buffers"))
            : MStringView("__adhd_gpu_ro_buffers");
        out.append("struct ").append(structName).append("\r\n{\r\n");
        out.append("    uint slot;\r\n");
        out.append("    static ").append(structName).append(" __make(uint inSlot) { ").append(structName).append(" r; r.slot = inSlot; return r; }\r\n");
        out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
        out.append("    T load<T>(uint byteOffset) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load<T>(byteOffset); }\r\n");
        out.append("    T loadUniform<T>(uint byteOffset) { return ").append(arrName).append("[slot].Load<T>(byteOffset); }\r\n");
        out.append("    uint loadU32(uint byteOffset) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load(byteOffset); }\r\n");
        out.append("    uint loadU32Uniform(uint byteOffset) { return ").append(arrName).append("[slot].Load(byteOffset); }\r\n");
        out.append("    uint2 loadU32x2(uint byteOffset) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load2(byteOffset); }\r\n");
        out.append("    uint2 loadU32x2Uniform(uint byteOffset) { return ").append(arrName).append("[slot].Load2(byteOffset); }\r\n");
        out.append("    uint3 loadU32x3(uint byteOffset) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load3(byteOffset); }\r\n");
        out.append("    uint3 loadU32x3Uniform(uint byteOffset) { return ").append(arrName).append("[slot].Load3(byteOffset); }\r\n");
        out.append("    uint4 loadU32x4(uint byteOffset) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load4(byteOffset); }\r\n");
        out.append("    uint4 loadU32x4Uniform(uint byteOffset) { return ").append(arrName).append("[slot].Load4(byteOffset); }\r\n");
        if(isRw){
            out.append("    void store<T>(uint byteOffset, T value) { ").append(arrName).append("[NonUniformResourceIndex(slot)].Store<T>(byteOffset, value); }\r\n");
            out.append("    void storeUniform<T>(uint byteOffset, T value) { ").append(arrName).append("[slot].Store<T>(byteOffset, value); }\r\n");
            out.append("    void storeU32(uint byteOffset, uint v) { ").append(arrName).append("[NonUniformResourceIndex(slot)].Store(byteOffset, v); }\r\n");
            out.append("    void storeU32Uniform(uint byteOffset, uint v) { ").append(arrName).append("[slot].Store(byteOffset, v); }\r\n");
            out.append("    void storeU32x2(uint byteOffset, uint2 v) { ").append(arrName).append("[NonUniformResourceIndex(slot)].Store2(byteOffset, v); }\r\n");
            out.append("    void storeU32x2Uniform(uint byteOffset, uint2 v) { ").append(arrName).append("[slot].Store2(byteOffset, v); }\r\n");
            out.append("    void storeU32x3(uint byteOffset, uint3 v) { ").append(arrName).append("[NonUniformResourceIndex(slot)].Store3(byteOffset, v); }\r\n");
            out.append("    void storeU32x3Uniform(uint byteOffset, uint3 v) { ").append(arrName).append("[slot].Store3(byteOffset, v); }\r\n");
            out.append("    void storeU32x4(uint byteOffset, uint4 v) { ").append(arrName).append("[NonUniformResourceIndex(slot)].Store4(byteOffset, v); }\r\n");
            out.append("    void storeU32x4Uniform(uint byteOffset, uint4 v) { ").append(arrName).append("[slot].Store4(byteOffset, v); }\r\n");
            emitRawAtomicMethods(arrName);
        }
        out.append("};\r\n\r\n");
    };
    if(emitRawBuffer)
        emitRawStruct("__AdhdGpuRawBuffer", false, false);
    if(emitRWRawBuffer){
        emitRawStruct("__AdhdGpuRWRawBuffer", true, false);
        if(coherentRwBuffers)
            emitRawStruct("__AdhdGpuRWRawBufferCoherent", true, true);
    }
}

[[nodiscard]] u32 Texture2DArrayBindingIndex(const SymbolTable& symbols, const TypeRef* elemType)noexcept{
    if(!elemType)
        return Core::s_DefaultBindlessHeapAbi.sampledImage2DArrayBinding;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(elemType);
    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : elemType->name);
    return BuiltinTypeSemantics::ClassifyGpuTextureElement(baseName) == GpuTextureElementCategory::UInt
        ? Core::s_DefaultBindlessHeapAbi.sampledImage2DArrayUintBinding
        : Core::s_DefaultBindlessHeapAbi.sampledImage2DArrayBinding;
}

void EmitTypedTextureOrSamplerHandleDecl(
    MString& out,
    const TypedGpuHandleEntry& entry,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const MStringView qualifyNamespace,
    const b8 isAliasedBinding,
    const b8 hasCmpSampler
){
    MString slangT(out.get_allocator().arena());
    if(entry.elemType)
        typeEmitter.emitType(slangT, *entry.elemType, qualifyNamespace, true);

    auto appendBinding = [&](const u32 b, const u32 s, const MStringView slangResType, const MStringView arrName){
        if(isAliasedBinding)
            out.append("[allow(\"parameter-bindings-overlap\")]\r\n");
        out.append("[[vk::binding(");
        AppendUnsignedDecimal(out, b);
        out.append(", ");
        AppendUnsignedDecimal(out, s);
        out.append(")]] ");
        out.append(slangResType).push_back(' ');
        out.append(arrName).append("[];\r\n");
    };

    auto emitGetDimensions = [&](const MString& arrName, const u32 dimCount, const b8 hasMipLevelOverload){
        if(dimCount == 2u){
            out.append("    uint2 getDimensions() { uint w = 0u; uint h = 0u; ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(w, h); return uint2(w, h); }\r\n");
            if(hasMipLevelOverload)
                out.append("    uint2 getDimensions(uint mipLevel) { uint w = 0u; uint h = 0u; uint levels = 0u; ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(mipLevel, w, h, levels); return uint2(w, h); }\r\n");
        }
        else{
            out.append("    uint3 getDimensions() { uint w = 0u; uint h = 0u; uint d = 0u; ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(w, h, d); return uint3(w, h, d); }\r\n");
            if(hasMipLevelOverload)
                out.append("    uint3 getDimensions(uint mipLevel) { uint w = 0u; uint h = 0u; uint d = 0u; uint levels = 0u; ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(mipLevel, w, h, d, levels); return uint3(w, h, d); }\r\n");
        }
    };

    auto emitRWTexture = [&](const MStringView resTypePrefix, const MStringView arrPrefix, const MStringView structPrefix, const MStringView coordType, const u32 dimCount){
        const auto emitVariant = [&](const b8 coherent){
            MString resT(out.get_allocator().arena());
            if(coherent)
                resT.append("globallycoherent ");
            resT.append(resTypePrefix).push_back('<');
            resT.append(slangT.data(), slangT.size()).push_back('>');
            MString arrName(out.get_allocator().arena());
            arrName.append(arrPrefix);
            if(coherent)
                arrName.append("coherent_");
            arrName.append(entry.suffix);
            MString fullStruct(out.get_allocator().arena());
            fullStruct.append(structPrefix);
            if(coherent)
                fullStruct.append("Coherent_");
            fullStruct.append(entry.suffix);
            appendBinding(Core::s_DefaultBindlessHeapAbi.storageImageBinding, Core::s_DefaultBindlessHeapAbi.resourceSetIndex, resT, arrName);
            out.append("struct ").append(fullStruct).append("\r\n{\r\n");
            out.append("    uint slot;\r\n");
            out.append("    static ").append(fullStruct).append(" __make(uint inSlot) { ").append(fullStruct).append(" r; r.slot = inSlot; return r; }\r\n");
            out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
            emitGetDimensions(arrName, dimCount, false);
            out.append("    ").append(slangT).append(" load(").append(coordType).append(" coord) { return ").append(arrName).append("[NonUniformResourceIndex(slot)][coord]; }\r\n");
            out.append("    ").append(slangT).append(" loadUniform(").append(coordType).append(" coord) { return ").append(arrName).append("[slot][coord]; }\r\n");
            out.append("    void store(").append(coordType).append(" coord, ").append(slangT).append(" value) { ").append(arrName).append("[NonUniformResourceIndex(slot)][coord] = value; }\r\n");
            out.append("    void storeUniform(").append(coordType).append(" coord, ").append(slangT).append(" value) { ").append(arrName).append("[slot][coord] = value; }\r\n");
            if(slangT == "uint" || slangT == "int" || slangT == "uint64_t" || slangT == "int64_t"){
                struct TexAtomicOp{ MStringView method; MStringView intrinsic; };
                static constexpr TexAtomicOp kTexAtomics[] = {
                    { "atomicAdd", "InterlockedAdd" },
                    { "atomicMin", "InterlockedMin" },
                    { "atomicMax", "InterlockedMax" },
                    { "atomicAnd", "InterlockedAnd" },
                    { "atomicOr", "InterlockedOr" },
                    { "atomicXor", "InterlockedXor" },
                    { "atomicExchange", "InterlockedExchange" },
                };
                for(const TexAtomicOp& op : kTexAtomics){
                    out.append("    ").append(slangT).append(" ").append(op.method).append("(").append(coordType).append(" coord, ").append(slangT).append(" value) { ").append(slangT).append(" prev = ").append(slangT).append("(0); ")
                        .append(op.intrinsic).append("(").append(arrName).append("[NonUniformResourceIndex(slot)][coord], value, prev); return prev; }\r\n");
                }
                out.append("    ").append(slangT).append(" atomicCompareExchange(").append(coordType).append(" coord, ").append(slangT).append(" compareValue, ").append(slangT).append(" newValue) { ").append(slangT).append(" prev = ").append(slangT).append("(0); InterlockedCompareExchange(")
                    .append(arrName).append("[NonUniformResourceIndex(slot)][coord], compareValue, newValue, prev); return prev; }\r\n");
            }
            else if(slangT == "float"){
                struct TexAtomicOp{ MStringView method; MStringView intrinsic; };
                static constexpr TexAtomicOp kFloatTexAtomics[] = {
                    { "atomicAdd", "InterlockedAdd" },
                    { "atomicMin", "InterlockedMin" },
                    { "atomicMax", "InterlockedMax" },
                    { "atomicExchange", "InterlockedExchange" },
                };
                for(const TexAtomicOp& op : kFloatTexAtomics){
                    out.append("    float ").append(op.method).append("(").append(coordType).append(" coord, float value) { float prev = 0.0f; ")
                        .append(op.intrinsic).append("(").append(arrName).append("[NonUniformResourceIndex(slot)][coord], value, prev); return prev; }\r\n");
                }
            }
            out.append("    __subscript(").append(coordType).append(" coord) -> ").append(slangT).append("\r\n    {\r\n");
            out.append("        get { return ").append(arrName).append("[NonUniformResourceIndex(slot)][coord]; }\r\n");
            out.append("        set { ").append(arrName).append("[NonUniformResourceIndex(slot)][coord] = newValue; }\r\n");
            out.append("    }\r\n};\r\n\r\n");
        };
        const b8 needStd = entry.usesStandard || !entry.usesCoherent;
        if(needStd)
            emitVariant(false);
        if(entry.usesCoherent)
            emitVariant(true);
    };

    auto emitSampledTexture = [&](
        const MStringView resTypePrefix,
        const MStringView arrPrefix,
        const MStringView structPrefix,
        const u32 bindingSlot,
        const MStringView uvType,
        const MStringView gradType,
        const MStringView loadCoordType,
        const u32 dimCount,
        const b8 hasSample,
        const b8 hasGather,
        const b8 hasSampleCmp
    ){
        MString resT(out.get_allocator().arena());
        resT.append(resTypePrefix).push_back('<');
        resT.append(slangT.data(), slangT.size()).push_back('>');
        MString arrName(out.get_allocator().arena());
        arrName.append(arrPrefix).append(entry.suffix);
        appendBinding(bindingSlot, Core::s_DefaultBindlessHeapAbi.resourceSetIndex, resT, arrName);
        MStringView gatherRetType = "float4";
        if(entry.elemType){
            const TypeRef* elemUnwrapped = symbols.unwrapTypeAlias(entry.elemType);
            const MStringView elemBase = symbols.resolveBaseTypeName(elemUnwrapped ? elemUnwrapped->name : entry.elemType->name);
            const GpuTextureElementCategory::Enum elemCat = BuiltinTypeSemantics::ClassifyGpuTextureElement(elemBase);
            if(elemCat == GpuTextureElementCategory::UInt)
                gatherRetType = "uint4";
            else if(elemCat == GpuTextureElementCategory::SInt)
                gatherRetType = "int4";
        }
        out.append("struct ").append(structPrefix).append(entry.suffix).append("\r\n{\r\n");
        out.append("    uint slot;\r\n");
        out.append("    static ").append(structPrefix).append(entry.suffix).append(" __make(uint inSlot) { ").append(structPrefix).append(entry.suffix).append(" r; r.slot = inSlot; return r; }\r\n");
        out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
        emitGetDimensions(arrName, dimCount, true);
        if(hasSample){
            out.append("    ").append(slangT).append(" sample(__AdhdGpuSampler s, ").append(uvType).append(" uv) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Sample(__adhd_gpu_samplers[NonUniformResourceIndex(s.slot)], uv); }\r\n");
            out.append("    ").append(slangT).append(" sampleUniform(__AdhdGpuSampler s, ").append(uvType).append(" uv) { return ").append(arrName).append("[slot].Sample(__adhd_gpu_samplers[s.slot], uv); }\r\n");
            out.append("    ").append(slangT).append(" sampleBias(__AdhdGpuSampler s, ").append(uvType).append(" uv, float bias) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].SampleBias(__adhd_gpu_samplers[NonUniformResourceIndex(s.slot)], uv, bias); }\r\n");
            out.append("    ").append(slangT).append(" sampleBiasUniform(__AdhdGpuSampler s, ").append(uvType).append(" uv, float bias) { return ").append(arrName).append("[slot].SampleBias(__adhd_gpu_samplers[s.slot], uv, bias); }\r\n");
        }
        if(hasGather){
            struct GatherPair{ MStringView method; MStringView uniformMethod; MStringView hlslName; };
            static constexpr GatherPair kGathers[] = {
                { "gatherRed",   "gatherRedUniform",   "GatherRed" },
                { "gatherGreen", "gatherGreenUniform", "GatherGreen" },
                { "gatherBlue",  "gatherBlueUniform",  "GatherBlue" },
                { "gatherAlpha", "gatherAlphaUniform", "GatherAlpha" },
            };
            for(const GatherPair& gp : kGathers){
                out.append("    ").append(gatherRetType).append(" ").append(gp.method).append("(__AdhdGpuSampler s, ").append(uvType).append(" uv) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].").append(gp.hlslName).append("(__adhd_gpu_samplers[NonUniformResourceIndex(s.slot)], uv); }\r\n");
                out.append("    ").append(gatherRetType).append(" ").append(gp.uniformMethod).append("(__AdhdGpuSampler s, ").append(uvType).append(" uv) { return ").append(arrName).append("[slot].").append(gp.hlslName).append("(__adhd_gpu_samplers[s.slot], uv); }\r\n");
            }
        }
        out.append("    ").append(slangT).append(" sampleLevel(__AdhdGpuSampler s, ").append(uvType).append(" uv, float lod) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].SampleLevel(__adhd_gpu_samplers[NonUniformResourceIndex(s.slot)], uv, lod); }\r\n");
        out.append("    ").append(slangT).append(" sampleLevelUniform(__AdhdGpuSampler s, ").append(uvType).append(" uv, float lod) { return ").append(arrName).append("[slot].SampleLevel(__adhd_gpu_samplers[s.slot], uv, lod); }\r\n");
        out.append("    ").append(slangT).append(" sampleGrad(__AdhdGpuSampler s, ").append(uvType).append(" uv, ").append(gradType).append(" ddxVal, ").append(gradType).append(" ddyVal) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].SampleGrad(__adhd_gpu_samplers[NonUniformResourceIndex(s.slot)], uv, ddxVal, ddyVal); }\r\n");
        out.append("    ").append(slangT).append(" sampleGradUniform(__AdhdGpuSampler s, ").append(uvType).append(" uv, ").append(gradType).append(" ddxVal, ").append(gradType).append(" ddyVal) { return ").append(arrName).append("[slot].SampleGrad(__adhd_gpu_samplers[s.slot], uv, ddxVal, ddyVal); }\r\n");
        if(hasSampleCmp && hasCmpSampler){
            out.append("    float sampleCmpLevelZero(__AdhdGpuSamplerComparison s, ").append(uvType).append(" uv, float cmp) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].SampleCmpLevelZero(__adhd_gpu_cmp_samplers[NonUniformResourceIndex(s.slot)], uv, cmp); }\r\n");
            out.append("    float sampleCmpLevelZeroUniform(__AdhdGpuSamplerComparison s, ").append(uvType).append(" uv, float cmp) { return ").append(arrName).append("[slot].SampleCmpLevelZero(__adhd_gpu_cmp_samplers[s.slot], uv, cmp); }\r\n");
        }
        if(!loadCoordType.empty()){
            out.append("    ").append(slangT).append(" load(").append(loadCoordType).append(" coord) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load(coord); }\r\n");
            out.append("    ").append(slangT).append(" loadUniform(").append(loadCoordType).append(" coord) { return ").append(arrName).append("[slot].Load(coord); }\r\n");
        }
        out.append("};\r\n\r\n");
    };

    if(entry.kind == GpuHandleKind::Constant){
        out.append("struct __AdhdUboWrap_").append(entry.suffix).append(" { ").append(slangT).append(" value; };\r\n");
        MString cbType(out.get_allocator().arena());
        cbType.append("ConstantBuffer<__AdhdUboWrap_").append(entry.suffix).append(", ScalarDataLayout>");
        MString arrName(out.get_allocator().arena());
        arrName.append("__adhd_gpu_ubo_").append(entry.suffix);
        appendBinding(Core::s_DefaultBindlessHeapAbi.uniformBufferBinding, Core::s_DefaultBindlessHeapAbi.resourceSetIndex, cbType, arrName);
        out.append("struct __AdhdGpuConstant_").append(entry.suffix).append("\r\n{\r\n");
        out.append("    uint slot;\r\n");
        out.append("    static __AdhdGpuConstant_").append(entry.suffix).append(" __make(uint inSlot) { __AdhdGpuConstant_").append(entry.suffix).append(" r; r.slot = inSlot; return r; }\r\n");
        out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
        out.append("    ").append(slangT).append(" load() { return ").append(arrName).append("[NonUniformResourceIndex(slot)].value; }\r\n");
        out.append("    ").append(slangT).append(" loadUniform() { return ").append(arrName).append("[slot].value; }\r\n};\r\n\r\n");
        return;
    }
    if(entry.kind == GpuHandleKind::Texture2D){
        emitSampledTexture("Texture2D", "__adhd_gpu_tex2d_", "__AdhdGpuTexture2D_", Core::s_DefaultBindlessHeapAbi.sampledImageBinding, "float2", "float2", "int3", 2u, true, true, true);
        return;
    }
    if(entry.kind == GpuHandleKind::RWTexture2D){
        emitRWTexture("RWTexture2D", "__adhd_gpu_rwtex2d_", "__AdhdGpuRWTexture2D_", "uint2", 2u);
        return;
    }
    if(entry.kind == GpuHandleKind::Texture3D){
        emitSampledTexture("Texture3D", "__adhd_gpu_tex3d_", "__AdhdGpuTexture3D_", Core::s_DefaultBindlessHeapAbi.sampledImage3DBinding, "float3", "float3", "int4", 3u, true, false, false);
        return;
    }
    if(entry.kind == GpuHandleKind::RWTexture3D){
        emitRWTexture("RWTexture3D", "__adhd_gpu_rwtex3d_", "__AdhdGpuRWTexture3D_", "uint3", 3u);
        return;
    }
    if(entry.kind == GpuHandleKind::Texture2DArray){
        emitSampledTexture("Texture2DArray", "__adhd_gpu_tex2darr_", "__AdhdGpuTexture2DArray_", Texture2DArrayBindingIndex(symbols, entry.elemType), "float3", "float2", "int4", 3u, true, true, true);
        return;
    }
    if(entry.kind == GpuHandleKind::RWTexture2DArray){
        emitRWTexture("RWTexture2DArray", "__adhd_gpu_rwtex2darr_", "__AdhdGpuRWTexture2DArray_", "uint3", 3u);
        return;
    }
    if(entry.kind == GpuHandleKind::TextureCube){
        emitSampledTexture("TextureCube", "__adhd_gpu_texcube_", "__AdhdGpuTextureCube_", Core::s_DefaultBindlessHeapAbi.sampledImageCubeBinding, "float3", "float3", "", 2u, true, true, true);
        return;
    }
}

void EmitPushConstantOrSpillBinding(
    MString& out,
    const MStringView ownerName,
    const MStringView pcView,
    const b8 useSpill
){
    if(useSpill){
        out.append("struct __AdhdSpill_").append(ownerName);
        out.append("{\r\n    uint __adhd_params_slot;\r\n    uint __adhd_params_byteOffset;\r\n};\r\n");
        out.append("[[vk::push_constant]] ConstantBuffer<__AdhdSpill_").append(ownerName);
        out.append(", ScalarDataLayout> __adhd_spill_").append(ownerName).append(";\r\n\r\n");
    }
    else{
        out.append("[[vk::push_constant]] ConstantBuffer<__AdhdParams_").append(ownerName);
        out.append(", ScalarDataLayout> ").append(pcView).append(";\r\n\r\n");
    }
}

void EmitSpillParamsLoad(
    MString& out,
    const MStringView ownerName,
    const MStringView pcView
){
    out.append("    const __AdhdParams_").append(ownerName).push_back(' ');
    out.append(pcView.data(), pcView.size());
    out.append(" = __adhd_gpu_ro_buffers[NonUniformResourceIndex(__adhd_spill_").append(ownerName);
    out.append(".__adhd_params_slot)].Load<__AdhdParams_").append(ownerName);
    out.append(">(__adhd_spill_").append(ownerName).append(".__adhd_params_byteOffset);\r\n");
}

void EmitUsingNamespaces(
    MString& out,
    const MStringView primaryNamespace,
    const Span<const MStringView> extraNamespaces
){
    b8 emittedAny = false;
    for(const MStringView ns : extraNamespaces){
        if(ns.empty() || ns == primaryNamespace)
            continue;
        out.append("using namespace ");
        out.append(ns.data(), ns.size());
        out.append(";\r\n");
        emittedAny = true;
    }
    if(!primaryNamespace.empty()){
        out.append("using namespace ");
        out.append(primaryNamespace.data(), primaryNamespace.size());
        out.append(";\r\n");
        emittedAny = true;
    }
    if(emittedAny)
        out.append("\r\n");
}

void EmitScopedUsingNamespace(
    MString& out,
    const MStringView currentNs,
    const MStringView targetNs,
    MetaArena& arena
){
    if(targetNs.empty() || targetNs == currentNs)
        return;
    MVector<MStringView> curSegs(arena);
    MVector<MStringView> tgtSegs(arena);
    SplitNamespacePath(currentNs, curSegs);
    SplitNamespacePath(targetNs, tgtSegs);
    usize commonPrefix = 0u;
    while(commonPrefix < curSegs.size() && commonPrefix < tgtSegs.size() && curSegs[commonPrefix] == tgtSegs[commonPrefix])
        ++commonPrefix;
    if(commonPrefix == tgtSegs.size())
        return;
    out.append("using namespace ");
    for(usize i = commonPrefix; i < tgtSegs.size(); ++i){
        if(i > commonPrefix)
            out.append("::");
        out.append(tgtSegs[i].data(), tgtSegs[i].size());
    }
    out.append(";\r\n");
}

void CollectGroupSharedLocalDecls(const Span<const Stmt* const> stmts, MVector<const Stmt*>& outDecls){
    for(const Stmt* s : stmts){
        if(!s)
            continue;
        if(s->kind == StmtKind::VarDecl && s->isGroupShared)
            outDecls.push_back(s);
        if(!s->statements.empty())
            CollectGroupSharedLocalDecls(s->statements, outDecls);
        if(!s->elseStatements.empty())
            CollectGroupSharedLocalDecls(s->elseStatements, outDecls);
        for(const SwitchCase& sc : s->switchCases){
            if(!sc.statements.empty())
                CollectGroupSharedLocalDecls(sc.statements, outDecls);
        }
    }
}

void EmitHoistedGroupSharedLocals(
    MString& out,
    const SlangTypeEmitter& typeEmitter,
    const MStringView mangledOwnerPrefix,
    const Span<const Stmt* const> stmts,
    const MStringView qualifyNamespace,
    MetaArena& arena,
    HashMap<MStringView, MString, MetaArena, MStringViewHash>& outRemap
){
    outRemap.clear();
    MVector<const Stmt*> gsDecls(arena);
    CollectGroupSharedLocalDecls(stmts, gsDecls);
    for(const Stmt* gs : gsDecls){
        if(!gs || gs->name.empty())
            continue;
        const TypeRef* effectiveType = (gs->varType && !gs->varType->isAuto) ? gs->varType : gs->inferredAutoType;
        if(!effectiveType)
            continue;
        MString mangled(arena);
        mangled.append("__adhd_gs_");
        mangled.append(mangledOwnerPrefix.data(), mangledOwnerPrefix.size());
        mangled.push_back('_');
        mangled.append(gs->name.data(), gs->name.size());
        out.append("groupshared ");
        typeEmitter.emitType(out, *effectiveType, qualifyNamespace);
        out.push_back(' ');
        out.append(mangled.data(), mangled.size());
        out.append(";\r\n");
        outRemap.try_emplace(gs->name, Move(mangled));
    }
    if(!gsDecls.empty())
        out.append("\r\n");
}

void EmitPushConstantField(
    MString& out,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const TypeRef* type,
    const MStringView name,
    const MStringView qualifyNamespace,
    const u32 indent,
    const b8 isRowMajor,
    const ParamPassingMode::Enum mode,
    const b8 isGloballyCoherent = false
){
    if(!type || name.empty())
        return;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const TypeRef& effective = unwrapped ? *unwrapped : *type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind == GpuHandleKind::Span){
        EmitCodegenIndent(out, indent);
        out.append("uint ");
        out.append(name.data(), name.size());
        out.append("_slot;\r\n");
        EmitCodegenIndent(out, indent);
        out.append("uint ");
        out.append(name.data(), name.size());
        out.append("_count;\r\n");
        EmitCodegenIndent(out, indent);
        out.append("uint ");
        out.append(name.data(), name.size());
        out.append("_byteOffset;\r\n");
        return;
    }
    if(handleKind != GpuHandleKind::None){
        EmitCodegenIndent(out, indent);
        out.append("uint ");
        out.append(name.data(), name.size());
        out.append("_slot;\r\n");
        return;
    }
    EmitCodegenIndent(out, indent);
    if(baseName == "b8"){
        out.append("uint ");
    }
    else{
        if(isRowMajor)
            out.append("row_major ");
        typeEmitter.emitTypeForAccess(out, *type, mode, isGloballyCoherent, qualifyNamespace);
        out.push_back(' ');
    }
    out.append(name.data(), name.size());
    out.append(";\r\n");
}

void EmitPushConstantUnpackExpr(
    MString& out,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
    const MStringView pcVarName,
    const ParamPassingMode::Enum mode,
    const TypeRef* type,
    const MStringView name,
    const MStringView localVarName,
    const MStringView qualifyNamespace,
    const u32 indent,
    const b8 isGloballyCoherent = false
){
    if(!type || name.empty())
        return;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(type);
    const TypeRef& effective = unwrapped ? *unwrapped : *type;
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);

    const GpuHandleKind::Enum handleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    if(handleKind == GpuHandleKind::Span && effective.templateArgs.size() == 1u && effective.templateArgs[0].type){
        EmitCodegenIndent(out, indent);
        typeEmitter.emitGpuHandleType(out, GpuHandleKind::Span, mode, effective.templateArgs[0].type, qualifyNamespace, isGloballyCoherent);
        out.push_back(' ');
        out.append(localVarName.data(), localVarName.size());
        out.append(" = { ");
        out.append(pcVarName.data(), pcVarName.size());
        out.push_back('.');
        out.append(name.data(), name.size());
        out.append("_slot, ");
        out.append(pcVarName.data(), pcVarName.size());
        out.push_back('.');
        out.append(name.data(), name.size());
        out.append("_count, ");
        out.append(pcVarName.data(), pcVarName.size());
        out.push_back('.');
        out.append(name.data(), name.size());
        out.append("_byteOffset };\r\n");
        return;
    }
    if(handleKind != GpuHandleKind::None){
        const TypeRef* elemType = !effective.templateArgs.empty() ? effective.templateArgs[0].type : nullptr;
        EmitCodegenIndent(out, indent);
        typeEmitter.emitGpuHandleType(out, handleKind, mode, elemType, qualifyNamespace, isGloballyCoherent);
        out.push_back(' ');
        out.append(localVarName.data(), localVarName.size());
        out.append(" = { ");
        out.append(pcVarName.data(), pcVarName.size());
        out.push_back('.');
        out.append(name.data(), name.size());
        out.append("_slot };\r\n");
        return;
    }
    EmitCodegenIndent(out, indent);
    typeEmitter.emitTypeForAccess(out, *type, mode, isGloballyCoherent, qualifyNamespace);
    out.push_back(' ');
    out.append(localVarName.data(), localVarName.size());
    out.append(" = ");
    if(baseName == "b8"){
        out.push_back('(');
        out.append(pcVarName.data(), pcVarName.size());
        out.push_back('.');
        out.append(name.data(), name.size());
        out.append(" != 0u)");
    }
    else{
        out.append(pcVarName.data(), pcVarName.size());
        out.push_back('.');
        out.append(name.data(), name.size());
    }
    out.append(";\r\n");
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void SlangDeclEmitter::emitGlobalConstDecl(MString& out, const Stmt& decl, const u32 indent)const{
    m_lineTracker.emitLine(out, decl.span);
    const TypeRef* effectiveType = (decl.varType && !decl.varType->isAuto) ? decl.varType : decl.inferredAutoType;
    EmitCodegenIndent(out, indent);
    if(decl.hasVkConstantId){
        out.append("[[vk::constant_id(");
        AppendUnsignedDecimal(out, decl.vkConstantId);
        out.append(")]] const ");
    }
    else{
        out.append("static const ");
    }
    if(effectiveType)
        m_typeEmitter.emitType(out, *effectiveType);
    out.push_back(' ');
    out.append(decl.name.data(), decl.name.size());
    out.append(" = ");
    if(decl.expr){
        m_exprEmitter.emitExpr(out, *decl.expr);
    }
    else if(decl.isCtorInit && effectiveType){
        const MStringView baseType = m_symbols.resolveBaseTypeName(effectiveType->name);
        if(baseType == "Optional" && decl.arguments.empty()){
            out.append("none");
        }
        else if(baseType == "Array" && decl.arguments.empty()){
            out.append("{}");
        }
        else if(!SlangSemantics::MapBuiltinValueType(baseType).empty()){
            m_exprEmitter.emitBuiltinConstructExpr(out, baseType, decl.arguments);
        }
        else{
            m_typeEmitter.emitType(out, *effectiveType);
            out.push_back('(');
            for(usize i = 0u; i < decl.arguments.size(); ++i){
                if(i > 0u)
                    out.append(", ");
                if(decl.arguments[i])
                    m_exprEmitter.emitExpr(out, *decl.arguments[i]);
            }
            out.push_back(')');
        }
    }
    out.append(";\r\n");
}

void SlangDeclEmitter::emitEnumDecl(MString& out, const EnumDecl& decl, const u32 indent)const{
    const MStringView slangScalar = SlangSemantics::MapScalarType(decl.sizeTypeName);
    EmitCodegenIndent(out, indent);
    out.append("enum ");
    out.append(decl.name.data(), decl.name.size());
    out.append(" : ");
    out.append(slangScalar.data(), slangScalar.size());
    out.append("{\r\n");

    usize flagBitIndex = 0u;
    for(const EnumEntry& entry : decl.entries){
        EmitCodegenIndent(out, indent + 1u);
        out.append(entry.name.data(), entry.name.size());
        if(entry.valueExpr){
            out.append(" = ");
            m_exprEmitter.emitExpr(out, *entry.valueExpr);
        }
        else if(decl.isFlag){
            out.append(" = (1u << ");
            AppendUnsignedDecimal(out, flagBitIndex++);
            out.append("u)");
        }
        out.append(",\r\n");
    }

    EmitCodegenIndent(out, indent);
    out.append("};\r\n");

    if(decl.isFlag){
        OperatorSemantics::ForEachBitwiseFlagOperator([&](const MStringView sym){
            EmitCodegenIndent(out, indent);
            out.append(decl.name.data(), decl.name.size());
            out.append(" operator");
            out.append(sym.data(), sym.size());
            out.push_back('(');
            out.append(decl.name.data(), decl.name.size());
            out.append(" a, ");
            out.append(decl.name.data(), decl.name.size());
            out.append(" b){ return ");
            out.append(decl.name.data(), decl.name.size());
            out.push_back('(');
            out.append(slangScalar.data(), slangScalar.size());
            out.append("(a) ");
            out.append(sym.data(), sym.size());
            out.push_back(' ');
            out.append(slangScalar.data(), slangScalar.size());
            out.append("(b)); }\r\n");
        });
        EmitCodegenIndent(out, indent);
        out.append(decl.name.data(), decl.name.size());
        out.append(" operator~(");
        out.append(decl.name.data(), decl.name.size());
        out.append(" a){ return ");
        out.append(decl.name.data(), decl.name.size());
        out.append("(~");
        out.append(slangScalar.data(), slangScalar.size());
        out.append("(a)); }\r\n");
        OperatorSemantics::ForEachBitwiseFlagOperator([&](const MStringView sym){
            EmitCodegenIndent(out, indent);
            out.append("void operator");
            out.append(sym.data(), sym.size());
            out.append("=(inout ");
            out.append(decl.name.data(), decl.name.size());
            out.append(" a, ");
            out.append(decl.name.data(), decl.name.size());
            out.append(" b){ a = (a ");
            out.append(sym.data(), sym.size());
            out.append(" b); }\r\n");
        });
    }
    out.append("\r\n");
}

void SlangDeclEmitter::emitTypeAliasDecl(MString& out, const TypeAliasDecl& decl, const u32 indent)const{
    EmitCodegenIndent(out, indent);
    out.append("typealias ");
    out.append(decl.name.data(), decl.name.size());
    m_typeEmitter.emitTemplateParams(out, decl.templateParams);
    out.append(" = ");
    if(decl.aliasedType)
        m_typeEmitter.emitType(out, *decl.aliasedType);
    m_typeEmitter.emitTemplateWhereClauses(out, decl.templateParams);
    out.append(";\r\n\r\n");
}

void SlangDeclEmitter::emitInterfaceDecl(MString& out, const InterfaceDecl& decl, const u32 indent)const{
    EmitCodegenIndent(out, indent);
    out.append("interface ");
    out.append(decl.name.data(), decl.name.size());
    m_typeEmitter.emitTemplateParams(out, decl.templateParams);
    if(!decl.baseInterfaces.empty()){
        out.append(" : ");
        for(usize i = 0u; i < decl.baseInterfaces.size(); ++i){
            if(i > 0u)
                out.append(", ");
            if(decl.baseInterfaces[i])
                m_typeEmitter.emitType(out, *decl.baseInterfaces[i]);
        }
    }
    m_typeEmitter.emitTemplateWhereClauses(out, decl.templateParams);
    out.append("{\r\n");

    for(const MethodDecl* method : decl.methods){
        if(method)
            emitMethodDecl(out, nullptr, *method, false, indent + 1u);
    }

    EmitCodegenIndent(out, indent);
    out.append("};\r\n\r\n");
    m_lineTracker.resetToGenerated(out);
}

void SlangDeclEmitter::emitFieldDefaultInits(MString& out, const ClassDecl& decl, const b8 onlyDefaulted, const u32 indent)const{
    for(const FieldDecl* field : decl.fields){
        if(!field || field->isStatic || !field->type)
            continue;
        if(!field->defaultExpr && !field->hasCtorInit){
            if(onlyDefaulted)
                continue;
            EmitCodegenIndent(out, indent);
            out.append("this.");
            out.append(field->name.data(), field->name.size());
            out.append(" = ");
            m_typeEmitter.emitTypeDefaultValue(out, *field->type);
            out.append(";\r\n");
            continue;
        }
        EmitCodegenIndent(out, indent);
        out.append("this.");
        out.append(field->name.data(), field->name.size());
        out.append(" = ");
        if(field->defaultExpr){
            m_exprEmitter.emitExpr(out, *field->defaultExpr);
        }
        else{
            const MStringView baseFieldType = m_symbols.resolveBaseTypeName(field->type->name);
            if(baseFieldType == "Optional" && field->ctorArgs.empty()){
                out.append("none");
            }
            else if(baseFieldType == "Array" && field->ctorArgs.empty()){
                m_typeEmitter.emitTypeDefaultValue(out, *field->type);
            }
            else if(!SlangSemantics::MapBuiltinValueType(baseFieldType).empty()){
                m_exprEmitter.emitBuiltinConstructExpr(out, baseFieldType, field->ctorArgs);
            }
            else{
                m_typeEmitter.emitType(out, *field->type);
                out.push_back('(');
                for(usize i = 0u; i < field->ctorArgs.size(); ++i){
                    if(i > 0u)
                        out.append(", ");
                    if(field->ctorArgs[i])
                        m_exprEmitter.emitExpr(out, *field->ctorArgs[i]);
                }
                out.push_back(')');
            }
        }
        out.append(";\r\n");
    }
}

void SlangDeclEmitter::emitClassDecl(MString& out, const ClassDecl& decl, const u32 indent)const{
    m_lineTracker.emitLine(out, decl.span);
    EmitCodegenIndent(out, indent);
    out.append("struct ");
    out.append(decl.name.data(), decl.name.size());
    m_typeEmitter.emitTemplateParams(out, decl.templateParams);
    if(!decl.implementedInterfaces.empty()){
        out.append(" : ");
        for(usize i = 0u; i < decl.implementedInterfaces.size(); ++i){
            if(i > 0u)
                out.append(", ");
            if(decl.implementedInterfaces[i])
                m_typeEmitter.emitType(out, *decl.implementedInterfaces[i]);
        }
    }
    m_typeEmitter.emitTemplateWhereClauses(out, decl.templateParams);
    out.append("{\r\n");

    MVector<u32> usedLocations(m_arena);
    if(decl.isGpuStageIo){
        for(const FieldDecl* field : decl.fields){
            if(!field || field->isStatic || !field->hasVkLocation || field->vkLocationText.empty())
                continue;
            u32 parsedLoc = 0u;
            b8 allDigits = true;
            for(const MChar ch : field->vkLocationText){
                if(ch < '0' || ch > '9'){
                    allDigits = false;
                    break;
                }
                parsedLoc = parsedLoc * 10u + static_cast<u32>(ch - '0');
            }
            if(allDigits)
                usedLocations.push_back(parsedLoc);
        }
    }
    u32 nextAutoLocation = 0u;
    const auto allocNextLocation = [&]() -> u32{
        while(true){
            b8 used = false;
            for(const u32 existing : usedLocations){
                if(existing == nextAutoLocation){
                    used = true;
                    break;
                }
            }
            const u32 candidate = nextAutoLocation++;
            if(!used)
                return candidate;
        }
    };

    for(const FieldDecl* field : decl.fields){
        if(!field || field->isStatic || !field->type)
            continue;
        m_lineTracker.emitLine(out, field->span);
        EmitCodegenIndent(out, indent + 1u);
        if(field->hasVkLocation){
            out.append("[[vk::location(");
            out.append(field->vkLocationText.data(), field->vkLocationText.size());
            out.append(")]] ");
        }
        else if(decl.isGpuStageIo && field->shaderSemantic.empty()){
            out.append("[[vk::location(");
            AppendUnsignedDecimal(out, allocNextLocation());
            out.append(")]] ");
        }
        m_typeEmitter.emitShaderFieldOrParamQualifiers(out, field->shaderInterpolationMask, field->isRowMajor);
        m_typeEmitter.emitTypeForAccess(out, *field->type, ParamPassingMode::Mut, field->isGloballyCoherent);
        out.push_back(' ');
        out.append(field->name.data(), field->name.size());
        if(!field->shaderSemantic.empty()){
            out.append(" : ");
            out.append(field->shaderSemantic.data(), field->shaderSemantic.size());
        }
        out.append(";\r\n");
    }

    if(SlangTypeEmitter::HasSynthesizedDefaultCtor(decl)){
        m_lineTracker.resetToGenerated(out);
        if(!decl.fields.empty())
            out.append("\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("__init(){\r\n");
        emitFieldDefaultInits(out, decl, false, indent + 2u);
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");
    }

    for(const MethodDecl* method : decl.methods){
        if(!method || method->isExtern || !method->isGpuReachable)
            continue;
        if(!decl.fields.empty())
            out.append("\r\n");
        emitMethodDecl(out, &decl, *method, method->hasBody, indent + 1u);
    }

    EmitCodegenIndent(out, indent);
    out.append("};\r\n\r\n");
    m_lineTracker.resetToGenerated(out);
}

void SlangDeclEmitter::emitCoherentClassDecl(MString& out, const ClassDecl& decl, const u32 indent)const{
    m_lineTracker.resetToGenerated(out);
    EmitCodegenIndent(out, indent);
    out.append("struct __AdhdCoherent_");
    out.append(decl.name.data(), decl.name.size());
    m_typeEmitter.emitTemplateParams(out, decl.templateParams);
    m_typeEmitter.emitTemplateWhereClauses(out, decl.templateParams);
    out.append("{\r\n");

    for(const FieldDecl* field : decl.fields){
        if(!field || field->isStatic || !field->type)
            continue;
        EmitCodegenIndent(out, indent + 1u);
        m_typeEmitter.emitShaderFieldOrParamQualifiers(out, field->shaderInterpolationMask, field->isRowMajor);
        const b8 coherentField = GpuPartitionAnalyzer::ContainsGpuHandleField(*field->type, m_symbols, true);
        m_typeEmitter.emitTypeForAccess(out, *field->type, ParamPassingMode::Mut, coherentField);
        out.push_back(' ');
        out.append(field->name.data(), field->name.size());
        out.append(";\r\n");
    }

    if(SlangTypeEmitter::HasSynthesizedDefaultCtor(decl)){
        if(!decl.fields.empty())
            out.append("\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("__init(){\r\n");
        emitFieldDefaultInits(out, decl, false, indent + 2u);
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");
    }

    for(const MethodDecl* method : decl.methods){
        if(!method || method->isExtern || !method->isGpuReachable || method->isConstructor || method->isDestructor)
            continue;
        if(!decl.fields.empty())
            out.append("\r\n");
        emitMethodDecl(out, &decl, *method, method->hasBody, indent + 1u);
    }

    EmitCodegenIndent(out, indent);
    out.append("};\r\n\r\n");
    m_lineTracker.resetToGenerated(out);
}

void SlangDeclEmitter::emitMethodDecl(MString& out, const ClassDecl* const ownerClass, const MethodDecl& method, const b8 emitBody, const u32 indent)const{
    m_lineTracker.emitLine(out, method.span);
    EmitCodegenIndent(out, indent);
    if(method.isConstructor){
        out.append("__init");
        m_typeEmitter.emitParamList(out, method.params);
        if(!emitBody){
            out.append(";\r\n");
            m_lineTracker.resetToGenerated(out);
            return;
        }
        out.append("{\r\n");
        if(ownerClass)
            emitFieldDefaultInits(out, *ownerClass, true, indent + 1u);
        m_stmtEmitter.emitStatementList(out, method.body, indent + 1u);
        m_lineTracker.resetToGenerated(out);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        return;
    }

    if(method.isStatic)
        out.append("static ");
    else if((ownerClass != nullptr || !emitBody) && !method.isConst)
        out.append("[mutating] ");

    if(method.returnType)
        m_typeEmitter.emitType(out, *method.returnType);
    else
        out.append("void");
    out.push_back(' ');
    out.append(method.name.data(), method.name.size());
    m_typeEmitter.emitTemplateParams(out, method.templateParams);
    const b8 emitKernelSemParams = !SymbolTable::IsShaderEntrypoint(method)
        && !(ownerClass && ownerClass->isGpuPipeline && method.access == AccessSpecifier::Public)
        && method.deducedKernelSemanticMask != KernelSemanticBit::None;
    if(emitKernelSemParams){
        out.push_back('(');
        b8 needComma = false;
        __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(out, method.deducedKernelSemanticMask, needComma);
        if(!method.params.empty()){
            MString plist(m_arena);
            m_typeEmitter.emitParamList(plist, method.params);
            if(plist.size() > 2u){
                if(needComma)
                    out.append(", ");
                out.append(plist.data() + 1u, plist.size() - 2u);
            }
        }
        out.push_back(')');
    }
    else{
        m_typeEmitter.emitParamList(out, method.params);
    }
    m_typeEmitter.emitTemplateWhereClauses(out, method.templateParams);
    if(!emitBody){
        out.append(";\r\n");
        m_lineTracker.resetToGenerated(out);
        return;
    }
    out.append("{\r\n");
    m_exprEmitter.setOwnerClass(ownerClass);
    m_stmtEmitter.emitStatementList(out, method.body, indent + 1u);
    m_exprEmitter.setOwnerClass(nullptr);
    m_lineTracker.resetToGenerated(out);
    EmitCodegenIndent(out, indent);
    out.append("}\r\n");
    if(ownerClass == nullptr)
        out.append("\r\n");
}

void SlangDeclEmitter::emitMaterialInterfaceLoadHelper(
    MString& out,
    const ClassDecl& interfaceClass,
    const MStringView activeNs,
    const MStringView localNs,
    const u32 indent
)const{
    MVector<ParseError> unusedErrors(m_arena);
    ExtractedMaterialInterface extracted(m_arena);
    if(!MaterialMetadataExtractor::ExtractInterface(interfaceClass, m_symbols, m_arena, extracted, unusedErrors))
        return;

    auto qualifyDeclName = [&](const MStringView declNs, const MStringView name) -> MString{
        MString res(m_arena);
        if(!declNs.empty() && declNs != activeNs){
            res.append(declNs.data(), declNs.size());
            res.append("::");
        }
        res.append(name.data(), name.size());
        return res;
    };
    auto effectiveDeclNs = [&](const auto* decl) -> MStringView{
        if(!decl)
            return {};
        return decl->isImported ? decl->cppNamespace : localNs;
    };

    MaterialMetadataExtractor::ResolvedMaterialBindings bindings;
    if(!MaterialMetadataExtractor::ResolveMaterialBindings(m_symbols, bindings) || !bindings.contextClass)
        return;

    const ClassDecl* matCtxCls = bindings.contextClass;
    const ClassDecl* instDataCls = bindings.instanceClass;
    const MethodDecl* loadInstFn = bindings.instanceLoader;
    if(extracted.hasMutableBlocks && !instDataCls)
        return;

    for(const ExtractedMaterialBlock& blk : extracted.blocks){
        for(const ExtractedMaterialField& field : blk.fields){
            const MethodDecl* loadFn = MaterialMetadataExtractor::FindMaterialFieldLoader(m_symbols, bindings, blk.blockClass, field.fieldType);
            if(!loadFn || !loadFn->isGpuReachable)
                return;
        }
    }

    const MString matCtxName = qualifyDeclName(effectiveDeclNs(matCtxCls), matCtxCls->name);
    const MString instDataName = instDataCls ? qualifyDeclName(effectiveDeclNs(instDataCls), instDataCls->name) : MString(m_arena);

    m_lineTracker.resetToGenerated(out);

    auto emitLoadBody = [&](const b8 hasInstanceParam){
        EmitCodegenIndent(out, indent + 1u);
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.append(" __adhd_mat;\r\n");

        for(const ExtractedMaterialBlock& blk : extracted.blocks){
            const MString blkTypeName = qualifyDeclName(effectiveDeclNs(blk.blockClassDecl), MStringView(blk.className.data(), blk.className.size()));
            EmitCodegenIndent(out, indent + 1u);
            out.append(blkTypeName.data(), blkTypeName.size());
            out.append(" __adhd_blk_");
            out.append(blk.name.data(), blk.name.size());
            out.append(";\r\n");

            for(const ExtractedMaterialField& field : blk.fields){
                const b8 isConstBlk = (blk.blockClass == MaterialBlockClassKind::MaterialConstant);
                const MethodDecl* loadFn = MaterialMetadataExtractor::FindMaterialFieldLoader(m_symbols, bindings, blk.blockClass, field.fieldType);
                const MString qualLoadFn = qualifyDeclName(effectiveDeclNs(loadFn), loadFn->name);
                const u32 absOffset = blk.storageByteBegin + field.offset;

                EmitCodegenIndent(out, indent + 1u);
                out.append("__adhd_blk_");
                out.append(blk.name.data(), blk.name.size());
                out.push_back('.');
                out.append(field.name.data(), field.name.size());
                out.append(" = ");
                if(MaterialMetadataExtractor::IsResourceFieldType(field.fieldType) && field.decl && field.decl->type){
                    m_typeEmitter.emitType(out, *field.decl->type);
                    out.append("::__make(");
                    out.append(qualLoadFn.data(), qualLoadFn.size());
                    out.append("(material, ");
                    AppendUnsignedDecimal(out, absOffset);
                    out.append("u));\r\n");
                }
                else{
                    out.append(qualLoadFn.data(), qualLoadFn.size());
                    out.append("(material, ");
                    if(!isConstBlk && hasInstanceParam)
                        out.append("instance, ");
                    AppendUnsignedDecimal(out, absOffset);
                    out.append("u);\r\n");
                }
            }

            EmitCodegenIndent(out, indent + 1u);
            out.append("__adhd_mat.");
            out.append(blk.name.data(), blk.name.size());
            out.append(" = __adhd_blk_");
            out.append(blk.name.data(), blk.name.size());
            out.append(";\r\n");
        }

        EmitCodegenIndent(out, indent + 1u);
        out.append("return __adhd_mat;\r\n");
    };

    if(extracted.hasMutableBlocks){
        EmitCodegenIndent(out, indent);
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.append(" __adhd_material_load_");
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.push_back('(');
        out.append(matCtxName.data(), matCtxName.size());
        out.append(" material, ");
        out.append(instDataName.data(), instDataName.size());
        out.append(" instance)\r\n");
        EmitCodegenIndent(out, indent);
        out.append("{\r\n");
        emitLoadBody(true);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n\r\n");

        if(loadInstFn && loadInstFn->isGpuReachable){
            const MString qualLoadInst = qualifyDeclName(effectiveDeclNs(loadInstFn), loadInstFn->name);
            EmitCodegenIndent(out, indent);
            out.append(interfaceClass.name.data(), interfaceClass.name.size());
            out.append(" __adhd_material_load_");
            out.append(interfaceClass.name.data(), interfaceClass.name.size());
            out.push_back('(');
            out.append(matCtxName.data(), matCtxName.size());
            out.append(" material)\r\n");
            EmitCodegenIndent(out, indent);
            out.append("{\r\n");
            EmitCodegenIndent(out, indent + 1u);
            out.append("return __adhd_material_load_");
            out.append(interfaceClass.name.data(), interfaceClass.name.size());
            out.append("(material, ");
            out.append(qualLoadInst.data(), qualLoadInst.size());
            out.append("(material));\r\n");
            EmitCodegenIndent(out, indent);
            out.append("}\r\n\r\n");
        }
    }
    else{
        EmitCodegenIndent(out, indent);
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.append(" __adhd_material_load_");
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.push_back('(');
        out.append(matCtxName.data(), matCtxName.size());
        out.append(" material)\r\n");
        EmitCodegenIndent(out, indent);
        out.append("{\r\n");
        emitLoadBody(false);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n\r\n");
    }
}

void SlangDeclEmitter::recordCompiledEntrypoint(const MStringView entryPoint, const u32 capabilityMask)const{
    if(!m_outMetadata)
        return;
    CompiledShaderEntrypointInfo& info = m_outMetadata->entrypoints.emplace_back(m_arena);
    info.entryPoint.assign(entryPoint.data(), entryPoint.size());
    info.capabilityMask = capabilityMask;
}

MString SlangDeclEmitter::emitSlang(const TranslationUnit& unit, const MStringView namespacePath, CompiledSlangMetadata* const outMetadata)const{
    m_stmtEmitter.resetCounters();
    m_outMetadata = outMetadata;
    if(m_outMetadata){
        m_outMetadata->hasExternalIncludes = false;
        m_outMetadata->entrypoints.clear();
    }
    const MString generatedSlangName = DeriveGeneratedOutputName(unit.sourceVirtualFilePath, ".adhd.slangi", m_arena);
    m_lineTracker.begin(&unit, generatedSlangName.empty() ? MStringView("generated.adhd.slangi") : MStringView(generatedSlangName.data(), generatedSlangName.size()));
    m_stmtEmitter.setLineTracker(&m_lineTracker);

    MString out(m_arena);
    out.reserve(s_AdhdEmitReserveBytes);

    out.append(s_AdhdGeneratedFileBanner.data(), s_AdhdGeneratedFileBanner.size());
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n\r\n");
    out.append("#pragma once\r\n\r\n");

    {
        MVector<MStringView> slangIncludes(m_arena);
        const auto recordSlangHeader = [&](const MStringView rawHdr){
            if(rawHdr.empty())
                return;
            if(!ContainsStringView(slangIncludes, rawHdr))
                slangIncludes.push_back(rawHdr);
        };
        for(const EnumDecl* e : unit.enums){
            if(e && e->isGpuReachable && e->isSlangExtern)
                recordSlangHeader(e->slangRequiredHeader);
        }
        for(const TypeAliasDecl* a : unit.typeAliases){
            if(a && a->isGpuReachable && a->isSlangExtern)
                recordSlangHeader(a->slangRequiredHeader);
        }
        for(const Stmt* gc : unit.globalConstants){
            if(gc && gc->isGpuReachable && gc->isSlangExtern)
                recordSlangHeader(gc->slangRequiredHeader);
        }
        for(const InterfaceDecl* iface : unit.interfaces){
            if(!iface || !iface->isGpuReachable)
                continue;
            if(iface->isSlangExtern)
                recordSlangHeader(iface->slangRequiredHeader);
            for(const MethodDecl* m : iface->methods){
                if(m && m->isGpuReachable && m->isSlangExtern)
                    recordSlangHeader(m->slangRequiredHeader);
            }
        }
        for(const ClassDecl* cls : unit.classes){
            if(!cls || !cls->isGpuReachable)
                continue;
            if(cls->isSlangExtern)
                recordSlangHeader(cls->slangRequiredHeader);
            for(const MethodDecl* m : cls->methods){
                if(m && m->isGpuReachable && m->isSlangExtern)
                    recordSlangHeader(m->slangRequiredHeader);
            }
        }
        for(const MethodDecl* fn : unit.freeFunctions){
            if(fn && fn->isGpuReachable && fn->isSlangExtern)
                recordSlangHeader(fn->slangRequiredHeader);
        }
        if(!slangIncludes.empty()){
            if(m_outMetadata)
                m_outMetadata->hasExternalIncludes = true;
            for(const MStringView hdr : slangIncludes){
                b8 hadAngles = false;
                b8 hadQuotes = false;
                const MStringView inner = StripHeaderDelimiters(hdr, &hadAngles, &hadQuotes);
                if(inner.empty())
                    continue;
                out.append("#include ");
                if(hadAngles){
                    out.push_back('<');
                    out.append(inner.data(), inner.size());
                    out.append(">\r\n");
                }
                else{
                    out.push_back('"');
                    out.append(inner.data(), inner.size());
                    out.append("\"\r\n");
                }
            }
            out.append("\r\n");
        }
    }

    m_typeEmitter.setDefaultNamespace(namespacePath);

    __hidden_adhd_slang_decl_emitter::UnitGpuHandleUsages handleUsages(m_arena);
    __hidden_adhd_slang_decl_emitter::CollectUnitGpuHandleUsages(unit, m_typeEmitter, m_symbols, m_arena, handleUsages);
    m_unitUsesBindlessHandles = handleUsages.usesSpan
        || handleUsages.usesBuffer
        || handleUsages.usesRawBuffer
        || handleUsages.usesRWRawBuffer
        || handleUsages.usesStructRwBuffers
        || handleUsages.usesParamSpill
        || handleUsages.usesSampler
        || handleUsages.usesSamplerCmp
        || handleUsages.usesAccelStruct
        || !handleUsages.typedHandles.empty();

    struct VkBindingCount{
        MString binding;
        MString set;
        u32 count = 0u;
    };
    MVector<VkBindingCount> bindingCounts(m_arena);
    const auto findBindingEntry = [&](const MStringView normB, const MStringView normS) -> VkBindingCount*{
        for(VkBindingCount& entry : bindingCounts){
            if(entry.binding == normB && entry.set == normS)
                return &entry;
        }
        return nullptr;
    };
    const auto recordBindingUse = [&](const MStringView b, const MStringView s){
        MString normB = __hidden_adhd_slang_decl_emitter::NormalizeVkBindingValue(b, m_symbols, m_arena);
        MString normS = __hidden_adhd_slang_decl_emitter::NormalizeVkBindingValue(s, m_symbols, m_arena);
        if(VkBindingCount* existing = findBindingEntry(MStringView(normB.data(), normB.size()), MStringView(normS.data(), normS.size()))){
            ++existing->count;
            return;
        }
        bindingCounts.push_back(VkBindingCount{ Move(normB), Move(normS), 1u });
    };
    const auto isBindingAliased = [&](const MStringView b, const MStringView s) -> b8{
        const MString normB = __hidden_adhd_slang_decl_emitter::NormalizeVkBindingValue(b, m_symbols, m_arena);
        const MString normS = __hidden_adhd_slang_decl_emitter::NormalizeVkBindingValue(s, m_symbols, m_arena);
        const VkBindingCount* existing = findBindingEntry(MStringView(normB.data(), normB.size()), MStringView(normS.data(), normS.size()));
        return existing && existing->count > 1u;
    };
    const auto recordBindingUseU32 = [&](const u32 b, const u32 s){
        MString bStr(m_arena);
        MString sStr(m_arena);
        AppendUnsignedDecimal(bStr, b);
        AppendUnsignedDecimal(sStr, s);
        recordBindingUse(MStringView(bStr.data(), bStr.size()), MStringView(sStr.data(), sStr.size()));
    };
    const auto isBindingAliasedU32 = [&](const u32 b, const u32 s) -> b8{
        MString bStr(m_arena);
        MString sStr(m_arena);
        AppendUnsignedDecimal(bStr, b);
        AppendUnsignedDecimal(sStr, s);
        return isBindingAliased(MStringView(bStr.data(), bStr.size()), MStringView(sStr.data(), sStr.size()));
    };
    const auto isShaderGlobalBindingAliased = [&](const ShaderGlobalDecl& sg) -> b8{
        if(sg.kind != ShaderGlobalKind::Binding)
            return false;
        const MStringView effSet = sg.setText.empty() ? MStringView("0") : sg.setText;
        return isBindingAliased(sg.bindingText, effSet);
    };
    const auto typedHandleBindingSlot = [&](const __hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th) -> u32{
        if(th.kind == GpuHandleKind::Constant)
            return Core::s_DefaultBindlessHeapAbi.uniformBufferBinding;
        if(th.kind == GpuHandleKind::RWTexture2D || th.kind == GpuHandleKind::RWTexture3D || th.kind == GpuHandleKind::RWTexture2DArray)
            return Core::s_DefaultBindlessHeapAbi.storageImageBinding;
        if(th.kind == GpuHandleKind::Texture3D)
            return Core::s_DefaultBindlessHeapAbi.sampledImage3DBinding;
        if(th.kind == GpuHandleKind::Texture2DArray)
            return __hidden_adhd_slang_decl_emitter::Texture2DArrayBindingIndex(m_symbols, th.elemType);
        if(th.kind == GpuHandleKind::TextureCube)
            return Core::s_DefaultBindlessHeapAbi.sampledImageCubeBinding;
        return Core::s_DefaultBindlessHeapAbi.sampledImageBinding;
    };

    const u32 resourceSet = Core::s_DefaultBindlessHeapAbi.resourceSetIndex;
    const u32 storageBinding = Core::s_DefaultBindlessHeapAbi.storageBufferBinding;
    const u32 samplerBinding = Core::s_DefaultBindlessHeapAbi.samplerBinding;
    const u32 samplerSet = Core::s_DefaultBindlessHeapAbi.samplerSetIndex;
    const u32 accelBinding = Core::s_DefaultBindlessHeapAbi.accelStructBinding;
    const u32 accelSet = Core::s_DefaultBindlessHeapAbi.accelStructSetIndex;

    const b8 needRoBuffers = handleUsages.usesSpan || handleUsages.usesBuffer || handleUsages.usesRawBuffer || handleUsages.usesParamSpill;
    const b8 needRwBuffers = handleUsages.usesSpan || handleUsages.usesBuffer || handleUsages.usesRWRawBuffer || handleUsages.usesStructRwBuffers;
    if(needRwBuffers){
        recordBindingUseU32(storageBinding, resourceSet);
        if(handleUsages.usesCoherentRwBuffers)
            recordBindingUseU32(storageBinding, resourceSet);
    }
    if(needRoBuffers)
        recordBindingUseU32(storageBinding, resourceSet);
    if(handleUsages.usesSampler)
        recordBindingUseU32(samplerBinding, samplerSet);
    if(handleUsages.usesSamplerCmp)
        recordBindingUseU32(samplerBinding, samplerSet);
    if(handleUsages.usesAccelStruct)
        recordBindingUseU32(accelBinding, accelSet);
    for(const __hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th : handleUsages.typedHandles){
        const u32 b = typedHandleBindingSlot(th);
        if(th.kind == GpuHandleKind::RWTexture2D || th.kind == GpuHandleKind::RWTexture3D || th.kind == GpuHandleKind::RWTexture2DArray){
            const b8 needStd = th.usesStandard || !th.usesCoherent;
            if(needStd)
                recordBindingUseU32(b, resourceSet);
            if(th.usesCoherent)
                recordBindingUseU32(b, resourceSet);
        }
        else{
            recordBindingUseU32(b, resourceSet);
        }
    }
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && sg->isGpuReachable && sg->kind == ShaderGlobalKind::Binding){
            const MStringView effSet = sg->setText.empty() ? MStringView("0") : sg->setText;
            recordBindingUse(sg->bindingText, effSet);
        }
    }

    if(needRoBuffers || needRwBuffers){
        __hidden_adhd_slang_decl_emitter::EmitBindlessBufferPreamble(
            out,
            handleUsages.usesSpan,
            handleUsages.usesBuffer,
            handleUsages.usesRawBuffer,
            handleUsages.usesRWRawBuffer,
            needRoBuffers,
            needRwBuffers,
            handleUsages.usesCoherentRwBuffers,
            isBindingAliasedU32(storageBinding, resourceSet)
        );
    }
    if(handleUsages.usesSampler){
        __hidden_adhd_slang_decl_emitter::AppendVkBindingDecl(out, isBindingAliasedU32(samplerBinding, samplerSet), samplerBinding, samplerSet, "SamplerState __adhd_gpu_samplers[];\r\n");
        out.append("struct __AdhdGpuSampler\r\n{\r\n    uint slot;\r\n    static __AdhdGpuSampler __make(uint inSlot) { __AdhdGpuSampler r; r.slot = inSlot; return r; }\r\n    bool valid() { return slot != 0xFFFFFFFFu; }\r\n};\r\n\r\n");
    }
    if(handleUsages.usesSamplerCmp){
        __hidden_adhd_slang_decl_emitter::AppendVkBindingDecl(out, isBindingAliasedU32(samplerBinding, samplerSet), samplerBinding, samplerSet, "SamplerComparisonState __adhd_gpu_cmp_samplers[];\r\n");
        out.append("struct __AdhdGpuSamplerComparison\r\n{\r\n    uint slot;\r\n    static __AdhdGpuSamplerComparison __make(uint inSlot) { __AdhdGpuSamplerComparison r; r.slot = inSlot; return r; }\r\n    bool valid() { return slot != 0xFFFFFFFFu; }\r\n};\r\n\r\n");
    }
    if(handleUsages.usesAccelStruct){
        __hidden_adhd_slang_decl_emitter::AppendVkBindingDecl(out, isBindingAliasedU32(accelBinding, accelSet), accelBinding, accelSet, "RaytracingAccelerationStructure __adhd_gpu_accel_structs[];\r\n");
        out.append("struct __AdhdGpuAccelStruct\r\n{\r\n    uint slot;\r\n    static __AdhdGpuAccelStruct __make(uint inSlot) { __AdhdGpuAccelStruct r; r.slot = inSlot; return r; }\r\n    bool valid() { return slot != 0xFFFFFFFFu; }\r\n    RaytracingAccelerationStructure get() { return __adhd_gpu_accel_structs[NonUniformResourceIndex(slot)]; }\r\n    RaytracingAccelerationStructure getUniform() { return __adhd_gpu_accel_structs[slot]; }\r\n};\r\n\r\n");
    }
    for(const __hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th : handleUsages.typedHandles){
        if(th.kind == GpuHandleKind::Constant)
            continue;
        const u32 b = typedHandleBindingSlot(th);
        const b8 aliased = isBindingAliasedU32(b, resourceSet);
        __hidden_adhd_slang_decl_emitter::EmitTypedTextureOrSamplerHandleDecl(out, th, m_typeEmitter, m_symbols, namespacePath, aliased, handleUsages.usesSamplerCmp);
    }

    b8 needFloatInverse = false;
    b8 needDoubleInverse = false;
    for(const Stmt* gc : unit.globalConstants){
        if(gc && gc->isGpuReachable && !gc->isExtern)
            __hidden_adhd_slang_decl_emitter::ScanStmtForMatrixInverse(*gc, needFloatInverse, needDoubleInverse);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable || cls->isExtern)
            continue;
        for(const FieldDecl* field : cls->fields){
            if(field && field->defaultExpr)
                __hidden_adhd_slang_decl_emitter::ScanExprForMatrixInverse(*field->defaultExpr, needFloatInverse, needDoubleInverse);
        }
        for(const MethodDecl* method : cls->methods){
            if(method && method->isGpuReachable && !method->isExtern){
                for(const Stmt* s : method->body){
                    if(s) __hidden_adhd_slang_decl_emitter::ScanStmtForMatrixInverse(*s, needFloatInverse, needDoubleInverse);
                }
            }
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isGpuReachable && !fn->isExtern){
            for(const Stmt* s : fn->body){
                if(s) __hidden_adhd_slang_decl_emitter::ScanStmtForMatrixInverse(*s, needFloatInverse, needDoubleInverse);
            }
        }
    }
    if(needFloatInverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_F_DEFINED", "__adhd_matrix_inverse_f", "float", "float4x4", "1.0f");
    if(needDoubleInverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_D_DEFINED", "__adhd_matrix_inverse_d", "double", "double4x4", "1.0");

    MVector<MStringView> importedNamespaces(m_arena);
    const auto effectiveImportedNs = [&](const MStringView ns)noexcept -> MStringView{
        return ns.empty() ? namespacePath : ns;
    };
    const auto recordImportedNs = [&](const MStringView ns){
        const MStringView effectiveNs = effectiveImportedNs(ns);
        if(!ContainsStringView(importedNamespaces, effectiveNs))
            importedNamespaces.push_back(effectiveNs);
    };
    for(const EnumDecl* e : unit.enums){
        if(e && e->isImported && !e->isExtern && e->isGpuReachable)
            recordImportedNs(e->cppNamespace);
    }
    for(const TypeAliasDecl* a : unit.typeAliases){
        if(a && a->isImported && !a->isExtern && a->isGpuReachable)
            recordImportedNs(a->cppNamespace);
    }
    for(const Stmt* c : unit.globalConstants){
        if(c && c->isImported && !c->isExtern && c->isGpuReachable)
            recordImportedNs(c->cppNamespace);
    }
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && sg->isImported && sg->isGpuReachable)
            recordImportedNs(sg->cppNamespace);
    }
    for(const InterfaceDecl* iface : unit.interfaces){
        if(iface && iface->isImported && !iface->isExtern && iface->isGpuReachable)
            recordImportedNs(iface->cppNamespace);
    }
    for(const ClassDecl* cls : unit.classes){
        if(cls && cls->isImported && !cls->isExtern && cls->isGpuReachable && !cls->isGpuPipeline)
            recordImportedNs(cls->cppNamespace);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isImported && !fn->isExtern && fn->hasBody && fn->isGpuReachable && !SymbolTable::IsShaderEntrypoint(*fn))
            recordImportedNs(fn->cppNamespace);
    }

    MVector<MStringView> nonEmptyImportedNamespaces(m_arena);
    for(const MStringView ns : importedNamespaces){
        if(!ns.empty() && ns != namespacePath)
            nonEmptyImportedNamespaces.push_back(ns);
    }

    MVector<const ClassDecl*> emittedConstantTargetClasses(m_arena);
    const auto isClassEmitted = [&](const ClassDecl* cls) -> b8{
        if(!cls || cls->isExtern)
            return true;
        for(const ClassDecl* prev : emittedConstantTargetClasses){
            if(prev == cls)
                return true;
        }
        return false;
    };
    const auto isTypeReadyForConstantHandle = [&](const auto& self, const TypeRef* tr, const u32 depth) -> b8{
        if(!tr || depth > 16u || tr->isFuncType)
            return true;
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(tr);
        const TypeRef& eff = unwrapped ? *unwrapped : *tr;
        const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
        if(const ClassDecl* cls = m_symbols.findClass(baseName)){
            if(!isClassEmitted(cls))
                return false;
        }
        for(const TypeArg& ta : eff.templateArgs){
            if(ta.type && !self(self, ta.type, depth + 1u))
                return false;
        }
        return true;
    };
    const auto emitConstantHandlesOutsideNamespaces = [&](const Span<const MStringView> openNsSegs, const b8 requireEmitted){
        b8 anyToEmit = false;
        for(const __hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th : handleUsages.typedHandles){
            if(th.kind == GpuHandleKind::Constant && !th.emitted
                && (!requireEmitted || isTypeReadyForConstantHandle(isTypeReadyForConstantHandle, th.elemType, 0u))){
                anyToEmit = true;
                break;
            }
        }
        if(!anyToEmit)
            return;
        m_lineTracker.resetToGenerated(out);
        for(usize i = openNsSegs.size(); i > 0u; --i)
            out.append("}\r\n");
        if(!openNsSegs.empty())
            out.append("\r\n");
        for(__hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th : handleUsages.typedHandles){
            if(th.kind != GpuHandleKind::Constant || th.emitted)
                continue;
            if(requireEmitted && !isTypeReadyForConstantHandle(isTypeReadyForConstantHandle, th.elemType, 0u))
                continue;
            const b8 aliased = isBindingAliased("4", "0");
            __hidden_adhd_slang_decl_emitter::EmitTypedTextureOrSamplerHandleDecl(out, th, m_typeEmitter, m_symbols, namespacePath, aliased, handleUsages.usesSamplerCmp);
            th.emitted = true;
        }
        for(const MStringView seg : openNsSegs){
            out.append("namespace ");
            out.append(seg.data(), seg.size());
            out.append("{\r\n");
        }
        if(!openNsSegs.empty())
            out.append("\r\n");
    };
    const auto emitRequiredConstantHandlesForClass = [&](const ClassDecl& cls, const Span<const MStringView> openNsSegs){
        auto checkTypeNeedsConstant = [&](const auto& self, const TypeRef* tr, const u32 depth) -> void{
            if(!tr || depth > 16u || tr->isFuncType)
                return;
            const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(tr);
            const TypeRef& eff = unwrapped ? *unwrapped : *tr;
            const MStringView baseName = m_symbols.resolveBaseTypeName(eff.name);
            if(BuiltinTypeSemantics::ClassifyGpuHandleType(baseName) == GpuHandleKind::Constant && !eff.templateArgs.empty() && eff.templateArgs[0].type){
                MString suffix(m_arena);
                m_typeEmitter.appendGpuHandleMangledSuffix(suffix, *eff.templateArgs[0].type);
                for(__hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th : handleUsages.typedHandles){
                    if(th.kind == GpuHandleKind::Constant && !th.emitted && th.suffix == suffix){
                        m_lineTracker.resetToGenerated(out);
                        for(usize i = openNsSegs.size(); i > 0u; --i)
                            out.append("}\r\n");
                        if(!openNsSegs.empty())
                            out.append("\r\n");
                        const b8 aliased = isBindingAliased("4", "0");
                        __hidden_adhd_slang_decl_emitter::EmitTypedTextureOrSamplerHandleDecl(out, th, m_typeEmitter, m_symbols, namespacePath, aliased, handleUsages.usesSamplerCmp);
                        th.emitted = true;
                        for(const MStringView seg : openNsSegs){
                            out.append("namespace ");
                            out.append(seg.data(), seg.size());
                            out.append("{\r\n");
                        }
                        if(!openNsSegs.empty())
                            out.append("\r\n");
                        break;
                    }
                }
            }
            for(const TypeArg& ta : eff.templateArgs){
                if(ta.type)
                    self(self, ta.type, depth + 1u);
            }
        };
        for(const FieldDecl* f : cls.fields){
            if(f && !f->isStatic)
                checkTypeNeedsConstant(checkTypeNeedsConstant, f->type, 0u);
        }
    };

    const DeclarationDependencyAnalyzer declDeps(m_arena, m_symbols);
    const auto emitImportedNamespaceDecls = [&](const MStringView impNs, const Span<const MStringView> openNsSegs){
        for(const EnumDecl* e : unit.enums){
            if(e && e->isImported && !e->isExtern && e->isGpuReachable && effectiveImportedNs(e->cppNamespace) == impNs)
                emitEnumDecl(out, *e, 0u);
        }

        MVector<const TypeAliasDecl*> impAliases(m_arena);
        MVector<const InterfaceDecl*> impInterfaces(m_arena);
        MVector<const ClassDecl*> impClasses(m_arena);
        for(const TypeAliasDecl* a : unit.typeAliases){
            if(a && a->isImported && !a->isExtern && a->isGpuReachable && effectiveImportedNs(a->cppNamespace) == impNs)
                impAliases.push_back(a);
        }
        for(const InterfaceDecl* iface : unit.interfaces){
            if(iface && iface->isImported && !iface->isExtern && iface->isGpuReachable && effectiveImportedNs(iface->cppNamespace) == impNs)
                impInterfaces.push_back(iface);
        }
        for(const ClassDecl* cls : unit.classes){
            if(cls && cls->isImported && !cls->isExtern && cls->isGpuReachable && !cls->isGpuPipeline && effectiveImportedNs(cls->cppNamespace) == impNs)
                impClasses.push_back(cls);
        }

        MVector<const TypeAliasDecl*> sortedImpAliases(m_arena);
        MVector<const InterfaceDecl*> sortedImpInterfaces(m_arena);
        MVector<const ClassDecl*> sortedImpClasses(m_arena);
        if(!impAliases.empty())
            declDeps.sortTypeAliasesTopologically(impAliases, sortedImpAliases);
        if(!impInterfaces.empty())
            declDeps.sortInterfacesTopologically(impInterfaces, sortedImpInterfaces);
        if(!impClasses.empty())
            declDeps.sortClassesTopologically(impClasses, sortedImpClasses);

        for(const TypeAliasDecl* a : sortedImpAliases){
            if(a) emitTypeAliasDecl(out, *a, 0u);
        }
        for(const Stmt* c : unit.globalConstants){
            if(c && c->isImported && !c->isExtern && c->isGpuReachable && effectiveImportedNs(c->cppNamespace) == impNs)
                emitGlobalConstDecl(out, *c, 0u);
        }
        for(const InterfaceDecl* iface : sortedImpInterfaces){
            if(iface) emitInterfaceDecl(out, *iface, 0u);
        }
        emitConstantHandlesOutsideNamespaces(openNsSegs, true);
        for(const ClassDecl* cls : sortedImpClasses){
            if(cls){
                emitRequiredConstantHandlesForClass(*cls, openNsSegs);
                emitClassDecl(out, *cls, 0u);
                for(const ClassDecl* cs : handleUsages.coherentStructs){
                    if(cs == cls){
                        emitCoherentClassDecl(out, *cls, 0u);
                        break;
                    }
                }
                emittedConstantTargetClasses.push_back(cls);
            }
        }
        emitConstantHandlesOutsideNamespaces(openNsSegs, true);
        for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
            if(sg && sg->isImported && sg->isGpuReachable && effectiveImportedNs(sg->cppNamespace) == impNs)
                emitShaderGlobalDecl(out, *sg, isShaderGlobalBindingAliased(*sg), 0u);
        }
        for(const MethodDecl* fn : unit.freeFunctions){
            if(fn && fn->isImported && !fn->isExtern && fn->hasBody && fn->isGpuReachable && !SymbolTable::IsShaderEntrypoint(*fn) && effectiveImportedNs(fn->cppNamespace) == impNs)
                emitMethodDecl(out, nullptr, *fn, true, 0u);
        }
    };

    MVector<MStringView> openedImportedNamespaces(m_arena);
    for(const MStringView impNs : importedNamespaces){
        if(impNs == namespacePath)
            continue;
        MVector<MStringView> impSegs(m_arena);
        SplitNamespacePath(impNs, impSegs);
        for(const MStringView seg : impSegs){
            out.append("namespace ");
            out.append(seg.data(), seg.size());
            out.append("{\r\n");
        }
        if(!impSegs.empty())
            out.append("\r\n");

        if(!impNs.empty() && !openedImportedNamespaces.empty()){
            for(const MStringView prevNs : openedImportedNamespaces)
                __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(out, impNs, prevNs, m_arena);
            out.append("\r\n");
        }

        emitImportedNamespaceDecls(impNs, Span<const MStringView>(impSegs.data(), impSegs.size()));

        for(usize i = impSegs.size(); i > 0u; --i)
            out.append("}\r\n");
        if(!impSegs.empty())
            out.append("\r\n");
        if(!impNs.empty())
            openedImportedNamespaces.push_back(impNs);
    }

    for(const MStringView impNs : importedNamespaces){
        if(impNs == namespacePath)
            continue;
        MVector<const ClassDecl*> impMaterialInterfaces(m_arena);
        for(const ClassDecl* cls : unit.classes){
            if(cls && cls->isImported && !cls->isExtern && cls->isGpuReachable && cls->isMaterialInterface && effectiveImportedNs(cls->cppNamespace) == impNs)
                impMaterialInterfaces.push_back(cls);
        }
        if(impMaterialInterfaces.empty())
            continue;
        MVector<MStringView> impSegs(m_arena);
        SplitNamespacePath(impNs, impSegs);
        for(const MStringView seg : impSegs){
            out.append("namespace ");
            out.append(seg.data(), seg.size());
            out.append("{\r\n");
        }
        if(!impSegs.empty())
            out.append("\r\n");
        for(const ClassDecl* cls : impMaterialInterfaces)
            emitMaterialInterfaceLoadHelper(out, *cls, impNs, namespacePath, 0u);
        for(usize i = impSegs.size(); i > 0u; --i)
            out.append("}\r\n");
        if(!impSegs.empty())
            out.append("\r\n");
    }

    MVector<MStringView> namespaceSegments(m_arena);
    SplitNamespacePath(namespacePath, namespaceSegments);

    for(const MStringView seg : namespaceSegments){
        out.append("namespace ");
        out.append(seg.data(), seg.size());
        out.append("{\r\n");
    }
    if(!namespaceSegments.empty())
        out.append("\r\n");

    const u32 topIndent = 0u;
    for(const MStringView ns : nonEmptyImportedNamespaces)
        __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(out, namespacePath, ns, m_arena);
    if(!nonEmptyImportedNamespaces.empty())
        out.append("\r\n");

    if(ContainsStringView(importedNamespaces, namespacePath))
        emitImportedNamespaceDecls(namespacePath, Span<const MStringView>(namespaceSegments.data(), namespaceSegments.size()));

    for(const EnumDecl* enumDecl : unit.enums){
        if(enumDecl && !enumDecl->isImported && !enumDecl->isExtern && enumDecl->isGpuReachable)
            emitEnumDecl(out, *enumDecl, topIndent);
    }

    PartitionedUnitDecls decls(m_arena);
    PartitionUnitDeclarations(unit, m_symbols, m_arena, decls);

    const auto emitGlobalConstBucket = [&](const Span<const Stmt* const> bucket){
        b8 any = false;
        for(const Stmt* c : bucket){
            if(c && c->isGpuReachable){
                emitGlobalConstDecl(out, *c, topIndent);
                any = true;
            }
        }
        if(any)
            out.append("\r\n");
    };

    emitGlobalConstBucket(Span<const Stmt* const>(decls.preAliasConsts.data(), decls.preAliasConsts.size()));

    for(const TypeAliasDecl* aliasDecl : decls.sortedAliases){
        if(aliasDecl && aliasDecl->isGpuReachable)
            emitTypeAliasDecl(out, *aliasDecl, topIndent);
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.preClassConsts.data(), decls.preClassConsts.size()));

    for(const InterfaceDecl* ifaceDecl : decls.sortedInterfaces){
        if(ifaceDecl && ifaceDecl->isGpuReachable)
            emitInterfaceDecl(out, *ifaceDecl, topIndent);
    }

    for(const ClassDecl* classDecl : decls.sortedClasses){
        if(!classDecl || !classDecl->isGpuReachable || classDecl->isGpuPipeline)
            continue;
        emitRequiredConstantHandlesForClass(*classDecl, Span<const MStringView>(namespaceSegments.data(), namespaceSegments.size()));
        emitClassDecl(out, *classDecl, topIndent);
        for(const ClassDecl* cs : handleUsages.coherentStructs){
            if(cs == classDecl){
                emitCoherentClassDecl(out, *classDecl, topIndent);
                break;
            }
        }
        emittedConstantTargetClasses.push_back(classDecl);
    }

    emitConstantHandlesOutsideNamespaces(Span<const MStringView>(namespaceSegments.data(), namespaceSegments.size()), false);

    for(const ClassDecl* classDecl : decls.sortedClasses){
        if(classDecl && classDecl->isGpuReachable && classDecl->isGpuPipeline)
            emitGpuPipelineStruct(out, *classDecl, topIndent);
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.postClassConsts.data(), decls.postClassConsts.size()));

    b8 emittedShaderGlobals = false;
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && !sg->isImported && sg->isGpuReachable){
            emitShaderGlobalDecl(out, *sg, isShaderGlobalBindingAliased(*sg), topIndent);
            emittedShaderGlobals = true;
        }
    }
    if(emittedShaderGlobals)
        out.append("\r\n");

    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !fn->isImported && !fn->isExtern && fn->hasBody && fn->isGpuReachable && !SymbolTable::IsShaderEntrypoint(*fn) && fn->isMaterialLoader)
            emitMethodDecl(out, nullptr, *fn, true, topIndent);
    }
    for(const ClassDecl* cls : unit.classes){
        if(cls && cls->isImported && !cls->isExtern && cls->isGpuReachable && cls->isMaterialInterface && effectiveImportedNs(cls->cppNamespace) == namespacePath)
            emitMaterialInterfaceLoadHelper(out, *cls, namespacePath, namespacePath, topIndent);
    }
    for(const ClassDecl* classDecl : decls.sortedClasses){
        if(classDecl && classDecl->isGpuReachable && classDecl->isMaterialInterface)
            emitMaterialInterfaceLoadHelper(out, *classDecl, namespacePath, namespacePath, topIndent);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !fn->isImported && !fn->isExtern && fn->hasBody && fn->isGpuReachable && !SymbolTable::IsShaderEntrypoint(*fn) && !fn->isMaterialLoader)
            emitMethodDecl(out, nullptr, *fn, true, topIndent);
    }

    m_lineTracker.resetToGenerated(out);
    for(usize i = namespaceSegments.size(); i > 0u; --i)
        out.append("}\r\n");
    if(!namespaceSegments.empty())
        out.append("\r\n");

    const Span<const MStringView> importedNsSpan(nonEmptyImportedNamespaces.data(), nonEmptyImportedNamespaces.size());
    b8 hasEntrypoints = false;
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && !fn->isImported && !fn->isExtern && fn->hasBody && SymbolTable::IsShaderEntrypoint(*fn)){
            hasEntrypoints = true;
            break;
        }
    }
    if(!hasEntrypoints){
        for(const ClassDecl* classDecl : decls.sortedClasses){
            if(classDecl && !classDecl->isImported && !classDecl->isExtern && classDecl->isGpuPipeline){
                hasEntrypoints = true;
                break;
            }
        }
    }
    if(hasEntrypoints)
        __hidden_adhd_slang_decl_emitter::EmitUsingNamespaces(out, namespacePath, importedNsSpan);

    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isImported || fn->isExtern || !fn->hasBody)
            continue;
        if(fn->isGpuKernel)
            emitGpuKernel(out, *fn, namespacePath);
        else if(SymbolTable::IsShaderEntrypoint(*fn))
            emitShaderEntrypoint(out, *fn, namespacePath);
    }
    for(const ClassDecl* classDecl : decls.sortedClasses){
        if(classDecl && !classDecl->isImported && !classDecl->isExtern && classDecl->isGpuPipeline)
            emitGpuPipelineEntrypoints(out, *classDecl, namespacePath);
    }

    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void SlangDeclEmitter::emitShaderGlobalDecl(MString& out, const ShaderGlobalDecl& decl, const b8 isAliasedBinding, const u32 indent)const{
    if(!decl.type)
        return;
    m_lineTracker.emitLine(out, decl.span);
    if(decl.kind == ShaderGlobalKind::Binding && isAliasedBinding){
        EmitCodegenIndent(out, indent);
        out.append("[allow(\"parameter-bindings-overlap\")]\r\n");
    }
    EmitCodegenIndent(out, indent);
    if(decl.kind == ShaderGlobalKind::GroupShared){
        out.append("groupshared ");
    }
    else if(decl.kind == ShaderGlobalKind::Binding){
        out.append("[[vk::binding(");
        out.append(decl.bindingText.data(), decl.bindingText.size());
        if(!decl.setText.empty()){
            out.append(", ");
            out.append(decl.setText.data(), decl.setText.size());
        }
        out.append(")]] ");
        if(decl.isGloballyCoherent)
            out.append("globallycoherent ");
    }
    else if(decl.kind == ShaderGlobalKind::PushConstant){
        out.append("[[vk::push_constant]] ");
    }

    const MStringView baseName = m_symbols.resolveBaseTypeName(decl.type->name);
    if(baseName == "UnboundedArray" && !decl.type->templateArgs.empty() && decl.type->templateArgs[0].type){
        m_typeEmitter.emitType(out, *decl.type->templateArgs[0].type);
        out.push_back(' ');
        out.append(decl.name.data(), decl.name.size());
        out.append("[];\r\n");
        return;
    }
    if(baseName == "Array" && decl.type->templateArgs.size() >= 2u && decl.type->templateArgs[0].type){
        m_typeEmitter.emitType(out, *decl.type->templateArgs[0].type);
        out.push_back(' ');
        out.append(decl.name.data(), decl.name.size());
        out.push_back('[');
        m_typeEmitter.emitTypeArg(out, decl.type->templateArgs[1]);
        out.append("];\r\n");
        return;
    }

    m_typeEmitter.emitType(out, *decl.type);
    out.push_back(' ');
    out.append(decl.name.data(), decl.name.size());
    out.append(";\r\n");
}

void SlangDeclEmitter::emitShaderEntrypoint(MString& out, const MethodDecl& method, const MStringView namespacePath)const{
    HashMap<MStringView, MString, MetaArena, MStringViewHash> gsRemap(m_arena);
    if(method.shaderStage == "compute" || method.shaderStage == "mesh" || method.shaderStage == "amplification")
        __hidden_adhd_slang_decl_emitter::EmitHoistedGroupSharedLocals(out, m_typeEmitter, method.name, method.body, namespacePath, m_arena, gsRemap);

    m_lineTracker.emitLine(out, method.span);
    this->recordCompiledEntrypoint(method.name, method.deducedShaderCapabilityMask);
    __hidden_adhd_slang_decl_emitter::EmitShaderCapabilityRequireAttr(out, method.deducedShaderCapabilityMask, m_unitUsesBindlessHandles);
    out.append("[shader(\"");
    out.append(method.shaderStage.data(), method.shaderStage.size());
    out.append("\")]\r\n");
    if(!method.outputTopology.empty()){
        out.append("[outputtopology(\"");
        out.append(method.outputTopology.data(), method.outputTopology.size());
        out.append("\")]\r\n");
    }
    if(method.hasNumThreads)
        __hidden_adhd_slang_decl_emitter::EmitNumThreadsAttr(out, m_typeEmitter, method.numThreads, namespacePath);
    if(method.isEarlyDepthStencil)
        out.append("[earlydepthstencil]\r\n");

    if(method.returnType)
        m_typeEmitter.emitType(out, *method.returnType, namespacePath);
    else
        out.append("void");
    out.push_back(' ');
    out.append(method.name.data(), method.name.size());
    const u8 computeSemMask = (method.shaderStage == "compute") ? method.deducedKernelSemanticMask : KernelSemanticBit::None;
    const ParamDecl* userTidParam = nullptr;
    const ParamDecl* userGtidParam = nullptr;
    const ParamDecl* userGidParam = nullptr;
    const ParamDecl* userGidxParam = nullptr;
    if(computeSemMask != KernelSemanticBit::None){
        for(const ParamDecl& p : method.params){
            switch(GpuPartitionAnalyzer::ClassifyGpuComputeSemantic(p.shaderSemantic)){
            case GpuComputeSemanticKind::DispatchThreadId: if(!userTidParam) userTidParam = &p; break;
            case GpuComputeSemanticKind::GroupThreadId:    if(!userGtidParam) userGtidParam = &p; break;
            case GpuComputeSemanticKind::GroupId:          if(!userGidParam) userGidParam = &p; break;
            case GpuComputeSemanticKind::GroupIndex:       if(!userGidxParam) userGidxParam = &p; break;
            default: break;
            }
        }
    }
    const b8 needSynthTid  = (computeSemMask & KernelSemanticBit::DispatchThreadId) != 0u && userTidParam == nullptr;
    const b8 needSynthGtid = (computeSemMask & KernelSemanticBit::GroupThreadId) != 0u && userGtidParam == nullptr;
    const b8 needSynthGid  = (computeSemMask & KernelSemanticBit::GroupId) != 0u && userGidParam == nullptr;
    const b8 needSynthGidx = (computeSemMask & KernelSemanticBit::GroupIndex) != 0u && userGidxParam == nullptr;
    if(!needSynthTid && !needSynthGtid && !needSynthGid && !needSynthGidx){
        m_typeEmitter.emitParamList(out, method.params, namespacePath);
    }
    else{
        MString plist(m_arena);
        m_typeEmitter.emitParamList(plist, method.params, namespacePath);
        out.push_back('(');
        b8 needComma = false;
        if(plist.size() > 2u){
            out.append(plist.data() + 1u, plist.size() - 2u);
            needComma = true;
        }
        const auto appendSynth = [&](const MStringView decl){
            if(needComma)
                out.append(", ");
            needComma = true;
            out.append(decl.data(), decl.size());
        };
        if(needSynthTid)  appendSynth("uint3 __adhd_tid : SV_DispatchThreadID");
        if(needSynthGtid) appendSynth("uint3 __adhd_gtid : SV_GroupThreadID");
        if(needSynthGid)  appendSynth("uint3 __adhd_gid : SV_GroupID");
        if(needSynthGidx) appendSynth("uint __adhd_gidx : SV_GroupIndex");
        out.push_back(')');
    }
    if(!method.returnSemantic.empty()){
        out.append(" : ");
        out.append(method.returnSemantic.data(), method.returnSemantic.size());
    }
    out.append("{\r\n");
    const auto emitAliasFromUserParam = [&](const u8 bit, const ParamDecl* const userParam, const MStringView synthVar, const b8 isScalarGroupIndex){
        if((computeSemMask & bit) == 0u || !userParam)
            return;
        const TypeRef* unw = userParam->type ? m_symbols.unwrapTypeAlias(userParam->type) : nullptr;
        const MStringView baseName = unw ? m_symbols.resolveBaseTypeName(unw->name) : (userParam->type ? m_symbols.resolveBaseTypeName(userParam->type->name) : MStringView{});
        out.append(isScalarGroupIndex ? "    uint " : "    uint3 ");
        out.append(synthVar.data(), synthVar.size());
        out.append(" = ");
        if(isScalarGroupIndex){
            if(baseName == "u32")
                out.append(userParam->name.data(), userParam->name.size());
            else
                out.append("uint(").append(userParam->name).push_back(')');
        }
        else if(baseName == "u32x3u")
            out.append(userParam->name.data(), userParam->name.size());
        else if(baseName == "u32x2u")
            out.append("uint3(").append(userParam->name).append(", 0u)");
        else
            out.append("uint3(").append(userParam->name).append(", 0u, 0u)");
        out.append(";\r\n");
    };
    emitAliasFromUserParam(KernelSemanticBit::DispatchThreadId, userTidParam, "__adhd_tid", false);
    emitAliasFromUserParam(KernelSemanticBit::GroupThreadId, userGtidParam, "__adhd_gtid", false);
    emitAliasFromUserParam(KernelSemanticBit::GroupId, userGidParam, "__adhd_gid", false);
    emitAliasFromUserParam(KernelSemanticBit::GroupIndex, userGidxParam, "__adhd_gidx", true);
    m_exprEmitter.setGroupSharedRemap(gsRemap.empty() ? nullptr : &gsRemap);
    m_stmtEmitter.emitStatementList(out, method.body, 1u);
    m_exprEmitter.setGroupSharedRemap(nullptr);
    m_lineTracker.resetToGenerated(out);
    out.append("}\r\n\r\n");
}

void SlangDeclEmitter::emitGpuKernel(MString& out, const MethodDecl& method, const MStringView namespacePath)const{
    HashMap<MStringView, MString, MetaArena, MStringViewHash> gsRemap(m_arena);
    __hidden_adhd_slang_decl_emitter::EmitHoistedGroupSharedLocals(out, m_typeEmitter, method.name, method.body, namespacePath, m_arena, gsRemap);

    const usize paramsByteSize = GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(method, m_symbols);
    const b8 useSpill = (paramsByteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes);
    const u8 semMask = method.deducedKernelSemanticMask & static_cast<u8>(~KernelSemanticBit::DispatchThreadId);

    m_lineTracker.resetToGenerated(out);
    out.append("struct __AdhdParams_");
    out.append(method.name.data(), method.name.size());
    out.append("{\r\n");
    out.append("    uint __adhd_count_x;\r\n");
    if(method.gpuKernelDim >= 2u)
        out.append("    uint __adhd_count_y;\r\n");
    if(method.gpuKernelDim >= 3u)
        out.append("    uint __adhd_count_z;\r\n");
    for(const ParamDecl& p : method.params)
        __hidden_adhd_slang_decl_emitter::EmitPushConstantField(out, m_typeEmitter, m_symbols, p.type, p.name, namespacePath, 1u, p.isRowMajor, p.mode, p.isGloballyCoherent);
    MString pcName(m_arena);
    pcName.append("__adhd_pc_");
    pcName.append(method.name.data(), method.name.size());
    const MStringView pcView(pcName.data(), pcName.size());

    out.append("};\r\n");
    __hidden_adhd_slang_decl_emitter::EmitPushConstantOrSpillBinding(out, method.name, pcView, useSpill);

    m_lineTracker.emitLine(out, method.span);
    out.append("void __adhd_kernel_");
    out.append(method.name.data(), method.name.size());
    out.append("(uint3 __adhd_tid");
    b8 needKernelComma = true;
    __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(out, semMask, needKernelComma);
    if(!method.params.empty()){
        MString plist(m_arena);
        m_typeEmitter.emitParamList(plist, method.params, namespacePath);
        if(plist.size() > 2u){
            out.append(", ");
            out.append(plist.data() + 1u, plist.size() - 2u);
        }
    }
    out.append("){\r\n");
    m_exprEmitter.setGroupSharedRemap(gsRemap.empty() ? nullptr : &gsRemap);
    m_stmtEmitter.emitStatementList(out, method.body, 1u);
    m_exprEmitter.setGroupSharedRemap(nullptr);
    m_lineTracker.resetToGenerated(out);
    out.append("}\r\n\r\n");

    this->recordCompiledEntrypoint(method.name, method.deducedShaderCapabilityMask);
    __hidden_adhd_slang_decl_emitter::EmitShaderCapabilityRequireAttr(out, method.deducedShaderCapabilityMask, m_unitUsesBindlessHandles);
    out.append("[shader(\"compute\")]\r\n");
    __hidden_adhd_slang_decl_emitter::EmitNumThreadsAttr(out, m_typeEmitter, method.numThreads, namespacePath);
    out.append("void ");
    out.append(method.name.data(), method.name.size());
    out.append("(uint3 __adhd_tid : SV_DispatchThreadID");
    if((semMask & KernelSemanticBit::GroupThreadId) != 0u)
        out.append(", uint3 __adhd_gtid : SV_GroupThreadID");
    if((semMask & KernelSemanticBit::GroupId) != 0u)
        out.append(", uint3 __adhd_gid : SV_GroupID");
    if((semMask & KernelSemanticBit::GroupIndex) != 0u)
        out.append(", uint __adhd_gidx : SV_GroupIndex");
    out.append("){\r\n");
    if(useSpill)
        __hidden_adhd_slang_decl_emitter::EmitSpillParamsLoad(out, method.name, pcView);
    out.append("    if(__adhd_tid.x >= __adhd_pc_");
    out.append(method.name.data(), method.name.size());
    out.append(".__adhd_count_x");
    if(method.gpuKernelDim >= 2u){
        out.append(" || __adhd_tid.y >= __adhd_pc_");
        out.append(method.name.data(), method.name.size());
        out.append(".__adhd_count_y");
    }
    if(method.gpuKernelDim >= 3u){
        out.append(" || __adhd_tid.z >= __adhd_pc_");
        out.append(method.name.data(), method.name.size());
        out.append(".__adhd_count_z");
    }
    out.append(")\r\n        return;\r\n");

    for(const ParamDecl& p : method.params){
        MString localVar(m_arena);
        localVar.append("__adhd_arg_");
        localVar.append(p.name.data(), p.name.size());
        __hidden_adhd_slang_decl_emitter::EmitPushConstantUnpackExpr(
            out, m_typeEmitter, m_symbols, pcView, p.mode, p.type, p.name, MStringView(localVar.data(), localVar.size()), namespacePath, 1u, p.isGloballyCoherent
        );
    }

    out.append("    __adhd_kernel_");
    out.append(method.name.data(), method.name.size());
    out.append("(__adhd_tid");
    b8 needCallComma = true;
    __hidden_adhd_slang_decl_emitter::AppendKernelSemanticArgs(out, semMask, needCallComma);
    for(const ParamDecl& p : method.params){
        out.append(", __adhd_arg_");
        out.append(p.name.data(), p.name.size());
    }
    out.append(");\r\n}\r\n\r\n");
}

void SlangDeclEmitter::emitGpuPipelineStruct(MString& out, const ClassDecl& pipeline, const u32 indent)const{
    struct PipelineMethodGsRemap{
        const MethodDecl* method = nullptr;
        HashMap<MStringView, MString, MetaArena, MStringViewHash> remap;
        PipelineMethodGsRemap(const MethodDecl* m, MetaArena& arena)noexcept
            : method(m)
            , remap(arena)
        {}
    };
    MVector<PipelineMethodGsRemap> methodGsRemaps(m_arena);
    for(const MethodDecl* m : pipeline.methods){
        if(m && m->access == AccessSpecifier::Public && !m->isExtern && m->isGpuReachable && m->hasBody
            && (m->name == "compute" || m->name == "mesh" || m->name == "amplification")){
            MString ownerPrefix(pipeline.name.data(), pipeline.name.size(), m_arena);
            ownerPrefix.push_back('_');
            ownerPrefix.append(m->name.data(), m->name.size());
            methodGsRemaps.emplace_back(m, m_arena);
            __hidden_adhd_slang_decl_emitter::EmitHoistedGroupSharedLocals(out, m_typeEmitter, MStringView(ownerPrefix.data(), ownerPrefix.size()), m->body, {}, m_arena, methodGsRemaps.back().remap);
        }
    }

    m_lineTracker.resetToGenerated(out);
    EmitCodegenIndent(out, indent);
    out.append("struct __AdhdPipeline_");
    out.append(pipeline.name.data(), pipeline.name.size());
    out.append("{\r\n");

    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->isExtern || !method->isGpuReachable)
            continue;
        if(method->access == AccessSpecifier::Public){
            EmitCodegenIndent(out, indent + 1u);
            if(!method->isConst)
                out.append("[mutating] ");
            if(method->returnType)
                m_typeEmitter.emitType(out, *method->returnType);
            else
                out.append("void");
            out.append(" __adhd_stage_");
            out.append(method->name.data(), method->name.size());
            out.push_back('(');
            b8 needComma = false;
            for(usize pi = 0u; pi < method->params.size(); ++pi){
                if(needComma)
                    out.append(", ");
                needComma = true;
                const ParamDecl& p = method->params[pi];
                const MStringView pBase = p.type ? m_symbols.resolveBaseTypeName(p.type->name) : MStringView{};
                const GpuHandleKind::Enum pHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
                if(pHandleKind != GpuHandleKind::None){
                    const TypeRef* elemType = (p.type && !p.type->templateArgs.empty()) ? p.type->templateArgs[0].type : nullptr;
                    out.append((p.mode == ParamPassingMode::Mut || p.mode == ParamPassingMode::Out) ? "inout " : "in ");
                    m_typeEmitter.emitGpuHandleType(out, pHandleKind, p.mode, elemType, {}, p.isGloballyCoherent);
                }
                else{
                    if(p.mode == ParamPassingMode::Mut || (p.mode == ParamPassingMode::Out && p.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*p.type, m_symbols, false)))
                        out.append("inout ");
                    else if(p.mode == ParamPassingMode::Out)
                        out.append("out ");
                    else if(p.mode == ParamPassingMode::In)
                        out.append("in ");
                    if(p.type)
                        m_typeEmitter.emitTypeForAccess(out, *p.type, p.mode, p.isGloballyCoherent);
                }
                if(!p.name.empty()){
                    out.push_back(' ');
                    out.append(p.name.data(), p.name.size());
                }
            }
            if(method->name == "compute"){
                __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(out, method->deducedKernelSemanticMask, needComma);
            }
            out.append("){\r\n");
            m_exprEmitter.setOwnerClass(&pipeline);
            const HashMap<MStringView, MString, MetaArena, MStringViewHash>* activeGsRemap = nullptr;
            for(const PipelineMethodGsRemap& entry : methodGsRemaps){
                if(entry.method == method && !entry.remap.empty()){
                    activeGsRemap = &entry.remap;
                    break;
                }
            }
            m_exprEmitter.setGroupSharedRemap(activeGsRemap);
            m_stmtEmitter.emitStatementList(out, method->body, indent + 2u);
            m_exprEmitter.setGroupSharedRemap(nullptr);
            m_exprEmitter.setOwnerClass(nullptr);
            m_lineTracker.resetToGenerated(out);
            EmitCodegenIndent(out, indent + 1u);
            out.append("}\r\n\r\n");
        }
        else{
            emitMethodDecl(out, &pipeline, *method, method->hasBody, indent + 1u);
            out.append("\r\n");
        }
    }

    EmitCodegenIndent(out, indent);
    out.append("};\r\n\r\n");
    m_lineTracker.resetToGenerated(out);
}

void SlangDeclEmitter::emitGpuPipelineEntrypoints(MString& out, const ClassDecl& pipeline, const MStringView namespacePath)const{
    MVector<GpuPipelineMergedParam> mergedParams(m_arena);
    GpuPartitionAnalyzer::CollectGpuPipelineMergedParams(pipeline, m_symbols, mergedParams);

    MString pcName(m_arena);
    pcName.append("__adhd_pc_");
    pcName.append(pipeline.name.data(), pipeline.name.size());
    const MStringView pcView(pcName.data(), pcName.size());

    const usize paramsByteSize = mergedParams.empty() ? 0u : GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(pipeline, m_symbols, m_arena);
    const b8 useSpill = !mergedParams.empty() && (paramsByteSize > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes);

    if(!mergedParams.empty()){
        m_lineTracker.resetToGenerated(out);
        out.append("struct __AdhdParams_");
        out.append(pipeline.name.data(), pipeline.name.size());
        out.append("{\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_slang_decl_emitter::EmitPushConstantField(out, m_typeEmitter, m_symbols, mp.type, mp.name, namespacePath, 1u, mp.isRowMajor, mp.mode, mp.isGloballyCoherent);
        out.append("};\r\n");
        __hidden_adhd_slang_decl_emitter::EmitPushConstantOrSpillBinding(out, pipeline.name, pcView, useSpill);
    }

    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;

        m_lineTracker.resetToGenerated(out);
        __hidden_adhd_slang_decl_emitter::EmitShaderCapabilityRequireAttr(out, method->deducedShaderCapabilityMask, m_unitUsesBindlessHandles);
        out.append("[shader(\"");
        out.append(method->name.data(), method->name.size());
        out.append("\")]\r\n");
        if(!method->outputTopology.empty()){
            out.append("[outputtopology(\"");
            out.append(method->outputTopology.data(), method->outputTopology.size());
            out.append("\")]\r\n");
        }
        if(method->hasNumThreads)
            __hidden_adhd_slang_decl_emitter::EmitNumThreadsAttr(out, m_typeEmitter, method->numThreads, namespacePath);
        if(method->isEarlyDepthStencil)
            out.append("[earlydepthstencil]\r\n");

        if(method->returnType)
            m_typeEmitter.emitType(out, *method->returnType, namespacePath);
        else
            out.append("void");
        out.push_back(' ');
        out.append(pipeline.name.data(), pipeline.name.size());
        out.push_back('_');
        out.append(method->name.data(), method->name.size());
        {
            MString fullEntryName(m_arena);
            fullEntryName.reserve(pipeline.name.size() + 1u + method->name.size());
            fullEntryName.append(pipeline.name.data(), pipeline.name.size());
            fullEntryName.push_back('_');
            fullEntryName.append(method->name.data(), method->name.size());
            this->recordCompiledEntrypoint(MStringView(fullEntryName.data(), fullEntryName.size()), method->deducedShaderCapabilityMask);
        }

        MVector<ParamDecl> stageIoParams(m_arena);
        const ParamDecl* userTidParam = nullptr;
        const ParamDecl* userGtidParam = nullptr;
        const ParamDecl* userGidParam = nullptr;
        const ParamDecl* userGidxParam = nullptr;
        for(usize pi = 0u; pi < method->params.size(); ++pi){
            if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *method, pi, method->params[pi], m_symbols)){
                stageIoParams.push_back(method->params[pi]);
                if(method->name == "compute"){
                    const ParamDecl& sp = stageIoParams.back();
                    switch(GpuPartitionAnalyzer::ClassifyGpuComputeSemantic(sp.shaderSemantic)){
                    case GpuComputeSemanticKind::DispatchThreadId: if(!userTidParam) userTidParam = &sp; break;
                    case GpuComputeSemanticKind::GroupThreadId: if(!userGtidParam) userGtidParam = &sp; break;
                    case GpuComputeSemanticKind::GroupId: if(!userGidParam) userGidParam = &sp; break;
                    case GpuComputeSemanticKind::GroupIndex: if(!userGidxParam) userGidxParam = &sp; break;
                    default: break;
                    }
                }
            }
        }
        const u8 computeSemMask = (method->name == "compute")
            ? method->deducedKernelSemanticMask
            : KernelSemanticBit::None;
        const b8 needSynthTid = (computeSemMask & KernelSemanticBit::DispatchThreadId) != 0u && userTidParam == nullptr;
        const b8 needSynthGtid = (computeSemMask & KernelSemanticBit::GroupThreadId) != 0u && userGtidParam == nullptr;
        const b8 needSynthGid = (computeSemMask & KernelSemanticBit::GroupId) != 0u && userGidParam == nullptr;
        const b8 needSynthGidx = (computeSemMask & KernelSemanticBit::GroupIndex) != 0u && userGidxParam == nullptr;
        if(stageIoParams.empty() && !needSynthTid && !needSynthGtid && !needSynthGid && !needSynthGidx){
            out.append("()");
        }
        else{
            MString plist(m_arena);
            m_typeEmitter.emitParamList(plist, Span<const ParamDecl>(stageIoParams.data(), stageIoParams.size()), namespacePath);
            out.push_back('(');
            b8 needEntryComma = false;
            if(plist.size() > 2u){
                out.append(plist.data() + 1u, plist.size() - 2u);
                needEntryComma = true;
            }
            const auto appendSynthSem = [&](const MStringView decl){
                if(needEntryComma)
                    out.append(", ");
                needEntryComma = true;
                out.append(decl.data(), decl.size());
            };
            if(needSynthTid)
                appendSynthSem("uint3 __adhd_synth_tid : SV_DispatchThreadID");
            if(needSynthGtid)
                appendSynthSem("uint3 __adhd_synth_gtid : SV_GroupThreadID");
            if(needSynthGid)
                appendSynthSem("uint3 __adhd_synth_gid : SV_GroupID");
            if(needSynthGidx)
                appendSynthSem("uint __adhd_synth_gidx : SV_GroupIndex");
            out.push_back(')');
        }

        if(!method->returnSemantic.empty()){
            out.append(" : ");
            out.append(method->returnSemantic.data(), method->returnSemantic.size());
        }
        else if(method->name == "fragment" && method->returnType){
            const TypeRef* retUnwrapped = m_symbols.unwrapTypeAlias(method->returnType);
            const MStringView retBase = retUnwrapped ? m_symbols.resolveBaseTypeName(retUnwrapped->name) : MStringView{};
            if(retBase == "f32x4")
                out.append(" : SV_Target0");
        }

        out.append("{\r\n");
        if(useSpill)
            __hidden_adhd_slang_decl_emitter::EmitSpillParamsLoad(out, pipeline.name, pcView);

        for(usize pi = 0u; pi < method->params.size(); ++pi){
            if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *method, pi, method->params[pi], m_symbols))
                continue;
            const ParamDecl& p = method->params[pi];
            MString localVar(m_arena);
            localVar.append("__adhd_arg_");
            localVar.append(p.name.data(), p.name.size());
            __hidden_adhd_slang_decl_emitter::EmitPushConstantUnpackExpr(
                out, m_typeEmitter, m_symbols, pcView, p.mode, p.type, p.name, MStringView(localVar.data(), localVar.size()), namespacePath, 1u, p.isGloballyCoherent
            );
        }

        out.append("    __AdhdPipeline_");
        out.append(pipeline.name.data(), pipeline.name.size());
        out.append(" __adhd_pipe;\r\n");

        const TypeRef* retUnwrapped = method->returnType ? m_symbols.unwrapTypeAlias(method->returnType) : nullptr;
        const b8 returnsVoid = !method->returnType || IsVoidTypeRef(retUnwrapped);
        out.append(returnsVoid ? "    __adhd_pipe.__adhd_stage_" : "    return __adhd_pipe.__adhd_stage_");
        out.append(method->name.data(), method->name.size());
        out.push_back('(');
        b8 needCallComma = false;
        for(usize pi = 0u; pi < method->params.size(); ++pi){
            if(needCallComma)
                out.append(", ");
            needCallComma = true;
            const ParamDecl& p = method->params[pi];
            if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, *method, pi, p, m_symbols)){
                out.append(p.name.data(), p.name.size());
            }
            else{
                out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
        }
        if(method->name == "compute"){
            const auto appendForwardedSemArg = [&](const ParamDecl* const userParam, const MStringView synthName, const b8 isScalarGroupIndex){
                if(needCallComma)
                    out.append(", ");
                needCallComma = true;
                if(!userParam){
                    out.append(synthName.data(), synthName.size());
                    return;
                }
                const TypeRef* unw = userParam->type ? m_symbols.unwrapTypeAlias(userParam->type) : nullptr;
                const MStringView baseName = unw ? m_symbols.resolveBaseTypeName(unw->name) : (userParam->type ? m_symbols.resolveBaseTypeName(userParam->type->name) : MStringView{});
                if(isScalarGroupIndex){
                    if(baseName == "u32")
                        out.append(userParam->name.data(), userParam->name.size());
                    else
                        out.append("uint(").append(userParam->name).push_back(')');
                    return;
                }
                if(baseName == "u32x3u")
                    out.append(userParam->name.data(), userParam->name.size());
                else if(baseName == "u32x2u")
                    out.append("uint3(").append(userParam->name).append(", 0u)");
                else
                    out.append("uint3(").append(userParam->name).append(", 0u, 0u)");
            };
            if((computeSemMask & KernelSemanticBit::DispatchThreadId) != 0u)
                appendForwardedSemArg(userTidParam, "__adhd_synth_tid", false);
            if((computeSemMask & KernelSemanticBit::GroupThreadId) != 0u)
                appendForwardedSemArg(userGtidParam, "__adhd_synth_gtid", false);
            if((computeSemMask & KernelSemanticBit::GroupId) != 0u)
                appendForwardedSemArg(userGidParam, "__adhd_synth_gid", false);
            if((computeSemMask & KernelSemanticBit::GroupIndex) != 0u)
                appendForwardedSemArg(userGidxParam, "__adhd_synth_gidx", true);
        }
        out.append(");\r\n}\r\n\r\n");
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

