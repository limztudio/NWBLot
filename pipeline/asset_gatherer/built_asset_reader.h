// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <pipeline/cook_workspace.h>

#include <core/assets/volume/built_asset.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Pipeline{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class BuiltAssetReader final : NoCopy{
public:
    explicit BuiltAssetReader(AssetCookWorkspace& workspace)
        : m_workspace(workspace)
        , m_source(workspace.arena)
        , m_builtEntries(workspace.arena)
    {}


public:
    template<typename A>
    [[nodiscard]] Expected<usize> readBuiltAsset(const ::Path<A>& file){
        const auto payloads = Core::Assets::BuiltAssetDetail::ReadBuiltAsset(Path(m_workspace.arena, file), m_source, m_workspace.scratch);
        if(!payloads)
            return MakeUnexpected(payloads.error());
        m_builtEntries.assign(payloads->begin(), payloads->end());
        return m_builtEntries.size();
    }
    [[nodiscard]] Core::Assets::BuiltAssetDetail::BuiltAssetPayload builtEntry(const usize index)const noexcept{
        return m_builtEntries[index];
    }
    [[nodiscard]] Span<const u8> sourceBytes(const usize offset, const usize size)const{
        return Span<const u8>(m_source).subspan(offset, size);
    }


private:
    AssetCookWorkspace& m_workspace;
    Core::Assets::AssetBytes m_source;
    Core::Assets::AssetVector<Core::Assets::BuiltAssetDetail::BuiltAssetPayload> m_builtEntries;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

