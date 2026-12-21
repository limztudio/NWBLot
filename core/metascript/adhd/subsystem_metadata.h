// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "logic_metadata.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct SubsystemFieldMetadata{
    MString name;
    LogicMetadataFieldKind::Enum kind = LogicMetadataFieldKind::None;
    MString auxTypeName;
    MVector<LogicEnumEntryMetadata> enumEntries;
    MString defaultAssetRef;
    MVector<MString> defaultAssetRefList;


public:
    explicit SubsystemFieldMetadata(MetaArena& arena)noexcept
        : name(arena)
        , auxTypeName(arena)
        , enumEntries(arena)
        , defaultAssetRef(arena)
        , defaultAssetRefList(arena)
    {}
};

struct ExtractedSubsystemClassMetadata{
    MString subsystemTypeName;
    MString className;
    MVector<MString> parentSubsystemTypeNames;
    MVector<SubsystemFieldMetadata> fields;


public:
    explicit ExtractedSubsystemClassMetadata(MetaArena& arena)noexcept
        : subsystemTypeName(arena)
        , className(arena)
        , parentSubsystemTypeNames(arena)
        , fields(arena)
    {}
};


class SubsystemMetadataExtractor final{
public:
    [[nodiscard]] static b8 ExtractFromFile(
        const ::Path<MetaArena>& filePath,
        Span<const ::Path<MetaArena>> includeDirectories,
        MetaArena& arena,
        ExtractedSubsystemClassMetadata& outMetadata,
        MVector<MString>& outIncludedPaths,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 ExtractFromSource(
        MStringView source,
        MStringView virtualFilePath,
        IIncludeResolver* includeResolver,
        MetaArena& arena,
        ExtractedSubsystemClassMetadata& outMetadata,
        MVector<ParseError>& outErrors
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
