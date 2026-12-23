"""Check the Java and native contents of both debug APKs after alternating builds."""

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
    parser.add_argument("android", type=Path)
    parser.add_argument("android_ds", type=Path)
    args = parser.parse_args()
    check(args.android, False)
    check(args.android_ds, True)
