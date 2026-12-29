import json
import subprocess
import sys
from dataclasses import asdict
from pathlib import Path

from capture.image_codec import Bmp24Codec
from capture.outcome import SKIP_EXIT_CODE, SmokeFailure
from capture.suite import sha256_source_files, write_evidence_gallery_report

from reflection.capture import capture_environment, run_reflection_capture
from reflection.optical_capture import OpticalCapture
from reflection.optical_evidence import (
    DEFERRED_REFLECTION_GROUPS,
    LIT_HARDWARE,
    LIT_OPTICAL_CSG_CAP,
    LIT_OPTICAL_CSG_DENSE,
    LIT_OPTICAL_CSG_GROUP_ENTRY,
    LIT_OPTICAL_CSG_GROUP_GAP,
    LIT_OPTICAL_CSG_GROUP_GAP_SUB_ULP,
    LIT_OPTICAL_CSG_OPEN_TAIL,
    LIT_OPTICAL_CSG_REFERENCE,
    LIT_OPTICAL_CSG_SLIVER,
    LIT_OPTICAL_CSG_SUB_ULP,
    LIT_OPTICAL_CSG_UNSPECIFIED_CAP,
    LIT_OPTICAL_GROUP_ENTRY,
    LIT_OPTICAL_GROUP_GAP,
    LIT_OPTICAL_GROUP_GAP_SUB_ULP,
    LIT_OPTICAL_QUERY_LIMIT,
    LIT_OPTICAL_SLIVER,
    LIT_OPTICAL_SUB_ULP,
    LIT_OPTICAL_TIR,
    LIT_OPTICAL_TIR_LIMIT,
    LIT_OPTICAL_UNSPECIFIED_REFERENCE,
    LIT_QUEUE_COVERAGE,
    LIT_REFLECTIONSMOKEOPTICS,
    LIT_STATISTICS,
    REFLECTION_GROUP_SIZE,
    SPARSE_REFLECTION_GROUPS,
    ReflectionOpticalEvidence,
)
from reflection.optical_image_evidence import ReflectionOpticalImageEvidence
from reflection.optical_reference import DENSE_CASES
from reflection.statistics import DEFAULT_RAY_BUDGET

LIT_REFLECTION_HARDWARE_OR_READBACK_UNAVAILABLE = "SKIP: required reflection hardware or framebuffer readback is unavailable"
LIT_FAIL = "FAIL: "
LIT_DUPLICATE_IDENTICAL = "duplicate_identical"
LIT_DUPLICATE_GROUP = "duplicate_group"
LIT_DUPLICATE_REVERSE = "duplicate_reverse"
LIT_MIRRORED = "mirrored"
LIT_OPTICAL = "optical_"
LIT_BMP = ".bmp"
LIT_LOG = ".log"
CASES = ("reference", "clear", "tinted", "tilted", "nested2", "nested3", "priority_a", "priority_b", "alpha_before", "alpha_after", LIT_DUPLICATE_IDENTICAL, LIT_DUPLICATE_GROUP, LIT_DUPLICATE_REVERSE, LIT_MIRRORED,
    "disconnected", "same_mesh", "torus", "inside", "inside_nested", "unspecified", "mixed", "overflow", "tir", "union_single", "union_same_mesh", "coincident_independent", "priority_tie_a", "priority_tie_b",
    "csg_reference", "csg_cap", "csg_cavity", "csg_open_tail", "unspecified_reference", "csg_unspecified_cap", "sliver", "csg_sliver", "sub_ulp", "csg_sub_ulp", "group_gap", "csg_group_gap",
    "group_gap_sub_ulp", "csg_group_gap_sub_ulp", "group_entry", "csg_group_entry")
CAPTURES = tuple(OpticalCapture(LIT_OPTICAL + name, LIT_OPTICAL + name) for name in CASES) + (OpticalCapture(LIT_OPTICAL_QUERY_LIMIT, "optical_clear", 1), OpticalCapture(LIT_OPTICAL_TIR_LIMIT, LIT_OPTICAL_TIR, 3))
QUEUE_BOUNDARIES = (SPARSE_REFLECTION_GROUPS, DEFERRED_REFLECTION_GROUPS, REFLECTION_GROUP_SIZE, REFLECTION_GROUP_SIZE * DEFERRED_REFLECTION_GROUPS, 8192)
QUEUE_BOUNDARY_BUDGETS = (*sorted({size + offset for size in QUEUE_BOUNDARIES for offset in (-1, 0, 1)}), DEFAULT_RAY_BUDGET)
QUEUE_BOUNDARY_CAPTURES = (OpticalCapture("optical_csg_reference", "optical_csg_reference"),) + tuple(OpticalCapture("optical_csg_cap" if budget == DEFAULT_RAY_BUDGET else f"optical_csg_cap_budget_{budget}",
        LIT_OPTICAL_CSG_CAP, ray_budget=budget) for budget in QUEUE_BOUNDARY_BUDGETS)
