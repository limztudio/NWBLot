# Project filesystems

Link `nwb_filesystem` for the storage contract. `core/filesystem/filesystem.h` defines
`NWB::Core::Filesystem::IFilesystem` and the shared cursor, whole-file and batch operations.
`core/filesystem/mount.h` defines the logical mount description. `core/filesystem/factory.h` defines
`FilesystemFactory` and `CreateFilesystem`. None of these select a storage format.

Testbed, the smoke applications and the repository's default gatherer select [`VolumeFileSystem`](../impl/fs_volume/volume_file_system.adhd).
The executable selects the runtime implementation. The loader uses the interfaces from `nwb_filesystem`.
The implementation is written in ADHD under [`impl/fs_volume`](../impl/fs_volume).
`nwb_fs_volume` owns segmented `.vol` storage. `nwb_fs_volume_cook` owns sizing and staged
publication of gathered assets. Import the relevant `impl/fs_volume/*.adhd` modules explicitly
when working with this format. C++ callers include the generated headers such as
`<impl/fs_volume/factory.adhd.h>`.

## Implement a project filesystem in ADHD

Implement `IFilesystem` directly in the project. The [interface declarations](../core/filesystem/filesystem.adhd)
and [single-file test backend](../tests/integration/asset_gatherer/project_filesystem.adhd) show the
signatures and how to register a project factory. The test backend deliberately accepts only one
deferred payload. The volume implementation covers the full read and write contract.

| Operation | Contract |
| --- | --- |
| `mount`, `unmount`, `mounted`, `writable` | Manage the logical namespace, access mode and lifetime. |
| `readRange(path, offset, output)` | Fill a `MutableByteView` and return the copied byte count. |
| `writeBytes(path, bytes, deferred)` | Copy the requested `Span<u8>` before returning. Publish immediately when `deferred` is false. |
| `seekFile` | Validate the cursor's owner, requested origin and destination before updating it. |
| `fileExists`, `fileSize`, `fileCount`, `removeFile`, `reserveFileCapacity`, `flush` | Query or update the mounted namespace and persist changes. |
| `readWholeFile`, `visitWholeFile`, `writeFilesDeferred` | Override the shared implementations for snapshot reads, borrowed views or batched writes. |

Define a factory in a shared project module. This example assumes an arena-backed ADHD class
named `ProjectPatchFilesystem` whose `mount` method handles both assets and pipeline caches.

```adhd
#include "project_patch_filesystem.adhd"

Expected<UniquePtr<IFilesystem>> MakePatchFilesystem(mut GlobalAllocator storage, const VolumeMountDesc desc){
    UniquePtr<IFilesystem> owner = MakeUnique<ProjectPatchFilesystem>(storage);
    return owner;
}

FilesystemFactory PatchFilesystemFactory(){
    return FilesystemFactory(MakePatchFilesystem);
}
```

The factory receives the requested mount so it can choose a different implementation for each
namespace. Return a fresh, unmounted owner. Use the provided storage for persistent fields.

## Select a runtime filesystem

Import the shared module from the loader entry point and select the factory before device initialization.

```adhd
#include <loader/project_entry.adhd>
#include "patch_factory.adhd"

b8 ConfigureProjectRuntime(mut ProjectStartupContext context){
    context.filesystemFactory = PatchFilesystemFactory();
    return true;
}
```

The loader checks `ProjectStartupContext::filesystemFactory` before device initialization.
An empty factory stops startup. The graphics device uses the same factory for its pipeline cache
unless the project supplies `pipelineCacheFilesystemFactory`. The graphics device copies that
factory, so any captured services must live until graphics shutdown.

For the built-in volume backend, link `nwb_fs_volume` to the application and use the
[project entry point in Testbed](../CoolStuff/Testbed/project_entry.adhd) as a reference.

```adhd
#include <loader/project_entry.adhd>
#include <impl/fs_volume/factory.adhd>

b8 ConfigureProjectRuntime(mut ProjectStartupContext context){
    context.filesystemFactory = VolumeFilesystemFactory();
    context.pipelineCacheFilesystemFactory = PipelineCacheFilesystemFactory();
    context.filesystemExists = VolumeFilesystemProbe();
    return true;
}
```

`PipelineCacheFilesystemFactory()` can replace damaged segments on a writable cache mount.
Use it only for disposable caches. Use `VolumeFilesystemFactory()` for ordinary volumes.

The loader checks `res` under the working directory, the executable directory, then its parent.
Without a probe it checks whether the directory exists. The volume probe checks for segment zero.
For another layout, set `ProjectStartupContext::filesystemExists` to a captureless function returning
`Expected<b8, ErrorCode>` for a candidate directory and logical name. Errors from an explicit
probe stop startup. With no match, the mount hint is `res`. A project may ignore the hint.

`CreateFilesystem(arena, desc, factory)` requires an explicit factory and returns
`Expected<UniquePtr<IFilesystem>>`. An empty factory, an error, a null owner or a failed mount
stops creation. There is no retry with a different backend. The loader exposes the mounted asset
filesystem as `ProjectRuntimeContext::filesystem` until project callbacks, asset loading and the
project world have shut down.

## Select a gatherer filesystem

