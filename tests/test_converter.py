import tempfile
import unittest
from pathlib import Path
from xml.etree import ElementTree

from converter import (
    AppOptions, discover_web_project, gen_manifest, inspect_device_access,
    parse_permissions, write_android_project,
)


class WebsitePackagingTests(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name).resolve()
        self.site = self.root / "site"
        self.site.mkdir()

    def write(self, path, text):
        destination = self.site / path
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_text(text, encoding="utf-8")

    def test_packaging_preserves_public_paths_and_keeps_bridge_separate(self):
        self.write("home page.html", '<script src="/bridge.js"></script>')
        self.write("guide/index.html", "<h1>Guide</h1>")
        self.write("bridge.js", "window.siteCode = true;")
        self.write("styles/main.css", "body { color: red; }")
        self.write(".env", "not public")
        self.write("node_modules/demo/module.js", "not shipped")
        self.write("package.json", "{}")

        site = discover_web_project(self.site, Path("home page.html"))
        self.assertEqual(site.entry_url, "/home%20page.html")
        self.assertEqual(set(site.assets), {
            Path("home page.html"), Path("guide/index.html"),
            Path("bridge.js"), Path("styles/main.css"),
        })

        options = AppOptions("Test", "com.example.test", "2.5", 25, offline=True, spa=True)
        project = self.root / "project"
        write_android_project(project, site, options)
        source = project / "app/src/main"
        assets = source / "assets"
        self.assertIn("window.siteCode", (assets / "site/bridge.js").read_text(encoding="utf-8"))
        self.assertIn("AndroidNative", (assets / "bridge.js").read_text(encoding="utf-8"))
        java = (source / "java/com/example/test/MainActivity.java").read_text(encoding="utf-8")
        self.assertIn('ENTRY_PATH = "/home%20page.html";', java)
        self.assertIn("SPA_FALLBACK = true;", java)
        gradle = (project / "app/build.gradle").read_text(encoding="utf-8")
        self.assertIn("versionCode 25", gradle)

    def test_rejects_parent_entry_and_preserves_single_file_mode(self):
        self.write("index.html", "<p>Home</p>")
        self.write("other.js", "window.example = true;")
        with self.assertRaisesRegex(ValueError, "relative"):
            discover_web_project(self.site, Path("../index.html"))
        single = discover_web_project(self.site / "index.html", None)
        self.assertEqual(single.assets, (Path("index.html"),))

    def test_offline_manifest_omits_internet_and_applies_orientation(self):
        options = AppOptions("Test", "com.example.test", "1.0", 1, "portrait", offline=True)
        manifest = ElementTree.fromstring(gen_manifest(options))
        android = "{http://schemas.android.com/apk/res/android}"
        self.assertIsNone(manifest.find("uses-permission"))
        self.assertEqual(manifest.find("application/activity").get(android + "screenOrientation"), "portrait")


    def test_permission_audit_includes_secondary_pages_and_scripts(self):
        self.write("index.html", "<pre>navigator.geolocation.getCurrentPosition()</pre>")
        self.write("library/import.html", '<input type="file" accept=".jpg" multiple capture>')
        self.write("library/folder.html", '<input type="file" webkitdirectory>')
        self.write("scripts/camera.mjs", "navigator.mediaDevices.getUserMedia({video: true, audio: false})")
        self.write("scripts/map.js", "navigator.geolocation.getCurrentPosition(showLocation)")
        report = inspect_device_access(discover_web_project(self.site, None))
        self.assertEqual(report["camera"], [Path("scripts/camera.mjs")])
        self.assertNotIn("microphone", report)
        self.assertEqual(report["location"], [Path("scripts/map.js")])
        self.assertEqual(report["image import"], [Path("library/import.html")])
        self.assertEqual(report["folder picker"], [Path("library/folder.html")])
        self.assertIn("media capture input", report)
        self.assertIn("multiple files", report)

    def test_permission_override_controls_manifest_and_runtime(self):
        self.write("index.html", "<p>Home</p>")
        options = AppOptions("Test", "com.example.test", "1.0", 1, permissions=parse_permissions("camera"))
        project = self.root / "project"
        write_android_project(project, discover_web_project(self.site, None), options)
        source = project / "app/src/main"
        manifest = ElementTree.parse(source / "AndroidManifest.xml")
        android = "{http://schemas.android.com/apk/res/android}"
        declared = {node.get(android + "name") for node in manifest.findall("uses-permission")}
        self.assertEqual(declared, {"android.permission.CAMERA", "android.permission.INTERNET"})
        provider = manifest.find("application/provider")
        self.assertEqual(provider.get(android + "exported"), "false")
        self.assertEqual(provider.get(android + "authorities"), "${applicationId}.webcapture")
        java = (source / "java/com/example/test/WebPermissions.java").read_text(encoding="utf-8")
        self.assertIn("CAMERA = true;", java)
        self.assertIn("MICROPHONE = false;", java)
        self.assertEqual(parse_permissions("none"), frozenset())


if __name__ == "__main__":
    unittest.main()
