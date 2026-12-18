# Project filesystems

Link `nwb_filesystem` for the storage contract. `core/filesystem/filesystem.h` defines
`NWB::Core::Filesystem::IFilesystem` and the shared cursor, whole-file and batch operations.
`core/filesystem/mount.h` defines the logical mount description. `core/filesystem/factory.h` defines
`FilesystemFactory` and `CreateFilesystem`. None of these select a storage format.

The loader and asset gatherer default to `NWB::Impl::FsVolume::VolumeFileSystem` in
[`impl/fs_volume`](../impl/fs_volume). The `nwb_fs_volume` target owns segmented `.vol` storage.
`nwb_fs_volume_cook` owns its sizing, staging and publication. ADHD code that uses this implementation
imports the corresponding `impl/fs_volume/*.adhd` files explicitly.

## Select a runtime filesystem

Implement `IFilesystem` in the project and return a fresh, unmounted owner from a factory. The same
factory can serve the gatherer and the runtime. For example, a project could declare the following
function in its `project_patch_filesystem.h` and define it alongside `ProjectPatchFilesystem`.

```cpp
#include "namespace.h"
#include "project_patch_filesystem.h"

#include <core/filesystem/factory.h>
#include <impl/fs_volume/factory.h>

PROJECT_BEGIN

Expected<UniquePtr<NWB::Core::Filesystem::IFilesystem>> MakePatchFilesystem(
    NWB::Core::Alloc::GlobalArena& arena,
    const NWB::Core::Filesystem::VolumeMountDesc& desc
){
    if(desc.volumeName.view() == AStringView("graphics"))
        return MakeUnique<ProjectPatchFilesystem>(arena);

    return NWB::Impl::FsVolume::PipelineCacheFilesystemFactory()(arena, desc);
}

PROJECT_END
```

This example uses the project backend for `graphics` and delegates the loader's other mounts to
the volume cache factory. Only use that factory for disposable caches. It can remove damaged
segments when creating a writable cache. Use `VolumeFilesystemFactory()` for ordinary volumes.
Projects that handle every mount themselves can link their filesystem against `nwb_filesystem` alone.

Set the project factory in the loader entry point, before graphics initialization.

```cpp
#include "project_patch_filesystem.h"

#include <loader/project_entry.h>
#include <core/graphics/runtime/runtime.h>

b8 NWB::ConfigureProjectRuntime(NWB::ProjectStartupContext& context)noexcept{
    context.filesystemFactory = &ExampleApp::MakePatchFilesystem;
    return context.graphics.setBindlessHeapAbi(NWB::Core::s_DefaultBindlessHeapAbi);
}
```

Leaving `ProjectStartupContext::filesystemFactory` empty selects the loader's volume factories for
assets and the pipeline cache. A custom factory receives both kinds of mounts. The graphics device
copies the factory, so any captured services must live until graphics shutdown.

The loader checks `res` under the working directory, the executable directory, then its parent.
For volume storage it looks for segment zero. For custom storage it looks for an existing directory.
Set `ProjectStartupContext::filesystemExists` to a captureless function returning
`Expected<b8, ErrorCode>` for a candidate directory and logical name if your layout needs a different
probe. Errors from an explicit probe stop startup. With no match, the mount hint is `res`.
A project may ignore the hint.

`CreateFilesystem(arena, desc, factory)` requires an explicit factory and returns
`Expected<UniquePtr<IFilesystem>>`. An empty factory, an error, a null owner or a failed mount
stops creation. There is no retry with a different backend. The loader exposes the mounted asset
filesystem as `ProjectRuntimeContext::filesystem` until project callbacks, asset loading and the
project world have shut down.

## Select a gatherer filesystem

Compile the registration into the gatherer that will publish your assets. For the factory above,
put the following in a project source such as `patch_gather.cpp`.

```cpp
#include "project_patch_filesystem.h"

#include <pipeline/asset_gatherer/filesystem_registry.h>

NWB_REGISTER_GATHER_FILESYSTEM("patch", ExampleApp::MakePatchFilesystem)
```

Add that source and its implementation target to the executable after `nwb_asset_gatherer` exists.

