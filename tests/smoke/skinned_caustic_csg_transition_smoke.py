#!/usr/bin/env python3
"""Compare live skinned HW photons across ordinary/CSG transitions and lagged lighting."""

import argparse
import hashlib
import json
import math
import os
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from capture.image_codec import Bmp24Codec
from capture.outcome import SKIP_EXIT_CODE, STRICT_LOG_FAILURE_MESSAGES, SmokeTestError
from capture.suite import build_window_capture_command, run_window_capture_subprocess
from capture.validation import FRAMEBUFFER_CAPTURE_READY_MESSAGE, validate_expected_log_text
from caustic.skinned_transition_image_evidence import (
    MATCH_LIMITS,
    REGIONS,
    SAMPLE_COUNT,
    SIGNAL_LIMITS,
    VARIANTS,
    SkinnedCausticTransitionImageEvidence,
)

LIT_MINIMUM_LIVE_WARMUP_SECONDS = 30
LIT_CAPTURE_TIMEOUT_MARGIN_SECONDS = 45

LIT_TRANSITION_SAMPLES_COMPLETE = "SkinnedCausticTransition: complete samples=8"

LIT_LAGGED = "lagged"
LIT_NO_PHOTONS = "no_photons"
LIT_SKINNEDCAUSTICSMOKEPROJECT_SHUTDOWN = "SkinnedCausticSmokeProject: shutdown"
LIT_VARIANT = "variant"
LIT_NWB_GPU_TIMING_FILE = "NWB_GPU_TIMING_FILE"
LIT_EXECUTABLE = "--executable"
LIT_WORKING_DIRECTORY = "--working-directory"
LIT_TIMEOUT = "--timeout"
LIT_RUNTIME_LOG = "runtime.log"
LIT_NO_GPU_VALIDATION = "--no-gpu-validation"
LIT_LOGSERVER_EXECUTABLE = "--logserver-executable"
LIT_UTF_8 = "utf-8"


PHASE_FRAMES = 64
CAPTURE_INTERVAL = 32


def sample_path(directory, sample):
    return directory / ("series.bmp" if sample + 1 == SAMPLE_COUNT else f"series.bmp.{sample}.bmp")


