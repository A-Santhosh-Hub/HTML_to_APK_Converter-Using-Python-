"""Build an Android APK from a static website or a single HTML file."""

import argparse
import json
import logging
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
from contextlib import contextmanager
from dataclasses import dataclass
from pathlib import Path
from datetime import datetime
from html import unescape
from html.parser import HTMLParser
from urllib.parse import quote
from xml.sax.saxutils import escape as xml_escape

# ─────────────────────────────────────────────────────────────────────────────
# CONFIGURATION
# ─────────────────────────────────────────────────────────────────────────────
BASE_DIR     = Path(__file__).parent.resolve()
INPUT_DIR    = BASE_DIR / "input_project"
BUILD_DIR    = BASE_DIR / "build" / "android_project"
OUTPUT_DIR   = BASE_DIR / "output"
LOG_DIR      = BASE_DIR / "logs"
DEFAULT_ICON = BASE_DIR / "desktop_assets" / "default-app-icon.png"

APP_NAME     = "MyWebApp"
PACKAGE_NAME = "com.santhosh.generatedapp"
VERSION_CODE = 1
VERSION_NAME = "1.0"
MIN_SDK      = 24
TARGET_SDK   = 34
COMPILE_SDK  = 34
BUILD_TOOLS  = "34.0.0"

BUILDER_VERSION = "5.1"

WEB_EXTENSIONS = frozenset("""
    .html .htm .css .js .mjs .json .webmanifest .wasm
    .svg .png .jpg .jpeg .gif .webp .avif .ico .bmp
    .woff .woff2 .ttf .otf
    .mp3 .wav .ogg .oga .m4a .mp4 .m4v .webm .ogv .vtt
    .txt .csv .pdf .xml
""".split())
SKIPPED_DIRECTORIES = {"node_modules", "__pycache__"}
SKIPPED_FILES = {"package.json", "package-lock.json", "composer.json", "composer.lock"}


DEVICE_PERMISSIONS = {
    "camera": ("CAMERA",),
    "microphone": ("RECORD_AUDIO",),
    "location": ("ACCESS_COARSE_LOCATION", "ACCESS_FINE_LOCATION"),
}


@dataclass(frozen=True)
class WebProject:
    root: Path
    entry: Path
    assets: tuple[Path, ...]

    @property
    def entry_url(self) -> str:
        return "/" + quote(self.entry.as_posix())


@dataclass(frozen=True)
class AppOptions:
    name: str
    package: str
    version_name: str
    version_code: int
    orientation: str = "auto"
    offline: bool = False
    spa: bool = False
    icon: Path | None = None
    permissions: frozenset[str] = frozenset()
    low_memory: bool = False


BANNER = f"""
+--------------------------------------------------------------+
|         HTML  ->  APK  Builder   v{BUILDER_VERSION}                       |
|         Developed By SanStudio                              |
+--------------------------------------------------------------+
"""

# ─────────────────────────────────────────────────────────────────────────────
# LOGGING
# ─────────────────────────────────────────────────────────────────────────────
log = logging.getLogger("apk_builder")


def configure_logging() -> Path:
    LOG_DIR.mkdir(parents=True, exist_ok=True)
    timestamp = datetime.now().strftime("%Y%m%d_%H%M%S_%f")
    log_file = LOG_DIR / f"build_{timestamp}.log"
    logging.basicConfig(
        level=logging.INFO,
        format="%(asctime)s [%(levelname)s] %(message)s",
        handlers=[
            logging.FileHandler(log_file, encoding="utf-8"),
            logging.StreamHandler(sys.stdout),
        ],
    )
    return log_file


# ─────────────────────────────────────────────────────────────────────────────
# STEP 1  —  HTML ANALYZER
# ─────────────────────────────────────────────────────────────────────────────
class HTMLFeatureDetector(HTMLParser):
    def __init__(self):
        super().__init__()
        self.features = {
            "internet":       False,
            "images":         False,
            "iframe":         False,
            "external_links": False,
            "local_storage":  False,
            "drag_drop":      False,
            "file_chooser":   False,
            "file_download":  False,
            "live_preview":   False,
            "media":          False,
            "dark_mode":      False,
            "clipboard":      False,
            "scripts":        [],
            "external_urls":  [],
        }
        self._raw = ""

    def feed_html(self, html: str):
        self._raw = html
        self.feed(html)
        self._post_scan()

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        src  = a.get("src") or ""
        href = a.get("href") or ""

        if tag == "img":
            self.features["images"] = True
            if src.startswith("http"):
                self.features["internet"] = True
        elif tag == "script":
            if src.startswith("http"):
                self.features["internet"] = True
                self.features["scripts"].append(src)
        elif tag == "link":
            if href.startswith("http"):
                self.features["internet"] = True
        elif tag == "iframe":
            self.features["iframe"] = True
            if src.startswith("http"):
                self.features["internet"] = True
        elif tag == "a":
            if "download" in a:
                self.features["file_download"] = True
            if href.startswith("http"):
                self.features["external_links"] = True
                self.features["internet"] = True
                self.features["external_urls"].append(href)
        elif tag in ("video", "audio"):
            self.features["media"] = True
        elif tag == "input":
            if (a.get("type") or "").lower() == "file":
                self.features["file_chooser"] = True

    def _post_scan(self):
        h = self._raw
        if re.search(r'localStorage|sessionStorage', h):
            self.features["local_storage"] = True
        if re.search(r'draggable|ondrop|ondragover|["\']drop["\']', h):
            self.features["drag_drop"] = True
            self.features["file_chooser"] = True
        if re.search(r'prefers-color-scheme|dark-mode|darkMode|data-theme', h):
            self.features["dark_mode"] = True
        if re.search(r'fetch\s*\(|XMLHttpRequest|axios\.', h):
            self.features["internet"] = True
        if re.search(r'WebSocket', h):
            self.features["internet"] = True
        if re.search(
            r'URL\.createObjectURL|createObjectURL|\.download\s*=|saveAs\s*\('
            r'|FileSaver|Blob\s*\(|data:text|data:application'
            r'|downloadFile|triggerDownload|saveFile|exportFile', h
        ):
            self.features["file_download"] = True
        if re.search(r'window\.open\s*\(|\.open\s*\(\s*["\']', h):
            self.features["live_preview"] = True
        if re.search(r'navigator\.clipboard|execCommand\s*\(\s*["\']copy', h):
            self.features["clipboard"] = True