```cmake
target_sources(nwb_asset_gatherer PRIVATE "${CMAKE_CURRENT_LIST_DIR}/patch_gather.cpp")
target_link_libraries(nwb_asset_gatherer PRIVATE project_patch_filesystem)
```

When the registration is in a static library, use `nwb_target_link_libraries_whole_archive` to keep
its initializer. Library users link `nwb_pipeline_asset_gatherer`, compile their gather entry point
with `NWB_COOK=1` and set `AssetGatherOptions::filesystem`. Filesystem names use `ACompactString`
canonicalization. Unknown, empty and ambiguous names fail before gathering.

For an ADHD project, import the registry in a gatherer source and register the factory there.
This example assumes the project class handles every requested mount.

```cpp
#include <pipeline/asset_gatherer/filesystem_registry.adhd>

[cpp_header("<project_patch_filesystem.h>"), cpp_name("::ExampleApp::ProjectPatchFilesystem")]
extern class ProjectPatchFilesystem : IFilesystem{};

Expected<UniquePtr<IFilesystem>> MakePatchFilesystem(mut GlobalAllocator storage, in VolumeMountDesc desc){
    UniquePtr<IFilesystem> result = MakeUnique<ProjectPatchFilesystem>(storage);
    return result;
}

registration GatherFilesystem("patch", MakePatchFilesystem);
```

To use the factory at runtime, put the class binding and factory in a shared project ADHD file.
Import that file in both targets. Keep the registry import and registration in the gatherer.
In the project's `ConfigureProjectRuntime`, assign `context.filesystemFactory = MakePatchFilesystem;`.
Register each name once per executable.

Run the gatherer directly or pass the same option through the pipeline launcher.

```console
asset_gatherer --filesystem patch --input-list built/assets.list --output runtime/res
python -m launcher pipeline --filesystem patch --asset-root impl/assets project/assets --output runtime/res
```

Omitting the option selects `volume`. The pipeline launcher forwards the option only to the gatherer.
Use `--asset-gatherer` to point the launcher at a separately built executable containing the project
registration. Runtime selection is independent, so use a matching reader in the project.

The gatherer validates identities, merges duplicates and passes the resulting snapshot to the selected
publisher. A registered factory receives a `CookWrite` mount for `graphics`, with the requested output
directory and `createIfMissing` enabled. The gatherer reserves capacity, writes the batch, flushes,
checks the file count and unmounts. The backend owns replacement and rollback. It must avoid keeping
stale entries from an earlier gather. Destruction may follow a failed operation without an unmount.

If the format requires a separate transaction, register a
`NWB::Pipeline::AssetGatherer::FilesystemRegistration` with a publisher of type
`b8(const NWB::Core::Assets::AssetFilesystemWriteRequest&)`. The request borrows the mount,
configuration, files and scratch arena for that call. Use `request.writeFiles(filesystem)` on a
mounted staging filesystem, check unmount and publish only on success. The volume backend
[demonstrates this sequence](../impl/fs_volume/volume_publisher.cpp). A supplied shader composition
manifest remains a host file copied to the output directory after successful publication.

## Mount and storage contract

`VolumeMountDesc` names a logical namespace with `volumeName`, supplies a `mountDirectory` hint and
specifies `usage` and `createIfMissing`. Segmentation controls belong to
`NWB::Impl::FsVolume::VolumeOptions`. Pass them to `VolumeFilesystemFactory(options)` or to
`VolumeFileSystem(arena, options)` when working directly with the volume backend.

`RuntimeReadOnly` rejects writes and removal. `RuntimeReadWrite` and `CookWrite` permit writes.
The default volume publisher creates a fresh staged volume and promotes its segments only after
successful finalization.

