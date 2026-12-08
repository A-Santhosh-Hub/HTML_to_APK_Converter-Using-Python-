"""Find or provision the minimal toolchain used by the desktop builder."""

import codecs
from dataclasses import dataclass
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
from urllib.parse import urlencode, urlparse
from urllib.request import Request, urlopen
import zipfile

from converter import BASE_DIR, BUILD_TOOLS, COMPILE_SDK, build_lock


DEFAULT_MANAGED_ROOT = BASE_DIR / ".toolchain"
ANDROID_LICENSE_URL = "https://developer.android.com/studio#command-tools"
GOOGLE_REPOSITORY = "https://dl.google.com/android/repository/"
SDK_ARCHIVES = {
    ("win32", "x64"): ("win", "90ae805d20434428bffcb699c290860f19bb5f66a67e6b330067e3de801fb04a"),
    ("linux", "x64"): ("linux", "4e4c464f145a7512b57d088ac6c278c03c9eea610886b35a5e0804e74eedf583"),
    ("darwin", "x64"): ("mac_x86_64", "c5a6378ab5cf7e0d5701921405115befff13e9ff7417fb588389338f8bd050f3"),
    ("darwin", "aarch64"): ("mac_arm64", "835b62a26162b229b441d1f6d4680383815a270809eb33522c0d480fa5002c4e"),
}
SDK_TOOLS_BUILD = "15859902"
PROMPT = re.compile(r"Accept\?\s*\(y/N\)\s*:?(\s|$)", re.IGNORECASE)
LICENSE_HEADER = re.compile(r"\bLicense\s+([\w]+(?:-[\w]+)+):", re.IGNORECASE)


@dataclass(frozen=True)
class Tools:
    java: Path | None
    sdk: Path | None

    @property
    def ready(self) -> bool:
        return self.java is not None and self.sdk is not None

    def environment(self) -> dict[str, str]:
        if not self.ready:
            raise ValueError("Set up Java and the Android SDK before building an APK.")
        return dict(os.environ, JAVA_HOME=str(self.java), ANDROID_HOME=str(self.sdk), ANDROID_SDK_ROOT=str(self.sdk))


class SetupDeclined(Exception):
    """The user declined an SDK license."""


def jdk_version(path: Path) -> int | None:
    suffix = ".exe" if sys.platform == "win32" else ""
    if not all((path / "bin" / (binary + suffix)).is_file() for binary in ("java", "javac")):
        return None
    try:
        match = re.search(r'^JAVA_VERSION="(\d+)', (path / "release").read_text(encoding="utf-8"), re.M)
    except (OSError, UnicodeError):
        return None
    return int(match[1]) if match else None


def find_java(managed: Path = DEFAULT_MANAGED_ROOT) -> Path | None:
    candidates = [managed / "jdk-17"]
    if os.environ.get("JAVA_HOME"):
        candidates.append(Path(os.environ["JAVA_HOME"]))
    compiler = shutil.which("javac")
    if compiler:
        candidates.append(Path(compiler).resolve().parent.parent)
    if sys.platform == "win32":
        for variable, directories in (
            ("ProgramFiles", ("Java", "Eclipse Adoptium", "Microsoft", "Zulu")),
            ("LOCALAPPDATA", ("Programs/Eclipse Adoptium", "Programs/Microsoft", "Programs/Java")),
        ):
            if os.environ.get(variable):
                for directory in directories:
                    candidates.extend(sorted((Path(os.environ[variable]) / directory).glob("jdk*"), reverse=True))
        if os.environ.get("ProgramFiles"):
            candidates.append(Path(os.environ["ProgramFiles"]) / "Android/Android Studio/jbr")
    elif sys.platform == "darwin":
        candidates.extend(Path("/Library/Java/JavaVirtualMachines").glob("*/Contents/Home"))
    else:
        candidates.extend(Path("/usr/lib/jvm").glob("java-17*"))
    return next((path.resolve() for path in candidates if jdk_version(path) in (17, 18, 19)), None)


def sdk_ready(path: Path) -> bool:
    suffix = ".exe" if sys.platform == "win32" else ""
    signer_suffix = ".bat" if sys.platform == "win32" else ""
    required = (path / "platforms" / f"android-{COMPILE_SDK}" / "android.jar",
                path / "build-tools" / BUILD_TOOLS / ("aapt2" + suffix),
                path / "build-tools" / BUILD_TOOLS / ("apksigner" + signer_suffix))
    try:
        return all(file.is_file() and file.stat().st_size > 0 for file in required)
    except OSError:
        return False


