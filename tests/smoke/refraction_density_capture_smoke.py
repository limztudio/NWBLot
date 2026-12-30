#!/usr/bin/env python3
"""Qualify rendered glass density independently of the fixture's admission markers."""

import argparse
import json
import math
import os
import re
import subprocess
import sys
from pathlib import Path

from capture.image_codec import Bmp24Codec
from capture.outcome import (
    SKIP_EXIT_CODE,
    SmokeTestError,
    SmokePrerequisiteError,
)
from refraction.density import DEFAULT_EXTENTS, DENSITIES, EXTENTS, ROUTES, Cell
from refraction.density_capture import (
    CAPTURE_PROTOCOL,
    SANITIZED_ENVIRONMENT,
    launch_density_capture,
    selection,
)
from refraction.density_evidence import RefractionDensityEvidence
from refraction.density_image_evidence import RefractionDensityImageEvidence


def capture_cell(args, cell):
    directory = args.output_directory / cell.extent / cell.route
    directory.mkdir(parents=True, exist_ok=True)
    output, log_path = directory / f"{cell.density:03d}.bmp", directory / f"{cell.density:03d}.log"
    route = "hardware" if cell.route == "hardware" else "screen-space"
    env = os.environ.copy()
    for name in SANITIZED_ENVIRONMENT:
        env.pop(name, None)
    env.update(NWB_REFRACTION_SMOKE_DENSITY=str(cell.density), NWB_REFRACTION_SMOKE_EXTENT=cell.extent, NWB_REFRACTION_SMOKE_ENABLED="1",
        NWB_REFRACTION_SMOKE_HARDWARE="1" if cell.route == "hardware" else "0", NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS="0.016666667")
    text, extent_evidence = launch_density_capture(args, cell, output, log_path, env)
    admission = RefractionDensityEvidence.validate_fixture(text, cell)
    routes = re.findall(r"^AVBOIT refraction resolve: (hardware|screen-space)$", text.replace("\r\n", "\n"), re.MULTILINE)
    if routes != [route]:
        raise SmokeTestError("density capture requires one actual matching resolve route")
    frame = Bmp24Codec.read_bmp_24_rows(output)
    if frame[:2] != (cell.width, cell.height):
        raise SmokeTestError("captured density framebuffer dimensions differ from the requested cell")
    return frame, {"admission": admission, "image": str(output), "runtime_log": str(log_path), "actual_trace_route": route, "extent_evidence": extent_evidence}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", required=True, type=Path)
    parser.add_argument("--working-directory", required=True, type=Path)
    parser.add_argument("--output-directory", required=True, type=Path)
    parser.add_argument("--logserver-executable", type=Path)
    parser.add_argument("--extents", type=lambda text: selection(text, EXTENTS, "extents"), default=DEFAULT_EXTENTS)
    parser.add_argument("--routes", type=lambda text: selection(text, ROUTES, "routes"), default=ROUTES)
    parser.add_argument("--densities", type=lambda text: tuple(map(int, selection(text, tuple(map(str, DENSITIES)), "densities"))), default=DENSITIES)
    parser.add_argument("--frames", type=int, default=16)
    parser.add_argument("--timeout", type=float, default=120)
    parser.add_argument("--application-arg", action="append", default=[])
    args = parser.parse_args(argv)
    if args.frames <= 0 or not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("frames and timeout must be finite and positive")
    args.executable, args.working_directory = args.executable.resolve(), args.working_directory.resolve()
    args.output_directory = args.output_directory.resolve()
    args.output_directory.mkdir(parents=True, exist_ok=True)
    metrics = {}
    try:
        for extent in args.extents:
            for route in args.routes:
                cell = Cell(extent, 0, route)
                captured = capture_cell(args, cell)
                if captured is None:
                    return SKIP_EXIT_CODE
                reference, info = captured
                metrics[cell.key] = {**info, "reference": RefractionDensityImageEvidence.validate_backdrop(reference)}
                for percent in args.densities:
                    if not percent:
                        continue
                    cell = Cell(extent, percent, route)
                    captured = capture_cell(args, cell)
                    if captured is None:
                        return SKIP_EXIT_CODE
                    image, info = captured
                    metrics[cell.key] = {**info, "coverage": RefractionDensityImageEvidence.analyze_density_frame(reference, image, percent, route)}
        (args.output_directory / "density_capture_metrics.json").write_text(json.dumps({"passed": True, "capture_protocol": CAPTURE_PROTOCOL, "cells": metrics}, indent=2) + "\n", encoding="utf-8")
        print(f"PASS: independently validated rendered density in {len(metrics)} extent/route/density captures")
        return 0
    except SmokePrerequisiteError as error:
        print(f"SKIP: {error}", file=sys.stderr)
        return SKIP_EXIT_CODE
    except (SmokeTestError, OSError, subprocess.TimeoutExpired) as error:
        (args.output_directory / "density_capture_metrics.json").write_text(json.dumps({"passed": False, "capture_protocol": CAPTURE_PROTOCOL, "error": str(error), "completed_cells": metrics}, indent=2) + "\n", encoding="utf-8")
        print(f"FAIL: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
