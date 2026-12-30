import argparse
import os

from capture.image_codec import Bmp24Codec
from capture.outcome import SmokeTestError
from capture.suite import build_window_capture_command, run_window_capture_subprocess
from reflection.image_analysis import ReflectionImageAnalysis
from reflection.statistics import DEFAULT_RAY_BUDGET


def capture_environment(case, mode, budget=DEFAULT_RAY_BUDGET):
    env = os.environ.copy()
    for name in tuple(env):
        if name.startswith("NWB_REFLECTION_SMOKE_") or name.startswith("NWB_REFRACTION_SMOKE_"):
            env.pop(name)
    env.pop("NWB_RENDERER_BASELINE_CAPTURE_FREEZE_FRAME", None)
    env.pop("NWB_GPU_TIMING_FILE", None)
    env["NWB_REFLECTION_SMOKE_CASE"] = case
    env["NWB_REFLECTION_SMOKE_MODE"] = mode
    env["NWB_REFLECTION_SMOKE_RAY_BUDGET"] = str(budget)
    env["NWB_RENDERER_BASELINE_FIXED_DELTA_SECONDS"] = "0.016666667"
    return env


def run_reflection_capture(
    args,
    *,
    stem,
    env,
    expect_logs,
    reject_logs=(),
    skip_logs=(),
    frames=1,
    expected_dimensions=(960, 720),
    dimension_error=None,
    message=None,
    failure_label="reflection capture",
):
    output = args.output_directory / (stem + ".bmp")
    log_path = output.with_suffix(".log")
    command_args = args
    if expected_dimensions is not None:
        command_args = argparse.Namespace(**vars(args))
        command_args.application_arg = [
            *getattr(args, "application_arg", ()),
            "--width",
            str(expected_dimensions[0]),
            "--height",
            str(expected_dimensions[1]),
        ]
    command = build_window_capture_command(
        command_args,
        output,
        frames=frames,
        log_output=log_path,
        expect_logs=expect_logs,
        reject_logs=reject_logs,
        skip_logs=skip_logs,
    )
    if message:
        print(message, flush=True)
    if run_window_capture_subprocess(command, env=env, timeout=args.timeout, failure_message=f"{failure_label} failed with exit {{code}}") is None:
        return None
    frame = Bmp24Codec.read_bmp_24_rows(output)
    ReflectionImageAnalysis.validate_frame(frame)
    if expected_dimensions is not None and frame[:2] != expected_dimensions:
        raise SmokeTestError(dimension_error or f"expected actual {expected_dimensions[0]}x{expected_dimensions[1]} framebuffer, got {frame[0]}x{frame[1]}")
    return frame, log_path.read_text(encoding="utf-8")
