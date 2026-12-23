"""Verify Java and native platform isolation in a CI APK or a pair of local APKs."""

import argparse
from pathlib import Path
from zipfile import ZipFile

CLASSES = ("MapPanel", "MapArtwork", "BattlePanel", "BattleArt", "SecondaryScreen")
JNI = (
    "SecondaryScreen_nativeEnable", "SecondaryScreen_nativeAction", "SecondaryScreen_nativePoll",
    "MapArtwork_nativeMovementAtlas", "BattlePanel_nativeTap", "BattleArt_nativeTerrain",
    "BattleArt_nativeArt",
)


def require(data, marker, expected, location):
    if (marker.encode("ascii") in data) != expected:
        reason = "missing" if expected else "unexpected"
        raise SystemExit(f"{location}: {reason} {marker}")


def check(path, dual):
    with ZipFile(path) as apk:
        dex = b"".join(apk.read(n) for n in apk.namelist() if n.endswith(".dex"))
        require(dex, "Lorg/pal4/port/VulkanActivity;", True, path)
        require(dex, "secondary_screen", dual, path)
        for name in CLASSES:
            require(dex, f"Lorg/pal4/port/{name};", dual, path)
        libraries = [n for n in apk.namelist() if n.endswith("/libpal4_android.so")]
        if not libraries:
            raise SystemExit(f"{path}: missing libpal4_android.so")
        for library in libraries:
            data = apk.read(library)
            location = f"{path} / {library}"
            for symbol in JNI:
                require(data, "Java_org_pal4_port_" + symbol, dual, location)
            require(data, "pal4-secondary-commands", dual, location)
        print(f"PASS {path} ({len(libraries)} ABI)")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--only", choices=("android", "android-ds"))
    parser.add_argument("apk", type=Path, nargs="+")
    args = parser.parse_args()
    ports = [args.only] if args.only else ["android", "android-ds"]
    if len(args.apk) != len(ports):
        parser.error("provide both APKs (android, android-ds) or one APK with --only")
    for path, port in zip(args.apk, ports):
        check(path, port == "android-ds")
