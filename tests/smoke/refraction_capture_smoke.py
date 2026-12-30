#!/usr/bin/env python3
"""Validate clear-glass distortion and AVBOIT foreground preservation using real frames."""

import argparse
import json
import os
import subprocess
import sys
from pathlib import Path

from capture.image_codec import Bmp24Codec
from capture.outcome import SKIP_EXIT_CODE, SmokeTestError
from capture.suite import add_capture_suite_arguments
from refraction.image_evidence import LIT_LINE_FEED, compare_refraction_frames

LIT_CAPTURE_TIMEOUT_MARGIN_SECONDS = 30

LIT_ENABLED_FLAG = "1"
LIT_DISABLED_FLAG = "0"


LIT_EXECUTABLE = "--executable"
LIT_WORKING_DIRECTORY = "--working-directory"
LIT_TIMEOUT = "--timeout"
LIT_EXPECT_LOG_MESSAGE = "--expect-log-message"
LIT_DISABLED = "disabled"
LIT_LOGSERVER_EXECUTABLE = "--logserver-executable"
LIT_AVBOIT_REFRACTION_RESOLVE = "AVBOIT refraction resolve:"
LIT_MAIN = "__main__"
LIT_UTF_8 = "utf-8"
LIT_STORE_TRUE = "store_true"


def capture_variant(args, name, enabled, hardware, expected_dispatch):
    path = args.output_directory / f"refraction_{name}.bmp"
    command = [sys.executable, str(Path(__file__).with_name("window_capture_smoke.py")), LIT_EXECUTABLE, str(args.executable), LIT_WORKING_DIRECTORY, str(args.working_directory),
        "--output", str(path), "--log-output", str(path.with_suffix(".log")), "--application-capture", "--application-capture-frame-count", str(args.frames), LIT_TIMEOUT, str(args.timeout),
        LIT_EXPECT_LOG_MESSAGE, "RefractionSmokeProject: zero-coverage clear sphere + opaque stripes + foreground/background AVBOIT panels created", LIT_EXPECT_LOG_MESSAGE, "RefractionSmokeProject: refraction " + ("enabled" if enabled else LIT_DISABLED),
        LIT_EXPECT_LOG_MESSAGE, "RefractionSmokeProject: shutdown",]
    if args.logserver_executable:
        command += [LIT_LOGSERVER_EXECUTABLE, str(args.logserver_executable)]
    else:
        command += ["--no-logserver"]
    if expected_dispatch:
        command += [LIT_EXPECT_LOG_MESSAGE, expected_dispatch]
    else:
        command += ["--reject-log-message", LIT_AVBOIT_REFRACTION_RESOLVE]
    for argument in args.application_arg:
        command.append("--application-arg=" + argument)

    env = os.environ.copy()
    env.pop("NWB_REFRACTION_SMOKE_CASE", None)
    env.pop("NWB_REFRACTION_SMOKE_GEOMETRY", None)
    env.pop("NWB_REFRACTION_SMOKE_LIFECYCLE", None)
    env.pop("NWB_REFRACTION_SMOKE_EXTENT", None)
    env.pop("NWB_REFRACTION_SMOKE_TIMING", None)
    env.pop("NWB_REFRACTION_SMOKE_DENSITY", None)
    env.pop("NWB_REFRACTION_FRAME_GRAPH_SNAPSHOT_PATH", None)
    env["NWB_REFRACTION_SMOKE_ENABLED"] = LIT_ENABLED_FLAG if enabled else LIT_DISABLED_FLAG
    env["NWB_REFRACTION_SMOKE_HARDWARE"] = LIT_ENABLED_FLAG if hardware else LIT_DISABLED_FLAG
    env["NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS"] = "0.016666667"
    env.pop("NWB_RENDERER_BASELINE_CAPTURE_FREEZE_FRAME", None)
    result = subprocess.run(command, env=env, check=False, timeout=args.timeout + LIT_CAPTURE_TIMEOUT_MARGIN_SECONDS)
    if result.returncode == SKIP_EXIT_CODE:
        return None
    if result.returncode != 0:
        raise SmokeTestError(f"refraction {name} capture failed with exit {result.returncode}")
    return Bmp24Codec.read_bmp_24_rows(path)


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    add_capture_suite_arguments(parser, default_timeout=60.0)
    parser.add_argument("--frames", type=int, default=16)
    parser.add_argument("--require-hardware", action=LIT_STORE_TRUE, help="Require actual hardware ray-query dispatch in the automatic variant.")
    args = parser.parse_args(argv)
    if args.frames <= 0 or args.timeout <= 0:
        parser.error("frames and timeout must be positive")
    args.output_directory = args.output_directory.resolve()
    return args


def main(argv):
    args = parse_args(argv)
    args.output_directory.mkdir(parents=True, exist_ok=True)
    try:
        baseline = capture_variant(args, LIT_DISABLED, False, True, None)
        if baseline is None:
            return SKIP_EXIT_CODE
        metrics = {}
        for name, hardware, diagnostic in (("automatic", True, "AVBOIT refraction resolve: hardware" if args.require_hardware else LIT_AVBOIT_REFRACTION_RESOLVE), ("screen_space", False, "AVBOIT refraction resolve: screen-space"),):
            result = capture_variant(args, name, True, hardware, diagnostic)
            if result is None:
                return SKIP_EXIT_CODE
            metrics[name] = compare_refraction_frames(baseline, result)
            width, height, rows = result
            difference = [[tuple(min(abs(a - b) * 3, 255) for a, b in zip(before, after)) for before, after in zip(reference_row, output_row)] for reference_row, output_row in zip(baseline[2], rows)]
            Bmp24Codec.write_bmp_24(args.output_directory / f"refraction_{name}_difference.bmp", width, height, difference)
        (args.output_directory / "refraction_metrics.json").write_text(json.dumps(metrics, indent=2) + LIT_LINE_FEED, encoding=LIT_UTF_8)
        print("PASS: clear-glass displacement, foreground AVBOIT preservation, exterior stability, and both resolve routes\n" + json.dumps(metrics, indent=2))
        return 0
    except (SmokeTestError, subprocess.TimeoutExpired) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1


if __name__ == LIT_MAIN:
    raise SystemExit(main(sys.argv[1:]))
