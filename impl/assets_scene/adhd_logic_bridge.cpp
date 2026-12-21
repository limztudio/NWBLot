// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "adhd_logic_bridge.h"

#include <core/metascript/adhd/logic_metadata.h>
#include <core/metascript/arena_names.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using MetaKind = Core::Metascript::Adhd::LogicMetadataFieldKind::Enum;
using EcsKind = Core::ECS::LogicFieldKind::Enum;

static_assert(static_cast<u8>(MetaKind::None) == static_cast<u8>(EcsKind::None));
static_assert(static_cast<u8>(MetaKind::Bool) == static_cast<u8>(EcsKind::Bool));
static_assert(static_cast<u8>(MetaKind::I8) == static_cast<u8>(EcsKind::I8));
static_assert(static_cast<u8>(MetaKind::I16) == static_cast<u8>(EcsKind::I16));
static_assert(static_cast<u8>(MetaKind::I32) == static_cast<u8>(EcsKind::I32));
static_assert(static_cast<u8>(MetaKind::I64) == static_cast<u8>(EcsKind::I64));
static_assert(static_cast<u8>(MetaKind::U8) == static_cast<u8>(EcsKind::U8));
static_assert(static_cast<u8>(MetaKind::U16) == static_cast<u8>(EcsKind::U16));
static_assert(static_cast<u8>(MetaKind::U32) == static_cast<u8>(EcsKind::U32));
static_assert(static_cast<u8>(MetaKind::U64) == static_cast<u8>(EcsKind::U64));
static_assert(static_cast<u8>(MetaKind::F32) == static_cast<u8>(EcsKind::F32));
static_assert(static_cast<u8>(MetaKind::F64) == static_cast<u8>(EcsKind::F64));
static_assert(static_cast<u8>(MetaKind::F32x2) == static_cast<u8>(EcsKind::F32x2));
static_assert(static_cast<u8>(MetaKind::F32x3) == static_cast<u8>(EcsKind::F32x3));
static_assert(static_cast<u8>(MetaKind::F32x4) == static_cast<u8>(EcsKind::F32x4));
static_assert(static_cast<u8>(MetaKind::I32x2) == static_cast<u8>(EcsKind::I32x2));
static_assert(static_cast<u8>(MetaKind::I32x3) == static_cast<u8>(EcsKind::I32x3));
static_assert(static_cast<u8>(MetaKind::I32x4) == static_cast<u8>(EcsKind::I32x4));
static_assert(static_cast<u8>(MetaKind::U32x2) == static_cast<u8>(EcsKind::U32x2));
static_assert(static_cast<u8>(MetaKind::U32x3) == static_cast<u8>(EcsKind::U32x3));
static_assert(static_cast<u8>(MetaKind::U32x4) == static_cast<u8>(EcsKind::U32x4));
static_assert(static_cast<u8>(MetaKind::Name) == static_cast<u8>(EcsKind::Name));
static_assert(static_cast<u8>(MetaKind::String) == static_cast<u8>(EcsKind::String));
static_assert(static_cast<u8>(MetaKind::CompactString) == static_cast<u8>(EcsKind::CompactString));
static_assert(static_cast<u8>(MetaKind::AssetRef) == static_cast<u8>(EcsKind::AssetRef));
static_assert(static_cast<u8>(MetaKind::EnumValue) == static_cast<u8>(EcsKind::EnumValue));
static_assert(static_cast<u8>(MetaKind::AssetRefList) == static_cast<u8>(EcsKind::AssetRefList));
static_assert(static_cast<u8>(MetaKind::kCount) == static_cast<u8>(EcsKind::kCount));


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


BridgedLogicMetadata::BridgedLogicMetadata()noexcept
    : m_arena(Name("impl/assets_scene/logic_metadata_bridge"))
    , m_errorMessage(m_arena)
    , m_fields(m_arena)
    , m_enumEntries(m_arena)
    , m_includedPaths(m_arena)
{}

