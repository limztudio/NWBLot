// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "material_metadata.h"

#include "ast/builtin_type_semantics.h"
#include "ast/keyword_semantics.h"
#include "parser/decl_parser.h"
#include "sema/const_eval.h"

#include <core/metascript/arena_names.h>
#include <core/metascript/lexer.h>
#include <core/metascript/preprocessor.h>
#include <core/metascript/preprocessor_semantics.h>

#include <global/bit.h>
#include <global/hash_utils.h>
#include <global/limit.h>
#include <global/name_hash.h>
#include <global/simd/convert_half.h>
#include <global/source_text.h>

#include <charconv>
#include <cmath>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_adhd_material_metadata{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct MaterialTypeTableEntry{
    MStringView adhdTypeName;
    MaterialFieldType fieldType;
};

inline constexpr Array<MaterialTypeTableEntry, 45> s_MaterialTypeEntries = {{
    { .adhdTypeName = "b8",           .fieldType = MaterialFieldType::b8             },
    { .adhdTypeName = "b8x2",         .fieldType = MaterialFieldType::b8x2           },
    { .adhdTypeName = "b8x3",         .fieldType = MaterialFieldType::b8x3           },
    { .adhdTypeName = "b8x4",         .fieldType = MaterialFieldType::b8x4           },
    { .adhdTypeName = "i8",           .fieldType = MaterialFieldType::i8             },
    { .adhdTypeName = "i8x2",         .fieldType = MaterialFieldType::i8x2           },
    { .adhdTypeName = "i8x3",         .fieldType = MaterialFieldType::i8x3           },
    { .adhdTypeName = "i8x4",         .fieldType = MaterialFieldType::i8x4           },
    { .adhdTypeName = "u8",           .fieldType = MaterialFieldType::u8             },
    { .adhdTypeName = "u8x2",         .fieldType = MaterialFieldType::u8x2           },
    { .adhdTypeName = "u8x3",         .fieldType = MaterialFieldType::u8x3           },
    { .adhdTypeName = "u8x4",         .fieldType = MaterialFieldType::u8x4           },
    { .adhdTypeName = "i16",          .fieldType = MaterialFieldType::i16            },
    { .adhdTypeName = "i16x2",        .fieldType = MaterialFieldType::i16x2          },
    { .adhdTypeName = "i16x3",        .fieldType = MaterialFieldType::i16x3          },
    { .adhdTypeName = "i16x4",        .fieldType = MaterialFieldType::i16x4          },
    { .adhdTypeName = "u16",          .fieldType = MaterialFieldType::u16            },
    { .adhdTypeName = "u16x2",        .fieldType = MaterialFieldType::u16x2          },
    { .adhdTypeName = "u16x3",        .fieldType = MaterialFieldType::u16x3          },
    { .adhdTypeName = "u16x4",        .fieldType = MaterialFieldType::u16x4          },
    { .adhdTypeName = "i32",          .fieldType = MaterialFieldType::i32            },
    { .adhdTypeName = "i32x2u",       .fieldType = MaterialFieldType::i32x2          },
    { .adhdTypeName = "i32x3u",       .fieldType = MaterialFieldType::i32x3          },
    { .adhdTypeName = "i32x4",        .fieldType = MaterialFieldType::i32x4          },
    { .adhdTypeName = "i32x4u",       .fieldType = MaterialFieldType::i32x4          },
    { .adhdTypeName = "u32",          .fieldType = MaterialFieldType::u32            },
    { .adhdTypeName = "u32x2u",       .fieldType = MaterialFieldType::u32x2          },
    { .adhdTypeName = "u32x3u",       .fieldType = MaterialFieldType::u32x3          },
    { .adhdTypeName = "u32x4",        .fieldType = MaterialFieldType::u32x4          },
    { .adhdTypeName = "u32x4u",       .fieldType = MaterialFieldType::u32x4          },
    { .adhdTypeName = "f16",          .fieldType = MaterialFieldType::f16            },
    { .adhdTypeName = "f16x2",        .fieldType = MaterialFieldType::f16x2          },
    { .adhdTypeName = "f16x2u",       .fieldType = MaterialFieldType::f16x2          },
    { .adhdTypeName = "f16x3",        .fieldType = MaterialFieldType::f16x3          },
    { .adhdTypeName = "f16x4",        .fieldType = MaterialFieldType::f16x4          },
    { .adhdTypeName = "f16x4u",       .fieldType = MaterialFieldType::f16x4          },
    { .adhdTypeName = "VectorHalf",   .fieldType = MaterialFieldType::f16x4          },
    { .adhdTypeName = "f32",          .fieldType = MaterialFieldType::f32            },
    { .adhdTypeName = "f32x2u",       .fieldType = MaterialFieldType::f32x2          },
    { .adhdTypeName = "f32x3u",       .fieldType = MaterialFieldType::f32x3          },
    { .adhdTypeName = "f32x4",        .fieldType = MaterialFieldType::f32x4          },
    { .adhdTypeName = "f32x4u",       .fieldType = MaterialFieldType::f32x4          },
    { .adhdTypeName = "VectorSingle", .fieldType = MaterialFieldType::f32x4          },
    { .adhdTypeName = "GpuTexture2D", .fieldType = MaterialFieldType::SampledImage2D },
    { .adhdTypeName = "GpuSampler",   .fieldType = MaterialFieldType::Sampler        },
}};

void ReportMaterialError(MetaArena& arena, MVector<ParseError>& outErrors, const SourceSpan span, const MStringView msg){
    outErrors.push_back(ParseError{
        span.line == 0u ? 1u : span.line,
        span.column == 0u ? 1u : span.column,
        MString(msg.data(), msg.size(), arena),
    });
}

[[nodiscard]] MaterialFieldType ScalarFieldTypeForVector(const MaterialFieldType fieldType)noexcept{
    if(!MaterialMetadataExtractor::IsNumericFieldType(fieldType))
        return MaterialFieldType::None;
    const u32 groupIndex = (static_cast<u32>(fieldType) - MaterialMetadataExtractor::s_FirstNumericFieldId)
        / MaterialMetadataExtractor::s_ComponentsPerValueType;
    return static_cast<MaterialFieldType>(
        MaterialMetadataExtractor::s_FirstNumericFieldId + groupIndex * MaterialMetadataExtractor::s_ComponentsPerValueType
    );
}

