import importlib.util
from pathlib import Path
import tempfile
import unittest

if importlib.util.find_spec("tkinter") is None:
    raise unittest.SkipTest("Desktop history uses the optional Tkinter front end")

from desktop import history_result, log_preview


class DesktopHistoryTests(unittest.TestCase):
    def test_windows_logs_keep_clean_status_labels(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "build.log"
            path.write_bytes(b"Android project generated\r\nDesktop result: Project generated\r\n")
            preview = log_preview(path)
        self.assertNotIn("\r", preview)
        self.assertEqual(history_result(preview), "Project generated")

    def test_large_history_preview_keeps_the_build_outcome(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "old-build.log"
            path.write_bytes((b"Gradle output\n" * 1000) + b"BUILD FAILED\nDesktop result: Failed\n")
            preview = log_preview(path, limit=1024)
        self.assertIn("Showing the end of this log", preview)
        self.assertEqual(history_result(preview), "Failed")

    def test_history_recognizes_previous_desktop_logs(self):
        self.assertEqual(history_result("APK -> output/app.apk\n"), "APK built")
        self.assertEqual(history_result("Android build tools are ready."), "Tools ready")
        self.assertEqual(history_result("[ERROR] Stopped\nOpen in Android Studio:\n"), "Failed")
