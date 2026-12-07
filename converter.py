"""
HTML to APK Builder  v4.0
Developed by SANTHOSH A

NEW IN v4.0:
  - Interactive setup wizard on every run
  - Auto-generates App Name + Package ID from your HTML <title> tag
  - You can accept the suggestion or type your own values
  - Version number and author domain also prompted
  - All v3.0 fixes retained (no compile errors, downloads, live preview)
"""

import json, logging, os, platform, re, shutil, stat, subprocess, sys, tempfile, time
from contextlib import contextmanager
from pathlib import Path
from datetime import datetime
from html import unescape
from html.parser import HTMLParser
from xml.sax.saxutils import escape as xml_escape

# ─────────────────────────────────────────────────────────────────────────────
# CONFIGURATION
# ─────────────────────────────────────────────────────────────────────────────
BASE_DIR     = Path(__file__).parent.resolve()
INPUT_DIR    = BASE_DIR / "input_project"
BUILD_DIR    = BASE_DIR / "build" / "android_project"
OUTPUT_DIR   = BASE_DIR / "output"
LOG_DIR      = BASE_DIR / "logs"

APP_NAME     = "MyWebApp"
PACKAGE_NAME = "com.santhosh.generatedapp"
VERSION_CODE = 1
VERSION_NAME = "1.0"
MIN_SDK      = 24
TARGET_SDK   = 34
COMPILE_SDK  = 34

BANNER = """
+--------------------------------------------------------------+
|         HTML  ->  APK  Builder   v4.0                       |
|         Developed by SANTHOSH A                             |
+--------------------------------------------------------------+
"""

