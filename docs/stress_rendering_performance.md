# Stress rendering performance

This guide covers the rotating 20-body workload and the settings used to measure it on a selected host. The general benchmark uses a 60 FPS threshold. The animated CSG test with all effects uses a 120 FPS threshold. Both check the average rate of accepted native presentations.

## Workload and measurement

The workload is 1280x900, ten transparent and ten opaque high-detail bodies at full scale, rotating in a fixed bind pose. It includes the ground, colored GI enclosure, directional and point lights, opaque/transparent shadows, AVBOIT, reflection, refraction, caustics, and surfel GI. The transparent bodies use the fixture-owned `caustic_closed_body/model`: 41,504 triangles in five outward closed components selected from the original body. The opaque-family slots retain the original 51,652-triangle `body/model`. The forced opaque benchmark control uses the same closed model in its ten glass-family slots, with opaque material and no volume policy, so both arms retain matching geometry, transforms and skinning. The test asset-preparation step preserves the authored source and emits the closed variant into a separate generated project asset root; both model identities are cooked into the shared skinning runtime. Uniform glass IOR and absorption and explicit `ClosedNested` policy make the transparent bodies volume-caustic inputs. The bodies are not twenty independently changing skeletal poses. `--characters-per-class 10 --animate` selects this workload; five per class is a different comparison scene.

The `two_rows_v1` signature checks the two rows of ten, 0.72 spacing, 0.18 stagger, depths -0.55/+0.55, camera `(0, 2.7, -7.2)`, pitch 0.25 and vertical FOV approximately 1.0471976 radians. No resolution, body-count, material-effect, or light-count reduction is part of the performance profile. The closed transparent geometry is the scene fixture's volume-caustic model.

The harness excludes a five-second warmup and measures approximately thirty seconds with a steady clock. FPS is accepted native presentations divided by elapsed seconds. Each acquisition retains executable/runtime/helper hashes, requested and applied settings, route markers, raw logs, and results. Serialize runs, use fresh output directories, and do not change the executable or assets during acquisition.

`--timeout` bounds the whole process, including startup and preparation. It defaults to 90 seconds; explicit budgets must be finite, greater than 35 seconds and at most 300 seconds. Use `--timeout 180` for cold CSG acquisitions on both comparison arms. This budget does not extend the five-second warmup or thirty-second measurement window.

## Implementation and tradeoffs

The renderer reduces repeated high-detail geometry and optical work across rays and views while retaining GI and explicit fallback paths for unsupported or unresolved cases.

Eligible engine-owned shared mesh programs cache decoded object-space geometry and use an internal indexed vertex stage. Accepted source revisions and resource identities govern reuse; world transforms and projection remain current during rasterization. Current material selection requires a compatible indexed archive stage and either no CSG or the shared engine mesh program. Other supported geometry paths use compute emulation. Native mesh shaders are not enabled globally. Current GPU mesh roots also drive software scene-BVH leaf refit and internal-bound unions, preserving posed geometry coverage.

On the software route, eligible directional lights use one light-space view and point lights use six. Indexed rasterization captures opaque D32 depth and transparent crossings; compute shades and sorts transparent records once, then resolves receivers. Crossings retain instance and primitive identity, and per-instance integration preserves thickness and overlapping optical boundaries. The budget is sixteen events per texel, twenty bytes per event. Receiver-plane correction handles discrete map self-shadowing.

Invalid views, missing point faces, invalid events, unstable receivers, overflow, unsupported features, and lights outside the map budget retain software BVH traversal. Map resolve and fallback use separate kernels so successful map receivers avoid the traversal working set. Storage admission respects checked addressing, memory budget, and the device's storage-buffer descriptor range. Per-view culling retains uncertain draws.

`ReuseOneFrame` and `ReuseTwoFrames` retain depth, counts, shaded events, and GPU-fitted views together for one or two subsequent accepted frames. They skip upload/clear/fit/capture/shade while still shading current receivers and declaring current BVH/material fallback inputs (including CSG light-space captures reused across rigid transforms). The following accepted frame refreshes. Only world transforms may lag; changed geometry revisions, material bytes, light data, instance/boundary ordering, layout, resources, and invalid history force capture. Runtime geometry without an accepted content revision cannot reuse. Bind-pose world rotation preserves the accepted object-space revision, making this stress scene eligible after initialization.

