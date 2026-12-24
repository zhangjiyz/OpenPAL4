"""Generate the Android OTA manifest for an already signed, verified update APK."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import subprocess
import tempfile
import zipfile


VERSIONS = Path(__file__).resolve().parents[2] / "versions"
CORE_VERSION = re.compile(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}")
ANDROID_VERSION = re.compile(r"[A-Za-z0-9][A-Za-z0-9._-]{0,39}")
ANDROID_CODE = re.compile(r"[1-9][0-9]{0,9}")
PACKAGE = re.compile(
    r"^package: name='org\.pal4\.port' versionCode='([^']+)' versionName='([^']+)'",
    re.MULTILINE,
)


def manifest_for(apk, aapt, notes, versions=VERSIONS):
    core = (versions / "core.txt").read_text(encoding="utf-8").strip()
    port = (versions / "android.txt").read_text(encoding="utf-8").strip()
    code = (versions / "android-code.txt").read_text(encoding="utf-8").strip()
    if not CORE_VERSION.fullmatch(core):
        raise ValueError("Expected a numeric x.y.z in launcher/versions/core.txt")
    if not ANDROID_VERSION.fullmatch(port) or ".." in port:
        raise ValueError("Invalid Android version in launcher/versions/android.txt")
    if not ANDROID_CODE.fullmatch(code) or int(code) > 2_100_000_000:
        raise ValueError("Invalid Android version code in launcher/versions/android-code.txt")
    if apk.name != f"OpenPAL4-Android-{port}-arm64-update.apk":
        raise ValueError(f"The update APK filename must contain the Android port version {port}")

    notes = notes.strip()
    if (not notes or len(notes.encode("utf-16-le")) // 2 > 1200 or
            any((ord(c) < 32 and c not in "\t\n\r") or 127 <= ord(c) <= 159 for c in notes)):
        raise ValueError("Release notes must be nonempty plain text of at most 1200 UTF-16 units")

    original = apk.stat()
    if not 0 < original.st_size <= 512 * 1024 * 1024:
        raise ValueError("The update APK must be between 1 byte and 512 MiB")
    badging = subprocess.check_output([aapt, "dump", "badging", apk], encoding="utf-8")
    package = PACKAGE.search(badging)
    if not package or package.groups() != (code, port):
        raise ValueError("APK application ID, Android versionName or Android versionCode does not match")
    if "application-debuggable" in badging or not re.search(r"^native-code: 'arm64-v8a'[ \t]*$", badging, re.MULTILINE):
        raise ValueError("The update APK must be non-debuggable and ARM64-only")
    with zipfile.ZipFile(apk) as package_zip:
        if any(name.startswith("assets/pal4-offline/") for name in package_zip.namelist()):
            raise ValueError("An offline APK with original game data is not an update package")

    digest = hashlib.sha256()
    with apk.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    after = apk.stat()
    if ((original.st_dev, original.st_ino, original.st_size, original.st_mtime_ns)
            != (after.st_dev, after.st_ino, after.st_size, after.st_mtime_ns)):
        raise ValueError("The APK changed while preparing its manifest")
    manifest = {
        "platform": "android",
        "tag": f"android-v{port}-c{code}",
        "versionCode": int(code),
        "versionName": port,
        "portVersion": port,
        "coreVersion": core,
        "releaseNotes": notes,
        "file": apk.name,
        "size": original.st_size,
        "sha256": digest.hexdigest(),
    }
    data = (json.dumps(manifest, ensure_ascii=False, separators=(",", ":")) + "\n").encode("utf-8")
    if len(data) > 4096:
        raise ValueError("The Android update manifest exceeds 4096 bytes")
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--apk", type=Path, required=True)
    parser.add_argument("--aapt", type=Path, required=True, help="Android SDK build-tools aapt executable")
    parser.add_argument("--notes", type=Path, required=True, help="UTF-8 release notes file")
    parser.add_argument("--output", type=Path, required=True, help="Path for the generated latest.json")
    args = parser.parse_args()
    if args.output.resolve() in (args.apk.resolve(), args.notes.resolve()):
        parser.error("Output must not overwrite the APK or release notes")

    temporary = None
    try:
        data = manifest_for(args.apk, args.aapt, args.notes.read_text(encoding="utf-8-sig"))
        args.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=args.output.parent, prefix=".android-index-", delete=False) as stream:
            temporary = Path(stream.name)
            stream.write(data)
        temporary.replace(args.output)
    except (OSError, ValueError, subprocess.CalledProcessError, zipfile.BadZipFile) as error:
        parser.error(str(error))
    finally:
        if temporary is not None:
            temporary.unlink(missing_ok=True)


if __name__ == "__main__":
    main()