DENSE_RECEIVER_CAPTURES = tuple(OpticalCapture(case, case) for case in DENSE_CASES)
CSG_REUSE_CAPTURES = (OpticalCapture("optical_csg_reference", "optical_csg_reference"), OpticalCapture("optical_csg_cap", "optical_csg_cap"), OpticalCapture("optical_csg_open_tail", "optical_csg_open_tail"),
    OpticalCapture("optical_csg_cap_query_limit", LIT_OPTICAL_CSG_CAP, 8), OpticalCapture(LIT_OPTICAL_UNSPECIFIED_REFERENCE, LIT_OPTICAL_UNSPECIFIED_REFERENCE), OpticalCapture(LIT_OPTICAL_CSG_UNSPECIFIED_CAP, LIT_OPTICAL_CSG_UNSPECIFIED_CAP),)
LIMITATIONS = ("Actual renderer framebuffer pixels; independent float64 plane/box/triangle intersections, exact dielectric Fresnel, "
    "Snell refraction and world-distance Beer absorption predict stripe positions and RGB energy. The model follows one deterministic " "transmitted secondary path and continues total internal reflection; secondary non-TIR reflected branches are omitted. "
    "ClosedNested and ClosedPriority are explicit authored volume contracts. Unsupported, ambiguous and exhausted residual paths " "are conservatively black. These comparisons do not establish complete path tracing or a GPU speed improvement.")


def capture(args, spec):
    expect_logs = ["ReflectionSmokeProject: case " + spec.case + " created", "ReflectionSmokeProject: reflection mode hardware",
        "ReflectionSmokeProject: optical query limit " + str(spec.queries), "ReflectionSmokeProject: hardware ray budget " + str(spec.ray_budget),
        "ReflectionSmokeProject: shutdown", "Reflection resolve: hardware" if spec.ray_budget else "Reflection resolve: environment", LIT_REFLECTIONSMOKEOPTICS]
    skip_logs = ()
    if args.require_hardware:
        expect_logs.append("ReflectionSmokeProject: hardware available")
    else:
        skip_logs = ("ReflectionSmokeProject: hardware unavailable",)
    environment = capture_environment(spec.case, LIT_HARDWARE, spec.ray_budget)
    environment.update({"NWB_REFLECTION_SMOKE_OPTICAL_QUERIES": str(spec.queries), "NWB_REFLECTION_SMOKE_TEMPORAL": "0", "NWB_REFLECTION_SMOKE_SPATIAL": "0", "NWB_REFLECTION_SMOKE_HISTORY_SAMPLES": "16", "NWB_REFLECTION_SMOKE_DIAGNOSTICS": "1"})
    captured = run_reflection_capture(
        args,
        stem=spec.name,
        env=environment,
        expect_logs=expect_logs,
        skip_logs=skip_logs,
        frames=1,
        dimension_error="optical capture is not the actual 960x720 framebuffer",
        message=f"Capturing {spec.name}: ray budget {spec.ray_budget}, max {spec.queries} queries per admitted optical path...",
        failure_label=f"{spec.name} capture",
    )
    if captured is None:
        return None
    _frame, log_text = captured
    from reflection.history_evidence import ReflectionHistoryEvidence
    from reflection.roughness_suite import CaptureSpec
    evidence = ReflectionOpticalEvidence.validate_optics(log_text, spec)
    evidence["capture_source"] = ReflectionHistoryEvidence.validate_history(log_text, evidence[LIT_STATISTICS], CaptureSpec(spec.name, case=spec.case, roughness=0, samples=16, temporal=False))
    if spec in CSG_REUSE_CAPTURES[1:]:
        evidence["collection_reuse"] = ReflectionOpticalEvidence.validate_collection_reuse(evidence, spec)
    return evidence


def analyze_suite(directory, specs=CAPTURES):
    metrics = {}
    for spec in specs:
        metrics[spec.name] = ReflectionOpticalImageEvidence.analyze_image(Bmp24Codec.read_bmp_24_rows(directory / (spec.name + LIT_BMP)), spec)
    available = {spec.name for spec in specs}
    pairs = [("optical_tinted", LIT_OPTICAL + name) for name in (LIT_DUPLICATE_IDENTICAL, LIT_DUPLICATE_GROUP, LIT_DUPLICATE_REVERSE, LIT_MIRRORED)]
    pairs.append(("optical_disconnected", "optical_same_mesh"))
    pairs.extend((("optical_union_single", "optical_union_same_mesh"), ("optical_priority_a", "optical_priority_tie_a"), ("optical_priority_b", "optical_priority_tie_b"),
        (LIT_OPTICAL_CSG_REFERENCE, LIT_OPTICAL_CSG_CAP), (LIT_OPTICAL_CSG_REFERENCE, "optical_csg_cavity"), (LIT_OPTICAL_CSG_CAP, LIT_OPTICAL_CSG_OPEN_TAIL), (LIT_OPTICAL_UNSPECIFIED_REFERENCE, LIT_OPTICAL_CSG_UNSPECIFIED_CAP),
        (LIT_OPTICAL_SLIVER, LIT_OPTICAL_CSG_SLIVER), (LIT_OPTICAL_SUB_ULP, LIT_OPTICAL_CSG_SUB_ULP), (LIT_OPTICAL_GROUP_GAP, LIT_OPTICAL_CSG_GROUP_GAP), (LIT_OPTICAL_GROUP_GAP_SUB_ULP, LIT_OPTICAL_CSG_GROUP_GAP_SUB_ULP),
        (LIT_OPTICAL_GROUP_ENTRY, LIT_OPTICAL_CSG_GROUP_ENTRY), ("optical_dense", LIT_OPTICAL_CSG_DENSE)))
    for first, second in pairs:
        if first in available and second in available:
            metrics[first + "_equals_" + second] = ReflectionOpticalImageEvidence.compare_invariant(Bmp24Codec.read_bmp_24_rows(directory / (first + LIT_BMP)), Bmp24Codec.read_bmp_24_rows(directory / (second + LIT_BMP)))
    return metrics


