import contextlib
import io
import json
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import xml.etree.ElementTree as ET

if __package__:
    from . import adhd_gpu_hardware as hardware
else:
    import adhd_gpu_hardware as hardware


ADAPTER = {
    "adapter_name": "Synthetic GPU", "vendor_id": 42, "device_id": 32,
    "driver_name": "Test driver", "driver_id": 8, "driver_version": 4294967295,
    "software": 0, "uuid": "0123456789abcdef" * 2, "luid": "", "wave_size": 32,
}
PASS = "70,70,71,70,1,70,9999/100,100,100,100,100,100,100"
FAIL = "71,71,71,71,70,70,70/100,100,100,100,100,100,100"


class HardwareTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.directory = Path(tmp.name)
        self.output = self.directory / "report.json"
        self.timings = dict.fromkeys(hardware.TIMINGS, PASS)
        self.adapters = {}
        self.active = None
        self.filters = []

    def fake_gtest(self, command, *, env, cwd, check):
        self.assertTrue(check)
        self.assertEqual(cwd, self.directory)
        self.assertEqual(env["NWB_ADHD_TEST_ADAPTER"], "0")
        test_filter = next(arg.split("=", 1)[1] for arg in command if arg.startswith("--gtest_filter="))
        self.filters.append(test_filter)
        self.assertEqual("--gtest_also_run_disabled_tests" in command, test_filter == hardware.CALIBRATION)
        if test_filter != hardware.VERIFY_PROFILE:
            self.assertNotIn("NWB_ADHD_DISPATCH_PROFILE", env)
        root = ET.Element("testsuites")
        suite = ET.SubElement(root, "testsuite", name="EcsGraphics")
        for case in hardware.PARITY_CASES if test_filter == hardware.PARITY_FILTER else (test_filter,):
            if self.adapters.get(case) == "missing":
                continue
            test = ET.SubElement(suite, "testcase", name=case.split(".")[1], classname="EcsGraphics", status="run", result="completed")
            properties = ET.SubElement(test, "properties")
            values = dict(ADAPTER)
            if self.adapters.get(case) == "skipped":
                test.set("result", "skipped")
                ET.SubElement(test, "skipped")
            else:
                values.update(self.adapters.get(case, {}))
            if case == hardware.CALIBRATION:
                values.update(self.timings)
            if case == hardware.VERIFY_PROFILE:
                values["active_profile"] = self.active or env["NWB_ADHD_DISPATCH_PROFILE"]
                for mode, value in zip(hardware.MODES, env["NWB_ADHD_DISPATCH_PROFILE"].split(":")[-4:]):
                    values.setdefault(f"observed_{mode}", value)
            for name, value in values.items():
                ET.SubElement(properties, "property", name=name, value=str(value))
        path = next(arg.split("xml:", 1)[1] for arg in command if arg.startswith("--gtest_output=xml:"))
        ET.ElementTree(root).write(path, encoding="utf-8")

    def invoke(self, *options, error=None):
        args = [*map(str, options), "--output", str(self.output)]
        with patch.dict(os.environ, NWB_ADHD_DISPATCH_PROFILE="inherited"), patch.object(
            hardware.subprocess, "run", self.fake_gtest
        ), contextlib.redirect_stderr(io.StringIO()) as stderr:
            result = hardware.main(args)
        self.assertEqual(result, int(error is not None), stderr.getvalue())
        report = json.loads(self.output.read_text(encoding="utf-8"))
        self.assertEqual(report["status"], "failed" if error else "passed")
        if error:
            self.assertIn(error, report["error"])
            self.assertNotIn("profile", report)
        return report

    def calibrate(self, error=None):
        return self.invoke("--executable", "fake.exe", "--working-directory", self.directory,
                           "--adapter", "0", "--calibrate", error=error)

    def test_cutoffs_require_both_workloads_at_every_size(self):
        self.timings["timing_direct_staged_32_256"] = FAIL
        self.timings["timing_graph_resident_1_64"] = FAIL
        report = self.calibrate()
        self.assertEqual(self.filters, [hardware.PARITY_FILTER, hardware.CALIBRATION, hardware.VERIFY_PROFILE])
        self.assertEqual(report["profile"], f"v1:{ADAPTER['uuid']}:4294967295:128:128:0:65536")
        self.assertEqual(len(report["timings_ns"]), 96)
        self.assertEqual(report["timings_ns"]["timing_graph_staged_32_131072"]["cpu"][-1], 9999)

    def test_invalid_measurements_are_rejected_even_beyond_cutoff(self):
        key = "timing_graph_staged_32_131072"
        for value in ("1/2", PASS.replace("9999", "0"), PASS.replace("9999", "-3"), PASS + "/3"):
            with self.subTest(value=value), self.assertRaises(ValueError):
                hardware.measure({**self.timings, key: value})
        del self.timings[key]
        self.calibrate(error="incomplete")

    def test_missing_or_skipped_parity_cannot_be_calibrated(self):
        for status in ("missing", "skipped"):
            self.adapters[hardware.PARITY_CASES[0]] = status
            self.calibrate(error=status)
        self.assertEqual(self.filters, [hardware.PARITY_FILTER] * 2)

    def test_rejects_invalid_hardware_identifiers(self):
        for fields in ({"uuid": ADAPTER["uuid"].upper()}, {"luid": "zz"}, {"driver_version": 1 << 32}, {"wave_size": 0}):
            with self.subTest(fields=fields), self.assertRaises(ValueError):
                hardware.identify({**ADAPTER, **fields})

    def test_requires_same_adapter_and_profile_round_trip(self):
        self.adapters[hardware.CALIBRATION] = {"device_id": 33}
        self.calibrate(error="adapter changed")
        self.adapters.clear()
        self.adapters[hardware.VERIFY_PROFILE] = {"observed_direct_staged": 32}
        self.calibrate(error="observed dispatch cutoffs")
        self.adapters.clear()
        self.active = "stale"
        self.calibrate(error="active_profile")

    def test_non_native_results_do_not_qualify_for_calibration(self):
        for fields in ({"software": 1}, {"driver_id": 23}, {"driver_name": "MoltenVK"}, {"translation": 1}):
            self.adapters = dict.fromkeys(hardware.PARITY_CASES, fields)
            self.calibrate(error="native GPU")
        self.assertEqual(self.filters, [hardware.PARITY_FILTER] * 4)

    def test_vendor_count_excludes_duplicates_and_translated_reports(self):
        reports = []
        for index, fields in enumerate(({}, {"device_id": 77}, {"vendor_id": 99, "driver_id": 23}, {"vendor_id": 43})):
            self.adapters = dict.fromkeys(hardware.PARITY_CASES, fields)
            self.invoke("--executable", self.directory / "fake.exe", "--adapter", 0)
            reports.append(self.output.rename(self.directory / f"{index}.json"))
        self.invoke("--summarize", *reports[:3], "--require-vendors", 2, error="require 2")
        report = self.invoke("--summarize", *reports, "--require-vendors", 2)
        self.assertEqual(report["native_vendor_ids"], [42, 43])
        reports[0].write_text('{"status":"failed"}', encoding="utf-8")
        self.invoke("--summarize", *reports, error="passing hardware report")


if __name__ == "__main__":
    unittest.main()
