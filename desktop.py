"""Desktop front end for the HTML to APK converter."""

from datetime import datetime
import json
import os
from pathlib import Path
from queue import Empty, Queue
import subprocess
import sys
import tempfile
from threading import Thread
import webbrowser


def startup_error(message: str) -> None:
    if sys.platform == "win32" and Path(sys.executable).name.lower() == "pythonw.exe":
        from ctypes import windll
        windll.user32.MessageBoxW(None, message, "HTML to APK Builder", 16)
    else:
        print(message, file=sys.stderr)
    raise SystemExit(1)


try:
    import tkinter as tk
    from tkinter import filedialog, messagebox, ttk
except ImportError:
    startup_error("Python needs Tcl/Tk support to open the desktop app. See the README.")

from converter import (
    BASE_DIR, BUILD_DIR, BUILD_TOOLS, COMPILE_SDK, INPUT_DIR, LOG_DIR, OUTPUT_DIR,
    default_package, extract_title_from_html,
)
from toolchain import (
    ANDROID_LICENSE_URL, DEFAULT_MANAGED_ROOT, SDK_ARCHIVES, SetupDeclined,
    detect_tools, find_java, find_sdk, host_key, install_missing_tools,
)


TITLE = "HTML to APK Builder"
PREFS = Path(os.environ.get("LOCALAPPDATA") or Path.home() / ".config") / "HtmlToApkBuilder" / "desktop.json"
BG = "#edf2f7"
CARD = "#ffffff"
INK = "#18283c"
MUTED = "#536782"
BORDER = "#d6e0ed"
ACCENT = "#155cc9"
LOG_BG = "#101d2e"
LOG_FG = "#dce8f7"
APK = "Android APK"
PROJECT = "Android Studio project"


def read_preferences() -> dict:
    try:
        settings = json.loads(PREFS.read_text(encoding="utf-8"))
        if isinstance(settings, dict):
            return {key: value for key, value in settings.items() if isinstance(value, str)}
        return {}
    except (OSError, ValueError):
        return {}


def open_path(path: Path) -> None:
    if sys.platform == "win32":
        os.startfile(path)
    else:
        subprocess.Popen(["open" if sys.platform == "darwin" else "xdg-open", str(path)])


def save_preferences(settings: dict) -> None:
    PREFS.parent.mkdir(parents=True, exist_ok=True)
    saved = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", dir=PREFS.parent,
                                         delete=False) as stream:
            saved = Path(stream.name)
            json.dump(settings, stream, indent=2)
        saved.replace(PREFS)
    finally:
        if saved is not None:
            saved.unlink(missing_ok=True)


def run_setup(destination, tools, messages, answers) -> None:
    log_file = LOG_DIR / f"desktop_setup_{datetime.now():%Y%m%d_%H%M%S_%f}.log"
    working_tools = None
    message = ""
    try:
        LOG_DIR.mkdir(parents=True, exist_ok=True)
        with log_file.open("w", encoding="utf-8", buffering=1) as log:
            def report(line):
                log.write(line)
                messages.put(("line", line))

            def ask(license_text):
                messages.put(("license", license_text))
                return answers.get()

            try:
                report(f"Tool installation location: {destination}\n")
                working_tools = install_missing_tools(destination, tools, report, ask)
                report("Android build tools are ready.\n")
            except (OSError, ValueError, SetupDeclined) as error:
                message = str(error)
                report(f"[ERROR] {message}\n")
            except Exception as error:
                message = f"Setup failed: {error}"
                report(f"[ERROR] {message}\n")
    except OSError as error:
        message = str(error)
        messages.put(("line", f"[ERROR] {message}\n"))
    messages.put(("setup_done", (destination, working_tools, log_file if log_file.is_file() else None, message)))


