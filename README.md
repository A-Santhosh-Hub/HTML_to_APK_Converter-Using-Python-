# HTML to APK Builder

Developed By [SanStudio](https://a-santhosh-hub.github.io/in/)

Turn a static website or a single HTML file into an installable Android debug APK or an Android Studio project. The builder packages your HTML, CSS, JavaScript, images, fonts, and media assets inside a configured Android WebView app—powered by a fast **Windows native C++20 UI** (`HtmlToApkBuilder.exe`) and a Python build engine (`converter.py`).

## Highlights

- **Instant Windows Native Desktop UI (`HtmlToApkBuilder.exe`)**: Built with Win32, Direct2D, DirectWrite, and WIC (`native_ui/`) so the window opens immediately with zero Python/Tkinter startup delay, dark & light themes, Per-Monitor V2 DPI scaling, and drag-and-drop website loading.
- **Built for Students & Low-Spec Laptops**: Detects system RAM and CPU cores automatically and defaults to low-memory Gradle builds (`-Xmx1024m`, `-XX:MaxMetaspaceSize=384m`, `org.gradle.workers.max=1`, `org.gradle.parallel=false`, `org.gradle.vfs.watch=false`) so 2–4 core and 4 GB / 8 GB RAM laptops compile reliably.
- **One-Click Android Tools Setup & Multi-Drive Auto-Scan**: Automatically scans local drives (`C:\`, `D:\`, etc.), `Downloads`, `Program Files`, and `.toolchain/` for JDK 17–19 and Android SDK 34, syncs User Environment Variables (`JAVA_HOME`, `ANDROID_HOME`, `ANDROID_SDK_ROOT`) without admin privileges, or downloads missing tools in one guided click.
- **Custom App Icon Import, Live Preview & Default Branding**: Uses the SanStudio icon (`desktop_assets/default-app-icon.png`) by default for both exported APKs/projects and `HtmlToApkBuilder.exe`. Import any image format (`.png`, `.jpg`, `.jpeg`, `.ico`, `.webp`, `.bmp`, `.gif`, `.tiff`)—it is automatically converted to a square `512x512` PNG and multi-size `.ico` with a live launcher preview.
- **Post-Build APK Verification & ADB Phone Test**: Automatically verifies the built `.apk` archive (`AndroidManifest.xml`, `classes.dex`, `resources.arsc`) and provides a **Test on phone** button when `adb.exe` is present.

---

## Open the desktop app

1. **Windows**: Double-click `HtmlToApkBuilder.exe`, `Open Converter.vbs`, or `run_converter.bat` in File Explorer.
   - **macOS / Linux**: Run `python3 desktop.py` (or `bash run_converter.sh` for the terminal wizard).
2. Choose a built website folder (**Choose folder**) or a single HTML file (**Choose HTML**), or drag and drop one onto the window.
3. Review the **App icon** preview in the popup or on the **Project** card—click **Choose icon** to import any image format (auto-converted to PNG + `.ico`), or keep **Default** for the SanStudio icon.
4. Review the app name, package ID, version, build type (**Android APK** or **Android Studio project**), and output location.
5. Click **Build APK** (or press `Ctrl+Enter`) and follow progress in **Build output**. When finished, use **Open output**, **Test on phone** (via ADB), or **Open log file**.

Use the left sidebar to switch between **Project**, **Build tools**, **Build history**, and **Settings**:
- **Build tools**: View auto-detected JDK/SDK paths, run **Scan PC** across local drives, sync user environment variables, or download Temurin JDK 17 and Android SDK 34 into `.toolchain/`.
- **Build history**: Inspect recent `logs/desktop_*.log` build and setup runs inside the app.
- **Settings**: Switch between **Light** and **Dark** themes and view detected RAM / CPU cores and low-memory build defaults.

---

## Install Android build tools from the app

Android Studio is optional. When Java 17 or Android SDK 34 is missing on startup or when clicking **Build APK**, the **One-Click Android Tools Setup** dialog opens:

- **Scan PC (`C:\`, `D:\`)**: Searches all fixed local drives and user folders if you already extracted or installed a JDK or Android SDK elsewhere.
- **Auto-Setup Tools / Auto-Setup & Build**: After reviewing and accepting the Android SDK license, downloads portable Eclipse Temurin JDK 17 (verified via SHA-256) and Android SDK Platform 34 + Build Tools `34.0.0`, syncs `JAVA_HOME`, `ANDROID_HOME`, and `ANDROID_SDK_ROOT` in your Windows User Environment, and resumes building automatically.

Requirements:
- Python 3.10 or later (used by `converter.py` and `toolchain.py` during APK builds and tool downloads).
- Internet access and disk space for the initial JDK/SDK download and Gradle caches.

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
| `native_ui/src/backend.h`, `backend.cpp` | Multi-drive JDK/SDK scan, env var sync, WIC image-to-PNG/ICO converter, APK verification, ADB & process streaming |
| `native_ui/src/dialogs.h`, `dialogs.cpp` | Modal dialogs for Quick Setup, App Icon preview/import, Advanced options, and SDK license |
| `native_ui/res/` | Per-Monitor V2 manifest, resource script, and `app.ico` |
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

- Supports blob and data downloads (HTTPS downloads ask for confirmation; downloads are limited to 16 MiB).
- `localStorage` survives app restarts for builds using the same package and WebView origin.

## Running tests

```bash
python -m unittest discover -s tests
```

## Troubleshooting

- **Missing build tools**: Click **Scan PC** in **Build tools** to search local drives automatically, or use **Download missing tools** to install JDK 17 + Android SDK 34 into `.toolchain/`.
- **Missing page or asset**: Check the start page, filename case, and packaged files under `build/android_project/app/src/main/assets/site/`.
- **Gradle failures**: Open the log in `logs/` via **Open log file** and verify `JAVA_HOME`. The generated Android project remains available under `build/android_project/`.