`writeFile(path, data, bytes)` replaces the complete file; it does not write at a cursor. Empty files are valid
and use a null pointer with zero bytes. `writeFileDeferred` has the same payload-copy contract, but can defer
metadata publication until `flush` or `unmount`. Callers may reuse their buffer immediately after either
write returns. `writeFilesDeferred(items, count)` processes a batch of deferred writes; zero items succeed,
and a nonzero count requires a valid item array. Failure can leave earlier items deferred, so the batch is
not an atomic transaction. The volume backend holds its exclusive lock across the batch. `flush` persists
pending writes; the volume backend also compacts and trims its segments.
`unmount` persists pending metadata before releasing the mount and reports failure; a failed unmount keeps
the mounted state and pending metadata available for an explicit retry. The volume backend also flushes
pending metadata before a remount. Writable owners must check `flush` or `unmount` before reporting success
and destroying the object. Destruction only releases owned resources: it performs no persistence, allocation,
or logger callbacks, including during exception unwinding. Uncommitted deferred metadata is not published
by destruction.

Paths are canonical engine `Name` keys, including in optimized builds where exact source strings may be absent.
A remote backend should use its own mapping from these keys to download URLs, preserving the asset identities
produced by the builder. `fileExists`, `fileSize`, `fileCount`, `removeFile`, and
`reserveFileCapacity` complete the storage contract. Capacity reservation is an optional optimization for a
custom implementation and may be a no-op.

## Reading and seeking

`readFile(path, offset, capacity, buffer)` returns `Expected<usize>` with the copied byte count and does not modify shared cursor state. A successful read can be shorter than the requested capacity at EOF. Reading at EOF succeeds with zero bytes; reading beyond EOF returns an unexpected failure. Check admission before reading the count; zero is a successful value. A nonzero capacity requires a valid buffer.

`readFile(path, byteContainer)` clears and sizes the caller's container through the virtual
`readWholeFile` operation, then checks that the returned byte count matches. It clears the container on
failure. The default `readWholeFile` implementation queries the size and calls the virtual range read;
backends may override it. Container overloads require one-byte element types.

`visitWholeFile` optionally lends a byte span to a synchronous visitor. The default implementation returns
an empty `Optional` when it cannot provide a view. The volume backend can visit an empty file or a file
contained in one mapped segment of a read-only mount; a present boolean carries the visitor's result or a
read failure. A caller must not retain the borrowed span after the callback.

`openFile(path)` returns `Expected<FileCursor>` bound to that filesystem without owning backend resources. Cursor reads return `Expected<usize>` and advance by
the number of bytes actually read. `seekFile(cursor, offset, origin)` supports `Begin`, `Current`, and `End`,
permits positions from zero through EOF, and rejects invalid origins, overflow, and out-of-range positions
without changing the cursor. `closeFile` clears the cursor. Cursors do not retain their filesystem; discard
all cursors when unmounting, remounting, or destroying it.

The default backend uses a reader/writer lock for mutable volume state: reads can share the lock and writes take it exclusively. Some read paths omit the lock for an immutable read-only mount. A cursor is caller-owned
and requires caller synchronization when shared between threads. On mutable volume mounts, the volume
backend holds its shared lock across whole-file lookup, buffer preparation, and copying. The interface's
default implementation performs separate size and range operations, so clients using that implementation
must prevent concurrent replacement or removal when they need a stable snapshot. Runtime asset volumes
are normally immutable while mounted.
Writable access to a volume requires one owner across filesystem instances and processes; their locks do not
coordinate with one another. If compaction cannot restore a failed publication, it unmounts the affected
instance and retains its stage and backup directories for recovery. A later operation using the same work
paths refuses to overwrite those directories.
Custom backends must synchronize their mutable state and support concurrent reads from independent callers.
Their destructors must release backend resources safely, including after a failed mount or an early runtime
exit. The loader explicitly unmounts after normal project shutdown; pipeline cache operations explicitly
unmount before reporting success.
Remote operations are synchronous at this boundary (`AssetManager::loadSync` loads synchronously on demand); projects can schedule background asset preparation work onto `Core::CpuTaskScheduler` explicitly.

Host source-file discovery and compiler/cache scratch files continue to use the platform-independent helpers
under `global/filesystem`; they are not virtual runtime asset namespaces.

`fileSize(path)` returns `Expected<u64>`; an empty file succeeds with zero. Whole-container reads retain the caller's arena and capacity. Host helpers such as `FileExists` and `FileSize` return `Expected<b8, ErrorCode>` and `Expected<u64, ErrorCode>`; successful missing-path false is distinct from a host error. See [produced values and expected failures](expected_results.md).
