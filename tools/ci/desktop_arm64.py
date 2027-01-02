"""Build and independently verify the two native desktop ARM64 release packages."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import sys
import tempfile
import zipfile

import promote_update as ota

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "launcher/ports/linux"))
import linux_update

WINDOWS = {
    "pal4-windows-vulkan.exe", "SDL2.dll", "SDL2_mixer.dll", "libxmp.dll", "LICENSE.xmp.txt",
    "atomic_basic.vert.spv", "atomic_basic.frag.spv", "combat_oldtv.frag.spv",
    "scene_invert.frag.spv", "scene_blur.frag.spv", "LICENSE.LGPL", "LICENSE",
    "THIRD_PARTY_NOTICES.md", "LICENSE.SDL2.txt", "LICENSE.SDL2_mixer.txt", "SHA256SUMS.txt",
}


def sha(file):
    digest = hashlib.sha256()
    with file.open("rb") as stream:
        while block := stream.read(1 << 20):
            digest.update(block)
    return digest.hexdigest()


def check_pe(header):
    offset = int.from_bytes(header[60:64], "little")
    if (not header.startswith(b"MZ") or offset < 64 or
            header[offset:offset + 6] != b"PE\0\0\x64\xaa"):
        raise ValueError("Expected Windows ARM64 PE")


def check_zip(package):
    with zipfile.ZipFile(package) as z:
        files = set(z.namelist())
        if (len(files) != len(z.infolist()) or files - WINDOWS not in ({"mpv-2.dll"}, {"libmpv-2.dll"})
                or not WINDOWS <= files or sum(i.file_size for i in z.infolist()) > 512 << 20):
            raise ValueError("Unexpected Windows release inventory")
        lines = z.read("SHA256SUMS.txt").decode("ascii").splitlines()
        checks = []
        for name in sorted(files - {"SHA256SUMS.txt"}):
            content = z.read(name)
            if not content:
                raise ValueError("Empty release file: " + name)
            if name.endswith((".exe", ".dll")):
                check_pe(content)
            checks.append(hashlib.sha256(content).hexdigest() + "  " + name)
        if sorted(checks) != sorted(lines):
            raise ValueError("Windows release checksums differ")


def version(platform):
    value = (ROOT / "launcher/versions" / (platform + ".txt")).read_text("utf8").strip()
    ota.version(value)
    return value


def package_info(channel, folder, raw=None):
    platform = channel.split("-")[0]
    v = version(platform)
    windows = platform == "windows"
    filename = f"OpenPAL4-Windows-VK-{v}-arm64.zip" if windows else "OpenPAL4-Linux-arm64.tar.gz"
    package = folder / filename
    if raw:
        folder.mkdir(parents=True, exist_ok=True)
        if windows:
            with zipfile.ZipFile(package, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as z:
                for path in sorted(raw.iterdir()):
                    if path.is_symlink() or not path.is_file():
                        raise ValueError("Unexpected Windows staging entry")
                    z.write(path, path.name)
        else:
            shutil.copyfile(raw / filename, package)
    if windows:
        check_zip(package)
    else:
        with tempfile.TemporaryDirectory() as stage, package.open("rb") as stream:
            linux_update.unpack(stream, Path(stage), v, channel=channel)
    notes = ("Windows ARM64 原生 VK 版，解压到独立目录，运行 pal4-windows-vulkan.exe。需要 ARM64 Vulkan 驱动。"
             if windows else "Linux ARM64 原生桌面 VK 版，面向 Ubuntu 24.04 arm64。解压后按 README.md 安装依赖并运行 OpenPAL4。")
    info = dict(platform=channel, tag=f"{channel}-v{v}", versionName=v, portVersion=v,
                coreVersion=version("core"), file=filename, size=package.stat().st_size, sha256=sha(package),
                releaseNotes=notes + "支持 ARM64 独立自动更新。请使用正版游戏数据，不含原版游戏资源。")
    ota.validate(channel, info)
    index = folder / (channel + ".json")
    if raw:
        index.write_bytes((json.dumps(info, indent=2, ensure_ascii=False) + "\n").encode())
    if json.loads(index.read_bytes()) != info:
        raise ValueError("Package, version or manifest mismatch")
    if not windows:
        linux_update.manifest(index.read_bytes(), channel)
    print(channel, v, info["size"], info["sha256"], flush=True)
    return index


def select(paths):
    """One desktop port bump must not rebuild the other desktop."""
    targets = set()
    for entry in paths:
        path = entry.strip()
        for port, directory, script in (("windows", "windows_vulkan", "windows-vk.ps1"),
                                        ("linux", "linux", "linux.sh")):
            if (path.startswith((f"game/ports/{directory}/", f"launcher/ports/{port}/"))
                    or path in (f"launcher/versions/{port}.txt", "tools/ci/" + script)):
                targets.add(port)
                break
        else:
            if path.startswith(("game/", "launcher/", "assets/branding/", "tools/portable/")):
                if path.startswith(("game/ports/", "launcher/ports/")) and not path.startswith(
                        ("game/ports/common/", "game/ports/cmake/")):
                    continue
                if path.startswith("launcher/versions/") and path not in (
                        "launcher/versions/core.txt", "launcher/versions/hd-ui.json"):
                    continue
                return "both"
            if path in ("tools/ci/desktop_arm64.py", ".github/workflows/vk-desktop-arm64.yml"):
                return "both"
    return next(iter(targets)) + "-arm64" if len(targets) == 1 else "both"


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--select":
        print(select(Path(sys.argv[2]).read_text("utf8").splitlines()))
        return
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("channel", choices=ota.DESKTOP_ARM64)
    parser.add_argument("folder", type=Path)
    parser.add_argument("--raw", type=Path, help="package a clean CI staging directory")
    args = parser.parse_args()
    package_info(args.channel, args.folder, args.raw)


if __name__ == "__main__":
    main()
