// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <core/alloc/scratch.h>
#include <core/crash/aftermath_runtime.h>

#include <global/diagnostics.h>
#include <global/shared_library.h>

#include <GFSDK_Aftermath_GpuCrashDump.h>
#include <GFSDK_Aftermath_GpuCrashDumpDecoding.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


namespace Bindings::Aftermath{


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


struct AftermathResult{
    u32 code;
    b8 success;

    explicit AftermathResult(const GFSDK_Aftermath_Result result)noexcept
        : code(static_cast<u32>(result))
        , success(GFSDK_Aftermath_SUCCEED(result))
    {}
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


class AftermathDecoder final : NoCopy{
public:
    ~AftermathDecoder()noexcept{
        if(!m_handle)
            return;
        const auto status = m_destroy(m_handle);
        if(!GFSDK_Aftermath_SUCCEED(status)){
            const DiagnosticEventText detail = MakeDiagnosticEventText("Failed to destroy Aftermath crash dump decoder: native_category=GFSDK_Aftermath native_code={}", status);
            CaptureDiagnosticEvent("logger_server_aftermath", detail.view(), __FILE__, __LINE__);
        }
    }

    [[nodiscard]] Expected<void, SharedLibraryFailure> open(){
        Core::Alloc::ScratchArena storage(s_AllocationName);
        return m_library.open(storage, Core::Crash::s_AftermathRuntimeName);
    }

    [[nodiscard]] Expected<void, SharedLibraryFailure> resolve(){
        Core::Alloc::ScratchArena storage(s_AllocationName);
        const auto create = m_library.resolve<decltype(m_create)>(storage, "GFSDK_Aftermath_GpuCrashDump_CreateDecoder");
        if(!create)
            return MakeUnexpected(create.error());
        const auto generate = m_library.resolve<decltype(m_generate)>(storage, "GFSDK_Aftermath_GpuCrashDump_GenerateJSON");
        if(!generate)
            return MakeUnexpected(generate.error());
        const auto read = m_library.resolve<decltype(m_read)>(storage, "GFSDK_Aftermath_GpuCrashDump_GetJSON");
        if(!read)
            return MakeUnexpected(read.error());
        const auto destroy = m_library.resolve<decltype(m_destroy)>(storage, "GFSDK_Aftermath_GpuCrashDump_DestroyDecoder");
        if(!destroy)
            return MakeUnexpected(destroy.error());
        m_create = *create;
        m_generate = *generate;
        m_read = *read;
        m_destroy = *destroy;
        return {};
    }

    [[nodiscard]] AftermathResult create(const Span<const u8> bytes)noexcept{
        return AftermathResult(m_create(GFSDK_Aftermath_Version_API, bytes.data(), static_cast<u32>(bytes.size()), &m_handle));
    }

    [[nodiscard]] b8 valid()const noexcept{ return m_handle != nullptr; }

    [[nodiscard]] AftermathResult generate(u32& size)noexcept{
        return AftermathResult(m_generate(m_handle, GFSDK_Aftermath_GpuCrashDumpDecoderFlags_ALL_INFO, GFSDK_Aftermath_GpuCrashDumpFormatterFlags_UTF8_OUTPUT, nullptr, nullptr, nullptr, nullptr, &size));
    }

    [[nodiscard]] AftermathResult read(AString<::ArenaBase>& text)noexcept{
        return AftermathResult(m_read(m_handle, static_cast<u32>(text.size()), text.data()));
    }


private:
    static inline constexpr Name s_AllocationName{ "aftermath/adhd/decoder" };

    SharedLibrary m_library;
    GFSDK_Aftermath_GpuCrashDump_Decoder m_handle = nullptr;
    PFN_GFSDK_Aftermath_GpuCrashDump_CreateDecoder m_create = nullptr;
    PFN_GFSDK_Aftermath_GpuCrashDump_GenerateJSON m_generate = nullptr;
    PFN_GFSDK_Aftermath_GpuCrashDump_GetJSON m_read = nullptr;
    PFN_GFSDK_Aftermath_GpuCrashDump_DestroyDecoder m_destroy = nullptr;
};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


};


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

