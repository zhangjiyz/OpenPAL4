"""Official Linux desktop releases only. No game data, settings or save paths."""
import hashlib
from http.client import HTTPException
import json
import os
from pathlib import Path
import platform
import re
import select
import shutil
import stat
import subprocess
import tarfile
import tempfile
import threading
from urllib.parse import urlsplit
from urllib.request import HTTPRedirectHandler, build_opener
from update_sources import manifests, assets

def native_channel(machine=None):
    machine = (platform.machine() if machine is None else machine).lower()
    if machine in ("x86_64", "amd64"):
        return "linux"
    if machine in ("aarch64", "arm64"):
        return "linux-arm64"
    raise RuntimeError("此 Linux 架构暂不支持自动更新：" + machine)


PACKAGES = {"linux": "OpenPAL4-Linux-x86_64.tar.gz",
            "linux-arm64": "OpenPAL4-Linux-arm64.tar.gz"}
try:
    CHANNEL = native_channel()
except RuntimeError:
    # An unsupported architecture may still use the launcher without updates.
    CHANNEL = None
PACKAGE = PACKAGES.get(CHANNEL)
INDEXES = tuple(manifests(CHANNEL + "-release")) if CHANNEL else ()
ELF_MACHINES = {"linux": 62, "linux-arm64": 183}  # EM_X86_64, EM_AARCH64


def legacy_tag_for(channel, version):
    return ("linux-arm64-v" if channel == "linux-arm64" else "linux-v") + version


def release_package(channel, core, port):
    arch = "arm64" if channel == "linux-arm64" else "x64"
    return f"OpenPAL4-Linux-{arch}-C{core}-P{port}.tar.gz"


def release_number(tag):
    match = re.fullmatch(r"R([1-9][0-9]*)", tag) if isinstance(tag, str) else None
    if not match:
        return None
    number = int(match.group(1))
    if number > 2147483647:
        return None
    return number
LIMIT = 512 * 1024 * 1024
PROGRAMS = {"OpenPAL4", "pal4-linux-vulkan"}
OPTIONAL_FILES = {"openpal4.png"}
FILES = PROGRAMS | {
    "desktop.py", "home_ui.py", "linux_update.py", "lan_service.py", "lan_dialog.py",
    "libopenpal4_lan.so", "hd_ui.py", "hd-ui.json", "port_version.py",
    "pal4_data_package.py", "pal4_original_cpks.py", "package_sound.py", "README.md", "LICENSE", "THIRD_PARTY_NOTICES.md",
    "atomic_basic.vert.spv", "atomic_basic.frag.spv", "combat_oldtv.frag.spv",
    "scene_invert.frag.spv", "scene_blur.frag.spv",
}


def version(value):
    part = r"(?:0|[1-9][0-9]{0,5})"
    if not isinstance(value, str) or not re.fullmatch(part + r"(?:\." + part + r"){2}", value):
        raise ValueError("Linux 版本号无效")
    return tuple(map(int, value.split(".")))


def unique(fields):
    result = dict(fields)
    if len(result) != len(fields):
        raise ValueError("更新清单包含重复字段")
    return result


def manifest(raw, channel=None):
    channel = CHANNEL if channel is None else channel
    if channel not in PACKAGES:
        raise ValueError("此 Linux 架构暂不支持自动更新")
    if len(raw) > 4096:
        raise ValueError("更新清单过大")
    info = json.loads(raw.decode("utf-8"), object_pairs_hook=unique)
    if not isinstance(info, dict):
        raise ValueError("无效的更新清单")
    name = info.get("versionName")
    if not isinstance(name, str):
        raise ValueError("Linux 版本号无效")
    version(name)
    port = info.get("portVersion")
    core = info.get("coreVersion")
    version(port)
    version(core)
    tag = info.get("tag")
    number = release_number(tag)
    new_format = number is not None
    if (info.get("platform") != channel or port != name or
            (new_format and info.get("file") != release_package(channel, core, port)) or
            (not new_format and (tag != legacy_tag_for(channel, name) or info.get("file") != PACKAGES[channel])) or
            type(info.get("size")) is not int or not 0 < info["size"] <= LIMIT or
            not isinstance(info.get("sha256"), str) or not re.fullmatch("[0-9a-f]{64}", info["sha256"]) or
            not isinstance(info.get("releaseNotes", ""), str)):
        raise ValueError("Linux 更新清单校验失败")
    return info