[[nodiscard]] b8 PackDefaultComponent(
    const MaterialFieldType fieldType,
    const u32 componentIndex,
    const u32 rawWord,
    Array<u32, 4u>& inOutWords
)noexcept{
    if(componentIndex >= 4u || !MaterialMetadataExtractor::IsNumericFieldType(fieldType))
        return false;

    const MaterialFieldType scalarType = ScalarFieldTypeForVector(fieldType);
    switch(scalarType){
    case MaterialFieldType::b8:
    case MaterialFieldType::i8:
    case MaterialFieldType::u8:{
        const u32 byteVal = (scalarType == MaterialFieldType::b8)
            ? (rawWord != 0u ? 1u : 0u)
            : (rawWord & 0xffu);
        const u32 shift = componentIndex * 8u;
        const u32 mask = ~(0xffu << shift);
        inOutWords[0] = (inOutWords[0] & mask) | (byteVal << shift);
        return true;
    }
    case MaterialFieldType::i16:
    case MaterialFieldType::u16:
    case MaterialFieldType::f16:{
        const u32 halfVal = rawWord & 0xffffu;
        const u32 shift = (componentIndex & 1u) * 16u;
        const u32 mask = ~(0xffffu << shift);
        const usize wordIndex = componentIndex < 2u ? 0u : 1u;
        inOutWords[wordIndex] = (inOutWords[wordIndex] & mask) | (halfVal << shift);
        return true;
    }
    default:
        inOutWords[componentIndex] = rawWord;
        return true;
    }
}

[[nodiscard]] b8 TryParseFloatLiteralText(MStringView text, f32& outVal)noexcept{
    text = TrimView(text);
    if(text.empty())
        return false;
    while(!text.empty() && (text.back() == 'f' || text.back() == 'F' || text.back() == 'h' || text.back() == 'H' || text.back() == 'l' || text.back() == 'L'))
        text.remove_suffix(1u);
    if(text.empty())
        return false;

    Array<MChar, 128> cleaned{};
    usize writeIdx = 0u;
    for(const MChar ch : text){
        if(ch == '\'')
            continue;
        if(writeIdx + 1u >= cleaned.size())
            return false;
        cleaned[writeIdx++] = ch;
    }
    if(writeIdx == 0u)
        return false;
    cleaned[writeIdx] = '\0';

    f32 parsed = 0.0f;
    const auto res = std::from_chars(cleaned.data(), cleaned.data() + writeIdx, parsed);
    if(res.ec != std::errc() || res.ptr != cleaned.data() + writeIdx || !std::isfinite(parsed))
        return false;
    outVal = parsed;
    return true;
}

[[nodiscard]] b8 TryEvaluateConstFloatExpr(
    const Expr* expr,
    const SymbolTable& symbols,
    const u32 depth,
    f32& outVal
)noexcept{
    if(!expr || depth > 16u)
        return false;

    switch(expr->kind){
    case ExprKind::FloatLiteral:
    case ExprKind::DoubleLiteral:
    case ExprKind::HalfLiteral:
        return TryParseFloatLiteralText(expr->text, outVal);
    case ExprKind::IntegerLiteral:{
        i64 intVal = 0;
        if(!TryEvaluateExprConstant(expr, symbols, depth, nullptr, intVal))
            return false;
        outVal = static_cast<f32>(intVal);
        return true;
    }
    case ExprKind::Unary:{
        f32 inner = 0.0f;
        if(!TryEvaluateConstFloatExpr(expr->lhs, symbols, depth + 1u, inner))
            return false;
        if(expr->op == TokenType::Plus){
            outVal = inner;
            return true;
        }
        if(expr->op == TokenType::Minus){
            outVal = -inner;
            return true;
        }
        return false;
    }
    case ExprKind::Cast:
        if(expr->targetType){
            const MStringView targetBase = symbols.resolveBaseTypeName(expr->targetType->name);
            if(targetBase == "f32" || targetBase == "f16" || targetBase == "f64")
                return TryEvaluateConstFloatExpr(expr->lhs, symbols, depth + 1u, outVal);
        }
        return false;
    case ExprKind::Call:
        if(expr->lhs && expr->lhs->kind == ExprKind::Identifier && expr->arguments.size() == 1u){
            const MStringView targetBase = symbols.resolveBaseTypeName(expr->lhs->text);
            if(targetBase == "f32" || targetBase == "f16" || targetBase == "f64")
                return TryEvaluateConstFloatExpr(expr->arguments[0], symbols, depth + 1u, outVal);
        }
        return false;
    default:{
        i64 intVal = 0;
        if(TryEvaluateExprConstant(expr, symbols, depth, nullptr, intVal)){
            outVal = static_cast<f32>(intVal);
            return true;
        }
        return false;
    }
    }
}

[[nodiscard]] b8 TryEvalScalarWord(
    const Expr* expr,
    const MaterialFieldType scalarType,
    const SymbolTable& symbols,
    u32& outWord
)noexcept{
    if(!expr)
        return false;

    if(scalarType == MaterialFieldType::b8){
        if(expr->kind == ExprKind::BoolLiteral){
            outWord = (expr->text == "true") ? 1u : 0u;
            return true;
        }
        i64 intVal = 0;
        if(!TryEvaluateExprConstant(expr, symbols, 0u, nullptr, intVal))
            return false;
        outWord = (intVal != 0) ? 1u : 0u;
        return true;
    }

    if(scalarType == MaterialFieldType::f32 || scalarType == MaterialFieldType::f16){
        f32 fval = 0.0f;
        if(!TryEvaluateConstFloatExpr(expr, symbols, 0u, fval))
            return false;
        outWord = (scalarType == MaterialFieldType::f16) ? F32ToF16(fval) : BitCast<u32>(fval);
        return true;
    }

    i64 intVal = 0;
    if(!TryEvaluateExprConstant(expr, symbols, 0u, nullptr, intVal))
        return false;

    switch(scalarType){
    case MaterialFieldType::i8:
        if(intVal < static_cast<i64>(Limit<i8>::s_Min) || intVal > static_cast<i64>(Limit<i8>::s_Max))
            return false;
        outWord = static_cast<u32>(static_cast<u8>(static_cast<i8>(intVal)));
        return true;
    case MaterialFieldType::u8:
        if(intVal < 0 || intVal > static_cast<i64>(Limit<u8>::s_Max))
            return false;
        outWord = static_cast<u32>(intVal);
        return true;
    case MaterialFieldType::i16:
        if(intVal < static_cast<i64>(Limit<i16>::s_Min) || intVal > static_cast<i64>(Limit<i16>::s_Max))
            return false;
        outWord = static_cast<u32>(static_cast<u16>(static_cast<i16>(intVal)));
        return true;
    case MaterialFieldType::u16:
        if(intVal < 0 || intVal > static_cast<i64>(Limit<u16>::s_Max))
            return false;
        outWord = static_cast<u32>(intVal);
        return true;
    case MaterialFieldType::i32:
        if(intVal < static_cast<i64>(Limit<i32>::s_Min) || intVal > static_cast<i64>(Limit<i32>::s_Max))
            return false;
        outWord = static_cast<u32>(static_cast<i32>(intVal));
        return true;
    case MaterialFieldType::u32:
        if(intVal < 0 || intVal > static_cast<i64>(Limit<u32>::s_Max))
            return false;
        outWord = static_cast<u32>(intVal);
        return true;
    default:
        return false;
    }
}

