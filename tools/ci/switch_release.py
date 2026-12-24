"""Release a successful public main Switch VK build, without running its contents."""
import argparse
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile

from promote_update import HOSTS, bridge, newest, port_version, promote, read_channel
from release_assets import api, publish, verify_public
from release_git import GITEE, GITHUB, REPO, git, ref_sha

ROOT = Path(__file__).resolve().parents[2]
SWITCH = ROOT / "game/ports/switch"
sys.path.insert(0, str(SWITCH))
from package_launcher import package, source_versions, version


def source_version():
    return source_versions()[1]


def build_sha(run):
    if not (run["head_repository"]["full_name"] == REPO and run["head_branch"] == "main"
            and run["event"] in ("push", "workflow_dispatch")
            and run["path"] == ".github/workflows/vk-switch.yml"
            and run["conclusion"] == "success" and run["status"] == "completed"
            and re.fullmatch("[0-9a-f]{40}", run["head_sha"])):
        raise ValueError("Not a successful public main Switch VK run")
    return run["head_sha"]


def validate(directory, expected, notes):
    # Use the packager from trusted main to re-parse NACP/RomFS and reproduce the
    # exact manifest. Never take paths, version, notes or commands from the ZIP.
    nro = directory / f"OpenPAL4-Switch-{expected}.nro"
    index = directory / "latest.json"
    sums = directory / "SHA256SUMS.txt"
    notice = directory / "NVK-NOTICE.md"
    assets = [nro, index, sums, notice]
    if set(directory.iterdir()) != set(assets) or any(
            f.is_symlink() or not f.is_file() or not 0 < f.stat().st_size <= limit
            for f, limit in zip(assets, (512 << 20, 4096, 1024, 1 << 20))):
        raise ValueError("Unexpected Switch package contents")
    with tempfile.TemporaryDirectory() as work:
        check = Path(work)
        package(nro, check, notes)
        if (not (check / nro.name).is_file() or index.read_bytes() != (check / index.name).read_bytes()
                or sums.read_bytes().splitlines() != (check / sums.name).read_bytes().splitlines()):
            raise ValueError("Artifact differs from expected release")
    data = nro.read_bytes()
    aset, = struct.unpack_from("<I", data, 24)
    offset, size = struct.unpack_from("<QQ", data, aset + 40)
    romfs = data[aset + offset:aset + offset + size]
    for root in ("TrustAsia_TLS_RSA_Root_CA.pem", "ISRG_Root_X2.pem"):
        pem = (SWITCH / "certs" / root).read_text(encoding="ascii").encode()
        if root.encode() not in romfs or pem not in romfs:
            raise ValueError("Missing or mismatched RomFS CA: " + root)
    return json.loads(index.read_bytes()), assets


def current_parent(channels, expected):
    """Allow only first release, fast forward, or repair after one push succeeded."""
    parent = newest(channels)
    for sha, info in channels:
        if info and version(port_version(info)) > version(expected):
            raise ValueError("Refusing a channel downgrade")
    current = next(info for sha, info in channels if sha == parent)
    if current and port_version(current) == expected and all(sha == parent for sha, _ in channels):
        print("Switch port already released; bump launcher/versions/switch.txt for another release.")
        return parent, True
    return parent, False


def release(run_id, directory):
    if not re.fullmatch("[0-9]+", run_id):
        raise ValueError("Invalid run ID")
    sha = build_sha(api(GITHUB, "actions/runs/" + run_id))
    git("merge-base", "--is-ancestor", sha, "origin/main")
    # A port-only push while the NRO is compiling does not start another Switch
    # build. It must not invalidate this one either. Keep all shared inputs.
    other_ports = ("android", "linux", "windows_vulkan", "windows_rw", "ios", "macos", "apple")
    git("diff", "--quiet", sha, "HEAD", "--", "game", "launcher", "tools/ci/switch.sh",
        "tools/portable/switch_capture*", ".github/workflows/vk-build.yml", ".github/workflows/vk-switch.yml",
        *(":(exclude)game/ports/" + port for port in other_ports),
        *(":(exclude)launcher/ports/" + port for port in ("android", "linux", "windows", "apple", "ios", "macos")),
        *(":(exclude)launcher/versions/" + port + ".txt" for port in
          ("android", "android-code", "linux", "windows", "ios", "ios-code", "macos", "macos-code")))
    expected = source_version()
    channels = [read_channel(remote, "switch") for remote in HOSTS]
    parent, done = current_parent(channels, expected)
    published = next(info for head, info in channels if head == parent)
    if published and port_version(published) == expected:
        # Both releases were verified before either update ref was promoted.
        # Retry visibility or repair a partial promotion using the original
        # manifest verbatim, including a pre-split package of this port.
        index = directory / "latest.json"
        index.write_bytes(git("show", parent + ":switch.json").encode())
        if done:
            for remote in HOSTS:
                verify_public(remote, published, index, raw_path="updates/switch.json")
            bridge("switch", published, index)
        else:
            # Before forwarding the existing update ref, re-check each
            # release's own latest.json without modifying either release.
            if published.get("tag") != "switch-v" + expected:
                raise ValueError("Unexpected Switch release tag")
            for remote in HOSTS:
                verify_public(remote, published, index)
            promote("switch", channels, published, index)
        return
    # A mirror failure must never create a tag not present on Gitee main.
    git("fetch", "--no-tags", GITEE, "refs/heads/main", remote=GITEE)
    git("merge-base", "--is-ancestor", sha, "FETCH_HEAD")
    subprocess.run(["gh", "run", "download", run_id, "-R", REPO, "-n",
                    "OpenPAL4-VK-switch-" + sha, "-D", str(directory)], check=True,
                   env={k: v for k, v in os.environ.items() if k != "GITEE_TOKEN"})
    notes = (SWITCH / "release-notes.txt").read_text(encoding="utf8").rstrip("\n")
    manifest, assets = validate(directory, expected, notes)
    tag = "refs/tags/" + manifest["tag"]
    existing = [ref_sha(remote, tag) for remote in HOSTS]
    if any(old and old != sha for old in existing):
        raise ValueError("Version tag already bound to a different commit")
    for remote, old in zip(HOSTS, existing):
        if not old:
            git("push", "--no-follow-tags", remote, f"{sha}:{tag}", remote=remote)
        publish(remote, sha, manifest, assets)
        for file in assets:
            verify_public(remote, manifest, file)
    promote("switch", channels, manifest, directory / "latest.json")
    print("Both channels verified:", manifest["tag"], sha)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run_id")
    with tempfile.TemporaryDirectory() as temp:
        release(parser.parse_args().run_id, Path(temp))