# ─────────────────────────────────────────────────────────────────────────────
# LOGGING
# ─────────────────────────────────────────────────────────────────────────────
LOG_DIR.mkdir(parents=True, exist_ok=True)
_ts = datetime.now().strftime("%Y%m%d_%H%M%S")
log_file = LOG_DIR / f"build_{_ts}.log"
logging.basicConfig(
    level=logging.DEBUG,
    format="%(asctime)s [%(levelname)s] %(message)s",
    handlers=[
        logging.FileHandler(log_file, encoding="utf-8"),
        logging.StreamHandler(sys.stdout),
    ],
)
log = logging.getLogger("apk_builder")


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
})();
"""


# ─────────────────────────────────────────────────────────────────────────────
# STEP 3  —  ANDROID FILE GENERATORS
# ─────────────────────────────────────────────────────────────────────────────

def gen_manifest() -> str:
    return (
        '<?xml version="1.0" encoding="utf-8"?>\n'
        '<manifest xmlns:android="http://schemas.android.com/apk/res/android">\n'
        '    <uses-permission android:name="android.permission.INTERNET" />\n'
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
        '            android:windowSoftInputMode="adjustResize"\n'
        '            android:configChanges="orientation|screenSize|keyboardHidden|keyboard">\n'
        '            <intent-filter>\n'
        '                <action android:name="android.intent.action.MAIN" />\n'
        '                <category android:name="android.intent.category.LAUNCHER" />\n'
        '            </intent-filter>\n'
        '        </activity>\n'
        '\n'
        '    </application>\n'
        '\n'
        '</manifest>\n'
    )


def gen_main_activity(pkg: str) -> str:
    template = BASE_DIR / "android_template" / "MainActivity.java"
    return template.read_text(encoding="utf-8").replace(
        "package com.santhosh.template;", "package " + pkg + ";", 1
    )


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


def gen_gradle_properties() -> str:
    return (
        'org.gradle.jvmargs=-Xmx2048m -Dfile.encoding=UTF-8\n'
        'android.useAndroidX=true\n'
        'android.enableJetifier=true\n'
    )


def gen_gradle_wrapper_props() -> str:
    return (
        'distributionBase=GRADLE_USER_HOME\n'
        'distributionPath=wrapper/dists\n'
        'distributionUrl=https\\://services.gradle.org/distributions/gradle-8.2-bin.zip\n'
        'distributionSha256Sum=38f66cd6eef217b4c35855bb11ea4e9fbc53594ccccb5fb82dfd317ef8c2c5a3\n'
        'zipStoreBase=GRADLE_USER_HOME\n'
        'zipStorePath=wrapper/dists\n'
    )


# ─────────────────────────────────────────────────────────────────────────────
# WINDOWS-SAFE DIRECTORY REMOVAL
# ─────────────────────────────────────────────────────────────────────────────
def _force_remove(func, path, exc_info):
    try:
        os.chmod(path, stat.S_IWRITE | stat.S_IREAD)
        func(path)
    except Exception as e:
        log.debug("Force-remove fallback failed for %s: %s" % (path, e))


def robust_rmtree(path: Path, retries: int = 5, delay: float = 0.5):
    if not path.exists():
        return
    if platform.system() == "Windows":
        try:
            raw = str(path.resolve())
            if not raw.startswith("\\\\?\\"):
                raw = "\\\\?\\" + raw
            path = Path(raw)
        except Exception:
            pass
    for attempt in range(1, retries + 1):
        try:
            shutil.rmtree(path, onerror=_force_remove)
            if not path.exists():
                return
        except Exception as e:
            log.debug("rmtree attempt %d/%d failed: %s" % (attempt, retries, e))
            if attempt < retries:
                time.sleep(delay)
    if path.exists():
        tombstone = path.parent / (path.name + "_old_" + str(int(time.time())))
        try:
            path.rename(tombstone)
            log.warning("Could not delete old build dir; renamed to: " + tombstone.name)
            log.warning("You can delete it manually later.")
        except Exception as e:
            log.warning("Could not rename old build dir: %s — will overwrite files." % e)


# ─────────────────────────────────────────────────────────────────────────────
# STEP 4  —  BUILD PROJECT TREE
# ─────────────────────────────────────────────────────────────────────────────
def build_android_project(features: dict, html_path: Path,
                           pkg: str = PACKAGE_NAME,
                           app_name: str = APP_NAME,
                           version_name: str = VERSION_NAME,
                           version_code: int = VERSION_CODE) -> Path:
    log.info("=== STEP 3: Building Android project structure ===")
    proj = BUILD_DIR
    if proj.resolve() != proj.absolute():
        raise OSError("The Android build directory points outside the expected path")
    if proj.exists():
        log.info("   Cleaning previous build directory...")
        robust_rmtree(proj)
        if proj.exists():
            raise OSError("Cannot replace the previous Android build directory")

    pkg_path = pkg.replace(".", "/")

    dirs = [
        proj / "app/src/main/java" / pkg_path,
        proj / "app/src/main/res/drawable",
        proj / "app/src/main/res/layout",
        proj / "app/src/main/res/values",
        proj / "app/src/main/res/xml",
        proj / "app/src/main/assets",
        proj / "gradle/wrapper",
    ]
    for d in dirs:
        d.mkdir(parents=True, exist_ok=True)

    def w(path: Path, content: str):
        path.write_text(content, encoding="utf-8")
        log.debug("   Wrote: " + str(path.relative_to(proj)))

    # Java source
    w(proj / "app/src/main/java" / pkg_path / "MainActivity.java",
      gen_main_activity(pkg))

    # Manifest
    w(proj / "app/src/main/AndroidManifest.xml",
      gen_manifest())

    # Resources
    w(proj / "app/src/main/res/drawable/ic_launcher.xml",       gen_launcher_icon())
    w(proj / "app/src/main/res/layout/activity_main.xml",       gen_layout())
    w(proj / "app/src/main/res/values/styles.xml",               gen_styles())
    w(proj / "app/src/main/res/values/colors.xml",               gen_colors())
    w(proj / "app/src/main/res/xml/network_security_config.xml", gen_network_security())
    w(proj / "app/src/main/res/values/strings.xml",              gen_strings(app_name))

    # Gradle
    w(proj / "app/build.gradle",          gen_build_gradle(pkg, version_name, version_code))
    w(proj / "settings.gradle",           gen_settings_gradle(app_name))
    w(proj / "build.gradle",              gen_root_build_gradle())
    w(proj / "gradle.properties",         gen_gradle_properties())
    w(proj / "app/proguard-rules.pro",    gen_proguard())
    w(proj / "gradle/wrapper/gradle-wrapper.properties", gen_gradle_wrapper_props())

    wrapper = BASE_DIR / "android_template" / "gradle"
    shutil.copy2(wrapper / "gradlew", proj / "gradlew")
    (proj / "gradlew").chmod(0o755)
    shutil.copy2(wrapper / "gradlew.bat", proj / "gradlew.bat")
    shutil.copy2(wrapper / "gradle-wrapper.jar", proj / "gradle/wrapper/gradle-wrapper.jar")

    # Assets: HTML + JS bridge
    shutil.copy2(html_path, proj / "app/src/main/assets/index.html")
    w(proj / "app/src/main/assets/bridge.js", BRIDGE_JS)

    log.info("   Copied HTML  -> assets/index.html")
    log.info("   Wrote bridge -> assets/bridge.js")
    log.info("   Android project structure created OK")
    return proj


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


def compile_apk(project_dir: Path) -> bool:
    log.info("=== STEP 4: Compiling APK ===")
    sdk = find_sdk()
    if sdk:
        log.info("   Android SDK: " + str(sdk))
        (project_dir / "local.properties").write_text(
            "sdk.dir=" + sdk.as_posix() + "\n", encoding="utf-8")
    else:
        log.warning("   Android SDK not found — skipping Gradle build.")
        log.warning("   Set ANDROID_HOME and re-run, or open the project in Android Studio.")
        return False

    if not (sdk / "platforms" / f"android-{COMPILE_SDK}" / "android.jar").is_file():
        log.error("Android SDK Platform %s is required to build this project.", COMPILE_SDK)
        return False

    cmd = ["cmd.exe", "/d", "/c", r".\gradlew.bat"] if platform.system() == "Windows" else ["./gradlew"]
    cmd.extend(["assembleDebug", "--stacktrace"])
    log.info("   Running: " + " ".join(cmd))
    try:
        result = subprocess.run(cmd, cwd=project_dir, timeout=600)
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

    dest = OUTPUT_DIR / "app.apk"
    cache = None
    try:
        OUTPUT_DIR.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=OUTPUT_DIR, suffix=".tmp", delete=False) as tmp:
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
def print_summary(features: dict, project_dir: Path, apk_built: bool,
                  app_name: str = APP_NAME, package_name: str = PACKAGE_NAME):
    log.info("")
    log.info("=" * 62)
    log.info("  BUILD SUMMARY  —  HTML to APK Builder v4.0")
    log.info("=" * 62)
    log.info("  Package  : " + package_name)
    log.info("  App Name : " + app_name)
    log.info("  Min SDK  : " + str(MIN_SDK) + "  (Android 7.0+)")
    log.info("  Target   : API " + str(TARGET_SDK))
    log.info("")
    log.info("  Detected capabilities:")
    for k, v in features.items():
        if isinstance(v, bool) and v:
            log.info("    YES  " + k)
    log.info("")
    if apk_built:
        log.info("  APK: " + str(OUTPUT_DIR / "app.apk"))
        log.info("  Install: adb install output/app.apk")
    else:
        log.info("  Open in Android Studio: " + str(project_dir))
        log.info("  Then: Build > Build APK(s)")
    log.info("")
    log.info("  Log: " + str(log_file))
    log.info("=" * 62)
    log.info("  Developed by SANTHOSH A")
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


def run_app_wizard(html_path: Path):
    """
    Interactive wizard that auto-suggests App Name and Package ID
    from the HTML <title>, then lets the user confirm or override.
    Returns (app_name, package_name, version_name, version_code).
    """
    print()
    print("  +----------------------------------------------------------+")
    print("  |   APP IDENTITY SETUP                                     |")
    print("  |   Press Enter to accept a suggestion, or type your own   |")
    print("  +----------------------------------------------------------+")
    print()

    # ── Suggest App Name from <title> ─────────────────────────
    html_title = extract_title_from_html(html_path)
    suggested_name = html_title if html_title else "MyWebApp"
    print("  Detected HTML title: \"%s\"" % (html_title if html_title else "(none found)"))
    print()

    app_name = prompt("App Name", suggested_name)
    if not app_name:
        app_name = suggested_name

    # ── Suggest Package ID from app name ──────────────────────
    app_slug      = slugify(app_name)
    suggested_pkg = make_package_id("santhosh", app_slug)
    if not validate_package(suggested_pkg):
        suggested_pkg = make_package_id("santhosh", "app" + app_slug)

    print()
    print("  Auto-generated Package ID: %s" % suggested_pkg)

    while True:
        pkg = prompt("Package ID", suggested_pkg)
        if not pkg:
            pkg = suggested_pkg
        # Sanitize: lowercase, remove spaces
        pkg = pkg.lower().replace(" ", "").replace("-", "_")
        if validate_package(pkg):
            break
        print("  [!] Invalid package ID. Use format like: com.yourname.appname")
        print("      Only lowercase letters, digits, underscores. At least 2 parts.")

    # ── Version ───────────────────────────────────────────────
    print()
    version_name = prompt("Version Name", "1.0")
    if not version_name:
        version_name = "1.0"

    try:
        # Derive version code from version name digits
        digits = re.sub(r'[^0-9]', '', version_name)
        version_code = max(1, int(digits[:4])) if digits else 1
    except Exception:
        version_code = 1

    # ── Confirm ───────────────────────────────────────────────
    print()
    print("  +----------------------------------------------------------+")
    print("  |   BUILD CONFIGURATION                                    |")
    print("  +----------------------------------------------------------+")
    print("  App Name    : " + app_name)
    print("  Package ID  : " + pkg)
    print("  Version     : " + version_name + "  (code: " + str(version_code) + ")")
    print("  Output APK  : output/app.apk")
    print()

    try:
        confirm = input("  Proceed with build? [Y/n]: ").strip().lower()
    except (EOFError, KeyboardInterrupt):
        confirm = "n"

    if confirm in ("n", "no"):
        print()
        print("  Build cancelled.")
        sys.exit(0)

    print()
    return app_name, pkg, version_name, version_code


# ─────────────────────────────────────────────────────────────────────────────
# MAIN
# ─────────────────────────────────────────────────────────────────────────────
@contextmanager
def build_lock():
    # OS locks are released even when the converter exits unexpectedly.
    with (LOG_DIR / ".build.lock").open("a+b") as lock:
        if platform.system() == "Windows":
            import msvcrt

            lock.seek(0)
            msvcrt.locking(lock.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl

            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def main():
    print(BANNER)

    html_path = INPUT_DIR / "index.html"
    if not html_path.exists():
        log.error("Missing: " + str(html_path))
        log.error("Place your index.html inside input_project/ and re-run.")
        sys.exit(1)

    # Run the interactive wizard — get app identity from user
    app_name, package_name, version_name, version_code = run_app_wizard(html_path)

    log.info("Input   : " + str(html_path))
    log.info("App     : " + app_name)
    log.info("Package : " + package_name)
    log.info("Version : " + version_name)
    log.info("")

    features    = analyze_html(html_path)
    try:
        with build_lock():
            project_dir = build_android_project(
                features, html_path,
                pkg=package_name,
                app_name=app_name,
                version_name=version_name,
                version_code=version_code,
            )
            apk_built = compile_apk(project_dir)
    except OSError as exc:
        log.error("Could not complete the build. Check for another running build or a locked file. %s", exc)
        return 1
    print_summary(features, project_dir, apk_built, app_name, package_name)
    return 0 if apk_built else 1


if __name__ == "__main__":
    sys.exit(main())

