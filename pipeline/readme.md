# Asset pipeline

The repository's `nwb_pipeline` CMake target builds `adhd_compiler`, `dependency_computer`,
`asset_builder`, `asset_gatherer` and, when available, `slangc` (`nwb_vendor_slangc`).
CMake uses `adhd_compiler` to compile `.adhd` sources. The Python launcher runs the three
asset stages in order. Use `--filesystem <name>` to choose the output format for the final stage.
The launcher requires Python 3.10 or newer. Pass multiple paths after `--asset-root`, `--logic-root`, `--subsystem-root`, `--shader-root`, `--input`, or `--shader-list`, or repeat the option.
`NWB_BUILD_PIPELINE` controls the asset tools and cook libraries. Runtime targets still build
`adhd_compiler` when the pipeline is disabled. The build uses a private bootstrap executable to
compile the [standalone logger](../docs/logger.md#compiler-startup) that the public compiler uses.

## Cook Testbed

Run the pipeline from the repository root. The launcher passes each stage's output to the next stage.

```console
python -m launcher pipeline --config dbg --filesystem volume --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output runtime/res
```

To prepare the tools without running asset stages, use:

```console
python -m launcher build nwb_pipeline --config dbg -D NWB_BUILD_PIPELINE=ON
```

Both commands configure and build automatically. See [the launcher guide](../launcher/README.md)
for architecture, configuration, custom build directories, and dry-run previews.

The root discovers `pipeline/launch.py` as a normal runnable directory. Build
and asset options use one argument list. The pipeline launcher configures when
needed with `NWB_BUILD_PIPELINE=ON`, builds `nwb_pipeline` (`fin` under `dbg`/`opt`/`fin`, or `tooldbg` when debugging tools), and resolves all three
tools from the matching configuration while cooking assets for the selected `--config`. A configure, build, or pipeline stage failure stops the workflow and returns exit code 1.

## Follow one asset

| Stage | Input | Output and owner |
| --- | --- | --- |
| Discover | Project roots or explicit seeds | [`ComputeAssetDependencies`](dependency_computer/dependencies.adhd) returns the transitive input paths. |
| Build | Selected documents, their dependencies and the shader list | [`BuildAssets`](asset_builder/build.adhd) cooks artifacts and publishes `assets.list`. |
| Gather | Built artifacts or their manifest | [`GatherAssets`](asset_gatherer/gather.adhd) checks duplicate identities and writes through the selected [filesystem](../docs/filesystem.md). |

For a concrete trace, [Testbed's ground entity](../CoolStuff/Testbed/assets/entities/ground_plane.nwb) selects `project/meshes/ground_plane/model`. The [source document](../CoolStuff/Testbed/assets/meshes/ground_plane.nwb) declares both `plane` and `model`. The dependency list names the document once. The cooked entries have separate identities.

## Discover inputs

`dependency_computer` computes transitive `.nwb` asset dependencies. When no explicit
`--input` or `--input-list` is provided, it automatically discovers `project.nwb` in
non-engine `--asset-root` directories and expands the dependency graph from the project's
`start_scene` through scene-declared `.adhd` `subsystems` (and their transitive `[subsystem_depends("...")]` parents), `entities`, and
reachable assets via `CookDependencyRegistry`. When explicit `--input` or `--input-list` values are provided, it preserves those
seed inputs and expands their transitive dependencies across `--asset-root` providers.
That resolution accepts `--repo-root` (default: the working directory) and repeated
`--asset-root` values. Its provider catalog resolves metadata identities without reading
unrelated asset documents, and multiple matching providers for the same virtual path and expected asset type fail (`RecordDependencyProviderMatch`) rather than silently selecting one asset root. Unresolved,
wrong-type, or ambiguous asset references fail before the output list is written.
Paired encoded texture payloads stay with the texture cooker and are not added as
separate inputs. Its `--output` is a UTF-8 file containing one input path per line. Explicit seed paths
are retained in order, and discovered dependencies (starting from `project.nwb` when unseeded, or transitive dependencies for seeded runs) are searched in parallel and appended in sorted order.

Scenes select startup entities through `asset.entities` and subsystem nicknames or configured declarations through `asset.subsystems`. Declare dynamic spawn inputs as typed asset-reference fields on the subsystem so dependency discovery includes them. An entity can supply a nonempty, unpadded `name`. Scene loading rejects duplicate resolved entity names. A `prefab` supplies a component list for spawning outside the scene's startup entity list. Static entities and prefabs reject logic components, and prefabs reject scene-parent components. During cooking, a static entity's named parent must resolve to a static entity in the same scene. [Testbed's scene](../CoolStuff/Testbed/assets/scenes/main.nwb) shows configured subsystem fields selecting its physics prefabs. `ActiveSceneSubsystems::instantiateEntities(world, outInstantiated)` fills `InstantiatedSceneEntities` with created IDs and a name lookup, and rolls back entities created by that call if instantiation fails. Call `destroyEntities()` to remove those ECS entities. `unloadScene()` only clears the loaded scene contents and the startup-entity records.

```console
python -m launcher run nwb_dependency_computer --config dbg --working-directory . -- --repo-root . --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output dependencies.list
```

## Build the selected documents and shaders

`asset_builder` compiles selected `.nwb` assets and code-owned ADHD shaders into standalone runtime binary
artifacts. It accepts `.nwb` files or directories as `--input`/`--input-list` inputs alongside code-owned shader `.adhd` sources supplied via newline-separated `--shader-list` (can be used even when no `.nwb` inputs are provided). `--asset-root` supplies
the roots used to resolve references and shader includes. A root whose immediate
parent is named `impl` uses the `engine/` virtual namespace. Other roots use
`project/`. When `--asset-root` is omitted, inference starts in each input
directory or the parent directory of each input file. The builder uses the
nearest directory named `assets` at or above that starting directory, or the
starting directory itself. Inputs must belong to a supplied or inferred root.
The builder only parses selected inputs; it does not expand their dependencies.
Related assets required by metadata validation must be included in the inputs.

```console
python -m launcher run nwb_asset_builder --config dbg --working-directory . -- --input-list dependencies.list --shader-list __cmake/build/linux-clang-x64/adhd_shaders.list --repo-root . --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output built --configuration dbg
```

### Locate artifacts and check cache validity

Cacheable standalone `.nwb` cooked assets are published under `__asset_cache/` as `<sha1(canonical absolute path)>.nwba`. The canonical path is lexically normalized before text canonicalization. When a payload cannot use the standalone cache, the builder writes it to the project output directory. Its `assets.list` references the shared cache paths alongside relative filenames for project-scoped `.nwba` files. `asset_builder` reports cache-hit totals via `[essential] info(...)` (`AssetBuilder: built <N> assets (<M> cached) ...`), while verbose per-asset and per-variant cache-hit notifications are emitted via `info(...)` in non-`fin` diagnostic builds (such as `tooldbg` or `dbg` library tests).

The filename locates a cache entry. To decide whether it is reusable, the builder checks the authored inputs, the producer executable's SHA-256, registered sidecars and files collected by `CookExternalSourceCollector` hooks. If the builder cannot read its own executable it reports the problem and bypasses this cache. Shader compilation also fingerprints the compiler and its options.

A missing dependency belongs in discovery or the owning [cook registration](../core/assets/cook). A malformed built file belongs at the [artifact reader](../core/assets/volume/built_asset.h). Preserve the first diagnostic from the failing stage.

Cook entries store a typed `Name` for their virtual path. Material cooking also retains the full spelling when generating shader names and diagnostics. Document-only registrations provide a document reader. Registrations that accept individual values use the same value reader for documents and asset bunches. Dynamic registrations also receive the declared asset type.

Each `.nwba` file uses the version-2 binary format (`NWBA`). A 64-byte `BuiltAssetFileHeader` (`magic = 0x4142574e`, `version = 2`, `headerSize = 64`, flags, entry count, SHA-256 input fingerprint, payload section byte size, and 64-bit FNV payload-section checksum) is followed by the source path string and `entryCount` validated asset entries. Standalone cache files set the standalone flag and include a nonempty source path. Project output files have zero flags and an empty source path. Each entry includes its virtual path identity and either the matching path spelling or its exact name token. The gatherer checks those fields, the section checksum and per-entry payload FNV-64 checksums before packaging any payloads.

Project-scoped artifact names combine a compact hexadecimal slot with payload and cook hashes. The builder reuses byte-identical artifacts and advances past occupied slots with different contents, preserving artifacts referenced by an earlier manifest. `assets.list` references only the artifacts for the current successful build. It is published after all artifacts have been written, so failed builds leave the previous manifest intact and removed inputs do not return through stale files.

## Gather and publish a volume

`asset_gatherer` accepts `.nwba` files, build output directories, or an `--input-list`. Relative paths in a gather input list resolve against that list's directory, while absolute paths resolve directly.
Directories with `assets.list` use that manifest; other directories are scanned
for `.nwba` files. Identical duplicate virtual identities and payloads are merged.
The repository gatherer links a graphics callback to merge shader archive index records from
independent builds. Conflicting records or other different payloads for the same identity fail.
Gathering performs no source parsing or compilation.

The build discovers ADHD filesystem packages under `impl/fs_*` and `CoolStuff/<project>/fs_*`.
External standalone solutions can also register project directories via `NWB_EXTERNAL_FILESYSTEM_PROJECT_DIRS` so `<project-dir>/fs_*` packages are discovered identically.
For example, `CoolStuff/MyGame/fs_patch/filesystem.adhd` can define `PatchFilesystem` with a
default constructor. Run `python -m launcher pipeline --list-filesystems` to rebuild the gatherer
and list all names, including `patch`. Use `--filesystem patch` to select it when cooking.
A single registered filesystem is selected automatically. If the executable registers several,
specify the name explicitly. The repository build links `volume`, which publishes segmented
`.vol` files using `impl/fs_volume`. It stages the new files before replacing the previous
volume. If publication fails it attempts to restore the
old segments and retains the staging and backup directories if recovery is incomplete.
An unknown or ambiguous name fails before gathering. See the
[project filesystem guide](../docs/filesystem.md#implement-a-project-filesystem-in-adhd) for the package layout,
custom factories, project-owned publication and matching runtime readers.

```console
python -m launcher run nwb_asset_gatherer --config dbg --working-directory . -- --filesystem volume --input built-a built-b --output runtime/res
python -m launcher run nwb_asset_gatherer --config dbg --working-directory . -- --filesystem volume --input-list built/assets.list --output runtime/res
```

## Launcher options and manifests

`pipeline/launch.py` is discovered by the root launcher as the `pipeline` command,
using the same convention as the repository's other runnable directories. It validates
asset roots and optional input overrides. By default it builds `nwb_pipeline`, runs
`dependency_computer` and passes the result to `asset_builder` along with `--shader-list`
(defaulting to `<build_dir>/adhd_shaders.list` when present). The selected gatherer receives
the builder manifest and any `--shader-composition-manifest <built>/shader_composition.manifest`.
The launcher can write a Makefile depfile using `--depfile` and `--depfile-target`. Discovery
errors and failed stages stop the pipeline. The launcher forwards `--filesystem` only to `asset_gatherer`.

```console
python -m launcher pipeline --config dbg --filesystem volume --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output runtime/res
```

Build and asset options share one argument list. Use the root entry point for
the workflow and help; help returns without building:

```console
python -m launcher pipeline --help
```

The launcher reuses the repository's `--config`, `--arch`, `--domain`,
`--configure-preset`, `--build-dir`, `--jobs`, and other build options. The repository
root defaults to the repository containing the script. Asset arguments
`--repo-root`, `--asset-root`, `--logic-root`, `--subsystem-root`, `--shader-root`, `--output`,
`--configuration`, and `--asset-type graphics` remain available. The pipeline scans `.adhd` source files under `--logic-root <directory>` for `[logic("nickname")]` and under `--subsystem-root <directory>` for `[subsystem("nickname")]`. Keep these source roots outside `assets/`, as in `CoolStuff/Testbed/logics`, `impl/subsystems`, and `CoolStuff/Testbed/subsystems`. `--shader-root <directory>` specifies a directory containing attributed shader `.adhd` files (`[csg_shape("nickname")]`, `[surface_param("nickname")]`, `[surface("nickname")]`, `[bxdf("nickname")]`, for example, `impl/shaders` and `CoolStuff/Testbed/shaders`) outside `assets/`. `--configuration`
overrides the asset configuration label; otherwise it follows `--config`. Omitting `--asset-type` selects `graphics`;
explicitly empty or unsupported values are rejected by the builder, including internal build requests.

By default, executable paths require executable artifacts from the selected CMake build and configuration's File API reply.
Missing metadata fails instead of guessing a tool path; dry runs retain naming previews.
For a separate executable, use `--asset-gatherer-target <target>` to build a custom gatherer or
`--asset-gatherer <path>` to run an existing executable. Both options skip the default gatherer
and build only the pipeline stages that still need executables. Supply the other tools with
`--tool-directory`, `--dependency-computer` or `--asset-builder`. An explicit gatherer target
takes precedence over the tool directory. CMake asset commands use `--skip-build` to skip
both configuration and compilation and avoid starting a nested build.

```console
python -m launcher pipeline --skip-build --tool-directory __exec/windows/arm64/full/fin --filesystem volume --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output runtime/res
```

`--dry-run` prints planned build and pipeline commands without writing manifests,
artifacts, or volumes, or running tools. `--input` overrides automatic `project.nwb`
root discovery with an explicit seed list while still expanding transitive dependencies.
`--build-directory` chooses where to write `assets.list` and project-scoped `.nwba` artifacts; otherwise
they use an ephemeral workspace cleaned up after gathering while standalone cooked `.nwba` assets remain shared in `__asset_cache/`.

## Call the libraries directly

The C++ dependency entry point is `NWB::Pipeline::DependencyComputer::ComputeAssetDependencies`
(and `WriteAssetDependencies`), declared with `AssetDependencyOptions` in
`pipeline/dependency_computer/dependencies.adhd`; link
`nwb_pipeline_dependency_computer` to call it. The build entry point is
`NWB::Pipeline::AssetBuilder::BuildAssets`, declared in `pipeline/asset_builder/build.adhd`,
with `AssetBuildOptions` in the same namespace; link `nwb_pipeline_asset_builder`
to call it. The gather entry point is `NWB::Pipeline::AssetGatherer::GatherAssets`,
declared with `AssetGatherOptions` in `pipeline/asset_gatherer/gather.adhd`; link
`nwb_pipeline_asset_gatherer` to call it. The library has no built-in filesystem or merge
implementation. Link the desired registrations and set `AssetGatherOptions::filesystem` to the
registered name when more than one is present.

The [shared workspace](cook_workspace.adhd) owns allocation and input catalogs. The builder
uses [volume preparation](asset_builder/volume_preparation.adhd) for cook registration, cache
entries and manifest writers. The gatherer uses a [built-asset reader](asset_gatherer/built_asset_reader.adhd)
and [merge callbacks](asset_gatherer/merge.adhd). Both use the [volume manifest](volume_workspace.adhd).
The dependency computer has its own [discovery workspace](dependency_computer/dependency_workspace.adhd).
Shared artifact, cache and manifest validation lives
in [`core/assets/volume`](../core/assets/volume). Each filesystem owns publication of its storage format. Asset codecs,
metadata parsers and build registrations remain in their owning asset modules.

For independently built graphics assets, configure
`NWB::Pipeline::AssetGatherer::AssetGatherOptions::mergePayloads` with a `NWB::Pipeline::GatherMergeCallback`.
C++ callers get the registered merge function from `NWB::Core::Assets::QueryAutoCollectedAssetGatherMerge(scratchArena)`
in the [gather registry](../core/assets/gather/merge_registry.h). ADHD callers use
`NWB::Pipeline::RegisteredGatherMerge(workspace)`. The graphics gather provider registers its own merge hook.
The generic gather API also accepts a project callback for other metadata merge
contracts. An `AssetGatherMergeFunction` callback receives the duplicate virtual identity,
the incoming payload bytes, the operation scratch arena, and an existing payload
to update (`(virtualPath, incomingPayload, scratchArena, existingPayload)`). Returning `false` rejects the conflict
and preserves the published volume. Callbacks must leave the existing payload
unchanged when they fail.

### Library result contracts

`ComputeAssetDependencies` produces an `Expected<Vector<String>>`. A caller checks it before consuming the path list. `BuildAssets` and `GatherAssets` orchestrate writes and return `b8`. Check that status before using any files left in a persistent build directory. See [expected results](../docs/expected_results.md).

Fallible path, metadata, dependency-selection and volume-write producers return values through global `Expected<T, E>`. `DependencyProviderCatalog::selectInputs` and `resolve` return the selection and provider index after admission, while document reading is owned by `NWB::Pipeline::CookDependencyAccess::read` (`pipeline/dependency_computer/dependency_workspace.{h,adhd}`, exposed through `DependencyProviderCatalog::access`). `WriteAssetVolume` returns `AssetVolumeWriteResult`, and `ReadBuiltAsset` returns entry identity and payload range data while retaining its caller-owned byte buffer. Build/gather orchestration, registered metadata accumulation and conflict callbacks keep their actual mutation or callback contracts. Check results before consuming them, preserve supplied arenas, and propagate failure before manifest or volume publication. See [produced values and expected failures](../docs/expected_results.md).