class HTMLDeviceDetector(HTMLParser):
    def __init__(self):
        super().__init__()
        self.features: set[str] = set()
        self.scripts: list[str] = []
        self.inside_script = False

    def handle_starttag(self, tag, attrs):
        attrs = dict(attrs)
        self.scripts.extend(value for name, value in attrs.items() if name.startswith("on") and value)
        if tag == "script":
            script_type = (attrs.get("type") or "").lower().strip()
            self.inside_script = "src" not in attrs and script_type in {
                "", "module", "text/javascript", "application/javascript",
            }
        if tag != "input" or (attrs.get("type") or "").lower() != "file":
            return
        self.features.add("file picker")
        accept = (attrs.get("accept") or "").lower()
        for kind, extensions in {
            "image": ("jpg", "jpeg", "png", "gif", "svg", "webp", "heic", "avif"),
            "video": ("mp4", "m4v", "webm", "mov", "3gp"),
            "audio": ("mp3", "wav", "m4a", "ogg", "aac", "flac"),
        }.items():
            if kind + "/" in accept or any(ext.strip() in {"." + x for x in extensions}
                                          for ext in accept.split(",")):
                self.features.add(kind + " import")
        if "multiple" in attrs:
            self.features.add("multiple files")
        if "webkitdirectory" in attrs:
            self.features.add("folder picker")
        if "capture" in attrs:
            self.features.add("media capture input")

    def handle_data(self, data):
        if self.inside_script:
            self.scripts.append(data)

    def handle_endtag(self, tag):
        if tag == "script":
            self.inside_script = False


SIMPLE_MEDIA_OPTIONS = re.compile(
    r"\s*\{\s*((?:(?:audio|video)\s*:\s*(?:true|false)\s*,\s*)*"
    r"(?:audio|video)\s*:\s*(?:true|false)\s*,?)\s*\}\s*\)",
    re.IGNORECASE,
)


def inspect_device_access(web: WebProject) -> dict[str, list[Path]]:
    report: dict[str, list[Path]] = {}
    for relative in web.assets:
        if relative.suffix.lower() not in {".html", ".htm", ".js", ".mjs"}:
            continue
        source = web.root / relative
        if source.resolve() != source:
            raise OSError(f"Website file was redirected while scanning: {source}")
        text = source.read_text(encoding="utf-8", errors="replace")
        detected = set()
        if relative.suffix.lower() in {".html", ".htm"}:
            detector = HTMLDeviceDetector()
            detector.feed(text)
            detector.close()
            detected.update(detector.features)
            text = "\n".join(detector.scripts)
        if re.search(r"\b(?:navigator\s*(?:\?\.|\.)\s*geolocation|getCurrentPosition\s*\(|watchPosition\s*\()", text):
            detected.add("location")
        for call in re.finditer(r"\b(?:getUserMedia|webkitGetUserMedia)\s*\(", text):
            options = SIMPLE_MEDIA_OPTIONS.match(text, call.end())
            if options is None:
                detected.update(("camera", "microphone"))
                continue
            for kind in ("audio", "video"):
                if re.search(rf"\b{kind}\s*:\s*true\b", options[1], re.IGNORECASE):
                    detected.add("camera" if kind == "video" else "microphone")
        for feature in sorted(detected):
            report.setdefault(feature, []).append(relative)
    return report


def parse_permissions(value: str) -> frozenset[str] | None:
    selection = value.lower().strip()
    if selection == "auto":
        return None
    if selection == "none":
        return frozenset()
    permissions = frozenset(part.strip() for part in selection.split(","))
    invalid = permissions - DEVICE_PERMISSIONS.keys()
    if invalid:
        raise argparse.ArgumentTypeError("use auto, none, or a list of camera,microphone,location")
    return permissions


def analyze_html(html_path: Path) -> dict:
    log.info("=== STEP 1: Analyzing HTML file ===")
    content = html_path.read_text(encoding="utf-8", errors="replace")
    det = HTMLFeatureDetector()
    det.feed_html(content)
    f = det.features
    log.info("Detected features:")
    for k, v in f.items():
        if isinstance(v, bool):
            log.info("   %-22s %s" % (k, "YES" if v else "no"))
    return f


