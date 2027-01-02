"""Exercise the installed launcher's path and import rules without opening a window."""
import hashlib
import io
import json
import os
from pathlib import Path
import sys
import tempfile
import tarfile
import unittest
from unittest.mock import Mock, patch
import zipfile
import signal
import queue

repo = Path(__file__).resolve().parents[4]
sys.path[:0] = [str(repo / "launcher/ports/linux"), str(repo / "tools/portable")]
import launch
import linux_update as updates
import hd_ui
import lan_service
import pal4_data_package as package
try:
    import desktop
except ModuleNotFoundError as error:
    if error.name != "tkinter":
        raise
    desktop = None


class LinuxLauncher(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name)
        self.data = self.home / "user data"
        self.root = self.data / "pal4/resources"
        self.source = self.home / "资源.pal4data"
        env = patch.dict(os.environ, HOME=str(self.home), XDG_DATA_HOME=str(self.data),
                         XDG_CONFIG_HOME=str(self.home / "config"), XDG_STATE_HOME=str(self.home / "state"))
        env.start()
        self.addCleanup(env.stop)
        home = patch.object(Path, "home", return_value=self.home)
        home.start()
        self.addCleanup(home.stop)

    def make_package(self, ui=True, corrupt=False):
        names = [f"gamedata/{s}.cpk" for s in sorted(package.CPKS)]
        names += [f"gamedata/{d}/test.bin" for d in (*package.DIRS, "PALSound")]
        if ui:
            names += [package.UI_PREFIX + name for name in sorted(package.UI_REQUIRED)]
        names.append("save/0.dat")
        digest = hashlib.sha256(b"x").hexdigest()
        manifest = package.HEADER + "\n" + "".join(f"1\t{digest}\t{name}\n" for name in names)
        with zipfile.ZipFile(self.source, "w") as archive:
            archive.writestr(package.MANIFEST, manifest)
            for name in names:
                archive.writestr(name, b"y" if corrupt and name == "save/0.dat" else b"x")

    @unittest.skipIf(desktop is None, "Tk unavailable")
    def test_lan_pairing_buttons_during_busy_handshake(self):
        dialog = Mock()
        dialog.closed = False
        dialog.state = {"enabled": True, "pairingCode": "012345", "busy": True}
        desktop.LanDialog.update_buttons(dialog)
        dialog.accept_button.configure.assert_called_once_with(state="normal")
        dialog.reject_button.configure.assert_called_once_with(state="normal")
        dialog.fetch_button.configure.assert_called_once_with(state="disabled")

    @unittest.skipIf(desktop is None, "Tk unavailable")
    def test_lan_transfer_display(self):
        from lan_dialog import transfer_progress, peer_rows
        self.assertEqual(transfer_progress({"busy": True, "total": 0}), (0, ""))
        self.assertEqual(transfer_progress({"busy": True, "done": 5, "total": 4}), (1, "100%"))
        self.assertEqual(transfer_progress({"busy": False, "done": 5, "total": 5}), (0, ""))
        self.assertEqual(peer_rows([{"id": "peer", "name": "设备\n一", "paired": True}]),
                         [("peer", "设备 一", "未发现地址", "已配对")])

    @unittest.skipIf(desktop is None or (sys.platform != "win32" and not os.environ.get("DISPLAY")),
                     "requires Tk and a display")
    def test_lan_dialog_theme_selection_and_pairing(self):
        import tkinter as tk
        import weakref
        root = tk.Tk()
        root.withdraw()
        self.addCleanup(root.destroy)
        app = desktop.Desktop.__new__(desktop.Desktop)
        app.root, app.lan, app.lan_error, app.lan_state = root, Mock(), None, {}
        app.colors = desktop.ui.palette(2, False)
        app.theme_widgets = weakref.WeakKeyDictionary()
        original = tk.Toplevel

        def hidden(parent):
            window = original(parent)
            window.withdraw()
            return window

        with patch.object(tk, "Toplevel", side_effect=hidden):
            view = desktop.LanDialog(app)
        self.addCleanup(view.close)
        first = {"id": "a", "name": "A", "paired": True, "address": "192.168.0.15"}
        second = {"id": "b", "name": "B", "paired": False}
        view.render({"enabled": True, "peers": [first, second]})
        view.peers.selection_set("a")
        view.render({"enabled": True, "peers": [second, first]})
        self.assertEqual(view.selected_peer(), "a")
        self.assertEqual(view.sync_button.winfo_manager(), "grid")
        self.assertFalse(view.pair_button.winfo_manager())
        app.colors = desktop.ui.palette(1, False)
        view.render({"enabled": True, "peers": [second]})
        self.assertIsNone(view.selected_peer())
        self.assertEqual(view.tree_style.lookup("Lan.Treeview", "background"), app.colors.PANEL)
        view.peers.selection_set("b")
        view.update_buttons()
        self.assertEqual(view.pair_button.winfo_manager(), "grid")
        self.assertFalse(view.sync_button.winfo_manager())
        view.render({"enabled": True, "pairingCode": "012345", "busy": True})
        self.assertEqual(view.code.cget("text"), "012  345")
        self.assertFalse(view.devices.winfo_manager())
        app.lan.state.return_value = {"enabled": True, "busy": True, "done": 3, "total": 4}
        view.accept_button.invoke()
        app.lan.confirm.assert_called_once_with(True, "012345")
        self.assertEqual(view.percent.cget("text"), "75%")
        self.assertTrue(view.cancel_button.winfo_manager())
        self.assertFalse(view.pairing.winfo_manager())
        root.update_idletasks()
        self.assertFalse(view.window.winfo_ismapped())

    def test_lan_ctypes_adapter_marshals_state_and_actions(self):
        class Function:
            def __init__(self, result=0):
                self.result = result
                self.calls = []
            def __call__(self, *args):
                self.calls.append(args)
                return self.result

        library = type("Library", (), {})()
        functions = {name: Function(result) for name, result in (
            ("pal4_lan_create", 123), ("pal4_lan_create_error", b""),
            ("pal4_lan_state_json", b'{"enabled":true,"peers":[]}'),
            ("pal4_lan_last_error", b"operation failed"),
            ("pal4_lan_configure", 0), ("pal4_lan_discover", 0),
            ("pal4_lan_pair", 0), ("pal4_lan_confirm", 0),
            ("pal4_lan_forget", 0), ("pal4_lan_fetch_data", 0),
            ("pal4_lan_sync", 0), ("pal4_lan_cancel", 0),
            ("pal4_lan_pause", 0), ("pal4_lan_resume", 0),
            ("pal4_lan_destroy", None),
        )}
        for name, function in functions.items():
            setattr(library, name, function)
        with patch.object(lan_service.ctypes, "CDLL", return_value=library):
            service = lan_service.LanService(self.root, self.data / "save", self.home / "lan", "测试机", ui_directory=self.home / "ui")
            self.assertEqual(service.state(), {"enabled": True, "peers": []})
            service.configure(True, False, True)
            service.discover()
            service.pair("peer-1")
            service.confirm(True, "029182")
            service.fetch_data("peer-1")
            service.sync("peer-1")
            service.cancel()
            service.pause()
            service.resume()
            service.close()
        self.assertEqual(functions["pal4_lan_create"].calls[0],
                         (str(self.root).encode(), str(self.data / "save").encode(),
                          str(self.home / "lan").encode(), "测试机".encode(), str(self.home / "ui").encode()))
        self.assertEqual(functions["pal4_lan_configure"].calls[0][1:], (1, 0, 1))
        self.assertEqual(functions["pal4_lan_confirm"].calls[0][1:], (1, b"029182"))
        self.assertEqual(functions["pal4_lan_pair"].calls[0][1], b"peer-1")
        self.assertIsNone(service.handle)

    def test_render_scale_command_line_reaches_native_player(self):
        with patch.object(os, "execv") as execute:
            launch.launch(["--render-scale-percent", "75"])
            self.assertEqual(execute.call_args.args[1][1:], ["--render-scale-percent", "75"])

    def test_import_then_use_directory_without_replacing_saves(self):
        self.make_package()
        save = self.data / "pal4/save/0.dat"
        save.parent.mkdir(parents=True)
        save.write_bytes(b"existing")
        with patch.object(os, "execv") as execute:
            for source in (self.source, self.root, self.root / "gamedata"):
                launch.launch([str(source), "--fullscreen"])
                self.assertEqual(execute.call_args.args[1][1:],
                                 ["--data", str(self.root / "gamedata"), "--fullscreen"])
            with self.assertRaises(FileExistsError):
                launch.launch([str(self.source)])
            self.assertEqual(execute.call_count, 3)
        self.assertFalse((self.root / "save").exists())
        self.assertEqual(save.read_bytes(), b"existing")

    def test_incomplete_ui_or_bad_digest_never_published(self):
        for options in (dict(ui=False), dict(corrupt=True)):
            self.make_package(**options)
            with self.assertRaises(ValueError):
                launch.import_package(self.source)
            self.assertFalse(self.root.exists())

    def test_relative_xdg_uses_home_and_ambiguous_input_is_rejected(self):
        self.make_package()
        with patch.dict(os.environ, XDG_DATA_HOME="relative"):
            self.assertEqual(launch.import_package(self.source),
                             self.home / ".local/share/pal4/resources/gamedata")
        with self.assertRaises(ValueError):
            launch.launch([str(self.source), "--data", "other"])

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_port_version_is_independent_of_core(self):
        for port in ("core", "linux"):
            expected = (repo / "launcher/versions" / (port + ".txt")).read_text(encoding="utf-8").strip()
            self.assertEqual(desktop.source_version(port), expected)
        with patch.object(desktop, "PORT_VERSION", "dev"), patch.object(desktop, "CORE_VERSION", "9.8.7"):
            self.assertEqual(desktop.port_label(), "Linux(dev)")
            self.assertIn("核心 9.8.7", desktop.about_text())
            self.assertIn("Linux(dev)", desktop.about_text())
            self.assertEqual(desktop.make_report(-signal.SIGSEGV)["version"], "dev")

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_home_rows_follow_template_order_and_gaps(self):
        ui = desktop.ui
        rows = (ui.HOME_ROWS[0], ("disclaimer",), ("resume",), ("status",), ("data",),
                ("settings", "play"), ("crash",), ("exit", "about", "help"))
        with patch.object(ui, "HOME_ROWS", rows), patch.object(ui, "HOME_GAPS", tuple(range(len(rows)))):
            layout = list(desktop.home_rows())
        self.assertEqual(layout[0][0], ("title", "version", "theme", "update"))
        self.assertEqual([fields for fields, _, _ in layout[1:]], [rows[1], *rows[3:]])
        self.assertEqual([gap for _, gap, _ in layout[1:]], [1, 3, 4, 5, 6, 7])
        self.assertEqual(layout[2][2], ui.STATUS_BOX[3])
        self.assertEqual(layout[-2][2], ui.CRASH_BOX[3])

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_numbered_saves_do_not_replace_existing_slots(self):
        source = self.home / "old/save"
        source.mkdir(parents=True)
        for name in ("1.dat", "1.png", "2.dat"):
            (source / name).write_bytes(b"source")
        dest = self.data / "pal4/save"
        dest.mkdir(parents=True)
        (dest / "1.dat").write_bytes(b"existing")
        self.assertEqual(desktop.import_saves(source.parent, dest), (1, 1))
        self.assertEqual((dest / "1.dat").read_bytes(), b"existing")
        self.assertFalse((dest / "1.png").exists())
        self.assertEqual((dest / "2.dat").read_bytes(), b"source")

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_save_package_is_verified_and_imported(self):
        source = self.home / "original"
        source.mkdir()
        (source / "3.dat").write_bytes(b"save")
        archive = self.home / "test.pal4save"
        package.build_saves(source, archive)
        dest = self.data / "pal4/save"
        self.assertEqual(desktop.import_save_package(archive, dest), (1, 0))
        self.assertEqual((dest / "3.dat").read_bytes(), b"save")
        self.assertEqual(desktop.import_save_package(archive, dest), (0, 1))

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_only_fatal_signal_creates_stable_report(self):
        self.assertIsNone(desktop.make_report(0))
        self.assertIsNone(desktop.make_report(1))
        self.assertIsNone(desktop.make_report(-signal.SIGTERM))
        report = desktop.make_report(-signal.SIGSEGV)
        self.assertEqual(report["platform"], "linux")
        self.assertEqual(len(report["reportId"]), 32)
        self.assertEqual(report["reason"], "native")

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_upload_requires_matching_receipt_and_retries_same_payload(self):
        report = desktop.make_report(-signal.SIGSEGV)
        class Response:
            status = 200
            def __enter__(self): return self
            def __exit__(self, *args): pass
            def read(self, size): return ('{"reportId":"' + report["reportId"] + '"}').encode()
        with patch.object(desktop.urllib.request, "urlopen", return_value=Response()) as request:
            desktop.post_report(report)
            desktop.post_report(report)
            first = request.call_args_list[0].args[0]
            second = request.call_args_list[1].args[0]
            self.assertEqual(first.data, second.data)
            self.assertNotIn(b"runtimeLog", first.data)

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_settings_select_title_screen_only_for_this_launch(self):
        view = desktop.Desktop.__new__(desktop.Desktop)
        view.lan, view._lan_paused = Mock(), False
        view.data = self.root / "gamedata"
        view.process = None
        view.root = Mock()
        with patch.dict(os.environ, {"PAL4_RENDER_SCALE_PERCENT": "67"}), \
             patch.object(desktop, "missing_files", return_value=[]), \
             patch.object(desktop.subprocess, "Popen") as run:
            view.settings()
            view.lan.pause.assert_called_once_with()
            view._resume_lan()
            view.lan.resume.assert_called_once_with()
            self.assertEqual(run.call_args.kwargs["env"]["PAL4_LAUNCHER_SETTINGS"], "1")
            self.assertEqual(run.call_args.kwargs["env"]["PAL4_RENDER_SCALE_PERCENT"], "67")
            view.process = None
            view.play()
            self.assertEqual(run.call_args.kwargs["env"]["PAL4_LAUNCHER_SETTINGS"], "0")
            self.assertEqual(run.call_args.kwargs["env"]["PAL4_RENDER_SCALE_PERCENT"], "67")

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_missing_data_reports_actual_paths(self):
        missing = desktop.missing_files(self.home / "gamedata")
        self.assertIn("script.cpk", missing)
        self.assertTrue(any("高清界面" in item for item in missing))

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_standalone_ui_paths_and_launch(self):
        root = self.home / "download"
        ui = root / "wrapper/mods/openpal4/gamedatas/ui"
        for name in package.UI_REQUIRED:
            item = ui / name
            item.parent.mkdir(parents=True, exist_ok=True)
            item.write_bytes(b"x")
        self.assertEqual(desktop.ui_path(root), ui)
        self.assertEqual(desktop.ui_path(ui), ui)
        view = desktop.Desktop.__new__(desktop.Desktop)
        view.lan = None
        view.data, view.ui_data, view.process, view.root = self.root, str(root), None, Mock()
        with patch.object(desktop, "missing_files", return_value=[]), patch.object(desktop.subprocess, "Popen") as run:
            view.play()
            self.assertEqual(run.call_args.args[0][-2:], ["--rmlui-data", str(ui)])
        (ui / next(iter(package.UI_REQUIRED))).unlink()
        self.assertIsNone(desktop.ui_path(root))

    def test_ui_release_sources_integrity_and_cancellation(self):
        buffer = io.BytesIO()
        with zipfile.ZipFile(buffer, "w") as z:
            for name in package.UI_REQUIRED:
                z.writestr(name, b"ok")
        payload = buffer.getvalue()
        pin = {"version": "1.2.3", "size": len(payload), "sha256": hashlib.sha256(payload).hexdigest()}
        urls = tuple(updates.assets("hd-ui-v1.2.3", "OpenPAL4-HD-UI-1.2.3.zip"))
        with patch.object(hd_ui, "pin", return_value=pin):
            for i, bad in enumerate((OSError(), io.BytesIO(b"x" * len(payload)), io.BytesIO(payload[:-1]))):
                with patch.object(updates, "fetch", side_effect=[bad, io.BytesIO(payload)]) as get:
                    target = hd_ui.download_and_install(self.home / str(i))
                    self.assertEqual(tuple(call.args[0] for call in get.call_args_list), urls)
                    self.assertTrue(all((target / name).is_file() for name in package.UI_REQUIRED))
            with patch.object(updates, "fetch", return_value=io.BytesIO(payload)) as get:
                hd_ui.download_and_install(self.home / "primary")
                get.assert_called_once_with(urls[0])
            with patch.object(updates, "fetch", side_effect=OSError()) as get:
                with self.assertRaises(InterruptedError):
                    hd_ui.download_and_install(self.home / "cancel", lambda: get.called)
                get.assert_called_once_with(urls[0])
                self.assertFalse((self.home / "cancel").exists())
            with patch.object(updates, "fetch", side_effect=lambda url: io.BytesIO(b"x")) as get:
                with self.assertRaises(RuntimeError):
                    hd_ui.download_and_install(self.home / "failed")
                self.assertEqual(get.call_count, 2)
                self.assertFalse((self.home / "failed").exists())

    def test_ui_zip_install_and_reject_bad_or_unsafe(self):
        archive = self.home / "ui.zip"
        dest = self.home / "ui"
        def build(extra=()):
            with zipfile.ZipFile(archive, "w") as z:
                for name in package.UI_REQUIRED:
                    z.writestr(name, b"ok")
                for name, data in extra:
                    z.writestr(name, data)
            data = archive.read_bytes()
            return {"version": "1.0.0", "size": len(data), "sha256": hashlib.sha256(data).hexdigest()}
        expected = build()
        with self.assertRaises(ValueError):
            hd_ui.install(archive, dest, dict(expected, sha256="0" * 64))
        self.assertFalse(dest.exists())
        installed = hd_ui.install(archive, dest, expected)
        self.assertTrue(all((installed / name).is_file() for name in package.UI_REQUIRED))
        with self.assertRaises(FileExistsError):
            hd_ui.install(archive, dest, expected)
        self.assertTrue((installed / next(iter(package.UI_REQUIRED))).is_file())
        bad = build([("../escape", b"bad")])
        with self.assertRaises(ValueError):
            hd_ui.install(archive, self.home / "unsafe", bad)
        self.assertFalse((self.home / "escape").exists())

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_original_assets_accept_mixed_case_and_sound_alternatives(self):
        root = self.home / "mixed"
        data = root / "GameData"
        data.mkdir(parents=True)
        for name in package.CPKS:
            (data / (name.upper() + ".CPK")).write_bytes(b"x")
        for name in package.DIRS:
            (data / name.lower()).mkdir()
        (data / "palsound.cpk").write_bytes(b"x")
        ui = root / "mods/openpal4/gamedatas/ui"
        for name in package.UI_REQUIRED:
            item = ui / name
            item.parent.mkdir(parents=True, exist_ok=True)
            item.write_bytes(b"x")
        self.assertEqual(desktop.data_path(root), data)
        self.assertEqual(desktop.missing_files(data), [])
        (data / "music").rmdir()
        self.assertIn("Music/ 或 Music.cpk", desktop.missing_files(data))
        (data / "MUSIC.CPK").write_bytes(b"x")
        self.assertEqual(desktop.missing_files(data), [])
        (data / "palsound.cpk").unlink()
        self.assertIn("PALSound/ 或 PALSound.cpk", desktop.missing_files(data))
        (data / "palsound").mkdir()
        self.assertEqual(desktop.missing_files(data), [])

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_gsettings_values(self):
        self.assertTrue(desktop.system_color_scheme("'prefer-light'"))
        self.assertFalse(desktop.system_color_scheme("'prefer-dark'"))
        self.assertTrue(desktop.system_color_scheme("'default'"))

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_theme_vectors_are_antialiased_without_external_dependencies(self):
        self.assertEqual(desktop.icon_polygons(desktop.ui.theme_icon(0)), [])
        for mode in (1, 2):
            points = desktop.ui.theme_icon(mode)
            ppm = desktop.theme_icon_ppm(points, "#ffffff", "#000000")
            header = b"P6\n48 40\n255\n"
            self.assertTrue(ppm.startswith(header))
            values = set(ppm[len(header):])
            self.assertIn(0, values)
            self.assertIn(255, values)
            self.assertTrue(any(0 < value < 255 for value in values))

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_home_rows_respect_native_minima_and_available_height(self):
        template = [(29, 64), (1, 36), (27, 112), (20, 112), (20, 70), (12, 80), (28, 76)]
        native = [64, 24, 94, 94, 100, 36, 52]
        for height in (600, 620, 640, 720, 900):
            fitted = desktop.fit_home_rows(height, native, template)
            self.assertEqual(len(fitted), len(native))
            self.assertLessEqual(sum(row for _, row in fitted), height)
            for minimum, (gap, row) in zip(native, fitted):
                self.assertGreaterEqual(row - gap, minimum)
                self.assertGreaterEqual(gap, 0)
        self.assertEqual(desktop.fit_home_rows(100, [120], [(20, 50)]), [(0, 120)])

    @unittest.skipIf(desktop is None or not os.environ.get("DISPLAY"), "requires Tk and a display")
    def test_home_fits_supported_window_sizes(self):
        import tkinter as tk
        root = tk.Tk()
        self.addCleanup(root.destroy)
        monitor = Mock()
        monitor.events = queue.Queue()
        with patch.object(desktop, "SystemThemeMonitor", return_value=monitor):
            app = desktop.Desktop(root)
        app.upload_button.grid(row=0, column=0, sticky="w")

        def check_visible(widget):
            self.assertTrue(widget.winfo_ismapped(), str(widget))
            x = widget.winfo_rootx() - root.winfo_rootx()
            y = widget.winfo_rooty() - root.winfo_rooty()
            self.assertGreaterEqual(min(x, y), 0, str(widget))
            self.assertLessEqual(x + widget.winfo_width(), root.winfo_width(), str(widget))
            self.assertLessEqual(y + widget.winfo_height(), root.winfo_height(), str(widget))
            self.assertLessEqual(widget.winfo_x() + widget.winfo_width(), widget.master.winfo_width(), str(widget))
            self.assertLessEqual(widget.winfo_y() + widget.winfo_height(), widget.master.winfo_height(), str(widget))
            if isinstance(widget, (tk.Label, tk.Button)):
                self.assertGreaterEqual(widget.winfo_width(), widget.winfo_reqwidth(), widget.cget("text"))
                self.assertGreaterEqual(widget.winfo_height(), widget.winfo_reqheight(), widget.cget("text"))
            for child in widget.winfo_children():
                check_visible(child)

        for width, height in ((800, 600), (800, 620), (1024, 600), (1024, 768), (1280, 720)):
            with self.subTest(width=width, height=height):
                root.geometry(f"{width}x{height}")
                root.update()
                self.assertEqual((root.winfo_width(), root.winfo_height()), (width, height))
                for widget in (*app.home_buttons.values(), app.version, app.status, app.details_button,
                               *app.ui_buttons, app.upload_button):
                    check_visible(widget)

    @unittest.skipIf(desktop is None or not os.environ.get("DISPLAY"), "requires Tk and a display")
    def test_home_actions_and_data_dialog_keyboard(self):
        import tkinter as tk
        ui = desktop.ui
        root = tk.Tk()
        self.addCleanup(root.destroy)
        monitor = Mock()
        monitor.events = queue.Queue()
        with patch.object(desktop, "SystemThemeMonitor", return_value=monitor):
            app = desktop.Desktop(root)
        root.update()
        self.assertEqual(app.version.cget("text").splitlines(),
                         list(ui.home_versions(desktop.CORE_VERSION, "Linux", desktop.PORT_VERSION)))
        buttons = app.home_buttons
        self.assertEqual(list(buttons), [item.action for item in ui.HOME_ITEMS])
        data = buttons["data"]
        self.assertGreater(data.winfo_width(), buttons["play"].winfo_width())
        self.assertEqual(data.winfo_width(), app.status.winfo_width())
        self.assertIs(buttons["play"].tk_focusNext(), buttons["settings"])
        self.assertIs(buttons["settings"].tk_focusNext(), data)
        with patch.object(app, "choose_data") as choose, patch.object(app, "choose_saves") as saves:
            for key, index in (("<Return>", None), ("<space>", 0), ("<Return>", 1)):
                data.focus_force()
                root.update()
                data.event_generate(key)
                root.update()
                dialog = root.grab_current()
                self.assertIsInstance(dialog, tk.Toplevel)
                choices = dialog.winfo_children()
                self.assertEqual([b.cget("text") for b in choices],
                                 [name for _, name in ui.DATA_CHOICES] + ["局域网配对与同步"])
                self.assertIs(root.focus_get(), choices[0])
                target = choices[index or 0]
                if index == 1:
                    choices[0].event_generate("<Tab>")
                root.update()
                self.assertIs(root.focus_get(), target)
                target.event_generate("<Escape>" if index is None else "<Return>")
                root.update()
                self.assertIsNone(root.grab_current())
                self.assertIs(root.focus_get(), data)
                if index is None:
                    choose.assert_not_called()
                    saves.assert_not_called()
            choose.assert_called_once_with()
            saves.assert_called_once_with()

    @unittest.skipIf(desktop is None or not os.environ.get("DISPLAY"), "requires Tk and a display")
    def test_theme_persistence_live_system_and_open_dialog(self):
        import tkinter as tk
        from tkinter import scrolledtext
        cfg = self.data / "pal4/launcher.json"
        cfg.parent.mkdir(parents=True)
        cfg.write_text(json.dumps({"data": str(self.home / "original"), "unrelated": 42}), encoding="utf-8")
        monitor = Mock()
        monitor.events = queue.Queue()
        with patch.object(desktop, "SystemThemeMonitor", return_value=monitor):
            root = tk.Tk()
            def cleanup_root():
                try:
                    root.destroy()
                except tk.TclError:
                    pass
            self.addCleanup(cleanup_root)
            with patch.object(root, "iconphoto", wraps=root.iconphoto) as iconphoto:
                app = desktop.Desktop(root)
                iconphoto.assert_called_once()
                default, image = iconphoto.call_args.args
                self.assertTrue(default)
                self.assertEqual((image.width(), image.height()), (256, 256))
            root.update()
            self.assertEqual(app.theme_mode, 0)
            self.assertEqual(app.theme_button.cget("text"), "Auto")
            initial_size = (app.theme_button.winfo_width(), app.theme_button.winfo_height())
            app.about()
            dialog = root.winfo_children()[-1]
            text = next(item for child in dialog.winfo_children() for item in child.winfo_children()
                        if isinstance(item, scrolledtext.ScrolledText))
            self.assertEqual(text.get("1.0", "end-1c"), desktop.about_text())
            self.assertEqual(dialog.cget("bg"), app.colors.BACKGROUND)
            monitor.events.put(("portal", None))
            monitor.events.put(("gsettings", True))
            app.check_system_theme()
            self.assertEqual(app.colors, desktop.ui.palette(0, True))
            self.assertEqual(dialog.cget("bg"), app.colors.BACKGROUND)
            monitor.events.put(("portal", False))
            app.check_system_theme()
            self.assertEqual(app.colors, desktop.ui.palette(0, False))
            monitor.events.put(("portal", None))
            app.check_system_theme()
            monitor.events.put(("gsettings", False))
            app.check_system_theme()
            self.assertEqual(app.colors, desktop.ui.palette(0, False))
            monitor.events.put(("gsettings", True))
            app.check_system_theme()
            self.assertEqual(app.colors, desktop.ui.palette(0, True))
            app.cycle_theme()
            app.cycle_theme()
            root.update()
            self.assertEqual((app.theme_button.winfo_width(), app.theme_button.winfo_height()), initial_size)
            self.assertEqual(app.theme_mode, 2)
            self.assertEqual(app.colors, desktop.ui.palette(2, True))
            saved = json.loads(cfg.read_text(encoding="utf-8"))
            self.assertEqual(saved["theme"], 2)
            self.assertEqual(saved["data"], str(self.home / "original"))
            self.assertEqual(saved["unrelated"], 42)
            app.cycle_theme()
            self.assertEqual(app.theme_mode, 0)
            self.assertEqual(app.colors, desktop.ui.palette(0, True))
            app.theme_button.focus_force()
            root.update()
            app.theme_button.event_generate("<KeyPress-space>")
            app.theme_button.event_generate("<KeyRelease-space>")
            root.update()
            self.assertEqual(app.theme_mode, 1)
            app.theme_button.event_generate("<Enter>", x=10, y=10)
            app.theme_button.event_generate("<ButtonPress-1>", x=10, y=10)
            app.theme_button.event_generate("<ButtonRelease-1>", x=10, y=10)
            root.update()
            self.assertEqual(app.theme_mode, 2)
            root.destroy()
            monitor.close.assert_called_once()


