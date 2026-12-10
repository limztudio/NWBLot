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


[[nodiscard]] MStringView FormatSlangOperatorHelperName(const MStringView opSym, const usize arity)noexcept{
    if(arity == 0u){
        if(opSym == "+") return "__adhd_op_pos_0";
        if(opSym == "-") return "__adhd_op_neg_0";
        if(opSym == "~") return "__adhd_op_bitnot_0";
        return {};
    }
    if(opSym == "+") return "__adhd_op_add_1";
    if(opSym == "-") return "__adhd_op_sub_1";
    if(opSym == "*") return "__adhd_op_mul_1";
    if(opSym == "/") return "__adhd_op_div_1";
    if(opSym == "%") return "__adhd_op_mod_1";
    if(opSym == "|") return "__adhd_op_bitor_1";
    if(opSym == "&") return "__adhd_op_bitand_1";
    if(opSym == "^") return "__adhd_op_bitxor_1";
    if(opSym == "<<") return "__adhd_op_shl_1";
    if(opSym == ">>") return "__adhd_op_shr_1";
    if(opSym == "==") return "__adhd_op_eq_1";
    if(opSym == "!=") return "__adhd_op_ne_1";
    if(opSym == "<") return "__adhd_op_lt_1";
    if(opSym == "<=") return "__adhd_op_le_1";
    if(opSym == ">") return "__adhd_op_gt_1";
    if(opSym == ">=") return "__adhd_op_ge_1";
    if(opSym == "+=") return "__adhd_op_add_eq_1";
    if(opSym == "-=") return "__adhd_op_sub_eq_1";
    if(opSym == "*=") return "__adhd_op_mul_eq_1";
    if(opSym == "/=") return "__adhd_op_div_eq_1";
    if(opSym == "%=") return "__adhd_op_mod_eq_1";
    if(opSym == "|=") return "__adhd_op_or_eq_1";
    if(opSym == "&=") return "__adhd_op_and_eq_1";
    if(opSym == "^=") return "__adhd_op_xor_eq_1";
    if(opSym == "<<=") return "__adhd_op_shl_eq_1";
    if(opSym == ">>=") return "__adhd_op_shr_eq_1";
    return {};
}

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
    // When no extra SPIR-V capability is required, Slang's target profile (-profile spirv_1_5)
    // already supplies baseline + spvShaderNonUniformEXT without restricting stage capabilities.
    if(deducedShaderCapabilityMask == ShaderCapabilityBit::None)
        return;
    b8 usesSpirv16 = false;
    b8 usesVulkanMemoryModel = false;
    for(const ShaderCapabilityInfo& entry : s_ShaderCapabilityTable){
        if((deducedShaderCapabilityMask & entry.bit) != 0u){
            usesSpirv16 = usesSpirv16 || entry.requiresSpirv16;
            usesVulkanMemoryModel = usesVulkanMemoryModel || entry.requiresVulkanMemoryModel;
        }
    }
    out.append("[require(");
    b8 firstCap = true;
    const auto appendCap = [&](const MStringView capName){
        if(!firstCap)
            out.append(", ");
        firstCap = false;
        out.append(capName.data(), capName.size());
    };
    if(usesVulkanMemoryModel){
        appendCap(s_Spirv16TargetProfile);
        appendCap(s_SpvVulkanMemoryModelCapability);
        appendCap(s_SpvReplicatedCompositesCapability);
    }
    else if(usesSpirv16){
        appendCap(s_Spirv16TargetProfile);
    }
    if(usesBindlessHandles){
        if(!usesSpirv16)
            appendCap(s_Spirv15TargetProfile);
        for(const MStringView cap : s_Spirv15BaselineCapabilities)
            appendCap(cap);
        appendCap(s_SpvShaderNonUniformCapability);
    }
    for(const ShaderCapabilityInfo& entry : s_ShaderCapabilityTable){
        if((deducedShaderCapabilityMask & entry.bit) != 0u)
            appendCap(entry.slangCapability);
    }
    out.append(")]\r\n");
}

void EmitWaveSizeAttr(
    MString& out,
    const SlangTypeEmitter& typeEmitter,
    const MStringView waveSizeText,
    const MStringView qualifyNamespace
){
    if(waveSizeText.empty())
        return;
    out.append("[WaveSize(");
    typeEmitter.emitConstantToken(out, waveSizeText, qualifyNamespace, true);
    out.append(")]\r\n");
}

struct SlangHelperNeeds{
    b8 needFloatInverse = false;
    b8 needDoubleInverse = false;
    b8 needLengthSq = false;
    b8 needDivideUp = false;
    b8 needAlignUp = false;
    b8 needMatSplat = false;
    b8 needMatPromote4x4 = false;
};

void ScanStmtForSlangHelpers(const Stmt& stmt, const SymbolTable& symbols, SlangHelperNeeds& out)noexcept;

void ScanExprForSlangHelpers(const Expr& expr, const SymbolTable& symbols, SlangHelperNeeds& out)noexcept{
    if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::Identifier){
        if(expr.isBuiltinCall){
            if(expr.lhs->text == "Inverse" && !expr.arguments.empty() && expr.arguments[0]){
                const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(expr.arguments[0]->resolvedSimdType);
                if(matInfo && matInfo->isDoubleReg)
                    out.needDoubleInverse = true;
                else
                    out.needFloatInverse = true;
            }
            else if(expr.lhs->text == "LengthSq"){
                out.needLengthSq = true;
            }
            else if(expr.lhs->text == "DivideUp"){
                out.needDivideUp = true;
            }
            else if(expr.lhs->text == "AlignUp"){
                out.needAlignUp = true;
            }
        }
        else if(!expr.isUserCallableCall && expr.arguments.size() == 1u){
            const MStringView baseCallee = symbols.resolveBaseTypeName(expr.lhs->text);
            if(!SlangSemantics::MapMatrixType(baseCallee).empty() || baseCallee == "MatrixSingle" || baseCallee == "MatrixDouble"){
                out.needMatSplat = true;
                out.needMatPromote4x4 = true;
            }
        }
    }
    if(expr.lhs)
        ScanExprForSlangHelpers(*expr.lhs, symbols, out);
    if(expr.rhs)
        ScanExprForSlangHelpers(*expr.rhs, symbols, out);
    for(const Expr* arg : expr.arguments){
        if(arg)
            ScanExprForSlangHelpers(*arg, symbols, out);
    }
    for(const Stmt* s : expr.lambdaBody){
        if(s)
            ScanStmtForSlangHelpers(*s, symbols, out);
    }
}

void ScanStmtForSlangHelpers(const Stmt& stmt, const SymbolTable& symbols, SlangHelperNeeds& out)noexcept{
    if(stmt.kind == StmtKind::VarDecl && stmt.isCtorInit && stmt.arguments.size() == 1u && stmt.varType){
        const TypeRef* unw = symbols.unwrapTypeAlias(stmt.varType);
        const MStringView baseType = symbols.resolveBaseTypeName(unw ? unw->name : stmt.varType->name);
        if(!SlangSemantics::MapMatrixType(baseType).empty() || baseType == "MatrixSingle" || baseType == "MatrixDouble"){
            out.needMatSplat = true;
            out.needMatPromote4x4 = true;
        }
    }
    if(stmt.initStmt) ScanStmtForSlangHelpers(*stmt.initStmt, symbols, out);
    if(stmt.condition) ScanExprForSlangHelpers(*stmt.condition, symbols, out);
    if(stmt.stepExpr) ScanExprForSlangHelpers(*stmt.stepExpr, symbols, out);
    if(stmt.expr) ScanExprForSlangHelpers(*stmt.expr, symbols, out);
    for(const Expr* arg : stmt.arguments){
        if(arg) ScanExprForSlangHelpers(*arg, symbols, out);
    }
    for(const Stmt* s : stmt.statements){
        if(s) ScanStmtForSlangHelpers(*s, symbols, out);
    }
    for(const Stmt* s : stmt.elseStatements){
        if(s) ScanStmtForSlangHelpers(*s, symbols, out);
    }
    for(const SwitchCase& sc : stmt.switchCases){
        if(sc.matchExpr) ScanExprForSlangHelpers(*sc.matchExpr, symbols, out);
        for(const Stmt* s : sc.statements){
            if(s) ScanStmtForSlangHelpers(*s, symbols, out);
        }
    }
}

void EmitSlangLengthSqHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_LENGTH_SQ_DEFINED\r\n"
        "#define __ADHD_LENGTH_SQ_DEFINED\r\n"
        "static float __adhd_length_sq(in float2 v){ return dot(v, v); }\r\n"
        "static float __adhd_length_sq(in float3 v){ return dot(v, v); }\r\n"
        "static float __adhd_length_sq(in float4 v){ return dot(v, v); }\r\n"
        "static double __adhd_length_sq(in double2 v){ return dot(v, v); }\r\n"
        "static double __adhd_length_sq(in double3 v){ return dot(v, v); }\r\n"
        "static double __adhd_length_sq(in double4 v){ return dot(v, v); }\r\n"
        "static half __adhd_length_sq(in half2 v){ return dot(v, v); }\r\n"
        "static half __adhd_length_sq(in half3 v){ return dot(v, v); }\r\n"
        "static half __adhd_length_sq(in half4 v){ return dot(v, v); }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangDivideUpHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_DIVIDE_UP_DEFINED\r\n"
        "#define __ADHD_DIVIDE_UP_DEFINED\r\n"
        "static uint __adhd_divide_up_u32(in uint v, in uint d){ return (v + d - 1u) / d; }\r\n"
        "static int __adhd_divide_up_i32(in int v, in int d){ return (v + d - 1) / d; }\r\n"
        "static uint64_t __adhd_divide_up_u64(in uint64_t v, in uint64_t d){ return (v + d - 1ull) / d; }\r\n"
        "static int64_t __adhd_divide_up_i64(in int64_t v, in int64_t d){ return (v + d - 1ll) / d; }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangAlignUpHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_ALIGN_UP_DEFINED\r\n"
        "#define __ADHD_ALIGN_UP_DEFINED\r\n"
        "static uint __adhd_align_up_u32(in uint v, in uint a){ return ((v + a - 1u) / a) * a; }\r\n"
        "static int __adhd_align_up_i32(in int v, in int a){ return ((v + a - 1) / a) * a; }\r\n"
        "static uint64_t __adhd_align_up_u64(in uint64_t v, in uint64_t a){ return ((v + a - 1ull) / a) * a; }\r\n"
        "static int64_t __adhd_align_up_i64(in int64_t v, in int64_t a){ return ((v + a - 1ll) / a) * a; }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangMatSplatHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_MAT_SPLAT_DEFINED\r\n"
        "#define __ADHD_MAT_SPLAT_DEFINED\r\n"
        "static float3x3 __adhd_mat_splat_f3x3(in float s){ return float3x3(float3(s), float3(s), float3(s)); }\r\n"
        "static float3x4 __adhd_mat_splat_f3x4(in float s){ return float3x4(float4(s), float4(s), float4(s)); }\r\n"
        "static float4x4 __adhd_mat_splat_f4x4(in float s){ return float4x4(float4(s), float4(s), float4(s), float4(s)); }\r\n"
        "static double3x3 __adhd_mat_splat_d3x3(in double s){ return double3x3(double3(s), double3(s), double3(s)); }\r\n"
        "static double3x4 __adhd_mat_splat_d3x4(in double s){ return double3x4(double4(s), double4(s), double4(s)); }\r\n"
        "static double4x4 __adhd_mat_splat_d4x4(in double s){ return double4x4(double4(s), double4(s), double4(s), double4(s)); }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangMatPromoteHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_MAT_PROMOTE_DEFINED\r\n"
        "#define __ADHD_MAT_PROMOTE_DEFINED\r\n"
        "static float4x4 __adhd_mat_promote_f3x3(in float3x3 m){ return float4x4(float4(m[0], 0.0f), float4(m[1], 0.0f), float4(m[2], 0.0f), float4(0.0f, 0.0f, 0.0f, 1.0f)); }\r\n"
        "static float4x4 __adhd_mat_promote_f3x4(in float3x4 m){ return float4x4(m[0], m[1], m[2], float4(0.0f, 0.0f, 0.0f, 1.0f)); }\r\n"
        "static double4x4 __adhd_mat_promote_d3x3(in double3x3 m){ return double4x4(double4(m[0], 0.0), double4(m[1], 0.0), double4(m[2], 0.0), double4(0.0, 0.0, 0.0, 1.0)); }\r\n"
        "static double4x4 __adhd_mat_promote_d3x4(in double3x4 m){ return double4x4(m[0], m[1], m[2], double4(0.0, 0.0, 0.0, 1.0)); }\r\n"
        "#endif\r\n\r\n"
    );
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

