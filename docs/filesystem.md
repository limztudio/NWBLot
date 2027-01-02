# Project filesystems

The standard `asset_gatherer` supports engine and project filesystems in the same build.
Run `python -m launcher pipeline --list-filesystems` to see the available names. Select a writer
with `--filesystem <name>` and link its matching runtime provider into the project executable.
Testbed and the smoke applications use `volume`.

## Choose the right path and read operation

| Operation | Input | Result |
| --- | --- | --- |
| Locate an authored file on the host | Native [`Path`](../global/filesystem) | A host query such as `FileExists` returns `Expected<b8, ErrorCode>`. |
| Look up an entry in a mounted volume | Virtual `Name` | [`IFilesystem::fileExists`](../core/filesystem/filesystem.h) returns a predicate. |
| Read part of a mounted entry | Name, offset, capacity and destination | `Expected<usize>` reports the bytes copied. Check the count before decoding a fixed-size record. |
| Load an engine asset | Typed reference and virtual asset path | The [asset pipeline](../pipeline/readme.md) determines the stored payload. The runtime selects its codec by asset type. |

For a missing asset, first confirm the mount directory in the loader log. A host file can exist without an entry in the mounted volume. Conversely, a virtual entry can name a subasset inside one source file.

## Implement a project filesystem in ADHD

Create a folder named `fs_<name>` under `CoolStuff/<project>/` or `impl/`. Put a
default-constructible `IFilesystem` implementation in `filesystem.adhd`. The next normal build
discovers the package, generates its gatherer registration and links it into `asset_gatherer`.
Adding or removing packages requires no CMake edits or separate executable.
External standalone solutions register their `<project-dir>` via `NWB_EXTERNAL_FILESYSTEM_PROJECT_DIRS`, discovering `<project-dir>/fs_<name>/` packages the same way as `CoolStuff/<project>/fs_<name>/`.

| Source path | Class | `--filesystem` name |
| --- | --- | --- |
| `CoolStuff/MyGame/fs_patch/filesystem.adhd` | `PatchFilesystem` | `patch` |
| `CoolStuff/MyGame/fs_remote_cache/filesystem.adhd` | `RemoteCacheFilesystem` | `remote_cache` |
| `impl/fs_archive/filesystem.adhd` | `ArchiveFilesystem` | `archive` |

Use lower snake case for the folder suffix and Pascal case followed by `Filesystem` for the
class. Give each writer a unique name across the projects and engine packages in your checkout. The
[single-file test backend](../tests/integration/asset_gatherer/CoolStuff/Example/fs_single/filesystem.adhd)
is a complete example that accepts one deferred payload. See the
[interface declarations](../core/filesystem/filesystem.adhd) and
[volume implementation](../impl/fs_volume/volume_file_system.adhd) for the full contract.

