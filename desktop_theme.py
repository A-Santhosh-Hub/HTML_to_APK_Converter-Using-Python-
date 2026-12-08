"""Color and type styles for the desktop workspace."""

from tkinter import font, ttk

PALETTES = {
    "dark": {
        "canvas": "#16141d", "rail": "#1c1925", "panel": "#231f2e",
        "field": "#191622", "line": "#3d354e", "ink": "#f3edf9", "muted": "#b8adc9",
        "surface": "#2d263b", "hover": "#3b304c", "selected": "#433457",
        "accent": "#ceaff7", "on_accent": "#261439", "accent_hover": "#e0c7ff",
        "success": "#a6ecd0", "success_bg": "#243c38", "warning": "#ffcd9f",
        "warning_bg": "#483329", "error": "#ffb4c2", "console": "#171420",
    },
    "light": {
        "canvas": "#f2edf6", "rail": "#eae1f3", "panel": "#fcf8ff",
        "field": "#f5eff9", "line": "#c9bad8", "ink": "#271c35", "muted": "#5c4c6c",
        "surface": "#ede4f6", "hover": "#e3d5ef", "selected": "#dfd0ef",
        "accent": "#593586", "on_accent": "#ffffff", "accent_hover": "#7044a0",
        "success": "#19523e", "success_bg": "#dceee5", "warning": "#7e4219",
        "warning_bg": "#f6e7d7", "error": "#a12448", "console": "#f1e8f8",
    },
}


def choose_fonts(root) -> tuple[str, str, str]:
    available = set(font.families(root))
    default = font.nametofont("TkDefaultFont", root).actual("family")

    def pick(names, fallback):
        return next((name for name in names if name in available), fallback)

    body = pick(("Segoe UI Variable Text", "Segoe UI Variable", "Aptos", "Inter", "Segoe UI"), default)
    display = pick(("Bahnschrift", "Aptos Display", "Inter"), body)
    mono = pick(("Cascadia Mono", "Consolas", "Menlo", "DejaVu Sans Mono"),
                font.nametofont("TkFixedFont", root).actual("family"))
    return body, display, mono