The shadow feature owns pending and accepted capture tickets and pins their geometry/texture identities. Refresh invalidates old in-place contents before recording; complete recording and successful shadow packet/resource-state acceptance publish the replacement. Rejection, skipped frames, resize, and graph retries cannot extend stale history. Reuse omits the untouched draw-argument import instead of promising an unowned final-state export. Selected-backend regression coverage exercises accepted depth-state ownership through existing public contracts.

One- or two-frame capture reuse can delay moving shadows. Finite map resolution, fitted coverage, and reduced-tap blocker estimation (`CompactCross5` or `Center1`) can alter contact detail, penumbrae and edge leakage. Temporal-one transparent sampling uses one sample only after accepted filtered history; bootstrap/reset uses three. These are explicit quality estimates, not image-equivalence claims.

Caustics keep their hardware/software producers and temporal phases. Photon-grid divisor 2 reduces grid area to one quarter; divisor 4 to one sixteenth, preserving energy normalization while changing noise/detail/convergence. All five wavelet dilations remain; large dilations avoid unused shared-memory allocation. Surfel GI retains its shared cache/resolve and backend choice. RT-disabled camera reflection/refraction use screen-space paths and existing miss handling, so arbitrary off-screen transport is unavailable. SSR remains at 96 steps in the performance profile.

Header-first light-view lookup and shared FP32 shadow-resolve coefficients remain.

## Defaults and explicit profiles

Renderer settings remain conservative. Only the direct Stress application's base settings select the performance profile; other smoke scenes retain their defaults. Explicit smoke environment values override that base. The Python stress harness writes every quality control itself; note its CLI defaults select `quarter` for `--shadow-receiver-resolution` and `--surfel-gi-resolve-resolution`, whereas the renderer's own defaults are `Half`:

| Setting | Renderer default | Direct Stress base (`stress_test_runtime.adhd`) | Explicit performance CLI example |
| --- | --- | --- | --- |
| Software shadow backend | Automatic | Automatic; hardware route remains hardware | Automatic |
| Directional / point map size; budget | 512 / 256; 256 MiB | Unchanged | Unchanged |
| Shadow receiver resolution | Half | Quarter | Quarter (harness CLI default) |
| Surfel GI resolve resolution | Half | Quarter | Quarter (harness CLI default) |
| Software coverage | Reference | FittedVolume | FittedVolume |
| Blocker search | ReferenceGrid9 | Center1 | CompactCross5 |
| Capture cadence | EveryFrame | ReuseTwoFrames | ReuseOneFrame (software) / EveryFrame (hardware) |
| Transparent shadow sampling | ReferenceThree | TemporalOne after accepted history | TemporalOne after accepted history |
| Caustic photon-grid divisor | 1 | 2 with logical-device RayQuery; otherwise 4 | 2 (hardware) / 4 (software) |
| SSR iteration cap | 96 | 96 | 96 |

Production receives typed settings in the shadow, caustic and reflection domains. Environment parsing stays in smoke helpers. A reuse benchmark requires both the applied setting and an actual accepted reuse marker; unsupported routes cannot silently qualify that request.

## Build and reproduce

Use the configured Windows ARM64 Clang/Vulkan environment. Keep each executable and its matching cooked runtime together. Choose a fresh `$perfOutput` directory and run the following acquisitions serially without GPU validation or profiling enabled:

