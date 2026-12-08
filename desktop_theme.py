"""Color and type styles for the desktop workspace."""

from tkinter import font, ttk

from desktop_art import skin

PALETTES = {
    "dark": {
        "canvas": "#111123", "rail": "#121125", "panel": "#1d1d35",
        "field": "#15162b", "line": "#46436a", "ink": "#f4f0ff", "muted": "#beb9d5",
        "surface": "#2b284a", "hover": "#3d3061", "selected": "#3d2b7f",
        "accent": "#b898ff", "on_accent": "#ffffff", "accent_hover": "#a17df8",
        "success": "#71f1b3", "success_bg": "#173738", "warning": "#ffd3a4",
        "warning_bg": "#483329", "error": "#ffb6c7", "console": "#131429",
        "primary_start": "#6645d8", "primary_end": "#a442d2", "primary_hover": "#7f56ed",
        "nav_start": "#6135a3", "nav_end": "#6647ce", "nav_edge": "#8558ef",
        "link": "#c2a7ff", "wave": ("#17142e", "#211746", "#35216e", "#5a2fa0", "#9250da"),
    },
    "light": {
        "canvas": "#f2edf6", "rail": "#eae1f3", "panel": "#fcf8ff",
        "field": "#f5eff9", "line": "#c9bad8", "ink": "#271c35", "muted": "#5c4c6c",
        "surface": "#ede4f6", "hover": "#e3d5ef", "selected": "#dfd0ef",
        "accent": "#593586", "on_accent": "#ffffff", "accent_hover": "#7044a0",
        "primary_start": "#623cb1", "primary_end": "#843dc2", "primary_hover": "#784acd",
        "nav_start": "#e9ddfc", "nav_end": "#ded0f6", "nav_edge": "#b8a2e6",
        "link": "#623398", "wave": ("#f0e7f7", "#ebdaf9", "#e6d1f4", "#dfc5f2", "#cea6eb"),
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
    display = pick(("Segoe UI Variable Display", "Aptos Display", "Bahnschrift"), body)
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
        ("Title.TLabel", display, 28, "bold", "canvas", "ink"),
        ("AccentTitle.TLabel", display, 28, "bold", "canvas", "link"),
        ("SectionHint.TLabel", body, 9, "normal", "panel", "muted"),
        ("Subtitle.TLabel", body, 10, "normal", "canvas", "muted"),
        ("RailBrand.TLabel", display, 17, "bold", "rail", "ink"),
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
    apply_shapes(root, style, theme, c, body, display)
    return c


def apply_shapes(root, style, theme, c, body, display):
    # Keep the images alive for ttk, including when the user switches back to a prior theme.
    bank = getattr(root, "_san_shapes", None)
    if bank is None:
        bank = root._san_shapes = {}

    def element(name, states, radius=9):
        qualified = f"San{theme}{name}"
        if qualified not in bank:
            photos = [skin(root, *colors, radius) for _, colors in states]
            bank[qualified] = photos
            images = [photos[0], *((state, image) for (state, _), image in zip(states[1:], photos[1:]))]
            style.element_create(qualified, "image", *images, border=(radius + 1,) * 4,
                                 padding=(2, 1, 2, 1), sticky="nswe")
        return qualified

    standard = (c["surface"], c["surface"], c["line"])
    hover = (c["hover"], c["hover"], c["nav_edge"])
    focused = (c["surface"], c["surface"], c["accent"])
    disabled = (c["field"], c["field"], c["line"])
    rail = (c["rail"], c["rail"], c["rail"])
    primary = (c["primary_start"], c["primary_start"], c["nav_edge"])
    selected = (c["nav_end"], c["nav_end"], c["nav_edge"])
    for name, states in (
        ("TButton", [("", standard), ("disabled", disabled), ("focus", focused), ("active", hover)]),
        ("Accent.TButton", [("", primary), ("disabled", disabled), ("focus", (primary[0], primary[1], c["ink"])),
                            ("active", (c["primary_hover"], c["primary_hover"], c["accent"]))]),
        ("Nav.TButton", [("", rail), ("focus", focused), ("active", hover)]),
        ("Selected.Nav.TButton", [("", selected), ("focus", (selected[0], selected[1], c["ink"])),
                                  ("active", selected)]),
        ("Segment.TButton", [("", rail), ("focus", focused), ("active", hover)]),
        ("Selected.Segment.TButton", [("", selected), ("focus", (selected[0], selected[1], c["ink"]))]),
        ("Portfolio.TButton", [("", rail), ("focus", focused), ("active", rail)]),
        ("Brand.Portfolio.TButton", [("", rail), ("focus", focused), ("active", rail)]),
    ):
        surface = element(name.replace(".", ""), states, 8)
        style.layout(name, [(surface, {"sticky": "nswe", "children": [
            ("Button.padding", {"sticky": "nswe", "children": [("Button.label", {"sticky": "nswe"})]})
        ]})])
    style.configure("Accent.TButton", font=(body, 10, "bold"), padding=(15, 8), foreground=c["on_accent"])
    style.configure("Nav.TButton", padding=(11, 9), anchor="w", font=(body, 10))
    style.configure("Selected.Nav.TButton", padding=(11, 9), anchor="w", font=(body, 10, "bold"))
    style.configure("Segment.TButton", padding=(7, 6), font=(body, 9))
    style.configure("Selected.Segment.TButton", padding=(7, 6), font=(body, 9, "bold"))
    style.configure("Portfolio.TButton", padding=(1, 1), background=c["rail"], foreground=c["link"], font=(body, 9, "underline"))
    style.map("Portfolio.TButton", foreground=[("active", c["ink"]), ("focus", c["ink"])])
    style.configure("Brand.Portfolio.TButton", padding=(0, 0), background=c["rail"], foreground=c["ink"], font=(display, 16, "bold"))
    style.map("Brand.Portfolio.TButton", foreground=[("active", c["link"]), ("focus", c["link"])])

    frame_styles = (
        ("Glass.TFrame", (c["panel"], c["panel"], c["line"]), 13),
        ("Inset.TFrame", (c["field"], c["field"], c["line"]), 9),
        ("Console.TFrame", (c["console"], c["console"], c["line"]), 10),
        ("Segment.TFrame", (c["rail"], c["rail"], c["line"]), 10),
    )
    for name, colors, radius in frame_styles:
        frame = element(name.replace(".", ""), [("", colors)], radius)
        style.layout(name, [(frame, {"sticky": "nswe"})])

    for name, foreground, background in (
        ("Ready", c["success"], c["success_bg"]), ("Missing", c["warning"], c["warning_bg"]),
        ("Working", c["ink"], c["surface"]),
    ):
        style_name = name + ".Badge.TLabel"
        badge = element(name + "Badge", [("", (background, background, background))], 14)
        style.configure(style_name, background=c["canvas"], foreground=foreground, padding=(11, 6), font=(body, 9, "bold"))
        style.layout(style_name, [(badge, {"sticky": "nswe", "children": [
            ("Label.padding", {"sticky": "nswe", "children": [("Label.label", {"sticky": "nswe"})]})
        ]})])

    field = (c["field"], c["field"], c["line"])
    input_border = element("Entry", [("", field), ("focus", (field[0], field[1], c["accent"]))], 6)
    field_layout = [(input_border, {"sticky": "nswe", "children": [
        ("Entry.padding", {"sticky": "nswe", "children": [("Entry.textarea", {"sticky": "nswe"})]})
    ]})]
    style.layout("TEntry", field_layout)
    style.layout("Icon.TEntry", field_layout)
    style.configure("Icon.TEntry", padding=(32, 6, 8, 6))


def apply_build_gradient(button, theme):
    width, height = button.winfo_width(), button.winfo_height()
    if width < 40 or height < 20:
        return
    key = theme, width, height
    if getattr(button, "_gradient_size", None) == key:
        return
    button._gradient_size = key
    c = PALETTES[theme]
    root = button.winfo_toplevel()
    style = ttk.Style(root)
    states = (
        (c["primary_start"], c["primary_end"], c["nav_edge"]),
        (c["field"], c["field"], c["line"]),
        (c["primary_start"], c["primary_end"], c["ink"]),
        (c["primary_hover"], c["primary_end"], c["accent"]),
    )
    if not hasattr(button, "_gradient_images"):
        button._gradient_images = [skin(root, *colors, 8, (width, height)) for colors in states]
        base, disabled, focus, active = button._gradient_images
        element = f"SanBuildGradient{button.winfo_id()}"
        style.element_create(element, "image", base, ("disabled", disabled),
                             ("focus", focus), ("active", active),
                             border=8, padding=(2, 1, 2, 1), width=1, height=1, sticky="nswe")
        style.layout("Build.Accent.TButton", [(element, {"sticky": "nswe", "children": [
            ("Button.padding", {"sticky": "nswe", "children": [("Button.label", {"sticky": "nswe"})]})
        ]})])
    else:
        for image, colors in zip(button._gradient_images, states):
            skin(root, *colors, 8, (width, height), image)
    button.configure(style="Build.Accent.TButton")
