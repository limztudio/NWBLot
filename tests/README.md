# Test layout

- [Common](common/) holds shared fixtures, native test entry points and SDK adapters. Timing probes live in [common/timing](common/timing/) and reusable scene fixtures in [common/scenes](common/scenes/).
- [Unit](unit/) groups C++ and ADHD GTest targets and Python checks by subsystem. Each directory owns its CTest registrations. [Configuration](unit/configuration/) covers build settings and the string literal compiler pass. [Launcher](unit/launcher/) covers discovery, builds, solution generation, pipelines and process handling. [Smoke fixture tests](unit/smoke/) exercise timing, capture, and scene helpers independently of a display.
  - [GPU dispatch](unit/ecs_graphics/dispatch/) groups kernel tests with their runtime and shader fixtures. Files named `gpu_*.adhd` emit Slang. Each test that loads a compiled shader uses its own module name. The hardware report fingerprints the directory’s ADHD sources and native headers.
  - [GPU report validation](unit/ecs_graphics/test_adhd_gpu_hardware.py) runs as `nwb_adhd_gpu_hardware_unit`. [UI skin publication](unit/ui/test_skin_publication.py) runs as `nwb_ui_skin_publication_unit`.
- [Integration](integration/) covers assets, command-line tools, crash handling, servers, filesystems and processes. The [compiler CLI](integration/adhd_compiler_cli_tests.py) schedules [compiler cases](integration/adhd/). The [pipeline CLI](integration/pipeline_cli_tests.py) runs [build, dependency and packaging cases](integration/asset_pipeline/).
  The [audio tests](../docs/audio.md#verification) cover clip and component payloads in `nwb_assets_audio_tests` and exercise WAV import, cache invalidation and offline playback from a packed scene in `nwb_audio_pipeline_integration`.
  The `nwb_filesystem_discovery` test checks that a normal rebuild picks up added and removed engine and project filesystems. The `nwb_project_asset_gatherer_cli` test discovers two project filesystems and verifies listing, explicit selection, publication and rejected writes without any engine implementation. The matching missing-filesystem test checks that an empty registry stops gathering before input discovery.
  The `nwb_loader_missing_filesystem` project links only `nwb_loader` and verifies that a missing storage provider stops startup before graphics initialization.
- [Smoke](smoke/) runs applications and validates runtime behavior on real hardware. Commands and CMake registrations live beside the suite directories. [Capture](smoke/capture/) owns window and process handling, framebuffer validation and reports. [Benchmark](smoke/benchmark/) owns measurement, source identity and comparison helpers. Feature directories such as [reflection](smoke/reflection/) and [refraction](smoke/refraction/) pair their scenes with their analysis code. See the [audio playback probe](../docs/audio.md#verification) and the [optional renderer gather benchmark](smoke/RENDERER_GATHER_BENCHMARK.md).
- [A/B](ab/) holds manually launched measurements. Each workflow has a terminal `launch.py` and uses the [shared runner](ab/ab_runner.py). Capture, timing and result artifacts stay local under `.cozter/out/ab-results/`.
- `performance/` holds standalone opt-in benchmark and SIMD qualification workloads built behind explicit CMake options.
- `name_symbols/` defines the `nwb_namesym` sidecar capture target and `generate_name_symbols.py` generator in `name_symbols/CMakeLists.txt` when its prerequisites are available. The [sidecar capture checks](unit/name_symbols/test_capture.py) run as `nwb_name_symbol_capture_unit`.

CTest target names remain stable across this layout. Source-only CTest directories do not become launcher commands; add a terminal `launch.py` only for an independently runnable workflow. The current root-launcher A/B commands are `async-shadow-m4`, `frame-lagged-async-lighting`, `hardware-shadow-boundary`, and `renderer-baseline`.

Build test prerequisites from the repository root through the launcher, then use CTest to execute the selected suite. For example, on Windows ARM64:

```powershell
python -m launcher build nwb_global_tests --configure-preset windows-clang-arm64 --config dbg
ctest --preset windows-clang-arm64-dbg -R '^nwb_global_tests$' --output-on-failure
```

## Run the configured suites

For a full build with Testbed enabled, prepare the window capture assets explicitly. The [Testbed capture](smoke/CMakeLists.txt) opens `Testing/testbed_runtime/<config>/res` in the build tree. The normal Testbed runtime directory serves a different launch.

```sh
python3 -m launcher build all nwb_testbed_smoke_assets --arch x64 --config dbg
ctest --preset linux-clang-dbg --output-on-failure
```

On Windows use `python`, the target architecture and its matching [test preset](../CMakePresets.json). For a focused capture, build `testbed`, `nwb_testbed_smoke_assets` and `nwb_logserver`, then select `^nwb_testbed_window_capture_smoke$` with `ctest -R`. Reserve `tooldbg` for debugging pipeline and utility tools.

## Measure CPU physics

Build the opt-in [physics benchmark](performance/physics/benchmark.adhd) in `fin`. On Linux x64 with a configured full build, run all scenarios or pass one name to isolate a workload.

```sh
cmake --build __cmake/build/linux-clang-x64 --config fin --target nwb_physics_benchmark
__exec/linux/x64/full/fin/physics_benchmark
__exec/linux/x64/full/fin/physics_benchmark stacks
__exec/linux/x64/full/fin/physics_benchmark parallelFree 512
```

For nonempty cases, an optional second argument sets the body count. Use 1 to 1,024 for spheres and boxes on the floor, and 1 to 8,192 for the other scenes. Query batches have one input per body. The `rays` and `sweeps` cases travel straight down. The `obliqueRays` and `obliqueSweeps` cases cross all three axes. The `closest` case asks for the nearest sphere within 3.05 units of each ray origin, and `overlap` queries small boxes in the plane of the sphere centers. Each batch misses every fourth sphere. Pair a worker case such as `parallelFree` with `free` at the same count to compare scheduling costs.

Each JSON line reports the median nanoseconds per iteration over nine samples after 24 warm-up iterations. Simulation runs at 60 Hz with four substeps. The `wake` case includes waking and returning every island to sleep before each step and checks the order of both sets of notifications. The `field` and `fluid` cases keep a jointed chain asleep while a nearby wind or water volume queries its colliders. The `immersed` case tracks active bodies that remain underwater without repeated entry or exit events. The `river` case measures preparing a 4,096-segment river with the active bodies outside its bounds.

The `swimmers` and `crosswind` cases measure one batch of controller environment queries. The count selects the number of characters or vehicles. Characters sample a 128 × 128 wave grid with every fourth character above the surface. Vehicles sample a 32 × 8 × 32 wind field. These cases check immersion and wind results without advancing the world.

The `falling` case applies gravity and linear damping to bodies in free flight. It exercises changing velocity across substeps.

The `split` case requires at least two bodies. It disables the middle joint in a chain, runs a collision-only step, then enables the joint and runs a second collision-only step. It checks that the island count changes from two to one.

The `coupling` case advances a two-link articulation with one off-center rigid-body constraint. The count selects the number of awake bodies in the world. Only the first body is attached, so varying the count isolates the effect of unrelated bodies on the constraint solver. The checksum includes the joint state and link pose.

The `blockBoxes` case solves the normal impulses on each box face as a block. The `sliding` case uses per-point friction and sets a new lateral velocity before each step, alternating directions to keep the boxes on the floor. Its time includes the velocity updates.

The `moving` case moves a grid of kinematic colliders back and forth by 0.75 units. Each iteration includes the pose updates and a collision-only step. The `sensorFirst` and `sensorLast` cases move one sensor across every rigid body and back. Each iteration measures two collision-only steps and checks all entry and exit notifications. The cases differ in whether the sensor is created before or after the other colliders.

The `ignoreFirst` and `ignoreLast` cases exclude one shared collider from every other body, look up each pair in reverse order, remove the exclusions and run a collision-only step. The shared collider is created first or last to exercise both index orders.

The `bullets` case sweeps through empty space. The `impacts` case places each sphere above a thin slab and launches it toward the slab at 240 units per second. Each timed step includes the pose and velocity resets. The final check requires a time of impact on the near side of the slab for every sphere.

The parallel cases allow the shared CPU scheduler to distribute work. Scene construction, validation and checksums run outside the timed loop. Compare matching names and checksums with the same build settings, worker configuration and system load. Simulation checksums cover the final world snapshot payload, including contact and island ordering. The separate `motionChecksum` covers positions, rotations and velocities in body creation order. Query checksums cover the ordered hit shapes after checking the hit and miss pattern. Casts and nearest-point queries also include fractions or distances, points and normals.

## Interpret a smoke result

The [shared smoke runner](smoke/capture/outcome.py) reports an unmet prerequisite as `SmokePrerequisiteError` and returns 77. A validation failure raises `SmokeTestError`. Check the skip reason before counting coverage. A test that needs a dedicated compute queue can skip on a device that successfully renders using its graphics queue.

Registered captures that request GPU validation enable it outside `fin` (`dbg`, `opt`, and `tooldbg` where registered), and disable that request in `fin`.
The `fin` loader rejects `--gpudbg` before graphics initialization. Wrappers such as `tests/smoke/ui_layer/`,
`csg_shadow_smoke.py`, `csg_caustic_smoke.py`, `csg_gi_smoke.py`, `caustic_optical_smoke.py`,
`avboit_depth_warp_probe_smoke.py`, `physics_stress_smoke.py`, and most `tests/ab/` launchers default validation on
(select `--no-gpu-validation` when using a `fin` executable), whereas `window_capture_smoke.py`,
`csg_gi_temporal_smoke.py`, `tests/ab/hardware_shadow_boundary/launch.py`, and `tests/ab/*/run.py` default it off
(request `--gpu-validation` with a `dbg` or `opt` executable when needed) and `reflection_*_smoke.py` /
`refraction_*_smoke.py` leave it off unless `--application-arg=--gpudbg` is passed. Validation cannot be enabled by
capturing an already-running `--window-handle`.

Unit tests cover concrete boundaries and regressions: invalid or unsupported input, exact bounds, overflow, empty or degenerate data, aliasing, stale generations, ownership, cancellation, reentry, concurrency, ordering, and failure recovery. Remove routine defaults, getters/setters, argument forwarding, name mappings, successful round trips, and source-text wiring checks. In mixed cases, keep the boundary and the setup or successful control needed to prove it. This scope also applies to Python parser tests. Actual CLI and runtime workflows remain in integration/smoke coverage; standalone benchmark executables remain explicit performance workloads under `tests/performance/` and `tests/smoke/`.

## Place new tests

Keep test sources focused on one domain within their suite. When a file grows to cover several domains, split its tests into named sources such as resource imports, command validation, presentation, or telemetry codecs, and register each source in the nearest `CMakeLists.txt`. Keep executable and suite names stable where possible, and name cases after their tested boundary. Remove unused fixtures and CMake registrations with their tests.

Keep all unit-test sources, fixtures, and test-only helpers under `tests/`, with helpers beside the tests that use them. Share unit/integration fixtures and helper modules as `.adhd` sources registered via `nwb_target_adhd_sources` (using `.h`/`.cpp` only for narrow C++/SDK interop shims and GTest/process entry points such as `tests/common/gtest_entry.cpp` and `tests/common/*_sdk.h`). Keep domain-specific helpers with their tests, and avoid collecting test bodies in shared modules or numbered source fragments. Graphics tests exercise existing public contracts after normal backend selection. Never add Vulkan-, Metal-, or other provider-specific tests, native SDK assertions, private provider fixtures, direct provider replay benchmarks, or production test hooks. Test harnesses may configure platform loaders and recognize native validation diagnostics needed to reject runtime warnings.
