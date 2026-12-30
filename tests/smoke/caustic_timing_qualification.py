#!/usr/bin/env python3
"""Qualify two frozen caustic camera footprints with actual on/off framebuffer readbacks.

This is a separate correctness acquisition. It never emits or consumes benchmark timings.
The receiver mask is derived from the unchanged ground plane and conservative sphere;
the measured footprint is visible positive image gain, not an internal active-tile count.
"""

import argparse
import math
import os
import subprocess
import sys
from pathlib import Path

from benchmark.benchmark_identity import Arm, RendererBenchmarkIdentity
from benchmark.volume_identity import file_identity
from benchmark.workload_registry import RendererWorkloadRegistry, configure_environment
from capture.image_codec import Bmp24Codec
from capture.outcome import SmokeTestError
from capture.reporting import write_json
from capture.suite import (
    run_window_capture_subprocess,
    validate_gpu_debug,
    validate_output_directory_no_overlap,
)
from caustic.footprint import (
    CausticFootprint,
)
from caustic.qualification import (
    LIT_APPLICATION_ARGS,
    LIT_ARM,
    LIT_CAPTURES,
    LIT_COMMAND,
    LIT_EXECUTABLE,
    LIT_IDENTITY,
    LIT_IMAGE,
    LIT_LOG_KEY,
    LIT_LOG_EXTENSION,
    LIT_LOGSERVER,
    LIT_LOGSERVER_BINARIES,
    LIT_LOGSERVER_PATH,
    LIT_METRICS,
    LIT_OFF_SUFFIX,
    LIT_ON_SUFFIX,
    LIT_PATH,
    LIT_POLICY,
    LIT_RUNTIME,
    LIT_SCHEMA,
    LIT_SETTINGS,
    LIT_TIMEOUT_SECONDS,
    LIT_UTF_8,
    POLICY,
    SCHEMA,
    capture_command,
    measure_footprints,
    qualification_sources,
)
from caustic.workload import HEIGHT, PRESETS, WIDTH, CausticWorkload

LIT_TIMEOUT = "--timeout"
LIT_FROZEN_CAUSTIC_DEPENDENCY_CHANGED = "frozen caustic arm or logger dependency inventory changed during capture"
LIT_MAIN = "__main__"
LIT_APPEND = "append"


def validate_output_path(output, protected_roots):
    validate_output_directory_no_overlap(
        output,
        protected_roots,
        "qualification output overlaps frozen source, binary, runtime or logger inputs",
        forbid_existing=True,
        existing_message="qualification output must be new; old evidence is never replaced",
    )


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    for name in (LIT_EXECUTABLE, LIT_RUNTIME, "source-manifest", "logserver-executable", "output-directory"):
        parser.add_argument("--" + name, type=Path, required=True)
    parser.add_argument(LIT_TIMEOUT, type=float, default=90)
    parser.add_argument("--application-arg", action=LIT_APPEND, default=[])
    args = parser.parse_args(argv)
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("timeout must be finite and positive")
    for name, value in vars(args).copy().items():
        if isinstance(value, Path):
            setattr(args, name, value.resolve())
    arm = Arm("qualification", args.executable, args.runtime, args.source_manifest)
    output = args.output_directory
    owns_output = False
    try:
        validate_output_path(output, (args.executable.parent, args.runtime, args.source_manifest.parent, args.logserver_executable.parent, Path(__file__).resolve().parent))
        if not args.logserver_executable.is_file():
            raise SmokeTestError("explicit logserver executable is missing")
        identity = RendererBenchmarkIdentity.freeze_arm(arm)
        logger_binaries = RendererBenchmarkIdentity.binary_identity(args.logserver_executable)
        output.mkdir(parents=True, exist_ok=False)
        owns_output = True
        report = {LIT_SCHEMA: SCHEMA, LIT_POLICY: POLICY, LIT_ARM: identity, LIT_CAPTURES: {}, LIT_METRICS: {}, LIT_APPLICATION_ARGS: args.application_arg, **qualification_sources(),
            LIT_LOGSERVER: file_identity(args.logserver_executable), LIT_LOGSERVER_PATH: str(args.logserver_executable), LIT_LOGSERVER_BINARIES: logger_binaries, LIT_TIMEOUT_SECONDS: args.timeout}
        write_json(output / "plan.json", report, sort_keys=True, allow_nan=False)
        frames = {}
        for preset in PRESETS:
            for enabled in (True, False):
                if RendererBenchmarkIdentity.freeze_arm(arm) != identity or RendererBenchmarkIdentity.binary_identity(args.logserver_executable) != logger_binaries:
                    raise SmokeTestError(LIT_FROZEN_CAUSTIC_DEPENDENCY_CHANGED)
                key = preset + (LIT_ON_SUFFIX if enabled else LIT_OFF_SUFFIX)
                image = output / (key + ".bmp")
                workload = RendererWorkloadRegistry.workloads()["caustic-" + preset]
                env, _ = configure_environment(os.environ, workload, output / "unused.txt")
                env.pop("NWB_GPU_TIMING_FILE", None)
                settings = CausticWorkload.environment(preset, enabled)
                env.update(settings)
                command = capture_command(args, image)
                print("Qualifying actual caustic footprint: " + key, flush=True)
                run_window_capture_subprocess(command, env=env, timeout=args.timeout, failure_message=key + " actual capture failed: {code}", allow_skip=False)
                if RendererBenchmarkIdentity.freeze_arm(arm) != identity or RendererBenchmarkIdentity.binary_identity(args.logserver_executable) != logger_binaries:
                    raise SmokeTestError(LIT_FROZEN_CAUSTIC_DEPENDENCY_CHANGED)
                log = image.with_suffix(LIT_LOG_EXTENSION)
                text = log.read_text(encoding=LIT_UTF_8)
                validate_gpu_debug(text, args.application_arg)
                runtime = CausticWorkload(WIDTH, HEIGHT).validate_log(text, settings, capture=True)
                frames[key] = Bmp24Codec.read_bmp_24_rows(image)
                if frames[key][:2] != (WIDTH, HEIGHT):
                    raise SmokeTestError("actual caustic framebuffer has the wrong native extent")
                report[LIT_CAPTURES][key] = {LIT_SETTINGS: settings, LIT_RUNTIME: runtime, LIT_COMMAND: command, LIT_IMAGE: {LIT_PATH: image.name, LIT_IDENTITY: file_identity(image)}, LIT_LOG_KEY: {LIT_PATH: log.name, LIT_IDENTITY: file_identity(log)}}
                write_json(output / "captures.json", report[LIT_CAPTURES], sort_keys=True, allow_nan=False)
        analysis = CausticFootprint(POLICY, PRESETS)
        report[LIT_METRICS] = measure_footprints(analysis, frames)
        write_json(output / "measured_metrics.json", report[LIT_METRICS], sort_keys=True, allow_nan=False)
        analysis.validate_metrics(report[LIT_METRICS])
        write_json(output / "qualification.json", report, sort_keys=True, allow_nan=False)
        print("PASS: actual populated/sparse visible receiver footprints qualified", flush=True)
        return 0
    except (SmokeTestError, OSError, ValueError, subprocess.SubprocessError) as error:
        if owns_output:
            try:
                write_json(output / "failure.json", {"error": str(error)}, sort_keys=True, allow_nan=False)
            except OSError as publication_error:
                print("Failure evidence could not be published: " + str(publication_error), file=sys.stderr)
        print("FAIL: " + str(error), file=sys.stderr)
        return 1


if __name__ == LIT_MAIN:
    sys.exit(main())
