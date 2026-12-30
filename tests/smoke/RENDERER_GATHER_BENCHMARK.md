# Renderer CPU gathering benchmark

The optional fixture measures preparation and graph/render callback CPU work separately, with complete successful-frame and GPU-source coverage. It is intended for comparing CPU-only renderer changes. The six fixed scenes contain 64 objects and one opaque reflective backdrop:

| Workload | Objects |
| --- | --- |
| `opaque` | 64 opaque objects |
| `hybrid` | 32 opaque and 32 transparent objects |
| `shared` | 64 transparent objects sharing mesh and material identities |
| `unique` | 64 transparent objects with distinct mesh and material identities but identical geometry and material payloads |
| `overrides` | 64 transparent objects with distinct mutable tint overrides |
| `runtime` | 56 transparent objects and eight actual runtime mesh/skeleton owners held at distinct poses |

The runtime case verifies eight resolved runtime renderers and eight owners. It does not measure continuously animated deformation. All scenes use 960x720, fixed delta 0.016666667, sampling seed zero, hardware reflection budget 4096, optical query cap 16, and refraction enabled. Temporal/spatial reflection filtering, feedback, diagnostics and caustics are disabled. Missing hardware support or incomplete scene preparation fails acquisition.

## Build

```text
python -m launcher build nwb_renderer_gather_benchmark --configure-preset windows-clang-arm64 --config opt -D NWB_BUILD_RENDERER_GATHER_BENCHMARK=ON
```

Use `--config dbg` for a debug launcher build. The fixture is opt-in and no acquisition is registered in the default CTest run. The generator mirrors `tests/smoke/assets/` into `Testing/gather_benchmark_generated/<config>`, then adds the benchmark identities and materials that select the project-owned `gather_benchmark_glass` surface. The result is cooked alongside `impl/assets`. It validates templates and the exact generated file set, rejecting stale files before writing. `Testing/gather_benchmark_runtime/<config>` holds its separate cooked `res/` runtime (via shared `__asset_cache/`), keeping its generated material dispatch separate from ordinary smoke runtimes.

For this preset, the executable is `__exec/windows/arm64/full/opt/renderer_gather_benchmark.exe`; the private runtime is `__cmake/build/windows-clang-arm64/Testing/gather_benchmark_runtime/opt`. Generated input identity is recorded in the adjacent `gather_benchmark_generated/opt/generation_identity.json`.

## Check the inputs before a trial

Use [the runner](renderer_gather_benchmark.py) with `--plan-only` and the same two arms you intend to measure. Verify each executable, runtime directory and source manifest. The [workload contract](benchmark/gather_contract.py) fixes what the scene must contain. The [measurement code](benchmark/gather_measurement.py) checks the measured frames and the [comparison code](benchmark/gather_comparison.py) evaluates the paired results.

For a material cache investigation, compare `shared` and `unique` separately. They keep the same geometry and material payloads while changing identity reuse. Use `overrides` to isolate mutable tint variation. Keep the workload identical within an A/B pair.

## Measurement and comparison

Every launch completes 96 successful warm-up frames, exactly 256 measured frames, and 32 drain frames. CPU scopes must describe the same contiguous successful frames and publication indices. `graphics.prepare_resources` sums successful preparation callbacks; `graphics.render_passes` sums their render callbacks. The parent `graphics.render` includes both and their scheduling. Do not add nested scopes. Failed preparation has its own marker and invalidates the fixture result.

GPU durations are divided by actual completed range counts whose complete source spans lie inside the measured CPU window. `render.frame` needs at least 90% coverage of the measured CPU frames. Each required scope must match its completed range count within two ranges or 2%, whichever is greater. The fixture measures direct presentation, reflection classification, and hardware tracing. Transparent scenes also require depth warp, integration, refraction capture, and refraction resolve. An AVBOIT clear is valid only before the measured window. A separate compositor or reflection argument build, depth pyramid, temporal pass, or spatial pass invalidates the trial. Incomplete controlled shutdown retains available raw rows and deliberately omits the completion footer.

Freeze each independently built executable with its loader dependencies, authored runtime resources and physical source snapshots. A source manifest contains `revision` and a nonempty `files` mapping from snapshot paths to SHA256 strings. Verify that instrumentation, fixture, helpers and all changes outside the intended optimization are identical across arms; the runner requires identical authored volumes but cannot establish build provenance from a revision label alone. Source/build correctness and image/native qualification remain separate requirements.

```text
python -B tests/smoke/renderer_gather_benchmark.py --baseline-executable <baseline-exe> --baseline-runtime <baseline-runtime> --baseline-source-manifest <baseline-source.json> --candidate-executable <candidate-exe> --candidate-runtime <candidate-runtime> --candidate-source-manifest <candidate-source.json> --logserver-executable <shared-logserver-exe> --output-directory <new-directory> --workload shared --mode timing
```

Each workload uses eight balanced AB/BA blocks, 16 independent launches, by default. Source, binary, loader, interpreter, helper and authored-resource identities are verified around every trial. Only canonical contiguous runtime pipeline-cache volumes may change. Explicit nonempty Vulkan layer overrides are rejected. Build, cook, GPU validation, capture and other acquisitions must not overlap timing.

The primary useful-reduction gate is `max(0.02 ms, 3% of baseline graphics.render)`. Whole-frame CPU time has a separate non-regression tolerance. GPU frame, opaque, shadow, lighting, composite and present controls require equivalence before a CPU benefit can be attributed to the change. Intervals are per workload, with no pooled six-workload confidence claim. Keep every failed, unfavorable and incomplete attempt; do not selectively extend a campaign. `--plan-only` validates identities and writes the plan without launching; a later acquisition needs a new output directory.

## Memory observations

Capture schema 3 measures the scratch owners for material gathering (`gatherDraws`), transparent preparation (`prepareTransparentMaterialPassesImpl`), graph construction (`buildDeferredLightingTaskGraph`), and task-graph telemetry (`impl/ecs_render/task_graph`). Only the transparent preparation owner may be absent in the opaque workload. Each owner must report a warm-up baseline and all 256 measured publications when required.

Use another output directory with `--mode memory`. This enables per-owner allocation/reallocation/deallocation counters, used/reserved bytes and cumulative high-water individual-arena peaks. Counter deltas start at the end-of-warm-up baseline. An unavailable optional owner reports null values. Each owner peak is the highest recorded usage of one arena. Sharded arena counters contribute to the peak when sampled, so short spikes can go unrecorded. Memory instrumentation changes the workload, so its CPU/GPU timings must never be pooled with a timing campaign or presented as a measured CPU gain.
