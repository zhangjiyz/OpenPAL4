"""Full-platform releases. Core and Port select builds, not the release number."""
import argparse
from dataclasses import dataclass
import hashlib
import json
from pathlib import Path
import re
import shutil
import urllib.request

import promote_update as ota
from release_assets import PublicDownload
from release_git import CNB, HOSTS

VERSIONS = Path(__file__).resolve().parents[2] / "launcher" / "versions"
CODES = ("android", "ios", "macos", "harmonyos")


@dataclass(frozen=True)
class Target:
    channel: str
    name: str
    arch: str
    suffix: str
    hint: str
    variant: str = ""

    @property
    def port(self):
        return self.channel.split("-")[0]

    def filename(self, core, port):
        return f"OpenPAL4-{self.name}-{self.arch}{self.variant}-C{core}-P{port}.{self.suffix}"


TARGETS = (
    Target("windows", "Windows", "x64", "zip", "Intel / AMD"),
    Target("windows-arm64", "Windows", "arm64", "zip", "Windows on Arm"),
    Target("linux", "Linux", "x64", "tar.gz", "Ubuntu 24.04 · x86_64"),
    Target("linux-arm64", "Linux", "arm64", "tar.gz", "Ubuntu 24.04 · AArch64"),
    Target("macos-arm64", "macOS", "arm64", "zip", "Apple 芯片"),
    Target("macos-x86_64", "macOS", "x64", "zip", "Intel 芯片"),
    Target("android", "Android", "arm64", "apk", "正式签名 · 可覆盖安装"),
    Target("ios", "iOS", "arm64", "ipa", "iPhone / iPad · 需自签", "-unsigned"),
    Target("harmonyos", "HarmonyOS", "arm64", "hap", "原生鸿蒙 · 需自签", "-unsigned"),
    Target("switch", "Switch", "arm64", "nsp", "HOME 安装版", "-HOME"),
    Target("switch", "Switch", "arm64", "nro", "hbmenu 版"),
)
PORTS = tuple(dict.fromkeys(t.port for t in TARGETS))


def check(ok, why):
    if not ok:
        raise ValueError(why)


def number(text):
    check(isinstance(text, str) and re.fullmatch(r"[1-9][0-9]{0,9}", text) and
          int(text) <= 2147483647, "Invalid number: " + str(text))
    return int(text)


def read_versions(root=VERSIONS):
    def read(name):
        return (root / (name + ".txt")).read_text("utf8").strip()
    versions = {p: read(p) for p in ("core", *PORTS)}
    for value in versions.values():
        ota.version(value)
    codes = {p: number(read(p + "-code")) for p in CODES}
    check(max(codes.values()) <= 2100000000, "Build code out of range")
    return dict(release=number(read("release")), core=versions.pop("core"), ports=versions, codes=codes)


def plan(previous, current):
    if not previous:
        check(current["release"] == 1, "Missing previous release")
        return list(PORTS)
    check(current["release"] == previous["release"] + 1, "Expected next release number")
    core, old = ota.version(current["core"]), ota.version(previous["core"])
    check(core >= old, "Core downgrade")
    builds = []
    for port in PORTS:
        new = ota.version(current["ports"][port])
        before = ota.version(previous["ports"][port])
        check(new >= before, "Port downgrade: " + port)
        rebuild = core != old or new != before
        if port in CODES:
            delta = current["codes"][port] - previous["codes"][port]
            check(delta > 0 if rebuild else delta == 0, "Wrong package build number: " + port)
        if rebuild:
            builds.append(port)
    return builds