```powershell
$perfPython = 'python'
$perfBuild = '__cmake/build/windows-clang-arm64'
$perfRuntime = "$perfBuild/Testing/skinning_culling_benchmark_runtime/opt"
$perfExe = '__exec/windows/arm64/full/opt/stress_test_smoke.exe'
$perfOutput = '__artifacts/stress_rendering_reproduction'
& $perfPython -m launcher build nwb_stress_test_smoke nwb_caustic_sphere_smoke nwb_transparent_multi_smoke nwb_transparent_csg_smoke nwb_csg_shadow_smoke nwb_csg_caustic_smoke nwb_skinned_caustic_smoke nwb_gi_test_smoke nwb_ecs_graphics_tests nwb_gpu_task_tests --configure-preset windows-clang-arm64 --build-dir $perfBuild --config opt --jobs 8 --configure always
ctest --test-dir $perfBuild -C opt -j 1 -R '^(nwb_ecs_graphics_tests|nwb_gpu_task_tests|nwb_stress_presentation_timing_smoke|nwb_csg_shadow_.*_smoke|nwb_csg_caustic_capture_smoke)$' --output-on-failure
$perfCommon = @('--executable', $perfExe, '--working-directory', $perfRuntime, '--no-logserver',
    '--animate', '--characters-per-class', '10', '--software-shadow-backend', 'automatic',
    '--software-shadow-budget-mib', '256', '--software-shadow-directional-resolution', '512',
    '--software-shadow-point-resolution', '256', '--software-shadow-coverage', 'fitted_volume',
    '--software-shadow-blocker-search', 'compact_cross5', '--shadow-transparent-sampling', 'temporal_one',
    '--reflection-screen-steps', '96')
& $perfPython -B tests/smoke/stress_timing_smoke.py @perfCommon --caustic-photon-grid-divisor 2 --software-shadow-capture-cadence every_frame --minimum-fps 60 --output-directory "$perfOutput/hardware"
& $perfPython -B tests/smoke/stress_timing_smoke.py @perfCommon --application-arg=--disable-hardware-ray-tracing --caustic-photon-grid-divisor 4 --software-shadow-capture-cadence reuse_one_frame --minimum-fps 60 --output-directory "$perfOutput/software"
ctest --test-dir $perfBuild -C opt -j 1 -L software_raytracing --output-on-failure
```

`--minimum-fps 60` requires **strictly greater** count/time FPS; equality fails. Below-target acquisitions retain the complete result and raw evidence but return failure. Ten or fewer positive presentation intervals make the target inconclusive, which also returns failure. Without this option, successful acquisition only establishes valid measurement and workload/settings checks. The threshold rejects `--cpu-diagnostics` and `--reflection-diagnostics`; run those separately without a performance target.

True no-RT runs must record `Loader: hardware ray tracing disabled before device creation`, show software renderer dispatch, and reject hardware dispatch. This exercises the selected device policy on the capable adapter; tests do not assert native provider feature or descriptor-layout log tuples. Other renderer device requirements apply cleanly. See [software ray tracing qualification](../tests/smoke/software_raytracing.md).

For reference controls explicitly select reference coverage, nine-tap blockers, `EveryFrame`, `ReferenceThree`, photon divisor 1, `--shadow-receiver-resolution half`, and `--surfel-gi-resolve-resolution half` while keeping bodies, resolution and motion identical. Inspect actual moving/fixed-pose captures for overlapping thickness, contact gaps, self-shadow acne, point-face seams, diagonal blockers, temporal trails and caustic detail. The average-FPS gate does not remove those visual tradeoffs or establish performance for independently deforming characters.

## Animated CSG with all effects

Select `waist_bands` explicitly. It adds two moving box cutters to the 20 bodies. Confirm that the log reports 25 scene instances, 20 CSG receivers and 10 refractive targets. The renderer can log an empty lighting pass during startup. Check the subsequent populated caustic dispatch, GI resolve, CSG shadow and reflection and refraction routes before interpreting FPS.

Software CSG shadow fallback and caustic tracing each process at most 128 groups of 64 lanes per dispatch. That covers up to 8,192 fallback receivers or photons. Each dispatch uses the original indices. The split leaves sample counts, history and random seeds unchanged.

Build the executable and cooked assets together in `fin`. Run the following acquisitions separately, without Vulkan validation or profiling layers. The hardware run requires enabled inline queries plus hardware dispatch evidence for CSG shadows, caustics, surfel GI, reflection and refraction. The software run disables hardware tracing before device creation. Each uses the direct Stress settings for that backend. The reference profile uses the full photon grid.

