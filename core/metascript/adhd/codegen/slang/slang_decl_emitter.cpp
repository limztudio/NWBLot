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
    b8 needFloat3x3Inverse = false;
    b8 needDouble3x3Inverse = false;
    b8 needLengthSq = false;
    b8 needNormalize = false;
    b8 needDivideUp = false;
    b8 needAlignUp = false;
    b8 needLowestSetBit = false;
    b8 needCountTrailingZeros = false;
    b8 needCountSetBits = false;
    b8 needMatSplat = false;
    b8 needMatPromote4x4 = false;
    b8 needArrayFill = false;
    b8 needArraySize = false;
    u8 mixedVecMask = 0u;
};

[[nodiscard]] b8 SubscriptParamsEquivalent(const MethodDecl& a, const MethodDecl& b, const SymbolTable& symbols)noexcept{
    if(a.params.size() != b.params.size())
        return false;
    const TypeComparator cmp(symbols);
    for(usize i = 0u; i < a.params.size(); ++i){
        const ParamPassingMode::Enum modeA = (a.params[i].mode == ParamPassingMode::None) ? ParamPassingMode::In : a.params[i].mode;
        const ParamPassingMode::Enum modeB = (b.params[i].mode == ParamPassingMode::None) ? ParamPassingMode::In : b.params[i].mode;
        if(modeA != modeB)
            return false;
        if(!a.params[i].type || !b.params[i].type || !cmp.areEquivalentIgnoringRefMode(a.params[i].type, b.params[i].type))
            return false;
    }
    return true;
}

void ScanStmtForSlangHelpers(const Stmt& stmt, const SymbolTable& symbols, SlangHelperNeeds& out)noexcept;

void ScanTypeRefForSlangHelpers(const TypeRef& type, const SymbolTable& symbols, SlangHelperNeeds& out)noexcept{
    const TypeRef* unw = symbols.unwrapTypeAlias(&type);
    const TypeRef& eff = unw ? *unw : type;
    const MStringView baseName = symbols.resolveBaseTypeName(eff.name);
    if(baseName == "f32x3_i32") out.mixedVecMask |= 1u;
    else if(baseName == "f32x3_u32") out.mixedVecMask |= 2u;
    else if(baseName == "f64x3_i64") out.mixedVecMask |= 4u;
    else if(baseName == "f64x3_u64") out.mixedVecMask |= 8u;
    for(const TypeArg& targ : eff.templateArgs){
        if(targ.type)
            ScanTypeRefForSlangHelpers(*targ.type, symbols, out);
    }
    if(eff.isFuncType){
        if(eff.funcReturnType)
            ScanTypeRefForSlangHelpers(*eff.funcReturnType, symbols, out);
        for(const FuncParamType& p : eff.funcParams){
            if(p.type)
                ScanTypeRefForSlangHelpers(*p.type, symbols, out);
        }
    }
}

