// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/assets/manager.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::EcsGraphics{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class TestFallbackBinarySource final : public Core::Assets::IAssetBinarySource{
private:
    using EntryMap = HashMap<Name, Core::Assets::AssetBytes, Core::Assets::AssetArena, Hasher<Name>, EqualTo<Name>>;


public:
    explicit TestFallbackBinarySource(Core::Assets::AssetArena& arena)noexcept
        : m_arena(arena)
        , m_entries(0u, Hasher<Name>(), EqualTo<Name>(), arena)
    {}


public:
    void put(const Name& virtualPath, const Span<const u8> bytes){
        Core::Assets::AssetBytes copy(m_arena);
        copy.assign(bytes.data(), bytes.data() + bytes.size());
        m_entries.insert_or_assign(virtualPath, Move(copy));
    }

    virtual b8 readAssetBinary(const Name& virtualPath, Core::Assets::AssetBytes& outBinary)const override{
        outBinary.clear();
        const auto found = m_entries.find(virtualPath);
        if(found == m_entries.end())
            return false;
        outBinary.assign(found->second.begin(), found->second.end());
        return true;
    }


private:
    Core::Assets::AssetArena& m_arena;
    EntryMap m_entries;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

