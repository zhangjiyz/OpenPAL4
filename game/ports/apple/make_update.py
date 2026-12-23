#!/usr/bin/env python3
"""Generate the Android-style latest.json from the final Apple package."""
import argparse
import hashlib
import json
import os
import plistlib
import re
import zipfile
from pathlib import Path


def generate(channel, package, notes):
    ios = channel == "ios"
    plist = "Payload/OpenPAL4.app/Info.plist" if ios else "OpenPAL4.app/Contents/Info.plist"
    with zipfile.ZipFile(package) as archive:
        info = plistlib.loads(archive.read(plist))
    version = info["CFBundleShortVersionString"]
    code = info["CFBundleVersion"]
    if not re.fullmatch(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}", version):
        raise ValueError("Expected a three-component release version")
    if not re.fullmatch("[1-9][0-9]{0,9}", code) or int(code) > 2100000000:
        raise ValueError("Invalid bundle build number")
    filenames = {
        "ios": f"OpenPAL4-{version}-{code}-iOS-arm64-unsigned.ipa",
        "macos-arm64": "OpenPAL4-macOS-AppleSilicon.zip",
        "macos-x86_64": "OpenPAL4-macOS-Intel.zip",
    }
    if package.name != filenames[channel]:
        raise ValueError(f"{package.name} does not match {channel}")
    size = package.stat().st_size
    if not 0 < size <= 512 * 1024 * 1024:
        raise ValueError("Invalid update size")
    if not notes:
        notes = ("适用于 iOS 15 及以上版本，下载后请自行签名安装。" if ios else
                 "适用于 macOS 12 及以上版本，退出游戏后解压并替换应用。")
    if len(notes.encode("utf-16-le")) > 2400 or re.search(r"[\x00-\x08\x0b\x0c\x0e-\x1f\x7f-\x9f]", notes):
        raise ValueError("Invalid release notes or more than 1200 UTF-16 code units")
    digest = hashlib.sha256()
    with package.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    manifest = {
        "tag": f"{channel}-v{version}-c{code}",
        "versionCode": int(code),
        "versionName": version,
        "portVersion": version,
        "releaseNotes": notes,
        "file": package.name,
        "size": size,
        "sha256": digest.hexdigest(),
    }
    raw = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    if len(raw) > 4096:
        raise ValueError("Manifest exceeds 4096 bytes")
    return raw


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("channel", choices=("ios", "macos-arm64", "macos-x86_64"))
    parser.add_argument("package", type=Path)
    args = parser.parse_args()
    data = generate(args.channel, args.package, os.getenv("RELEASE_NOTES", "").strip())
    target = args.package.parent / (args.channel + "-update") / "latest.json"
    target.parent.mkdir(exist_ok=True)
    target.write_bytes(data)
    print(target)
