# Asset pipeline

The repository's `nwb_pipeline` CMake target builds `adhd_compiler`, `dependency_computer`,
`asset_builder`, `asset_gatherer` and, when available, `slangc` (`nwb_vendor_slangc`).
CMake uses `adhd_compiler` to compile `.adhd` sources. The Python launcher runs the three
asset stages in order. Use `--filesystem <name>` to choose the output format for the final stage.
The launcher requires Python 3.10 or newer. Pass multiple paths after `--asset-root`, `--logic-root`, `--subsystem-root`, `--shader-root`, `--input`, or `--shader-list`, or repeat the option.
`NWB_BUILD_PIPELINE` controls the asset tools and cook libraries. Runtime targets still build
`adhd_compiler` when the pipeline is disabled. The build uses a private bootstrap executable to
compile the [standalone logger](../docs/logger.md#compiler-startup) that the public compiler uses.

Run the complete pipeline through the repository launcher:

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

Scenes select startup entities through `asset.entities` and subsystem nicknames or configured declarations through `asset.subsystems`. Declare dynamic spawn inputs as typed asset-reference fields on the subsystem so dependency discovery includes them. An entity can supply a nonempty, unpadded `name`. Scene loading rejects duplicate resolved entity names. A `prefab` supplies a component list for spawning outside the scene's startup entity list. Static entities and prefabs reject logic components, and prefabs reject scene-parent components. [Testbed's scene](../CoolStuff/Testbed/assets/scenes/main.nwb) shows configured subsystem fields selecting its physics prefabs. `ActiveSceneSubsystems::instantiateEntities(world, outInstantiated)` fills `InstantiatedSceneEntities` with created IDs and a name lookup, and rolls back entities created by that call if instantiation fails. Call `destroyEntities()` when the owning code removes those instantiated entities; `unloadScene()` clears loaded scene contents but does not destroy them.

```console
python -m launcher run nwb_dependency_computer --config dbg --working-directory . -- --repo-root . --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output dependencies.list
```

`asset_builder` compiles selected `.nwb` assets and code-owned ADHD shaders into standalone runtime binary
artifacts. It accepts `.nwb` files or directories as `--input`/`--input-list` inputs alongside code-owned shader `.adhd` sources supplied via newline-separated `--shader-list` (can be used even when no `.nwb` inputs are provided). `--asset-root` supplies
the roots used to resolve references and shader includes; roots under `impl`
use the `engine/` virtual namespace, and other roots use `project/`. When omitted,
the builder finds the nearest `assets` ancestor of each input, or uses the input's
parent directory. Inputs must belong to one of the supplied or inferred roots.
The builder only parses selected inputs; it does not expand their dependencies.
Related assets required by metadata validation must be included in the inputs.

```console
python -m launcher run nwb_asset_builder --config dbg --working-directory . -- --input-list dependencies.list --shader-list __cmake/build/linux-clang-x64/adhd_shaders.list --repo-root . --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output built --configuration dbg
```

Standalone `.nwb` cooked assets are published directly under `__asset_cache/` as `<sha1(lower(absolute path))>.nwba` so projects share cached cooked assets. `assets.list` in the output directory references those shared `__asset_cache/*.nwba` paths alongside relative filenames for project-scoped `.nwba` files built in the output directory. `asset_builder` reports cache-hit totals via `[essential] info(...)` (`AssetBuilder: built <N> assets (<M> cached) ...`), while verbose per-asset and per-variant cache-hit notifications are emitted via `info(...)` in non-`fin` diagnostic builds (such as `tooldbg` or `dbg` library tests).

Each `.nwba` file uses the unified version-2 binary format (`NWBA`): a 64-byte `BuiltAssetFileHeader` (`magic = 0x4142574e`, `version = 2`, `headerSize = 64`, flags, entry count, SHA-256 input fingerprint, payload section byte size, and 64-bit FNV payload-section checksum) followed by the source path string and `entryCount` validated asset entries. The gatherer validates the header, section checksum, per-entry payload FNV-64 checksums, and virtual identities before packaging payloads.

Project-scoped artifact names combine a compact hexadecimal slot with payload and cook hashes. The builder reuses byte-identical artifacts and advances past occupied slots with different contents, preserving artifacts referenced by an earlier manifest. `assets.list` references only the artifacts for the current successful build. It is published after all artifacts have been written, so failed builds leave the previous manifest intact and removed inputs do not return through stale files.