def needs_update(info, current_port, current_core=None):
    target_port = version(info["portVersion"])
    installed_port = version(current_port)
    if current_core is None:
        return target_port > installed_port
    target_core = version(info["coreVersion"])
    installed_core = version(current_core)
    if target_port < installed_port or target_core < installed_core:
        raise ValueError("Linux 更新清单不能降低核心或端版本")
    return target_port > installed_port or target_core > installed_core


class ReleaseRedirect(HTTPRedirectHandler):
    def __init__(self, url):
        self.url = url

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        u = urlsplit(newurl)
        src = urlsplit(self.url)
        cdn = {"cnb.cool": "asset.cnb.cool", "github.com": "release-assets.githubusercontent.com"}.get(src.netloc)
        if (not cdn or src.scheme != "https" or u.scheme != "https" or u.fragment or
                u.netloc not in (cdn, cdn + ":443") or req.full_url != self.url):
            raise ValueError("拒绝非官方更新地址")
        return super().redirect_request(req, fp, code, msg, headers, newurl)


def fetch(url):
    response = build_opener(ReleaseRedirect(url)).open(url, timeout=15)
    if response.status != 200:
        response.close()
        raise ValueError("更新服务器没有返回完整文件")
    return response


def check_active(cancelled):
    if cancelled and cancelled():
        raise InterruptedError("更新已取消")


def check(current, cancelled=None, *, current_core=None):
    if CHANNEL is None:
        raise RuntimeError("此 Linux 架构暂不支持自动更新")
    version(current)
    for url in INDEXES:
        check_active(cancelled)
        try:
            with fetch(url) as response:
                info = manifest(response.read(4097))
            check_active(cancelled)
            return info if needs_update(info, current, current_core) else None
        except InterruptedError:
            raise
        except (OSError, ValueError, HTTPException, RecursionError) as error:
            check_active(cancelled)
            failure = error
    raise RuntimeError("检查更新失败：" + str(failure))


def download(info, stream, cancelled=None):
    download_asset(info["tag"], info["file"], info["size"], info["sha256"], stream, cancelled)


def download_asset(tag, filename, size, checksum, stream, cancelled=None):
    """One pin for both sources. Callers provide a private, seekable file."""
    for url in assets(tag, filename):
        check_active(cancelled)
        stream.seek(0)
        stream.truncate()
        digest = hashlib.sha256()
        try:
            with fetch(url) as response:
                while chunk := response.read(1024 * 1024):
                    check_active(cancelled)
                    if stream.tell() + len(chunk) > size:
                        raise ValueError("更新包过大")
                    digest.update(chunk)
                    stream.write(chunk)
            check_active(cancelled)
            if stream.tell() != size or digest.hexdigest() != checksum:
                raise ValueError("更新包大小或 SHA-256 校验失败")
            stream.seek(0)
            return
        except InterruptedError:
            raise
        except (OSError, ValueError, HTTPException) as error:
            check_active(cancelled)
            failure = error
    raise RuntimeError("下载失败：" + str(failure))


def unpack(stream, stage, expected, *, channel=CHANNEL, expected_core=None):
    seen = set()
    remaining = LIMIT
    with tarfile.open(fileobj=stream, mode="r|gz") as archive:
        for member in archive:
            if member.isdir() and member.name == "OpenPAL4":
                continue
            name = member.name.removeprefix("OpenPAL4/")
            if (name not in FILES | OPTIONAL_FILES or member.name != "OpenPAL4/" + name or name in seen or
                    not member.isfile() or member.issparse() or not 0 < member.size <= remaining):
                raise ValueError("Linux 更新包包含异常文件")
            seen.add(name)
            remaining -= member.size
            target = stage / name
            with archive.extractfile(member) as source, target.open("xb") as output:
                shutil.copyfileobj(source, output)
            target.chmod(0o755 if name in PROGRAMS else 0o644)
    version_lines = (stage / "port_version.py").read_text("utf8").splitlines()
    if (not FILES <= seen or f'VERSION = "{expected}"' not in version_lines or
            (expected_core is not None and f'CORE_VERSION = "{expected_core}"' not in version_lines)):
        raise ValueError("Linux 更新包文件不完整或版本不符")
    for binary in ("pal4-linux-vulkan", "libopenpal4_lan.so"):
        if elf_machine(stage / binary) != ELF_MACHINES[channel]:
            raise ValueError("Linux 更新包的程序架构与本机不匹配：" + binary)


