// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "simd/macro.h"

#if defined(_MSC_VER) && defined(FOUNDATION_HAS_NEON64)
#include <intrin.h>
#endif

#include <mutex>
#include <shared_mutex>
#include <condition_variable>
#include <semaphore>
#include <climits>

#include "generic.h"
#include "type.h"
#include "atomic.h"
#include "thread.h"

#if defined(FOUNDATION_PLATFORM_WINDOWS)
#include <windows.h>
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#if defined(FOUNDATION_PLATFORM_WINDOWS)
inline void YieldThread()noexcept{ SwitchToThread(); }
#else
inline void YieldThread()noexcept{ std::this_thread::yield(); }
#endif

inline void MachinePause([[maybe_unused]] i32 delay)noexcept{
#if defined(FOUNDATION_PLATFORM_WINDOWS) && defined(FOUNDATION_HAS_NEON64)
    while(delay > 0){
        __yield();
        --delay;
    }
#elif defined(FOUNDATION_HAS_NEON64)
    while(delay > 0){
        __asm__ __volatile__("yield");
        --delay;
    }
#elif defined(FOUNDATION_HAS_SSE2)
    while(delay > 0){
        _mm_pause();
        --delay;
    }
#else
    YieldThread();
#endif
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using RecursiveMutex = std::recursive_mutex;
using ConditionVariableAny = std::condition_variable_any;

template<isize LeastMaxValue = static_cast<isize>(INT_MAX)> using Semaphore = std::counting_semaphore<LeastMaxValue>;

template<typename Mutex>
using UniqueLock = std::unique_lock<Mutex>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class Futex : NoCopy{
private:
    static constexpr u32 s_Unlocked = 0;
    static constexpr u32 s_Locked = 1;
    static constexpr u32 s_LockedContended = 2;
    static constexpr i32 s_SpinCount = 6;


public:
    void lock()const noexcept{
        if(try_lock())
            return;

        for(i32 i = 0; i < s_SpinCount; ++i){
            if(m_state.load(MemoryOrder::relaxed) == s_Unlocked && try_lock())
                return;
            MachinePause(1 << i);
        }

        u32 previousState = m_state.exchange(s_LockedContended, MemoryOrder::acquire);
        while(previousState != s_Unlocked){
            m_state.wait(s_LockedContended, MemoryOrder::relaxed);
            previousState = m_state.exchange(s_LockedContended, MemoryOrder::acquire);
        }
    }

    b8 try_lock()const noexcept{
        u32 expected = s_Unlocked;
        return m_state.compare_exchange_strong(expected, s_Locked, MemoryOrder::acquire, MemoryOrder::relaxed);
    }

    void unlock()const noexcept{
        const u32 previous = m_state.fetch_sub(1, MemoryOrder::release);
        if(previous != s_Locked){
            m_state.store(s_Unlocked, MemoryOrder::release);
            m_state.notify_one();
        }
    }


private:
    mutable Atomic<u32> m_state{ s_Unlocked };
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AtomicBackOff : NoCopy{
private:
    static constexpr i32 s_LoopsBeforeYield = 16;


public:
    AtomicBackOff()noexcept
        : m_count(1)
        {}
    AtomicBackOff(b8)noexcept
        : m_count(1)
        { pause(); }


public:
    void pause()noexcept{
        if(m_count <= s_LoopsBeforeYield){
            MachinePause(m_count);
            m_count <<= 1;
        }
        else{
            YieldThread();
        }
    }

    b8 boundedPause()noexcept{
        MachinePause(m_count);
        if(m_count < s_LoopsBeforeYield){
            m_count <<= 1;
            return true;
        }
        else{
            return false;
        }
    }

    void reset()noexcept{ m_count = 1; }


private:
    i32 m_count;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class MallocMutex : NoCopy{
public:
    void lock()noexcept{
        AtomicBackOff backoff;
        while(m_flag.test(MemoryOrder::relaxed) || m_flag.testAndSet(MemoryOrder::acquire))
            backoff.pause();
    }

    b8 try_lock()noexcept{ return !m_flag.testAndSet(MemoryOrder::acquire); }

    void unlock()noexcept{ m_flag.clear(MemoryOrder::release); }


private:
    AtomicFlag m_flag = {};
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


template<typename... Mutexes>
class ScopedLock : public std::scoped_lock<Mutexes...>{
public:
    using std::scoped_lock<Mutexes...>::scoped_lock;
};
template<typename... Mutexes>
ScopedLock(Mutexes&...) -> ScopedLock<Mutexes...>;
using FutexGuard = ScopedLock<const Futex>;

[[nodiscard]] inline FutexGuard AcquireFutex(const Futex& mutex)noexcept{
    return FutexGuard(mutex);
}

template<isize LeastMaxValue>
class ScopedLock<Semaphore<LeastMaxValue>> : NoCopy{
public:
    ScopedLock(Semaphore<LeastMaxValue>& obj)noexcept(noexcept(obj.acquire()))
        : m_obj(obj)
    {
        m_obj.acquire();
    }
    ~ScopedLock()noexcept{ m_obj.release(); }


private:
    Semaphore<LeastMaxValue>& m_obj;
};
template<isize LeastMaxValue>
ScopedLock(Semaphore<LeastMaxValue>&) -> ScopedLock<Semaphore<LeastMaxValue>>;

template<typename Mutex>
class NothrowScopedLock final : NoCopy{
    static_assert(requires(Mutex& mutex){
        { mutex.lock() } noexcept;
        { mutex.unlock() } noexcept;
    }, "NothrowScopedLock requires genuinely no-throw lock and unlock operations");


public:
    explicit NothrowScopedLock(Mutex& mutex)noexcept
        : m_mutex(mutex)
    {
        m_mutex.lock();
    }
    ~NothrowScopedLock()noexcept{ m_mutex.unlock(); }


private:
    Mutex& m_mutex;
};
template<typename Mutex>
NothrowScopedLock(Mutex&) -> NothrowScopedLock<Mutex>;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using SharedReadLock = std::shared_lock<std::shared_mutex>;
using ExclusiveWriteLock = UniqueLock<std::shared_mutex>;

class ReadWriteMutex final : NoCopy{
public:
    [[nodiscard]] SharedReadLock read(const b8 acquire = true)const{
        if(!acquire)
            return {};
        return SharedReadLock(m_mutex);
    }

    [[nodiscard]] ExclusiveWriteLock write()const{ return ExclusiveWriteLock(m_mutex); }


private:
    mutable std::shared_mutex m_mutex;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

