"""Pair an official Switch NRO with one verified, retry-stable HOME installer."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from release_assets import PublicDownload, publish, verify_public
from release_git import CNB, HOSTS, ref_sha

HOME = Path.home() / ".openpal4"
BUILDER = Path(__file__).resolve().parents[1] / "switch_home/build.py"


def settings():
    path = HOME / "switch-release.json"
    config = json.loads(path.read_bytes()) if path.is_file() else {}
    cache = Path(os.getenv("PAL4_SWITCH_HOME_CACHE") or config.get("cache", HOME / "switch-home"))
    return cache, os.getenv("PAL4_SWITCH_KEYS") or config.get("keys")


def checked_files(folder, info):
    nro_hash, version = info["sha256"], info["versionName"]
    package = folder / f"OpenPAL4-HOME-{version}.nsp"
    checksum = package.with_suffix(".sha256")
    report = folder / "verification.json"
    if any(f.is_symlink() or not f.is_file() for f in (package, checksum, report)):
        raise ValueError("Incomplete HOME build; restore the original verified bundle")
    if not info["size"] < package.stat().st_size <= 512 << 20:
        raise ValueError("Unexpected HOME installer size")
    proof = json.loads(report.read_bytes())
    with package.open("rb") as stream:
        digest = hashlib.file_digest(stream, "sha256").hexdigest()
    if (proof.get("roundtrip") is not True or proof.get("title_id") != "01004f50414c6000"
            or proof.get("package") != package.name or proof.get("version") != version
            or proof.get("player_sha256") != nro_hash or proof.get("sha256") != digest
            or checksum.read_text("ascii") != digest + "  " + package.name + "\n"):
        raise ValueError("HOME installer, verified player and release metadata differ")
    return [package, checksum]


def build(nro, folder, keys):
    if not keys or not Path(keys).is_file():
        raise RuntimeError("Switch HOME packaging not configured; see docs/release/CNB_RELEASE.md")
    # Never forward publishing tokens to packaging tools. The builder suppresses
    # sensitive tool output and verifies the NRO extracted from the final NSP.
    env = {k: v for k, v in os.environ.items() if k.upper() not in
           ("CNB_TOKEN", "GH_TOKEN", "GITHUB_TOKEN", "GITEE_TOKEN", "PAL4_SWITCH_KEYS", "PYTHONPATH")}
    result = subprocess.run([sys.executable, "-B", str(BUILDER), "--nro", str(nro),
                             "--output-dir", str(folder), "--keys", str(keys)], env=env)
    if result.returncode:
        raise RuntimeError("HOME build failed; no release will be promoted")


def home_assets(info, nro=None):
    from promote_update import validate
    validate("switch", info)
    cache, keys = settings()
    cache.mkdir(parents=True, exist_ok=True)
    target = cache / (info["tag"] + "-" + info["sha256"])
    if not target.exists():
        # hacBrewPack is not byte-reproducible. Persist a verified pair before
        # either upload, independently of the temporary GitHub artifact folder.
        with tempfile.TemporaryDirectory(dir=cache) as temp:
            work = Path(temp)
            if nro is None:
                import urllib.request
                url = CNB.removesuffix(".git") + "/-/releases/download/" + info["tag"] + "/" + info["file"]
                opener = urllib.request.build_opener(PublicDownload(CNB))
                nro = work / info["file"]
                with opener.open(url, timeout=240) as stream:
                    nro.write_bytes(stream.read(info["size"] + 1))
            if nro.stat().st_size != info["size"] or hashlib.sha256(nro.read_bytes()).hexdigest() != info["sha256"]:
                raise ValueError("HOME input differs from official Switch NRO")
            output = work / "build"
            build(nro, output, keys)
            pair = checked_files(output, info)
            bundle = work / "bundle"
            bundle.mkdir()
            for file in [*pair, output / "verification.json"]:
                shutil.move(file, bundle / file.name)
            bundle.rename(target)
    return checked_files(target, info)


def repair_home(info, index):
    """Same-version retry: supplement only the original tags, never change OTA."""
    from promote_update import validate
    validate("switch", info)
    tags = [ref_sha(remote, "refs/tags/" + info["tag"]) for remote in HOSTS]
    if not tags[0] or tags[0] != tags[1]:
        raise ValueError("Missing or conflicting Switch release tags")
    # A tag alone is not evidence of an existing release. Never create an
    # installer-only release if a site lost the original NRO / manifest.
    with tempfile.TemporaryDirectory() as temp:
        original = Path(temp) / "latest.json"
        original.write_bytes(index.read_bytes())
        if json.loads(original.read_bytes()) != info:
            raise ValueError("Switch release index mismatch")
        for remote in HOSTS:
            verify_public(remote, info, original)
    pair = home_assets(info)
    for remote in HOSTS:
        publish(remote, tags[0], info, pair)
        for file in pair:
            verify_public(remote, info, file)
