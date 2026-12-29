#!/usr/bin/env python3
"""Actual framebuffer optical-transport regression with independent geometric/radiometric oracles."""

import argparse
import math
import sys
import tempfile
from pathlib import Path

from reflection.optical_suite import (
    CAPTURES,
    CSG_REUSE_CAPTURES,
    DENSE_RECEIVER_CAPTURES,
    run_queue_boundary_suite,
    run_suite,
)

LIT_EXECUTABLE = "--executable"
LIT_WORKING_DIRECTORY = "--working-directory"
LIT_TIMEOUT = "--timeout"
LIT_LOGSERVER_EXECUTABLE = "--logserver-executable"
LIT_STORE_TRUE = "store_true"


def main(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(LIT_EXECUTABLE, type=Path, required=True)
    parser.add_argument(LIT_WORKING_DIRECTORY, type=Path, required=True)
    output = parser.add_mutually_exclusive_group(required=True)
    output.add_argument("--output-directory", type=Path, help="Use this exact empty evidence directory.")
    output.add_argument("--output-root", type=Path, help="Preserve prior evidence and create a unique child directory for this run.")
    parser.add_argument(LIT_LOGSERVER_EXECUTABLE, type=Path)
    parser.add_argument(LIT_TIMEOUT, type=float, default=90)
    parser.add_argument("--application-arg", action="append", default=[])
    focus = parser.add_mutually_exclusive_group()
    focus.add_argument("--queue-boundaries", action=LIT_STORE_TRUE)
    focus.add_argument("--csg-reuse", action=LIT_STORE_TRUE, help="validate closed collection reuse, open-tail retrace and unchanged query-budget exhaustion")
    focus.add_argument("--dense-receiver", action=LIT_STORE_TRUE, help="capture matched opaque receivers with eighteen closed crossings")
    args = parser.parse_args(argv)
    if not math.isfinite(args.timeout) or args.timeout <= 0:
        parser.error("timeout must be finite and positive")
    args.require_hardware = True
    if args.output_root is not None:
        root = args.output_root.resolve()
        root.mkdir(parents=True, exist_ok=True)
        args.output_directory = Path(tempfile.mkdtemp(prefix="reflection_optical_", dir=root))
        print(f"Reflection optical capture evidence: {args.output_directory}", flush=True)
    else:
        args.output_directory = args.output_directory.resolve()
    if args.output_directory.exists() and any(args.output_directory.iterdir()):
        parser.error("output directory must be empty; completed evidence is never overwritten")
    args.output_directory.mkdir(parents=True, exist_ok=True)
    if args.csg_reuse:
        return run_suite(args, CSG_REUSE_CAPTURES)
    if args.queue_boundaries:
        return run_queue_boundary_suite(args)
    return run_suite(args, DENSE_RECEIVER_CAPTURES if args.dense_receiver else CAPTURES)


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
