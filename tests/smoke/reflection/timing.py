import re
import subprocess
import sys
import time
from dataclasses import asdict, dataclass

from benchmark.gpu_scopes import FRAME
from benchmark.gpu_timing_evidence import GpuTimingEvidence
from benchmark.volume_identity import file_identity, runtime_pipeline_cache_paths
from capture.environment import build_launch_environment
from capture.outcome import STRICT_LOG_FAILURE_MESSAGES, SmokeTestError, write_status
from capture.output_reader import ensure_process_running, require_normal_process_exit
from capture.process_output import CapturedProcessOutput
from capture.reporting import write_json
from capture.runtime import create_capture_backend, launch_logserver, launch_testbed, shutdown_logserver_and_collect
from capture.termination import CaptureProcessTermination
from capture.validation import validate_expected_log_text
from reflection.gpu_coverage import ReflectionGpuCoverage

LIT_WINDOW_TIMEOUT_SECONDS = 5.0
LIT_PROCESS_POLL_SECONDS = .1
LIT_ROUGH = "rough"
LIT_DISABLED = "disabled"
LIT_HARDWARE_RAW = "hardware_raw"
LIT_HARDWARE = "hardware"
LIT_HYBRID_RAW = "hybrid_raw"
LIT_HYBRID = "hybrid"
LIT_HYBRID_FEEDBACK = "hybrid_feedback"
LIT_SCREEN = "screen"
LIT_REPORTS = "reports"
LIT_POSITIVE_FRAME_REPORTS = "positive_frame_reports"
LIT_BLOCK = "block"
LIT_VARIANT = "variant"
LIT_SCOPES = "scopes"
LIT_KERNEL_WORK_MS = "kernel_work_ms"
LIT_NWB_GPU_TIMING_FILE = "NWB_GPU_TIMING_FILE"
LIT_CASE = "case"
LIT_OPTICAL_CLEAR = "optical_clear"
LIT_OPTICAL_CSG_CAP = "optical_csg_cap"
LIT_REFLECTION_RESOLVE = "Reflection resolve: "
LIT_UTF_8 = "utf-8"
LIT_EXECUTABLE = "executable"
LIT_WORKING_DIRECTORY = "working_directory"
LIT_EXECUTABLE_IDENTITY = "executable_identity"
LIT_POSITION = "position"
LIT_REFLECTION_BENCHMARK = "reflection benchmark"
LIT_RUNTIME_LOG = "runtime.log"
LIT_MIP_COUNT = "mip_count"
LIT_RUNTIME_ASSET_IDENTITY = "runtime_asset_identity"
LIT_PATH = "path"
DIMENSIONS = re.compile(r"deferred rendering targets ready \((\d+)x(\d+),")
FEEDBACK_PROBE_PERIOD = 16
TIMING_IN_FLIGHT_RANGES = 32


@dataclass(frozen=True)
class Variant:
    name: str
    mode: str
    temporal: bool = False
    spatial: bool = False
    feedback: bool = False


@dataclass
class TrialCleanupStatus:
    succeeded: bool = False


def variants_for(family, include_screen=False, include_feedback=False):
    if family == LIT_ROUGH:
        variants = (Variant(LIT_DISABLED, LIT_DISABLED), Variant(LIT_HARDWARE_RAW, LIT_HARDWARE), Variant("hardware_temporal", LIT_HARDWARE, True), Variant("hardware_spatial", LIT_HARDWARE, False, True), Variant("hardware_filtered", LIT_HARDWARE, True, True))
        return variants + ((Variant(LIT_HYBRID_RAW, LIT_HYBRID), Variant(LIT_HYBRID_FEEDBACK, LIT_HYBRID, feedback=True)) if include_feedback else ())
    variants = (Variant(LIT_DISABLED, LIT_DISABLED), Variant(LIT_HARDWARE, LIT_HARDWARE), Variant(LIT_HYBRID, LIT_HYBRID))
    if include_screen:
        variants += (Variant(LIT_SCREEN, LIT_SCREEN),)
    if include_feedback:
        variants += (Variant(LIT_HYBRID_FEEDBACK, LIT_HYBRID, feedback=True),)
    return variants


