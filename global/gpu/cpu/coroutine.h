// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <global/type.h>
#include <global/assert.h>
#include <global/limit.h>
#include <global/termination.h>
#include <global/hash_utils.h>

#include <bit>
#include <coroutine>
#include <new>
#include <type_traits>
#include <utility>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace GpuSpanDetail{
    using SuspendAlways = ::std::suspend_always;

    struct CpuCoroutineSlabArena final{
        static constexpr usize s_InitialSlabBytes = 65536u;
        static constexpr usize s_SlabAlign = 64u;

        u8* base = nullptr;
        usize capacity = 0u;
        usize used = 0u;
        usize peakNeeded = 0u;
        u32 depth = 0u;

        CpuCoroutineSlabArena()noexcept = default;
        ~CpuCoroutineSlabArena()noexcept{
            if(base){
                ::operator delete(base, std::align_val_t{ s_SlabAlign });
                base = nullptr;
            }
        }
        CpuCoroutineSlabArena(const CpuCoroutineSlabArena&) = delete;
        CpuCoroutineSlabArena& operator=(const CpuCoroutineSlabArena&) = delete;

        void beginWorkgroup()noexcept{
            if(depth++ == 0u){
                if(!base || peakNeeded > capacity){
                    const usize wanted = peakNeeded > s_InitialSlabBytes ? peakNeeded : s_InitialSlabBytes;
                    const usize nextCap = (wanted + (s_SlabAlign - 1u)) & ~(s_SlabAlign - 1u);
                    if(base)
                        ::operator delete(base, std::align_val_t{ s_SlabAlign });
                    base = static_cast<u8*>(::operator new(nextCap, std::align_val_t{ s_SlabAlign }, std::nothrow));
                    capacity = base ? nextCap : 0u;
                }
                used = 0u;
                peakNeeded = 0u;
            }
        }

        void endWorkgroup()noexcept{
            if(depth > 0u && --depth == 0u)
                used = 0u;
        }

        [[nodiscard]] void* allocate(const usize size){
            const usize alignedSize = (size + (s_SlabAlign - 1u)) & ~(s_SlabAlign - 1u);
            peakNeeded += alignedSize;
            if(depth > 0u && base && used + alignedSize <= capacity){
                void* const ptr = base + used;
                used += alignedSize;
                return ptr;
            }
            return ::operator new(size, std::align_val_t{ s_SlabAlign });
        }

        void deallocate(void* const ptr, const usize size)noexcept{
            if(!ptr)
                return;
            if(base){
                const usize ptrAddress = reinterpret_cast<usize>(ptr);
                const usize baseAddress = reinterpret_cast<usize>(base);
                if(ptrAddress >= baseAddress && ptrAddress - baseAddress < capacity){
                    const usize offset = ptrAddress - baseAddress;
                    const usize alignedSize = (size + (s_SlabAlign - 1u)) & ~(s_SlabAlign - 1u);
                    if(offset + alignedSize == used)
                        used = offset;
                    return;
                }
            }
            ::operator delete(ptr, size, std::align_val_t{ s_SlabAlign });
        }
    };

    [[nodiscard]] inline CpuCoroutineSlabArena& ThreadCoroutineSlab()noexcept{
        thread_local CpuCoroutineSlabArena s_Slab;
        return s_Slab;
    }

    struct CpuCoroutineSlabScope final{
        CpuCoroutineSlabArena& arena;

        CpuCoroutineSlabScope()noexcept
            : arena(ThreadCoroutineSlab())
        {
            arena.beginWorkgroup();
        }
        ~CpuCoroutineSlabScope()noexcept{
            arena.endWorkgroup();
        }
        CpuCoroutineSlabScope(const CpuCoroutineSlabScope&) = delete;
        CpuCoroutineSlabScope& operator=(const CpuCoroutineSlabScope&) = delete;
    };

    template<typename WaveMask>
    struct CpuWaveState final{
        WaveMask readyMask = 0u;
    };

    struct CpuWaveKey final{
        static constexpr u32 s_MaxDepth = 24u;

        u32 entries[s_MaxDepth]{};
        u8 depth = 0u;
        u32 overflowDepth = 0u;
        u64 overflowHash = s_Fnv64OffsetBasis;

        [[nodiscard]] bool operator==(const CpuWaveKey& rhs)const noexcept{
            if(depth != rhs.depth || overflowDepth != rhs.overflowDepth || overflowHash != rhs.overflowHash)
                return false;
            for(u8 i = 0u; i < depth; ++i){
                if(entries[i] != rhs.entries[i])
                    return false;
            }
            return true;
        }

        [[nodiscard]] bool operator<(const CpuWaveKey& rhs)const noexcept{
            const u8 n = (depth < rhs.depth) ? depth : rhs.depth;
            for(u8 i = 0u; i < n; ++i){
                if(entries[i] != rhs.entries[i])
                    return entries[i] < rhs.entries[i];
            }
            if(depth != rhs.depth)
                return depth < rhs.depth;
            if(overflowDepth != rhs.overflowDepth)
                return overflowDepth < rhs.overflowDepth;
            return overflowHash < rhs.overflowHash;
        }

        void reset()noexcept{
            depth = 0u;
            overflowDepth = 0u;
            overflowHash = s_Fnv64OffsetBasis;
        }

        [[nodiscard]] CpuWaveKey withSite(const u32 siteId)const noexcept{
            CpuWaveKey k = *this;
            if(k.depth < s_MaxDepth && k.overflowDepth == 0u){
                k.entries[k.depth] = siteId;
                ++k.depth;
            }
            else{
                ++k.overflowDepth;
                k.overflowHash = UpdateFnv64U32LittleEndian(k.overflowHash, siteId);
            }
            return k;
        }
    };

    struct CpuWaveScopeGuard final{
        CpuWaveKey& key;
        u8 prevDepth = 0u;
        u32 prevOverflowDepth = 0u;
        u64 prevOverflowHash = s_Fnv64OffsetBasis;

        CpuWaveScopeGuard(CpuWaveKey& inKey, const u32 siteId)noexcept
            : key(inKey)
            , prevDepth(inKey.depth)
            , prevOverflowDepth(inKey.overflowDepth)
            , prevOverflowHash(inKey.overflowHash)
        {
            if(key.depth < CpuWaveKey::s_MaxDepth && key.overflowDepth == 0u){
                key.entries[key.depth] = siteId;
                ++key.depth;
            }
            else{
                ++key.overflowDepth;
                key.overflowHash = UpdateFnv64U32LittleEndian(key.overflowHash, siteId);
            }
        }
        ~CpuWaveScopeGuard()noexcept{
            key.depth = prevDepth;
            key.overflowDepth = prevOverflowDepth;
            key.overflowHash = prevOverflowHash;
        }
        CpuWaveScopeGuard(const CpuWaveScopeGuard&) = delete;
        CpuWaveScopeGuard& operator=(const CpuWaveScopeGuard&) = delete;
    };

    struct CpuWaveLoopGuard final{
        CpuWaveKey& key;
        u8 prevDepth = 0u;
        u32 prevOverflowDepth = 0u;
        u64 prevOverflowHash = s_Fnv64OffsetBasis;
        u64 overflowBaseHash = s_Fnv64OffsetBasis;
        u32 overflowIter = 0u;
        u8 iterIndex = 0u;
        b8 hasEntryIter = false;

        CpuWaveLoopGuard(CpuWaveKey& inKey, const u32 siteId, const u32 initialIter = 0u)noexcept
            : key(inKey)
            , prevDepth(inKey.depth)
            , prevOverflowDepth(inKey.overflowDepth)
            , prevOverflowHash(inKey.overflowHash)
        {
            if(key.depth + 2u <= CpuWaveKey::s_MaxDepth && key.overflowDepth == 0u){
                key.entries[key.depth] = siteId;
                iterIndex = static_cast<u8>(key.depth + 1u);
                key.entries[iterIndex] = initialIter;
                key.depth = static_cast<u8>(key.depth + 2u);
                hasEntryIter = true;
            }
            else if(key.depth < CpuWaveKey::s_MaxDepth && key.overflowDepth == 0u){
                key.entries[key.depth] = siteId;
                ++key.depth;
                overflowBaseHash = key.overflowHash;
                overflowIter = initialIter;
                key.overflowDepth = 1u;
                key.overflowHash = UpdateFnv64U32LittleEndian(overflowBaseHash, overflowIter);
            }
            else{
                overflowBaseHash = UpdateFnv64U32LittleEndian(key.overflowHash, siteId);
                overflowIter = initialIter;
                key.overflowDepth += 2u;
                key.overflowHash = UpdateFnv64U32LittleEndian(overflowBaseHash, overflowIter);
            }
        }
        ~CpuWaveLoopGuard()noexcept{
            key.depth = prevDepth;
            key.overflowDepth = prevOverflowDepth;
            key.overflowHash = prevOverflowHash;
        }
        CpuWaveLoopGuard(const CpuWaveLoopGuard&) = delete;

        CpuWaveLoopGuard& operator=(const CpuWaveLoopGuard&) = delete;

        [[nodiscard]] b8 advanceAndContinue()noexcept{
            if(hasEntryIter)
                ++key.entries[iterIndex];
            else{
                ++overflowIter;
                key.overflowHash = UpdateFnv64U32LittleEndian(overflowBaseHash, overflowIter);
            }
            return true;
        }
    };

    template<typename WaveMask>
    struct CpuPromiseState;

    template<typename WaveMask>
    struct CpuActiveCoro final{
        void* rawHandle = nullptr;
        void (*resumeFn)(void*)noexcept = nullptr;
        bool (*doneFn)(void*)noexcept = nullptr;
        CpuPromiseState<WaveMask>* promiseState = nullptr;

        [[nodiscard]] b8 isRunnable()const noexcept{
            return rawHandle != nullptr && !doneFn(rawHandle) && promiseState->waitKind == 0u;
        }
        [[nodiscard]] b8 isWaiting(const u8 kind)const noexcept{
            return rawHandle != nullptr && !doneFn(rawHandle) && promiseState->waitKind == kind;
        }
        void resume()const noexcept{
            resumeFn(rawHandle);
        }
    };

    template<typename WaveMask>
    struct CpuPromiseState final{
        CpuActiveCoro<WaveMask> parent{};
        CpuActiveCoro<WaveMask>* activeSlot = nullptr;
        u8 waitKind = 0u;
        CpuWaveKey waitKey{};
        void* waitAwaiter = nullptr;
        void (*resolveWave)(void* const*, WaveMask)noexcept = nullptr;
    };

    template<typename WaveMask, typename PromiseT>
    [[nodiscard]] inline CpuActiveCoro<WaveMask> MakeActiveCoro(::std::coroutine_handle<PromiseT> h)noexcept{
        if(!h)
            return {};
        return CpuActiveCoro<WaveMask>{
            h.address(),
            [](void* const addr)noexcept{ ::std::coroutine_handle<PromiseT>::from_address(addr).resume(); },
            [](void* const addr)noexcept{ return ::std::coroutine_handle<PromiseT>::from_address(addr).done(); },
            &h.promise().__adhd_state
        };
    }

    struct CpuSlabPromiseAlloc{
        static void* operator new(const ::std::size_t size){
            return ThreadCoroutineSlab().allocate(size);
        }
        static void operator delete(void* const ptr, const ::std::size_t size)noexcept{
            ThreadCoroutineSlab().deallocate(ptr, size);
        }
    };

    template<typename WaveMask>
    struct CpuLaneTask final{
        struct promise_type final : CpuSlabPromiseAlloc{
            CpuPromiseState<WaveMask> __adhd_state{};

            CpuLaneTask get_return_object()noexcept{
                return CpuLaneTask{ ::std::coroutine_handle<promise_type>::from_promise(*this) };
            }
            SuspendAlways initial_suspend()const noexcept{ return {}; }
            SuspendAlways final_suspend()const noexcept{ return {}; }
            void return_void()const noexcept{}
            [[noreturn]] void unhandled_exception()const noexcept{ TerminateInvariant(); }
        };

        ::std::coroutine_handle<promise_type> handle{};

        constexpr CpuLaneTask()noexcept = default;
        explicit CpuLaneTask(::std::coroutine_handle<promise_type> h)noexcept
            : handle(h)
        {}
        CpuLaneTask(CpuLaneTask&& o)noexcept
            : handle(o.handle)
        { o.handle = {}; }
        CpuLaneTask(const CpuLaneTask&) = delete;
        ~CpuLaneTask()noexcept{
            if(handle)
                handle.destroy();
        }

        CpuLaneTask& operator=(CpuLaneTask&& o)noexcept{
            if(this != &o){
                if(handle)
                    handle.destroy();
                handle = o.handle;
                o.handle = {};
            }
            return *this;
        }
        CpuLaneTask& operator=(const CpuLaneTask&) = delete;

        [[nodiscard]] CpuActiveCoro<WaveMask> activeCoro()const noexcept{
            return MakeActiveCoro<WaveMask>(handle);
        }
    };

    template<typename WaveMask>
    struct CpuHelperFinalAwaiter final{
        bool await_ready()const noexcept{ return false; }
        template<typename PromiseT>
        ::std::coroutine_handle<> await_suspend(::std::coroutine_handle<PromiseT> h)const noexcept{
            auto& s = h.promise().__adhd_state;
            const CpuActiveCoro<WaveMask> parent = s.parent;
            if(s.activeSlot)
                *s.activeSlot = parent;
            return parent.rawHandle ? ::std::coroutine_handle<>::from_address(parent.rawHandle) : ::std::noop_coroutine();
        }
        void await_resume()const noexcept{}
    };

    template<typename WaveMask>
    struct CpuHelperPromiseBase : CpuSlabPromiseAlloc{
        CpuPromiseState<WaveMask> __adhd_state{};

        SuspendAlways initial_suspend()const noexcept{ return {}; }
        CpuHelperFinalAwaiter<WaveMask> final_suspend()const noexcept{ return {}; }
        [[noreturn]] void unhandled_exception()const noexcept{ TerminateInvariant(); }
    };

    template<typename PromiseT, typename WaveMask>
    struct CpuHelperTaskBase{
        ::std::coroutine_handle<PromiseT> handle{};

        constexpr CpuHelperTaskBase()noexcept = default;
        explicit CpuHelperTaskBase(::std::coroutine_handle<PromiseT> h)noexcept
            : handle(h)
        {}
        CpuHelperTaskBase(CpuHelperTaskBase&& o)noexcept
            : handle(o.handle)
        { o.handle = {}; }
        CpuHelperTaskBase(const CpuHelperTaskBase&) = delete;
        ~CpuHelperTaskBase()noexcept{
            if(handle)
                handle.destroy();
        }

        CpuHelperTaskBase& operator=(CpuHelperTaskBase&& o)noexcept{
            if(this != &o){
                if(handle)
                    handle.destroy();
                handle = o.handle;
                o.handle = {};
            }
            return *this;
        }
        CpuHelperTaskBase& operator=(const CpuHelperTaskBase&) = delete;

        bool await_ready()const noexcept{ return false; }
        template<typename CallerPromiseT>
        ::std::coroutine_handle<PromiseT> await_suspend(::std::coroutine_handle<CallerPromiseT> caller)const noexcept{
            auto& hs = handle.promise().__adhd_state;
            hs.parent = MakeActiveCoro<WaveMask>(caller);
            hs.activeSlot = caller.promise().__adhd_state.activeSlot;
            if(hs.activeSlot)
                *hs.activeSlot = MakeActiveCoro<WaveMask>(handle);
            return handle;
        }
    };

    template<typename RetT, typename WaveMask>
    struct CpuHelperTask;

    template<typename RetT, typename WaveMask>
    struct CpuHelperPromise final : CpuHelperPromiseBase<WaveMask>{
        RetT value{};

        CpuHelperTask<RetT, WaveMask> get_return_object()noexcept;
        void return_value(RetT v)noexcept(std::is_nothrow_move_constructible_v<RetT>){ value = static_cast<RetT&&>(v); }
    };

    template<typename WaveMask>
    struct CpuHelperPromise<void, WaveMask> final : CpuHelperPromiseBase<WaveMask>{
        CpuHelperTask<void, WaveMask> get_return_object()noexcept;
        void return_void()const noexcept{}
    };

    template<typename RetT, typename WaveMask>
    struct CpuHelperTask final : CpuHelperTaskBase<CpuHelperPromise<RetT, WaveMask>, WaveMask>{
        using promise_type = CpuHelperPromise<RetT, WaveMask>;
        using CpuHelperTaskBase<promise_type, WaveMask>::CpuHelperTaskBase;

        RetT await_resume()noexcept(std::is_nothrow_move_constructible_v<RetT>){
            return static_cast<RetT&&>(this->handle.promise().value);
        }
    };

    template<typename WaveMask>
    struct CpuHelperTask<void, WaveMask> final : CpuHelperTaskBase<CpuHelperPromise<void, WaveMask>, WaveMask>{
        using promise_type = CpuHelperPromise<void, WaveMask>;
        using CpuHelperTaskBase<promise_type, WaveMask>::CpuHelperTaskBase;

        void await_resume()const noexcept{}
    };

    template<typename RetT, typename WaveMask>
    inline CpuHelperTask<RetT, WaveMask> CpuHelperPromise<RetT, WaveMask>::get_return_object()noexcept{
        return CpuHelperTask<RetT, WaveMask>{ ::std::coroutine_handle<CpuHelperPromise<RetT, WaveMask>>::from_promise(*this) };
    }

    template<typename WaveMask>
    inline CpuHelperTask<void, WaveMask> CpuHelperPromise<void, WaveMask>::get_return_object()noexcept{
        return CpuHelperTask<void, WaveMask>{ ::std::coroutine_handle<CpuHelperPromise<void, WaveMask>>::from_promise(*this) };
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