[[nodiscard]] b8 TryEvaluateFieldDefaultWords(
    const FieldDecl& field,
    const MaterialFieldType fieldType,
    const SymbolTable& symbols,
    Array<u32, 4u>& outWords,
    MStringView& outErrorMsg
)noexcept{
    outWords = {{ 0u, 0u, 0u, 0u }};
    if(!field.defaultExpr)
        return true;

    if(MaterialMetadataExtractor::IsResourceFieldType(fieldType)){
        outErrorMsg = "material resource fields cannot specify default initializers";
        return false;
    }

    const u32 components = MaterialMetadataExtractor::FieldComponentCount(fieldType);
    const MaterialFieldType scalarType = ScalarFieldTypeForVector(fieldType);
    if(components == 0u || scalarType == MaterialFieldType::None){
        outErrorMsg = "unsupported material field type for default evaluation";
        return false;
    }

    if(components == 1u){
        u32 word = 0u;
        if(!TryEvalScalarWord(field.defaultExpr, scalarType, symbols, word)){
            outErrorMsg = "material scalar field default must be a constant expression within the field type's range";
            return false;
        }
        return PackDefaultComponent(fieldType, 0u, word, outWords);
    }

    const Expr* expr = field.defaultExpr;
    if(expr->kind != ExprKind::Call || !expr->lhs || expr->lhs->kind != ExprKind::Identifier || !expr->callTemplateArgs.empty()){
        outErrorMsg = "material vector field default must be a vector constructor expression matching the field type";
        return false;
    }

    MaterialFieldType ctorFieldType = MaterialFieldType::None;
    const MStringView ctorBase = symbols.resolveBaseTypeName(expr->lhs->text);
    if(!MaterialMetadataExtractor::TryClassifyTypeName(ctorBase, ctorFieldType) || ctorFieldType != fieldType){
        outErrorMsg = "material vector field default constructor must match the declared vector field type";
        return false;
    }

    if(expr->arguments.size() == 1u){
        u32 splatWord = 0u;
        if(!TryEvalScalarWord(expr->arguments[0], scalarType, symbols, splatWord)){
            outErrorMsg = "material vector splat default argument must be a valid constant expression";
            return false;
        }
        for(u32 i = 0u; i < components; ++i){
            if(!PackDefaultComponent(fieldType, i, splatWord, outWords))
                return false;
        }
        return true;
    }

    if(expr->arguments.size() != components){
        outErrorMsg = "material vector field default constructor expects 1 scalar splat or exact component-count arguments";
        return false;
    }

    for(u32 i = 0u; i < components; ++i){
        u32 laneWord = 0u;
        if(!TryEvalScalarWord(expr->arguments[i], scalarType, symbols, laneWord)){
            outErrorMsg = "material vector field default component must be a valid constant expression";
            return false;
        }
        if(!PackDefaultComponent(fieldType, i, laneWord, outWords))
            return false;
    }
    return true;
}

[[nodiscard]] const ClassDecl* ResolveMaterialBlockClassForField(
    const FieldDecl& field,
    const SymbolTable& symbols,
    MaterialBlockClassKind& outBlockClass,
    MStringView& outErrorMsg
)noexcept{
    outBlockClass = MaterialBlockClassKind::None;
    if(!field.type){
        outErrorMsg = "material interface block field is missing a type";
        return nullptr;
    }
    const TypeRef* unwrapped = symbols.unwrapTypeAlias(field.type);
    if(!unwrapped
        || unwrapped->isFuncType
        || symbols.resolveRefMode(field.type) != ParamPassingMode::None
        || symbols.resolveRefMode(unwrapped) != ParamPassingMode::None
        || !unwrapped->templateArgs.empty()){
        outErrorMsg = "'[material_interface]' fields must have plain value type referencing a '[material_constant]' or '[material_mutable]' class";
        return nullptr;
    }
    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped->name);
    const ClassDecl* blockCls = symbols.findClass(baseName);
    if(!blockCls || (!blockCls->isMaterialConstant && !blockCls->isMaterialMutable)){
        outErrorMsg = "'[material_interface]' fields must reference a '[material_constant]' or '[material_mutable]' class";
        return nullptr;
    }
    outBlockClass = blockCls->isMaterialConstant ? MaterialBlockClassKind::MaterialConstant : MaterialBlockClassKind::MaterialMutable;
    return blockCls;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


b8 MaterialMetadataExtractor::TryAlignFieldOffset(const u32 byteOffset, const MaterialFieldType fieldType, u32& outOffset)noexcept{
    const u32 alignment = FieldAlignment(fieldType);
    if(alignment == 0u || (alignment & (alignment - 1u)) != 0u)
        return false;
    const u32 mask = alignment - 1u;
    if(byteOffset > Limit<u32>::s_Max - mask)
        return false;
    outOffset = (byteOffset + mask) & ~mask;
    return true;
}

b8 MaterialMetadataExtractor::TryAlignBlockByteSize(const u32 byteSize, u32& outAlignedByteSize)noexcept{
    constexpr u32 s_Mask = s_WordBytes - 1u;
    if(byteSize > Limit<u32>::s_Max - s_Mask)
        return false;
    outAlignedByteSize = (byteSize + s_Mask) & ~s_Mask;
    return true;
}