def timed_environment(base, args, variant, timing_file):
    env = dict(base)
    for name in tuple(env):
        if name.startswith(("NWB_REFLECTION_SMOKE_", "NWB_REFRACTION_SMOKE_", "NWB_SMOKE_FRAMEBUFFER_CAPTURE_")):
            del env[name]
    for name in ("NWB_RENDERER_BASELINE_CAPTURE_FREEZE_FRAME", LIT_NWB_GPU_TIMING_FILE):
        env.pop(name, None)
    for key in ("VK_INSTANCE_LAYERS", "VK_LOADER_LAYERS_ENABLE"):
        if env.get(key):
            raise SmokeTestError(f"{key} must be unset for the timing benchmark")
    controls = {"NWB_REFLECTION_SMOKE_CASE": args.family, "NWB_REFLECTION_SMOKE_MODE": variant.mode, "NWB_REFLECTION_SMOKE_TIMING": "1", "NWB_REFLECTION_SMOKE_DIAGNOSTICS": "0", "NWB_REFLECTION_SMOKE_RAY_BUDGET": str(args.ray_budget),
        "NWB_REFLECTION_SMOKE_TEMPORAL": str(int(variant.temporal)), "NWB_REFLECTION_SMOKE_SPATIAL": str(int(variant.spatial)), "NWB_REFLECTION_SMOKE_FEEDBACK": str(int(variant.feedback)), "NWB_REFLECTION_SMOKE_SCREEN_STEPS": str(args.screen_steps),
        "NWB_REFLECTION_SMOKE_HISTORY_SAMPLES": str(args.history_samples), "NWB_REFLECTION_SMOKE_ROUGHNESS": str(args.roughness if args.family == LIT_ROUGH else 0.0), "NWB_REFLECTION_SMOKE_SEED": str(args.sampling_seed), "NWB_REFLECTION_SMOKE_DEBUG": "none",
        "NWB_REFLECTION_SMOKE_FINAL_STATE": "0", "NWB_REFLECTION_SMOKE_OPTICAL_QUERIES": str(args.optical_queries), "NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS": "0.016666667", LIT_NWB_GPU_TIMING_FILE: str(timing_file)}
    env.update(controls)
    return env, controls


def validate_trial_log(text, args, variant):
    lines = text.replace("\r\n", "\n").splitlines()
    expected_fields = {LIT_CASE: f"{args.family} created", "reflection mode": variant.mode, "hardware ray budget": str(args.ray_budget), "screen feedback": str(int(variant.feedback)), "screen steps": str(args.screen_steps), "timing render unfocused": "1",
        "timing in-flight ranges": str(TIMING_IN_FLIGHT_RANGES), "timing depth mip count": str(args.mip_count)}
    if args.family in (LIT_OPTICAL_CLEAR, LIT_OPTICAL_CSG_CAP):
        expected_fields["optical query limit"] = str(args.optical_queries)
    for field, expected in expected_fields.items():
        prefix = "ReflectionSmokeProject: " + field + " "
        values = [line[len(prefix):] for line in lines if line.startswith(prefix)]
        if values != [expected]:
            raise SmokeTestError(f"runtime {field} differs from the single frozen benchmark setting: {values!r}")
    if "ReflectionSmokeProject: shutdown" not in lines:
        raise SmokeTestError("benchmark did not report normal project shutdown")
    route = {LIT_DISABLED: LIT_DISABLED, LIT_SCREEN: "screen-space", LIT_HARDWARE: LIT_HARDWARE, LIT_HYBRID: LIT_HARDWARE}[variant.mode]
    routes = {line.removeprefix(LIT_REFLECTION_RESOLVE) for line in lines if line.startswith(LIT_REFLECTION_RESOLVE)}
    if routes != {route}:
        raise SmokeTestError(f"reflection execution route changed or differs from {route}: {sorted(routes)}")
    rejected = list(STRICT_LOG_FAILURE_MESSAGES) + ["VK_LAYER_KHRONOS_validation", "Vulkan: enabled validation layer", "ReflectionSmokeStatistics:", "ReflectionSmokeHistory:", "ReflectionSmokeMutation:", "ReflectionSmokeOptics:", "ReflectionSmokeFeedback:"]
    validate_expected_log_text(text, [], rejected)
    if "ReflectionSmokeProject: hardware unavailable" in text and variant.mode in (LIT_HARDWARE, LIT_HYBRID):
        raise SmokeTestError("hardware was unavailable for a hardware benchmark route")
    if args.require_hardware:
        validate_expected_log_text(text, ["ReflectionSmokeProject: hardware available"], [])
    dimensions = {(int(width), int(height)) for width, height in DIMENSIONS.findall(text)}
    if dimensions != {(args.width, args.height)}:
        raise SmokeTestError(f"render-target dimensions changed or differ from the benchmark contract: {sorted(dimensions)}")


