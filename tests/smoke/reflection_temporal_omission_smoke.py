#!/usr/bin/env python3
"""Prove cap-one temporal omission and cap-sixteen retained recording with two GPU launches.

This validates completed timing ranges and the production recording contract. It
does not perform a statistical comparison or claim a frame-time improvement.
"""
from __future__ import annotations

import argparse
import subprocess
import sys
import tempfile
from dataclasses import asdict
from functools import partial
from pathlib import Path

from benchmark.benchmark_identity import RendererBenchmarkIdentity
from benchmark.gpu_timing_parse import load_name_symbols
from benchmark.sources import runner_source_paths
from benchmark.volume_identity import file_identity
from capture.outcome import SKIP_EXIT_CODE, SmokeTestError, SmokePrerequisiteError, write_status
from capture.reporting import write_failure_report, write_json
from reflection.benchmark_arguments import parse_args as parse_benchmark_args
from reflection.gpu_coverage import KNOWN_SCOPES
from reflection.temporal_omission_evidence import (
    CAPS,
    VARIANT,
    ReflectionTemporalOmissionEvidence,
)
from reflection.timing import TIMING_IN_FLIGHT_RANGES, TrialCleanupStatus, run_trial

LIT_VARIANT = "variant"
LIT_COMPLETED_GPU_FRAMES = "completed_gpu_frames"
LIT_TESTS_SMOKE = "tests/smoke"
LIT_EXECUTABLE_OPTION = "--executable"
LIT_WORKING_DIRECTORY_OPTION = "--working-directory"
LIT_OUTPUT_DIRECTORY = "--output-directory"
LIT_LOGSERVER_EXECUTABLE_OPTION = "--logserver-executable"
LIT_ROUGH = "rough"
LIT_TIMEOUT = "--timeout"
LIT_NAMESYM = "--namesym"
LIT_BINARIES = "binaries"
LIT_RUNTIME = "runtime"
LIT_LOGSERVER = "logserver"
LIT_SOURCE = "source"
LIT_EXECUTABLE_KEY = "executable"
LIT_WORKING_DIRECTORY_KEY = "working_directory"
LIT_LOGSERVER_EXECUTABLE_KEY = "logserver_executable"
LIT_REPORT_JSON = "report.json"
LIT_MAIN = "__main__"


def source_identity(namesym):
    root = Path(__file__).resolve().parents[2]
    files = set(runner_source_paths(__file__))
    files.update((root / "impl/ecs_render/reflection").rglob("*.adhd"))
    files.add(root / "impl/ecs_render/deferred/deferred_suffix_stages.adhd")
    files.update((root / LIT_TESTS_SMOKE / "reflection").glob("*.adhd"))
    files.add(root / LIT_TESTS_SMOKE / "subsystems/reflection_smoke_subsystem.adhd")
    if namesym:
        files.add(namesym.resolve())
    return {str(path): file_identity(path) for path in sorted(files)}


def acquisition_args(args, directory, cap):
    argv = [LIT_EXECUTABLE_OPTION, str(args.executable), LIT_WORKING_DIRECTORY_OPTION, str(args.working_directory), LIT_OUTPUT_DIRECTORY, str(directory), LIT_LOGSERVER_EXECUTABLE_OPTION, str(args.logserver_executable),
        "--family", LIT_ROUGH, "--width", "960", "--height", "720", "--ray-budget", "1382400", "--optical-queries", "16", "--screen-steps", "96", "--sampling-seed", "0", "--roughness", "0.4",
        "--history-samples", str(cap), "--warmup-intervals", "2", "--sample-intervals", "6", "--minimum-frame-samples", "100", LIT_TIMEOUT, str(args.timeout), "--require-hardware"]
    if args.namesym:
        argv.extend((LIT_NAMESYM, str(args.namesym)))
    return parse_benchmark_args(argv)