def validate_series_log(log, variant):
    lagged, photons = variant == LIT_LAGGED, variant != LIT_NO_PHOTONS
    validate_expected_log_text(log, (LIT_TRANSITION_SAMPLES_COMPLETE, LIT_SKINNEDCAUSTICSMOKEPROJECT_SHUTDOWN), STRICT_LOG_FAILURE_MESSAGES)
    setup = re.findall(r"SkinnedCausticTransition: setup lagged=([01]) caustics=([01]) minimum_frame=(\d+) warmup_seconds=(\d+) phase_frames=(\d+) samples=(\d+) model=(\w+)", log)
    if setup != [(str(int(lagged)), str(int(photons)), "360", "30", "64", "8", "closed_prism")]:
        raise SmokeTestError("transition setup does not match the requested public controls")
    starts = re.findall(r"SkinnedCausticTransition: warmup started graphics frame (\d+)", log)
    completions = re.findall(r"SkinnedCausticTransition: warmup complete elapsed_seconds=([0-9.]+) first_frame=(\d+)", log)
    if len(starts) != 1 or len(completions) != 1:
        raise SmokeTestError("transition capture requires one completed live warmup")
    elapsed, first = float(completions[0][0]), int(completions[0][1])
    if not math.isfinite(elapsed) or elapsed < LIT_MINIMUM_LIVE_WARMUP_SECONDS or int(starts[0]) < 360 or first <= int(starts[0]):
        raise SmokeTestError("transition captures must follow 360 frames and 30 steady-clock warmup seconds")
    phases = [(int(phase), int(csg), int(frame)) for phase, csg, frame in re.findall(r"SkinnedCausticTransition: phase (\d+) csg=([01]) graphics frame (\d+)", log)]
    if phases != [(phase, phase % 2, first + phase * PHASE_FRAMES) for phase in range(4)]:
        raise SmokeTestError("ordinary/CSG source-frame transitions differ from the deterministic schedule")
    samples = [(int(sample), int(frame), int(phase), int(pose)) for sample, frame, phase, pose in re.findall(r"SkinnedCausticTransition: sample (\d+) graphics frame (\d+) phase (\d+) pose_frame (\d+)", log)]
    expected = [(sample, first + (sample + 1) * CAPTURE_INTERVAL - 1, sample // 2, ((sample + 1) * CAPTURE_INTERVAL - 1) % PHASE_FRAMES) for sample in range(SAMPLE_COUNT)]
    if samples != expected or log.count(FRAMEBUFFER_CAPTURE_READY_MESSAGE) != SAMPLE_COUNT:
        raise SmokeTestError("transition readbacks do not identify every matched source-frame pose")
    gpu = [(int(phase), int(photon), int(skinning)) for phase, photon, skinning in re.findall(r"SkinnedCausticTransition: completed GPU phase (\d+) photon_samples=(\d+) skinning_samples=(\d+)", log)]
    if [phase for phase, _, _ in gpu] != list(range(4)):
        raise SmokeTestError("transition run did not publish all completed GPU phase counts")
    if any(skinning <= 0 or (photon <= 0 if photons else photon != 0) for _, photon, skinning in gpu):
        raise SmokeTestError("each phase requires completed skinning and the requested photon admission")
    routes = [(int(phase), int(frame), int(queue), int(graphics), int(generation), int(off_graphics)) for phase, frame, queue, graphics, generation, off_graphics in re.findall(
        r"SkinnedCausticTransition: accepted photon route phase (\d+) source_frame=(\d+) queue=(\d+) graphics_queue=(\d+) generation=(\d+) off_graphics=([01])", log)]
    if photons:
        if [route[0] for route in routes] != list(range(4)):
            raise SmokeTestError("each photon phase requires actual accepted native packet queue telemetry")
        for phase, frame, queue, graphics, generation, off_graphics in routes:
            if not (first + phase * PHASE_FRAMES <= frame < first + (phase + 1) * PHASE_FRAMES):
                raise SmokeTestError("accepted photon queue telemetry belongs to an unrelated source-frame phase")
            if generation <= 0 or queue >= 65535 or graphics >= 65535 or off_graphics != int(queue != graphics):
                raise SmokeTestError("accepted photon route has invalid or inconsistent physical queue identities")
            if lagged and not off_graphics:
                raise SmokeTestError("a primary Graphics photon reader cannot qualify the asynchronous posed-buffer hazard")
    elif routes:
        raise SmokeTestError("photons-disabled control must not publish a photon packet route")
    hw = "RendererSystem: dispatched hardware caustic producer"
    if photons and hw not in log or not photons and "caustic producer (" in log:
        raise SmokeTestError("transition fixture did not dispatch the requested hardware photon route")
    if lagged:
        validate_expected_log_text(log, ("RendererSystem: frame-lagged async lighting bootstrap accepted", "RendererSystem: frame-lagged async lighting active history accepted"), ())
        if "RendererSystem: frame-lagged async lighting Graphics queue route accepted" in log:
            raise SmokeTestError("Graphics fallback cannot qualify the dedicated Compute reader lifetime")
    return {LIT_VARIANT: variant, "first_frame": first, "warmup_elapsed_seconds": elapsed, "source_frames": [sample[1] for sample in samples], "gpu_phases": gpu, "accepted_photon_routes": routes}


def capture(args, variant):
    directory = args.output_directory / variant
    directory.mkdir(parents=True, exist_ok=True)
    if any(directory.iterdir()):
        raise SmokeTestError("transition acquisition requires fresh per-variant output directories")
    environment = os.environ.copy()
    for key in tuple(environment):
        if key.startswith(("NWB_SKINNED_CAUSTIC_CSG_", "NWB_RENDERER_BASELINE_", "NWB_GI_SMOKE_", "NWB_CAUSTIC_SMOKE_")):
            environment.pop(key)
    environment.pop(LIT_NWB_GPU_TIMING_FILE, None)
    environment.update({"NWB_SKINNED_CAUSTIC_CSG_TRANSITION": "1", "NWB_SKINNED_CAUSTIC_CSG_LAGGED": str(int(variant == LIT_LAGGED)), "NWB_SKINNED_CAUSTIC_CSG_NO_PHOTONS": str(int(variant == LIT_NO_PHOTONS)),
        LIT_NWB_GPU_TIMING_FILE: str((directory / "gpu_timing.txt").resolve()), "NWB_SOFTWARE_SHADOW_DIRECTIONAL_RESOLUTION": "128"})
    skip_logs = ["natural software-only shadow route selected because RayQuery-capable hardware is unavailable"]
    if variant == LIT_LAGGED:
        skip_logs.extend(("RendererSystem: frame-lagged async lighting Graphics queue route accepted (no dedicated Compute queue", "SkinnedCausticTransition: photon reader remains on primary Graphics; asynchronous hazard route unavailable"))
    command = build_window_capture_command(args, sample_path(directory, SAMPLE_COUNT - 1), frames=1, log_output=directory / LIT_RUNTIME_LOG,
        expect_logs=(LIT_TRANSITION_SAMPLES_COMPLETE, LIT_SKINNEDCAUSTICSMOKEPROJECT_SHUTDOWN), skip_logs=skip_logs,
        gpu_validation=args.gpu_validation, application_args=())
    print(f"Capturing skinned ordinary/CSG transitions: {variant}", flush=True)
    result = run_window_capture_subprocess(command, env=environment, timeout=args.timeout, failure_message=f"{variant} transition acquisition failed with exit {{code}}", timeout_margin=LIT_CAPTURE_TIMEOUT_MARGIN_SECONDS)
    return SKIP_EXIT_CODE if result is None else 0


def analyze(directory):
    series, runs = {}, []
    for variant in VARIANTS:
        root = directory / variant
        runs.append(validate_series_log((root / LIT_RUNTIME_LOG).read_text(encoding=LIT_UTF_8), variant))
        series[variant] = []
        files = []
        for sample in range(SAMPLE_COUNT):
            path = sample_path(root, sample)
            if path.with_name(path.name + ".partial").exists():
                raise SmokeTestError("transition acquisition left an incomplete framebuffer")
            series[variant].append(SkinnedCausticTransitionImageEvidence.frame_regions(Bmp24Codec.read_bmp_24_rows(path)))
            files.append({"path": str(path.resolve()), "sha256": hashlib.sha256(path.read_bytes()).hexdigest()})
        runs[-1]["files"] = files
    return {"runs": runs, "comparisons": SkinnedCausticTransitionImageEvidence.compare_series(series), "match_limits": MATCH_LIMITS, "signal_limits": SIGNAL_LIMITS, "regions": REGIONS,
        "contract": "Every frame writes deterministic joint poses. Accepted readbacks are polled without waitForIdle. Four 64-frame phases alternate ordinary/CSG; samples at phase frames 31/63 recur at the same poses. Dedicated Compute lagged lighting must match current lighting; accepted native photon packet telemetry must identify a physical queue distinct from primary Graphics in every lagged phase, and completed skinning/HW photons must cover every admitted phase.",
        "limitations": ["Visual and validation regression exercises the asynchronous reader hazard; it does not prove every possible GPU interleaving.",
            "The 30-second warmup precedes live transitions; this is a posed-geometry/caustic lifetime test, not a settled post-transition GI quality qualification."]}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(LIT_EXECUTABLE, type=Path)
    parser.add_argument(LIT_WORKING_DIRECTORY, type=Path)
    parser.add_argument(LIT_LOGSERVER_EXECUTABLE, type=Path)
    output = parser.add_mutually_exclusive_group(required=True)
    output.add_argument("--output-directory", type=Path, help="Use the exact evidence directory with the existing freshness checks.")
    output.add_argument("--output-root", type=Path, help="Preserve prior evidence and create a unique child directory for this run.")
    parser.add_argument(LIT_TIMEOUT, type=float, default=240)
    parser.add_argument("--analysis-only", action="store_true")
    parser.add_argument(LIT_NO_GPU_VALIDATION, dest="gpu_validation", action="store_false", default=True)
    args = parser.parse_args(argv)
    if args.analysis_only and args.output_root is not None:
        parser.error("--analysis-only requires --output-directory with existing captured evidence")
    if not args.analysis_only and (not args.executable or not args.working_directory):
        parser.error("acquisition requires an executable and working directory")
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("timeout must be positive and finite")
    try:
        if args.output_root is not None:
            root = args.output_root.resolve()
            root.mkdir(parents=True, exist_ok=True)
            args.output_directory = Path(tempfile.mkdtemp(prefix="skinned_caustic_transition_", dir=root))
            print(f"Skinned transition capture evidence: {args.output_directory}", flush=True)
        args.output_directory.mkdir(parents=True, exist_ok=True)
        if not args.analysis_only:
            for variant in VARIANTS:
                if capture(args, variant) == SKIP_EXIT_CODE:
                    return SKIP_EXIT_CODE
        result = analyze(args.output_directory)
        (args.output_directory / "manifest.json").write_text(json.dumps(result, indent=2) + "\n", encoding=LIT_UTF_8)
        print(json.dumps({"variants": VARIANTS, "samples_per_variant": SAMPLE_COUNT, "status": "passed"}))
        return 0
    except (SmokeTestError, OSError, ValueError, subprocess.SubprocessError) as error:
        print("FAIL: " + str(error), file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
