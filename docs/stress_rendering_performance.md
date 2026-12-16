# Stress rendering performance

This guide covers the rotating 20-body workload and the settings used to measure it on a selected host. The general benchmark uses a 60 FPS threshold. The animated CSG test with all effects uses a 120 FPS threshold. Both check the average rate of accepted native presentations.

## Workload and measurement

The workload is 1280x900, ten transparent and ten opaque high-detail bodies at full scale, rotating in a fixed bind pose. It includes the ground, colored GI enclosure, directional and point lights, opaque/transparent shadows, AVBOIT, reflection, refraction, caustics, and surfel GI. The transparent bodies use the fixture-owned `caustic_closed_body/model`: 41,504 triangles in five outward closed components selected from the original body. The opaque-family slots retain the original 51,652-triangle `body/model`. The forced opaque benchmark control uses the same closed model in its ten glass-family slots, with opaque material and no volume policy, so both arms retain matching geometry, transforms and skinning. The test asset-preparation step preserves the authored source and emits the closed variant into a separate generated project asset root; both model identities are cooked into the shared skinning runtime. Uniform glass IOR and absorption and explicit `ClosedNested` policy make the transparent bodies volume-caustic inputs. The bodies are not twenty independently changing skeletal poses. `--characters-per-class 10 --animate` selects this workload; five per class is a different comparison scene.

The `two_rows_v1` signature checks the two rows of ten, 0.72 spacing, 0.18 stagger, depths -0.55/+0.55, camera `(0, 2.7, -7.2)`, pitch 0.25 and vertical FOV approximately 1.0471976 radians. No resolution, body-count, material-effect, or light-count reduction is part of the performance profile. The closed transparent geometry is the scene fixture's volume-caustic model.

The harness excludes a five-second warmup and measures approximately thirty seconds with a steady clock. FPS is accepted native presentations divided by elapsed seconds. Each acquisition retains executable/runtime/helper hashes, requested and applied settings, route markers, raw logs, and results. Serialize runs, use fresh output directories, and do not change the executable or assets during acquisition.

`--timeout` bounds the whole process, including startup and preparation. It defaults to 90 seconds; explicit budgets must be finite, greater than 35 seconds and at most 300 seconds. Use `--timeout 180` for cold CSG acquisitions on both comparison arms. This budget does not extend the five-second warmup or thirty-second measurement window.

## Implementation and tradeoffs

The renderer reduces repeated high-detail geometry and optical work across rays and views while retaining GI and explicit fallback paths for unsupported or unresolved cases.

Eligible engine-owned shared mesh programs cache decoded object-space geometry and use an internal indexed vertex stage. Accepted source revisions and resource identities govern reuse; world transforms and projection remain current during rasterization. Current indexed-vertex material selection requires the shared engine mesh program (`SharedMeshPipeline` on the default variant) and a compatible `MeshObjectVertexPipeline` vertex archive stage; CSG is supported on this path, whereas shared compute emulation excludes CSG. Other supported geometry paths use compute emulation. Native mesh shaders default to disabled on Windows ARM64 (and under WOW64 on ARM64, as well as on CPU Vulkan devices) while remaining enabled by default on other platforms. Current GPU mesh roots also drive software scene-BVH leaf refit and internal-bound unions, preserving posed geometry coverage.

On the software route, eligible directional lights use one light-space view and point lights use six. Indexed rasterization captures opaque D32 depth and transparent crossings; compute shades and sorts transparent records once, then resolves receivers. Crossings retain instance and primitive identity, and per-instance integration preserves thickness and overlapping optical boundaries. The budget is sixteen events per texel, twenty bytes per event. Receiver-plane correction handles discrete map self-shadowing.

Invalid views, missing point faces, invalid events, unstable receivers, overflow, unsupported features, and lights outside the map budget retain software BVH traversal. Map resolve and fallback use separate kernels so successful map receivers avoid the traversal working set. Storage admission respects checked addressing, memory budget, and the device's storage-buffer descriptor range. Per-view culling retains uncertain draws.

`ReuseOneFrame` and `ReuseTwoFrames` retain depth, counts, shaded events, and GPU-fitted views together for one or two subsequent accepted frames. They skip upload/clear/fit/capture/shade while still shading current receivers and declaring current BVH/material fallback inputs (including CSG light-space captures reused across rigid transforms). The following accepted frame refreshes. Only world transforms may lag; changed geometry revisions, material bytes, light data, instance/boundary ordering, layout, resources, and invalid history force capture. Runtime geometry without an accepted content revision cannot reuse. Bind-pose world rotation preserves the accepted object-space revision, making this stress scene eligible after initialization.

