// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "slang_type_mapper.h"

#include "../ast/builtin_type_semantics.h"
#include "../codegen/slang/slang_semantics.h"

#include <global/numeric_text.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_slang_type_mapper{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] TypeRef* MakeSimpleTypeRef(MetaArena& arena, const MStringView name){
    TypeRef* ref = AllocateAstNode<TypeRef>(arena);
    ref->name = InternArenaString(arena, name);
    return ref;
}

[[nodiscard]] MStringView MapSlangVectorToAdhdName(
    const slang::TypeReflection::ScalarType elemScalar,
    const u32 lanes,
    const b8 preferRegisterVector
)noexcept{
    if(lanes == 4u && preferRegisterVector){
        if(elemScalar == slang::TypeReflection::ScalarType::Float32)
            return "VectorSingle";
        if(elemScalar == slang::TypeReflection::ScalarType::Float64)
            return "VectorDouble";
        if(elemScalar == slang::TypeReflection::ScalarType::Float16)
            return "VectorHalf";
    }

    if(elemScalar == slang::TypeReflection::ScalarType::Bool){
        if(lanes == 2u) return "b8x2";
        if(lanes == 3u) return "b8x3";
        if(lanes == 4u) return "b8x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::Int8){
        if(lanes == 2u) return "i8x2";
        if(lanes == 3u) return "i8x3";
        if(lanes == 4u) return "i8x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::UInt8){
        if(lanes == 2u) return "u8x2";
        if(lanes == 3u) return "u8x3";
        if(lanes == 4u) return "u8x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::Int16){
        if(lanes == 2u) return "i16x2";
        if(lanes == 3u) return "i16x3";
        if(lanes == 4u) return "i16x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::UInt16){
        if(lanes == 2u) return "u16x2";
        if(lanes == 3u) return "u16x3";
        if(lanes == 4u) return "u16x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::Float16){
        if(lanes == 2u) return "f16x2u";
        if(lanes == 3u) return "f16x3";
        if(lanes == 4u) return "f16x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::Float32){
        if(lanes == 2u) return "f32x2u";
        if(lanes == 3u) return "f32x3u";
        if(lanes == 4u) return "f32x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::Float64){
        if(lanes == 2u) return "f64x2u";
        if(lanes == 3u) return "f64x3u";
        if(lanes == 4u) return "f64x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::Int32){
        if(lanes == 2u) return "i32x2u";
        if(lanes == 3u) return "i32x3u";
        if(lanes == 4u) return "i32x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::UInt32){
        if(lanes == 2u) return "u32x2u";
        if(lanes == 3u) return "u32x3u";
        if(lanes == 4u) return "u32x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::Int64){
        if(lanes == 2u) return "i64x2u";
        if(lanes == 3u) return "i64x3u";
        if(lanes == 4u) return "i64x4";
    }
    else if(elemScalar == slang::TypeReflection::ScalarType::UInt64){
        if(lanes == 2u) return "u64x2u";
        if(lanes == 3u) return "u64x3u";
        if(lanes == 4u) return "u64x4";
    }
    return {};
}

[[nodiscard]] MStringView MapSlangMatrixToAdhdName(
    const slang::TypeReflection::ScalarType elemScalar,
    const u32 rows,
    const u32 cols,
    const b8 preferRegisterMatrix
)noexcept{
    if(rows == 4u && cols == 4u){
        if(elemScalar == slang::TypeReflection::ScalarType::Float32)
            return preferRegisterMatrix ? MStringView("MatrixSingle") : MStringView("f32x4x4");
        if(elemScalar == slang::TypeReflection::ScalarType::Float64)
            return preferRegisterMatrix ? MStringView("MatrixDouble") : MStringView("f64x4x4");
    }
    else if(rows == 3u && cols == 4u){
        if(elemScalar == slang::TypeReflection::ScalarType::Float32) return "f32x3x4";
        if(elemScalar == slang::TypeReflection::ScalarType::Float64) return "f64x3x4";
    }
    else if(rows == 3u && cols == 3u){
        if(elemScalar == slang::TypeReflection::ScalarType::Float32) return "f32x3x3u";
        if(elemScalar == slang::TypeReflection::ScalarType::Float64) return "f64x3x3";
    }
    return {};
}