```powershell
$stressBuild = '__cmake/build/windows-clang-arm64'
$stressArgs = @('--executable', '__exec/windows/arm64/full/fin/stress_test_smoke.exe',
    '--working-directory', "$stressBuild/Testing/skinning_culling_benchmark_runtime/fin",
    '--no-logserver', '--animate', '--characters-per-class', '10', '--csg-profile', 'waist_bands',
    '--reflection-screen-steps', '96', '--software-shadow-backend', 'automatic',
    '--timeout', '300', '--minimum-fps', '120')
$stressBase = @('--shadow-transparent-sampling', 'temporal_one', '--shadow-receiver-resolution', 'quarter',
    '--surfel-gi-resolve-resolution', 'quarter', '--software-shadow-coverage', 'fitted_volume',
    '--software-shadow-blocker-search', 'center1', '--software-shadow-capture-cadence', 'reuse_two_frames')
$stressReference = @('--shadow-transparent-sampling', 'reference_three', '--shadow-receiver-resolution', 'half',
    '--surfel-gi-resolve-resolution', 'half', '--software-shadow-coverage', 'reference',
    '--software-shadow-blocker-search', 'reference_grid9', '--software-shadow-capture-cadence', 'every_frame',
    '--caustic-photon-grid-divisor', '1')
$stressHardware = '--require-hardware-ray-tracing'
$stressSoftware = '--application-arg=--disable-hardware-ray-tracing'
python -B tests/smoke/stress_timing_smoke.py @stressArgs @stressBase $stressHardware --caustic-photon-grid-divisor 2 --output-directory '__artifacts/csg_stress_hw'
python -B tests/smoke/stress_timing_smoke.py @stressArgs @stressBase $stressSoftware --caustic-photon-grid-divisor 4 --output-directory '__artifacts/csg_stress_sw'
python -B tests/smoke/stress_timing_smoke.py @stressArgs @stressReference $stressHardware --output-directory '__artifacts/csg_reference_hw'
python -B tests/smoke/stress_timing_smoke.py @stressArgs @stressReference $stressSoftware --output-directory '__artifacts/csg_reference_sw'
```

### Shared ray traversal

Hardware CSG traversal uses the triangle facing reported by the inline query for winding. It reconstructs the normal for the selected boundary. A full positive ray interval conservatively encloses every crossing of one receiver. The resolver clips that interval to the requested search window when testing whether a cutter removes the receiver. When the enclosure is uncertain the query keeps the full positive half-line. A retained pose uses the original unbounded query in the transformed space.

The software BVH walk evaluates the root with conservative slab tests. For normal, finite reciprocals and safe distance ranges, it pads child intersections once per ray using the maximum absolute coordinates of the root. For each axis, the original slab error uses eight times the floating-point epsilon for the position term and another eight for the distance term. The padding uses 32 times epsilon to cover both terms and rounding in the reciprocal and fused multiply-add, plus an allowance for underflow. Parallel rays, invalid roots and unsafe ranges keep the original slab test. Projected triangle edges use SIMD, with an exact mantissa comparison for uncertain signs.

Closed crossings can serve successive optical probes even when the lower bound changes. Open surfaces require another traversal. A signed-distance-field cutter needs a new sampling grid when the search window changes, so only analytic intervals can serve the narrower optical boundary check. The refraction loop shares one traversal for entry, internal reflections, exit and background layers. Optical query and layer limits are unchanged.

### Results after sharing ray traversal

These measurements used the Windows ARM64 `fin` build on the Adreno X2-90 at 1280 × 900. Each run loaded the Vulkan driver with validation off. The harness verified the active hardware or software route, motion, 20 CSG receivers, lights, materials and effect settings against the previous measurements below. All four runs missed the 120 FPS target of 8.33 ms per frame.

| Profile | Backend | Photons per frame | Accepted presentations | Seconds | FPS | Mean frame time | Speedup over previous |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Direct Stress | Hardware | 32,768 | 65 | 30.027 | 2.165 | 461.95 ms | 1.80× |
| Direct Stress | Software | 8,192 | 305 | 30.055 | 10.148 | 98.54 ms | 2.40× |
| Renderer reference | Hardware | 131,072 | 45 | 30.199 | 1.490 | 671.10 ms | 1.99× |
| Renderer reference | Software | 131,072 | 60 | 30.220 | 1.985 | 503.66 ms | 3.51× |

