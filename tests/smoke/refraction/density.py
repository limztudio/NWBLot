import math
import time
from dataclasses import dataclass
from types import SimpleNamespace

from benchmark.benchmark_identity import RendererBenchmarkIdentity
from benchmark.gpu_scopes import REFRACTION_RESOLVE
from benchmark.gpu_timing_evidence import HEADER, GpuTimingEvidence
from benchmark.gpu_timing_parse import load_name_symbols
from benchmark.volume_identity import file_identity
from benchmark.wall_frame_evidence import RendererWallFrameEvidence
from benchmark.workload_log_policy import DIMENSIONS, RendererWorkloadLogPolicy
from benchmark.workload_registry import Workload, configure_environment, validate_coverage
from capture.environment import FRAMEBUFFER_CAPTURE_VARIABLES, build_launch_environment
from capture.logs import collect_log_delta
from capture.outcome import STRICT_LOG_FAILURE_MESSAGES, SmokeFailure, write_status
from capture.output_reader import ensure_process_running
from capture.reporting import write_json
from capture.runtime import create_capture_backend, run_self_exiting_smoke_process
from capture.validation import validate_expected_log_text
from refraction.density_comparison import RefractionDensityComparison, density_scopes, work_per_frame
from refraction.density_evidence import RefractionDensityEvidence

EXTENTS = ("960x720", "1600x900", "1920x1080")
DEFAULT_EXTENTS = ("960x720", "1600x900")
DENSITIES = (0, 1, 10, 50, 100)
ROUTES = ("screen", "hardware")
FIXTURE_SOURCE_FILES = ("tests/smoke/refraction/refraction_scenes_and_runtime.adhd", "tests/smoke/transparency/avboit_timing_render_pass.adhd")


@dataclass(frozen=True)
class Cell:
    extent: str
    density: int
    route: str

    @property
    def width(self):
        return int(self.extent.split("x")[0])

    @property
    def height(self):
        return int(self.extent.split("x")[1])

    @property
    def key(self):
        return f"{self.extent}_{self.density:03d}pct_{self.route}"


def workload_for(arm, cell):
    scopes, inactive = density_scopes(arm.scheduling)
    return Workload("refraction-density-" + cell.key, cell.width, cell.height, tuple((scope, 1) for scope in scopes), REFRACTION_RESOLVE,
        (("NWB_REFRACTION_SMOKE_TIMING", "1"), ("NWB_REFRACTION_SMOKE_HARDWARE", "1" if cell.route == "hardware" else "0"), ("NWB_REFRACTION_SMOKE_ENABLED", "1"),
            ("NWB_REFRACTION_SMOKE_DENSITY", str(cell.density)), ("NWB_REFRACTION_SMOKE_EXTENT", cell.extent),
            ("NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS", "0.016666667")), None,
        inactive_scopes=inactive)


def freeze(arm):
    return {"binaries": RendererBenchmarkIdentity.binary_identity(arm.executable), "runtime": RendererBenchmarkIdentity.runtime_identity(arm.runtime), "logserver": file_identity(arm.logserver),
        "namesym": file_identity(arm.namesym) if arm.namesym else None, "source": RendererBenchmarkIdentity.source_identity(arm.source_manifest)}


def prepare_target_extent(backend, handle, process, cell, read_log, timeout):
    target = (cell.width, cell.height)
    initial = tuple(backend.client_size(handle))
    resized = initial != target
    started = time.monotonic()
    if resized:
        backend.resize_client(handle, *target, allow_outside_work_area=True)
    marker = f"GraphicsRuntime: Back buffer resized to {cell.width}x{cell.height}"
    deadline = started + timeout
    while time.monotonic() < deadline:
        ensure_process_running(process, "while confirming requested density framebuffer extent")
        text = read_log()
        dimensions = [(int(x), int(y)) for x, y in DIMENSIONS.findall(text)]
        if tuple(backend.client_size(handle)) == target and dimensions and dimensions[-1] == target and (not resized or marker in text):
            evidence = RefractionDensityEvidence.validate_extent_history(text, cell)
            return {**evidence, "initial_client_extent": list(initial), "resize_requested": resized, "allow_outside_work_area": resized, "confirmation_seconds": time.monotonic() - started}
        time.sleep(.1)
    raise SmokeFailure("requested density client/framebuffer extent was not confirmed before startup deadline")