[[nodiscard]] MStringView MapResourceTypeName(
    const SlangResourceShape shape,
    const SlangResourceAccess access
)noexcept{
    const SlangResourceShape baseShape = static_cast<SlangResourceShape>(shape & SLANG_RESOURCE_BASE_SHAPE_MASK);
    const b8 isRw = (access == SLANG_RESOURCE_ACCESS_READ_WRITE || access == SLANG_RESOURCE_ACCESS_WRITE);
    const b8 isArray = (shape & SLANG_TEXTURE_ARRAY_FLAG) != 0;

    if(baseShape == SLANG_TEXTURE_2D){
        if(isRw)
            return isArray ? MStringView("RWTexture2DArray") : MStringView("RWTexture2D");
        return isArray ? MStringView("Texture2DArray") : MStringView("Texture2D");
    }
    if(baseShape == SLANG_TEXTURE_3D)
        return isRw ? MStringView("RWTexture3D") : MStringView("Texture3D");
    if(baseShape == SLANG_TEXTURE_CUBE && !isArray && !isRw)
        return "TextureCube";
    if(baseShape == SLANG_STRUCTURED_BUFFER)
        return isRw ? MStringView("RWStructuredBuffer") : MStringView("StructuredBuffer");
    if(baseShape == SLANG_BYTE_ADDRESS_BUFFER)
        return isRw ? MStringView("RWByteAddressBuffer") : MStringView("ByteAddressBuffer");
    if(baseShape == SLANG_ACCELERATION_STRUCTURE)
        return "RaytracingAccelerationStructure";
    return {};
}

