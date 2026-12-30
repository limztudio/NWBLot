// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#include "windows_symbols.h"

#include <core/alloc/scratch.h>

#include <global/diagnostics.h>
#include <global/filesystem/operations.h>
#include <global/sync.h>
#include <global/type_properties.h>

#include <windows.h>
#include <dbghelp.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct WindowsSymbols::State{
    inline static Futex s_Mutex;
    ScopedLock<Futex> lock{ s_Mutex };
    MemoryLookup lookup;
    Span<const u8> bytes;
    CONTEXT context{};
    STACKFRAME64 frame{};
    DWORD machine = 0;
    b8 initialized = false;

    [[nodiscard]] HANDLE process()noexcept{ return reinterpret_cast<HANDLE>(this); }

    static BOOL CALLBACK Read(HANDLE process, DWORD64 address, PVOID destination, DWORD size, LPDWORD read)noexcept{
        if(read)
            *read = 0u;
        auto* const state = reinterpret_cast<State*>(process);
        if(!state || !destination)
            return FALSE;
        const auto offset = state->lookup(address, size);
        if(!offset || *offset > state->bytes.size() || size > state->bytes.size() - *offset)
            return FALSE;
        FOUNDATION_MEMCPY(destination, static_cast<usize>(size), state->bytes.data() + *offset, static_cast<usize>(size));
        if(read)
            *read = size;
        return TRUE;
    }
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


usize WindowsSymbols::ContextSize()noexcept{ return sizeof(CONTEXT); }

WindowsSymbols::WindowsSymbols(Alloc::GlobalArena& storage)
    : m_state(MakeGlobalUnique<State>(storage))
{}

WindowsSymbols::~WindowsSymbols()noexcept{
    if(m_state->initialized && !SymCleanup(m_state->process())){
        const DiagnosticEventText detail = MakeDiagnosticEventText("Windows symbol session cleanup failed: native_category=system native_code={}", GetLastError());
        CaptureDiagnosticEvent("logger_windows_symbols", detail.view(), __FILE__, __LINE__);
    }
}

Expected<void, ErrorCode> WindowsSymbols::initialize(const MemoryLookup& lookup, const AStringView searchPath, const Span<const u8> dump, const usize contextOffset){
    State& state = *m_state;
    if(state.initialized || !lookup || contextOffset > dump.size() || sizeof(CONTEXT) > dump.size() - contextOffset)
        return MakeUnexpected(MakeErrorCode(ErrorCondition::invalid_argument));
    state.lookup = lookup;
    state.bytes = dump;
    FOUNDATION_MEMCPY(&state.context, sizeof(state.context), dump.data() + contextOffset, sizeof(state.context));
#if defined(_M_X64) || defined(__x86_64__)
    state.machine = IMAGE_FILE_MACHINE_AMD64;
    state.frame.AddrPC.Offset = state.context.Rip;
    state.frame.AddrFrame.Offset = state.context.Rbp;
    state.frame.AddrStack.Offset = state.context.Rsp;
#elif defined(_M_ARM64) || defined(__aarch64__)
    state.machine = IMAGE_FILE_MACHINE_ARM64;
    state.frame.AddrPC.Offset = state.context.Pc;
    state.frame.AddrFrame.Offset = state.context.Fp;
    state.frame.AddrStack.Offset = state.context.Sp;
#endif
    state.frame.AddrPC.Mode = AddrModeFlat;
    state.frame.AddrFrame.Mode = AddrModeFlat;
    state.frame.AddrStack.Mode = AddrModeFlat;

    Alloc::ScratchArena scratch(Name("core/crash/windows_symbols"));
    WString<Alloc::ScratchArena> path(scratch);
    auto output = BackInserter(path);
    WriteConvertedText<wchar>(output, searchPath);
    SymSetOptions(SYMOPT_DEFERRED_LOADS | SYMOPT_UNDNAME | SYMOPT_LOAD_LINES);
    if(!SymInitializeW(state.process(), path.c_str(), FALSE))
        return MakeUnexpected(LastSystemError());
    state.initialized = true;
    return {};
}

b8 WindowsSymbols::loadModule(const u64 address, const u32 size, const Span<const u8> name){
    if(name.size() % sizeof(wchar) != 0u)
        return false;
    Alloc::ScratchArena scratch(Name("core/crash/windows_symbols"));
    WString<Alloc::ScratchArena> text(scratch);
    text.resize(name.size() / sizeof(wchar));
    if(!name.empty())
        FOUNDATION_MEMCPY(text.data(), name.size(), name.data(), name.size());
    return SymLoadModuleExW(m_state->process(), nullptr, text.empty() ? nullptr : text.c_str(), nullptr, address, size, nullptr, 0u) != 0u;
}

Optional<u64> WindowsSymbols::symbol(const u64 address, AString<::ArenaBase>& name){
    alignas(SYMBOL_INFOW) Array<u8, sizeof(SYMBOL_INFOW) + MAX_SYM_NAME * sizeof(wchar)> buffer{};
    const auto symbol = MakeNotNull(reinterpret_cast<SYMBOL_INFOW*>(buffer.data()));
    symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
    symbol->MaxNameLen = MAX_SYM_NAME;
    DWORD64 displacement = 0;
    if(!SymFromAddrW(m_state->process(), address, &displacement, symbol.get()))
        return {};
    name.clear();
    auto output = BackInserter(name);
    WriteConvertedText<char>(output, WStringView(symbol->Name, symbol->NameLen));
    return displacement;
}

Optional<u32> WindowsSymbols::sourceLine(const u64 address, AString<::ArenaBase>& file){
    IMAGEHLP_LINEW64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD displacement = 0;
    if(!SymGetLineFromAddrW64(m_state->process(), address, &displacement, &line) || !line.FileName)
        return {};
    file.clear();
    auto output = BackInserter(file);
    WriteConvertedText<char>(output, WStringView(line.FileName));
    return line.LineNumber;
}

u64 WindowsSymbols::programCounter()const noexcept{ return m_state->frame.AddrPC.Offset; }

b8 WindowsSymbols::advance()noexcept{
    State& state = *m_state;
    return StackWalk64(state.machine, state.process(), nullptr, &state.frame, &state.context, State::Read, SymFunctionTableAccess64, SymGetModuleBase64, nullptr) != FALSE;
}


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