# ─────────────────────────────────────────────────────────────────────────────
# STEP 2  —  ASSET FILE: bridge.js
#
# This file is placed in assets/ and loaded by MainActivity at runtime.
# Writing it as a plain Python string means ZERO Java escape issues.
# ─────────────────────────────────────────────────────────────────────────────
BRIDGE_JS = r"""
(function () {
  'use strict';
  if (window.top !== window || !window.AndroidNative || window.Android) return;

  var maxBytes = 16 * 1024 * 1024;
  function send(action, data, name, mime) {
    window.AndroidNative.postMessage(JSON.stringify({
      action: action, data: String(data), name: name, mime: mime
    }));
  }

  function fetchDownload(url, name) {
    return fetch(url)
      .then(function (response) { return response.blob(); })
      .then(function (blob) {
        if (blob.size > maxBytes) {
          Android.showToast('The file is too large');
          return;
        }
        var reader = new FileReader();
        reader.onload = function () {
          send('base64', reader.result, name, blob.type);
        };
        reader.onerror = function () { Android.showToast('Could not read the download'); };
        reader.readAsDataURL(blob);
      })
      .catch(function () { Android.showToast('Download failed'); });
  }

  window.Android = {
    downloadBase64: function (data, name, mime) {
      if (/^data:/i.test(data)) {
        var header = data.split(',', 1)[0];
        if (!/;base64$/i.test(header)) return fetchDownload(data, name);
        if (!mime) mime = header.slice(5).split(';', 1)[0];
      }
      send('base64', data, name, mime);
    },
    downloadText: function (data, name, mime) { send('text', data, name, mime); },
    openPreview: function (html) { send('preview', html); },
    showToast: function (message) { send('toast', message); },
    fetchDownload: fetchDownload
  };

  var originalOpen = window.open;
  window.open = function (url, target, features) {
    if (!url || url === 'about:blank') {
      var captured = '';
      return {
        document: {
          write: function (html) { captured += html; },
          writeln: function (html) { captured += html + '\n'; },
          close: function () { Android.openPreview(captured); }
        },
        close: function () {}
      };
    }
    if (String(url).indexOf('blob:') === 0) {
      fetch(url).then(function (response) { return response.text(); })
        .then(function (html) { Android.openPreview(html); })
        .catch(function () { Android.showToast('Could not open preview'); });
      return null;
    }
    return originalOpen.call(window, url, target, features);
  };

  document.addEventListener('click', function (event) {
    var target = event.target;
    var node = target.closest && target.closest('a[download]');
    if (!node || !/^(blob:|data:)/i.test(node.href)) return;
    event.preventDefault();
    fetchDownload(node.href, node.getAttribute('download') || 'download');
  }, true);

  var origAnchorClick = HTMLAnchorElement.prototype.click;
  HTMLAnchorElement.prototype.click = function () {
    if (!this.isConnected && this.hasAttribute('download') && /^(blob:|data:)/i.test(this.href || '')) {
      fetchDownload(this.href, this.getAttribute('download') || 'download');
      return;
    }
    return origAnchorClick.apply(this, arguments);
  };
})();
"""


# ─────────────────────────────────────────────────────────────────────────────
# STEP 3  —  ANDROID FILE GENERATORS
# ─────────────────────────────────────────────────────────────────────────────

def gen_manifest(options: AppOptions) -> str:
    internet_permission = (
        '    <uses-permission android:name="android.permission.INTERNET" />\n'
        if not options.offline else ""
    )
    device_permissions = "".join(
        f'    <uses-permission android:name="android.permission.{android}" />\n'
        for name, permissions in DEVICE_PERMISSIONS.items()
        if name in options.permissions
        for android in permissions
    )
    optional_hardware = "".join(
        f'    <uses-feature android:name="android.hardware.{feature}" android:required="false" />\n'
        for name, features in {
            "camera": ("camera", "camera.autofocus", "camera.front"),
            "microphone": ("microphone",),
            "location": ("location", "location.gps", "location.network"),
        }.items()
        if name in options.permissions
        for feature in features
    )
    orientation = (
        f'            android:screenOrientation="{options.orientation}"\n'
        if options.orientation != "auto" else ""
    )
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<manifest xmlns:android="http://schemas.android.com/apk/res/android">\n'
        + internet_permission + device_permissions + optional_hardware +
        '\n'
        '    <application\n'
        '        android:allowBackup="true"\n'
        '        android:icon="@drawable/ic_launcher"\n'
        '        android:label="@string/app_name"\n'
        '        android:supportsRtl="true"\n'
        '        android:theme="@style/AppTheme"\n'
        '        android:usesCleartextTraffic="false"\n'
        '        android:networkSecurityConfig="@xml/network_security_config">\n'
        '\n'
        '        <activity\n'
        '            android:name=".MainActivity"\n'
        '            android:exported="true"\n'
        + orientation +
        '            android:windowSoftInputMode="adjustResize"\n'
        '            android:configChanges="orientation|screenSize|keyboardHidden|keyboard">\n'
        '            <intent-filter>\n'
        '                <action android:name="android.intent.action.MAIN" />\n'
        '                <category android:name="android.intent.category.LAUNCHER" />\n'
        '            </intent-filter>\n'
        '        </activity>\n'
        '\n'
        '        <provider\n'
        '            android:name=".CaptureFileProvider"\n'
        '            android:authorities="${applicationId}.webcapture"\n'
        '            android:exported="false"\n'
        '            android:grantUriPermissions="true">\n'
        '            <meta-data android:name="android.support.FILE_PROVIDER_PATHS"\n'
        '                android:resource="@xml/web_capture_paths" />\n'
        '        </provider>\n'
        '    </application>\n'
        '\n'
        '</manifest>\n'
    )