The shadow feature owns pending and accepted capture tickets and pins their geometry/texture identities. Refresh invalidates old in-place contents before recording; complete recording and successful shadow packet/resource-state acceptance publish the replacement. Rejection, skipped frames, resize, and graph retries cannot extend stale history. Reuse omits the untouched draw-argument import instead of promising an unowned final-state export. Selected-backend regression coverage exercises accepted depth-state ownership through existing public contracts.

One- or two-frame capture reuse can delay moving shadows. Finite map resolution, fitted coverage, and reduced-tap blocker estimation (`CompactCross5` or `Center1`) can alter contact detail, penumbrae and edge leakage. Temporal-one transparent sampling uses one sample only after accepted filtered history; bootstrap/reset uses three. These are explicit quality estimates, not image-equivalence claims.

Caustics use their hardware/software producers and temporal phases. Photon-grid divisor 2 reduces grid area to one quarter; divisor 4 to one sixteenth, preserving energy normalization while changing noise/detail/convergence. Five wavelet dilations execute, with large dilations avoiding unused shared-memory allocation. Surfel GI uses its shared cache/resolve and backend choice. RT-disabled camera reflection/refraction use screen-space paths and existing miss handling, so arbitrary off-screen transport is unavailable. SSR defaults to 96 steps in the performance profile.

Each light-space culling workgroup processes a single caster in one view. Lanes can read different meshlets while sharing the same mesh buffers. The draw offsets still cover every chunk of each point-light face. Directional views draw the full caster once. Shadow receivers use stored world positions and their quantization bounds, with radial reconstruction for visible cut caps. This avoids self-shadow stripes from inverse projection at large far-to-near ratios.

When hardware shadows and CSG are both active, hardware rays handle ordinary casters. The light-space maps contain only CSG casters. This prevents the two paths from applying the same glass absorption twice.

Software shadow fallback tests ordinary geometry against the scene BVH. Where a cut can change the answer, it checks the active receivers using the streaming CSG solver. Unresolved cases go to the full solver. During shadow map reuse, receiver intersections use the transforms saved with that map, including uncut rays against moving receivers.

Large CSG interval clears use a direct byte fill when all bytes of the clear pattern are the same. This avoids reading back from mapped staging memory as each span doubles. Other clear patterns retain the repeating-copy path.

The ray-tracing and reflection pipeline caches prefer 32-lane compute waves when the device supports this width and stage. Explicit shader wave sizes take precedence. The shader optimizer preserves nonuniform descriptor access through access-chain combination and member loads. Rays in a single wave can select different meshes.

### Hardware reflection and refraction

The GPU distributes short ray queues across more workgroups. With up to
256 reflection rays or 128 refraction continuation rays, each group gets
one ray. Longer queues use contiguous ranges of nearly equal size until
all 64 lanes are busy. Dense dispatches then use the usual full groups
with a partial final group. A queue of zero rays produces no work.
The group count grows monotonically so parallel queue writers can publish
the final count with an atomic maximum.

The renderer records the hardware reflection stages in one task. The
hardware CSG refraction task includes classification, fast tracing,
streaming, shading, screen fallback and deferred tracing. Barriers between
dispatches publish counters, indirect arguments and results. On a
single queue, the shared optical bounds follow the G-buffer and feed
the GI dependency chain. Dedicated compute queues retain their existing
scheduling.

When the GPU finalizes valid world bounds for 4–32 CSG receivers, it
also builds a mask of possible receivers in each X and Z interval. The
masks occupy the spare fourth components of the two bounds vectors. A
point query intersects the masks before running the original bounds and
intersection tests in receiver order. Padded intervals cover floating-point
roundoff. Larger tolerances, unindexed scenes and invalid data use the
full search.

## Defaults and explicit profiles

The direct Stress scene uses the same performance settings during interactive play and measurement. The shared renderer defaults stay unchanged. Explicit smoke environment values override the corresponding base settings. The timing harness supplies explicit map, receiver, photon grid and screen trace settings. Its CLI defaults select `quarter` for `--shadow-receiver-resolution` and `--surfel-gi-resolve-resolution`. Both renderer defaults are `Half`.

