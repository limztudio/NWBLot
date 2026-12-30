#!/usr/bin/env python3
"""Exercise real logger HTTP acceptance and recoverable storage failures."""

import argparse
import http.client
import json
import os
from pathlib import Path
import platform
import shutil
import struct
import sys
import time
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "smoke"))
from capture.logs import collect_log_delta
from capture.termination import CaptureProcessTermination
from capture.outcome import SKIP_EXIT_CODE, SmokeTestError, SmokePrerequisiteError
from capture.runtime import create_capture_backend, launch_logserver
from capture.output_reader import require_normal_process_exit


def post(port, path, body, token=None):
    connection = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
    try:
        headers = {"Content-Type": "application/octet-stream"}
        if token is not None:
            headers["Authorization"] = f"Bearer {token}"
        connection.request("POST", path, body=body, headers=headers)
        response = connection.getresponse()
        response.read()
        return response.status
    finally:
        connection.close()


def sample_telemetry():
    message = b"logger telemetry"
    text = struct.pack("<IHBBQ", 0x4E574C47, 1, 1, 0, len(message)) + message
    record = struct.pack("<IHHBIQQQ", 0x4E574254, 1, 1, 0, 7, 42, 1234, len(text)) + text
    return struct.pack("<IHHQQ", 0x4E574253, 1, 0, 1, len(record)) + record


def verify_telemetry_reports(runtime, data):
    directory = runtime / "telemetry"
    streams = list((directory / "raw").glob("*.nwbs"))
    if len(streams) != 2 or {path.read_bytes() for path in streams} != {b"invalid telemetry", data}:
        raise SmokeTestError("the original valid and invalid telemetry streams must both survive ingestion")
    raw = next(path for path in streams if path.read_bytes() == data)
    reports = directory / "reports"
    report = reports / f"{raw.stem}.json"
    timings = reports / f"{raw.stem}.perf.csv"
    if set(reports.iterdir()) != {report, timings}:
        raise SmokeTestError("a text-only event should produce just one JSON report and one timing CSV")
    document = json.loads(report.read_bytes())
    if document["eventCount"] != 1 or document["events"]["textLog"] != 1 or document["parseFailures"] != 0:
        raise SmokeTestError("the server did not report the single decoded text event")
    if document["frameRange"] != {"present": True, "min": 42, "max": 42}:
        raise SmokeTestError("the server lost the telemetry frame index")
    header = b"source,scope,publish_frame,seconds,min_seconds,max_seconds,last_seconds,sample_count,first_sample_frame,last_sample_frame\n"
    if timings.read_bytes() != header:
        raise SmokeTestError("a text-only stream should have an empty timing report with the CSV header")


def crash_archive(index):
    manifest = {
        "format": "nwb-crash-package-v1", "crash_id": f"shutdown-{index}", "application": "http-test", "version": "1",
        "build_id": "integration", "abi": "test", "platform": "linux", "reason_kind": "manual_dump", "reason_code": 0,
        "process_id": 1, "thread_id": 7, "has_exception_context": False, "fault_address": 0,
        "instruction_pointer": 0, "stack_pointer": 0, "frame_pointer": 0, "event": "manual_dump",
        "trigger_category": "integration", "trigger_expression": "", "trigger_message": "saved", "trigger_file": "",
        "trigger_line": 0, "dump_detail_mode": "small", "artifact_strategy": "unit_test", "handler_lifetime": "unit_test",
    }
    encoded = json.dumps(manifest, indent=2).encode("utf-8")
    return b"NWBCRASHPKG 1\nFILE manifest.json %d\n" % len(encoded) + encoded + b"\nEND\n"


def verify_shutdown(runtime, archives):
    text = (runtime / "logger.log").read_text(encoding="utf-8")
    if text.count("valid message\n") != 1:
        raise SmokeTestError("shutdown lost or repeated an accepted log message")
    if "owner=resolved logger fixture" not in text:
        raise SmokeTestError("the server did not expand the name symbol from its local sidecar")
    if not archives:
        return
    crashes = runtime / "crashes"
    if any((crashes / "inbox").glob("*.nwbcrashpkg")):
        raise SmokeTestError("shutdown left a completed upload in the inbox")
    if any((crashes / "invalid").glob("*.nwbcrashpkg")):
        raise SmokeTestError("an unauthorized crash upload reached archive processing")
    stored = list((crashes / "raw").glob("*.nwbcrashpkg"))
    if len(stored) != len(archives) or {item.read_bytes() for item in stored} != set(archives):
        raise SmokeTestError("chunked upload processing lost or altered a raw crash archive")
    reports = list((crashes / "packages").glob("*/server_symbolication.txt"))
    if len(reports) != len(archives):
        raise SmokeTestError("shutdown did not drain every completed crash package")
    combined = "\n".join(path.read_text(encoding="utf-8") for path in reports)
    for index in range(len(archives)):
        marker = f"crash_id=shutdown-{index}\n"
        if combined.count(marker) != 1 or text.count(marker) != 1:
            raise SmokeTestError(f"shutdown did not publish a single report and log entry for crash {index}")