def find_sdk(managed: Path = DEFAULT_MANAGED_ROOT) -> Path | None:
    candidates = [managed / "android-sdk"]
    candidates.extend(Path(os.environ[key]) for key in ("ANDROID_HOME", "ANDROID_SDK_ROOT") if os.environ.get(key))
    if os.environ.get("LOCALAPPDATA"):
        candidates.append(Path(os.environ["LOCALAPPDATA"]) / "Android/Sdk")
    candidates.extend((Path.home() / "Android/Sdk", Path.home() / "Library/Android/sdk",
                       Path("/opt/android-sdk"), Path("/usr/local/android-sdk")))
    return next((path.resolve() for path in candidates if sdk_ready(path)), None)


def detect_tools(preferences: dict) -> Tools:
    managed = Path(preferences.get("managed_root") or DEFAULT_MANAGED_ROOT).expanduser()
    java = Path(preferences["java"]).expanduser().resolve() if preferences.get("java") else find_java(managed)
    sdk = Path(preferences["sdk"]).expanduser().resolve() if preferences.get("sdk") else find_sdk(managed)
    return Tools(java if java and jdk_version(java) in (17, 18, 19) else None,
                 sdk if sdk and sdk_ready(sdk) else None)


def host_key() -> tuple[str, str]:
    machine = platform.machine().lower()
    architecture = {"amd64": "x64", "x86_64": "x64", "arm64": "aarch64"}.get(machine, machine)
    return sys.platform, architecture


def download_checked(url: str, checksum: str, target: Path, label: str, report) -> None:
    if not re.fullmatch(r"[a-fA-F0-9]{64}", checksum):
        raise ValueError(f"The publisher did not provide a valid SHA-256 for {label}.")
    digest = hashlib.sha256()
    report(f"Downloading {label}...\n")
    request = Request(url, headers={"User-Agent": "HTML-to-APK/1.0"})
    with urlopen(request, timeout=60) as response, target.open("wb") as archive:
        received = 0
        next_update = 20 * 1024 * 1024
        for chunk in iter(lambda: response.read(512 * 1024), b""):
            digest.update(chunk)
            archive.write(chunk)
            received += len(chunk)
            if received >= next_update:
                report(f"Downloaded {received // (1024 * 1024)} MiB of {label}.\n")
                next_update += 20 * 1024 * 1024
    if digest.hexdigest() != checksum.lower():
        raise ValueError(f"SHA-256 verification failed for {label}. Retry setup.")
    report(f"Verified SHA-256 for {label}.\n")


def extract_archive(archive: Path, target: Path) -> None:
    if sys.platform == "win32":
        # Some SDK tool libraries exceed MAX_PATH before they are moved out of staging.
        resolved = str(target.resolve())
        if resolved.startswith("\\\\"):
            target = Path("\\\\?\\UNC\\" + resolved[2:])
        else:
            target = Path("\\\\?\\" + resolved)
    target.mkdir()
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as package:
            for entry in package.infolist():
                parts = entry.filename.rstrip("/").split("/")
                if any(not part or part in (".", "..") or ":" in part or "\\" in part for part in parts):
                    raise ValueError("The downloaded ZIP contains an unsafe path.")
                path = Path(package.extract(entry, target))
                if sys.platform != "win32" and not entry.is_dir():
                    mode = (entry.external_attr >> 16) & 0o777
                    if mode:
                        path.chmod(mode)
    else:
        if not hasattr(tarfile, "data_filter"):
            raise ValueError("Update Python to a maintained patch release to install this JDK archive.")
        with tarfile.open(archive) as package:
            package.extractall(target, filter="data")


def temurin_package() -> tuple[str, str]:
    system, architecture = host_key()
    system = {"win32": "windows", "darwin": "mac", "linux": "linux"}[system]
    query = urlencode({"architecture": architecture, "image_type": "jdk", "os": system, "vendor": "eclipse"})
    api = "https://api.adoptium.net/v3/assets/latest/17/hotspot?" + query
    request = Request(api, headers={"User-Agent": "HTML-to-APK/1.0", "Accept": "application/json"})
    with urlopen(request, timeout=30) as response:
        releases = json.load(response)
    try:
        package = releases[0]["binary"]["package"]
        link, checksum = package["link"], package["checksum"]
    except (IndexError, KeyError, TypeError) as exc:
        raise ValueError("Eclipse Adoptium did not return a Java 17 download for this system.") from exc
    if not isinstance(link, str) or not isinstance(checksum, str):
        raise ValueError("Eclipse Adoptium returned incomplete download metadata.")
    address = urlparse(link)
    if address.scheme != "https" or address.netloc != "github.com" or not address.path.startswith(
        "/adoptium/temurin17-binaries/releases/download/"
    ):
        raise ValueError("The Java download did not come from the Temurin release repository.")
    return link, checksum