void ScanExprForSlangHelpers(const Expr& expr, const SymbolTable& symbols, SlangHelperNeeds& out)noexcept{
    if(expr.targetType)
        ScanTypeRefForSlangHelpers(*expr.targetType, symbols, out);
    if(expr.cachedTypeRef)
        ScanTypeRefForSlangHelpers(*expr.cachedTypeRef, symbols, out);
    for(const TypeArg& targ : expr.callTemplateArgs){
        if(targ.type)
            ScanTypeRefForSlangHelpers(*targ.type, symbols, out);
    }
    if(expr.kind == ExprKind::Call && expr.lhs){
        if(expr.lhs->kind == ExprKind::MemberAccess && expr.lhs->lhs){
            const TypeRef* recv = expr.lhs->lhs->cachedTypeRef ? symbols.unwrapTypeAlias(expr.lhs->lhs->cachedTypeRef) : nullptr;
            if(recv && symbols.resolveBaseTypeName(recv->name) == "Array"){
                if(expr.lhs->text == "fill")
                    out.needArrayFill = true;
                else if((expr.lhs->text == "size" || expr.lhs->text == "empty") && !SlangExprEmitter::IsPureArrayReceiverExpr(expr.lhs->lhs))
                    out.needArraySize = true;
            }
        }
        if(expr.lhs->kind == ExprKind::Identifier){
            if(expr.isBuiltinCall){
                if(expr.lhs->text == "Inverse" && !expr.arguments.empty() && expr.arguments[0]){
                    const BuiltinSimdMatrixInfo* matInfo = FindBuiltinSimdMatrixType(expr.arguments[0]->resolvedSimdType);
                    if(!matInfo && expr.arguments[0]->cachedTypeRef){
                        const TypeRef* unw = symbols.unwrapTypeAlias(expr.arguments[0]->cachedTypeRef);
                        const MStringView bn = symbols.resolveBaseTypeName(unw ? unw->name : expr.arguments[0]->cachedTypeRef->name);
                        matInfo = FindBuiltinSimdMatrixType(bn);
                    }
                    if(matInfo && matInfo->elemCount == 9u){
                        if(matInfo->isDoubleReg)
                            out.needDouble3x3Inverse = true;
                        else
                            out.needFloat3x3Inverse = true;
                    }
                    else if(matInfo && matInfo->isDoubleReg)
                        out.needDoubleInverse = true;
                    else
                        out.needFloatInverse = true;
                }
                else if(expr.lhs->text == "LengthSq"){
                    out.needLengthSq = true;
                }
                else if(expr.lhs->text == "Normalize"){
                    out.needNormalize = true;
                }
                else if(expr.lhs->text == "DivideUp"){
                    out.needDivideUp = true;
                }
                else if(expr.lhs->text == "AlignUp"){
                    out.needAlignUp = true;
                }
                else if(expr.lhs->text == "LowestSetBit"){
                    out.needLowestSetBit = true;
                }
                else if(expr.lhs->text == "CountTrailingZeros"){
                    out.needCountTrailingZeros = true;
                }
                else if(expr.lhs->text == "CountSetBits"){
                    out.needCountSetBits = true;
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
    }
    if(expr.lhs)
        ScanExprForSlangHelpers(*expr.lhs, symbols, out);
    if(expr.rhs)
        ScanExprForSlangHelpers(*expr.rhs, symbols, out);
    for(const Expr* arg : expr.arguments){
        if(arg)
            ScanExprForSlangHelpers(*arg, symbols, out);
    }
    for(const ParamDecl& lp : expr.lambdaParams){
        if(lp.type)
            ScanTypeRefForSlangHelpers(*lp.type, symbols, out);
    }
    if(expr.lambdaReturnType)
        ScanTypeRefForSlangHelpers(*expr.lambdaReturnType, symbols, out);
    for(const Stmt* s : expr.lambdaBody){
        if(s)
            ScanStmtForSlangHelpers(*s, symbols, out);
    }
}

void ScanStmtForSlangHelpers(const Stmt& stmt, const SymbolTable& symbols, SlangHelperNeeds& out)noexcept{
    if(stmt.varType)
        ScanTypeRefForSlangHelpers(*stmt.varType, symbols, out);
    if(stmt.inferredAutoType)
        ScanTypeRefForSlangHelpers(*stmt.inferredAutoType, symbols, out);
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
        "static uint8_t __adhd_divide_up_u8(in uint8_t v, in uint8_t d){ if(v == uint8_t(0) || d == uint8_t(0)) return uint8_t(0); return uint8_t(1u + (uint(v) - 1u) / uint(d)); }\r\n"
        "static int8_t __adhd_divide_up_i8(in int8_t v, in int8_t d){ if(v == int8_t(0) || d == int8_t(0)) return int8_t(0); return int8_t(1 + (int(v) - 1) / int(d)); }\r\n"
        "static uint16_t __adhd_divide_up_u16(in uint16_t v, in uint16_t d){ if(v == uint16_t(0) || d == uint16_t(0)) return uint16_t(0); return uint16_t(1u + (uint(v) - 1u) / uint(d)); }\r\n"
        "static int16_t __adhd_divide_up_i16(in int16_t v, in int16_t d){ if(v == int16_t(0) || d == int16_t(0)) return int16_t(0); return int16_t(1 + (int(v) - 1) / int(d)); }\r\n"
        "static uint __adhd_divide_up_u32(in uint v, in uint d){ if(v == 0u || d == 0u) return 0u; return 1u + ((v - 1u) / d); }\r\n"
        "static int __adhd_divide_up_i32(in int v, in int d){ if(v == 0 || d == 0) return 0; return 1 + ((v - 1) / d); }\r\n"
        "static uint64_t __adhd_divide_up_u64(in uint64_t v, in uint64_t d){ if(v == 0ull || d == 0ull) return 0ull; return 1ull + ((v - 1ull) / d); }\r\n"
        "static int64_t __adhd_divide_up_i64(in int64_t v, in int64_t d){ if(v == 0ll || d == 0ll) return 0ll; return 1ll + ((v - 1ll) / d); }\r\n"
        "#endif\r\n\r\n"
    );
}

void EmitSlangAlignUpHelpers(MString& out){
    out.append(
        "#ifndef __ADHD_ALIGN_UP_DEFINED\r\n"
        "#define __ADHD_ALIGN_UP_DEFINED\r\n"
        "static uint8_t __adhd_align_up_u8(in uint8_t v, in uint8_t a){ if(a == uint8_t(0)) return v; uint r = uint(v) % uint(a); return r == 0u ? v : uint8_t(uint(v) + (uint(a) - r)); }\r\n"
        "static int8_t __adhd_align_up_i8(in int8_t v, in int8_t a){ if(a == int8_t(0)) return v; int r = int(v) % int(a); return r == 0 ? v : int8_t(int(v) + (int(a) - r)); }\r\n"
        "static uint16_t __adhd_align_up_u16(in uint16_t v, in uint16_t a){ if(a == uint16_t(0)) return v; uint r = uint(v) % uint(a); return r == 0u ? v : uint16_t(uint(v) + (uint(a) - r)); }\r\n"
        "static int16_t __adhd_align_up_i16(in int16_t v, in int16_t a){ if(a == int16_t(0)) return v; int r = int(v) % int(a); return r == 0 ? v : int16_t(int(v) + (int(a) - r)); }\r\n"
        "static uint __adhd_align_up_u32(in uint v, in uint a){ if(a == 0u) return v; return v + ((a - (v % a)) % a); }\r\n"
        "static int __adhd_align_up_i32(in int v, in int a){ if(a == 0) return v; return v + ((a - (v % a)) % a); }\r\n"
        "static uint64_t __adhd_align_up_u64(in uint64_t v, in uint64_t a){ if(a == 0ull) return v; return v + ((a - (v % a)) % a); }\r\n"
        "static int64_t __adhd_align_up_i64(in int64_t v, in int64_t a){ if(a == 0ll) return v; return v + ((a - (v % a)) % a); }\r\n"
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
    struct MixedVecEmitDesc{
        u8 bit;
        MStringView guard;
        MStringView structName;
        MStringView xyzScalar;
        MStringView wScalar;
        MStringView vec4Type;
        MStringView zeroLit;
    };
    static constexpr Array<MixedVecEmitDesc, 4> s_MixedDescs = {{
        { 1u, "__ADHD_F32X3_I32_DEFINED", "__AdhdF32x3I32", "float", "int", "float4", "0.0f" },
        { 2u, "__ADHD_F32X3_U32_DEFINED", "__AdhdF32x3U32", "float", "uint", "float4", "0.0f" },
        { 4u, "__ADHD_F64X3_I64_DEFINED", "__AdhdF64x3I64", "double", "int64_t", "double4", "0.0" },
        { 8u, "__ADHD_F64X3_U64_DEFINED", "__AdhdF64x3U64", "double", "uint64_t", "double4", "0.0" },
    }};
    for(const MixedVecEmitDesc& d : s_MixedDescs){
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
        out.append("    uint atomicMul(uint i, uint value) { uint off = ").append(offsetPrefix).append("i * 4u; uint slotIdx = NonUniformResourceIndex(slot); uint cur = ").append(arrName).append("[slotIdx].Load(off); for(;;) { uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, cur, cur * value, prev); if(prev == cur) return prev; cur = prev; } }\r\n");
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
        out.append("    int atomicMul(uint i, int value) { uint off = ").append(offsetPrefix).append("i * 4u; uint slotIdx = NonUniformResourceIndex(slot); uint cur = ").append(arrName).append("[slotIdx].Load(off); for(;;) { int nextVal = asint(cur) * value; uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, cur, asuint(nextVal), prev); if(prev == cur) return asint(prev); cur = prev; } }\r\n");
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
        out.append("    uint64_t atomicMul(uint i, uint64_t value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = NonUniformResourceIndex(slot); uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, cur * value, prev); if(prev == cur) return prev; cur = prev; } }\r\n");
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
        out.append("    int64_t atomicMul(uint i, int64_t value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = NonUniformResourceIndex(slot); uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { int64_t nextVal = int64_t(cur) * value; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, uint64_t(nextVal), prev); if(prev == cur) return int64_t(prev); cur = prev; } }\r\n");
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
        out.append("    float atomicAdd(uint i, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
            .append(arrName).append("[NonUniformResourceIndex(slot)]); InterlockedAdd(__fb[(")
            .append(offsetPrefix).append("i * 4u) >> 2u], value, prev); return prev; }\r\n");
        out.append("    float atomicMul(uint i, float value) { uint off = ").append(offsetPrefix).append("i * 4u; uint slotIdx = NonUniformResourceIndex(slot); uint cur = ").append(arrName).append("[slotIdx].Load(off); for(;;) { float nextVal = asfloat(cur) * value; uint prev = 0u; ").append(arrName).append("[slotIdx].InterlockedCompareExchange(off, cur, asuint(nextVal), prev); if(prev == cur) return asfloat(prev); cur = prev; } }\r\n");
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

        // double specialization
        out.append("extension ").append(structName).append("<double>\r\n{\r\n");
        out.append("    double atomicAdd(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = NonUniformResourceIndex(slot); uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { double nextVal = bit_cast<double>(cur) + value; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
        out.append("    double atomicMul(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = NonUniformResourceIndex(slot); uint64_t cur = ").append(arrName).append("[slotIdx].Load<uint64_t>(off); for(;;) { double nextVal = bit_cast<double>(cur) * value; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
        out.append("    double atomicMin(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = NonUniformResourceIndex(slot); for(;;) { double cur = bit_cast<double>(").append(arrName).append("[slotIdx].Load<uint64_t>(off)); if(!(value < cur)) return cur; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
        out.append("    double atomicMax(uint i, double value) { uint off = ").append(offsetPrefix).append("i * 8u; uint slotIdx = NonUniformResourceIndex(slot); for(;;) { double cur = bit_cast<double>(").append(arrName).append("[slotIdx].Load<uint64_t>(off)); if(!(value > cur)) return cur; uint64_t prev = 0ull; ").append(arrName).append("[slotIdx].InterlockedCompareExchange64(off, bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
        out.append("    double atomicExchange(uint i, double value) { uint64_t prev = 0ull; ").append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedExchange64(").append(offsetPrefix).append("i * 8u, bit_cast<uint64_t>(value), prev); return bit_cast<double>(prev); }\r\n");
        out.append("    double atomicCompareExchange(uint i, double compareValue, double newValue) { uint64_t prev = 0ull; ").append(arrName).append("[NonUniformResourceIndex(slot)].InterlockedCompareExchange64(").append(offsetPrefix).append("i * 8u, bit_cast<uint64_t>(compareValue), bit_cast<uint64_t>(newValue), prev); return bit_cast<double>(prev); }\r\n");
        out.append("};\r\n\r\n");

        // half specialization (32-bit word CAS avoids Int16 SPIR-V capability)
        out.append("extension ").append(structName).append("<half>\r\n{\r\n");
        const auto emitHalfCasMethod = [&](const MStringView methodName, const MStringView exprBody){
            out.append("    half ").append(methodName).append("(uint i, half value) { uint byteOff = ").append(offsetPrefix)
                .append("i * 2u; uint wordOff = byteOff & ~3u; uint shift = (byteOff & 2u) * 8u; uint mask = ~(0xffffu << shift); uint slotIdx = NonUniformResourceIndex(slot); uint curWord = ")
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
        out.append("    half atomicCompareExchange(uint i, half compareValue, half newValue) { uint byteOff = ").append(offsetPrefix)
            .append("i * 2u; uint wordOff = byteOff & ~3u; uint shift = (byteOff & 2u) * 8u; uint mask = ~(0xffffu << shift); uint cmpBits = f32tof16(float(compareValue)) & 0xffffu; uint newBits = f32tof16(float(newValue)) & 0xffffu; uint slotIdx = NonUniformResourceIndex(slot); uint curWord = ")
            .append(arrName).append("[slotIdx].Load(wordOff); for(;;) { uint curBits = (curWord >> shift) & 0xffffu; if(curBits != cmpBits) return half(f16tof32(curBits)); uint nextWord = (curWord & mask) | (newBits << shift); uint prevWord = 0u; ")
            .append(arrName).append("[slotIdx].InterlockedCompareExchange(wordOff, curWord, nextWord, prevWord); if(prevWord == curWord) return half(f16tof32(curBits)); curWord = prevWord; } }\r\n");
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
        out.append("    float atomicAddF32(uint byteOffset, float value) { float prev = 0.0f; let __fb = __getEquivalentStructuredBuffer<float>(")
            .append(arrName).append("[NonUniformResourceIndex(slot)]); InterlockedAdd(__fb[byteOffset >> 2u], value, prev); return prev; }\r\n");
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
        const MStringView bitsT = (intT == "uint64_t" || intT == "int64_t") ? MStringView("uint64_t") : MStringView("uint");
        out.append("extension __AdhdGpuPtrRW<").append(intT).append(">\r\n{\r\n");
        for(const PtrAtomicOpPair& op : kPtrIntOps){
            out.append("    ").append(intT).append(" ").append(op.method).append("(uint i, ").append(intT).append(" value) { ")
                .append(intT).append(" prev = ").append(intT).append("(0); ")
                .append(op.intrinsic).append("(Ptr<").append(intT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], value, prev); return prev; }\r\n");
        }
        out.append("    ").append(intT).append(" atomicMul(uint i, ").append(intT).append(" value) { ")
            .append(bitsT).append(" cur = Ptr<").append(bitsT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { ")
            .append(intT).append(" nextVal = ").append(intT).append("(cur) * value; ").append(bitsT).append(" prev = ").append(bitsT).append("(0); ")
            .append("InterlockedCompareExchange(Ptr<").append(bitsT).append(", Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, ").append(bitsT).append("(nextVal), prev); if(prev == cur) return ").append(intT).append("(prev); cur = prev; } }\r\n");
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
    out.append("    float atomicMul(uint i, float value) { uint cur = Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { float nextVal = asfloat(cur) * value; uint prev = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, asuint(nextVal), prev); if(prev == cur) return asfloat(prev); cur = prev; } }\r\n");
    out.append("    float atomicExchange(uint i, float value) { uint prev = 0u; InterlockedExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], asuint(value), prev); return asfloat(prev); }\r\n");
    out.append("    float atomicCompareExchange(uint i, float compareValue, float newValue) { uint prev = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], asuint(compareValue), asuint(newValue), prev); return asfloat(prev); }\r\n");
    out.append("};\r\n\r\n");
    out.append("extension __AdhdGpuPtrRW<double>\r\n{\r\n");
    out.append("    double atomicAdd(uint i, double value) { uint64_t cur = Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { double nextVal = bit_cast<double>(cur) + value; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
    out.append("    double atomicMul(uint i, double value) { uint64_t cur = Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]; for(;;) { double nextVal = bit_cast<double>(cur) * value; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], cur, bit_cast<uint64_t>(nextVal), prev); if(prev == cur) return bit_cast<double>(prev); cur = prev; } }\r\n");
    out.append("    double atomicMin(uint i, double value) { for(;;) { double cur = bit_cast<double>(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]); if(!(value < cur)) return cur; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
    out.append("    double atomicMax(uint i, double value) { for(;;) { double cur = bit_cast<double>(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i]); if(!(value > cur)) return cur; uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(cur), bit_cast<uint64_t>(value), prev); if(prev == bit_cast<uint64_t>(cur)) return bit_cast<double>(prev); } }\r\n");
    out.append("    double atomicExchange(uint i, double value) { uint64_t prev = 0ull; InterlockedExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(value), prev); return bit_cast<double>(prev); }\r\n");
    out.append("    double atomicCompareExchange(uint i, double compareValue, double newValue) { uint64_t prev = 0ull; InterlockedCompareExchange(Ptr<uint64_t, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(address)[i], bit_cast<uint64_t>(compareValue), bit_cast<uint64_t>(newValue), prev); return bit_cast<double>(prev); }\r\n");
    out.append("};\r\n\r\n");
    out.append("extension __AdhdGpuPtrRW<half>\r\n{\r\n");
    const auto emitPtrHalfCasMethod = [&](const MStringView methodName, const MStringView exprBody){
        out.append("    half ").append(methodName).append("(uint i, half value) { uint64_t byteAddr = address + uint64_t(i) * 2ull; uint64_t wordAddr = byteAddr & ~3ull; uint shift = uint(byteAddr & 2ull) * 8u; uint mask = ~(0xffffu << shift); uint curWord = Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u]; for(;;) { half cur = half(f16tof32((curWord >> shift) & 0xffffu)); ")
            .append(exprBody)
            .append(" uint nextBits = f32tof16(float(nextVal)) & 0xffffu; uint nextWord = (curWord & mask) | (nextBits << shift); uint prevWord = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u], curWord, nextWord, prevWord); if(prevWord == curWord) return cur; curWord = prevWord; } }\r\n");
    };
    emitPtrHalfCasMethod("atomicAdd", "half nextVal = cur + value;");
    emitPtrHalfCasMethod("atomicMul", "half nextVal = cur * value;");
    emitPtrHalfCasMethod("atomicMin", "if(!(value < cur)) return cur; half nextVal = value;");
    emitPtrHalfCasMethod("atomicMax", "if(!(value > cur)) return cur; half nextVal = value;");
    emitPtrHalfCasMethod("atomicExchange", "half nextVal = value;");
    out.append("    half atomicCompareExchange(uint i, half compareValue, half newValue) { uint64_t byteAddr = address + uint64_t(i) * 2ull; uint64_t wordAddr = byteAddr & ~3ull; uint shift = uint(byteAddr & 2ull) * 8u; uint mask = ~(0xffffu << shift); uint cmpBits = f32tof16(float(compareValue)) & 0xffffu; uint newBits = f32tof16(float(newValue)) & 0xffffu; uint curWord = Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u]; for(;;) { uint curBits = (curWord >> shift) & 0xffffu; if(curBits != cmpBits) return half(f16tof32(curBits)); uint nextWord = (curWord & mask) | (newBits << shift); uint prevWord = 0u; InterlockedCompareExchange(Ptr<uint, Access.ReadWrite, AddressSpace.Device, ScalarDataLayout>(wordAddr)[0u], curWord, nextWord, prevWord); if(prevWord == curWord) return half(f16tof32(curBits)); curWord = prevWord; } }\r\n");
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
            gatherRetType = BuiltinTypeSemantics::ResolveGpuTextureGatherVectorTypeName(elemBase, {}, true);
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
            m_out.append("__adhd_gpu_ro_buffers[NonUniformResourceIndex(__adhd_spill_").append(m_owner);
            m_out.append(".__adhd_params_slot)].Load(__adhd_spill_").append(m_owner).append(".__adhd_params_byteOffset + (offset & ~3u))");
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
            if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(*p.type, m_symbols, GpuDataLayoutKind::Scalar, size, align))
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
        if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(effective, m_symbols, GpuDataLayoutKind::Scalar, size, align))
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
                if(!GpuPartitionAnalyzer::ComputeGpuTypeLayout(*ft, m_symbols, GpuDataLayoutKind::Scalar, fieldSize, fieldAlign))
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


void SlangDeclEmitter::emitGlobalConstDecl(MString& out, const Stmt& decl, const u32 indent)const{
    m_lineTracker.emitLine(out, decl.span);
    const TypeRef* effectiveType = (decl.varType && !decl.varType->isAuto) ? decl.varType : decl.inferredAutoType;
    EmitCodegenIndent(out, indent);
    if(decl.isSpecConst){
        out.append("[[vk::constant_id(");
        AppendUnsignedDecimal(out, decl.specConstId);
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

void SlangDeclEmitter::emitFieldDefaultInits(MString& out, const ClassDecl& decl, const b8 onlyDefaulted, const u32 indent)const{
    const auto& fields = (decl.templateParams.empty() && !decl.orderedFields.empty()) ? decl.orderedFields : decl.fields;
    for(const FieldDecl* field : fields){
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
        if(!fields.empty())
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
            m_exprEmitter.setOwnerClass(ownerClass);
            m_stmtEmitter.emitStatementList(out, getMethod->body, indent + 2u);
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
                m_exprEmitter.setOwnerClass(ownerClass);
                m_stmtEmitter.setSubscriptRewriteReturnAsSet(true);
                m_stmtEmitter.emitStatementList(out, setMethod->body, indent + 2u);
                m_stmtEmitter.setSubscriptRewriteReturnAsSet(false);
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

    if(method.returnType)
        m_typeEmitter.emitType(out, *method.returnType);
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
            if(!method.params.empty()){
                MString plist(m_arena);
                m_typeEmitter.emitParamList(plist, method.params);
                if(plist.size() > 2u){
                    if(needComma)
                        out.append(", ");
                    needComma = true;
                    out.append(plist.data() + 1u, plist.size() - 2u);
                }
            }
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
        __hidden_adhd_slang_decl_emitter::AppendKernelSemanticParams(out, method.deducedKernelSemanticMask, needComma);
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
        MString& outInterfaceText
    ) -> usize{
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
                np.mode = ParamPassingMode::In;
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
        return matchedIdx;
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
                sp.mode = (fp.mode == ParamPassingMode::None) ? ParamPassingMode::In : fp.mode;
                sp.type = fp.type;
                sigParams.push_back(sp);
            }
            MString ifaceText(m_arena);
            const usize sigIdx = registerFuncSig(
                unw->funcReturnType,
                Span<const ParamDecl>(sigParams.data(), sigParams.size()),
                Span<const TemplateParamDecl>(ownerTps.data(), ownerTps.size()),
                {},
                {},
                ifaceText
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
                        (void)regFuncSig(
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
                        (void)regFuncSig(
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
        if((semMask & KernelSemanticBit::DispatchThreadId) != 0u){
            EmitCodegenIndent(out, fieldIndent);
            out.append("uint3 __adhd_tid;\r\n");
        }
        if((semMask & KernelSemanticBit::GroupThreadId) != 0u){
            EmitCodegenIndent(out, fieldIndent);
            out.append("uint3 __adhd_gtid;\r\n");
        }
        if((semMask & KernelSemanticBit::GroupId) != 0u){
            EmitCodegenIndent(out, fieldIndent);
            out.append("uint3 __adhd_gid;\r\n");
        }
        if((semMask & KernelSemanticBit::GroupIndex) != 0u){
            EmitCodegenIndent(out, fieldIndent);
            out.append("uint __adhd_gidx;\r\n");
        }
    };

    const auto appendSemInitBody = [&](const u8 semMask, const u32 bodyIndent){
        if((semMask & KernelSemanticBit::DispatchThreadId) != 0u){ EmitCodegenIndent(out, bodyIndent); out.append("__adhd_tid = __in_tid;\r\n"); }
        if((semMask & KernelSemanticBit::GroupThreadId) != 0u){ EmitCodegenIndent(out, bodyIndent); out.append("__adhd_gtid = __in_gtid;\r\n"); }
        if((semMask & KernelSemanticBit::GroupId) != 0u){ EmitCodegenIndent(out, bodyIndent); out.append("__adhd_gid = __in_gid;\r\n"); }
        if((semMask & KernelSemanticBit::GroupIndex) != 0u){ EmitCodegenIndent(out, bodyIndent); out.append("__adhd_gidx = __in_gidx;\r\n"); }
    };
    const auto appendSemCtorParams = [&](const u8 semMask, b8& needParamComma){
        if((semMask & KernelSemanticBit::DispatchThreadId) != 0u){ if(needParamComma) out.append(", "); needParamComma = true; out.append("uint3 __in_tid"); }
        if((semMask & KernelSemanticBit::GroupThreadId) != 0u){ if(needParamComma) out.append(", "); needParamComma = true; out.append("uint3 __in_gtid"); }
        if((semMask & KernelSemanticBit::GroupId) != 0u){ if(needParamComma) out.append(", "); needParamComma = true; out.append("uint3 __in_gid"); }
        if((semMask & KernelSemanticBit::GroupIndex) != 0u){ if(needParamComma) out.append(", "); needParamComma = true; out.append("uint __in_gidx"); }
    };

    for(const SlangFreeFnWrapperEntry& fw : registry.freeFnWrappers){
        if(!fw.fn || MStringView(fw.declNamespace.data(), fw.declNamespace.size()) != targetNs)
            continue;
        const MethodDecl& fn = *fw.fn;
        const u8 fnSemMask = (!fn.isConstructor && !fn.isSlangExtern && !SymbolTable::IsShaderEntrypoint(fn))
            ? fn.deducedKernelSemanticMask
            : KernelSemanticBit::None;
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
        __hidden_adhd_slang_decl_emitter::AppendKernelSemanticArgs(out, fnSemMask, needArgComma);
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
            if(cap.capturedSourceIsConst && (hk == GpuHandleKind::Span || hk == GpuHandleKind::Buffer || hk == GpuHandleKind::Ptr)){
                const TypeRef* elemType = !eff.templateArgs.empty() ? eff.templateArgs[0].type : nullptr;
                m_typeEmitter.emitGpuHandleType(out, hk, ParamPassingMode::In, elemType);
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

        m_exprEmitter.setOwnerClass(lam.ownerClass);
        m_exprEmitter.setLambdaThisRemap(true);
        m_exprEmitter.setActiveCallableInstIndex(lam.instIndex);
        m_exprEmitter.setGroupSharedRemap(nullptr);
        m_exprEmitter.setForRangeRemap(nullptr);
        m_stmtEmitter.emitStatementList(out, expr.lambdaBody, indent + 2u);
        m_exprEmitter.setLambdaThisRemap(false);
        m_exprEmitter.setActiveCallableInstIndex(-1);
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
    const auto scanCallableHelpers = [&](const MethodDecl& fn){
        if(fn.returnType)
            __hidden_adhd_slang_decl_emitter::ScanTypeRefForSlangHelpers(*fn.returnType, m_symbols, helperNeeds);
        for(const ParamDecl& p : fn.params){
            if(p.type)
                __hidden_adhd_slang_decl_emitter::ScanTypeRefForSlangHelpers(*p.type, m_symbols, helperNeeds);
        }
        for(const Stmt* s : fn.body){
            if(s) __hidden_adhd_slang_decl_emitter::ScanStmtForSlangHelpers(*s, m_symbols, helperNeeds);
        }
    };
    for(const Stmt* gc : unit.globalConstants){
        if(gc && gc->isGpuReachable && !gc->isExtern)
            __hidden_adhd_slang_decl_emitter::ScanStmtForSlangHelpers(*gc, m_symbols, helperNeeds);
    }
    for(const ShaderGlobalDecl* sg : unit.shaderGlobals){
        if(sg && sg->isGpuReachable && sg->type)
            __hidden_adhd_slang_decl_emitter::ScanTypeRefForSlangHelpers(*sg->type, m_symbols, helperNeeds);
    }
    for(const ClassDecl* cls : unit.classes){
        if(!cls || !cls->isGpuReachable || (cls->isExtern && !cls->isSlangStruct))
            continue;
        for(const FieldDecl* field : cls->fields){
            if(field && field->type)
                __hidden_adhd_slang_decl_emitter::ScanTypeRefForSlangHelpers(*field->type, m_symbols, helperNeeds);
            if(field && field->defaultExpr)
                __hidden_adhd_slang_decl_emitter::ScanExprForSlangHelpers(*field->defaultExpr, m_symbols, helperNeeds);
        }
        for(const MethodDecl* method : cls->methods){
            if(method && method->isGpuReachable && !method->isExtern)
                scanCallableHelpers(*method);
        }
    }
    for(const MethodDecl* fn : unit.freeFunctions){
        if(fn && fn->isGpuReachable && !fn->isExtern)
            scanCallableHelpers(*fn);
    }
    for(const InterfaceDecl* iface : unit.interfaces){
        if(!iface || !iface->isGpuReachable || iface->isExtern)
            continue;
        for(const MethodDecl* method : iface->methods){
            if(method)
                scanCallableHelpers(*method);
        }
    }
    for(const GpuTemplateInstantiation* inst : unit.gpuTemplateInstantiations){
        if(!inst || inst->isImported)
            continue;
        if(inst->concreteKernel && inst->concreteKernel->isGpuReachable)
            scanCallableHelpers(*inst->concreteKernel);
        if(inst->concretePipeline && inst->concretePipeline->isGpuReachable){
            for(const MethodDecl* cm : inst->concretePipeline->methods){
                if(cm && cm->isGpuReachable)
                    scanCallableHelpers(*cm);
            }
        }
    }
    if(helperNeeds.mixedVecMask != 0u)
        __hidden_adhd_slang_decl_emitter::EmitSlangMixedVectorHelpers(out, helperNeeds.mixedVecMask);
    if(helperNeeds.needArrayFill)
        __hidden_adhd_slang_decl_emitter::EmitSlangArrayFillHelper(out);
    if(helperNeeds.needArraySize)
        __hidden_adhd_slang_decl_emitter::EmitSlangArraySizeHelper(out);
    if(helperNeeds.needFloatInverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_F_DEFINED", "__adhd_matrix_inverse_f", "float", "float4x4", "1.0f");
    if(helperNeeds.needDoubleInverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrixInverseHelper(out, "__ADHD_MATRIX_INVERSE_D_DEFINED", "__adhd_matrix_inverse_d", "double", "double4x4", "1.0");
    if(helperNeeds.needFloat3x3Inverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrix3x3InverseHelper(out, "__ADHD_MATRIX_INVERSE_F3_DEFINED", "__adhd_matrix_inverse_f3", "float", "float3", "float3x3", "1.0f");
    if(helperNeeds.needDouble3x3Inverse)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatrix3x3InverseHelper(out, "__ADHD_MATRIX_INVERSE_D3_DEFINED", "__adhd_matrix_inverse_d3", "double", "double3", "double3x3", "1.0");
    if(helperNeeds.needLengthSq)
        __hidden_adhd_slang_decl_emitter::EmitSlangLengthSqHelpers(out);
    if(helperNeeds.needNormalize){
        out.append(
            "#ifndef __ADHD_NORMALIZE_DEFINED\r\n"
            "#define __ADHD_NORMALIZE_DEFINED\r\n"
            "static vector<T,N> __adhd_normalize<T : __BuiltinFloatingPointType, let N : int>(in vector<T,N> v){\r\n"
            "    T lenSq = dot(v, v);\r\n"
            "    if(lenSq == T(0)) return vector<T,N>(T(0));\r\n"
            "    if(isinf(lenSq)) return vector<T,N>(T(asfloat(0x7fc00000u)));\r\n"
            "    return v / sqrt(lenSq);\r\n"
            "}\r\n"
            "#endif\r\n\r\n"
        );
    }
    if(helperNeeds.needDivideUp)
        __hidden_adhd_slang_decl_emitter::EmitSlangDivideUpHelpers(out);
    if(helperNeeds.needAlignUp)
        __hidden_adhd_slang_decl_emitter::EmitSlangAlignUpHelpers(out);
    if(helperNeeds.needLowestSetBit)
        __hidden_adhd_slang_decl_emitter::EmitSlangLowestSetBitHelpers(out);
    if(helperNeeds.needCountTrailingZeros)
        __hidden_adhd_slang_decl_emitter::EmitSlangCountTrailingZerosHelpers(out);
    if(helperNeeds.needCountSetBits)
        __hidden_adhd_slang_decl_emitter::EmitSlangCountSetBitsHelpers(out);
    if(helperNeeds.needMatSplat)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatSplatHelpers(out);
    if(helperNeeds.needMatPromote4x4)
        __hidden_adhd_slang_decl_emitter::EmitSlangMatPromoteHelpers(out);

    SlangCallableRegistry callableRegistry(m_arena);
    buildCallableRegistry(unit, namespacePath, callableRegistry);
    m_exprEmitter.setCallableRegistry(&callableRegistry);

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

    m_exprEmitter.setCallableRegistry(nullptr);
    m_typeEmitter.setInjectedNamespaces({});
    m_typeEmitter.setActiveEmitNamespace({});
    out.append("////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////\r\n\r\n");
    return out;
}

void SlangDeclEmitter::emitDispatchInterfaceHelpers(MString& out, const TranslationUnit& unit, const MStringView namespacePath)const{
    struct DispatchSite{
        const InterfaceDecl* iface = nullptr;
        const MethodDecl* method = nullptr;
        DispatchInterfaceStatefulMode statefulMode = DispatchInterfaceStatefulMode::Stateless;
    };
    MVector<DispatchSite> sites(m_arena);
    const auto recordSite = [&](const InterfaceDecl* const iface, const MethodDecl* const method, const DispatchInterfaceStatefulMode statefulMode){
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
        const MString helperName = SlangTypeEmitter::FormatDispatchInterfaceHelperName(iface, method, m_symbols, m_arena, site.statefulMode);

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
            else if(SlangTypeEmitter::HasExplicitDefaultCtor(implCls) || SlangTypeEmitter::HasSynthesizedDefaultCtor(implCls)){
                appendQualImplName();
                out.append("();\r\n        ");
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
        if(stageIoParams.empty() && !sbtRecordParam && !needSynthTid && !needSynthGtid && !needSynthGid && !needSynthGidx){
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

