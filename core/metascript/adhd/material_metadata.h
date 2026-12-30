// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "ast/ast_decl.h"
#include "sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct IIncludeResolver;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_METASCRIPT_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace MaterialBlockClassKind{
    enum Enum : u8{
        None = 0u,
        MaterialConstant = 1u,
        MaterialMutable = 2u,
    };
};

namespace MaterialFieldType{
    enum Enum : u32{
        None = 0u,
        b8 = 1u,
        b8x2 = 2u,
        b8x3 = 3u,
        b8x4 = 4u,
        i8 = 5u,
        i8x2 = 6u,
        i8x3 = 7u,
        i8x4 = 8u,
        u8 = 9u,
        u8x2 = 10u,
        u8x3 = 11u,
        u8x4 = 12u,
        i16 = 13u,
        i16x2 = 14u,
        i16x3 = 15u,
        i16x4 = 16u,
        u16 = 17u,
        u16x2 = 18u,
        u16x3 = 19u,
        u16x4 = 20u,
        i32 = 21u,
        i32x2 = 22u,
        i32x3 = 23u,
        i32x4 = 24u,
        u32 = 25u,
        u32x2 = 26u,
        u32x3 = 27u,
        u32x4 = 28u,
        f16 = 29u,
        f16x2 = 30u,
        f16x3 = 31u,
        f16x4 = 32u,
        f32 = 33u,
        f32x2 = 34u,
        f32x3 = 35u,
        f32x4 = 36u,
        SampledImage2D = 37u,
        Sampler = 38u,
    };
};

struct ExtractedMaterialField{
    MString name;
    MString typeName;
    MaterialFieldType::Enum fieldType = MaterialFieldType::None;
    u32 offset = 0u;
    u32 byteSize = 0u;
    Array<u32, 4u> defaultWords = {{ 0u, 0u, 0u, 0u }};
    const FieldDecl* decl = nullptr;


public:
    explicit ExtractedMaterialField(MetaArena& arena)noexcept
        : name(arena)
        , typeName(arena)
    {}
};

struct ExtractedMaterialBlock{
    MString name;
    MString className;
    MaterialBlockClassKind::Enum blockClass = MaterialBlockClassKind::None;
    u32 storageByteBegin = 0u;
    u32 byteSize = 0u;
    MVector<ExtractedMaterialField> fields;
    ClassDecl* blockClassDecl = nullptr;


public:
    explicit ExtractedMaterialBlock(MetaArena& arena)noexcept
        : name(arena)
        , className(arena)
        , fields(arena)
    {}
};

struct ExtractedMaterialInterface{
    MString name;
    u32 constantByteSize = 0u;
    u32 mutableByteSize = 0u;
    u64 typedLayoutHash = 0u;
    b8 hasMutableBlocks = false;
    MVector<ExtractedMaterialBlock> blocks;


public:
    explicit ExtractedMaterialInterface(MetaArena& arena)noexcept
        : name(arena)
        , blocks(arena)
    {}
};

class MaterialMetadataExtractor final{
public:
    struct ResolvedMaterialBindings{
        ClassDecl* contextClass = nullptr;
        ClassDecl* instanceClass = nullptr;
        MethodDecl* instanceLoader = nullptr;
        b8 ambiguousInstanceLoader = false;
    };


public:
    inline static constexpr u32 s_WordBytes = 4u;
    inline static constexpr u32 s_ComponentsPerValueType = 4u;
    inline static constexpr u32 s_FirstNumericFieldId = static_cast<u32>(MaterialFieldType::b8);
    inline static constexpr u32 s_LastNumericFieldId = static_cast<u32>(MaterialFieldType::f32x4);


public:
    [[nodiscard]] static constexpr b8 IsNumericFieldType(const MaterialFieldType::Enum fieldType)noexcept{
        const u32 raw = static_cast<u32>(fieldType);
        return raw >= s_FirstNumericFieldId && raw <= s_LastNumericFieldId;
    }

    [[nodiscard]] static constexpr b8 IsResourceFieldType(const MaterialFieldType::Enum fieldType)noexcept{
        return fieldType == MaterialFieldType::SampledImage2D || fieldType == MaterialFieldType::Sampler;
    }

    [[nodiscard]] static constexpr u32 FieldComponentCount(const MaterialFieldType::Enum fieldType)noexcept{
        if(!IsNumericFieldType(fieldType))
            return 0u;
        return ((static_cast<u32>(fieldType) - s_FirstNumericFieldId) % s_ComponentsPerValueType) + 1u;
    }

    [[nodiscard]] static constexpr u32 FieldScalarByteSize(const MaterialFieldType::Enum fieldType)noexcept{
        if(!IsNumericFieldType(fieldType))
            return 0u;
        const u32 groupIndex = (static_cast<u32>(fieldType) - s_FirstNumericFieldId) / s_ComponentsPerValueType;
        switch(groupIndex){
        case 0u:
        case 1u:
        case 2u:
            return 1u;
        case 3u:
        case 4u:
        case 7u:
            return 2u;
        case 5u:
        case 6u:
        case 8u:
            return 4u;
        default:
            return 0u;
        }
    }

    [[nodiscard]] static constexpr u32 FieldByteSize(const MaterialFieldType::Enum fieldType)noexcept{
        if(IsResourceFieldType(fieldType))
            return s_WordBytes;
        return FieldComponentCount(fieldType) * FieldScalarByteSize(fieldType);
    }

    [[nodiscard]] static constexpr u32 FieldAlignment(const MaterialFieldType::Enum fieldType)noexcept{
        if(IsResourceFieldType(fieldType))
            return s_WordBytes;
        return FieldScalarByteSize(fieldType);
    }