def run_build(arguments: list[str], env: dict, messages: Queue) -> None:
    """Run the existing CLI, sending combined stdout and stderr to the display and disk."""
    log_file = LOG_DIR / f"desktop_{datetime.now():%Y%m%d_%H%M%S_%f}.log"
    saved_log = None
    try:
        LOG_DIR.mkdir(parents=True, exist_ok=True)
        with log_file.open("w", encoding="utf-8", buffering=1) as log:
            saved_log = log_file
            python = Path(sys.executable)
            if sys.platform == "win32" and python.name.lower() == "pythonw.exe":
                console_executable = python.with_name("python.exe")
                if console_executable.is_file():
                    python = console_executable
            flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
            env["PYTHONIOENCODING"] = "utf-8"
            with subprocess.Popen(
                [str(python), "-u", str(BASE_DIR / "converter.py"), *arguments],
                cwd=BASE_DIR, env=env, stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                text=True, encoding="utf-8", errors="replace", creationflags=flags,
            ) as process:
                for line in process.stdout:
                    log.write(line)
                    messages.put(("line", line))
                result = process.wait()
    except OSError as error:
        result = 1
        line = f"Could not run or log the build: {error}\n"
        messages.put(("line", line))
        if saved_log is not None:
            try:
                with saved_log.open("a", encoding="utf-8") as log:
                    log.write(line)
            except OSError:
                pass
    messages.put(("done", (result, saved_log)))


