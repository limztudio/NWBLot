# NWBLot

NWBLot is a C++ engine with a Vulkan graphics backend, an asset cooker, runtime loader, ECS renderer, developer tools, automated tests, and a runnable Testbed. CMake, Ninja, and LLVM/Clang are the supported build stack.

[Run Testbed](#run-the-testbed-and-tools) · [Browse the guides](docs/README.md) · [Trace a frame](https://github.com/limztudio/NWBLot/wiki/Renderer-Frame-Flow) · [Find a test](tests/README.md)

## Supported targets

- Windows x64
- Windows ARM64
- Linux x64

All targets are 64-bit. The checked-in CMake presets build `dbg`, `opt`, and `fin` configurations, plus `tooldbg` strictly for debugging pipeline and utility tools.

## Requirements

Common tools:

- Git with Git LFS
- CMake 3.25 or newer
- Ninja
- LLVM/Clang, including the LLVM linker and archive tools, with a C++23-or-newer standard library providing `std::expected`
- Python 3.10 or newer for the repository and asset pipeline launchers
- The host LLVM development headers and CMake package matching the C and C++ Clang version exactly for the default string obfuscation pass
- Slang shader compilation support for the asset pipeline, which is enabled by default and provided by the vendored `nwb::slang` library under `3rd_parties/slang/`
- A Vulkan loader and a compatible Vulkan driver for rendering

Windows hosts require Windows 10 version 1709 or newer. The launcher requires [IsWow64Process2](https://learn.microsoft.com/en-us/windows/win32/api/wow64apiset/nf-wow64apiset-iswow64process2) for native architecture discovery; frame creation uses current Per-Monitor v2 DPI APIs, including [SetProcessDpiAwarenessContext](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setprocessdpiawarenesscontext).

Windows builds also need Visual Studio 2022 Build Tools or Visual Studio 2022 with the C++ workload and a Windows SDK. Install the ARM64 C++ tools when building the ARM64 presets. CMake, Ninja, and LLVM may come from Visual Studio or standalone installations. Compilation requires Clang; the Microsoft tools provide the target ABI, runtime, headers, and libraries. Compiler frontend support retains GNU-style Clang/AppleClang and clang-cl; native `cl.exe` compilation is unsupported.

Configuration selects a supported C++23-or-newer frontend mode and compiles a real `std::expected` probe. The compiler and target standard library must provide `__cpp_lib_expected >= 202202L`; older language/library combinations fail configuration. First-party headers also enforce the Clang compiler requirement and query its supported attributes/builtins directly; CMake owns compiler/frontend selection. The arena-backed filesystem `Path` accepts `char8_t` input and exposes its native text as a borrowed view through `native()`. Current result contracts use global `Expected<T, E>`, `Unexpected<E>` and `MakeUnexpected(error)` from `global/expected.h`. See [produced values and expected failures](docs/expected_results.md) for admission, ownership and mutation rules.

The Vulkan SDK is optional. The repository vendors Vulkan headers, Volk, and Slang (`3rd_parties/slang/`); the SDK is a convenient source for validation layers and Vulkan diagnostics.

Linux builds require the X11 development packages. CMake links the repository's vendored zlib, curl, and oneTBB targets. The `NWB_ENABLE_WAYLAND` option defaults to on for Linux; Wayland support is enabled when that option is on and the Wayland client, scanner, protocols, and xkbcommon development files are available.

See [Build and Verification](https://github.com/limztudio/NWBLot/wiki/Build-and-Verification) for installation details, tool discovery, every preset, output locations, and focused test commands.

## Quick start

Use the repository launcher for configuration and builds. It selects the matching preset and configures automatically when needed.

### Windows ARM64

```powershell
python -m launcher build all --arch arm64 --config dbg
```

### Windows x64

```powershell
python -m launcher build all --arch x64 --config dbg
```

### Linux x64

```bash
python3 -m launcher build all --arch x64 --config dbg
```

Build a project without starting it, or select one or more targets for a focused build:

```powershell
python -m launcher testbed --build-only --config dbg
python -m launcher build nwb_global_tests nwb_ui_tests --config dbg
```

See [the launcher guide](launcher/README.md) for custom build directories, configurations, and command previews.

## Run the Testbed and tools

The repository launcher configures when needed, builds the selected target, and starts it from the correct runtime directory. On Windows it selects the native host architecture unless `--arch` is supplied.

```powershell
python -m launcher testbed --config dbg
python -m launcher solution CoolStuff/ProjectG
python -m launcher projectg --config dbg
python -m launcher pipeline --help
python -m launcher nwb-mesh -- --help
python -m launcher ui-skin --help
python -m launcher pipeline --list-filesystems
python -m launcher pipeline --config dbg --filesystem volume --asset-root impl/assets CoolStuff/Testbed/assets --logic-root CoolStuff/Testbed/logics --subsystem-root impl/subsystems CoolStuff/Testbed/subsystems --shader-root impl/shaders CoolStuff/Testbed/shaders --output runtime/res
python -m launcher smoke --profiles
python -m launcher profiles
```

Use `python -m launcher solution <path>` to create or update either an in-tree catalog project under `CoolStuff/<Name>` (such as [ProjectG](CoolStuff/ProjectG)) or an external standalone workspace with relative engine paths on the same drive. Catalog projects bind automatically through `CoolStuff/launch.py` and `python -m launcher <name>`. See [the launcher guide](launcher/README.md#create-and-update-a-solution) for options and layouts.

The root launcher discovers the `pipeline` command from `pipeline/launch.py`, using the same `launch.py` entry-point convention as projects and utilities. The pipeline launcher accepts build and asset options together, builds the `nwb_pipeline` target by default (which builds `adhd_compiler`, `dependency_computer`, `asset_builder`, and `asset_gatherer`, plus `slangc` via `nwb_vendor_slangc` when defined), and runs `dependency_computer`, `asset_builder`, and `asset_gatherer` in order. The standard gatherer automatically discovers filesystem packages under `impl/fs_*` and `CoolStuff/<project>/fs_*`. Use `--list-filesystems` to see their names and `--filesystem <name>` to choose one. Use `--skip-build` with existing tools or `--dry-run` to preview the workflow. Use `--help` to list all options without building. The tools build with `NWB_BUILD_PIPELINE=ON` (the default). See [the pipeline guide](pipeline/readme.md) for direct stage commands and [the filesystem guide](docs/filesystem.md) for project filesystem customization.

Testbed's [project asset](CoolStuff/Testbed/assets/project.nwb) sets its window and starting scene. The [scene asset](CoolStuff/Testbed/assets/scenes/main.nwb) selects the subsystems and startup entities. Pass `--project` or `--scene` after the launcher's `--` separator to select a cooked asset by virtual path. See the [Project API](https://github.com/limztudio/NWBLot/wiki/Project-API) for subsystem registration and lifecycle.

The `ui-skin` utility owns `utilities/ui_skin/launch.py` and generates artwork and atlas metadata through the same root entry point. See [its guide](utilities/ui_skin/README.md) for regeneration and texture conversion.

Use `--with-profile` to start the log server with a launched application. Use `--run-seconds <N>` for a bounded profiling run. The [logger guide](docs/logger.md) covers standalone logging, HTTP uploads, crash reports and the ADHD build sequence.

## Build configurations and outputs

| Configuration | Configuration macro | GNU-style Clang | `clang-cl` | Frame pointer |
| --- | --- | --- | --- | --- |
| `dbg` | `NWB_DEBUG` / `FOUNDATION_DEBUG` | `-O0` | `/Od` (`/Ob0`) | Kept (`-fno-omit-frame-pointer` / `/Oy-`) |
| `opt` | `NWB_OPTIMIZE` / `FOUNDATION_OPTIMIZE` | `-O2` | `/O2` (`/Ob1`) | Kept (`-fno-omit-frame-pointer` / `/Oy-`) |
| `fin` | `NWB_FINAL` / `FOUNDATION_FINAL` | `-O3` | `/O2` (`/Ob2`) | Omitted (`-fomit-frame-pointer` / `/Oy`) |
| `tooldbg` | `NWB_DEBUG` / `FOUNDATION_DEBUG` | `-O0` | `/Od` (`/Ob0`) | Kept (`-fno-omit-frame-pointer` / `/Oy-`) |

CMake defines the corresponding `NWB_*` and `FOUNDATION_*` configuration macros directly. Use `defined(NWB_DEBUG)`, `defined(NWB_OPTIMIZE)`, or `defined(NWB_FINAL)` for engine configuration-specific code (`FOUNDATION_*` for neutral `global/` code). First-party headers do not infer NWB modes from `DEBUG`, `_DEBUG`, `NDEBUG`, or `_NDEBUG`; external compiler/runtime uses of those spellings remain separate.

With the checked-in `Ninja Multi-Config` presets and repository launcher, pipeline tools and utilities build and execute as `fin` in `dbg`, `opt`, and `fin`. The `tooldbg` variant compiles everything (including pipeline tools, utilities, and vendored dependencies) with `dbg` options and is strictly executed for debugging pipeline or utility tools; never use `tooldbg` otherwise.

Use the exact lowercase configuration names `dbg`, `opt`, `fin`, and `tooldbg`. A single-config build tree defaults an omitted or empty `CMAKE_BUILD_TYPE` to `dbg` and rejects every other nonempty name, including `Debug`, `Release`, `OFF`, `0`, and case variants. Multi-config presets expose the same canonical names. Imported third-party libraries may map those names to their vendor `Debug`/`Release` artifacts; the project configuration names remain unchanged.

Configure trees are written below `__cmake/build/<configure-preset>/`. Runtime artifacts use these roots:

- Engine-only: `__exec/<platform>/<arch>/<config>/`
- Full: `__exec/<platform>/<arch>/full/<config>/`
- Testbed-only: `__exec/<platform>/<arch>/testbed/<config>/`
- Name-symbol: `__exec/<platform>/<arch>/namesym/<config>/`

Building `testbed` also cooks its required assets into the matching runtime `res` directory. The `full` and `namesym` presets enable `NWB_BUILD_COOLSTUFF_PROJECTS=ON` (disabled in `engine` and `testbed` variants), building catalog projects under `CoolStuff/` into isolated per-target runtime directories `__exec/<platform>/<arch>/<domain>/<config>/<target>/` with their runtime DLLs and cooked `res/` volumes.

Shader stages are authored in ADHD and collected in the generated shader list. Cooking assigns each stage its concrete asset type, such as `ComputeShader` or `PixelShader`. Runtime code uses typed references and loaders through the shared `IShader` entry-point and bytecode contract. See [the shader asset guide](impl/assets_shader/README.md) for all stage types, authored fields, and archive roles.

GPU payload packing preserves live numerical values and uses actual compiled sizes and shared CPU/shader contracts. See [GPU payload packing](docs/gpu_payload_packing.md) for the current compact layouts, recooking requirements, and verification procedures.

String pooling applies to C/C++ literals on every target through Clang's normal literal pooling; clang-cl also receives `/GF`. `NWB_OBFUSCATE_STRING_LITERALS=ON` is the default. The native C++ LLVM pass plugin (`nwb_string_literal_pass` via `-fpass-plugin`) pools and encodes eligible literals that survive optimization, then one decoder per executable or shared library restores their bytes before application static initialization. `constexpr StringView` declarations retain compile-time evaluation and direct pointer/length access, with no per-access decode checks or string allocations.

Obfuscation requires host LLVM development headers and CMake package files matching both C and C++ Clang versions. Configuration searches beside the compiler and on Windows under `__cmake/toolchains`. You can also set `-D LLVM_DIR=<path>`. A missing or mismatched package fails configuration. Set `-D NWB_OBFUSCATE_STRING_LITERALS=OFF` to retain ordinary pooling without encoding. Encoded records add startup work, headers, alignment, and writable memory; pooling savings depend on the workload. Decoded text remains readable in memory, and named arrays, identity-sensitive objects, optimized immediates, debug data, and name-symbol data are outside the transformation's coverage. See [the launcher guide](launcher/README.md#string-literal-pooling-and-obfuscation) for configuration examples and limitations.

## Write shared CPU and GPU code

Register `.adhd` files with `nwb_target_adhd_sources` in the owning target. The compiler generates C++ for host code and lowers GPU entry points to Slang. The [shader cooker](impl/assets_shader/README.md) builds the Vulkan payloads.

Use `cast<T>(value)` to convert a number and `bit_cast<T>(value)` to preserve an equal-sized bit pattern. For instance, the [BVH reader](impl/ecs_render/bvh/bvh_common.adhd) decodes a child index from a float lane. See the [worked example](docs/adhd_language_design.md#numeric-conversion-and-bit-patterns) and [CPU/GPU comparison](tests/unit/ecs_graphics/dispatch/gpu_numeric_parity_cases.adhd).

## Audio

`core/audio/` mixes mono and stereo float PCM to 48 kHz stereo. The same mixer runs offline or on a dedicated NWBLot processing thread. Miniaudio handles device I/O. [Switch or reopen outputs](docs/audio.md#output-devices-and-recovery) while retaining live playback state.

Start with the [audio tool](utilities/audio_tool/README.md) to create `.nwb` metadata for WAV, FLAC, Ogg Vorbis or Ogg Opus recordings. Preview a source or packed asset as a WAV, inspect its stereo waveform and check its levels. Add the `audio` subsystem to a scene to play ECS emitters.

- Author [events](docs/audio.md#audio-events) with clip variations and named parameters, [snapshots](docs/audio.md#mixer-snapshots) for bus fades and [adaptive music](docs/audio.md#adaptive-music) with synchronized layers, quantized transitions and streamed sections.
- Use [sample-accurate scheduling](docs/audio.md#sample-accurate-scheduling), [voice limits and virtualization](docs/audio.md#voice-management) and [streaming](docs/audio.md#stream-cooked-audio) to manage playback.
- Set `spatial = 1` on an emitter with a transform for [distance attenuation, panning and Doppler](docs/audio.md#spatial-playback). Add [reverb zones and occluders](docs/audio.md#acoustic-environments) to shape the acoustic environment.
- Route voices through buses and sends. Use the ADHD effects in `impl/audio/` or [write a project effect](docs/audio.md#write-a-project-effect). [Mixer and output diagnostics](docs/audio.md#profiling-and-diagnostics) expose bus levels, clipping, queue pressure and dropouts.

The [audio guide](docs/audio.md) covers runtime APIs, authoring, memory budgets and verification.

## Rendering portability

Graphics providers are selected at compile time. The `NWB_GRAPHICS_BACKEND` CMake cache setting defaults to `Vulkan`, which is the only implemented provider. `Metal` is reserved for a future provider and currently fails configuration. CMake publishes matching `NWB_GRAPHICS_BACKEND_VULKAN=1` and `NWB_GRAPHICS_BACKEND_METAL=0` definitions.

Graphics consumers and tests use neutral contracts from `core/graphics/rhi/` and the narrow headers under `core/graphics/backend_selection/`. `backend_selection.h` selects the full context; `backend_selection/backend.h` selects public device and resource definitions. Native Vulkan headers stay behind the provider and selection boundary. Graphics tests live under `tests/` and exercise public contracts after normal backend selection; provider-specific tests, private provider fixtures, and production test hooks are prohibited. Selection preserves concrete calls and resource layouts without adding runtime dispatch, per-resource storage, or allocations. See [Architecture](https://github.com/limztudio/NWBLot/wiki/Architecture) for ownership and include boundaries.

The Vulkan backend validates required device capabilities at startup. `VK_EXT_descriptor_buffer` is required by the renderer. Windows ARM64 disables native mesh shaders by default; eligible engine meshes use persistent indexed raster, while geometry paths without a compatible indexed archive stage use compute emulation. A qualified adapter can opt into native mesh shaders before graphics instance creation.

The runtime texture loader selects formats according to device support, including BC and ASTC-capable GPUs. `tex_conv` writes raw linear UASTC blocks to `.tex` and the format, dimension, resolution, and alpha layout to its same-basename `.nwb` pair. Texture cooking derives the checked mip layout from that metadata and packages the raw blocks. See [Renderer Feature Paths](https://github.com/limztudio/NWBLot/wiki/Renderer-Feature-Paths) and [Texture Conversion](https://github.com/limztudio/NWBLot/wiki/Texture-Conversion) for the current contracts.

## Physics

The physics subsystem splits across `impl/ecs_physics/simulation` (`nwb_physics`), `impl/ecs_physics/simulation/gpu` (`nwb_physics_gpu`), `impl/assets_physics`, and `impl/ecs_physics` (`nwb_ecs_physics`). `PhysicsWorld` owns rigid-body simulation, fracture (`fracture.adhd`), VHACD convex decomposition (`vhacd.adhd`), full-world binary snapshot save/restore (`snapshot.adhd`), and ray/shape/overlap/closest-point queries. `PhysicsSystem` synchronizes ECS components (`nwb_ecs_physics_components`), hierarchy/local transforms (`impl/ecs_scene`: `LocalTransformComponent`, `SceneParentComponent`, `SceneEntityNameComponent`, `SceneHierarchySystem`), body/contact/sensor/joint/character/vehicle/fluid/soft-body events, and `IGpuTaskGraphInstanceTransformPatchContributor` GPU transform patches, with `nwb_ecs_mesh_soft_body` (`SoftBodyMeshSystem`) updating soft-body render meshes.

The world configuration supports `auto`, `cpu_only`, and `gpu_preferred` backend modes. In `auto`, the dispatcher considers the configured awake-body threshold (`s_DefaultGpuBodyThreshold`) and can keep using the GPU below that threshold while resident bodies need no readback. GPU collision and step dispatch depend on admission and device readiness (`enableGpuCollision`, `gpuResidentMode`). A failed GPU path can retry on the CPU only when the step has not advanced and CPU state is synchronized. `impl/assets_physics` provides physics materials, up to 32-layer collision matrices, `CompoundHullAsset`, convex hulls, collision meshes, and heightfields. Testbed integrates `PhysicsSystem` and `SoftBodyMeshSystem`, physics unit tests live in `tests/unit/physics` (`nwb_physics_tests` and `nwb_physics_cook_tests` when `NWB_BUILD_PIPELINE` is enabled), and GPU stress validation runs via `nwb_physics_stress_smoke`.

Use `rayCastBatchDouble` and `shapeCastBatchDouble` on `PhysicsWorld`, `PhysicsSystem`, or a captured `PhysicsQuerySnapshot` for absolute coordinates. Each result corresponds to its input, including misses. Shape casts pair proxies and inputs up to the shorter span. Batches of 128 or more can use CPU workers when parallel execution is enabled and the world has no custom, triangle, or sub-shape filter callback. A query snapshot keeps its original poses and origin after the live world moves.

For an existing collider, pass its `ShapeId` to `rayCastShapeDouble`, `shapeCastClosestShapeDouble`, `overlapShapeByIdDouble`, or `testPointDouble`. A captured snapshot accepts handles that were live at capture time. On `PhysicsSystem`, closest and all-hit queries return entity IDs with the hits. Overlap queries return each matching entity once. Collector callbacks receive the underlying physics hits and can stop traversal by returning zero.

Physics handles belong to a world. Clearing a world invalidates its handles. When restoring a subsystem bundle, pass the destination world to `RestorePhysicsSubsystemsSnapshot(bytes, world, bundle)`. Full snapshots rebind subsystem references automatically.

The following `physics_world_config_component` fields control contacts. All four switches default to off. Enabling any of them selects the CPU solver. The values round-trip through cooked components and ECS snapshot restore.

| Asset field | Effect |
| --- | --- |
| `enable_split_impulse` | Corrects penetration separately from the normal velocity bias. |
| `enable_xpbd_contacts` | Enables extended position-based dynamics for contact constraints. |
| `contact_compliance` | Sets XPBD contact compliance. Zero is rigid. Higher nonnegative values allow more deformation. |
| `enable_static_static_sensor_events` | Reports overlaps between two static bodies when a sensor requests events. |
| `enable_kinematic_static_contacts` | Allows contacts between kinematic and static bodies and between two kinematic bodies. |

Vehicle wheel springs use `suspension_rest_length` as their unloaded length. The `suspension_max_travel` setting controls the cast range and bump stop. Changing travel alone leaves the spring force and compression-based camber and toe unchanged at the same wheel position within that range.

For standalone vehicle controllers, call `VehicleController.step` once before advancing the physics world with the same frame duration. The controller solves the loads on all wheels together, including wheels sharing a moving support. It accumulates suspension forces and torques for the world to integrate across its substeps. The ECS handles this sequence automatically.

Use `rod_chain` in a `physics_soft_body` or `soft_body_component` asset to connect a sequence of local points. The CPU solver models stretch, shear, bending, and twist. Use at least two points with adjacent squared distances of at least `1e-8`. The indices in `fixed_particles` start at zero. The following example pins the first end.

```text
physics_soft_body asset;
asset.particle_radius = 0.02;
asset.rod_chain = {
    "points": [[0, 2, 0], [0.5, 2, 0], [1, 2, 0]],
    "mass_per_node": 0.25,
    "stretch_shear_compliance": 0.00001,
    "bend_compliance": 0.001,
    "twist_compliance": 0.001,
    "fixed_particles": [0]
};
```

### Cooking collider geometry

Convert raw meshes and heightmaps with [`nwb_mesh`](utilities/nwb_mesh/README.md) before building assets. For example, this command writes a standalone collision mesh.

```sh
python -m launcher nwb-mesh --working-directory . -- raw/bridge.obj --output assets/bridge.nwb --yes
```

The physics cooker reads inline NWB data and `.nwb` files. Use `source_mesh` for render meshes or collision meshes, `source_tet_mesh` for tetrahedral soft bodies, and `source_heightmap` for heightfields. Relative source paths resolve from the owning file's directory. Absolute source paths are accepted as well. To import an FBX directly as a collision mesh, pass `--asset-type collision_mesh`.

### Testing physics in Testbed

The **Spawn** tab can add a vehicle or a controller to any scene. **Rod** creates a 13-particle chain pinned at one end. Use a `dbg` or `opt` build to see physics outlines. Spawning an item without a model turns on its outline automatically in these builds. With physics outlines and **Subsystems** enabled, select **SoftNorm** on the **Debug** tab to see the two transverse axes on each rod segment.

Select an actor in the viewport and open **Inspect** to control that character or drive that car. **Return to camera** releases its inputs. **Focus** orbits the selection. Chase and Orbit require a target.

The **Params** tab exposes the contact switches above. Enable **XPBD contacts** to set compliance between 0 and 0.001 in steps of 0.000001. The **Sim** tab reports the solver used for the current scene.

| Key | Action |
| --- | --- |
| Tab | Cycle between the camera and available character and vehicle controllers. |
| W, A, S, D | Move the active controller. Hold S while driving forward to brake, then reverse. |
| Space | Pause or resume in camera mode, jump as a character, or use the handbrake in a vehicle. |
| Period | Pause and advance one fixed step. |
| F, G | Shoot a projectile or trigger an explosion with [particles and camera shake](docs/particle_system_plan.md). |
| F1 | Toggle physics outlines in a debug-enabled build. |
| F5, F9 | Save or load one in-memory physics snapshot for the current scene. |
| R | Reset the current scene. |

Loading a snapshot restores simulation settings and control targets and removes tracked entities spawned since the save. Switching scenes, resetting, or deleting an entity from the saved scene clears the snapshot. A physics snapshot cannot recreate a deleted scene entity.

In the default Testbed scene the character moves as one dynamic rigid body. The [compound hull](CoolStuff/Testbed/assets/characters/female_collision.nwb) is cooked from the same mesh in its bind pose. The pieces move together and do not follow individual bones. In camera mode, press `Space` to pause, `R` to reset, and `.` to advance one physics step. Press `F` to launch a sphere toward the center of the view. In `opt` and `dbg`, press `F1` to inspect the collision shapes.

For a `compound_hull` built from triangles, `vhacd_voxel_resolution` sets the target cell count along the longest mesh dimension. The cooker accepts 8–256 and defaults to 64. It can reduce the resolution to fit the total grid limit. Finer grids help distinguish narrow gaps between nearby surfaces and increase cooking cost. Testbed uses 128 for the character.

## Macro and namespace ownership

Neutral `global/` utility, configuration, and diagnostic macros use `FOUNDATION_`, while engine-domain and shader feature macros use `NWB_`. Application-owned macro APIs use an application prefix, such as `TESTBED_`. External/compiler interoperability spellings and existing `g_*` shader resource aliases retain their current contracts. Utility types and functions retain their existing scopes.

Root `engine_namespace.h` owns the engine namespace wrappers. Engine domains reach them through their own umbrella headers. Testbed sets its generated namespace to `NWB::Testbed` in `CoolStuff/Testbed/CMakeLists.txt`; its classes and helpers belong there. The shared loader starts the project and scene selected by cooked assets. Projects include the engine APIs they use and receive engine namespace definitions transitively. See [Architecture](https://github.com/limztudio/NWBLot/wiki/Architecture#namespace-ownership) and [Project API](https://github.com/limztudio/NWBLot/wiki/Project-API#namespace-ownership) for the ownership boundaries.

Project-owned abstract interfaces retain the lowercase `interface` annotation supplied by `global/compile.h`, which expands portably to `struct` when an external SDK has not defined it. Their virtual methods retain the declared ownership, lifetime, and exception contracts.

## Source ownership

| Area | Responsibility |
| --- | --- |
| [Global](global) | Scalar types, portable utilities, shared data layouts and platform primitives |
| [Core](core) | Engine contracts and services. [Graphics](core/graphics) owns the selected backend, [GPU tasks](core/task/gpu) schedule work, and [telemetry](core/telemetry) reports frame execution. |
| [Asset formats](impl) | Each `assets_*` module owns its payload and runtime reader. Its `cook/` directory owns build-time metadata, conversions and volume entries. [Shared cook services](core/assets/cook) handle registries and dependencies. |
| [Graphics](impl/graphics) | Shared GPU math, bindless bindings and dispatch. [Mesh](impl/ecs_mesh/gpu) owns GPU geometry layouts and decoding. [Rendering](impl/ecs_render) owns passes, materials and optics. |
| [Projects](CoolStuff) | Catalog projects ([Testbed](CoolStuff/Testbed), [ProjectG](CoolStuff/ProjectG)) with project-specific scenes, logic, shaders, and subsystem registration. The [loader](loader) starts the selected project. |
| [Tests](tests/README.md) | Unit and integration cases, shared fixtures, capture workflows and benchmarks |

The ADHD compiler includes [`global/gpu_span.h`](global/gpu_span.h) for generated CPU/GPU launches. Native consumers include [resource handles](global/gpu/handles.h), [binding records](global/gpu/bindings.h), or the relevant [CPU execution module](global/gpu/cpu/) directly.

## Source and dependency registration

Write implementation code under `impl/` in ADHD. For external libraries used from ADHD, keep the typed declarations, native adapters and CMake target in `3rd_parties/<package>/adhd/`. CMake discovers each bridge through its local `CMakeLists.txt`. Only consumers link the binding. Libraries used exclusively from native code need no ADHD bridge. Follow the [package update policy](.helper/3rd_parties.md#12-adhd-bridges) when upgrading a dependency.

The [mesh converter](utilities/nwb_mesh/source) owns foreign format parsing. It uses the [UFBX binding](3rd_parties/ufbx/adhd/ufbx.adhd) and shares the [Basis image binding](3rd_parties/basis_universal/adhd/basis_image.adhd) with texture conversion. The [physics geometry reader](impl/assets_physics/cook/source_io.adhd) consumes converted NWB metadata.

`CMakePresets.json` defines supported build variants, and `configuration/UnityBuild.cmake` enables CMake Unity Build across the repository. Each target's nearest `CMakeLists.txt` owns its source list through `target_sources` (for C/C++ files) and `nwb_target_adhd_sources(<target> NAMESPACE "..." SOURCES ...)` (for `.adhd` files); add new source files there and use `python -m launcher build <target> --configure always` to refresh the build.

Third-party packages are vendored as flat top-level directories under `3rd_parties/`. Each package records its source and version in `nwb_update.txt`. See [Third-Party Packages](https://github.com/limztudio/NWBLot/wiki/Third-Party-Packages) before updating a dependency.

## Documentation

The [source guides](docs/README.md) group implementation details and test commands by task. The [wiki](https://github.com/limztudio/NWBLot/wiki) walks through the same systems from a running scene.

| Goal | Start here |
| --- | --- |
| Follow an object from its asset to a frame | [Testbed walkthrough](https://github.com/limztudio/NWBLot/wiki/Start-Here) and [asset pipeline](pipeline/readme.md) |
| Add a subsystem or a component | [Project API](https://github.com/limztudio/NWBLot/wiki/Project-API) and [runtime and ECS](https://github.com/limztudio/NWBLot/wiki/Runtime-and-ECS) |
| Change the UI or audio | [UI subsystem](impl/ecs_ui/README.md) and [audio guide](docs/audio.md) |
| Check a change | [Build and verification](https://github.com/limztudio/NWBLot/wiki/Build-and-Verification), [test layout](tests/README.md) and [coding standard](.helper/standard.md) |