def write_report(args, completed, evidence, metrics=None):
    here = Path(__file__)
    hashes = sha256_source_files({
        "reference_source_sha256_lf": here.parent / "optical_reference.py",
        "geometry_source_sha256_lf": here.parent / "optical_geometry.py",
        "analyzer_source_sha256_lf": here,
        "evidence_source_sha256_lf": here.parent / "optical_evidence.py",
        "png_encoder_source_sha256_lf": here.parents[1] / "capture/png_encoder.py",
        "image_evidence_source_sha256_lf": here.parent / "optical_image_evidence.py",
    })
    metadata = {"frame_source": "actual application framebuffer readback", "size": [960, 720], "presentation": {"exposure": 1, "reinhard_shoulder": 1}, "temporal": False, "spatial_filter": False,
        "captures": [asdict(spec) for spec in completed], "completed_frame_evidence": evidence, **hashes, "metrics": metrics, "limitations": LIMITATIONS}
    items = [(spec.name, f"{spec.name} / {spec.queries} queries / ray budget {spec.ray_budget}", spec.name + LIT_BMP, spec.name + LIT_LOG,
        "Completed-frame log", f"Actual {spec.name} framebuffer", None) for spec in completed]
    style = "body{font:16px system-ui;background:#141922;color:#e7edf5;margin:28px}main{display:grid;grid-template-columns:repeat(auto-fit,minmax(440px,1fr));gap:20px}article{padding:16px;background:#202937}img{display:block;width:100%;margin-top:12px}a{color:#8cf}pre{white-space:pre-wrap}"
    write_evidence_gallery_report(args.output_directory, manifest_name="reflection_optical_manifest.json", html_name="reflection_optical.html",
        metadata=metadata, title="Reflected optical transport", heading="Reflected optical transport - actual framebuffer captures",
        note=LIMITATIONS, extra_paragraphs=("Glass and colored chart are behind the camera. The visible central rectangle is a smooth mirror. PNG conversion preserves every captured RGB pixel; raw BMPs remain available.",),
        items=items, metrics=metrics, pending_message="Captured evidence; image assertions have not passed yet.", style=style)


def run_suite(args, specs=CAPTURES):
    completed, evidence = [], {}
    try:
        for spec in specs:
            result = capture(args, spec)
            if result is None:
                print(LIT_REFLECTION_HARDWARE_OR_READBACK_UNAVAILABLE, file=sys.stderr)
                return SKIP_EXIT_CODE
            completed.append(spec)
            evidence[spec.name] = result
        write_report(args, completed, evidence)
        metrics = analyze_suite(args.output_directory, specs)
        write_report(args, completed, evidence, metrics)
        print("PASS: optical reflected transport geometry, radiometry, query bounds and invariance\n" + json.dumps(metrics, indent=2), flush=True)
        return 0
    except (SmokeFailure, OSError, subprocess.TimeoutExpired) as exc:
        print(LIT_FAIL + str(exc), file=sys.stderr)
        return 1


def run_queue_boundary_suite(args):
    completed, evidence = [], {}
    try:
        for spec in QUEUE_BOUNDARY_CAPTURES:
            result = capture(args, spec)
            if result is None:
                print(LIT_REFLECTION_HARDWARE_OR_READBACK_UNAVAILABLE, file=sys.stderr)
                return SKIP_EXIT_CODE
            completed.append(spec)
            evidence[spec.name] = result
        write_report(args, completed, evidence)
        full = tuple(spec for spec in completed if spec.ray_budget == DEFAULT_RAY_BUDGET)
        metrics = analyze_suite(args.output_directory, full)
        metrics["queue_boundaries"] = [evidence[spec.name][LIT_QUEUE_COVERAGE] for spec in completed if spec.case == LIT_OPTICAL_CSG_CAP]
        metrics["coverage_limitations"] = ("Boundary captures validate completed queue coverage; limited-budget images " "have no fixed compaction order and are not claimed to match the full image oracle. Full-budget CSG "
            "and retained ordinary captures retain the independent radiometric and image invariance checks.")
        write_report(args, completed, evidence, metrics)
        print("PASS: CSG reflection queue boundaries, exact accepted-frame ray coverage and full optical oracle", flush=True)
        return 0
    except (SmokeFailure, OSError, subprocess.TimeoutExpired) as exc:
        print(LIT_FAIL + str(exc), file=sys.stderr)
        return 1
