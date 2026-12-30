import json
from pathlib import Path
from types import SimpleNamespace

from benchmark.benchmark_identity import RendererBenchmarkIdentity
from benchmark.volume_identity import file_identity
from capture.image_codec import Bmp24Codec
from capture.outcome import SmokeTestError
from capture.suite import (
    build_window_capture_command,
    requested_gpu_debug_markers,
    validate_gpu_debug,
)

from caustic.footprint import (
    LIT_CAMERA_HEIGHT,
    LIT_GROUND_X,
    LIT_GROUND_Y,
    LIT_GROUND_Z,
    LIT_MAXIMUM_SPARSE_PIXEL_RATIO,
    LIT_MAXIMUM_SPARSE_TILE_RATIO,
    LIT_MINIMUM_CHANNEL_GAIN,
    LIT_MINIMUM_POSITIVE_PIXELS,
    LIT_POSITIVE_CHANNEL_SUM_THRESHOLD,
    LIT_RECEIVER_EDGE_MARGIN,
    LIT_SPHERE_EXCLUSION_MARGIN,
    LIT_SPHERE_RADIUS,
    LIT_TILE_EXTENT,
    LIT_VERTICAL_FOV_DEGREES,
    CausticFootprint,
)
from caustic.workload import FRAME_COUNT, HEIGHT, PRESETS, WIDTH, CausticWorkload

LIT_TRANSPARENTMULTISMOKEPROJECT_SHUTDOWN = "TransparentMultiSmokeProject: shutdown"
LIT_UTF_8 = "utf-8"
LIT_SCHEMA = "schema"
LIT_POLICY = "policy"
LIT_ARM = "arm"
LIT_ON_STATE = "on"
LIT_CAPTURES = "captures"
LIT_QUALIFICATION_TOOL = "qualification_tool"
LIT_LAUNCHER = "launcher"
LIT_WINDOW_CAPTURE_SMOKE_PY = "window_capture_smoke.py"
LIT_LOGSERVER_PATH = "logserver_path"
LIT_LOGSERVER = "logserver"
LIT_LOGSERVER_BINARIES = "logserver_binaries"
LIT_SETTINGS = "settings"
LIT_IMAGE = "image"
LIT_LOG_KEY = "log"
LIT_PATH = "path"
LIT_IDENTITY = "identity"
LIT_APPLICATION_ARGS = "application_args"
LIT_RUNTIME = "runtime"
LIT_EXECUTABLE = "executable"
LIT_TIMEOUT_SECONDS = "timeout_seconds"
LIT_COMMAND = "command"
LIT_ON_SUFFIX = "_on"
LIT_OFF_SUFFIX = "_off"
LIT_METRICS = "metrics"
LIT_LOG_EXTENSION = ".log"
SCHEMA = "caustic-visible-footprint-v1"
POLICY = {"width": WIDTH, "height": HEIGHT, "presentation_count": FRAME_COUNT, LIT_CAMERA_HEIGHT: .85, "camera_pitch": 0, LIT_VERTICAL_FOV_DEGREES: 60, "sphere_center": [0, .85, 0], LIT_SPHERE_RADIUS: .7, LIT_SPHERE_EXCLUSION_MARGIN: .001,
    LIT_GROUND_Y: -.08, LIT_GROUND_X: [-1.75, 1.75], LIT_GROUND_Z: [-1.47, 1.63], LIT_RECEIVER_EDGE_MARGIN: .02, LIT_POSITIVE_CHANNEL_SUM_THRESHOLD: 24, LIT_MINIMUM_POSITIVE_PIXELS: 100, LIT_MINIMUM_CHANNEL_GAIN: 1500,
    LIT_TILE_EXTENT: 16, LIT_MAXIMUM_SPARSE_PIXEL_RATIO: .8, LIT_MAXIMUM_SPARSE_TILE_RATIO: .8, "scope": "visible caustic contribution on unoccluded ground; no internal wavelet occupancy claim"}


def measure_footprints(analysis, frames):
    return {preset: analysis.footprint(frames[preset + LIT_ON_SUFFIX], frames[preset + LIT_OFF_SUFFIX], distance) for preset, distance in PRESETS.items()}


def qualification_sources():
    directory = Path(__file__).resolve().parent
    return {
        LIT_LAUNCHER: file_identity(directory.parent / LIT_WINDOW_CAPTURE_SMOKE_PY),
        LIT_QUALIFICATION_TOOL: file_identity(directory.parent / "caustic_timing_qualification.py"),
        "qualification_analysis": file_identity(Path(__file__)),
        "footprint_analysis": file_identity(directory / "footprint.py"),
        "workload_analysis": file_identity(directory / "workload.py"),
    }


