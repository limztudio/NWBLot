#!/usr/bin/env python3
"""Capture actual complex-refraction cases and package an offline comparison gallery."""

import argparse
import shutil
import subprocess
import sys
import tempfile
from datetime import datetime, timezone
from pathlib import Path

from capture.outcome import SKIP_EXIT_CODE, SmokeTestError
from refraction.gallery import (
    CASES,
    COMMON_LIMIT,
    LIT_AUTOMATIC,
    LIT_CHANGED_PIXELS,
    LIT_DISABLED,
    LIT_GEOMETRY,
    VARIANT_LABELS,
    VARIANTS,
    capture,
    frame_difference,
    parse_selection,
)
from refraction.gallery_publisher import LIT_GALLERY_HTML, RefractionGalleryPublisher

LIT_IMAGE_COUNT = "image_count"


LIT_EXECUTABLE = "--executable"
LIT_WORKING_DIRECTORY = "--working-directory"
LIT_TIMEOUT = "--timeout"
LIT_LOGSERVER_EXECUTABLE = "--logserver-executable"

LIT_LIMITS = "limits"
LIT_CASES = "cases"
LIT_CAPTURES = "captures"
LIT_FILE = "file"
LIT_DEFAULT_SELECTION_HELP = "Comma-separated selection; defaults to all: "
LIT_VARIANTS = "variants"
LIT_ID = "id"
LIT_MAIN = "__main__"
LIT_STORE_TRUE = "store_true"
LIT_APPEND = "append"


def stage_logserver(executable, output_directory):
    executable = executable.resolve()
    runtime = Path(tempfile.mkdtemp(prefix="logserver_", dir=output_directory))
    staged = runtime / executable.name
    try:
        shutil.copy2(executable, staged)
        symbols = executable.with_suffix(".pdb")
        try:
            symbols.stat()
        except FileNotFoundError:
            pass
        else:
            shutil.copy2(symbols, runtime / symbols.name)
        for symbols in executable.parent.glob("*.namesym"):
            if symbols.is_file():
                shutil.copy2(symbols, runtime / symbols.name)
    except OSError as error:
        raise SmokeTestError(f"could not stage logserver; files remain in '{runtime}': {error}") from error
    return staged, executable.parent


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(LIT_EXECUTABLE, type=Path, required=True)
    parser.add_argument(LIT_WORKING_DIRECTORY, type=Path, required=True)
    parser.add_argument("--output-directory", type=Path, required=True)
    parser.add_argument(LIT_LOGSERVER_EXECUTABLE, type=Path)
    parser.add_argument("--cases", type=lambda value: parse_selection(value, CASES, LIT_CASES), default=tuple(CASES), help=LIT_DEFAULT_SELECTION_HELP + ", ".join(CASES))
    parser.add_argument("--variants", type=lambda value: parse_selection(value, VARIANTS, LIT_VARIANTS), default=VARIANTS, help=LIT_DEFAULT_SELECTION_HELP + ", ".join(VARIANTS))
    parser.add_argument("--frames", type=int, default=16)
    parser.add_argument(LIT_TIMEOUT, type=float, default=60.0, help="Capture timeout in seconds for each child run.")
    parser.add_argument("--require-hardware", action=LIT_STORE_TRUE)
    parser.add_argument("--application-arg", action=LIT_APPEND, default=[])
    args = parser.parse_args(argv)
    if args.frames <= 0 or args.timeout <= 0:
        parser.error("frames and timeout must be positive")
    args.output_directory = args.output_directory.resolve()
    return args


def main(argv):
    args = parse_args(argv)
    args.output_directory.mkdir(parents=True, exist_ok=True)
    labels = dict(VARIANT_LABELS)
    if args.require_hardware:
        labels[LIT_AUTOMATIC] = "Hardware RT (per-pixel fallback allowed)"
    manifest = { "captured_at": datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M UTC"), "frames": args.frames, "hardware_required": args.require_hardware, "application_args": list(args.application_arg),
        LIT_VARIANTS: list(args.variants), "variant_labels": labels, LIT_LIMITS: COMMON_LIMIT, LIT_IMAGE_COUNT: len(args.cases) * len(args.variants), LIT_CASES: [],
        "validation": "Strict runtime logs, successful route dispatch, normal shutdown, nontrivial frames, and visible changes when a disabled baseline is present.", }
    try:
        args.logserver_library_directory = None
        if args.logserver_executable:
            args.logserver_executable, args.logserver_library_directory = stage_logserver(args.logserver_executable, args.output_directory)
        for case_id in args.cases:
            title, description, note = CASES[case_id]
            entry = {LIT_ID: case_id, "title": title, "description": description, "note": note, LIT_CAPTURES: []}
            frames = {}
            for variant in args.variants:
                frame = capture(args, case_id, variant)
                if frame is None:
                    print(f"SKIP: framebuffer capture unavailable for {case_id}/{variant}", file=sys.stderr)
                    return SKIP_EXIT_CODE
                frames[variant] = frame
                entry[LIT_CAPTURES].append({LIT_ID: variant, LIT_FILE: f"{case_id}_{variant}.bmp"})
            if LIT_DISABLED in frames:
                for captured in entry[LIT_CAPTURES]:
                    variant = captured[LIT_ID]
                    if variant in (LIT_DISABLED, LIT_GEOMETRY):
                        continue
                    metrics = frame_difference(frames[LIT_DISABLED], frames[variant])
                    captured["difference"] = metrics
                    if metrics[LIT_CHANGED_PIXELS] < 64:
                        raise SmokeTestError(f"{case_id}/{variant}: fewer than 64 pixels changed from disabled baseline; expected a visible scene effect")
            manifest[LIT_CASES].append(entry)
            del frames
        RefractionGalleryPublisher.write(args.output_directory, manifest)
        print(f"PASS: {manifest[LIT_IMAGE_COUNT]} actual captures; offline gallery: {args.output_directory / LIT_GALLERY_HTML}", flush=True)
        return 0
    except (OSError, SmokeTestError, subprocess.TimeoutExpired) as exc:
        print(f"FAIL: {exc}", file=sys.stderr)
        return 1


if __name__ == LIT_MAIN:
    raise SystemExit(main(sys.argv[1:]))