def install_java(root: Path, staging: Path, report) -> Path:
    destination = root / "jdk-17"
    if destination.exists():
        if jdk_version(destination) == 17:
            return destination
        raise ValueError(f"The managed JDK folder already exists but does not contain Java 17: {destination}")
    link, checksum = temurin_package()
    archive = staging / ("jdk.zip" if sys.platform == "win32" else "jdk.tar.gz")
    download_checked(link, checksum, archive, "Temurin JDK 17", report)
    extracted = staging / "java"
    extract_archive(archive, extracted)
    archive.unlink()
    homes = [entry / "Contents/Home" if sys.platform == "darwin" else entry for entry in extracted.iterdir()]
    source = next((path for path in homes if jdk_version(path) == 17), None)
    if source is None:
        raise ValueError("The downloaded Java archive did not contain a usable JDK 17.")
    source.rename(destination)
    return destination


class SdkLicenseOutput:
    """Split SDK Manager's progress output and handle even unterminated license prompts."""

    def __init__(self, report, ask, answer):
        self.report = report
        self.ask = ask
        self.answer = answer
        self.buffer = ""
        self.license = []
        self.reading_license = False

    def feed(self, text: str) -> None:
        *lines, self.buffer = re.split(r"[\r\n]+", self.buffer + text)
        for line in lines:
            self.line(line)
        # SDK Manager can wait for input before writing a final newline.
        if PROMPT.search(self.buffer):
            self.line(self.buffer)
            self.buffer = ""

    def line(self, line: str) -> None:
        line = line.strip()
        if not line:
            if self.reading_license:
                self.license.append("")
            return
        if LICENSE_HEADER.search(line):
            self.reading_license = True
            self.license = []
        if PROMPT.search(line):
            if not self.license:
                raise ValueError("SDK Manager asked for a license without displaying its terms.")
            self.report("Android SDK Manager is waiting for license approval.\n")
            accepted = self.ask("\n".join(self.license))
            self.answer(accepted)
            if not accepted:
                raise SetupDeclined("SDK installation cancelled because the license was declined.")
            self.report("Android SDK license accepted.\n")
            self.license = []
            self.reading_license = False
        elif self.reading_license:
            self.license.append(line)
        else:
            self.report(line + "\n")


def install_sdk_packages(manager: Path, sdk: Path, java: Path, report, ask) -> None:
    env = Tools(java, sdk).environment()
    env.pop("REPO_OS_OVERRIDE", None)
    env["JAVA_TOOL_OPTIONS"] = (env.get("JAVA_TOOL_OPTIONS", "") + " -Dfile.encoding=UTF-8").strip()
    windows = sys.platform == "win32"
    flags = subprocess.CREATE_NO_WINDOW if windows else 0
    command = ["cmd.exe", "/d", "/c", r".\sdkmanager.bat"] if windows else [str(manager)]
    command += ["--install", f"platforms;android-{COMPILE_SDK}", f"build-tools;{BUILD_TOOLS}", "platform-tools"]
    report("Installing the Android platform and build tools...\n")
    with subprocess.Popen(command, cwd=manager.parent, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                          stderr=subprocess.STDOUT, creationflags=flags) as process:
        def answer(accepted):
            process.stdin.write(b"y\n" if accepted else b"n\n")
            process.stdin.flush()

        reader = SdkLicenseOutput(report, ask, answer)
        decode = codecs.getincrementaldecoder("utf-8")(errors="replace")
        try:
            for chunk in iter(lambda: process.stdout.read1(8192), b""):
                reader.feed(decode.decode(chunk))
            reader.feed(decode.decode(b"", final=True))
            if reader.buffer:
                reader.line(reader.buffer)
            if process.wait() != 0 or not sdk_ready(sdk):
                raise OSError("Android SDK Manager did not finish installing the required packages. Review the setup log and retry.")
        finally:
            if process.poll() is None:
                process.terminate()


