"""Linux desktop front end. The CLI and R36S port do not depend on Tk."""
import json
import math
import os
from pathlib import Path
import queue
import re
import secrets
import shutil
import signal
import socket
import subprocess
import tempfile
import threading
import time
import urllib.request
import webbrowser
import weakref
import zipfile

import tkinter as tk
from tkinter import filedialog, scrolledtext

import home_ui as ui
import hd_ui
import linux_update
import lan_service
from lan_dialog import LanDialog
from pal4_data_package import CPKS, DIRS, UI_REQUIRED, SAVE_HEADER, verify

ENDPOINT = "https://pal4.pal4funs.top/openpal4/launcher/vk/crash-report"


def source_version(port):
    """Source-tree runs have no CMake-generated package metadata."""
    path = Path(__file__).resolve().parents[2] / "versions" / (port + ".txt")
    try:
        return path.read_text(encoding="utf-8").strip() or "unknown"
    except OSError:
        return "unknown"


try:
    from port_version import VERSION as PORT_VERSION, CORE_VERSION, BUILD_DAY, BUILD_REV
except ModuleNotFoundError:
    PORT_VERSION = source_version("linux")
    CORE_VERSION = source_version("core")
    BUILD_DAY = BUILD_REV = "unknown"


def port_label():
    return f"Linux({PORT_VERSION})"


def home_rows():
    """Keep native controls in the shared order, excluding unsupported rows/slots."""
    heights = {item.action: item.box[3] for item in ui.HOME_ITEMS}
    header = (ui.TITLE_BOX, ui.VERSION_BOX, ui.THEME_BOX, ui.UPDATE_BOX)
    top = min(box[1] for box in header)
    heights.update(title=max(box[1]+box[3] for box in header) - top,
                   disclaimer=ui.DISCLAIMER_BOX[3], status=ui.STATUS_BOX[3], crash=ui.CRASH_BOX[3])
    for row, gap in zip(ui.HOME_ROWS, ui.HOME_GAPS):
        fields = tuple(name for name in row if name not in ("storage", "resume"))
        if fields:
            yield fields, gap + (top if "title" in fields else 0), heights[fields[0]]


def fit_home_rows(window_height, requested, template):
    """Keep native control heights, sharing remaining space between row padding and gaps."""
    scale = min(1, window_height / ui.HEIGHT)
    gaps = [round(gap * scale) for gap, _ in template]
    extras = [max(0, round(height * scale) - minimum)
              for minimum, (_, height) in zip(requested, template)]
    available = max(0, window_height - sum(requested))
    weights = [value for pair in zip(gaps, extras) for value in pair]
    total = sum(weights)
    if total > available:
        # Cumulative rounding preserves the exact budget without biasing one row.
        used = previous = 0
        fitted = []
        for value in weights:
            used += value
            current = used * available // total
            fitted.append(current - previous)
            previous = current
        gaps, extras = fitted[::2], fitted[1::2]
    return [(gap, minimum + gap + extra)
            for minimum, gap, extra in zip(requested, gaps, extras)]


def about_text():
    return (f"核心 {CORE_VERSION}  ·  {port_label()}\n"
            f"构建日期：{BUILD_DAY}  提交：{BUILD_REV}\n\n" + ui.ABOUT)


def user_dir(env, fallback):
    value = os.environ.get(env, "")
    return Path(value) if value and Path(value).is_absolute() else Path.home() / fallback


def paths():
    return (user_dir("XDG_DATA_HOME", ".local/share") / "pal4",
            user_dir("XDG_STATE_HOME", ".local/state") / "pal4")


def data_path(root):
    root = Path(root).expanduser().absolute()
    child = original_child(root, "gamedata", directory=True)
    return child if child else root


def original_child(root, name, directory=False):
    """Match the player's ASCII-case-insensitive original asset lookup."""
    root = Path(root)
    direct = root / name
    predicate = Path.is_dir if directory else Path.is_file
    if predicate(direct):
        return direct
    try:
        # Original filenames are ASCII. Avoid locale-dependent Unicode matching.
        lower = lambda s: s.translate(str.maketrans("ABCDEFGHIJKLMNOPQRSTUVWXYZ", "abcdefghijklmnopqrstuvwxyz"))
        matches = [p for p in root.iterdir() if lower(p.name) == lower(name)]
    except OSError:
        return None
    return matches[0] if len(matches) == 1 and predicate(matches[0]) else None


def ui_path(source):
    """Find a complete UI in an extracted release or its usual parent folder."""
    if not source:
        return None
    root = Path(source).expanduser().absolute()
    roots = [root]
    try:
        roots += sorted((p for p in root.iterdir() if p.is_dir() and not p.is_symlink()), key=lambda p: p.name)
    except OSError:
        return None
    for base in roots:
        for candidate in (base, base / "mods/openpal4/gamedatas/ui", base / "ui/rmlui"):
            if all((candidate / name).is_file() for name in UI_REQUIRED):
                return candidate
    return None


def missing_files(data, selected_ui=None):
    data = Path(data)
    missing = [name + ".cpk" for name in sorted(CPKS) if not original_child(data, name + ".cpk")]
    missing += [name + "/" for name in DIRS if name != "Music" and not original_child(data, name, directory=True)]
    for name in ("Music", "PALSound"):
        if not original_child(data, name, directory=True) and not original_child(data, name + ".cpk"):
            missing.append(f"{name}/ 或 {name}.cpk")
    root = data.parent
    candidates = [root / "mods/openpal4/gamedatas/ui", root / "ui/rmlui"]
    ui_missing = [[item for item in sorted(UI_REQUIRED) if not (candidate / item).is_file()] for candidate in candidates]
    if all(ui_missing) and not ui_path(selected_ui):
        missing.append("高清界面资源缺少：" + ", ".join(min(ui_missing, key=len)))
    return missing


