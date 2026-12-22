// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "adhd_bridge_utils.h"
#include <core/alloc/general.h>
#include <core/ecs/logic.h>
#include <global/filesystem/path.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NWB::Impl{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct BridgedSubsystemEnumEntry{
    Core::ECS::LogicText name{};
    i64 value = 0;
};

struct BridgedSubsystemField{
    Core::ECS::LogicText name{};
    Core::ECS::LogicFieldKind::Enum kind = Core::ECS::LogicFieldKind::None;
    Core::ECS::LogicText auxTypeName{};
    usize enumBegin = 0u;
    usize enumCount = 0u;
    Core::ECS::LogicText defaultAssetRef{};
    usize defaultListBegin = 0u;
    usize defaultListCount = 0u;
};

class BridgedSubsystemMetadata final : NoCopy{
public:
    BridgedSubsystemMetadata()noexcept;

    void clear()noexcept;
    template<typename FileArenaT, typename DirArenaT>
    [[nodiscard]] b8 extractFromFile(const ::Path<FileArenaT>& filePath, const Span<const ::Path<DirArenaT>> includeDirectories){
        return AdhdBridgeDetail::ExtractMetadataWithIncludeViews(
            m_arena,
            filePath,
            includeDirectories,
            [this](const BasicStringView<tchar> filePathNative, const Span<const BasicStringView<tchar>> dirViews){
                return extractFromFileNative(filePathNative, dirViews);
            }
        );
    }

    [[nodiscard]] AStringView subsystemTypeName()const noexcept{ return m_subsystemTypeName.view(); }
    [[nodiscard]] AStringView className()const noexcept{ return m_className.view(); }
    [[nodiscard]] AStringView errorMessage()const noexcept{ return AStringView(m_errorMessage); }
    [[nodiscard]] usize parentTypeNameCount()const noexcept{ return m_parentTypeNames.size(); }
    [[nodiscard]] AStringView parentTypeNameAt(usize index)const noexcept{ return m_parentTypeNames[index].view(); }
    [[nodiscard]] usize fieldCount()const noexcept{ return m_fields.size(); }
    [[nodiscard]] const BridgedSubsystemField& fieldAt(usize index)const noexcept{ return m_fields[index]; }
    [[nodiscard]] const BridgedSubsystemEnumEntry& enumEntryAt(usize index)const noexcept{ return m_enumEntries[index]; }
    [[nodiscard]] AStringView defaultAssetRefListItemAt(usize index)const noexcept{ return m_defaultAssetRefListItems[index].view(); }
    [[nodiscard]] usize includedPathCount()const noexcept{ return m_includedPaths.size(); }
    [[nodiscard]] AStringView includedPathAt(usize index)const noexcept{ return AStringView(m_includedPaths[index]); }


private:
    [[nodiscard]] b8 extractFromFileNative(BasicStringView<tchar> filePathNative, Span<const BasicStringView<tchar>> includeDirNatives);

    Core::Alloc::GlobalArena m_arena;
    Core::ECS::LogicText m_subsystemTypeName{};
    Core::ECS::LogicText m_className{};
    AString<Core::Alloc::GlobalArena> m_errorMessage;
    Vector<Core::ECS::LogicText, Core::Alloc::GlobalArena> m_parentTypeNames;
    Vector<BridgedSubsystemField, Core::Alloc::GlobalArena> m_fields;
    Vector<BridgedSubsystemEnumEntry, Core::Alloc::GlobalArena> m_enumEntries;
    Vector<Core::ECS::LogicText, Core::Alloc::GlobalArena> m_defaultAssetRefListItems;
    Vector<AString<Core::Alloc::GlobalArena>, Core::Alloc::GlobalArena> m_includedPaths;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
