"""Stage only authenticated indexes in the APK; publish the UI ZIP separately."""
import argparse
from contextlib import nullcontext
import hashlib
import json
from pathlib import Path
import re
import tempfile
import zipfile
import zlib

from pal4_data_package import ORIGINAL_CPK_SHA256, UI_PREFIX, tree, validate_prepared_hd_ui


PIN = Path(__file__).resolve().parents[2] / "launcher/versions/hd-ui.json"


def stage(prepared, assets, release_dir=None):
    pin = json.loads(PIN.read_bytes())
    version = pin["version"]
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+", version):
        raise ValueError("Invalid HD UI version")
    ui = validate_prepared_hd_ui(prepared)
    assets.mkdir(parents=True, exist_ok=True)
    # Clean the old Gradle output on an incremental build from 0.1.32.
    (assets / "ui.zip").unlink(missing_ok=True)
    if release_dir:
        if release_dir.resolve().is_relative_to(assets.resolve()):
            raise ValueError("Release ZIP must be outside the APK assets")
        release_dir.mkdir(parents=True, exist_ok=True)
        target = release_dir / f"OpenPAL4-HD-UI-{version}.zip"
        with tempfile.TemporaryDirectory(dir=release_dir) as work:
            temp = Path(work) / target.name
            index = build_index(ui, temp)
            digest = hashlib.sha256(temp.read_bytes()).hexdigest()
            size = temp.stat().st_size
            if (size, digest) != (pin["size"], pin["sha256"]):
                raise ValueError(f"HD UI ZIP pin mismatch: size={size} sha256={digest} indexSha256={hashlib.sha256(index).hexdigest()}")
            verify_index(index, pin)
            temp.replace(target)
    else:
        index = build_index(ui, None)
        verify_index(index, pin)
    (assets / "ui.tsv").write_bytes(index)
    (assets / "hd-ui.json").write_bytes(PIN.read_bytes())
    (assets / "cpks.txt").write_text("".join(f"{sha}  {name}\n" for name, sha in sorted(
        ORIGINAL_CPK_SHA256.items())), encoding="utf-8", newline="\n")


def verify_index(index, pin):
    if hashlib.sha256(index).hexdigest() != pin["indexSha256"]:
        raise ValueError("UI index differs from the pinned release; publish a new HD UI version first")


def build_index(ui, output):
    rows = []
    with (zipfile.ZipFile(output, "w", zipfile.ZIP_DEFLATED) if output else nullcontext()) as archive:
        for full, path in sorted(tree(ui, UI_PREFIX.rstrip("/"))):
            name = full.removeprefix(UI_PREFIX)
            data = path.read_bytes()
            if archive:
                info = zipfile.ZipInfo(name)
                info.compress_type = zipfile.ZIP_DEFLATED
                archive.writestr(info, data)
            rows.append(f"{len(data)}\t{hashlib.sha256(data).hexdigest()}\t{zlib.crc32(data)}\t{name}\n")
    return "".join(rows).encode("utf-8")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("prepared", type=Path)
    parser.add_argument("assets", type=Path)
    parser.add_argument("--release-dir", type=Path)
    args = parser.parse_args()
    stage(args.prepared, args.assets, args.release_dir)
