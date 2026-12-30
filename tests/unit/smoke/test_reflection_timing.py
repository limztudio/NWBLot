import unittest

from benchmark.gpu_scopes import COMPOSITE
from capture.outcome import SmokeTestError
from reflection.gpu_coverage import (
    BUILD_ARGS,
    DEPTH,
    HARDWARE,
    TEMPORAL,
    ReflectionGpuCoverage,
)
from reflection.optical_evidence import ReflectionOpticalEvidence
from reflection.timing import Variant


class ReflectionTimingTests(unittest.TestCase):
    @staticmethod
    def summaries(variant):
        return {scope: {"gpu_samples": 120, "reports": 6, "mean_ms": 1.0} for scope in ReflectionGpuCoverage.required_scopes(variant)}

    def test_direct_presentation_and_argument_setup_require_only_the_recorded_passes(self):
        direct = Variant("hybrid", "hybrid")
        summaries = self.summaries(direct)
        self.assertNotIn(COMPOSITE, summaries)
        self.assertNotIn(BUILD_ARGS, summaries)
        self.assertIn(HARDWARE, summaries)
        self.assertIn(DEPTH, summaries)
        ReflectionGpuCoverage.validate_coverage(summaries, direct, 6, 100)
        self.assertEqual(ReflectionGpuCoverage.kernel_work_ms(summaries, direct), 3.0)
        for absent in (HARDWARE, DEPTH, "render.deferred_present", "render.reflection_classify"):
            with self.subTest(absent=absent), self.assertRaises(SmokeTestError):
                ReflectionGpuCoverage.validate_coverage({k: v for k, v in summaries.items() if k != absent}, direct, 6, 100)
        for extra in (COMPOSITE, BUILD_ARGS):
            with self.subTest(extra=extra), self.assertRaises(SmokeTestError):
                ReflectionGpuCoverage.validate_coverage({**summaries, extra: summaries[HARDWARE]}, direct, 6, 100)
        summaries[DEPTH]["gpu_samples"] *= 10
        with self.assertRaises(SmokeTestError):
            ReflectionGpuCoverage.validate_coverage(summaries, direct, 6, 100)

    def test_feedback_requires_argument_build_and_temporal_coverage_tracks_history(self):
        variant = Variant("feedback", "hybrid", temporal=True, feedback=True)
        summaries = self.summaries(variant)
        self.assertIn(BUILD_ARGS, summaries)
        self.assertIn(TEMPORAL, summaries)
        ReflectionGpuCoverage.validate_coverage(summaries, variant, 6, 100, history_samples=16)
        with self.assertRaises(SmokeTestError):
            ReflectionGpuCoverage.validate_coverage(summaries, variant, 6, 100, history_samples=1)
        del summaries[TEMPORAL]
        ReflectionGpuCoverage.validate_coverage(summaries, variant, 6, 100, history_samples=1)
        with self.assertRaises(SmokeTestError):
            ReflectionGpuCoverage.validate_coverage(summaries, variant, 6, 100, history_samples=16)
        del summaries[BUILD_ARGS]
        with self.assertRaises(SmokeTestError):
            ReflectionGpuCoverage.validate_coverage(summaries, variant, 6, 100, history_samples=1)


class ReflectionDispatchTests(unittest.TestCase):
    def test_direct_csg_continuation_is_bounded_by_admitted_rays_and_uses_both_sparse_groups(self):
        sample = {"candidates": 128, "effective_budget": 2, "queue_capacity": 64}
        record = {"optical_candidates": 0, "csg_candidates": 2, "primary_groups": 1, "optical_groups": 0, "csg_groups": 2}
        ReflectionOpticalEvidence.validate_workgroups(record, sample, "optical_csg_cap")
        for field, value in (("optical_candidates", 3), ("csg_candidates", 3), ("csg_groups", 1), ("primary_groups", 2)):
            with self.subTest(field=field), self.assertRaises(SmokeTestError):
                ReflectionOpticalEvidence.validate_workgroups({**record, field: value}, sample, "optical_csg_cap")
