import sys
import time
from pathlib import Path

from capture.environment import (
    LIT_RESIZE_CLIENT,
    application_capture_partial_path,
    build_launch_environment,
    prepare_application_capture_environment,
)
from capture.frame import WindowFrameCapture
from capture.image import read_bmp_24
from capture.logs import wait_for_log_drain
from capture.outcome import SmokeTestError, SmokePrerequisiteError
from capture.output_reader import (
    LIT_NWB_OUTPUT_CAPTURE,
    LIT_TESTBED,
    CaptureOutputReader,
    ensure_process_running,
    require_normal_process_exit,
)
from capture.process_output import CapturedProcessOutput
from capture.runtime import (
    LIT_BEFORE_LOG_COLLECTION,
    LIT_LOGSERVER,
    LIT_UTF_8,
    launch_logserver,
    launch_testbed,
    shutdown_logserver_and_collect,
)
from capture.termination import CaptureProcessTermination
from capture.validation import (
    validate_application_capture_log_text,
    validate_capture_for_args,
    validate_expected_log_messages,
)

LIT_SHORT_POLL_SECONDS = 0.05


def cleanup_capture_processes(testbed, handle, logserver, primary_error):
    failures = []
    retained = []
    for process, name, window in ((testbed, LIT_TESTBED, handle), (logserver, LIT_LOGSERVER, None)):
        if process is None:
            continue
        capture = getattr(process, LIT_NWB_OUTPUT_CAPTURE, None)
        if capture is not None:
            retained.append((name, capture))
        try:
            CaptureProcessTermination.terminate_process(process, name, window, preserve_capture=True)
        except Exception as error:
            failures.append((name, error))
    if primary_error is not None or failures:
        for name, capture in retained:
            CapturedProcessOutput.report_secondary_failure(f"{name} output retained at '{capture.path}'")
        for name, error in failures if primary_error is not None else failures[1:]:
            CapturedProcessOutput.report_secondary_failure(f"{name} cleanup also failed: {error}")
        if primary_error is None:
            raise failures[0][1]
        return
    for _, capture in retained:
        CapturedProcessOutput.dispose_process_output_capture(capture)


def finish_observed_output(skip_reason, observed):
    if skip_reason and observed:
        message, path = observed[0]
        raise SmokeTestError(f"capability skip also contained blocking process output '{message}' in '{path}'")
    for path in {path for _, path in observed}:
        try:
            path.unlink()
        except OSError as error:
            raise SmokeTestError(f"failed to remove process output capture '{path}': {error}") from error


def wait_for_application_capture_exit(process, output_path, timeout_seconds):
    deadline = time.monotonic() + timeout_seconds
    artifact_observed = False
    while time.monotonic() < deadline:
        artifact_observed = artifact_observed or output_path.is_file()
        exit_code = process.poll()
        if exit_code is not None:
            return exit_code, artifact_observed or output_path.is_file()
        time.sleep(LIT_SHORT_POLL_SECONDS)

    artifact_state = "was written" if artifact_observed or output_path.is_file() else "was not written"
    raise SmokeTestError(f"timed out waiting for testbed to self-exit after application capture; artifact {artifact_state}")