The direct hardware run averaged 309 ms for reflection, 55 ms for refraction and 40 ms for caustics. The direct software run averaged 45 ms for surfel tracing, 19 ms for opaque shadow fallback and 19 ms for caustics. At reference quality, caustic tracing alone averaged 171 ms on hardware and 302 ms on software. GPU windows can overlap and include warmup. The table uses accepted presentations and elapsed time.

A separate capture of the moving scene showed dark speckling in the glass on hardware, also visible in the preceding hardware build. The isolated reflection, refraction, GI, shadow and caustic comparisons passed. Those checks do not establish full-frame image equivalence between hardware transport and the software backend's screen-space optics.

### Previous hardware and software measurements with the address table

On the Adreno X2-90, the Windows ARM64 `fin` build completed all four 1280 × 900 runs below with Vulkan validation off. Workload verification passed in each case. All four failed the 120 FPS threshold. The camera, body count, lights and moving cuts were held constant. The direct profiles use the application's existing backend-specific photon grids. The reference profiles use the same photon count and quality settings across backends. Software traversal uses screen-space reflection and refraction.

| Profile | Backend | Photons per frame | Accepted presentations | Seconds | FPS | Mean frame time |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Direct Stress | Hardware | 32,768 | 37 | 30.681 | 1.206 | 829.22 ms |
| Direct Stress | Software | 8,192 | 128 | 30.211 | 4.237 | 236.02 ms |
| Renderer reference | Hardware | 131,072 | 23 | 30.670 | 0.750 | 1,333.48 ms |
| Renderer reference | Software | 131,072 | 18 | 31.815 | 0.566 | 1,767.50 ms |

For the direct hardware run, the GPU averaged 522 ms in reflection, 152 ms in refraction and 102 ms in caustics. The direct software run averaged 96 ms in opaque shadow fallback, 80 ms in surfel tracing and 43 ms in caustics. GPU timing windows include warmup and may overlap.

The hardware crossing query clips the ray to the conservatively expanded bounds of its receiver. The winding calculation still needs crossings behind the closest hit, so the closest-hit distance cannot serve as the upper bound. If the enclosure cannot be certified, the query uses the full positive half-line. Caustic source tests share one traversal implementation for the forward tolerance interval and the reverse medium reconstruction ray.

For a diagnostic control with no cutters, switch to `--csg-profile none` and use `--software-shadow-capture-cadence every_frame` on hardware because the hardware shadow path does not use the CSG light-space cache. Before the final crossing and caustic changes these controls measured 66.40 FPS on hardware and 53.24 FPS on software. They do not qualify the CSG workload.

### Earlier software measurements

One Windows ARM64 `fin` run on the Qualcomm Adreno X2-90 at 1280 × 900 produced the following accepted presentation counts after warmup. The Vulkan device used software traversal with screen-space reflection and refraction. Both acquisitions passed workload validation and missed the 120 FPS target.

| Profile | Photons per frame | Presentations | Seconds | FPS | Mean frame time |
| --- | ---: | ---: | ---: | ---: | ---: |
| Direct Stress base | 8,192 | 103 | 30.062 | 3.426 | 291.86 ms |
| Renderer reference | 131,072 | 14 | 32.065 | 0.437 | 2,290.35 ms |

The two largest GPU costs at reference settings were opaque shadow fallback (1,463 ms) and caustic photons (1,077 ms). At the direct Stress settings these averaged 135 ms and 60 ms. Compute each pass mean by dividing its summed `total_ms` by its summed `published_windows` across the GPU timing file. The GPU profiler includes warmup data and work on overlapping queues. Use the presentation counts above for end-to-end performance.

For reflection hit counts, use an `opt` build with the matching `opt` cooked assets and replace `--minimum-fps 120` with `--reflection-diagnostics` in a separate run. The `fin` build disables these debug counters.

A separate reference acquisition recorded 713,093 screen-space reflection attempts, 557,316 returned samples and 531,216 hits meeting the confidence threshold. Screen-space samples can contribute at lower confidence too. The hardware optical query count stays at zero on this software route. A pass label alone cannot confirm that glass pixels actually traced rays.
