# Test layout

- `common/` holds shared test-only entry points, fixtures, and helpers. It is not a CTest suite.
- `unit/` holds deterministic C++ GTest subsystem targets (`nwb_global_tests`, `nwb_global_contract_boundary_tests`, `nwb_alloc_tests`, `nwb_audio_tests`, `nwb_math_tests`, `nwb_common_tests`, `nwb_common_initializer_tests`, `nwb_filesystem_tests`, `nwb_input_tests`, `nwb_telemetry_tests`, `nwb_frame_lifecycle_tests` on `WIN32`, `nwb_cpu_task_tests`, `nwb_gpu_task_tests`, `nwb_os_tests`, `nwb_graphics_*`, `nwb_ecs_tests`, `nwb_ecs_scene_tests`, `nwb_ecs_graphics_tests`, `nwb_ecs_model_tests`, `nwb_ecs_csg_tests`, `nwb_ecs_ui_tests`, `nwb_ui_tests`, `nwb_physics_tests`, `nwb_mesh_tests`, `nwb_metascript_tests`, plus `nwb_physics_cook_tests` and `nwb_mesh_cook_tests` when `NWB_BUILD_PIPELINE` is enabled), the filtered `nwb_os_x11_clipboard_isolated` CTest (`nwb_os_tests` under Xvfb on Linux), pure-Python unit helpers, and `tests/unit/CMakeLists.txt` build-configuration, stress-timing (`nwb_stress_timing_unit`), launcher, and string-literal-obfuscation checks.
- `integration/` holds tests that cross asset, tool, crash, server, or filesystem/process boundaries, alongside `nwb_ui_skin_publication_unit` (`tests/unit/ui_skin_publication_tests.py`), `nwb_adhd_gpu_hardware_unit`, and CLI/server integration CTests (`nwb_adhd_compiler_cli_integration`, `nwb_pipeline_cli_integration`, `nwb_terminal_cli_integration`, `nwb_font_builder_cli_integration`, `nwb_logserver_aborted_upload_integration`, `nwb_logserver_http_status_integration`).
  The `nwb_filesystem_discovery` test checks that a normal rebuild picks up added and removed engine and project filesystems. The `nwb_project_asset_gatherer_cli` test discovers two project filesystems and verifies listing, explicit selection, publication and rejected writes without any engine implementation. The matching missing-filesystem test checks that an empty registry stops gathering before input discovery.
  The `nwb_loader_missing_filesystem` project links only `nwb_loader` and verifies that a missing storage provider stops startup before graphics initialization.
- `smoke/` holds runtime and hardware validation, including the [audio playback probe](../docs/audio.md#verification) (`nwb_audio_device_smoke`), GPU-optional probes, `tests/smoke/ui_layer/`, `reflection_smoke.cmake`, `renderer_gather_benchmark.cmake` (opt-in `nwb_renderer_gather_benchmark` via `NWB_BUILD_RENDERER_GATHER_BENCHMARK`), `refraction_smoke.cmake`, `texture_smoke.cmake`, `software_raytracing_smokes.cmake`, `csg_shadow_capture.cmake`, `nwb_physics_stress_smoke`, `nwb_testbed_window_capture_smoke`, and `rgd_decode/`.
- `ab/` holds manually launched A/B measurement workflows. Each runnable workflow has a terminal `launch.py`; capture, timing, and result artifacts stay local under `.cozter/out/ab-results/`.
- `performance/` holds standalone opt-in benchmark and SIMD qualification workloads built behind explicit CMake options.
- `name_symbols/` defines the `nwb_namesym` sidecar capture target and `generate_name_symbols.py` generator in `name_symbols/CMakeLists.txt` when its prerequisites are available (sidecar capture tests run under `nwb_launcher_unit`).

CTest target names remain stable across this layout. Source-only CTest directories do not become launcher commands; add a terminal `launch.py` only for an independently runnable workflow. The current root-launcher A/B commands are `async-shadow-m4`, `frame-lagged-async-lighting`, `hardware-shadow-boundary`, and `renderer-baseline`.

Build test prerequisites from the repository root through the launcher, then use CTest to execute the selected suite. For example, on Windows ARM64:

```powershell
python -m launcher build nwb_global_tests --configure-preset windows-clang-arm64 --config dbg
ctest --preset windows-clang-arm64-dbg -R '^nwb_global_tests$' --output-on-failure
```

`python -m launcher build all --configure-preset windows-clang-arm64 --config dbg` builds the complete configured tree without launching applications (keeping pipeline and utility tools built as `fin`; reserve `tooldbg` strictly for debugging pipeline/utility tools and do not execute it otherwise). Change the configure preset and configuration for another platform or build variant. The full presets enable tests; with an engine or project preset, add `-D NWB_BUILD_TESTS=ON`. Build-specific options such as `--build-dir`, `--jobs`, and `-D KEY=VALUE` belong before any application separator; the build command accepts no application arguments. CTest execution remains a separate command.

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

Keep test sources focused on one domain within their suite. When a file grows to cover several domains, split its tests into named sources such as resource imports, command validation, presentation, or telemetry codecs, and register each source in the nearest `CMakeLists.txt`. Keep executable and suite names stable where possible, and name cases after their tested boundary. Remove unused fixtures and CMake registrations with their tests.

Keep all unit-test sources, fixtures, and test-only helpers under `tests/`, with helpers beside the tests that use them. Share unit/integration fixtures and helper modules as `.adhd` sources registered via `nwb_target_adhd_sources` (using `.h`/`.cpp` only for narrow C++/SDK interop shims and GTest/process entry points such as `tests/common/gtest_entry.cpp` and `tests/common/*_sdk.h`). Keep domain-specific helpers with their tests, and avoid collecting test bodies in shared modules or numbered source fragments. Graphics tests exercise existing public contracts after normal backend selection. Never add Vulkan-, Metal-, or other provider-specific tests, native SDK assertions, private provider fixtures, direct provider replay benchmarks, or production test hooks. Test harnesses may configure platform loaders and recognize native validation diagnostics needed to reject runtime warnings.
