#!/usr/bin/env python3
"""Run the hardware-validated physics stress smoke test or multi-tier performance benchmark."""

import argparse
import re
import sys
from datetime import datetime, timezone
from functools import partial
from pathlib import Path
from types import SimpleNamespace
from uuid import uuid4

from capture.environment import build_launch_environment
from capture.outcome import SKIP_EXIT_CODE, STRICT_LOG_FAILURE_MESSAGES, SmokeTestError, SmokePrerequisiteError, WindowsDesktopUnavailableError
from capture.reporting import write_failure_report, write_json
from capture.runtime import run_self_exiting_smoke_process
from capture.validation import validate_expected_log_text

LIT_MAXIMUM_TIMEOUT_SECONDS = 600.0
LIT_PHYSICS_STRESS_SMOKE = "Physics stress smoke"
LIT_LOADER_PROJECT_STARTUP_COMPLETE = "Loader: project startup complete"
LIT_SHUTDOWN = "PhysicsStressSmoke: shutdown completed=1"

CASE_PATTERN = re.compile(
    r"PhysicsStressSmoke:\s+case=(\S+)\s+dyn_bodies=(\d+)\s+total_bodies=(\d+)\s+awake=(\d+)\s+"
    r"contacts=(\d+)\s+pairs=(\d+)\s+joints=(\d+)\s+islands=(\d+)\s+backend=(\S+)\s+"
    r"cpu_bodies=(\d+)\s+gpu_bodies=(\d+)\s+cpu_islands=(\d+)\s+gpu_islands=(\d+)\s+"
    r"avg_ms=([0-9.]+)\s+p50_ms=([0-9.]+)\s+p95_ms=([0-9.]+)\s+max_ms=([0-9.]+)\s+steps_per_sec=([0-9.]+)"
)
COMPLETED_PATTERN = re.compile(r"PhysicsStressSmoke:\s+completed\s+mode=(\S+)\s+cases=(\d+)")
DEVICE_PATTERN = re.compile(r"PhysicsStressSmoke:\s+device='([^']+)'\s+cpu_workers=(\d+)")


def parse_case_records(text):
    records = []
    for match in CASE_PATTERN.finditer(text):
        records.append({
            "case": match.group(1),
            "dyn_bodies": int(match.group(2)),
            "total_bodies": int(match.group(3)),
            "awake": int(match.group(4)),
            "contacts": int(match.group(5)),
            "pairs": int(match.group(6)),
            "joints": int(match.group(7)),
            "islands": int(match.group(8)),
            "backend": match.group(9),
            "cpu_bodies": int(match.group(10)),
            "gpu_bodies": int(match.group(11)),
            "cpu_islands": int(match.group(12)),
            "gpu_islands": int(match.group(13)),
            "avg_ms": float(match.group(14)),
            "p50_ms": float(match.group(15)),
            "p95_ms": float(match.group(16)),
            "max_ms": float(match.group(17)),
            "steps_per_sec": float(match.group(18)),
        })
    return records


def format_summary_table(device_name, cpu_workers, records):
    header = (
        f"Device: {device_name} | CPU Workers: {cpu_workers}\n"
        "| Case | Dyn | Awake | Contacts | Pairs | Joints | Isl | Backend | CPU b/i | GPU b/i | Avg ms | P50 ms | P95 ms | Max ms | Steps/s |\n"
        "| --- | ---: | ---: | ---: | ---: | ---: | ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |"
    )
    lines = [header]
    for r in records:
        lines.append(
            f"| {r['case']} | {r['dyn_bodies']} | {r['awake']} | {r['contacts']} | {r['pairs']} | "
            f"{r['joints']} | {r['islands']} | {r['backend']} | {r['cpu_bodies']}/{r['cpu_islands']} | "
            f"{r['gpu_bodies']}/{r['gpu_islands']} | {r['avg_ms']:.3f} | {r['p50_ms']:.3f} | "
            f"{r['p95_ms']:.3f} | {r['max_ms']:.3f} | {r['steps_per_sec']:.1f} |"
        )
    return "\n".join(lines)