void BridgedLogicMetadata::clear()noexcept{
    m_logicTypeName.clear();
    m_className.clear();
    m_errorMessage.clear();
    m_fields.clear();
    m_enumEntries.clear();
    m_includedPaths.clear();
}

b8 BridgedLogicMetadata::extractFromFileNative(const BasicStringView<tchar> filePathNative, const Span<const BasicStringView<tchar>> includeDirNatives){
    clear();

    Core::Metascript::MetaArena metaArena(Name("impl/assets_scene/logic_metadata_extract"));
    ::Path<Core::Metascript::MetaArena> metaFilePath(metaArena, filePathNative);
    Core::Metascript::MVector<::Path<Core::Metascript::MetaArena>> metaIncludeDirs(metaArena);
    metaIncludeDirs.reserve(includeDirNatives.size());
    for(const BasicStringView<tchar> dirNative : includeDirNatives)
        metaIncludeDirs.emplace_back(metaArena, dirNative);

    Core::Metascript::Adhd::ExtractedLogicClassMetadata extracted(metaArena);
    Core::Metascript::MVector<Core::Metascript::MString> included(metaArena);
    Core::Metascript::MVector<Core::Metascript::ParseError> errors(metaArena);

    if(!Core::Metascript::Adhd::LogicMetadataExtractor::ExtractFromFile(
        metaFilePath,
        Span<const ::Path<Core::Metascript::MetaArena>>(metaIncludeDirs.data(), metaIncludeDirs.size()),
        metaArena,
        extracted,
        included,
        errors
    )){
        if(!errors.empty()){
            m_errorMessage.assign(errors[0].message.data(), errors[0].message.size());
        }
        else{
            m_errorMessage.assign("failed to extract logic script metadata");
        }
        return false;
    }

    if(!m_logicTypeName.assign(AStringView(extracted.logicTypeName.data(), extracted.logicTypeName.size()))){
        m_errorMessage.assign("logic type name exceeds LogicText capacity");
        return false;
    }
    if(!m_className.assign(AStringView(extracted.className.data(), extracted.className.size()))){
        m_errorMessage.assign("logic class name exceeds LogicText capacity");
        return false;
    }

    m_fields.reserve(extracted.fields.size());
    for(const Core::Metascript::Adhd::LogicFieldMetadata& srcField : extracted.fields){
        BridgedLogicField dstField;
        if(!dstField.name.assign(AStringView(srcField.name.data(), srcField.name.size()))){
            clear();
            m_errorMessage.assign("logic field name exceeds LogicText capacity");
            return false;
        }
        if(!dstField.auxTypeName.assign(AStringView(srcField.auxTypeName.data(), srcField.auxTypeName.size()))){
            clear();
            m_errorMessage.assign("logic field auxiliary type name exceeds LogicText capacity");
            return false;
        }
        dstField.kind = static_cast<Core::ECS::LogicFieldKind::Enum>(static_cast<u8>(srcField.kind));
        dstField.enumBegin = m_enumEntries.size();
        dstField.enumCount = srcField.enumEntries.size();
        m_enumEntries.reserve(m_enumEntries.size() + srcField.enumEntries.size());
        for(const Core::Metascript::Adhd::LogicEnumEntryMetadata& srcEntry : srcField.enumEntries){
            BridgedLogicEnumEntry dstEntry;
            if(!dstEntry.name.assign(AStringView(srcEntry.name.data(), srcEntry.name.size()))){
                clear();
                m_errorMessage.assign("logic enum entry name exceeds LogicText capacity");
                return false;
            }
            dstEntry.value = srcEntry.value;
            m_enumEntries.push_back(dstEntry);
        }
        m_fields.push_back(dstField);
    }

    m_includedPaths.reserve(included.size());
    for(const Core::Metascript::MString& incPath : included)
        m_includedPaths.emplace_back(incPath.data(), incPath.size(), m_arena);

    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