def gen_java_source(name: str, web: WebProject, options: AppOptions) -> str:
    source = (BASE_DIR / "android_template" / name).read_text(encoding="utf-8")
    source = source.replace("package com.example.webapp.template;", "package " + options.package + ";", 1)
    if name == "MainActivity.java":
        return (source.replace('"__APP_ENTRY_PATH__"', json.dumps(web.entry_url), 1)
            .replace("/* SPA_FALLBACK */ false", str(options.spa).lower(), 1)
            .replace("/* NETWORK_ENABLED */ true", str(not options.offline).lower(), 1))
    if name == "WebPermissions.java":
        for permission in DEVICE_PERMISSIONS:
            source = source.replace(f"/* {permission.upper()} */ false",
                                    str(permission in options.permissions).lower(), 1)
    return source


def groovy_string(value: str) -> str:
    return json.dumps(value, ensure_ascii=False).replace("$", "\\$")


def gen_build_gradle(pkg: str, version_name: str = VERSION_NAME, version_code: int = VERSION_CODE) -> str:
    lines = [
        "plugins {",
        "    id 'com.android.application'",
        "}",
        "",
        "android {",
        "    compileSdk " + str(COMPILE_SDK),
        "    buildToolsVersion " + groovy_string(BUILD_TOOLS),
        "    namespace '" + pkg + "'",
        "",
        "    defaultConfig {",
        "        applicationId \"" + pkg + "\"",
        "        minSdk " + str(MIN_SDK),
        "        targetSdk " + str(TARGET_SDK),
        "        versionCode " + str(version_code),
        "        versionName " + groovy_string(version_name),
        "        multiDexEnabled true",
        "    }",
        "",
        "    buildTypes {",
        "        release {",
        "            minifyEnabled false",
        "            proguardFiles getDefaultProguardFile('proguard-android-optimize.txt'), 'proguard-rules.pro'",
        "        }",
        "        debug {",
        "            debuggable true",
        "        }",
        "    }",
        "",
        "    compileOptions {",
        "        sourceCompatibility JavaVersion.VERSION_1_8",
        "        targetCompatibility JavaVersion.VERSION_1_8",
        "    }",
        "",
        "    packagingOptions {",
        "        resources {",
        "            excludes += ['/META-INF/**']",
        "        }",
        "    }",
        "}",
        "",
        "dependencies {",
        "    implementation 'androidx.appcompat:appcompat:1.6.1'",
        "    implementation 'com.google.android.material:material:1.11.0'",
        "    implementation 'androidx.webkit:webkit:1.9.0'",
        "    implementation 'androidx.core:core:1.12.0'",
        "    implementation 'androidx.multidex:multidex:2.0.1'",
        "}",
    ]
    return "\n".join(lines) + "\n"


def gen_settings_gradle(app_name: str) -> str:
    project_name = re.sub(r'[\\/:<>"?*|]', "_", app_name).strip(".") or APP_NAME
    lines = [
        "pluginManagement {",
        "    repositories {",
        "        google()",
        "        mavenCentral()",
        "        gradlePluginPortal()",
        "    }",
        "}",
        "dependencyResolutionManagement {",
        "    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)",
        "    repositories {",
        "        google()",
        "        mavenCentral()",
        "    }",
        "}",
        "rootProject.name = " + groovy_string(project_name),
        "include ':app'",
    ]
    return "\n".join(lines) + "\n"


def gen_root_build_gradle() -> str:
    return (
        "plugins {\n"
        "    id 'com.android.application' version '8.2.2' apply false\n"
        "}\n"
    )


def gen_layout() -> str:
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<RelativeLayout xmlns:android="http://schemas.android.com/apk/res/android"\n'
        '    android:layout_width="match_parent"\n'
        '    android:layout_height="match_parent">\n'
        '\n'
        '    <WebView\n'
        '        android:id="@+id/webview"\n'
        '        android:layout_width="match_parent"\n'
        '        android:layout_height="match_parent" />\n'
        '\n'
        '</RelativeLayout>\n'
    )


def gen_styles() -> str:
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<resources>\n'
        '    <style name="AppTheme" parent="Theme.AppCompat.Light.NoActionBar">\n'
        '        <item name="colorPrimary">#2196F3</item>\n'
        '        <item name="colorPrimaryDark">#1976D2</item>\n'
        '        <item name="colorAccent">#03DAC5</item>\n'
        '        <item name="android:windowBackground">@android:color/white</item>\n'
        '    </style>\n'
        '</resources>\n'
    )


def gen_colors() -> str:
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<resources>\n'
        '    <color name="ic_launcher_background">#2196F3</color>\n'
        '</resources>\n'
    )


def gen_launcher_icon() -> str:
    return """<vector xmlns:android="http://schemas.android.com/apk/res/android"
    android:width="48dp" android:height="48dp"
    android:viewportWidth="48" android:viewportHeight="48">
    <path android:fillColor="@color/ic_launcher_background"
        android:pathData="M24,0 A24,24 0,1 0,24 48 A24,24 0,1 0,24 0 Z" />
    <path android:strokeColor="#FFFFFF" android:strokeWidth="2"
        android:pathData="M24,10 A14,14 0,1 0,24 38 A14,14 0,1 0,24 10 Z
            M24,10 C15,10 15,38 24,38 C33,38 33,10 24,10 Z M10,24 L38,24" />
</vector>
"""


def gen_strings(app_name: str) -> str:
    label = xml_escape(app_name.replace("\\", "\\\\").replace('"', '\\"'))
    return f'<resources><string name="app_name">"{label}"</string></resources>\n'


def gen_network_security() -> str:
    return '<network-security-config><base-config cleartextTrafficPermitted="false" /></network-security-config>\n'


