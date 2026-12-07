# HTML → APK Builder
### Developed by SANTHOSH A

Convert a single-file HTML project into an installable Android APK — no Android Studio required for most tasks.

---

## 📋 Requirements

| Tool | Version | Purpose |
|------|---------|---------|
| Python | 3.10+ | Runs the builder |
| Java JDK | 17 | Runs the bundled Gradle wrapper. Set JAVA_HOME to the JDK 17 directory if another Java version is on your PATH. |
| Android SDK | Platform 34 and Build Tools 34.0.0 | Compiles the APK |

> **Tip:** Install [Android Studio](https://developer.android.com/studio) — it bundles both the SDK and an easy way to build the project if the auto-compile step doesn't find your SDK.

---

## 🚀 Quick Start

1. **Place your HTML file:**
   ```
   input_project/index.html
   ```

2. **Run the builder:**
   - Windows: double-click `run_converter.bat`
   - Linux/macOS: `bash run_converter.sh`

3. **Get your APK:**
   ```
   output/app.apk
   ```

4. **Install on a device:**
   ```bash
   adb install output/app.apk
   ```

---

## ⚙️ How It Works

```
index.html
    │
    ▼
[HTML Analyzer]          Detects: internet, localStorage, drag-drop,
                         iframe, file-picker, media, dark mode
    │
    ▼
[Android Project         Generates full Gradle project with:
 Generator]              • MainActivity.java  (WebView host)
                         • AndroidManifest.xml (permissions)
                         • build.gradle, settings.gradle
                         • res/layout, res/values, res/xml
    │
    ▼
[APK Compiler]           Runs: ./gradlew assembleDebug
    │
    ▼
output/app.apk           Ready to install!
```

---

## 📁 Folder Structure

```
HTML_to_APK_Converter/
├── converter.py              ← Main Python program
├── run_converter.bat         ← Windows launcher
├── run_converter.sh          ← Linux/macOS launcher
│
├── input_project/
│   └── index.html            ← YOUR HTML FILE GOES HERE
│
├── build/
│   └── android_project/      ← Generated Android project
│       ├── app/
│       │   ├── src/main/
│       │   │   ├── assets/index.html
│       │   │   ├── java/.../MainActivity.java
│       │   │   ├── AndroidManifest.xml
│       │   │   └── res/
│       │   └── build.gradle
│       ├── settings.gradle
│       └── gradle.properties
│
├── output/
│   └── app.apk               ← Final APK (if SDK found)
│
└── logs/
    └── build_*.log           ← Detailed build logs
```

---

## 🌐 HTML Features Supported

| HTML Feature | Android Behavior |
|---|---|
| Internal CSS | Rendered by WebView |
| Internal JavaScript | Fully enabled |
| `localStorage` / `sessionStorage` | localStorage survives app restarts. sessionStorage lasts for the current web session. |
| External URLs (fetch, CDN scripts) | WebView uses HTTPS and applies standard CORS rules |
| HTTPS iframes | Rendered by WebView subject to the site's embedding policy |
| Drag & Drop | WebChromeClient + FileChooser enabled |
| `<input type="file">` | Android file picker opens |
| `<video>` / `<audio>` | Autoplay enabled |
| Dark Mode (`prefers-color-scheme`) | Uses the HTML page's theme rules |
| `data-theme` attribute | Preserved via JS |

---

## 🔧 Customization

Set the app name, package ID and version in the build wizard. SDK settings are at the top of `converter.py`.

```python
MIN_SDK      = 24                  # Android 7.0+
TARGET_SDK   = 34                  # Android 14
```

---

## 🛠 Troubleshooting

**"Android SDK not found"**
→ Install Android Studio, then set the env variable:
```bash
# Windows
set ANDROID_HOME=C:\Users\YOU\AppData\Local\Android\Sdk

# Linux/macOS
export ANDROID_HOME=$HOME/Android/Sdk
```

**"Java not found"**
→ Install [JDK 17](https://adoptium.net/) and ensure `java` is on your PATH.

**Build fails with Gradle error**
→ Open `build/android_project/` in Android Studio and build from there.

**APK installs but HTML doesn't load**
→ Ensure your `index.html` has no absolute file paths — use relative paths only.

---

## 📦 Output APK Behavior

- Opens directly to your HTML page (no browser chrome)
- Back button navigates web history, then exits
- The bundled HTML uses an HTTPS origin inside WebView. Data previously stored by versions that used a file origin is separate from the new localStorage.
- The native JavaScript bridge requires a current Android System WebView and is available to the bundled app. Scripts included by the bundled page run with its privileges.
- Blob and data downloads are supported, and HTTPS downloads ask for confirmation. Downloads are limited to 16 MiB. Android 7 to 9 opens the system Save As dialog.
- User-initiated links can open the dialer, email, browser, WhatsApp, UPI, Telegram, maps or the store. Arbitrary intent URLs are blocked.

---

*Developed by SANTHOSH A — HTML → APK Builder*