u64 MaterialMetadataExtractor::ComputeTypedLayoutHash(const ExtractedMaterialInterface& extracted)noexcept{
    usize totalFieldCount = 0u;
    for(const ExtractedMaterialBlock& blk : extracted.blocks)
        totalFieldCount += blk.fields.size();
    if(extracted.blocks.empty() && totalFieldCount == 0u)
        return 0u;

    constexpr MStringView s_HashHeader("NWB_MATERIAL_TYPED_LAYOUT_V1");
    u64 hash = s_Fnv64OffsetBasis;
    for(const char ch : s_HashHeader)
        hash = UpdateFnv64Byte(hash, static_cast<u8>(ch));
    hash = UpdateFnv64U32LittleEndian(hash, static_cast<u32>(extracted.blocks.size()));
    hash = UpdateFnv64U32LittleEndian(hash, static_cast<u32>(totalFieldCount));

    u32 fieldBegin = 0u;
    for(const ExtractedMaterialBlock& blk : extracted.blocks){
        const auto blockNameHash = ComputeNameHash(BasicStringView<char>(blk.name.data(), blk.name.size()));
        if(!blockNameHash.has_value())
            return 0u;
        hash = UpdateFnv64NameHash(hash, blockNameHash.value());
        hash = UpdateFnv64U32LittleEndian(hash, static_cast<u32>(blk.blockClass));
        hash = UpdateFnv64U32LittleEndian(hash, fieldBegin);
        hash = UpdateFnv64U32LittleEndian(hash, static_cast<u32>(blk.fields.size()));
        hash = UpdateFnv64U32LittleEndian(hash, blk.byteSize);
        fieldBegin += static_cast<u32>(blk.fields.size());
    }

    for(const ExtractedMaterialBlock& blk : extracted.blocks){
        for(const ExtractedMaterialField& fld : blk.fields){
            const auto fieldNameHash = ComputeNameHash(BasicStringView<char>(fld.name.data(), fld.name.size()));
            if(!fieldNameHash.has_value())
                return 0u;
            hash = UpdateFnv64NameHash(hash, fieldNameHash.value());
            hash = UpdateFnv64U32LittleEndian(hash, static_cast<u32>(fld.fieldType));
            hash = UpdateFnv64U32LittleEndian(hash, fld.offset);
            hash = UpdateFnv64U32LittleEndian(hash, fld.defaultWords[0]);
            hash = UpdateFnv64U32LittleEndian(hash, fld.defaultWords[1]);
            hash = UpdateFnv64U32LittleEndian(hash, fld.defaultWords[2]);
            hash = UpdateFnv64U32LittleEndian(hash, fld.defaultWords[3]);
        }
    }

    return hash;
}

b8 MaterialMetadataExtractor::ResolveMaterialBindings(
    const SymbolTable& symbols,
    ResolvedMaterialBindings& outBindings,
    MStringView* const outErrorMsg
)noexcept{
    outBindings = ResolvedMaterialBindings{};
    const auto resolveBaseName = [&](const TypeRef* const typeRef)noexcept -> MStringView{
        if(!typeRef)
            return {};
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(typeRef);
        return symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : typeRef->name);
    };

    const TranslationUnit& unit = symbols.translationUnit();
    for(ClassDecl* cls : unit.classes){
        if(!cls || cls->isExtern)
            continue;
        if(cls->isMaterialContext){
            if(outBindings.contextClass && outBindings.contextClass != cls){
                if(outErrorMsg)
                    *outErrorMsg = "'GpuLoadMaterial' found multiple '[material_context]' classes; at most one is permitted";
                return false;
            }
            outBindings.contextClass = cls;
        }
        if(cls->isMaterialInstance){
            if(outBindings.instanceClass && outBindings.instanceClass != cls){
                if(outErrorMsg)
                    *outErrorMsg = "'GpuLoadMaterial' found multiple '[material_instance]' classes; at most one is permitted";
                return false;
            }
            outBindings.instanceClass = cls;
        }
    }

    if(!outBindings.contextClass){
        if(outErrorMsg)
            *outErrorMsg = "'GpuLoadMaterial' requires a '[material_context]' class declaration in scope";
        return false;
    }

    for(MethodDecl* fn : unit.freeFunctions){
        if(!fn || fn->isExtern || !fn->isMaterialLoader || !fn->templateParams.empty() || !fn->returnType)
            continue;
        if(!outBindings.instanceClass || resolveBaseName(fn->returnType) != outBindings.instanceClass->name)
            continue;
        if(fn->params.size() != 1u || fn->params[0].mode == ParamPassingMode::Mut || fn->params[0].mode == ParamPassingMode::Out)
            continue;
        if(resolveBaseName(fn->params[0].type) != outBindings.contextClass->name)
            continue;
        if(outBindings.instanceLoader && outBindings.instanceLoader != fn){
            if(outErrorMsg)
                *outErrorMsg = "'GpuLoadMaterial' found multiple '[material_loader]' instance loaders for '[material_context]' -> '[material_instance]'";
            return false;
        }
        outBindings.instanceLoader = fn;
    }

    return true;
}

MethodDecl* MaterialMetadataExtractor::FindMaterialFieldLoader(
    const SymbolTable& symbols,
    const ResolvedMaterialBindings& bindings,
    const MaterialBlockClassKind blockClass,
    const MaterialFieldType fieldType
)noexcept{
    if(!bindings.contextClass || fieldType == MaterialFieldType::None)
        return nullptr;
    if(blockClass == MaterialBlockClassKind::MaterialMutable && !bindings.instanceClass)
        return nullptr;

    const auto resolveBaseName = [&](const TypeRef* const typeRef)noexcept -> MStringView{
        if(!typeRef)
            return {};
        const TypeRef* unwrapped = symbols.unwrapTypeAlias(typeRef);
        return symbols.resolveBaseTypeName(unwrapped ? unwrapped->name : typeRef->name);
    };

    const MaterialFieldType targetType = IsResourceFieldType(fieldType) ? MaterialFieldType::u32 : fieldType;
    const MStringView u32Name = BuiltinTypeSemantics::UInt32ScalarTypeName();

    for(MethodDecl* fn : symbols.translationUnit().freeFunctions){
        if(!fn || fn->isExtern || !fn->isMaterialLoader || !fn->templateParams.empty() || !fn->returnType)
            continue;
        MaterialFieldType retType = MaterialFieldType::None;
        if(!TryClassifyFieldType(fn->returnType, symbols, retType) || retType != targetType)
            continue;
        if(blockClass == MaterialBlockClassKind::MaterialConstant){
            if(fn->params.size() != 2u)
                continue;
            if(fn->params[0].mode == ParamPassingMode::Mut || fn->params[0].mode == ParamPassingMode::Out
                || fn->params[1].mode == ParamPassingMode::Mut || fn->params[1].mode == ParamPassingMode::Out)
                continue;
            if(resolveBaseName(fn->params[0].type) == bindings.contextClass->name && resolveBaseName(fn->params[1].type) == u32Name)
                return fn;
        }
        else if(blockClass == MaterialBlockClassKind::MaterialMutable){
            if(fn->params.size() != 3u)
                continue;
            if(fn->params[0].mode == ParamPassingMode::Mut || fn->params[0].mode == ParamPassingMode::Out
                || fn->params[1].mode == ParamPassingMode::Mut || fn->params[1].mode == ParamPassingMode::Out
                || fn->params[2].mode == ParamPassingMode::Mut || fn->params[2].mode == ParamPassingMode::Out)
                continue;
            if(resolveBaseName(fn->params[0].type) == bindings.contextClass->name
                && resolveBaseName(fn->params[1].type) == bindings.instanceClass->name
                && resolveBaseName(fn->params[2].type) == u32Name)
                return fn;
        }
    }
    return nullptr;
}