def run_case(executable, root, block_storage):
    runtime = root / ("blocked" if block_storage else "stored")
    runtime.mkdir()
    staged = runtime / executable.name
    shutil.copy2(executable, staged)
    if block_storage:
        (runtime / "telemetry").write_bytes(b"not a directory")
        (runtime / "crashes").write_bytes(b"not a directory")
    identity = "_".join(f"{lane:016x}" for lane in range(1, 9))
    (runtime / "fixture.namesym").write_text(f"nwb_namesym_v1\tproducer=fixture\n{identity}\truntime\tResolved Logger Fixture\n", encoding="utf-8")
    environment = os.environ.copy()
    for variable in ("PATH", "LD_LIBRARY_PATH"):
        environment[variable] = str(executable.parent) + os.pathsep + environment.get(variable, "")
    options = SimpleNamespace(no_logserver=False, logserver_executable=str(staged), log_port=0, working_directory=runtime, timeout=10)
    process = None
    directory = baseline = pattern = None
    capture = None
    results = {}
    archives = []
    try:
        token = None if block_storage else "logger-http-fixture"
        arguments = () if token is None else ("--crash-upload-token", token)
        process, port, directory, baseline, pattern = launch_logserver(options, staged, environment, extra_arguments=arguments)
        capture = getattr(process, "_nwb_output_capture", None)
        results["malformed_message"] = post(port, "/", b"x")
        if results["malformed_message"] != 400:
            raise SmokeTestError(f"malformed message returned {results['malformed_message']}, expected 400")
        encoding = "utf-16-le" if platform.system() == "Windows" else "utf-8"
        payload = struct.pack("<qB", 0, 1) + f"valid message\nowner={identity}\0".encode(encoding)
        results["oversized_message"] = post(port, "/", b"x" * (1024 * 1024 + 1))
        if results["oversized_message"] != 413:
            raise SmokeTestError(f"oversized message returned {results['oversized_message']}, expected 413")
        results["valid_message"] = post(port, "/", payload)
        if results["valid_message"] != 200:
            raise SmokeTestError(f"valid message returned {results['valid_message']}, expected 200")
        results["empty_telemetry"] = post(port, "/telemetry", b"")
        if results["empty_telemetry"] != 400:
            raise SmokeTestError(f"empty telemetry returned {results['empty_telemetry']}, expected 400")
        results["invalid_telemetry"] = post(port, "/telemetry", b"invalid telemetry")
        expected_telemetry = 503 if block_storage else 200
        if results["invalid_telemetry"] != expected_telemetry:
            raise SmokeTestError(f"telemetry returned {results['invalid_telemetry']}, expected {expected_telemetry}")
        if block_storage:
            results["unwritable_crash"] = post(port, "/crash", b"crash")
            if results["unwritable_crash"] != 503:
                raise SmokeTestError(f"unwritable crash returned {results['unwritable_crash']}, expected 503")
        else:
            data = sample_telemetry()
            results["valid_telemetry"] = post(port, "/telemetry", data)
            if results["valid_telemetry"] != 200:
                raise SmokeTestError(f"valid telemetry returned {results['valid_telemetry']}, expected 200")
            verify_telemetry_reports(runtime, data)
            results["unauthorized_crash"] = post(port, "/crash", b"denied")
            if results["unauthorized_crash"] != 401:
                raise SmokeTestError("the server accepted a crash upload without its configured token")
            for index in range(4):
                archive = crash_archive(index)
                chunks = [archive[offset:offset + 53] for offset in range(0, len(archive), 53)]
                status = post(port, "/crash", chunks, token)
                if status != 200:
                    raise SmokeTestError(f"chunked crash upload returned {status}, expected 200")
                archives.append(archive)
            results["completed_crashes"] = len(archives)
    finally:
        if process is not None:
            exit_code, tail = CaptureProcessTermination.terminate_process(process, "logger HTTP test", preserve_capture=True)
            if capture is not None and capture.path.exists():
                shutil.copy2(capture.path, runtime / "process_output.log")
            require_normal_process_exit(exit_code, tail, "logger HTTP test")
        if directory is not None:
            (runtime / "logger.log").write_text(collect_log_delta(directory, baseline, pattern), encoding="utf-8")
    verify_shutdown(runtime, archives)
    return results


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", required=True, type=Path)
    parser.add_argument("--output-directory", required=True, type=Path)
    args = parser.parse_args()
    try:
        backend = create_capture_backend()
        backend.close()
    except SmokePrerequisiteError as error:
        print(f"SKIP: {error}")
        return SKIP_EXIT_CODE
    executable = args.executable.resolve(strict=True)
    args.output_directory.mkdir(parents=True, exist_ok=True)
    root = args.output_directory / f"run_{time.time_ns()}_{os.getpid()}"
    root.mkdir()
    results = {"stored": run_case(executable, root, False), "blocked": run_case(executable, root, True)}
    (root / "results.json").write_text(json.dumps(results, indent=2) + "\n", encoding="utf-8")
    print(f"PASS: logger HTTP rejection and storage status verified; evidence: {root}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
