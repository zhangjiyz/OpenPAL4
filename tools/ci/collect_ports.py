"""Collect verified port artifacts from successful public main workflows."""
import argparse
from datetime import date
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[2]
REPO = "betesla/OpenPAL4"
API = "repos/" + REPO + "/actions/"
SHA_RE = re.compile(r"[0-9a-f]{40}\Z")
VERSION_RE = re.compile(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}\Z")
CHANNELS = {
    "windows": ".github/workflows/vk-windows.yml",
    "linux": ".github/workflows/vk-linux.yml",
    "android": ".github/workflows/vk-android.yml",
    "ios": ".github/workflows/vk-ios.yml",
    "macos-arm64": ".github/workflows/vk-macos.yml",
    "macos-x86_64": ".github/workflows/vk-macos.yml",
    "switch": ".github/workflows/vk-switch.yml",
    "harmonyos": ".github/workflows/vk-harmonyos.yml",
    "windows-arm64": ".github/workflows/vk-desktop-arm64.yml",
    "linux-arm64": ".github/workflows/vk-desktop-arm64.yml",
}
MAX_FILE = 512 * 1024 * 1024
MAX_ARTIFACT = 1024 * 1024 * 1024


def fail(message):
    raise ValueError(message)


def parse_json(raw, label="JSON"):
    def unique(items):
        value = dict(items)
        if len(value) != len(items):
            fail(label + " contains duplicate keys")
        return value
    return json.loads(raw.decode("utf-8"), object_pairs_hook=unique)