| Setting | Renderer default | Direct Stress base (`stress_test_runtime.adhd`) | Explicit performance CLI example |
| --- | --- | --- | --- |
| Software shadow backend | Automatic | Automatic; hardware route remains hardware | Automatic |
| Directional / point map size; budget | 512 / 256; 256 MiB | Unchanged | Unchanged |
| Shadow receiver resolution | Half | Quarter | Quarter (harness CLI default) |
| Surfel GI resolve resolution | Half | Quarter | Quarter (harness CLI default) |
| Surfel GI ray ceiling per update | 64 | 16 | Inherited from scene |
| Surfel GI trace interval | Every frame | Every third frame | Inherited from scene |
| Software coverage | Reference | FittedVolume | FittedVolume |
| Blocker search | ReferenceGrid9 | Center1 | CompactCross5 |
| Capture cadence | EveryFrame | ReuseTwoFrames | ReuseOneFrame (software) / EveryFrame (hardware) |
| Transparent shadow sampling | ReferenceThree | TemporalOne after accepted history | TemporalOne after accepted history |
| Caustic photon-grid divisor | 1 | 2 with logical-device RayQuery; otherwise 4 | 2 (hardware) / 4 (software) |
| SSR iteration cap | 96 | 96 | 96 |
| Minimum hybrid reflection weight for hardware fallback | 0 | 0.20 | Inherited from scene |
| Optical queries per reflection path | 16 | 8 | Inherited from scene |

GI seeds the whole surfel pool on the first update. Subsequent trace batches rotate through quarters of the pool, so a steady-state surfel is revisited every 12 frames in Stress. The trace index advances per batch to cover all four quarters even with an even frame interval. The cache and GI resolve still run every frame. Mature surfels retain the 12-ray guided budget. Lower initial sampling and less frequent tracing can delay the response to changes in indirect lighting.

Hybrid reflections keep the screen-space path and the environment fallback. The hardware route spends ray queries on unresolved reflections with a maximum color-channel weight of at least 0.20. Weaker reflections can miss off-screen detail, and paths through many glass layers can reach the optical limit earlier. These GI and reflection settings belong to the direct Stress scene. The separate continuous benchmark projects retain their original ray budgets.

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

When passed `--application-arg=--disable-hardware-ray-tracing`, the harness verifies the loader policy and software shadow, caustic and GI dispatches. It requires both screen-space optical resolves before the first interval and rejects a later switch to hardware. The result records the active paths under `software_ray_tracing`. With `--require-hardware-ray-tracing`, it records them under `hardware_ray_tracing`. See [software ray tracing qualification](../tests/smoke/software_raytracing.md).

For reference controls explicitly select reference coverage, nine-tap blockers, `EveryFrame`, `ReferenceThree`, photon divisor 1, `--shadow-receiver-resolution half`, and `--surfel-gi-resolve-resolution half` while keeping bodies, resolution and motion identical. Inspect actual moving/fixed-pose captures for overlapping thickness, contact gaps, self-shadow acne, point-face seams, diagonal blockers, temporal trails and caustic detail. The average-FPS gate does not remove those visual tradeoffs or establish performance for independently deforming characters.

## Animated CSG with all effects

The standard 20-body Stress scene and the timing harness select `waist_bands` by default. It adds two moving box cutters to the 20 bodies. Confirm that the log reports 25 scene instances, 20 CSG receivers and 10 refractive targets. The renderer can log an empty lighting pass during startup. Check the subsequent populated caustic dispatch, GI resolve, CSG shadow and reflection and refraction routes before interpreting FPS.

Software shadow fallback compacts unresolved pixels into an indirect queue. Software CSG caustic tracing caps each direct batch at 128 groups of 64 lanes, preserving photon indices across batches.

Build the executable and cooked assets together in `fin`. Run the following acquisitions separately, without Vulkan validation or profiling layers. The hardware run requires enabled inline queries plus hardware dispatch evidence for CSG shadows, caustics, surfel GI, reflection and refraction. The software run disables hardware tracing before device creation. Each uses the direct Stress settings for that backend. The reference commands use the full photon grid and higher map and resolve quality. Both profiles inherit the direct Stress GI trace interval and reflection budgets.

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

### Linux x64 measurement with soft shadows

