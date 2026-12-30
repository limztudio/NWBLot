// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <tests/common/memory_sdk.h>

#include <global/process_capture.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests{

template<typename StringT>
[[nodiscard]] Expected<void, ProcessCaptureFailure> CaptureForTest(StringT& output, HeapStorage& storage, Span<const AStringView> command, usize limit, usize buffer, usize timeout){
#if defined(FOUNDATION_PLATFORM_LINUX) && !defined(FOUNDATION_PLATFORM_ANDROID)
    return ::CaptureProcessOutput(output, storage.arena, command, limit, buffer, timeout);
#else
    static_cast<void>(output);
    static_cast<void>(storage);
    static_cast<void>(command);
    static_cast<void>(limit);
    static_cast<void>(buffer);
    static_cast<void>(timeout);
    return MakeUnexpected(ProcessCaptureFailure{});
#endif
}

template<typename StringT>
[[nodiscard]] Expected<void, ProcessCaptureFailure> CaptureDefault(StringT& output, HeapStorage& storage, Span<const AStringView> command){
#if defined(FOUNDATION_PLATFORM_LINUX) && !defined(FOUNDATION_PLATFORM_ANDROID)
    return ::CaptureProcessOutput(output, storage.arena, command);
#else
    static_cast<void>(output);
    static_cast<void>(storage);
    static_cast<void>(command);
    return MakeUnexpected(ProcessCaptureFailure{});
#endif
}

template<typename Output>
struct CaptureSink{
    Output& output;
    void clear(){ output.clear(); }
    [[nodiscard]] usize size()const{ return output.size(); }
    void append(const char* data, usize length){ output.append(AStringView(data, length)); }
};

template<typename Output>
[[nodiscard]] Expected<void, ProcessCaptureFailure> CaptureToSink(Output& output, HeapStorage& storage, Span<const AStringView> args, usize limit, usize buffer, usize timeout){
    CaptureSink<Output> sink{ output };
    return CaptureForTest(sink, storage, args, limit, buffer, timeout);
}

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

