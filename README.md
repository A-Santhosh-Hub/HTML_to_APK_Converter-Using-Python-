# HTML to APK Builder

Developed by SANTHOSH A

Turn a static website or a single HTML file into an installable Android debug APK. The builder packages your pages, styles, scripts, images, and other web assets in an Android WebView.

## Quick start

1. Put your site's files in `input_project/`. The default start page is `input_project/index.html`.
2. Double-click `run_converter.bat` on Windows or run `bash run_converter.sh` on Linux or macOS. The wizard asks for the app name, package ID, and version.
3. Find the APK at `output/app.apk`. Install it on a connected Android device with `adb install output/app.apk`.

APK builds require Python 3.10 or newer, JDK 17, Android SDK Platform 34, and Build Tools 34.0.0. Set `JAVA_HOME` to your JDK 17 directory if a different Java version is on your path. Set `ANDROID_HOME` if the SDK is installed in a custom location. Gradle downloads dependencies on the first build.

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
| `--offline` | Remove the app's Internet permission. Bundle dependencies locally for an offline build. |
| `--icon PATH` | Use a square PNG launcher icon, up to 1024 x 1024 pixels. |
| `--orientation MODE` | Use `auto`, `portrait`, or `landscape`. The default is `auto`. |
| `--project-only` | Generate `build/android_project/` without compiling an APK. Open that folder in Android Studio. |
| `--help` | Show the complete list of command-line options. |

For updates to an Android app, keep its package ID and signing key and increase its version code. The builder produces a debug APK. Store distribution requires a separate release build and signing configuration.

## How website assets work

The generated app serves the site from `https://appassets.androidplatform.net/` inside the WebView. Both relative URLs such as `styles/main.css` and root-relative URLs such as `/assets/logo.svg` work. Folder URLs ending in `/` load that folder's `index.html`.

The builder bundles common static web formats, including HTML, CSS, JavaScript modules, JSON, WASM, images, fonts, media, and PDF assets. It skips hidden files, dependency directories, symlinks, and unsupported extensions. Use a clean site export and keep credentials out of it. Assets packaged in an APK can be extracted.

Static frontend code runs in the app. Server-side code, build-time source files, and local backend services need their own build or hosting. HTTPS requests from the app remain subject to CORS and the destination site's policies.

## Android file and preview behavior

- File inputs open the system file picker.
- The app supports blob and data downloads. HTTPS downloads ask for confirmation. Downloads are limited to 16 MiB, and Android 7 through 9 opens a system save dialog.
- The native JavaScript bridge supports downloads and live previews on bundled pages with a current Android System WebView. JavaScript included by the bundled pages runs with their privileges.
- `localStorage` survives app restarts for builds using the same package and WebView origin. Data from older releases that used a `file://` origin needs a separate migration.

## Troubleshooting

- If the SDK is missing, install Platform 34 and Build Tools 34.0.0 in Android Studio's SDK Manager. You can also generate the Android Studio project with `--project-only`.
- If a page or asset is missing, check the start page, filename case, and the packaged files under `build/android_project/app/src/main/assets/site/`.
- If Gradle fails, open the log in `logs/` and check `JAVA_HOME`. The generated Android project remains available under `build/android_project/`.