def import_saves(source, destination):
    """Copy complete numbered slots without replacing any existing slot."""
    source, destination = Path(source), Path(destination)
    if (source / "save").is_dir():
        source = source / "save"
    files = [p for p in source.iterdir() if p.is_file() and not p.is_symlink()
             and re.fullmatch(r"[0-9]{1,4}\.(?:dat|png|bmp|jpg|jpeg)", p.name)]
    slots = {p.stem for p in files if p.suffix == ".dat"}
    if not slots:
        raise ValueError("未找到编号存档（例如 1.dat）。")
    destination.mkdir(parents=True, exist_ok=True)
    copied, skipped = 0, 0
    for slot in sorted(slots):
        group = [p for p in files if p.stem == slot]
        if any((destination / p.name).exists() or (destination / p.name).is_symlink() for p in group):
            skipped += 1
            continue
        created = []
        try:
            for p in group:
                target = destination / p.name
                with p.open("rb") as src, target.open("xb") as dst:
                    created.append(target)
                    shutil.copyfileobj(src, dst)
        except Exception:
            for p in created:
                p.unlink(missing_ok=True)
            raise
        copied += 1
    return copied, skipped


def import_save_package(source, destination):
    with zipfile.ZipFile(source) as archive:
        if not archive.infolist() or not archive.read(archive.infolist()[0]).startswith((SAVE_HEADER + "\n").encode()):
            raise ValueError("请选择 .pal4save 存档包。")
    with tempfile.TemporaryDirectory(prefix="openpal4-saves-") as tmp:
        extracted = Path(tmp) / "extracted"
        verify(source, extracted, include_saves=True)
        return import_saves(extracted, destination)


def make_report(returncode):
    # Normal errors and termination by the user/window manager are not crashes.
    fatal = {getattr(signal, name) for name in ("SIGSEGV", "SIGABRT", "SIGILL", "SIGFPE", "SIGBUS") if hasattr(signal, name)}
    if returncode >= 0 or -returncode not in fatal:
        return None
    return {"schema": 1, "platform": "linux", "version": PORT_VERSION,
            "reportId": secrets.token_hex(16), "crashTimeMs": int(time.time() * 1000),
            "reason": "native", "description": f"Linux player terminated by signal {-returncode}."}


def mix_colors(first, second, amount):
    a = [int(first[i:i + 2], 16) for i in (1, 3, 5)]
    b = [int(second[i:i + 2], 16) for i in (1, 3, 5)]
    return "#" + "".join(f"{round(x + (y - x) * amount):02x}" for x, y in zip(a, b))


def icon_polygons(points):
    polygons, current = [], []
    for x, y in zip(points[::2], points[1::2]):
        if x == -1 and y == -1:
            if len(current) >= 3:
                polygons.append(current)
            current = []
        else:
            current.append((x, y))
    if len(current) >= 3:
        polygons.append(current)
    return polygons


def inside_polygon(x, y, polygon):
    inside = False
    previous = polygon[-1]
    for current in polygon:
        x1, y1 = previous
        x2, y2 = current
        if (y1 > y) != (y2 > y) and x < (x2 - x1) * (y - y1) / (y2 - y1) + x1:
            inside = not inside
        previous = current
    return inside


def theme_icon_ppm(points, foreground, background):
    """Rasterize the shared 24px vector at 4x coverage without external libraries."""
    width, height, samples = 48, 40, 4
    rgb = lambda color: tuple(int(color[i:i + 2], 16) for i in (1, 3, 5))
    fg, bg = rgb(foreground), rgb(background)
    pixels = bytearray(bg * (width * height))
    polygons = icon_polygons(points)
    for y in range(24):
        for x in range(24):
            coverage = sum(any(inside_polygon(x + (sx + .5) / samples, y + (sy + .5) / samples, polygon)
                               for polygon in polygons)
                           for sy in range(samples) for sx in range(samples))
            if coverage:
                offset = ((y + 8) * width + x + 12) * 3
                pixels[offset:offset + 3] = bytes(round(b + (f - b) * coverage / (samples * samples)) for f, b in zip(fg, bg))
    return f"P6\n{width} {height}\n255\n".encode("ascii") + pixels


