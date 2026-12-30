import unittest

import benchmark.cpu_gpu_timing as timing
from capture.outcome import SmokeTestError


class TimingPublicationTests(unittest.TestCase):
    measurement = {"first": 10, "last": 12, "seconds": 1.0}

    @staticmethod
    def diagnostic():
        lines = ["NWB_SMOKE_CPU_GPU_DIAGNOSTIC 1", "capture cpu=1 gpu=1 memory=0 diagnostic_only=1", "window 10 12 20 22 1"]
        scopes = [(0, i, name) for i, name in enumerate(sorted(timing.REQUIRED_CPU))] + [(1, 0, "render.frame")]
        lines.extend(f"scope {domain} {index} 1 {name}" for domain, index, name in scopes)
        for frame in (20, 21, 22):
            sample = frame - 1
            lines.extend(f"sample {domain} {index} 1 {frame} {frame - 10} {sample} {sample} {sample} 1 0.01 0.01 0.01 0.01" for domain, index, _ in scopes)
        lines.append(f"complete {3 * len(scopes)} {len(scopes)}")
        return lines

    def test_both_domains_can_publish_through_the_closing_observation(self):
        result = timing.parse_publications("\n".join(self.diagnostic()), self.measurement)
        self.assertEqual(len(result["publications"]), 3 * len(result["scopes"]))
        self.assertTrue(all(row["records"] == 2 and row["excluded_records"] == 1 for row in result["scopes"]))

    def test_completion_cannot_claim_more_than_one_publication_per_scope_and_frame(self):
        lines = self.diagnostic()
        _, records, scopes = lines[-1].split()
        lines[-1] = f"complete {int(records) + 1} {scopes}"
        with self.assertRaisesRegex(SmokeTestError, "exceed the measurement window"):
            timing.parse_publications("\n".join(lines), self.measurement)

    def test_scope_cannot_publish_twice_in_one_observation(self):
        lines = self.diagnostic()
        index = next(i for i, line in enumerate(lines) if line.startswith("sample 0 0 1 21 "))
        lines[index] = lines[index].replace(" 21 11 ", " 20 10 ")
        with self.assertRaisesRegex(SmokeTestError, "observation frame did not advance"):
            timing.parse_publications("\n".join(lines), self.measurement)