The Stress scene uses the same light radii as the soft-shadow test. The directional light has an angular radius of 0.03 radians and the point light has a radius of 0.15 world units. The workload check reads both values from the scene and rejects missing, nonfinite or mismatched radii. Check `render.shadow_combined_temporal` and `render.shadow_transparent_resolve` in the GPU timing data. The `SurfelGiQualitySmoke` and `ReflectionQualitySmoke` records in `runtime.log` report the ray budgets.

Build once and run each route separately from the repository root. These commands use the direct Stress profile and a new output directory on each invocation. Use the default driver settings and disable the Vulkan validation layer and profiling tools.

```bash
python3 -m launcher build nwb_stress_test_smoke --config fin --jobs 6
mkdir -p __artifacts
out=$(mktemp -d __artifacts/stress-fin.XXXXXXXX)
export VK_LOADER_LAYERS_DISABLE=VK_LAYER_KHRONOS_validation
stress=(
    python3 -B tests/smoke/stress_timing_smoke.py
    --executable __exec/linux/x64/full/fin/stress_test_smoke
    --working-directory __cmake/build/linux-clang-x64/Testing/skinning_culling_benchmark_runtime/fin
    --no-logserver --animate --characters-per-class 10 --csg-profile waist_bands
    --shadow-transparent-sampling temporal_one --shadow-receiver-resolution quarter
    --surfel-gi-resolve-resolution quarter --software-shadow-backend automatic
    --software-shadow-coverage fitted_volume --software-shadow-blocker-search center1
    --software-shadow-capture-cadence reuse_two_frames --reflection-screen-steps 96
    --timeout 300 --minimum-fps 120
)
"${stress[@]}" --application-arg=--disable-hardware-ray-tracing \
    --caustic-photon-grid-divisor 4 --output-directory "$out/rt_sw"
"${stress[@]}" --require-hardware-ray-tracing \
    --caustic-photon-grid-divisor 2 --output-directory "$out/rt_hw"
```

`rt_sw` disables hardware tracing before device creation. It uses the software BVH for GI, shadow fallback and caustics, with screen-space reflection and refraction. `rt_hw` requires runtime evidence of the inline ray-query paths for all five effects. Both runs exercise the same animated CSG cuts, the same full-resolution geometry and both soft lights. An average above 120 FPS passes the test. Individual frames can take longer than 8.33 ms.

### AMD BC-250 results

On 2026-12-16, the AMD BC-250 (RADV GFX1013, Mesa 26.3.2, CachyOS Linux x64) ran the `fin` commands above with Vulkan validation disabled. Software ran first in pairs 1, 3 and 5, and hardware ran first in pairs 2 and 4. All ten acquisitions used identical executable, cooked volume and measurement helper hashes. Combined FPS divides total accepted native presentations by total measured seconds.

| Route | Run 1 FPS | Run 2 FPS | Run 3 FPS | Run 4 FPS | Run 5 FPS | Presentations | Seconds | Combined FPS | Mean ms/frame | P95 ms range |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `rt_sw` | 135.33 | 134.85 | 135.03 | 134.81 | 134.75 | 20,246 | 150.021 | 134.95 | 7.41 | 8.55–8.59 |
| `rt_hw` | 136.59 | 136.75 | 136.80 | 136.22 | 137.01 | 20,504 | 150.021 | 136.67 | 7.32 | 8.42–8.50 |

Both routes exceeded the strict 120 FPS average target on every run. Hardware led in all five pairs and averaged 1.72 FPS (1.3%) above software. Before the optical changes, three pairs on revision `6fd5daf7b` averaged 125.75 FPS on `rt_hw` and 133.97 FPS on `rt_sw`. Hardware throughput improved by 8.7%.

The 95th percentiles come from the rolling presentation history of up to 4,096 samples, which can include warmup. The FPS measurement excludes warmup. The lowest half-second interval was 128.83 FPS on `rt_sw` and 128.40 FPS on `rt_hw`. Individual frames can exceed 8.33 ms.

Both paths used 25 instances, 20 CSG receivers, two moving cutters, ten refractive instances and two soft shadow lights. One light emitted caustics, with 8,192 photons per frame on `rt_sw` and 32,768 on `rt_hw`. These budgets and the scene settings matched the baseline. GPU timings confirmed GI tracing and resolve, opaque and transparent shadows with temporal filtering, photon tracing and resolve, reflection, refraction and CSG interval passes.

Two additional pairs used `--caustic-photon-grid-divisor 2` on both routes to compare the same 32,768 photons per frame. Hardware averaged 136.67 FPS and software averaged 133.96 FPS. Each route ran first once. These measurements are separate from the direct Stress results above.