def apply_styles(root, theme, families) -> dict:
    c = PALETTES[theme]
    body, display, mono = families
    style = ttk.Style(root)
    if style.theme_use() != "clam":
        style.theme_use("clam")
    style.configure(".", background=c["panel"], foreground=c["ink"], font=(body, 10))
    for name, background in (("TFrame", "panel"), ("Card.TFrame", "panel"),
                             ("Outer.TFrame", "canvas"), ("Rail.TFrame", "rail"),
                             ("Inset.TFrame", "field")):
        style.configure(name, background=c[background])
    for name, face, size, weight, background, foreground in (
        ("TLabel", body, 10, "normal", "panel", "ink"),
        ("Muted.TLabel", body, 9, "normal", "panel", "muted"),
        ("Heading.TLabel", display, 14, "bold", "panel", "ink"),
        ("Title.TLabel", display, 27, "bold", "canvas", "ink"),
        ("Subtitle.TLabel", body, 10, "normal", "canvas", "muted"),
        ("RailBrand.TLabel", display, 15, "bold", "rail", "ink"),
        ("RailText.TLabel", body, 9, "normal", "rail", "muted"),
        ("OutputStatus.TLabel", body, 10, "bold", "field", "ink"),
        ("OutputDetail.TLabel", body, 9, "normal", "field", "muted"),
        ("ConsoleLabel.TLabel", mono, 9, "normal", "console", "muted"),
    ):
        style.configure(name, font=(face, size, weight), background=c[background], foreground=c[foreground])

    style.configure("TButton", padding=(11, 7), background=c["surface"], foreground=c["ink"],
                    bordercolor=c["line"], lightcolor=c["surface"], darkcolor=c["surface"],
                    focuscolor=c["accent"], focusthickness=1)
    style.map("TButton", background=[("pressed", c["selected"]), ("active", c["hover"])],
              bordercolor=[("focus", c["accent"])], foreground=[("disabled", c["muted"])])
    style.configure("Accent.TButton", font=(body, 10, "bold"), padding=(16, 10),
                    foreground=c["on_accent"], background=c["accent"], bordercolor=c["accent"],
                    lightcolor=c["accent"], darkcolor=c["accent"], focuscolor=c["on_accent"])
    style.map("Accent.TButton", foreground=[("disabled", c["muted"])],
              background=[("disabled", c["surface"]), ("active", c["accent_hover"])])
    for name, background in (("Nav.TButton", "rail"), ("Selected.Nav.TButton", "selected")):
        style.configure(name, padding=(11, 10), anchor="w", background=c[background], bordercolor=c[background],
                        lightcolor=c[background], darkcolor=c[background],
                        font=(body, 10, "bold" if background == "selected" else "normal"))
        style.map(name, background=[("active", c["hover"])],
                  bordercolor=[("focus", c["accent"])])

    style.configure("TEntry", padding=(8, 7), fieldbackground=c["field"], foreground=c["ink"],
                    insertcolor=c["ink"], bordercolor=c["line"], lightcolor=c["field"], darkcolor=c["field"],
                    selectbackground=c["selected"], selectforeground=c["ink"])
    style.map("TEntry", bordercolor=[("focus", c["accent"])],
              fieldbackground=[("readonly", c["field"]), ("disabled", c["surface"])])
    style.configure("TCombobox", padding=(8, 6), fieldbackground=c["field"], foreground=c["ink"],
                    insertcolor=c["ink"], bordercolor=c["line"], background=c["surface"],
                    arrowcolor=c["ink"], lightcolor=c["field"], darkcolor=c["field"],
                    selectbackground=c["selected"], selectforeground=c["ink"])
    style.map("TCombobox", bordercolor=[("focus", c["accent"])],
              fieldbackground=[("readonly", c["field"])], foreground=[("readonly", c["ink"])])
    root.option_add("*TCombobox*Listbox.background", c["field"])
    root.option_add("*TCombobox*Listbox.foreground", c["ink"])
    root.option_add("*TCombobox*Listbox.selectBackground", c["selected"])
    root.option_add("*TCombobox*Listbox.selectForeground", c["ink"])
    style.configure("TCheckbutton", background=c["panel"], foreground=c["ink"],
                    focuscolor=c["accent"], indicatorbackground=c["field"], indicatorforeground=c["ink"],
                    indicatormargin=(0, 0, 6, 0))
    style.map("TCheckbutton", indicatorbackground=[("selected", c["selected"])],
              background=[("active", c["panel"])])
    style.configure("Horizontal.TSeparator", background=c["line"], lightcolor=c["line"],
                    darkcolor=c["line"])
    style.configure("Vertical.TScrollbar", background=c["surface"], troughcolor=c["console"],
                    bordercolor=c["console"], arrowcolor=c["muted"], arrowsize=11, gripcount=0,
                    lightcolor=c["surface"], darkcolor=c["surface"])
    style.configure("Horizontal.TProgressbar", background=c["accent"], troughcolor=c["line"],
                    bordercolor=c["field"], lightcolor=c["accent"], darkcolor=c["accent"])
    style.configure("Treeview", rowheight=35, background=c["field"], fieldbackground=c["field"],
                    foreground=c["ink"], bordercolor=c["line"],
                    lightcolor=c["field"], darkcolor=c["field"])
    style.configure("Treeview.Heading", background=c["surface"], foreground=c["ink"],
                    bordercolor=c["line"], lightcolor=c["surface"], darkcolor=c["surface"],
                    font=(body, 9, "bold"), padding=5)
    style.map("Treeview", background=[("selected", c["selected"])],
              foreground=[("selected", c["ink"])])
    return c
