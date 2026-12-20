// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/general.h>

#include <global/error_code.h>
#include <global/expected.h>
#include <global/inplace_function.h>
#include <global/span.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class WindowsSymbols final : NoCopy{
public:
    using MemoryLookup = InplaceFunction<64u, Expected<usize>(u64, u32)>;

    [[nodiscard]] static usize ContextSize()noexcept;
    explicit WindowsSymbols(Alloc::GlobalArena& storage);
    ~WindowsSymbols()noexcept;

    [[nodiscard]] Expected<void, ErrorCode> initialize(const MemoryLookup& lookup, AStringView searchPath, Span<const u8> dump, usize contextOffset);
    [[nodiscard]] b8 loadModule(u64 address, u32 size, Span<const u8> name);
    [[nodiscard]] Optional<u64> symbol(u64 address, AString<::ArenaBase>& name);
    [[nodiscard]] Optional<u32> sourceLine(u64 address, AString<::ArenaBase>& file);
    [[nodiscard]] u64 programCounter()const noexcept;
    [[nodiscard]] b8 advance()noexcept;


private:
    struct State;
    GlobalUniquePtr<State> m_state;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_CORE_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

