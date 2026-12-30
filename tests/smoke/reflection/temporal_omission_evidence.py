from dataclasses import asdict
from pathlib import Path

from benchmark.gpu_scopes import FRAME, OBSERVED_CONTROLS
from benchmark.gpu_timing_evidence import GpuTimingEvidence
from capture.outcome import STRICT_LOG_FAILURE_MESSAGES, SmokeTestError
from capture.validation import validate_expected_log_text
from reflection.gpu_coverage import TEMPORAL, ReflectionGpuCoverage
from reflection.timing import Variant

LIT_VARIANT = "variant"
LIT_UTF_8 = "utf-8"
LIT_REPORTS = "reports"
LIT_GPU_SAMPLES = "gpu_samples"
LIT_COMPLETED_GPU_FRAMES = "completed_gpu_frames"
CAPS = (1, 16)
VARIANT = Variant("hardware_temporal", "hardware", temporal=True)


class ReflectionTemporalOmissionEvidence:
    @staticmethod
    def hardware_unavailable_without_errors(text):
        lines = text.replace("\r\n", "\n").splitlines()
        if lines.count("ReflectionSmokeProject: hardware unavailable") != 1 \
            or "ReflectionSmokeProject: hardware available" in lines:
            return False
        try:
            validate_expected_log_text(text, [], STRICT_LOG_FAILURE_MESSAGES)
        except SmokeTestError:
            return False
        return True

    @staticmethod
    def hardware_skip_is_proven(error, log_path, cleanup_status):
        acquisition_failure = str(error).startswith("GPU benchmark timed out:") \
            or str(error) == "hardware was unavailable for a hardware benchmark route"
        return acquisition_failure and cleanup_status.succeeded and log_path.is_file() \
            and ReflectionTemporalOmissionEvidence.hardware_unavailable_without_errors(log_path.read_text(encoding=LIT_UTF_8))

    @staticmethod
    def validate_recording_evidence(trial, history_samples, symbols=None):
        if history_samples not in CAPS or trial[LIT_VARIANT] != asdict(VARIANT):
            raise SmokeTestError("unexpected temporal omission proof configuration")
        timing = Path(trial["artifacts"]) / "gpu_timing.txt"
        timing_evidence = GpuTimingEvidence(symbols)
        reports = timing_evidence.parse_intervals(timing.read_text(encoding=LIT_UTF_8), finalized=True)
        start, end = trial["retained_report_range"]
        if not 0 <= start < end <= len(reports) or end - start != trial[LIT_REPORTS]:
            raise SmokeTestError("retained timing report range is inconsistent")
        retained = timing_evidence.summarize_intervals(reports[start:end])
        if retained != trial["scopes"]:
            raise SmokeTestError("raw timing reports differ from the retained trial summary")
        ReflectionGpuCoverage.validate_coverage(retained, VARIANT, trial[LIT_REPORTS], 100, history_samples)
        frames = retained[FRAME][LIT_GPU_SAMPLES]
        for scope in OBSERVED_CONTROLS:
            if abs(retained[scope][LIT_GPU_SAMPLES] - frames) > max(2, frames * .02):
                raise SmokeTestError("control scope coverage differs from completed GPU frames: " + scope)
        all_temporal = sum(report[TEMPORAL].gpu_samples for report in reports if TEMPORAL in report)
        if history_samples == 1 and all_temporal:
            raise SmokeTestError("cap-one temporal work appeared during warm-up, acquisition, or shutdown")
        return {"history_samples": history_samples, LIT_COMPLETED_GPU_FRAMES: frames, "retained_temporal_ranges": retained.get(TEMPORAL, {}).get(LIT_GPU_SAMPLES, 0), "all_completed_temporal_ranges": all_temporal, "finalized_reports": len(reports),
            "expected_temporal_ranges_per_frame": int(history_samples > 1), "coverage_tolerance": "max(2 completed ranges, 2% of completed GPU frames)"}
