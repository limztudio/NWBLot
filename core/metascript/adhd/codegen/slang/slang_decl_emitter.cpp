// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_decl_emitter.h"
#include "slang_semantics.h"
#include "../codegen_common.h"

#include "../../sema/const_eval.h"
#include "../../sema/declaration_dependency_analyzer.h"
#include "../../sema/gpu_partition_analyzer.h"
#include "../../sema/type_comparator.h"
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

[[nodiscard]] b8 SubscriptParamsEquivalent(const MethodDecl& a, const MethodDecl& b, const SymbolTable& symbols)noexcept{
    if(a.params.size() != b.params.size())
        return false;
    const TypeComparator cmp(symbols);
    for(usize i = 0u; i < a.params.size(); ++i){
        const ParamPassingMode::Enum modeA = (a.params[i].mode == ParamPassingMode::None) ? ParamPassingMode::Const : a.params[i].mode;
        const ParamPassingMode::Enum modeB = (b.params[i].mode == ParamPassingMode::None) ? ParamPassingMode::Const : b.params[i].mode;
        if(modeA != modeB)
            return false;
        if(!a.params[i].type || !b.params[i].type || !cmp.areEquivalentIgnoringRefMode(a.params[i].type, b.params[i].type))
            return false;
    }
    return true;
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
        "#endif\r\n\r\n"
    );
}

void EmitSlangRemainderHelpers(MString& out){
    out.append("#ifndef __ADHD_REMAINDER_DEFINED\r\n#define __ADHD_REMAINDER_DEFINED\r\n");
    for(const MStringView type : { "float", "double" }){
        out.append("static ").append(type).append(" __adhd_remainder(in ").append(type).append(" x, in ").append(type).append(" y){\r\n")
            .append("    if(y == 0 || isinf(x)) return asfloat(0x7fc00000u);\r\n")
            .append("    if(isnan(x) || isnan(y)) return x + y;\r\n")
            .append("    if(x == 0 || isinf(y)) return x;\r\n")
            .append("    ").append(type).append(" r = abs(x), d = abs(y);\r\n")
            .append("    if(r - d >= d) r = fmod(r, d + d);\r\n")
            .append("    if(r > d - r){\r\n")
            .append("        r -= d;\r\n")
            .append("        if(r >= d - r) r -= d;\r\n")
            .append("    }\r\n")
            .append("    return x < 0 ? -r : r;\r\n}\r\n");
    }
    out.append("static half __adhd_remainder(in half x, in half y){ return half(__adhd_remainder(float(x), float(y))); }\r\n");
    for(const MStringView type : { "float", "double", "half" }){
        out.append("static vector<").append(type).append(",N> __adhd_remainder<let N : int>(in vector<").append(type)
            .append(",N> x, in vector<").append(type).append(",N> y){\r\n")
            .append("    vector<").append(type).append(",N> result;\r\n")
            .append("    [ForceUnroll] for(int i = 0; i < N; ++i) result[i] = __adhd_remainder(x[i], y[i]);\r\n")
            .append("    return result;\r\n}\r\n");
    }
    out.append("#endif\r\n\r\n");
}

void EmitSlangDivideUpHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_DIVIDE_UP_DEFINED\r\n"
        "#define __ADHD_DIVIDE_UP_DEFINED\r\n"
        "static uint __adhd_divide_up_u32(in uint v, in uint d){ if(v == 0u || d == 0u) return 0u; return 1u + ((v - 1u) / d); }\r\n"
        "static uint64_t __adhd_divide_up_u64(in uint64_t v, in uint64_t d){ if(v == 0ull || d == 0ull) return 0ull; return 1ull + ((v - 1ull) / d); }\r\n"
        "static int __adhd_divide_up_i32(in int v, in int d){\r\n"
        "    if(d == 0) return 0;\r\n"
        "    if(d == -1) return int(uint(0) - uint(v));\r\n"
        "    return v / d + (((v < 0) == (d < 0) && v % d != 0) ? 1 : 0);\r\n"
        "}\r\n"
        "static int64_t __adhd_divide_up_i64(in int64_t v, in int64_t d){\r\n"
        "    if(d == 0) return 0;\r\n"
        "    if(d == -1) return int64_t(uint64_t(0) - uint64_t(v));\r\n"
        "    return v / d + (((v < 0) == (d < 0) && v % d != 0) ? 1 : 0);\r\n"
        "}\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangAlignUpHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_ALIGN_UP_DEFINED\r\n"
        "#define __ADHD_ALIGN_UP_DEFINED\r\n"
        "static uint __adhd_align_up_u32(in uint v, in uint a){ if(a == 0u) return v; uint r = v % a; return r == 0u ? v : v + (a - r); }\r\n"
        "static uint64_t __adhd_align_up_u64(in uint64_t v, in uint64_t a){ if(a == 0ull) return v; uint64_t r = v % a; return r == 0ull ? v : v + (a - r); }\r\n"
        "static int __adhd_align_up_i32(in int v, in int a){\r\n"
        "    if(a == 0) return v;\r\n"
        "    uint multiple = a < 0 ? uint(0) - uint(a) : uint(a);\r\n"
        "    uint r = (v < 0 ? uint(0) - uint(v) : uint(v)) % multiple;\r\n"
        "    return r == 0 ? v : int(uint(v) + (v < 0 ? r : multiple - r));\r\n"
        "}\r\n"
        "static int64_t __adhd_align_up_i64(in int64_t v, in int64_t a){\r\n"
        "    if(a == 0) return v;\r\n"
        "    uint64_t multiple = a < 0 ? uint64_t(0) - uint64_t(a) : uint64_t(a);\r\n"
        "    uint64_t r = (v < 0 ? uint64_t(0) - uint64_t(v) : uint64_t(v)) % multiple;\r\n"
        "    return r == 0 ? v : int64_t(uint64_t(v) + (v < 0 ? r : multiple - r));\r\n"
        "}\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangLowestSetBitHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_LOWEST_SET_BIT_DEFINED\r\n"
        "#define __ADHD_LOWEST_SET_BIT_DEFINED\r\n"
        "static uint8_t __adhd_lowest_set_bit_u8(in uint8_t v){ return uint8_t(uint(v) & (0u - uint(v))); }\r\n"
        "static uint16_t __adhd_lowest_set_bit_u16(in uint16_t v){ return uint16_t(uint(v) & (0u - uint(v))); }\r\n"
        "static uint __adhd_lowest_set_bit_u32(in uint v){ return v & (0u - v); }\r\n"
        "static uint64_t __adhd_lowest_set_bit_u64(in uint64_t v){ return v & (0ull - v); }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangCountTrailingZerosHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_CTZ_DEFINED\r\n"
        "#define __ADHD_CTZ_DEFINED\r\n"
        "static int __adhd_ctz_u8(in uint8_t v){ return v == uint8_t(0) ? 8 : int(firstbitlow(uint(v))); }\r\n"
        "static int __adhd_ctz_u16(in uint16_t v){ return v == uint16_t(0) ? 16 : int(firstbitlow(uint(v))); }\r\n"
        "static int __adhd_ctz_u32(in uint v){ return v == 0u ? 32 : int(firstbitlow(v)); }\r\n"
        "static int __adhd_ctz_u64(in uint64_t v){ if(v == 0ull) return 64; uint lo = uint(v & 0xffffffffull); return lo != 0u ? int(firstbitlow(lo)) : (32 + int(firstbitlow(uint(v >> 32u)))); }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangCountSetBitsHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_POPCNT_DEFINED\r\n"
        "#define __ADHD_POPCNT_DEFINED\r\n"
        "static int __adhd_popcnt_u8(in uint8_t v){ return int(countbits(uint(v) & 0xffu)); }\r\n"
        "static int __adhd_popcnt_u16(in uint16_t v){ return int(countbits(uint(v) & 0xffffu)); }\r\n"
        "static int __adhd_popcnt_u32(in uint v){ return int(countbits(v)); }\r\n"
        "static int __adhd_popcnt_u64(in uint64_t v){ return int(countbits(uint(v & 0xffffffffull))) + int(countbits(uint(v >> 32u))); }\r\n"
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

void EmitSlangMatrix3x3InverseHelper(
    MString& out,
    const MStringView guard,
    const MStringView fnName,
    const MStringView scalarType,
    const MStringView vec3Type,
    const MStringView mat3Type,
    const MStringView oneLiteral
){
    out.append("#ifndef ").append(guard.data(), guard.size()).append("\r\n#define ").append(guard.data(), guard.size()).append("\r\n");
    out.append("static ").append(mat3Type.data(), mat3Type.size()).push_back(' ');
    out.append(fnName.data(), fnName.size()).append("(in ").append(mat3Type.data(), mat3Type.size()).append(" m){\r\n");
    out.append("    ").append(vec3Type.data(), vec3Type.size()).append(" r0 = m[0];\r\n");
    out.append("    ").append(vec3Type.data(), vec3Type.size()).append(" r1 = m[1];\r\n");
    out.append("    ").append(vec3Type.data(), vec3Type.size()).append(" r2 = m[2];\r\n");
    out.append("    ").append(vec3Type.data(), vec3Type.size()).append(" c0 = cross(r1, r2);\r\n");
    out.append("    ").append(vec3Type.data(), vec3Type.size()).append(" c1 = cross(r2, r0);\r\n");
    out.append("    ").append(vec3Type.data(), vec3Type.size()).append(" c2 = cross(r0, r1);\r\n");
    out.append("    ").append(scalarType.data(), scalarType.size()).append(" idet = ").append(oneLiteral.data(), oneLiteral.size()).append(" / dot(r0, c0);\r\n");
    out.append("    return transpose(").append(mat3Type.data(), mat3Type.size()).append("(c0 * idet, c1 * idet, c2 * idet));\r\n");
    out.append("}\r\n#endif\r\n\r\n");
}

void EmitSlangHalfRoundingHelpers(MString& out, const b8 strictHalfRounding){
    if(strictHalfRounding){
        out.append(
            "#ifndef __ADHD_HALF_ROUNDING_DEFINED\r\n"
            "#define __ADHD_HALF_ROUNDING_DEFINED\r\n"
            "[ForceInline] static T __adhd_no_contraction<T>(T value){\r\n"
            "    __target_switch{\r\n"
            "    case spirv: spirv_asm { OpDecorate $value NoContraction; }; break;\r\n"
            "    default: break;\r\n"
            "    }\r\n"
            "    return value;\r\n"
            "}\r\n"
            "[ForceInline] static float __adhd_half_rte(float value){\r\n"
            "    uint bits = asuint(value);\r\n"
            "    uint magnitude = bits & 0x7fffffffu;\r\n"
            "    uint sign = bits & 0x80000000u;\r\n"
            "    if(magnitude >= 0x477ff000u)\r\n"
            "        return magnitude > 0x7f800000u ? value : asfloat(sign | 0x7f800000u);\r\n"
            "    if(magnitude >= 0x38800000u)\r\n"
            "        return asfloat((bits + 0xfffu + ((bits >> 13u) & 1u)) & 0xffffe000u);\r\n"
            "    if(magnitude < 0x33800000u)\r\n"
            "        return asfloat(sign | (magnitude <= 0x33000000u ? 0u : 0x33800000u));\r\n"
            "    uint shift = 126u - (magnitude >> 23u);\r\n"
            "    uint step = 1u << shift;\r\n"
            "    uint bias = (step >> 1u) - 1u + ((magnitude >> shift) & 1u);\r\n"
            "    return asfloat((bits + bias) & ~(step - 1u));\r\n"
            "}\r\n"
            "[ForceInline] static vector<float,N> __adhd_half_rte<let N : int>(vector<float,N> value){\r\n"
            "    [ForceUnroll] for(int i = 0; i < N; ++i) value[i] = __adhd_half_rte(value[i]);\r\n"
            "    return value;\r\n"
            "}\r\n"
            "[ForceInline] static half __adhd_round_half(half value){ return __adhd_no_contraction(value); }\r\n"
            "[ForceInline] static half __adhd_round_half(float value){ return __adhd_no_contraction(half(__adhd_half_rte(__adhd_no_contraction(value)))); }\r\n"
            "[ForceInline] static vector<half,N> __adhd_round_half<let N : int>(vector<half,N> value){ return __adhd_no_contraction(value); }\r\n"
            "[ForceInline] static vector<half,N> __adhd_round_half<let N : int>(vector<float,N> value){ return __adhd_no_contraction(vector<half,N>(__adhd_half_rte(__adhd_no_contraction(value)))); }\r\n"
            "#endif\r\n\r\n"
        );
    }
    else{
        out.append(
            "#ifndef __ADHD_HALF_ROUNDING_DEFINED\r\n"
            "#define __ADHD_HALF_ROUNDING_DEFINED\r\n"
            "[ForceInline] static half __adhd_round_half(half value){ return value; }\r\n"
            "[ForceInline] static half __adhd_round_half(float value){ return half(value); }\r\n"
            "[ForceInline] static vector<half,N> __adhd_round_half<let N : int>(vector<half,N> value){ return value; }\r\n"
            "[ForceInline] static vector<half,N> __adhd_round_half<let N : int>(vector<float,N> value){ return vector<half,N>(value); }\r\n"
            "#endif\r\n\r\n"
        );
    }
}

void EmitSlangHalfUpdateHelpers(MString& out, const b8 strictHalfRounding){
    out.append("#ifndef __ADHD_HALF_UPDATE_DEFINED\r\n#define __ADHD_HALF_UPDATE_DEFINED\r\n");
    for(const auto& update : SlangHelperNeeds::s_HalfUpdates){
        for(const b8 vector : { false, true }){
            const MStringView type = vector ? "vector<half,N>" : "half";
            const MStringView wide = vector ? "vector<float,N>" : "float";
            if(strictHalfRounding){
                out.append("static ").append(type).append(" ").append(update.name);
                if(vector)
                    out.append("<let N : int>");
                out.append("(inout ").append(type);
                out.append(" dst, ").append(wide).append(" rhs){ dst = __adhd_round_half(").append(wide).append("(dst) ");
                out.push_back(update.op);
                out.append(" rhs); return dst; }\r\n");
            }
            else{
                out.append("[ForceInline] static ").append(type).append(" ").append(update.name);
                if(vector)
                    out.append("<let N : int>");
                out.append("(inout ").append(type);
                out.append(" dst, ").append(type).append(" rhs){ dst ");
                out.push_back(update.op);
                out.append("= rhs; return dst; }\r\n");
            }
        }
    }
    out.append("#endif\r\n\r\n");
}

