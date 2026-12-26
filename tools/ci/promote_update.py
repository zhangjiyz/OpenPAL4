"""Advance a single verified port on the two public updates branches, never main."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess

from release_assets import verify_public
from release_git import GITHUB, GITEE, git, ref_sha

HOSTS = (GITHUB, GITEE)
CHANNEL = "refs/heads/updates"
PORTS = ("android", "switch", "windows", "ios", "macos-arm64", "macos-x86_64")
# These lightweight aliases, not release tags, serve the former latest.json URLs.
# Android tracks the latest APK; Switch keeps its first migration release.
LEGACY = {"android": "android-v0.1.28-c29", "switch": "switch-v0.1.4"}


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
    if port in ("windows", "switch"):
        return version(value)
    code = info["versionCode"]
    if type(code) is not int or not 1 <= code <= 2100000000:
        raise ValueError("Invalid build number")
    return code


def validate(port, info):
    if port not in PORTS or info.get("platform", port) != port:
        raise ValueError("Wrong update channel")
    v = port_version(info)
    n = order(port, info)
    tag = f"{port}-v{v}"
    if isinstance(n, int):
        tag += f"-c{n}"
    files = {"android": f"OpenPAL4-Android-{v}-arm64-update.apk",
             "switch": f"OpenPAL4-Switch-{v}.nro",
             "ios": f"OpenPAL4-{v}-{n}-iOS-arm64-unsigned.ipa",
             "macos-arm64": "OpenPAL4-macOS-AppleSilicon.zip",
             "macos-x86_64": "OpenPAL4-macOS-Intel.zip"}
    if port == "windows":
        if info.get("platform") != port or not re.fullmatch(r"OpenPAL4-[A-Za-z0-9._-]+\.zip", info["file"]):
            raise ValueError("Invalid Windows package")
    elif info["file"] != files[port] or (port == "switch" and info.get("platform") != port):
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


def commit_index(parent, name, payload, message, *, single=False):
    # The tree comes from the updates ref, never the source checkout or its index.
    tree = {} if single else entries(parent)
    tree[name] = "100644 blob " + git("hash-object", "-w", "--stdin", data=payload)
    data = "".join(f"{attrs}\t{key}\n" for key, attrs in sorted(tree.items()))
    root = git("mktree", data=data.encode())
    return git("-c", "user.name=github-actions[bot]", "-c",
               "user.email=41898282+github-actions[bot]@users.noreply.github.com",
               "commit-tree", root, *(["-p", parent] if parent else []), "-m", message)


def bridge(port, info, index):
    if port not in LEGACY or info["tag"] == LEGACY[port]:
        return
    ref = f"refs/tags/{port}-update"
    for remote in HOSTS:
        old = ref_sha(remote, ref)
        previous = None
        if old:
            git("fetch", "--no-tags", remote, ref, remote=remote)
            if git("rev-parse", "FETCH_HEAD") != old:
                raise RuntimeError("Compatibility tag changed; retry")
            previous = json.loads(git("show", old + ":latest.json"))
            validate(port, previous)
        if port == "switch" and previous != info and (not previous or previous["tag"] != LEGACY[port]):
            continue
        if previous != info:
            if previous and order(port, previous) >= order(port, info):
                raise ValueError("Cannot downgrade or replace a compatibility update")
            commit = commit_index(old, "latest.json", index.read_bytes(), info["tag"], single=True)
            git("push", "--no-follow-tags", f"--force-with-lease={ref}:{old or ''}", remote,
                f"{commit}:{ref}", remote=remote)
        verify_public(remote, info, index, raw_path=f"{port}-update/latest.json")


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
    bridge(port, info, index)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port", choices=PORTS)
    parser.add_argument("index", type=Path)
    parser.add_argument("--package", type=Path, help="verified local release asset, if not beside the manifest")
    args = parser.parse_args()
    if not os.getenv("GH_TOKEN"):
        os.environ["GH_TOKEN"] = subprocess.check_output(["gh", "auth", "token"], text=True).strip()
    if args.index.stat().st_size > 4096:
        parser.error("Manifest too large")
    info = json.loads(args.index.read_bytes())
    validate(args.port, info)
    asset = args.package or args.index.with_name(info["file"])
    if not args.package and not asset.exists() and args.index.parent.name == "updates":
        asset = args.index.parent.parent / info["file"]
    if (asset.name != info["file"] or asset.stat().st_size != info["size"]
            or hashlib.sha256(asset.read_bytes()).hexdigest() != info["sha256"]):
        parser.error("Local release package mismatch")
    for remote in HOSTS:
        verify_public(remote, info, asset)
    states = [read_channel(remote, args.port) for remote in HOSTS]
    promote(args.port, states, info, args.index)


if __name__ == "__main__":
    main()
