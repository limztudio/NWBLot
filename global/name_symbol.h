// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include "name_hash.h"
#include "sync.h"


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


using NameSymbolRecordCallback = void(*)(const NameHash& hash, AStringView text, void* userData);
using NameSymbolResolveCallback = b8(*)(char* outText, usize outTextSize, const NameHash& hash, void* userData);


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace NameDetail{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct NameSymbolRecorderState{
    NameSymbolRecordCallback callback = nullptr;
    void* userData = nullptr;
};

struct NameSymbolResolverState{
    NameSymbolResolveCallback callback = nullptr;
    void* userData = nullptr;
};


inline constinit Atomic<b8> g_SymbolRecorderActive{ false };
inline constinit Atomic<b8> g_SymbolResolverActive{ false };


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline MallocMutex& SymbolRecorderMutex()noexcept{
    static MallocMutex s_Mutex;
    return s_Mutex;
}

[[nodiscard]] inline MallocMutex& SymbolResolverMutex()noexcept{
    static MallocMutex s_Mutex;
    return s_Mutex;
}

[[nodiscard]] inline Atomic<b8>& SymbolRecorderActive()noexcept{
    return g_SymbolRecorderActive;
}

[[nodiscard]] inline Atomic<b8>& SymbolResolverActive()noexcept{
    return g_SymbolResolverActive;
}

[[nodiscard]] inline NameSymbolRecorderState& SymbolRecorderState()noexcept{
    static NameSymbolRecorderState s_State;
    return s_State;
}

[[nodiscard]] inline NameSymbolResolverState& SymbolResolverState()noexcept{
    static NameSymbolResolverState s_State;
    return s_State;
}

[[nodiscard]] inline b8& SymbolRecordInProgress()noexcept{
    thread_local static b8 s_InProgress = false;
    return s_InProgress;
}

[[nodiscard]] inline b8& SymbolResolveInProgress()noexcept{
    thread_local static b8 s_InProgress = false;
    return s_InProgress;
}

class ScopedSymbolCallbackFlag final : NoCopy{
public:
    explicit ScopedSymbolCallbackFlag(b8& flag)noexcept
        : m_flag(flag)
    {
        m_flag = true;
    }
    ~ScopedSymbolCallbackFlag()noexcept{
        m_flag = false;
    }


private:
    b8& m_flag;
};

inline constexpr usize s_SymbolTextBufferLength = 1024u;
inline constexpr usize s_SymbolTextBufferCount = 8u;


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


[[nodiscard]] inline Array<char, s_SymbolTextBufferLength>& NextSymbolTextBuffer()noexcept{
    thread_local static Array<Array<char, s_SymbolTextBufferLength>, s_SymbolTextBufferCount> s_Buffers = {};
    thread_local static usize s_Next = 0u;
    auto& buffer = s_Buffers[s_Next];
    s_Next = (s_Next + 1u) % s_SymbolTextBufferCount;
    return buffer;
}

inline void SetNameSymbolRecordCallback(const NameSymbolRecordCallback callback, void* const userData)noexcept{
    NothrowScopedLock lock(SymbolRecorderMutex());
    NameSymbolRecorderState& state = SymbolRecorderState();
    state.callback = callback;
    state.userData = callback ? userData : nullptr;
    SymbolRecorderActive().store(callback != nullptr, MemoryOrder::release);
}

inline void SetNameSymbolResolveCallback(const NameSymbolResolveCallback callback, void* const userData)noexcept{
    NothrowScopedLock lock(SymbolResolverMutex());
    NameSymbolResolverState& state = SymbolResolverState();
    state.callback = callback;
    state.userData = callback ? userData : nullptr;
    SymbolResolverActive().store(callback != nullptr, MemoryOrder::release);
}

[[nodiscard]] inline b8 ResolveNameSymbolText(char* const outText, const usize outTextSize, const NameHash& hash){
    if(!SymbolResolverActive().load(MemoryOrder::acquire) || outText == nullptr || outTextSize == 0u || IsZeroHash(hash))
        return false;

    b8& inProgress = SymbolResolveInProgress();
    if(inProgress)
        return false;
    ScopedSymbolCallbackFlag resolveFlag(inProgress);

    NothrowScopedLock lock(SymbolResolverMutex());
    const NameSymbolResolverState& state = SymbolResolverState();
    if(!state.callback)
        return false;
    return state.callback(outText, outTextSize, hash, state.userData);
}

template<typename CharT>
FOUNDATION_NOINLINE inline void RecordNameSymbolTextSlow(const NameHash& hash, const BasicStringView<CharT> text){
    if(!g_SymbolRecorderActive.load(MemoryOrder::acquire) || IsZeroHash(hash))
        return;

    b8& inProgress = SymbolRecordInProgress();
    if(inProgress)
        return;
    ScopedSymbolCallbackFlag recordFlag(inProgress);

    if constexpr(IsSame_V<CharT, char>){
        if(HasEmbeddedNull(text))
            return;
        NothrowScopedLock lock(SymbolRecorderMutex());
        const NameSymbolRecorderState& state = SymbolRecorderState();
        if(!state.callback)
            return;
        state.callback(hash, AStringView(text), state.userData);
    }
    else{
        Array<char, s_SymbolTextBufferLength> narrowText = {};
        usize copiedCount = 0u;
        for(const CharT ch : text){
            if(ch == CharT{})
                return;
            if((copiedCount + 1u) < narrowText.size()){
                narrowText[copiedCount] = static_cast<char>(ch);
                ++copiedCount;
            }
        }
        NothrowScopedLock lock(SymbolRecorderMutex());
        const NameSymbolRecorderState& state = SymbolRecorderState();
        if(!state.callback)
            return;
        state.callback(hash, AStringView(narrowText.data(), copiedCount), state.userData);
    }
}

template<typename CharT>
FOUNDATION_INLINE void RecordNameSymbolText(const NameHash& hash, const BasicStringView<CharT> text){
    if(!g_SymbolRecorderActive.load(MemoryOrder::relaxed)) [[likely]]
        return;
    RecordNameSymbolTextSlow(hash, text);
}

#if defined(FOUNDATION_BUILD_SYMBOLS)
inline void RecordStoredNameSymbolText(const NameHash& hash, const AStringView text, const b8 hasText){
    if(!hasText || text.empty() || IsZeroHash(hash))
        return;

    usize textSize = 0u;
    while(textSize < text.size() && text[textSize] != '\0')
        ++textSize;
    if(textSize == text.size())
        return;

    RecordNameSymbolText(hash, text.substr(0u, textSize));
}
#endif


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


inline void SetNameSymbolRecordCallback(const NameSymbolRecordCallback callback, void* const userData = nullptr)noexcept{
    NameDetail::SetNameSymbolRecordCallback(callback, userData);
}

inline void SetNameSymbolResolveCallback(const NameSymbolResolveCallback callback, void* const userData = nullptr)noexcept{
    NameDetail::SetNameSymbolResolveCallback(callback, userData);
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