b8 MaterialMetadataExtractor::TryClassifyTypeName(const MStringView baseTypeName, MaterialFieldType& outFieldType)noexcept{
    for(const __hidden_adhd_material_metadata::MaterialTypeTableEntry& entry : __hidden_adhd_material_metadata::s_MaterialTypeEntries){
        if(entry.adhdTypeName == baseTypeName){
            outFieldType = entry.fieldType;
            return true;
        }
    }
    outFieldType = MaterialFieldType::None;
    return false;
}

b8 MaterialMetadataExtractor::TryClassifyFieldType(
    const TypeRef* const typeRef,
    const SymbolTable& symbols,
    MaterialFieldType& outFieldType,
    MStringView* const outErrorMsg
)noexcept{
    outFieldType = MaterialFieldType::None;
    if(!typeRef){
        if(outErrorMsg)
            *outErrorMsg = "material field is missing a type";
        return false;
    }

    const TypeRef* unwrapped = symbols.unwrapTypeAlias(typeRef);
    if(!unwrapped
        || unwrapped->isFuncType
        || symbols.resolveRefMode(typeRef) != ParamPassingMode::None
        || symbols.resolveRefMode(unwrapped) != ParamPassingMode::None){
        if(outErrorMsg)
            *outErrorMsg = "material fields must be scalar, packed numeric vector, GpuTexture2D, or GpuSampler values (arrays, references, and functions are not permitted)";
        return false;
    }

    const MStringView baseName = symbols.resolveBaseTypeName(unwrapped->name);
    MaterialFieldType classified = MaterialFieldType::None;
    if(!TryClassifyTypeName(baseName, classified)){
        if(outErrorMsg)
            *outErrorMsg = "unsupported type in '[material_constant]' or '[material_mutable]' class";
        return false;
    }

    if(classified == MaterialFieldType::SampledImage2D){
        if(unwrapped->templateArgs.size() > 1u || (!unwrapped->templateArgs.empty() && !unwrapped->templateArgs[0].type)){
            if(outErrorMsg)
                *outErrorMsg = "material GpuTexture2D field accepts at most one element type template argument";
            return false;
        }
    }
    else if(!unwrapped->templateArgs.empty()){
        if(outErrorMsg)
            *outErrorMsg = "material scalar, vector, and GpuSampler fields do not take template arguments";
        return false;
    }

    outFieldType = classified;
    return true;
}

b8 MaterialMetadataExtractor::ValidateMaterialBlockClass(
    const ClassDecl& blockClass,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& outErrors
){
    ExtractedMaterialBlock dummyBlock(arena);
    return ExtractBlock(blockClass, blockClass.name, 0u, symbols, arena, dummyBlock, outErrors);
}

b8 MaterialMetadataExtractor::ValidateMaterialInterfaceClass(
    const ClassDecl& interfaceClass,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ParseError>& outErrors
){
    ExtractedMaterialInterface dummyInterface(arena);
    return ExtractInterface(interfaceClass, symbols, arena, dummyInterface, outErrors);
}

b8 MaterialMetadataExtractor::ExtractBlock(
    const ClassDecl& blockClass,
    const MStringView blockInstanceName,
    const u32 storageByteBegin,
    const SymbolTable& symbols,
    MetaArena& arena,
    ExtractedMaterialBlock& outBlock,
    MVector<ParseError>& outErrors
){
    if(!blockClass.isMaterialConstant && !blockClass.isMaterialMutable){
        __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, blockClass.span, "expected '[material_constant]' or '[material_mutable]' on material block class");
        return false;
    }
    if(blockClass.isAbstract){
        __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, blockClass.span, "material block classes cannot be abstract");
        return false;
    }
    for(const MethodDecl* m : blockClass.methods){
        if(m && !m->isSynthesizedMaterialMethod){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, m->span, "material block classes cannot declare methods");
            return false;
        }
    }
    if(blockClass.fields.empty()){
        __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, blockClass.span, "material block classes must declare at least one public field");
        return false;
    }

    outBlock.name.assign(blockInstanceName.data(), blockInstanceName.size());
    outBlock.className.assign(blockClass.name.data(), blockClass.name.size());
    outBlock.blockClass = blockClass.isMaterialConstant
        ? MaterialBlockClassKind::MaterialConstant
        : MaterialBlockClassKind::MaterialMutable;
    outBlock.storageByteBegin = storageByteBegin;
    outBlock.byteSize = 0u;
    outBlock.fields.clear();
    outBlock.blockClassDecl = symbols.findClass(blockClass.name);

    u32 cursorBytes = 0u;
    b8 ok = true;
    for(const FieldDecl* field : blockClass.fields){
        if(!field)
            continue;
        b8 duplicateField = false;
        for(const ExtractedMaterialField& existing : outBlock.fields){
            if(MStringView(existing.name.data(), existing.name.size()) == field->name){
                duplicateField = true;
                break;
            }
        }
        if(duplicateField){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "duplicate class member field name");
            ok = false;
            continue;
        }
        if(field->access != AccessSpecifier::Public){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "all fields in a material block class must be 'public'");
            ok = false;
            continue;
        }
        if(field->isStatic || field->isTransient){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "material block fields cannot be static or transient");
            ok = false;
            continue;
        }

        MStringView typeError;
        MaterialFieldType fieldType = MaterialFieldType::None;
        if(!TryClassifyFieldType(field->type, symbols, fieldType, &typeError)){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, typeError);
            ok = false;
            continue;
        }
        if(IsResourceFieldType(fieldType) && outBlock.blockClass != MaterialBlockClassKind::MaterialConstant){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "material resource fields (GpuTexture2D, GpuSampler) are only allowed in '[material_constant]' classes");
            ok = false;
            continue;
        }

        u32 alignedOffset = 0u;
        const u32 fieldSize = FieldByteSize(fieldType);
        if(fieldSize == 0u || !TryAlignFieldOffset(cursorBytes, fieldType, alignedOffset) || alignedOffset > Limit<u32>::s_Max - fieldSize){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "material block byte size overflows u32");
            ok = false;
            continue;
        }
        cursorBytes = alignedOffset + fieldSize;

        Array<u32, 4u> defaultWords = {{ 0u, 0u, 0u, 0u }};
        MStringView defaultError;
        if(!__hidden_adhd_material_metadata::TryEvaluateFieldDefaultWords(*field, fieldType, symbols, defaultWords, defaultError)){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, defaultError);
            ok = false;
            continue;
        }

        ExtractedMaterialField extractedField(arena);
        extractedField.name.assign(field->name.data(), field->name.size());
        if(field->type){
            const MStringView baseType = symbols.resolveBaseTypeName(field->type->name);
            extractedField.typeName.assign(baseType.data(), baseType.size());
        }
        extractedField.fieldType = fieldType;
        extractedField.offset = alignedOffset;
        extractedField.byteSize = fieldSize;
        extractedField.defaultWords = defaultWords;
        extractedField.decl = field;
        outBlock.fields.push_back(Move(extractedField));
    }

    u32 alignedBlockSize = 0u;
    if(!TryAlignBlockByteSize(cursorBytes, alignedBlockSize)){
        __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, blockClass.span, "material block aligned byte size overflows u32");
        return false;
    }
    outBlock.byteSize = alignedBlockSize;
    return ok;
}

