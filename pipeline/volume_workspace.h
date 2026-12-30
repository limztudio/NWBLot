// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <pipeline/cook_workspace.h>

#include <core/assets/volume/asset_volume_writer.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Pipeline{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CookVolumeManifest final : NoCopy{
public:
    explicit CookVolumeManifest(AssetCookWorkspace& workspace)
        : m_workspace(workspace)
        , manifest(workspace.arena)
    {}


public:
    [[nodiscard]] b8 reserve(const u64 count){ return Core::Assets::AssetsVolumeCookDetail::ReserveAssetVolumePackManifest(count, manifest); }
    [[nodiscard]] b8 append(const Name path, const Span<const u8> bytes){ return Core::Assets::AssetsVolumeCookDetail::AppendPayloadBytesToManifest(manifest, path, bytes); }
    template<typename A>
    [[nodiscard]] Expected<Core::Assets::AssetsVolumeCookDetail::AssetVolumeWriteResult> writeVolume(const ::Path<A>& output, const AStringView configuration, const Core::Assets::AssetFilesystemPublisher publisher)const{
        return Core::Assets::AssetsVolumeCookDetail::WriteAssetVolume(Path(m_workspace.arena, output), configuration, manifest, publisher, m_workspace.scratch);
    }


private:
    AssetCookWorkspace& m_workspace;


public:
    Core::Assets::AssetsVolumeCookDetail::AssetVolumePackManifest manifest;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