class BuilderWindow:
    def __init__(self, root: tk.Tk) -> None:
        self.root = root
        self.preferences = read_preferences()
        self.messages = Queue()
        self.running = False
        self.installing = False
        self.license_answers = Queue()
        self.tool_status = tk.StringVar()
        self.last_log = max(LOG_DIR.glob("desktop_*.log"), default=None)
        self.last_output = None
        self.pending_output = None
        self.project_only = False
        self.fields = {
            "source": tk.StringVar(value=str(INPUT_DIR)),
            "name": tk.StringVar(),
            "package": tk.StringVar(),
            "version": tk.StringVar(value="1.0"),
            "code": tk.StringVar(),
            "kind": tk.StringVar(value=APK),
            "output": tk.StringVar(value=str(OUTPUT_DIR / "app.apk")),
        }
        self.project_location = tk.StringVar(value=str(BUILD_DIR))
        self.advanced = {"entry": "", "icon": "", "orientation": "auto", "permissions": "auto",
                         "offline": False, "spa": False, "low-memory": True}
        self.status = tk.StringVar(value="Ready to build")
        self.detail = tk.StringVar(value="Choose a website folder or a single HTML file.")
        self.root.title(TITLE)
        self.root.minsize(920, 670)
        self.root.geometry("1120x760")
        self.root.configure(bg=BG)
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.style_widgets()
        self.create_layout()
        self.use_source(str(INPUT_DIR))
        self.refresh_tools()
        self.root.after(400, self.offer_setup)
        self.root.after(80, self.poll_messages)

    def style_widgets(self) -> None:
        style = ttk.Style(self.root)
        style.theme_use("clam")
        base_font = ("Segoe UI", 10) if sys.platform == "win32" else ("TkDefaultFont", 10)
        style.configure(".", font=base_font, background=CARD, foreground=INK)
        style.configure("Card.TFrame", background=CARD)
        style.configure("Outer.TFrame", background=BG)
        style.configure("Heading.TLabel", font=(base_font[0], 15, "bold"), background=CARD, foreground=INK)
        style.configure("Muted.TLabel", foreground=MUTED, background=CARD)
        style.configure("TButton", padding=(11, 7), background="#f1f5fb", bordercolor=BORDER)
        style.map("TButton", background=[("active", "#e4ecf7")], foreground=[("disabled", "#728196")])
        style.configure("Accent.TButton", font=(base_font[0], 10, "bold"), foreground="white",
                        background=ACCENT, bordercolor=ACCENT, padding=(18, 10))
        style.map("Accent.TButton", foreground=[("disabled", "#e2ebf8")],
                  background=[("disabled", "#637fa8"), ("active", "#104da9")],
                  bordercolor=[("active", "#104da9")])
        style.configure("TEntry", padding=(8, 7), fieldbackground="#fbfdff", bordercolor=BORDER)
        style.configure("TCombobox", padding=(6, 6), bordercolor=BORDER)
        style.map("TCombobox", fieldbackground=[("readonly", "#fbfdff")],
                  foreground=[("readonly", INK)])
        style.configure("Horizontal.TProgressbar", background="#4c91ee", troughcolor="#e4edf8",
                        bordercolor=CARD, lightcolor="#4c91ee", darkcolor="#4c91ee")

    def create_layout(self) -> None:
        header = tk.Frame(self.root, bg=LOG_BG, padx=26, pady=20)
        header.pack(fill="x")
        heading = tk.Frame(header, bg=LOG_BG)
        heading.pack(side="left")
        tk.Label(heading, text=TITLE, bg=LOG_BG, fg="white", font=("TkDefaultFont", 22, "bold")
                 ).pack(anchor="w")
        tk.Label(heading, text="Package a website as an Android app", bg=LOG_BG, fg="#acc4e5",
                 font=("TkDefaultFont", 10)).pack(anchor="w", pady=(5, 0))
        self.tool_badge = tk.Label(header, textvariable=self.tool_status, bg="#20334e", fg="#dce8f7",
                                   padx=11, pady=6, font=("TkDefaultFont", 10, "bold"))
        self.tool_badge.pack(side="right")


        content = ttk.Frame(self.root, style="Outer.TFrame", padding=(21, 18))
        content.pack(fill="both", expand=True)
        content.columnconfigure(0, weight=5, minsize=390)
        content.columnconfigure(1, weight=6, minsize=390)
        content.rowconfigure(0, weight=1)

        form = tk.Frame(content, bg=CARD, highlightbackground=BORDER, highlightthickness=1)
        form.grid(row=0, column=0, sticky="nsew", padx=(0, 9))
        settings = ttk.Frame(form, style="Card.TFrame", padding=(18, 15))
        settings.pack(fill="both", expand=True)
        settings.columnconfigure((0, 1), weight=1, uniform="form")
        ttk.Label(settings, text="Build setup", style="Heading.TLabel").grid(row=0, column=0, sticky="w")
        ttk.Button(settings, text="Build tools", command=self.tools_dialog).grid(row=0, column=1, sticky="e")
        self.field(settings, 1, "Website folder or HTML file", "source", span=2)
        chooser = ttk.Frame(settings, style="Card.TFrame")
        chooser.grid(row=3, column=0, columnspan=2, sticky="w", pady=(5, 0))
        ttk.Button(chooser, text="Choose folder", command=self.choose_folder).pack(side="left", padx=(0, 6))
        ttk.Button(chooser, text="Choose HTML", command=self.choose_html).pack(side="left")
        self.field(settings, 4, "App name", "name", span=2)
        self.field(settings, 6, "Package ID", "package", span=2)
        self.field(settings, 8, "Version name", "version")
        self.field(settings, 8, "Version code (optional)", "code", col=1)

        ttk.Label(settings, text="Build type").grid(row=10, column=0, sticky="w", pady=(7, 2))
        export = ttk.Combobox(settings, values=(APK, PROJECT), state="readonly", textvariable=self.fields["kind"])
        export.grid(row=11, column=0, sticky="ew", padx=(0, 5))
        export.bind("<<ComboboxSelected>>", self.update_export)
        ttk.Button(settings, text="Advanced options", command=self.advanced_dialog
                   ).grid(row=11, column=1, sticky="e")
        self.output_label = ttk.Label(settings, text="APK output file")
        self.output_label.grid(row=12, column=0, sticky="w", pady=(7, 2))
        output_row = ttk.Frame(settings, style="Card.TFrame")
        output_row.grid(row=13, column=0, columnspan=2, sticky="ew")
        output_row.columnconfigure(0, weight=1)
        self.output_entry = ttk.Entry(output_row, textvariable=self.fields["output"])
        self.output_entry.grid(row=0, column=0, sticky="ew")
        self.output_browse = ttk.Button(output_row, text="Browse", command=self.choose_output)
        self.output_browse.grid(row=0, column=1, padx=(6, 0))

        action = ttk.Frame(form, style="Card.TFrame", padding=(18, 6, 18, 15))
        action.pack(fill="x")
        self.build_button = ttk.Button(action, text="Build APK", style="Accent.TButton", command=self.start_build)
        self.build_button.pack(side="left")
        self.progress = ttk.Progressbar(action, mode="indeterminate")

        diagnostics = tk.Frame(content, bg=CARD, highlightbackground=BORDER, highlightthickness=1)
        diagnostics.grid(row=0, column=1, sticky="nsew", padx=(9, 0))
        log_header = ttk.Frame(diagnostics, padding=(15, 11), style="Card.TFrame")
        log_header.pack(fill="x")
        ttk.Label(log_header, text="Build log", style="Heading.TLabel").pack(side="left")
        self.log_button = ttk.Button(log_header, text="Open log file", command=lambda: self.open_result(self.last_log))
        self.log_button.pack(side="right")
        self.log_button.state(["!disabled"] if self.last_log else ["disabled"])

        console = tk.Frame(diagnostics, bg=LOG_BG)
        console.pack(fill="both", expand=True, padx=13)
        self.log_text = tk.Text(console, bg=LOG_BG, fg=LOG_FG, selectbackground="#285997", wrap="word",
                                font=("Consolas" if sys.platform == "win32" else "monospace", 10),
                                padx=12, pady=12, width=40, height=8,
                                borderwidth=0, highlightthickness=0, state="disabled")
        self.log_text.tag_configure("error", foreground="#ffb4b6")
        self.log_text.tag_configure("success", foreground="#a2eabc")
        scroll = ttk.Scrollbar(console, orient="vertical", command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.log_text.pack(side="left", fill="both", expand=True)
        self.append_log("Build output and errors will appear here.\n")

        result = ttk.Frame(diagnostics, padding=(15, 10), style="Card.TFrame")
        result.pack(fill="x")
        result.columnconfigure(0, weight=1)
        ttk.Label(result, textvariable=self.status, font=("TkDefaultFont", 11, "bold")
                  ).grid(row=0, column=0, sticky="w")
        ttk.Label(result, textvariable=self.detail, style="Muted.TLabel", wraplength=310
                  ).grid(row=1, column=0, sticky="w", pady=(3, 0))
        self.output_button = ttk.Button(result, text="Open output", command=lambda: self.open_result(self.last_output))
        self.output_button.grid(row=0, column=1, rowspan=2, padx=(9, 0), sticky="e")
        self.output_button.state(["disabled"])

    def field(self, frame, row, label, key, col=0, span=1) -> None:
        padding = (0, 5) if col == 0 and span == 1 else 0
        ttk.Label(frame, text=label).grid(row=row, column=col, columnspan=span, sticky="w", pady=(7, 2))
        ttk.Entry(frame, textvariable=self.fields[key]).grid(
            row=row + 1, column=col, columnspan=span, sticky="ew", padx=padding
        )

    def use_source(self, name: str) -> None:
        path = Path(name)
        self.fields["source"].set(name)
        entry = path / "index.html" if path.is_dir() else path
        title = (extract_title_from_html(entry) if entry.is_file() else "") or path.stem
        self.fields["name"].set(title)
        self.fields["package"].set(default_package(title))
        self.advanced["entry"] = ""

    def choose_folder(self) -> None:
        selected = filedialog.askdirectory(parent=self.root, title="Choose the built website folder")
        if selected:
            self.use_source(selected)

    def choose_html(self) -> None:
        selected = filedialog.askopenfilename(parent=self.root, title="Choose an HTML file",
                                              filetypes=(("HTML files", "*.html *.htm"),))
        if selected:
            self.use_source(selected)

    def choose_output(self) -> None:
        current = Path(self.fields["output"].get())
        selected = filedialog.asksaveasfilename(
            parent=self.root, title="Choose the APK output file", defaultextension=".apk",
            initialdir=current.parent if current.parent.is_dir() else BASE_DIR, initialfile=current.name,
            filetypes=(("Android APK", "*.apk"),),
        )
        if selected:
            self.fields["output"].set(selected)

    def update_export(self, _event=None) -> None:
        project = self.fields["kind"].get() == PROJECT
        self.build_button.configure(text="Generate project" if project else "Build APK")
        if project:
            self.output_label.configure(text="Android Studio project location")
            self.output_entry.configure(textvariable=self.project_location, state="readonly")
            self.output_browse.state(["disabled"])
        else:
            self.output_label.configure(text="APK output file")
            self.output_entry.configure(textvariable=self.fields["output"], state="normal")
            self.output_browse.state(["!disabled"])

    def dialog(self, title: str) -> tuple[tk.Toplevel, ttk.Frame]:
        window = tk.Toplevel(self.root, bg=CARD)
        window.title(title)
        window.transient(self.root)
        window.grab_set()
        frame = ttk.Frame(window, padding=18, style="Card.TFrame")
        frame.pack(fill="both", expand=True)
        frame.columnconfigure(0, weight=1)
        window.minsize(520, 150)
        return window, frame

    def advanced_dialog(self) -> None:
        window, frame = self.dialog("Advanced options")
        staged = {key: tk.BooleanVar(value=value) if isinstance(value, bool) else tk.StringVar(value=value)
                  for key, value in self.advanced.items()}
        for row, (key, title) in enumerate((("entry", "Start page (relative to website folder)"),
                                             ("icon", "Launcher icon (PNG)"),
                                             ("orientation", "Screen orientation"),
                                             ("permissions", "Device permissions"))):
            ttk.Label(frame, text=title).grid(row=row * 2, column=0, columnspan=2, sticky="w", pady=(6, 2))
            if key in ("orientation", "permissions"):
                values = ("auto", "portrait", "landscape") if key == "orientation" else (
                    "auto", "none", "camera", "microphone", "location", "camera,microphone,location"
                )
                widget = ttk.Combobox(frame, textvariable=staged[key], values=values,
                                       state="readonly" if key == "orientation" else "normal")
            else:
                widget = ttk.Entry(frame, textvariable=staged[key])
            widget.grid(row=row * 2 + 1, column=0, sticky="ew", pady=(0, 5))
        def select_icon():
            selected = filedialog.askopenfilename(parent=window, title="Choose a square PNG",
                                                  filetypes=(("PNG image", "*.png"),))
            if selected:
                staged["icon"].set(selected)
        ttk.Button(frame, text="Browse", command=select_icon).grid(row=3, column=1, padx=(6, 0))
        ttk.Label(frame, text="Use auto, none, or a comma-separated list.", style="Muted.TLabel"
                  ).grid(row=8, column=0, sticky="w", pady=(0, 7))
        ttk.Checkbutton(frame, text="Build without Internet permission", variable=staged["offline"]
                        ).grid(row=9, column=0, sticky="w")
        ttk.Checkbutton(frame, text="Enable single-page app routing", variable=staged["spa"]
                        ).grid(row=10, column=0, sticky="w", pady=(4, 10))
        ttk.Checkbutton(frame, text="Use less memory when building", variable=staged["low-memory"]
                        ).grid(row=11, column=0, sticky="w", pady=(0, 10))
        def apply():
            self.advanced.update({key: value.get() for key, value in staged.items()})
            window.destroy()
        ttk.Button(frame, text="Apply", style="Accent.TButton", command=apply
                   ).grid(row=12, column=0, columnspan=2, sticky="e")

    def refresh_tools(self):
        tools = detect_tools(self.preferences)
        if self.installing:
            self.tool_status.set("Installing Android tools")
            self.tool_badge.configure(bg="#20334e", fg="#dce8f7")
        elif tools.ready:
            self.tool_status.set("Android tools ready")
            self.tool_badge.configure(bg="#123d36", fg="#8cf0c6")
        else:
            self.tool_status.set("Android tools need setup")
            self.tool_badge.configure(bg="#493528", fg="#ffd7a1")
        return tools

    def offer_setup(self) -> None:
        if not self.running and not self.installing and self.root.grab_current() is None:
            if not self.refresh_tools().ready:
                self.status.set("Android tools need setup")
                self.detail.set("Open Build tools to download the tools or select an existing installation.")
                self.tools_dialog()

    def tools_dialog(self) -> None:
        if self.installing:
            self.detail.set("Follow setup progress in the build log.")
            return
        window, frame = self.dialog("Set up Android build tools")
        tools = self.refresh_tools()
        ttk.Label(frame, text="Android build tool setup",
                  style="Heading.TLabel").grid(row=0, column=0, columnspan=2, sticky="w")
        ttk.Label(frame, text=f"SDK Platform {COMPILE_SDK} and Build Tools {BUILD_TOOLS} are required.",
                  style="Muted.TLabel").grid(row=1, column=0, columnspan=2, sticky="w", pady=(3, 0))
        fields = {}
        managed_root = self.preferences.get("managed_root") or str(DEFAULT_MANAGED_ROOT)

        def path_field(key, label, value, hint, row):
            field = tk.StringVar(value=value)
            fields[key] = field
            ttk.Label(frame, text=label).grid(row=row, column=0, sticky="w", pady=(10, 2))
            ttk.Entry(frame, textvariable=field).grid(row=row + 1, column=0, sticky="ew")

            def browse():
                path = filedialog.askdirectory(parent=window, title=label)
                if path:
                    field.set(path)

            ttk.Button(frame, text="Browse", command=browse).grid(row=row + 1, column=1, padx=(6, 0))
            ttk.Label(frame, text=hint, style="Muted.TLabel", wraplength=475
                      ).grid(row=row + 2, column=0, sticky="w", pady=(3, 0))

        root = Path(managed_root).expanduser()
        discovered_java, discovered_sdk = find_java(root), find_sdk(root)
        java_hint = f"Detected {discovered_java.name}." if discovered_java else "JDK will be installed if needed."
        sdk_hint = "An Android SDK is available." if discovered_sdk else "Android SDK needs setup."
        if self.preferences.get("java") and tools.java is None:
            java_hint = "The selected folder does not contain a compatible JDK."
        if self.preferences.get("sdk") and tools.sdk is None:
            sdk_hint = "The selected SDK is missing the required platform or build tools."
        path_field("java", "Existing JDK folder", self.preferences.get("java", ""), java_hint, 2)
        path_field("sdk", "Existing Android SDK folder", self.preferences.get("sdk", ""), sdk_hint, 5)
        path_field("managed_root", "Install missing tools here", managed_root,
                   "The first setup downloads the tools. Later builds reuse them.", 8)

        def apply(install):
            new = {key: value.get().strip() for key, value in fields.items()}
            new["managed_root"] = str(Path(new["managed_root"] or DEFAULT_MANAGED_ROOT).expanduser().resolve())
            if install:
                available = detect_tools(new)
                if available.ready:
                    self.save_tool_settings(new, window)
                    return
                if available.sdk is None and not accepted.get():
                    messagebox.showinfo("Android SDK license", "Review and accept the Android SDK license to continue.",
                                        parent=window)
                    return
                if not self.save_tool_settings(new, window):
                    return
                self.start_setup(Path(new["managed_root"]), available)
            else:
                self.save_tool_settings(new, window)

        accepted = tk.BooleanVar(value=False)
        ttk.Button(frame, text="Read Android SDK license", command=lambda: webbrowser.open(ANDROID_LICENSE_URL)
                   ).grid(row=11, column=0, sticky="w", pady=(9, 1))
        ttk.Checkbutton(frame, text="I accept the Android SDK license for these downloads.", variable=accepted
                        ).grid(row=12, column=0, columnspan=2, sticky="w")
        actions = ttk.Frame(frame)
        actions.grid(row=13, column=0, columnspan=2, sticky="ew", pady=(13, 0))
        ttk.Button(actions, text="Close", command=window.destroy).pack(side="left")
        ttk.Button(actions, text="Use these paths", command=lambda: apply(False)).pack(side="right")
        install = ttk.Button(actions, text="Download missing tools", style="Accent.TButton", command=lambda: apply(True))
        install.pack(side="right", padx=(0, 7))
        if host_key() not in SDK_ARCHIVES or self.running:
            install.state(["disabled"])
        if tools.ready:
            ttk.Label(frame, text="Java and the Android SDK are ready.", style="Muted.TLabel"
                      ).grid(row=14, column=0, sticky="w", pady=(7, 0))
        elif host_key() not in SDK_ARCHIVES:
            ttk.Label(frame, text="Select existing build tools on this system.", style="Muted.TLabel"
                      ).grid(row=14, column=0, sticky="w", pady=(7, 0))

    def save_tool_settings(self, settings, window) -> bool:
        try:
            save_preferences(settings)
        except OSError as error:
            messagebox.showerror("Could not save build tools", str(error), parent=window)
            return False
        self.preferences = settings
        if self.refresh_tools().ready:
            self.status.set("Android tools ready")
            self.detail.set("Choose your website and build an APK.")
        window.destroy()
        return True

    def start_setup(self, destination, tools) -> None:
        if self.running or self.installing:
            return
        self.installing = True
        self.refresh_tools()
        self.status.set("Setting up Android tools")
        self.detail.set("Follow setup progress in the build log.")
        self.show_work_in_progress()
        Thread(target=run_setup, args=(destination, tools, self.messages, self.license_answers), daemon=True).start()

    def review_package_license(self, terms: str) -> None:
        window, frame = self.dialog("Review Android SDK package license")
        window.geometry("690x520")
        frame.rowconfigure(0, weight=1)
        agreement = tk.Text(frame, wrap="word", font=("TkDefaultFont", 10))
        agreement.insert("1.0", terms)
        agreement.configure(state="disabled")
        agreement.grid(row=0, column=0, sticky="nsew")
        scroll = ttk.Scrollbar(frame, command=agreement.yview)
        scroll.grid(row=0, column=1, sticky="ns")
        agreement.configure(yscrollcommand=scroll.set)

        def reply(accepted):
            self.license_answers.put(accepted)
            window.destroy()

        window.protocol("WM_DELETE_WINDOW", lambda: reply(False))
        actions = ttk.Frame(frame)
        actions.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(12, 0))
        ttk.Button(actions, text="Decline", command=lambda: reply(False)).pack(side="left")
        ttk.Button(actions, text="Accept and continue", style="Accent.TButton", command=lambda: reply(True)
                   ).pack(side="right")

    def finish_setup(self, destination, tools, log_file, error) -> None:
        self.installing = False
        self.end_work_in_progress(log_file)
        if tools is not None:
            # A successful managed installation replaces any invalid manual override.
            self.preferences.update(managed_root=str(destination), java=str(tools.java), sdk=str(tools.sdk))
            try:
                save_preferences(self.preferences)
            except OSError as exc:
                self.append_log(f"[ERROR] Tools installed, but preferences could not be saved: {exc}\n")
            self.status.set("Android tools ready")
            self.detail.set("Choose your website and build an APK.")
        else:
            self.status.set("Tool setup did not finish")
            self.detail.set(error or "Review the setup log and retry from Build tools.")
        self.refresh_tools()

    def build_arguments(self) -> tuple[list[str], dict, Path, bool]:
        fields = {key: value.get().strip() for key, value in self.fields.items()}
        if not fields["source"]:
            raise ValueError("Choose a website folder or HTML file.")
        if not all(fields[key] for key in ("name", "package", "version")):
            raise ValueError("Enter an app name, package ID, and version name.")
        args = ["--input", fields["source"], "--name", fields["name"], "--package", fields["package"],
                "--version-name", fields["version"]]
        if fields["code"]:
            args.extend(("--version-code", fields["code"]))
        for key in ("entry", "icon", "orientation", "permissions"):
            if self.advanced[key]:
                args.extend(("--" + key, self.advanced[key]))
        for key in ("offline", "spa", "low-memory"):
            if self.advanced[key]:
                args.append("--" + key)

        env = os.environ.copy()
        if fields["kind"] == PROJECT:
            return [*args, "--project-only"], env, BUILD_DIR, True
        if not fields["output"]:
            raise ValueError("Choose an output path for the APK.")
        output = Path(fields["output"]).expanduser()
        if not output.is_absolute():
            output = BASE_DIR / output
        tools = self.refresh_tools()
        return [*args, "--output", str(output)], tools.environment(), output, False

    def start_build(self) -> None:
        if self.running or self.installing:
            return
        if self.fields["kind"].get() == APK and not self.refresh_tools().ready:
            self.tools_dialog()
            return
        try:
            args, env, self.pending_output, self.project_only = self.build_arguments()
        except (OSError, ValueError) as error:
            self.status.set("Check build setup")
            self.detail.set(str(error))
            self.append_log(f"[ERROR] {error}\n")
            return
        self.running = True
        self.last_output = None
        self.output_button.state(["disabled"])
        self.status.set("Building")
        self.detail.set("Follow progress in the build log.")
        self.show_work_in_progress()
        Thread(target=run_build, args=(args, env, self.messages), daemon=True).start()

    def show_work_in_progress(self) -> None:
        self.build_button.state(["disabled"])
        self.log_button.state(["disabled"])
        self.log_text.configure(state="normal")
        self.log_text.delete("1.0", "end")
        self.log_text.configure(state="disabled")
        self.progress.pack(side="left", fill="x", expand=True, padx=(12, 0))
        self.progress.start(14)

    def end_work_in_progress(self, log_file) -> None:
        self.progress.stop()
        self.progress.pack_forget()
        self.build_button.state(["!disabled"])
        if log_file is not None:
            self.last_log = log_file
        self.log_button.state(["!disabled"] if self.last_log else ["disabled"])

    def append_log(self, line: str) -> None:
        tag = ()
        if "BUILD FAILED" in line or "[ERROR]" in line or line.startswith(("Could not", "error:")):
            tag = ("error",)
        elif "BUILD SUCCESSFUL" in line or "APK ->" in line:
            tag = ("success",)
        follow = self.log_text.yview()[1] > 0.98
        self.log_text.configure(state="normal")
        self.log_text.insert("end", line, tag)
        if int(self.log_text.index("end-1c").split(".")[0]) > 4000:
            self.log_text.delete("1.0", "501.0")
        self.log_text.configure(state="disabled")
        if follow:
            self.log_text.see("end")

    def poll_messages(self) -> None:
        for _ in range(150):
            try:
                kind, value = self.messages.get_nowait()
            except Empty:
                break
            if kind == "line":
                self.append_log(value)
            elif kind == "done":
                self.finish_build(*value)
            elif kind == "license":
                self.review_package_license(value)
            elif kind == "setup_done":
                self.finish_setup(*value)
        self.root.after(80, self.poll_messages)

    def finish_build(self, code: int, log_file: Path | None) -> None:
        self.running = False
        self.end_work_in_progress(log_file)
        output = self.pending_output
        if code == 0 and output and output.exists():
            self.status.set("Project generated" if self.project_only else "APK built successfully")
            self.detail.set(str(output))
            self.last_output = output if self.project_only else output.parent
            self.output_button.state(["!disabled"])
        else:
            self.status.set("Build failed")
            self.detail.set("Review the build log for the error and its context.")

    def open_result(self, path: Path | None) -> None:
        if path is None:
            return
        try:
            open_path(path)
        except OSError as error:
            messagebox.showerror("Could not open file or folder", str(error), parent=self.root)

    def close(self) -> None:
        if self.running or self.installing:
            messagebox.showinfo("Work in progress", "Keep this window open until the build or setup finishes.",
                                parent=self.root)
        else:
            self.root.destroy()


def main() -> None:
    try:
        root = tk.Tk()
    except tk.TclError as error:
        startup_error(f"Could not open the desktop window: {error}")
    BuilderWindow(root)
    root.mainloop()


if __name__ == "__main__":
    main()