b8 MaterialMetadataExtractor::ExtractInterface(
    const ClassDecl& interfaceClass,
    const SymbolTable& symbols,
    MetaArena& arena,
    ExtractedMaterialInterface& outInterface,
    MVector<ParseError>& outErrors
){
    if(!interfaceClass.isMaterialInterface){
        __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, interfaceClass.span, "expected '[material_interface]' on material interface class");
        return false;
    }
    if(interfaceClass.isAbstract){
        __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, interfaceClass.span, "'[material_interface]' class cannot be abstract");
        return false;
    }
    for(const MethodDecl* m : interfaceClass.methods){
        if(m && !m->isSynthesizedMaterialMethod){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, m->span, "'[material_interface]' class cannot declare methods");
            return false;
        }
    }
    if(interfaceClass.fields.empty()){
        __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, interfaceClass.span, "'[material_interface]' class must declare at least one public block field");
        return false;
    }

    outInterface.name.assign(interfaceClass.name.data(), interfaceClass.name.size());
    outInterface.constantByteSize = 0u;
    outInterface.mutableByteSize = 0u;
    outInterface.hasMutableBlocks = false;
    outInterface.blocks.clear();

    u32 constantCursor = 0u;
    u32 mutableCursor = 0u;
    b8 ok = true;

    for(const FieldDecl* field : interfaceClass.fields){
        if(!field)
            continue;
        b8 duplicateBlock = false;
        for(const ExtractedMaterialBlock& existing : outInterface.blocks){
            if(MStringView(existing.name.data(), existing.name.size()) == field->name){
                duplicateBlock = true;
                break;
            }
        }
        if(duplicateBlock){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "duplicate class member field name");
            ok = false;
            continue;
        }
        if(field->access != AccessSpecifier::Public){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "all fields in a '[material_interface]' class must be 'public'");
            ok = false;
            continue;
        }
        if(field->isStatic || field->isTransient || field->defaultExpr != nullptr){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "'[material_interface]' block fields cannot be static, transient, or carry default initializers");
            ok = false;
            continue;
        }

        MStringView resolveError;
        MaterialBlockClassKind blockClassKind = MaterialBlockClassKind::None;
        const ClassDecl* blockCls = __hidden_adhd_material_metadata::ResolveMaterialBlockClassForField(*field, symbols, blockClassKind, resolveError);
        if(!blockCls){
            __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, resolveError);
            ok = false;
            continue;
        }

        const u32 storageBegin = (blockClassKind == MaterialBlockClassKind::MaterialConstant) ? constantCursor : mutableCursor;
        ExtractedMaterialBlock extractedBlock(arena);
        if(!ExtractBlock(*blockCls, field->name, storageBegin, symbols, arena, extractedBlock, outErrors)){
            ok = false;
            continue;
        }

        if(blockClassKind == MaterialBlockClassKind::MaterialConstant){
            if(constantCursor > Limit<u32>::s_Max - extractedBlock.byteSize){
                __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "material constant storage size overflows u32");
                return false;
            }
            constantCursor += extractedBlock.byteSize;
        }
        else{
            if(mutableCursor > Limit<u32>::s_Max - extractedBlock.byteSize){
                __hidden_adhd_material_metadata::ReportMaterialError(arena, outErrors, field->span, "material mutable storage size overflows u32");
                return false;
            }
            mutableCursor += extractedBlock.byteSize;
            outInterface.hasMutableBlocks = true;
        }

        outInterface.blocks.push_back(Move(extractedBlock));
    }

    outInterface.constantByteSize = constantCursor;
    outInterface.mutableByteSize = mutableCursor;
    outInterface.typedLayoutHash = ok ? ComputeTypedLayoutHash(outInterface) : 0u;
    return ok;
}

b8 MaterialMetadataExtractor::ExtractFromTranslationUnit(
    const TranslationUnit& unit,
    const SymbolTable& symbols,
    MetaArena& arena,
    MVector<ExtractedMaterialInterface>& outInterfaces,
    MVector<ParseError>& outErrors,
    const b8 includeImported
){
    outInterfaces.clear();
    b8 ok = true;

    for(const ClassDecl* cls : unit.classes){
        if(!cls || cls->isExtern)
            continue;
        if(cls->isImported && !includeImported)
            continue;
        if(cls->isMaterialConstant || cls->isMaterialMutable){
            if(!ValidateMaterialBlockClass(*cls, symbols, arena, outErrors))
                ok = false;
            continue;
        }
        if(cls->isMaterialInterface){
            ExtractedMaterialInterface extracted(arena);
            if(!ExtractInterface(*cls, symbols, arena, extracted, outErrors)){
                ok = false;
                continue;
            }
            outInterfaces.push_back(Move(extracted));
        }
    }

    return ok;
}