class LinuxUpdate(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        (self.root / "OpenPAL4").write_bytes(b"original")
        (self.root / "port_version.py").write_bytes(b'VERSION = "0.1.0"\n')
        for name in ("launcher.json", "save/0.dat", "PAL4/gamedata/test.cpk"):
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"user")
        self.archive = self.bundle()
        self.info = dict(platform=updates.CHANNEL, versionName="0.1.1", portVersion="0.1.1", coreVersion="0.1.29",
                         tag=updates.legacy_tag_for(updates.CHANNEL, "0.1.1"), file=updates.PACKAGE, releaseNotes="测试",
                         size=len(self.archive), sha256=hashlib.sha256(self.archive).hexdigest())

    @staticmethod
    def elf(machine):
        header = bytearray(64)
        header[:7] = b"\x7fELF\x02\x01\x01"
        header[18:20] = machine.to_bytes(2, "little")
        return bytes(header)

    def bundle(self, extra=None, machine=None):
        stream = io.BytesIO()
        with tarfile.open(fileobj=stream, mode="w:gz") as archive:
            for name in sorted(updates.FILES):
                data = b"new"
                if name == "port_version.py":
                    data = b'VERSION = "0.1.1"\nCORE_VERSION = "0.1.29"\n'
                if name == "OpenPAL4":
                    data = (b"#!/usr/bin/env python3\nimport os\n"
                            b"os.write(int(os.environ['_OPENPAL4_LINUX_UPDATE_READY_FD']), b'1')\n")
                if name in ("pal4-linux-vulkan", "libopenpal4_lan.so"):
                    data = self.elf(updates.ELF_MACHINES[updates.CHANNEL] if machine is None else machine)
                entry = tarfile.TarInfo("OpenPAL4/" + name)
                entry.size = len(data)
                archive.addfile(entry, io.BytesIO(data))
            if extra:
                entry = tarfile.TarInfo(extra)
                entry.size = 1
                archive.addfile(entry, io.BytesIO(b"x"))
        return stream.getvalue()

    def test_channel_and_redirects(self):
        raw = json.dumps(self.info).encode()
        self.assertEqual(updates.native_channel("x86_64"), "linux")
        self.assertEqual(updates.native_channel("aarch64"), "linux-arm64")
        with self.assertRaises(RuntimeError):
            updates.native_channel("riscv64")
        self.assertEqual(updates.PACKAGES["linux"], "OpenPAL4-Linux-x86_64.tar.gz")
        self.assertEqual(updates.PACKAGES["linux-arm64"], "OpenPAL4-Linux-arm64.tar.gz")
        self.assertTrue(updates.INDEXES[0].startswith("https://cnb.cool/OpenPAL4/OpenPAL4/"))
        self.assertTrue(updates.INDEXES[0].endswith("/" + updates.CHANNEL + "-release.json"))
        self.assertEqual(updates.INDEXES[1], f"https://raw.githubusercontent.com/betesla/OpenPAL4/updates/{updates.CHANNEL}-release.json")
        for invalid in (OSError(), io.BytesIO(b"{}"), io.BytesIO(b"not JSON"), io.BytesIO(b"x"*4097)):
            with patch.object(updates, "fetch", side_effect=[invalid, io.BytesIO(raw)]) as get:
                self.assertEqual(updates.check("0.1.0"), self.info)
                self.assertEqual(tuple(call.args[0] for call in get.call_args_list), updates.INDEXES)
        with patch.object(updates, "fetch", return_value=io.BytesIO(raw)) as get:
            self.assertIsNone(updates.check("0.1.1"))
            get.assert_called_once_with(updates.INDEXES[0])
        for change in (dict(platform="windows"), dict(size=True), dict(file="../test"), dict(tag="latest"),
                       dict(file=updates.PACKAGES["linux-arm64"] if updates.CHANNEL == "linux" else updates.PACKAGES["linux"])):
            with self.assertRaises(ValueError):
                updates.manifest(json.dumps(dict(self.info, **change)).encode())
        arm = dict(self.info, platform="linux-arm64",
                   file=updates.release_package("linux-arm64", "0.1.29", "0.1.1"), tag="R2147483647")
        self.assertEqual(updates.manifest(json.dumps(arm).encode(), "linux-arm64"), arm)
        with self.assertRaises(ValueError):
            updates.manifest(json.dumps(arm).encode(), "linux")
        for tag in ("R0", "R01", "R2147483648", "R+1", "R-1", "R", "R1x"):
            with self.assertRaises(ValueError):
                updates.manifest(json.dumps(dict(arm, tag=tag)).encode(), "linux-arm64")
        with self.assertRaises(ValueError):
            updates.manifest(json.dumps(dict(arm, file=updates.PACKAGES["linux-arm64"])).encode(), "linux-arm64")
        with self.assertRaises(ValueError):
            updates.manifest(json.dumps(dict(arm, portVersion="0.1.2")).encode(), "linux-arm64")
        with self.assertRaises(ValueError):
            updates.manifest(json.dumps({k: v for k, v in arm.items() if k != "coreVersion"}).encode(), "linux-arm64")
        self.assertTrue(updates.needs_update(arm, "0.1.1", "0.1.28"))
        self.assertTrue(updates.needs_update(arm, "0.1.0", "0.1.29"))
        self.assertFalse(updates.needs_update(arm, "0.1.1", "0.1.29"))
        for current_port, current_core in (("0.1.2", "0.1.28"), ("0.1.0", "0.1.30")):
            with self.assertRaisesRegex(ValueError, "不能降低"):
                updates.needs_update(arm, current_port, current_core)
        release = dict(self.info, tag="R42", file=updates.release_package(
            updates.CHANNEL, "0.1.30", "0.1.1"), coreVersion="0.1.30")
        release_raw = json.dumps(release).encode()
        with patch.object(updates, "fetch", return_value=io.BytesIO(release_raw)):
            self.assertEqual(updates.check("0.1.1", current_core="0.1.29"), release)
        with patch.object(updates, "fetch", return_value=io.BytesIO(release_raw)):
            self.assertIsNone(updates.check("0.1.1", current_core="0.1.30"))
        from urllib.request import Request
        sources = updates.assets(self.info["tag"], updates.PACKAGE)
        cdns = ("asset.cnb.cool", "release-assets.githubusercontent.com")
        for i, source in enumerate(sources):
            redirect = updates.ReleaseRedirect(source)
            signed = f"https://{cdns[i]}/blob?sig=x"
            request = redirect.redirect_request(Request(source), None, 302, "", {}, signed)
            self.assertEqual(request.full_url, signed)
            with self.assertRaises(ValueError):
                redirect.redirect_request(request, None, 302, "", {}, signed)
            for url in ("http://" + cdns[i] + "/x", signed + "#fragment", "https://evil.invalid/x",
                        f"https://{cdns[1-i]}/x", f"https://{cdns[i]}.example/x",
                        f"https://user@{cdns[i]}/x", f"https://{cdns[i]}:8443/x", source):
                with self.assertRaises(ValueError):
                    redirect.redirect_request(Request(source), None, 302, "", {}, url)

    def test_download_verified_fallback_and_cancel(self):
        sources = tuple(updates.assets(self.info["tag"], updates.PACKAGE))
        self.assertTrue(sources[0].startswith("https://cnb.cool/OpenPAL4/OpenPAL4/"))
        self.assertTrue(sources[1].startswith("https://github.com/betesla/OpenPAL4/"))
        for bad in (b"x", b"x" * len(self.archive), self.archive + b"x"):
            with patch.object(updates, "fetch", side_effect=[io.BytesIO(bad), io.BytesIO(self.archive)]) as get:
                out = io.BytesIO()
                updates.download(self.info, out)
                self.assertEqual(out.read(), self.archive)
                self.assertEqual(tuple(call.args[0] for call in get.call_args_list), sources)
        for action in (lambda stop: updates.check("0.1.0", stop),
                       lambda stop: updates.download(self.info, io.BytesIO(), stop)):
            with patch.object(updates, "fetch", side_effect=InterruptedError()) as get:
                with self.assertRaises(InterruptedError):
                    action(None)
                self.assertEqual(get.call_count, 1)
            with patch.object(updates, "fetch", side_effect=OSError()) as get:
                with self.assertRaises(InterruptedError):
                    action(lambda: get.called)
                self.assertEqual(get.call_count, 1)

    def test_packaged_updater_keeps_legacy_allowlist(self):
        from runpy import run_path
        src = Path(updates.__file__)
        policy = src.with_name("update_sources.py").read_text("utf8")
        marker = "from update_sources import manifests, assets"
        cmake = (repo / "game/ports/linux/CMakeLists.txt").read_text("utf8")
        self.assertIn('string(REPLACE "' + marker + '"', cmake)
        self.assertIn('"${CMAKE_CURRENT_BINARY_DIR}/linux_update.py"', cmake)
        packaged = self.root / "linux_update.py"
        packaged.write_text(src.read_text("utf8").replace(marker, policy), "utf8")
        with patch.dict(sys.modules, {"update_sources": None}):
            module = run_path(str(packaged))
        self.assertEqual(module["INDEXES"], updates.INDEXES)
        self.assertNotIn("update_sources.py", module["FILES"])

    def test_unpack_rejects_foreign_elf_architecture(self):
        other = updates.ELF_MACHINES["linux-arm64" if updates.CHANNEL == "linux" else "linux"]
        with tempfile.TemporaryDirectory() as directory:
            with self.assertRaisesRegex(ValueError, "架构与本机不匹配"):
                updates.unpack(io.BytesIO(self.bundle(machine=other)), Path(directory), "0.1.1")

    def test_invalid_package(self):
        with patch.object(updates, "fetch", side_effect=lambda url: io.BytesIO(b"x" * len(self.archive))):
            with self.assertRaises(RuntimeError):
                updates.download(self.info, io.BytesIO())
        for extra in ("OpenPAL4/../save/0.dat", "OpenPAL4/desktop.py", "OpenPAL4/launcher.json"):
            with tempfile.TemporaryDirectory() as stage, self.assertRaises(ValueError):
                updates.unpack(io.BytesIO(self.bundle(extra)), Path(stage), "0.1.1")
        self.assertEqual((self.root / "save/0.dat").read_bytes(), b"user")

    def test_optional_application_icon(self):
        icon = self.root / "openpal4.png"
        icon.write_bytes(b"old")
        for extra, expected in ((None, b"old"), ("OpenPAL4/openpal4.png", b"x")):
            with tempfile.TemporaryDirectory(dir=self.root) as stage:
                updates.unpack(io.BytesIO(self.bundle(extra)), Path(stage), "0.1.1")
                with patch.object(updates, "restart"):
                    updates.replace_files(self.root, Path(stage))
                self.assertEqual(icon.read_bytes(), expected)

    def test_failed_restart_restores_bundle(self):
        with tempfile.TemporaryDirectory(dir=self.root) as stage:
            updates.unpack(io.BytesIO(self.archive), Path(stage), "0.1.1")
            with patch.object(updates, "restart", side_effect=OSError("startup failed")), self.assertRaises(OSError):
                updates.replace_files(self.root, Path(stage))
        self.assertEqual((self.root / "OpenPAL4").read_bytes(), b"original")
        self.assertFalse((self.root / "desktop.py").exists())
        self.assertEqual((self.root / "port_version.py").read_bytes(), b'VERSION = "0.1.0"\n')

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux process and directory lock")
    def test_verified_restart(self):
        with patch.object(updates, "fetch", side_effect=[io.BytesIO(b"bad"), io.BytesIO(self.archive)]):
            updates.install(self.root, "0.1.0", self.info)
        self.assertEqual((self.root / "desktop.py").read_bytes(), b"new")
        for name in ("launcher.json", "save/0.dat", "PAL4/gamedata/test.cpk"):
            self.assertEqual((self.root / name).read_bytes(), b"user")
        self.assertFalse(list(self.root.glob(".openpal4-*")))

    @unittest.skipUnless(sys.platform.startswith("linux"), "Linux symbolic links")
    def test_link_cannot_replace_saved_data(self):
        target = self.root / "save/0.dat"
        (self.root / "desktop.py").symlink_to(target)
        with patch.object(updates, "fetch", return_value=io.BytesIO(self.archive)), self.assertRaises(ValueError):
            updates.install(self.root, "0.1.0", self.info)
        self.assertEqual(target.read_bytes(), b"user")
        self.assertTrue((self.root / "desktop.py").is_symlink())
        self.assertFalse((self.root / "LICENSE").exists())


if __name__ == "__main__":
    unittest.main()