def run(args):
    args.output_directory.mkdir(parents=True, exist_ok=True)
    output = Path(tempfile.mkdtemp(prefix="temporal_omission_", dir=args.output_directory))
    write_status("Temporal omission proof artifacts: " + str(output))
    trials = []
    try:
        frozen = {LIT_BINARIES: RendererBenchmarkIdentity.binary_identity(args.executable), LIT_RUNTIME: RendererBenchmarkIdentity.runtime_identity(args.working_directory), LIT_LOGSERVER: file_identity(args.logserver_executable), LIT_SOURCE: source_identity(args.namesym)}
        executable_identity = file_identity(args.executable)
        symbols = load_name_symbols(args.namesym, KNOWN_SCOPES)
        plan = {"purpose": "native temporal recording omission and active-history control; no timing inference", LIT_EXECUTABLE_KEY: str(args.executable), LIT_WORKING_DIRECTORY_KEY: str(args.working_directory),
            LIT_LOGSERVER_EXECUTABLE_KEY: str(args.logserver_executable), "frozen": frozen, LIT_VARIANT: asdict(VARIANT), "history_sample_caps": list(CAPS), "family": LIT_ROUGH,
            "dimensions": [960, 720], "roughness": .4, "sampling_seed": 0, "ray_budget": 1382400, "optical_queries": 16, "screen_steps": 96, "diagnostics": False, "capture": False, "spatial": False, "feedback": False, "fixed_delta_seconds": .016666667,
            "warmup_reports": 2, "minimum_retained_reports": 6, "minimum_gpu_frames": 100, "timeout_per_trial_seconds": args.timeout, "timing_in_flight_ranges": TIMING_IN_FLIGHT_RANGES,
            "artifact_policy": "Every invocation gets a unique directory; failed launches and all raw reports are retained."}
        write_json(output / "plan.json", plan, sort_keys=True, allow_nan=False)

        def verify_frozen():
            actual = {LIT_BINARIES: RendererBenchmarkIdentity.binary_identity(args.executable), LIT_RUNTIME: RendererBenchmarkIdentity.runtime_identity(args.working_directory), LIT_LOGSERVER: file_identity(args.logserver_executable), LIT_SOURCE: source_identity(args.namesym)}
            if actual != frozen:
                raise SmokeTestError("source, executable, dependency, authored asset, symbol, or logserver identity changed")

        evidence = []
        for position, cap in enumerate(CAPS):
            verify_frozen()
            acquisition = acquisition_args(args, output, cap)
            write_status(f"Temporal omission proof {position + 1}/2: temporal enabled, history cap {cap}")
            cleanup_status = TrialCleanupStatus()
            try:
                trial = run_trial(acquisition, VARIANT, 0, position, symbols, executable_identity, cleanup_status=cleanup_status)
            except SmokeTestError as error:
                log_path = output / f"block_00_{position:02d}_{VARIANT.name}" / "runtime.log"
                if ReflectionTemporalOmissionEvidence.hardware_skip_is_proven(error, log_path, cleanup_status):
                    verify_frozen()
                    raise SmokePrerequisiteError("hardware ray queries are unavailable; temporal omission requires the hardware route") from error
                raise
            verify_frozen()
            trials.append(trial)
            write_json(output / "trials.json", trials, sort_keys=True, allow_nan=False)
            evidence.append(ReflectionTemporalOmissionEvidence.validate_recording_evidence(trial, cap, symbols))
        write_json(output / LIT_REPORT_JSON, {"passed": True, "plan": plan, "evidence": evidence, LIT_COMPLETED_GPU_FRAMES: sum(item[LIT_COMPLETED_GPU_FRAMES] for item in evidence),
            "interpretation": "Cap one omitted all completed temporal ranges; cap sixteen retained expected coverage after warm-up. No speed comparison was performed."}, sort_keys=True, allow_nan=False)
        write_status("Temporal omission proof passed: " + str(output / LIT_REPORT_JSON))
        return 0
    except (SmokeTestError, SmokePrerequisiteError, OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        write_failure_report(partial(write_json, sort_keys=True, allow_nan=False), output / "failure.json", {"error": str(error), "completed_trials": len(trials)})
        raise


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument(LIT_EXECUTABLE_OPTION, type=Path, required=True)
    parser.add_argument(LIT_WORKING_DIRECTORY_OPTION, type=Path, required=True)
    parser.add_argument(LIT_LOGSERVER_EXECUTABLE_OPTION, type=Path, required=True)
    parser.add_argument(LIT_OUTPUT_DIRECTORY, type=Path, required=True)
    parser.add_argument(LIT_NAMESYM, type=Path)
    parser.add_argument(LIT_TIMEOUT, type=float, default=90)
    args = parser.parse_args(argv)
    for field in (LIT_EXECUTABLE_KEY, LIT_WORKING_DIRECTORY_KEY, LIT_LOGSERVER_EXECUTABLE_KEY, "output_directory", "namesym"):
        if getattr(args, field) is not None:
            setattr(args, field, getattr(args, field).resolve())
    acquisition_args(args, args.output_directory, CAPS[0])
    try:
        return run(args)
    except SmokePrerequisiteError as error:
        write_status("SKIP: " + str(error))
        return SKIP_EXIT_CODE
    except (SmokeTestError, OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
        write_status("FAIL: " + str(error))
        return 1


if __name__ == LIT_MAIN:
    sys.exit(main())
