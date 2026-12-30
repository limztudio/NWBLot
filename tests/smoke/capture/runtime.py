import platform
import secrets
import subprocess
import sys
from pathlib import Path

_REPO_ROOT = str(Path(__file__).resolve().parents[3])
if _REPO_ROOT not in sys.path:
    sys.path.insert(0, _REPO_ROOT)

from capture.environment import executable_sibling
from capture.logs import collect_log_delta, logserver_scope, snapshot_log_files, standalone_log_pattern, wait_for_log_drain
from capture.outcome import SmokeTestError, SmokePrerequisiteError, write_status
from capture.output_reader import LIT_NWB_OUTPUT_CAPTURE, LIT_TESTBED, ensure_process_running, require_normal_process_exit
from capture.process_output import CapturedProcessOutput
from capture.reporting import write_failure_report, write_json
from capture.termination import CaptureProcessTermination
from capture.win32 import WindowsCapture
from capture.x11 import LinuxX11Capture
from launcher.readiness import READINESS_NOTIFY_PORT_OPTION, READINESS_OPTION, ReadinessChannel, ReadinessError

LIT_LOGSERVER_START_TIMEOUT_SECONDS = 10.0
LIT_UTF_8 = "utf-8"
LIT_WINDOWS = "Windows"
LIT_LINUX = "Linux"
LIT_LOGSERVER = "logserver"
LIT_LOG_PORT_OPTION = "-p"
LIT_LOG_ADDRESS_OPTION = "-a"
LIT_BEFORE_LOG_COLLECTION = "before log collection"


def finish_logserver_cleanup(logserver, output, errors, primary_failure, terminate, write_report):
    try:
        terminate(logserver, LIT_LOGSERVER)
    except Exception as error:
        errors.append(f"logger cleanup: {error}")
    if errors:
        write_status("; ".join(errors))
        write_failure_report(write_report, output / "cleanup_error.json", {"errors": errors})
        if not primary_failure:
            raise SmokeTestError("; ".join(errors))


def run_self_exiting_smoke_process(
    launch,
    executable,
    environment,
    output,
    *,
    stage_name,
    timeout,
    timeout_message,
    on_collected,
    require_logserver=False,
    require_logserver_message="configured logserver is required",
    cleanup_write_json=None,
    on_setup=None,
    wait_for_completion=None,
    on_before_cleanup=None,
    on_cleanup=None,
    cleanup_error_writer=None,
    cleanup_label="process",
    log_collection_label="failure log collection",
):
    process = logserver = log_directory = handle = None
    baseline, pattern = {}, ""
    collected = False
    try:
        if on_setup is not None:
            on_setup()
        logserver, port, log_directory, baseline, pattern = launch_logserver(launch, executable, environment)
        if require_logserver and logserver is None:
            raise SmokeTestError(require_logserver_message)
        process = launch_testbed(launch, executable, environment, port)
        if wait_for_completion is not None:
            handle = wait_for_completion(process, log_directory, baseline, pattern)
        else:
            try:
                process.wait(timeout=timeout)
            except subprocess.TimeoutExpired as error:
                raise SmokeTestError(timeout_message) from error
        code, tail = CaptureProcessTermination.terminate_process(process, stage_name, handle)
        process = None
        (output / "process_tail.txt").write_text(tail, encoding=LIT_UTF_8)
        require_normal_process_exit(code, tail, stage_name)
        text = shutdown_logserver_and_collect(logserver, log_directory, baseline, pattern)
        logserver = None
        collected = True
        (output / "runtime.log").write_text(text, encoding=LIT_UTF_8)
        return on_collected(code, tail, text)
    finally:
        primary_failure = sys.exc_info()[0] is not None
        errors = []
        if on_before_cleanup is not None:
            on_before_cleanup(errors)
        if process is not None:
            try:
                _, tail = CaptureProcessTermination.terminate_process(process, stage_name, handle)
                (output / "process_tail.txt").write_text(tail, encoding=LIT_UTF_8)
            except Exception as error:
                errors.append(f"{cleanup_label} cleanup: {error}")
        if not collected and log_directory is not None:
            try:
                text = shutdown_logserver_and_collect(logserver, log_directory, baseline, pattern)
                (output / "runtime.log").write_text(text, encoding=LIT_UTF_8)
                logserver = None
            except Exception as error:
                errors.append(f"{log_collection_label}: {error}")
        if on_cleanup is None and cleanup_error_writer is None:
            finish_logserver_cleanup(logserver, output, errors, primary_failure, CaptureProcessTermination.terminate_process, cleanup_write_json or write_json)
        else:
            try:
                CaptureProcessTermination.terminate_process(logserver, LIT_LOGSERVER)
            except Exception as error:
                errors.append(f"logger cleanup: {error}")
            if on_cleanup is not None:
                on_cleanup(errors)
            if errors:
                write_status("; ".join(errors))
                if cleanup_error_writer is not None:
                    try:
                        cleanup_error_writer(output, errors)
                    except OSError as error:
                        write_status(f"could not write cleanup error artifact: {error}")
                else:
                    write_failure_report(cleanup_write_json or write_json, output / "cleanup_error.json", {"errors": errors})
                if not primary_failure:
                    raise SmokeTestError("; ".join(errors))


