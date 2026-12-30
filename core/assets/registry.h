// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "module.h"

#include <global/arena_object.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AssetRegistry final : NoCopy{
private:
    struct CodecEntry{
        UniquePtr<IAssetCodec> codec;
        mutable Atomic<usize> activeDeserializations{ 0u };

        explicit CodecEntry(UniquePtr<IAssetCodec>&& inCodec)noexcept
            : codec(Move(inCodec))
        {}
    };


private:
    using CodecEntryPtr = ArenaUniquePtr<CodecEntry, AssetArena>;
    using CodecMap = HashMap<Name, CodecEntryPtr, Alloc::GlobalArena, Hasher<Name>, EqualTo<Name>>;


public:
    explicit AssetRegistry(AssetArena& arena)
        : m_arena(arena)
        , m_codecs(0, Hasher<Name>(), EqualTo<Name>(), arena)
    {}


public:
    b8 registerCodec(UniquePtr<IAssetCodec>&& codec, b8 replaceExisting = false);
    b8 unregisterCodec(const Name& assetType)noexcept;

    [[nodiscard]] Expected<UniquePtr<IAsset>> deserializeAsset(const Name& assetType, const Name& virtualPath, Span<const u8> binary)const;


private:
    void waitForEntryDrain(const CodecEntry& entry)const noexcept;


private:
    mutable Futex m_codecLock;
    mutable Futex m_idleMutex;
    mutable ConditionVariableAny m_idleCondition;
    mutable Atomic<u32> m_waitingModifiers{ 0u };
    AssetArena& m_arena;
    CodecMap m_codecs;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

