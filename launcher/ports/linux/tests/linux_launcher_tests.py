"""Exercise the installed launcher's path and import rules without opening a window."""
import hashlib
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock, patch
import zipfile
import signal
import queue

repo = Path(__file__).resolve().parents[4]
sys.path[:0] = [str(repo / "launcher/ports/linux"), str(repo / "tools/portable")]
import launch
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
        view.data = self.root / "gamedata"
        view.process = None
        view.root = Mock()
        with patch.object(desktop, "missing_files", return_value=[]), \
             patch.object(desktop.subprocess, "Popen") as run:
            view.settings()
            self.assertEqual(run.call_args.kwargs["env"]["PAL4_LAUNCHER_SETTINGS"], "1")
            view.process = None
            view.play()
            self.assertEqual(run.call_args.kwargs["env"]["PAL4_LAUNCHER_SETTINGS"], "0")

    @unittest.skipIf(desktop is None, "desktop launcher requires optional Tk")
    def test_missing_data_reports_actual_paths(self):
        missing = desktop.missing_files(self.home / "gamedata")
        self.assertIn("script.cpk", missing)
        self.assertTrue(any("高清界面" in item for item in missing))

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
            app = desktop.Desktop(root)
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


if __name__ == "__main__":
    unittest.main()