def post_report(report):
    payload = json.dumps(report, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    request = urllib.request.Request(ENDPOINT, data=payload, headers={"Content-Type": "application/json"}, method="POST")
    with urllib.request.urlopen(request, timeout=20) as response:
        result = json.loads(response.read(65536))
        if response.status != 200 or result.get("reportId") != report["reportId"]:
            raise ValueError("服务器未确认报告编号")


def system_color_scheme(output):
    """Interpret the GNOME color-scheme setting, without guessing from words in a theme name."""
    value = output.strip().strip("'\"").lower()
    if value == "prefer-light":
        return True
    if value == "prefer-dark":
        return False
    if value == "default":
        return True
    return None


class SystemThemeMonitor:
    """Portal first, then gsettings; all desktop communication stays off the UI thread."""
    def __init__(self):
        self.events = queue.Queue()
        self.stopped = threading.Event()
        self.processes = set()
        self.lock = threading.Lock()
        threading.Thread(target=self._portal, daemon=True).start()
        threading.Thread(target=self._gsettings, daemon=True).start()

    def _portal(self):
        try:
            portal = ["gdbus", "call", "--session", "--dest", "org.freedesktop.portal.Desktop",
                      "--object-path", "/org/freedesktop/portal/desktop", "--method",
                      "org.freedesktop.portal.Settings.Read", "org.freedesktop.appearance", "color-scheme"]
            try:
                result = subprocess.run(portal, capture_output=True, text=True, timeout=2, check=False)
                match = re.search(r"uint32\s+([012])\b", result.stdout) if result.returncode == 0 else None
            except (OSError, subprocess.TimeoutExpired):
                match = None
            if match:
                self.events.put(("portal", {"0": None, "1": False, "2": True}[match.group(1)]))
                self._monitor(["gdbus", "monitor", "--session", "--dest", "org.freedesktop.portal.Desktop",
                               "--object-path", "/org/freedesktop/portal/desktop"], portal=True)
        except (OSError, subprocess.TimeoutExpired):
            return

    def _gsettings(self):
        try:
            result = subprocess.run(["gsettings", "get", "org.gnome.desktop.interface", "color-scheme"],
                                    capture_output=True, text=True, timeout=2, check=False)
            if result.returncode == 0:
                self.events.put(("gsettings", system_color_scheme(result.stdout)))
                self._monitor(["gsettings", "monitor", "org.gnome.desktop.interface", "color-scheme"])
        except (OSError, subprocess.TimeoutExpired):
            return

    def _monitor(self, command, portal=False):
        if self.stopped.is_set():
            return
        process = subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, bufsize=1)
        with self.lock:
            self.processes.add(process)
        try:
            if self.stopped.is_set():
                return
            for line in process.stdout:
                if self.stopped.is_set():
                    break
                if portal:
                    if "SettingChanged" not in line or "org.freedesktop.appearance" not in line or "color-scheme" not in line:
                        continue
                    match = re.search(r"uint32\s+([012])\b", line)
                    if match:
                        self.events.put(("portal", {"0": None, "1": False, "2": True}[match.group(1)]))
                elif ":" in line:
                    self.events.put(("gsettings", system_color_scheme(line.split(":", 1)[1])))
        finally:
            if process.poll() is None:
                try:
                    process.terminate()
                except ProcessLookupError:
                    pass
            process.wait()
            process.stdout.close()
            with self.lock:
                self.processes.discard(process)

    def close(self):
        self.stopped.set()
        with self.lock:
            for process in self.processes:
                if process.poll() is None:
                    try:
                        process.terminate()
                    except ProcessLookupError:
                        pass