def gen_proguard() -> str:
    return (
        '-keep class * extends android.webkit.WebViewClient { *; }\n'
        '-keep class * extends android.webkit.WebChromeClient { *; }\n'
    )


def gen_gradle_properties(low_memory: bool = False) -> str:
    memory = "1024m" if low_memory else "2048m"
    extra_jvm = " -XX:MaxMetaspaceSize=384m" if low_memory else ""
    workers = (
        "org.gradle.workers.max=1\n"
        "org.gradle.parallel=false\n"
        "org.gradle.vfs.watch=false\n"
        if low_memory else ""
    )
    return (
        f"org.gradle.jvmargs=-Xmx{memory}{extra_jvm} -Dfile.encoding=UTF-8\n"
        + workers +
        'android.useAndroidX=true\n'
        'android.enableJetifier=true\n'
    )


def gen_gradle_wrapper_props() -> str:
    return (
        'distributionBase=GRADLE_USER_HOME\n'
        'distributionPath=wrapper/dists\n'
        'distributionUrl=https\\://services.gradle.org/distributions/gradle-8.2-bin.zip\n'
        'distributionSha256Sum=38f66cd6eef217b4c35855bb11ea4e9fbc53594ccccb5fb82dfd317ef8c2c5a3\n'
        'networkTimeout=120000\n'
        'zipStoreBase=GRADLE_USER_HOME\n'
        'zipStorePath=wrapper/dists\n'
    )


# ─────────────────────────────────────────────────────────────────────────────

def discover_web_project(source: Path, entry: Path | None) -> WebProject:
    source = source.expanduser().resolve()
    if source.is_relative_to(BUILD_DIR):
        raise ValueError("Choose input outside the generated Android project.")
    if source.is_file():
        if entry is not None or source.suffix.lower() not in {".html", ".htm"}:
            raise ValueError("--entry requires a website folder, or pass a single HTML file to --input.")
        if source.name.startswith("."):
            raise ValueError("The HTML file must have a visible filename.")
        return WebProject(source.parent, Path(source.name), (Path(source.name),))

    if not source.is_dir():
        raise ValueError(f"Website input does not exist: {source}")
    if BUILD_DIR.is_relative_to(source):
        raise ValueError("Choose a website folder separate from the generated Android project.")
    entry = entry or Path("index.html")
    if entry.is_absolute() or entry.anchor or any(part == ".." for part in entry.parts):
        raise ValueError("--entry must be an HTML path relative to the website folder.")

    assets = []
    names = set()
    for directory, subdirs, filenames in os.walk(source, followlinks=False):
        folder = Path(directory)
        subdirs[:] = sorted(
            name for name in subdirs
            if not name.startswith(".") and name.lower() not in SKIPPED_DIRECTORIES
            and (folder / name).resolve() == folder / name
        )
        for name in sorted(filenames):
            asset = folder / name
            if (name.startswith(".") or name.lower() in SKIPPED_FILES or
                    asset.suffix.lower() not in WEB_EXTENSIONS or not asset.is_file() or
                    asset.resolve() != asset):
                continue
            relative = asset.relative_to(source)
            portable_name = relative.as_posix().casefold()
            if portable_name in names:
                raise ValueError(f"Website files differ only by case: {relative}")
            names.add(portable_name)
            assets.append(relative)
    actual_entry = next((asset for asset in assets if asset == entry), None)
    if actual_entry is None or actual_entry.suffix.lower() not in {".html", ".htm"}:
        raise ValueError(f"Website entry page is missing or excluded: {source / entry}")
    return WebProject(source, actual_entry, tuple(assets))


def validate_icon(icon: Path) -> Path:
    icon = icon.expanduser().resolve()
    with icon.open("rb") as image:
        header = image.read(24)
    if (len(header) != 24 or header[:8] != b"\x89PNG\r\n\x1a\n"
            or header[8:16] != b"\x00\x00\x00\rIHDR"):
        raise ValueError("The launcher icon must be a PNG image.")
    width = int.from_bytes(header[16:20], "big")
    height = int.from_bytes(header[20:24], "big")
    if width != height or not 1 <= width <= 1024:
        raise ValueError("Use a square launcher icon up to 1024 by 1024 pixels.")
    return icon


def build_android_project(web: WebProject, options: AppOptions) -> Path:
    log.info("Generating the Android project")
    if BUILD_DIR.resolve() != BUILD_DIR.absolute():
        raise OSError("The Android build directory points outside the expected path")
    BUILD_DIR.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(
        prefix=".android-project-", dir=BUILD_DIR.parent, ignore_cleanup_errors=True
    ) as stage:
        staged_project = Path(stage) / "project"
        write_android_project(staged_project, web, options)
        previous_project = Path(stage) / "previous"
        if BUILD_DIR.exists():
            try:
                BUILD_DIR.rename(previous_project)
            except PermissionError as exc:
                raise OSError("The generated Android project is in use. Close it in Android Studio and retry.") from exc
        try:
            staged_project.rename(BUILD_DIR)
        except OSError:
            if previous_project.exists():
                previous_project.rename(BUILD_DIR)
            raise
    return BUILD_DIR


