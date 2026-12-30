// limztudio@gmail.com
////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


#pragma once


#include <engine_namespace.h>

#include <tests/common/memory_sdk.h>

#include <core/filesystem/factory.h>


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////


NWB_BEGIN
namespace Tests::FilesystemSdk{
using namespace Core::Filesystem;

inline Expected<usize> ReadCursor(const IFilesystem& filesystem, FileCursor& cursor, Span<u8> bytes){ return filesystem.readFile(cursor, bytes.data(), bytes.size()); }
inline b8 WriteNull(IFilesystem& filesystem, const Name path, const usize count){ return filesystem.writeFile(path, nullptr, count); }
inline Expected<usize> ReadNull(const IFilesystem& filesystem, const Name path, const u64 offset, const usize count){ return filesystem.readFile(path, offset, count, nullptr); }

template<typename Visitor>
Optional<b8> Visit(const IFilesystem& filesystem, const Name path, Visitor& visitor){
    return filesystem.visitWholeFile(path, FileVisitor{ &visitor, [](void* context, Span<const u8> bytes){ return static_cast<Visitor*>(context)->visit(bytes); } });
}

template<typename Factory>
Expected<UniquePtr<IFilesystem>> CreateWithFactory(HeapStorage& owner, const VolumeMountDesc& mount){
    return CreateFilesystem(owner.arena, mount, [](Core::Alloc::GlobalArena&, const VolumeMountDesc&){ return Factory{}.create(); });
}


#if FOUNDATION_OCCUR_WARNING
inline constexpr b8 s_WarningsEnabled = true;
#else
inline constexpr b8 s_WarningsEnabled = false;
#endif
};
NWB_END


////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////////