`asset_gatherer` accepts `.nwba` files, build output directories, or an `--input-list`. Relative paths in a gather input list resolve against that list's directory, while absolute paths resolve directly.
Directories with `assets.list` use that manifest; other directories are scanned
for `.nwba` files. Identical duplicate virtual identities and payloads are merged.
The repository gatherer links a graphics callback to merge shader archive index records from
independent builds. Conflicting records or other different payloads for the same identity fail.
Gathering performs no source parsing or compilation.

The build discovers ADHD filesystem packages under `impl/fs_*` and `CoolStuff/<project>/fs_*`.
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
`--configuration`, and `--asset-type graphics` remain available. `--logic-root <directory>` specifies a directory containing compiled `[logic("nickname")]` `.adhd` files (for example, `CoolStuff/Testbed/logics`) outside `assets/`. `--subsystem-root <directory>` specifies a directory containing compiled `[subsystem("nickname")]` `.adhd` files (for example, `impl/subsystems` and `CoolStuff/Testbed/subsystems`) outside `assets/`. `--shader-root <directory>` specifies a directory containing attributed shader `.adhd` files (`[csg_shape("nickname")]`, `[surface_param("nickname")]`, `[surface("nickname")]`, `[bxdf("nickname")]`, for example, `impl/shaders` and `CoolStuff/Testbed/shaders`) outside `assets/`. `--configuration`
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

The standalone asset cache keys cooked entries by their lowercase canonical absolute path (`__asset_cache/<sha1(lower(absolute path))>.nwba`), authored inputs, the
running producer executable's SHA-256, all registered paired sidecars present
beside the metadata, and external source files collected by registered `CookExternalSourceCollector` hooks. Rebuilding the producer or changing a sidecar or external source therefore
invalidates entries made by older inputs. When the executable cannot be
read, the builder reports the problem and cooks without reading or writing that
cache. Shader compilation also fingerprints its configured compiler and options.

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
registered name when more than one is present. Each tool is authored in `.adhd` and owns its orchestration API and
implementation alongside the shared pipeline CLI/workspace layer (`nwb_pipeline_tools_common`
with `pipeline/command_line.adhd` and `pipeline/root_discovery.adhd`, `pipeline/cook_workspace.{h,adhd}`,
`pipeline/volume_workspace.{h,adhd}`, `pipeline/dependency_computer/dependency_workspace.{h,adhd}`,
and `utilities/cli/` for `nwb_tool_cli` / `nwb_target_console_entry`). Shared artifact, cache and manifest validation lives
in `core/assets/volume`. Each filesystem owns publication of its storage format. Asset codecs,
metadata parsers and build registrations remain in their owning asset modules.

Library callers gathering independently built graphics assets configure
`NWB::Pipeline::AssetGatherer::AssetGatherOptions::mergePayloads` (`NWB::Pipeline::GatherMergeCallback`):
C++ callers may assign `NWB::Core::Assets::QueryAutoCollectedAssetGatherMerge(scratchArena)`
(`core/assets/gather_merge_registry.h`), while `.adhd` callers use
`NWB::Pipeline::RegisteredGatherMerge(workspace)` (`pipeline/volume_workspace.adhd`).
The graphics asset implementation self-registers its merge hook; the gather tool consumes the core registration contract.
The generic gather API also accepts a project callback for other metadata merge
contracts. An `AssetGatherMergeFunction` callback receives the duplicate virtual identity,
the incoming payload bytes, the operation scratch arena, and an existing payload
to update (`(virtualPath, incomingPayload, scratchArena, existingPayload)`). Returning `false` rejects the conflict
and preserves the published volume. Callbacks must leave the existing payload
unchanged when they fail.

## Library result contracts

Fallible path, metadata, dependency-selection and volume-write producers return values through global `Expected<T, E>`. `DependencyProviderCatalog::selectInputs` and `resolve` return the selection and provider index after admission, while document reading is owned by `NWB::Pipeline::CookDependencyAccess::read` (`pipeline/dependency_computer/dependency_workspace.{h,adhd}`, exposed through `DependencyProviderCatalog::access`). `WriteAssetVolume` returns `AssetVolumeWriteResult`, and `ReadBuiltAsset` returns entry identity and payload range data while retaining its caller-owned byte buffer. Build/gather orchestration, registered metadata accumulation and conflict callbacks keep their actual mutation or callback contracts. Check results before consuming them, preserve supplied arenas, and propagate failure before manifest or volume publication. See [produced values and expected failures](../docs/expected_results.md).