void EmitStageTessAndGeomAttrs(
    MString& out,
    const SlangTypeEmitter& typeEmitter,
    const MethodDecl& method,
    const MStringView namespacePath,
    const MStringView patchConstantFuncOverride
){
    if(!method.tessDomain.empty()){
        out.append("[domain(\"");
        out.append(method.tessDomain.data(), method.tessDomain.size());
        out.append("\")]\r\n");
    }
    if(!method.tessPartitioning.empty()){
        out.append("[partitioning(\"");
        out.append(method.tessPartitioning.data(), method.tessPartitioning.size());
        out.append("\")]\r\n");
    }
    if(!method.outputTopology.empty()){
        out.append("[outputtopology(\"");
        out.append(method.outputTopology.data(), method.outputTopology.size());
        out.append("\")]\r\n");
    }
    if(!method.outputControlPointsText.empty()){
        out.append("[outputcontrolpoints(");
        typeEmitter.emitConstantToken(out, method.outputControlPointsText, namespacePath, true);
        out.append(")]\r\n");
    }
    const MStringView effectivePatchConstFn = !patchConstantFuncOverride.empty()
        ? patchConstantFuncOverride
        : method.patchConstantFunc;
    if(!effectivePatchConstFn.empty()){
        out.append("[patchconstantfunc(\"");
        out.append(effectivePatchConstFn.data(), effectivePatchConstFn.size());
        out.append("\")]\r\n");
    }
    if(!method.maxTessFactorText.empty()){
        out.append("[maxtessfactor(");
        typeEmitter.emitConstantToken(out, method.maxTessFactorText, namespacePath, true);
        out.append(")]\r\n");
    }
    if(!method.maxVertexCountText.empty()){
        out.append("[maxvertexcount(");
        typeEmitter.emitConstantToken(out, method.maxVertexCountText, namespacePath, true);
        out.append(")]\r\n");
    }
    if(!method.geometryInstanceCountText.empty()){
        out.append("[instance(");
        typeEmitter.emitConstantToken(out, method.geometryInstanceCountText, namespacePath, true);
        out.append(")]\r\n");
    }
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
    b8 usesPtr = false;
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
    else if(hk == GpuHandleKind::Ptr){
        out.usesPtr = true;
    }
    else if(hk != GpuHandleKind::None && elemType){
        if(hk == GpuHandleKind::Texture2D || hk == GpuHandleKind::Texture3D || hk == GpuHandleKind::Texture2DArray || hk == GpuHandleKind::TextureCube || hk == GpuHandleKind::Texture1D || hk == GpuHandleKind::TextureCubeArray)
            out.usesSampler = true;
        MString suffix(arena);
        typeEmitter.appendGpuHandleMangledSuffix(suffix, *elemType);
        const b8 markCoherent = isGloballyCoherent
            && (hk == GpuHandleKind::RWTexture2D || hk == GpuHandleKind::RWTexture3D || hk == GpuHandleKind::RWTexture2DArray || hk == GpuHandleKind::RWTexture1D);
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
    const TypeRef* substituted = !typeEmitter.activeTemplateParams().empty()
        ? symbols.substituteTypeParams(*type, typeEmitter.activeTemplateParams(), typeEmitter.activeTemplateArgs())
        : type;
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(substituted ? substituted : type);
    const TypeRef& effective = unwrapped ? *unwrapped : (substituted ? *substituted : *type);
    const MStringView baseName = symbols.resolveBaseTypeName(effective.name);
    const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseName);
    const TypeRef* elemType = (!effective.templateArgs.empty() ? effective.templateArgs[0].type : nullptr);
    RecordClassifiedGpuHandle(hk, elemType, typeEmitter, arena, out, fromFieldOrLocal, isGloballyCoherent);
    for(const TypeArg& targ : effective.templateArgs){
        if(targ.type)
            RecordGpuHandleTypeRef(targ.type, typeEmitter, symbols, arena, out, fromFieldOrLocal, isGloballyCoherent, depth + 1u);
    }
    if(hk == GpuHandleKind::None){
        if(const ClassDecl* cls = symbols.findClass(baseName); cls && (!cls->isExtern || cls->isSlangStruct) && !cls->isGpuPipeline){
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
                    RecordGpuHandleTypeRef(f->type, typeEmitter, symbols, arena, out, !f->isConst, !f->isConst && (isGloballyCoherent || f->isGloballyCoherent), depth + 1u);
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
            const TypeRef* rawElemType = (!expr.callTemplateArgs.empty() ? expr.callTemplateArgs[0].type : nullptr);
            const TypeRef* elemType = (rawElemType && !typeEmitter.activeTemplateParams().empty())
                ? symbols.substituteTypeParams(*rawElemType, typeEmitter.activeTemplateParams(), typeEmitter.activeTemplateArgs())
                : rawElemType;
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
        if(!cls || !cls->isGpuReachable || (cls->isGpuPipeline && !cls->templateParams.empty()))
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
        if(!fn || !fn->isGpuReachable || (fn->isGpuKernel && !fn->templateParams.empty()))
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
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        const Span<const TemplateParamDecl> prevParams = typeEmitter.activeTemplateParams();
        const Span<const TypeArg> prevArgs = typeEmitter.activeTemplateArgs();
        if(inst->concreteKernel && inst->templateKernel){
            typeEmitter.setActiveTemplateContext(inst->templateKernel->templateParams, inst->templateArgs);
            if(GpuPartitionAnalyzer::ComputeGpuKernelParamsByteSize(*inst->concreteKernel, symbols) > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
                out.usesParamSpill = true;
            RecordGpuHandleTypeRef(inst->concreteKernel->returnType, typeEmitter, symbols, arena, out, false);
            for(const ParamDecl& p : inst->concreteKernel->params)
                RecordGpuHandleTypeRef(p.type, typeEmitter, symbols, arena, out, false, p.isGloballyCoherent);
            if(inst->concreteKernel->hasBody){
                for(const Stmt* s : inst->concreteKernel->body){
                    if(s)
                        RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
                }
            }
        }
        else if(inst->concretePipeline && inst->templatePipeline){
            typeEmitter.setActiveTemplateContext(inst->templatePipeline->templateParams, inst->templateArgs);
            if(GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(*inst->concretePipeline, symbols, arena) > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
                out.usesParamSpill = true;
            for(const MethodDecl* cm : inst->concretePipeline->methods){
                if(!cm || !cm->isGpuReachable)
                    continue;
                RecordGpuHandleTypeRef(cm->returnType, typeEmitter, symbols, arena, out, false);
                for(const ParamDecl& p : cm->params)
                    RecordGpuHandleTypeRef(p.type, typeEmitter, symbols, arena, out, false, p.isGloballyCoherent);
                if(cm->hasBody){
                    for(const Stmt* s : cm->body){
                        if(s)
                            RecordGpuHandleStmt(*s, typeEmitter, symbols, arena, out);
                    }
                }
            }
        }
        typeEmitter.setActiveTemplateContext(prevParams, prevArgs);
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
        out.append("    float atomicMin(uint i, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
            .append(arrName).append("[NonUniformResourceIndex(slot)]); InterlockedMin(__fb[(")
            .append(offsetPrefix).append("i * 4u) >> 2u], value, prev); return prev; }\r\n");
        out.append("    float atomicMax(uint i, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
            .append(arrName).append("[NonUniformResourceIndex(slot)]); InterlockedMax(__fb[(")
            .append(offsetPrefix).append("i * 4u) >> 2u], value, prev); return prev; }\r\n");
        out.append("    float atomicExchange(uint i, float value) { uint prev = 0u; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedExchange(")
            .append(offsetPrefix).append("i * 4u, asuint(value), prev); return asfloat(prev); }\r\n");
        out.append("    float atomicCompareExchange(uint i, float compareValue, float newValue) { uint prev = 0u; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange(")
            .append(offsetPrefix).append("i * 4u, asuint(compareValue), asuint(newValue), prev); return asfloat(prev); }\r\n");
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
        out.append("    float atomicMinF32(uint byteOffset, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
            .append(arrName).append("[NonUniformResourceIndex(slot)]); InterlockedMin(__fb[byteOffset >> 2u], value, prev); return prev; }\r\n");
        out.append("    float atomicMaxF32(uint byteOffset, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
            .append(arrName).append("[NonUniformResourceIndex(slot)]); InterlockedMax(__fb[byteOffset >> 2u], value, prev); return prev; }\r\n");
        out.append("    float atomicCompareExchangeF32(uint byteOffset, float compareValue, float newValue) { uint prev = 0u; ")
            .append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange(byteOffset, asuint(compareValue), asuint(newValue), prev); return asfloat(prev); }\r\n");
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
        if(!hasSpanFields){
            const MStringView rawRetT = isRw ? MStringView("RWByteAddressBuffer") : MStringView("ByteAddressBuffer");
            const MStringView sbRetT = isRw ? MStringView("RWStructuredBuffer<T>") : MStringView("StructuredBuffer<T>");
            out.append("    ").append(rawRetT).append(" rawBuffer() { return ").append(arrName).append("[NonUniformResourceIndex(slot)]; }\r\n");
            out.append("    ").append(rawRetT).append(" rawBufferUniform() { return ").append(arrName).append("[slot]; }\r\n");
            out.append("    ").append(sbRetT).append(" asStructuredBuffer() { return __getEquivalentStructuredBuffer<T>(").append(arrName).append("[NonUniformResourceIndex(slot)]); }\r\n");
            out.append("    ").append(sbRetT).append(" asStructuredBufferUniform() { return __getEquivalentStructuredBuffer<T>(").append(arrName).append("[slot]); }\r\n");
        }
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
        const MStringView rawRetT = isRw ? MStringView("RWByteAddressBuffer") : MStringView("ByteAddressBuffer");
        out.append("struct ").append(structName).append("\r\n{\r\n");
        out.append("    uint slot;\r\n");
        out.append("    static ").append(structName).append(" __make(uint inSlot) { ").append(structName).append(" r; r.slot = inSlot; return r; }\r\n");
        out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
        out.append("    ").append(rawRetT).append(" get() { return ").append(arrName).append("[NonUniformResourceIndex(slot)]; }\r\n");
        out.append("    ").append(rawRetT).append(" getUniform() { return ").append(arrName).append("[slot]; }\r\n");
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

void EmitBindlessPtrPreamble(MString& out){
    const auto emitPtrStruct = [&](const MStringView structName, const b8 isRw){
        const MStringView accessQual = isRw ? MStringView("Access.ReadWrite") : MStringView("Access.Read");
        out.append("struct ").append(structName).append("<T>\r\n{\r\n");
        out.append("    uint64_t address;\r\n");
        out.append("    static ").append(structName).append("<T> __make(uint64_t inAddr) { ").append(structName).append("<T> r; r.address = inAddr; return r; }\r\n");
        out.append("    bool valid() { return address != 0ull; }\r\n");
        out.append("    uint64_t raw() { return address; }\r\n");
        out.append("    ").append(structName).append("<T> byteOffset(uint64_t bytes) { return __make(address != 0ull ? (address + bytes) : 0ull); }\r\n");
        out.append("    ").append(structName).append("<T> offset(uint64_t elements) { return byteOffset(elements * uint64_t(sizeof(T))); }\r\n");
        out.append("    Ptr<T> rawPtr() { return Ptr<T>(address); }\r\n");
        out.append("    T load() { return Ptr<T, ").append(accessQual).append(", AddressSpace.Device, ScalarDataLayout>(address)[0u]; }\r\n");
        if(isRw)
            out.append("    void store(T value) { Ptr<T, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[0u] = value; }\r\n");
        out.append("    __subscript(uint i) -> T\r\n    {\r\n");
        out.append("        get { return Ptr<T, ").append(accessQual).append(", AddressSpace.Device, ScalarDataLayout>(address)[i]; }\r\n");
        if(isRw)
            out.append("        set { Ptr<T, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i] = newValue; }\r\n");
        out.append("    }\r\n};\r\n\r\n");
    };
    emitPtrStruct("__AdhdGpuPtrRO", false);
    emitPtrStruct("__AdhdGpuPtrRW", true);
    out.append("extension<T> __AdhdGpuPtrRO<T>\r\n{\r\n");
    out.append("    __implicit_conversion(0)\r\n    __init(__AdhdGpuPtrRW<T> src) { address = src.address; }\r\n};\r\n\r\n");

    struct PtrAtomicOpPair{ MStringView method; MStringView intrinsic; };
    static constexpr PtrAtomicOpPair kPtrIntOps[] = {
        { "atomicAdd",      "InterlockedAdd" },
        { "atomicMin",      "InterlockedMin" },
        { "atomicMax",      "InterlockedMax" },
        { "atomicAnd",      "InterlockedAnd" },
        { "atomicOr",       "InterlockedOr" },
        { "atomicXor",      "InterlockedXor" },
        { "atomicExchange", "InterlockedExchange" },
    };
    for(const MStringView intT : Array<MStringView, 4>{{"uint", "int", "uint64_t", "int64_t"}}){
        out.append("extension __AdhdGpuPtrRW<").append(intT).append(">\r\n{\r\n");
        for(const PtrAtomicOpPair& op : kPtrIntOps){
            out.append("    ").append(intT).append(" ").append(op.method).append("(uint i, ").append(intT).append(" value) { ")
                .append(intT).append(" prev = ").append(intT).append("(0); ")
                .append(op.intrinsic).append("(Ptr<").append(intT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], value, prev); return prev; }\r\n");
        }
        out.append("    ").append(intT).append(" atomicCompareExchange(uint i, ").append(intT).append(" compareValue, ").append(intT).append(" newValue) { ")
            .append(intT).append(" prev = ").append(intT).append("(0); InterlockedCompareExchange(Ptr<")
            .append(intT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], compareValue, newValue, prev); return prev; }\r\n};\r\n\r\n");
    }
    out.append("extension __AdhdGpuPtrRW<float>\r\n{\r\n");
    for(const MStringView fMethod : Array<MStringView, 3>{{"atomicAdd", "atomicMin", "atomicMax"}}){
        const MStringView intr = (fMethod == "atomicAdd") ? MStringView("InterlockedAdd")
            : ((fMethod == "atomicMin") ? MStringView("InterlockedMin") : MStringView("InterlockedMax"));
        out.append("    float ").append(fMethod).append("(uint i, float value) { float prev = 0.0f; ")
            .append(intr).append("(Ptr<float, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], value, prev); return prev; }\r\n");
    }
    out.append("    float atomicExchange(uint i, float value) { uint prev = 0u; InterlockedExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], asuint(value), prev); return asfloat(prev); }\r\n");
    out.append("    float atomicCompareExchange(uint i, float compareValue, float newValue) { uint prev = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], asuint(compareValue), asuint(newValue), prev); return asfloat(prev); }\r\n");
    out.append("};\r\n\r\n");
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
        if(dimCount == 1u){
            out.append("    uint getDimensions() { uint w = 0u; ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(w); return w; }\r\n");
            if(hasMipLevelOverload)
                out.append("    uint getDimensions(uint mipLevel) { uint w = 0u; uint levels = 0u; ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(mipLevel, w, levels); return w; }\r\n");
        }
        else if(dimCount == 2u){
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
                fullStruct.append("Coherent");
            fullStruct.push_back('_');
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
        emitRWTexture("RWTexture2D", "__adhd_gpu_rwtex2d_", "__AdhdGpuRWTexture2D", "uint2", 2u);
        return;
    }
    if(entry.kind == GpuHandleKind::Texture3D){
        emitSampledTexture("Texture3D", "__adhd_gpu_tex3d_", "__AdhdGpuTexture3D_", Core::s_DefaultBindlessHeapAbi.sampledImage3DBinding, "float3", "float3", "int4", 3u, true, false, false);
        return;
    }
    if(entry.kind == GpuHandleKind::RWTexture3D){
        emitRWTexture("RWTexture3D", "__adhd_gpu_rwtex3d_", "__AdhdGpuRWTexture3D", "uint3", 3u);
        return;
    }
    if(entry.kind == GpuHandleKind::Texture2DArray){
        emitSampledTexture("Texture2DArray", "__adhd_gpu_tex2darr_", "__AdhdGpuTexture2DArray_", Texture2DArrayBindingIndex(symbols, entry.elemType), "float3", "float2", "int4", 3u, true, true, true);
        return;
    }
    if(entry.kind == GpuHandleKind::RWTexture2DArray){
        emitRWTexture("RWTexture2DArray", "__adhd_gpu_rwtex2darr_", "__AdhdGpuRWTexture2DArray", "uint3", 3u);
        return;
    }
    if(entry.kind == GpuHandleKind::TextureCube){
        emitSampledTexture("TextureCube", "__adhd_gpu_texcube_", "__AdhdGpuTextureCube_", Core::s_DefaultBindlessHeapAbi.sampledImageCubeBinding, "float3", "float3", "", 2u, true, true, true);
        return;
    }
    if(entry.kind == GpuHandleKind::Texture1D){
        emitSampledTexture("Texture1D", "__adhd_gpu_tex1d_", "__AdhdGpuTexture1D_", Core::s_DefaultBindlessHeapAbi.sampledImage1DBinding, "float", "float", "int2", 1u, true, false, true);
        return;
    }
    if(entry.kind == GpuHandleKind::RWTexture1D){
        emitRWTexture("RWTexture1D", "__adhd_gpu_rwtex1d_", "__AdhdGpuRWTexture1D", "uint", 1u);
        return;
    }
    if(entry.kind == GpuHandleKind::Texture2DMS){
        MString resT(out.get_allocator().arena());
        resT.append("Texture2DMS<").append(slangT.data(), slangT.size()).push_back('>');
        MString arrName(out.get_allocator().arena());
        arrName.append("__adhd_gpu_tex2dms_").append(entry.suffix);
        appendBinding(Core::s_DefaultBindlessHeapAbi.sampledImage2DMSBinding, Core::s_DefaultBindlessHeapAbi.resourceSetIndex, resT, arrName);
        out.append("struct __AdhdGpuTexture2DMS_").append(entry.suffix).append("\r\n{\r\n");
        out.append("    uint slot;\r\n");
        out.append("    static __AdhdGpuTexture2DMS_").append(entry.suffix).append(" __make(uint inSlot) { __AdhdGpuTexture2DMS_").append(entry.suffix).append(" r; r.slot = inSlot; return r; }\r\n");
        out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
        emitGetDimensions(arrName, 3u, false);
        out.append("    ").append(slangT).append(" load(int2 coord, int sampleIndex) { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load(coord, sampleIndex); }\r\n");
        out.append("    ").append(slangT).append(" loadUniform(int2 coord, int sampleIndex) { return ").append(arrName).append("[slot].Load(coord, sampleIndex); }\r\n");
        out.append("};\r\n\r\n");
        return;
    }
    if(entry.kind == GpuHandleKind::TextureCubeArray){
        emitSampledTexture("TextureCubeArray", "__adhd_gpu_texcubearr_", "__AdhdGpuTextureCubeArray_", Core::s_DefaultBindlessHeapAbi.sampledImageCubeArrayBinding, "float4", "float3", "", 3u, true, true, true);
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
    HashMap<const Stmt*, MString, MetaArena>& outRemap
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
        outRemap.try_emplace(gs, Move(mangled));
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
    const GpuPushConstantFieldInfo info = ClassifyGpuPushConstantField(*type, symbols);
    EmitCodegenIndent(out, indent);
    switch(info.kind){
    case GpuPushConstantKind::Span:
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
    case GpuPushConstantKind::Ptr:
        out.append("uint64_t ");
        out.append(name.data(), name.size());
        out.append("_addr;\r\n");
        return;
    case GpuPushConstantKind::OpaqueHandle:
        out.append("uint ");
        out.append(name.data(), name.size());
        out.append("_slot;\r\n");
        return;
    case GpuPushConstantKind::Bool32:
        out.append("uint ");
        break;
    case GpuPushConstantKind::Regular:
        if(isRowMajor)
            out.append("row_major ");
        typeEmitter.emitTypeForAccess(out, *type, mode, isGloballyCoherent, qualifyNamespace);
        out.push_back(' ');
        break;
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
    const GpuPushConstantFieldInfo info = ClassifyGpuPushConstantField(*type, symbols);
    const TypeRef& effective = *info.effectiveType;
    if(info.kind == GpuPushConstantKind::Span && effective.templateArgs.size() == 1u && effective.templateArgs[0].type){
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
    if(info.kind == GpuPushConstantKind::Ptr || info.kind == GpuPushConstantKind::OpaqueHandle){
        const TypeRef* elemType = !effective.templateArgs.empty() ? effective.templateArgs[0].type : nullptr;
        EmitCodegenIndent(out, indent);
        typeEmitter.emitGpuHandleType(out, info.handleKind, mode, elemType, qualifyNamespace, isGloballyCoherent);
        out.push_back(' ');
        out.append(localVarName.data(), localVarName.size());
        out.append(" = { ");
        out.append(pcVarName.data(), pcVarName.size());
        out.push_back('.');
        out.append(name.data(), name.size());
        out.append(info.kind == GpuPushConstantKind::Ptr ? "_addr };\r\n" : "_slot };\r\n");
        return;
    }
    EmitCodegenIndent(out, indent);
    typeEmitter.emitTypeForAccess(out, *type, mode, isGloballyCoherent, qualifyNamespace);
    out.push_back(' ');
    out.append(localVarName.data(), localVarName.size());
    out.append(" = ");
    if(info.kind == GpuPushConstantKind::Bool32){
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
                m_typeEmitter.emitTypeForAccess(out, *field->type, field->isConst ? ParamPassingMode::In : ParamPassingMode::Mut, field->isGloballyCoherent);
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

void SlangDeclEmitter::emitClassOperatorWrappers(
    MString& out,
    const ClassDecl& decl,
    const MStringView emittedStructName,
    const u32 indent
)const{
    const auto emitTemplateInstantiatedArgs = [&](MString& dst){
        if(decl.templateParams.empty())
            return;
        dst.push_back('<');
        for(usize ti = 0u; ti < decl.templateParams.size(); ++ti){
            if(ti > 0u)
                dst.append(", ");
            dst.append(decl.templateParams[ti].name.data(), decl.templateParams[ti].name.size());
        }
        dst.push_back('>');
    };

    MVector<MString> emittedOpKeys(m_arena);
    const auto buildOpSigKey = [&](const MethodDecl& opMethod) -> MString{
        MString key(m_arena);
        key.append(opMethod.name.data(), opMethod.name.size());
        key.push_back('#');
        AppendUnsignedDecimal(key, static_cast<u32>(opMethod.params.size()));
        key.push_back('(');
        if(opMethod.params.size() == 1u && opMethod.params[0].type)
            m_typeEmitter.emitType(key, *opMethod.params[0].type);
        key.push_back(')');
        return key;
    };
    const auto hasMatchingConstOperator = [&](const MethodDecl& cand, const MStringView sigKey) -> b8{
        if(cand.isConst)
            return false;
        for(const MethodDecl* other : decl.methods){
            if(!other || other == &cand || other->isExtern || !other->isGpuReachable || !other->isOperator || !other->isConst)
                continue;
            if(buildOpSigKey(*other) == sigKey)
                return true;
        }
        return false;
    };

    for(const MethodDecl* method : decl.methods){
        if(!method || method->isExtern || !method->isGpuReachable || !method->isOperator || method->name == OperatorSemantics::s_SubscriptSymbol)
            continue;
        const MStringView helperName = __hidden_adhd_slang_decl_emitter::FormatSlangOperatorHelperName(method->name, method->params.size());
        if(helperName.empty())
            continue;
        const MString opKey = buildOpSigKey(*method);
        if(hasMatchingConstOperator(*method, MStringView(opKey.data(), opKey.size())))
            continue;
        b8 alreadyEmitted = false;
        for(const MString& existing : emittedOpKeys){
            if(existing == opKey){
                alreadyEmitted = true;
                break;
            }
        }
        if(alreadyEmitted)
            continue;
        emittedOpKeys.push_back(opKey);

        const OperatorTokenInfo* opInfo = OperatorSemantics::FindOperatorBySymbol(method->name);
        const b8 isUnary = (method->params.empty());
        const b8 isCompoundAssign = (opInfo && opInfo->isAssignment);
        const b8 lhsInout = isCompoundAssign || !method->isConst;
        const b8 returnsVoid = !method->returnType || (!method->returnType->isFuncType && m_symbols.resolveBaseTypeName(method->returnType->name) == BuiltinTypeSemantics::VoidTypeName());

        EmitCodegenIndent(out, indent);
        if(isUnary)
            out.append("__prefix ");
        if(method->returnType)
            m_typeEmitter.emitType(out, *method->returnType);
        else
            out.append("void");
        out.append(" operator");
        out.append(method->name.data(), method->name.size());
        m_typeEmitter.emitTemplateParams(out, decl.templateParams);
        out.push_back('(');
        if(lhsInout)
            out.append("inout ");
        out.append(emittedStructName.data(), emittedStructName.size());
        emitTemplateInstantiatedArgs(out);
        out.append(" __adhd_lhs");
        if(method->params.size() == 1u && method->params[0].type){
            out.append(", ");
            if(method->params[0].mode == ParamPassingMode::Mut)
                out.append("inout ");
            else if(method->params[0].mode == ParamPassingMode::Out)
                out.append("out ");
            m_typeEmitter.emitType(out, *method->params[0].type);
            out.append(" __adhd_rhs");
        }
        out.push_back(')');
        m_typeEmitter.emitTemplateWhereClauses(out, decl.templateParams);
        out.append("{ ");
        if(!returnsVoid)
            out.append("return ");
        out.append("__adhd_lhs.");
        out.append(helperName.data(), helperName.size());
        if(isUnary)
            out.append("()");
        else
            out.append("(__adhd_rhs)");
        out.append("; }\r\n");
    }
    if(!emittedOpKeys.empty())
        out.append("\r\n");
}

void SlangDeclEmitter::emitClassDecl(MString& out, const ClassDecl& decl, const u32 indent, const b8 isCoherentVariant)const{
    if(isCoherentVariant)
        m_lineTracker.resetToGenerated(out);
    else
        m_lineTracker.emitLine(out, decl.span);
    EmitCodegenIndent(out, indent);
    MString emittedName(m_arena);
    if(isCoherentVariant)
        emittedName.append("__AdhdCoherent_");
    emittedName.append(decl.name.data(), decl.name.size());
    out.append("struct ");
    out.append(emittedName.data(), emittedName.size());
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
    if(!isCoherentVariant && decl.isGpuStageIo){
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
        if(!isCoherentVariant)
            m_lineTracker.emitLine(out, field->span);
        EmitCodegenIndent(out, indent + 1u);
        if(!isCoherentVariant){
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
        }
        m_typeEmitter.emitShaderFieldOrParamQualifiers(out, field->shaderInterpolationMask, field->isRowMajor);
        const ParamPassingMode::Enum fieldAccessMode = field->isConst ? ParamPassingMode::In : ParamPassingMode::Mut;
        const b8 isCoherentField = isCoherentVariant
            ? (!field->isConst && GpuPartitionAnalyzer::ContainsGpuHandleField(*field->type, m_symbols, true))
            : field->isGloballyCoherent;
        m_typeEmitter.emitTypeForAccess(out, *field->type, fieldAccessMode, isCoherentField);
        out.push_back(' ');
        out.append(field->name.data(), field->name.size());
        if(!isCoherentVariant && !field->shaderSemantic.empty()){
            out.append(" : ");
            out.append(field->shaderSemantic.data(), field->shaderSemantic.size());
        }
        out.append(";\r\n");
    }

    if(SlangTypeEmitter::HasSynthesizedDefaultCtor(decl)){
        if(!isCoherentVariant)
            m_lineTracker.resetToGenerated(out);
        if(!decl.fields.empty())
            out.append("\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("__init(){\r\n");
        emitFieldDefaultInits(out, decl, false, indent + 2u);
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");
    }

    const auto shouldSkipDuplicateSubscript = [&](const MethodDecl& cand) -> b8{
        if(!cand.isOperator || cand.name != OperatorSemantics::s_SubscriptSymbol || cand.isConst)
            return false;
        MString candSig(m_arena);
        m_typeEmitter.emitParamList(candSig, cand.params);
        for(const MethodDecl* other : decl.methods){
            if(!other || other == &cand || other->isExtern || !other->isGpuReachable || !other->isOperator || other->name != OperatorSemantics::s_SubscriptSymbol || !other->isConst)
                continue;
            MString otherSig(m_arena);
            m_typeEmitter.emitParamList(otherSig, other->params);
            if(candSig == otherSig)
                return true;
        }
        return false;
    };

    for(const MethodDecl* method : decl.methods){
        if(!method || method->isExtern || !method->isGpuReachable)
            continue;
        if(isCoherentVariant && (method->isDestructor || method->isSynthesizedMaterialMethod))
            continue;
        if(shouldSkipDuplicateSubscript(*method))
            continue;
        if(!decl.fields.empty())
            out.append("\r\n");
        emitMethodDecl(out, &decl, *method, method->hasBody, indent + 1u);
    }

    EmitCodegenIndent(out, indent);
    out.append("};\r\n\r\n");

    emitClassOperatorWrappers(out, decl, MStringView(emittedName.data(), emittedName.size()), indent);

    m_lineTracker.resetToGenerated(out);
}

void SlangDeclEmitter::emitCallableBodyOrDecl(
    MString& out,
    const ClassDecl* const ownerClass,
    const MethodDecl& method,
    const b8 emitBody,
    const b8 trailingBlankLine,
    const u32 indent
)const{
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
    if(trailingBlankLine)
        out.append("\r\n");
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

    if(method.isOperator){
        if(method.name == OperatorSemantics::s_SubscriptSymbol){
            out.append("__subscript");
            m_typeEmitter.emitParamList(out, method.params);
            out.append(" -> ");
            if(method.returnType)
                m_typeEmitter.emitType(out, *method.returnType);
            else
                out.append("void");
            if(!emitBody){
                out.append(" { get; }\r\n");
                m_lineTracker.resetToGenerated(out);
                return;
            }
            out.append("\r\n");
            EmitCodegenIndent(out, indent);
            out.append("{\r\n");
            if(!method.isConst){
                EmitCodegenIndent(out, indent + 1u);
                out.append("[mutating]\r\n");
            }
            EmitCodegenIndent(out, indent + 1u);
            out.append("get\r\n");
            EmitCodegenIndent(out, indent + 1u);
            out.append("{\r\n");
            m_exprEmitter.setOwnerClass(ownerClass);
            m_stmtEmitter.emitStatementList(out, method.body, indent + 2u);
            m_exprEmitter.setOwnerClass(nullptr);
            m_lineTracker.resetToGenerated(out);
            EmitCodegenIndent(out, indent + 1u);
            out.append("}\r\n");
            EmitCodegenIndent(out, indent);
            out.append("}\r\n");
            return;
        }

        const MStringView helperName = __hidden_adhd_slang_decl_emitter::FormatSlangOperatorHelperName(method.name, method.params.size());
        if((ownerClass != nullptr || !emitBody) && !method.isConst)
            out.append("[mutating] ");
        if(method.returnType)
            m_typeEmitter.emitType(out, *method.returnType);
        else
            out.append("void");
        out.push_back(' ');
        if(!helperName.empty())
            out.append(helperName.data(), helperName.size());
        else
            out.append(method.name.data(), method.name.size());
        m_typeEmitter.emitParamList(out, method.params);
        emitCallableBodyOrDecl(out, ownerClass, method, emitBody, false, indent);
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
    emitCallableBodyOrDecl(out, ownerClass, method, emitBody, ownerClass == nullptr, indent);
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
        if(th.kind == GpuHandleKind::RWTexture2D || th.kind == GpuHandleKind::RWTexture3D || th.kind == GpuHandleKind::RWTexture2DArray || th.kind == GpuHandleKind::RWTexture1D)
            return Core::s_DefaultBindlessHeapAbi.storageImageBinding;
        if(th.kind == GpuHandleKind::Texture3D)
            return Core::s_DefaultBindlessHeapAbi.sampledImage3DBinding;
        if(th.kind == GpuHandleKind::Texture2DArray)
            return __hidden_adhd_slang_decl_emitter::Texture2DArrayBindingIndex(m_symbols, th.elemType);
        if(th.kind == GpuHandleKind::TextureCube)
            return Core::s_DefaultBindlessHeapAbi.sampledImageCubeBinding;
        if(th.kind == GpuHandleKind::Texture1D)
            return Core::s_DefaultBindlessHeapAbi.sampledImage1DBinding;
        if(th.kind == GpuHandleKind::Texture2DMS)
            return Core::s_DefaultBindlessHeapAbi.sampledImage2DMSBinding;
        if(th.kind == GpuHandleKind::TextureCubeArray)
            return Core::s_DefaultBindlessHeapAbi.sampledImageCubeArrayBinding;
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
        if(th.kind == GpuHandleKind::RWTexture2D || th.kind == GpuHandleKind::RWTexture3D || th.kind == GpuHandleKind::RWTexture2DArray || th.kind == GpuHandleKind::RWTexture1D){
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
    if(handleUsages.usesPtr)
        __hidden_adhd_slang_decl_emitter::EmitBindlessPtrPreamble(out);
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

    __hidden_adhd_slang_decl_emitter::SlangHelperNeeds helperNeeds{};
    for(const Stmt* gc : unit.globalConstants){
        if(gc && gc->isGpuReachable && !gc->isExtern)
            __hidden_adhd_slang_decl_emitter::ScanStmtForSlangHelpers(*gc, m_symbols, helperNeeds);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable || (cls->isExtern && !cls->isSlangStruct))
            continue;
        for(const FieldDecl* field : cls->fields){
            if(field && field->defaultExpr)
                __hidden_adhd_slang_decl_emitter::ScanExprForSlangHelpers(*field->defaultExpr, m_symbols, helperNeeds);
        }
        for(const MethodDecl* method : cls->methods){
            if(method && method->isGpuReachable && !method->isExtern){
                for(const Stmt* s : method->body){
                    if(s) __hidden_adhd_slang_decl_emitter::ScanStmtForSlangHelpers(*s, m_symbols, helperNeeds);
                }
            }
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isGpuReachable && !fn->isExtern){
            for(const Stmt* s : fn->body){
                if(s) __hidden_adhd_slang_decl_emitter::ScanStmtForSlangHelpers(*s, m_symbols, helperNeeds);
            }
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel && inst->concreteKernel->isGpuReachable){
            for(const Stmt* s : inst->concreteKernel->body){
                if(s) __hidden_adhd_slang_decl_emitter::ScanStmtForSlangHelpers(*s, m_symbols, helperNeeds);
            }
        }
        if(inst->concretePipeline && inst->concretePipeline->isGpuReachable){
            for(const MethodDecl* cm : inst->concretePipeline->methods){
                if(cm && cm->isGpuReachable){
                    for(const Stmt* s : cm->body){
                        if(s) __hidden_adhd_slang_decl_emitter::ScanStmtForSlangHelpers(*s, m_symbols, helperNeeds);
                    }
                }
            }
        }
    }
    if(helperNeeds.needFloatInverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_F_DEFINED", "__adhd_matrix_inverse_f", "float", "float4x4", "1.0f");
    if(helperNeeds.needDoubleInverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_D_DEFINED", "__adhd_matrix_inverse_d", "double", "double4x4", "1.0");
    if(helperNeeds.needLengthSq)
        __hidden_adhd_slang_decl_emitter::EmitSlangLengthSqHelpers(out);
    if(helperNeeds.needDivideUp)
        __hidden_adhd_slang_decl_emitter::EmitSlangDivideUpHelpers(out);
    if(helperNeeds.needAlignUp)
        __hidden_adhd_slang_decl_emitter::EmitSlangAlignUpHelpers(out);
    if(helperNeeds.needMatSplat)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatSplatHelpers(out);
    if(helperNeeds.needMatPromote4x4)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatPromoteHelpers(out);

    m_typeEmitter.setInjectedNamespaces(Span<const MString>(unit.injectedModuleNamespaces.data(), unit.injectedModuleNamespaces.size()));
    m_typeEmitter.setActiveEmitNamespace({});

    MVector<MStringView> importedNamespaces(m_arena);
    const auto effectiveImportedNs = [&](const MStringView ns)noexcept -> MStringView{
        return ns.empty() ? namespacePath : ns;
    };
    const auto recordImportedNs = [&](const MStringView ns){
        const MStringView effectiveNs = effectiveImportedNs(ns);
        if(!ContainsStringView(importedNamespaces, effectiveNs))
            importedNamespaces.push_back(effectiveNs);
    };
    for(const ClassDecl* cls : unit.classes){
        if(cls && cls->isImported && cls->isSlangStruct && cls->isGpuReachable && !cls->isGpuPipeline)
            recordImportedNs(cls->cppNamespace);
    }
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
        if(cls && cls->isImported && (!cls->isExtern || cls->isSlangStruct) && cls->isGpuReachable && !cls->isGpuPipeline)
            recordImportedNs(cls->cppNamespace);
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isImported && !fn->isExtern && fn->hasBody && fn->isGpuReachable && !SymbolTable::IsShaderEntrypoint(*fn))
            recordImportedNs(fn->cppNamespace);
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->templateKernel)
            recordImportedNs(inst->templateKernel->cppNamespace);
        if(inst->templatePipeline)
            recordImportedNs(inst->templatePipeline->cppNamespace);
    }

    const auto isInjectedNamespace = [&](const MStringView ns)noexcept -> b8{
        for(const MString& injNs : unit.injectedModuleNamespaces){
            if(MStringView(injNs.data(), injNs.size()) == ns)
                return true;
        }
        return false;
    };

    MVector<MStringView> regularImportedNamespaces(m_arena);
    MVector<MStringView> injectedImportedNamespaces(m_arena);
    for(const MStringView ns : importedNamespaces){
        if(isInjectedNamespace(ns))
            injectedImportedNamespaces.push_back(ns);
        else
            regularImportedNamespaces.push_back(ns);
    }

    MVector<MStringView> nonEmptyImportedNamespaces(m_arena);
    for(const MStringView ns : regularImportedNamespaces){
        if(!ns.empty() && ns != namespacePath)
            nonEmptyImportedNamespaces.push_back(ns);
    }

    MVector<const ClassDecl*> emittedConstantTargetClasses(m_arena);
    const auto isClassEmitted = [&](const ClassDecl* cls) -> b8{
        if(!cls || (cls->isExtern && !cls->isSlangStruct))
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
            const b8 aliased = isBindingAliasedU32(Core::s_DefaultBindlessHeapAbi.uniformBufferBinding, resourceSet);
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
                        const b8 aliased = isBindingAliasedU32(Core::s_DefaultBindlessHeapAbi.uniformBufferBinding, resourceSet);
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
            if(cls && cls->isImported && (!cls->isExtern || cls->isSlangStruct) && cls->isGpuReachable && !cls->isGpuPipeline && effectiveImportedNs(cls->cppNamespace) == impNs)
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
            if(cls && !cls->isMaterialPatch()){
                emitRequiredConstantHandlesForClass(*cls, openNsSegs);
                emitClassDecl(out, *cls, 0u);
                for(const ClassDecl* cs : handleUsages.coherentStructs){
                    if(cs == cls){
                        emitClassDecl(out, *cls, 0u, true);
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
    const auto emitImportedNsBlock = [&](const MStringView impNs, const b8 isInjected){
        MVector<MStringView> impSegs(m_arena);
        SplitNamespacePath(impNs, impSegs);
        for(const MStringView seg : impSegs){
            out.append("namespace ");
            out.append(seg.data(), seg.size());
            out.append("{\r\n");
        }
        if(!impSegs.empty())
            out.append("\r\n");

        m_typeEmitter.setActiveEmitNamespace(impNs);

        if(isInjected){
            if(!namespacePath.empty() && impNs != namespacePath)
                __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(out, impNs, namespacePath, m_arena);
            for(const MStringView regNs : regularImportedNamespaces){
                if(!regNs.empty() && regNs != impNs && regNs != namespacePath)
                    __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(out, impNs, regNs, m_arena);
            }
            if(!namespacePath.empty() || !regularImportedNamespaces.empty())
                out.append("\r\n");
        }
        else if(!impNs.empty() && !openedImportedNamespaces.empty()){
            for(const MStringView prevNs : openedImportedNamespaces)
                __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(out, impNs, prevNs, m_arena);
            out.append("\r\n");
        }

        emitImportedNamespaceDecls(impNs, Span<const MStringView>(impSegs.data(), impSegs.size()));

        for(const ClassDecl* cls : unit.classes){
            if(cls && cls->isImported && !cls->isExtern && cls->isGpuReachable && cls->isMaterialInterface && effectiveImportedNs(cls->cppNamespace) == impNs)
                emitMaterialInterfaceLoadHelper(out, *cls, impNs, namespacePath, 0u);
        }

        m_typeEmitter.setActiveEmitNamespace({});

        for(usize i = impSegs.size(); i > 0u; --i)
            out.append("}\r\n");
        if(!impSegs.empty())
            out.append("\r\n");
        if(!isInjected && !impNs.empty())
            openedImportedNamespaces.push_back(impNs);
    };

    for(const MStringView impNs : regularImportedNamespaces){
        if(impNs == namespacePath)
            continue;
        emitImportedNsBlock(impNs, false);
    }

    m_typeEmitter.setActiveEmitNamespace(namespacePath);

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
        if(!classDecl || !classDecl->isGpuReachable || classDecl->isGpuPipeline || classDecl->isMaterialPatch())
            continue;
        emitRequiredConstantHandlesForClass(*classDecl, Span<const MStringView>(namespaceSegments.data(), namespaceSegments.size()));
        emitClassDecl(out, *classDecl, topIndent);
        for(const ClassDecl* cs : handleUsages.coherentStructs){
            if(cs == classDecl){
                emitClassDecl(out, *classDecl, topIndent, true);
                break;
            }
        }
        emittedConstantTargetClasses.push_back(classDecl);
    }

    emitConstantHandlesOutsideNamespaces(Span<const MStringView>(namespaceSegments.data(), namespaceSegments.size()), false);

    if(!unit.emitOnlyProgrammaticGpuEntrypoints){
        for(const ClassDecl* classDecl : decls.sortedClasses){
            if(classDecl && classDecl->isGpuReachable && classDecl->isGpuPipeline && classDecl->templateParams.empty())
                emitGpuPipelineStruct(out, *classDecl, topIndent);
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported || !inst->concretePipeline || !inst->templatePipeline)
            continue;
        if(unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
            continue;
        m_typeEmitter.setActiveTemplateContext(inst->templatePipeline->templateParams, inst->templateArgs);
        emitGpuPipelineStruct(out, *inst->concretePipeline, topIndent);
        m_typeEmitter.clearActiveTemplateContext();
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
    m_typeEmitter.setActiveEmitNamespace({});
    for(usize i = namespaceSegments.size(); i > 0u; --i)
        out.append("}\r\n");
    if(!namespaceSegments.empty())
        out.append("\r\n");

    for(const MStringView injNs : injectedImportedNamespaces)
        emitImportedNsBlock(injNs, true);

    emitDispatchInterfaceHelpers(out, unit, namespacePath);

    const Span<const MStringView> importedNsSpan(nonEmptyImportedNamespaces.data(), nonEmptyImportedNamespaces.size());
    b8 hasEntrypoints = false;
    if(!unit.emitOnlyProgrammaticGpuEntrypoints){
        for(const MethodDecl* fn : unit.freeFunctions){
            if(fn && !fn->isImported && !fn->isExtern && fn->hasBody && fn->templateParams.empty() && SymbolTable::IsShaderEntrypoint(*fn)){
                hasEntrypoints = true;
                break;
            }
        }
        if(!hasEntrypoints){
            for(const ClassDecl* classDecl : decls.sortedClasses){
                if(classDecl && !classDecl->isImported && !classDecl->isExtern && classDecl->isGpuPipeline && classDecl->templateParams.empty()){
                    hasEntrypoints = true;
                    break;
                }
            }
        }
    }
    if(!hasEntrypoints){
        for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
            if(!inst || inst->isImported || (!inst->concreteKernel && !inst->concretePipeline))
                continue;
            if(unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
                continue;
            hasEntrypoints = true;
            break;
        }
    }
    if(hasEntrypoints)
        __hidden_adhd_slang_decl_emitter::EmitUsingNamespaces(out, namespacePath, importedNsSpan);

    if(!unit.emitOnlyProgrammaticGpuEntrypoints){
        for(const MethodDecl* fn : unit.freeFunctions){
            if(!fn || fn->isImported || fn->isExtern || !fn->hasBody)
                continue;
            if(fn->isGpuKernel){
                if(fn->templateParams.empty())
                    emitGpuKernel(out, *fn, namespacePath);
            }
            else if(SymbolTable::IsShaderEntrypoint(*fn))
                emitShaderEntrypoint(out, *fn, namespacePath);
        }
        for(const ClassDecl* classDecl : decls.sortedClasses){
            if(classDecl && !classDecl->isImported && !classDecl->isExtern && classDecl->isGpuPipeline && classDecl->templateParams.empty())
                emitGpuPipelineEntrypoints(out, *classDecl, namespacePath);
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
            continue;
        if(inst->concreteKernel && inst->templateKernel){
            m_typeEmitter.setActiveTemplateContext(inst->templateKernel->templateParams, inst->templateArgs);
            emitGpuKernel(out, *inst->concreteKernel, namespacePath);
            m_typeEmitter.clearActiveTemplateContext();
        }
        if(inst->concretePipeline && inst->templatePipeline){
            m_typeEmitter.setActiveTemplateContext(inst->templatePipeline->templateParams, inst->templateArgs);
            emitGpuPipelineEntrypoints(out, *inst->concretePipeline, namespacePath);
            m_typeEmitter.clearActiveTemplateContext();
        }
    }

    m_typeEmitter.setInjectedNamespaces({});
    m_typeEmitter.setActiveEmitNamespace({});
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void SlangDeclEmitter::emitDispatchInterfaceHelpers(MString& out, const TranslationUnit& unit, const MStringView namespacePath)const{
    struct DispatchSite{
        const InterfaceDecl* iface = nullptr;
        const MethodDecl* method = nullptr;
    };
    MVector<DispatchSite> sites(m_arena);
    const auto recordSite = [&](const InterfaceDecl* const iface, const MethodDecl* const method){
        if(!iface || !method)
            return;
        for(const DispatchSite& existing : sites){
            if(existing.iface == iface && existing.method == method)
                return;
        }
        sites.push_back(DispatchSite{ iface, method });
    };

    const auto scanStmt = [&](const auto& selfStmt, const auto& selfExpr, const Stmt& stmt) -> void{
        if(stmt.initStmt) selfStmt(selfStmt, selfExpr, *stmt.initStmt);
        if(stmt.condition) selfExpr(selfExpr, selfStmt, *stmt.condition);
        if(stmt.stepExpr) selfExpr(selfExpr, selfStmt, *stmt.stepExpr);
        if(stmt.expr) selfExpr(selfExpr, selfStmt, *stmt.expr);
        for(const Expr* arg : stmt.arguments){
            if(arg) selfExpr(selfExpr, selfStmt, *arg);
        }
        for(const Stmt* s : stmt.statements){
            if(s) selfStmt(selfStmt, selfExpr, *s);
        }
        for(const Stmt* s : stmt.elseStatements){
            if(s) selfStmt(selfStmt, selfExpr, *s);
        }
        for(const SwitchCase& sc : stmt.switchCases){
            if(sc.matchExpr) selfExpr(selfExpr, selfStmt, *sc.matchExpr);
            for(const Stmt* s : sc.statements){
                if(s) selfStmt(selfStmt, selfExpr, *s);
            }
        }
    };
    const auto scanExpr = [&](const auto& selfExpr, const auto& selfStmt, const Expr& expr) -> void{
        if(expr.isGpuDispatchInterface() && expr.resolvedDispatchInterface && expr.resolvedCallee)
            recordSite(expr.resolvedDispatchInterface, expr.resolvedCallee);
        if(expr.lhs) selfExpr(selfExpr, selfStmt, *expr.lhs);
        if(expr.rhs) selfExpr(selfExpr, selfStmt, *expr.rhs);
        for(const Expr* arg : expr.arguments){
            if(arg) selfExpr(selfExpr, selfStmt, *arg);
        }
        for(const Stmt* s : expr.lambdaBody){
            if(s) selfStmt(selfStmt, selfExpr, *s);
        }
    };

    for(const Stmt* gc : unit.globalConstants){
        if(gc && gc->isGpuReachable && !gc->isExtern)
            scanStmt(scanStmt, scanExpr, *gc);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable || (cls->isExtern && !cls->isSlangStruct))
            continue;
        for(const FieldDecl* f : cls->fields){
            if(f && f->defaultExpr)
                scanExpr(scanExpr, scanStmt, *f->defaultExpr);
        }
        for(const MethodDecl* m : cls->methods){
            if(!m || !m->isGpuReachable || m->isExtern)
                continue;
            for(const Stmt* s : m->body){
                if(s) scanStmt(scanStmt, scanExpr, *s);
            }
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(!fn || !fn->isGpuReachable || fn->isExtern)
            continue;
        for(const Stmt* s : fn->body){
            if(s) scanStmt(scanStmt, scanExpr, *s);
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
            continue;
        if(inst->concreteKernel){
            for(const Stmt* s : inst->concreteKernel->body){
                if(s) scanStmt(scanStmt, scanExpr, *s);
            }
        }
        if(inst->concretePipeline){
            for(const MethodDecl* cm : inst->concretePipeline->methods){
                if(!cm)
                    continue;
                for(const Stmt* s : cm->body){
                    if(s) scanStmt(scanStmt, scanExpr, *s);
                }
            }
        }
    }

    if(sites.empty())
        return;

    m_lineTracker.resetToGenerated(out);
    for(const DispatchSite& site : sites){
        const InterfaceDecl& iface = *site.iface;
        const MethodDecl& method = *site.method;
        const b8 isVoidReturn = !method.returnType || m_symbols.resolveBaseTypeName(method.returnType->name) == BuiltinTypeSemantics::VoidTypeName();
        const MString helperName = SlangTypeEmitter::FormatDispatchInterfaceHelperName(iface, method, m_symbols, m_arena);

        if(isVoidReturn)
            out.append("void ");
        else{
            m_typeEmitter.emitType(out, *method.returnType, namespacePath, true);
            out.push_back(' ');
        }
        out.append(helperName.data(), helperName.size());
        out.append("(uint __dispatchId");
        if(!isVoidReturn){
            out.append(", in ");
            m_typeEmitter.emitType(out, *method.returnType, namespacePath, true);
            out.append(" __fallback");
        }
        for(usize pi = 0u; pi < method.params.size(); ++pi){
            const ParamDecl& p = method.params[pi];
            out.append(", ");
            if(p.mode == ParamPassingMode::Mut || (p.mode == ParamPassingMode::Out && p.type && GpuPartitionAnalyzer::ContainsGpuHandleField(*p.type, m_symbols, false)))
                out.append("inout ");
            else if(p.mode == ParamPassingMode::Out)
                out.append("out ");
            else if(p.mode == ParamPassingMode::In)
                out.append("in ");
            if(p.type)
                m_typeEmitter.emitTypeForAccess(out, *p.type, p.mode, p.isGloballyCoherent, namespacePath, true);
            out.push_back(' ');
            if(!p.name.empty())
                out.append(p.name.data(), p.name.size());
            else{
                out.append("__p");
                AppendUnsignedDecimal(out, static_cast<u32>(pi));
            }
        }
        out.append("){\r\n");

        const ResolvedInterfaceDispatchTable* matchedTable = nullptr;
        for(const ResolvedInterfaceDispatchTable& table : unit.interfaceDispatchTables){
            if(table.iface == &iface && !table.entries.empty()){
                matchedTable = &table;
                break;
            }
        }

        if(!matchedTable){
            if(!isVoidReturn)
                out.append("    return __fallback;\r\n");
            out.append("}\r\n\r\n");
            continue;
        }

        auto appendForwardedArgs = [&](){
            out.push_back('(');
            for(usize pi = 0u; pi < method.params.size(); ++pi){
                if(pi > 0u)
                    out.append(", ");
                const ParamDecl& p = method.params[pi];
                if(!p.name.empty())
                    out.append(p.name.data(), p.name.size());
                else{
                    out.append("__p");
                    AppendUnsignedDecimal(out, static_cast<u32>(pi));
                }
            }
            out.push_back(')');
        };

        out.append("    switch(__dispatchId){\r\n");
        for(const ResolvedInterfaceDispatchEntry& entry : matchedTable->entries){
            if(!entry.implClass)
                continue;
            const ClassDecl& implCls = *entry.implClass;
            const MStringView implNs = implCls.isImported
                ? implCls.cppNamespace
                : (!implCls.cppNamespace.empty() ? implCls.cppNamespace : namespacePath);
            out.append("    case ");
            AppendUnsignedDecimal(out, entry.dispatchId);
            out.append("u:{\r\n        ");
            if(!implNs.empty()){
                out.append(implNs.data(), implNs.size());
                out.append("::");
            }
            out.append(implCls.name.data(), implCls.name.size());
            out.append(" __impl = ");
            if(SlangTypeEmitter::HasExplicitDefaultCtor(implCls) || SlangTypeEmitter::HasSynthesizedDefaultCtor(implCls)){
                if(!implNs.empty()){
                    out.append(implNs.data(), implNs.size());
                    out.append("::");
                }
                out.append(implCls.name.data(), implCls.name.size());
                out.append("();\r\n        ");
            }
            else{
                out.append("{};\r\n        ");
            }
            if(!isVoidReturn)
                out.append("return ");
            out.append("__impl.");
            out.append(method.name.data(), method.name.size());
            appendForwardedArgs();
            out.append(";\r\n");
            if(isVoidReturn)
                out.append("        break;\r\n");
            out.append("    }\r\n");
        }
        out.append("    default:\r\n        ");
        if(isVoidReturn)
            out.append("break;\r\n");
        else
            out.append("return __fallback;\r\n");
        out.append("    }\r\n}\r\n\r\n");
    }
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

void SlangDeclEmitter::emitShaderStageHeader(
    MString& out,
    const MethodDecl& method,
    const MStringView stageName,
    const MStringView patchConstOverride,
    const MStringView namespacePath
)const{
    __hidden_adhd_slang_decl_emitter::EmitShaderCapabilityRequireAttr(out, method.deducedShaderCapabilityMask, m_unitUsesBindlessHandles);
    out.append("[shader(\"");
    out.append(stageName.data(), stageName.size());
    out.append("\")]\r\n");
    __hidden_adhd_slang_decl_emitter::EmitStageTessAndGeomAttrs(
        out,
        m_typeEmitter,
        method,
        namespacePath,
        patchConstOverride
    );
    if(method.hasWaveSize)
        __hidden_adhd_slang_decl_emitter::EmitWaveSizeAttr(out, m_typeEmitter, method.waveSizeText, namespacePath);
    if(method.hasNumThreads)
        __hidden_adhd_slang_decl_emitter::EmitNumThreadsAttr(out, m_typeEmitter, method.numThreads, namespacePath);
    if(method.isEarlyDepthStencil)
        out.append("[earlydepthstencil]\r\n");
}

void SlangDeclEmitter::emitShaderEntrypoint(MString& out, const MethodDecl& method, const MStringView namespacePath)const{
    HashMap<const Stmt*, MString, MetaArena> gsRemap(m_arena);
    if(method.shaderStage == "compute" || method.shaderStage == "mesh" || method.shaderStage == "amplification")
        __hidden_adhd_slang_decl_emitter::EmitHoistedGroupSharedLocals(out, m_typeEmitter, method.name, method.body, namespacePath, m_arena, gsRemap);

    MString standalonePatchConstOverride(m_arena);
    if(method.shaderStage == "hull" && !method.patchConstantFunc.empty() && !namespacePath.empty()){
        const MethodDecl* const pcFn = m_symbols.findFreeFunction(method.patchConstantFunc);
        if(pcFn && !pcFn->isExtern && pcFn->hasBody){
            standalonePatchConstOverride.append(method.name.data(), method.name.size());
            standalonePatchConstOverride.append("_patchconst_");
            standalonePatchConstOverride.append(pcFn->name.data(), pcFn->name.size());

            m_lineTracker.resetToGenerated(out);
            if(pcFn->returnType)
                m_typeEmitter.emitType(out, *pcFn->returnType, namespacePath);
            else
                out.append("void");
            out.push_back(' ');
            out.append(standalonePatchConstOverride.data(), standalonePatchConstOverride.size());
            m_typeEmitter.emitParamList(out, pcFn->params, namespacePath);
            out.append("{\r\n");
            out.append("    ");
            const b8 isVoidRet = !pcFn->returnType || m_symbols.resolveBaseTypeName(pcFn->returnType->name) == BuiltinTypeSemantics::VoidTypeName();
            if(!isVoidRet)
                out.append("return ");
            out.append(namespacePath.data(), namespacePath.size());
            out.append("::");
            out.append(pcFn->name.data(), pcFn->name.size());
            out.push_back('(');
            for(usize pi = 0u; pi < pcFn->params.size(); ++pi){
                if(pi > 0u)
                    out.append(", ");
                out.append(pcFn->params[pi].name.data(), pcFn->params[pi].name.size());
            }
            out.append(");\r\n}\r\n\r\n");
        }
    }

    m_lineTracker.emitLine(out, method.span);
    this->recordCompiledEntrypoint(method.name, method.deducedShaderCapabilityMask);
    emitShaderStageHeader(
        out,
        method,
        method.shaderStage,
        MStringView(standalonePatchConstOverride.data(), standalonePatchConstOverride.size()),
        namespacePath
    );

    if(method.returnType)
        m_typeEmitter.emitType(out, *method.returnType, namespacePath);
    else
        out.append("void");
    out.push_back(' ');
    out.append(method.name.data(), method.name.size());
    const u8 computeSemMask = SymbolTable::StageSupportsThreadGroupSemantics(method.shaderStage) ? method.deducedKernelSemanticMask : KernelSemanticBit::None;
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
    else if(method.shaderStage == "fragment" && method.returnType){
        const TypeRef* retUnwrapped = m_symbols.unwrapTypeAlias(method.returnType);
        const MStringView retBase = retUnwrapped ? m_symbols.resolveBaseTypeName(retUnwrapped->name) : MStringView{};
        if(retBase == "f32x4")
            out.append(" : SV_Target0");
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
    HashMap<const Stmt*, MString, MetaArena> gsRemap(m_arena);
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
    if(method.hasWaveSize)
        __hidden_adhd_slang_decl_emitter::EmitWaveSizeAttr(out, m_typeEmitter, method.waveSizeText, namespacePath);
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
        HashMap<const Stmt*, MString, MetaArena> remap;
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

    const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(pipeline);
    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->isExtern || !method->isGpuReachable)
            continue;
        if(method->access == AccessSpecifier::Public || method == patchConstMethod){
            EmitCodegenIndent(out, indent + 1u);
            if(!method->isConst)
                out.append("[mutating] ");
            if(method->returnType)
                m_typeEmitter.emitType(out, *method->returnType);
            else
                out.append("void");
            out.append(method == patchConstMethod ? " __adhd_patchconst_" : " __adhd_stage_");
            out.append(method->name.data(), method->name.size());
            out.push_back('(');
            b8 needComma = false;
            for(usize pi = 0u; pi < method->params.size(); ++pi){
                if(needComma)
                    out.append(", ");
                needComma = true;
                const ParamDecl& p = method->params[pi];
                const TypeRef* pUnw = p.type ? m_symbols.unwrapTypeAlias(p.type) : nullptr;
                const TypeRef* pEff = pUnw ? pUnw : p.type;
                const MStringView pBase = pEff ? m_symbols.resolveBaseTypeName(pEff->name) : MStringView{};
                if((pBase == "OutputVertices" || pBase == "OutputIndices" || pBase == "OutputPrimitives")
                    && pEff && pEff->templateArgs.size() >= 2u && pEff->templateArgs[0].type){
                    out.append(pBase == "OutputVertices" ? "out vertices " : (pBase == "OutputIndices" ? "out indices " : "out primitives "));
                    m_typeEmitter.emitType(out, *pEff->templateArgs[0].type);
                    if(!p.name.empty()){
                        out.push_back(' ');
                        out.append(p.name.data(), p.name.size());
                    }
                    out.push_back('[');
                    m_typeEmitter.emitTypeArg(out, pEff->templateArgs[1]);
                    out.push_back(']');
                    continue;
                }
                const GpuHandleKind::Enum pHandleKind = BuiltinTypeSemantics::ClassifyGpuHandleType(pBase);
                if(pHandleKind != GpuHandleKind::None){
                    const TypeRef* elemType = (pEff && !pEff->templateArgs.empty()) ? pEff->templateArgs[0].type : nullptr;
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
            if(SymbolTable::StageSupportsThreadGroupSemantics(method->name)){
                __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(out, method->deducedKernelSemanticMask, needComma);
            }
            out.append("){\r\n");
            m_exprEmitter.setOwnerClass(&pipeline);
            const HashMap<const Stmt*, MString, MetaArena>* activeGsRemap = nullptr;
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

    const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(pipeline);

    const auto emitWrapperFn = [&](const MethodDecl& method, const b8 isPatchConstantWrapper){
        m_lineTracker.resetToGenerated(out);
        if(!isPatchConstantWrapper){
            MString patchConstOverride(m_arena);
            if(!method.patchConstantFunc.empty()){
                patchConstOverride.append(pipeline.name.data(), pipeline.name.size());
                patchConstOverride.append("_patchconst_");
                patchConstOverride.append(method.patchConstantFunc.data(), method.patchConstantFunc.size());
            }
            emitShaderStageHeader(
                out,
                method,
                method.name,
                MStringView(patchConstOverride.data(), patchConstOverride.size()),
                namespacePath
            );
        }

        if(method.returnType)
            m_typeEmitter.emitType(out, *method.returnType, namespacePath);
        else
            out.append("void");
        out.push_back(' ');
        out.append(pipeline.name.data(), pipeline.name.size());
        out.append(isPatchConstantWrapper ? "_patchconst_" : "_");
        out.append(method.name.data(), method.name.size());
        if(!isPatchConstantWrapper){
            MString fullEntryName(m_arena);
            fullEntryName.reserve(pipeline.name.size() + 1u + method.name.size());
            fullEntryName.append(pipeline.name.data(), pipeline.name.size());
            fullEntryName.push_back('_');
            fullEntryName.append(method.name.data(), method.name.size());
            this->recordCompiledEntrypoint(MStringView(fullEntryName.data(), fullEntryName.size()), method.deducedShaderCapabilityMask);
        }

        MVector<ParamDecl> stageIoParams(m_arena);
        const ParamDecl* userTidParam = nullptr;
        const ParamDecl* userGtidParam = nullptr;
        const ParamDecl* userGidParam = nullptr;
        const ParamDecl* userGidxParam = nullptr;
        const b8 supportsThreadGroupSems = !isPatchConstantWrapper && SymbolTable::StageSupportsThreadGroupSemantics(method.name);
        for(usize pi = 0u; pi < method.params.size(); ++pi){
            if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, method.params[pi], m_symbols)){
                const ParamDecl& sp = method.params[pi];
                stageIoParams.push_back(sp);
                if(supportsThreadGroupSems){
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
        if(!isPatchConstantWrapper && stageIoParams.size() > 1u){
            if(method.name == "mesh"){
                MVector<ParamDecl> nonPrimParams(m_arena);
                MVector<ParamDecl> primParams(m_arena);
                for(const ParamDecl& sp : stageIoParams){
                    const TypeRef* spUnw = sp.type ? m_symbols.unwrapTypeAlias(sp.type) : nullptr;
                    const MStringView spBase = spUnw ? m_symbols.resolveBaseTypeName(spUnw->name) : (sp.type ? m_symbols.resolveBaseTypeName(sp.type->name) : MStringView{});
                    if(spBase == "OutputPrimitives")
                        primParams.push_back(sp);
                    else
                        nonPrimParams.push_back(sp);
                }
                if(!primParams.empty() && !nonPrimParams.empty()){
                    stageIoParams.clear();
                    for(const ParamDecl& sp : nonPrimParams)
                        stageIoParams.push_back(sp);
                    for(const ParamDecl& sp : primParams)
                        stageIoParams.push_back(sp);
                }
            }
            else if(method.name == "fragment"){
                MVector<ParamDecl> vertParams(m_arena);
                MVector<ParamDecl> perPrimParams(m_arena);
                for(const ParamDecl& sp : stageIoParams){
                    if((sp.shaderInterpolationMask & ShaderInterpolationFlags::PerPrimitive) != 0u)
                        perPrimParams.push_back(sp);
                    else
                        vertParams.push_back(sp);
                }
                if(!perPrimParams.empty() && !vertParams.empty()){
                    stageIoParams.clear();
                    for(const ParamDecl& sp : vertParams)
                        stageIoParams.push_back(sp);
                    for(const ParamDecl& sp : perPrimParams)
                        stageIoParams.push_back(sp);
                }
            }
        }
        const u8 computeSemMask = supportsThreadGroupSems
            ? method.deducedKernelSemanticMask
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

        if(!isPatchConstantWrapper){
            if(!method.returnSemantic.empty()){
                out.append(" : ");
                out.append(method.returnSemantic.data(), method.returnSemantic.size());
            }
            else if(method.name == "fragment" && method.returnType){
                const TypeRef* retUnwrapped = m_symbols.unwrapTypeAlias(method.returnType);
                const MStringView retBase = retUnwrapped ? m_symbols.resolveBaseTypeName(retUnwrapped->name) : MStringView{};
                if(retBase == "f32x4")
                    out.append(" : SV_Target0");
            }
        }

        out.append("{\r\n");
        if(useSpill && stageIoParams.size() < method.params.size())
            __hidden_adhd_slang_decl_emitter::EmitSpillParamsLoad(out, pipeline.name, pcView);

        for(usize pi = 0u; pi < method.params.size(); ++pi){
            if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, method.params[pi], m_symbols))
                continue;
            const ParamDecl& p = method.params[pi];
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

        const TypeRef* retUnwrapped = method.returnType ? m_symbols.unwrapTypeAlias(method.returnType) : nullptr;
        const b8 returnsVoid = !method.returnType || IsVoidTypeRef(retUnwrapped);
        if(returnsVoid)
            out.append(isPatchConstantWrapper ? "    __adhd_pipe.__adhd_patchconst_" : "    __adhd_pipe.__adhd_stage_");
        else
            out.append(isPatchConstantWrapper ? "    return __adhd_pipe.__adhd_patchconst_" : "    return __adhd_pipe.__adhd_stage_");
        out.append(method.name.data(), method.name.size());
        out.push_back('(');
        b8 needCallComma = false;
        for(usize pi = 0u; pi < method.params.size(); ++pi){
            if(needCallComma)
                out.append(", ");
            needCallComma = true;
            const ParamDecl& p = method.params[pi];
            if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, p, m_symbols)){
                out.append(p.name.data(), p.name.size());
            }
            else{
                out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
        }
        if(supportsThreadGroupSems){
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
    };

    if(patchConstMethod)
        emitWrapperFn(*patchConstMethod, true);

    for(const MethodDecl* method : pipeline.methods){
        if(!method || method->access != AccessSpecifier::Public || method->isConstructor || method->isDestructor || method->isOperator || !method->hasBody)
            continue;
        emitWrapperFn(*method, false);
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

