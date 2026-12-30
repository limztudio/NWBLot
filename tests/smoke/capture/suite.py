import base64
import hashlib
import html
import json
import subprocess
import sys
from pathlib import Path

from capture.image_codec import Bmp24Codec
from capture.outcome import SKIP_EXIT_CODE, SmokeTestError
from capture.png_encoder import FramebufferPngEncoder

DEFAULT_CAPTURE_TIMEOUT_MARGIN_SECONDS = 90
GPU_DEBUG_MARKERS = ("Loader: GPU debug validation enabled",)
DEFAULT_EVIDENCE_GALLERY_STYLE = (
    "body{background:#141922;color:#e7edf5;font:16px system-ui;margin:28px}"
    "main{display:grid;grid-template-columns:repeat(auto-fit,minmax(440px,1fr));gap:20px}"
    "article{background:#202937;padding:16px}img{display:block;width:100%;margin-top:12px}"
    "a{color:#8cf}pre{white-space:pre-wrap}h2{font-size:19px}"
)


def add_capture_suite_arguments(
    parser,
    *,
    default_timeout=60.0,
    timeout_help=None,
    require_logserver=False,
    include_application_arg=True,
):
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--working-directory", type=Path, required=True)
    parser.add_argument("--output-directory", type=Path, required=True)
    parser.add_argument("--logserver-executable", type=Path, required=require_logserver)
    timeout_kwargs = {"type": float, "default": default_timeout}
    if timeout_help is not None:
        timeout_kwargs["help"] = timeout_help
    parser.add_argument("--timeout", **timeout_kwargs)
    if include_application_arg:
        parser.add_argument("--application-arg", action="append", default=[])


def requested_gpu_debug_markers(application_args):
    return GPU_DEBUG_MARKERS if any(arg.partition("=")[0] == "--gpudbg" for arg in application_args) else ()


def validate_gpu_debug(text, application_args):
    markers = requested_gpu_debug_markers(application_args)
    if markers:
        lines = [line.strip() for line in text.splitlines()]
        if any(lines.count(marker) != 1 for marker in markers):
            raise SmokeTestError("requested GPU validation requires exactly one Loader activation marker")
    return {"requested": bool(markers), "markers": list(markers)}


def validate_output_directory_no_overlap(output, protected_roots, error_message, *, forbid_existing=False, existing_message=None):
    if forbid_existing and output.exists():
        raise SmokeTestError(existing_message or "output directory must be new; old evidence is never replaced")
    for protected in protected_roots:
        if output == protected or output.is_relative_to(protected) or protected.is_relative_to(output):
            raise SmokeTestError(error_message)


def build_window_capture_command(
    args,
    output,
    *,
    frames=1,
    log_output=None,
    expect_logs=(),
    reject_logs=(),
    skip_logs=(),
    extra_args=(),
    script_path=None,
    gpu_validation=None,
    application_args=None,
):
    script = Path(script_path) if script_path is not None else Path(__file__).resolve().parents[1] / "window_capture_smoke.py"
    command = [
        sys.executable,
        str(script),
        "--executable",
        str(args.executable),
        "--working-directory",
        str(args.working_directory),
        "--output",
        str(output),
        "--application-capture",
        "--application-capture-frame-count",
        str(frames),
        "--timeout",
        str(args.timeout),
    ]
    if log_output is not None:
        command += ["--log-output", str(log_output)]
    if gpu_validation is not None:
        command.append("--gpu-validation" if gpu_validation else "--no-gpu-validation")
    for message in expect_logs:
        command += ["--expect-log-message", message]
    for message in reject_logs:
        command += ["--reject-log-message", message]
    for message in skip_logs:
        command += ["--skip-log-message", message]
    logserver = getattr(args, "logserver_executable", None)
    if logserver:
        command += ["--logserver-executable", str(logserver)]
    else:
        command.append("--no-logserver")
    command.extend(extra_args)
    resolved_app_args = getattr(args, "application_arg", ()) if application_args is None else application_args
    command.extend("--application-arg=" + argument for argument in resolved_app_args)
    return command


def run_window_capture_subprocess(
    command,
    *,
    env,
    timeout,
    failure_message,
    timeout_margin=DEFAULT_CAPTURE_TIMEOUT_MARGIN_SECONDS,
    allow_skip=True,
):
    result = subprocess.run(command, env=env, check=False, timeout=timeout + timeout_margin)
    if allow_skip and result.returncode == SKIP_EXIT_CODE:
        return None
    if result.returncode:
        raise SmokeTestError(failure_message.format(code=result.returncode))
    return 0


def sha256_lf(path):
    return hashlib.sha256(Path(path).read_text(encoding="utf-8").encode("utf-8")).hexdigest()


def sha256_source_files(mapping):
    return {key: sha256_lf(path) for key, path in mapping.items()}


def write_evidence_gallery_report(
    output_directory,
    *,
    manifest_name,
    html_name,
    metadata,
    title,
    heading,
    note,
    items,
    metrics,
    pending_message,
    extra_paragraphs=(),
    style=None,
):
    (output_directory / manifest_name).write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    cards = []
    for stem, card_heading, bmp_name, log_name, log_label, alt_text, frame in items:
        rows = frame if frame is not None else Bmp24Codec.read_bmp_24_rows(output_directory / bmp_name)
        png = FramebufferPngEncoder.encode(rows)
        (output_directory / (stem + ".png")).write_bytes(png)
        encoded = base64.b64encode(png).decode("ascii")
        cards.append(
            f"<article><h2>{html.escape(card_heading)}</h2>"
            f'<a href="{html.escape(bmp_name)}">Raw BMP</a> / '
            f'<a href="{html.escape(log_name)}">{html.escape(log_label)}</a>'
            f'<img alt="{html.escape(alt_text)}" src="data:image/png;base64,{encoded}"></article>'
        )
    paragraphs = "".join(f"<p>{html.escape(text)}</p>" for text in (note, *extra_paragraphs))
    report_style = DEFAULT_EVIDENCE_GALLERY_STYLE if style is None else style
    metrics_text = json.dumps(metrics, indent=2) if metrics else pending_message
    document = (
        f'<!doctype html><html lang="en"><meta charset="utf-8"><title>{html.escape(title)}</title>'
        f"<style>{report_style}</style>"
        f"<h1>{html.escape(heading)}</h1>{paragraphs}<main>{''.join(cards)}</main>"
        f"<pre>{html.escape(metrics_text)}</pre></html>"
    )
    (output_directory / html_name).write_text(document, encoding="utf-8")
