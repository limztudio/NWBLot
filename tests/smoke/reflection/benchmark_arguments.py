from __future__ import annotations

import argparse
import math
from pathlib import Path

from benchmark.experiment_statistics import PairedExperimentAnalysis
from reflection.timing import (
    FEEDBACK_PROBE_PERIOD,
    LIT_EXECUTABLE,
    LIT_OPTICAL_CLEAR,
    LIT_OPTICAL_CSG_CAP,
    LIT_ROUGH,
    LIT_WORKING_DIRECTORY,
    variants_for,
)

LIT_MINIMUM_WARMUP_INTERVALS = 1
LIT_FEEDBACK_LONG_MISS = "feedback_long_miss"
LIT_FLOOR = "floor"
LIT_OFFSCREEN = "offscreen"
LIT_STORE_TRUE = "store_true"
LIT_OFF = "off"
LIT_PRACTICAL_MS = "practical_ms"
LIT_PRACTICAL_FRACTION = "practical_fraction"
LIT_CONTROL_FLOOR_MS = "control_floor_ms"
LIT_SAMPLE_INTERVALS = "sample_intervals"
LIT_MINIMUM_FRAME_SAMPLES = "minimum_frame_samples"
LIT_CAPTURE = "capture"
LIT_APPEND = "append"


def parse_args(argv, *, description=None):
    parser = argparse.ArgumentParser(description=description, allow_abbrev=False)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--working-directory", type=Path, required=True)
    parser.add_argument("--output-directory", type=Path, required=True)
    parser.add_argument("--family", choices=(LIT_FLOOR, LIT_OFFSCREEN, LIT_ROUGH, LIT_FEEDBACK_LONG_MISS, LIT_OPTICAL_CLEAR, LIT_OPTICAL_CSG_CAP), default=LIT_FLOOR)
    parser.add_argument("--include-screen", action=LIT_STORE_TRUE)
    parser.add_argument("--include-feedback", action=LIT_STORE_TRUE, help="Add a matched Hybrid feedback-on trial; every ordinary route explicitly keeps feedback off.")
    parser.add_argument("--screen-steps", type=int, help="Exact matched SSR limit; default 16 for the qualified long-miss fixture, 96 otherwise.")
    parser.add_argument("--qualification", type=Path, help="Matching reflection_feedback_manifest.json; required for feedback_long_miss.")
    parser.add_argument("--blocks", type=int)
    parser.add_argument("--warmup-intervals", type=int, default=6)
    parser.add_argument("--sample-intervals", type=int, default=16)
    parser.add_argument("--minimum-frame-samples", type=int, default=100)
    parser.add_argument("--timeout", type=float, default=90.0)
    parser.add_argument("--width", type=int, default=960, help="Expected render width, verified from logs; does not resize the window.")
    parser.add_argument("--height", type=int, default=720, help="Expected render height, verified from logs; does not resize the window.")
    parser.add_argument("--ray-budget", type=int, default=2 * 960 * 720)
    parser.add_argument("--history-samples", type=int, default=16)
    parser.add_argument("--roughness", type=float, default=.4)
    parser.add_argument("--sampling-seed", type=int, default=0)
    parser.add_argument("--optical-queries", type=int, default=16)
    parser.add_argument("--order-seed", type=int, default=0)
    parser.add_argument("--analysis-seed", type=int, default=0)
    parser.add_argument("--practical-ms", type=float, default=.02)
    parser.add_argument("--practical-fraction", type=float, default=.03)
    parser.add_argument("--control-floor-ms", type=float, default=.015)
    parser.add_argument("--namesym", type=Path)
    parser.add_argument("--require-hardware", action=LIT_STORE_TRUE)
    parser.add_argument("--logserver-executable")
    parser.add_argument("--no-logserver", action=LIT_STORE_TRUE)
    parser.add_argument("--log-port", type=int, default=0)
    parser.add_argument("--application-arg", action=LIT_APPEND, default=[])
    parser.add_argument("--software-vulkan", choices=(LIT_OFF,), default=LIT_OFF)
    args = parser.parse_args(argv)
    if args.screen_steps is None:
        args.screen_steps = 16 if args.family == LIT_FEEDBACK_LONG_MISS else 96
    for name in ("timeout", LIT_PRACTICAL_MS, LIT_PRACTICAL_FRACTION, LIT_CONTROL_FLOOR_MS):
        value = getattr(args, name)
        if not math.isfinite(value) or value <= 0:
            parser.error(f"--{name.replace('_', '-')} must be finite and positive")
    for name in ("width", "height", LIT_SAMPLE_INTERVALS, LIT_MINIMUM_FRAME_SAMPLES):
        if getattr(args, name) <= 0:
            parser.error(f"--{name.replace('_', '-')} must be positive")
    if args.warmup_intervals < LIT_MINIMUM_WARMUP_INTERVALS or not 1 <= args.ray_budget <= 0xffffffff:
        parser.error("warmup intervals and nonzero u32 ray budget are required")
    if not 1 <= args.history_samples <= 256 or not 1 <= args.optical_queries <= 16:
        parser.error("history samples must be 1..256 and optical queries 1..16")
    if not 8 <= args.screen_steps <= 256:
        parser.error("screen steps must be 8..256")
    if args.include_feedback and args.minimum_frame_samples < 4 * FEEDBACK_PROBE_PERIOD:
        parser.error("feedback comparisons need at least four complete probe periods of GPU frame samples")
    if not math.isfinite(args.roughness) or not 0 < args.roughness <= 1 or not 0 <= args.sampling_seed <= 0xffffffff:
        parser.error("roughness must be finite in (0,1] and seed must be a u32")
    if any("gpudbg" in value.lower() or LIT_CAPTURE in value.lower() for value in args.application_arg):
        parser.error("validation/capture arguments are incompatible with timing")
    if args.family == LIT_ROUGH and args.include_screen:
        parser.error("--include-screen belongs to smooth route comparisons")
    for name in (LIT_EXECUTABLE, LIT_WORKING_DIRECTORY, "output_directory"):
        setattr(args, name, getattr(args, name).resolve())
    if args.namesym:
        args.namesym = args.namesym.resolve()
    if args.qualification:
        args.qualification = args.qualification.resolve()
    args.mip_count = max(args.width, args.height).bit_length()
    variants = variants_for(args.family, args.include_screen, args.include_feedback)
    cycle = len(variants) if len(variants) % 2 == 0 else 2 * len(variants)
    args.blocks = args.blocks if args.blocks is not None else max(1, math.ceil(5 / cycle)) * cycle
    PairedExperimentAnalysis(args.order_seed).balanced_orders(variants, args.blocks)
    return args
