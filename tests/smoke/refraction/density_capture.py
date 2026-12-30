import argparse
import re
import time
from types import SimpleNamespace

from capture.environment import (
    application_capture_partial_path,
    build_launch_environment,
    prepare_application_capture_environment,
)
from capture.logs import collect_log_delta
from capture.outcome import (
    STRICT_LOG_FAILURE_MESSAGES,
    SmokeTestError,
    SmokePrerequisiteError,
)
from capture.output_reader import ensure_process_running, require_normal_process_exit
from capture.runtime import (
    create_capture_backend,
    launch_logserver,
    launch_testbed,
    shutdown_logserver_and_collect,
)
from capture.termination import CaptureProcessTermination
from capture.validation import (
    FRAMEBUFFER_CAPTURE_READY_MESSAGE,
    FRAMEBUFFER_CAPTURE_SKIP_MESSAGE,
    validate_application_capture_log_text,
)

CAPTURE_PROTOCOL = 2
SANITIZED_ENVIRONMENT = ("NWB_REFRACTION_SMOKE_CASE", "NWB_REFRACTION_SMOKE_GEOMETRY", "NWB_REFRACTION_SMOKE_LIFECYCLE", "NWB_REFRACTION_SMOKE_TIMING", "NWB_REFRACTION_FRAME_GRAPH_SNAPSHOT_PATH", "NWB_GPU_TIMING_FILE", "NWB_RENDERER_BASELINE_CAPTURE_FREEZE_FRAME")


def validate_extent_evidence(text, target, initial_client):
    normalized = text.replace("\r\n", "\n")
    matches = list(re.finditer(r"^GraphicsRuntime: Back buffer resized to (\d+)x(\d+)$", normalized, re.MULTILINE))
    extents = [tuple(map(int, match.groups())) for match in matches]
    ready = normalized.find(FRAMEBUFFER_CAPTURE_READY_MESSAGE)
    if not matches or extents[-1] != target or any(extent not in (initial_client, target) for extent in extents):
        raise SmokeTestError(f"density framebuffer did not finish at requested extent {target}: runtime extents={extents}")
    if ready < matches[-1].end():
        raise SmokeTestError("density readback completed before the final target framebuffer was confirmed")
    return {"initial_client_extent": list(initial_client), "confirmed_client_extent": list(target), "runtime_framebuffer_extents": [list(extent) for extent in extents], "client_resize_requested": initial_client != target, "capture_protocol": CAPTURE_PROTOCOL}


def launch_density_capture(args, cell, output, log_path, environment):
    route = "hardware" if cell.route == "hardware" else "screen-space"
    other = "screen-space" if cell.route == "hardware" else "hardware"
    launch = SimpleNamespace(no_logserver=not bool(args.logserver_executable), logserver_executable=args.logserver_executable, log_port=0,
        working_directory=args.working_directory, timeout=args.timeout, application_arg=[*args.application_arg, "--width", str(cell.width), "--height", str(cell.height)], software_vulkan="off", output=output,
        application_capture_frame_count=args.frames, expect_log_message=["RefractionSmokeProject: shutdown", "AVBOIT refraction resolve: " + route],
        reject_log_message=[*STRICT_LOG_FAILURE_MESSAGES, "AVBOIT refraction resolve: " + other], skip_log_message=[], skip_blocking_log_message=list(STRICT_LOG_FAILURE_MESSAGES))
    base_environment = build_launch_environment(launch)
    base_environment.update(environment)
    for name in SANITIZED_ENVIRONMENT:
        base_environment.pop(name, None)
    env = prepare_application_capture_environment(launch, base_environment)
    target = cell.width, cell.height
    backend = logserver = process = handle = log_directory = None
    log_baseline, log_pattern = {}, ""
    initial_client = None
    log_text = ""
    try:
        backend = create_capture_backend()
        logserver, port, log_directory, log_baseline, log_pattern = launch_logserver(launch, args.executable, env)
        process = launch_testbed(launch, args.executable, env, port)
        deadline = time.monotonic() + args.timeout
        handle = backend.wait_for_window(process.pid, min(30, args.timeout))
        if not handle:
            ensure_process_running(process, "before a density capture window became visible")
            raise SmokeTestError("density capture window did not become visible")
        backend.focus_window(handle)
        initial_client = backend.client_size(handle)
        if initial_client != target:
            backend.resize_client(handle, *target, allow_outside_work_area=True)
        marker = f"GraphicsRuntime: Back buffer resized to {cell.width}x{cell.height}"
        while time.monotonic() < deadline:
            ensure_process_running(process, "while confirming density client and framebuffer extent")
            live_text = collect_log_delta(log_directory, log_baseline, log_pattern)
            if backend.client_size(handle) == target and marker in live_text:
                break
            time.sleep(.02)
        else:
            raise SmokeTestError(f"density client/framebuffer resize did not reach exact target {target}")
        while time.monotonic() < deadline:
            ensure_process_running(process, "while waiting for target-sized density readback")
            if backend.client_size(handle) != target:
                raise SmokeTestError("density client extent changed after target confirmation")
            live_text = collect_log_delta(log_directory, log_baseline, log_pattern)
            if output.is_file() and FRAMEBUFFER_CAPTURE_READY_MESSAGE in live_text:
                break
            if FRAMEBUFFER_CAPTURE_SKIP_MESSAGE in live_text:
                raise SmokePrerequisiteError("swap-chain framebuffer readback is unavailable")
            time.sleep(.02)
        else:
            raise SmokeTestError("density application did not publish its target-sized framebuffer capture")
        code, tail = CaptureProcessTermination.terminate_process(process, "density capture", handle)
        process = None
        require_normal_process_exit(code, tail, "density capture")
        log_text = shutdown_logserver_and_collect(logserver, log_directory, log_baseline, log_pattern)
        logserver = None
    finally:
        try:
            if process is not None:
                CaptureProcessTermination.terminate_process(process, "density capture", handle)
            if log_directory is not None and not log_text:
                log_text = shutdown_logserver_and_collect(logserver, log_directory, log_baseline, log_pattern)
                logserver = None
        finally:
            if logserver is not None:
                CaptureProcessTermination.terminate_process(logserver, "density capture logserver")
            if backend is not None:
                backend.close()
            log_path.write_text(log_text, encoding="utf-8")
    skip = validate_application_capture_log_text(log_text, launch)
    if skip:
        raise SmokePrerequisiteError(skip)
    if not output.is_file() or application_capture_partial_path(output).exists():
        raise SmokeTestError("density framebuffer capture is missing or incomplete")
    return log_text, validate_extent_evidence(log_text, target, initial_client)


def selection(text, allowed, label):
    values = tuple(part.strip() for part in text.split(","))
    if not values or len(values) != len(set(values)) or any(value not in allowed for value in values):
        raise argparse.ArgumentTypeError(f"{label} must be distinct comma-separated choices from {', '.join(allowed)}")
    return values