Put additional runtime modules inside the package. The build includes every `.adhd` file
recursively except the optional top-level `gather.adhd`, which is compiled only for cooking.
Use that file to [customize registration or publication](#customize-registration-or-publication).

| Operation | Contract |
| --- | --- |
| `mount`, `unmount`, `mounted`, `writable` | Manage the logical namespace, access mode and lifetime. |
| `readRange(path, offset, output)` | Fill a `MutableByteView` and return the copied byte count. |
| `writeBytes(path, bytes, deferred)` | Copy the requested `Span<u8>` before returning. Publish immediately when `deferred` is false. |
| `seekFile` | Validate the cursor's owner, requested origin and destination before updating it. |
| `fileExists`, `fileSize`, `fileCount`, `removeFile`, `reserveFileCapacity`, `flush` | Query or update the mounted namespace and persist changes. |
| `readWholeFile`, `visitWholeFile`, `writeFilesDeferred` | Override the shared implementations for snapshot reads, borrowed views or batched writes. |

## Select a runtime filesystem

The loader obtains its runtime filesystem factory from `FilesystemProviderRegistry` before
device initialization. A runtime backend supplies an asset factory, an optional pipeline-cache
factory, and an optional resource probe. Register the callbacks in the runtime package
and make sure the selected registration is linked into the executable. `nwb_declare_executable`
links discovered engine and project filesystem libraries for projects under `CoolStuff/`.
The runtime registry stores one provider, so link one provider registration per executable.

The [volume provider](../impl/fs_volume/factory.adhd) shows the registration:

```adhd
registration FilesystemProvider(VolumeFilesystemFactory, PipelineCacheFilesystemFactory, VolumeFilesystemProbe);
```

Asset and cache factories receive a `VolumeMountDesc` and persistent storage. Return a fresh,
unmounted filesystem owner. The loader uses the asset factory for caches when no cache factory
is supplied. `PipelineCacheFilesystemFactory()` can replace damaged segments on writable,
disposable cache mounts. `VolumeFilesystemFactory()` serves ordinary volumes.

The loader checks `res` under the working directory, executable directory and its parent, in
that order. Without a registered probe it checks whether the directories exist. The volume
probe checks for segment zero. An explicit probe returns `Expected<b8, ErrorCode>` for the
directory and logical name. An error from an explicit probe stops startup. If none match, the
mount hint is `res`.

`CreateFilesystem(arena, desc, factory)` returns `Expected<UniquePtr<IFilesystem>>`. An empty
factory, an error, a null owner or a failed mount stops creation. The loader makes the
mounted asset filesystem available through `RuntimeContext::filesystem` and unmounts it
after the scene and its runtime borrowers shut down.

## Select a gatherer filesystem

The commands below assume a project at `CoolStuff/MyGame` with `patch` and `remote_cache` writers. In a stock checkout, use the [Testbed example](../pipeline/readme.md#cook-testbed) with `volume`. Run the direct `asset_gatherer` examples from a shell that can find the built tool.

List the available writers and pass one name when cooking. The launcher builds the gatherer
before listing, so this also picks up newly added or removed packages. A direct invocation of
`asset_gatherer` or `--skip-build` uses the last build.

```console
python -m launcher pipeline --list-filesystems
python -m launcher pipeline --filesystem patch --asset-root impl/assets CoolStuff/MyGame/assets --output runtime/res
asset_gatherer --list-filesystems
asset_gatherer --filesystem remote_cache --input-list built/assets.list --output runtime/res
```

With one registered filesystem the gatherer selects it automatically. With several, pass
`--filesystem <name>`. A missing provider, an explicitly empty name, an unknown name or a
duplicate match fails before publication. Testbed and the smoke applications request `volume`
to match their runtime readers.

### Customize registration or publication

To reuse a factory, pass constructor arguments or choose a different name, add
`fs_patch/gather.adhd`. This file replaces the generated registration for that package.
The factory can be the same one used at runtime.

```adhd
#include "factory.adhd"

registration GatherFilesystem("patch", MakePatchFilesystem);
```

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
[demonstrates this sequence](../impl/fs_volume/gather.adhd). A package may also contain just a
[cook-only publisher](../tests/integration/asset_gatherer/CoolStuff/Example/fs_snapshot/gather.adhd).
The gatherer copies any supplied shader composition manifest to the output directory after
successful publication.

## Mount and storage contract

The `nwb_filesystem` library provides the storage contract. `core/filesystem/filesystem.h` defines
`NWB::Core::Filesystem::IFilesystem` and the shared cursor, whole-file and batch operations.
`core/filesystem/mount.h` defines the logical mount description. `core/filesystem/factory.h` defines
`FilesystemFactory` and `CreateFilesystem`. None of these select a storage format.

The default [volume implementation](../impl/fs_volume) is written in ADHD. `nwb_fs_volume`
owns segmented `.vol` storage. `nwb_gather_fs_volume` handles sizing and staged publication.
C++ callers include generated headers such as `<impl/fs_volume/factory.adhd.h>`.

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
the batch. On a writable volume, `flush` persists pending writes, compacts the volume, and trims its segments.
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
without changing the cursor. `closeFile` clears a cursor that belongs to the receiving filesystem.
Cursors do not retain their filesystem; discard all cursors when unmounting, remounting, or destroying it.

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
