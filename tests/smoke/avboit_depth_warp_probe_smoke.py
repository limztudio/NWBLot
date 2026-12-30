#!/usr/bin/env python3
"""Run native AVBOIT and refraction probes, including specialized dense/compact indirect routes."""

import argparse
import re
import sys
from datetime import datetime, timezone
from pathlib import Path
from types import SimpleNamespace
from uuid import uuid4

from capture.environment import build_launch_environment
from capture.outcome import SKIP_EXIT_CODE, STRICT_LOG_FAILURE_MESSAGES, SmokeTestError, SmokePrerequisiteError, WindowsDesktopUnavailableError
from capture.reporting import write_failure_report, write_json
from capture.runtime import run_self_exiting_smoke_process
from capture.validation import validate_expected_log_text

LIT_MAXIMUM_CAPTURE_TIMEOUT_SECONDS = 600.0

LIT_LOADER_PROJECT_STARTUP_COMPLETE = "Loader: project startup complete"
LIT_PASSED_CASES = "passed_cases"
LIT_EXECUTABLE = "executable"
LIT_WORKING_DIRECTORY = "working_directory"
LIT_LOGSERVER_EXECUTABLE = "logserver_executable"
LIT_AVBOIT_DEPTH_WARP_PROBE = "AVBOIT depth-warp probe"
LIT_RESULT_JSON = "result.json"
LIT_SCHEMA = "schema"
LIT_PASSED = "passed"


EXPECTED_COUNTS = (1050, 2550, 512, 4112)
MANIFEST = re.compile(r"AvboitDepthWarpProbe: manifest boundary=(\d+) exhaustive=(\d+) randomized=(\d+) total=(\d+) seed=0x6b47c2d1")
COMPLETION = re.compile(r"AvboitDepthWarpProbe: passed (\d+) cases with full LUT/control comparison and sentinel tails")
SHUTDOWN = "AvboitDepthWarpProbe: shutdown completed=1"
DUAL_READBACK_COMPLETION = "OpticalBoundsProbe: coherent GpuOwnedDualRawBuffer + GpuOwnedDualBuffer + auto-staged GpuRawBuffer/GpuBuffer/GpuConstant passed GPU validation with exact 276 word parity"
OPTICAL_COMPLETION = "OpticalBoundsProbe: passed 8 scenarios with exact CPU parity, mixed contributors, partial groups, rejection and sentinel checks"
INTEGRATION_COMPLETION = "AvboitIntegrationProbe: passed 5 phases with empty, late, partial, saturation, wrapped overflow and active-to-empty clear checks"
REFRACTION_COMPLETION = "RefractionTileProbe: passed 6 phases at 2049x2049 with 66049 tiles, production finalizer, specialized dense/compact mapping, all 32 argument bytes, all-but-one sparse boundary, queue uniqueness, 65535/65536 boundary, indirect Y tail, 25190406 pixel checks and guards"
REFRACTION_PHASE = re.compile(r"RefractionTileProbe: phase (\d+) active_tiles=(\d+) compact=(\d+)x(\d+) dense=(\d+)x(\d+) pixels=(\d+) tail_groups=(\d+) edge_lanes=(\d+) argument_bytes=(\d+)")


