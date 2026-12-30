#!/usr/bin/env python3
"""Compare frozen full-frame or tiled reference against tiled refraction.

Acquisition never reads the framebuffer. Four balanced blocks are descriptive;
six or more can additionally use the shared paired bootstrap interval helper.
"""

import argparse
import itertools
import math
import subprocess
import sys
from pathlib import Path
from types import SimpleNamespace

from benchmark.benchmark_identity import RendererBenchmarkIdentity
from capture.outcome import SmokeTestError, SmokePrerequisiteError, write_status
from capture.reporting import write_json
from refraction.density import DEFAULT_EXTENTS, DENSITIES, EXTENTS, ROUTES, Cell, acquire, freeze, require_same_fixture_sources
from refraction.density_comparison import SCHEDULING_STRATEGIES, RefractionDensityComparison


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    for arm in ("baseline", "candidate"):
        for field in ("executable", "runtime", "logserver", "source-manifest"):
            parser.add_argument(f"--{arm}-{field}", required=True, type=Path)
        parser.add_argument(f"--{arm}-namesym", type=Path)
    parser.add_argument("--output-directory", required=True, type=Path)
    parser.add_argument("--baseline-scheduling", choices=SCHEDULING_STRATEGIES, required=True, help="Full-frame forbids baseline tile clear/classification; tiled requires those scopes on both arms for a scheduling-only comparison.")
    parser.add_argument("--blocks", type=int, default=4, help="Even balanced block count; 2 is exploratory, 4 is the default, >=6 enables paired bootstrap intervals.")
    parser.add_argument("--sample-intervals", type=int, default=12)
    parser.add_argument("--warmup-intervals", type=int, default=2)
    parser.add_argument("--warmup-minimum-frames", type=int, default=100)
    parser.add_argument("--warmup-minimum-seconds", type=float, default=0, help="Additionally discard this many seconds of sealed, target-only publication intervals before measuring.")
    parser.add_argument("--minimum-frames", type=int, default=100)
    parser.add_argument("--timeout", type=float, default=120)
    parser.add_argument("--stall-threshold-ms", type=float, default=1000, help="Reject wall callback timing if a retained frame exceeds this threshold; retain raw evidence and GPU summaries.")
    parser.add_argument("--require-clean-wall", action="store_true", help="Stop with a saved failure after any rejected wall timing trial.")
    parser.add_argument("--extent", action="append", choices=EXTENTS, help="Repeat to select extents; omission selects 960x720 and 1600x900. Explicit 1920x1080 requires a host whose target allocations are supported.")
    parser.add_argument("--coverage", action="append", type=int, choices=DENSITIES, help="Repeat to select analytical density percentages; omission selects all five.")
    parser.add_argument("--trace-route", action="append", choices=ROUTES, help="Repeat to select tracing routes; omission selects both.")
    parser.add_argument("--plan-only", action="store_true", help="Validate and freeze input identities and write the matrix plan without launching a process.")
    args = parser.parse_args(argv)
    if args.blocks < 2 or args.blocks % 2 or args.sample_intervals < 12 or args.warmup_intervals < 2 or args.minimum_frames < 1 or args.warmup_minimum_frames < 1 \
        or not math.isfinite(args.timeout) or args.timeout <= 0 or not math.isfinite(args.stall_threshold_ms) or args.stall_threshold_ms <= 0 \
        or not math.isfinite(args.warmup_minimum_seconds) or args.warmup_minimum_seconds < 0:
        parser.error("use an even block count >=2, >=12 measured intervals, >=2 warmup intervals, positive frame minima, finite positive timeout and stall threshold")
    for field, defaults in (("extent", DEFAULT_EXTENTS), ("coverage", DENSITIES), ("trace_route", ROUTES)):
        values = getattr(args, field) or list(defaults)
        if len(values) != len(set(values)):
            parser.error("duplicate matrix selection: " + field)
        setattr(args, field, values)
    args.telemetry_factory = None
    args.output_directory = args.output_directory.resolve()
    return args


def balanced_orders(blocks, cell_index=0):
    return [("baseline", "candidate") if (block + cell_index) % 2 == 0 else ("candidate", "baseline") for block in range(blocks)]