def validate_runtime_log(text, mode, gpu_validation):
    required = [
        "GraphicsRuntime: created device '",
        LIT_LOADER_PROJECT_STARTUP_COMPLETE,
        LIT_SHUTDOWN,
    ]
    if gpu_validation:
        required.insert(0, "Loader: GPU debug validation enabled")
    validate_expected_log_text(text, tuple(required), STRICT_LOG_FAILURE_MESSAGES)

    if text.count(LIT_SHUTDOWN) != 1:
        raise SmokeTestError("physics stress smoke requires exactly one shutdown record")

    completed_matches = list(COMPLETED_PATTERN.finditer(text))
    if len(completed_matches) != 1:
        raise SmokeTestError("physics stress smoke requires exactly one completed summary record")
    if completed_matches[0].group(1) != mode:
        raise SmokeTestError(f"expected mode '{mode}', observed '{completed_matches[0].group(1)}'")
    expected_cases = 2 if mode == "smoke" else 12
    observed_cases = int(completed_matches[0].group(2))
    if observed_cases != expected_cases:
        raise SmokeTestError(f"expected {expected_cases} completed cases, observed {observed_cases}")

    device_match = DEVICE_PATTERN.search(text)
    if device_match is None:
        raise SmokeTestError("missing PhysicsStressSmoke device summary record")

    records = parse_case_records(text)
    if len(records) != expected_cases:
        raise SmokeTestError(f"expected {expected_cases} parsed case rows, observed {len(records)}")

    return {
        "mode": mode,
        "gpu_validation": gpu_validation,
        "device": device_match.group(1),
        "cpu_workers": int(device_match.group(2)),
        "cases": records,
    }


def acquire(args, output):
    app_args = ["--gpudbg"] if args.gpu_validation else []
    launch = SimpleNamespace(
        executable=args.executable,
        working_directory=args.working_directory,
        logserver_executable=args.logserver_executable,
        no_logserver=False,
        log_port=0,
        timeout=args.timeout,
        application_arg=app_args,
        software_vulkan="off",
    )
    environment = build_launch_environment(launch)
    environment["NWB_PHYSICS_STRESS_MODE"] = args.mode
    write_sorted_json = partial(write_json, sort_keys=True)
    write_sorted_json(
        output / "launch.json",
        {
            "executable": str(args.executable),
            "working_directory": str(args.working_directory),
            "logserver_executable": str(args.logserver_executable),
            "mode": args.mode,
            "gpu_validation": args.gpu_validation,
            "timeout_seconds": args.timeout,
        },
    )

    def collect(code, _tail, text):
        result = validate_runtime_log(text, args.mode, args.gpu_validation)
        result.update(schema=1, passed=True, exit_code=code)
        return result

    return run_self_exiting_smoke_process(
        launch,
        args.executable,
        environment,
        output,
        stage_name=LIT_PHYSICS_STRESS_SMOKE,
        timeout=args.timeout,
        timeout_message="physics stress smoke did not self-exit before timeout",
        on_collected=collect,
        require_logserver=True,
        require_logserver_message="physics stress smoke requires the configured logserver",
        cleanup_write_json=write_sorted_json,
    )


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--working-directory", type=Path, required=True)
    parser.add_argument("--logserver-executable", type=Path, required=True)
    parser.add_argument("--output-directory", type=Path, required=True)
    parser.add_argument("--mode", choices=("smoke", "benchmark"), default="smoke")
    gpu_group = parser.add_mutually_exclusive_group()
    gpu_group.add_argument("--gpu-validation", dest="gpu_validation", action="store_true")
    gpu_group.add_argument("--no-gpu-validation", dest="gpu_validation", action="store_false")
    parser.set_defaults(gpu_validation=True)
    parser.add_argument("--timeout", type=float, default=180.0)
    args = parser.parse_args(argv)
    for field in ("executable", "working_directory", "logserver_executable", "output_directory"):
        setattr(args, field, getattr(args, field).resolve())
    for field in ("executable", "logserver_executable"):
        if not getattr(args, field).is_file():
            parser.error(f"{field.replace('_', '-')} must name an existing file")
    if not args.working_directory.is_dir() or not (args.working_directory / "res").is_dir():
        parser.error("working-directory must contain the current cooked res directory")
    if not 0.0 < args.timeout <= LIT_MAXIMUM_TIMEOUT_SECONDS:
        parser.error("timeout must be greater than zero and at most 600 seconds")
    return args


def main(argv=None):
    args = parse_args(argv)
    run_name = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + "_" + uuid4().hex[:8]
    output = args.output_directory / run_name
    output.mkdir(parents=True, exist_ok=False)
    print(f"Physics stress artifacts: {output}", flush=True)
    write_sorted_json = partial(write_json, sort_keys=True)
    try:
        result = acquire(args, output)
    except WindowsDesktopUnavailableError as error:
        write_failure_report(write_sorted_json, output / "result.json", {"schema": 1, "passed": False, "skipped": True, "skip_reason": str(error)})
        print(f"SKIP: {error}", file=sys.stderr, flush=True)
        return SKIP_EXIT_CODE
    except (SmokeTestError, SmokePrerequisiteError, OSError) as error:
        write_failure_report(write_sorted_json, output / "result.json", {"schema": 1, "passed": False, "error": str(error)})
        print(f"FAIL: {error}", file=sys.stderr, flush=True)
        return 1
    write_sorted_json(output / "result.json", result)
    print(format_summary_table(result["device"], result["cpu_workers"], result["cases"]), flush=True)
    print(f"PASS: physics stress {result['mode']} completed ({len(result['cases'])} cases)", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
