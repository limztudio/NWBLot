// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(NWB_COOK)


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "asset_producer_fingerprint.h"

#include <core/common/log.h>

#include <global/filesystem/executable_paths.h>
#include <global/filesystem/operations.h>
#include <global/sync.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace __hidden_asset_producer_fingerprint{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct CachedProducerFingerprint final : NoCopy{
    Futex lock;
    Sha256Digest digest = {};
    b8 initialized = false;
    b8 resolved = false;
};

[[nodiscard]] CachedProducerFingerprint& QueryCachedProducerFingerprint()noexcept{
    static CachedProducerFingerprint s_Cache;
    return s_Cache;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AssetProducerFingerprint::Resolve([[maybe_unused]] ScratchArena& scratchArena, b8& useAssetCache, Sha256Digest& producerDigest){
    if(!useAssetCache)
        return;

    __hidden_asset_producer_fingerprint::CachedProducerFingerprint& cache = __hidden_asset_producer_fingerprint::QueryCachedProducerFingerprint();
    UniqueLock<Futex> guard(cache.lock);
    if(!cache.initialized){
        b8 resolved = true;
        Sha256Digest digest = {};
        {
            ScratchArena localScratch;
            ::Path<ScratchArena> executablePath(localScratch);
#if defined(FOUNDATION_PLATFORM_LINUX)
            executablePath = ::Path<ScratchArena>(localScratch, "/proc/self/exe");
#else
            auto resolvedExecutablePath = ExecutablePaths(localScratch).path();
            if(!resolvedExecutablePath){
                NWB_LOGGER_WARNING(FOUNDATION_TEXT("AssetCook: disabling asset cache because the producer executable path is unavailable: {}"), ConvertString(resolvedExecutablePath.error().message()));
                resolved = false;
            }
            else
                executablePath = Move(*resolvedExecutablePath);
#endif
            if(resolved){
                Vector<u8, ScratchArena> executableBytes(localScratch);
                const auto read = ReadBinaryFile(executablePath, executableBytes);
                if(!read){
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("AssetCook: disabling asset cache because producer executable '{}' could not be read: {}"), PathToString<tchar>(executablePath), ConvertString(read.error().message()));
                    resolved = false;
                }
                else if(executableBytes.empty()){
                    NWB_LOGGER_WARNING(FOUNDATION_TEXT("AssetCook: disabling asset cache because producer executable '{}' is empty"), PathToString<tchar>(executablePath));
                    resolved = false;
                }
                else
                    digest = ComputeSha256(BinaryByteView{ executableBytes.data(), executableBytes.size() });
            }
        }
        cache.resolved = resolved;
        cache.digest = digest;
        cache.initialized = true;
    }

    if(cache.resolved)
        producerDigest = cache.digest;
    else
        useAssetCache = false;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