def retain_target_reports(reports, startup_headers, warmup_intervals, minimum_warmup_frames, minimum_warmup_seconds, report_durations):
    relative, retained = GpuTimingEvidence().retain_after_warmup(reports[startup_headers:], warmup_intervals, minimum_warmup_frames)
    start = startup_headers + relative
    if minimum_warmup_seconds:
        if report_durations is None or len(report_durations) < len(reports) or any(not math.isfinite(value) or value <= 0 for value in report_durations[:len(reports)]):
            raise SmokeFailure("elapsed target warmup requires positive durations for every sealed report")
        seconds = sum(report_durations[startup_headers:start])
        while start < len(reports) and seconds < minimum_warmup_seconds:
            seconds += report_durations[start]
            start += 1
        retained = reports[start:] if seconds >= minimum_warmup_seconds else []
    return start, retained


def startup_report_boundary(text):
    return len(list(HEADER.finditer(text))) + 1


def validate_log(text, cell):
    expected_route = "hardware" if cell.route == "hardware" else "screen-space"
    forbidden_route = "screen-space" if cell.route == "hardware" else "hardware"
    validate_expected_log_text(text, ["RefractionSmokeProject: shutdown", "AvboitTimingProbe: in-flight ranges 32", "AvboitTimingProbe: render unfocused 1",
        "RefractionSmokeProject: refraction enabled", "Loader: project startup complete", "AVBOIT refraction resolve: " + expected_route], [*STRICT_LOG_FAILURE_MESSAGES, "FramebufferCapture:", "RefractionLifecycle:",
        "AVBOIT refraction resolve: " + forbidden_route, "VK_LAYER_KHRONOS_validation", "Vulkan: enabled validation layer", "render submission suspended"])
    RefractionDensityEvidence.validate_extent_history(text, cell)
    return {**RendererWorkloadLogPolicy.device_material_signature(text), "fixture": RefractionDensityEvidence.validate_fixture(text, cell), "trace_route": cell.route}


def wall_frames(log, sidecar, start, stop, stall_threshold_ms):
    try:
        result = RendererWallFrameEvidence.summarize_wall_frames(log, sidecar, "RefractionSmokeProject", [start, stop])
        result["policy"] += "; reject retained callback maxima above the declared stall threshold"
        result["stall_threshold_ms"] = stall_threshold_ms
        if result["max_frame_ms"] > stall_threshold_ms:
            result["eligible"] = False
            result["reason"] = "retained callback stall exceeds threshold; wall comparison rejected, raw GPU and wall reports retained"
        return result
    except SmokeFailure as error:
        return {"eligible": False, "reason": str(error), "source": "RefractionSmokeProject FpsProbe callback delta",
            "interpretation": "FPS/GPU report alignment failed; no wall-frame comparison is inferred."}


def launch_arguments(args, arm, cell):
    return SimpleNamespace(no_logserver=False, logserver_executable=arm.logserver, log_port=0, working_directory=arm.runtime,
        timeout=args.timeout, application_arg=["--width", str(cell.width), "--height", str(cell.height)], software_vulkan="off")


