"""Desktop front end for the HTML to APK converter."""

from collections import deque
from datetime import datetime
import json
import os
from pathlib import Path
import re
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
    BASE_DIR, BUILD_DIR, BUILD_TOOLS, BUILDER_VERSION, COMPILE_SDK, INPUT_DIR, LOG_DIR, OUTPUT_DIR,
    default_package, extract_title_from_html,
)
from desktop_art import icon
from desktop_theme import PALETTES, apply_build_gradient, apply_styles, choose_fonts
from toolchain import (
    ANDROID_LICENSE_URL, DEFAULT_MANAGED_ROOT, SDK_ARCHIVES, SetupDeclined,
    detect_tools, find_java, find_sdk, host_key, install_missing_tools,
)


TITLE = "HTML to APK Builder"
PREFS = Path(os.environ.get("LOCALAPPDATA") or Path.home() / ".config") / "HtmlToApkBuilder" / "desktop.json"
PORTFOLIO_URL = "https://a-santhosh-hub.github.io/in/"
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


LOG_NAME = re.compile(r"desktop_(?P<setup>setup_)?(?P<date>\d{8})_(?P<time>\d{6})_\d{6}\.log$")


def log_preview(path: Path, limit: int = 256 * 1024) -> str:
    with path.open("rb") as stream:
        size = stream.seek(0, os.SEEK_END)
        stream.seek(max(0, size - limit))
        data = stream.read(limit)
    content = data.decode("utf-8", errors="replace").replace("\r\n", "\n").replace("\r", "\n")
    return ("[Showing the end of this log. Open the file for the full output.]\n\n" + content.partition("\n")[2]
            if size > limit else content)


