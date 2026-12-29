// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/ecs/logic_field_kind.h>
#include <core/metascript/preprocessor.h>

#include "sema/symbol_table.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace ScriptMetadataKind{
    enum Enum : u8{
        Logic,
        Subsystem,
        kCount
    };
};

struct ScriptEnumEntryMetadata{
    MString name;
    i64 value = 0;


public:
    explicit ScriptEnumEntryMetadata(MetaArena& arena)noexcept
        : name(arena)
    {}
};

struct ScriptFieldMetadata{
    MString name;
    ECS::LogicFieldKind::Enum kind = ECS::LogicFieldKind::None;
    MString auxTypeName;
    MVector<ScriptEnumEntryMetadata> enumEntries;
    MString defaultAssetRef;
    MVector<MString> defaultAssetRefList;


public:
    explicit ScriptFieldMetadata(MetaArena& arena)noexcept
        : name(arena)
        , auxTypeName(arena)
        , enumEntries(arena)
        , defaultAssetRef(arena)
        , defaultAssetRefList(arena)
    {}
};

struct ExtractedScriptClassMetadata{
    MString typeName;
    MString className;
    MVector<MString> parentSubsystemTypeNames;
    MVector<ScriptFieldMetadata> fields;


public:
    explicit ExtractedScriptClassMetadata(MetaArena& arena)noexcept
        : typeName(arena)
        , className(arena)
        , parentSubsystemTypeNames(arena)
        , fields(arena)
    {}

    void clear()noexcept{
        typeName.clear();
        className.clear();
        parentSubsystemTypeNames.clear();
        fields.clear();
    }

    [[nodiscard]] usize fieldIndex(const MStringView name)const noexcept{
        for(usize i = 0u; i < fields.size(); ++i){
            if(MStringView(fields[i].name) == name)
                return i;
        }
        return fields.size();
    }
};


class ScriptMetadataExtractor final{
public:
    [[nodiscard]] static b8 ExtractFromFile(
        ScriptMetadataKind::Enum kind,
        const ::Path<MetaArena>& filePath,
        Span<const ::Path<MetaArena>> includeDirectories,
        MetaArena& arena,
        ExtractedScriptClassMetadata& outMetadata,
        MVector<MString>& outIncludedPaths,
        MVector<ParseError>& outErrors
    );

    [[nodiscard]] static b8 ExtractFromSource(
        ScriptMetadataKind::Enum kind,
        MStringView source,
        MStringView virtualFilePath,
        IIncludeResolver* includeResolver,
        MetaArena& arena,
        ExtractedScriptClassMetadata& outMetadata,
        MVector<ParseError>& outErrors
    );
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ADHD_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