The gatherer and the runtime can share your factory. Register it in a project source compiled
only for cooking, such as `patch_gather.adhd`. The core ADHD prelude provides the registration.

```adhd
#include "patch_factory.adhd"

registration GatherFilesystem("patch", MakePatchFilesystem);
```

Build the registration in the factory's namespace and pass its library to
`nwb_declare_asset_gatherer`. This helper keeps static registrations linked and supplies the
CLI entry point. The [project gatherer test](../tests/integration/asset_gatherer/CMakeLists.txt)
uses only a project filesystem and the engine contracts.

```cmake
nwb_declare_static_library(project_patch_gather)
nwb_target_adhd_sources(project_patch_gather NAMESPACE "NWB::ExampleApp" NO_SHADERS
    SOURCES "${CMAKE_CURRENT_LIST_DIR}/patch_gather.adhd")
target_compile_definitions(project_patch_gather PRIVATE NWB_COOK=1)
target_link_libraries(project_patch_gather PRIVATE project_patch_filesystem nwb_assets_volume_cook)

nwb_declare_asset_gatherer(project_asset_gatherer project_patch_gather)
```

Run the project executable directly or have the pipeline launcher build and select its target.

```console
project_asset_gatherer --filesystem patch --input-list built/assets.list --output runtime/res
python -m launcher pipeline --asset-gatherer-target project_asset_gatherer --filesystem patch --asset-root project/assets --output runtime/res
```

For an existing executable, use `--asset-gatherer <path>`. Both choices bypass the repository's
default gatherer. The launcher forwards `--filesystem` only to the selected gatherer. Use a
matching reader in the runtime project.

When you register one filesystem, the gatherer selects it automatically. With several, pass
`--filesystem <name>`. A missing provider, an explicitly empty name, an unknown name or a
duplicate match fails before input discovery. Names use `ACompactString` canonicalization.

To add merge callbacks or additional filesystems, pass their registration libraries as further
arguments to `nwb_declare_asset_gatherer`. For example, `nwb_assets_graphics_gather` merges shader
archive metadata across builds. To replace the providers on the standard `nwb_asset_gatherer`
target itself, configure CMake with `-DNWB_ASSET_GATHERER_PROVIDERS=project_patch_gather`.
The repository defaults to `nwb_fs_volume_cook;nwb_assets_graphics_gather`. Testbed and the
smoke applications request `volume` to match their runtime readers. Keep the volume registration
when building those applications or give your project its own gatherer target.

Library callers link `nwb_pipeline_asset_gatherer`, keep registration libraries linked with
`nwb_target_link_libraries_whole_archive` and select the name through
`AssetGatherOptions::filesystem`. The C++ macro `NWB_REGISTER_GATHER_FILESYSTEM` is declared in
[`core/assets/volume/filesystem_registry.h`](../core/assets/volume/filesystem_registry.h).

The gatherer validates identities, merges duplicates and passes the resulting snapshot to the selected
publisher. A registered factory receives a `CookWrite` mount for `graphics`, with the requested output
directory and `createIfMissing` enabled. The gatherer reserves capacity, writes the batch, flushes,
checks the file count and unmounts. The backend owns replacement and rollback. It must avoid keeping
stale entries from an earlier gather. Destruction may follow a failed operation without an unmount.

For a separate transaction, use `registration GatherPublisher("patch", PublishPatch);`
with a function accepting `const AssetFilesystemWriteRequest request` and returning `b8`.
The request borrows the mount, configuration and files for that call. Use
`request.writeFiles(filesystem)` on a mounted staging filesystem, check unmount and
publish only on success. The volume backend
[demonstrates this sequence](../impl/fs_volume/volume_publisher.adhd). A supplied shader composition
manifest remains a host file copied to the output directory after successful publication.

## Mount and storage contract

`VolumeMountDesc` names a logical namespace with `volumeName`, supplies a `mountDirectory` hint and
specifies `usage` and `createIfMissing`. Segmentation controls belong to
`NWB::Impl::FsVolume::VolumeOptions`. Pass them to `VolumeFilesystemFactory(options)` or to
`VolumeFileSystem(options)` when working directly with the volume backend in ADHD.

`RuntimeReadOnly` rejects writes and removal. `RuntimeReadWrite` and `CookWrite` permit writes.
The default volume publisher creates a fresh staged volume and promotes its segments only after
successful finalization.

`writeFile(path, data, bytes)` replaces the complete file; it does not write at a cursor. Empty files are valid
and use a null pointer with zero bytes. `writeFileDeferred` has the same payload-copy contract, but can defer
metadata publication until `flush` or `unmount`. Callers may reuse their buffer immediately after either
write returns. Both operations call `writeBytes`. The `writeFilesDeferred(items)` operation takes a
span of `DeferredWriteItem` records containing a virtual path and borrowed byte span. An empty span
succeeds. Failure can leave earlier items deferred. The volume backend holds its exclusive lock across
the batch. `flush` persists pending writes and the volume backend compacts and trims its segments.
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
failure. The default `readWholeFile` implementation queries the size, obtains a writable view through
`FileReadBuffer.prepare(size)` and calls `readRange`. Container overloads require one-byte element types.

`visitWholeFile` optionally lends a byte span to a synchronous `FileVisitor` through `visitor.visit(bytes)`. The default implementation returns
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
