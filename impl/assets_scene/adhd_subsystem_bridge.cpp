// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "adhd_subsystem_bridge.h"

#include <core/metascript/adhd/subsystem_metadata.h>
#include <core/metascript/arena_names.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


BridgedSubsystemMetadata::BridgedSubsystemMetadata()noexcept
    : m_arena(Name("impl/assets_scene/subsystem_metadata_bridge"))
    , m_errorMessage(m_arena)
    , m_parentTypeNames(m_arena)
    , m_fields(m_arena)
    , m_enumEntries(m_arena)
    , m_defaultAssetRefListItems(m_arena)
    , m_includedPaths(m_arena)
{}

void BridgedSubsystemMetadata::clear()noexcept{
    m_subsystemTypeName.clear();
    m_className.clear();
    m_errorMessage.clear();
    m_parentTypeNames.clear();
    m_fields.clear();
    m_enumEntries.clear();
    m_defaultAssetRefListItems.clear();
    m_includedPaths.clear();
}

b8 BridgedSubsystemMetadata::extractFromFileNative(const BasicStringView<tchar> filePathNative, const Span<const BasicStringView<tchar>> includeDirNatives){
    clear();

    Core::Metascript::MetaArena metaArena(Name("impl/assets_scene/subsystem_metadata_extract"));
    ::Path<Core::Metascript::MetaArena> metaFilePath(metaArena, filePathNative);
    Core::Metascript::MVector<::Path<Core::Metascript::MetaArena>> metaIncludeDirs(metaArena);
    metaIncludeDirs.reserve(includeDirNatives.size());
    for(const BasicStringView<tchar> dirNative : includeDirNatives)
        metaIncludeDirs.emplace_back(metaArena, dirNative);

    Core::Metascript::Adhd::ExtractedSubsystemClassMetadata extracted(metaArena);
    Core::Metascript::MVector<Core::Metascript::MString> included(metaArena);
    Core::Metascript::MVector<Core::Metascript::ParseError> errors(metaArena);

    if(!Core::Metascript::Adhd::SubsystemMetadataExtractor::ExtractFromFile(
        metaFilePath,
        Span<const ::Path<Core::Metascript::MetaArena>>(metaIncludeDirs.data(), metaIncludeDirs.size()),
        metaArena,
        extracted,
        included,
        errors
    )){
        if(!errors.empty())
            m_errorMessage.assign(errors[0].message.data(), errors[0].message.size());
        else
            m_errorMessage.assign("failed to extract subsystem script metadata");
        return false;
    }

    if(!m_subsystemTypeName.assign(AStringView(extracted.subsystemTypeName.data(), extracted.subsystemTypeName.size()))){
        m_errorMessage.assign("subsystem type name exceeds LogicText capacity");
        return false;
    }
    if(!m_className.assign(AStringView(extracted.className.data(), extracted.className.size()))){
        m_errorMessage.assign("subsystem class name exceeds LogicText capacity");
        return false;
    }

    m_parentTypeNames.reserve(extracted.parentSubsystemTypeNames.size());
    for(const Core::Metascript::MString& parent : extracted.parentSubsystemTypeNames){
        Core::ECS::LogicText text{};
        if(!text.assign(AStringView(parent.data(), parent.size()))){
            m_errorMessage.assign("parent subsystem nickname exceeds LogicText capacity");
            return false;
        }
        m_parentTypeNames.push_back(text);
    }

    m_fields.reserve(extracted.fields.size());
    for(const Core::Metascript::Adhd::SubsystemFieldMetadata& srcField : extracted.fields){
        BridgedSubsystemField dstField{};
        if(!dstField.name.assign(AStringView(srcField.name.data(), srcField.name.size()))){
            m_errorMessage.assign("subsystem field name exceeds LogicText capacity");
            return false;
        }
        dstField.kind = static_cast<Core::ECS::LogicFieldKind::Enum>(srcField.kind);
        if(!dstField.auxTypeName.assign(AStringView(srcField.auxTypeName.data(), srcField.auxTypeName.size()))){
            m_errorMessage.assign("subsystem field aux type name exceeds LogicText capacity");
            return false;
        }
        dstField.enumBegin = m_enumEntries.size();
        dstField.enumCount = srcField.enumEntries.size();
        for(const Core::Metascript::Adhd::LogicEnumEntryMetadata& srcEntry : srcField.enumEntries){
            BridgedSubsystemEnumEntry dstEntry{};
            if(!dstEntry.name.assign(AStringView(srcEntry.name.data(), srcEntry.name.size()))){
                m_errorMessage.assign("subsystem enum entry name exceeds LogicText capacity");
                return false;
            }
            dstEntry.value = srcEntry.value;
            m_enumEntries.push_back(dstEntry);
        }
        if(!dstField.defaultAssetRef.assign(AStringView(srcField.defaultAssetRef.data(), srcField.defaultAssetRef.size()))){
            m_errorMessage.assign("subsystem default asset ref exceeds LogicText capacity");
            return false;
        }
        dstField.defaultListBegin = m_defaultAssetRefListItems.size();
        dstField.defaultListCount = srcField.defaultAssetRefList.size();
        for(const Core::Metascript::MString& srcItem : srcField.defaultAssetRefList){
            Core::ECS::LogicText dstItem{};
            if(!dstItem.assign(AStringView(srcItem.data(), srcItem.size()))){
                m_errorMessage.assign("subsystem default asset ref list item exceeds LogicText capacity");
                return false;
            }
            m_defaultAssetRefListItems.push_back(dstItem);
        }
        m_fields.push_back(dstField);
    }

    m_includedPaths.reserve(included.size());
    for(const Core::Metascript::MString& path : included)
        m_includedPaths.emplace_back(path.data(), path.size(), m_arena);
    return true;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