    [[nodiscard]] static b8 TryAlignFieldOffset(u32 byteOffset, MaterialFieldType::Enum fieldType, u32& outOffset)noexcept;
    [[nodiscard]] static b8 TryAlignBlockByteSize(u32 byteSize, u32& outAlignedByteSize)noexcept;
    [[nodiscard]] static u64 ComputeTypedLayoutHash(const ExtractedMaterialInterface& extracted)noexcept;
    [[nodiscard]] static b8 ResolveMaterialBindings(
        const SymbolTable& symbols,
        ResolvedMaterialBindings& outBindings,
        MStringView* outErrorMsg = nullptr
    )noexcept;
    [[nodiscard]] static MethodDecl* FindMaterialFieldLoader(
        const SymbolTable& symbols,
        const ResolvedMaterialBindings& bindings,
        MaterialBlockClassKind::Enum blockClass,
        MaterialFieldType::Enum fieldType,
        b8* outAmbiguous = nullptr
    )noexcept;

    template<typename OnClassFn, typename OnMethodFn>
    [[nodiscard]] static b8 VisitLoadMaterialDependencies(
        const ClassDecl& interfaceClass,
        const b8 hasSingleArg,
        const b8 requireCompleteBindings,
        const SymbolTable& symbols,
        OnClassFn&& onClassDecl,
        OnMethodFn&& onMethodDecl,
        MetaArena& arena,
        ExtractedMaterialInterface* const outExtracted = nullptr,
        ResolvedMaterialBindings* const outBindings = nullptr
    ){
        if(!onClassDecl(&interfaceClass))
            return false;
        MVector<ParseError> unusedErrors(arena);
        ExtractedMaterialInterface localExtracted(arena);
        ExtractedMaterialInterface& extracted = outExtracted ? *outExtracted : localExtracted;
        if(!ExtractInterface(interfaceClass, symbols, arena, extracted, unusedErrors))
            return false;
        ResolvedMaterialBindings localBindings;
        ResolvedMaterialBindings& bindings = outBindings ? *outBindings : localBindings;
        if(!ResolveMaterialBindings(symbols, bindings) && requireCompleteBindings)
            return false;
        if(bindings.contextClass || requireCompleteBindings){
            if(!onClassDecl(bindings.contextClass))
                return false;
        }
        if(extracted.hasMutableBlocks){
            if(bindings.instanceClass || requireCompleteBindings){
                if(!onClassDecl(bindings.instanceClass))
                    return false;
            }
            if(hasSingleArg && (bindings.instanceLoader || requireCompleteBindings)){
                if(!onMethodDecl(bindings.instanceLoader))
                    return false;
            }
        }
        for(const ExtractedMaterialBlock& blk : extracted.blocks){
            if(blk.blockClassDecl || requireCompleteBindings){
                if(!onClassDecl(blk.blockClassDecl))
                    return false;
            }
            for(const ExtractedMaterialField& field : blk.fields){
                const MethodDecl* const loadFn = FindMaterialFieldLoader(symbols, bindings, blk.blockClass, field.fieldType);
                if(loadFn || requireCompleteBindings){
                    if(!onMethodDecl(loadFn))
                        return false;
                }
            }
        }
        return true;
    }
    [[nodiscard]] static b8 TryClassifyTypeName(MStringView baseTypeName, MaterialFieldType::Enum& outFieldType)noexcept;
    [[nodiscard]] static b8 TryClassifyFieldType(
        const TypeRef* typeRef,
        const SymbolTable& symbols,
        MaterialFieldType::Enum& outFieldType,
        MStringView* outErrorMsg = nullptr
    )noexcept;

    [[nodiscard]] static b8 ValidateMaterialBlockClass(
        const ClassDecl& blockClass,
        const SymbolTable& symbols,
        MetaArena& arena,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 ValidateMaterialInterfaceClass(
        const ClassDecl& interfaceClass,
        const SymbolTable& symbols,
        MetaArena& arena,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 ExtractBlock(
        const ClassDecl& blockClass,
        MStringView blockInstanceName,
        u32 storageByteBegin,
        const SymbolTable& symbols,
        MetaArena& arena,
        ExtractedMaterialBlock& outBlock,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 ExtractInterface(
        const ClassDecl& interfaceClass,
        const SymbolTable& symbols,
        MetaArena& arena,
        ExtractedMaterialInterface& outInterface,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 ExtractFromTranslationUnit(
        const TranslationUnit& unit,
        const SymbolTable& symbols,
        b8 includeImported,
        MetaArena& arena,
        MVector<ExtractedMaterialInterface>& outInterfaces,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 MayDeclareMaterialInterface(
        MStringView sourceText,
        MetaArena& arena
    );

    [[nodiscard]] static b8 ExtractFromSource(
        MStringView sourceText,
        MStringView virtualFilePath,
        Span<const MString> macroDefinitions,
        b8 includeImported,
        MetaArena& arena,
        MVector<ExtractedMaterialInterface>& outInterfaces,
        MVector<ParseError>& outErrors,
        IIncludeResolver* includeResolver = nullptr
    );
};

[[nodiscard]] inline b8 ExtractMaterialInterfaces(
    MStringView source, MStringView path, Span<const MString> macros, b8 includeImported, MetaArena& arena,
    MVector<ExtractedMaterialInterface>& interfaces, MVector<ParseError>& errors, IIncludeResolver& resolver
){
    return MaterialMetadataExtractor::ExtractFromSource(source, path, macros, includeImported, arena, interfaces, errors, &resolver);
}

void ResolveMaterialTypes(MetaArena& arena, TranslationUnit& unit, const SymbolTable& symbols, b8 synthesizeHostTypes);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

