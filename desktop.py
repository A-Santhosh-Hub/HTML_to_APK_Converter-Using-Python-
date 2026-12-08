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
from desktop_theme import PALETTES, apply_styles, choose_fonts
from toolchain import (
    ANDROID_LICENSE_URL, DEFAULT_MANAGED_ROOT, SDK_ARCHIVES, SetupDeclined,
    detect_tools, find_java, find_sdk, host_key, install_missing_tools,
)


TITLE = "HTML to APK Builder"
PREFS = Path(os.environ.get("LOCALAPPDATA") or Path.home() / ".config") / "HtmlToApkBuilder" / "desktop.json"
CREDIT = "Developed By SanStudio"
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
                         "offline": False, "spa": False, "low-memory": True}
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
        rail = ttk.Frame(self.root, style="Rail.TFrame", padding=(14, 20, 14, 13), width=174)
        rail.grid(row=0, column=0, sticky="ns")
        rail.grid_propagate(False)
        rail.columnconfigure(0, weight=1)
        rail.rowconfigure(5, weight=1)
        brand = ttk.Frame(rail, style="Rail.TFrame")
        brand.grid(row=0, column=0, sticky="ew", pady=(6, 29))
        self.mark = tk.Canvas(brand, width=38, height=38, highlightthickness=0, takefocus=False)
        self.mark.pack(side="left", padx=(0, 7))
        names = ttk.Frame(brand, style="Rail.TFrame")
        names.pack(side="left")
        ttk.Label(names, text="SanStudio", style="RailBrand.TLabel").pack(anchor="w")
        ttk.Label(names, text="APK Builder", style="RailText.TLabel").pack(anchor="w")
        self.nav = {}
        for row, page in enumerate(("Project", "Build tools", "Build history"), 1):
            button = ttk.Button(rail, text=page, style="Nav.TButton", command=lambda name=page: self.show_page(name))
            button.grid(row=row, column=0, sticky="ew", pady=(0, 5))
            self.nav[page] = button
        self.theme_button = ttk.Button(rail, style="Nav.TButton", command=self.toggle_theme)
        self.theme_button.grid(row=6, column=0, sticky="ew", pady=(0, 11))
        ttk.Separator(rail).grid(row=7, column=0, sticky="ew", pady=(0, 10))
        ttk.Label(rail, text=f"Version {BUILDER_VERSION}", style="RailText.TLabel").grid(row=8, column=0, sticky="w")
        ttk.Label(rail, text=CREDIT, style="RailText.TLabel").grid(row=9, column=0, sticky="w", pady=(3, 0))

        shell = ttk.Frame(self.root, style="Outer.TFrame", padding=(23, 16, 22, 19))
        shell.grid(row=0, column=1, sticky="nsew")
        shell.columnconfigure(0, weight=6, minsize=380)
        shell.columnconfigure(1, weight=5, minsize=325)
        shell.rowconfigure(1, weight=1)
        header = ttk.Frame(shell, style="Outer.TFrame")
        header.grid(row=0, column=0, columnspan=2, sticky="ew", pady=(0, 15))
        header.columnconfigure(0, weight=1)
        self.page_title = ttk.Label(header, style="Title.TLabel")
        self.page_title.grid(row=0, column=0, sticky="w")
        self.page_subtitle = ttk.Label(header, style="Subtitle.TLabel")
        self.page_subtitle.grid(row=1, column=0, sticky="w", pady=(2, 0))
        self.tool_badge = tk.Label(header, textvariable=self.tool_status, padx=10, pady=5,
                                   font=(self.families[0], 9, "bold"))
        self.tool_badge.grid(row=0, column=1, rowspan=2, sticky="e", padx=(8, 0))

        stack = ttk.Frame(shell)
        stack.grid(row=1, column=0, sticky="nsew", padx=(0, 11))
        stack.rowconfigure(0, weight=1)
        stack.columnconfigure(0, weight=1)
        self.pages = {}
        for name in self.nav:
            frame = ttk.Frame(stack, padding=(15, 13))
            frame.grid(row=0, column=0, sticky="nsew")
            self.pages[name] = frame
        self.create_project_view(self.pages["Project"])
        self.create_tools_view(self.pages["Build tools"])
        self.create_history_view(self.pages["Build history"])
        self.create_output_view(shell)
        self.show_page("Project")
        self.apply_theme()

    def create_project_view(self, frame) -> None:
        frame.columnconfigure((0, 1), weight=1, uniform="form")
        frame.rowconfigure(17, weight=1)
        ttk.Label(frame, text="Website", style="Heading.TLabel").grid(row=0, column=0, sticky="w")
        source = ttk.Entry(frame, textvariable=self.fields["source"])
        source.grid(row=1, column=0, columnspan=2, sticky="ew", pady=(5, 0))
        ttk.Label(frame, textvariable=self.source_hint, style="Muted.TLabel", wraplength=350
                  ).grid(row=2, column=0, columnspan=2, sticky="w", pady=(4, 0))
        chooser = ttk.Frame(frame)
        chooser.grid(row=3, column=0, columnspan=2, sticky="w", pady=(5, 0))
        ttk.Button(chooser, text="Choose folder", command=self.choose_folder).pack(side="left", padx=(0, 6))
        ttk.Button(chooser, text="Choose HTML", command=self.choose_html).pack(side="left")
        ttk.Separator(frame).grid(row=4, column=0, columnspan=2, sticky="ew", pady=9)
        ttk.Label(frame, text="App identity", style="Heading.TLabel").grid(row=5, column=0, sticky="w")
        self.field(frame, 6, "App name", "name", col=0)
        self.field(frame, 6, "Package ID", "package", col=1)
        self.field(frame, 8, "Version name", "version", col=0)
        self.field(frame, 8, "Version code (optional)", "code", col=1)
        ttk.Separator(frame).grid(row=10, column=0, columnspan=2, sticky="ew", pady=9)
        ttk.Label(frame, text="Export", style="Heading.TLabel").grid(row=11, column=0, sticky="w")
        ttk.Label(frame, text="Build type").grid(row=12, column=0, sticky="w", pady=(5, 2))
        export = ttk.Combobox(frame, values=(APK, PROJECT), state="readonly", textvariable=self.fields["kind"])
        export.grid(row=13, column=0, sticky="ew", padx=(0, 5))
        export.bind("<<ComboboxSelected>>", self.update_export)
        ttk.Button(frame, text="Advanced options", command=self.advanced_dialog).grid(row=13, column=1, sticky="e")
        self.output_label = ttk.Label(frame, text="APK output file")
        self.output_label.grid(row=14, column=0, columnspan=2, sticky="w", pady=(6, 2))
        destination = ttk.Frame(frame)
        destination.grid(row=15, column=0, columnspan=2, sticky="ew")
        destination.columnconfigure(0, weight=1)
        self.output_entry = ttk.Entry(destination, textvariable=self.fields["output"])
        self.output_entry.grid(row=0, column=0, sticky="ew")
        self.output_browse = ttk.Button(destination, text="Browse", command=self.choose_output)
        self.output_browse.grid(row=0, column=1, padx=(6, 0))
        self.build_button = ttk.Button(frame, text="Build APK", style="Accent.TButton", command=self.start_build)
        self.build_button.grid(row=18, column=0, sticky="w", pady=(10, 0))
        ttk.Label(frame, text="Ctrl+Enter to build", style="Muted.TLabel"
                  ).grid(row=18, column=1, sticky="e", pady=(10, 0))

    def create_output_view(self, shell) -> None:
        panel = ttk.Frame(shell, padding=(12, 11, 12, 12))
        panel.grid(row=1, column=1, sticky="nsew")
        panel.columnconfigure(0, weight=1)
        panel.rowconfigure(2, weight=1)
        heading = ttk.Frame(panel)
        heading.grid(row=0, column=0, sticky="ew", pady=(0, 6))
        ttk.Label(heading, text="Build output", style="Heading.TLabel").pack(side="left")
        self.log_button = ttk.Button(heading, text="Open log file", command=self.open_visible_log)
        self.log_button.pack(side="right")
        self.log_button.state(["!disabled"] if self.last_log else ["disabled"])
        toolbar = ttk.Frame(panel, style="Inset.TFrame", padding=(8, 4, 4, 4))
        toolbar.grid(row=1, column=0, sticky="ew")
        ttk.Label(toolbar, textvariable=self.log_title, style="OutputStatus.TLabel").pack(side="left")
        self.live_button = ttk.Button(toolbar, text="Return to live", command=self.show_live_log)
        self.copy_button = ttk.Button(toolbar, text="Copy", command=self.copy_log)
        self.copy_button.pack(side="right")
        console = ttk.Frame(panel)
        console.grid(row=2, column=0, sticky="nsew")
        self.log_text = tk.Text(console, wrap="word", font=(self.families[2], 9), padx=10, pady=10,
                                width=28, height=8, borderwidth=0, highlightthickness=1, state="disabled")
        scroll = ttk.Scrollbar(console, orient="vertical", command=self.log_text.yview)
        self.log_text.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self.log_text.pack(side="left", fill="both", expand=True)
        ttk.Label(panel, textvariable=self.log_hint, style="Muted.TLabel", wraplength=285
                  ).grid(row=3, column=0, sticky="w", pady=(5, 7))

        result = ttk.Frame(panel, padding=(10, 9), style="Inset.TFrame")
        result.grid(row=4, column=0, sticky="ew")
        result.columnconfigure(0, weight=1)
        ttk.Label(result, textvariable=self.status, style="OutputStatus.TLabel").grid(row=0, column=0, sticky="w")
        ttk.Label(result, textvariable=self.detail, style="OutputDetail.TLabel", wraplength=240
                  ).grid(row=1, column=0, sticky="w", pady=(3, 0))
        self.output_button = ttk.Button(result, text="Open output", command=lambda: self.open_result(self.last_output))
        self.output_button.grid(row=0, column=1, rowspan=2, padx=(6, 0), sticky="e")
        self.output_button.state(["disabled"])
        self.progress = ttk.Progressbar(result, mode="indeterminate")
        self.append_log("Waiting for a build or tool setup.\n")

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
        scroll = ttk.Scrollbar(table, command=self.history.yview)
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
            "Project": ("Build an Android app", "Package a website folder or HTML file into an APK."),
            "Build tools": ("Android build tools", "Install or select the SDK and JDK used by the converter."),
            "Build history": ("Build history", "Review APK builds, project exports, and SDK setup runs."),
        }
        title, subtitle = titles[name]
        self.page_title.configure(text=title)
        self.page_subtitle.configure(text=subtitle)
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

    def apply_theme(self) -> None:
        c = self.colors = apply_styles(self.root, self.theme, self.families)
        self.root.configure(bg=c["canvas"])
        self.mark.configure(background=c["rail"])
        self.mark.delete("all")
        self.mark.create_polygon(9, 2, 28, 2, 36, 10, 36, 28, 28, 36, 9, 36, 2, 28, 2, 10,
                                 fill=c["accent"], outline=c["accent"])
        self.mark.create_line(17, 13, 10, 19, 17, 25, fill=c["on_accent"], width=2)
        self.mark.create_line(22, 13, 29, 19, 22, 25, fill=c["on_accent"], width=2)
        self.log_text.configure(bg=c["console"], fg=c["ink"], selectbackground=c["selected"],
                                selectforeground=c["ink"], highlightbackground=c["line"],
                                highlightcolor=c["accent"])
        self.log_text.tag_configure("error", foreground=c["error"])
        self.log_text.tag_configure("success", foreground=c["success"])
        self.theme_button.configure(text="Light theme" if self.theme == "dark" else "Dark theme")
        self.refresh_tools()

    def toggle_theme(self) -> None:
        self.theme = "light" if self.theme == "dark" else "dark"
        self.preferences["theme"] = self.theme
        self.apply_theme()
        try:
            save_preferences(self.preferences)
        except OSError as error:
            self.append_log(f"[ERROR] Could not save appearance: {error}\n")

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
        c = self.colors
        if self.installing:
            self.tool_status.set("Installing Android tools")
            colors = (c["surface"], c["ink"])
        elif tools.ready:
            self.tool_status.set("Android tools ready")
            colors = (c["success_bg"], c["success"])
        else:
            self.tool_status.set("Android tools need setup")
            colors = (c["warning_bg"], c["warning"])
        self.tool_badge.configure(bg=colors[0], fg=colors[1])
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
        self.progress.grid(row=2, column=0, columnspan=2, sticky="ew", pady=(8, 0))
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