def write_android_project(proj: Path, web: WebProject, options: AppOptions) -> None:
    pkg = options.package
    pkg_path = pkg.replace(".", "/")

    dirs = [
        proj / "app/src/main/java" / pkg_path,
        proj / "app/src/main/res/drawable",
        proj / "app/src/main/res/layout",
        proj / "app/src/main/res/values",
        proj / "app/src/main/res/xml",
        proj / "app/src/main/assets/site",
        proj / "gradle/wrapper",
    ]
    for d in dirs:
        d.mkdir(parents=True, exist_ok=True)

    def w(path: Path, content: str):
        path.write_text(content, encoding="utf-8")
        log.debug("   Wrote: " + str(path.relative_to(proj)))

    # Java source
    for name in ("MainActivity.java", "WebPermissions.java", "WebFileChooser.java", "CaptureFileProvider.java"):
        w(proj / "app/src/main/java" / pkg_path / name, gen_java_source(name, web, options))

    # Manifest
    w(proj / "app/src/main/AndroidManifest.xml",
      gen_manifest(options))

    # Resources
    if options.icon:
        icon_dir = proj / "app/src/main/res/drawable-nodpi"
        icon_dir.mkdir()
        shutil.copyfile(options.icon, icon_dir / "ic_launcher.png")
    else:
        w(proj / "app/src/main/res/drawable/ic_launcher.xml", gen_launcher_icon())
        w(proj / "app/src/main/res/values/colors.xml", gen_colors())
    w(proj / "app/src/main/res/layout/activity_main.xml",       gen_layout())
    w(proj / "app/src/main/res/values/styles.xml",               gen_styles())
    w(proj / "app/src/main/res/values/colors.xml",               gen_colors())
    w(proj / "app/src/main/res/xml/network_security_config.xml", gen_network_security())
    w(proj / "app/src/main/res/xml/web_capture_paths.xml",
      '<paths><cache-path name="web_capture" path="web-capture/" /></paths>\n')
    w(proj / "app/src/main/res/values/strings.xml",              gen_strings(options.name))

    # Gradle
    w(proj / "app/build.gradle",          gen_build_gradle(pkg, options.version_name, options.version_code))
    w(proj / "settings.gradle",           gen_settings_gradle(options.name))
    w(proj / "build.gradle",              gen_root_build_gradle())
    w(proj / "gradle.properties",         gen_gradle_properties(options.low_memory))
    w(proj / "app/proguard-rules.pro",    gen_proguard())
    w(proj / "gradle/wrapper/gradle-wrapper.properties", gen_gradle_wrapper_props())

    wrapper = BASE_DIR / "android_template" / "gradle"
    shutil.copy2(wrapper / "gradlew", proj / "gradlew")
    (proj / "gradlew").chmod(0o755)
    shutil.copy2(wrapper / "gradlew.bat", proj / "gradlew.bat")
    shutil.copy2(wrapper / "gradle-wrapper.jar", proj / "gradle/wrapper/gradle-wrapper.jar")

    assets_dir = proj / "app/src/main/assets"
    for relative in web.assets:
        source = web.root / relative
        if source.resolve() != source:
            raise OSError(f"Website file was redirected while building: {source}")
        target = assets_dir / "site" / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    w(assets_dir / "bridge.js", BRIDGE_JS)
    log.info("Bundled %d website files. Start page: %s", len(web.assets), web.entry.as_posix())



# ─────────────────────────────────────────────────────────────────────────────
# STEP 5  —  COMPILE APK
# ─────────────────────────────────────────────────────────────────────────────
def find_sdk() -> Path | None:
    candidates = [
        os.environ.get("ANDROID_HOME", ""),
        os.environ.get("ANDROID_SDK_ROOT", ""),
        str(Path.home() / "Android/Sdk"),
        str(Path.home() / "AppData/Local/Android/Sdk"),
        "/opt/android-sdk",
        "/usr/local/android-sdk",
    ]
    for c in candidates:
        p = Path(c)
        if c and (p / "platforms").is_dir():
            return p
    return None


def compile_apk(project_dir: Path, dest: Path) -> bool:
    log.info("=== STEP 4: Compiling APK ===")
    sdk = find_sdk()
    if sdk is None:
        log.warning("   Android SDK not found — skipping Gradle build.")
        log.warning("   Set ANDROID_HOME and re-run, or open the project in Android Studio.")
        return False

    if not (sdk / "platforms" / f"android-{COMPILE_SDK}" / "android.jar").is_file():
        log.error("Android SDK Platform %s is required to build this project.", COMPILE_SDK)
        return False

    env = os.environ.copy()
    env.update(ANDROID_HOME=str(sdk.resolve()), ANDROID_SDK_ROOT=str(sdk.resolve()))
    log.info("   Android SDK: %s", sdk)
    cmd = ["cmd.exe", "/d", "/c", r".\gradlew.bat"] if platform.system() == "Windows" else ["./gradlew"]
    # Gradle must release generated-project files before the next build can replace them.
    cmd.extend(["--no-daemon", "--no-watch-fs", "assembleDebug", "--stacktrace"])
    log.info("   Running: " + " ".join(cmd))
    try:
        # Desktop builds pipe stdout. Keep Gradle's command window hidden on Windows.
        flags = subprocess.CREATE_NO_WINDOW if platform.system() == "Windows" and not sys.stdout.isatty() else 0
        streams = {"stdout": sys.stdout, "stderr": sys.stderr} if flags else {}
        result = subprocess.run(cmd, cwd=project_dir, env=env, timeout=600, creationflags=flags, **streams)
        if result.returncode != 0:
            log.error("   Gradle build FAILED.")
            return False
    except OSError as exc:
        log.error("Could not start Gradle: %s", exc)
        return False
    except subprocess.TimeoutExpired:
        log.error("   Build timed out.")
        return False

    apk = project_dir / "app/build/outputs/apk/debug/app-debug.apk"
    if not apk.is_file():
        log.error("Gradle completed without producing app-debug.apk.")
        return False

    cache = None
    try:
        dest.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=dest.parent, suffix=".tmp", delete=False) as tmp:
            cache = Path(tmp.name)
            with apk.open("rb") as source:
                shutil.copyfileobj(source, tmp)
        cache.replace(dest)
    except OSError as exc:
        log.error("Could not publish the APK: %s", exc)
        return False
    finally:
        if cache is not None:
            cache.unlink(missing_ok=True)
    log.info("APK -> %s (%.1f KB)", dest, dest.stat().st_size / 1024)
    return True


