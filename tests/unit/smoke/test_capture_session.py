import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest import mock

from capture import session
from capture.arguments import WindowCaptureArguments
from capture.outcome import STRICT_LOG_FAILURE_MESSAGES, SmokeTestError
from capture.validation import FRAMEBUFFER_CAPTURE_READY_MESSAGE, validate_scene_expectations


class ApplicationCaptureTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        output = Path(directory.name) / "frame.bmp"
        self.args = WindowCaptureArguments(STRICT_LOG_FAILURE_MESSAGES).parse_args([
            "--executable", sys.executable, "--output", str(output), "--application-capture", "--no-logserver",
        ])
        self.process = mock.Mock()
        self.process.poll.return_value = 0
        self.frame = SimpleNamespace(handle=0, appears_empty_or_white=True, has_pixel_variation=False)

        def launch(*args):
            output.touch()
            return self.process

        self.patch(session, "launch_logserver", return_value=(None, 0, None, {}, ""))
        self.patch(session, "launch_testbed", side_effect=launch)
        self.patch(session, "shutdown_logserver_and_collect", return_value=FRAMEBUFFER_CAPTURE_READY_MESSAGE)
        self.terminate = self.patch(session.CaptureProcessTermination, "terminate_process", return_value=(0, ""))
        self.patch(session, "read_bmp_24", return_value=self.frame)

    def patch(self, owner, name, **options):
        replacement = mock.patch.object(owner, name, **options)
        self.addCleanup(replacement.stop)
        return replacement.start()

    def test_flat_startup_validation_is_local_to_one_capture(self):
        self.assertIs(session.launch_and_capture_application(self.args, validate=validate_scene_expectations), self.frame)
        with self.assertRaisesRegex(SmokeTestError, "blank or white"):
            session.launch_and_capture_application(self.args)

    def test_resize_uses_launched_process_and_preserves_handle_for_shutdown(self):
        self.frame.appears_empty_or_white = False
        self.frame.has_pixel_variation = True
        resize = mock.Mock(return_value=1234)
        self.assertIs(session.launch_and_capture_application(self.args, prepare_window=resize), self.frame)
        resize.assert_called_once_with(self.process)
        self.assertEqual(self.terminate.call_args.args[2], 1234)

    def test_resize_failure_still_terminates_the_process(self):
        resize = mock.Mock(side_effect=SmokeTestError("window disappeared"))
        with self.assertRaisesRegex(SmokeTestError, "window disappeared"):
            session.launch_and_capture_application(self.args, prepare_window=resize)
        self.terminate.assert_called_once()
        self.assertIs(self.terminate.call_args.args[0], self.process)
