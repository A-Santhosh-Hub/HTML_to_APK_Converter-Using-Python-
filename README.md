# HTML to APK Builder

Developed By [SanStudio](https://a-santhosh-hub.github.io/in/)

Turn a static website or a single HTML file into an installable Android debug APK or an Android Studio project—and launch it straight onto your Android phone. On Windows, **`HtmlToApkBuilder.exe` is a 100% standalone native C++20 application**: students can download a single `.exe` file with **zero Python installation required**, embedded Android templates, built-in SDK/JDK/ADB downloader, and a guided USB Phone Runner. (Python `converter.py` / `desktop.py` remain included for CLI, macOS, and Linux use.)

## Highlights

- **Standalone Zero-Python Windows `.exe` (`HtmlToApkBuilder.exe`)**: Built in pure C++20 with Win32, Direct2D, DirectWrite, WinHTTP, CNG SHA-256, and WIC (`native_ui/`). Embeds `android_template/` and the default SanStudio icon directly inside the `.exe` (`RCDATA`), downloads tools natively, generates Android projects, and invokes Gradle without requiring Python on Windows.
- **Built for Students & Low-Spec Laptops**: Detects system RAM and CPU cores automatically and defaults to low-memory Gradle builds (`-Xmx1024m`, `-XX:MaxMetaspaceSize=384m`, `org.gradle.workers.max=1`, `org.gradle.parallel=false`, `org.gradle.vfs.watch=false`) so 2–4 core and 4 GB / 8 GB RAM laptops compile reliably.
- **One-Click Android Tools + ADB Setup & Multi-Drive Auto-Scan**: Automatically scans local drives (`C:\`, `D:\`, etc.), `Downloads`, `Program Files`, and `.toolchain/` for JDK 17–19 and Android SDK 34, syncs User Environment Variables (`JAVA_HOME`, `ANDROID_HOME`, `ANDROID_SDK_ROOT`) without admin privileges, or downloads Temurin JDK 17 + Android SDK 34 + **`platform-tools` (`adb.exe`)** in one guided click.
- **Custom App Icon Import, Live Preview & Default Branding**: Uses the SanStudio icon (`desktop_assets/default-app-icon.png`) by default for both exported APKs/projects and `HtmlToApkBuilder.exe`. Import any image format (`.png`, `.jpg`, `.jpeg`, `.ico`, `.webp`, `.bmp`, `.gif`, `.tiff`)—it is automatically converted to a square `512x512` PNG and multi-size `.ico` with a live launcher preview.
- **Guided USB Debugging, Auto-Detect & Phone Auto-Launch**: After building an APK (or anytime via **Run on phone**), the **Connect & Run on Android Phone** assistant walks students step-by-step through enabling **Developer options** and **USB debugging**, offers 1-click **ADB download (~12 MB)** if `adb.exe` is missing, polls USB every second, installs the `.apk`, automatically launches your app on the phone, and captures initial `logcat` output.
- **Import & Run Existing Android / GitHub Projects**: Open any existing Android Studio or GitHub Gradle project folder under the **Android project** tab to inspect detected module/package ID, auto-configure `local.properties` and missing Gradle wrapper files, view live Java/Kotlin/XML/Gradle build errors in the console, compile an APK, and launch straight on mobile.
- **Post-Build APK Integrity Check**: Automatically verifies every built `.apk` archive (`AndroidManifest.xml`, `classes.dex`, `resources.arsc`) before launch.

---

## Open the desktop app

1. **Windows (Standalone)**: Download just `HtmlToApkBuilder.exe` and double-click it (or launch `Open Converter.vbs` / `run_converter.bat` in the repo). No Python installation is required for the `.exe`.
   - **macOS / Linux**: Run `python3 desktop.py` (or `bash run_converter.sh` for the terminal wizard).
2. Choose a built website folder (**Choose folder**) or a single HTML file (**Choose HTML**), or drag and drop one onto the window.
3. Review the **App icon** preview in the popup or on the **Project** card—click **Choose icon** to import any image format (auto-converted to PNG + `.ico`), or keep **Default** for the SanStudio icon.
4. Review the app name, package ID, version, build type (**Android APK** or **Android Studio project**), and output location.
5. Click **Build APK** (or press `Ctrl+Enter`) and follow progress in **Build output**. When an APK finishes building, **Connect & Run on Android Phone** opens automatically so you can connect your phone via USB, follow the Developer Options / USB Debugging guide if needed, install, and auto-launch the app. You can also click **Run on phone**, **Open output**, or **Open log file** afterward.

Use the left sidebar to switch between **HTML to APK**, **Android project**, **Build tools**, **Build history**, and **Settings**:
- **HTML to APK**: Package a static website folder or HTML file into an APK or Android Studio project.
- **Android project**: Import any existing Android Studio or GitHub Gradle project folder, inspect compiler/Gradle errors live, compile a debug APK, and install/launch on your Android phone.
- **Build tools**: View auto-detected JDK/SDK paths, run **Scan PC** across local drives, sync user environment variables, or download Temurin JDK 17, Android SDK 34, and `platform-tools` (`adb.exe`) into `.toolchain/`.
- **Build history**: Inspect recent `logs/desktop_*.log` build and setup runs inside the app.
- **Settings**: Switch between **Light** and **Dark** themes and view detected RAM / CPU cores and low-memory build defaults.

---

## Install Android build tools from the app

Android Studio is optional. When Java 17 or Android SDK 34 is missing on startup or when clicking **Build APK**, the **One-Click Android Tools Setup** dialog opens:

- **Scan PC (`C:\`, `D:\`)**: Searches all fixed local drives and user folders if you already extracted or installed a JDK or Android SDK elsewhere.
- **Auto-Setup Tools / Auto-Setup & Build**: After reviewing and accepting the Android SDK license, downloads portable Eclipse Temurin JDK 17 (verified via SHA-256), Android SDK Platform 34, Build Tools `34.0.0`, Android `platform-tools` (`adb.exe`), and pre-caches `gradle-8.2-bin.zip` natively via WinHTTP (`networkTimeout=120000` fallback) to eliminate Gradle wrapper timeouts on slow student networks, syncs `JAVA_HOME`, `ANDROID_HOME`, and `ANDROID_SDK_ROOT` in your Windows User Environment, and resumes building automatically.

Requirements:
- **Windows `HtmlToApkBuilder.exe`**: Windows 10/11 (x64) and internet access for the initial JDK/SDK/Gradle download (**no Python required**).
- **CLI / macOS / Linux (`converter.py`, `toolchain.py`, `desktop.py`)**: Python 3.10 or later.

---

## Build `HtmlToApkBuilder.exe` from source (Windows)

The native C++20 source lives under [`native_ui/`](native_ui/). You can rebuild `HtmlToApkBuilder.exe` with Visual Studio 2022/2026 C++ x64 Build Tools (no external third-party libraries required; statically linked `/MT`):

```bat
native_ui\build_native.bat
```

Or with CMake:

```powershell
cmake -S native_ui -B native_ui/build
cmake --build native_ui/build --config Release
```

### Native UI Structure

| Path | Purpose |
| --- | --- |
| `native_ui/src/main.cpp` | Win32 entry point, DPI-aware message loop, `Ctrl+Enter` shortcut |
| `native_ui/src/app_window.h`, `app_window.cpp` | Direct2D shell, Project/Tools/History/Settings views, RichEdit log console |
| `native_ui/src/theme.h`, `theme.cpp` | Dark/Light palettes, DirectWrite fonts, vector icons, `D2DBackbuffer` |
| `native_ui/src/backend.h`, `backend.cpp` | Multi-drive JDK/SDK/ADB scan, env var sync, WIC image-to-PNG/ICO converter, APK verification, background thread orchestration |
| `native_ui/src/native_engine.h`, `native_engine.cpp` | Zero-Python C++20 engine: embedded `RCDATA` template/icon extraction, WinHTTP + SHA-256 downloader, `sdkmanager` driver, Gradle APK builder, ADB USB detection & phone auto-launch |
| `native_ui/src/dialogs.h`, `dialogs.cpp` | Modal dialogs for Quick Setup, Connect & Run on Android Phone (USB debugging guide & auto-launch), App Icon preview/import, Advanced options, and SDK license |
| `native_ui/res/` | Per-Monitor V2 manifest, `RCDATA`-embedded `android_template/` + default icon, resource script, and `app.ico` |
| `native_ui/build_native.bat`, `CMakeLists.txt` | Native MSVC / CMake build scripts |

---

## Build from the terminal

Put your website in `input_project/` with `index.html` as its start page. Run `run_converter.bat --interactive` on Windows or `bash run_converter.sh` on macOS/Linux to open the terminal wizard.

```bash
python converter.py --input ./dist --name "My Web App" --package com.example.mywebapp --version-name 2.1 --version-code 21 --output ./output/mywebapp.apk
```

Use `--interactive` with your options to open the wizard. On Linux and macOS, use `python3` if your system has no `python` command.

| Option | Use |
| --- | --- |
| `--input PATH` | Website folder or single HTML file. File mode packages that file alone. |
| `--entry PATH` | Choose an HTML start page relative to the website folder. The default is `index.html`. |
| `--spa` | Serve the entry page for missing, extensionless page routes. Enable this for client-side history routing. |
| `--permissions MODE` | Use `auto`, `none`, or a comma-separated list of `camera`, `microphone`, and `location`. |
| `--offline` | Remove the app's Internet permission. Bundle dependencies locally for an offline build. |
| `--icon PATH` | Use a square PNG launcher icon, up to 1024 x 1024 pixels (defaults to `desktop_assets/default-app-icon.png`). |
| `--orientation MODE` | Use `auto`, `portrait`, or `landscape`. The default is `auto`. |
| `--low-memory` | Use a 1 GiB Gradle heap, 1 worker, and disable parallel/VFS-watch threads. |
| `--project-only` | Generate `build/android_project/` without compiling an APK. Open that folder in Android Studio. |
| `--help` | Show the complete list of command-line options. |

For updates to an Android app, keep its package ID and signing key and increase its version code. The builder produces a debug APK. Store distribution requires a separate release build and signing configuration.

---

## How website assets work

The generated app serves the site from `https://appassets.androidplatform.net/` inside the WebView. Both relative URLs such as `styles/main.css` and root-relative URLs such as `/assets/logo.svg` work. Folder URLs ending in `/` load that folder's `index.html`.

The builder bundles common static web formats, including HTML, CSS, JavaScript modules, JSON, WASM, images, fonts, media, and PDF assets. It skips hidden files, dependency directories, symlinks, and unsupported extensions. Use a clean site export and keep credentials out of it.

Static frontend code runs in the app. Server-side code, build-time source files, and local backend services need their own build or hosting. HTTPS requests from the app remain subject to CORS and the destination site's policies.

## Device permissions and file imports

The builder scans the bundled HTML and JavaScript for file controls, media capture, and geolocation and reports matching files before building. Pass `--permissions camera,microphone,location` to enable an explicit set or `--permissions none` to omit all live device permissions.

| Website feature | Generated Android app |
| --- | --- |
| `<input type="file" accept="image/*" multiple>` | Opens the system picker with an image filter and passes selected files back to the page. |
| `<input type="file" accept="image/*" capture>` | Opens the system camera when available and passes the captured photo back as a file (video capture uses `accept="video/*"`). |
| `<input type="file" webkitdirectory>` | Opens the system folder picker when Android and WebView provide folder chooser support (API 37+). |
| `navigator.mediaDevices.getUserMedia()` | Requests Android camera and microphone permissions when requested by a bundled origin. |
| `navigator.geolocation` | Requests foreground location access when requested by the page. |

To try these features using the included example:

```bash
python converter.py --input examples/device-access --package com.example.deviceaccess --offline --output output/device-access-demo.apk
```

## Downloads, previews, and app data

- Supports blob, detached-anchor (`canvas`/QR exports), and data downloads to Android `Downloads/` (HTTPS downloads ask for confirmation; downloads are limited to 16 MiB).
- Enables `localStorage` and `IndexedDB` persistence (`setDatabaseEnabled(true)`), clipboard permissions policy, and Android fullscreen video/editor views (`onShowCustomView` / `onHideCustomView`).

## Running tests

```bash
python -m unittest discover -s tests
```

## Troubleshooting

- **Missing build tools**: Click **Scan PC** in **Build tools** to search local drives automatically, or use **Download missing tools** to install JDK 17 + Android SDK 34 into `.toolchain/`.
- **Missing page or asset**: Check the start page, filename case, and packaged files under `build/android_project/app/src/main/assets/site/`.
- **Gradle failures**: Open the log in `logs/` via **Open log file** and verify `JAVA_HOME`. The generated Android project remains available under `build/android_project/`.
