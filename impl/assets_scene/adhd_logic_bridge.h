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


struct BridgedLogicEnumEntry{
    Core::ECS::LogicText name{};
    i64 value = 0;
};

struct BridgedLogicField{
    Core::ECS::LogicText name{};
    Core::ECS::LogicFieldKind::Enum kind = Core::ECS::LogicFieldKind::None;
    Core::ECS::LogicText auxTypeName{};
    usize enumBegin = 0u;
    usize enumCount = 0u;
};

class BridgedLogicMetadata final : NoCopy{
public:
    BridgedLogicMetadata()noexcept;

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

    [[nodiscard]] AStringView logicTypeName()const noexcept{ return m_logicTypeName.view(); }
    [[nodiscard]] AStringView className()const noexcept{ return m_className.view(); }
    [[nodiscard]] AStringView errorMessage()const noexcept{ return AStringView(m_errorMessage); }
    [[nodiscard]] usize fieldCount()const noexcept{ return m_fields.size(); }
    [[nodiscard]] const BridgedLogicField& fieldAt(usize index)const noexcept{ return m_fields[index]; }
    [[nodiscard]] const BridgedLogicEnumEntry& enumEntryAt(usize index)const noexcept{ return m_enumEntries[index]; }
    [[nodiscard]] usize includedPathCount()const noexcept{ return m_includedPaths.size(); }
    [[nodiscard]] AStringView includedPathAt(usize index)const noexcept{ return AStringView(m_includedPaths[index]); }


private:
    [[nodiscard]] b8 extractFromFileNative(BasicStringView<tchar> filePathNative, Span<const BasicStringView<tchar>> includeDirNatives);

    Core::Alloc::GlobalArena m_arena;
    Core::ECS::LogicText m_logicTypeName{};
    Core::ECS::LogicText m_className{};
    AString<Core::Alloc::GlobalArena> m_errorMessage;
    Vector<BridgedLogicField, Core::Alloc::GlobalArena> m_fields;
    Vector<BridgedLogicEnumEntry, Core::Alloc::GlobalArena> m_enumEntries;
    Vector<AString<Core::Alloc::GlobalArena>, Core::Alloc::GlobalArena> m_includedPaths;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////