def validate_report(path, identity):
    report = json.loads(path.read_text(encoding=LIT_UTF_8))
    if report.get(LIT_SCHEMA) != SCHEMA or report.get(LIT_POLICY) != POLICY or report.get(LIT_ARM) != identity:
        raise SmokeTestError("caustic qualification policy or frozen arm identity changed")
    expected = {preset + "_" + state for preset in PRESETS for state in (LIT_ON_STATE, "off")}
    if set(report.get(LIT_CAPTURES, {})) != expected:
        raise SmokeTestError("qualification must retain all four real on/off captures")
    if any(report.get(key) != value for key, value in qualification_sources().items()):
        raise SmokeTestError("qualification producer, footprint or workload analysis or framebuffer launcher changed")
    source = identity.get("source", {})
    manifest = source.get("manifest")
    if not isinstance(manifest, str):
        raise SmokeTestError("qualification requires a pinned frozen source launcher")
    launcher = (Path(manifest).resolve().parent / "source/tests/smoke/window_capture_smoke.py").resolve()
    if not launcher.is_file() or source.get("files", {}).get(str(launcher)) != file_identity(launcher)["sha256"] \
        or file_identity(launcher) != report.get(LIT_LAUNCHER):
        raise SmokeTestError("qualification frozen launcher is unpinned or its bytes changed")
    frames, paths = {}, [path]
    logger = Path(report[LIT_LOGSERVER_PATH])
    logger_binaries = RendererBenchmarkIdentity.binary_identity(logger)
    if file_identity(logger) != report[LIT_LOGSERVER] or logger_binaries != report.get(LIT_LOGSERVER_BINARIES):
        raise SmokeTestError("qualification logserver or dependency inventory changed")
    paths.extend(logger.parent / name for name in logger_binaries)
    for key, record in report[LIT_CAPTURES].items():
        preset, state = key.rsplit("_", 1)
        if record.get(LIT_SETTINGS) != CausticWorkload.environment(preset, state == LIT_ON_STATE):
            raise SmokeTestError("capture settings differ from the paired policy")
        files = {}
        for kind in (LIT_IMAGE, LIT_LOG_KEY):
            evidence = (path.parent / record[kind][LIT_PATH]).resolve()
            if file_identity(evidence) != record[kind][LIT_IDENTITY]:
                raise SmokeTestError("qualification raw " + kind + " changed")
            paths.append(evidence)
            files[kind] = evidence
        text = files[LIT_LOG_KEY].read_text(encoding=LIT_UTF_8)
        validate_gpu_debug(text, report[LIT_APPLICATION_ARGS])
        actual = CausticWorkload(WIDTH, HEIGHT).validate_log(text, record[LIT_SETTINGS], capture=True)
        if actual != record[LIT_RUNTIME]:
            raise SmokeTestError("qualification runtime metadata does not match its actual log")
        args = SimpleNamespace(executable=identity[LIT_EXECUTABLE], runtime=identity[LIT_RUNTIME], logserver_executable=logger, timeout=report[LIT_TIMEOUT_SECONDS], application_arg=report[LIT_APPLICATION_ARGS])
        if record.get(LIT_COMMAND) != capture_command(args, files[LIT_IMAGE], launcher=launcher):
            raise SmokeTestError("qualification launch command changed its exact capture contract")
        frames[key] = Bmp24Codec.read_bmp_24_rows(files[LIT_IMAGE])
        if frames[key][:2] != (WIDTH, HEIGHT):
            raise SmokeTestError("qualification must use the native 1280x900 framebuffer")
    analysis = CausticFootprint(POLICY, PRESETS)
    metrics = measure_footprints(analysis, frames)
    analysis.validate_metrics(metrics)
    if metrics != report.get(LIT_METRICS):
        raise SmokeTestError("qualification metrics differ from raw image analysis")
    return {"report": str(path), LIT_IDENTITY: file_identity(path), LIT_METRICS: metrics, LIT_POLICY: POLICY, LIT_CAPTURES: report[LIT_CAPTURES]}, paths


def capture_command(args, image, *, launcher=None):
    capture = SimpleNamespace(executable=args.executable, working_directory=args.runtime, logserver_executable=args.logserver_executable, timeout=args.timeout, application_arg=args.application_arg)
    return build_window_capture_command(
        capture, image, script_path=launcher, frames=FRAME_COUNT, log_output=image.with_suffix(LIT_LOG_EXTENSION),
        expect_logs=(LIT_TRANSPARENTMULTISMOKEPROJECT_SHUTDOWN, *requested_gpu_debug_markers(args.application_arg)),
    )
