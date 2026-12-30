# Hardware transparent versus opaque shadow boundary

This target-hardware A/B workflow measures the natural hardware transparent-shadow route against an opaque hardware-only
baseline on the animated ten-character stress scene. Both arms freeze the same yaw; by default the launcher uses the same binary for both:

- `nwb_hardware_shadow_boundary_healthy_benchmark` records the healthy hardware transparent-shadow tail.
- The second launch sets `NWB_HARDWARE_SHADOW_BOUNDARY_OPAQUE_BASELINE=1`, making every test-scene character opaque
  so the renderer naturally selects hardware shadows without a behavior-changing production hook.

The baseline intentionally removes transparent materials. Its capture is therefore an inspection artifact, not a
visual-parity input. The runner verifies RayQuery and natural route markers, checks for GPU validation/runtime failures, and
compares GPU timestamp medians without manufacturing a renderer failure.

## Run the comparison

Launch from the repository root.

```bash
python -m launcher hardware-shadow-boundary
```

Use `--config dbg` for correctness investigation or `--config opt` for timing evidence. The canonical launcher
accepts only `dbg` and `opt` (rejecting `fin` and `tooldbg`) because Final builds omit the warning diagnostics needed to detect transient hardware-route degradation.
For an optimized binary whose timing names are hashed, forward its generated `.namesym` sidecar with
`-- --healthy-namesym <path>`. When both arms use the same executable, the runner applies that sidecar to both arms if
`--baseline-namesym` is omitted. The launcher also accepts an explicit `--baseline-executable` override; provide its
matching sidecar when it differs from the healthy executable.

The command configures and builds the shared benchmark, then writes a timestamped artifact bundle
under `.cozter/out/ab-results/hardware-shadow-boundary/`. It measures without GPU validation by
default so `--gpudbg` layer work does not dominate the timing evidence. Run the correctness-oriented
variant explicitly when needed:

```bash
python -m launcher hardware-shadow-boundary --config dbg --gpu-validation
```

Forward runner options after `--`:

```bash
python -m launcher hardware-shadow-boundary -- --measure-seconds 30 --minimum-samples 12
```

After the requested warmup, the runner waits for the next complete timing-file flush and excludes every byte through
that boundary from the measured sample set. Collection then requires at least `--minimum-samples` (default six) positive
`render.frame` and `render.shadow_opaque_trace` intervals from each arm, plus the same count of positive
`render.shadow_transparent_trace` and `render.shadow_transparent_resolve` intervals from the healthy arm. Timing
comparisons need more than ten positive intervals in each of those scopes; with fewer, a report whose functional gates
pass is `inconclusive`. The opaque baseline must publish no positive transparent timing. Expected arm markers, clean
runtime/validation logs, and nonblank native-window captures remain mandatory. A machine without RayQuery-capable
hardware returns the standard skip code `77`; a missing route marker or runtime error is still a failure.

## Read the decision

Check the route markers in each log before reading the timing medians. The [scene runner](run.py) establishes the hardware route and the [report logic](hardware_shadow_report.py) evaluates the evidence. A capability skip, an inconclusive sample set and a measured regression have different meanings. For a same-scene visual comparison, use [renderer baselines](../renderer_baseline/README.md).

The report records hardware transparent-shadow overhead relative to the opaque baseline but does not classify it by default
because the scene changes material classes. If a target has an agreed maximum transparent-shadow overhead, make it explicit:

```powershell
python -m launcher hardware-shadow-boundary -- --maximum-transparent-frame-regression-percent 3.0
```

The report compares the mandatory route scopes plus any additional published shadow/tail scopes. A missing optional
scope is never silently converted into zero cost. Artifacts include
per-arm timing files, complete logs, BMP captures, and `hardware_shadow_boundary_report.json` / `.md`.
Run on a target GPU with a visible native X11/Xwayland or Windows window; this is a hardware evidence
workflow, not a headless CTest.
