// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <pipeline/volume_workspace.h>

#include <core/assets/volume/built_asset.h>
#include <core/assets/volume/cooked_object_cache.h>
#include <core/assets/volume/volume_prepare_registry.h>
#include <core/common/log.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Pipeline{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class CookVolumePreparation final : NoCopy{
public:
    CookVolumePreparation(AssetCookWorkspace& workspace, const CookFileCatalog& catalog)
        : m_workspace(workspace)
        , m_catalog(catalog)
        , m_parsed(workspace.arena)
        , m_configuration(workspace.arena)
        , m_writers(workspace.arena)
        , m_seen(workspace.scratch)
        , m_context{workspace.arena, catalog.paths, m_configuration, m_parsed, plannedFileCount, m_writers, workspace.scratch}
    {}


public:
    [[nodiscard]] b8 registerEntryTypes(){ return Core::Assets::RegisterAutoCollectedCookEntryTypes(m_parsed.entryRegistry, m_workspace.scratch); }
    [[nodiscard]] b8 parse(Core::CpuTaskScheduler& scheduler){
        const b8 allowEmptyMetadata = !m_catalog.paths.shaderSources.empty();
        return Core::Assets::ParseAssetMetadata(
            m_workspace.arena,
            scheduler,
            m_workspace.scratch,
            m_parsed,
            m_catalog.files,
            m_catalog.paths.repoRoot,
            m_catalog.paths.logicRoots,
            m_catalog.paths.subsystemRoots,
            m_catalog.paths.shaderRoots,
            m_catalog.paths.cacheDirectory,
            allowEmptyMetadata
        );
    }
    void setConfiguration(const AStringView value){ m_configuration.assign(value); }
    void setEmitShaderDebugInfo(const b8 enabled){ m_context.emitShaderDebugInfo = enabled; }
    [[nodiscard]] b8 registerPreparers(){ return Core::Assets::AssetsVolumeCookDetail::RegisterAutoCollectedAssetVolumePreparers(m_context); }
    [[nodiscard]] usize entryCount()const{ return m_parsed.entryRegistry.entryCount(); }
    [[nodiscard]] u64 cachedEntryCount()const noexcept{
        u64 count = 0u;
        for(const Core::Assets::NwbFileAssetCacheRecord& record : m_parsed.fileCacheRecords){
            if(record.loadedFromCache)
                count += static_cast<u64>(record.cachedVirtualPaths.size());
        }
        return count;
    }
    void reservePaths(const usize count){ m_seen.reserve(count); }
    [[nodiscard]] b8 seedCachedPaths(){
        for(const Core::Assets::NwbFileAssetCacheRecord& record : m_parsed.fileCacheRecords){
            if(!record.loadedFromCache)
                continue;
            for(const Name& virtualPath : record.cachedVirtualPaths){
                if(!m_seen.insert(virtualPath.hash()).second){
                    NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetCook: duplicate cached virtual path '{}'"), ConvertString(virtualPath.resolvedText()));
                    return false;
                }
            }
        }
        return true;
    }
    [[nodiscard]] usize writerCount()const{ return m_writers.size(); }
    [[nodiscard]] b8 writeManifest(const usize index, CookVolumeManifest& volume){
        return m_writers[index](volume.manifest, m_seen, m_workspace.scratch);
    }
    [[nodiscard]] b8 writeRegistryObjects(Core::CpuTaskScheduler& scheduler, CookVolumeManifest& volume){
        return Core::Assets::AssetsVolumeCookDetail::BuildRegistryObjectManifestEntries(m_configuration, m_workspace.arena, scheduler, m_workspace.scratch, m_parsed, volume.manifest, m_seen);
    }
    [[nodiscard]] b8 writeBuiltAssets(const Path& output, const CookVolumeManifest& volume)const{
        return Core::Assets::BuiltAssetDetail::WriteBuiltAssets(output, m_parsed.fileCacheRecords, volume.manifest, m_workspace.scratch);
    }


public:
    u64 plannedFileCount = 0u;


private:
    AssetCookWorkspace& m_workspace;
    const CookFileCatalog& m_catalog;
    Core::Assets::ParsedAssetMetadata m_parsed;
    Core::Assets::CookString m_configuration;
    Core::Assets::AssetsVolumeCookDetail::AssetVolumeManifestCookerVector m_writers;
    Core::Assets::CookEntryPathHashSet m_seen;
    Core::Assets::AssetsVolumeCookDetail::AssetVolumePrepareContext m_context;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

