#!/usr/bin/env python3
"""Measure reflection GPU work without framebuffer readbacks or diagnostic counters.

Each interleaved block is one statistical unit. Publication-window averages and
CPU frame counts are never used as per-frame GPU timings. Correctness belongs to
the separate reflection smoke suites; this runner measures their stationary cases.
"""

from __future__ import annotations

import subprocess
import sys
from dataclasses import asdict
from functools import partial

from benchmark.experiment_statistics import PairedExperimentAnalysis
from benchmark.gpu_scopes import CONTROLS, FRAME, OBSERVED_CONTROLS
from benchmark.gpu_timing_parse import load_name_symbols
from benchmark.volume_identity import authored_volume_hashes, file_identity
from capture.outcome import SKIP_EXIT_CODE, SmokeTestError, SmokePrerequisiteError, write_status
from capture.reporting import write_failure_report, write_json
from reflection.benchmark_arguments import (
    LIT_CAPTURE,
    LIT_CONTROL_FLOOR_MS,
    LIT_FEEDBACK_LONG_MISS,
    LIT_FLOOR,
    LIT_MINIMUM_FRAME_SAMPLES,
    LIT_OFFSCREEN,
    LIT_PRACTICAL_FRACTION,
    LIT_PRACTICAL_MS,
    LIT_SAMPLE_INTERVALS,
    parse_args,
)
from reflection.experiment_analysis import ReflectionExperimentAnalysis
from reflection.gpu_coverage import DEPTH_RANGE_POLICY, KERNELS, KNOWN_SCOPES
from reflection.timing import (
    FEEDBACK_PROBE_PERIOD,
    LIT_EXECUTABLE_IDENTITY,
    LIT_MIP_COUNT,
    LIT_OPTICAL_CLEAR,
    LIT_OPTICAL_CSG_CAP,
    LIT_PATH,
    LIT_ROUGH,
    LIT_RUNTIME_ASSET_IDENTITY,
    TIMING_IN_FLIGHT_RANGES,
    run_trial,
    runtime_asset_identity,
    runtime_pipeline_cache_identity,
    variants_for,
)
from reflection.workload_qualification import ReflectionWorkloadQualification

LIT_REPORT_JSON = "report.json"
LIT_BLOCKS = "blocks"
LIT_OPTICAL_QUERIES = "optical_queries"
LIT_SCREEN_STEPS = "screen_steps"
LIT_ROUGHNESS = "roughness"
LIT_MAIN = "__main__"


