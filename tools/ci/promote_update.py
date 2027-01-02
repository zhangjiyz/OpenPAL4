"""Advance a single verified port on the two public updates branches, never main."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from release_assets import verify_public
from release_git import HOSTS, git, ref_sha

CHANNEL = "refs/heads/updates"
DESKTOP_ARM64 = ("windows-arm64", "linux-arm64")
PORTS = ("android", "switch", "windows", "linux", "ios", "macos-arm64", "macos-x86_64", *DESKTOP_ARM64)


def version(value):
    if not isinstance(value, str) or not re.fullmatch(r"(?:0|[1-9][0-9]{0,5})(?:\.(?:0|[1-9][0-9]{0,5})){2}", value):
        raise ValueError("Invalid release version")
    return tuple(map(int, value.split(".")))


def port_version(info):
    value = info["versionName"]
    version(value)
    if info.get("portVersion", value) != value:
        raise ValueError("portVersion differs from versionName")
    if "coreVersion" in info:
        version(info["coreVersion"])
    return value


def order(port, info):
    value = port_version(info)
    if port in ("windows", "switch", "linux", *DESKTOP_ARM64):
        return version(value)
    code = info["versionCode"]
    if type(code) is not int or not 1 <= code <= 2100000000:
        raise ValueError("Invalid build number")
    return code


def validate(port, info):
    # DS is validated for its own CNB publisher, never added to the public mirror CLI.
    if port not in (*PORTS, "android-ds") or info.get("platform", port) != port:
        raise ValueError("Wrong update channel")
    v = port_version(info)
    n = order(port, info)
    tag = f"{port}-v{v}"
    if isinstance(n, int):
        tag += f"-c{n}"
    files = {"android": f"OpenPAL4-Android-{v}-arm64-update.apk",
             "android-ds": f"OpenPAL4-Android-DS-{v}-c{n}.apk",
             "switch": f"OpenPAL4-Switch-{v}.nro",
             "linux": "OpenPAL4-Linux-x86_64.tar.gz",
             "linux-arm64": "OpenPAL4-Linux-arm64.tar.gz",
             "windows-arm64": f"OpenPAL4-Windows-VK-{v}-arm64.zip",
             "ios": f"OpenPAL4-{v}-{n}-iOS-arm64-unsigned.ipa",
             "macos-arm64": "OpenPAL4-macOS-AppleSilicon.zip",
             "macos-x86_64": "OpenPAL4-macOS-Intel.zip"}
    if port == "windows":
        if (info.get("platform") != port or not re.fullmatch(r"OpenPAL4-[A-Za-z0-9._-]+\.zip", info["file"])
                or "arm64" in info["file"].lower() or "aarch64" in info["file"].lower()):
            raise ValueError("Invalid Windows package")
    elif info["file"] != files[port] or (port in ("switch", "linux", "android-ds", *DESKTOP_ARM64) and info.get("platform") != port):
        raise ValueError("Unexpected package")
    if (info["tag"] != tag or type(info["size"]) is not int or not 0 < info["size"] <= (512 << 20)
            or not re.fullmatch("[0-9a-f]{64}", info["sha256"])):
        raise ValueError("Invalid release metadata")
    notes = info.get("releaseNotes", "")
    if (not isinstance(notes, str) or len(notes.encode("utf-16-le")) > 2400 or
            any((ord(c) < 32 and c not in "\t\r\n") or 127 <= ord(c) <= 159 for c in notes)):
        raise ValueError("Invalid release notes")


def entries(parent):
    if not parent:
        return {}
    result = {}
    for line in git("ls-tree", parent).splitlines():
        attrs, name = line.split("\t")
        if not attrs.startswith("100644 blob ") or not re.fullmatch(r"[a-z0-9][a-z0-9_-]*\.json", name):
            raise ValueError("Unexpected updates tree entry: " + name)
        result[name] = attrs
    return result


def read_channel(remote, port):
    if not ref_sha(remote, CHANNEL):
        return None, None
    git("fetch", "--no-tags", remote, CHANNEL, remote=remote)
    head = git("rev-parse", "FETCH_HEAD")
    name = port + ".json"
    if name not in entries(head):
        return head, None
    info = json.loads(git("show", head + ":" + name))
    validate(port, info)
    return head, info


def newest(states):
    a, b = (head for head, _ in states)
    if a and b and a != b:
        ancestor = git("merge-base", a, b)
        if ancestor not in (a, b):
            raise ValueError("Divergent updates branches; inspect both before retry")
        return b if ancestor == a else a
    return a or b


def commit_index(parent, name, payload, message):
    # The tree comes from the updates ref, never the source checkout or its index.
    tree = entries(parent)
    tree[name] = "100644 blob " + git("hash-object", "-w", "--stdin", data=payload)
    data = "".join(f"{attrs}\t{key}\n" for key, attrs in sorted(tree.items()))
    root = git("mktree", data=data.encode())
    return git("-c", "user.name=github-actions[bot]", "-c",
               "user.email=41898282+github-actions[bot]@users.noreply.github.com",
               "commit-tree", root, *(["-p", parent] if parent else []), "-m", message)


def promote(port, states, info, index):
    validate(port, info)
    parent = newest(states)
    payload = index.read_bytes()
    if len(payload) > 4096 or json.loads(payload) != info:
        raise ValueError("Manifest changed or too large")
    for _, old in states:
        if old and old != info and order(port, old) >= order(port, info):
            raise ValueError("Cannot downgrade or replace a published version")
    current = next(data for head, data in states if head == parent)
    name = port + ".json"
    for head, _ in states:
        if head and head != parent:
            changed = git("diff", "--name-only", head, parent).splitlines()
            if any(path != name for path in changed):
                raise RuntimeError("Finish the pending update on the other channel before publishing")
    commit = parent if current == info else commit_index(parent, name, payload, info["tag"])
    # Fast-forward only. A racing publication is retried from a fresh tree.
    for remote, (old, _) in zip(HOSTS, states):
        if ref_sha(remote, CHANNEL) != old:
            raise RuntimeError("Concurrent publication; retry from the current updates head")
        if old != commit:
            git("push", "--no-follow-tags", remote, f"{commit}:{CHANNEL}", remote=remote)
        if ref_sha(remote, CHANNEL) != commit:
            raise RuntimeError("Updates push not visible on " + remote)
        verify_public(remote, info, index, raw_path="updates/" + name)


def publish_assets(port, states, sha, info, assets):
    """Only release a public commit; validate all targets before writing the first tag."""
    from release_assets import publish
    from cnb_release import local_assets
    validate(port, info)
    if not re.fullmatch("[a-f0-9]{40}", sha):
        raise ValueError("Expected full public commit ID")
    newest(states)
    for _, old in states:
        if old and old != info and order(port, old) >= order(port, info):
            raise ValueError("Cannot downgrade or replace a published version")
    files = local_assets(assets)
    if files[info["file"]][1] != (info["size"], info["sha256"]):
        raise ValueError("Package differs from the update manifest")
    tag = "refs/tags/" + info["tag"]
    existing = []
    for remote in HOSTS:
        git("fetch", "--no-tags", remote, "refs/heads/main", remote=remote)
        git("merge-base", "--is-ancestor", sha, "FETCH_HEAD")
        existing.append(ref_sha(remote, tag))
    if any(old and old != sha for old in existing):
        raise ValueError("Version tag already bound to a different commit")
    if port == "switch":
        from switch_home_release import home_assets
        # Pair before creating even the first tag. Do not accept a second NSP
        # (or a supplied checksum) from the artifact or generic --asset list.
        if any(name.lower().endswith((".nsp", ".sha256")) for name in files):
            raise ValueError("Switch HOME assets must be generated by the release builder")
        assets = [*assets, *home_assets(info, files[info["file"]][0])]
    for remote, old in zip(HOSTS, existing):
        if not old:
            git("push", "--no-follow-tags", remote, f"{sha}:{tag}", remote=remote)
        publish(remote, sha, info, assets)
        for file in assets:
            verify_public(remote, info, file)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", choices=PORTS)
    parser.add_argument("index", type=Path)
    parser.add_argument("--publish", metavar="COMMIT", help="publish both releases before promotion")
    parser.add_argument("--asset", type=Path, action="append", default=[], help="additional release file")
    parser.add_argument("--package", type=Path, help="verified local release asset, if not beside the manifest")
    args = parser.parse_args()
    if not os.getenv("GH_TOKEN"):
        os.environ["GH_TOKEN"] = subprocess.check_output(["gh", "auth", "token"], text=True).strip()
    if args.index.stat().st_size > 4096:
        parser.error("Manifest too large")
    from cnb_release import manifest
    info = manifest(args.port, args.index.read_bytes())
    asset = args.package or args.index.with_name(info["file"])
    if not args.package and not asset.exists() and args.index.parent.name == "updates":
        asset = args.index.parent.parent / info["file"]
    if (asset.name != info["file"] or asset.stat().st_size != info["size"]
            or hashlib.sha256(asset.read_bytes()).hexdigest() != info["sha256"]):
        parser.error("Local release package mismatch")
    states = [read_channel(remote, args.port) for remote in HOSTS]
    if args.publish:
        publish_assets(args.port, states, args.publish, info, [asset, args.index, *args.asset])
    elif args.asset:
        parser.error("--asset requires --publish")
    else:
        for remote in HOSTS:
            verify_public(remote, info, asset)
        if args.port == "switch":
            from switch_home_release import repair_home
            repair_home(info, args.index)
    promote(args.port, states, info, args.index)


if __name__ == "__main__":
    main()