class Desktop:
    def __init__(self, root):
        self.root = root
        self.update_stopped = threading.Event()
        self.data_home, self.state_home = paths()
        self.config_path = self.data_home / "launcher.json"
        self.report_path = self.state_home / "launcher-crash.json"
        self.config = self.read_json(self.config_path)
        self.report = self.read_json(self.report_path)
        self.theme_mode = ui.theme_mode(self.config.get("theme"))
        self.system_light = False
        self.system_preferences = {"portal": None, "gsettings": None}
        self.colors = ui.palette(self.theme_mode, self.system_light)
        # Tracking colors must not keep closed dialogs alive until the next theme change.
        self.theme_widgets = weakref.WeakKeyDictionary()
        self.icons = []
        self.theme_monitor = SystemThemeMonitor()
        self.set_tk_defaults()
        self.process = None
        imported = self.data_home / "resources/gamedata"
        bundled = Path.cwd() / "PAL4/gamedata"
        default = bundled if bundled.is_dir() and not imported.is_dir() else imported
        self.data = data_path(self.config.get("data", default))
        self.save_directory = self.data_home / "save"
        self.lan = None
        self.lan_error = None
        self.lan_state = {}
        self.lan_dialog = None
        self._lan_paused = False
        self.ui_data = self.config.get("ui_data", "")
        if not ui_path(self.ui_data):
            try:
                installed = self.data_home / "ui" / ("hd-ui-" + hd_ui.pin()["version"])
                self.ui_data = str(installed) if ui_path(installed) else ""
            except (OSError, ValueError, KeyError):
                self.ui_data = ""
        self._open_lan_service()
        root.title(ui.TITLE)
        directory = Path(__file__).resolve().parent
        icon = directory / "openpal4.png"
        if not icon.is_file() and directory.parts[-3:] == ("launcher", "ports", "linux"):
            icon = directory.parents[2] / "assets/branding/openpal4.png"
        if icon.is_file():
            try:
                root.iconphoto(True, tk.PhotoImage(master=root, file=str(icon)))
            except tk.TclError:
                pass  # Older Tk builds can lack PNG support.
        self.style(root, bg="BACKGROUND")
        root.bind("<Destroy>", self.on_destroy, add="+")
        root.after(300, self.check_system_theme)
        root.geometry(f"{ui.WIDTH}x{ui.HEIGHT}")
        root.minsize(800, 600)
        root.columnconfigure(0, weight=1)
        # One frame per visible row keeps tab traversal and geometry in sync.
        rows = {}
        layout = []
        for number, (fields, gap, height) in enumerate(home_rows()):
            row = self.style(tk.Frame(root), bg="BACKGROUND")
            row.grid(row=number, column=0, sticky="nsew")
            layout.append((row, gap, height))
            for column, name in enumerate(fields):
                rows[name] = row, column, len(fields)
        root.rowconfigure(len(layout), weight=1)

        pending_layout = None
        last_layout = None

        def resize(event=None):
            nonlocal pending_layout
            if pending_layout is not None:
                return

            def apply():
                nonlocal pending_layout, last_layout
                pending_layout = None
                width, height = root.winfo_width(), root.winfo_height()
                if width <= 1 or height <= 1:
                    return
                margin = round(ui.MARGIN * min(1, width / ui.WIDTH))
                requested = [row.winfo_reqheight() for row, _, _ in layout]
                fitted = fit_home_rows(height, requested, [(gap, h) for _, gap, h in layout])
                current = (margin, tuple(fitted))
                if current == last_layout:
                    return
                last_layout = current
                for number, ((row, _, _), (gap, minimum)) in enumerate(zip(layout, fitted)):
                    row.grid_configure(padx=margin, pady=(gap, 0))
                    root.rowconfigure(number, minsize=minimum)

            pending_layout = root.after_idle(apply)

        root.bind("<Configure>", resize, add="+")
        for row, _, _ in layout:
            row.bind("<Configure>", resize, add="+")
        resize()
        top = rows["title"][0]
        self.style(tk.Label(top, text=ui.TITLE, font=("sans", 22, "bold")), bg="BACKGROUND", fg="TEXT").pack(side="left", expand=True, anchor="w")
        self.version = self.style(tk.Label(top, text="\n".join(ui.home_versions(CORE_VERSION, "Linux", PORT_VERSION)),
                                           justify="right"), bg="BACKGROUND", fg="MUTED")
        self.version.pack(side="left")
        self.theme_button = self.style(tk.Button(top, command=self.cycle_theme, relief="flat", cursor="hand2", takefocus=True, borderwidth=0, highlightthickness=1, padx=0, pady=0, compound="center"), bg="PANEL", fg="TEXT", activebackground="PANEL", activeforeground="TEXT", highlightbackground="BORDER", highlightcolor="ACCENT")
        for key in ("<KeyPress-space>", "<KeyPress-Return>"):
            self.theme_button.bind(key, self.theme_key)
        self.update_theme_button()
        self.theme_button.pack(side="left", padx=(16, 0))
        self.bundle = Path(__file__).resolve().parent
        self.available = None
        if (self.bundle / "OpenPAL4").is_file() and (self.bundle / "port_version.py").is_file():
            self.update_button = self.style(tk.Button(top, text="检查更新", command=self.check_update,
                relief="flat", cursor="hand2"), bg="PANEL", fg="TEXT", activebackground="HOVER", activeforeground="ON_HOVER")
            self.update_button.pack(side="left", padx=(12, 0))
            root.after_idle(lambda: self.check_update(automatic=True))
        self.style(tk.Label(rows["disclaimer"][0], text=ui.DISCLAIMER, wraplength=640, justify="left"),
                   bg="BACKGROUND", fg="MUTED").pack(side="left")
        actions = {"play": self.play, "settings": self.settings, "data": self.data_manager,
                   "about": self.about, "help": self.help, "exit": root.destroy}
        self.home_buttons = {}
        for item in ui.HOME_ITEMS:
            parent, column, count = rows[item.action]
            parent.columnconfigure(column, weight=1, uniform="actions")
            callback = actions[item.action]
            if item.footer:
                button = self.style(tk.Button(parent, text=item.title, command=callback, relief="flat",
                                    cursor="hand2", takefocus=True, font=("sans", 14, "bold"), pady=12),
                                    bg="PANEL", fg="TEXT", activebackground="HOVER", activeforeground="ON_HOVER",
                                    highlightcolor="ACCENT", highlightbackground="BORDER")
                button.bind("<Return>", lambda event, b=button: b.invoke())
            else:
                button = self.home_card(parent, item, callback)
            gap = (ui.FOOTER_GAP if item.footer else ui.COLUMN_GAP) // 2
            button.grid(row=0, column=column, sticky="nsew",
                        padx=(gap if column else 0, gap if column+1 < count else 0))
            parent.rowconfigure(0, weight=1)
            self.home_buttons[item.action] = button
        body = rows["status"][0]
        body.columnconfigure(1, weight=1)
        self.status = self.style(tk.Label(body, justify="left", anchor="w", wraplength=ui.STATUS_BOX[2]), bg="BACKGROUND", fg="TEXT")
        self.status.grid(row=0, column=0, columnspan=2, sticky="ew")
        body.bind("<Configure>", lambda e: self.status.configure(wraplength=max(1, e.width-4)))
        self.details_button = self.style(tk.Button(body, text="查看缺失文件详情", command=self.show_missing, relief="flat", cursor="hand2"), bg="PANEL", fg="TEXT", activebackground="HOVER", activeforeground="ON_HOVER")
        ui_actions = self.style(tk.Frame(body), bg="BACKGROUND")
        ui_actions.grid(row=1, column=1, sticky="e", pady=(6, 0))
        self.ui_buttons = []
        for label, action in (("下载并安装高清界面", self.download_ui),
                              ("选择高清 ZIP", self.choose_ui_zip), ("选择目录", self.choose_ui)):
            button = self.style(tk.Button(ui_actions, text=label, command=action, relief="flat",
                                          cursor="hand2"), bg="PANEL", fg="TEXT",
                                activebackground="HOVER", activeforeground="ON_HOVER")
            button.pack(side="left", padx=(6, 0))
            self.ui_buttons.append(button)
        self.upload_button = self.style(tk.Button(rows["crash"][0], text=ui.UPLOAD, command=self.upload, relief="flat"), bg="WARNING_PANEL", fg="TEXT", activebackground="WARNING_PULSE", activeforeground="TEXT")
        if self.report:
            self.upload_button.grid(row=0, column=0, sticky="w")
            self.pulse()
        self.refresh()
        root.after(1000, self.poll_lan)
        self.home_buttons["play"].focus_set()

    def _lan_locations(self):
        root = self.data.parent if self.data.name.casefold() == "gamedata" else self.data
        return root, self.save_directory, self.state_home / "lan"

    def _open_lan_service(self):
        self._lan_ui = self.ui_data
        try:
            self.lan = lan_service.LanService(*self._lan_locations(), name=socket.gethostname(),
                                              ui_directory=ui_path(self.ui_data))
            self.lan_state = self.lan.state()
            self.lan_error = None
        except (OSError, RuntimeError, ValueError) as error:
            self.lan = None
            self.lan_error = str(error)
            self.lan_state = {}

    def _pause_lan(self):
        if self.lan and not self._lan_paused:
            try:
                self.lan.pause()
                self._lan_paused = True
            except (OSError, RuntimeError) as error:
                self.lan_error = str(error)
                raise

    def _resume_lan(self):
        if self.lan and self._lan_paused:
            try:
                self.lan.resume()
                self._lan_paused = False
            except (OSError, RuntimeError) as error:
                self.lan_error = str(error)
                self.refresh()

    def poll_lan(self):
        if not self.root.winfo_exists():
            return
        if self.lan:
            try:
                state = self.lan.state()
                # Apply a changed standalone UI only between sessions.
                if (self._lan_ui != self.ui_data and not self._lan_paused
                        and not self.lan_dialog and not state.get("busy")):
                    self.lan.close()
                    self._open_lan_service()
                    state = self.lan_state
                if state != self.lan_state:
                    self.lan_state = state
                    if not state.get("busy"):
                        self.data = data_path(self.data)
                    self.refresh()
                self.lan_error = None
            except (OSError, RuntimeError, ValueError) as error:
                self.lan_error = str(error)
        self.root.after(1000, self.poll_lan)

    def open_lan(self):
        if self.lan_dialog and self.lan_dialog.window.winfo_exists():
            self.lan_dialog.window.lift()
            return
        self.lan_dialog = LanDialog(self)

    def home_card(self, parent, item, callback):
        primary = item.action == "play"
        background = "PRIMARY" if primary else "PANEL"
        card = self.style(tk.Frame(parent, highlightthickness=2, padx=20, pady=16,
                                   takefocus=True, cursor="hand2"), bg=background,
                          highlightbackground="BORDER", highlightcolor="ACCENT")
        icon = self.style(tk.Canvas(card, width=48, height=48, highlightthickness=0,
                                    takefocus=False, cursor="hand2"), bg=background)
        icon.pack(side="left", padx=(0, 18))
        self.draw_icon(icon, item.action)
        self.icons.append((icon, item.action))
        labels = self.style(tk.Frame(card, cursor="hand2"), bg=background)
        labels.pack(side="left", fill="x", expand=True)
        title = self.style(tk.Label(labels, text=item.title, font=("sans", 16, "bold"), cursor="hand2"),
                           bg=background, fg="ON_PRIMARY" if primary else "TEXT")
        title.pack(anchor="w")
        hint = self.style(tk.Label(labels, text=item.hint, wraplength=item.box[2]-110, justify="left", cursor="hand2"),
                          bg=background, fg="ON_PRIMARY" if primary else "MUTED")
        hint.pack(anchor="w", pady=(4, 0))
        labels.bind("<Configure>", lambda e: hint.configure(wraplength=max(1, e.width-4)))

        def activate(event):
            card.focus_set()
            callback()
            return "break"

        for widget in (card, icon, labels, title, hint):
            widget.bind("<Button-1>", activate)
        for key in ("<Return>", "<space>"):
            card.bind(key, activate)
        return card

    def check_update(self, automatic=False):
        if self.available:
            self.offer_update()
            return
        self.update_button.configure(state="disabled", text="检查中…")
        def checked(info, error):
            self.available = info
            if info:
                label = f"更新至核心 {info['coreVersion']} / Linux {info['portVersion']}"
            else:
                label = "检查更新"
            self.update_button.configure(state="normal", text=label)
            if not automatic:
                if info:
                    self.offer_update()
                else:
                    self.show_text("检查更新", error or "已是最新版本。")
        self.update_job(lambda: linux_update.check(PORT_VERSION, self.update_stopped.is_set,
                                                   current_core=CORE_VERSION), checked)

    def update_job(self, task, done):
        results = queue.Queue()
        def worker():
            try:
                results.put((task(), None))
            except Exception as error:
                results.put((None, str(error)))
        def poll():
            try:
                result, error = results.get_nowait()
            except queue.Empty:
                self.root.after(150, poll)
                return
            done(result, error)
        threading.Thread(target=worker, daemon=True).start()
        self.root.after(150, poll)

    def offer_update(self):
        if (self.process and self.process.poll() is None) or getattr(self, "ui_working", False):
            self.show_text("暂时不能更新", "请先退出游戏或等待高清界面安装完成。")
            return
        info = self.available
        notes = info.get("releaseNotes", "").strip()
        prompt = (f"核心 {CORE_VERSION} → {info['coreVersion']} · Linux {PORT_VERSION} → {info['portVersion']} · "
                  f"{info['size'] / 1048576:.1f} MiB\n"
                  f"{notes[:360]}\n\n下载、校验并安装后将重启启动器。游戏资源、存档和设置不变。")
        if not self.confirm("安装 Linux 更新？", prompt):
            return
        dialog = self.style(tk.Toplevel(self.root), bg="BACKGROUND")
        dialog.title("正在更新 OpenPAL4")
        dialog.transient(self.root)
        dialog.protocol("WM_DELETE_WINDOW", lambda: None)
        self.style(tk.Label(dialog, text="正在下载并校验，安装后将自动重启。", padx=36, pady=28),
                   bg="BACKGROUND", fg="TEXT").pack()
        dialog.grab_set()
        self.root.protocol("WM_DELETE_WINDOW", lambda: None)
        def installed(_, error):
            if not error:
                self.root.destroy()
                return
            dialog.destroy()
            self.root.protocol("WM_DELETE_WINDOW", self.root.destroy)
            self.available = None
            self.update_button.configure(text="重新检查更新")
            self.show_text("更新失败", error)
        self.update_job(lambda: linux_update.install(self.bundle, PORT_VERSION, info, self.update_stopped.is_set,
                                                      current_core=CORE_VERSION), installed)

    def style(self, widget, **roles):
        self.theme_widgets[widget] = roles
        widget.configure(**{option: getattr(self.colors, role) for option, role in roles.items()})
        return widget

    def set_tk_defaults(self):
        # Tk's own file choosers create their widgets internally. Native desktop
        # portals, where used by Tk, remain controlled by the operating system.
        for option, role in (("background", "BACKGROUND"), ("foreground", "TEXT"),
                             ("activeBackground", "HOVER"), ("activeForeground", "ON_HOVER"),
                             ("selectBackground", "ACCENT"), ("selectForeground", "ON_ACCENT"),
                             ("troughColor", "PANEL"), ("insertBackground", "TEXT")):
            self.root.option_add("*" + option, getattr(self.colors, role))

    def apply_theme(self):
        self.colors = ui.palette(self.theme_mode, self.system_light)
        self.set_tk_defaults()
        for widget, roles in self.theme_widgets.items():
            if widget.winfo_exists():
                widget.configure(**{option: getattr(self.colors, role) for option, role in roles.items()})
        for canvas, action in self.icons:
            if canvas.winfo_exists():
                self.draw_icon(canvas, action)
        self.update_theme_button()
        self.refresh_status_color()

    def update_theme_button(self):
        points = ui.theme_icon(self.theme_mode)
        image = theme_icon_ppm(points, self.colors.TEXT, self.colors.PANEL)
        self.theme_image = tk.PhotoImage(data=image, format="PPM", master=self.root)
        self.theme_button.configure(image=self.theme_image,
                                    text=ui.THEME_AUTO if not points else ui.theme_label(self.theme_mode),
                                    compound="center" if not points else "none")

    def theme_key(self, event):
        self.cycle_theme()
        return "break"

    def refresh_status_color(self):
        self.status.configure(fg=self.colors.TEXT if self.missing else self.colors.ACCENT)

    def cycle_theme(self):
        self.theme_mode = ui.next_theme(self.theme_mode)
        self.config["theme"] = self.theme_mode
        try:
            self.write_json(self.config_path, self.config)
        except OSError as error:
            self.show_text("保存主题失败", str(error))
        self.apply_theme()

    def check_system_theme(self):
        changed = False
        while True:
            try:
                source, value = self.theme_monitor.events.get_nowait()
            except queue.Empty:
                break
            self.system_preferences[source] = value
            portal = self.system_preferences["portal"]
            fallback = self.system_preferences["gsettings"]
            # Portal no-preference defers to GNOME; absent services use dark.
            light = (portal if portal is not None else fallback) is True
            if light != self.system_light:
                self.system_light = light
                changed = True
        if changed and self.theme_mode == 0:
            self.apply_theme()
        self.root.after(300, self.check_system_theme)

    def on_destroy(self, event):
        if event.widget is self.root:
            self.update_stopped.set()
            self.theme_monitor.close()
            if self.lan:
                self.lan.close()
                self.lan = None

    def draw_icon(self, canvas, action):
        canvas.delete("all")
        color = self.colors.ON_PRIMARY if action == "play" else self.colors.ACCENT
        if action == "play":
            canvas.create_polygon(8, 4, 8, 44, 41, 24, fill=color, outline="")
        elif action == "settings":
            for y, x in ((10, 15), (24, 31), (38, 15)):
                canvas.create_line(3, y, 45, y, fill=color, width=3)
                canvas.create_oval(x-5, y-5, x+5, y+5, fill=self.colors.PANEL, outline=color, width=3)
        elif action == "data":
            canvas.create_line(3, 39, 3, 9, 17, 9, 22, 14, 43, 14, 39, 39, 3, 39, fill=color, width=3, joinstyle="round")
            canvas.create_line(3, 39, 9, 20, 43, 20, fill=color, width=3)

    @staticmethod
    def read_json(path):
        try:
            value = json.loads(path.read_text(encoding="utf-8"))
            return value if isinstance(value, dict) else {}
        except (OSError, ValueError):
            return {}

    @staticmethod
    def write_json(path, value):
        path.parent.mkdir(parents=True, exist_ok=True)
        temp = path.with_name(path.name + ".tmp")
        temp.write_text(json.dumps(value, ensure_ascii=False), encoding="utf-8")
        temp.replace(path)

    def refresh(self):
        self.missing = missing_files(self.data, self.ui_data)
        text = ("游戏数据尚未就绪，请查看缺失文件详情。" if self.missing else "游戏数据已就绪") + "\n" + str(self.data)
        if self.lan_state:
            peers = self.lan_state.get("peers", [])
            paired = sum(bool(peer.get("paired")) for peer in peers)
            pending = self.lan_state.get("pairingCode")
            text += f"\n局域网：{'已启用' if self.lan_state.get('enabled') else '未启用'}，已配对 {paired} 台设备"
            if pending:
                text += f"；配对请求来自 {self.lan_state.get('pairingName') or '另一台设备'}，请打开局域网配对并核对六码"
        elif self.lan_error:
            text += "\n局域网服务不可用：" + self.lan_error
        self.status.configure(text=text)
        self.refresh_status_color()
        if self.missing:
            self.details_button.grid(row=1, column=0, sticky="w", pady=(6, 0))
        else:
            self.details_button.grid_remove()

    def show_missing(self):
        self.show_text("资源不完整", "游戏目录：" + str(self.data) + "\n\n缺少：\n" + "\n".join(self.missing) + "\n\n高清界面可在首页下载并安装，也可选择官方 ZIP 或解压目录。")

    def show_text(self, title, text):
        dialog = self.style(tk.Toplevel(self.root), bg="BACKGROUND")
        dialog.title(title)
        dialog.geometry("760x500")
        dialog.minsize(480, 300)
        area = self.style(scrolledtext.ScrolledText(dialog, wrap="word", padx=16, pady=16, font=("sans", 11)), bg="BACKGROUND", fg="TEXT", insertbackground="TEXT")
        self.style(area.frame, bg="BACKGROUND")
        self.style(area.vbar, bg="PANEL", troughcolor="BACKGROUND", activebackground="HOVER")
        area.pack(fill="both", expand=True)
        area.insert("1.0", text)
        area.configure(state="disabled")

    def confirm(self, title, text):
        dialog = self.style(tk.Toplevel(self.root), bg="BACKGROUND")
        dialog.title(title)
        dialog.transient(self.root)
        dialog.resizable(False, False)
        result = [False]
        self.style(tk.Label(dialog, text=text, wraplength=520, justify="left", padx=24, pady=24), bg="BACKGROUND", fg="TEXT").pack(fill="both")
        buttons = self.style(tk.Frame(dialog, padx=20, pady=10), bg="BACKGROUND")
        buttons.pack(fill="x")
        def finish(value):
            result[0] = value
            dialog.destroy()
        for text, value in (("确定", True), ("取消", False)):
            self.style(tk.Button(buttons, text=text, command=lambda v=value: finish(v), width=12), bg="PANEL", fg="TEXT", activebackground="HOVER", activeforeground="ON_HOVER").pack(side="left", padx=4)
        dialog.protocol("WM_DELETE_WINDOW", lambda: finish(False))
        dialog.grab_set()
        self.root.wait_window(dialog)
        return result[0]

    def data_manager(self):
        dialog = self.style(tk.Toplevel(self.root), bg="BACKGROUND")
        dialog.title(next(item.title for item in ui.HOME_ITEMS if item.action == "data"))
        dialog.transient(self.root)
        dialog.resizable(False, False)

        def finish(action=None):
            # Return focus while Tk still owns it. Destroying an active
            # toplevel first can leave X11 with no focused application.
            dialog.grab_release()
            self.home_buttons["data"].focus_set()
            dialog.destroy()
            if action:
                action()
            return "break"

        for index, (saves, label) in enumerate(ui.DATA_CHOICES):
            action = self.choose_saves if saves else self.choose_data
            button = self.style(tk.Button(dialog, text=label, command=lambda fn=action: finish(fn),
                                width=28, pady=10, cursor="hand2", takefocus=True, relief="flat"),
                                bg="PANEL", fg="TEXT", activebackground="HOVER", activeforeground="ON_HOVER",
                                highlightcolor="ACCENT", highlightbackground="BORDER")
            button.pack(padx=20, pady=10)
            button.bind("<Return>", lambda event, fn=action: finish(fn))
            if not index:
                button.focus_set()
        lan_button = self.style(tk.Button(dialog, text="局域网配对与同步", command=lambda: finish(self.open_lan),
                                         width=28, pady=10, cursor="hand2", takefocus=True, relief="flat"),
                                bg="PANEL", fg="TEXT", activebackground="HOVER", activeforeground="ON_HOVER",
                                highlightcolor="ACCENT", highlightbackground="BORDER")
        lan_button.pack(padx=20, pady=10)
        dialog.protocol("WM_DELETE_WINDOW", finish)
        dialog.bind("<Escape>", lambda event: finish())
        dialog.grab_set()

    def choose_data(self):
        selected = filedialog.askdirectory(title="选择游戏根目录或 gamedata 目录")
        if selected:
            self._pause_lan()
            if self.lan:
                self.lan.close()
                self.lan = None
            self.data = data_path(selected)
            self.config["data"] = str(self.data)
            try:
                self.write_json(self.config_path, self.config)
            except OSError as error:
                self.show_text("保存目录失败", str(error))
            self._open_lan_service()
            self._lan_paused = False
            self.refresh()

    def choose_saves(self):
        package = self.confirm("导入存档", "选择 .pal4save 存档包？\n选择“取消”可直接选择原游戏存档目录。")
        source = (filedialog.askopenfilename(title="选择 .pal4save", filetypes=[("OpenPAL4 存档包", "*.pal4save")])
                  if package else filedialog.askdirectory(title="选择原游戏存档目录或包含 save 的目录"))
        if source:
            try:
                operation = import_save_package if package else import_saves
                self._pause_lan()
                try:
                    copied, skipped = operation(source, self.save_directory)
                finally:
                    self._resume_lan()
                self.show_text("导入存档", f"已导入 {copied} 个存档，跳过 {skipped} 个已有存档，未覆盖原文件。")
            except (OSError, RuntimeError, ValueError, zipfile.BadZipFile) as error:
                self.show_text("导入存档失败", str(error))

    def choose_ui(self):
        selected = filedialog.askdirectory(title="选择高清界面解压目录")
        if not selected:
            return
        resolved = ui_path(selected)
        if not resolved:
            self.show_text("高清界面不完整", "未找到完整的高清界面。请选择解压后的目录。")
            return
        self.set_ui(resolved)

    def set_ui(self, resolved):
        self.ui_data = str(resolved)
        self.config["ui_data"] = self.ui_data
        try:
            self.write_json(self.config_path, self.config)
        except OSError as error:
            self.show_text("保存目录失败", str(error))
        self.refresh()

    def ui_job(self, operation):
        if getattr(self, "ui_working", False):
            return
        self.ui_working = True
        for button in self.ui_buttons:
            button.configure(state="disabled")
        self.ui_buttons[0].configure(text="正在获取并校验…")
        results = queue.Queue()
        def worker():
            try:
                results.put((operation(), None))
            except Exception as error:
                results.put((None, str(error)))
        def poll():
            try:
                result, error = results.get_nowait()
            except queue.Empty:
                self.root.after(200, poll)
                return
            self.ui_working = False
            self.ui_buttons[0].configure(text="下载并安装高清界面")
            for button in self.ui_buttons:
                button.configure(state="normal")
            if error:
                self.show_text("高清界面安装失败", error)
            else:
                self.set_ui(result)
                self.show_text("高清界面已安装", str(result))
        threading.Thread(target=worker, daemon=True).start()
        self.root.after(200, poll)

    def choose_ui_zip(self):
        selected = filedialog.askopenfilename(title="选择官方高清界面 ZIP", filetypes=[("ZIP 文件", "*.zip")])
        if selected:
            self.ui_job(lambda: hd_ui.install(selected, self.data_home / "ui"))

    def download_ui(self):
        self.ui_job(lambda: hd_ui.download_and_install(self.data_home / "ui", self.update_stopped.is_set))

    def play(self, *, settings=False):
        if self.process and self.process.poll() is None:
            return
        selected_ui = ui_path(getattr(self, "ui_data", ""))
        missing = missing_files(self.data, selected_ui)
        if missing:
            self.missing = missing
            self.show_missing()
            return
        exe = Path(__file__).resolve().with_name("pal4-linux-vulkan")
        try:
            self._pause_lan()
            env = os.environ.copy()
            env["PAL4_LAUNCHER_SETTINGS"] = "1" if settings else "0"
            args = [str(exe), "--data", str(self.data)]
            if selected_ui:
                args += ["--rmlui-data", str(selected_ui)]
            self.process = subprocess.Popen(args, cwd=exe.parent, env=env)
            self.root.after(500, self.poll)
        except (OSError, RuntimeError) as error:
            self._resume_lan()
            self.show_text("启动失败", str(error))

    def poll(self):
        code = self.process.poll()
        if code is None:
            self.root.after(500, self.poll)
            return
        self._resume_lan()
        report = make_report(code)
        if report and not self.report:
            self.report = report
            try:
                self.write_json(self.report_path, report)
            except OSError as error:
                self.show_text("保存错误报告失败", str(error))
            self.upload_button.grid(row=0, column=0, sticky="w")
            self.pulse()
        elif code > 0 and not report:
            self.show_text("游戏已退出", f"游戏退出码：{code}。请查看日志排查。")

    def pulse(self):
        if self.report:
            phase = time.monotonic() * 1000 / ui.PULSE_MS
            amount = .25 + .55 * (1 - math.cos(2 * math.pi * phase)) / 2
            self.upload_button.configure(bg=mix_colors(self.colors.WARNING_PANEL, self.colors.WARNING_PULSE, amount))
            self.root.after(75, self.pulse)

    def upload(self):
        if not self.report or not self.confirm("上传错误报告", "仅在确认后上传本次崩溃的信号、时间和版本；不会自动上传日志或存档。是否上传？"):
            return
        report = self.report
        self.upload_button.configure(state="disabled")
        def send():
            try:
                post_report(report)
                result = None
            except Exception as error:
                result = str(error)
            self.root.after(0, lambda: self.upload_done(report, result))
        threading.Thread(target=send, daemon=True).start()

    def upload_done(self, report, error):
        self.upload_button.configure(state="normal")
        if error:
            self.show_text("上传失败", error + "\n报告已保留，可稍后重试。")
        else:
            if self.report == report:
                self.report = {}
                self.report_path.unlink(missing_ok=True)
                self.upload_button.grid_remove()
            self.show_text("上传完成", "崩溃记录已上传，报告编号：" + report["reportId"])

    def settings(self):
        self.play(settings=True)

    def about(self):
        dialog = self.style(tk.Toplevel(self.root), bg="BACKGROUND")
        dialog.title(ui.ABOUT_LABEL)
        dialog.configure(padx=20, pady=16)
        dialog.geometry("760x620")
        area = self.style(scrolledtext.ScrolledText(dialog, wrap="word", font=("sans", 11), relief="flat"), bg="BACKGROUND", fg="TEXT", insertbackground="TEXT")
        self.style(area.frame, bg="BACKGROUND")
        self.style(area.vbar, bg="PANEL", troughcolor="BACKGROUND", activebackground="HOVER")
        area.pack(fill="both", expand=True)
        area.insert("1.0", about_text())
        area.configure(state="disabled")
        for label, url in (("GitHub", ui.GITHUB), ("CNB", ui.CNB)):
            self.style(tk.Button(dialog, text=label, command=lambda target=url: webbrowser.open(target)), bg="PRIMARY", fg="ON_PRIMARY", activebackground="HOVER", activeforeground="ON_HOVER").pack(side="left", padx=(0, 8), pady=(12, 0))
        def copy_qq():
            dialog.clipboard_clear()
            dialog.clipboard_append(ui.QQ)
            dialog.update()
        self.style(tk.Button(dialog, text="复制 QQ 群号", command=copy_qq), bg="PRIMARY", fg="ON_PRIMARY", activebackground="HOVER", activeforeground="ON_HOVER").pack(side="left", pady=(12, 0))

    def help(self):
        self.show_text(ui.HELP_LABEL, ui.DESKTOP_HELP +
                       "\n\n缺少高清界面时，点击「下载并安装高清界面」。也可选择官方 ZIP 或解压后的目录。"
                       "\n游戏中按 F10 打开辅助面板，包含问题反馈、帧率、自动剧情和调试功能。")


def run(root):
    Desktop(root)
    ready = os.environ.pop(linux_update.READY_FD, None)
    if ready is not None:
        def notify():
            with os.fdopen(int(ready), "wb") as pipe:
                pipe.write(b"1")
        root.after_idle(notify)
    root.mainloop()
