import unittest

from benchmark.gpu_scopes import COMPOSITE
from capture.outcome import SmokeTestError
from refraction.density import wall_frames
from refraction.density_comparison import (
    BASE_SCOPES,
    TILE_SCOPES,
    RefractionDensityComparison,
    work_per_frame,
)


class RefractionTimingTests(unittest.TestCase):
    @staticmethod
    def trial(arm, scheduling):
        required = BASE_SCOPES + (TILE_SCOPES if scheduling == "tiled" else ())
        scopes = {scope: {"gpu_samples": 120, "total_ms": 30, "mean_ms": .25} for scope in required}
        return {"block": 0, "arm": arm, "scheduling": scheduling, "baseline_scheduling": "full-frame",
            "refraction_work_per_frame_ms": .5 if scheduling == "tiled" else .25,
            "total_effect_work_per_frame_ms": 1. if scheduling == "tiled" else .5,
            "scopes": scopes, "wall_frame": {"eligible": False, "reason": "missing FPS report"}}

    def test_undeclared_or_mixed_scheduling_cannot_change_paired_work(self):
        baseline = self.trial("baseline", "full-frame")
        candidate = self.trial("candidate", "tiled")
        result = RefractionDensityComparison.comparison([baseline, candidate], 1, "full-frame")
        metric = result["metrics"]["argument_clear_plus_classification_plus_resolve_plus_present_per_frame_ms"]
        self.assertEqual((metric["baseline"], metric["candidate"]), (.5, 1.))
        for field in ("scheduling", "baseline_scheduling", "refraction_work_per_frame_ms", "total_effect_work_per_frame_ms"):
            for trial in (baseline, candidate):
                original = trial.pop(field)
                with self.subTest(field=field, arm=trial["arm"]), self.assertRaises(SmokeTestError):
                    RefractionDensityComparison.comparison([baseline, candidate], 1, "full-frame")
                trial[field] = original
        with self.assertRaises(SmokeTestError):
            RefractionDensityComparison.comparison([baseline, candidate], 1, "tiled")

    def test_missing_durations_and_unexpected_passes_cannot_be_charged_as_zero(self):
        scopes = self.trial("candidate", "tiled")["scopes"]
        for scope in scopes:
            with self.subTest(scope=scope), self.assertRaises(SmokeTestError):
                work_per_frame({**scopes, scope: {"gpu_samples": 120}}, "tiled")
        with self.assertRaises(SmokeTestError):
            work_per_frame({**scopes, COMPOSITE: scopes["render.deferred_present"]}, "tiled")
        with self.assertRaises(SmokeTestError):
            work_per_frame(scopes, "full-frame")
        for scope in TILE_SCOPES:
            with self.subTest(scope=scope), self.assertRaises(SmokeTestError):
                work_per_frame({k: v for k, v in scopes.items() if k != scope}, "tiled")

    def test_reflection_report_cannot_stand_in_for_missing_refraction_callback(self):
        report = ": fps avg=100 frame_ms avg=10 min=9 max=11 frames=50 seconds=0.5"
        gpu = "=== interval: 50 frames / 0.5000s ==="
        other = "ReflectionSmokeProject" + report
        self.assertFalse(wall_frames(other, gpu, 0, 1, 1000)["eligible"])
        log = other + "\nRefractionSmokeProject" + report
        self.assertTrue(wall_frames(log, gpu, 0, 1, 1000)["eligible"])
        self.assertFalse(wall_frames(log, gpu, 0, 2, 1000)["eligible"])
