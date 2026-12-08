# HTML to APK Builder

Developed By [SanStudio](https://a-santhosh-hub.github.io/in/)

Turn a static website or a single HTML file into an installable Android debug APK. The builder packages your pages, styles, scripts, images, and other web assets in an Android WebView.

## Open the desktop app

1. On Windows, double-click `HtmlToApkBuilder.exe`, `Open Converter.vbs`, or `run_converter.bat` in File Explorer to launch the native Windows C++ desktop UI (`native_ui/`). On macOS or Linux, run `python3 desktop.py`. To rebuild `HtmlToApkBuilder.exe` from source on Windows with Visual Studio C++ Build Tools, run `native_ui\build_native.bat`.
2. Choose a built website folder or a single HTML file. Review the app name, package ID, version, and output location.
3. Click **Build APK** or press Ctrl+Enter and follow the live output in **Build output**. When the APK is ready, click **Open output** to find it. **Open log file** opens the complete log, including Gradle output and errors.

Use the sidebar to switch between **Project**, **Build tools**, **Build history**, and **Settings**. Select a previous run to read its log inside the app, copy the visible output, or open the full log file. The sidebar switches between dark and light themes and remembers your choice. Click SanStudio in the sidebar to open the developer portfolio.

**Build tools** lets you choose the JDK and Android SDK locations if automatic detection needs help. **Advanced options** includes the start page, icon, orientation, offline mode, device permissions, and single-page app routing. To generate an Android Studio project, select it under **Build type**.

If Windows Script Host or VBScript is unavailable on your PC, double-click `run_converter.bat` for the same desktop app. Windows may briefly show a console for the batch file. You can also start the window directly with `pythonw.exe desktop.py`.

The desktop app uses Tkinter, which comes with the standard Windows Python installer when Tcl/Tk support is selected. Install Python 3.10 or newer. On Linux, some distributions provide Tkinter separately, for example as `python3-tk`.

Detailed desktop logs are saved as `logs/desktop_*.log` after successful and failed builds. Build-tool preferences are saved in your local user configuration folder.

## Install the Android tools from the app

Android Studio is optional. When Java or the Android SDK is missing, the desktop app opens **Set up Android build tools**. Choose a location for the downloads, review the SDK license, then click **Download missing tools**. The Android SDK Manager may show a package license for you to review separately.

The installer uses Google's Android command-line tools to install Platform 34 and Build Tools 34.0.0. It installs a portable Eclipse Temurin JDK 17 if a compatible JDK is missing. Automatic setup supports Windows x64, Linux x64, and Intel and Apple silicon Macs. The build tools window also accepts paths to existing installations.

The default install folder is `.toolchain/` inside the project. The converter remembers the selected location and reuses tools that are already installed. The status turns green when the required Java and SDK files are present. Downloads and setup errors appear in **Build output** and are saved as `logs/desktop_setup_*.log`.

The first setup and first APK build need internet access and free disk space for the downloads and caches. The desktop app defaults to one Gradle worker and a 1 GiB Gradle heap. For larger projects, turn off **Use less memory when building** under **Advanced options**. Each build uses the selected tools without changing your system environment.

## Build from the terminal

Put your website in `input_project/` with `index.html` as its start page. Run `run_converter.bat --interactive` on Windows or `bash run_converter.sh` on macOS or Linux to open the terminal wizard. Set `JAVA_HOME` and `ANDROID_HOME` when using a custom JDK or SDK location. The default APK is `output/app.apk`. Install it on a connected device with `adb install output/app.apk`.


## Build without prompts

Point `--input` at the folder containing the **built static site**. For a frontend framework, this is usually `dist/` or `out/` after you run its build.

```bash
python converter.py --input ./dist --name "My Web App" --package com.example.mywebapp --version-name 2.1 --version-code 21 --output ./output/mywebapp.apk
```

Use `--interactive` with your options to open the wizard. On Linux and macOS, use `python3` if your system has no `python` command.

| Option | Use |
| --- | --- |
| `--input PATH` | Website folder or single HTML file. File mode packages that file alone. |
| `--entry PATH` | Choose an HTML start page relative to the website folder. The default is `index.html`. |
| `--spa` | Serve the entry page for missing, extensionless page routes. Enable this for client-side history routing. |
| `--permissions MODE` | Use auto, none, or a comma-separated list of camera, microphone, and location. |
| `--offline` | Remove the app's Internet permission. Bundle dependencies locally for an offline build. |
| `--icon PATH` | Use a square PNG launcher icon, up to 1024 x 1024 pixels. |
| `--orientation MODE` | Use `auto`, `portrait`, or `landscape`. The default is `auto`. |
| `--low-memory` | Use a 1 GiB Gradle heap and a single worker. |
| `--project-only` | Generate `build/android_project/` without compiling an APK. Open that folder in Android Studio. |
| `--help` | Show the complete list of command-line options. |

For updates to an Android app, keep its package ID and signing key and increase its version code. The builder produces a debug APK. Store distribution requires a separate release build and signing configuration.

## How website assets work

The generated app serves the site from `https://appassets.androidplatform.net/` inside the WebView. Both relative URLs such as `styles/main.css` and root-relative URLs such as `/assets/logo.svg` work. Folder URLs ending in `/` load that folder's `index.html`.

The builder bundles common static web formats, including HTML, CSS, JavaScript modules, JSON, WASM, images, fonts, media, and PDF assets. It skips hidden files, dependency directories, symlinks, and unsupported extensions. Use a clean site export and keep credentials out of it. Assets packaged in an APK can be extracted.

Static frontend code runs in the app. Server-side code, build-time source files, and local backend services need their own build or hosting. HTTPS requests from the app remain subject to CORS and the destination site's policies.

## Device permissions and file imports

The builder scans the bundled HTML and JavaScript for file controls, media capture, and geolocation. It reports matching files before building. Automatic detection handles common API calls. If the media options are computed at runtime, the scan may enable both camera and microphone. Pass `--permissions camera,microphone,location` to enable an explicit set when calls are generated dynamically or arrive from a script outside the bundled folder. Use `--permissions none` to omit all live device permissions.

| Website feature | Generated Android app |
| --- | --- |
| `<input type="file" accept="image/*" multiple>` | Opens the system picker with an image filter and passes the selected files back to the page. File imports use the grants for the selected items. |
| `<input type="file" accept="image/*" capture>` | Opens the system camera when available and passes the captured photo back as a file. Video capture uses `accept="video/*"`. The picker is available as a fallback. |
| `<input type="file" webkitdirectory>` | Opens the system folder picker when Android and WebView provide folder chooser support (API 37 and later). Keep a multiple-file option for older devices. |
| `navigator.mediaDevices.getUserMedia()` | Requests Android camera and microphone permissions when the page asks to use the devices. The app grants only the supported resources requested by a bundled origin. |
| `navigator.geolocation` | Requests foreground location access when the page asks for it. On supported Android versions, the user can choose approximate or precise location. |

File imports and delegated camera capture work without broad storage permissions. Delegated capture uses the camera app's controls. Preview windows and third-party pages have restricted access to live device permissions. As with other website code, scripts executed by the bundled page share its origin, so include scripts you trust.

To try these features using the included example, build and install the demo APK:

```bash
python converter.py --input examples/device-access --package com.example.deviceaccess --offline --output output/device-access-demo.apk
```


## Downloads, previews, and app data

- The app supports blob and data downloads. HTTPS downloads ask for confirmation. Downloads are limited to 16 MiB, and Android 7 through 9 opens a system save dialog.
- The native JavaScript bridge supports downloads and live previews on bundled pages with a current Android System WebView. JavaScript included by the bundled pages runs with their privileges.
- `localStorage` survives app restarts for builds using the same package and WebView origin. Data from older releases that used a `file://` origin needs a separate migration.

## Troubleshooting

- If build tools are missing, open **Build tools** and check the selected Java and SDK locations. Project-only exports work without these tools.
- If a page or asset is missing, check the start page, filename case, and the packaged files under `build/android_project/app/src/main/assets/site/`.
- If Gradle fails, open the log in `logs/` and check `JAVA_HOME`. The generated Android project remains available under `build/android_project/`.
