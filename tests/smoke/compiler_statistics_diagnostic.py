"""Offline compiler-statistics validation and exact successful-frame join; no acquisition."""

import argparse
import hashlib
import json
import sys
from pathlib import Path

from benchmark.compiler_statistics_rows import (
    LIMITS,
    LIT_APPEND,
    LIT_INPUTS,
    LIT_LIMITS,
    LIT_MAIN,
    LIT_LINE_FEED,
    LIT_PATH,
    LIT_STATUS,
    LIT_UTF_8,
    CompilerStatisticsRows,
)
from benchmark.gather_contract import WORKLOADS
from benchmark.sources import runner_source_paths
from capture.outcome import SmokeTestError


def file_snapshot(path):
    path = path.resolve(strict=True)
    data = path.read_bytes()
    return data, {LIT_PATH: str(path), "bytes": len(data), "sha256": hashlib.sha256(data).hexdigest()}


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, allow_abbrev=False)
    parser.add_argument("--compiler-statistics", type=Path, required=True)
    parser.add_argument("--gather-result", type=Path, required=True)
    parser.add_argument("--workload", choices=WORKLOADS, required=True)
    parser.add_argument("--evidence", type=Path, action=LIT_APPEND, default=[], help="Optional frozen build/source identity evidence; hashed, not inferred as provenance")
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args(argv)
    output = args.output.resolve()
    inputs = []
    try:
        CompilerStatisticsRows.require(not output.exists(), "output must be new; existing reports are preserved")
        paths = [args.compiler_statistics, args.gather_result, *args.evidence, *runner_source_paths(__file__)]
        CompilerStatisticsRows.require(all(output != path.resolve() for path in paths), "output aliases an input")
        snapshots = [file_snapshot(path) for path in paths]
        inputs = [item[1] for item in snapshots]
        try:
            result = CompilerStatisticsRows.analyze_rows(CompilerStatisticsRows.decode_jsonl(snapshots[0][0]), CompilerStatisticsRows.decode_jsonl(snapshots[1][0]), args.workload)
            result[LIT_INPUTS] = inputs
            passed = True
        except (SmokeTestError, ValueError, UnicodeError, TypeError, KeyError, OverflowError) as error:
            result = {LIT_STATUS: "failed_diagnostic", "error": str(error), LIT_INPUTS: inputs, LIT_LIMITS: LIMITS}
            passed = False
        for frozen in inputs:
            CompilerStatisticsRows.require(file_snapshot(Path(frozen[LIT_PATH]))[1] == frozen, "input changed during validation: " + frozen[LIT_PATH])
        output.parent.mkdir(parents=True, exist_ok=True)
        with output.open("x", encoding=LIT_UTF_8, newline=LIT_LINE_FEED) as stream:
            json.dump(result, stream, indent=2, allow_nan=False)
            stream.write(LIT_LINE_FEED)
        return 0 if passed else 1
    except (SmokeTestError, OSError, ValueError) as error:
        print("FAIL: " + str(error), file=sys.stderr)
        return 1


if __name__ == LIT_MAIN:
    raise SystemExit(main())