| Hardware GPU timing | Before | After | Reduction |
| --- | ---: | ---: | ---: |
| Reflection hardware resolve | 1.051 ms | 0.561 ms | 46.6% |
| Four refraction resolve stages | 1.787 ms | 1.644 ms | 8.0% |
| Full GPU frame | 7.687 ms | 7.025 ms | 8.6% |

GPU times use the final 58 half-second reporting intervals of each acquisition. For each scope, divide the sum of `total_ms` by the sum of `published_windows`. The refraction row sums only fast, stream, finish and deferred timings. The full frame includes both optical effects. CPU scheduling, queue overlap and presentation also affect the measured FPS.

A separate comparison used five fixed spin angles at frame 90 on each route and the previous executable as reference. On an 8-bit scale, the mean absolute difference per color channel was 0.62 on hardware and 0.62 on software. Repeating the baseline hardware capture at three angles gave 0.64. The largest change in any channel within the body region was 14 on hardware and 16 on software.

### Shared ray traversal

Hardware CSG traversal uses the triangle facing reported by the inline query for winding. It reconstructs the normal for the selected boundary. A full positive ray interval conservatively encloses every crossing of one receiver. The resolver clips that interval to the requested search window when testing whether a cutter removes the receiver. When the enclosure is uncertain the query keeps the full positive half-line. A retained pose uses the original unbounded query in the transformed space.

The software BVH walk evaluates the root with conservative slab tests. For normal, finite reciprocals and safe distance ranges, it pads child intersections once per ray using the maximum absolute coordinates of the root AABB plus the absolute ray origin coordinates. For each axis, the scalar slab error bound uses eight times the floating-point epsilon for the position term and another eight for the distance term. The padding uses 32 times epsilon to cover both terms and rounding in the reciprocal and fused multiply-add, plus an allowance for underflow. Parallel rays, invalid roots and unsafe ranges use the unpadded slab test. Projected triangle edges use SIMD, with an exact mantissa comparison for uncertain signs.

Closed crossings can serve successive optical probes even when the lower bound changes. Open surfaces require another traversal. A signed-distance-field cutter needs a new sampling grid when the search window changes, so only analytic intervals can serve the narrower optical boundary check. The refraction loop shares one bounded query loop and the `NwbRayTraceClosestGeometryHit` traversal helper across entry, internal reflections, exit and background layers. Refraction issues up to seven closest-hit queries without reusing a crossing array across bounces. Reflection allows up to 16 optical queries by default and eight in Stress.

The hardware crossing query clips the ray to the conservatively expanded bounds of its receiver. The winding calculation still needs crossings behind the closest hit, so the closest-hit distance cannot serve as the upper bound. If the enclosure cannot be certified, the query uses the full positive half-line. Caustic source tests share one traversal implementation for the forward tolerance interval and the reverse medium reconstruction ray.

### Diagnostic controls and counter collection

For a diagnostic control with no cutters, switch to `--csg-profile none` and use `--software-shadow-capture-cadence every_frame` on hardware because the hardware shadow path does not use the CSG light-space cache. These controls do not qualify the CSG workload.

In `NWB_GPU_TIMING_FILE`, compute each pass mean by dividing its summed `total_ms` by its summed `published_windows`. Because GPU timing windows include warmup and overlapping queue work, presentation counts and elapsed steady-clock seconds measure end-to-end frame rate.

The optional `--cpu-diagnostics` run collects CPU and GPU timing publications together. The smoke probe reserves space for both domains and grows the buffer when needed. Each scope can publish at most one new record per observed frame, including the closing observation. The reader checks the counts against the actual frame window and scope list. The performance gate excludes these diagnostic runs.

For reflection hit counts, use an `opt` build with the matching `opt` cooked assets and replace `--minimum-fps 120` with `--reflection-diagnostics` in a separate run. The `fin` build disables these debug counters. Screen-space samples can contribute below the confidence threshold, and a pass label alone does not prove optical rays traced on glass pixels.

On the BC-250, the separate `opt` diagnostic recorded 10,026,898 physical reflection queries and 424,179 transparent paths in 4,016 hardware readbacks. The software diagnostic recorded 180,966,959 screen-space hits and zero hardware reflection queries in 4,524 readbacks. These counters include warmup. Neither diagnostic contributes to the `fin` rates above.