def acquire(args, arm, cell, block, position):
    expected_strategy = args.baseline_scheduling if arm.name == "baseline" else "tiled"
    if arm.name not in ("baseline", "candidate") or arm.scheduling != expected_strategy:
        raise SmokeFailure("density acquisition arm strategy differs from the declared comparison")
    directory = args.output_directory / cell.key / f"block_{block:02d}_{position:02d}_{arm.name}"
    directory.mkdir(parents=True, exist_ok=False)
    sidecar = directory / "gpu_timing.txt"
    workload = workload_for(arm, cell)
    symbols = load_name_symbols(arm.namesym, workload.observed_scopes)
    timing_evidence = GpuTimingEvidence(symbols)
    launch = launch_arguments(args, arm, cell)
    env, overrides = configure_environment(build_launch_environment(launch), workload, sidecar)
    for name in (*FRAMEBUFFER_CAPTURE_VARIABLES, "NWB_REFRACTION_FRAME_GRAPH_SNAPSHOT_PATH"):
        env.pop(name, None)
    write_json(directory / "launch.json", {"arm": arm.name, "scheduling": arm.scheduling, "baseline_scheduling": args.baseline_scheduling,
        "reference_contract": RefractionDensityComparison.reference_contract(args.baseline_scheduling), "block": block, "position": position, "executable": str(arm.executable), "runtime": str(arm.runtime),
        "environment_overrides": overrides, "validation": False, "capture": False, "diagnostic_instrumentation": False, "cell": cell.key, "trace_route": cell.route, "cache_before": RendererBenchmarkIdentity.cache_identity(arm.runtime)}, sort_keys=True, allow_nan=False)
    backend = telemetry = None
    selected = None
    retained_start = report_durations = None
    started = time.monotonic()
    window_seconds = first_report_seconds = target_confirmed_seconds = retained_ready_seconds = startup_resize = startup_headers = None

    def setup():
        nonlocal backend
        backend = create_capture_backend()

    def wait_for_exit(process, log_directory, log_baseline, pattern):
        nonlocal telemetry, selected, retained_start, report_durations, window_seconds, first_report_seconds, target_confirmed_seconds, retained_ready_seconds, startup_resize, startup_headers
        if args.telemetry_factory is not None:
            telemetry = args.telemetry_factory(directory, process.pid)
        handle = backend.wait_for_window(process.pid, min(30, args.timeout))
        if handle is None:
            raise SmokeFailure("density timing window did not become visible before the startup deadline")
        window_seconds = time.monotonic() - started
        if handle:
            try:
                backend.focus_window(handle)
            except Exception as error:
                write_status(f"could not focus benchmark window: {error}")
        startup_resize = prepare_target_extent(backend, handle, process, cell, lambda: collect_log_delta(log_directory, log_baseline, pattern), args.timeout)
        target_confirmed_seconds = time.monotonic() - started
        startup_text = sidecar.read_text(encoding="utf-8") if sidecar.is_file() else ""
        startup_headers = startup_report_boundary(startup_text)
        write_json(directory / "startup.json", {"resize": startup_resize, "target_confirmed_after_launch_seconds": target_confirmed_seconds, "discarded_startup_report_headers": startup_headers,
            "boundary_policy": "existing complete headers plus one sealing boundary guard against a concurrently partial header"}, sort_keys=True, allow_nan=False)
        deadline = time.monotonic() + args.timeout
        problem = "timing reports have not arrived"
        while time.monotonic() < deadline:
            ensure_process_running(process, "during continuous refraction timing")
            if sidecar.is_file():
                timing_text = sidecar.read_text(encoding="utf-8")
                reports = timing_evidence.parse_intervals(timing_text)
                report_durations = [float(match[2]) for match in HEADER.finditer(timing_text)]
                if telemetry is not None:
                    telemetry.observe_timing_headers(report_durations)
                if len(reports) > startup_headers and first_report_seconds is None:
                    first_report_seconds = time.monotonic() - started
                retained_start, warmed = retain_target_reports(reports, startup_headers, args.warmup_intervals, args.warmup_minimum_frames,
                    args.warmup_minimum_seconds, report_durations)
                retained = warmed[:args.sample_intervals]
                problem = (f"{len(reports)} sealed reports; {len(retained)}/{args.sample_intervals} retained reports, "
                    f"{timing_evidence.positive_frame_reports(retained)} positive; {startup_headers} startup headers and {retained_start - startup_headers} target warmup reports discarded")
                if len(retained) == args.sample_intervals:
                    try:
                        summary = timing_evidence.summarize_intervals(retained)
                        validate_coverage(summary, workload, len(retained), args.minimum_frames)
                        if timing_evidence.positive_frame_reports(retained) < args.sample_intervals:
                            raise SmokeFailure("retained reports lack the requested positive GPU frame coverage")
                        selected = retained
                        retained_ready_seconds = time.monotonic() - started
                        break
                    except SmokeFailure as error:
                        problem = str(error)
            time.sleep(.1)
        if selected is None:
            raise SmokeFailure("inconclusive timing acquisition: " + problem)
        return handle

    def collect(_code, _tail, log):
        telemetry_result = telemetry.finish(retained_start, retained_start + len(selected), report_durations) if telemetry is not None else None
        signature = validate_log(log, cell)
        text = sidecar.read_text(encoding="utf-8")
        finalized = timing_evidence.parse_intervals(text, finalized=True)
        start, stop = retained_start, retained_start + len(selected)
        summary = timing_evidence.summarize_intervals(finalized[start:stop])
        validate_coverage(summary, workload, len(selected), args.minimum_frames)
        retained_durations = [float(match[2]) for match in list(HEADER.finditer(text))[start:stop]]
        wall = wall_frames(log, text, start, stop, args.stall_threshold_ms)
        result = {"arm": arm.name, "scheduling": arm.scheduling, "baseline_scheduling": args.baseline_scheduling, "reference_contract": RefractionDensityComparison.reference_contract(args.baseline_scheduling),
            "block": block, "position": position, "cell": cell.key, "trace_route": cell.route, "reports": len(selected), "positive_frame_reports": timing_evidence.positive_frame_reports(selected),
            "retained_report_range": [start, stop], "scopes": summary, "runtime_signature": signature, "wall_frame": wall, "acquisition_clean": wall["eligible"],
            **work_per_frame(summary, arm.scheduling),
            "combined_work_policy": RefractionDensityComparison.combined_work_policy(args.baseline_scheduling),
            "acquisition": {"window_after_launch_seconds": window_seconds, "first_sealed_report_after_launch_seconds": first_report_seconds,
                "target_confirmed_after_launch_seconds": target_confirmed_seconds, "startup_resize": startup_resize, "discarded_startup_report_headers": startup_headers,
                "measurement_ready_after_launch_seconds": retained_ready_seconds, "retained_gpu_interval_seconds": sum(retained_durations),
                "retained_interval_durations_seconds": retained_durations, "maximum_retained_interval_seconds": max(retained_durations),
                "warmup_minimum_seconds": args.warmup_minimum_seconds, "discarded_target_warmup_seconds": sum(float(match[2]) for match in list(HEADER.finditer(text))[startup_headers:start]),
                "startup_policy": "confirm actual target client and renderer extent, discard all existing report headers including the unsealed tail, then satisfy report, elapsed interval, and GPU-frame warmup minima using only new target reports"},
            "cache_after": RendererBenchmarkIdentity.cache_identity(arm.runtime), "artifacts": str(directory)}
        if telemetry_result is not None:
            result["telemetry"] = telemetry_result
        write_json(directory / "summary.json", result, sort_keys=True, allow_nan=False)
        return result

    def before_cleanup(errors):
        if telemetry is not None:
            try:
                telemetry.close()
            except Exception as error:
                errors.append("telemetry cleanup: " + str(error))

    def cleanup(errors):
        if backend is not None:
            try:
                backend.close()
            except Exception as error:
                errors.append(str(error))

    return run_self_exiting_smoke_process(
        launch,
        arm.executable,
        env,
        directory,
        stage_name="refraction timing",
        timeout=args.timeout,
        timeout_message="refraction timing did not self-exit before timeout",
        on_setup=setup,
        wait_for_completion=wait_for_exit,
        on_collected=collect,
        on_before_cleanup=before_cleanup,
        on_cleanup=cleanup,
        cleanup_error_writer=lambda target_dir, errors: (target_dir / "cleanup_error.txt").write_text("\n".join(errors), encoding="utf-8"),
    )


def fixture_source_digests(identity):
    sources = {path.replace("\\", "/").rsplit("/source/", 1)[-1]: digest for path, digest in identity["source"]["files"].items()}
    missing = [path for path in FIXTURE_SOURCE_FILES if path not in sources]
    if missing:
        raise SmokeFailure("source manifest lacks compiled density fixture instrumentation: " + ", ".join(missing))
    return {path: sources[path] for path in FIXTURE_SOURCE_FILES}


def require_same_fixture_sources(identities):
    fixtures = {arm: fixture_source_digests(identity) for arm, identity in identities.items()}
    if fixtures["baseline"] != fixtures["candidate"]:
        raise SmokeFailure("frozen arms contain different refraction fixture instrumentation")
    return fixtures["candidate"]