# ─────────────────────────────────────────────────────────────────────────────
# STEP 6  —  SUMMARY
# ─────────────────────────────────────────────────────────────────────────────
def print_summary(features: dict, project_dir: Path, options: AppOptions,
                  apk: Path | None, log_file: Path) -> None:
    log.info("")
    log.info("=" * 62)
    log.info("  BUILD SUMMARY  —  HTML to APK Builder v%s", BUILDER_VERSION)
    log.info("=" * 62)
    log.info("  Package  : " + options.package)
    log.info("  App Name : " + options.name)
    log.info("  Min SDK  : " + str(MIN_SDK) + "  (Android 7.0+)")
    log.info("  Target   : API " + str(TARGET_SDK))
    log.info("  Network  : %s", "offline" if options.offline else "HTTPS enabled")
    log.info("  Routing  : %s", "single-page app" if options.spa else "static files")
    log.info("  Device access: %s", ", ".join(sorted(options.permissions)) or "none")
    log.info("")
    log.info("  Detected in the start page:")
    for k, v in features.items():
        if isinstance(v, bool) and v:
            log.info("    YES  " + k)
    log.info("")
    if apk is not None:
        log.info("  APK: %s", apk)
        log.info('  Install: adb install "%s"', apk)
    else:
        log.info("  Open in Android Studio: " + str(project_dir))
        log.info("  Then: Build > Build APK(s)")
    log.info("")
    log.info("  Log: " + str(log_file))
    log.info("=" * 62)
    log.info("  Developed By SanStudio")
    log.info("=" * 62)


# ─────────────────────────────────────────────────────────────────────────────
# APP IDENTITY WIZARD
# ─────────────────────────────────────────────────────────────────────────────

def extract_title_from_html(html_path: Path) -> str:
    """Pull the <title> text from the HTML file, return empty string if not found."""
    try:
        content = html_path.read_text(encoding="utf-8", errors="replace")
        m = re.search(r'<title[^>]*>(.*?)</title>', content, re.IGNORECASE | re.DOTALL)
        if m:
            return " ".join(unescape(m.group(1)).split())
    except Exception:
        pass
    return ""


def slugify(text: str) -> str:
    """
    Convert any string into a safe lowercase identifier segment.
    e.g. "My Text Converter!" -> "mytextconverter"
    """
    text = text.lower()
    text = re.sub(r'[^a-z0-9\s]', '', text)   # remove non-alphanumeric
    text = re.sub(r'\s+', '', text)             # collapse spaces
    text = text[:30]                            # limit length
    if text[:1].isdigit():
        return "app" + text
    return text or "myapp"


def make_package_id(domain: str, app_slug: str) -> str:
    """Build a valid Android package name from domain + app slug."""
    domain_clean = re.sub(r'[^a-z0-9]', '', domain.lower())
    if not domain_clean:
        domain_clean = "santhosh"
    return "com." + domain_clean + "." + app_slug


def prompt(label: str, default: str) -> str:
    """
    Show a prompt with a suggested default value.
    User presses Enter to accept, or types a new value.
    """
    try:
        answer = input("  %s [%s]: " % (label, default)).strip()
        return answer if answer else default
    except (EOFError, KeyboardInterrupt):
        print()
        return default


def validate_package(pkg: str) -> bool:
    """Ensure the package name is a valid Android identifier."""
    parts = pkg.split(".")
    if len(parts) < 2:
        return False
    reserved = {
        "abstract", "assert", "boolean", "break", "byte", "case", "catch", "char",
        "class", "const", "continue", "default", "do", "double", "else", "enum",
        "extends", "false", "final", "finally", "float", "for", "goto", "if",
        "implements", "import", "instanceof", "int", "interface", "long", "native",
        "new", "null", "package", "private", "protected", "public", "return",
        "short", "static", "strictfp", "super", "switch", "synchronized", "this",
        "throw", "throws", "transient", "true", "try", "void", "volatile", "while",
    }
    return all(re.fullmatch(r"[a-z][a-z0-9_]*", part) and part not in reserved for part in parts)


def default_package(app_name: str) -> str:
    slug = slugify(app_name)
    package = make_package_id("santhosh", slug)
    return package if validate_package(package) else make_package_id("santhosh", "app" + slug)


def default_version_code(version_name: str) -> int:
    digits = re.sub(r"[^0-9]", "", version_name)
    return max(1, int(digits[:4] or "1"))