b8 MaterialMetadataExtractor::HasLocalMaterialInterfaceAttribute(
    const MStringView sourceText,
    MetaArena& arena
){
    MStringView effectiveSource = sourceText;
    if(HasUtf8Bom(effectiveSource))
        effectiveSource.remove_prefix(TextDetail::s_Utf8BomByteCount);

    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);
    MVector<ParseError> scanErrors(arena);
    MString cleanSource(arena);
    Preprocessor preprocessor(arena, scratchArena, scanErrors, nullptr, false);
    preprocessor.setMetadataScanMode(true);
    if(!preprocessor.process(effectiveSource, cleanSource))
        return true;

    Lexer lexer(MStringView(cleanSource.data(), cleanSource.size()));
    u32 bracketDepth = 0u;
    for(;;){
        const Token tok = lexer.next();
        if(tok.type == TokenType::EndOfFile)
            break;
        if(tok.type == TokenType::LeftBracket){
            ++bracketDepth;
            continue;
        }
        if(tok.type == TokenType::RightBracket){
            if(bracketDepth > 0u)
                --bracketDepth;
            continue;
        }
        if(bracketDepth == 1u && tok.type == TokenType::Identifier && tok.text == KeywordSemantics::s_MaterialInterface)
            return true;
    }
    return false;
}

b8 MaterialMetadataExtractor::ExtractFromSource(
    const MStringView sourceText,
    const MStringView virtualFilePath,
    MetaArena& arena,
    MVector<ExtractedMaterialInterface>& outInterfaces,
    MVector<ParseError>& outErrors,
    IIncludeResolver* const includeResolver,
    const Span<const MString> macroDefinitions,
    const b8 includeImported
){
    outInterfaces.clear();
    Alloc::ScratchArena scratchArena(MetascriptArenaScope::s_ParserScratch);

    MString preprocessedSource(arena);
    Preprocessor preprocessor(arena, scratchArena, outErrors, includeResolver, false);
    preprocessor.defineObjectMacros(macroDefinitions);
    if(!preprocessor.process(sourceText, preprocessedSource))
        return false;

    TranslationUnit unit(arena);
    unit.sourceVirtualFilePath = InternArenaString(arena, virtualFilePath);
    ScopedAstNodePool astPoolScope(unit.astNodePool);

    const MStringView activeSource(preprocessedSource.data(), preprocessedSource.size());
    ParserCursor cursor(activeSource, arena, scratchArena, outErrors, &preprocessor);
    DeclParser declParser(cursor, activeSource, &preprocessor);
    if(!declParser.parseTranslationUnit(unit))
        return false;

    SymbolTable symbols(arena, unit);
    if(!symbols.build(unit, outErrors))
        return false;

    return ExtractFromTranslationUnit(unit, symbols, arena, outInterfaces, outErrors, includeImported);
}

