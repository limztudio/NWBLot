// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "registry.h"

#include <core/common/log.h>

#include <global/assert.h>
#include <global/not_null.h>
#include <global/scope_exit.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


void AssetRegistry::waitForEntryDrain(const CodecEntry& entry)const noexcept{
    if(entry.activeDeserializations.load(MemoryOrder::seq_cst) == 0u)
        return;

    m_waitingModifiers.fetch_add(1u, MemoryOrder::seq_cst);
    {
        UniqueLock idleLock(m_idleMutex);
        m_idleCondition.wait(idleLock, [&entry]()noexcept{ return entry.activeDeserializations.load(MemoryOrder::seq_cst) == 0u; });
    }
    m_waitingModifiers.fetch_sub(1u, MemoryOrder::seq_cst);
}

b8 AssetRegistry::registerCodec(UniquePtr<IAssetCodec>&& codec, const b8 replaceExisting){
    if(!codec){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetRegistry: rejected null codec registration"));
        return false;
    }

    const Name typeName = codec->assetType();
    if(!typeName){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetRegistry: rejected codec registration with empty asset type"));
        return false;
    }

    CodecEntryPtr newEntry = MakeArenaUnique<CodecEntry>(m_arena, Move(codec));
    if(!newEntry)
        return false;

    CodecEntryPtr replacedEntry(nullptr, ArenaDeleter<CodecEntry, AssetArena>(m_arena));
    {
        NothrowScopedLock lock(m_codecLock);
        auto found = m_codecs.find(typeName);
        if(found != m_codecs.end()){
            if(!replaceExisting){
                NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetRegistry: codec for type '{}' is already registered"), ConvertString(typeName.resolvedText()));
                return false;
            }

            replacedEntry = Move(found.value());
            found.value() = Move(newEntry);
        }
        else if(!m_codecs.emplace(typeName, Move(newEntry)).second){
            FOUNDATION_ASSERT(false);
            return false;
        }
    }
    if(replacedEntry)
        waitForEntryDrain(*replacedEntry);
    return true;
}

b8 AssetRegistry::unregisterCodec(const Name& assetType)noexcept{
    if(!assetType)
        return false;

    CodecEntryPtr removedEntry(nullptr, ArenaDeleter<CodecEntry, AssetArena>(m_arena));
    {
        NothrowScopedLock lock(m_codecLock);
        auto found = m_codecs.find(assetType);
        if(found == m_codecs.end())
            return false;
        removedEntry = Move(found.value());
        m_codecs.erase(found);
    }
    if(removedEntry)
        waitForEntryDrain(*removedEntry);
    return true;
}

Expected<UniquePtr<IAsset>> AssetRegistry::deserializeAsset(const Name& assetType, const Name& virtualPath, const Span<const u8> binary)const{
    if(!assetType){
        NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetRegistry: asset type is empty"));
        return MakeUnexpected(Failure{});
    }

    CodecEntry* rawEntry = nullptr;
    {
        NothrowScopedLock lock(m_codecLock);
        const auto found = m_codecs.find(assetType);
        if(found == m_codecs.end()){
            NWB_LOGGER_ERROR(FOUNDATION_TEXT("AssetRegistry: no codec for type '{}'"), ConvertString(assetType.resolvedText()));
            return MakeUnexpected(Failure{});
        }
        rawEntry = found.value().get();
        if(!rawEntry || !rawEntry->codec)
            return MakeUnexpected(Failure{});
        rawEntry->activeDeserializations.fetch_add(1u, MemoryOrder::seq_cst);
    }
    ScopeExit releaseActive([this, rawEntry]()noexcept{
        if(rawEntry->activeDeserializations.fetch_sub(1u, MemoryOrder::seq_cst) == 1u && m_waitingModifiers.load(MemoryOrder::seq_cst) != 0u){
            NothrowScopedLock lock(m_idleMutex);
            m_idleCondition.notify_all();
        }
    });
    const NotNull<IAssetCodec*> codec(rawEntry->codec.get());
    return codec->deserialize(virtualPath, binary, m_arena);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