void EmitSlangArraySizeHelper(MString& out){
    out.append(
        "#ifndef __ADHD_ARRAY_SIZE_DEFINED\r\n"
        "#define __ADHD_ARRAY_SIZE_DEFINED\r\n"
        "static uint __adhd_array_size<T, let N : int>(in T arr[N]){ return uint(N); }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangArrayFillHelper(MString& out){
    out.append(
        "#ifndef __ADHD_ARRAY_FILL_DEFINED\r\n"
        "#define __ADHD_ARRAY_FILL_DEFINED\r\n"
        "void __adhd_array_fill<T, let N : int>(inout T dst[N], in T val){\r\n"
        "    [unroll] for(int __i = 0; __i < N; ++__i){ dst[__i] = val; }\r\n"
        "}\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangMixedVectorHelpers(MString& out, const u8 mask){
    for(const auto& d : SlangHelperNeeds::s_MixedDescs){
        if((mask & d.bit) == 0u)
            continue;
        out.append("#ifndef ").append(d.guard).append("\r\n#define ").append(d.guard).append("\r\n");
        out.append("struct ").append(d.structName).append("{\r\n");
        out.append("    ").append(d.xyzScalar).append(" x;\r\n");
        out.append("    ").append(d.xyzScalar).append(" y;\r\n");
        out.append("    ").append(d.xyzScalar).append(" z;\r\n");
        out.append("    ").append(d.wScalar).append(" w;\r\n");
        out.append("    property ").append(d.xyzScalar).append(" r{ get{ return x; } set{ x = newValue; } }\r\n");
        out.append("    property ").append(d.xyzScalar).append(" g{ get{ return y; } set{ y = newValue; } }\r\n");
        out.append("    property ").append(d.xyzScalar).append(" b{ get{ return z; } set{ z = newValue; } }\r\n");
        out.append("    property ").append(d.wScalar).append(" a{ get{ return w; } set{ w = newValue; } }\r\n");
        out.append("    __init(){ x = ").append(d.zeroLit).append("; y = ").append(d.zeroLit).append("; z = ").append(d.zeroLit).append("; w = 0; }\r\n");
        out.append("    __init(").append(d.structName).append(" o){ x = o.x; y = o.y; z = o.z; w = o.w; }\r\n");
        out.append("    __init(").append(d.xyzScalar).append(" ix, ").append(d.xyzScalar).append(" iy, ").append(d.xyzScalar).append(" iz, ").append(d.wScalar).append(" iw){ x = ix; y = iy; z = iz; w = iw; }\r\n");
        out.append("    __init(").append(d.vec4Type).append(" v, ").append(d.wScalar).append(" iw){ x = v.x; y = v.y; z = v.z; w = iw; }\r\n");
        out.append("    ").append(d.vec4Type).append(" __toVec4(){ return ").append(d.vec4Type).append("(x, y, z, ").append(d.zeroLit).append("); }\r\n");
        out.append("    ").append(d.vec4Type).append(" __toVec4(").append(d.xyzScalar).append(" iw){ return ").append(d.vec4Type).append("(x, y, z, iw); }\r\n");
        out.append("};\r\n");
        out.append("static bool operator==(").append(d.structName).append(" a, ").append(d.structName).append(" b){ return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w; }\r\n");
        out.append("static bool operator!=(").append(d.structName).append(" a, ").append(d.structName).append(" b){ return !(a == b); }\r\n");
        out.append("#endif\r\n\r\n");
    }
}

void EmitSlangHelpers(MString& out, const SlangHelperNeeds& needs, const b8 strictHalfRounding){
    if(needs.mixedVecMask != 0u)
        EmitSlangMixedVectorHelpers(out, needs.mixedVecMask);
    if(needs.needPackedHalfBits){
        out.append(
            "#ifndef __ADHD_PACKED_HALF_BITS_DEFINED\r\n"
            "#define __ADHD_PACKED_HALF_BITS_DEFINED\r\n"
            "extension half{\r\n"
            "    property uint16_t __adhd_bits{\r\n"
            "        get{ return ::asuint16(this); }\r\n"
            "        set{ this = ::asfloat16(newValue); }\r\n"
            "    }\r\n"
            "}\r\n"
            "#endif\r\n\r\n"
        );
    }
    if(needs.needHalfRounding || needs.needHalfUpdate)
        EmitSlangHalfRoundingHelpers(out, strictHalfRounding);
    if(needs.needHalfUpdate)
        EmitSlangHalfUpdateHelpers(out, strictHalfRounding);
    if(needs.needArrayFill)
        EmitSlangArrayFillHelper(out);
    if(needs.needArraySize)
        EmitSlangArraySizeHelper(out);
    if(needs.needFloatInverse)
        EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_F_DEFINED", "__adhd_matrix_inverse_f", "float", "float4x4", "1.0f");
    if(needs.needDoubleInverse)
        EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_D_DEFINED", "__adhd_matrix_inverse_d", "double", "double4x4", "1.0");
    if(needs.needFloat3x3Inverse)
        EmitSlangMatrix3x3InverseHelper(out, "__ADHD_MATRIX_INVERSE_F3_DEFINED", "__adhd_matrix_inverse_f3", "float", "float3", "float3x3", "1.0f");
    if(needs.needDouble3x3Inverse)
        EmitSlangMatrix3x3InverseHelper(out, "__ADHD_MATRIX_INVERSE_D3_DEFINED", "__adhd_matrix_inverse_d3", "double", "double3", "double3x3", "1.0");
    if(needs.needLengthSq)
        EmitSlangLengthSqHelpers(out);
    if(needs.needNormalize){
        out.append(
            strictHalfRounding
            ? "#ifndef __ADHD_NORMALIZE_DEFINED\r\n"
              "#define __ADHD_NORMALIZE_DEFINED\r\n"
              "static vector<T,N> __adhd_normalize<T : __BuiltinFloatingPointType, let N : int>(in vector<T,N> v){\r\n"
              "    T lenSq = dot(v, v);\r\n"
              "    if(lenSq == T(0)) return vector<T,N>(T(0));\r\n"
              "    if(isinf(lenSq)) return vector<T,N>(T(asfloat(0x7fc00000u)));\r\n"
              "    return v / sqrt(lenSq);\r\n"
              "}\r\n"
              "#endif\r\n\r\n"
            : "#ifndef __ADHD_NORMALIZE_DEFINED\r\n"
              "#define __ADHD_NORMALIZE_DEFINED\r\n"
              "[ForceInline] static vector<T,N> __adhd_normalize<T : __BuiltinFloatingPointType, let N : int>(in vector<T,N> v){\r\n"
              "    T lenSq = dot(v, v);\r\n"
              "    return lenSq > T(0) ? v * rsqrt(lenSq) : vector<T,N>(T(0));\r\n"
              "}\r\n"
              "#endif\r\n\r\n"
        );
    }
    if(needs.needIntegerMath){
        out.append(
            "#ifndef __ADHD_INTEGER_MATH_DEFINED\r\n"
            "#define __ADHD_INTEGER_MATH_DEFINED\r\n"
            "static T __adhd_mad<T : __BuiltinIntegerType>(in T a, in T b, in T c){ return T(a * b + c); }\r\n"
            "static T __adhd_lerp<T : __BuiltinIntegerType>(in T a, in T b, in T t){ return T(a + (b - a) * t); }\r\n"
            "static T __adhd_sign<T : __BuiltinIntegerType>(in T value){ return T(T(value > T(0)) - T(value < T(0))); }\r\n"
            "static T __adhd_step<T : __BuiltinIntegerType>(in T edge, in T value){ return T(value >= edge); }\r\n"
            "#endif\r\n\r\n"
        );
    }
    if(needs.needRemainder)
        EmitSlangRemainderHelpers(out);
    if(needs.needVectorRefract){
        out.append(
            "#ifndef __ADHD_REFRACT_V_DEFINED\r\n"
            "#define __ADHD_REFRACT_V_DEFINED\r\n"
            "static vector<T,N> __adhd_refract_v<T : __BuiltinFloatingPointType, let N : int>(in vector<T,N> incident, in vector<T,N> normal, in vector<T,N> eta){\r\n"
            "    T d = ::dot(incident, normal);\r\n"
            "    vector<T,N> k = T(1) - (T(1) - d * d) * (eta * eta);\r\n"
            "    vector<T,N> zero = vector<T,N>(T(0));\r\n"
            "    vector<T,N> result = eta * incident - (eta * d + ::sqrt(::max(k, zero))) * normal;\r\n"
            "    return ::select(k < zero, zero, result);\r\n"
            "}\r\n"
            "#endif\r\n\r\n"
        );
    }
    if(needs.needDivideUp)
        EmitSlangDivideUpHelpers(out);
    if(needs.needAlignUp)
        EmitSlangAlignUpHelpers(out);
    if(needs.needLowestSetBit)
        EmitSlangLowestSetBitHelpers(out);
    if(needs.needCountTrailingZeros)
        EmitSlangCountTrailingZerosHelpers(out);
    if(needs.needCountSetBits)
        EmitSlangCountSetBitsHelpers(out);
    if(needs.needMatSplat)
        EmitSlangMatSplatHelpers(out);
    if(needs.needMatPromote4x4)
        EmitSlangMatPromoteHelpers(out);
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

void AppendKernelSemanticParams(const u8 mask, const b8 isEntryPoint, MString& out, b8& needComma){
    for(const auto& entry : SlangKernelSemantics::s_Entries){
        if((mask & entry.bit) == 0u)
            continue;
        if(needComma)
            out.append(", ");
        needComma = true;
        out.append(entry.type).append(" ").append(entry.name);
        if(isEntryPoint)
            out.append(" : ").append(entry.semantic);
    }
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
    const b8 fromFieldOrLocal,
    const b8 isGloballyCoherent,
    MetaArena& arena,
    UnitGpuHandleUsages& out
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
        const GpuTextureTypeInfo* const texture = BuiltinTypeSemantics::FindGpuTexture(hk);
        if(texture && hk == texture->readKind && hk != GpuHandleKind::Texture2DMS)
            out.usesSampler = true;
        MString suffix(arena);
        typeEmitter.appendGpuHandleMangledSuffix(suffix, *elemType);
        const b8 markCoherent = isGloballyCoherent
            && BuiltinTypeSemantics::IsGpuWritableTexture(hk);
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
    MetaArena& arena,
    UnitGpuHandleUsages& out,
    const TypeRef* type,
    const SlangTypeEmitter& typeEmitter,
    const SymbolTable& symbols,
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
    RecordClassifiedGpuHandle(hk, elemType, typeEmitter, fromFieldOrLocal, isGloballyCoherent, arena, out);
    for(const TypeArg& targ : effective.templateArgs){
        if(targ.type)
            RecordGpuHandleTypeRef(arena, out, targ.type, typeEmitter, symbols, fromFieldOrLocal, isGloballyCoherent, depth + 1u);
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
                    RecordGpuHandleTypeRef(arena, out, f->type, typeEmitter, symbols, !f->isConst, !f->isConst && (isGloballyCoherent || f->isGloballyCoherent), depth + 1u);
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
        RecordGpuHandleTypeRef(arena, out, expr.targetType, typeEmitter, symbols, true);
    if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->text == "subspan"
        && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef && symbols.resolveBaseTypeName(expr.lhs->lhs->cachedTypeRef->name) == "GpuBuffer")
        out.usesSpan = true;
    if(expr.kind == ExprKind::Call && expr.lhs && expr.lhs->kind == ExprKind::Identifier && !expr.isUserCallableCall){
        const MStringView baseCallee = symbols.resolveBaseTypeName(expr.lhs->text);
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(baseCallee);
        if(hk != GpuHandleKind::None){
            const TypeRef* rawElemType = (!expr.callTemplateArgs.empty() ? expr.callTemplateArgs[0].type : nullptr);
            const TypeRef* elemType = (rawElemType && !typeEmitter.activeTemplateParams().empty())
                ? symbols.substituteTypeParams(*rawElemType, typeEmitter.activeTemplateParams(), typeEmitter.activeTemplateArgs())
                : rawElemType;
            RecordClassifiedGpuHandle(hk, elemType, typeEmitter, true, false, arena, out);
        }
        for(const TypeArg& targ : expr.callTemplateArgs){
            if(targ.type)
                RecordGpuHandleTypeRef(arena, out, targ.type, typeEmitter, symbols, true);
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
        RecordGpuHandleTypeRef(arena, out, stmt.varType, typeEmitter, symbols, true);
    if(stmt.inferredAutoType)
        RecordGpuHandleTypeRef(arena, out, stmt.inferredAutoType, typeEmitter, symbols, true);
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
            RecordGpuHandleTypeRef(arena, out, a->aliasedType, typeEmitter, symbols, false);
    }
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && sg->isGpuReachable && sg->type)
            RecordGpuHandleTypeRef(arena, out, sg->type, typeEmitter, symbols, true);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable || (cls->isGpuPipeline && !cls->templateParams.empty()))
            continue;
        if(cls->isGpuPipeline && GpuPartitionAnalyzer::ComputeGpuPipelineParamsByteSize(*cls, symbols, arena) > GpuPartitionAnalyzer::s_MaxGpuPushConstantBytes)
            out.usesParamSpill = true;
        for(const FieldDecl* f : cls->fields){
            if(f)
                RecordGpuHandleTypeRef(arena, out, f->type, typeEmitter, symbols, true, f->isGloballyCoherent);
        }
        for(const MethodDecl* m : cls->methods){
            if(!m || !m->isGpuReachable)
                continue;
            RecordGpuHandleTypeRef(arena, out, m->returnType, typeEmitter, symbols, false);
            for(const ParamDecl& p : m->params)
                RecordGpuHandleTypeRef(arena, out, p.type, typeEmitter, symbols, false, p.isGloballyCoherent);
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
        RecordGpuHandleTypeRef(arena, out, fn->returnType, typeEmitter, symbols, false);
        for(const ParamDecl& p : fn->params)
            RecordGpuHandleTypeRef(arena, out, p.type, typeEmitter, symbols, false, p.isGloballyCoherent);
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
            RecordGpuHandleTypeRef(arena, out, inst->concreteKernel->returnType, typeEmitter, symbols, false);
            for(const ParamDecl& p : inst->concreteKernel->params)
                RecordGpuHandleTypeRef(arena, out, p.type, typeEmitter, symbols, false, p.isGloballyCoherent);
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
                RecordGpuHandleTypeRef(arena, out, cm->returnType, typeEmitter, symbols, false);
                for(const ParamDecl& p : cm->params)
                    RecordGpuHandleTypeRef(arena, out, p.type, typeEmitter, symbols, false, p.isGloballyCoherent);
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

struct SlangAtomicOp{
    MStringView method;
    MStringView intrinsic;
    b8 signedViaUnsigned;
    b8 floatTexture;
};
static constexpr Array<SlangAtomicOp, 7> s_AtomicOps = {{
    { "atomicAdd",      "InterlockedAdd",      true,  true  },
    { "atomicMin",      "InterlockedMin",      false, true  },
    { "atomicMax",      "InterlockedMax",      false, true  },
    { "atomicAnd",      "InterlockedAnd",      true,  false },
    { "atomicOr",       "InterlockedOr",       true,  false },
    { "atomicXor",      "InterlockedXor",      true,  false },
    { "atomicExchange", "InterlockedExchange", true,  true  },
}};

void EmitSlotHandleMembers(MString& out, const MStringView type, const MStringView suffix = {}){
    out.append("    uint slot;\r\n");
    out.append("    static ").append(type).append(suffix).append(" __make(__AdhdGpuViewRange inSlot) { ")
        .append(type).append(suffix).append(" r; r.slot = inSlot.toSlot(); return r; }\r\n");
    out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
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
    const b8 isAliasedBinding,
    const b8 strictRawBufferBounds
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
        const auto emitAtomicVariant = [&](const b8 uniform){
            const MStringView suffix = uniform ? MStringView("Uniform") : MStringView("");
            const MStringView slotExpr = uniform ? MStringView("slot") : MStringView("NonUniformResourceIndex(slot)");
            out.append("extension ").append(structName).append("<uint>\r\n{\r\n");
            for(const SlangAtomicOp& op : s_AtomicOps){
                out.append("    uint ").append(op.method).append(suffix).append("(uint i, uint value) { uint prev = 0u; ")
                    .append(arrName).append("[").append(slotExpr).append("].").append(op.intrinsic)
                    .append("(").append(offsetPrefix).append("i * 4u, value, prev); return prev; }\r\n");
            }
            out.append("    uint atomicMul").append(suffix).append("(uint i, uint value) { uint off = ").append(offsetPrefix).append("i * 4u; uint slotIdx = ").append(slotExpr).append("; uint cur = ").append(arrName).append("[slotIdx].Load(off); for(;;) { uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, cur, cur * value, prev); if(prev == cur) return prev; cur = prev; } }\r\n");
            out.append("    uint atomicCompareExchange").append(suffix).append("(uint i, uint compareValue, uint newValue) { uint prev = 0u; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange(")
                .append(offsetPrefix).append("i * 4u, compareValue, newValue, prev); return prev; }\r\n};\r\n\r\n");

            out.append("extension ").append(structName).append("<int>\r\n{\r\n");
            for(const SlangAtomicOp& op : s_AtomicOps){
                if(!op.signedViaUnsigned)
                    continue;
                out.append("    int ").append(op.method).append(suffix).append("(uint i, int value) { uint prev = 0u; ")
                    .append(arrName).append("[").append(slotExpr).append("].").append(op.intrinsic)
                    .append("(").append(offsetPrefix).append("i * 4u, asuint(value), prev); return asint(prev); }\r\n");
            }
            out.append("    int atomicMul").append(suffix).append("(uint i, int value) { uint off = ").append(offsetPrefix).append("i * 4u; uint slotIdx = ").append(slotExpr).append("; uint cur = ").append(arrName).append("[slotIdx].Load(off); for(;;) { int nextVal = asint(cur) * value; uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, cur, asuint(nextVal), prev); if(prev == cur) return asint(prev); cur = prev; } }\r\n");
            out.append("    int atomicCompareExchange").append(suffix).append("(uint i, int compareValue, int newValue) { uint prev = 0u; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange(")
                .append(offsetPrefix).append("i * 4u, asuint(compareValue), asuint(newValue), prev); return asint(prev); }\r\n");
            const auto emitCasCmp32 = [&](const MStringView methodName, const MStringView elemT, const MStringView cmpOp, const MStringView loadCast, const MStringView toU32, const MStringView fromU32){
                out.append("    ").append(elemT).append(" ").append(methodName).append(suffix).append("(uint i, ").append(elemT).append(" value) { uint off = ")
                    .append(offsetPrefix).append("i * 4u; uint slotIdx = ").append(slotExpr).append("; for(;;) { ")
                    .append(elemT).append(" cur = ").append(loadCast).append("(").append(arrName).append("[slotIdx].Load(off)); if(!(value ")
                    .append(cmpOp).append(" cur)) return cur; uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, ")
                    .append(toU32).append("(cur), ").append(toU32).append("(value), prev); if(prev == ").append(toU32).append("(cur)) return ")
                    .append(fromU32).append("(prev); } }\r\n");
            };
            emitCasCmp32("atomicMin", "int", "<", "asint", "asuint", "asint");
            emitCasCmp32("atomicMax", "int", ">", "asint", "asuint", "asint");
            out.append("};\r\n\r\n");

            out.append("extension ").append(structName).append("<uint64_t>\r\n{\r\n");
            for(const SlangAtomicOp& op : s_AtomicOps){
                out.append("    uint64_t ").append(op.method).append(suffix).append("(uint i, uint64_t value) { uint64_t prev = 0ull; ")
                    .append(arrName).append("[").append(slotExpr).append("].").append(op.intrinsic)
                    .append("64(").append(offsetPrefix).append("i * 8u, value, prev); return prev; }\r\n");
            }
            out.append("    uint64_t atomicMul").append(suffix).append("(uint i, uint64_t value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = ").append(slotExpr).append("; uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, cur * value, prev); if(prev == cur) return prev; cur = prev; } }\r\n");
            out.append("    uint64_t atomicCompareExchange").append(suffix).append("(uint i, uint64_t compareValue, uint64_t newValue) { uint64_t prev = 0ull; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange64(")
                .append(offsetPrefix).append("i * 8u, compareValue, newValue, prev); return prev; }\r\n};\r\n\r\n");

            out.append("extension ").append(structName).append("<int64_t>\r\n{\r\n");
            for(const SlangAtomicOp& op : s_AtomicOps){
                if(!op.signedViaUnsigned)
                    continue;
                out.append("    int64_t ").append(op.method).append(suffix).append("(uint i, int64_t value) { uint64_t prev = 0ull; ")
                    .append(arrName).append("[").append(slotExpr).append("].").append(op.intrinsic)
                    .append("64(").append(offsetPrefix).append("i * 8u, uint64_t(value), prev); return int64_t(prev); }\r\n");
            }
            out.append("    int64_t atomicMul").append(suffix).append("(uint i, int64_t value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = ").append(slotExpr).append("; uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { int64_t nextVal = int64_t(cur) * value; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, uint64_t(nextVal), prev); if(prev == cur) return int64_t(prev); cur = prev; } }\r\n");
            out.append("    int64_t atomicCompareExchange").append(suffix).append("(uint i, int64_t compareValue, int64_t newValue) { uint64_t prev = 0ull; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange64(")
                .append(offsetPrefix).append("i * 8u, uint64_t(compareValue), uint64_t(newValue), prev); return int64_t(prev); }\r\n");
            for(const MStringView methodName : Array<MStringView, 2>{{"atomicMin", "atomicMax"}}){
                const MStringView cmpOp = (methodName == "atomicMin") ? MStringView("<") : MStringView(">");
                out.append("    int64_t ").append(methodName).append(suffix).append("(uint i, int64_t value) { uint off = ")
                    .append(offsetPrefix).append("i * 8u; uint slotIdx = ").append(slotExpr).append("; for(;;) { int64_t cur = int64_t(")
                    .append(arrName).append("[slotIdx].Load<uint64_t>(off)); if(!(value ").append(cmpOp)
                    .append(" cur)) return cur; uint64_t prev = 0ull; ").append(arrName)
                    .append("[slotIdx].InterlockedCompareExchange64(off, uint64_t(cur), uint64_t(value), prev); if(prev == uint64_t(cur)) return int64_t(prev); } }\r\n");
            }
            out.append("};\r\n\r\n");

            out.append("extension ").append(structName).append("<float>\r\n{\r\n");
            out.append("    float atomicAdd").append(suffix).append("(uint i, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
                .append(arrName).append("[").append(slotExpr).append("]); InterlockedAdd(__fb[(")
                .append(offsetPrefix).append("i * 4u) >> 2u], value, prev); return prev; }\r\n");
            out.append("    float atomicMul").append(suffix).append("(uint i, float value) { uint off = ").append(offsetPrefix).append("i * 4u; uint slotIdx = ").append(slotExpr).append("; uint cur = ").append(arrName).append("[slotIdx].Load(off); for(;;) { float nextVal = asfloat(cur) * value; uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, cur, asuint(nextVal), prev); if(prev == cur) return asfloat(prev); cur = prev; } }\r\n");
            out.append("    float atomicMin").append(suffix).append("(uint i, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
                .append(arrName).append("[").append(slotExpr).append("]); InterlockedMin(__fb[(")
                .append(offsetPrefix).append("i * 4u) >> 2u], value, prev); return prev; }\r\n");
            out.append("    float atomicMax").append(suffix).append("(uint i, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
                .append(arrName).append("[").append(slotExpr).append("]); InterlockedMax(__fb[(")
                .append(offsetPrefix).append("i * 4u) >> 2u], value, prev); return prev; }\r\n");
            out.append("    float atomicExchange").append(suffix).append("(uint i, float value) { uint prev = 0u; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedExchange(")
                .append(offsetPrefix).append("i * 4u, asuint(value), prev); return asfloat(prev); }\r\n");
            out.append("    float atomicCompareExchange").append(suffix).append("(uint i, float compareValue, float newValue) { uint prev = 0u; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange(")
                .append(offsetPrefix).append("i * 4u, asuint(compareValue), asuint(newValue), prev); return asfloat(prev); }\r\n");
            out.append("};\r\n\r\n");

            out.append("extension ").append(structName).append("<double>\r\n{\r\n");
            out.append("    double atomicAdd").append(suffix).append("(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = ").append(slotExpr).append("; uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { double nextVal = bit_cast<double>(cur) + value; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
            out.append("    double atomicMul").append(suffix).append("(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = ").append(slotExpr).append("; uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { double nextVal = bit_cast<double>(cur) * value; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
            out.append("    double atomicMin").append(suffix).append("(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = ").append(slotExpr).append("; for(;;) { double cur = bit_cast<double>(").append(arrName).append("[slotIdx].Load<uint64_t>(off)); if(!(value < cur)) return cur; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
            out.append("    double atomicMax").append(suffix).append("(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = ").append(slotExpr).append("; for(;;) { double cur = bit_cast<double>(").append(arrName).append("[slotIdx].Load<uint64_t>(off)); if(!(value > cur)) return cur; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
            out.append("    double atomicExchange").append(suffix).append("(uint i, double value) { uint64_t prev = 0ull; ").append(arrName).append("[").append(slotExpr).append("].InterlockedExchange64(").append(offsetPrefix).append("i * 8u, bit_cast<uint64_t>(value), prev); return bit_cast<double>(prev); }\r\n");
            out.append("    double atomicCompareExchange").append(suffix).append("(uint i, double compareValue, double newValue) { uint64_t prev = 0ull; ").append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange64(").append(offsetPrefix).append("i * 8u, bit_cast<uint64_t>(compareValue), bit_cast<uint64_t>(newValue), prev); return bit_cast<double>(prev); }\r\n");
            out.append("};\r\n\r\n");

            out.append("extension ").append(structName).append("<half>\r\n{\r\n");
            const auto emitHalfCasMethod = [&](const MStringView methodName, const MStringView exprBody){
                out.append("    half ").append(methodName).append(suffix).append("(uint i, half value) { uint byteOff = ").append(offsetPrefix)
                    .append("i * 2u; uint wordOff = byteOff & ~3u; uint shift = (byteOff & 2u) * 8u; uint mask = ~(0xffffu << shift); uint slotIdx = ").append(slotExpr).append("; uint curWord = ")
                    .append(arrName).append("[slotIdx].Load(wordOff); for(;;) { half cur = half(f16tof32((curWord >> shift) & 0xffffu)); ")
                    .append(exprBody)
                    .append(" uint nextBits = f32tof16(float(nextVal)) & 0xffffu; uint nextWord = (curWord & mask) | (nextBits << shift); uint prevWord = 0u; ")
                    .append(arrName).append("[slotIdx].InterlockedCompareExchange(wordOff, curWord, nextWord, prevWord); if(prevWord == curWord) return cur; curWord = prevWord; } }\r\n");
            };
            emitHalfCasMethod("atomicAdd", "half nextVal = cur + value;");
            emitHalfCasMethod("atomicMul", "half nextVal = cur * value;");
            emitHalfCasMethod("atomicMin", "if(!(value < cur)) return cur; half nextVal = value;");
            emitHalfCasMethod("atomicMax", "if(!(value > cur)) return cur; half nextVal = value;");
            emitHalfCasMethod("atomicExchange", "half nextVal = value;");
            out.append("    half atomicCompareExchange").append(suffix).append("(uint i, half compareValue, half newValue) { uint byteOff = ").append(offsetPrefix)
                .append("i * 2u; uint wordOff = byteOff & ~3u; uint shift = (byteOff & 2u) * 8u; uint mask = ~(0xffffu << shift); uint cmpBits = f32tof16(float(compareValue)) & 0xffffu; uint newBits = f32tof16(float(newValue)) & 0xffffu; uint slotIdx = ").append(slotExpr).append("; uint curWord = ")
                .append(arrName).append("[slotIdx].Load(wordOff); for(;;) { uint curBits = (curWord >> shift) & 0xffffu; if(curBits != cmpBits) return half(f16tof32(curBits)); uint nextWord = (curWord & mask) | (newBits << shift); uint prevWord = 0u; ")
                .append(arrName).append("[slotIdx].InterlockedCompareExchange(wordOff, curWord, nextWord, prevWord); if(prevWord == curWord) return half(f16tof32(curBits)); curWord = prevWord; } }\r\n");
            out.append("};\r\n\r\n");
        };
        emitAtomicVariant(false);
        emitAtomicVariant(true);
    };

    const auto emitRawAtomicMethods = [&](const MStringView arrName){
        for(const b8 uniform : { false, true }){
            const MStringView suffix = uniform ? MStringView("Uniform") : MStringView("");
            const MStringView validFn = uniform ? MStringView("__adhd_atomicValidUniform") : MStringView("__adhd_atomicValid");
            const MStringView slotExpr = uniform ? MStringView("slot") : MStringView("NonUniformResourceIndex(slot)");
            for(const SlangAtomicOp& op : s_AtomicOps){
                out.append("    uint ").append(op.method).append(suffix).append("(uint byteOffset, uint value) { if(!").append(validFn).append("(byteOffset, 4u)) return 0u; uint prev = 0u; ")
                    .append(arrName).append("[").append(slotExpr).append("].")
                    .append(op.intrinsic).append("(byteOffset, value, prev); return prev; }\r\n");
            }
            out.append("    uint atomicCompareExchange").append(suffix).append("(uint byteOffset, uint compareValue, uint newValue) { if(!").append(validFn).append("(byteOffset, 4u)) return 0u; uint prev = 0u; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange(byteOffset, compareValue, newValue, prev); return prev; }\r\n");
            for(const SlangAtomicOp& op : s_AtomicOps){
                out.append("    uint64_t ").append(op.method).append("64").append(suffix).append("(uint byteOffset, uint64_t value) { if(!").append(validFn).append("(byteOffset, 8u)) return 0ull; uint64_t prev = 0ull; ")
                    .append(arrName).append("[").append(slotExpr).append("].")
                    .append(op.intrinsic).append("64(byteOffset, value, prev); return prev; }\r\n");
            }
            out.append("    uint64_t atomicCompareExchange64").append(suffix).append("(uint byteOffset, uint64_t compareValue, uint64_t newValue) { if(!").append(validFn).append("(byteOffset, 8u)) return 0ull; uint64_t prev = 0ull; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange64(byteOffset, compareValue, newValue, prev); return prev; }\r\n");
            out.append("    float atomicAddF32").append(suffix).append("(uint byteOffset, float value) { if(!").append(validFn).append("(byteOffset, 4u)) return 0.0f; float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
                .append(arrName).append("[").append(slotExpr).append("]); InterlockedAdd(__fb[byteOffset >> 2u], value, prev); return prev; }\r\n");
            out.append("    float atomicMinF32").append(suffix).append("(uint byteOffset, float value) { if(!").append(validFn).append("(byteOffset, 4u)) return 0.0f; float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
                .append(arrName).append("[").append(slotExpr).append("]); InterlockedMin(__fb[byteOffset >> 2u], value, prev); return prev; }\r\n");
            out.append("    float atomicMaxF32").append(suffix).append("(uint byteOffset, float value) { if(!").append(validFn).append("(byteOffset, 4u)) return 0.0f; float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
                .append(arrName).append("[").append(slotExpr).append("]); InterlockedMax(__fb[byteOffset >> 2u], value, prev); return prev; }\r\n");
            out.append("    float atomicCompareExchangeF32").append(suffix).append("(uint byteOffset, float compareValue, float newValue) { if(!").append(validFn).append("(byteOffset, 4u)) return 0u; uint prev = 0u; ")
                .append(arrName).append("[").append(slotExpr).append("].InterlockedCompareExchange(byteOffset, asuint(compareValue), asuint(newValue), prev); return asfloat(prev); }\r\n");
        }
    };

    const auto emitBufStruct = [&](const MStringView structName, const b8 hasSpanFields, const b8 isRw, const b8 isCoherent){
        const MStringView arrName = isRw
            ? (isCoherent ? MStringView("__adhd_gpu_rw_buffers_coherent") : MStringView("__adhd_gpu_rw_buffers"))
            : MStringView("__adhd_gpu_ro_buffers");
        const MStringView offsetPrefix = hasSpanFields ? MStringView("byteOffset + ") : MStringView("");
        out.append("struct ").append(structName).append("<T>\r\n{\r\n");
        if(hasSpanFields){
            out.append("    uint slot;\r\n");
            out.append("    uint count;\r\n");
            out.append("    uint byteOffset;\r\n");
            out.append("    static ").append(structName).append("<T> __fields(uint inSlot, uint inCount, uint inByteOffset = 0u) { ")
                .append(structName).append("<T> r; r.slot = inSlot; r.count = inCount; r.byteOffset = inByteOffset; return r; }\r\n");
            out.append("    static ").append(structName).append("<T> __make(__AdhdGpuViewRange inSlot, __AdhdGpuViewRange length, __AdhdGpuViewRange offset = 0u) {\r\n")
                .append("        if(inSlot.toSlot() == 0xffffffffu || !length.valid || !offset.valid) return __fields(0xffffffffu, 0u);\r\n")
                .append("        uint bytes; ").append(arrName).append("[NonUniformResourceIndex(inSlot.value)].GetDimensions(bytes);\r\n")
                .append("        return __fields(inSlot.value, bytes / sizeof(T)).__view(length, offset);\r\n    }\r\n");
            out.append("    uint size() { return count; }\r\n");
            out.append("    uint64_t byteSize() { return uint64_t(count) * sizeof(T); }\r\n");
            out.append("    bool empty() { return count == 0u; }\r\n");
        }
        else
            EmitSlotHandleMembers(out, structName, "<T>");
        if(emitSpan){
            const MStringView spanType = isRw
                ? (isCoherent ? MStringView("__AdhdGpuSpanRWCoherent") : MStringView("__AdhdGpuSpanRW"))
                : MStringView("__AdhdGpuSpanRO");
            out.append("    ").append(spanType).append("<T> __view(__AdhdGpuViewRange length, __AdhdGpuViewRange offset = 0u) {\r\n")
                .append("        if(!length.valid || !offset.valid || slot == 0xffffffffu) return ").append(spanType).append("<T>.__fields(0xffffffffu, 0u);\r\n")
                .append("        uint relativeBytes = offset.value;\r\n");
            if(hasSpanFields)
                out.append("        uint base = byteOffset; uint available = count;\r\n");
            else
                out.append("        uint base = 0u; uint bytes; ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(bytes); uint available = bytes / sizeof(T);\r\n");
            out.append("        uint first = relativeBytes / sizeof(T);\r\n")
                .append("        if(relativeBytes % sizeof(T) != 0u || relativeBytes > 0xffffffffu - base || first > available) return ")
                .append(spanType).append("<T>.__fields(0xffffffffu, 0u);\r\n")
                .append("        return ").append(spanType).append("<T>.__fields(slot, min(length.value, available - first), base + relativeBytes);\r\n    }\r\n")
                .append("    ").append(spanType).append("<T> subspan(__AdhdGpuViewRange first, __AdhdGpuViewRange length").append(hasSpanFields ? " = 0xffffffffu" : "").append(") {\r\n")
                .append("        if(!first.valid || first.value > 0xffffffffu / sizeof(T)) return ").append(spanType).append("<T>.__fields(0xffffffffu, 0u);\r\n")
                .append("        return __view(length, uint(first.value * sizeof(T)));\r\n    }\r\n");
        }
        if(hasSpanFields){
            out.append("    bool valid() { return slot != 0xFFFFFFFFu; }\r\n");
            out.append("    T loadUniform(uint i) { return ").append(arrName).append("[slot].Load<T>(").append(offsetPrefix).append("i * sizeof(T)); }\r\n");
            if(isRw)
                out.append("    void storeUniform(uint i, T value) { ").append(arrName).append("[slot].Store<T>(").append(offsetPrefix).append("i * sizeof(T), value); }\r\n");
        }
        else{
            out.append("    T loadUniform(uint i) { return __getEquivalentStructuredBuffer<T>(").append(arrName).append("[slot])[i]; }\r\n");
            if(isRw)
                out.append("    void storeUniform(uint i, T value) { __getEquivalentStructuredBuffer<T>(").append(arrName).append("[slot])[i] = value; }\r\n");
        }
        if(!hasSpanFields){
            const MStringView rawRetT = isRw ? MStringView("RWByteAddressBuffer") : MStringView("ByteAddressBuffer");
            const MStringView sbRetT = isRw ? MStringView("RWStructuredBuffer<T>") : MStringView("StructuredBuffer<T>");
            out.append("    ").append(rawRetT).append(" rawBuffer() { return ").append(arrName).append("[NonUniformResourceIndex(slot)]; }\r\n");
            out.append("    ").append(rawRetT).append(" rawBufferUniform() { return ").append(arrName).append("[slot]; }\r\n");
            out.append("    ").append(sbRetT).append(" asStructuredBuffer() { return __getEquivalentStructuredBuffer<T>(").append(arrName).append("[NonUniformResourceIndex(slot)]); }\r\n");
            out.append("    ").append(sbRetT).append(" asStructuredBufferUniform() { return __getEquivalentStructuredBuffer<T>(").append(arrName).append("[slot]); }\r\n");
        }
        if(!hasSpanFields){
            out.append("    __subscript(uint i) -> T\r\n    {\r\n");
            out.append("        get { return __getEquivalentStructuredBuffer<T>(").append(arrName).append("[NonUniformResourceIndex(slot)])[i]; }\r\n");
            if(isRw)
                out.append("        set { __getEquivalentStructuredBuffer<T>(").append(arrName).append("[NonUniformResourceIndex(slot)])[i] = newValue; }\r\n");
            out.append("    }\r\n};\r\n\r\n");
        }
        else{
            out.append("    __subscript(uint i) -> T\r\n    {\r\n");
            out.append("        get { return ").append(arrName).append("[NonUniformResourceIndex(slot)].Load<T>(").append(offsetPrefix).append("i * sizeof(T)); }\r\n");
            if(isRw)
                out.append("        set { ").append(arrName).append("[NonUniformResourceIndex(slot)].Store<T>(").append(offsetPrefix).append("i * sizeof(T), newValue); }\r\n");
            out.append("    }\r\n};\r\n\r\n");
        }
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
        EmitSlotHandleMembers(out, structName);
        out.append("    ").append(rawRetT).append(" get() { return ").append(arrName).append("[NonUniformResourceIndex(slot)]; }\r\n");
        out.append("    ").append(rawRetT).append(" getUniform() { return ").append(arrName).append("[slot]; }\r\n");
        out.append("    uint sizeBytes() { uint bytes = 0u; if(valid()) ").append(arrName).append("[NonUniformResourceIndex(slot)].GetDimensions(bytes); return bytes; }\r\n");
        out.append("    uint sizeBytesUniform() { uint bytes = 0u; if(valid()) ").append(arrName).append("[slot].GetDimensions(bytes); return bytes; }\r\n");
        if(strictRawBufferBounds){
            out.append("    [noinline] static bool __adhd_contains(uint s, uint offset, uint width) { uint size = 0u; if(s != 0xFFFFFFFFu) ").append(arrName).append("[NonUniformResourceIndex(s)].GetDimensions(size); return ::all(bool2(width <= size, offset <= size - width)); }\r\n");
            out.append("    [noinline] static bool __adhd_containsUniform(uint s, uint offset, uint width) { uint size = 0u; if(s != 0xFFFFFFFFu) ").append(arrName).append("[s].GetDimensions(size); return ::all(bool2(width <= size, offset <= size - width)); }\r\n");
        }
        else{
            out.append("    [ForceInline] static bool __adhd_contains(uint s, uint offset, uint width) { return s != 0xFFFFFFFFu; }\r\n");
            out.append("    [ForceInline] static bool __adhd_containsUniform(uint s, uint offset, uint width) { return s != 0xFFFFFFFFu; }\r\n");
        }
        for(const b8 uniform : { false, true }){
            const MStringView suffix = uniform ? "Uniform" : "";
            const MStringView containsFn = uniform ? "__adhd_containsUniform" : "__adhd_contains";
            const MStringView slot = uniform ? "[slot]" : "[NonUniformResourceIndex(slot)]";
            if(strictRawBufferBounds){
                out.append("    T load").append(suffix).append("<T>(uint byteOffset) { if(!").append(containsFn).append("(slot, byteOffset, sizeof(T))) return __default<T>(); return ")
                    .append(arrName).append(slot).append(".Load<T>(byteOffset); }\r\n");
                if(isRw){
                    out.append("    void store").append(suffix).append("<T>(uint byteOffset, T value) { if(").append(containsFn).append("(slot, byteOffset, sizeof(T))) ")
                        .append(arrName).append(slot).append(".Store<T>(byteOffset, value); }\r\n");
                }
            }
            else{
                out.append("    T load").append(suffix).append("<T>(uint byteOffset) { if(slot == 0xFFFFFFFFu) return __default<T>(); return ")
                    .append(arrName).append(slot).append(".Load<T>(byteOffset); }\r\n");
                if(isRw){
                    out.append("    void store").append(suffix).append("<T>(uint byteOffset, T value) { if(slot != 0xFFFFFFFFu) ")
                        .append(arrName).append(slot).append(".Store<T>(byteOffset, value); }\r\n");
                }
            }
            for(const MStringView lanes : { "", "2", "3", "4" }){
                const MStringView separator = lanes.empty() ? "" : "x";
                out.append("    uint").append(lanes).append(" loadU32").append(separator).append(lanes).append(suffix)
                    .append("(uint byteOffset) { return load").append(suffix).append("<uint").append(lanes).append(">(byteOffset); }\r\n");
                if(isRw){
                    out.append("    void storeU32").append(separator).append(lanes).append(suffix).append("(uint byteOffset, uint").append(lanes)
                        .append(" value) { store").append(suffix).append("<uint").append(lanes).append(">(byteOffset, value); }\r\n");
                }
            }
        }
        if(isRw){
            if(strictRawBufferBounds){
                out.append("    bool __adhd_atomicValid(uint offset, uint width) { return (offset & (width - 1u)) == 0u && __adhd_contains(slot, offset, width); }\r\n");
                out.append("    bool __adhd_atomicValidUniform(uint offset, uint width) { return (offset & (width - 1u)) == 0u && __adhd_containsUniform(slot, offset, width); }\r\n");
            }
            else{
                out.append("    bool __adhd_atomicValid(uint offset, uint width) { return (offset & (width - 1u)) == 0u && slot != 0xFFFFFFFFu; }\r\n");
                out.append("    bool __adhd_atomicValidUniform(uint offset, uint width) { return (offset & (width - 1u)) == 0u && slot != 0xFFFFFFFFu; }\r\n");
            }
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

void EmitBindlessPtrPreamble(MString& out, const b8 strictRawBufferBounds){
    const MStringView ptrAtomicGuard = strictRawBufferBounds ? MStringView("if(!offset(i).valid())") : MStringView("if(address == 0ull)");
    const auto emitPtrStruct = [&](const MStringView structName, const b8 isRw){
        const MStringView accessQual = isRw ? MStringView("Access.ReadWrite") : MStringView("Access.Read");
        out.append("struct ").append(structName).append("<T>\r\n{\r\n");
        out.append("    uint64_t address;\r\n");
        out.append("    static ").append(structName).append("<T> __make(uint64_t inAddr) { ").append(structName).append("<T> r; r.address = inAddr; return r; }\r\n");
        out.append("    bool valid() { return address != 0ull; }\r\n");
        out.append("    uint64_t raw() { return address; }\r\n");
        if(strictRawBufferBounds){
            out.append("    ").append(structName).append("<T> byteOffset(uint64_t bytes) { return __make(address != 0ull && bytes <= 0xffffffffffffffffull - address ? (address + bytes) : 0ull); }\r\n");
            out.append("    ").append(structName).append("<T> offset(uint64_t elements) { return elements <= 0xffffffffffffffffull / uint64_t(sizeof(T)) ? byteOffset(elements * uint64_t(sizeof(T))) : __make(0ull); }\r\n");
            out.append("    Ptr<T> rawPtr() { return Ptr<T>(address); }\r\n");
            out.append("    T load(uint64_t i = 0ull) { if(!offset(i).valid()) return __default<T>(); return Ptr<T, ").append(accessQual).append(", AddressSpace.Device, ScalarDataLayout>(address)[i]; }\r\n");
            if(isRw){
                out.append("    void store(uint64_t i, T value) { if(!offset(i).valid()) return; Ptr<T, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i] = value; }\r\n");
                out.append("    void store(T value) { store(0u, value); }\r\n");
            }
        }
        else{
            out.append("    ").append(structName).append("<T> byteOffset(uint64_t bytes) { return __make(address + bytes); }\r\n");
            out.append("    ").append(structName).append("<T> offset(uint64_t elements) { return __make(address + elements * uint64_t(sizeof(T))); }\r\n");
            out.append("    Ptr<T> rawPtr() { return Ptr<T>(address); }\r\n");
            out.append("    T load(uint64_t i = 0ull) { return Ptr<T, ").append(accessQual).append(", AddressSpace.Device, ScalarDataLayout>(address)[i]; }\r\n");
            if(isRw){
                out.append("    void store(uint64_t i, T value) { Ptr<T, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i] = value; }\r\n");
                out.append("    void store(T value) { store(0u, value); }\r\n");
            }
        }
        out.append("    __subscript(uint64_t i) -> T\r\n    {\r\n");
        out.append("        get { return load(i); }\r\n");
        if(isRw)
            out.append("        set { store(i, newValue); }\r\n");
        out.append("    }\r\n};\r\n\r\n");
    };
    emitPtrStruct("__AdhdGpuPtrRO", false);
    emitPtrStruct("__AdhdGpuPtrRW", true);
    out.append("extension<T> __AdhdGpuPtrRO<T>\r\n{\r\n");
    out.append("    __implicit_conversion(0)\r\n    __init(__AdhdGpuPtrRW<T> src) { address = src.address; }\r\n};\r\n\r\n");

    for(const MStringView intT : Array<MStringView, 4>{{"uint", "int", "uint64_t", "int64_t"}}){
        const MStringView bitsT = (intT == "uint64_t" || intT == "int64_t") ? MStringView("uint64_t") : MStringView("uint");
        out.append("extension __AdhdGpuPtrRW<").append(intT).append(">\r\n{\r\n");
        for(const SlangAtomicOp& op : s_AtomicOps){
            out.append("    ").append(intT).append(" ").append(op.method).append("(uint64_t i, ").append(intT).append(" value) { ").append(ptrAtomicGuard).append(" return 0; ")
                .append(intT).append(" prev = ").append(intT).append("(0); ")
                .append(op.intrinsic).append("(Ptr<").append(intT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], value, prev); return prev; }\r\n");
        }
        out.append("    ").append(intT).append(" atomicMul(uint64_t i, ").append(intT).append(" value) { ").append(ptrAtomicGuard).append(" return 0; ")
            .append(bitsT).append(" cur = Ptr<").append(bitsT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { ")
            .append(intT).append(" nextVal = ").append(intT).append("(cur) * value; ").append(bitsT).append(" prev = ").append(bitsT).append("(0); ")
            .append("InterlockedCompareExchange(Ptr<").append(bitsT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, ").append(bitsT).append("(nextVal), prev); if(prev == cur) return ").append(intT).append("(prev); cur = prev; } }\r\n");
        out.append("    ").append(intT).append(" atomicCompareExchange(uint64_t i, ").append(intT).append(" compareValue, ").append(intT).append(" newValue) { ").append(ptrAtomicGuard).append(" return 0; ")
            .append(intT).append(" prev = ").append(intT).append("(0); InterlockedCompareExchange(Ptr<")
            .append(intT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], compareValue, newValue, prev); return prev; }\r\n};\r\n\r\n");
    }
    out.append("extension __AdhdGpuPtrRW<float>\r\n{\r\n");
    for(const MStringView fMethod : Array<MStringView, 3>{{"atomicAdd", "atomicMin", "atomicMax"}}){
        const MStringView intr = (fMethod == "atomicAdd") ? MStringView("InterlockedAdd")
            : ((fMethod == "atomicMin") ? MStringView("InterlockedMin") : MStringView("InterlockedMax"));
        out.append("    float ").append(fMethod).append("(uint64_t i, float value) { ").append(ptrAtomicGuard).append(" return 0; float prev = 0.0f; ")
            .append(intr).append("(Ptr<float, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], value, prev); return prev; }\r\n");
    }
    out.append("    float atomicMul(uint64_t i, float value) { ").append(ptrAtomicGuard).append(" return 0; uint cur = Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { float nextVal = asfloat(cur) * value; uint prev = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, asuint(nextVal), prev); if(prev == cur) return asfloat(prev); cur = prev; } }\r\n");
    out.append("    float atomicExchange(uint64_t i, float value) { ").append(ptrAtomicGuard).append(" return 0; uint prev = 0u; InterlockedExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], asuint(value), prev); return asfloat(prev); }\r\n");
    out.append("    float atomicCompareExchange(uint64_t i, float compareValue, float newValue) { ").append(ptrAtomicGuard).append(" return 0; uint prev = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], asuint(compareValue), asuint(newValue), prev); return asfloat(prev); }\r\n");
    out.append("};\r\n\r\n");
    out.append("extension __AdhdGpuPtrRW<double>\r\n{\r\n");
    out.append("    double atomicAdd(uint64_t i, double value) { ").append(ptrAtomicGuard).append(" return 0; uint64_t cur = Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { double nextVal = bit_cast<double>(cur) + value; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
    out.append("    double atomicMul(uint64_t i, double value) { ").append(ptrAtomicGuard).append(" return 0; uint64_t cur = Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { double nextVal = bit_cast<double>(cur) * value; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
    out.append("    double atomicMin(uint64_t i, double value) { ").append(ptrAtomicGuard).append(" return 0; for(;;) { double cur = bit_cast<double>(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]); if(!(value < cur)) return cur; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
    out.append("    double atomicMax(uint64_t i, double value) { ").append(ptrAtomicGuard).append(" return 0; for(;;) { double cur = bit_cast<double>(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]); if(!(value > cur)) return cur; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
    out.append("    double atomicExchange(uint64_t i, double value) { ").append(ptrAtomicGuard).append(" return 0; uint64_t prev = 0ull; InterlockedExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(value), prev); return bit_cast<double>(prev); }\r\n");
    out.append("    double atomicCompareExchange(uint64_t i, double compareValue, double newValue) { ").append(ptrAtomicGuard).append(" return 0; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(compareValue), bit_cast<uint64_t>(newValue), prev); return bit_cast<double>(prev); }\r\n");
    out.append("};\r\n\r\n");
    out.append("extension __AdhdGpuPtrRW<half>\r\n{\r\n");
    const auto emitPtrHalfCasMethod = [&](const MStringView methodName, const MStringView exprBody){
        out.append("    half ").append(methodName).append("(uint64_t i, half value) { ").append(ptrAtomicGuard).append(" return 0; uint64_t byteAddr = address + i * 2ull; uint64_t wordAddr = byteAddr & ~3ull; uint shift = uint(byteAddr & 2ull) * 8u; uint mask = ~(0xffffu << shift); uint curWord = Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u]; for(;;) { half cur = half(f16tof32((curWord >> shift) & 0xffffu)); ")
            .append(exprBody)
            .append(" uint nextBits = f32tof16(float(nextVal)) & 0xffffu; uint nextWord = (curWord & mask) | (nextBits << shift); uint prevWord = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u], curWord, nextWord, prevWord); if(prevWord == curWord) return cur; curWord = prevWord; } }\r\n");
    };
    emitPtrHalfCasMethod("atomicAdd", "half nextVal = cur + value;");
    emitPtrHalfCasMethod("atomicMul", "half nextVal = cur * value;");
    emitPtrHalfCasMethod("atomicMin", "if(!(value < cur)) return cur; half nextVal = value;");
    emitPtrHalfCasMethod("atomicMax", "if(!(value > cur)) return cur; half nextVal = value;");
    emitPtrHalfCasMethod("atomicExchange", "half nextVal = value;");
    out.append("    half atomicCompareExchange(uint64_t i, half compareValue, half newValue) { ").append(ptrAtomicGuard).append(" return 0; uint64_t byteAddr = address + i * 2ull; uint64_t wordAddr = byteAddr & ~3ull; uint shift = uint(byteAddr & 2ull) * 8u; uint mask = ~(0xffffu << shift); uint cmpBits = f32tof16(float(compareValue)) & 0xffffu; uint newBits = f32tof16(float(newValue)) & 0xffffu; uint curWord = Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u]; for(;;) { uint curBits = (curWord >> shift) & 0xffffu; if(curBits != cmpBits) return half(f16tof32(curBits)); uint nextWord = (curWord & mask) | (newBits << shift); uint prevWord = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u], curWord, nextWord, prevWord); if(prevWord == curWord) return half(f16tof32(curBits)); curWord = prevWord; } }\r\n");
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
        for(const b8 uniform : { false, true }){
            const MStringView suffix = uniform ? MStringView("Uniform") : MStringView("");
            const MStringView slotExpr = uniform ? MStringView("slot") : MStringView("NonUniformResourceIndex(slot)");
            if(dimCount == 1u){
                out.append("    uint getDimensions").append(suffix).append("() { uint w = 0u; ").append(arrName).append("[").append(slotExpr).append("].GetDimensions(w); return w; }\r\n");
                if(hasMipLevelOverload)
                    out.append("    uint getDimensions").append(suffix).append("(uint mipLevel) { uint w = 0u; uint levels = 0u; ").append(arrName).append("[").append(slotExpr).append("].GetDimensions(mipLevel, w, levels); return w; }\r\n");
            }
            else if(dimCount == 2u){
                out.append("    uint2 getDimensions").append(suffix).append("() { uint w = 0u; uint h = 0u; ").append(arrName).append("[").append(slotExpr).append("].GetDimensions(w, h); return uint2(w, h); }\r\n");
                if(hasMipLevelOverload)
                    out.append("    uint2 getDimensions").append(suffix).append("(uint mipLevel) { uint w = 0u; uint h = 0u; uint levels = 0u; ").append(arrName).append("[").append(slotExpr).append("].GetDimensions(mipLevel, w, h, levels); return uint2(w, h); }\r\n");
            }
            else{
                out.append("    uint3 getDimensions").append(suffix).append("() { uint w = 0u; uint h = 0u; uint d = 0u; ").append(arrName).append("[").append(slotExpr).append("].GetDimensions(w, h, d); return uint3(w, h, d); }\r\n");
                if(hasMipLevelOverload)
                    out.append("    uint3 getDimensions").append(suffix).append("(uint mipLevel) { uint w = 0u; uint h = 0u; uint d = 0u; uint levels = 0u; ").append(arrName).append("[").append(slotExpr).append("].GetDimensions(mipLevel, w, h, d, levels); return uint3(w, h, d); }\r\n");
            }
        }
    };

    auto emitRWTexture = [&](const MStringView resTypePrefix, const MStringView arrPrefix, const MStringView structPrefix, const MStringView coordType, const u32 dimCount){
        const auto emitVariant = [&](const b8 coherent){
            MString rawResT(out.get_allocator().arena());
            rawResT.append(resTypePrefix).push_back('<');
            rawResT.append(slangT.data(), slangT.size()).push_back('>');
            MString resT(out.get_allocator().arena());
            if(coherent)
                resT.append("globallycoherent ");
            resT.append(rawResT);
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
            EmitSlotHandleMembers(out, fullStruct);
            emitGetDimensions(arrName, dimCount, false);
            out.append("    ").append(rawResT).append(" rawTextureUniform() { return ").append(arrName).append("[slot]; }\r\n");
            out.append("    ").append(slangT).append(" load(").append(coordType).append(" coord) { return ").append(arrName).append("[NonUniformResourceIndex(slot)][coord]; }\r\n");
            out.append("    ").append(slangT).append(" loadUniform(").append(coordType).append(" coord) { return ").append(arrName).append("[slot][coord]; }\r\n");
            out.append("    void store(").append(coordType).append(" coord, ").append(slangT).append(" value) { ").append(arrName).append("[NonUniformResourceIndex(slot)][coord] = value; }\r\n");
            out.append("    void storeUniform(").append(coordType).append(" coord, ").append(slangT).append(" value) { ").append(arrName).append("[slot][coord] = value; }\r\n");
            for(const b8 uniform : { false, true }){
                const MStringView suffix = uniform ? MStringView("Uniform") : MStringView("");
                const MStringView slotExpr = uniform ? MStringView("slot") : MStringView("NonUniformResourceIndex(slot)");
                if(slangT == "uint" || slangT == "int" || slangT == "uint64_t" || slangT == "int64_t"){
                    for(const SlangAtomicOp& op : s_AtomicOps){
                        out.append("    ").append(slangT).append(" ").append(op.method).append(suffix).append("(").append(coordType).append(" coord, ").append(slangT).append(" value) { ").append(slangT).append(" prev = ").append(slangT).append("(0); ")
                            .append(op.intrinsic).append("(").append(arrName).append("[").append(slotExpr).append("][coord], value, prev); return prev; }\r\n");
                    }
                    out.append("    ").append(slangT).append(" atomicCompareExchange").append(suffix).append("(").append(coordType).append(" coord, ").append(slangT).append(" compareValue, ").append(slangT).append(" newValue) { ").append(slangT).append(" prev = ").append(slangT).append("(0); InterlockedCompareExchange(")
                        .append(arrName).append("[").append(slotExpr).append("][coord], compareValue, newValue, prev); return prev; }\r\n");
                }
                else if(slangT == "float"){
                    for(const SlangAtomicOp& op : s_AtomicOps){
                        if(!op.floatTexture)
                            continue;
                        out.append("    float ").append(op.method).append(suffix).append("(").append(coordType).append(" coord, float value) { float prev = 0.0f; ")
                            .append(op.intrinsic).append("(").append(arrName).append("[").append(slotExpr).append("][coord], value, prev); return prev; }\r\n");
                    }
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
            gatherRetType = BuiltinTypeSemantics::ResolveGpuTextureGatherVectorTypeName(elemBase, {}, true);
        }
        out.append("struct ").append(structPrefix).append(entry.suffix).append("\r\n{\r\n");
        EmitSlotHandleMembers(out, structPrefix, entry.suffix);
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
        EmitSlotHandleMembers(out, "__AdhdGpuConstant_", entry.suffix);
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
        EmitSlotHandleMembers(out, "__AdhdGpuTexture2DMS_", entry.suffix);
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

class GpuParamWordEmitter final{
public:
    GpuParamWordEmitter(MString& out, const SymbolTable& symbols, const MStringView owner, const b8 spill)
        : m_out(out)
        , m_symbols(symbols)
        , m_owner(owner)
        , m_spill(spill)
        , m_path(symbols.arena())
        , m_indexOffset(symbols.arena())
    {}

    template<typename Params>
    [[nodiscard]] b8 emitIfNeeded(const Params& params, const usize byteSize, const u8 countDims){
        b8 needsWords = false;
        for(const auto& p : params){
            if(p.type && visit(*p.type, 0u, false)){
                needsWords = true;
                break;
            }
        }
        if(!needsWords)
            return false;

        if(!m_spill){
            m_out.append("struct __AdhdWords_").append(m_owner).append("{ uint words[");
            AppendUnsignedDecimal(m_out, static_cast<u32>(byteSize / sizeof(u32)));
            m_out.append("]; };\r\n[[vk::push_constant]] ConstantBuffer<__AdhdWords_").append(m_owner);
            m_out.append(", ScalarDataLayout> __adhd_words_").append(m_owner).append(";\r\n");
        }
        m_out.append("uint __adhd_bits_").append(m_owner).append("(uint offset){\r\n    uint word = ");
        if(m_spill){
            m_out.append("__adhd_gpu_ro_buffers[__adhd_spill_").append(m_owner);
            m_out.append(".__adhd_params_slot].Load(__adhd_spill_").append(m_owner).append(".__adhd_params_byteOffset + (offset & ~3u))");
        }
        else
            m_out.append("__adhd_words_").append(m_owner).append(".words[offset >> 2u]");
        m_out.append(";\r\n    return word >> ((offset & 3u) * 8u);\r\n}\r\n");
        m_out.append("void __adhd_unpack_").append(m_owner).append("<T, U>(out T field, U bits){ field = bit_cast<T>(bits); }\r\n");
        m_out.append("__AdhdParams_").append(m_owner).append(" __adhd_decode_").append(m_owner).append("(){\r\n");
        m_out.append("    __AdhdParams_").append(m_owner).append(" result;\r\n");
        usize offset = 0u;
        for(u8 axis = 0u; axis < countDims; ++axis){
            m_path.assign("__adhd_count_");
            m_path.push_back("xyz"[axis]);
            emitValue(offset, sizeof(u32));
            offset += sizeof(u32);
        }
        for(const auto& p : params){
            if(!p.type)
                continue;
            usize size = 0u;
            usize align = 1u;
            if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(size, align, *p.type, m_symbols, GpuDataLayoutKind::Scalar))
                continue;
            offset = ::AlignUp(offset, align);
            m_path.assign(p.name);
            const GpuPushConstantFieldInfo info = ClassifyGpuPushConstantField(*p.type, m_symbols);
            if(info.kind == GpuPushConstantKind::Span){
                for(const MStringView suffix : { "_slot", "_count", "_byteOffset" }){
                    m_path.resize(p.name.size());
                    m_path.append(suffix);
                    emitValue(offset, sizeof(u32));
                    offset += sizeof(u32);
                }
                continue;
            }
            if(info.kind == GpuPushConstantKind::Ptr)
                m_path.append("_addr");
            else if(info.kind == GpuPushConstantKind::OpaqueHandle)
                m_path.append("_slot");
            visit(*p.type, offset, true);
            offset += size;
        }
        m_out.append("    return result;\r\n}\r\n\r\n");
        return true;
    }

private:
    void emitWord(const usize offset){
        m_out.append("__adhd_bits_").append(m_owner).push_back('(');
        AppendUnsignedDecimal(m_out, static_cast<u32>(offset));
        m_out.push_back('u');
        m_out.append(m_indexOffset).push_back(')');
    }

    void emitValue(const usize offset, const usize size, const b8 isHalf = false){
        m_out.append(m_arrayDepth * 4u, ' ');
        if(isHalf){
            m_out.append("    result.").append(m_path).append(" = bit_cast<half2>(");
            emitWord(offset);
            m_out.append(").x;\r\n");
            return;
        }
        m_out.append("    __adhd_unpack_").append(m_owner).append("(result.").append(m_path).append(", ");
        if(size < sizeof(u32)){
            m_out.append(size == 1u ? "uint8_t(" : "uint16_t(");
            emitWord(offset);
            m_out.push_back(')');
        }
        else if(size == sizeof(u32))
            emitWord(offset);
        else{
            m_out.append("uint[");
            AppendUnsignedDecimal(m_out, static_cast<u32>(size / sizeof(u32)));
            m_out.append("](");
            for(usize i = 0u; i < size; i += sizeof(u32)){
                if(i > 0u)
                    m_out.append(", ");
                emitWord(offset + i);
            }
            m_out.push_back(')');
        }
        m_out.append(");\r\n");
    }

    b8 visit(const TypeRef& type, const usize offset, const b8 emit){
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(&type);
        const TypeRef& effective = unwrapped ? *unwrapped : type;
        const MStringView name = m_symbols.resolveBaseTypeName(effective.name);
        usize size = 0u;
        usize align = 1u;
        if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(size, align, effective, m_symbols, GpuDataLayoutKind::Scalar))
            return false;
        if(!emit && align < sizeof(u32))
            return true;

        const usize pathSize = m_path.size();
        if(name == "Array"){
            if(!emit)
                return m_spill || visit(*effective.templateArgs[0].type, offset, false);
            u64 count = 0u;
            if(!TryEvaluateGpuHandleArrayExtent(effective.templateArgs[1], m_symbols, count))
                return false;
            MString index(m_symbols.arena());
            index.push_back('i');
            AppendUnsignedDecimal(index, m_arrayDepth);
            m_out.append(++m_arrayDepth * 4u, ' ');
            if(!m_spill)
                m_out.append("[ForceUnroll] ");
            m_out.append("for(uint ").append(index).append(" = 0u; ").append(index).append(" < ");
            AppendUnsignedDecimal(m_out, static_cast<u32>(count));
            m_out.append("u; ++").append(index).append("){\r\n");
            m_path.push_back('[');
            m_path.append(index).push_back(']');
            const usize indexOffsetSize = m_indexOffset.size();
            m_indexOffset.append(" + ").append(index).append(" * ");
            AppendUnsignedDecimal(m_indexOffset, static_cast<u32>(size / count));
            m_indexOffset.push_back('u');
            visit(*effective.templateArgs[0].type, offset, true);
            m_indexOffset.resize(indexOffsetSize);
            m_path.resize(pathSize);
            m_out.append(m_arrayDepth * 4u, ' ').append("}\r\n");
            --m_arrayDepth;
        }
        else if(const ClassDecl* cls = m_symbols.findClass(name)){
            const auto& fields = cls->templateParams.empty() && !cls->orderedFields.empty() ? cls->orderedFields : cls->fields;
            usize next = offset;
            for(const FieldDecl* field : fields){
                if(!field || field->isStatic || !field->type)
                    continue;
                const TypeRef* ft = cls->templateParams.empty() ? field->type : m_symbols.substituteTypeParams(field->type, cls->templateParams, &effective);
                if(!ft)
                    continue;
                if(!emit){
                    if(visit(*ft, next, false))
                        return true;
                    continue;
                }
                usize fieldSize = 0u;
                usize fieldAlign = 1u;
                if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(fieldSize, fieldAlign, *ft, m_symbols, GpuDataLayoutKind::Scalar))
                    continue;
                next = ::AlignUp(next, fieldAlign);
                m_path.push_back('.');
                m_path.append(field->name);
                visit(*ft, next, true);
                m_path.resize(pathSize);
                next += fieldSize;
            }
        }
        else if(emit){
            if(align < sizeof(u32) && size > align){
                const BuiltinUnalignedVectorInfo* vector = FindBuiltinUnalignedVectorType(name);
                const b8 halfLanes = (vector && vector->isHalfFloat) || name == "VectorHalf";
                for(usize i = 0u; i < size / align; ++i){
                    m_path.push_back('[');
                    AppendUnsignedDecimal(m_path, static_cast<u32>(i));
                    m_path.append("u]");
                    emitValue(offset + i * align, align, halfLanes);
                    m_path.resize(pathSize);
                }
            }
            else
                emitValue(offset, size, name == "f16");
        }
        return false;
    }

private:
    MString& m_out;
    const SymbolTable& m_symbols;
    MStringView m_owner;
    b8 m_spill;
    MString m_path;
    MString m_indexOffset;
    u32 m_arrayDepth = 0u;
};

template<typename Params>
[[nodiscard]] b8 EmitPushConstantOrSpillBinding(
    MString& out,
    const MStringView ownerName,
    const MStringView pcView,
    const b8 useSpill,
    const SymbolTable& symbols,
    const Params& params,
    const usize byteSize,
    const u8 countDims
){
    if(useSpill){
        out.append("struct __AdhdSpill_").append(ownerName);
        out.append("{\r\n    uint __adhd_params_slot;\r\n    uint __adhd_params_byteOffset;\r\n};\r\n");
        out.append("[[vk::push_constant]] ConstantBuffer<__AdhdSpill_").append(ownerName);
        out.append(", ScalarDataLayout> __adhd_spill_").append(ownerName).append(";\r\n\r\n");
    }
    if(GpuParamWordEmitter(out, symbols, ownerName, useSpill).emitIfNeeded(params, byteSize, countDims))
        return true;
    if(!useSpill){
        out.append("[[vk::push_constant]] ConstantBuffer<__AdhdParams_").append(ownerName);
        out.append(", ScalarDataLayout> ").append(pcView).append(";\r\n\r\n");
    }
    return false;
}

void EmitParamsLoad(
    MString& out,
    const MStringView ownerName,
    const MStringView pcView,
    const b8 useWords
){
    out.append("    const __AdhdParams_").append(ownerName).push_back(' ');
    out.append(pcView.data(), pcView.size());
    if(useWords){
        out.append(" = __adhd_decode_").append(ownerName).append("();\r\n");
        return;
    }
    out.append(" = __adhd_gpu_ro_buffers[__adhd_spill_").append(ownerName);
    out.append(".__adhd_params_slot].Load<__AdhdParams_").append(ownerName);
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
    const MStringView currentNs,
    const MStringView targetNs,
    MString& out,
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
    const SlangTypeEmitter& typeEmitter,
    const MStringView mangledOwnerPrefix,
    const Span<const Stmt* const> stmts,
    const MStringView qualifyNamespace,
    MString& out,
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


MString SlangDeclEmitter::emitSlang(const TranslationUnit& unit, const MStringView namespacePath, CompiledSlangMetadata* const outMetadata)const{
    m_stmtEmitter.resetCounters();
    m_helpers = {};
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
    const auto typedHandleBindingSlot = [&](const __hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th) -> u32{
        if(th.kind == GpuHandleKind::Constant)
            return Core::s_DefaultBindlessHeapAbi.uniformBufferBinding;
        if(BuiltinTypeSemantics::IsGpuWritableTexture(th.kind))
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
        if(BuiltinTypeSemantics::IsGpuWritableTexture(th.kind)){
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

    if(m_unitUsesBindlessHandles){
        out.append("struct __AdhdGpuViewRange\r\n{\r\n    uint value;\r\n    bool valid;\r\n");
        for(const MStringView type : { "int8_t", "uint8_t", "int16_t", "uint16_t", "int", "uint", "int64_t", "uint64_t" }){
            out.append("    __implicit_conversion(0) __init(").append(type).append(" n) { value = uint(n); valid = ");
            if(type == "int64_t")
                out.append("n >= 0 && n <= int64_t(0xffffffffu)");
            else if(type == "uint64_t")
                out.append("n <= 0xffffffffu");
            else
                out.append(type.starts_with("u") ? "true" : "n >= 0");
            out.append("; }\r\n");
        }
        out.append("    uint toSlot() { return valid ? value : 0xffffffffu; }\r\n};\r\n\r\n");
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
            isBindingAliasedU32(storageBinding, resourceSet),
            m_strictRawBufferBounds
        );
    }
    if(handleUsages.usesPtr)
        __hidden_adhd_slang_decl_emitter::EmitBindlessPtrPreamble(out, m_strictRawBufferBounds);
    if(handleUsages.usesSampler){
        __hidden_adhd_slang_decl_emitter::AppendVkBindingDecl(out, isBindingAliasedU32(samplerBinding, samplerSet), samplerBinding, samplerSet, "SamplerState __adhd_gpu_samplers[];\r\n");
        out.append("struct __AdhdGpuSampler\r\n{\r\n");
        __hidden_adhd_slang_decl_emitter::EmitSlotHandleMembers(out, "__AdhdGpuSampler");
        out.append("};\r\n\r\n");
    }
    if(handleUsages.usesSamplerCmp){
        __hidden_adhd_slang_decl_emitter::AppendVkBindingDecl(out, isBindingAliasedU32(samplerBinding, samplerSet), samplerBinding, samplerSet, "SamplerComparisonState __adhd_gpu_cmp_samplers[];\r\n");
        out.append("struct __AdhdGpuSamplerComparison\r\n{\r\n");
        __hidden_adhd_slang_decl_emitter::EmitSlotHandleMembers(out, "__AdhdGpuSamplerComparison");
        out.append("};\r\n\r\n");
    }
    if(handleUsages.usesAccelStruct){
        __hidden_adhd_slang_decl_emitter::AppendVkBindingDecl(out, isBindingAliasedU32(accelBinding, accelSet), accelBinding, accelSet, "StructuredBuffer<uint2> __adhd_gpu_accel_struct_addresses;\r\n");
        out.append("struct __AdhdGpuAccelStruct\r\n{\r\n");
        __hidden_adhd_slang_decl_emitter::EmitSlotHandleMembers(out, "__AdhdGpuAccelStruct");
        out.append(
            "    RaytracingAccelerationStructure get() {\r\n"
            "        uint2 address = __adhd_gpu_accel_struct_addresses[slot];\r\n"
            "        return spirv_asm {\r\n"
            "            result: $$RaytracingAccelerationStructure = OpConvertUToAccelerationStructureKHR $address;\r\n"
            "        };\r\n"
            "    }\r\n"
            "    RaytracingAccelerationStructure getUniform() { return get(); }\r\n"
            "};\r\n\r\n"
        );
    }
    for(const __hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th : handleUsages.typedHandles){
        if(th.kind == GpuHandleKind::Constant)
            continue;
        const u32 b = typedHandleBindingSlot(th);
        const b8 aliased = isBindingAliasedU32(b, resourceSet);
        __hidden_adhd_slang_decl_emitter::EmitTypedTextureOrSamplerHandleDecl(out, th, m_typeEmitter, m_symbols, namespacePath, aliased, handleUsages.usesSamplerCmp);
    }

    SlangCallableRegistry callableRegistry(m_arena);
    buildCallableRegistry(unit, namespacePath, callableRegistry);
    m_exprEmitter.setCallableRegistry(&callableRegistry);

    SlangUniformityInfo uniformityInfo(m_arena);
    buildUniformityInfo(unit, callableRegistry, uniformityInfo);
    m_exprEmitter.setUniformityInfo(&uniformityInfo);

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
    const auto emitConstantHandlesOutsideNamespaces = [&](const Span<const MStringView> openNsSegs, const b8 requireEmitted, const MString* const suffix = nullptr){
        b8 emitted = false;
        for(__hidden_adhd_slang_decl_emitter::TypedGpuHandleEntry& th : handleUsages.typedHandles){
            if(th.kind != GpuHandleKind::Constant || th.emitted || (suffix && th.suffix != *suffix))
                continue;
            if(requireEmitted && !isTypeReadyForConstantHandle(isTypeReadyForConstantHandle, th.elemType, 0u))
                continue;
            if(!emitted){
                m_lineTracker.resetToGenerated(out);
                for(usize i = openNsSegs.size(); i > 0u; --i)
                    out.append("}\r\n");
                if(!openNsSegs.empty())
                    out.append("\r\n");
                emitted = true;
            }
            const b8 aliased = isBindingAliasedU32(Core::s_DefaultBindlessHeapAbi.uniformBufferBinding, resourceSet);
            __hidden_adhd_slang_decl_emitter::EmitTypedTextureOrSamplerHandleDecl(out, th, m_typeEmitter, m_symbols, namespacePath, aliased, handleUsages.usesSamplerCmp);
            th.emitted = true;
            if(suffix)
                break;
        }
        if(!emitted)
            return;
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
                emitConstantHandlesOutsideNamespaces(openNsSegs, false, &suffix);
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
    GlobalInitializerAnalysis initializers(m_arena, m_symbols, GlobalInitializerAnalysis::Slang);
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
                emitGlobalConstDecl(out, initializers, *c, 0u);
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
                emitShaderGlobalDecl(out, *sg, 0u);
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
                __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(impNs, namespacePath, out, m_arena);
            for(const MStringView regNs : regularImportedNamespaces){
                if(!regNs.empty() && regNs != impNs && regNs != namespacePath)
                    __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(impNs, regNs, out, m_arena);
            }
            if(!namespacePath.empty() || !regularImportedNamespaces.empty())
                out.append("\r\n");
        }
        else if(!impNs.empty() && !openedImportedNamespaces.empty()){
            for(const MStringView prevNs : openedImportedNamespaces)
                __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(impNs, prevNs, out, m_arena);
            out.append("\r\n");
        }

        emitImportedNamespaceDecls(impNs, Span<const MStringView>(impSegs.data(), impSegs.size()));

        for(const ClassDecl* cls : unit.classes){
            if(cls && cls->isImported && !cls->isExtern && cls->isGpuReachable && cls->isMaterialInterface && effectiveImportedNs(cls->cppNamespace) == impNs)
                emitMaterialInterfaceLoadHelper(out, *cls, impNs, namespacePath, 0u);
        }

        emitCallableDeclsForNamespace(out, callableRegistry, impNs, 0u);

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
        __hidden_adhd_slang_decl_emitter::EmitScopedUsingNamespace(namespacePath, ns, out, m_arena);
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
                emitGlobalConstDecl(out, initializers, *c, topIndent);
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
    for(usize instIdx = 0u; instIdx < unit.gpuTemplateInstantiations.size(); ++instIdx){
        const GpuTemplateInstantiation* inst = unit.gpuTemplateInstantiations[instIdx];
        if(!inst || inst->isImported || !inst->concretePipeline || !inst->templatePipeline)
            continue;
        if(unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
            continue;
        m_typeEmitter.setActiveTemplateContext(inst->templatePipeline->templateParams, inst->templateArgs);
        m_exprEmitter.setActiveCallableInstIndex(static_cast<i32>(instIdx));
        emitGpuPipelineStruct(out, *inst->concretePipeline, topIndent);
        m_exprEmitter.setActiveCallableInstIndex(-1);
        m_typeEmitter.clearActiveTemplateContext();
    }

    emitGlobalConstBucket(Span<const Stmt* const>(decls.postClassConsts.data(), decls.postClassConsts.size()));

    b8 emittedShaderGlobals = false;
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && !sg->isImported && sg->isGpuReachable){
            emitShaderGlobalDecl(out, *sg, topIndent);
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

    emitCallableDeclsForNamespace(out, callableRegistry, namespacePath, topIndent);

    m_lineTracker.resetToGenerated(out);
    m_typeEmitter.setActiveEmitNamespace({});
    for(usize i = namespaceSegments.size(); i > 0u; --i)
        out.append("}\r\n");
    if(!namespaceSegments.empty())
        out.append("\r\n");

    for(const MStringView injNs : injectedImportedNamespaces)
        emitImportedNsBlock(injNs, true);

    emitGlobalFuncSigInterfaces(out, callableRegistry, namespacePath);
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
            if(fn->isGpuKernel && fn->templateParams.empty())
                emitGpuKernel(out, *fn, namespacePath);
        }
        for(const ClassDecl* classDecl : decls.sortedClasses){
            if(classDecl && !classDecl->isImported && !classDecl->isExtern && classDecl->isGpuPipeline && classDecl->templateParams.empty())
                emitGpuPipelineEntrypoints(out, *classDecl, namespacePath);
        }
    }
    for(usize instIdx = 0u; instIdx < unit.gpuTemplateInstantiations.size(); ++instIdx){
        const GpuTemplateInstantiation* inst = unit.gpuTemplateInstantiations[instIdx];
        if(!inst || inst->isImported)
            continue;
        if(unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
            continue;
        if(inst->concreteKernel && inst->templateKernel){
            m_typeEmitter.setActiveTemplateContext(inst->templateKernel->templateParams, inst->templateArgs);
            m_exprEmitter.setActiveCallableInstIndex(static_cast<i32>(instIdx));
            emitGpuKernel(out, *inst->concreteKernel, namespacePath);
            m_exprEmitter.setActiveCallableInstIndex(-1);
            m_typeEmitter.clearActiveTemplateContext();
        }
        if(inst->concretePipeline && inst->templatePipeline){
            m_typeEmitter.setActiveTemplateContext(inst->templatePipeline->templateParams, inst->templateArgs);
            m_exprEmitter.setActiveCallableInstIndex(static_cast<i32>(instIdx));
            emitGpuPipelineEntrypoints(out, *inst->concretePipeline, namespacePath);
            m_exprEmitter.setActiveCallableInstIndex(-1);
            m_typeEmitter.clearActiveTemplateContext();
        }
    }

    __hidden_adhd_slang_decl_emitter::EmitSlangHelpers(out, m_helpers, m_strictHalfRounding);
    m_exprEmitter.setUniformityInfo(nullptr);
    m_exprEmitter.setCallableRegistry(nullptr);
    m_typeEmitter.setInjectedNamespaces({});
    m_typeEmitter.setActiveEmitNamespace({});
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void SlangDeclEmitter::emitGlobalConstDecl(MString& out, GlobalInitializerAnalysis& initializers, const Stmt& decl, const u32 indent)const{
    m_lineTracker.emitLine(out, decl.span);
    const TypeRef* effectiveType = (decl.varType && !decl.varType->isAuto) ? decl.varType : decl.inferredAutoType;
    EmitCodegenIndent(out, indent);
    if(decl.isSpecConst){
        out.append("[[vk::constant_id(");
        AppendUnsignedDecimal(out, decl.specConstId);
        out.append(")]] const ");
    }
    else{
        const b8 runtime = initializers.classify(decl) != GlobalInitializerAnalysis::Constant;
        out.append(runtime ? "static " : "static const ");
    }
    if(effectiveType)
        m_typeEmitter.emitType(out, *effectiveType);
    out.push_back(' ');
    out.append(decl.name.data(), decl.name.size());
    out.append(" = ");
    const auto initializer = m_exprEmitter.forConstantInitializer();
    if(decl.expr){
        initializer.emitExpr(out, *decl.expr);
    }
    else if(decl.isCtorInit && effectiveType){
        const MStringView baseType = m_symbols.resolveBaseTypeName(effectiveType->name);
        if(baseType == "Optional" && decl.arguments.empty()){
            out.append("none");
        }
        else if(decl.arguments.empty() && (baseType == "Array" || m_symbols.findClass(baseType))){
            m_typeEmitter.emitTypeDefaultValue(out, *effectiveType);
        }
        else if(!SlangSemantics::MapBuiltinValueType(baseType).empty()){
            initializer.emitBuiltinConstructExpr(out, baseType, decl.arguments);
        }
        else{
            m_typeEmitter.emitType(out, *effectiveType);
            out.push_back('(');
            initializer.emitArguments(out, decl.arguments, decl.resolvedConstructor, effectiveType);
            out.push_back(')');
        }
    }
    out.append(";\r\n");
}

void SlangDeclEmitter::emitShaderGlobalDecl(MString& out, const ShaderGlobalDecl& decl, const u32 indent)const{
    if(!decl.type)
        return;
    m_lineTracker.emitLine(out, decl.span);
    EmitCodegenIndent(out, indent);
    out.append("groupshared ");

    const MStringView baseName = m_symbols.resolveBaseTypeName(decl.type->name);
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
            out.append(" = (").append(slangScalar.data(), slangScalar.size()).append("(1) << ");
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

void SlangDeclEmitter::emitDefaultArrayFactories(MString& out, const ClassDecl& decl, const u8 mask, const u32 indent)const{
    const b8 aggregate = !decl.templateParams.empty();
    MString dimensions(m_arena);
    MString params(m_arena);
    MString nestedArgs(m_arena);
    for(u32 n = 1u; n <= decl.gpuArrayRank; ++n){
        MString size("N", m_arena);
        AppendUnsignedDecimal(size, n);
        dimensions.append("[").append(size).append("]");
        if(n > 1u)
            params.append(", ");
        params.append("let ").append(size).append(" : int");
        out.append("\r\n");
        EmitCodegenIndent(out, indent);
        out.append("static This").append(dimensions).append(" __adhd_default_array");
        AppendUnsignedDecimal(out, n);
        out.append("<").append(params).append(">(");
        b8 comma = false;
        if(aggregate)
            out.append("This initial");
        else
            __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(mask, false, out, comma);
        out.append("){\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("This").append(dimensions).append(" values;\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("for(int i = 0; i < ").append(size).append("; ++i) values[i] = ");
        if(n == 1u){
            if(aggregate)
                out.push_back('(');
            else if(SlangTypeEmitter::HasExplicitDefaultCtor(decl))
                out.append("This(");
            else
                out.append("This::__adhd_default(");
        }
        else{
            out.append("This::__adhd_default_array");
            AppendUnsignedDecimal(out, n - 1u);
            out.append("<").append(nestedArgs).append(">(");
        }
        comma = false;
        if(aggregate)
            out.append("initial");
        else if(SlangTypeEmitter::HasExplicitDefaultCtor(decl))
            SlangKernelSemantics::AppendArgs(mask, out, comma);
        out.append(");\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("return values;\r\n");
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        if(n > 1u)
            nestedArgs.append(", ");
        nestedArgs.append(size);
    }
}

void SlangDeclEmitter::emitFieldDefaultInits(MString& out, const ClassDecl& decl, const b8 onlyDefaulted, const u32 indent, const MStringView receiver)const{
    const auto& fields = (decl.templateParams.empty() && !decl.orderedFields.empty()) ? decl.orderedFields : decl.fields;
    for(const FieldDecl* field : fields){
        if(!field || field->isStatic || !field->type)
            continue;
        if(!field->defaultExpr && !field->hasCtorInit){
            const TypeRef* element = UnwrapArrayElementType(m_symbols, field->type);
            if(onlyDefaulted && decl.templateParams.empty() && !(element && m_symbols.findClassForTypeRef(*element) && m_symbols.isSelfDefaultedType(*element, &decl)))
                continue;
            EmitCodegenIndent(out, indent);
            out.append(receiver.data(), receiver.size());
            out.push_back('.');
            out.append(field->name.data(), field->name.size());
            out.append(" = ");
            if(decl.templateParams.empty())
                m_typeEmitter.emitTypeDefaultValue(out, *field->type);
            else{
                out.append("__adhd_defaults.");
                out.append(field->name.data(), field->name.size());
            }
            out.append(";\r\n");
            continue;
        }
        EmitCodegenIndent(out, indent);
        out.append(receiver.data(), receiver.size());
        out.push_back('.');
        out.append(field->name.data(), field->name.size());
        out.append(" = ");
        if(field->defaultExpr){
            m_exprEmitter.emitValueForType(out, *field->defaultExpr, field->type);
        }
        else{
            const MStringView baseFieldType = m_symbols.resolveBaseTypeName(field->type->name);
            if(baseFieldType == "Optional" && field->ctorArgs.empty()){
                out.append("none");
            }
            else if(field->ctorArgs.empty() && (baseFieldType == "Array" || m_symbols.findClass(baseFieldType))){
                m_typeEmitter.emitTypeDefaultValue(out, *field->type);
            }
            else if(!SlangSemantics::MapBuiltinValueType(baseFieldType).empty()){
                m_exprEmitter.emitBuiltinConstructExpr(out, baseFieldType, field->ctorArgs);
            }
            else{
                m_typeEmitter.emitTypeForAccess(out, *field->type, field->isConst ? ParamPassingMode::Const : ParamPassingMode::Mut, field->isGloballyCoherent);
                out.push_back('(');
                m_exprEmitter.emitArguments(out, field->ctorArgs, field->resolvedConstructor, field->type);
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

    u32 nextAutoLocation = 0u;
    const auto& fields = (decl.templateParams.empty() && !decl.orderedFields.empty()) ? decl.orderedFields : decl.fields;

    for(const FieldDecl* field : fields){
        if(!field || field->isStatic || !field->type)
            continue;
        if(!isCoherentVariant)
            m_lineTracker.emitLine(out, field->span);
        EmitCodegenIndent(out, indent + 1u);
        if(!isCoherentVariant && decl.isGpuStageIo && !KeywordSemantics::IsSystemValueSemantic(field->shaderSemantic)){
            out.append("[[vk::location(");
            AppendUnsignedDecimal(out, nextAutoLocation++);
            out.append(")]] ");
        }
        m_typeEmitter.emitShaderFieldOrParamQualifiers(out, field->shaderInterpolationMask);
        const ParamPassingMode::Enum fieldAccessMode = field->isConst ? ParamPassingMode::Const : ParamPassingMode::Mut;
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

    const b8 needsDefaultFactory = SlangTypeEmitter::NeedsDefaultFactory(decl, m_symbols);
    const b8 genericDefaults = SlangTypeEmitter::HasGenericFieldDefaults(decl);
    if(needsDefaultFactory || genericDefaults){
        if(!isCoherentVariant)
            m_lineTracker.resetToGenerated(out);
        if(!fields.empty())
            out.append("\r\n");
        if(genericDefaults){
            EmitCodegenIndent(out, indent + 1u);
            out.append("struct __AdhdDefaults{\r\n");
            for(const FieldDecl* field : fields){
                if(!field || field->isStatic || field->defaultExpr || field->hasCtorInit || !field->type)
                    continue;
                EmitCodegenIndent(out, indent + 2u);
                m_typeEmitter.emitType(out, *field->type);
                out.push_back(' ');
                out.append(field->name.data(), field->name.size());
                out.append(";\r\n");
            }
            EmitCodegenIndent(out, indent + 1u);
            out.append("};\r\n");
        }
    }
    if(needsDefaultFactory){
        EmitCodegenIndent(out, indent + 1u);
        out.append(genericDefaults ? "static This __adhd_default(__AdhdDefaults __adhd_defaults = {}){\r\n" : "static This __adhd_default(){\r\n");
        EmitCodegenIndent(out, indent + 2u);
        out.append("This __adhd_self;\r\n");
        emitFieldDefaultInits(out, decl, false, indent + 2u, "__adhd_self");
        EmitCodegenIndent(out, indent + 2u);
        out.append("return __adhd_self;\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");
    }

    if(decl.gpuArrayRank && SlangTypeEmitter::NeedsArrayFactory(decl, m_symbols)){
        const MethodDecl* ctor = m_symbols.findClassConstructor(decl, 0u);
        if(!ctor || ctor->isGpuReachable)
            emitDefaultArrayFactories(out, decl, SlangKernelSemantics::CallableMask(ctor), indent + 1u);
    }

    const auto shouldSkipDuplicateSubscript = [&](const MethodDecl& cand) -> b8{
        if(!cand.isOperator || cand.name != OperatorSemantics::s_SubscriptSymbol || cand.isConst)
            return false;
        for(const MethodDecl* other : decl.methods){
            if(!other || other == &cand || other->isExtern || !other->isGpuReachable || !other->isOperator || other->name != OperatorSemantics::s_SubscriptSymbol || !other->isConst)
                continue;
            if(__hidden_adhd_slang_decl_emitter::SubscriptParamsEquivalent(cand, *other, m_symbols))
                return true;
        }
        return false;
    };

    for(const MethodDecl* method : decl.methods){
        if(!method || method->isExtern || !method->isGpuReachable)
            continue;
        if(method->numericSpecialization)
            continue;
        if(isCoherentVariant && (method->isDestructor || method->isSynthesizedMaterialMethod))
            continue;
        if(shouldSkipDuplicateSubscript(*method))
            continue;
        if(!fields.empty())
            out.append("\r\n");
        emitMethodDecl(out, &decl, *method, method->hasBody, indent + 1u);
    }

    EmitCodegenIndent(out, indent);
    out.append("};\r\n\r\n");

    for(const MethodDecl* method : decl.methods){
        if(!method || !method->numericSpecialization || !method->isGpuReachable)
            continue;
        EmitCodegenIndent(out, indent);
        out.append("extension ").append(emittedName);
        m_typeEmitter.emitTypeArgList(out, method->numericSpecialization->owner.templateArgs);
        out.append("{\r\n");
        emitMethodDecl(out, &decl, *method, true, indent + 1u);
        EmitCodegenIndent(out, indent);
        out.append("};\r\n\r\n");
    }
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
    const MethodDecl* const prevMethod = m_exprEmitter.activeMethod();
    m_exprEmitter.setOwnerClass(ownerClass);
    m_exprEmitter.setActiveMethod(&method);
    m_stmtEmitter.emitCallableBody(out, method.body, indent + 1u, method.returnType);
    m_exprEmitter.setActiveMethod(prevMethod);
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
        out.append("__init(");
        b8 needComma = false;
        __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(SlangKernelSemantics::CallableMask(&method), false, out, needComma);
        if(ownerClass && SlangTypeEmitter::HasGenericFieldDefaults(*ownerClass)){
            if(needComma)
                out.append(", ");
            out.append("__AdhdDefaults __adhd_defaults");
            needComma = true;
        }
        m_typeEmitter.appendParams(out, needComma, method.params);
        out.push_back(')');
        if(!emitBody){
            out.append(";\r\n");
            m_lineTracker.resetToGenerated(out);
            return;
        }
        out.append("{\r\n");
        const MethodDecl* const prevMethod = m_exprEmitter.activeMethod();
        m_exprEmitter.setOwnerClass(ownerClass);
        m_exprEmitter.setActiveMethod(&method);
        if(ownerClass)
            emitFieldDefaultInits(out, *ownerClass, true, indent + 1u);
        m_stmtEmitter.emitStatementList(out, method.body, indent + 1u);
        m_exprEmitter.setActiveMethod(prevMethod);
        m_exprEmitter.setOwnerClass(nullptr);
        m_lineTracker.resetToGenerated(out);
        EmitCodegenIndent(out, indent);
        out.append("}\r\n");
        return;
    }

    if(method.isOperator){
        if(method.name == OperatorSemantics::s_SubscriptSymbol){
            const auto isMutableSubscript = [](const MethodDecl& m)noexcept -> b8{
                return m.returnType && m.returnType->refMode == ParamPassingMode::Mut;
            };
            const MethodDecl* getMethod = &method;
            const MethodDecl* setMethod = isMutableSubscript(method) ? &method : nullptr;
            if(ownerClass){
                for(const MethodDecl* other : ownerClass->methods){
                    if(!other || other->isExtern || !other->isGpuReachable || !other->isOperator || other->name != OperatorSemantics::s_SubscriptSymbol)
                        continue;
                    if(!__hidden_adhd_slang_decl_emitter::SubscriptParamsEquivalent(method, *other, m_symbols))
                        continue;
                    if(other->isConst && (!getMethod->isConst || other == &method))
                        getMethod = other;
                    if(isMutableSubscript(*other))
                        setMethod = other;
                }
            }
            MString methodSig(m_arena);
            m_typeEmitter.emitParamList(methodSig, getMethod->params);
            out.append("__subscript");
            out.append(methodSig.data(), methodSig.size());
            out.append(" -> ");
            if(getMethod->returnType)
                m_typeEmitter.emitType(out, *getMethod->returnType);
            else
                out.append("void");
            if(!emitBody){
                out.append(setMethod ? " { get; set; }\r\n" : " { get; }\r\n");
                m_lineTracker.resetToGenerated(out);
                return;
            }
            out.append("\r\n");
            EmitCodegenIndent(out, indent);
            out.append("{\r\n");
            if(!getMethod->isConst){
                EmitCodegenIndent(out, indent + 1u);
                out.append("[mutating]\r\n");
            }
            EmitCodegenIndent(out, indent + 1u);
            out.append("get\r\n");
            EmitCodegenIndent(out, indent + 1u);
            out.append("{\r\n");
            const MethodDecl* const prevGetMethod = m_exprEmitter.activeMethod();
            m_exprEmitter.setOwnerClass(ownerClass);
            m_exprEmitter.setActiveMethod(getMethod);
            m_stmtEmitter.emitCallableBody(out, getMethod->body, indent + 2u, getMethod->returnType);
            m_exprEmitter.setActiveMethod(prevGetMethod);
            m_exprEmitter.setOwnerClass(nullptr);
            m_lineTracker.resetToGenerated(out);
            EmitCodegenIndent(out, indent + 1u);
            out.append("}\r\n");
            if(setMethod && setMethod->hasBody){
                if(setMethod->isConst){
                    EmitCodegenIndent(out, indent + 1u);
                    out.append("[nonmutating]\r\n");
                }
                EmitCodegenIndent(out, indent + 1u);
                out.append("set(__adhd_new_value)\r\n");
                EmitCodegenIndent(out, indent + 1u);
                out.append("{\r\n");
                for(usize pi = 0u; pi < getMethod->params.size() && pi < setMethod->params.size(); ++pi){
                    const ParamDecl& gp = getMethod->params[pi];
                    const ParamDecl& sp = setMethod->params[pi];
                    if(!gp.name.empty() && !sp.name.empty() && gp.name != sp.name && sp.type){
                        EmitCodegenIndent(out, indent + 2u);
                        out.append("const ");
                        m_typeEmitter.emitType(out, *sp.type);
                        out.push_back(' ');
                        out.append(sp.name.data(), sp.name.size());
                        out.append(" = ");
                        out.append(gp.name.data(), gp.name.size());
                        out.append(";\r\n");
                    }
                }
                const MethodDecl* const prevSetMethod = m_exprEmitter.activeMethod();
                m_exprEmitter.setOwnerClass(ownerClass);
                m_exprEmitter.setActiveMethod(setMethod);
                m_stmtEmitter.setSubscriptRewriteReturnAsSet(true);
                m_stmtEmitter.emitStatementList(out, setMethod->body, indent + 2u);
                m_stmtEmitter.setSubscriptRewriteReturnAsSet(false);
                m_exprEmitter.setActiveMethod(prevSetMethod);
                m_exprEmitter.setOwnerClass(nullptr);
                m_lineTracker.resetToGenerated(out);
                EmitCodegenIndent(out, indent + 1u);
                out.append("}\r\n");
            }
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

    const SlangCallableRegistry* const callReg = m_exprEmitter.callableRegistry();
    const SlangMethodFuncInfo* const funcInfo = callReg ? callReg->findMethodFuncInfo(&method) : nullptr;
    const auto findFuncBinding = [&](const usize paramIndex)noexcept -> const SlangMethodFuncParamBinding*{
        if(!funcInfo)
            return nullptr;
        for(const SlangMethodFuncParamBinding& b : funcInfo->bindings){
            if(b.paramIndex == paramIndex)
                return &b;
        }
        return nullptr;
    };

    if(method.returnType){
        const TypeRef* result = m_symbols.unwrapTypeAlias(method.returnType);
        const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(m_symbols.resolveBaseTypeName(result->name));
        if((hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer) && !result->templateArgs.empty()
            && !GpuPartitionAnalyzer::GpuHelperReturnsMutable(method, ownerClass, m_symbols))
            m_typeEmitter.emitGpuHandleType(out, hk, ParamPassingMode::Const, result->templateArgs[0].type);
        else
            m_typeEmitter.emitType(out, *method.returnType);
    }
    else
        out.append("void");
    out.push_back(' ');
    out.append(method.name.data(), method.name.size());
    if(funcInfo && !funcInfo->bindings.empty()){
        MString extraTps(m_arena);
        for(usize bi = 0u; bi < funcInfo->bindings.size(); ++bi){
            if(bi > 0u)
                extraTps.append(", ");
            const SlangMethodFuncParamBinding& b = funcInfo->bindings[bi];
            extraTps.append(b.genericParamName.data(), b.genericParamName.size());
            extraTps.append(" : ");
            extraTps.append(b.constraintTypeText.data(), b.constraintTypeText.size());
        }
        m_typeEmitter.emitTemplateParams(out, method.templateParams, MStringView(extraTps.data(), extraTps.size()));
    }
    else{
        m_typeEmitter.emitTemplateParams(out, method.templateParams);
    }
    const b8 emitKernelSemParams = !SymbolTable::IsShaderEntrypoint(method)
        && !(ownerClass && ownerClass->isGpuPipeline && method.access == AccessSpecifier::Public)
        && method.deducedKernelSemanticMask != KernelSemanticBit::None;
    const auto appendNormalParams = [&](b8& needComma){
        if(!funcInfo || funcInfo->bindings.empty()){
            m_typeEmitter.appendParams(out, needComma, method.params);
            return;
        }
        for(usize pi = 0u; pi < method.params.size(); ++pi){
            if(needComma)
                out.append(", ");
            needComma = true;
            if(const SlangMethodFuncParamBinding* fb = findFuncBinding(pi)){
                out.append("in ");
                out.append(fb->genericParamName.data(), fb->genericParamName.size());
                if(!method.params[pi].name.empty()){
                    out.push_back(' ');
                    out.append(method.params[pi].name.data(), method.params[pi].name.size());
                }
            }
            else{
                MString plist(m_arena);
                m_typeEmitter.emitParamList(plist, Span<const ParamDecl>(&method.params[pi], 1u));
                if(plist.size() > 2u)
                    out.append(plist.data() + 1u, plist.size() - 2u);
            }
        }
    };
    if(emitKernelSemParams){
        out.push_back('(');
        b8 needComma = false;
        __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(method.deducedKernelSemanticMask, false, out, needComma);
        appendNormalParams(needComma);
        out.push_back(')');
    }
    else if(funcInfo && !funcInfo->bindings.empty()){
        out.push_back('(');
        b8 needComma = false;
        appendNormalParams(needComma);
        out.push_back(')');
    }
    else{
        m_typeEmitter.emitParamList(out, method.params);
    }
    m_typeEmitter.emitTemplateWhereClauses(out, method.templateParams);
    emitCallableBodyOrDecl(out, ownerClass, method, emitBody, ownerClass == nullptr, indent);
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

void SlangDeclEmitter::emitGpuKernel(MString& out, const MethodDecl& method, const MStringView namespacePath)const{
    HashMap<const Stmt*, MString, MetaArena> gsRemap(m_arena);
    __hidden_adhd_slang_decl_emitter::EmitHoistedGroupSharedLocals(m_typeEmitter, method.name, method.body, namespacePath, out, m_arena, gsRemap);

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
        __hidden_adhd_slang_decl_emitter::EmitPushConstantField(out, m_typeEmitter, m_symbols, p.type, p.name, namespacePath, 1u, p.mode, p.isGloballyCoherent);
    MString pcName(m_arena);
    pcName.append("__adhd_pc_");
    pcName.append(method.name.data(), method.name.size());
    const MStringView pcView(pcName.data(), pcName.size());

    out.append("};\r\n");
    const b8 useWords = __hidden_adhd_slang_decl_emitter::EmitPushConstantOrSpillBinding(out, method.name, pcView, useSpill, m_symbols, method.params, paramsByteSize, method.gpuKernelDim);

    m_lineTracker.emitLine(out, method.span);
    out.append("void __adhd_kernel_");
    out.append(method.name.data(), method.name.size());
    out.append("(uint3 __adhd_tid");
    b8 needKernelComma = true;
    __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(semMask, false, out, needKernelComma);
    if(!method.params.empty()){
        MString plist(m_arena);
        m_typeEmitter.emitParamList(plist, method.params, namespacePath);
        if(plist.size() > 2u){
            out.append(", ");
            out.append(plist.data() + 1u, plist.size() - 2u);
        }
    }
    out.append("){\r\n");
    const MethodDecl* const prevMethod = m_exprEmitter.activeMethod();
    m_exprEmitter.setActiveMethod(&method);
    m_exprEmitter.setGroupSharedRemap(gsRemap.empty() ? nullptr : &gsRemap);
    m_stmtEmitter.emitStatementList(out, method.body, 1u);
    m_exprEmitter.setGroupSharedRemap(nullptr);
    m_exprEmitter.setActiveMethod(prevMethod);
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
    out.push_back('(');
    b8 needEntryComma = false;
    __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(semMask | KernelSemanticBit::DispatchThreadId, true, out, needEntryComma);
    out.append("){\r\n");
    if(useSpill || useWords)
        __hidden_adhd_slang_decl_emitter::EmitParamsLoad(out, method.name, pcView, useWords);
    if(method.isGpuForKernel || !GpuPartitionAnalyzer::CpuRunnerUsesGroupSync(method, m_symbols, nullptr)){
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
    }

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
    SlangKernelSemantics::AppendArgs(semMask, out, needCallComma);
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
            __hidden_adhd_slang_decl_emitter::EmitHoistedGroupSharedLocals(m_typeEmitter, MStringView(ownerPrefix.data(), ownerPrefix.size()), m->body, {}, out, m_arena, methodGsRemaps.back().remap);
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
                    else if(p.mode == ParamPassingMode::Const)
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
                __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(method->deducedKernelSemanticMask, false, out, needComma);
            }
            out.append("){\r\n");
            const MethodDecl* const prevMethod = m_exprEmitter.activeMethod();
            m_exprEmitter.setOwnerClass(&pipeline);
            m_exprEmitter.setActiveMethod(method);
            const HashMap<const Stmt*, MString, MetaArena>* activeGsRemap = nullptr;
            for(const PipelineMethodGsRemap& entry : methodGsRemaps){
                if(entry.method == method && !entry.remap.empty()){
                    activeGsRemap = &entry.remap;
                    break;
                }
            }
            m_exprEmitter.setGroupSharedRemap(activeGsRemap);
            m_stmtEmitter.emitCallableBody(out, method->body, indent + 2u, method->returnType);
            m_exprEmitter.setGroupSharedRemap(nullptr);
            m_exprEmitter.setActiveMethod(prevMethod);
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
    b8 useWords = false;

    if(!mergedParams.empty()){
        m_lineTracker.resetToGenerated(out);
        out.append("struct __AdhdParams_");
        out.append(pipeline.name.data(), pipeline.name.size());
        out.append("{\r\n");
        for(const GpuPipelineMergedParam& mp : mergedParams)
            __hidden_adhd_slang_decl_emitter::EmitPushConstantField(out, m_typeEmitter, m_symbols, mp.type, mp.name, namespacePath, 1u, mp.mode, mp.isGloballyCoherent);
        out.append("};\r\n");
        useWords = __hidden_adhd_slang_decl_emitter::EmitPushConstantOrSpillBinding(out, pipeline.name, pcView, useSpill, m_symbols, mergedParams, paramsByteSize, 0u);
    }

    const MethodDecl* const patchConstMethod = GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(pipeline);

    const auto emitWrapperFn = [&](const MethodDecl& method, const b8 isPatchConstantWrapper){
        const MStringView effStage = isPatchConstantWrapper ? MStringView{} : GpuPartitionAnalyzer::EffectivePipelineStageName(method);
        const ParamDecl* sbtRecordParam = nullptr;
        if(!isPatchConstantWrapper){
            for(const ParamDecl& p : method.params){
                if(p.isShaderRecord && p.type){
                    sbtRecordParam = &p;
                    break;
                }
            }
        }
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
                effStage,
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
        MString fullEntryName(m_arena);
        if(!isPatchConstantWrapper){
            fullEntryName.reserve(pipeline.name.size() + 1u + method.name.size());
            fullEntryName.append(pipeline.name.data(), pipeline.name.size());
            fullEntryName.push_back('_');
            fullEntryName.append(method.name.data(), method.name.size());
            this->recordCompiledEntrypoint(MStringView(fullEntryName.data(), fullEntryName.size()), method.deducedShaderCapabilityMask);
        }

        MVector<ParamDecl> stageIoParams(m_arena);
        for(usize pi = 0u; pi < method.params.size(); ++pi){
            if(GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, method.params[pi], m_symbols))
                stageIoParams.push_back(method.params[pi]);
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
        const u8 threadGroupMask = !isPatchConstantWrapper && SymbolTable::StageSupportsThreadGroupSemantics(method.name)
            ? method.deducedKernelSemanticMask
            : KernelSemanticBit::None;
        if(stageIoParams.empty() && !sbtRecordParam && threadGroupMask == KernelSemanticBit::None){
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
            if(sbtRecordParam){
                if(needEntryComma)
                    out.append(", ");
                needEntryComma = true;
                out.append("uniform ");
                m_typeEmitter.emitType(out, *sbtRecordParam->type, namespacePath);
                out.push_back(' ');
                out.append(sbtRecordParam->name.data(), sbtRecordParam->name.size());
            }
            __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(threadGroupMask, true, out, needEntryComma);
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
                if(BuiltinTypeSemantics::IsSingleTargetFragmentReturnType(retBase))
                    out.append(" : SV_Target0");
            }
        }

        b8 hasPushParam = false;
        for(usize pi = 0u; pi < method.params.size(); ++pi){
            if(!method.params[pi].isShaderRecord && !GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, method.params[pi], m_symbols)){
                hasPushParam = true;
                break;
            }
        }
        out.append("{\r\n");
        if((useSpill || useWords) && hasPushParam)
            __hidden_adhd_slang_decl_emitter::EmitParamsLoad(out, pipeline.name, pcView, useWords);

        for(usize pi = 0u; pi < method.params.size(); ++pi){
            if(method.params[pi].isShaderRecord || GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, method.params[pi], m_symbols))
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
            if(p.isShaderRecord || GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(pipeline, method, pi, p, m_symbols)){
                out.append(p.name.data(), p.name.size());
            }
            else{
                out.append("__adhd_arg_");
                out.append(p.name.data(), p.name.size());
            }
        }
        SlangKernelSemantics::AppendArgs(threadGroupMask, out, needCallComma);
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

    const auto beginLoader = [&](const b8 withInstance){
        EmitCodegenIndent(out, indent);
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.append(" __adhd_material_load_");
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.push_back('(');
        out.append(matCtxName.data(), matCtxName.size());
        out.append(" material");
        if(withInstance){
            out.append(", ");
            out.append(instDataName.data(), instDataName.size());
            out.append(" instance");
        }
        out.append(")\r\n");
        EmitCodegenIndent(out, indent);
        out.append("{\r\n");
    };
    const auto endLoader = [&](){
        EmitCodegenIndent(out, indent);
        out.append("}\r\n\r\n");
    };
    beginLoader(extracted.hasMutableBlocks);
    emitLoadBody(extracted.hasMutableBlocks);
    endLoader();
    if(extracted.hasMutableBlocks && loadInstFn && loadInstFn->isGpuReachable){
        const MString qualLoadInst = qualifyDeclName(effectiveDeclNs(loadInstFn), loadInstFn->name);
        beginLoader(false);
        EmitCodegenIndent(out, indent + 1u);
        out.append("return __adhd_material_load_");
        out.append(interfaceClass.name.data(), interfaceClass.name.size());
        out.append("(material, ");
        out.append(qualLoadInst.data(), qualLoadInst.size());
        out.append("(material));\r\n");
        endLoader();
    }
}

void SlangDeclEmitter::emitDispatchInterfaceHelpers(MString& out, const TranslationUnit& unit, const MStringView namespacePath)const{
    struct DispatchSite{
        const InterfaceDecl* iface = nullptr;
        const MethodDecl* method = nullptr;
        DispatchInterfaceStatefulMode::Enum statefulMode = DispatchInterfaceStatefulMode::Stateless;
    };
    MVector<DispatchSite> sites(m_arena);
    const auto recordSite = [&](const InterfaceDecl* const iface, const MethodDecl* const method, const DispatchInterfaceStatefulMode::Enum statefulMode){
        if(!iface || !method)
            return;
        for(const DispatchSite& existing : sites){
            if(existing.iface == iface && existing.method == method && existing.statefulMode == statefulMode)
                return;
        }
        sites.push_back(DispatchSite{ iface, method, statefulMode });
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
            recordSite(expr.resolvedDispatchInterface, expr.resolvedCallee, SlangTypeEmitter::ResolveDispatchInterfaceStatefulMode(expr, m_symbols));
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
        const MString helperName = SlangTypeEmitter::FormatDispatchInterfaceHelperName(m_arena, iface, method, m_symbols, site.statefulMode);

        if(isVoidReturn)
            out.append("void ");
        else{
            m_typeEmitter.emitType(out, *method.returnType, namespacePath, true);
            out.push_back(' ');
        }
        out.append(helperName.data(), helperName.size());
        out.append("(uint __dispatchId");
        if(site.statefulMode == DispatchInterfaceStatefulMode::ReadOnlyRaw)
            out.append(", in __AdhdGpuRawBuffer __stateBuf, uint __byteOffset");
        else if(site.statefulMode == DispatchInterfaceStatefulMode::ReadWriteRawConst)
            out.append(", in __AdhdGpuRWRawBuffer __stateBuf, uint __byteOffset");
        else if(site.statefulMode == DispatchInterfaceStatefulMode::ReadWriteRawMut)
            out.append(", inout __AdhdGpuRWRawBuffer __stateBuf, uint __byteOffset");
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
            else if(p.mode == ParamPassingMode::Const)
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
            b8 hasNonStaticFields = false;
            for(const FieldDecl* f : implCls.fields){
                if(f && !f->isStatic){
                    hasNonStaticFields = true;
                    break;
                }
            }
            const auto appendQualImplName = [&](){
                if(!implNs.empty()){
                    out.append(implNs.data(), implNs.size());
                    out.append("::");
                }
                out.append(implCls.name.data(), implCls.name.size());
            };
            out.append("    case ");
            AppendUnsignedDecimal(out, entry.dispatchId);
            out.append("u:{\r\n        ");
            appendQualImplName();
            out.append(" __impl = ");
            if(site.statefulMode != DispatchInterfaceStatefulMode::Stateless && hasNonStaticFields){
                out.append("__stateBuf.load<");
                appendQualImplName();
                out.append(">(__byteOffset);\r\n        ");
            }
            else if(SlangTypeEmitter::HasExplicitDefaultCtor(implCls)){
                appendQualImplName();
                out.append("();\r\n        ");
            }
            else if(SlangTypeEmitter::NeedsDefaultFactory(implCls, m_symbols)){
                appendQualImplName();
                out.append("::__adhd_default();\r\n        ");
            }
            else{
                out.append("{};\r\n        ");
            }
            const b8 writeBack = (site.statefulMode == DispatchInterfaceStatefulMode::ReadWriteRawMut && !method.isConst && hasNonStaticFields);
            if(writeBack){
                if(!isVoidReturn){
                    m_typeEmitter.emitType(out, *method.returnType, namespacePath, true);
                    out.append(" __adhd_ret = __impl.");
                    out.append(method.name.data(), method.name.size());
                    appendForwardedArgs();
                    out.append(";\r\n        __stateBuf.store<");
                    appendQualImplName();
                    out.append(">(__byteOffset, __impl);\r\n        return __adhd_ret;\r\n");
                }
                else{
                    out.append("__impl.");
                    out.append(method.name.data(), method.name.size());
                    appendForwardedArgs();
                    out.append(";\r\n        __stateBuf.store<");
                    appendQualImplName();
                    out.append(">(__byteOffset, __impl);\r\n        break;\r\n");
                }
            }
            else{
                if(!isVoidReturn)
                    out.append("return ");
                out.append("__impl.");
                out.append(method.name.data(), method.name.size());
                appendForwardedArgs();
                out.append(";\r\n");
                if(isVoidReturn)
                    out.append("        break;\r\n");
            }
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

void SlangDeclEmitter::buildCallableRegistry(
    const TranslationUnit& unit,
    const MStringView namespacePath,
    SlangCallableRegistry& outRegistry
)const{
    const auto effectiveDeclNs = [&](const auto* const decl)noexcept -> MStringView{
        if(!decl)
            return namespacePath;
        return decl->cppNamespace.empty() ? namespacePath : decl->cppNamespace;
    };

    const auto typeRefUsesTemplateParamName = [](const auto& selfType, const TypeRef* const tr, const MStringView tpName, const u32 depth)noexcept -> b8{
        if(!tr || depth > 16u)
            return false;
        if(tr->name == tpName)
            return true;
        if(tr->isFuncType){
            if(tr->funcReturnType && selfType(selfType, tr->funcReturnType, tpName, depth + 1u))
                return true;
            for(const FuncParamType& fp : tr->funcParams){
                if(fp.type && selfType(selfType, fp.type, tpName, depth + 1u))
                    return true;
            }
        }
        for(const TypeArg& ta : tr->templateArgs){
            if(ta.type && selfType(selfType, ta.type, tpName, depth + 1u))
                return true;
            if(ta.constantExpr){
                const auto exprUsesTp = [](const auto& selfExpr, const Expr* const e, const MStringView name)noexcept -> b8{
                    if(!e)
                        return false;
                    if(e->kind == ExprKind::Identifier && e->text == name)
                        return true;
                    if(e->lhs && selfExpr(selfExpr, e->lhs, name))
                        return true;
                    if(e->rhs && selfExpr(selfExpr, e->rhs, name))
                        return true;
                    for(const Expr* const a : e->arguments){
                        if(a && selfExpr(selfExpr, a, name))
                            return true;
                    }
                    return false;
                };
                if(exprUsesTp(exprUsesTp, ta.constantExpr, tpName))
                    return true;
            }
        }
        return false;
    };

    const auto appendConformedInterfaceUnique = [&](MVector<SlangCallableConformedInterface>& dst, const MStringView ifaceText){
        for(const SlangCallableConformedInterface& existing : dst){
            if(MStringView(existing.interfaceTypeText.data(), existing.interfaceTypeText.size()) == ifaceText)
                return;
        }
        SlangCallableConformedInterface& added = dst.emplace_back(m_arena);
        added.interfaceTypeText.assign(ifaceText.data(), ifaceText.size());
    };

    const auto registerFuncSig = [&](
        const TypeRef* const returnType,
        const Span<const ParamDecl> params,
        const Span<const TemplateParamDecl> ownerTps,
        const Span<const TemplateParamDecl> instTps,
        const Span<const TypeArg> instArgs,
        MString& outInterfaceText,
        usize* const outSigIdx = nullptr
    ) -> void{
        MVector<TemplateParamDecl> refTps(m_arena);
        if(instTps.empty()){
            for(const TemplateParamDecl& tp : ownerTps){
                b8 used = returnType && typeRefUsesTemplateParamName(typeRefUsesTemplateParamName, returnType, tp.name, 0u);
                if(!used){
                    for(const ParamDecl& p : params){
                        if(p.type && typeRefUsesTemplateParamName(typeRefUsesTemplateParamName, p.type, tp.name, 0u)){
                            used = true;
                            break;
                        }
                    }
                }
                if(used)
                    refTps.push_back(tp);
            }
        }

        const MStringView prevNs = m_typeEmitter.activeEmitNamespace();
        m_typeEmitter.setActiveEmitNamespace({});
        if(!instTps.empty())
            m_typeEmitter.setActiveTemplateContext(instTps, instArgs);

        MVector<ParamDecl> normParams(m_arena);
        normParams.reserve(params.size());
        for(const ParamDecl& p : params){
            ParamDecl np = p;
            if(np.mode == ParamPassingMode::None)
                np.mode = ParamPassingMode::Const;
            np.name = {};
            np.shaderSemantic = {};
            normParams.push_back(np);
        }

        MString key(m_arena);
        m_typeEmitter.emitTemplateParams(key, Span<const TemplateParamDecl>(refTps.data(), refTps.size()), {}, namespacePath, true);
        key.push_back('|');
        if(returnType)
            m_typeEmitter.emitType(key, *returnType, namespacePath, true);
        else
            key.append("void");
        m_typeEmitter.emitParamList(key, Span<const ParamDecl>(normParams.data(), normParams.size()), namespacePath, true);

        if(!instTps.empty())
            m_typeEmitter.clearActiveTemplateContext();
        m_typeEmitter.setActiveEmitNamespace(prevNs);

        usize matchedIdx = 0u;
        b8 found = false;
        for(usize si = 0u; si < outRegistry.funcSigs.size(); ++si){
            const SlangFuncSigEntry& existing = outRegistry.funcSigs[si];
            if(MStringView(existing.key.data(), existing.key.size()) == MStringView(key.data(), key.size())){
                matchedIdx = si;
                found = true;
                break;
            }
        }
        if(!found){
            matchedIdx = outRegistry.funcSigs.size();
            SlangFuncSigEntry& created = outRegistry.funcSigs.emplace_back(m_arena);
            created.name.append("__AdhdFunc_");
            AppendUnsignedDecimal(created.name, static_cast<u32>(matchedIdx));
            created.returnType = returnType;
            created.params.reserve(normParams.size());
            for(usize pi = 0u; pi < normParams.size(); ++pi){
                ParamDecl cp = normParams[pi];
                MString pName(m_arena);
                pName.append("__adhd_p");
                AppendUnsignedDecimal(pName, static_cast<u32>(pi));
                cp.name = InternArenaString(m_arena, MStringView(pName.data(), pName.size()));
                created.params.push_back(cp);
            }
            created.genericParams = refTps;
            created.instTemplateParams = instTps;
            created.instTemplateArgs = instArgs;
            created.key = key;
        }

        const SlangFuncSigEntry& matched = outRegistry.funcSigs[matchedIdx];
        outInterfaceText.clear();
        outInterfaceText.append(matched.name.data(), matched.name.size());
        if(!matched.genericParams.empty()){
            outInterfaceText.push_back('<');
            for(usize ti = 0u; ti < matched.genericParams.size(); ++ti){
                if(ti > 0u) outInterfaceText.append(", ");
                const MStringView tname = matched.genericParams[ti].name;
                outInterfaceText.append(tname.data(), tname.size());
            }
            outInterfaceText.push_back('>');
        }
        if(outSigIdx)
            *outSigIdx = matchedIdx;
    };

    const auto registerMethodFuncParams = [&](
        const Span<const TemplateParamDecl> ownerContainerTps,
        const ClassDecl* const ownerCls,
        const MethodDecl& m
    ){
        if(m.isExtern || !m.isGpuReachable || SymbolTable::IsShaderEntrypoint(m))
            return;
        if(ownerCls && ownerCls->isGpuPipeline && (m.access == AccessSpecifier::Public || GpuPartitionAnalyzer::FindGpuPipelinePatchConstantMethod(*ownerCls) == &m))
            return;
        MVector<TemplateParamDecl> ownerTps(m_arena);
        for(const TemplateParamDecl& tp : ownerContainerTps)
            ownerTps.push_back(tp);
        for(const TemplateParamDecl& tp : m.templateParams)
            ownerTps.push_back(tp);

        SlangMethodFuncInfo* methodInfo = nullptr;
        for(usize pi = 0u; pi < m.params.size(); ++pi){
            const ParamDecl& p = m.params[pi];
            const TypeRef* unw = p.type ? m_symbols.unwrapTypeAlias(p.type) : nullptr;
            if(!unw || !unw->isFuncType)
                continue;
            if(!methodInfo){
                methodInfo = &outRegistry.methodFuncInfos.emplace_back(m_arena);
                methodInfo->method = &m;
            }
            MVector<ParamDecl> sigParams(m_arena);
            sigParams.reserve(unw->funcParams.size());
            for(const FuncParamType& fp : unw->funcParams){
                ParamDecl sp;
                sp.mode = (fp.mode == ParamPassingMode::None) ? ParamPassingMode::Const : fp.mode;
                sp.type = fp.type;
                sigParams.push_back(sp);
            }
            MString ifaceText(m_arena);
            usize sigIdx = 0u;
            registerFuncSig(
                unw->funcReturnType,
                Span<const ParamDecl>(sigParams.data(), sigParams.size()),
                Span<const TemplateParamDecl>(ownerTps.data(), ownerTps.size()),
                {},
                {},
                ifaceText,
                &sigIdx
            );
            SlangMethodFuncParamBinding& binding = methodInfo->bindings.emplace_back(m_arena);
            binding.paramIndex = pi;
            binding.genericParamName.append("__AdhdF");
            AppendUnsignedDecimal(binding.genericParamName, static_cast<u32>(pi));
            binding.constraintTypeText = ifaceText;
            binding.funcSigIndex = sigIdx;
        }
    };

    for(const InterfaceDecl* iface : unit.interfaces){
        if(!iface || !iface->isGpuReachable || iface->isExtern)
            continue;
        for(const MethodDecl* m : iface->methods){
            if(m) registerMethodFuncParams(iface->templateParams, nullptr, *m);
        }
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable || cls->isExtern || cls->isGpuPipeline)
            continue;
        for(const MethodDecl* m : cls->methods){
            if(m) registerMethodFuncParams(cls->templateParams, cls, *m);
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn) registerMethodFuncParams({}, nullptr, *fn);
    }

    struct CallableCollector{
        MetaArena& arena;
        const SymbolTable& symbols;
        const SlangTypeEmitter& typeEmitter;
        SlangCallableRegistry& outRegistry;
        decltype(effectiveDeclNs)& getEffectiveDeclNs;
        decltype(appendConformedInterfaceUnique)& appendIface;
        decltype(registerFuncSig)& regFuncSig;

        void collectExpr(
            const Expr& expr,
            const ClassDecl* const ownerCls,
            const MStringView curNs,
            const Span<const TemplateParamDecl> ownerTps,
            const i32 instIdx,
            const Span<const TemplateParamDecl> instTps,
            const Span<const TypeArg> instArgs,
            const b8 conformancePass
        )const{
            if(!conformancePass){
                if(expr.kind == ExprKind::Lambda){
                    if(!outRegistry.findLambda(&expr, instIdx)){
                        SlangLambdaFunctorEntry& lam = outRegistry.lambdas.emplace_back(arena);
                        lam.expr = &expr;
                        lam.instIndex = instIdx;
                        lam.ownerClass = ownerCls;
                        lam.name.append("__AdhdLambda_");
                        AppendUnsignedDecimal(lam.name, static_cast<u32>(outRegistry.lambdas.size() - 1u));
                        lam.declNamespace.assign(curNs.data(), curNs.size());
                        for(const TemplateParamDecl& tp : ownerTps)
                            lam.ownerTemplateParams.push_back(tp);
                        lam.instTemplateParams = instTps;
                        lam.instTemplateArgs = instArgs;

                        MString ifaceText(arena);
                        regFuncSig(
                            expr.lambdaReturnType,
                            Span<const ParamDecl>(expr.lambdaParams.data(), expr.lambdaParams.size()),
                            ownerTps,
                            instTps,
                            instArgs,
                            ifaceText
                        );
                        appendIface(lam.conformedInterfaces, MStringView(ifaceText.data(), ifaceText.size()));
                    }
                }
                else if(expr.kind == ExprKind::Identifier && expr.resolvedCallee){
                    const MethodDecl* const targetFn = expr.resolvedCallee;
                    if(!outRegistry.findFreeFnWrapper(targetFn)){
                        const MStringView fnNs = getEffectiveDeclNs(targetFn);
                        SlangFreeFnWrapperEntry& fw = outRegistry.freeFnWrappers.emplace_back(arena);
                        fw.fn = targetFn;
                        fw.name.append("__AdhdFnWrap_");
                        AppendUnsignedDecimal(fw.name, static_cast<u32>(outRegistry.freeFnWrappers.size() - 1u));
                        fw.declNamespace.assign(curNs.data(), curNs.size());
                        fw.calleeNamespace.assign(fnNs.data(), fnNs.size());

                        MString ifaceText(arena);
                        regFuncSig(
                            targetFn->returnType,
                            targetFn->params,
                            {},
                            {},
                            {},
                            ifaceText
                        );
                        appendIface(fw.conformedInterfaces, MStringView(ifaceText.data(), ifaceText.size()));
                    }
                }
            }
            else if(expr.kind == ExprKind::Call && expr.resolvedCallee){
                if(const SlangMethodFuncInfo* calleeInfo = outRegistry.findMethodFuncInfo(expr.resolvedCallee)){
                    const MethodDecl& targetCallee = *expr.resolvedCallee;
                    MVector<TemplateParamDecl> calleeTps(arena);
                    MVector<TypeArg> calleeArgs(arena);
                    if(targetCallee.declaringClass && !targetCallee.declaringClass->templateParams.empty() && expr.lhs){
                        const Span<const TemplateParamDecl> clsTps = targetCallee.declaringClass->templateParams;
                        if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs && expr.lhs->lhs->cachedTypeRef){
                            const TypeRef* recvRaw = expr.lhs->lhs->cachedTypeRef;
                            if(!instTps.empty()){
                                if(const TypeRef* subRecv = symbols.substituteTypeParams(*recvRaw, instTps, instArgs))
                                    recvRaw = subRecv;
                            }
                            const TypeRef* recvUnw = symbols.unwrapTypeAlias(recvRaw);
                            const TypeRef* recvEff = recvUnw ? recvUnw : recvRaw;
                            if(recvEff){
                                for(usize ti = 0u; ti < clsTps.size() && ti < recvEff->templateArgs.size(); ++ti){
                                    calleeTps.push_back(clsTps[ti]);
                                    calleeArgs.push_back(recvEff->templateArgs[ti]);
                                }
                            }
                        }
                        else if(expr.lhs->kind == ExprKind::ScopeAccess && !expr.lhs->callTemplateArgs.empty()){
                            for(usize ti = 0u; ti < clsTps.size() && ti < expr.lhs->callTemplateArgs.size(); ++ti){
                                calleeTps.push_back(clsTps[ti]);
                                calleeArgs.push_back(expr.lhs->callTemplateArgs[ti]);
                            }
                        }
                    }
                    const Span<const TypeArg> callTargs = !expr.callTemplateArgs.empty() ? expr.callTemplateArgs : expr.deducedTemplateArgs;
                    for(usize ti = 0u; ti < targetCallee.templateParams.size() && ti < callTargs.size(); ++ti){
                        calleeTps.push_back(targetCallee.templateParams[ti]);
                        calleeArgs.push_back(callTargs[ti]);
                    }

                    for(const SlangMethodFuncParamBinding& binding : calleeInfo->bindings){
                        if(binding.paramIndex >= expr.arguments.size() || !expr.arguments[binding.paramIndex]
                            || binding.funcSigIndex >= outRegistry.funcSigs.size()){
                            continue;
                        }
                        const SlangFuncSigEntry& sig = outRegistry.funcSigs[binding.funcSigIndex];
                        MString concreteIfaceText(arena);
                        concreteIfaceText.append(sig.name.data(), sig.name.size());
                        if(!sig.genericParams.empty()){
                            const MStringView prevNs = typeEmitter.activeEmitNamespace();
                            typeEmitter.setActiveEmitNamespace(curNs);
                            if(!instTps.empty())
                                typeEmitter.setActiveTemplateContext(instTps, instArgs);
                            concreteIfaceText.push_back('<');
                            for(usize gi = 0u; gi < sig.genericParams.size(); ++gi){
                                if(gi > 0u)
                                    concreteIfaceText.append(", ");
                                const TemplateParamDecl& gp = sig.genericParams[gi];
                                const TypeArg* matchedArg = nullptr;
                                for(usize ci = 0u; ci < calleeTps.size() && ci < calleeArgs.size(); ++ci){
                                    if(calleeTps[ci].name == gp.name){
                                        matchedArg = &calleeArgs[ci];
                                        break;
                                    }
                                }
                                if(matchedArg)
                                    typeEmitter.emitTypeArg(concreteIfaceText, *matchedArg);
                                else
                                    concreteIfaceText.append(gp.name.data(), gp.name.size());
                            }
                            concreteIfaceText.push_back('>');
                            if(!instTps.empty())
                                typeEmitter.clearActiveTemplateContext();
                            typeEmitter.setActiveEmitNamespace(prevNs);
                        }

                        const Expr* resolvedArg = expr.arguments[binding.paramIndex];
                        MVector<const Stmt*> visitedDecls(arena);
                        while(resolvedArg
                            && resolvedArg->kind == ExprKind::Identifier
                            && resolvedArg->resolvedLocalDecl
                            && resolvedArg->resolvedLocalDecl->expr){
                            b8 alreadyVisited = false;
                            for(const Stmt* const seen : visitedDecls){
                                if(seen == resolvedArg->resolvedLocalDecl){
                                    alreadyVisited = true;
                                    break;
                                }
                            }
                            if(alreadyVisited)
                                break;
                            visitedDecls.push_back(resolvedArg->resolvedLocalDecl);
                            resolvedArg = resolvedArg->resolvedLocalDecl->expr;
                        }

                        if(resolvedArg && resolvedArg->kind == ExprKind::Lambda){
                            SlangLambdaFunctorEntry* matchedLam = nullptr;
                            for(SlangLambdaFunctorEntry& lam : outRegistry.lambdas){
                                if(lam.expr == resolvedArg && lam.instIndex == instIdx){
                                    matchedLam = &lam;
                                    break;
                                }
                            }
                            if(!matchedLam && instIdx != -1){
                                for(SlangLambdaFunctorEntry& lam : outRegistry.lambdas){
                                    if(lam.expr == resolvedArg && lam.instIndex == -1){
                                        matchedLam = &lam;
                                        break;
                                    }
                                }
                            }
                            if(matchedLam)
                                appendIface(matchedLam->conformedInterfaces, MStringView(concreteIfaceText.data(), concreteIfaceText.size()));
                        }
                        else if(resolvedArg && resolvedArg->kind == ExprKind::Identifier && resolvedArg->resolvedCallee){
                            for(SlangFreeFnWrapperEntry& fw : outRegistry.freeFnWrappers){
                                if(fw.fn == resolvedArg->resolvedCallee){
                                    appendIface(fw.conformedInterfaces, MStringView(concreteIfaceText.data(), concreteIfaceText.size()));
                                    break;
                                }
                            }
                        }
                    }
                }
            }
            if(expr.kind == ExprKind::Lambda){
                for(const Stmt* s : expr.lambdaBody){
                    if(s){
                        const Stmt* arr[1] = { s };
                        collectStmts(Span<const Stmt* const>(arr, 1u), ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                    }
                }
            }
            if(expr.lhs)
                collectExpr(*expr.lhs, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
            if(expr.rhs)
                collectExpr(*expr.rhs, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
            for(const Expr* a : expr.arguments){
                if(a)
                    collectExpr(*a, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
            }
        }

        void collectStmts(
            const Span<const Stmt* const> stmts,
            const ClassDecl* const ownerCls,
            const MStringView curNs,
            const Span<const TemplateParamDecl> ownerTps,
            const i32 instIdx,
            const Span<const TemplateParamDecl> instTps,
            const Span<const TypeArg> instArgs,
            const b8 conformancePass
        )const{
            for(const Stmt* s : stmts){
                if(!s) continue;
                if(s->initStmt){
                    const Stmt* arr[1] = { s->initStmt };
                    collectStmts(Span<const Stmt* const>(arr, 1u), ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                }
                if(s->condition) collectExpr(*s->condition, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                if(s->stepExpr) collectExpr(*s->stepExpr, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                if(s->expr) collectExpr(*s->expr, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                for(const Expr* a : s->arguments){
                    if(a) collectExpr(*a, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                }
                if(!s->statements.empty())
                    collectStmts(s->statements, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                if(!s->elseStatements.empty())
                    collectStmts(s->elseStatements, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                for(const SwitchCase& sc : s->switchCases){
                    if(sc.matchExpr) collectExpr(*sc.matchExpr, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                    if(!sc.statements.empty())
                        collectStmts(sc.statements, ownerCls, curNs, ownerTps, instIdx, instTps, instArgs, conformancePass);
                }
            }
        }
    };

    const CallableCollector collector{
        m_arena,
        m_symbols,
        m_typeEmitter,
        outRegistry,
        effectiveDeclNs,
        appendConformedInterfaceUnique,
        registerFuncSig
    };

    const auto traverseAllCallableRoots = [&](const b8 conformancePass){
        for(const ClassDecl* cls : unit.classes){
            if(!cls || !cls->isGpuReachable || (cls->isExtern && !cls->isSlangStruct) || cls->isMaterialPatch())
                continue;
            if(cls->isGpuPipeline && !cls->templateParams.empty())
                continue;
            const MStringView clsNs = effectiveDeclNs(cls);
            for(const FieldDecl* f : cls->fields){
                if(f && f->defaultExpr)
                    collector.collectExpr(*f->defaultExpr, cls, clsNs, cls->templateParams, -1, {}, {}, conformancePass);
                if(f){
                    for(const Expr* a : f->ctorArgs){
                        if(a) collector.collectExpr(*a, cls, clsNs, cls->templateParams, -1, {}, {}, conformancePass);
                    }
                }
            }
            for(const MethodDecl* m : cls->methods){
                if(!m || !m->isGpuReachable || m->isExtern || !m->hasBody || m->isSynthesizedMaterialMethod)
                    continue;
                MVector<TemplateParamDecl> combinedTps(m_arena);
                for(const TemplateParamDecl& tp : cls->templateParams) combinedTps.push_back(tp);
                for(const TemplateParamDecl& tp : m->templateParams) combinedTps.push_back(tp);
                collector.collectStmts(m->body, cls, clsNs, Span<const TemplateParamDecl>(combinedTps.data(), combinedTps.size()), -1, {}, {}, conformancePass);
            }
        }
        for(const MethodDecl* fn : unit.freeFunctions){
            if(!fn || !fn->isGpuReachable || fn->isExtern || !fn->hasBody)
                continue;
            if(fn->isGpuKernel && !fn->templateParams.empty())
                continue;
            const MStringView fnNs = effectiveDeclNs(fn);
            collector.collectStmts(fn->body, nullptr, fnNs, fn->templateParams, -1, {}, {}, conformancePass);
        }
        for(usize ii = 0u; ii < unit.gpuTemplateInstantiations.size(); ++ii){
            const GpuTemplateInstantiation* inst = unit.gpuTemplateInstantiations[ii];
            if(!inst || inst->isImported)
                continue;
            if(unit.emitOnlyProgrammaticGpuEntrypoints && !inst->isProgrammatic)
                continue;
            if(inst->concreteKernel && inst->templateKernel && inst->concreteKernel->hasBody){
                collector.collectStmts(
                    inst->concreteKernel->body,
                    nullptr,
                    namespacePath,
                    {},
                    static_cast<i32>(ii),
                    inst->templateKernel->templateParams,
                    inst->templateArgs,
                    conformancePass
                );
            }
            if(inst->concretePipeline && inst->templatePipeline){
                for(const MethodDecl* cm : inst->concretePipeline->methods){
                    if(cm && cm->hasBody){
                        collector.collectStmts(
                            cm->body,
                            inst->concretePipeline,
                            namespacePath,
                            {},
                            static_cast<i32>(ii),
                            inst->templatePipeline->templateParams,
                            inst->templateArgs,
                            conformancePass
                        );
                    }
                }
            }
        }
    };

    traverseAllCallableRoots(false);
    traverseAllCallableRoots(true);
}

void SlangDeclEmitter::emitGlobalFuncSigInterfaces(
    MString& out,
    const SlangCallableRegistry& registry,
    const MStringView rootNamespacePath
)const{
    if(registry.funcSigs.empty())
        return;
    const MStringView prevNs = m_typeEmitter.activeEmitNamespace();
    m_typeEmitter.setActiveEmitNamespace({});
    m_lineTracker.resetToGenerated(out);

    for(const SlangFuncSigEntry& sig : registry.funcSigs){
        if(!sig.instTemplateParams.empty())
            m_typeEmitter.setActiveTemplateContext(sig.instTemplateParams, sig.instTemplateArgs);
        out.append("interface ");
        out.append(sig.name.data(), sig.name.size());
        m_typeEmitter.emitTemplateParams(out, Span<const TemplateParamDecl>(sig.genericParams.data(), sig.genericParams.size()), {}, rootNamespacePath, true);
        out.append("\r\n{\r\n    ");
        if(sig.returnType)
            m_typeEmitter.emitType(out, *sig.returnType, rootNamespacePath, true);
        else
            out.append("void");
        out.append(" __call");
        m_typeEmitter.emitParamList(out, Span<const ParamDecl>(sig.params.data(), sig.params.size()), rootNamespacePath, true);
        out.append(";\r\n};\r\n\r\n");
        if(!sig.instTemplateParams.empty())
            m_typeEmitter.clearActiveTemplateContext();
    }

    m_typeEmitter.setActiveEmitNamespace(prevNs);
}

void SlangDeclEmitter::emitCallableDeclsForNamespace(
    MString& out,
    const SlangCallableRegistry& registry,
    const MStringView targetNs,
    const u32 indent
)const{
    const MStringView prevNs = m_typeEmitter.activeEmitNamespace();
    m_typeEmitter.setActiveEmitNamespace(targetNs);
    m_lineTracker.resetToGenerated(out);

    const auto emitSemanticFieldDecls = [&](const u8 semMask, const u32 fieldIndent){
        for(const auto& entry : SlangKernelSemantics::s_Entries){
            if((semMask & entry.bit) == 0u)
                continue;
            EmitCodegenIndent(out, fieldIndent);
            out.append(entry.type).append(" ").append(entry.name).append(";\r\n");
        }
    };
    const auto appendSemInitBody = [&](const u8 semMask, const u32 bodyIndent){
        for(const auto& entry : SlangKernelSemantics::s_Entries){
            if((semMask & entry.bit) == 0u)
                continue;
            EmitCodegenIndent(out, bodyIndent);
            out.append(entry.name).append(" = ").append(entry.input).append(";\r\n");
        }
    };
    const auto appendSemCtorParams = [&](const u8 semMask, b8& needParamComma){
        for(const auto& entry : SlangKernelSemantics::s_Entries){
            if((semMask & entry.bit) == 0u)
                continue;
            if(needParamComma)
                out.append(", ");
            needParamComma = true;
            out.append(entry.type).append(" ").append(entry.input);
        }
    };

    for(const SlangFreeFnWrapperEntry& fw : registry.freeFnWrappers){
        if(!fw.fn || MStringView(fw.declNamespace.data(), fw.declNamespace.size()) != targetNs)
            continue;
        const MethodDecl& fn = *fw.fn;
        const u8 fnSemMask = SlangKernelSemantics::CallableMask(&fn);
        EmitCodegenIndent(out, indent);
        out.append("struct ");
        out.append(fw.name.data(), fw.name.size());
        if(!fw.conformedInterfaces.empty()){
            out.append(" : ");
            for(usize ii = 0u; ii < fw.conformedInterfaces.size(); ++ii){
                if(ii > 0u) out.append(", ");
                out.append(fw.conformedInterfaces[ii].interfaceTypeText.data(), fw.conformedInterfaces[ii].interfaceTypeText.size());
            }
        }
        out.append("\r\n");
        EmitCodegenIndent(out, indent);
        out.append("{\r\n");
        emitSemanticFieldDecls(fnSemMask, indent + 1u);
        EmitCodegenIndent(out, indent + 1u);
        out.append("__init(");
        b8 needCtorComma = false;
        appendSemCtorParams(fnSemMask, needCtorComma);
        out.append(")\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("{\r\n");
        appendSemInitBody(fnSemMask, indent + 2u);
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");
        EmitCodegenIndent(out, indent + 1u);
        if(fn.returnType)
            m_typeEmitter.emitType(out, *fn.returnType);
        else
            out.append("void");
        out.append(" __call");
        m_typeEmitter.emitParamList(out, fn.params);
        out.append("\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("{\r\n");
        EmitCodegenIndent(out, indent + 2u);
        const b8 returnsVoid = !fn.returnType || m_symbols.resolveBaseTypeName(fn.returnType->name) == BuiltinTypeSemantics::VoidTypeName();
        if(!returnsVoid)
            out.append("return ");
        const MStringView calleeNs(fw.calleeNamespace.data(), fw.calleeNamespace.size());
        if(fn.isSlangExtern && !fn.slangExportName.empty()){
            out.append(fn.slangExportName.data(), fn.slangExportName.size());
        }
        else{
            if(!calleeNs.empty() && calleeNs != targetNs){
                out.append(calleeNs.data(), calleeNs.size());
                out.append("::");
            }
            out.append(fn.name.data(), fn.name.size());
        }
        out.push_back('(');
        b8 needArgComma = false;
        SlangKernelSemantics::AppendArgs(fnSemMask, out, needArgComma);
        for(const ParamDecl& p : fn.params){
            if(needArgComma) out.append(", ");
            needArgComma = true;
            out.append(p.name.data(), p.name.size());
        }
        out.append(");\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");
        EmitCodegenIndent(out, indent);
        out.append("};\r\n\r\n");
    }

    for(const SlangLambdaFunctorEntry& lam : registry.lambdas){
        if(!lam.expr || MStringView(lam.declNamespace.data(), lam.declNamespace.size()) != targetNs)
            continue;
        const Expr& expr = *lam.expr;
        if(!lam.instTemplateParams.empty())
            m_typeEmitter.setActiveTemplateContext(lam.instTemplateParams, lam.instTemplateArgs);

        const auto emitCaptureFieldType = [&](const LambdaCapture& cap){
            if(!cap.capturedType)
                return;
            const TypeRef* unw = m_symbols.unwrapTypeAlias(cap.capturedType);
            const TypeRef& eff = unw ? *unw : *cap.capturedType;
            const GpuHandleKind::Enum hk = BuiltinTypeSemantics::ClassifyGpuHandleType(m_symbols.resolveBaseTypeName(eff.name));
            if(cap.capturedSourceIsConst && BuiltinTypeSemantics::IsGpuBufferSpanOrPtr(hk)){
                const TypeRef* elemType = !eff.templateArgs.empty() ? eff.templateArgs[0].type : nullptr;
                m_typeEmitter.emitGpuHandleType(out, hk, ParamPassingMode::Const, elemType);
            }
            else{
                m_typeEmitter.emitType(out, *cap.capturedType);
            }
        };

        EmitCodegenIndent(out, indent);
        out.append("struct ");
        out.append(lam.name.data(), lam.name.size());
        const Span<const TemplateParamDecl> lamOwnerTps(lam.ownerTemplateParams.data(), lam.ownerTemplateParams.size());
        if(lam.instIndex == -1 && !lamOwnerTps.empty())
            m_typeEmitter.emitTemplateParams(out, lamOwnerTps);
        if(!lam.conformedInterfaces.empty()){
            out.append(" : ");
            for(usize ii = 0u; ii < lam.conformedInterfaces.size(); ++ii){
                if(ii > 0u) out.append(", ");
                out.append(lam.conformedInterfaces[ii].interfaceTypeText.data(), lam.conformedInterfaces[ii].interfaceTypeText.size());
            }
        }
        if(lam.instIndex == -1 && !lamOwnerTps.empty())
            m_typeEmitter.emitTemplateWhereClauses(out, lamOwnerTps);
        out.append("\r\n");
        EmitCodegenIndent(out, indent);
        out.append("{\r\n");

        for(const LambdaCapture& cap : expr.lambdaCaptures){
            if(cap.isGlobalConstant || !cap.capturedType)
                continue;
            EmitCodegenIndent(out, indent + 1u);
            emitCaptureFieldType(cap);
            out.push_back(' ');
            if(cap.isThisCapture)
                out.append("__adhd_this");
            else
                out.append(cap.name.data(), cap.name.size());
            out.append(";\r\n");
        }
        emitSemanticFieldDecls(expr.lambdaKernelSemanticMask, indent + 1u);

        EmitCodegenIndent(out, indent + 1u);
        out.append("__init(");
        b8 needCtorComma = false;
        for(usize ci = 0u; ci < expr.lambdaCaptures.size(); ++ci){
            const LambdaCapture& cap = expr.lambdaCaptures[ci];
            if(cap.isGlobalConstant || !cap.capturedType)
                continue;
            if(needCtorComma) out.append(", ");
            needCtorComma = true;
            emitCaptureFieldType(cap);
            out.append(" __in_cap_");
            AppendUnsignedDecimal(out, static_cast<u32>(ci));
        }
        appendSemCtorParams(expr.lambdaKernelSemanticMask, needCtorComma);
        out.append(")\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("{\r\n");
        for(usize ci = 0u; ci < expr.lambdaCaptures.size(); ++ci){
            const LambdaCapture& cap = expr.lambdaCaptures[ci];
            if(cap.isGlobalConstant || !cap.capturedType)
                continue;
            EmitCodegenIndent(out, indent + 2u);
            if(cap.isThisCapture)
                out.append("__adhd_this");
            else
                out.append(cap.name.data(), cap.name.size());
            out.append(" = __in_cap_");
            AppendUnsignedDecimal(out, static_cast<u32>(ci));
            out.append(";\r\n");
        }
        appendSemInitBody(expr.lambdaKernelSemanticMask, indent + 2u);
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");

        EmitCodegenIndent(out, indent + 1u);
        if(expr.lambdaReturnType)
            m_typeEmitter.emitType(out, *expr.lambdaReturnType);
        else
            out.append("void");
        out.append(" __call");
        m_typeEmitter.emitParamList(out, expr.lambdaParams);
        out.append("\r\n");
        EmitCodegenIndent(out, indent + 1u);
        out.append("{\r\n");

        const MethodDecl* const prevMethod = m_exprEmitter.activeMethod();
        m_exprEmitter.setOwnerClass(lam.ownerClass);
        m_exprEmitter.setActiveMethod(nullptr);
        m_exprEmitter.setLambdaThisRemap(true);
        m_exprEmitter.setActiveCallableInstIndex(lam.instIndex);
        m_exprEmitter.setGroupSharedRemap(nullptr);
        m_exprEmitter.setForRangeRemap(nullptr);
        m_stmtEmitter.emitCallableBody(out, expr.lambdaBody, indent + 2u, expr.lambdaReturnType);
        m_exprEmitter.setLambdaThisRemap(false);
        m_exprEmitter.setActiveCallableInstIndex(-1);
        m_exprEmitter.setActiveMethod(prevMethod);
        m_exprEmitter.setOwnerClass(nullptr);

        m_lineTracker.resetToGenerated(out);
        EmitCodegenIndent(out, indent + 1u);
        out.append("}\r\n");
        EmitCodegenIndent(out, indent);
        out.append("};\r\n\r\n");

        if(!lam.instTemplateParams.empty())
            m_typeEmitter.clearActiveTemplateContext();
    }

    m_typeEmitter.setActiveEmitNamespace(prevNs);
}

void SlangDeclEmitter::buildUniformityInfo(
    const TranslationUnit& unit,
    const SlangCallableRegistry& callableRegistry,
    SlangUniformityInfo& outInfo
)const{
    struct CollectedMethod{
        const MethodDecl* method = nullptr;
        const ClassDecl* ownerClass = nullptr;
        b8 isPipelineEntrypoint = false;
    };
    struct CallSiteRecord{
        const MethodDecl* caller = nullptr;
        const ClassDecl* callerClass = nullptr;
        const MethodDecl* callee = nullptr;
        const Expr* receiver = nullptr;
        Span<const Expr* const> args;
    };
    struct VarDeclRecord{
        const Stmt* stmt = nullptr;
        const MethodDecl* method = nullptr;
        const ClassDecl* ownerClass = nullptr;
        const ClassDecl* varClass = nullptr;
        u32 declDivDepth = 0u;
        u32 declLoopDepth = 0u;
    };
    struct LocalFieldWriteRecord{
        const Stmt* varDecl = nullptr;
        const MethodDecl* method = nullptr;
        const ClassDecl* ownerClass = nullptr;
        MStringView fieldName;
        const Expr* rhs = nullptr;
        u32 writeDivDepth = 0u;
        u32 writeLoopDepth = 0u;
    };
    struct ClassFieldWriteRecord{
        const ClassDecl* targetClass = nullptr;
        const MethodDecl* method = nullptr;
        const ClassDecl* ownerClass = nullptr;
        MStringView fieldName;
        const Expr* rhs = nullptr;
        u32 writeDivDepth = 0u;
        u32 writeLoopDepth = 0u;
        u32 declDivDepth = 0u;
        u32 declLoopDepth = 0u;
    };

    const auto resolveTypeClass = [&](const TypeRef* const rawType)noexcept -> const ClassDecl*{
        if(!rawType)
            return nullptr;
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(rawType);
        const TypeRef* eff = unwrapped ? unwrapped : rawType;
        return m_symbols.findClass(m_symbols.resolveBaseTypeName(eff->name));
    };
    const auto resolveTypeGpuHandle = [&](const TypeRef* const rawType)noexcept -> GpuHandleKind::Enum{
        if(!rawType)
            return GpuHandleKind::None;
        const TypeRef* unwrapped = m_symbols.unwrapTypeAlias(rawType);
        const TypeRef* eff = unwrapped ? unwrapped : rawType;
        return BuiltinTypeSemantics::ClassifyGpuHandleType(m_symbols.resolveBaseTypeName(eff->name));
    };
    const auto resolveExprTypeRef = [&](const auto& self, const Expr& target, const MethodDecl* const activeMethod, const ClassDecl* const ownerClass, const u32 depth)noexcept -> const TypeRef*{
        if(depth >= 8u)
            return nullptr;
        if(target.cachedTypeRef)
            return target.cachedTypeRef;
        if(target.kind == ExprKind::Identifier && !target.isBuiltinConstant){
            if(target.resolvedLocalDecl)
                return (target.resolvedLocalDecl->varType && !target.resolvedLocalDecl->varType->isAuto)
                    ? target.resolvedLocalDecl->varType
                    : target.resolvedLocalDecl->inferredAutoType;
            if(activeMethod){
                for(const ParamDecl& p : activeMethod->params){
                    if(p.name == target.text)
                        return p.type;
                }
            }
            return nullptr;
        }
        if(target.kind == ExprKind::ThisMember && ownerClass && !target.text.empty()){
            if(const FieldDecl* f = SymbolTable::FindClassField(*ownerClass, target.text))
                return f->type;
            return nullptr;
        }
        if(target.kind == ExprKind::MemberAccess && target.lhs && !target.text.empty()){
            const ClassDecl* baseCls = (target.lhs->kind == ExprKind::ThisMember && target.lhs->text.empty())
                ? ownerClass
                : resolveTypeClass(self(self, *target.lhs, activeMethod, ownerClass, depth + 1u));
            if(baseCls){
                if(const FieldDecl* f = SymbolTable::FindClassField(*baseCls, target.text))
                    return f->type;
            }
            return nullptr;
        }
        if(target.kind == ExprKind::Call && target.resolvedCallee)
            return target.resolvedCallee->returnType;
        return nullptr;
    };
    const auto resolveExprClass = [&](const Expr& target, const MethodDecl* const activeMethod, const ClassDecl* const ownerClass)noexcept -> const ClassDecl*{
        if(target.kind == ExprKind::ThisMember && target.text.empty())
            return ownerClass;
        return resolveTypeClass(resolveExprTypeRef(resolveExprTypeRef, target, activeMethod, ownerClass, 0u));
    };
    const auto resolveExprGpuHandle = [&](const Expr& target, const MethodDecl* const activeMethod, const ClassDecl* const ownerClass)noexcept -> GpuHandleKind::Enum{
        return resolveTypeGpuHandle(resolveExprTypeRef(resolveExprTypeRef, target, activeMethod, ownerClass, 0u));
    };
    const auto resolveCallTarget = [&](const Expr& callExpr, const MethodDecl* const callerMethod, const ClassDecl* const callerClass)noexcept -> const MethodDecl*{
        if(callExpr.isBuiltinCall || callExpr.isFuncInvocation || callExpr.isGpuLoadMaterial() || callExpr.isGpuDispatchInterface())
            return nullptr;
        if(callExpr.resolvedCallee)
            return callExpr.resolvedCallee;
        if(!callExpr.lhs)
            return nullptr;
        const usize argCount = callExpr.arguments.size();
        if(callExpr.isUserCallableCall && callExpr.lhs->kind == ExprKind::Identifier){
            const MethodDecl* m = m_symbols.findFreeFunction(callExpr.lhs->text, &argCount);
            return m ? m : m_symbols.findFreeFunction(callExpr.lhs->text);
        }
        if(callExpr.lhs->kind == ExprKind::ThisMember && callerClass){
            const MethodDecl* m = m_symbols.findClassMethod(*callerClass, callExpr.lhs->text, &argCount);
            return m ? m : m_symbols.findClassMethod(*callerClass, callExpr.lhs->text);
        }
        if(callExpr.lhs->kind == ExprKind::MemberAccess && callExpr.lhs->lhs){
            if(const ClassDecl* cls = resolveExprClass(*callExpr.lhs->lhs, callerMethod, callerClass)){
                const MethodDecl* m = m_symbols.findClassMethod(*cls, callExpr.lhs->text, &argCount);
                return m ? m : m_symbols.findClassMethod(*cls, callExpr.lhs->text);
            }
        }
        if(callExpr.lhs->kind == ExprKind::ScopeAccess && callExpr.lhs->scopeChain.size() == 2u){
            if(const ClassDecl* cls = m_symbols.findClass(m_symbols.resolveBaseTypeName(callExpr.lhs->scopeChain[0]))){
                const MethodDecl* m = m_symbols.findClassMethod(*cls, callExpr.lhs->scopeChain[1], &argCount);
                return m ? m : m_symbols.findClassMethod(*cls, callExpr.lhs->scopeChain[1]);
            }
        }
        return nullptr;
    };

    MVector<CollectedMethod> methods(m_arena);
    HashMap<const MethodDecl*, u8, MetaArena> seenMethods(m_arena);
    const auto addMethod = [&](const MethodDecl* const m, const ClassDecl* const cls, const b8 isPipeEntry) -> void{
        if(!m || m->isExtern || m->isSlangExtern || !m->hasBody)
            return;
        if(!seenMethods.try_emplace(m, 1u).second)
            return;
        methods.push_back(CollectedMethod{ m, cls, isPipeEntry });
    };

    const auto isPipelineStageEntry = [](const ClassDecl* const cls, const MethodDecl* const m)noexcept -> b8{
        if(!cls || !cls->isGpuPipeline || !m || m->access != AccessSpecifier::Public || m->isConstructor || m->isDestructor || m->isOperator)
            return false;
        return SymbolTable::IsShaderEntrypoint(*m)
            || SymbolTable::IsValidShaderStageName(GpuPartitionAnalyzer::EffectivePipelineStageName(*m));
    };

    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && (fn->isGpuReachable || fn->isGpuKernel))
            addMethod(fn, nullptr, false);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isExtern || cls->isSlangExtern || (!cls->isGpuReachable && !cls->isGpuPipeline))
            continue;
        for(const MethodDecl* m : cls->methods){
            const b8 isPipeEntry = isPipelineStageEntry(cls, m);
            addMethod(m, cls, isPipeEntry);
        }
    }
    for(const MethodDecl* om : unit.outOfLineMethods){
        if(!om || !om->isGpuReachable)
            continue;
        const ClassDecl* cls = om->declaringClass ? om->declaringClass : m_symbols.findClass(om->ownerClassName);
        addMethod(om, cls, isPipelineStageEntry(cls, om));
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel)
            addMethod(inst->concreteKernel, nullptr, false);
        if(inst->concretePipeline){
            for(const MethodDecl* m : inst->concretePipeline->methods){
                const b8 isPipeEntry = isPipelineStageEntry(inst->concretePipeline, m);
                addMethod(m, inst->concretePipeline, isPipeEntry);
            }
        }
    }

    for(const SlangFreeFnWrapperEntry& fw : callableRegistry.freeFnWrappers){
        if(fw.fn)
            outInfo.escapedFunctions.try_emplace(fw.fn, 1u);
    }

    MVector<VarDeclRecord> varDecls(m_arena);
    HashMap<const Stmt*, usize, MetaArena> varDeclIndex(m_arena);
    MVector<CallSiteRecord> callSites(m_arena);
    MVector<LocalFieldWriteRecord> localFieldWrites(m_arena);
    MVector<ClassFieldWriteRecord> classFieldWrites(m_arena);
    HashMap<const ClassDecl*, u8, MetaArena> taintedClasses(m_arena);
    struct PendingTaintedClass{
        const MethodDecl* method = nullptr;
        const ClassDecl* cls = nullptr;
    };
    MVector<PendingTaintedClass> pendingTaintedClasses(m_arena);

    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isExtern || cls->isSlangExtern || cls->isGpuPipeline || !cls->templateParams.empty()){
            if(cls)
                taintedClasses.try_emplace(cls, 1u);
            continue;
        }
        for(const MethodDecl* m : cls->methods){
            if(m && m->isConstructor && m->hasBody){
                taintedClasses.try_emplace(cls, 1u);
                break;
            }
        }
    }

    const auto markParamReassigned = [&](const MethodDecl* const m, const MStringView name) -> void{
        if(!m || name.empty())
            return;
        for(usize pi = 0u; pi < m->params.size() && pi < 64u; ++pi){
            if(m->params[pi].name == name){
                outInfo.reassignedParamMasks[m] |= (1ull << pi);
                break;
            }
        }
    };

    const auto markLValueMutation = [&](const Expr& target, const MethodDecl* const activeMethod, const ClassDecl* const ownerClass, const u32 divDepth, const u32 loopDepth, const Expr* const assignedRhs) -> void{
        if(target.kind == ExprKind::Identifier && !target.isBuiltinConstant){
            if(target.resolvedLocalDecl)
                outInfo.reassignedLocals.try_emplace(target.resolvedLocalDecl, 1u);
            else
                markParamReassigned(activeMethod, target.text);
            if(const ClassDecl* cls = resolveExprClass(target, activeMethod, ownerClass))
                pendingTaintedClasses.push_back(PendingTaintedClass{ activeMethod, cls });
        }
        else if(target.kind == ExprKind::MemberAccess && target.lhs){
            const Expr& base = *target.lhs;
            const ClassDecl* cls = resolveExprClass(base, activeMethod, ownerClass);
            if(base.kind == ExprKind::Identifier && base.resolvedLocalDecl){
                u32 declDiv = divDepth;
                u32 declLoop = loopDepth;
                if(const auto it = varDeclIndex.find(base.resolvedLocalDecl); it != varDeclIndex.end()){
                    declDiv = varDecls[it.value()].declDivDepth;
                    declLoop = varDecls[it.value()].declLoopDepth;
                }
                localFieldWrites.push_back(LocalFieldWriteRecord{
                    base.resolvedLocalDecl, activeMethod, ownerClass, target.text, assignedRhs, divDepth, loopDepth
                });
                if(cls){
                    classFieldWrites.push_back(ClassFieldWriteRecord{
                        cls, activeMethod, ownerClass, target.text, assignedRhs, divDepth, loopDepth, declDiv, declLoop
                    });
                }
            }
            else if(cls){
                classFieldWrites.push_back(ClassFieldWriteRecord{
                    cls, activeMethod, ownerClass, target.text, nullptr, 1u, 1u, 0u, 0u
                });
            }
        }
        else if(target.kind == ExprKind::ThisMember && ownerClass && !target.text.empty()){
            classFieldWrites.push_back(ClassFieldWriteRecord{
                ownerClass, activeMethod, ownerClass, target.text, nullptr, 1u, 1u, 0u, 0u
            });
        }
    };

    struct PendingMutArgCheck{
        const Expr* arg = nullptr;
        const MethodDecl* caller = nullptr;
        const ClassDecl* callerClass = nullptr;
        const MethodDecl* callee = nullptr;
        usize paramIndex = 0u;
        u32 divDepth = 0u;
        u32 loopDepth = 0u;
    };
    MVector<PendingMutArgCheck> pendingMutArgs(m_arena);
    const auto recordCallMutArgs = [&](const MethodDecl* const targetCallee, const Expr& callExpr, const MethodDecl* const caller, const ClassDecl* const callerClass, const u32 divDepth, const u32 loopDepth) -> void{
        for(usize ai = 0u; ai < callExpr.arguments.size(); ++ai){
            const Expr* arg = callExpr.arguments[ai];
            if(!arg)
                continue;
            const ParamDecl* param = targetCallee && ai < targetCallee->params.size() ? &targetCallee->params[ai] : nullptr;
            const b8 isMutOrOut = (param && (param->mode == ParamPassingMode::Mut || param->mode == ParamPassingMode::Out))
                || arg->isMutArg;
            if(isMutOrOut){
                const b8 canCheckCalleeGpuHandle = targetCallee
                    && !targetCallee->isExtern
                    && !targetCallee->isSlangExtern
                    && targetCallee->hasBody
                    && seenMethods.find(targetCallee) != seenMethods.end()
                    && param
                    && (param->mode == ParamPassingMode::Mut || param->mode == ParamPassingMode::Out)
                    && ai < 64u
                    && resolveTypeGpuHandle(param->type) != GpuHandleKind::None
                    && resolveExprGpuHandle(*arg, caller, callerClass) != GpuHandleKind::None;
                if(canCheckCalleeGpuHandle)
                    pendingMutArgs.push_back(PendingMutArgCheck{ arg, caller, callerClass, targetCallee, ai, divDepth, loopDepth });
                else
                    markLValueMutation(*arg, caller, callerClass, divDepth, loopDepth, nullptr);
            }
        }
    };
    HashMap<const MethodDecl*, u8, MetaArena> methodsWithDispatchInterface(m_arena);
    b8 hasUnresolvedDispatchInterface = false;
    b8 hasUnresolvedTemplateMemberCall = false;
    const auto interfaceMatches = [&](const auto& self, const InterfaceDecl* const candidate, const InterfaceDecl* const target, const u32 depth) -> b8{
        if(!candidate || !target || depth > 16u)
            return false;
        if(candidate == target)
            return true;
        for(const TypeRef* baseRef : candidate->baseInterfaces){
            if(!baseRef)
                continue;
            const TypeRef* unw = m_symbols.unwrapTypeAlias(baseRef);
            const TypeRef* eff = unw ? unw : baseRef;
            if(const InterfaceDecl* baseIface = m_symbols.findInterface(m_symbols.resolveBaseTypeName(eff->name))){
                if(self(self, baseIface, target, depth + 1u))
                    return true;
            }
        }
        return false;
    };
    const auto classImplementsTargetInterface = [&](const auto& self, const ClassDecl* const candidateCls, const InterfaceDecl* const target, const u32 depth) -> b8{
        if(!candidateCls || !target || depth > 16u)
            return false;
        for(const TypeRef* ifaceRef : candidateCls->implementedInterfaces){
            if(!ifaceRef)
                continue;
            const TypeRef* unw = m_symbols.unwrapTypeAlias(ifaceRef);
            const TypeRef* eff = unw ? unw : ifaceRef;
            if(const InterfaceDecl* iface = m_symbols.findInterface(m_symbols.resolveBaseTypeName(eff->name))){
                if(interfaceMatches(interfaceMatches, iface, target, 0u))
                    return true;
            }
        }
        return candidateCls->concreteBase ? self(self, candidateCls->concreteBase, target, depth + 1u) : false;
    };

    for(const CollectedMethod& cm : methods){
        const MethodDecl* m = cm.method;
        const ClassDecl* cls = cm.ownerClass;
        const auto scanExpr = [&](const auto& self, const Expr* const expr, const b8 isCallTarget, const u32 divDepth, const u32 loopDepth) -> void{
            if(!expr)
                return;
            if(expr->kind == ExprKind::Identifier && !isCallTarget && expr->resolvedCallee)
                outInfo.escapedFunctions.try_emplace(expr->resolvedCallee, 1u);

            if(expr->kind == ExprKind::Unary && (expr->op == TokenType::PlusPlus || expr->op == TokenType::MinusMinus) && expr->lhs){
                markLValueMutation(*expr->lhs, m, cls, divDepth, loopDepth, nullptr);
            }
            else if(expr->kind == ExprKind::Binary && OperatorSemantics::IsCompoundOrSimpleAssignment(expr->op) && expr->lhs){
                const Expr* simpleRhs = (expr->op == TokenType::Equal && !expr->isVectorBoolOp) ? expr->rhs : nullptr;
                markLValueMutation(*expr->lhs, m, cls, divDepth, loopDepth, simpleRhs);
            }
            else if(expr->kind == ExprKind::Call){
                b8 handledDispatchInterface = false;
                if(expr->isGpuDispatchInterface()){
                    if(expr->resolvedDispatchInterface && expr->resolvedCallee){
                        for(const CollectedMethod& cand : methods){
                            const MethodDecl* const candMethod = cand.method;
                            if(!cand.ownerClass || !candMethod || !candMethod->hasBody || candMethod->isExtern || candMethod->isSlangExtern)
                                continue;
                            if(candMethod->name != expr->resolvedCallee->name || !candMethod->acceptsArgCount(expr->arguments.size()))
                                continue;
                            if(!classImplementsTargetInterface(classImplementsTargetInterface, cand.ownerClass, expr->resolvedDispatchInterface, 0u))
                                continue;
                            handledDispatchInterface = true;
                            callSites.push_back(CallSiteRecord{
                                m, cls, candMethod, nullptr, Span<const Expr* const>(expr->arguments.data(), expr->arguments.size())
                            });
                            recordCallMutArgs(candMethod, *expr, m, cls, divDepth, loopDepth);
                        }
                    }
                    else{
                        hasUnresolvedDispatchInterface = true;
                        methodsWithDispatchInterface.try_emplace(m, 1u);
                    }
                }
                const MethodDecl* callee = resolveCallTarget(*expr, m, cls);
                b8 handledInterfaceArgs = false;
                if((!callee || !callee->hasBody)
                    && !expr->isBuiltinCall
                    && !expr->isFuncInvocation
                    && !expr->isGpuLoadMaterial()
                    && !expr->isGpuDispatchInterface()
                    && expr->lhs
                    && expr->lhs->kind == ExprKind::MemberAccess
                    && expr->lhs->lhs)
                {
                    MVector<const InterfaceDecl*> targetIfaces(m_arena);
                    if(const TypeRef* rawRecvType = resolveExprTypeRef(resolveExprTypeRef, *expr->lhs->lhs, m, cls, 0u)){
                        const TypeRef* unw = m_symbols.unwrapTypeAlias(rawRecvType);
                        const TypeRef* eff = unw ? unw : rawRecvType;
                        const MStringView recvName = m_symbols.resolveBaseTypeName(eff->name);
                        if(const InterfaceDecl* iface = m_symbols.findInterface(recvName)){
                            targetIfaces.push_back(iface);
                        }
                        else{
                            const TemplateParamDecl* tp = FindTemplateParamByName(
                                Span<const TemplateParamDecl>(m->templateParams.data(), m->templateParams.size()),
                                recvName
                            );
                            if(!tp && cls){
                                tp = FindTemplateParamByName(
                                    Span<const TemplateParamDecl>(cls->templateParams.data(), cls->templateParams.size()),
                                    recvName
                                );
                            }
                            if(tp){
                                if(tp->interfaceBounds.empty()){
                                    hasUnresolvedTemplateMemberCall = true;
                                }
                                else{
                                    for(const TypeRef* boundRef : tp->interfaceBounds){
                                        if(!boundRef){
                                            hasUnresolvedTemplateMemberCall = true;
                                            continue;
                                        }
                                        const TypeRef* bUnw = m_symbols.unwrapTypeAlias(boundRef);
                                        const TypeRef* bEff = bUnw ? bUnw : boundRef;
                                        if(const InterfaceDecl* bIface = m_symbols.findInterface(m_symbols.resolveBaseTypeName(bEff->name)))
                                            targetIfaces.push_back(bIface);
                                        else
                                            hasUnresolvedTemplateMemberCall = true;
                                    }
                                }
                            }
                        }
                    }
                    if(!targetIfaces.empty()){
                        b8 anyMatchedImpl = false;
                        for(const CollectedMethod& cand : methods){
                            if(!cand.ownerClass || cand.ownerClass->implementedInterfaces.empty())
                                continue;
                            const MethodDecl* const candMethod = cand.method;
                            if(!candMethod || !candMethod->hasBody || candMethod->isExtern || candMethod->isSlangExtern)
                                continue;
                            if(candMethod->name != expr->lhs->text || !candMethod->acceptsArgCount(expr->arguments.size()))
                                continue;
                            b8 implementsAny = false;
                            for(const InterfaceDecl* ti : targetIfaces){
                                if(classImplementsTargetInterface(classImplementsTargetInterface, cand.ownerClass, ti, 0u)){
                                    implementsAny = true;
                                    break;
                                }
                            }
                            if(!implementsAny)
                                continue;
                            anyMatchedImpl = true;
                            callSites.push_back(CallSiteRecord{
                                m, cls, candMethod, expr->lhs->lhs, Span<const Expr* const>(expr->arguments.data(), expr->arguments.size())
                            });
                            recordCallMutArgs(candMethod, *expr, m, cls, divDepth, loopDepth);
                        }
                        handledInterfaceArgs = anyMatchedImpl;
                    }
                }
                if(callee && !callee->isExtern && !callee->isSlangExtern && callee->hasBody){
                    const Expr* recv = (expr->lhs && expr->lhs->kind == ExprKind::MemberAccess) ? expr->lhs->lhs : nullptr;
                    callSites.push_back(CallSiteRecord{
                        m, cls, callee, recv, Span<const Expr* const>(expr->arguments.data(), expr->arguments.size())
                    });
                }
                if(!handledInterfaceArgs && !handledDispatchInterface)
                    recordCallMutArgs(callee, *expr, m, cls, divDepth, loopDepth);
            }

            if(expr->kind == ExprKind::Lambda){
                for(const LambdaCapture& cap : expr->lambdaCaptures){
                    if(!cap.isThisCapture && cap.resolvedDecl && expr->hasMutLocalCapture)
                        outInfo.reassignedLocals.try_emplace(cap.resolvedDecl, 1u);
                }
            }

            self(self, expr->lhs, expr->kind == ExprKind::Call, divDepth, loopDepth);
            self(self, expr->rhs, false, divDepth, loopDepth);
            for(const Expr* a : expr->arguments)
                self(self, a, false, divDepth, loopDepth);
        };

        const auto scanStmt = [&](const auto& self, const Stmt* const stmt, const u32 divDepth, const u32 loopDepth) -> void{
            if(!stmt)
                return;
            if(stmt->kind == StmtKind::VarDecl){
                const TypeRef* effectiveType = (stmt->varType && !stmt->varType->isAuto) ? stmt->varType : stmt->inferredAutoType;
                const ClassDecl* varCls = resolveTypeClass(effectiveType);
                if(varCls && (stmt->expr != nullptr || (stmt->isCtorInit && !stmt->arguments.empty())))
                    pendingTaintedClasses.push_back(PendingTaintedClass{ m, varCls });
                if(stmt->isGroupShared)
                    outInfo.reassignedLocals.try_emplace(stmt, 1u);
                const usize idx = varDecls.size();
                varDecls.push_back(VarDeclRecord{ stmt, m, cls, varCls, divDepth, loopDepth });
                varDeclIndex.try_emplace(stmt, idx);
                scanExpr(scanExpr, stmt->expr, false, divDepth, loopDepth);
                for(const Expr* a : stmt->arguments)
                    scanExpr(scanExpr, a, false, divDepth, loopDepth);
                return;
            }
            if(stmt->kind == StmtKind::If){
                scanExpr(scanExpr, stmt->condition, false, divDepth, loopDepth);
                const u32 childDiv = divDepth + 1u;
                for(const Stmt* s : stmt->statements)
                    self(self, s, childDiv, loopDepth);
                for(const Stmt* s : stmt->elseStatements)
                    self(self, s, childDiv, loopDepth);
                return;
            }
            if(stmt->kind == StmtKind::Switch){
                scanExpr(scanExpr, stmt->expr, false, divDepth, loopDepth);
                const u32 childDiv = divDepth + 1u;
                for(const SwitchCase& sc : stmt->switchCases){
                    scanExpr(scanExpr, sc.matchExpr, false, divDepth, loopDepth);
                    for(const Stmt* s : sc.statements)
                        self(self, s, childDiv, loopDepth);
                }
                return;
            }
            if(stmt->kind == StmtKind::ForRange){
                scanExpr(scanExpr, stmt->expr, false, divDepth, loopDepth);
                outInfo.reassignedLocals.try_emplace(stmt, 1u);
                for(const Stmt* s : stmt->statements)
                    self(self, s, divDepth + 1u, loopDepth + 1u);
                return;
            }
            if(stmt->kind == StmtKind::ForIndex){
                self(self, stmt->initStmt, divDepth, loopDepth);
                scanExpr(scanExpr, stmt->condition, false, divDepth, loopDepth + 1u);
                scanExpr(scanExpr, stmt->stepExpr, false, divDepth, loopDepth + 1u);
                for(const Stmt* s : stmt->statements)
                    self(self, s, divDepth + 1u, loopDepth + 1u);
                return;
            }
            if(stmt->kind == StmtKind::While || stmt->kind == StmtKind::DoWhile){
                scanExpr(scanExpr, stmt->condition, false, divDepth, loopDepth + 1u);
                for(const Stmt* s : stmt->statements)
                    self(self, s, divDepth + 1u, loopDepth + 1u);
                return;
            }
            scanExpr(scanExpr, stmt->expr, false, divDepth, loopDepth);
            scanExpr(scanExpr, stmt->condition, false, divDepth, loopDepth);
            scanExpr(scanExpr, stmt->stepExpr, false, divDepth, loopDepth);
            self(self, stmt->initStmt, divDepth, loopDepth);
            for(const Expr* a : stmt->arguments)
                scanExpr(scanExpr, a, false, divDepth, loopDepth);
            for(const Stmt* s : stmt->statements)
                self(self, s, divDepth, loopDepth);
            for(const Stmt* s : stmt->elseStatements)
                self(self, s, divDepth, loopDepth);
        };

        for(const Stmt* s : m->body)
            scanStmt(scanStmt, s, 0u, 0u);
    }

    const auto isEntrypointMethod = [](const CollectedMethod& cm)noexcept -> b8{
        return cm.method && (cm.method->isGpuKernel || cm.isPipelineEntrypoint);
    };
    const auto getReassignedParamMask = [&](const MethodDecl* const m)noexcept -> u64{
        const auto it = outInfo.reassignedParamMasks.find(m);
        return it != outInfo.reassignedParamMasks.end() ? it.value() : 0ull;
    };

    HashMap<const MethodDecl*, u8, MetaArena> reachableMethods(m_arena);
    MVector<const MethodDecl*> reachWorklist(m_arena);
    const auto enqueueReachable = [&](const MethodDecl* const m) -> void{
        if(m && reachableMethods.try_emplace(m, 1u).second)
            reachWorklist.push_back(m);
    };
    for(const CollectedMethod& cm : methods){
        if(isEntrypointMethod(cm))
            enqueueReachable(cm.method);
    }
    for(const SlangFreeFnWrapperEntry& fw : callableRegistry.freeFnWrappers)
        enqueueReachable(fw.fn);
    b8 enqueuedInterfaceImpls = false;
    for(usize wi = 0u; wi < reachWorklist.size(); ++wi){
        const MethodDecl* const cur = reachWorklist[wi];
        if(hasUnresolvedDispatchInterface && !enqueuedInterfaceImpls && methodsWithDispatchInterface.find(cur) != methodsWithDispatchInterface.end()){
            enqueuedInterfaceImpls = true;
            for(const CollectedMethod& cm : methods){
                const MethodDecl* const m = cm.method;
                if(m && (m->isOverride || m->isOpenVirtualContract || (cm.ownerClass && !cm.ownerClass->implementedInterfaces.empty())))
                    enqueueReachable(m);
            }
        }
        for(const CallSiteRecord& cs : callSites){
            if(cs.caller == cur && cs.callee)
                enqueueReachable(cs.callee);
        }
    }

    if((hasUnresolvedDispatchInterface && enqueuedInterfaceImpls) || hasUnresolvedTemplateMemberCall){
        for(const CollectedMethod& cm : methods){
            const MethodDecl* m = cm.method;
            if(m->isOverride || m->isOpenVirtualContract || (cm.ownerClass && !cm.ownerClass->implementedInterfaces.empty()))
                outInfo.escapedFunctions.try_emplace(m, 1u);
        }
    }

    HashMap<const Expr*, u8, MetaArena> mutatedMutNonIdArgs(m_arena);
    for(u32 mutIter = 0u; mutIter < 32u; ++mutIter){
        b8 mutChanged = false;
        for(const PendingMutArgCheck& check : pendingMutArgs){
            b8 calleeReassigned = false;
            if(check.callee){
                if(const auto it = outInfo.reassignedParamMasks.find(check.callee); it != outInfo.reassignedParamMasks.end())
                    calleeReassigned = (it.value() & (1ull << check.paramIndex)) != 0ull;
            }
            if(calleeReassigned && check.arg){
                const Expr& arg = *check.arg;
                if(arg.kind == ExprKind::Identifier && !arg.isBuiltinConstant){
                    if(arg.resolvedLocalDecl){
                        if(outInfo.reassignedLocals.try_emplace(arg.resolvedLocalDecl, 1u).second)
                            mutChanged = true;
                    }
                    else if(check.caller){
                        for(usize pi = 0u; pi < check.caller->params.size() && pi < 64u; ++pi){
                            if(check.caller->params[pi].name == arg.text){
                                const u64 prev = outInfo.reassignedParamMasks[check.caller];
                                const u64 next = prev | (1ull << pi);
                                if(next != prev){
                                    outInfo.reassignedParamMasks[check.caller] = next;
                                    mutChanged = true;
                                }
                                break;
                            }
                        }
                    }
                }
                else if(mutatedMutNonIdArgs.try_emplace(check.arg, 1u).second){
                    markLValueMutation(arg, check.caller, check.callerClass, check.divDepth, check.loopDepth, nullptr);
                    mutChanged = true;
                }
            }
        }
        if(!mutChanged)
            break;
    }

    for(const PendingTaintedClass& ptc : pendingTaintedClasses){
        if(ptc.cls && (!ptc.method || reachableMethods.find(ptc.method) != reachableMethods.end()))
            taintedClasses.try_emplace(ptc.cls, 1u);
    }

    for(const CollectedMethod& cm : methods){
        const MethodDecl* m = cm.method;
        const u64 reassignedMask = getReassignedParamMask(m);
        if(!isEntrypointMethod(cm))
            continue;
        u64 seedMask = 0ull;
        for(usize pi = 0u; pi < m->params.size() && pi < 64u; ++pi){
            if((reassignedMask & (1ull << pi)) != 0ull)
                continue;
            const ParamDecl& p = m->params[pi];
            if(cm.isPipelineEntrypoint){
                if(p.isShaderRecord || (cm.ownerClass && GpuPartitionAnalyzer::IsGpuPipelineStageIoParam(*cm.ownerClass, *m, pi, p, m_symbols))){
                    if(const ClassDecl* pCls = resolveTypeClass(p.type))
                        taintedClasses.try_emplace(pCls, 1u);
                    continue;
                }
            }
            seedMask |= (1ull << pi);
        }
        if(seedMask != 0ull)
            outInfo.uniformParamMasks[m] = seedMask;
    }

    HashMap<const MethodDecl*, u32, MetaArena> callCounts(m_arena);
    for(const CallSiteRecord& cs : callSites){
        if(cs.callee && reachableMethods.find(cs.caller) != reachableMethods.end())
            ++callCounts[cs.callee];
    }

    const auto hasUserDefinedCtor = [&](const ClassDecl& targetCls)noexcept -> b8{
        for(const MethodDecl* m : targetCls.methods){
            if(m && m->isConstructor && m->hasBody)
                return true;
        }
        return false;
    };

    const auto collectUniformReturnStmts = [&](const CollectedMethod& cm, MVector<const Stmt*>& outReturns) -> b8{
        outReturns.clear();
        const MethodDecl* m = cm.method;
        const ClassDecl* cls = cm.ownerClass;
        u32 returnCount = 0u;
        b8 allReturnsClean = true;

        const auto walkReturn = [&](const auto& self, const Stmt* const stmt, const u32 divDepth, const u32 loopDepth) -> void{
            if(!stmt)
                return;
            if(stmt->kind == StmtKind::Return){
                ++returnCount;
                if(divDepth != 0u || loopDepth != 0u || !stmt->expr)
                    allReturnsClean = false;
                else
                    outReturns.push_back(stmt);
                return;
            }
            if(stmt->kind == StmtKind::If){
                const b8 uniformCond = stmt->condition && outInfo.isExprUniform(*stmt->condition, m, cls, m_symbols, m_typeEmitter);
                const u32 childDiv = uniformCond ? divDepth : (divDepth + 1u);
                for(const Stmt* s : stmt->statements)
                    self(self, s, childDiv, loopDepth);
                for(const Stmt* s : stmt->elseStatements)
                    self(self, s, childDiv, loopDepth);
                return;
            }
            if(stmt->kind == StmtKind::Switch){
                const b8 uniformCond = stmt->expr && outInfo.isExprUniform(*stmt->expr, m, cls, m_symbols, m_typeEmitter);
                const u32 childDiv = uniformCond ? divDepth : (divDepth + 1u);
                for(const SwitchCase& sc : stmt->switchCases){
                    for(const Stmt* s : sc.statements)
                        self(self, s, childDiv, loopDepth);
                }
                return;
            }
            if(stmt->kind == StmtKind::ForRange || stmt->kind == StmtKind::ForIndex || stmt->kind == StmtKind::While || stmt->kind == StmtKind::DoWhile){
                for(const Stmt* s : stmt->statements)
                    self(self, s, divDepth + 1u, loopDepth + 1u);
                return;
            }
            for(const Stmt* s : stmt->statements)
                self(self, s, divDepth, loopDepth);
            for(const Stmt* s : stmt->elseStatements)
                self(self, s, divDepth, loopDepth);
        };
        for(const Stmt* s : m->body)
            walkReturn(walkReturn, s, 0u, 0u);
        return returnCount > 0u && allReturnsClean && !outReturns.empty();
    };

    const auto hasUniformReturnFlow = [&](const CollectedMethod& cm) -> b8{
        MVector<const Stmt*> returns(m_arena);
        if(!collectUniformReturnStmts(cm, returns))
            return false;
        for(const Stmt* s : returns){
            if(!s->expr || !outInfo.isExprUniform(*s->expr, cm.method, cm.ownerClass, m_symbols, m_typeEmitter))
                return false;
        }
        return true;
    };

    const auto checkStmtFlow = [&](const CollectedMethod& cm, b8& changed) -> void{
        MVector<const Stmt*> returns(m_arena);
        if(!collectUniformReturnStmts(cm, returns))
            return;

        b8 wholeUniform = true;
        for(const Stmt* s : returns){
            if(!s->expr || !outInfo.isExprUniform(*s->expr, cm.method, cm.ownerClass, m_symbols, m_typeEmitter)){
                wholeUniform = false;
                break;
            }
        }
        if(wholeUniform){
            if(outInfo.returnsUniform.try_emplace(cm.method, 1u).second)
                changed = true;
            return;
        }

        const MethodDecl* const m = cm.method;
        const ClassDecl* const cls = cm.ownerClass;
        if(!m || !m->returnType || outInfo.escapedFunctions.find(m) != outInfo.escapedFunctions.end())
            return;
        const ClassDecl* const retCls = resolveTypeClass(m->returnType);
        if(!retCls || retCls->isExtern)
            return;
        const b8 retClsHasUserCtor = hasUserDefinedCtor(*retCls);
        MVector<const FieldDecl*> retFields(m_arena);
        for(const FieldDecl* f : retCls->fields){
            if(f && !f->isStatic)
                retFields.push_back(f);
        }
        if(retFields.empty())
            return;

        for(usize fi = 0u; fi < retFields.size(); ++fi){
            const MStringView fieldName = retFields[fi]->name;
            const SlangUniformFieldKey retKey{ m, 0u, fieldName };
            if(outInfo.uniformReturnFields.find(retKey) != outInfo.uniformReturnFields.end())
                continue;
            b8 allFieldUniform = true;
            for(const Stmt* s : returns){
                const Expr* const retExpr = s->expr;
                if(!retExpr){
                    allFieldUniform = false;
                    break;
                }
                if(outInfo.isExprUniform(*retExpr, m, cls, m_symbols, m_typeEmitter))
                    continue;
                b8 fieldOk = false;
                if(retExpr->kind == ExprKind::Identifier && !retExpr->isBuiltinConstant){
                    if(retExpr->resolvedLocalDecl){
                        fieldOk = outInfo.uniformLocalFields.find({ retExpr->resolvedLocalDecl, 0u, fieldName }) != outInfo.uniformLocalFields.end();
                    }
                    else{
                        for(usize pi = 0u; pi < m->params.size(); ++pi){
                            if(m->params[pi].name == retExpr->text){
                                fieldOk = outInfo.uniformParamFields.find({ m, static_cast<u32>(pi), fieldName }) != outInfo.uniformParamFields.end();
                                break;
                            }
                        }
                    }
                }
                else if(retExpr->kind == ExprKind::Call){
                    const MethodDecl* const retCallee = resolveCallTarget(*retExpr, m, cls);
                    if(retCallee){
                        fieldOk = !retCallee->isExtern && !retCallee->isSlangExtern && retCallee->hasBody
                            && outInfo.uniformReturnFields.find({ retCallee, 0u, fieldName }) != outInfo.uniformReturnFields.end();
                    }
                    else if(!retClsHasUserCtor && retExpr->lhs && retExpr->lhs->kind == ExprKind::Identifier){
                        if(m_symbols.findClass(m_symbols.resolveBaseTypeName(retExpr->lhs->text)) == retCls
                            && fi < retExpr->arguments.size() && retExpr->arguments[fi])
                        {
                            fieldOk = outInfo.isExprUniform(*retExpr->arguments[fi], m, cls, m_symbols, m_typeEmitter);
                        }
                    }
                }
                if(!fieldOk){
                    allFieldUniform = false;
                    break;
                }
            }
            if(allFieldUniform){
                if(outInfo.uniformReturnFields.try_emplace(retKey, 1u).second)
                    changed = true;
            }
        }
    };

    const auto isDefaultFieldUniform = [&](const FieldDecl& f, const ClassDecl& ownerCls)noexcept -> b8{
        if(const ClassDecl* fieldCls = resolveTypeClass(f.type); fieldCls && !fieldCls->isExtern && hasUserDefinedCtor(*fieldCls))
            return false;
        return !f.defaultExpr || outInfo.isExprUniform(*f.defaultExpr, nullptr, &ownerCls, m_symbols, m_typeEmitter);
    };
    const auto collectLocalFieldWriteStatus = [&](const VarDeclRecord& vr, MVector<MStringView>& outWrittenFields, HashMap<MStringView, u8, MetaArena, MStringViewHash>& outBadFields){
        outWrittenFields.clear();
        outBadFields.clear();
        if(!vr.varClass)
            return;
        for(const LocalFieldWriteRecord& fw : localFieldWrites){
            if(fw.varDecl != vr.stmt)
                continue;
            if(!ContainsStringView(outWrittenFields, fw.fieldName))
                outWrittenFields.push_back(fw.fieldName);
            if(!fw.rhs
                || fw.writeDivDepth > vr.declDivDepth
                || fw.writeLoopDepth > vr.declLoopDepth
                || !outInfo.isExprUniform(*fw.rhs, fw.method, fw.ownerClass, m_symbols, m_typeEmitter))
            {
                outBadFields.try_emplace(fw.fieldName, 1u);
            }
        }
    };
    const auto areAllDefaultCtorFieldsUniform = [&](const VarDeclRecord& vr, const MVector<MStringView>& writtenFields, const HashMap<MStringView, u8, MetaArena, MStringViewHash>& badFields) -> b8{
        if(!vr.varClass || vr.varClass->isExtern || hasUserDefinedCtor(*vr.varClass))
            return false;
        for(const FieldDecl* f : vr.varClass->fields){
            if(!f || f->isStatic)
                continue;
            if(badFields.find(f->name) != badFields.end())
                return false;
            if(!ContainsStringView(writtenFields, f->name) && !isDefaultFieldUniform(*f, *vr.varClass))
                return false;
        }
        return true;
    };

    for(u32 iter = 0u; iter < 64u; ++iter){
        b8 changed = false;

        for(const VarDeclRecord& vr : varDecls){
            if(outInfo.reassignedLocals.find(vr.stmt) != outInfo.reassignedLocals.end())
                continue;
            const b8 isAlreadyUniform = outInfo.uniformLocals.find(vr.stmt) != outInfo.uniformLocals.end();

            MVector<MStringView> writtenFields(m_arena);
            HashMap<MStringView, u8, MetaArena, MStringViewHash> badFields(m_arena);
            collectLocalFieldWriteStatus(vr, writtenFields, badFields);

            b8 initUniform = false;
            if(vr.stmt->expr){
                initUniform = outInfo.isExprUniform(*vr.stmt->expr, vr.method, vr.ownerClass, m_symbols, m_typeEmitter);
            }
            else if(vr.stmt->isCtorInit && !vr.stmt->arguments.empty()){
                initUniform = true;
                for(const Expr* a : vr.stmt->arguments){
                    if(!a || !outInfo.isExprUniform(*a, vr.method, vr.ownerClass, m_symbols, m_typeEmitter)){
                        initUniform = false;
                        break;
                    }
                }
            }
            else if(vr.varClass){
                const b8 vrNoUserCtor = !vr.varClass->isExtern && !hasUserDefinedCtor(*vr.varClass);
                b8 allFieldsUniform = vrNoUserCtor;
                for(const FieldDecl* f : vr.varClass->fields){
                    if(!f || f->isStatic)
                        continue;
                    if(badFields.find(f->name) != badFields.end()){
                        allFieldsUniform = false;
                        continue;
                    }
                    if(ContainsStringView(writtenFields, f->name)){
                        if(outInfo.uniformLocalFields.try_emplace(SlangUniformFieldKey{ vr.stmt, 0u, f->name }, 1u).second)
                            changed = true;
                    }
                    else if(vrNoUserCtor && isDefaultFieldUniform(*f, *vr.varClass)){
                        if(outInfo.uniformLocalFields.try_emplace(SlangUniformFieldKey{ vr.stmt, 0u, f->name }, 1u).second)
                            changed = true;
                    }
                    else{
                        allFieldsUniform = false;
                    }
                }
                if(allFieldsUniform && !isAlreadyUniform){
                    outInfo.uniformLocals.try_emplace(vr.stmt, 1u);
                    changed = true;
                }
            }

            if(initUniform){
                if(badFields.empty()){
                    if(!isAlreadyUniform){
                        outInfo.uniformLocals.try_emplace(vr.stmt, 1u);
                        changed = true;
                    }
                }
                else if(vr.varClass){
                    for(const FieldDecl* f : vr.varClass->fields){
                        if(f && !f->isStatic && badFields.find(f->name) == badFields.end()){
                            if(outInfo.uniformLocalFields.try_emplace(SlangUniformFieldKey{ vr.stmt, 0u, f->name }, 1u).second)
                                changed = true;
                        }
                    }
                }
            }
            else if(vr.varClass && !isAlreadyUniform){
                const b8 vrClsHasUserCtor = hasUserDefinedCtor(*vr.varClass);
                MVector<const FieldDecl*> varFields(m_arena);
                for(const FieldDecl* f : vr.varClass->fields){
                    if(f && !f->isStatic)
                        varFields.push_back(f);
                }
                const auto markFieldIfNotBad = [&](const MStringView fieldName){
                    if(badFields.find(fieldName) == badFields.end()){
                        if(outInfo.uniformLocalFields.try_emplace(SlangUniformFieldKey{ vr.stmt, 0u, fieldName }, 1u).second)
                            changed = true;
                    }
                };
                for(const MStringView fn : writtenFields){
                    if(badFields.find(fn) == badFields.end())
                        markFieldIfNotBad(fn);
                }
                if(vr.stmt->expr){
                    const Expr& initExpr = *vr.stmt->expr;
                    if(initExpr.kind == ExprKind::Identifier && !initExpr.isBuiltinConstant){
                        if(initExpr.resolvedLocalDecl){
                            for(const FieldDecl* f : varFields){
                                if(outInfo.uniformLocalFields.find({ initExpr.resolvedLocalDecl, 0u, f->name }) != outInfo.uniformLocalFields.end())
                                    markFieldIfNotBad(f->name);
                            }
                        }
                        else if(vr.method){
                            for(usize pi = 0u; pi < vr.method->params.size(); ++pi){
                                if(vr.method->params[pi].name == initExpr.text){
                                    for(const FieldDecl* f : varFields){
                                        if(outInfo.uniformParamFields.find({ vr.method, static_cast<u32>(pi), f->name }) != outInfo.uniformParamFields.end())
                                            markFieldIfNotBad(f->name);
                                    }
                                    break;
                                }
                            }
                        }
                    }
                    else if(initExpr.kind == ExprKind::Call){
                        const MethodDecl* const initCallee = resolveCallTarget(initExpr, vr.method, vr.ownerClass);
                        if(initCallee){
                            if(!initCallee->isExtern && !initCallee->isSlangExtern && initCallee->hasBody){
                                for(const FieldDecl* f : varFields){
                                    if(outInfo.uniformReturnFields.find({ initCallee, 0u, f->name }) != outInfo.uniformReturnFields.end())
                                        markFieldIfNotBad(f->name);
                                }
                            }
                        }
                        else if(!vr.varClass->isExtern && !vrClsHasUserCtor && initExpr.lhs && initExpr.lhs->kind == ExprKind::Identifier){
                            if(m_symbols.findClass(m_symbols.resolveBaseTypeName(initExpr.lhs->text)) == vr.varClass){
                                for(usize fi = 0u; fi < varFields.size() && fi < initExpr.arguments.size(); ++fi){
                                    if(initExpr.arguments[fi] && outInfo.isExprUniform(*initExpr.arguments[fi], vr.method, vr.ownerClass, m_symbols, m_typeEmitter))
                                        markFieldIfNotBad(varFields[fi]->name);
                                }
                            }
                        }
                    }
                }
                else if(vr.stmt->isCtorInit && !vr.stmt->arguments.empty() && !vr.varClass->isExtern && !vrClsHasUserCtor){
                    for(usize fi = 0u; fi < varFields.size() && fi < vr.stmt->arguments.size(); ++fi){
                        if(vr.stmt->arguments[fi] && outInfo.isExprUniform(*vr.stmt->arguments[fi], vr.method, vr.ownerClass, m_symbols, m_typeEmitter))
                            markFieldIfNotBad(varFields[fi]->name);
                    }
                }
            }
        }

        MVector<SlangUniformFieldKey> seenClassFields(m_arena);
        HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> badClassFields(m_arena);
        for(const ClassFieldWriteRecord& cfw : classFieldWrites){
            if(!cfw.targetClass || taintedClasses.find(cfw.targetClass) != taintedClasses.end())
                continue;
            if(cfw.method && reachableMethods.find(cfw.method) == reachableMethods.end())
                continue;
            const SlangUniformFieldKey key{ cfw.targetClass, 0u, cfw.fieldName };
            seenClassFields.push_back(key);
            if(!cfw.rhs
                || cfw.writeDivDepth > cfw.declDivDepth
                || cfw.writeLoopDepth > cfw.declLoopDepth
                || !outInfo.isExprUniform(*cfw.rhs, cfw.method, cfw.ownerClass, m_symbols, m_typeEmitter))
            {
                badClassFields.try_emplace(key, 1u);
            }
        }
        for(const SlangUniformFieldKey& key : seenClassFields){
            if(badClassFields.find(key) == badClassFields.end()){
                if(outInfo.uniformClassFields.try_emplace(key, 1u).second)
                    changed = true;
            }
        }

        for(const CollectedMethod& cm : methods){
            const MethodDecl* m = cm.method;
            if(isEntrypointMethod(cm) || outInfo.escapedFunctions.find(m) != outInfo.escapedFunctions.end())
                continue;
            const auto ccIt = callCounts.find(m);
            if(ccIt == callCounts.end() || ccIt.value() == 0u)
                continue;

            const u64 reassignedMask = getReassignedParamMask(m);
            u64 nextMask = 0ull;
            for(usize pi = 0u; pi < m->params.size() && pi < 64u; ++pi){
                if((reassignedMask & (1ull << pi)) == 0ull)
                    nextMask |= (1ull << pi);
            }
            const b8 canCheckThis = !m->isStatic && cm.ownerClass != nullptr && m->isConst;
            b8 thisUniform = canCheckThis;

            MVector<SlangUniformFieldKey> candidateParamFields(m_arena);
            const auto appendCandidateFields = [&](MVector<SlangUniformFieldKey>& dst, const u32 paramIndex, const ClassDecl& pCls){
                for(const FieldDecl* f : pCls.fields){
                    if(!f || f->isStatic)
                        continue;
                    const SlangUniformFieldKey key{ m, paramIndex, f->name };
                    b8 exists = false;
                    for(const SlangUniformFieldKey& existing : dst){
                        if(existing == key){
                            exists = true;
                            break;
                        }
                    }
                    if(!exists)
                        dst.push_back(key);
                }
            };
            for(usize pi = 0u; pi < m->params.size() && pi < 64u; ++pi){
                if((reassignedMask & (1ull << pi)) != 0ull)
                    continue;
                if(const ClassDecl* pCls = resolveTypeClass(m->params[pi].type)){
                    appendCandidateFields(candidateParamFields, static_cast<u32>(pi), *pCls);
                }
                else{
                    for(const CallSiteRecord& cs : callSites){
                        if(cs.callee != m || reachableMethods.find(cs.caller) == reachableMethods.end())
                            continue;
                        if(pi < cs.args.size() && cs.args[pi]){
                            if(const ClassDecl* argCls = resolveExprClass(*cs.args[pi], cs.caller, cs.callerClass))
                                appendCandidateFields(candidateParamFields, static_cast<u32>(pi), *argCls);
                        }
                    }
                }
            }
            HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> badParamFields(m_arena);

            MVector<SlangUniformFieldKey> candidateThisFields(m_arena);
            HashMap<SlangUniformFieldKey, u8, MetaArena, SlangUniformFieldKeyHash> badThisFields(m_arena);
            if(canCheckThis)
                appendCandidateFields(candidateThisFields, 0u, *cm.ownerClass);

            const auto isFieldExprUniform = [&](const Expr* const arg, const MethodDecl* const caller, const ClassDecl* const callerClass, const MStringView fieldName) -> b8{
                if(!arg)
                    return false;
                if(outInfo.isExprUniform(*arg, caller, callerClass, m_symbols, m_typeEmitter))
                    return true;
                if(arg->kind == ExprKind::ThisMember && arg->text.empty())
                    return caller && outInfo.uniformThisFields.find({ caller, 0u, fieldName }) != outInfo.uniformThisFields.end();
                if(arg->kind == ExprKind::Identifier && !arg->isBuiltinConstant){
                    if(arg->resolvedLocalDecl)
                        return outInfo.uniformLocalFields.find({ arg->resolvedLocalDecl, 0u, fieldName }) != outInfo.uniformLocalFields.end();
                    if(caller){
                        for(usize cpi = 0u; cpi < caller->params.size(); ++cpi){
                            if(caller->params[cpi].name == arg->text)
                                return outInfo.uniformParamFields.find({ caller, static_cast<u32>(cpi), fieldName }) != outInfo.uniformParamFields.end();
                        }
                    }
                }
                if(arg->kind == ExprKind::Call){
                    const MethodDecl* const argCallee = resolveCallTarget(*arg, caller, callerClass);
                    if(argCallee && !argCallee->isExtern && !argCallee->isSlangExtern && argCallee->hasBody){
                        if(outInfo.uniformReturnFields.find({ argCallee, 0u, fieldName }) != outInfo.uniformReturnFields.end())
                            return true;
                    }
                }
                if(const ClassDecl* argCls = resolveExprClass(*arg, caller, callerClass))
                    return outInfo.uniformClassFields.find({ argCls, 0u, fieldName }) != outInfo.uniformClassFields.end();
                return false;
            };

            for(const CallSiteRecord& cs : callSites){
                if(cs.callee != m || reachableMethods.find(cs.caller) == reachableMethods.end())
                    continue;
                const b8 sameOwnerThisCall = (cs.receiver == nullptr) && !m->isStatic && cs.callerClass == cm.ownerClass;
                if(thisUniform){
                    if(cs.receiver){
                        if(!outInfo.isExprUniform(*cs.receiver, cs.caller, cs.callerClass, m_symbols, m_typeEmitter))
                            thisUniform = false;
                    }
                    else if(!sameOwnerThisCall || !cs.caller || outInfo.uniformThisMethods.find(cs.caller) == outInfo.uniformThisMethods.end()){
                        thisUniform = false;
                    }
                }
                for(usize pi = 0u; pi < m->params.size() && pi < 64u; ++pi){
                    const Expr* arg = pi < cs.args.size() ? cs.args[pi] : nullptr;
                    const b8 wholeArgUniform = arg && outInfo.isExprUniform(*arg, cs.caller, cs.callerClass, m_symbols, m_typeEmitter);
                    if(!wholeArgUniform)
                        nextMask &= ~(1ull << pi);
                }
                for(const SlangUniformFieldKey& pf : candidateParamFields){
                    if(badParamFields.find(pf) != badParamFields.end())
                        continue;
                    const Expr* arg = pf.paramIndex < cs.args.size() ? cs.args[pf.paramIndex] : nullptr;
                    if(!isFieldExprUniform(arg, cs.caller, cs.callerClass, pf.fieldName))
                        badParamFields.try_emplace(pf, 1u);
                }
                for(const SlangUniformFieldKey& tf : candidateThisFields){
                    if(badThisFields.find(tf) != badThisFields.end())
                        continue;
                    b8 thisFieldOk = false;
                    if(cs.receiver){
                        thisFieldOk = isFieldExprUniform(cs.receiver, cs.caller, cs.callerClass, tf.fieldName);
                    }
                    else if(sameOwnerThisCall && cs.caller){
                        thisFieldOk = outInfo.uniformThisMethods.find(cs.caller) != outInfo.uniformThisMethods.end()
                            || outInfo.uniformThisFields.find({ cs.caller, 0u, tf.fieldName }) != outInfo.uniformThisFields.end()
                            || (cs.callerClass && outInfo.uniformClassFields.find({ cs.callerClass, 0u, tf.fieldName }) != outInfo.uniformClassFields.end());
                    }
                    if(!thisFieldOk)
                        badThisFields.try_emplace(tf, 1u);
                }
            }

            if(thisUniform && outInfo.uniformThisMethods.try_emplace(m, 1u).second)
                changed = true;
            const u64 prevMask = outInfo.uniformParamMasks[m];
            const u64 mergedMask = prevMask | nextMask;
            if(mergedMask != prevMask){
                outInfo.uniformParamMasks[m] = mergedMask;
                changed = true;
            }
            for(const SlangUniformFieldKey& pf : candidateParamFields){
                if(badParamFields.find(pf) == badParamFields.end()){
                    if(outInfo.uniformParamFields.try_emplace(pf, 1u).second)
                        changed = true;
                }
            }
            for(const SlangUniformFieldKey& tf : candidateThisFields){
                if(badThisFields.find(tf) == badThisFields.end()){
                    if(outInfo.uniformThisFields.try_emplace(tf, 1u).second)
                        changed = true;
                }
            }
        }

        for(const CollectedMethod& cm : methods)
            checkStmtFlow(cm, changed);

        for(const CollectedMethod& cm : methods){
            const MethodDecl* const m = cm.method;
            if(
                isEntrypointMethod(cm)
                || reachableMethods.find(m) == reachableMethods.end()
                || outInfo.escapedFunctions.find(m) != outInfo.escapedFunctions.end()
                || outInfo.returnsUniform.find(m) != outInfo.returnsUniform.end()
                || outInfo.returnsUniformIfArgsUniform.find(m) != outInfo.returnsUniformIfArgsUniform.end()
            )
                continue;

            const auto oldMaskIt = outInfo.uniformParamMasks.find(m);
            const b8 hadOldMask = oldMaskIt != outInfo.uniformParamMasks.end();
            const u64 oldMask = hadOldMask ? oldMaskIt.value() : 0ull;
            const u64 reassignedMask = getReassignedParamMask(m);
            u64 allParamsMask = 0ull;
            for(usize pi = 0u; pi < m->params.size() && pi < 64u; ++pi){
                if((reassignedMask & (1ull << pi)) == 0ull)
                    allParamsMask |= (1ull << pi);
            }
            outInfo.uniformParamMasks[m] = allParamsMask;

            const b8 hadUniformThis = outInfo.uniformThisMethods.find(m) != outInfo.uniformThisMethods.end();
            const b8 candidateThisUniform = !m->isStatic && cm.ownerClass != nullptr && m->isConst;
            if(candidateThisUniform && !hadUniformThis)
                outInfo.uniformThisMethods.try_emplace(m, 1u);

            MVector<const Stmt*> addedTempLocals(m_arena);
            for(u32 lp = 0u; lp < 16u; ++lp){
                b8 localAdded = false;
                for(const VarDeclRecord& vr : varDecls){
                    if(vr.method != m)
                        continue;
                    if(outInfo.reassignedLocals.find(vr.stmt) != outInfo.reassignedLocals.end())
                        continue;
                    if(outInfo.uniformLocals.find(vr.stmt) != outInfo.uniformLocals.end())
                        continue;
                    b8 initUniform = false;
                    if(vr.stmt->expr){
                        initUniform = outInfo.isExprUniform(*vr.stmt->expr, vr.method, vr.ownerClass, m_symbols, m_typeEmitter);
                    }
                    else if(vr.stmt->isCtorInit && !vr.stmt->arguments.empty()){
                        initUniform = true;
                        for(const Expr* a : vr.stmt->arguments){
                            if(!a || !outInfo.isExprUniform(*a, vr.method, vr.ownerClass, m_symbols, m_typeEmitter)){
                                initUniform = false;
                                break;
                            }
                        }
                    }
                    else if(vr.varClass && !vr.varClass->isExtern && !hasUserDefinedCtor(*vr.varClass)){
                        MVector<MStringView> writtenFields(m_arena);
                        HashMap<MStringView, u8, MetaArena, MStringViewHash> badFields(m_arena);
                        collectLocalFieldWriteStatus(vr, writtenFields, badFields);
                        initUniform = areAllDefaultCtorFieldsUniform(vr, writtenFields, badFields);
                    }
                    if(initUniform){
                        outInfo.uniformLocals.try_emplace(vr.stmt, 1u);
                        addedTempLocals.push_back(vr.stmt);
                        localAdded = true;
                    }
                }
                if(!localAdded)
                    break;
            }

            if(hasUniformReturnFlow(cm)){
                outInfo.returnsUniformIfArgsUniform.try_emplace(m, 1u);
                changed = true;
            }

            for(const Stmt* const s : addedTempLocals)
                outInfo.uniformLocals.erase(s);
            if(candidateThisUniform && !hadUniformThis)
                outInfo.uniformThisMethods.erase(m);
            if(hadOldMask)
                outInfo.uniformParamMasks[m] = oldMask;
            else
                outInfo.uniformParamMasks.erase(m);
        }

        if(!changed)
            break;
    }
}

void SlangDeclEmitter::recordCompiledEntrypoint(const MStringView entryPoint, const u32 capabilityMask)const{
    if(!m_outMetadata)
        return;
    CompiledShaderEntrypointInfo& info = m_outMetadata->entrypoints.emplace_back(m_arena);
    info.entryPoint.assign(entryPoint.data(), entryPoint.size());
    info.capabilityMask = capabilityMask;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

