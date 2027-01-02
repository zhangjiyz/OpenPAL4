"""Offline Windows VK updater integration tests.

Usage: py update_install_tests.py path/to/update-test-driver.exe
The driver embeds the production installer and accepts the arguments documented
by the test harness. No network access or game installation is required.
"""
import ctypes
import hashlib
import os
from pathlib import Path
import subprocess
import struct
import sys
import tempfile
import time
import unittest
import zipfile

if len(sys.argv) < 2:
    raise SystemExit(__doc__)
DRIVER = Path(sys.argv.pop(1)).resolve()
if not DRIVER.is_file():
    raise SystemExit("Missing test driver: " + str(DRIVER))

FILES = (
    "pal4-windows-vulkan.exe", "SDL2.dll", "SDL2_mixer.dll", "libxmp.dll",
    "LICENSE.xmp.txt", "atomic_basic.vert.spv", "atomic_basic.frag.spv",
    "combat_oldtv.frag.spv", "scene_invert.frag.spv", "scene_blur.frag.spv",
    "libmpv-2.dll", "LICENSE.LGPL", "LICENSE", "THIRD_PARTY_NOTICES.md",
    "LICENSE.SDL2.txt", "LICENSE.SDL2_mixer.txt",
)
EXE = FILES[0]


def digest(data):
    return hashlib.sha256(data).hexdigest()


class UpdateInstallTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory(prefix="pal4 update test ")
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.install = self.root / "仙剑 [VK] & player's folder"
        self.install.mkdir()
        self.target = self.install / EXE
        self.old = {name: ("old " + name).encode() for name in FILES}
        for name, data in self.old.items():
            (self.install / name).write_bytes(data)
        (self.install / "save").mkdir()
        (self.install / "save" / "slot.dat").write_bytes(b"important save")
        (self.install / "unrelated.txt").write_bytes(b"keep me")
        self.payload = {name: ("new " + name).encode() for name in FILES}
        # A real executable supplies a valid PE header for all native package
        # entries; only the EXE is executed by the restart smoke test.
        for name in FILES:
            if name.lower().endswith((".exe", ".dll")):
                self.payload[name] = DRIVER.read_bytes()

    def archive(self, payload=None, extras=()):
        payload = dict(self.payload if payload is None else payload)
        manifest = "".join(digest(data) + "  " + name + "\n"
                           for name, data in sorted(payload.items())).encode("ascii")
        path = self.root / "update.zip"
        with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as archive:
            for name, data in payload.items():
                archive.writestr(name, data)
            archive.writestr("SHA256SUMS.txt", manifest)
            for name, data in extras:
                archive.writestr(name, data)
        return path

    def command(self, archive, sha=None, size=None, pid=0):
        data = archive.read_bytes()
        return [str(DRIVER), str(archive), sha if sha is not None else digest(data),
                str(len(data) if size is None else size), str(self.target), str(pid)]

    def run_update(self, archive, **kwargs):
        return subprocess.run(self.command(archive, **kwargs), cwd=self.root,
                              capture_output=True, timeout=60, check=False)

    def assert_untouched(self):
        for name, data in self.old.items():
            self.assertEqual((self.install / name).read_bytes(), data, name)
        self.assertEqual((self.install / "save" / "slot.dat").read_bytes(), b"important save")
        self.assertEqual((self.install / "unrelated.txt").read_bytes(), b"keep me")
        self.assertFalse((self.install / "restarted.txt").exists())

    def test_ui_refuses_wrong_package_and_existing_directory(self):
        target = self.install / "高清界面"
        command = [DRIVER, "--hd-ui", self.archive(), target]
        self.assertNotEqual(subprocess.run(command, timeout=60).returncode, 0)
        self.assertFalse(target.exists())
        self.assertFalse(list(self.install.glob(".openpal4-hd-ui-*")))
        target.mkdir()
        (target / "original").write_bytes(b"preserve")
        self.assertNotEqual(subprocess.run(command, timeout=60).returncode, 0)
        self.assertEqual((target / "original").read_bytes(), b"preserve")
        self.assert_untouched()

    def test_install_and_restart_preserves_user_files(self):
        (self.install / "LICENSE.xmp.txt").unlink()
        with subprocess.Popen([sys.executable, "-c", "import sys; sys.stdin.read()"],
                              stdin=subprocess.PIPE) as parent:
            with subprocess.Popen(self.command(self.archive(), pid=parent.pid), cwd=self.root) as update:
                try:
                    with self.assertRaises(subprocess.TimeoutExpired):
                        update.wait(timeout=1)
                    self.assertEqual(self.target.read_bytes(), self.old[EXE])
                finally:
                    parent.communicate(timeout=5)
                self.assertEqual(update.wait(timeout=60), 0)
        for name, data in self.payload.items():
            self.assertEqual((self.install / name).read_bytes(), data, name)
        self.assertEqual((self.install / "save" / "slot.dat").read_bytes(), b"important save")
        self.assertEqual((self.install / "unrelated.txt").read_bytes(), b"keep me")
        marker = self.install / "restarted.txt"
        deadline = time.monotonic() + 10
        while not marker.exists() and time.monotonic() < deadline:
            time.sleep(0.05)
        self.assertTrue(marker.exists(), "updated executable did not restart")
        self.assertEqual(marker.read_bytes(), str(self.target.resolve()).encode("utf-8"))

    def test_bad_hash_and_size_are_rejected(self):
        archive = self.archive()
        for kwargs in ({"sha": "0" * 64}, {"size": archive.stat().st_size + 1}):
            with self.subTest(kwargs=kwargs):
                self.assertNotEqual(self.run_update(archive, **kwargs).returncode, 0)
                self.assert_untouched()

    def test_missing_file_is_rejected(self):
        payload = dict(self.payload)
        del payload["SDL2.dll"]
        self.assertNotEqual(self.run_update(self.archive(payload)).returncode, 0)
        self.assert_untouched()

    def test_path_traversal_is_rejected(self):
        archive = self.archive(extras=[("../escaped.txt", b"unsafe")])
        self.assertNotEqual(self.run_update(archive).returncode, 0)
        self.assertFalse((self.root / "escaped.txt").exists())
        self.assert_untouched()

    def test_case_alias_and_unlisted_file_are_rejected(self):
        for name in ("sdl2.DLL", "player-display-settings.ini"):
            with self.subTest(name=name):
                archive = self.archive(extras=[(name, b"unexpected")])
                self.assertNotEqual(self.run_update(archive).returncode, 0)
                self.assertFalse((self.install / "player-display-settings.ini").exists())
                self.assert_untouched()

    def test_invalid_executable_rolls_back(self):
        payload = dict(self.payload)
        payload[EXE] = b"not a Windows executable"
        self.assertNotEqual(self.run_update(self.archive(payload)).returncode, 0)
        self.assert_untouched()

    def test_foreign_architecture_exe_or_dll_is_rejected_before_install(self):
        for name in (EXE, "SDL2.dll"):
            with self.subTest(name=name):
                payload = dict(self.payload)
                native = bytearray(payload[name])
                offset = struct.unpack_from("<I", native, 0x3c)[0]
                machine = struct.unpack_from("<H", native, offset + 4)[0]
                self.assertIn(machine, (0x8664, 0xaa64))
                struct.pack_into("<H", native, offset + 4, 0xaa64 if machine == 0x8664 else 0x8664)
                payload[name] = bytes(native)
                self.assertNotEqual(self.run_update(self.archive(payload)).returncode, 0)
                self.assert_untouched()

    @unittest.skipUnless(os.name == "nt", "Windows file-sharing semantics required")
    def test_locked_file_rolls_back(self):
        kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
        kernel32.CreateFileW.argtypes = [ctypes.c_wchar_p, ctypes.c_uint32, ctypes.c_uint32,
                                        ctypes.c_void_p, ctypes.c_uint32, ctypes.c_uint32,
                                        ctypes.c_void_p]
        kernel32.CreateFileW.restype = ctypes.c_void_p
        kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
        handle = kernel32.CreateFileW(str(self.install / "SDL2.dll"), 0x80000000, 0,
                                      None, 3, 0x80, None)
        self.assertNotEqual(handle, ctypes.c_void_p(-1).value, ctypes.get_last_error())
        try:
            self.assertNotEqual(self.run_update(self.archive()).returncode, 0)
        finally:
            kernel32.CloseHandle(handle)
        self.assert_untouched()


if __name__ == "__main__":
    unittest.main()