def run(args):
    arms = {name: SimpleNamespace(name=name, scheduling=args.baseline_scheduling if name == "baseline" else "tiled", **{field: getattr(args, f"{name}_{field}").resolve() if getattr(args, f"{name}_{field}") else None
        for field in ("executable", "runtime", "logserver", "namesym", "source_manifest")}) for name in ("baseline", "candidate")}
    if arms["baseline"].executable == arms["candidate"].executable or arms["baseline"].runtime == arms["candidate"].runtime:
        raise SmokeTestError("baseline and candidate must have distinct frozen executable and runtime paths")
    RendererBenchmarkIdentity.validate_arm_separation(tuple(arms.values()))
    frozen = {name: freeze(arm) for name, arm in arms.items()}
    fixture_sources = require_same_fixture_sources(frozen)
    cells = [Cell(extent, density, route) for extent, density, route in itertools.product(args.extent, args.coverage, args.trace_route)]
    args.output_directory.mkdir(parents=True, exist_ok=False)
    trials = []
    reports = {}
    try:
        trial_count = len(cells) * args.blocks * 2
        plan = {"cells": [{"key": cell.key, "extent": cell.extent, "density": cell.density, "route": cell.route, "orders": balanced_orders(args.blocks, index)} for index, cell in enumerate(cells)],
            "identities": frozen, "fixture_sources": fixture_sources, "blocks": args.blocks, "trial_count": trial_count, "minimum_interval_runtime_seconds": trial_count * (args.sample_intervals + args.warmup_intervals) * .5,
            "startup_estimate_seconds_per_trial": [5, 10], "capture": False, "validation": False, "sample_intervals": args.sample_intervals, "warmup_intervals": args.warmup_intervals,
            "warmup_minimum_frames": args.warmup_minimum_frames, "wall_stall_rejection_ms": args.stall_threshold_ms,
            "warmup_minimum_seconds": args.warmup_minimum_seconds,
            "baseline_scheduling": args.baseline_scheduling, "candidate_scheduling": "tiled", "reference_contract": RefractionDensityComparison.reference_contract(args.baseline_scheduling),
            "policy": "Balanced independent blocks; <6 blocks descriptive only; no CPU, presentation-cadence, portable, or arbitrary-scene performance inference."}
        write_json(args.output_directory / "plan.json", plan, sort_keys=True, allow_nan=False)
        print(f"Plan: {len(cells)} cells, {trial_count} trials; >= {plan['minimum_interval_runtime_seconds'] / 60:.1f} minutes of report intervals plus startup/cache preparation", flush=True)
        if args.plan_only:
            return 0
        for cell_index, cell in enumerate(cells):
            cell_trials = []
            for block, order in enumerate(balanced_orders(args.blocks, cell_index)):
                for position, name in enumerate(order):
                    arm = arms[name]
                    if freeze(arm) != frozen[name]:
                        raise SmokeTestError(f"frozen arm changed before trial: {name}")
                    print(f"Starting {cell.key} block {block + 1}/{args.blocks}: {name}", flush=True)
                    trial = acquire(args, arm, cell, block, position)
                    trials.append(trial)
                    cell_trials.append(trial)
                    if freeze(arm) != frozen[name]:
                        raise SmokeTestError(f"frozen arm changed during trial: {name}")
                    write_json(args.output_directory / "trials.json", trials, sort_keys=True, allow_nan=False)
                    if args.require_clean_wall and not trial["wall_frame"]["eligible"]:
                        raise SmokeTestError("retained GPU evidence saved but contaminated or misaligned wall timing rejects this trial")
            signatures = [trial["runtime_signature"] for trial in cell_trials]
            if any(signature != signatures[0] for signature in signatures[1:]):
                raise SmokeTestError("device, material route, analytical coverage, or tracing route changed between frozen arms")
            reports[cell.key] = {"cell": cell.key, "trials": cell_trials, "acquisition_clean": all(trial["acquisition_clean"] for trial in cell_trials), "comparison": RefractionDensityComparison.comparison(cell_trials, args.blocks, args.baseline_scheduling)}
            write_json(args.output_directory / cell.key / "report.json", reports[cell.key], sort_keys=True, allow_nan=False)
        write_json(args.output_directory / "report.json", {"acquisition_passed": True, "acquisition_clean": all(trial["acquisition_clean"] for trial in trials), "cells": reports, "trials": trials, "plan": plan}, sort_keys=True, allow_nan=False)
        print("Completed: " + str(args.output_directory / "report.json"), flush=True)
        return 0
    except (SmokeTestError, SmokePrerequisiteError, OSError, ValueError, subprocess.SubprocessError) as error:
        try:
            write_json(args.output_directory / "failure.json", {"status": "inconclusive_acquisition" if "inconclusive" in str(error) else "failed", "error": str(error), "completed_trials": len(trials)}, sort_keys=True, allow_nan=False)
        except OSError as report_error:
            write_status(f"could not write failure artifact: {report_error}")
        print("FAIL/INCONCLUSIVE: " + str(error), file=sys.stderr)
        return 77 if isinstance(error, SmokePrerequisiteError) else 1


def main(argv=None):
    args = parse_args(argv)
    try:
        return run(args)
    except (SmokeTestError, SmokePrerequisiteError, OSError, ValueError, subprocess.SubprocessError) as error:
        print("FAIL/INCONCLUSIVE: " + str(error), file=sys.stderr)
        return 77 if isinstance(error, SmokePrerequisiteError) else 1


if __name__ == "__main__":
    raise SystemExit(main())
