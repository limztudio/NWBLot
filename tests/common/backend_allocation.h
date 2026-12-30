// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <tests/common/memory_sdk.h>

#include <tbb/scalable_allocator.h>
#include <cerrno>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests{

[[nodiscard]] inline RawAllocation BackendReallocate(const RawAllocation block, const usize count, const usize alignment)noexcept{ return { static_cast<u8*>(scalable_aligned_realloc(block.bytes, count, alignment)) }; }
inline void SetRangeError()noexcept{ errno = ERANGE; }
[[nodiscard]] inline i32 AllocationError()noexcept{ return errno; }

[[nodiscard]] inline RawAllocation AllocateBacking(usize bytes)noexcept{ return { static_cast<u8*>(Core::Alloc::CoreAlloc(bytes)) }; }
[[nodiscard]] inline RawAllocation AllocateAlignedBacking(usize bytes, usize alignment)noexcept{ return { static_cast<u8*>(Core::Alloc::CoreAllocAligned(bytes, alignment)) }; }
[[nodiscard]] inline RawAllocation ResizeBacking(RawAllocation data, usize bytes)noexcept{ return { static_cast<u8*>(Core::Alloc::CoreRealloc(bytes, data.bytes)) }; }
[[nodiscard]] inline RawAllocation ResizeAlignedBacking(RawAllocation data, usize bytes, usize alignment)noexcept{ return { static_cast<u8*>(Core::Alloc::CoreReallocAligned(bytes, alignment, data.bytes)) }; }
inline void FreeBacking(RawAllocation data)noexcept{ Core::Alloc::CoreFree(data.bytes); }
inline void FreeAlignedBacking(RawAllocation data, usize bytes)noexcept{ Core::Alloc::CoreFreeSizeAligned(bytes, data.bytes); }

};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