[[nodiscard]] MStringView TryMapSlangBuiltinNameForComparison(slang::TypeReflection* slangType, b8& outValid)noexcept{
    outValid = false;
    if(!slangType)
        return {};
    const slang::TypeReflection::Kind kind = SlangApi::typeKind(slangType);
    if(kind == slang::TypeReflection::Kind::Scalar){
        outValid = true;
        return MapSlangScalarToAdhdName(SlangApi::typeScalar(slangType));
    }
    if(kind == slang::TypeReflection::Kind::Vector){
        slang::TypeReflection* elem = SlangApi::typeElementType(slangType);
        const usize lanes = SlangApi::typeElementCount(slangType);
        if(!elem || lanes < 2u || lanes > 4u)
            return {};
        outValid = true;
        return MapSlangVectorToAdhdName(SlangApi::typeScalar(elem), static_cast<u32>(lanes), false);
    }
    if(kind == slang::TypeReflection::Kind::Matrix){
        slang::TypeReflection* elem = SlangApi::typeElementType(slangType);
        if(!elem)
            return {};
        outValid = true;
        return MapSlangMatrixToAdhdName(SlangApi::typeScalar(elem), SlangApi::typeRowCount(slangType), SlangApi::typeColumnCount(slangType), false);
    }
    return {};
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


MStringView MapSlangScalarToAdhdName(const slang::TypeReflection::ScalarType scalar)noexcept{
    switch(scalar){
    case slang::TypeReflection::ScalarType::Void:    return "void";
    case slang::TypeReflection::ScalarType::Bool:    return "b8";
    case slang::TypeReflection::ScalarType::Int8:    return "i8";
    case slang::TypeReflection::ScalarType::UInt8:   return "u8";
    case slang::TypeReflection::ScalarType::Int16:   return "i16";
    case slang::TypeReflection::ScalarType::UInt16:  return "u16";
    case slang::TypeReflection::ScalarType::Int32:   return "i32";
    case slang::TypeReflection::ScalarType::UInt32:  return "u32";
    case slang::TypeReflection::ScalarType::Int64:   return "i64";
    case slang::TypeReflection::ScalarType::UInt64:  return "u64";
    case slang::TypeReflection::ScalarType::Float16: return "f16";
    case slang::TypeReflection::ScalarType::Float32: return "f32";
    case slang::TypeReflection::ScalarType::Float64: return "f64";
    default: break;
    }
    return {};
}

TypeRef* MapSlangTypeToAdhd(
    slang::TypeReflection* slangType,
    const b8 preferRegisterVectorOrMatrix,
    MetaArena& arena
){
    if(!slangType)
        return nullptr;

    switch(SlangApi::typeKind(slangType)){
    case slang::TypeReflection::Kind::Scalar:{
        const MStringView scalarName = MapSlangScalarToAdhdName(SlangApi::typeScalar(slangType));
        return scalarName.empty() ? nullptr : __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, scalarName);
    }
    case slang::TypeReflection::Kind::Vector:{
        slang::TypeReflection* elem = SlangApi::typeElementType(slangType);
        const usize count = SlangApi::typeElementCount(slangType);
        if(!elem || count < 2u || count > 4u)
            return nullptr;
        const MStringView vecName = __hidden_slang_type_mapper::MapSlangVectorToAdhdName(
            SlangApi::typeScalar(elem),
            static_cast<u32>(count),
            preferRegisterVectorOrMatrix
        );
        return vecName.empty() ? nullptr : __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, vecName);
    }
    case slang::TypeReflection::Kind::Matrix:{
        slang::TypeReflection* elem = SlangApi::typeElementType(slangType);
        if(!elem)
            return nullptr;
        const MStringView matName = __hidden_slang_type_mapper::MapSlangMatrixToAdhdName(
            SlangApi::typeScalar(elem),
            SlangApi::typeRowCount(slangType),
            SlangApi::typeColumnCount(slangType),
            preferRegisterVectorOrMatrix
        );
        return matName.empty() ? nullptr : __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, matName);
    }
    case slang::TypeReflection::Kind::Array:{
        slang::TypeReflection* elem = SlangApi::typeElementType(slangType);
        const usize count = SlangApi::typeElementCount(slangType);
        TypeRef* mappedElem = MapSlangTypeToAdhd(elem, false, arena);
        if(!mappedElem || count == 0u || count == SLANG_UNBOUNDED_SIZE || count == SLANG_UNKNOWN_SIZE)
            return nullptr;
        TypeRef* arrRef = __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, "Array");
        TypeArg elemArg;
        elemArg.type = mappedElem;
        arrRef->templateArgs.push_back(elemArg);

        Array<char, s_UsizeDecimalDigitCount> countBuf = {};
        const AStringView countStr = FormatDecimal(count, countBuf);
        TypeArg countArg;
        countArg.constantText = InternArenaString(arena, MStringView(countStr.data(), countStr.size()));
        arrRef->templateArgs.push_back(countArg);
        return arrRef;
    }
    case slang::TypeReflection::Kind::ConstantBuffer:{
        TypeRef* cbRef = __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, "ConstantBuffer");
        slang::TypeReflection* elem = SlangApi::typeElementType(slangType);
        if(TypeRef* mappedElem = MapSlangTypeToAdhd(elem, false, arena)){
            TypeArg arg;
            arg.type = mappedElem;
            cbRef->templateArgs.push_back(arg);
        }
        return cbRef;
    }
    case slang::TypeReflection::Kind::SamplerState:{
        const char* rawName = SlangApi::typeName(slangType);
        if(rawName && MStringView(rawName) == "SamplerComparisonState")
            return __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, "SamplerComparisonState");
        return __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, "SamplerState");
    }
    case slang::TypeReflection::Kind::Resource:{
        const SlangResourceShape shape = SlangApi::typeResourceShape(slangType);
        const SlangResourceAccess access = SlangApi::typeResourceAccess(slangType);
        const MStringView resName = __hidden_slang_type_mapper::MapResourceTypeName(shape, access);
        if(resName.empty())
            return nullptr;
        TypeRef* resRef = __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, resName);
        if(resName != "ByteAddressBuffer" && resName != "RWByteAddressBuffer" && resName != "RaytracingAccelerationStructure"){
            if(TypeRef* elemRef = MapSlangTypeToAdhd(SlangApi::typeResourceResult(slangType), false, arena)){
                TypeArg arg;
                arg.type = elemRef;
                resRef->templateArgs.push_back(arg);
            }
        }
        return resRef;
    }
    case slang::TypeReflection::Kind::Struct:
    case slang::TypeReflection::Kind::Enum:
    case slang::TypeReflection::Kind::Interface:
    case slang::TypeReflection::Kind::GenericTypeParameter:{
        const char* rawName = SlangApi::typeName(slangType);
        if(!rawName || rawName[0] == '\0')
            return nullptr;
        const MStringView cleanName = StripScopePrefix(MStringView(rawName));
        if(cleanName.empty())
            return nullptr;
        TypeRef* ref = __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, cleanName);
        const u32 argCount = SlangApi::typeSpecializedArgCount(slangType);
        for(u32 i = 0u; i < argCount; ++i){
            if(TypeRef* argType = MapSlangTypeToAdhd(SlangApi::typeSpecializedArgType(slangType, i), false, arena)){
                TypeArg arg;
                arg.type = argType;
                ref->templateArgs.push_back(arg);
            }
        }
        return ref;
    }
    case slang::TypeReflection::Kind::Specialized:{
        const char* rawName = SlangApi::typeName(slangType);
        if(!rawName || rawName[0] == '\0')
            return nullptr;
        const MStringView cleanName = StripScopePrefix(MStringView(rawName));
        return __hidden_slang_type_mapper::MakeSimpleTypeRef(arena, cleanName);
    }
    default:
        break;
    }
    return nullptr;
}

