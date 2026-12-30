# Reflection smoke and validation

The reflection renderer combines hierarchical screen-space tracing with bounded
hardware continuation and composites reflection on opaque surfaces and primary
glass with AVBOIT. It supports opaque GGX roughness, strict static-scene temporal
accumulation, separate spatial filtering, bounded secondary transmission through
authored optical volumes, and optional screen-miss feedback.

Completed traversal counters establish work performed; they do not establish a GPU speedup.
Screen-miss feedback is disabled by default.

The refraction fixture explicitly disables reflection to isolate its transmission
comparisons. The diagnostics mode records completed-frame statistics and
exercises bounded hybrid budgets without claiming a GPU speedup from counter
ratios alone.

## Choose a check

| Question | Test or guide |
| --- | --- |
| Does the selected route find the expected marker? | [Fixture cases](#fixture-and-marker-cases) and [registered captures](#build-and-run) |
| Does a hardware queue respect its budget? | [Dispatch evidence](#hardware-queue-and-dispatch-evidence) |
| Does the image change when the view or surface changes? | [Roughness and temporal checks](#roughness-and-temporal-checks) |
| What happens behind a glass or cut surface? | [Optical transport](#optical-transport) and [refraction checks](REFRACTION.md) |
| Can a stable view skip a screen search? | [Accepted screen-trace feedback](#accepted-screen-trace-feedback) |
| Is a pass actually cheaper? | [Timing evidence](#timing-evidence) |

## Surface and route selection

The public `ReflectionSettings` contract is declared in
`impl/ecs_render/reflection/settings.adhd` and applied through
`RendererSystem::setReflectionSettings`. Material surface hooks explicitly supply
RGB specular F0 and perceptual roughness for the opaque G-buffer.
Primary glass uses the captured normal, depth, and IOR. The reflection
shader derives its dielectric F0 from IOR and treats that surface as
smooth. Project-defined BXDF `param0/param1` retain their existing meanings.
Fixtures use the typed `smoke_surface` mutable fields
`runtime.specular_f0` and `runtime.perceptual_roughness`.

The routing contract keeps `Hardware` as the bounded hardware ray queue,
uses hierarchical screen tracing for `ScreenSpace`, and allows `Hybrid` to continue
unresolved or uncertain screen samples through hardware. `Disabled` produces
identity reflection outputs. The on-screen cases test actual SSR marker hits.
The smoke selects its mode explicitly and sets both analytic environment colors
to black, preventing environment color from passing as a reflected marker.
Its ray budget is 1,382,400, enough for both
960x720 layers; default budget quality is not established by this test.

### Screen depth hierarchy

The depth hierarchy stores conservative bounds in inverted normalized depth
(`1 - depth`). Resource setup prefers `RG16_FLOAT`, then tries `RG32_FLOAT`
and `RGBA32_FLOAT` when texture and UAV-store support require a fallback.
Mip zero bounds a 3×3 neighborhood of camera depth samples with a shared halo.
Coarser levels reduce both bounds and include odd-sized edges. A ray can skip
a cell whose bounds are disjoint from its depth interval, including when it
traces back toward the camera. A finest-level hit requires a world-space
tangent-plane intersection consistent with the original camera depth and source
pixel. The bounds describe visible samples.

At 960×720 the ten native mip levels contain 921,567 texels. The pyramid
uses 3,686,268 bytes (about 3.52 MiB) in RG16, 7,372,536 bytes (about 7.03 MiB)
in RG32, or 14,745,072 bytes (about 14.06 MiB) in RGBA32, excluding driver
alignment and metadata. The traversal remains bounded by its screen-step cap.

## Fixture and marker cases

The dedicated `nwb_reflection_smoke` target compiles [`reflection_optical_scenes.adhd`](reflection/reflection_optical_scenes.adhd),
[`reflection_suite_scenes.adhd`](reflection/reflection_suite_scenes.adhd), [`reflection_probes_and_runtime.adhd`](reflection/reflection_probes_and_runtime.adhd), and `subsystems/reflection_smoke_subsystem.adhd`. It links
`nwb_smoke_runtime_helpers` (including [`framebuffer_capture.adhd`](capture/framebuffer_capture.adhd)). It reads back
the actual 960x720 framebuffer after 16 graphics presentation frames, then exits
through normal application shutdown. Run from `Testing/smoke_runtime/<configuration>`
so `cwd/res` selects the matching packed smoke assets. The shared
`nwb_transparent_multi_smoke_assets` cook includes `impl/assets`,
`tests/smoke/shared_assets`, and `tests/smoke/assets`; rebuilding the target
recooks changed shader/material assets. The `temporal_light` case also needs a
fixture-only lit material from `tests/smoke/reflection_temporal_assets`.
`nwb_reflection_temporal_smoke_assets` prepares that root with the shared catalog
and cooks it into `Testing/reflection_temporal_smoke_runtime/<configuration>`, so
the temporal suite runs from that directory.

The cases are:

- `offscreen`: the camera is at `(0, 1.4, -6)`, facing `+Z` with a 60-degree
  vertical FOV. A smooth opaque mirror lies at `z=0`. Red and green sphere markers
  sit behind the camera at `z=-8`, so their mirror images have virtual depth
  `z=+8`, 14 units from the camera. The two reflected colors must appear in their
  geometrically predicted regions. Disabled and screen/environment captures must
  contain neither colored marker.
- `moved`: both offscreen markers shift right by 0.9 world units. Their images
  must move right by approximately 40.085 pixels at the fixed projection, with
  negligible vertical movement. This is a static before/after geometry test,
  not a temporal-history test.
- `opaque_glass`: adjacent opaque and clear glass spheres reflect red/green
  panels behind the camera. A grayscale striped backdrop remains visible through
  the glass, and a blue foreground AVBOIT strip crosses both objects. Glass uses
  IOR 3.8 and its corresponding dielectric F0 of approximately 0.34028. This is
  deliberately a high-index optical stress fixture, not ordinary window glass;
  coverage is zero and absorption is disabled.
- `onscreen`: the wall mirror remains at `z=0`, and two-sided upright red/green
  panels lie at `z=-3`, centered at `x=-1.7/+1.7`, `y=1.0/2.0`. Their direct
  camera images are three units away, near screen `x=127/833`; the mirror images
  have virtual depth `z=+3`, nine units away, near `x=362/598`. Separate projected
  rectangles ensure direct visibility cannot pass as reflection. Reflected rays
  approach the panel backs, so SSR has provisional confidence capped at 0.5.
  Hybrid resolves that ambiguity through hardware; this case cannot prove ray
  savings.
- `onscreen_moved`: both panels move inward by 0.25 world units. Their direct
  images must move approximately 51.96 pixels, while their reflections move
  approximately 17.32 pixels in the same respective directions. As with `moved`,
  this compares static geometry snapshots and does not test temporal history.
- `boundary`: the green panel moves to `x=3.0`, entirely outside the camera
  frustum, while its mirror image remains visible near `x=688`. Screen mode must
  lose that green reflection; hybrid must retain it. The red panel remains an
  on-screen control.
- `floor`: the mirror is a horizontal `y=0` plane, with half extents of four
  units in X/Z. Both upright panels are at `y=2, z=3`, facing the camera. Their
  direct images are near `y=318`; reflection through the floor puts their virtual
  centers at `y=-2`, near screen `y=596`, with the same `x=362/598` centers.
  Camera and reflected rays approach the marker fronts, providing a separate
  fixture for confident SSR. Image agreement establishes visible behavior;
  the completed GPU counters below separately establish hardware ray savings.

The eight `--suite baseline` captures cover all four `offscreen` routes and
the disabled and hardware routes for `moved` and `opaque_glass`. The twelve captures in
`--suite screen` are all four routes for `onscreen` and `floor`, screen
`onscreen_moved`, and disabled/screen/hybrid `boundary`. The two additional
`--suite budget` captures use the same floor geometry in hybrid mode with zero
and 64 hardware rays per frame. The default `--suite all` runs all 22.
It requires the matching accepted-route diagnostic, normal
shutdown, nonempty actual framebuffer data, and strict runtime/validation logs.
Unsupported required hardware is a skip unless `--require-hardware` was selected.
The application must self-exit within each capture timeout. The outer runner
allows an additional 90 seconds for bounded child startup and process/logserver
cleanup, rather than interrupting that cleanup at the capture deadline.

### Check counters against the capture

The fixture enables `ReflectionDebugOptions::diagnosticsEnabled` and polls
`RendererSystem::tryGetLatestReflectionStatistics` without waiting. It logs each
new completed sequence once as `ReflectionSmokeStatistics: key=value ...`.
Statistics preserve their source frame, requested mode, dimensions, requested and
effective budgets, queue capacity, resource generation, and accepted submission
token including physical queue/device generation. The counters describe eligible
opaque/glass pixels, hardware candidates/rays/hits, screen attempts/accepted hits,
and fallback pixels. A screen hit is counted only when it meets the configured
confidence threshold; provisional wall-mirror color is not an accepted hit.

The runner saves the exact collected per-launch log delta beside every BMP using
the capture harness's `--log-output` option. Logs are written before validation
so timeout and validation failures retain their collected evidence. Each completed
sample must match its capture's mode, 960x720 dimensions, budget and queue
capacity, and have an accepted token/device identity. Static captures reject
mixed generations, stale or out-of-order sequence/frame/token values. Hardware
rays may never exceed either effective budget or candidate count, including on
warm-up frames, and the outcomes must satisfy:

```text
opaquePixels + glassPixels = screenHits + hardwareHits + fallbackPixels
```

At least one completed sample must come from frame three or later. Stable screen
captures must attempt screen tracing and issue no hardware rays. Offscreen
hardware/hybrid captures need actual hardware hits; active opaque/glass captures
need both receiver populations. The floor comparison requires accepted screen
hits and fewer hardware rays throughout the stable hybrid sample range than in
the matched hardware range. Eligible populations must agree within 1% (with a
16-pixel minimum tolerance), preventing reduced visible coverage from passing as
ray savings. This is a fixture-specific ray-count comparison, not a timing claim.

Both budget captures must retain visible floor markers, have more candidates than
their effective budget, and leave valid fallback outcomes. With ready hardware,
actual rays must equal the minimum of candidates and effective budget: zero or
64 for these cases. A zero budget keeps hardware capability and candidate
classification truthful; it does not simulate an unsupported adapter. Queue
storage is bounded by the configured budget, pixel population and dispatch limit,
with a minimal valid allocation for zero budget. Capture filenames include their
budget so they cannot overwrite the ordinary hybrid reference.

The image assertions require each mirror marker to cover at least 25% of its
analytically projected disk area: 659 pixels at 960x720. At least 95% of each
marker must lie in its predicted region, and its centroid and movement must match
the fixed projection. Each opaque/glass receiver must acquire colored reflection
in at least 2% of its test region. The blue foreground mask must retain at least
97% of its original pixels and add no more than 3%; exterior changes are limited
to 0.5% of the sampled exterior regions. Panel direct images must cover at least
50% of their projected rectangle area and reflections at least 25%; color
thresholds permit visible provisional SSR radiance. Their centroids must follow
the separate geometric projections, with at most 3% of each marker color outside
the expected direct/reflected regions. The boundary source and reflection masks must match their mode-specific visibility.

Visually, wall-mirror SSR rectangles can lose small edge portions and floor-mirror
screen traces show black missing-background patches just above reflected panels where
the primary camera image lacks the occluded backdrop; hardware and hybrid modes
restore those regions through hardware continuation.

## Build and run

To inspect the registered cases in a Linux debug build, use the following commands from the repository root.

```sh
python3 -m launcher build nwb_reflection_smoke --config dbg
ctest --preset linux-clang-dbg -N -R '^nwb_(csg_)?reflection_'
ctest --preset linux-clang-dbg -R '^nwb_reflection_capture_smoke$' --output-on-failure
```

Build and run on the Windows ARM64 debug preset:

```powershell
python -m launcher build nwb_reflection_smoke --configure-preset windows-clang-arm64 --config dbg
python tests/smoke/reflection_smoke.py --executable __exec/windows/arm64/full/dbg/reflection_smoke.exe --working-directory __cmake/build/windows-clang-arm64/Testing/smoke_runtime/dbg --output-directory __cmake/build/windows-clang-arm64/Testing/smoke/dbg/reflection_statistics_gpudbg --logserver-executable __exec/windows/arm64/full/dbg/logserver.exe --require-hardware --application-arg=--gpudbg
```

Registered reflection capture CTests in [`reflection_smoke.cmake`](reflection_smoke.cmake) are:

- `nwb_reflection_capture_smoke` (`reflection_smoke.py --suite all`)
- `nwb_reflection_temporal_omission_smoke` (`reflection_temporal_omission_smoke.py`, registered when `nwb_logserver` is built)
- `nwb_csg_reflection_capture_smoke` (`csg_optics_smoke.py --effect reflection`)
- `nwb_csg_reflection_collection_reuse_capture_smoke` (`reflection_optical_smoke.py --csg-reuse`)
- `nwb_reflection_queue_boundary_capture_smoke` (`reflection_optical_smoke.py --queue-boundaries`)
- `nwb_reflection_rough_capture_smoke` (`reflection_smoke.py --suite rough`)
- `nwb_reflection_temporal_capture_smoke` (`reflection_smoke.py --suite temporal`)
- `nwb_reflection_optical_capture_smoke` (`reflection_smoke.py --suite optical`)
- `nwb_reflection_feedback_capture_smoke` (`reflection_smoke.py --suite feedback`)
- `nwb_reflection_feedback_diagnostics_off_capture_smoke` (`reflection_smoke.py --suite feedback-diagnostics-off`)

`nwb_caustic_optical_capture_smoke` (`caustic_optical_smoke.py`) is registered
alongside the caustic smokes in `tests/smoke/CMakeLists.txt`. Helper scripts
`reflection_cpu_timing_smoke.py` and `reflection_csg_context_smoke.py`
exercise CPU/GPU diagnostic publications and live CSG context transitions
respectively.

## Hardware queue and dispatch evidence

Use `opt` with matching cooked assets for optical counter and frame-graph
checks. A split CSG optical resolve dispatches five stages in order.
The first trace can send a ray straight to deferred CSG tracing or route it
through optical certification and streaming first. Each continuation queue
is bounded by the admitted primary rays. The deferred queue can have more
entries than the certification queue. Small deferred dispatches use up to two
workgroups before the usual 64-ray groups take over.
Ordinary optical work uses the initial trace, deferred trace and shading stages.

The graph builds the initial arguments, then records each resolve chain
in one task. Barriers make queues and counters visible to the next
argument build and make the five XYZ records available for indirect dispatch.
`ReflectionSmokeStagePackets` checks the ordered tasks and accepted primary
Graphics submissions for each completed source frame. A zero ray budget
records neither hardware task. `ReflectionSmokeDispatches` reports the measured
primary and continuation queue lengths and workgroup counts available in
the diagnostic readback. The boundary suite checks zero, one, and cases
around the configured ray budgets, including the 64-lane dispatch boundary.
The active queue capacity sets the stride between continuation segments,
even when the renderer reuses a larger allocation from a previous frame.

The retained slab fixture has no ordinary transparent instances.
Entry and exit checks skip the ordinary-glass query once the CSG
intersection is certified. The closed control uses five physical
queries against eleven reserved units. The optical path uses direct division
for conservative box intersections so the displaced exit ray clears the
closed slab. With a limit of eight, only the entry is checked before
termination. The open-tail control needs ten physical queries because it
cannot reuse the closed crossings.

## Interactive selection and artifacts

The interactive launcher scene is
`reflection`, with `--reflection-case
offscreen|moved|opaque_glass|onscreen|onscreen_moved|boundary|floor` and
`--reflection-mode disabled|screen|hardware|hybrid`. Optional
`--reflection-debug none|source|confidence` forwards the typed debug view for
manual inspection. `--reflection-ray-budget` sets a nonnegative u32 hardware ray
budget through the typed settings API, preserving an explicit zero. The comparison
runner clears inherited debug, budget and timing
controls so ordinary captures always measure rendered radiance. All controls
remain test-local and forward to the typed renderer API.

Artifacts include the original BMPs, exact per-capture logs, PNG conversions with identical RGB pixels,
`reflection_manifest.json`, and a self-contained offline `reflection.html`.
Images and an unvalidated report are saved before the final image assertions so
failed visual comparisons remain inspectable. A passing report records the
resulting image metrics and completed statistics. The report uses actual rendered pixels; it contains no
illustrated or generated replacement images.

Current scope and limits are explicit:

- The roughness and temporal suites validate opaque GGX reflection and strict
  static history in addition to the smooth single-bounce cases. Camera or content
  changes reject history; moving-camera reprojection is not implemented.
- Hardware rays can pass through supported authored optical volumes within the
  query budget. Terminal surface shading uses the authored BXDF with linear
  radiance and bounded lighting inputs. It omits recursive reflection, secondary
  shadow rays, and camera-space GI and caustic samples.
- Primary glass reflection is composited behind foreground AVBOIT. The paired
  fixture checks this order and visible reflection on glass; it is not a numerical
  proof of full reflection/refraction energy conservation or multilayer optics.
- The screen/hybrid cases distinguish on-screen reflection, uncertain back-facing
  hits, front-facing floor hits, and offscreen continuation. They do not prove
  screen visibility for hidden geometry or reflected secondary transparent
  transport. The temporal mutation suite validates history rejection.
- Completion-associated statistics provide frame/route-specific ray and outcome
  evidence when diagnostics are enabled in the fixture. Evaluate end-to-end timing
  benchmarks and diagnostic overhead separately before making a performance claim.

## Timing evidence

Check the [graph declarations](../../impl/ecs_render/reflection/reflection_graph_tasks.adhd) against the scene before reading per-pass timings. A compact frame with no opaque specular work and no feedback writes can omit opaque radiance. The [postprocessing graph](../../impl/ecs_render/reflection/reflection_postprocess_graph_tasks.adhd) then bypasses the opaque branch. Glass work can still have a valid completion. Record an omitted pass as absent, and compare timings only for matching work.

For timing runs, enable `NWB_REFLECTION_SMOKE_TIMING=1` and use
`NWB_GPU_TIMING_FILE`. The fixture forwards real frame delta to `FpsProbe` and
`GpuPassTimingProbe`, while fixed simulation delta remains separate. The reflection fixture measures
classification in `render.reflection_classify`, including screen tracing
and the direct hardware argument setup. Hybrid feedback writes use a
separate `render.reflection_build_args` pass. The fixture presents at the
render resolution without a debug overlay, so `render.deferred_present`
includes composition. Hardware tracing, temporal history and spatial
filtering use `render.reflection_hardware`, `render.reflection_temporal`
and `render.reflection_spatial` when enabled.

The benchmark checks coverage for the passes active on each route. Decode
opt/fin scope hashes with the matching `.namesym` file using
`tests/smoke/benchmark/gpu_timing_parse.py`.

Timing-file records expose `window_avg_ms`, `window_min_ms`, and `window_max_ms`, and
`published_windows` for publication-window totals and their count. Both parsers require
those fields per row. Records also expose `total_ms`
(summed GPU duration), `gpu_samples` (actual timed samples), and `sample_avg_ms`
(`total_ms / gpu_samples`). Use the count of completed timing ranges to interpret
each scope. Publication-window statistics can aggregate ranges from several
source frames.

`render.reflection_depth_pyramid` measures one graph pass that records all
depth-pyramid dispatch batches and the barriers between them.
`total_ms / gpu_samples` gives the mean measured pyramid-pass duration. Use
`render.frame` critical-path timing for the end-to-end comparison.

Both reflection and renderer benchmarks count the entire pyramid once per
frame. The reported native mip count describes the texture layout.

Collect repeated, interleaved route runs after shader/history warm-up. Compare the
`render.frame` critical path and affected reflection scopes alongside unaffected
controls such as `render.opaque_regular`, `render.shadow_visibility`, and applicable
caustic scopes; do not sum overlapping packet envelopes. CPU-visible counters
must retain their originating frame/route and come only from completed accepted
submissions. Ray savings require actual ray-count evidence, and timing changes
that also appear in unaffected controls indicate system variance.

## Roughness and temporal checks

Alongside the default 22-capture suite, `--suite rough` adds 14 captures:
opaque roughness 0, 0.2, 0.4 and 0.6, a second independent seed at roughness 0.4,
accepted sample caps 8/64/256, an unfiltered
smooth reference, separate spatial filtering, accumulated and raw white-furnace roughness 0/1, and
authored glass roughness 0/0.6. Clear glass keeps a smooth reflection lobe until
rough dielectric transmission is paired with it. `--suite temporal` adds 12
captures: first post-change images and fresh final-scene references for camera,
offscreen object transform, mutable material tint, directional lighting, and
runtime skeletal pose; further captures verify camera history rebuilding and
the reflected model's bind-pose footprint before skeletal mutation.

The roughness scene uses a planar black receiver, F0 0.95, and pure red/green
unlit rectangular emitters behind the camera. The reference integrates the
correlated Smith GGX BRDF over each emitter's area; it does not use the production
VNDF sampler. Image analysis reverses the fixture's pinned sRGB/Reinhard
presentation (exposure 1, shoulder 1), then checks linear integrated radiance,
color position, lobe spread, and an independent spatial grid. The furnace case
uses F0 1 and unit environment radiance. At roughness 1 its single-scatter
directional albedo is `1 - NdotV * ln(1 + 1/NdotV)`, which rejects incorrectly
renormalized below-horizon samples. Below-horizon samples are valid zero radiance;
their opaque population is counted without a hardware hit or fallback. Actual
hardware rays must still equal the bounded accepted candidate queue.

The 256-sample reference is only accepted after completed metadata proves that
the cap was reached before the captured frame. The fixture queries completed
statistics without blocking and arms its framebuffer observer at that plateau.
For mutation tests, the observer captures the exact first graphics frame after
the change and defers quitting until completed metadata covers that frame. A
matching `historyStartGraphicsFrame` and a newer epoch prove rejection of prior
history even if asynchronous publication skips the first completed sample. The
fresh comparison starts in the final scene, warms with seed 1, then resets to
seed 0 at its own capture boundary. This gives the same sample index and seed
without assuming a relation between scheduler updates and GPU frame indices.
The lighting mutation sets the authored light color to black while retaining its
positive intensity. This removes its radiance while keeping the light in the
scene, avoiding the scene gatherer's implicit default light when no authored
positive-intensity light remains. Runtime deformation must retain zero history count and never reuse history;
the deformation comparison uses roughness zero so independent raw sample indices
cannot hide stale geometry. Removing red content must remove its reflection
while retaining an unchanged green control. Spatial filtering is independently
enabled and its output must never feed temporal accumulation.

Run these additional suites using the same executable/working-directory and
logserver arguments as the existing capture command, replacing `--suite all`
with `--suite rough` or `--suite temporal`; the temporal suite uses the
`reflection_temporal_smoke_runtime` working directory described above. CTest entries are
`nwb_reflection_rough_capture_smoke` and
`nwb_reflection_temporal_capture_smoke`; both share the display resource lock.
The interactive launcher also accepts `--reflection-case rough`,
`--reflection-roughness`, `--reflection-history-samples`,
`--reflection-post-reset-samples`, `--reflection-seed`, and on/off controls
`--reflection-temporal`, `--reflection-spatial`, `--reflection-diagnostics`, and
`--reflection-final-state`. Diagnostics can be disabled for timing runs;
source-anchored acceptance captures require it enabled.

History remains RGBA16F. The temporal shader computes the accumulated mean
using `half` RGB values and passes it to the history-rounding helper, which uses
pixel, channel, sample-index and seed hashes before writing the result. The owned
raw writer establishes nonnegative radiance, finite inputs are checked, and the
validated 256-sample maximum bounds the integer rounding implementation. The
sample index continues beyond the bounded history count. The spatial result is
stored separately and cannot feed future temporal samples.

## Optical transport

`--suite optical` runs 46 bounded captures. The
camera and a smooth opaque mirror face forward; all transport-test glass and
the unlit striped chart are behind the camera. Camera refraction therefore
cannot substitute for reflected transport through these objects. Normal and
oblique closed slabs, tinted absorption, two and three nested media, overlapping
priority media, alpha 0/0.5/1 panes before and after glass, exact duplicate
representatives, reversed duplicate creation, mirrored nonuniform transforms,
disconnected components in one or two instances, an authored triangle torus,
one instance with overlapping shells whose winding reaches two, its matching
single-volume union, equal-priority ties resolved by full entity ID, and one or
two origin-containing volumes each have an independent reference.
The failure fixtures use an unspecified optical boundary, mixed active medium
contracts, independent unsuppressed coincident instances, five active media, a one-query slab limit and a TIR prism exhausted
after three queries. Each optical capture verifies GPU validation (when enabled),
completed counters, and independent image analysis.

[`reflection/optical_reference.py`](reflection/optical_reference.py) uses float64 plane, convex-box and authored
triangle intersections, exact unpolarized dielectric Fresnel and Snell's law.
Unit-distance transmission is half-quantized exactly as authored and integrated
over world-space segment lengths. Camera-radiance transport includes
`(eta_i / eta_t)^2` at each interface. This cancels for a complete air-to-glass-to-air
slab but remains for rays that begin inside glass. The reference therefore permits
linear radiance above one before the fixed Reinhard/sRGB presentation. Mirror
F0, material transmission, IOR and chart colors are also half-quantized. A
one-pixel neighborhood of predicted discontinuities is omitted; stable pixels
must match both stripe position and channel energy. Screenshots are never blurred,
shifted or normalized to make them match. Duplicate and disconnected-instance
comparisons additionally require the same reflected image.

The faceted torus uses a four-pixel reference grid within its projected mirror
region, requiring at least 60 transmitted chart samples and 16 re-entry chart
samples so extra unobstructed background cannot satisfy the test. Duplicate,
mirrored-transform, disconnected-instance, and priority-tie comparisons also
verify the declared mirror region against their references. These measurements
apply to stable samples in the declared mirror region, not every ray from the
primary glass visible around its boundary. Ambiguous seams, repeated TIR and
exhausted paths elsewhere retain the defined conservative termination behavior.

Closed homogeneous volumes explicitly use `OpticalBoundaryMode::ClosedNested`
or `ClosedPriority`. Volume caustics require the same explicit watertight, outward,
homogeneous contract. `Unspecified` keeps its alpha/surface meaning; it does not
prove an optical interior. With active caustic lights, an unsupported refractive
volume prevents that photon producer and emits a diagnostic when its scene
signature changes; unrelated reflection, refraction and shadow effects retain
their own admission. Refraction-only and ordinary transparent-shadow fixtures
disable caustics explicitly, while the closed caustic sphere and CSG slab
fixtures author their volume mode. Priority media select the highest `opticalMediumPriority`
and then the smallest full entity ID. This is independent of
`opticalVolumePriority`, which selects a duplicate representative.
`IdenticalMaterial` and `SharedGroup` coincidence opt-ins retain their existing
geometry promises. The geometry of a closed optical volume and its homogeneous
IOR/absorption are author contracts; an arbitrary open mesh is not silently
declared a valid dielectric volume. IOR-one transparent panes use flat coverage
composition. Secondary non-TIR Fresnel reflected branches remain omitted; the
walker follows deterministic transmission and continues true total internal
reflection. Unsupported, ambiguous and exhausted residual paths contribute no
straight environment leak.

The typed `maxOpticalQueries` default and maximum are 16. The optical suite uses
16 for regular cases, one for the deliberately exhausted slab, and three for
the inside-prism test. Ordinary glass uses one membership query to collect
initial crossings. An empty result also establishes that the origin is in
air. A nearest-hit query and a coincidence check can then establish total
internal reflection before the next bounce exhausts the three-query budget.
CSG retains its preliminary miss check before processing cut receivers.
Transparent crossings require both nearest-hit and coincidence queries.
Opaque-only scenes select the smaller plain shader variant and need one query
per admitted path. Completed `ReflectionSmokeOptics` lines report the frozen
variant and query cap alongside actual query, bootstrap, transparent-path,
unsupported, limited, ambiguous, TIR and medium-overflow counters. They match
the existing completed sequence/generation/token metadata. Actual queries must
remain within `hardwareRays * maxOpticalQueries`; primary path counts are not
relabeled as scene-query counts. These counters establish bounded work, not GPU
speed. No complete secondary path tracer or reflected caustic-cache lookup is
claimed.

`python tests/smoke/generate_reflection_optical_meshes.py --check` compares
generated optical `.nwb` text byte-for-byte against `tests/smoke/assets/meshes/`. The optical
capture command uses the same executable, working-directory and logserver
arguments as the earlier suites, with `--suite optical`. Its CTest name is
`nwb_reflection_optical_capture_smoke`. Interactive launch supports
`--reflection-case optical_nested3` and `--reflection-optical-queries 16`.
Actual BMPs, lossless PNGs, completed logs, an offline HTML gallery and the
reference metrics are retained in the requested output directory.

`caustic_optical_smoke.py` separately captures the existing caustic sphere scene
at presentation frame 360 with all effects enabled, reflection disabled,
caustics disabled and camera refraction disabled. The test-only
`NWB_CAUSTIC_SMOKE_REFLECTION_COMPARISON=1` setup selects a fixed bright
reflection environment and disables reflection history/spatial filtering;
the ordinary caustic fixture keeps its defaults. Its known closed sphere uses
`ClosedNested`; ground F0 stays zero. The reflection toggle must produce a
visible sphere contribution while retaining the nonreflective ground control.
The caustic toggle must remove a positive ground contribution, and camera
refraction must alter the transmitted sphere image. This is a combined visual
integration check, not a claim that secondary hit shading can reuse the
primary-camera caustic cache. The script accepts the caustic executable and the
same working-directory/output/logserver/`--require-hardware` arguments as the
other capture runners. Its CTest name is `nwb_caustic_optical_capture_smoke`.

The primary-glass reflection still requires AVBOIT optical composition when
camera refraction is disabled: that variant reports disabled camera refraction
and uses the screen-space composition route while hardware camera refraction is
rejected. An exterior geometry oracle also samples rays escaping both the sphere
mesh and ground, checking their environment contribution from the disabled
reference image, IOR 1.5, Schlick Fresnel, and the fixed Reinhard/sRGB transform.

Containment records remain immutable after candidate collection; bootstrap sorts
scalar indices and constructs the ordered active media once so reversed entry/exit
pairs are preserved. The neutral mesh resolver distinguishes no geometry
attachment from an attached mesh whose descriptor/resources are unavailable: a
model parent carrying renderer settings while spawned children supply geometry
does not invalidate optical completeness, while missing attached geometry still
does. Valid opaque deformation disables temporal trust without suppressing the
plain reflection kernel.

## Accepted screen-trace feedback

The optional typed `screenFeedbackEnabled` setting defaults to false. It records
smooth opaque/glass tile classes whose screen traces repeatedly miss, and reuses
only compatible accepted observations. Any positive-confidence screen return
keeps a class active, including provisional results. Dormant classes receive
periodic probes on a 16-observation cadence. A conservative previous receiver
upper bound must fit the current hardware budget before the GPU may bypass a
screen trace. Changes in scene, view, settings, resources or hardware readiness
reset the accepted feedback state. Image history remains independent.

When a frame writes feedback, the graphics submission that builds the
arguments commits the observation. Frames without a feedback write commit
their settings at classification. Disabling feedback invalidates reuse once
that frame is accepted. Discarding the frame preserves the last accepted
observation.

Two banks of 8x8 tile/surface-class entries occupy 172,832 bytes at 960x720,
including their 16-byte headers, about 168.8 KiB. The 953x713 NPOT fixture has the
same rounded tile extent. Existing classification and argument-building tasks
write disjoint entry/header ranges; feedback adds no separate GPU dispatch.
The diagnostic readback copies the first 120 bytes (30 `u32` words) of the
144-byte GPU counter buffer. The two continuation counts start at byte 100
and three workgroup counts start at byte 108. The stream, shade and auxiliary shade counters at bytes 120, 124 and 128 stay on the GPU.
See `impl/ecs_render/reflection/frame_constants.adhd`.

The shared 464-byte `ReflectionFrameParameters` block is defined in
`impl/ecs_render/reflection/frame_parameters_types.adhd`, with layout assertions
in `reflection_system.adhd`. The first four `u32` fields store dimensions, trace
mode, and hardware admission. Bindless handles and scalar settings follow them,
including the optical-hit and shade-record handles. The CSG resolve argument and deferred-queue handles, plus the refraction rectangle, precede the final depth-mip dimension and reciprocal table.

Run the separate 24-capture suite through
`reflection_smoke.py --suite feedback`, using the same executable, Testing
working directory, output directory and logserver arguments as the other
suites. `--feedback-cases offscreen_baseline,offscreen_feedback` selects a bounded
pilot. Feedback cases cover `feedback_boundary`, `feedback_mutation` and
`feedback_long_miss`; interactive launch accepts `--reflection-feedback on|off`,
`--reflection-screen-steps 8..256`. The ordinary framebuffer is 960x720.
Pass the loader options `-- --width 953 --height 713` for a manual NPOT run.

The suite verifies byte-identical off/on smooth image pairs (across opaque plus
primary glass, provisional results, zero/64-ray budgets, `ScreenSpace` routing,
and the NPOT floor), blocks bypass for rough receivers and insufficient hardware
budgets, checks furnace energy on rough guards, and confirms mutation
resets (`SceneChanged` / `SettingsChanged`) against fresh final-scene images.

Completed metadata distinguishes requested/enabled/reused control from actual
bypass. The prior compatible potential-receiver bound must fit the hardware
budget; `feedbackReused` alone does not prove that the GPU guard passed.
Counters separately report potential receivers, any screen returns, bypassed
pixels, probed surface classes, actual 64-bit hierarchy loads and exhausted-step
misses. A latest-only completion query can skip an exact image frame; the
epoch-start anchor still identifies a reset while unavailable exact-frame counter
evidence is reported explicitly.

The separate `--suite feedback-diagnostics-off` runs six off/on image-equivalence
captures (`offscreen`, `floor`, and opaque/glass). These frozen smooth cases
disable reflection diagnostics and its statistics-based capture predicate, then
use the ordinary readback after 65 prepared Graphics frames and reject any
reflection statistics/history/feedback/optics logs. `--feedback-cases` filtering
remains supported.

Both feedback suites explicitly use optical query limit 16. Their manifests
record executable and authored packed-volume hashes, excluding only exact
contiguous canonical runtime pipeline-cache segments through the shared identity
helper. CTest entries are `nwb_reflection_feedback_capture_smoke` and
`nwb_reflection_feedback_diagnostics_off_capture_smoke`.