def create_capture_backend():
    system = platform.system()
    if system == LIT_LINUX:
        return LinuxX11Capture()
    if system == LIT_WINDOWS:
        return WindowsCapture()
    raise SmokePrerequisiteError(f"window handle capture is not implemented for {system}")


def wait_for_tcp_port(channel, timeout_seconds, process, token):
    try:
        return channel.wait(token, timeout_seconds, process)
    except ReadinessError as error:
        raise SmokeTestError(str(error)) from error


def launch_logserver(args, executable, env, *, extra_arguments=()):
    logserver = None
    if not args.no_logserver:
        logserver = Path(args.logserver_executable).resolve() if args.logserver_executable else executable_sibling(executable, LIT_LOGSERVER)
        if not logserver:
            write_status("INFO: logserver executable was not found; using standalone loader logs")
    if not logserver:
        log_directory = executable.resolve().parent
        log_pattern = standalone_log_pattern(executable)
        return None, None, log_directory, snapshot_log_files(log_directory, log_pattern), log_pattern

    log_directory = logserver.resolve().parent
    log_baseline = snapshot_log_files(log_directory, "logserver_*.log")
    requested_port = args.log_port if args.log_port else 0
    token = secrets.token_hex(16)
    with ReadinessChannel() as readiness_channel:
        process = CapturedProcessOutput.launch_captured_process(
            [str(logserver), LIT_LOG_PORT_OPTION, str(requested_port), READINESS_OPTION, token, READINESS_NOTIFY_PORT_OPTION, str(readiness_channel.port), *extra_arguments],
            args.working_directory,
            env,
            LIT_LOGSERVER,
        )
        try:
            port = wait_for_tcp_port(readiness_channel, min(args.timeout, LIT_LOGSERVER_START_TIMEOUT_SECONDS), process, token)
        except BaseException as error:
            capture = getattr(process, LIT_NWB_OUTPUT_CAPTURE, None)
            try:
                _, tail = CaptureProcessTermination.terminate_process(process, LIT_LOGSERVER, preserve_capture=True)
                if capture is not None:
                    CapturedProcessOutput.report_secondary_failure(f"logger output retained at '{capture.path}'")
            except (SmokeTestError, OSError, subprocess.SubprocessError) as cleanup_error:
                if not isinstance(error, Exception):
                    CapturedProcessOutput.report_secondary_failure(f"logger cleanup after cancellation failed: {cleanup_error}")
                    raise error from cleanup_error
                raise SmokeTestError(f"{error}\nlogger cleanup: {cleanup_error}") from error
            if not isinstance(error, Exception):
                raise
            if tail:
                raise SmokeTestError(f"{error}\n{tail}") from error
            raise

    log_baseline, log_pattern = logserver_scope(log_baseline, process.pid)
    return process, port, log_directory, log_baseline, log_pattern


def launch_testbed(args, executable, env, log_port):
    command = [str(executable)]
    if log_port:
        command.extend([LIT_LOG_ADDRESS_OPTION, "http://localhost", LIT_LOG_PORT_OPTION, str(log_port)])
    else:
        command.extend([LIT_LOG_ADDRESS_OPTION, "", LIT_LOG_PORT_OPTION, "0"])
    command.extend(args.application_arg)

    return CapturedProcessOutput.launch_captured_process(command, args.working_directory, env, LIT_TESTBED,)


def shutdown_logserver_and_collect(process, directory, baseline, pattern, shutdown_name=LIT_LOGSERVER, *, rejected_output=(), observed_output=None, observed_needles=()):
    if process is not None:
        ensure_process_running(process, LIT_BEFORE_LOG_COLLECTION, LIT_LOGSERVER)
        if rejected_output or observed_output is not None:
            exit_code, tail = CaptureProcessTermination.terminate_process(process, shutdown_name, rejected_output=rejected_output, observed_output=observed_output, observed_needles=observed_needles)
        else:
            exit_code, tail = CaptureProcessTermination.terminate_process(process, shutdown_name)
        require_normal_process_exit(exit_code, tail, LIT_LOGSERVER)
    wait_for_log_drain(directory, baseline, pattern)
    return collect_log_delta(directory, baseline, pattern) if directory else ""