b8 AreAdhdAndSlangTypesCompatible(
    const TypeRef& adhdType,
    slang::TypeReflection* slangType,
    const SymbolTable& symbols
)noexcept{
    if(!slangType)
        return true;

    const TypeRef* unwrapped = symbols.unwrapTypeAlias(&adhdType);
    const TypeRef& eff = unwrapped ? *unwrapped : adhdType;
    const MStringView baseName = symbols.resolveBaseTypeName(eff.name);

    const slang::TypeReflection::Kind kind = SlangApi::typeKind(slangType);
    if(kind == slang::TypeReflection::Kind::GenericTypeParameter)
        return true;

    const MStringView expectedSlang = SlangSemantics::MapBuiltinValueType(baseName);
    if(!expectedSlang.empty()){
        b8 mappedValid = false;
        const MStringView actualAdhdCanonical = __hidden_slang_type_mapper::TryMapSlangBuiltinNameForComparison(slangType, mappedValid);
        if(mappedValid && !actualAdhdCanonical.empty()){
            const MStringView actualSlang = SlangSemantics::MapBuiltinValueType(actualAdhdCanonical);
            return actualSlang == expectedSlang;
        }
    }

    if(kind == slang::TypeReflection::Kind::Array){
        if(baseName != "Array" || eff.templateArgs.empty() || !eff.templateArgs[0].type)
            return false;
        return AreAdhdAndSlangTypesCompatible(*eff.templateArgs[0].type, SlangApi::typeElementType(slangType), symbols);
    }

    if(kind == slang::TypeReflection::Kind::Struct || kind == slang::TypeReflection::Kind::Enum || kind == slang::TypeReflection::Kind::Interface){
        const char* rawSlangName = SlangApi::typeName(slangType);
        if(!rawSlangName)
            return true;
        const MStringView slangLeaf = StripScopePrefix(MStringView(rawSlangName));
        if(slangLeaf == baseName)
            return true;
        if(const ClassDecl* cls = symbols.findClass(baseName)){
            if(!cls->slangExportName.empty() && StripScopePrefix(cls->slangExportName) == slangLeaf)
                return true;
        }
        if(const EnumDecl* e = symbols.findEnum(baseName)){
            if(!e->slangExportName.empty() && StripScopePrefix(e->slangExportName) == slangLeaf)
                return true;
        }
        if(const InterfaceDecl* iface = symbols.findInterface(baseName)){
            if(!iface->slangExportName.empty() && StripScopePrefix(iface->slangExportName) == slangLeaf)
                return true;
        }
        return false;
    }

    return true;
}

Expr* AllocateSlangIntegerLiteral(MetaArena& arena, const i64 val){
    const u64 absVal = (val < 0)
        ? (0ull - static_cast<u64>(val))
        : static_cast<u64>(val);
    Array<char, s_UsizeDecimalDigitCount> valBuf = {};
    const AStringView digits = FormatDecimal(static_cast<usize>(absVal), valBuf);

    Expr* lit = AllocateAstNode<Expr>(arena);
    lit->kind = ExprKind::IntegerLiteral;
    lit->text = InternArenaString(arena, digits);
    if(val >= 0)
        return lit;

    Expr* neg = AllocateAstNode<Expr>(arena);
    neg->kind = ExprKind::Unary;
    neg->op = TokenType::Minus;
    neg->text = InternArenaString(arena, "-");
    neg->rhs = lit;
    return neg;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

