#!/usr/bin/env python3
"""Generate updates/<channel>.json beside the final Apple package."""
import argparse
from datetime import date, datetime, timezone
import hashlib
import json
import os
import plistlib
import re
import zipfile
from pathlib import Path

VERSIONS = Path(__file__).resolve().parents[2] / "versions"
PORTS = {"ios": "ios", "macos-arm64": "macos", "macos-x86_64": "macos"}
GITEE_SLUG = re.compile(r"[A-Za-z0-9_-][A-Za-z0-9_.-]{0,99}/[A-Za-z0-9_-][A-Za-z0-9_.-]{0,99}")


def source_versions(channel):
    port = PORTS[channel]
    core, version, code = ((VERSIONS / f"{key}.txt").read_text(encoding="utf-8").strip()
                           for key in ("core", port, port + "-code"))
    for value in (core, version):
        if not re.fullmatch(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}", value):
            raise ValueError("Expected a three-component release version")
    if not re.fullmatch("[1-9][0-9]{0,9}", code) or int(code) > 2100000000:
        raise ValueError("Invalid bundle build number")
    return core, version, code


def bundle_info(channel, package):
    plist = "Payload/OpenPAL4.app/Info.plist" if channel == "ios" else "OpenPAL4.app/Contents/Info.plist"
    with zipfile.ZipFile(package) as archive:
        return plistlib.loads(archive.read(plist))


def generate(channel, package, notes):
    core, version, code = source_versions(channel)
    ios = channel == "ios"
    info = bundle_info(channel, package)
    if (info["CFBundleShortVersionString"], info["CFBundleVersion"]) != (version, code):
        raise ValueError(f"Bundle version or build differs from launcher/versions for {channel}")
    # Pre-split bundles can omit the long display string. Always check the
    # embedded core too when present so stale packages are not relabelled.
    long_version = info.get("CFBundleLongVersionString")
    if long_version and long_version != f"OpenPAL4 {version} (core {core})":
        raise ValueError("Bundle core version differs from launcher/versions/core.txt")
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
        "coreVersion": core,
        "releaseNotes": notes,
        "file": package.name,
        "size": size,
        "sha256": digest.hexdigest(),
    }
    raw = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    if len(raw) > 4096:
        raise ValueError("Manifest exceeds 4096 bytes")
    return raw


def generate_alt_source(package, update, repo, release_date):
    """Build an AltStore Classic/SideStore source for the same unsigned IPA."""
    if not GITEE_SLUG.fullmatch(repo) or ".." in repo:
        raise ValueError("Expected a Gitee owner/repo slug for the AltSource")
    manifest = json.loads(update)
    info = bundle_info("ios", package)
    version, build = info["CFBundleShortVersionString"], info["CFBundleVersion"]
    expected_tag = f"ios-v{version}-c{build}"
    expected_file = f"OpenPAL4-{version}-{build}-iOS-arm64-unsigned.ipa"
    _, checked_version, checked_build = source_versions("ios")
    if ((version, build) != (checked_version, checked_build) or
            (manifest["versionName"], manifest["versionCode"]) != (version, int(build)) or
            manifest["tag"] != expected_tag or manifest["file"] != expected_file or package.name != expected_file or
            manifest["size"] != package.stat().st_size):
        raise ValueError("The AltSource must describe the verified iOS update IPA")
    bundle_id = info.get("CFBundleIdentifier", "")
    minimum = info.get("MinimumOSVersion", "")
    if (not isinstance(bundle_id, str) or not re.fullmatch(r"[A-Za-z0-9.-]+", bundle_id) or
            not isinstance(minimum, str) or not re.fullmatch(r"[0-9]+(?:\.[0-9]+){1,2}", minimum)):
        raise ValueError("The IPA must declare a bundle identifier and minimum iOS version")

    root = f"https://gitee.com/{repo}"
    icon = f"{root}/raw/main/game/ports/common/res/drawable-xxxhdpi/ic_launcher_photo.png"
    permissions = {key: value for key, value in info.items() if key.endswith("UsageDescription")}
    source = {
        "name": "OpenPAL4",
        "website": root,
        "apps": [{
            "name": "OpenPAL4",
            "bundleIdentifier": bundle_id,
            "developerName": "OpenPAL4",
            "localizedDescription": "开源仙剑4 iOS 移植。需要用户自行提供正版游戏数据。",
            "iconURL": icon,
            "versions": [{
                "version": version,
                "buildVersion": build,
                "date": release_date.isoformat(),
                "localizedDescription": manifest["releaseNotes"],
                "downloadURL": f"{root}/releases/download/{expected_tag}/{expected_file}",
                "size": manifest["size"],
                "minOSVersion": minimum,
            }],
            # The official iOS packager exports an unsigned app without entitlements.
            "appPermissions": {"entitlements": [], "privacy": permissions},
        }],
        "news": [],
    }
    return (json.dumps(source, ensure_ascii=False, indent=2) + "\n").encode("utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("channel", choices=tuple(PORTS))
    parser.add_argument("package", type=Path)
    parser.add_argument("--alt-source", type=Path, help="also write an iOS AltStore Classic/SideStore source")
    parser.add_argument("--gitee-repo", default="betesla/OpenPAL4", help="Gitee owner/repo for the AltSource")
    parser.add_argument("--release-date", type=date.fromisoformat, help="AltSource release date (default: UTC today)")
    args = parser.parse_args()
    target = args.package.parent / "updates" / f"{args.channel}.json"
    if args.alt_source and (args.channel != "ios" or args.alt_source.resolve() in
                            (target.resolve(), args.package.resolve())):
        parser.error("--alt-source requires iOS and a separate output file")
    data = generate(args.channel, args.package, os.getenv("RELEASE_NOTES", "").strip())
    source = None
    if args.alt_source:
        source = generate_alt_source(args.package, data, args.gitee_repo,
                                     args.release_date or datetime.now(timezone.utc).date())
    target.parent.mkdir(exist_ok=True)
    target.write_bytes(data)
    print(target)
    if args.alt_source:
        args.alt_source.parent.mkdir(parents=True, exist_ok=True)
        args.alt_source.write_bytes(source)
        print(args.alt_source)