def elf_machine(path):
    with Path(path).open("rb") as executable:
        header = executable.read(20)
    if len(header) < 20 or header[:4] != b"\x7fELF" or header[4] != 2 or header[5] not in (1, 2):
        raise ValueError("Linux 更新包中的游戏程序不是有效 ELF64")
    byteorder = "little" if header[5] == 1 else "big"
    return int.from_bytes(header[18:20], byteorder)


READY_FD = "_OPENPAL4_LINUX_UPDATE_READY_FD"


def restart(root):
    # Don't discard the backup until the replacement has entered its Tk event loop.
    reader, writer = os.pipe()
    try:
        env = dict(os.environ, PYTHONDONTWRITEBYTECODE="1", PYTHONPYCACHEPREFIX=str(root / ".update-bytecode"))
        env[READY_FD] = str(writer)
        try:
            child = subprocess.Popen([str(root / "OpenPAL4")], cwd=root, env=env, pass_fds=(writer,))
        finally:
            os.close(writer)
        try:
            if not select.select([reader], [], [], 20)[0] or os.read(reader, 1) != b"1":
                raise RuntimeError("新版启动器未能正常打开")
            # Retain the process handle until the old event loop shuts down.
            threading.Thread(target=child.wait, daemon=True).start()
        except BaseException:
            child.kill()
            child.wait()
            raise
    finally:
        os.close(reader)


def install(root, current, info, cancelled=None, *, current_core=None):
    import fcntl
    info = manifest(json.dumps(info, ensure_ascii=False).encode("utf8"))
    root = Path(root)
    if not needs_update(info, current, current_core):
        raise ValueError("不能重复安装")
    with tempfile.TemporaryDirectory(prefix=".openpal4-new-", dir=root) as directory:
        stage = Path(directory)
        with (stage / info["file"]).open("x+b") as stream:
            download(info, stream, cancelled)
            unpack(stream, stage, info["portVersion"], expected_core=info["coreVersion"])
        check_active(cancelled)
        lock = os.open(root, os.O_DIRECTORY | os.O_RDONLY)
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
            metadata = root / "port_version.py"
            lines = metadata.read_text("utf8").splitlines() if stat.S_ISREG(metadata.lstat().st_mode) else []
            if (f'VERSION = "{current}"' not in lines or
                    (current_core is not None and f'CORE_VERSION = "{current_core}"' not in lines)):
                raise ValueError("安装目录版本已变化，请重新打开启动器")
            replace_files(root, stage)
        finally:
            os.close(lock)


def replace_files(root, stage):
    # Keep old inodes until the new launcher starts; unrelated files never move.
    backup = Path(tempfile.mkdtemp(prefix=".openpal4-backup-", dir=root))
    changed = []
    try:
        package = FILES | {name for name in OPTIONAL_FILES if (stage / name).is_file()}
        for name in sorted(package, key=lambda n: (n == "OpenPAL4", n)):
            target = root / name
            try:
                mode = target.lstat().st_mode
            except FileNotFoundError:
                mode = None
            if mode is not None:
                if not stat.S_ISREG(mode):
                    raise ValueError("拒绝替换链接或目录：" + name)
                os.link(target, backup / name)
            os.replace(stage / name, target)
            changed.append((name, mode is not None))
        restart(root)
    except BaseException as failure:
        incomplete = False
        for name, existed in reversed(changed):
            try:
                if existed:
                    os.replace(backup / name, root / name)
                else:
                    (root / name).unlink()
            except OSError:
                incomplete = True
        if incomplete:
            raise RuntimeError("未能完全回滚，备份保留在：" + str(backup)) from failure
        shutil.rmtree(backup, ignore_errors=True)
        raise
    shutil.rmtree(backup, ignore_errors=True)