def file_sha(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def bytes_sha(data):
    return hashlib.sha256(data).hexdigest()


def safe_plain_name(name):
    return (isinstance(name, str) and bool(name) and name not in (".", "..") and
            re.fullmatch(r"[A-Za-z0-9_.+() -]+", name) is not None and
            "/" not in name and "\\" not in name and ":" not in name)


def artifact_files(raw):
    """Read a GitHub artifact ZIP without extracting untrusted paths."""
    files = {}
    folded = set()
    total = 0
    try:
        with zipfile.ZipFile(io.BytesIO(raw)) as archive:
            entries = archive.infolist()
            if not entries or len(entries) > 4096:
                fail("Artifact inventory is empty or too large")
            for item in entries:
                name = item.filename
                mode = (item.external_attr >> 16) & 0xF000
                if (item.is_dir() or not safe_plain_name(name) or name.casefold() in folded or
                        mode not in (0, stat.S_IFREG) or item.flag_bits & 1 or
                        not 0 < item.file_size <= MAX_FILE):
                    fail("Unsafe artifact member: " + str(name))
                folded.add(name.casefold())
                total += item.file_size
                if total > MAX_ARTIFACT:
                    fail("Artifact expands beyond the size limit")
                data = archive.read(item)
                if len(data) != item.file_size:
                    fail("Truncated artifact member: " + name)
                files[name] = data
    except (zipfile.BadZipFile, OSError, RuntimeError) as error:
        raise ValueError("Invalid GitHub artifact archive") from error
    return files


def verify_sums(files, sums_name="SHA256SUMS.txt"):
    if sums_name not in files:
        fail("Missing " + sums_name)
    seen = set()
    try:
        lines = files[sums_name].decode("ascii").splitlines()
    except UnicodeDecodeError as error:
        raise ValueError("Invalid checksum file encoding") from error
    for line in lines:
        match = re.fullmatch(r"([0-9a-fA-F]{64})  ([A-Za-z0-9_.+-]+)", line)
        if not match:
            fail("Invalid checksum line")
        digest, name = match.groups()
        if name in seen or name == sums_name or name not in files:
            fail("Unexpected checksum entry: " + name)
        seen.add(name)
        if bytes_sha(files[name]) != digest.lower():
            fail("Checksum mismatch: " + name)
    if seen != set(files) - {sums_name}:
        fail("Checksum inventory differs from artifact inventory")


def validate_pe(data, machine=0x8664):
    if len(data) < 70 or data[:2] != b"MZ":
        fail("Invalid Windows PE file")
    offset = int.from_bytes(data[60:64], "little")
    if offset < 64 or offset + 6 > len(data) or data[offset:offset + 4] != b"PE\0\0":
        fail("Invalid Windows PE signature")
    actual = int.from_bytes(data[offset + 4:offset + 6], "little")
    if actual != machine:
        fail("Windows PE machine mismatch")


def validate_elf(data, machine):
    if len(data) < 20 or data[:4] != b"\x7fELF" or data[4] != 2 or data[5] not in (1, 2):
        fail("Invalid Linux ELF64")
    order = "little" if data[5] == 1 else "big"
    if int.from_bytes(data[18:20], order) != machine:
        fail("Linux ELF architecture mismatch")


def validate_macho(data, machine):
    if len(data) < 8:
        fail("Truncated Apple Mach-O executable")
    magic = data[:4]
    if magic in (b"\xcf\xfa\xed\xfe", b"\xfe\xed\xfa\xcf"):
        order = "little" if magic[0] == 0xcf else "big"
        if int.from_bytes(data[4:8], order) != machine:
            fail("Apple Mach-O architecture mismatch")
        return
    if magic in (b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"):
        order = "big" if magic[0] == 0xca else "little"
        count = int.from_bytes(data[4:8], order)
        if count > 64 or 8 + count * 20 > len(data):
            fail("Invalid Apple universal binary")
        if not any(int.from_bytes(data[8 + i * 20:12 + i * 20], order) == machine for i in range(count)):
            fail("Apple universal binary lacks the required architecture")
        return
    fail("Unsupported Apple executable format")


def validate_zip(path, max_total=MAX_ARTIFACT):
    try:
        with zipfile.ZipFile(path) as archive:
            entries = archive.infolist()
            names = set()
            total = 0
            for item in entries:
                name = item.filename
                parts = name.rstrip("/").split("/")
                mode = (item.external_attr >> 16) & 0xF000
                if (not name or name.startswith(("/", "\\")) or "\\" in name or ":" in name or
                        any(part in ("", ".", "..") for part in parts) or name.casefold() in names or
                        mode == stat.S_IFLNK):
                    fail("Unsafe package member: " + name)
                names.add(name.casefold())
                total += item.file_size
                if total > max_total:
                    fail("Package expands beyond the size limit")
            bad = archive.testzip()
            if bad:
                fail("Corrupt package member: " + bad)
            return archive, entries
    except (zipfile.BadZipFile, OSError) as error:
        raise ValueError("Invalid ZIP package") from error


def version_for(channel):
    key = channel.split("-", 1)[0]
    value = (ROOT / "launcher/versions" / (key + ".txt")).read_text(encoding="utf-8").strip()
    if not VERSION_RE.fullmatch(value):
        fail("Invalid port version: " + key)
    return value


def core_version():
    value = (ROOT / "launcher/versions/core.txt").read_text(encoding="utf-8").strip()
    if not VERSION_RE.fullmatch(value):
        fail("Invalid core version")
    return value


def release_notes():
    value = (ROOT / "launcher/versions/release-notes.txt").read_text(encoding="utf-8-sig").strip()
    if not value or len(value.encode("utf-16-le")) > 2400 or re.search(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f-\x9f]", value):
        fail("Invalid release notes")
    return value


def legacy_manifest(channel, package, version, core, notes):
    info = {
        "platform": channel,
        "tag": channel + "-v" + version,
        "versionName": version,
        "portVersion": version,
        "coreVersion": core,
        "releaseNotes": notes,
        "file": package.name,
        "size": package.stat().st_size,
        "sha256": file_sha(package),
    }
    if not 0 < info["size"] <= MAX_FILE:
        fail("Invalid release package size")
    return info


def write_json(path, value):
    path.write_bytes((json.dumps(value, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8"))


def gh_json(endpoint):
    command = ["gh", "api", API + endpoint]
    try:
        result = subprocess.run(command, check=False, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                timeout=90)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError("GitHub CLI request failed") from error
    if result.returncode:
        raise RuntimeError("GitHub API request failed")
    try:
        return parse_json(result.stdout, "GitHub response")
    except (UnicodeDecodeError, json.JSONDecodeError) as error:
        raise RuntimeError("Invalid GitHub API response") from error


def valid_run(run, sha, workflow):
    head_repo = run.get("head_repository") or {}
    return (run.get("path") == workflow and run.get("head_sha") == sha and
            run.get("head_branch") == "main" and head_repo.get("full_name") == REPO and
            run.get("event") in ("push", "workflow_dispatch") and
            run.get("status") == "completed" and run.get("conclusion") == "success")


def verify_artifact_provenance(artifact, run, sha):
    run_data = artifact.get("workflow_run") or {}
    digest = artifact.get("digest")
    return (not artifact.get("expired") and run_data.get("id") == run.get("id") and
            run_data.get("head_sha") == sha and isinstance(digest, str) and
            re.fullmatch(r"sha256:[0-9a-f]{64}", digest) is not None and
            type(artifact.get("size_in_bytes")) is int and artifact["size_in_bytes"] > 0)


def artifact_list(run):
    response = gh_json(f"runs/{run['id']}/artifacts?per_page=100")
    artifacts = response.get("artifacts") if isinstance(response, dict) else None
    if not isinstance(artifacts, list):
        fail("Missing GitHub artifact list")
    return artifacts


def workflow_run(sha, channel):
    workflow = CHANNELS[channel]
    response = gh_json(f"runs?head_sha={sha}&per_page=100")
    runs = response.get("workflow_runs") if isinstance(response, dict) else None
    if not isinstance(runs, list):
        fail("Missing GitHub workflow runs")
    runs = [run for run in runs if valid_run(run, sha, workflow)]
    runs.sort(key=lambda run: (run.get("run_started_at", ""), run.get("run_number", 0)), reverse=True)
    expected = None
    if channel in ("windows", "linux", "android", "switch", "harmonyos", "windows-arm64", "linux-arm64"):
        artifact_channel = {"windows": "windows", "linux": "linux", "android": "android",
                            "switch": "switch", "harmonyos": "harmonyos",
                            "windows-arm64": "windows-arm64", "linux-arm64": "linux-arm64"}[channel]
        expected = f"OpenPAL4-VK-{artifact_channel}-{sha}"
    for run in runs:
        artifacts = artifact_list(run)
        if expected is None:
            good = [item for item in artifacts if not item.get("expired")]
        else:
            good = [item for item in artifacts if item.get("name") == expected and not item.get("expired")]
        if good:
            return run, good
    raise RuntimeError("No successful public main workflow artifact for " + channel)


def download_artifact(artifact, run, sha, cache):
    if not verify_artifact_provenance(artifact, run, sha):
        fail("Artifact provenance or SHA-256 metadata mismatch")
    path = cache / (str(artifact["id"]) + ".zip")
    command = ["gh", "api", API + f"artifacts/{artifact['id']}/zip"]
    try:
        with path.open("xb") as stream:
            result = subprocess.run(command, stdout=stream, stderr=subprocess.PIPE, timeout=600, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError("GitHub artifact download failed") from error
    if result.returncode or path.stat().st_size > MAX_ARTIFACT:
        fail("GitHub artifact download failed or exceeded size limit")
    expected = artifact["digest"].removeprefix("sha256:")
    if file_sha(path) != expected:
        fail("GitHub artifact digest mismatch")
    # upload-artifact v7 with archive:false returns the exact file, even
    # through the /zip API. Do not unpack the signed app as an artifact ZIP.
    if run["path"] in (CHANNELS["ios"], CHANNELS["macos-arm64"]):
        return {artifact["name"]: path.read_bytes()}
    return artifact_files(path.read_bytes())


def collect_run_artifacts(sha, channel, cache):
    run, artifacts = workflow_run(sha, channel)
    files = {}
    for artifact in artifacts:
        block = download_artifact(artifact, run, sha, cache)
        for name, data in block.items():
            if name in files:
                fail("Duplicate file in workflow artifacts: " + name)
            files[name] = data
    return run, files


def output_file(directory, name, data):
    if not safe_plain_name(name) or not data:
        fail("Invalid output package")
    target = directory / name
    target.write_bytes(data)
    return target


def validate_windows_x64(files, version):
    required = import_ci_tools()[0].WINDOWS
    verify_sums(files)
    if set(files) - required not in ({"libmpv-2.dll"}, {"mpv-2.dll"}) or not required <= set(files):
        fail("Unexpected Windows VK artifact inventory")
    for name, data in files.items():
        if not data:
            fail("Empty Windows release file: " + name)
        if name.lower().endswith((".exe", ".dll")):
            validate_pe(data, 0x8664)
    package_name = f"OpenPAL4-Windows-VK-{version}-x64.zip"
    return package_name


def zip_files(path, files):
    with zipfile.ZipFile(path, "x", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as archive:
        for name, data in sorted(files.items()):
            info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = (stat.S_IFREG | 0o644) << 16
            archive.writestr(info, data)
    validate_zip(path)


def import_ci_tools():
    sys.path.insert(0, str(ROOT / "tools/ci"))
    sys.path.insert(0, str(ROOT / "launcher/ports/linux"))
    import desktop_arm64
    import linux_update
    import promote_update
    import switch_release
    return desktop_arm64, linux_update, promote_update, switch_release


def collect_windows_x64(sha, stage, cache, core, notes):
    run, files = collect_run_artifacts(sha, "windows", cache)
    if set(files) == set():
        fail("Empty Windows artifact")
    verify_sums(files)
    port = version_for("windows")
    filename = validate_windows_x64(files, port)
    folder = stage / "windows"
    folder.mkdir()
    package = folder / filename
    zip_files(package, files)
    info = legacy_manifest("windows", package, port, core, notes)
    promote_update = import_ci_tools()[2]
    promote_update.validate("windows", info)
    write_json(folder / "windows.json", info)
    return run


def collect_linux_x64(sha, stage, cache, core, notes):
    run, files = collect_run_artifacts(sha, "linux", cache)
    port = version_for("linux")
    filename = "OpenPAL4-Linux-x86_64.tar.gz"
    if set(files) != {filename, "SHA256SUMS.txt"}:
        fail("Unexpected Linux VK artifact inventory")
    verify_sums(files)
    desktop_arm64, linux_update, promote_update, _ = import_ci_tools()
    package = stage / "linux" / filename
    package.parent.mkdir()
    package.write_bytes(files[filename])
    with tempfile.TemporaryDirectory() as temp, io.BytesIO(files[filename]) as stream:
        linux_update.unpack(stream, Path(temp), port, channel="linux", expected_core=core)
        if (Path(temp) / "openpal4.png").read_bytes() != (ROOT / "assets/branding/openpal4.png").read_bytes():
            fail("Linux package icon differs from source")
    info = legacy_manifest("linux", package, port, core, notes)
    linux_update.manifest((json.dumps(info, ensure_ascii=False) + "\n").encode("utf-8"), "linux")
    promote_update.validate("linux", info)
    write_json(package.parent / "linux.json", info)
    return run


def collect_desktop_arm64(sha, channel, stage, cache):
    run, files = collect_run_artifacts(sha, channel, cache)
    filename = (f"OpenPAL4-Windows-VK-{version_for('windows')}-arm64.zip" if channel == "windows-arm64"
                else "OpenPAL4-Linux-arm64.tar.gz")
    index_name = channel + ".json"
    if set(files) != {filename, index_name}:
        fail("Unexpected desktop ARM64 artifact inventory")
    folder = stage / channel
    folder.mkdir()
    (folder / filename).write_bytes(files[filename])
    (folder / index_name).write_bytes(files[index_name])
    desktop_arm64, _, _, _ = import_ci_tools()
    info_path = desktop_arm64.package_info(channel, folder)
    info = parse_json(info_path.read_bytes(), "ARM64 manifest")
    return run, info


def collect_windows_arm64(sha, stage, cache):
    run, info = collect_desktop_arm64(sha, "windows-arm64", stage, cache)
    # The native desktop ARM64 builder writes the compatibility channel index.
    return run


def collect_linux_arm64(sha, stage, cache):
    run, info = collect_desktop_arm64(sha, "linux-arm64", stage, cache)
    return run


def locate_sdk_tool(name):
    found = shutil.which(name)
    if found:
        return Path(found)
    for variable in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        root = os.environ.get(variable)
        if not root:
            continue
        build_tools = Path(root) / "build-tools"
        if not build_tools.is_dir():
            continue
        versions = sorted((item for item in build_tools.iterdir() if item.is_dir()),
                          key=lambda item: tuple(int(p) if p.isdigit() else -1 for p in item.name.split(".")),
                          reverse=True)
        for directory in versions:
            for candidate_name in (name + ".exe", name + ".bat", name):
                candidate = directory / candidate_name
                if candidate.is_file():
                    return candidate
    fail("Android SDK build-tools command not found: " + name)


def validate_signed_apk(apk, apksigner):
    expected = os.environ.get("PAL4_ANDROID_CERT_SHA256", "")
    expected = re.sub(r"[^0-9a-fA-F]", "", expected).lower()
    if not re.fullmatch(r"[0-9a-f]{64}", expected):
        fail("PAL4_ANDROID_CERT_SHA256 must be the trusted 32-byte signer fingerprint")
    if not apk.is_file() or apk.is_symlink() or not 0 < apk.stat().st_size <= MAX_FILE:
        fail("Android APK is missing or invalid")
    try:
        result = subprocess.run([str(apksigner), "verify", "--print-certs", str(apk)],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
                                timeout=120, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError("Could not verify Android APK signature") from error
    if result.returncode:
        fail("Android APK signature verification failed")
    certs = re.findall(r"certificate SHA-256 digest:\s*([0-9a-fA-F:]+)", result.stdout, re.IGNORECASE)
    normalized = [re.sub(r"[^0-9a-fA-F]", "", value).lower() for value in certs]
    if len(normalized) != 1 or normalized[0] != expected:
        fail("Android APK signer does not match PAL4_ANDROID_CERT_SHA256")


def validate_android_ci(files, aapt):
    filename = "OpenPAL4-Android-arm64-unsigned.apk"
    if set(files) != {filename, "SHA256SUMS.txt"}:
        fail("Unexpected Android CI artifact inventory")
    verify_sums(files)
    apk = files[filename]
    with zipfile.ZipFile(io.BytesIO(apk)) as package:
        if package.testzip() or len(package.namelist()) != len(set(package.namelist())):
            fail("Invalid Android CI APK")
        names = set(package.namelist())
        if not {"lib/arm64-v8a/libpal4_android.so", "lib/arm64-v8a/libpal4_launcher.so"} <= names:
            fail("Android CI APK lacks required ARM64 libraries")
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / filename
        path.write_bytes(apk)
        try:
            output = subprocess.check_output([str(aapt), "dump", "badging", str(path)],
                                             text=True, stderr=subprocess.DEVNULL, timeout=90)
        except (OSError, subprocess.SubprocessError) as error:
            raise RuntimeError("Could not inspect Android CI artifact") from error
    if "package: name='org.pal4.port.ci'" not in output or "versionName='0.0.0-ci." not in output:
        fail("Android CI APK is not marked as a disposable test build")


def collect_android(sha, stage, cache, apk_source):
    run, files = collect_run_artifacts(sha, "android", cache)
    aapt = locate_sdk_tool("aapt")
    validate_android_ci(files, aapt)  # Verified for provenance only; never delivered.
    apksigner = locate_sdk_tool("apksigner")
    validate_signed_apk(apk_source, apksigner)
    folder = stage / "android"
    folder.mkdir()
    package = folder / f"OpenPAL4-Android-{version_for('android')}-arm64-update.apk"
    shutil.copyfile(apk_source, package)
    if file_sha(package) != file_sha(apk_source):
        fail("Signed Android APK changed while staging")
    output = folder / "latest.json"
    command = [sys.executable, "-B", str(ROOT / "launcher/ports/android/write_update_manifest.py"),
               "--apk", str(package), "--aapt", str(aapt), "--output", str(output)]
    try:
        result = subprocess.run(command, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                                timeout=180, check=False)
    except (OSError, subprocess.TimeoutExpired) as error:
        raise RuntimeError("Could not generate Android update manifest") from error
    if result.returncode or not output.is_file():
        fail("Android update manifest generation failed")
    info = parse_json(output.read_bytes(), "Android manifest")
    _, _, promote_update, _ = import_ci_tools()
    promote_update.validate("android", info)
    return run


def collect_switch(sha, stage, cache):
    run, files = collect_run_artifacts(sha, "switch", cache)
    folder = stage / "switch"
    folder.mkdir()
    allowed = {f"OpenPAL4-Switch-{version_for('switch')}.nro", "latest.json", "SHA256SUMS.txt", "NVK-NOTICE.md"}
    if set(files) != allowed:
        fail("Switch artifact must retain exactly its original four files")
    for name, data in files.items():
        (folder / name).write_bytes(data)
    _, _, _, switch_release = import_ci_tools()
    info, artifacts = switch_release.validate(
        folder, version_for("switch"),
        (ROOT / "game/ports/switch/release-notes.txt").read_text(encoding="utf-8").rstrip("\n"))
    if len(artifacts) != 4 or {path.name for path in artifacts} != allowed:
        fail("Switch validation changed the four-file inventory")
    return run


def collect_apple(sha, channel, stage, cache):
    make_update = __import__("runpy").run_path(str(ROOT / "launcher/ports/apple/make_update.py"))
    package_name = {
        "ios": f"OpenPAL4-{version_for('ios')}-{(ROOT / 'launcher/versions/ios-code.txt').read_text(encoding='utf-8').strip()}-iOS-arm64-unsigned.ipa",
        "macos-arm64": "OpenPAL4-macOS-AppleSilicon.zip",
        "macos-x86_64": "OpenPAL4-macOS-Intel.zip",
    }[channel]
    manifest_name = channel + ".json"
    # Apple uses archive:false: every uploaded package/manifest is its own raw
    # artifact. Download only the exact artifacts for this matrix leg; never
    # merge unrelated matrix output or treat a macOS app ZIP as an artifact ZIP.
    workflow = CHANNELS[channel]
    response = gh_json(f"runs?head_sha={sha}&per_page=100")
    runs = response.get("workflow_runs") if isinstance(response, dict) else None
    if not isinstance(runs, list):
        fail("Missing GitHub workflow runs")
    runs = [run for run in runs if valid_run(run, sha, workflow)]
    runs.sort(key=lambda run: (run.get("run_started_at", ""), run.get("run_number", 0)), reverse=True)
    required_names = {package_name, manifest_name}
    # altstore.json is emitted only for the official iOS workflow.
    if channel == "ios":
        required_names.add("altstore.json")
    selected_run = None
    selected_artifacts = None
    for run in runs:
        by_name = {item.get("name"): item for item in artifact_list(run)
                   if isinstance(item.get("name"), str) and not item.get("expired")}
        if required_names <= set(by_name):
            selected_run = run
            selected_artifacts = {name: by_name[name] for name in required_names}
            break
    if selected_run is None:
        raise RuntimeError("No successful Apple raw artifacts for " + channel)
    files = {}
    for name, artifact in selected_artifacts.items():
        block = download_artifact(artifact, selected_run, sha, cache)
        if set(block) != {name}:
            fail("Apple raw artifact did not contain exactly " + name)
        files[name] = block[name]
    folder = stage / channel
    folder.mkdir()
    package = folder / package_name
    package.write_bytes(files[package_name])
    # The package is a real app ZIP/IPA, not the GitHub artifact envelope.
    # make_update validates bundle identity and version; retain archive entries
    # as-is because macOS app ZIPs legitimately include directory/symlink entries.
    info_name = manifest_name
    artifact_info = parse_json(files[info_name], "Apple manifest")
    generated = make_update["generate"](channel, package, artifact_info.get("releaseNotes", ""))
    if parse_json(generated, "Generated Apple manifest") != artifact_info:
        fail("Apple workflow manifest differs from the source packager")
    write_json(folder / info_name, artifact_info)
    _, _, promote_update, _ = import_ci_tools()
    promote_update.validate(channel, artifact_info)
    bundle = make_update["bundle_info"](channel, package)
    executable = bundle.get("CFBundleExecutable")
    if not isinstance(executable, str) or not safe_plain_name(executable):
        fail("Apple bundle executable name is invalid")
    binary_path = ("Payload/OpenPAL4.app/" + executable if channel == "ios" else
                   "OpenPAL4.app/Contents/MacOS/" + executable)
    with zipfile.ZipFile(package) as archive:
        if archive.testzip():
            fail("Corrupt Apple application package")
        binary = archive.read(binary_path)
        validate_macho(binary, 0x0100000C if channel in ("ios", "macos-arm64") else 0x01000007)
        if channel == "macos-arm64":
            icon = archive.read("OpenPAL4.app/Contents/Resources/OpenPAL4.icns")
            if icon != (ROOT / "assets/branding/openpal4.icns").read_bytes():
                fail("macOS icon differs from source")
        if channel == "ios":
            for icon_name in ("Payload/OpenPAL4.app/AppIcon60x60@2x.png",
                              "Payload/OpenPAL4.app/AppIcon76x76@2x~ipad.png"):
                if archive.getinfo(icon_name).file_size <= 0:
                    fail("iOS app icon is missing")
    if channel == "ios":
        alt_name = "altstore.json"
        alt = files.get(alt_name)
        if alt:
            alt_info = parse_json(alt, "AltStore source")
            try:
                release_date = date.fromisoformat(alt_info["apps"][0]["versions"][0]["date"])
            except (KeyError, TypeError, ValueError, IndexError) as error:
                raise ValueError("Invalid AltStore release date") from error
        else:
            release_date = date.today()
        alt = make_update["generate_alt_source"](package, generated, "cnb", release_date)
        if files.get(alt_name) and parse_json(alt, "Generated AltStore source") != parse_json(files[alt_name], "AltStore source"):
            fail("Apple workflow AltStore source differs from the packager")
        (folder / alt_name).write_bytes(alt)
    return run


def collect_harmonyos(sha, stage, cache):
    run, files = collect_run_artifacts(sha, "harmonyos", cache)
    name = "OpenPAL4-HarmonyOS-arm64-unsigned.hap"
    if set(files) != {name, "SHA256SUMS.txt"}:
        fail("Unexpected HarmonyOS artifact inventory")
    verify_sums(files)
    folder = stage / "harmonyos"
    folder.mkdir()
    hap = folder / name
    hap.write_bytes(files[name])
    verifier = __import__("runpy").run_path(str(ROOT / "game/ports/harmonyos/ci/verify_hap.py"))
    verifier["check"](hap)
    with zipfile.ZipFile(hap) as archive:
        app = parse_json(archive.read("module.json"), "HarmonyOS module manifest")["app"]
    if (app.get("versionName") != version_for("harmonyos") or
            app.get("versionCode") != int((ROOT / "launcher/versions/harmonyos-code.txt").read_text("utf-8").strip())):
        fail("HarmonyOS HAP version differs from launcher/versions")
    (folder / "SHA256SUMS.txt").write_bytes(files["SHA256SUMS.txt"])
    return run


def verify_checkout(sha):
    try:
        head = subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip()
        status = subprocess.check_output(["git", "status", "--porcelain"], cwd=ROOT, text=True)
    except (OSError, subprocess.CalledProcessError) as error:
        raise RuntimeError("Could not verify the local release checkout") from error
    if head != sha or status:
        fail("Collector requires a clean checkout at the requested public SHA")


def expand_ports(ports):
    selected = []
    for port in ports:
        values = {"windows": ("windows", "windows-arm64"),
                  "linux": ("linux", "linux-arm64"),
                  "macos": ("macos-arm64", "macos-x86_64")}.get(port, (port,))
        for channel in values:
            if channel not in selected:
                selected.append(channel)
    return selected


def collect(sha, output, ports, android_apk=None):
    if not SHA_RE.fullmatch(sha):
        fail("--sha must be a lowercase 40-character commit SHA")
    verify_checkout(sha)
    channels = expand_ports(ports)
    if ("android" in channels) != (android_apk is not None):
        fail("--android-apk is required exactly when collecting Android")
    output = Path(output).absolute()
    if output.exists() or output.is_symlink():
        fail("Output path already exists")
    output.parent.mkdir(parents=True, exist_ok=True)
    core = core_version()
    notes = release_notes()
    with tempfile.TemporaryDirectory(prefix=".collect-ports-", dir=output.parent) as temp:
        root = Path(temp)
        stage, cache = root / "result", root / "artifacts"
        stage.mkdir()
        cache.mkdir()
        for channel in channels:
            if channel == "windows":
                collect_windows_x64(sha, stage, cache, core, notes)
            elif channel == "linux":
                collect_linux_x64(sha, stage, cache, core, notes)
            elif channel == "android":
                collect_android(sha, stage, cache, Path(android_apk).absolute())
            elif channel == "switch":
                collect_switch(sha, stage, cache)
            elif channel == "harmonyos":
                collect_harmonyos(sha, stage, cache)
            elif channel in ("windows-arm64", "linux-arm64"):
                collect_desktop_arm64(sha, channel, stage, cache)
            elif channel in ("ios", "macos-arm64", "macos-x86_64"):
                collect_apple(sha, channel, stage, cache)
            else:
                fail("Unsupported output channel: " + channel)
        os.replace(stage, output)
    return output


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sha", required=True)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--ports", required=True, nargs="+",
                        choices=("windows", "linux", "android", "ios", "macos", "harmonyos", "switch"))
    parser.add_argument("--android-apk", type=Path, help="trusted signed Android update APK")
    args = parser.parse_args(argv)
    try:
        output = collect(args.sha, args.output, args.ports, args.android_apk)
    except (OSError, ValueError, RuntimeError, KeyError, IndexError, zipfile.BadZipFile) as error:
        parser.exit(1, f"collect_ports: {error}\n")
    print("Verified port files staged at " + str(output))


if __name__ == "__main__":
    main()