void MaterializeMaterialHostTypes(MetaArena& arena, TranslationUnit& unit){
    ScopedAstNodePool astPoolScope(unit.astNodePool);

    HashMap<MStringView, ClassDecl*, MetaArena, MStringViewHash> classMap(arena);
    HashMap<MStringView, const TypeAliasDecl*, MetaArena, MStringViewHash> aliasMap(arena);
    for(const TypeAliasDecl* ta : unit.typeAliases){
        if(ta && !ta->name.empty())
            aliasMap.try_emplace(ta->name, ta);
    }
    for(ClassDecl* cls : unit.classes){
        if(cls && !cls->name.empty())
            classMap.try_emplace(cls->name, cls);
    }

    auto resolveAliasClass = [&](const TypeRef* typeRef) -> ClassDecl*{
        const TypeRef* cur = typeRef;
        for(u32 depth = 0u; depth < 16u && cur; ++depth){
            if(cur->isFuncType || cur->refMode != ParamPassingMode::None || !cur->templateArgs.empty())
                return nullptr;
            const auto clsIt = classMap.find(cur->name);
            if(clsIt != classMap.end())
                return clsIt->second;
            const auto taIt = aliasMap.find(cur->name);
            if(taIt == aliasMap.end() || !taIt->second || !taIt->second->aliasedType)
                return nullptr;
            cur = taIt->second->aliasedType;
        }
        return nullptr;
    };

    auto makeSimpleTypeRef = [&](const MStringView name, const SourceSpan span) -> TypeRef*{
        TypeRef* tr = AllocateAstNode<TypeRef>(arena);
        tr->name = InternArenaString(arena, name);
        tr->span = span;
        return tr;
    };

    auto makeByteSpanTypeRef = [&](const SourceSpan span) -> TypeRef*{
        TypeRef* elem = makeSimpleTypeRef("u8", span);
        TypeRef* spanTr = makeSimpleTypeRef("Span", span);
        TypeArg elemArg;
        elemArg.type = elem;
        spanTr->templateArgs.push_back(elemArg);
        return spanTr;
    };

    auto makeOptionalTypeRef = [&](const TypeRef* innerType, const SourceSpan span) -> TypeRef*{
        TypeRef* optTr = makeSimpleTypeRef("Optional", span);
        TypeRef* cloned = CloneTypeRef(arena, innerType, true);
        if(cloned)
            cloned->refMode = ParamPassingMode::None;
        TypeArg arg;
        arg.type = cloned;
        optTr->templateArgs.push_back(arg);
        return optTr;
    };

    struct SynthByteSpanParam{
        MStringView name;
        ParamPassingMode::Enum mode;
    };
    auto addSynthMethod = [&](
        ClassDecl& owner,
        const MStringView name,
        const MStringView returnTypeName,
        const b8 isConstMethod,
        const Span<const SynthByteSpanParam> byteSpanParams
    ){
        MethodDecl* m = AllocateAstNode<MethodDecl>(arena);
        m->name = InternArenaString(arena, name);
        m->returnType = makeSimpleTypeRef(returnTypeName, owner.span);
        m->span = owner.span;
        m->access = AccessSpecifier::Public;
        m->isConst = isConstMethod;
        m->isInline = true;
        m->hasBody = false;
        m->isSynthesizedMaterialMethod = true;
        m->isImported = owner.isImported;
        m->importedSourceFile = owner.importedSourceFile;
        m->cppNamespace = owner.cppNamespace;
        for(const SynthByteSpanParam& bp : byteSpanParams){
            ParamDecl p;
            p.mode = bp.mode;
            p.type = makeByteSpanTypeRef(owner.span);
            p.name = InternArenaString(arena, bp.name);
            p.span = owner.span;
            m->params.push_back(p);
        }
        m->minArgCount = m->params.size();
        owner.methods.push_back(m);
    };

    const usize origClassCount = unit.classes.size();
    HashMap<MStringView, ClassDecl*, MetaArena, MStringViewHash> mutablePatchByBlock(arena);

    const Array<SynthByteSpanParam, 1> s_OutBytesParams = {{ { "outBytes", ParamPassingMode::Mut } }};
    const Array<SynthByteSpanParam, 1> s_InBytesParams = {{ { "inBytes", ParamPassingMode::In } }};
    const Array<SynthByteSpanParam, 2> s_PatchBytesParams = {{
        { "outBytes", ParamPassingMode::Mut },
        { "outMask", ParamPassingMode::Mut },
    }};

    for(usize idx = 0u; idx < origClassCount; ++idx){
        ClassDecl* cls = unit.classes[idx];
        if(!cls || cls->isExtern || cls->isAbstract)
            continue;

        if(cls->isMaterialBlock() && !(cls->isMaterialConstant && cls->isMaterialMutable) && !cls->isMaterialInterface){
            addSynthMethod(*cls, "materialBlockByteSize", "u32", true, {});
            addSynthMethod(*cls, "packMaterialBytes", "b8", true, Span<const SynthByteSpanParam>(s_OutBytesParams.data(), s_OutBytesParams.size()));
            addSynthMethod(*cls, "unpackMaterialBytes", "b8", false, Span<const SynthByteSpanParam>(s_InBytesParams.data(), s_InBytesParams.size()));

            if(cls->isMaterialMutable){
                MString patchNameBuf(arena);
                patchNameBuf.append(cls->name.data(), cls->name.size());
                patchNameBuf.append("Patch");
                const MStringView patchName(patchNameBuf.data(), patchNameBuf.size());
                if(classMap.find(patchName) == classMap.end()){
                    ClassDecl* patchCls = AllocateAstNode<ClassDecl>(arena);
                    patchCls->name = InternArenaString(arena, patchName);
                    patchCls->span = cls->span;
                    patchCls->isMaterialMutablePatch = true;
                    patchCls->materialSourceClass = cls;
                    patchCls->isImported = cls->isImported;
                    patchCls->importedSourceFile = cls->importedSourceFile;
                    patchCls->cppNamespace = cls->cppNamespace;
                    patchCls->requiredHeader = cls->requiredHeader;

                    for(const FieldDecl* srcField : cls->fields){
                        if(!srcField || srcField->isStatic || !srcField->type)
                            continue;
                        FieldDecl* dstField = AllocateAstNode<FieldDecl>(arena);
                        dstField->name = srcField->name;
                        dstField->type = makeOptionalTypeRef(srcField->type, srcField->span);
                        dstField->span = srcField->span;
                        dstField->access = AccessSpecifier::Public;
                        patchCls->fields.push_back(dstField);
                    }

                    addSynthMethod(*patchCls, "materialBlockByteSize", "u32", true, {});
                    addSynthMethod(*patchCls, "hasAnyOverride", "b8", true, {});
                    addSynthMethod(*patchCls, "packPatchBytes", "b8", true, Span<const SynthByteSpanParam>(s_PatchBytesParams.data(), s_PatchBytesParams.size()));

                    unit.classes.push_back(patchCls);
                    classMap.emplace(patchCls->name, patchCls);
                    mutablePatchByBlock.emplace(cls->name, patchCls);
                }
            }
        }
    }

    for(usize idx = 0u; idx < origClassCount; ++idx){
        ClassDecl* cls = unit.classes[idx];
        if(!cls || cls->isExtern || cls->isAbstract || !cls->isMaterialInterface || cls->isMaterialBlock())
            continue;

        addSynthMethod(*cls, "materialTypedLayoutHash", "u64", true, {});
        addSynthMethod(*cls, "materialConstantByteSize", "u32", true, {});
        addSynthMethod(*cls, "materialMutableByteSize", "u32", true, {});
        addSynthMethod(*cls, "packConstantBytes", "b8", true, Span<const SynthByteSpanParam>(s_OutBytesParams.data(), s_OutBytesParams.size()));
        addSynthMethod(*cls, "unpackConstantBytes", "b8", false, Span<const SynthByteSpanParam>(s_InBytesParams.data(), s_InBytesParams.size()));
        addSynthMethod(*cls, "packMutableBytes", "b8", true, Span<const SynthByteSpanParam>(s_OutBytesParams.data(), s_OutBytesParams.size()));
        addSynthMethod(*cls, "unpackMutableBytes", "b8", false, Span<const SynthByteSpanParam>(s_InBytesParams.data(), s_InBytesParams.size()));

        struct MutableFieldPatchPair{
            const FieldDecl* field;
            ClassDecl* patchClass;
        };
        MVector<MutableFieldPatchPair> mutableFields(arena);
        for(const FieldDecl* blkField : cls->fields){
            if(!blkField || blkField->isStatic || !blkField->type)
                continue;
            const ClassDecl* blkCls = resolveAliasClass(blkField->type);
            if(!blkCls)
                continue;
            const auto patchIt = mutablePatchByBlock.find(blkCls->name);
            if(patchIt != mutablePatchByBlock.end() && patchIt->second)
                mutableFields.push_back(MutableFieldPatchPair{ blkField, patchIt->second });
        }

        if(!mutableFields.empty()){
            MString patchNameBuf(arena);
            patchNameBuf.append(cls->name.data(), cls->name.size());
            patchNameBuf.append("Patch");
            const MStringView patchName(patchNameBuf.data(), patchNameBuf.size());
            if(classMap.find(patchName) == classMap.end()){
                ClassDecl* ifacePatch = AllocateAstNode<ClassDecl>(arena);
                ifacePatch->name = InternArenaString(arena, patchName);
                ifacePatch->span = cls->span;
                ifacePatch->isMaterialInterfacePatch = true;
                ifacePatch->materialSourceClass = cls;
                ifacePatch->isImported = cls->isImported;
                ifacePatch->importedSourceFile = cls->importedSourceFile;
                ifacePatch->cppNamespace = cls->cppNamespace;
                ifacePatch->requiredHeader = cls->requiredHeader;

                for(const MutableFieldPatchPair& pair : mutableFields){
                    FieldDecl* dstField = AllocateAstNode<FieldDecl>(arena);
                    dstField->name = pair.field->name;
                    dstField->type = makeSimpleTypeRef(pair.patchClass->name, pair.field->span);
                    dstField->span = pair.field->span;
                    dstField->access = AccessSpecifier::Public;
                    ifacePatch->fields.push_back(dstField);
                }

                addSynthMethod(*ifacePatch, "materialTypedLayoutHash", "u64", true, {});
                addSynthMethod(*ifacePatch, "materialMutableByteSize", "u32", true, {});
                addSynthMethod(*ifacePatch, "hasAnyOverride", "b8", true, {});
                addSynthMethod(*ifacePatch, "packMutablePatch", "b8", true, Span<const SynthByteSpanParam>(s_PatchBytesParams.data(), s_PatchBytesParams.size()));

                unit.classes.push_back(ifacePatch);
                classMap.emplace(ifacePatch->name, ifacePatch);
            }
        }
    }
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