def managed_sdk(root: Path, staging: Path, java: Path, report, ask) -> Path:
    sdk = root / "android-sdk"
    if sdk_ready(sdk):
        return sdk
    destination = sdk / "cmdline-tools" / "latest"
    if destination.resolve() != destination:
        raise ValueError("The managed SDK path points outside its configured location.")
    manager = destination / "bin" / ("sdkmanager.bat" if sys.platform == "win32" else "sdkmanager")
    if not manager.is_file():
        if destination.exists():
            raise ValueError(f"The SDK command-line tools directory is incomplete: {destination}")
        suffix, checksum = SDK_ARCHIVES[host_key()]
        archive = staging / "sdk-tools.zip"
        url = GOOGLE_REPOSITORY + f"commandlinetools-{suffix}-{SDK_TOOLS_BUILD}_latest.zip"
        download_checked(url, checksum, archive, "Android command-line tools", report)
        extracted = staging / "sdk"
        extract_archive(archive, extracted)
        archive.unlink()
        source = extracted / "cmdline-tools"
        if not (source / "bin" / manager.name).is_file():
            raise ValueError("SDK Manager was missing from the verified command-line tools archive.")
        if sys.platform != "win32":
            (source / "bin" / manager.name).chmod(0o755)
        destination.parent.mkdir(parents=True, exist_ok=True)
        source.rename(destination)
    install_sdk_packages(manager, sdk, java, report, ask)
    return sdk


def install_missing_tools(root: Path, existing: Tools, report, ask) -> Tools:
    """Install only what is missing and return the validated paths."""
    if existing.ready:
        return existing
    if host_key() not in SDK_ARCHIVES:
        raise ValueError("Automatic setup is available for Windows x64, Linux x64, and Intel or Apple silicon Macs.")
    root = root.expanduser().resolve()
    root.mkdir(parents=True, exist_ok=True)
    with build_lock(root / ".install.lock"):
        with tempfile.TemporaryDirectory(prefix=".setup-", dir=root, ignore_cleanup_errors=True) as temporary:
            staging = Path(temporary)
            java = existing.java or install_java(root, staging, report)
            sdk = existing.sdk or managed_sdk(root, staging, java, report, ask)
            return Tools(java, sdk)


def _desktop_setup_main(argv: list[str] | None = None) -> int:
    """Line-oriented CLI bridge used by the native desktop front end."""
    import argparse
    import base64

    parser = argparse.ArgumentParser(description="Provision JDK 17 and Android SDK tools.")
    parser.add_argument("--desktop-setup", action="store_true", required=True)
    parser.add_argument("--destination", type=Path, default=DEFAULT_MANAGED_ROOT)
    parser.add_argument("--java", default="")
    parser.add_argument("--sdk", default="")
    args = parser.parse_args(argv)

    def report(line: str) -> None:
        sys.stdout.write(line)
        sys.stdout.flush()

    def ask(license_text: str) -> bool:
        encoded = base64.b64encode(license_text.encode("utf-8")).decode("ascii")
        sys.stdout.write(f"__SDK_LICENSE_B64__:{encoded}\n")
        sys.stdout.flush()
        response = sys.stdin.readline()
        return response.strip().lower() in {"y", "yes", "true", "1"}

    prefs = {"managed_root": str(args.destination), "java": args.java, "sdk": args.sdk}
    existing = detect_tools(prefs)
    try:
        report(f"Tool installation location: {args.destination}\n")
        tools = install_missing_tools(args.destination, existing, report, ask)
        report("Android build tools are ready.\n")
        payload = {"ok": True, "java": str(tools.java), "sdk": str(tools.sdk), "error": ""}
        sys.stdout.write("__SETUP_RESULT__:" + json.dumps(payload) + "\n")
        sys.stdout.flush()
        return 0
    except (OSError, ValueError, SetupDeclined) as error:
        report(f"[ERROR] {error}\n")
        payload = {"ok": False, "cancelled": isinstance(error, SetupDeclined), "error": str(error)}
        sys.stdout.write("__SETUP_RESULT__:" + json.dumps(payload) + "\n")
        sys.stdout.flush()
        return 1
    except Exception as error:
        message = f"Setup failed: {error}"
        report(f"[ERROR] {message}\n")
        payload = {"ok": False, "cancelled": False, "error": message}
        sys.stdout.write("__SETUP_RESULT__:" + json.dumps(payload) + "\n")
        sys.stdout.flush()
        return 1


if __name__ == "__main__":
    sys.exit(_desktop_setup_main())