def run(args):
    if not args.executable.is_file() or not args.working_directory.is_dir():
        raise SmokeTestError("executable or packed runtime working directory does not exist")
    if args.output_directory.exists() and any(args.output_directory.iterdir()):
        raise SmokeTestError("output directory must be empty; prior benchmark artifacts are never overwritten")
    args.output_directory.mkdir(parents=True, exist_ok=True)
    variants = variants_for(args.family, args.include_screen, args.include_feedback)
    orders = PairedExperimentAnalysis(args.order_seed).balanced_orders(variants, args.blocks)
    identity = file_identity(args.executable)
    qualification = ReflectionWorkloadQualification.validate_long_miss_qualification(args, identity)
    runtime_identity = runtime_asset_identity(args.working_directory)
    symbols = load_name_symbols(args.namesym, KNOWN_SCOPES)
    namesym_identity = {LIT_PATH: str(args.namesym), **file_identity(args.namesym)} if args.namesym else None
    plan = {"family": args.family, "dimensions": [args.width, args.height], LIT_BLOCKS: args.blocks, "workload_role": {LIT_FLOOR: "productive screen reflection", LIT_OFFSCREEN: "offscreen screen-miss control",
            LIT_FEEDBACK_LONG_MISS: "separately qualified costly screen misses", LIT_ROUGH: "rough estimator and filter route costs", LIT_OPTICAL_CLEAR: "bounded secondary transmission through an authored closed clear volume",
            LIT_OPTICAL_CSG_CAP: "retained CSG transmission through an analytic glass wall"}[args.family], "qualification": qualification, "orders": [[variant.name for variant in row] for row in orders], LIT_EXECUTABLE_IDENTITY: identity,
        LIT_RUNTIME_ASSET_IDENTITY: runtime_identity, "namesym_identity": namesym_identity, "authored_volume_hashes": authored_volume_hashes(args.working_directory), "runtime_pipeline_cache_initial": runtime_pipeline_cache_identity(args.working_directory),
        "runtime_resource_policy": "authored files immutable; only canonical runtime_pipeline_cache volume segments may change", "scope_decoding": "supplied namesym plus known scope hashes" if args.namesym else "known scope hashes only",
        "settings": {"ray_budget": args.ray_budget, LIT_OPTICAL_QUERIES: args.optical_queries, "history_samples": args.history_samples, LIT_ROUGHNESS: args.roughness if args.family == LIT_ROUGH else 0.0,
            "sampling_seed": args.sampling_seed, LIT_SCREEN_STEPS: args.screen_steps, "feedback_default": False, "feedback_pairs": args.include_feedback, "diagnostics": False, LIT_CAPTURE: False}, "variants": [asdict(variant) for variant in variants],
        "order_seed": args.order_seed, "analysis_seed": args.analysis_seed, "warmup_intervals": args.warmup_intervals, LIT_SAMPLE_INTERVALS: args.sample_intervals, "minimum_warmup_gpu_frames": 2 * FEEDBACK_PROBE_PERIOD if args.include_feedback else 0,
        LIT_MINIMUM_FRAME_SAMPLES: args.minimum_frame_samples, LIT_MIP_COUNT: args.mip_count, "timing_in_flight_ranges": TIMING_IN_FLIGHT_RANGES, "inference": "paired independent blocks; percentile bootstrap 95% CI of mean; no FPS inference",
        "multiplicity": "per-comparison intervals; no family-wide confidence claim", "correctness": "separate diagnostics-on reflection suites must pass for this build",
        "external_controls": "same physical GPU, power state and mesh route; no concurrent GPU jobs or builds", "feature_cost": "increment above current Disabled route, which retains shared infrastructure/classification",
        "primary_scope": FRAME, "control_scopes": CONTROLS, "observed_control_scopes": OBSERVED_CONTROLS, "depth_scope": DEPTH_RANGE_POLICY,
        "temporal_scope": "one dispatch per stable reused frame when history_samples > 1; zero at cap 1", LIT_PRACTICAL_MS: args.practical_ms, LIT_PRACTICAL_FRACTION: args.practical_fraction, LIT_CONTROL_FLOOR_MS: args.control_floor_ms}
    write_json(args.output_directory / "plan.json", plan, sort_keys=True, allow_nan=False)
    trials = []
    try:
        for block, order in enumerate(orders):
            for position, variant in enumerate(order):
                if runtime_asset_identity(args.working_directory) != runtime_identity:
                    raise SmokeTestError("packed runtime resources changed between trials")
                write_status(f"benchmark block {block + 1}/{args.blocks}: {variant.name}")
                trials.append(run_trial(args, variant, block, position, symbols, identity))
                write_json(args.output_directory / "trials.json", trials, sort_keys=True, allow_nan=False)
        comparisons = ReflectionExperimentAnalysis(FRAME, KERNELS, CONTROLS, args.practical_ms, args.practical_fraction, args.control_floor_ms, args.analysis_seed).compare(trials, variants)
        write_json(args.output_directory / LIT_REPORT_JSON, {"plan": plan, "trials": trials, "comparisons": comparisons}, sort_keys=True, allow_nan=False)
        write_status(f"GPU benchmark complete: {args.output_directory / LIT_REPORT_JSON}")
        return 0
    except (SmokeTestError, SmokePrerequisiteError, OSError, subprocess.SubprocessError) as error:
        write_failure_report(partial(write_json, sort_keys=True, allow_nan=False), args.output_directory / "failure.json", {"error": str(error), "completed_trials": len(trials)})
        raise


def main(argv=None):
    try:
        return run(parse_args(sys.argv[1:] if argv is None else argv, description=__doc__))
    except SmokePrerequisiteError as error:
        write_status(f"SKIP: {error}")
        return SKIP_EXIT_CODE
    except (SmokeTestError, OSError, subprocess.SubprocessError) as error:
        write_status(f"FAIL: {error}")
        return 1


if __name__ == LIT_MAIN:
    sys.exit(main())
