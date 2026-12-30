#!/usr/bin/env python3
"""Compare retained CSG optical solids against matched ordinary geometry."""

import argparse
import json
import subprocess
import sys
from pathlib import Path

from capture.outcome import SKIP_EXIT_CODE, SmokeTestError
from capture.png_encoder import FramebufferPngEncoder
from reflection import optical_suite as reflection
from reflection.optical_capture import OpticalCapture
from refraction.comparison import require_refraction_distinct, require_refraction_match
from refraction.gallery import capture as capture_refraction

LIT_UTF_8 = "utf-8"
LIT_CSG_REFERENCE = "csg_reference"
LIT_AUTOMATIC = "automatic"
LIT_CSG_CAP = "csg_cap"
LIT_CSG_MIDDLE = "csg_middle"
LIT_SCREEN = "screen"
LIT_REFLECTION = "reflection"


REFLECTION_CAPTURES = tuple(OpticalCapture(name, name) for name in ("optical_csg_reference", "optical_csg_cap", "optical_csg_cavity", "optical_sliver", "optical_csg_sliver",
        "optical_sub_ulp", "optical_csg_sub_ulp", "optical_group_gap", "optical_csg_group_gap", "optical_group_gap_sub_ulp", "optical_csg_group_gap_sub_ulp", "optical_group_entry", "optical_csg_group_entry"))
REFRACTION_CAPTURES = (("csg_reference", "automatic"), ("csg_reference", "screen"), ("csg_cap", "automatic"), ("csg_cap", "screen"), ("csg_middle", "automatic"), ("csg_middle", "screen"), ("csg_uncut", "automatic"))


def run_reflection(args):
    completed, evidence = [], {}
    for spec in REFLECTION_CAPTURES:
        result = reflection.capture(args, spec)
        if result is None:
            return SKIP_EXIT_CODE
        completed.append(spec)
        evidence[spec.name] = result
    reflection.write_report(args, completed, evidence)
    metrics = reflection.analyze_suite(args.output_directory, REFLECTION_CAPTURES)
    reflection.write_report(args, completed, evidence, metrics)
    (args.output_directory / "csg_reflection_comparisons.json").write_text(json.dumps(metrics, indent=2) + "\n", encoding=LIT_UTF_8)
    print("PASS: CSG reflection wall and removed-origin containment match the physical retained slab", flush=True)
    return 0


def run_refraction(args):
    frames = {}
    for case, route in REFRACTION_CAPTURES:
        frame = capture_refraction(args, case, route)
        if frame is None:
            return SKIP_EXIT_CODE
        frames[(case, route)] = frame
        (args.output_directory / f"{case}_{route}.png").write_bytes(FramebufferPngEncoder.encode(frame))
    reference = frames[(LIT_CSG_REFERENCE, LIT_AUTOMATIC)]
    carved = frames[(LIT_CSG_CAP, LIT_AUTOMATIC)]
    metrics = { "retained_slab_matches": require_refraction_match(reference, carved), "cap_only_slab_matches": require_refraction_match(reference, frames[(LIT_CSG_MIDDLE, LIT_AUTOMATIC)]),
        "screen_entry_matches": require_refraction_match(frames[(LIT_CSG_REFERENCE, LIT_SCREEN)], frames[(LIT_CSG_CAP, LIT_SCREEN)]), "screen_cap_only_matches": require_refraction_match(frames[(LIT_CSG_REFERENCE, LIT_SCREEN)], frames[(LIT_CSG_MIDDLE, LIT_SCREEN)]),
        "original_thickness_differs": require_refraction_distinct(reference, frames[("csg_uncut", LIT_AUTOMATIC)], "uncut thickness control"),
        "screen_approximation_differs": require_refraction_distinct(carved, frames[(LIT_CSG_CAP, LIT_SCREEN)], "screen fallback control"),
        "limitations": "Automatic captures require hardware dispatch. Central retained-solid pixels compare physical entry/exit and attenuation; the screen capture is a separate approximation control.", }
    (args.output_directory / "csg_refraction_comparisons.json").write_text(json.dumps(metrics, indent=2) + "\n", encoding=LIT_UTF_8)
    print("PASS: generated CSG glass entry/exit match retained geometry in hardware and screen routes, with distinct thickness and approximation controls", flush=True)
    return 0


def parse_args(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--effect", choices=(LIT_REFLECTION, "refraction"), required=True)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--working-directory", type=Path, required=True)
    parser.add_argument("--output-directory", type=Path, required=True)
    parser.add_argument("--logserver-executable", type=Path)
    parser.add_argument("--frames", type=int, default=16)
    parser.add_argument("--timeout", type=float, default=180)
    parser.add_argument("--application-arg", action="append", default=[])
    args = parser.parse_args(argv)
    if args.frames <= 0 or args.timeout <= 0:
        parser.error("frames and timeout must be positive")
    args.require_hardware = True
    args.output_directory = args.output_directory.resolve()
    return args


def main(argv):
    args = parse_args(argv)
    args.output_directory.mkdir(parents=True, exist_ok=True)
    try:
        return run_reflection(args) if args.effect == LIT_REFLECTION else run_refraction(args)
    except (OSError, SmokeTestError, subprocess.TimeoutExpired) as exc:
        print("FAIL: " + str(exc), file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
