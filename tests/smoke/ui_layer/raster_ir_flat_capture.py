#!/usr/bin/env python3

import sys
from functools import partial
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from capture.arguments import WindowCaptureArguments
from capture.outcome import (
    SKIP_EXIT_CODE,
    STRICT_LOG_FAILURE_MESSAGES,
    SmokeTestError,
    SmokePrerequisiteError,
    write_status,
)
from capture.output_reader import ensure_process_running
from capture.runtime import create_capture_backend
from capture.session import launch_and_capture_application
from capture.validation import validate_scene_expectations

LIT_RESIZE_BEFORE_CAPTURE = "--resize-before-capture"
MAX_RESIZE_DIMENSION = 16384


def _resize_request(argv):
    if LIT_RESIZE_BEFORE_CAPTURE not in argv:
        return None, argv
    index = argv.index(LIT_RESIZE_BEFORE_CAPTURE)
    if index + 2 >= len(argv):
        raise SmokeTestError("--resize-before-capture requires WIDTH HEIGHT")
    try:
        target = int(argv[index + 1]), int(argv[index + 2])
    except ValueError as error:
        raise SmokeTestError("resize dimensions must be decimal integers") from error
    if any(value < 1 or value > MAX_RESIZE_DIMENSION for value in target):
        raise SmokeTestError("resize dimensions must be between 1 and 16384")
    return target, argv[:index] + argv[index + 3:]


def _resize_window(backend, args, target, application):
    handle = backend.wait_for_window(application.pid, args.timeout, args.window_title)
    if not handle:
        ensure_process_running(application, "before the resize window appeared")
        raise SmokeTestError("custom UI resize window did not appear")
    backend.prepare_window(handle)
    if backend.client_size(handle) == target:
        raise SmokeTestError(f"window already has target client extent {target}")
    backend.resize_client(handle, *target)
    return handle


def main(argv):
    backend = None
    try:
        target, argv = _resize_request(argv)
        args = WindowCaptureArguments(STRICT_LOG_FAILURE_MESSAGES).parse_args(argv)
        if not args.application_capture:
            raise SmokeTestError("UI raster parity requires --application-capture")
        if target is None:
            result = launch_and_capture_application(args, validate=validate_scene_expectations)
        else:
            backend = create_capture_backend()
            result = launch_and_capture_application(args, prepare_window=partial(_resize_window, backend, args, target))
            if (result.width, result.height) != target:
                raise SmokeTestError(f"resized application framebuffer is {result.width}x{result.height}, expected {target}")
        write_status(f"captured application framebuffer {result.width}x{result.height} -> {args.output}")
        return 0
    except SmokePrerequisiteError as error:
        write_status(f"SKIP: {error}")
        return SKIP_EXIT_CODE
    except (SmokeTestError, OSError) as error:
        write_status(f"FAIL: {error}")
        return 1
    finally:
        if backend is not None:
            backend.close()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