def cut(core=None, ports=None, root=VERSIONS):
    """Advance only requested dimensions. Native package codes follow actual builds."""
    previous = read_versions(root)
    ports = dict(ports or {})
    check(set(ports) <= set(PORTS), "Unknown port")
    changes = {"release": str(previous["release"] + 1)}
    for name, version in ({**ports, "core": core} if core else ports).items():
        before = previous["core"] if name == "core" else previous["ports"][name]
        check(ota.version(version) > ota.version(before), "Not a version bump: " + name)
        changes[name] = version
    for name in CODES:
        if core or name in ports:
            code = previous["codes"][name] + 1
            check(code <= 2100000000, "Build code overflow")
            changes[name + "-code"] = str(code)
    number(changes["release"])
    if "android-code" in changes:
        history = (root / "android-notes.txt").read_text("utf8")
        notes = (root / "release-notes.txt").read_text("utf8").strip()
        header = f'【{ports.get("android", previous["ports"]["android"])} · {changes["android-code"]}】'
        check(notes and len((header + "\n" + notes).encode("utf-16-le")) <= 2400, "Check Android notes")
        changes["android-notes"] = header + "\n" + notes + "\n\n" + history.rstrip()
    for name, value in changes.items():
        (root / (name + ".txt")).write_bytes((value + "\n").encode("utf8"))
    return plan(previous, read_versions(root))


def digest(file):
    with file.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def url(remote, tag, file):
    base = remote.removesuffix(".git") + ("/-/" if remote == CNB else "/")
    return f"{base}releases/download/{tag}/{file}"


def valid(file, record):
    return (file.is_file() and not file.is_symlink() and 0 < record["size"] <= 512 << 20 and
            file.stat().st_size == record["size"] and digest(file) == record["sha256"])


def reuse(record, destination):
    """Only fixed mirrors and canonical filenames. Never trust URLs from a catalog."""
    if valid(destination, record):
        return
    check(not destination.exists() and not destination.is_symlink(), "Conflicting file")
    tag = "R" + str(number(str(record["origin"])))
    for remote in HOSTS:
        try:
            opener = urllib.request.build_opener(PublicDownload(remote))
            with opener.open(url(remote, tag, destination.name), timeout=240) as stream:
                with destination.open("xb") as out:
                    remaining = record["size"]
                    check(0 < remaining <= 512 << 20, "Invalid size")
                    while remaining:
                        block = stream.read(min(remaining, 1 << 20))
                        if not block:
                            break
                        out.write(block)
                        remaining -= len(block)
                    complete = not remaining and not stream.read(1)
            if complete and valid(destination, record):
                return
        except OSError:
            pass
        destination.unlink(missing_ok=True)
    raise ValueError("No verified copy of " + destination.name)


def index_path(directory, channel):
    return directory / channel / ("latest.json" if channel in ("android", "switch") else channel + ".json")


def fresh(directory, target, versions):
    channel, port = target.channel, target.port
    if channel == "harmonyos":
        from zipfile import ZipFile
        path = directory / channel / "OpenPAL4-HarmonyOS-arm64-unsigned.hap"
        with ZipFile(path) as archive:
            app = json.loads(archive.read("module.json"))["app"]
        check(app["versionName"] == versions["ports"][port] and
              app["versionCode"] == versions["codes"][port], "Wrong HAP build")
        return path
    index = index_path(directory, channel)
    from cnb_release import manifest
    info = manifest(channel, index.read_bytes())
    path = index.parent / info["file"]
    check(valid(path, info) and info["versionName"] == versions["ports"][port] and
          info["coreVersion"] == versions["core"] and info.get("versionCode") == versions["codes"].get(port),
          "Wrong input: " + channel)
    if target.suffix == "nsp":
        from switch_home_release import home_assets
        return home_assets(info, path)[0]
    return path


