import hashlib
import io
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from converter import gen_gradle_properties
from toolchain import SetupDeclined, SdkLicenseOutput, Tools, download_checked, install_missing_tools


class ToolchainTests(unittest.TestCase):
    def test_license_waits_for_an_explicit_answer_without_newline(self):
        accepted = []
        displayed = []
        reports = []
        reader = SdkLicenseOutput(reports.append, lambda text: displayed.append(text) or True, accepted.append)
        reader.feed("Loading packages\rLicense android-sdk-license:\r\nAndroid SDK terms\nAcce")
        self.assertEqual(accepted, [])
        reader.feed("pt? (y/N): ")
        self.assertEqual(accepted, [True])
        self.assertIn("Android SDK terms", displayed[0])
        self.assertTrue(any("license accepted" in message for message in reports))

    def test_declining_a_package_license_aborts_setup(self):
        accepted = []
        reader = SdkLicenseOutput(lambda line: None, lambda terms: False, accepted.append)
        with self.assertRaises(SetupDeclined):
            reader.feed("License android-sdk-license:\nTerms\nAccept? (y/N):")
        self.assertEqual(accepted, [False])

    def test_existing_tools_are_reused_without_downloads(self):
        tools = Tools(Path("existing-jdk"), Path("existing-sdk"))
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp) / "untouched"
            reused = install_missing_tools(root, tools, self.fail, self.fail)
            self.assertEqual(reused, tools)
            self.assertFalse(root.exists())

    def test_download_verifies_the_archive_digest(self):
        data = b"downloaded test archive"
        with tempfile.TemporaryDirectory() as temp:
            archive = Path(temp) / "tools.zip"
            with patch("toolchain.urlopen", return_value=io.BytesIO(data)):
                with self.assertRaisesRegex(ValueError, "SHA-256"):
                    download_checked("https://example.com/tools.zip", "0" * 64, archive, "tools", lambda line: None)
            with patch("toolchain.urlopen", return_value=io.BytesIO(data)):
                download_checked("https://example.com/tools.zip", hashlib.sha256(data).hexdigest(),
                                 archive, "tools", lambda line: None)
            self.assertEqual(archive.read_bytes(), data)

    def test_low_memory_limits_the_gradle_heap_and_workers(self):
        low = gen_gradle_properties(low_memory=True)
        self.assertIn("-Xmx1024m", low)
        self.assertIn("org.gradle.workers.max=1", low)
        self.assertIn("-Xmx2048m", gen_gradle_properties())
