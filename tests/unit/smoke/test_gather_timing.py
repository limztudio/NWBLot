import unittest

from benchmark.gather_contract import CPU, FROZEN_SETTINGS, GPU_BASE, GPU_TRANSPARENT
from benchmark.gather_measurement import GatherMeasurement
from benchmark.gpu_scopes import COMPOSITE
from capture.outcome import SmokeTestError
from reflection.gpu_coverage import BUILD_ARGS


class GatherTimingTests(unittest.TestCase):
    def test_startup_clears_and_separate_passes_cannot_count_as_measured_refraction(self):
        config = {**FROZEN_SETTINGS, "type": "configuration", "schema": 3, "workload": "shared", "mode": "timing", "successful_frames": 384,
            "renderers": 65, "transparent_renderers": 64, "runtime_renderers": 0, "runtime_owners": 0}
        costs = {scope: .1 for scope in CPU}
        costs.update({"graphics.frame": 2., "graphics.render": 1.})
        cpu = [{"type": "cpu", "source_frame": i, "publish_frame": i, "scopes_ms": costs} for i in range(96, 352)]
        interval = {"type": "gpu", "first_source_frame": 96, "last_source_frame": 351, "publish_frame": 352, "samples": 256, "total_ms": 1.}
        clear = {**interval, "scope": "render.avboit_clear", "first_source_frame": 1, "last_source_frame": 1, "publish_frame": 2, "samples": 1}
        measured = [{**interval, "scope": scope} for scope in (*GPU_BASE, *GPU_TRANSPARENT)]

        def read(publications):
            return GatherMeasurement.summarize_rows([config, *cpu, clear, *publications, {"type": "complete"}], "shared", "timing")

        self.assertNotIn(clear["scope"], read(measured)["gpu"])
        with self.assertRaises(SmokeTestError):
            GatherMeasurement.summarize_rows([{**config, "schema": 2}, *cpu, *measured, {"type": "complete"}], "shared", "timing")
        for scope in (clear["scope"], COMPOSITE, BUILD_ARGS, "render.avboit_extinction"):
            with self.subTest(extra=scope), self.assertRaises(SmokeTestError):
                read([*measured, {**interval, "scope": scope}])
        for scope in ("render.avboit.refraction_capture", "render.avboit.refraction_resolve", "render.deferred_present"):
            with self.subTest(missing=scope), self.assertRaises(SmokeTestError):
                read([row for row in measured if row["scope"] != scope])