def history_result(content: str) -> str:
    match = re.findall(r"^Desktop result: (.+)$", content, re.M)
    if match:
        return match[-1].strip()
    if any(marker in content for marker in ("[ERROR]", "BUILD FAILED", "error:")):
        return "Failed"
    if "Android build tools are ready." in content:
        return "Tools ready"
    if "APK ->" in content:
        return "APK built"
    if "Open in Android Studio:" in content:
        return "Project generated"
    return "Incomplete"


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
                log.write("Desktop result: Tools ready\n")
            except (OSError, ValueError, SetupDeclined) as error:
                message = str(error)
                report(f"[ERROR] {message}\n")
                log.write("Desktop result: " + ("Cancelled" if isinstance(error, SetupDeclined) else "Failed") + "\n")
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
                outcome = "Failed" if result else "Project generated" if "--project-only" in arguments else "APK built"
                log.write(f"Desktop result: {outcome}\n")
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
        self.theme = self.preferences.get("theme", "dark")
        if self.theme not in PALETTES:
            self.theme = "dark"
        self.families = choose_fonts(root)
        self.colors = apply_styles(root, self.theme, self.families)
        self.preview_path = None
        self.live_log = deque(maxlen=4000)
        self.history_paths = {}
        self.page = "Project"
        self.icon_widgets = []
        self.icon_cache = {}
        self.hero_photo = None
        self.section_captions = []
        self.gradient_update = None
        self.messages = Queue()
        self.running = False
        self.installing = False
        self.license_answers = Queue()
        self.tool_status = tk.StringVar()
        self.source_hint = tk.StringVar()
        self.log_title = tk.StringVar(value="Live output")
        self.log_hint = tk.StringVar(value="Gradle and setup messages appear here.")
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
                         "offline": False, "spa": False, "low-memory": self.preferences.get("low_memory", "on") == "on"}
        self.status = tk.StringVar(value="Ready to build")
        self.detail = tk.StringVar(value="Choose a website folder or a single HTML file.")
        self.root.title(TITLE)
        self.root.minsize(980, 675)
        self.root.geometry("1200x780")
        self.root.configure(bg=self.colors["canvas"])
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.create_layout()
        self.use_source(str(INPUT_DIR))
        self.refresh_tools()
        self.fields["source"].trace_add("write", self.update_source_hint)
        self.root.bind("<Control-Return>", self.launch_project)
        self.root.after(400, self.offer_setup)
        self.root.after(80, self.poll_messages)

    def create_layout(self) -> None:
        self.root.columnconfigure(1, weight=1)
        self.root.rowconfigure(0, weight=1)
        rail = ttk.Frame(self.root, style="Rail.TFrame", padding=(0, 20, 0, 14), width=193)
        rail.grid(row=0, column=0, sticky="ns")
        rail.grid_propagate(False)
        rail.columnconfigure(0, weight=1)
        rail.rowconfigure(5, weight=1)
        brand = ttk.Frame(rail, style="Rail.TFrame")
        brand.grid(row=0, column=0, sticky="ew", padx=14, pady=(5, 25))
        self.mark = tk.Canvas(brand, width=41, height=41, highlightthickness=0, takefocus=False)
        self.mark.pack(side="left", padx=(0, 8))
        names = ttk.Frame(brand, style="Rail.TFrame")
        names.pack(side="left")
        ttk.Button(names, text="SanStudio", style="Brand.Portfolio.TButton", cursor="hand2",
                   command=self.open_portfolio).pack(anchor="w")
        ttk.Label(names, text="APK Builder", style="RailText.TLabel").pack(anchor="w")
        self.nav = {}
        for row, (page, symbol) in enumerate((
            ("Project", "folder"), ("Build tools", "tools"),
            ("Build history", "clock"), ("Settings", "settings"),
        ), 1):
            button = ttk.Button(rail, text=page, style="Nav.TButton", command=lambda name=page: self.show_page(name))
            self.with_icon(button, symbol, "ink", 20)
            button.grid(row=row, column=0, sticky="ew", padx=12, pady=(0, 5))
            self.nav[page] = button

        self.wave = tk.Canvas(rail, width=1, height=1, highlightthickness=0, takefocus=False)
        self.wave.grid(row=5, column=0, sticky="nsew")
        self.wave.bind("<Configure>", self.draw_wave)
        switch = ttk.Frame(rail, style="Segment.TFrame", padding=3)
        switch.grid(row=6, column=0, sticky="ew", padx=13, pady=(8, 10))
        self.theme_buttons = {}
        for mode, glyph in (("light", "sun"), ("dark", "moon")):
            button = ttk.Button(switch, text=mode.capitalize(), command=lambda choice=mode: self.set_theme(choice))
            self.with_icon(button, glyph, "ink", 14)
            button.pack(side="left", expand=True, fill="x")
            self.theme_buttons[mode] = button
        ttk.Separator(rail).grid(row=7, column=0, sticky="ew", padx=13, pady=(0, 10))
        ttk.Label(rail, text=f"Version {BUILDER_VERSION}", style="RailText.TLabel").grid(row=8, column=0, sticky="w", padx=14)
        attribution = ttk.Frame(rail, style="Rail.TFrame")
        attribution.grid(row=9, column=0, sticky="w", padx=14, pady=(3, 0))
        ttk.Label(attribution, text="Developed By ", style="RailText.TLabel").pack(side="left")
        ttk.Button(attribution, text="SanStudio", style="Portfolio.TButton", cursor="hand2",
                   command=self.open_portfolio).pack(side="left")

        shell = ttk.Frame(self.root, style="Outer.TFrame", padding=(21, 13, 20, 18))
        shell.grid(row=0, column=1, sticky="nsew")
        shell.columnconfigure(0, weight=5, minsize=365)
        shell.columnconfigure(1, weight=5, minsize=320)
        shell.rowconfigure(1, weight=1)
        header = ttk.Frame(shell, style="Outer.TFrame")
        header.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 11))
        header.columnconfigure(1, weight=1)
        headline = ttk.Frame(header, style="Outer.TFrame")
        headline.grid(row=0, column=0, sticky="w", pady=(9, 10))
        title = ttk.Frame(headline, style="Outer.TFrame")
        title.pack(anchor="w")
        self.page_title = ttk.Label(title, style="Title.TLabel")
        self.page_title.pack(side="left")
        self.title_accent = ttk.Label(title, style="AccentTitle.TLabel")
        self.title_accent.pack(side="left")
        self.page_subtitle = ttk.Label(headline, style="Subtitle.TLabel")
        self.page_subtitle.pack(anchor="w", pady=(1, 0))
        self.hero_widget = ttk.Label(header, style="Subtitle.TLabel", takefocus=False)
        try:
            original = tk.PhotoImage(master=self.root, file=str(BASE_DIR / "desktop_assets" / "android-hero.png"))
        except tk.TclError:
            pass
        else:
            top, bottom = original.height() // 6, original.height() * 8 // 9
            factor = max(1, round((bottom - top) / 140))
            self.hero_photo = tk.PhotoImage(master=self.root)
            self.hero_photo.tk.call(str(self.hero_photo), "copy", str(original), "-from",
                                    0, top, original.width(), bottom, "-subsample", factor, factor)
            self.hero_widget.configure(image=self.hero_photo)
        self.tool_badge = ttk.Label(header, textvariable=self.tool_status, style="Ready.Badge.TLabel")
        self.with_icon(self.tool_badge, "check", "success", 16)
        self.tool_badge.grid(row=0, column=2, sticky="e", padx=(8, 0))
        self.header = header
        self.header.bind("<Configure>", self.update_hero)
        self.root.bind("<Configure>", self.update_hero, add="+")
        stack = ttk.Frame(shell)
        stack.grid(row=1, column=0, sticky="nsew", padx=(0, 11))
        stack.rowconfigure(0, weight=1)
        stack.columnconfigure(0, weight=1)
        self.pages = {}
        for name in self.nav:
            frame = ttk.Frame(stack, style="Glass.TFrame", padding=(16, 13))
            frame.grid(row=0, column=0, sticky="nsew")
            self.pages[name] = frame
        self.create_project_view(self.pages["Project"])
        self.create_tools_view(self.pages["Build tools"])
        self.create_history_view(self.pages["Build history"])
        self.create_settings_view(self.pages["Settings"])
        self.create_output_view(shell)
        self.show_page("Project")
        self.apply_theme()

    def create_project_view(self, frame) -> None:
        frame.columnconfigure((0, 1), weight=1, uniform="form")
        frame.rowconfigure(17, weight=1)
        self.section_heading(frame, 0, "link", "Website", "Folders include linked scripts, styles, and images.")
        source_row = ttk.Frame(frame)
        source_row.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(6, 0))
        source_row.columnconfigure(0, weight=1)
        self.icon_entry(source_row, self.fields["source"], "folder", 0, 0)
        self.with_icon(ttk.Button(source_row, command=self.choose_folder, text="Browse"), "folder", "ink", 17
                       ).grid(row=0, column=1, padx=(5, 0), sticky="ns")
        ttk.Label(frame, textvariable=self.source_hint, style="Muted.TLabel", wraplength=350
                  ).grid(row=2, column=0, columnspan=2, sticky="w", pady=(3, 0))
        chooser = ttk.Frame(frame)
        chooser.grid(row=3, column=0, columnspan=2, sticky="w", pady=(5, 0))
        self.with_icon(ttk.Button(chooser, text="Choose folder", style="Accent.TButton",
                                  command=self.choose_folder), "folder", "on_accent", 18
                       ).pack(side="left", padx=(0, 8))
        self.with_icon(ttk.Button(chooser, text="Choose HTML", command=self.choose_html), "code", "ink", 18
                       ).pack(side="left")
        ttk.Separator(frame).grid(row=4, column=0, columnspan=2, sticky="ew", pady=8)
        self.section_heading(frame, 5, "layers", "App identity", "Set the app name and package used by Android.")
        self.field(frame, 6, "App name", "name", col=0, glyph="rocket")
        self.field(frame, 6, "Package ID", "package", col=1, glyph="package")
        self.field(frame, 8, "Version name", "version", col=0, glyph="file")
        self.field(frame, 8, "Version code (optional)", "code", col=1, glyph="code")
        ttk.Separator(frame).grid(row=10, column=0, columnspan=2, sticky="ew", pady=8)
        self.section_heading(frame, 11, "package", "Export", "Choose an APK or an Android Studio project.")
        ttk.Label(frame, text="Build type").grid(row=12, column=0, sticky="w", pady=(5, 2))
        export = ttk.Combobox(frame, values=(APK, PROJECT), state="readonly", textvariable=self.fields["kind"])
        export.grid(row=13, column=0, sticky="ew", padx=(0, 6))
        export.bind("<<ComboboxSelected>>", self.update_export)
        self.with_icon(ttk.Button(frame, text="Advanced options", command=self.advanced_dialog),
                       "settings", "ink", 17).grid(row=13, column=1, sticky="e")
        self.output_label = ttk.Label(frame, text="APK output file")
        self.output_label.grid(row=14, column=0, columnspan=2, sticky="w", pady=(6, 2))
        destination = ttk.Frame(frame)
        destination.grid(row=15, column=0, columnspan=2, sticky="ew")
        destination.columnconfigure(0, weight=1)
        self.output_entry = self.icon_entry(destination, self.fields["output"], "file", 0, 0)
        self.output_browse = self.with_icon(ttk.Button(destination, text="Browse", command=self.choose_output),
                                            "folder", "ink", 17)
        self.output_browse.grid(row=0, column=1, padx=(6, 0))
        self.build_button = self.with_icon(ttk.Button(frame, text="Build APK", style="Accent.TButton",
                                                      command=self.start_build), "rocket", "on_accent", 20)
        self.build_button.grid(row=18, column=0, sticky="ew", padx=(0, 6), pady=(8, 0))
        self.build_button.bind("<Configure>", self.queue_build_gradient)
        ttk.Label(frame, text="Ctrl+Enter to build", style="Muted.TLabel"
                  ).grid(row=18, column=1, sticky="e", pady=(8, 0))

    def section_heading(self, frame, row, symbol, title, description) -> None:
        heading = ttk.Frame(frame)
        heading.grid(row=row, column=0, columnspan=2, sticky="w")
        self.with_icon(ttk.Label(heading), symbol, "link", 25).pack(side="left", padx=(0, 9))
        copy = ttk.Frame(heading)
        copy.pack(side="left")
        ttk.Label(copy, text=title, style="Heading.TLabel").pack(anchor="w")
        caption = ttk.Label(copy, text=description, style="SectionHint.TLabel")
        caption.pack(anchor="w")
        self.section_captions.append(caption)

    def with_icon(self, widget, name, tone="ink", size=18):
        self.icon_widgets.append((widget, name, tone, size))
        widget.configure(compound="left")
        return widget

    def icon_entry(self, frame, value, symbol, row, col, *, padx=0):
        holder = ttk.Frame(frame)
        holder.grid(row=row, column=col, sticky="ew", padx=padx)
        entry = ttk.Entry(holder, textvariable=value, style="Icon.TEntry")
        entry.pack(fill="x")
        glyph = self.with_icon(tk.Label(holder, borderwidth=0, cursor="xterm"), symbol, "muted", 18)
        glyph.place(x=9, rely=0.5, anchor="w")
        glyph.bind("<Button-1>", lambda _event: entry.focus_set())
        return entry

    def create_output_view(self, shell) -> None:
        panel = ttk.Frame(shell, style="Glass.TFrame", padding=(14, 12, 14, 13))
        panel.grid(row=1, column=1, sticky="nsew")
        panel.columnconfigure(0, weight=1)
        panel.rowconfigure(1, weight=1)
        heading = ttk.Frame(panel)
        heading.grid(row=0, column=0, sticky="ew", pady=(0, 11))
        self.with_icon(ttk.Label(heading), "terminal", "link", 26).pack(side="left", padx=(0, 7))
        ttk.Label(heading, text="Build output", style="Heading.TLabel").pack(side="left")
        self.copy_button = self.with_icon(ttk.Button(heading, text="Copy", command=self.copy_log), "copy", "ink", 16)
        self.copy_button.pack(side="right")
        self.log_button = self.with_icon(ttk.Button(heading, text="Open log file", command=self.open_visible_log),
                                         "file", "ink", 16)
        self.log_button.pack(side="right", padx=(5, 6))
        self.log_button.state(["!disabled"] if self.last_log else ["disabled"])

        well = ttk.Frame(panel, style="Inset.TFrame", padding=(7, 5, 7, 7))
        well.grid(row=1, column=0, sticky="nsew")
        toolbar = ttk.Frame(well, style="Inset.TFrame", padding=(4, 1, 4, 4))
        toolbar.pack(fill="x")
        self.with_icon(ttk.Label(toolbar, textvariable=self.log_title, style="OutputStatus.TLabel"),
                       "terminal", "success", 16).pack(side="left")
        self.live_button = ttk.Button(toolbar, text="Return to live", command=self.show_live_log)
        console = ttk.Frame(well, style="Console.TFrame", padding=(4, 3, 4, 4))
        console.pack(fill="both", expand=True)
        self.log_text = tk.Text(console, wrap="word", font=(self.families[2], 10), padx=9, pady=9,
                                width=28, height=8, borderwidth=0, highlightthickness=1, state="disabled")
        scroll = ttk.Scrollbar(console, orient="vertical", style="Vertical.TScrollbar", command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.log_text.pack(side="left", fill="both", expand=True)
        ttk.Label(panel, textvariable=self.log_hint, style="Muted.TLabel", wraplength=285
                  ).grid(row=2, column=0, sticky="w", pady=(8, 10))

        result = ttk.Frame(panel, padding=(10, 8), style="Inset.TFrame")
        result.grid(row=3, column=0, sticky="ew")
        result.columnconfigure(1, weight=1)
        self.with_icon(ttk.Label(result, style="OutputStatus.TLabel"), "package", "success", 25
                       ).grid(row=0, column=0, rowspan=2, sticky="w", padx=(0, 8))
        ttk.Label(result, textvariable=self.status, style="OutputStatus.TLabel").grid(row=0, column=1, sticky="w")
        ttk.Label(result, textvariable=self.detail, style="OutputDetail.TLabel", wraplength=230
                  ).grid(row=1, column=1, sticky="w", pady=(2, 0))
        self.output_button = self.with_icon(ttk.Button(result, text="Open output",
                                                       command=lambda: self.open_result(self.last_output)),
                                             "external", "ink", 17)
        self.output_button.grid(row=0, column=2, rowspan=2, padx=(6, 0), sticky="e")
        self.output_button.state(["disabled"])
        self.progress = ttk.Progressbar(result, mode="indeterminate")
        self.append_log("Waiting for a build or tool setup.\n")

    def create_settings_view(self, frame) -> None:
        frame.columnconfigure(0, weight=1)
        ttk.Label(frame, text="Appearance", style="Heading.TLabel").grid(row=0, column=0, sticky="w")
        choices = ttk.Frame(frame)
        choices.grid(row=1, column=0, sticky="w", pady=(7, 14))
        for theme, glyph in (("light", "sun"), ("dark", "moon")):
            self.with_icon(ttk.Button(choices, text=theme.capitalize(),
                                     command=lambda selected=theme: self.set_theme(selected)),
                           glyph, "ink", 16).pack(side="left", padx=(0, 7))
        ttk.Separator(frame).grid(row=2, column=0, sticky="ew", pady=(2, 10))
        ttk.Label(frame, text="Build defaults", style="Heading.TLabel").grid(row=3, column=0, sticky="w")
        self.default_memory = tk.BooleanVar(value=self.advanced["low-memory"])
        ttk.Checkbutton(frame, text="Use low-memory builds by default", variable=self.default_memory,
                        command=self.save_memory_setting).grid(row=4, column=0, sticky="w", pady=(8, 4))
        ttk.Label(frame, text="Uses a 1 GiB Gradle heap and one worker.", style="Muted.TLabel"
                  ).grid(row=5, column=0, sticky="w")

    def save_memory_setting(self) -> None:
        self.advanced["low-memory"] = enabled = self.default_memory.get()
        self.preferences["low_memory"] = "on" if enabled else "off"
        self.persist_preferences()

    def open_portfolio(self) -> None:
        webbrowser.open(PORTFOLIO_URL)

    def create_history_view(self, frame) -> None:
        frame.columnconfigure(0, weight=1)
        frame.rowconfigure(1, weight=1)
        ttk.Label(frame, text="Recent runs", style="Heading.TLabel").grid(row=0, column=0, sticky="w", pady=(0, 8))
        table = ttk.Frame(frame)
        table.grid(row=1, column=0, sticky="nsew")
        table.rowconfigure(0, weight=1)
        table.columnconfigure(0, weight=1)
        self.history = ttk.Treeview(table, columns=("time", "type", "result"), show="headings", selectmode="browse")
        for column, label, width in (("time", "Started", 139), ("type", "Run", 91), ("result", "Result", 112)):
            self.history.heading(column, text=label, anchor="w")
            self.history.column(column, width=width, minwidth=66, stretch=True)
        self.history.grid(row=0, column=0, sticky="nsew")
        scroll = ttk.Scrollbar(table, style="Vertical.TScrollbar", command=self.history.yview)
        scroll.grid(row=0, column=1, sticky="ns")
        self.history.configure(yscrollcommand=scroll.set)
        self.history.bind("<<TreeviewSelect>>", self.preview_history)
        self.history_info = tk.StringVar()
        ttk.Label(frame, textvariable=self.history_info, style="Muted.TLabel", wraplength=335
                  ).grid(row=2, column=0, sticky="w", pady=(7, 6))
        actions = ttk.Frame(frame)
        actions.grid(row=3, column=0, sticky="ew")
        ttk.Button(actions, text="Refresh", command=self.refresh_history).pack(side="left")
        self.history_folder_button = ttk.Button(actions, text="Open logs folder",
                                                command=lambda: self.open_result(LOG_DIR))
        self.history_folder_button.pack(side="right")

    def show_page(self, name: str) -> None:
        previous = self.page
        self.page = name
        titles = {
            "Project": ("Build an ", "Package a website folder or HTML file into an APK."),
            "Build tools": ("Android build tools", "Install or select the SDK and JDK used by the converter."),
            "Build history": ("Build history", "Review APK builds, project exports, and SDK setup runs."),
            "Settings": ("Settings", "Choose how the workspace looks and builds."),
        }
        title, subtitle = titles[name]
        self.page_title.configure(text=title)
        self.title_accent.configure(text="Android App" if name == "Project" else "")
        self.page_subtitle.configure(text=subtitle)
        self.update_hero()
        for page, frame in self.pages.items():
            if page == name:
                frame.grid()
            else:
                frame.grid_remove()
            self.nav[page].configure(style="Selected.Nav.TButton" if page == name else "Nav.TButton")
        if name == "Build history":
            self.refresh_history()
        elif previous == "Build history" and self.preview_path is not None:
            self.show_live_log()
        if name == "Project":
            self.queue_build_gradient()

    def update_hero(self, event=None) -> None:
        if event is not None and event.widget not in (self.root, self.header):
            return
        compact = 1 < self.root.winfo_height() < 740
        visible = (not compact and self.hero_photo is not None and self.page == "Project"
                   and self.header.winfo_width() >= 890)
        if visible:
            if not self.hero_widget.winfo_manager():
                self.hero_widget.grid(row=0, column=1, pady=(0, 2))
        elif self.hero_widget.winfo_manager():
            self.hero_widget.grid_remove()
        for caption in self.section_captions:
            if compact and caption.winfo_manager():
                caption.pack_forget()
            elif not compact and not caption.winfo_manager():
                caption.pack(anchor="w")

    def draw_wave(self, _event=None) -> None:
        wave = self.wave
        wave.delete("all")
        wave.configure(bg=self.colors["rail"])
        width, height = wave.winfo_width(), wave.winfo_height()
        if width < 20 or height < 80:
            return
        for index, color in enumerate(self.colors["wave"]):
            y = height * 0.75 - index * 6
            wave.create_polygon(-36, y - 16, width * 0.18, y + 15, width / 2, y - 5,
                                width * 0.78, y - 62, width + 23, y - 86, width + 23, y - 53,
                                width * 0.76, y - 25, width * 0.42, y + 28,
                                width * 0.13, y + 41, -36, y + 22,
                                smooth=True, splinesteps=22, fill=color, outline="")

    def apply_theme(self) -> None:
        c = self.colors = apply_styles(self.root, self.theme, self.families)
        self.root.configure(bg=c["canvas"])
        self.mark.configure(background=c["rail"])
        self.mark.delete("all")
        self.mark.create_polygon(9, 3, 30, 3, 39, 12, 39, 29, 30, 38, 9, 38, 2, 29, 2, 12,
                                 fill=c["primary_end"], outline=c["nav_edge"])
        self.mark.create_line(17, 14, 11, 20, 17, 26, fill=c["on_accent"], width=2)
        self.mark.create_line(24, 14, 30, 20, 24, 26, fill=c["on_accent"], width=2)
        self.log_text.configure(bg=c["console"], fg=c["ink"], selectbackground=c["selected"],
                                selectforeground=c["ink"], highlightbackground=c["line"],
                                highlightcolor=c["accent"])
        self.log_text.tag_configure("error", foreground=c["error"])
        self.log_text.tag_configure("success", foreground=c["success"])
        for widget, symbol, tone, size in self.icon_widgets:
            key = symbol, c[tone], size
            if key not in self.icon_cache:
                self.icon_cache[key] = icon(self.root, *key)
            widget.configure(image=self.icon_cache[key])
            if isinstance(widget, tk.Label):
                widget.configure(bg=c["field"])
        for theme, button in self.theme_buttons.items():
            button.configure(style="Selected.Segment.TButton" if self.theme == theme else "Segment.TButton")
        self.draw_wave()
        self.queue_build_gradient()
        self.root.after_idle(self.color_title_bar, self.root)
        self.refresh_tools()

    def color_title_bar(self, window) -> None:
        if sys.platform == "win32" and window.winfo_exists() and window.winfo_ismapped():
            from ctypes import byref, c_int, c_void_p, sizeof, windll
            enabled = c_int(int(self.theme == "dark"))
            handle = c_void_p(int(window.frame(), 0))
            windll.dwmapi.DwmSetWindowAttribute(handle, 20, byref(enabled), sizeof(enabled))

    def queue_build_gradient(self, _event=None) -> None:
        if self.gradient_update is not None:
            self.root.after_cancel(self.gradient_update)
        self.gradient_update = self.root.after(75, self.update_build_gradient)

    def update_build_gradient(self) -> None:
        self.gradient_update = None
        if self.build_button.winfo_ismapped():
            apply_build_gradient(self.build_button, self.theme)

    def set_theme(self, mode: str) -> None:
        if mode != self.theme:
            self.theme = mode
            self.preferences["theme"] = mode
            self.apply_theme()
            self.persist_preferences()

    def toggle_theme(self) -> None:
        self.set_theme("light" if self.theme == "dark" else "dark")

    def persist_preferences(self) -> None:
        try:
            save_preferences(self.preferences)
        except OSError as error:
            self.append_log(f"[ERROR] Could not save preferences: {error}\n")

    def launch_project(self, _event=None) -> str:
        self.show_page("Project")
        self.start_build()
        return "break"

    def update_source_hint(self, *_args) -> None:
        value = self.fields["source"].get().strip()
        if not value:
            self.source_hint.set("Choose a website folder or a single HTML file.")
            return
        try:
            source = Path(value).expanduser()
        except RuntimeError:
            self.source_hint.set("Website source was not found.")
            return
        if source.is_dir():
            entry = self.advanced["entry"] or "index.html"
            self.source_hint.set(f"Entry page: {entry}" if (source / entry).is_file()
                                 else "Choose the entry page under Advanced options.")
        elif source.is_file() and source.suffix.lower() in (".html", ".htm"):
            self.source_hint.set("Single HTML file")
        else:
            self.source_hint.set("Website source was not found.")

    def refresh_history(self) -> None:
        selection = self.preview_path
        items = self.history.get_children()
        if items:
            self.history.delete(*items)
        self.history_paths.clear()
        for path in sorted(LOG_DIR.glob("desktop_*.log"), reverse=True)[:60]:
            match = LOG_NAME.fullmatch(path.name)
            if match is None:
                continue
            try:
                date = datetime.strptime(match["date"] + match["time"], "%Y%m%d%H%M%S")
                result = history_result(log_preview(path, limit=16384))
            except (OSError, ValueError):
                continue
            kind = "Tool setup" if match["setup"] else "Build"
            identifier = self.history.insert("", "end", values=(date.strftime("%d %b %H:%M"), kind, result))
            self.history_paths[identifier] = path
            if path == selection:
                self.history.selection_set(identifier)
        self.history_folder_button.state(["!disabled"] if LOG_DIR.is_dir() else ["disabled"])
        self.history_info.set("Select a run to preview its log." if self.history_paths
                              else "Your build and setup logs will appear here.")

    def preview_history(self, _event=None) -> None:
        selected = self.history.selection()
        if not selected:
            return
        path = self.history_paths.get(selected[0])
        if path is None:
            return
        try:
            content = log_preview(path)
        except OSError as error:
            self.history_info.set(f"Could not read this log: {error}")
            return
        self.preview_path = path
        self.log_title.set("Saved log")
        self.log_hint.set(path.name)
        self.live_button.pack(side="right", padx=(2, 5))
        self.log_button.state(["!disabled"])
        self.replace_log(content.splitlines(keepends=True))

    def replace_log(self, lines) -> None:
        self.log_text.configure(state="normal")
        self.log_text.delete("1.0", "end")
        for line in lines:
            self.log_text.insert("end", line, self.log_tag(line))
        self.log_text.configure(state="disabled")
        self.log_text.see("end")

    def show_live_log(self) -> None:
        self.preview_path = None
        self.log_title.set("Live output")
        self.log_hint.set("Gradle and setup messages appear here.")
        self.live_button.pack_forget()
        self.log_button.state(["!disabled"] if self.last_log and not (self.running or self.installing)
                              else ["disabled"])
        self.replace_log(self.live_log)

    def open_visible_log(self) -> None:
        self.open_result(self.preview_path or self.last_log)

    def copy_log(self) -> None:
        output = self.log_text.get("1.0", "end-1c")
        if output:
            self.root.clipboard_clear()
            self.root.clipboard_append(output)
            self.log_hint.set("Copied output to the clipboard.")

    def field(self, frame, row, label, key, col=0, glyph="file") -> None:
        ttk.Label(frame, text=label).grid(row=row, column=col, sticky="w", pady=(5, 2))
        self.icon_entry(frame, self.fields[key], glyph, row + 1, col, padx=(0, 6) if col == 0 else 0)

    def use_source(self, name: str) -> None:
        path = Path(name)
        self.fields["source"].set(name)
        entry = path / "index.html" if path.is_dir() else path
        title = (extract_title_from_html(entry) if entry.is_file() else "") or path.stem
        self.fields["name"].set(title)
        self.fields["package"].set(default_package(title))
        self.advanced["entry"] = ""
        self.update_source_hint()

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
        window = tk.Toplevel(self.root, bg=self.colors["panel"])
        window.title(title)
        window.transient(self.root)
        window.grab_set()
        frame = ttk.Frame(window, padding=18, style="Card.TFrame")
        frame.pack(fill="both", expand=True)
        frame.columnconfigure(0, weight=1)
        window.minsize(520, 150)
        window.after_idle(self.color_title_bar, window)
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
            self.update_source_hint()
            window.destroy()
        ttk.Button(frame, text="Apply", style="Accent.TButton", command=apply
                   ).grid(row=12, column=0, columnspan=2, sticky="e")

    def refresh_tools(self):
        tools = detect_tools(self.preferences)
        if self.installing:
            self.tool_status.set("Installing Android tools")
            style = "Working.Badge.TLabel"
        elif tools.ready:
            self.tool_status.set("Android tools ready")
            style = "Ready.Badge.TLabel"
        else:
            self.tool_status.set("Android tools need setup")
            style = "Missing.Badge.TLabel"
        self.tool_badge.configure(style=style, image=self.tool_badge.cget("image") if tools.ready else "")
        if tools.ready:
            ready_icon = "check", self.colors["success"], 16
            if ready_icon in self.icon_cache:
                self.tool_badge.configure(image=self.icon_cache[ready_icon])
        self.detected_tools.set("JDK and SDK detected" if tools.ready else
                                "JDK detected. Android SDK needed." if tools.java else
                                "SDK detected. JDK needed." if tools.sdk else "JDK and SDK needed.")
        return tools

    def offer_setup(self) -> None:
        if not self.running and not self.installing and self.root.grab_current() is None:
            if not self.refresh_tools().ready:
                self.status.set("Android tools need setup")
                self.detail.set("Set up Java and the SDK before building an APK.")
                self.show_page("Build tools")

    def create_tools_view(self, frame) -> None:
        frame.columnconfigure(0, weight=1)
        frame.rowconfigure(13, weight=1)
        self.tool_fields = {}
        self.accepted_license = tk.BooleanVar(value=False)
        ttk.Label(frame, text="Tool locations", style="Heading.TLabel").grid(row=0, column=0, sticky="w")
        self.detected_tools = tk.StringVar()
        readiness = ttk.Frame(frame)
        readiness.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(3, 0))
        ttk.Label(readiness, text=f"Platform {COMPILE_SDK}, Build Tools {BUILD_TOOLS}",
                  style="Muted.TLabel").pack(side="left")
        ttk.Label(readiness, textvariable=self.detected_tools, style="Muted.TLabel").pack(side="right")

        for row, (key, label) in enumerate((
            ("java", "Existing JDK folder"),
            ("sdk", "Existing Android SDK folder"),
            ("managed_root", "Download missing tools to"),
        ), start=2):
            value = self.preferences.get(key) or (str(DEFAULT_MANAGED_ROOT) if key == "managed_root" else "")
            field = tk.StringVar(value=value)
            self.tool_fields[key] = field
            ttk.Label(frame, text=label).grid(row=row * 2 - 2, column=0, sticky="w", pady=(10, 2))
            ttk.Entry(frame, textvariable=field).grid(row=row * 2 - 1, column=0, sticky="ew")

            def browse(path=field, title=label):
                selected = filedialog.askdirectory(parent=self.root, title=title)
                if selected:
                    path.set(selected)

            ttk.Button(frame, text="Browse", command=browse).grid(row=row * 2 - 1, column=1, padx=(6, 0))

        ttk.Label(frame, text="Leave existing paths blank to detect installed tools automatically.",
                  style="Muted.TLabel", wraplength=350).grid(row=8, column=0, columnspan=2, sticky="w", pady=(6, 8))
        ttk.Separator(frame).grid(row=9, column=0, columnspan=2, sticky="ew", pady=(1, 10))
        ttk.Label(frame, text="Automatic setup", style="Heading.TLabel").grid(row=10, column=0, sticky="w")
        ttk.Button(frame, text="Read Android SDK license", command=lambda: webbrowser.open(ANDROID_LICENSE_URL)
                   ).grid(row=11, column=0, columnspan=2, sticky="w", pady=(6, 2))
        ttk.Checkbutton(frame, text="I accept the Android SDK license for these downloads.",
                        variable=self.accepted_license).grid(row=12, column=0, columnspan=2, sticky="w")
        actions = ttk.Frame(frame)
        actions.grid(row=14, column=0, columnspan=2, sticky="ew", pady=(10, 0))
        self.install_button = ttk.Button(actions, text="Download missing tools", style="Accent.TButton",
                                        command=lambda: self.apply_tool_settings(install=True))
        self.install_button.pack(side="left")
        self.save_tools_button = ttk.Button(actions, text="Use these paths", command=self.apply_tool_settings)
        self.save_tools_button.pack(side="right")
        if host_key() not in SDK_ARCHIVES:
            self.install_button.state(["disabled"])
            ttk.Label(frame, text="Select existing build tools on this system.", style="Muted.TLabel"
                      ).grid(row=15, column=0, sticky="w", pady=(6, 0))

    def apply_tool_settings(self, install: bool = False) -> None:
        settings = dict(self.preferences)
        settings.update({key: field.get().strip() for key, field in self.tool_fields.items()})
        try:
            root = Path(settings["managed_root"] or DEFAULT_MANAGED_ROOT).expanduser().resolve()
        except (OSError, RuntimeError, ValueError) as error:
            messagebox.showerror("Invalid install location", str(error), parent=self.root)
            return
        settings["managed_root"] = str(root)
        if install:
            if self.running or self.installing:
                return
            tools = detect_tools(settings)
            if not tools.ready and tools.sdk is None and not self.accepted_license.get():
                messagebox.showinfo("Android SDK license", "Review and accept the Android SDK license to continue.",
                                    parent=self.root)
                return
        try:
            save_preferences(settings)
        except OSError as error:
            messagebox.showerror("Could not save build tools", str(error), parent=self.root)
            return
        self.preferences = settings
        tools = self.refresh_tools()
        if tools.ready:
            self.status.set("Android tools ready")
            self.detail.set("Open Project to build your APK.")
        elif install:
            self.start_setup(root, tools)
        else:
            self.status.set("Android tools need setup")
            self.detail.set("Choose installed tools or download what is missing.")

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
        agreement = tk.Text(frame, wrap="word", font=(self.families[0], 10),
                            bg=self.colors["field"], fg=self.colors["ink"], padx=8, pady=8,
                            relief="flat")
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
            for name, field in self.tool_fields.items():
                field.set(self.preferences[name])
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
            self.show_page("Build tools")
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
        self.install_button.state(["disabled"])
        self.save_tools_button.state(["disabled"])
        self.live_log.clear()
        self.show_live_log()
        self.progress.grid(row=2, column=0, columnspan=3, sticky="ew", pady=(8, 0))
        self.progress.start(14)

    def end_work_in_progress(self, log_file) -> None:
        self.progress.stop()
        self.progress.grid_remove()
        self.build_button.state(["!disabled"])
        self.save_tools_button.state(["!disabled"])
        if host_key() in SDK_ARCHIVES:
            self.install_button.state(["!disabled"])
        if log_file is not None:
            self.last_log = log_file
        self.log_button.state(["!disabled"] if self.preview_path or self.last_log else ["disabled"])
        if self.page == "Build history":
            self.refresh_history()

    @staticmethod
    def log_tag(line: str) -> tuple[str, ...]:
        if "BUILD FAILED" in line or "[ERROR]" in line or line.startswith(("Could not", "error:")):
            return ("error",)
        if "BUILD SUCCESSFUL" in line or "APK ->" in line or "Android build tools are ready." in line:
            return ("success",)
        return ()

    def append_log(self, line: str) -> None:
        self.live_log.append(line)
        if self.preview_path is not None:
            return
        follow = self.log_text.yview()[1] > 0.98
        self.log_text.configure(state="normal")
        self.log_text.insert("end", line, self.log_tag(line))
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
