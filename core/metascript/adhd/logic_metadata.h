// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/metascript/preprocessor.h>

#include "sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace LogicMetadataFieldKind{
    enum Enum : u8{
        None = 0u,
        Bool = 1u,
        I8 = 2u,
        I16 = 3u,
        I32 = 4u,
        I64 = 5u,
        U8 = 6u,
        U16 = 7u,
        U32 = 8u,
        U64 = 9u,
        F32 = 10u,
        F64 = 11u,
        F32x2 = 12u,
        F32x3 = 13u,
        F32x4 = 14u,
        I32x2 = 15u,
        I32x3 = 16u,
        I32x4 = 17u,
        U32x2 = 18u,
        U32x3 = 19u,
        U32x4 = 20u,
        Name = 21u,
        String = 22u,
        CompactString = 23u,
        AssetRef = 24u,
        EnumValue = 25u,
        AssetRefList = 26u,
        kCount = 27u
    };
};

struct LogicEnumEntryMetadata{
    MString name;
    i64 value = 0;


public:
    explicit LogicEnumEntryMetadata(MetaArena& arena)noexcept
        : name(arena)
    {}
};

struct LogicFieldMetadata{
    MString name;
    LogicMetadataFieldKind::Enum kind = LogicMetadataFieldKind::None;
    MString auxTypeName;
    MVector<LogicEnumEntryMetadata> enumEntries;


public:
    explicit LogicFieldMetadata(MetaArena& arena)noexcept
        : name(arena)
        , auxTypeName(arena)
        , enumEntries(arena)
    {}
};

struct ExtractedLogicClassMetadata{
    MString logicTypeName;
    MString className;
    MVector<LogicFieldMetadata> fields;


public:
    explicit ExtractedLogicClassMetadata(MetaArena& arena)noexcept
        : logicTypeName(arena)
        , className(arena)
        , fields(arena)
    {}
};


class LogicMetadataExtractor final{
public:
    [[nodiscard]] static b8 ExtractFromFile(
        const ::Path<MetaArena>& filePath,
        Span<const ::Path<MetaArena>> includeDirectories,
        MetaArena& arena,
        ExtractedLogicClassMetadata& outMetadata,
        MVector<MString>& outIncludedPaths,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 ExtractFromSource(
        MStringView source,
        MStringView virtualFilePath,
        IIncludeResolver* includeResolver,
        MetaArena& arena,
        ExtractedLogicClassMetadata& outMetadata,
        MVector<ParseError>& outErrors
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
