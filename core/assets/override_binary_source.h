// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "manager.h"

#include <global/sync.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class OverrideAssetBinarySource final : public IAssetBinarySource{
private:
    using OverrideMap = HashMap<Name, AssetBytes, AssetArena, Hasher<Name>, EqualTo<Name>>;


public:
    explicit OverrideAssetBinarySource(AssetArena& arena, const IAssetBinarySource& fallback)noexcept
        : m_arena(arena)
        , m_fallback(fallback)
        , m_overrides(0u, Hasher<Name>(), EqualTo<Name>(), arena)
    {}


public:
    void setOverride(const Name& virtualPath, const Span<const u8> bytes){
        AssetBytes copy(m_arena);
        copy.assign(bytes.data(), bytes.data() + bytes.size());
        const FutexGuard lock = AcquireFutex(m_mutex);
        m_overrides.insert_or_assign(virtualPath, Move(copy));
    }

    b8 clearOverride(const Name& virtualPath){
        const FutexGuard lock = AcquireFutex(m_mutex);
        return m_overrides.erase(virtualPath) > 0u;
    }

    void clearAll(){
        const FutexGuard lock = AcquireFutex(m_mutex);
        m_overrides.clear();
    }

    [[nodiscard]] b8 hasOverride(const Name& virtualPath)const{
        const FutexGuard lock = AcquireFutex(m_mutex);
        return m_overrides.find(virtualPath) != m_overrides.end();
    }

    [[nodiscard]] usize overrideCount()const{
        const FutexGuard lock = AcquireFutex(m_mutex);
        return m_overrides.size();
    }


public:
    virtual b8 readAssetBinary(const Name& virtualPath, AssetBytes& outBinary)const override{
        outBinary.clear();
        {
            const FutexGuard lock = AcquireFutex(m_mutex);
            const auto found = m_overrides.find(virtualPath);
            if(found != m_overrides.end()){
                outBinary.assign(found->second.begin(), found->second.end());
                return true;
            }
        }
        return m_fallback.readAssetBinary(virtualPath, outBinary);
    }

    [[nodiscard]] virtual b8 visitAssetBinary(
        const Name& virtualPath,
        AssetArena& fallbackArena,
        void* const context,
        b8 (* const visitor)(void* context, Span<const u8> bytes)
    )const override{
        if(!visitor)
            return false;

        AssetBytes copied(fallbackArena);
        b8 foundOverride = false;
        {
            const FutexGuard lock = AcquireFutex(m_mutex);
            const auto found = m_overrides.find(virtualPath);
            if(found != m_overrides.end()){
                copied.assign(found->second.begin(), found->second.end());
                foundOverride = true;
            }
        }
        if(foundOverride)
            return visitor(context, Span<const u8>(copied.data(), copied.size()));

        return m_fallback.visitAssetBinary(virtualPath, fallbackArena, context, visitor);
    }


private:
    AssetArena& m_arena;
    const IAssetBinarySource& m_fallback;
    mutable Futex m_mutex;
    OverrideMap m_overrides;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_ASSETS_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

