// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "global.h"
#include "arena_names.h"

#include <core/alloc/general.h>

#include <global/not_null.h>
#include <global/scope_exit.h>
#include <global/termination.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_COMMON_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class InitializationHook{
public:
    InitializationHook();
    virtual ~InitializationHook()noexcept = default;


public:
    virtual b8 initialize() = 0;
    virtual void finalize()noexcept = 0;
};


class Initializer final{
public:
    static Initializer& Instance();


private:
    Initializer()
        : m_arena(CommonArenaScope::s_InitializerArena)
        , m_hooks(m_arena)
        , m_tail(m_hooks.before_begin())
    {}


public:
    [[nodiscard]] b8 initialize();
    void finalize()noexcept;
    [[nodiscard]] b8 acquire();
    void release()noexcept;


public:
    void enqueue(InitializationHook& hook){ m_tail = m_hooks.emplace_after(m_tail, MakeNotNull(&hook)); }


private:
    void finalizeInitialized(usize initializedHookCount)noexcept;


private:
    Alloc::GlobalArena m_arena;
    ForwardList<NotNull<InitializationHook*>, Alloc::GlobalArena> m_hooks;
    decltype(m_hooks)::iterator m_tail;
    usize m_initializedHookCount = 0;
    usize m_activeCount = 0;
};

class InitializerGuard final : NoCopy{
public:
    ~InitializerGuard()noexcept{ finalize(); }


public:
    [[nodiscard]] b8 initialize();
    void finalize()noexcept;


private:
    Initializer* m_initializer = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_COMMON_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

