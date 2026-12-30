import tempfile
import unittest
from pathlib import Path

from capture.logs import logserver_scope, snapshot_log_files
from capture.outcome import SmokeTestError
from capture.runtime import shutdown_logserver_and_collect
from capture.validation import validate_expected_log_messages


class CaptureLogTests(unittest.TestCase):
    def test_overlapping_servers_keep_distinct_logs_through_validation_and_shutdown(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            first = root / "logserver_20260102_030405_72_0.log"
            other = root / "logserver_20260102_030405_172_0.log"
            first.write_text("previous run\n", encoding="utf-8")
            other.write_text("previous diagnostic\n", encoding="utf-8")
            baseline, pattern = logserver_scope(snapshot_log_files(root, "logserver_*.log"), 72)
            with first.open("a", encoding="utf-8") as stream:
                stream.write("own dispatch")
            (root / "logserver_20260102_030406_72_1.log").write_text("own shutdown", encoding="utf-8")
            other.write_text("[ERROR] other dispatch", encoding="utf-8")
            validate_expected_log_messages(root, baseline, pattern, ("own dispatch",), ("[ERROR]",))
            with self.assertRaisesRegex(SmokeTestError, "missing log message"):
                validate_expected_log_messages(root, baseline, pattern, ("other dispatch",), ())
            logs = shutdown_logserver_and_collect(None, root, baseline, pattern)
            self.assertEqual(logs, "own dispatch\nown shutdown")
            first.write_text("short", encoding="utf-8")
            with self.assertRaisesRegex(SmokeTestError, "log file shrank"):
                validate_expected_log_messages(root, baseline, pattern, ("own dispatch",), ())