def run_app_wizard(args: argparse.Namespace, default_name: str, output: Path,
                   detected_permissions: frozenset[str]) -> bool:
    print("\nApp identity setup. Press Enter to accept each default.\n")
    args.name = prompt("App Name", args.name or default_name)
    default_id = args.package or default_package(args.name)
    while True:
        args.package = prompt("Package ID", default_id).lower().replace(" ", "").replace("-", "_")
        if validate_package(args.package):
            break
        print("  Use a valid Android package ID such as com.yourname.appname.")
        default_id = default_package(args.name)
    args.version_name = prompt("Version Name", args.version_name)
    version_code = args.version_code or default_version_code(args.version_name)
    print(f"\n  {args.name} ({args.package}), {args.version_name} (code {version_code})")
    print(f"  {'Android project' if args.project_only else 'Output APK'}: "
          f"{BUILD_DIR if args.project_only else output}")
    selected = detected_permissions if args.permissions is None else args.permissions
    print("  Android permissions: " + (", ".join(sorted(selected)) or "none"))
    if args.permissions is None and selected:
        permission_choice = prompt("Permissions (auto, none, or comma-separated)", "auto")
        try:
            args.permissions = parse_permissions(permission_choice)
        except argparse.ArgumentTypeError as exc:
            raise ValueError(str(exc)) from exc
    try:
        return input("  Proceed with build? [Y/n]: ").strip().lower() in {"", "y", "yes"}
    except (EOFError, KeyboardInterrupt):
        return False


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", action="version", version=BUILDER_VERSION)
    parser.add_argument("--input", type=Path, default=INPUT_DIR,
                        help="website folder or a single HTML file (default: input_project)")
    parser.add_argument("--entry", type=Path, help="start page relative to the website folder (default: index.html)")
    parser.add_argument("--name", help="app label (default: HTML title)")
    parser.add_argument("--package", help="Android package ID (default: derived from the app name)")
    parser.add_argument("--version-name", default=VERSION_NAME, help="visible app version (default: 1.0)")
    parser.add_argument("--version-code", type=int, help="positive Android version code")
    parser.add_argument("--output", type=Path, default=OUTPUT_DIR / "app.apk", help="destination APK path")
    parser.add_argument("--icon", type=Path, help="square PNG launcher icon, up to 1024 by 1024 pixels")
    parser.add_argument("--orientation", choices=("auto", "portrait", "landscape"), default="auto",
                        help="screen orientation (default: auto)")
    parser.add_argument("--permissions", type=parse_permissions,
                        help="auto (default), none, or comma-separated camera,microphone,location")
    parser.add_argument("--offline", action="store_true", help="omit the app's Internet permission")
    parser.add_argument("--spa", action="store_true", help="serve the entry page for client-side navigation routes")
    parser.add_argument("--low-memory", action="store_true", help="use a 1 GiB Gradle heap and one worker")
    parser.add_argument("--project-only", action="store_true", help="generate the Android Studio project without compiling")
    parser.add_argument("--interactive", action="store_true", help="open the setup wizard")
    return parser


@contextmanager
def build_lock(path: Path | None = None):
    # OS locks are released even when the converter exits unexpectedly.
    lock_path = path if path is not None else LOG_DIR / ".build.lock"
    with lock_path.open("a+b") as lock:
        if platform.system() == "Windows":
            import msvcrt

            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl

            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def main(argv: list[str] | None = None) -> int:
    argv = sys.argv[1:] if argv is None else argv
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        log_file = configure_logging()
    except OSError as exc:
        print(f"Cannot open the build log: {exc}", file=sys.stderr)
        return 1
    try:
        web = discover_web_project(args.input, args.entry)
        output = args.output.expanduser().resolve()
        if not args.project_only and (output.suffix.lower() != ".apk" or output.is_relative_to(BUILD_DIR)):
            raise ValueError("--output must be an .apk path outside the generated project.")
        icon_source = args.icon or (DEFAULT_ICON if DEFAULT_ICON.is_file() else None)
        icon = validate_icon(icon_source) if icon_source else None
        default_name = extract_title_from_html(web.root / web.entry) or APP_NAME
        audit = inspect_device_access(web)
        detected_permissions = frozenset(audit.keys() & DEVICE_PERMISSIONS.keys())
        for feature, files in sorted(audit.items()):
            examples = ", ".join(path.as_posix() for path in files[:5])
            suffix = f" and {len(files) - 5} more" if len(files) > 5 else ""
            log.info("Website device feature %s: %s%s", feature, examples, suffix)
        if args.interactive or not argv:
            print(BANNER)
            if not run_app_wizard(args, default_name, output, detected_permissions):
                print("Build cancelled.")
                return 0
        name = args.name if args.name is not None else default_name
        package = args.package if args.package is not None else default_package(name)
        version_code = args.version_code if args.version_code is not None else default_version_code(args.version_name)
        for label, value in (("App name", name), ("Version name", args.version_name)):
            if not value.strip() or any(ord(char) < 32 for char in value):
                raise ValueError(f"{label} must contain visible text on one line.")
        if not validate_package(package):
            raise ValueError("Use a valid Android package ID such as com.yourname.appname.")
        if not 1 <= version_code <= 2_100_000_000:
            raise ValueError("--version-code must be between 1 and 2100000000.")
        options = AppOptions(
            name=name,
            package=package,
            version_name=args.version_name,
            version_code=version_code,
            orientation=args.orientation,
            offline=args.offline,
            spa=args.spa,
            icon=icon,
            permissions=detected_permissions if args.permissions is None else args.permissions,
            low_memory=args.low_memory,
        )
        features = analyze_html(web.root / web.entry)
        with build_lock():
            project_dir = build_android_project(web, options)
            apk_built = not args.project_only and compile_apk(project_dir, output)
    except (OSError, ValueError) as exc:
        log.error("%s", exc)
        return 1
    print_summary(features, project_dir, options, output if apk_built else None, log_file)
    return 0 if args.project_only or apk_built else 1


if __name__ == "__main__":
    sys.exit(main())