def assemble(previous, versions, source, inputs, output, notes):
    check(re.fullmatch("[a-f0-9]{40}", source), "Invalid source commit")
    changed = plan(previous, versions)
    previous_files = {r["file"]: r for r in previous["artifacts"]} if previous else {}
    records = []
    output.mkdir(parents=True, exist_ok=True)
    for target in TARGETS:
        port = versions["ports"][target.port]
        name = target.filename(versions["core"], port)
        path = output / name
        if target.port in changed:
            local = fresh(inputs, target, versions)
            check(not local.is_symlink() and 0 < local.stat().st_size <= 512 << 20, "Invalid package")
            record = dict(channel=target.channel, file=name, source=source, origin=versions["release"],
                          size=local.stat().st_size, sha256=digest(local))
            if not path.exists():
                shutil.copyfile(local, path)
        else:
            record = previous_files[name]
            check(record["channel"] == target.channel and 1 <= record["origin"] <= previous["release"] and
                  re.fullmatch("[0-9a-f]{40}", record["source"]), "Invalid package provenance")
            reuse(record, path)
        check(valid(path, record), "Corrupt or conflicting file " + name)
        records.append(record)
    return dict(**versions, source=source, notes=notes, artifacts=records)


def manifests(catalog):
    tag = "R" + str(catalog["release"])
    result = {}
    for record in catalog["artifacts"]:
        channel = record["channel"]
        if channel == "harmonyos" or record["file"].endswith(".nsp"):
            continue
        port = channel.split("-")[0]
        v = catalog["ports"][port]
        info = dict(platform=channel, tag=tag, coreVersion=catalog["core"], portVersion=v, versionName=v,
                    releaseNotes=catalog["notes"], **{k: record[k] for k in ("file", "size", "sha256")})
        if port in CODES:
            info["versionCode"] = catalog["codes"][port]
        result[channel + "-release.json"] = info
    check(set(result) == {p + "-release.json" for p in ota.PORTS}, "Missing channel")
    return result


def page(remote, catalog):
    tag = "R" + str(catalog["release"])
    title = f'OpenPAL4 {tag} · 全平台下载 · Core {catalog["core"]}'
    detail = VERSIONS.parents[1] / "docs" / "release" / (tag + ".md")
    notes = detail.read_text("utf8").strip() if detail.exists() else catalog["notes"]
    rows = ["## 本次更新", "", notes, "",
            "## 选择安装包", "", "按系统和芯片选择一行。**x64** 即 x86_64；**arm64** 即 AArch64。", "",
            "| 平台 | 架构 | 下载 | 适用设备 / 安装方式 | Port | 来源 |",
            "| --- | --- | --- | --- | --- | --- |"]
    for target, record in zip(TARGETS, catalog["artifacts"], strict=True):
        origin = record["origin"]
        state = "本次更新" if origin == catalog["release"] else f"沿用 R{origin}"
        link = url(remote, tag, record["file"])
        rows.append(f'| {target.name} | {target.arch} | [{target.suffix.upper()}]({link}) | '
                    f'{target.hint} | {catalog["ports"][target.port]} | {state} |')
    rows += ["", "## 安装与更新", "",
             "- 不含原版游戏数据。请使用自己的正版数据；更新前保留存档，移动端请使用原签名覆盖安装。",
             "- Windows 解压后运行 pal4-windows-vulkan.exe；Linux 按包内 README 安装依赖，运行 OpenPAL4。请使用支持 Vulkan 的驱动。",
             "- Switch 二选一：HOME 版安装 NSP；hbmenu 版将 NRO 命名为 pal4_vulkan.nro，放入 sdmc:/switch/pal4-vulkan/。",
             "- HarmonyOS 为未签名 HAP，需要自行签名安装，不使用启动器 OTA。",
             "", "R 是整期发布号，C 是内核版本，P 是各平台移植版本。沿用包与来源版本字节一致。",
             f'[SHA-256 校验表]({url(remote, tag, "SHA256SUMS.txt")}) · '
             f'[构建来源与版本]({url(remote, tag, "release.json")})', "", "Source: " + catalog["source"]]
    return title, "\n".join(rows)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Start one complete release, independently advancing Core or Ports")
    parser.add_argument("--core")
    parser.add_argument("--port", nargs=2, action="append", metavar=("PORT", "VERSION"))
    args = parser.parse_args()
    print("Rebuild:", *cut(args.core, args.port))