def validate_refraction_phases(text):
    phases = list(REFRACTION_PHASE.finditer(text))
    if len(phases) != 6:
        raise SmokeTestError("refraction tile probe requires exactly six finalized route records")
    counts = (66049, 0, 6, 65535, 65536, 66048)
    sparse = (0, 256, 256 * 257, 66048, 65534, 65535)
    for phase, match in enumerate(phases):
        count = counts[phase]
        dense = phase == 0
        compact_x = 0 if dense else min(count, 65535)
        compact_y = 1 if dense else max(1, (count + 65534) // 65535)
        dense_x, dense_y = (257, 257) if dense else (0, 1)
        active = range(count) if phase not in (2, 5) else sparse if phase == 2 else (tile for tile in range(66049) if tile != 33024)
        pixels = sum(min(8, 2049 - (tile % 257) * 8) * min(8, 2049 - (tile // 257) * 8) for tile in active)
        groups = compact_x * compact_y + dense_x * dense_y
        expected = (phase, count, compact_x, compact_y, dense_x, dense_y, pixels, groups - count, count * 64 - pixels, 32)
        if tuple(map(int, match.groups())) != expected:
            raise SmokeTestError(f"refraction tile probe phase {phase} does not match its finalized route, pixel, tail and argument contract")
    return phases


def validate_runtime_log(text, gpu_validation=True):
    required = ["GraphicsRuntime: created device '", LIT_LOADER_PROJECT_STARTUP_COMPLETE, SHUTDOWN]
    if gpu_validation:
        required.insert(0, "Loader: GPU debug validation enabled")
    validate_expected_log_text(text, required, STRICT_LOG_FAILURE_MESSAGES)
    manifests = list(MANIFEST.finditer(text))
    completions = list(COMPLETION.finditer(text))
    if len(manifests) != 1 or tuple(map(int, manifests[0].groups())) != EXPECTED_COUNTS:
        raise SmokeTestError("depth-warp probe requires exactly one matching 4112-case manifest")
    if len(completions) != 1 or int(completions[0][1]) != EXPECTED_COUNTS[-1]:
        raise SmokeTestError("depth-warp probe requires exactly one complete 4112-case success record")
    if text.count(SHUTDOWN) != 1:
        raise SmokeTestError("depth-warp probe requires exactly one successful shutdown record")
    if text.count(INTEGRATION_COMPLETION) != 1:
        raise SmokeTestError("AVBOIT integration probe requires its complete five-phase volume comparison")
    if text.count(REFRACTION_COMPLETION) != 1:
        raise SmokeTestError("refraction tile probe requires all six finalized dense, sparse, queue and pixel-visit comparisons")
    if text.count(DUAL_READBACK_COMPLETION) != 1:
        raise SmokeTestError("optical bounds probe requires exact parity for all 276 dual-buffer readback words")
    if text.count(OPTICAL_COMPLETION) != 1:
        raise SmokeTestError("optical bounds probe requires all eight production-kernel boundary scenarios")
    refraction_phases = validate_refraction_phases(text)
    if refraction_phases[-1].end() >= text.index(REFRACTION_COMPLETION):
        raise SmokeTestError("refraction tile probe completion precedes its six route records")
    startup = text.index(LIT_LOADER_PROJECT_STARTUP_COMPLETE)
    shutdown = text.index(SHUTDOWN)
    if not manifests[0].start() < startup < completions[0].start() < shutdown:
        raise SmokeTestError("depth-warp probe manifest, startup, completion and shutdown order is invalid")
    return {
        "boundary_cases": EXPECTED_COUNTS[0],
        "exhaustive_cases": EXPECTED_COUNTS[1],
        "randomized_cases": EXPECTED_COUNTS[2],
        LIT_PASSED_CASES: EXPECTED_COUNTS[3],
        "integration_phases": 5,
        "optical_bounds_scenarios": 8,
        "optical_dual_readback_words": 276,
        "refraction_tile_phases": 6,
        "refraction_tile_pixel_checks": 25190406,
        "refraction_argument_bytes": 32,
        "refraction_finalizer_and_both_specialized_variants": True,
        "gpu_validation_enabled": gpu_validation,
        "full_output_and_sentinel_validation": True,
    }


def acquire(args, output):
    launch = SimpleNamespace(
        executable=args.executable,
        working_directory=args.working_directory,
        logserver_executable=args.logserver_executable,
        no_logserver=False,
        log_port=0,
        timeout=args.timeout,
        application_arg=["--gpudbg"] if args.gpu_validation else [],
        software_vulkan="off",
    )
    environment = build_launch_environment(launch)
    write_json(output / "launch.json", { LIT_EXECUTABLE: str(args.executable), LIT_WORKING_DIRECTORY: str(args.working_directory), LIT_LOGSERVER_EXECUTABLE: str(args.logserver_executable), "application_args": launch.application_arg, "timeout_seconds": args.timeout,
    })

    def collect(code, _tail, text):
        result = validate_runtime_log(text, args.gpu_validation)
        result.update(schema=1, passed=True, exit_code=code)
        return result

    return run_self_exiting_smoke_process(
        launch,
        args.executable,
        environment,
        output,
        stage_name=LIT_AVBOIT_DEPTH_WARP_PROBE,
        timeout=args.timeout,
        timeout_message="depth-warp probe did not self-exit before timeout",
        on_collected=collect,
        require_logserver=True,
        require_logserver_message="depth-warp probe requires the configured logserver",
        cleanup_write_json=write_json,
        cleanup_label="probe",
    )


def parse_args(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--working-directory", type=Path, required=True)
    parser.add_argument("--logserver-executable", type=Path, required=True)
    parser.add_argument("--output-directory", type=Path, required=True)
    parser.add_argument("--timeout", type=float, default=120.0)
    parser.add_argument("--gpu-validation", action=argparse.BooleanOptionalAction, default=True)
    args = parser.parse_args(argv)
    for field in (LIT_EXECUTABLE, LIT_WORKING_DIRECTORY, LIT_LOGSERVER_EXECUTABLE, "output_directory"):
        setattr(args, field, getattr(args, field).resolve())
    for field in (LIT_EXECUTABLE, LIT_LOGSERVER_EXECUTABLE):
        if not getattr(args, field).is_file():
            parser.error(f"{field.replace('_', '-')} must name an existing file")
    if not args.working_directory.is_dir() or not (args.working_directory / "res").is_dir():
        parser.error("working-directory must contain the current cooked res directory")
    if not 0.0 < args.timeout <= LIT_MAXIMUM_CAPTURE_TIMEOUT_SECONDS:
        parser.error("timeout must be greater than zero and at most 600 seconds")
    return args


def main(argv=None):
    args = parse_args(argv)
    run_name = datetime.now(timezone.utc).strftime("%Y%m%dT%H%M%SZ") + "_" + uuid4().hex[:8]
    output = args.output_directory / run_name
    output.mkdir(parents=True, exist_ok=False)
    print(f"AVBOIT depth-warp probe artifacts: {output}", flush=True)
    try:
        result = acquire(args, output)
    except WindowsDesktopUnavailableError as error:
        write_failure_report(write_json, output / LIT_RESULT_JSON, {LIT_SCHEMA: 1, LIT_PASSED: False, "skipped": True, "skip_reason": str(error)})
        print(f"SKIP: {error}", file=sys.stderr, flush=True)
        return SKIP_EXIT_CODE
    except (SmokeTestError, SmokePrerequisiteError, OSError) as error:
        write_failure_report(write_json, output / LIT_RESULT_JSON, {LIT_SCHEMA: 1, LIT_PASSED: False, "error": str(error)})
        print(f"FAIL: {error}", file=sys.stderr, flush=True)
        return 1
    write_json(output / LIT_RESULT_JSON, result)
    print(f"PASS: all {result[LIT_PASSED_CASES]} native depth-warp cases matched", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