def run_trial(args, variant, block, position, symbols, executable_identity, *, cleanup_status=None):
    timing_evidence = GpuTimingEvidence(symbols)
    directory = args.output_directory / f"block_{block:02d}_{position:02d}_{variant.name}"
    directory.mkdir(parents=True, exist_ok=False)
    timing_file = directory / "gpu_timing.txt"
    env, controls = timed_environment(build_launch_environment(args), args, variant, timing_file)
    cache_before = runtime_pipeline_cache_identity(args.working_directory)
    write_json(directory / "launch.json", {LIT_EXECUTABLE: str(args.executable), LIT_WORKING_DIRECTORY: str(args.working_directory), "application_args": args.application_arg, "environment_overrides": controls, LIT_EXECUTABLE_IDENTITY: executable_identity,
        "runtime_pipeline_cache_before": cache_before, "gpu_environment": {key: value for key, value in env.items() if key.startswith("VK_") or key == "NWB_LINUX_BACKEND"}, LIT_BLOCK: block, LIT_POSITION: position, LIT_VARIANT: asdict(variant)}, sort_keys=True, allow_nan=False)
    runtime_identity = runtime_asset_identity(args.working_directory)
    backend = None
    logserver = None
    runtime = None
    handle = None
    selected = None
    log_directory = None
    baseline = {}
    pattern = ""
    collected_logs = False
    try:
        backend = create_capture_backend()
        logserver, port, log_directory, baseline, pattern = launch_logserver(args, args.executable, env)
        runtime = launch_testbed(args, args.executable, env, port)
        handle = backend.wait_for_window(runtime.pid, min(args.timeout, LIT_WINDOW_TIMEOUT_SECONDS))
        if handle is None:
            handle = backend.find_window_for_pid(runtime.pid, None, require_mapped=False)
        if handle:
            try:
                backend.focus_window(handle)
            except Exception as error:
                write_status(f"could not focus benchmark window: {error}")
        deadline = time.monotonic() + args.timeout
        last_problem = "timing reports have not arrived"
        while time.monotonic() < deadline:
            ensure_process_running(runtime, "during GPU benchmark")
            if timing_file.is_file():
                reports = timing_evidence.parse_intervals(timing_file.read_text(encoding=LIT_UTF_8))
                if reports:
                    last_problem = "waiting for required warm-up and measured timing reports" if any(FRAME in report for report in reports) \
                        else "timing reports contain no completed GPU frame samples"
                retained_start, retained = timing_evidence.retain_after_warmup(reports, args.warmup_intervals, 2 * FEEDBACK_PROBE_PERIOD if args.include_feedback else 0)
                if len(retained) >= args.sample_intervals:
                    summaries = timing_evidence.summarize_intervals(retained)
                    try:
                        ReflectionGpuCoverage.validate_coverage(summaries, variant, len(retained), args.minimum_frame_samples, args.history_samples)
                        selected = retained
                        break
                    except SmokeTestError as error:
                        last_problem = str(error)
            time.sleep(LIT_PROCESS_POLL_SECONDS)
        if selected is None:
            raise SmokeTestError(f"GPU benchmark timed out: {last_problem}")
        capture = getattr(runtime, "_nwb_output_capture", None)
        exit_code, tail = CaptureProcessTermination.terminate_process(runtime, LIT_REFLECTION_BENCHMARK, handle, preserve_capture=True)
        runtime = None
        (directory / "process_tail.txt").write_text(tail, encoding=LIT_UTF_8)
        CapturedProcessOutput.retain_and_validate_process_output(
            capture,
            directory / "process_output.log",
            (*STRICT_LOG_FAILURE_MESSAGES, "Exception:"),
            missing_message="reflection process output capture is missing",
        )
        require_normal_process_exit(exit_code, tail, LIT_REFLECTION_BENCHMARK)
        log_text = shutdown_logserver_and_collect(logserver, log_directory, baseline, pattern)
        logserver = None
        collected_logs = True
        (directory / LIT_RUNTIME_LOG).write_text(log_text, encoding=LIT_UTF_8)
        validate_trial_log(log_text, args, variant)
        if runtime_asset_identity(args.working_directory) != runtime_identity:
            raise SmokeTestError("packed runtime resources changed during benchmark")
        if file_identity(args.executable) != executable_identity:
            raise SmokeTestError("executable changed during benchmark")
        scopes = timing_evidence.summarize_intervals(selected)
        result = {LIT_BLOCK: block, LIT_POSITION: position, LIT_VARIANT: asdict(variant), LIT_REPORTS: len(selected), LIT_POSITIVE_FRAME_REPORTS: timing_evidence.positive_frame_reports(selected), "retained_report_range": [retained_start, retained_start + len(selected)],
            LIT_SCOPES: scopes, LIT_KERNEL_WORK_MS: ReflectionGpuCoverage.kernel_work_ms(scopes, variant, args.history_samples), LIT_MIP_COUNT: args.mip_count, LIT_RUNTIME_ASSET_IDENTITY: runtime_identity, "artifacts": str(directory)}
        result["runtime_pipeline_cache_after"] = runtime_pipeline_cache_identity(args.working_directory)
        write_json(directory / "summary.json", result, sort_keys=True, allow_nan=False)
        return result
    finally:
        primary_failure = sys.exc_info()[0] is not None
        cleanup_errors = []
        try:
            if runtime is not None:
                capture = getattr(runtime, "_nwb_output_capture", None)
                exit_code, tail = CaptureProcessTermination.terminate_process(runtime, LIT_REFLECTION_BENCHMARK, handle, preserve_capture=True)
                CapturedProcessOutput.retain_and_validate_process_output(
            capture,
            directory / "process_output.log",
            (*STRICT_LOG_FAILURE_MESSAGES, "Exception:"),
            missing_message="reflection process output capture is missing",
        )
                require_normal_process_exit(exit_code, tail, LIT_REFLECTION_BENCHMARK)
        except (SmokeTestError, OSError, subprocess.SubprocessError) as error:
            cleanup_errors.append(f"application cleanup: {error}")
        if log_directory is not None and not collected_logs:
            try:
                log_text = shutdown_logserver_and_collect(logserver, log_directory, baseline, pattern)
                (directory / LIT_RUNTIME_LOG).write_text(log_text, encoding=LIT_UTF_8)
            except (SmokeTestError, OSError, subprocess.SubprocessError) as error:
                cleanup_errors.append(f"log collection: {error}")
            finally:
                try:
                    CaptureProcessTermination.terminate_process(logserver, "logserver")
                except (SmokeTestError, OSError, subprocess.SubprocessError) as error:
                    cleanup_errors.append(f"logserver cleanup: {error}")
        if backend is not None:
            try:
                backend.close()
            except (SmokeTestError, OSError) as error:
                cleanup_errors.append(f"window backend cleanup: {error}")
        if cleanup_status is not None:
            cleanup_status.succeeded = not cleanup_errors
        if cleanup_errors:
            detail = "\n".join(cleanup_errors)
            write_status(detail)
            try:
                (directory / "cleanup_error.txt").write_text(detail, encoding=LIT_UTF_8)
            except OSError as error:
                write_status(f"could not write cleanup error artifact: {error}")
            if not primary_failure:
                raise SmokeTestError(detail)


def resource_file_metadata(paths, directory):
    result = []
    for path in paths:
        identity = path.stat()
        result.append({LIT_PATH: str(path.relative_to(directory)), "bytes": identity.st_size, "modified_ns": identity.st_mtime_ns})
    return result


def runtime_pipeline_cache_identity(directory):
    return resource_file_metadata(runtime_pipeline_cache_paths(directory), directory)


def runtime_asset_identity(directory):
    resources = directory / "res"
    if not resources.exists():
        raise SmokeTestError("working directory has no packed res resources")
    files = [resources] if resources.is_file() else sorted(path for path in resources.rglob("*") if path.is_file())
    mutable_cache = set(runtime_pipeline_cache_paths(directory))
    files = [path for path in files if path not in mutable_cache]
    if not files:
        raise SmokeTestError("packed runtime resource directory has no authored resources")
    return resource_file_metadata(files, directory)