def launch_and_capture(args, backend):
    executable = Path(args.executable).resolve()
    if not executable.exists():
        raise SmokeTestError(f"executable does not exist: {executable}")

    env = build_launch_environment(args)
    rejected_output = tuple(getattr(args, "reject_log_message", ()))
    observed_needles = tuple(getattr(args, "skip_blocking_log_message", ()))
    observed_output = []
    logserver_process = None
    testbed_process = None
    result = None
    handle = None
    testbed_exit_code = None
    testbed_exit_tail = ""
    skip_reason = None
    try:
        logserver_process, log_port, log_directory, log_baseline, log_pattern = launch_logserver(args, executable, env)
        testbed_process = launch_testbed(args, executable, env, log_port)
        handle = backend.wait_for_window(testbed_process.pid, args.timeout, args.window_title)
        if not handle:
            exit_code = testbed_process.poll()
            if exit_code is not None:
                tail = CaptureOutputReader.read_process_tail(testbed_process)
                raise SmokeTestError(f"testbed exited before a window was visible (exit {exit_code})\n{tail}")
            raise SmokeTestError("timed out waiting for a visible testbed window")

        if getattr(args, LIT_RESIZE_CLIENT, None):
            result = WindowFrameCapture(ensure_process_running).capture_resized_window(args, backend, handle, testbed_process, log_directory, log_baseline, log_pattern,)
        else:
            time.sleep(args.settle_seconds)
            ensure_process_running(testbed_process, "before checked capture")
            result = WindowFrameCapture(ensure_process_running).capture_render_ready_window(args, backend, handle, testbed_process)
        testbed_exit_code, testbed_exit_tail = CaptureProcessTermination.terminate_process(
            testbed_process,
            LIT_TESTBED,
            handle,
            rejected_output=rejected_output,
            observed_output=observed_output,
            observed_needles=observed_needles,
            graceful_exit_timeout=args.graceful_exit_timeout
        )
        testbed_process = None
        require_normal_process_exit(testbed_exit_code, testbed_exit_tail, LIT_TESTBED)
        if logserver_process is not None:
            ensure_process_running(logserver_process, LIT_BEFORE_LOG_COLLECTION, LIT_LOGSERVER)
            logserver_exit_code, logserver_exit_tail = CaptureProcessTermination.terminate_process(logserver_process, LIT_LOGSERVER, rejected_output=rejected_output, observed_output=observed_output, observed_needles=observed_needles)
            logserver_process = None
            require_normal_process_exit(logserver_exit_code, logserver_exit_tail, LIT_LOGSERVER)
        wait_for_log_drain(log_directory, log_baseline, log_pattern)
        skip_reason = validate_expected_log_messages(log_directory, log_baseline, log_pattern, args.expect_log_message, args.reject_log_message, args.skip_log_message, args.skip_blocking_log_message,)
    finally:
        cleanup_capture_processes(testbed_process, handle, logserver_process, sys.exc_info()[1])

    finish_observed_output(skip_reason, observed_output)
    if skip_reason:
        raise SmokePrerequisiteError(skip_reason)
    return result


def launch_and_capture_application(args, *, prepare_window=None, validate=validate_capture_for_args):
    executable = Path(args.executable).resolve()
    if not executable.exists():
        raise SmokeTestError(f"executable does not exist: {executable}")

    env = prepare_application_capture_environment(args, build_launch_environment(args))
    rejected_output = tuple(getattr(args, "reject_log_message", ()))
    observed_needles = tuple(getattr(args, "skip_blocking_log_message", ()))
    observed_output = []
    partial_path = application_capture_partial_path(args.output)
    logserver_process = None
    testbed_process = None
    handle = None
    testbed_exit_code = None
    testbed_exit_tail = ""
    wait_failure = None
    artifact_observed = False
    log_text = ""
    try:
        logserver_process, log_port, log_directory, log_baseline, log_pattern = launch_logserver(args, executable, env)
        testbed_process = launch_testbed(args, executable, env, log_port)
        if prepare_window is not None:
            handle = prepare_window(testbed_process)
        try:
            testbed_exit_code, artifact_observed = wait_for_application_capture_exit(testbed_process, args.output, args.timeout)
        except SmokeTestError as error:
            wait_failure = error

        try:
            testbed_exit_code, testbed_exit_tail = CaptureProcessTermination.terminate_process(
                testbed_process,
                LIT_TESTBED,
                handle,
                rejected_output=rejected_output,
                observed_output=observed_output,
                observed_needles=observed_needles,
                graceful_exit_timeout=args.graceful_exit_timeout
            )
            testbed_process = None
            log_text = shutdown_logserver_and_collect(logserver_process, log_directory, log_baseline, log_pattern, rejected_output=rejected_output, observed_output=observed_output, observed_needles=observed_needles)
            logserver_process = None
        except Exception as cleanup_error:
            if wait_failure is None:
                raise
            CapturedProcessOutput.report_secondary_failure(f"capture cleanup failed while handling {wait_failure}: {cleanup_error}")
            raise wait_failure from cleanup_error
    finally:
        cleanup_capture_processes(testbed_process, handle, logserver_process, sys.exc_info()[1] or wait_failure)

    log_output = getattr(args, "log_output", None)
    if log_output:
        log_output.parent.mkdir(parents=True, exist_ok=True)
        log_output.write_bytes(log_text.encode(LIT_UTF_8))
    if wait_failure:
        raise wait_failure
    if testbed_exit_code != 0:
        detail = f"\n{testbed_exit_tail}" if testbed_exit_tail else ""
        raise SmokeTestError(f"testbed self-exited during application capture (exit {testbed_exit_code}){detail}")

    skip_reason = validate_application_capture_log_text(log_text, args)
    finish_observed_output(skip_reason, observed_output)
    if skip_reason:
        raise SmokePrerequisiteError(skip_reason)
    if not args.output.is_file():
        observation = " after being observed" if artifact_observed else ""
        raise SmokeTestError(f"application capture artifact '{args.output}' is missing{observation}")
    if partial_path.exists():
        raise SmokeTestError(f"application capture left incomplete artifact '{partial_path}'")

    result = read_bmp_24(args.output)
    validate(args, result)
    return result
