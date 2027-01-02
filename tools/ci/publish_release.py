"""Publish one verified desktop/mobile/console catalog to CNB, GitHub and both OTA refs."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import subprocess
import tempfile

import cnb_release
import promote_update as ota
from release_assets import github_api, publish_page, verify_public
from release_catalog import (VERSIONS, assemble, check, digest, index_path, manifests,
                             page, plan, read_versions, reuse, valid, url)
from release_git import CNB, GITHUB, HOSTS, git, ref_sha


def encode(value):
    return (json.dumps(value, ensure_ascii=False, sort_keys=True, separators=(",", ":")) + "\n").encode()


def get_heads():
    heads = []
    for host in HOSTS:
        git("fetch", "--no-tags", host, ota.CHANNEL, remote=host)
        head = git("rev-parse", "FETCH_HEAD")
        check(ref_sha(host, ota.CHANNEL) == head, "OTA changed while reading")
        heads.append(head)
    return heads


def prior(head, filename="release.json"):
    if filename not in ota.entries(head):
        return None
    return json.loads(git("show", head + ":" + filename))


def previous_for(head, versions, sha):
    current = prior(head)
    if current and current["release"] == versions["release"]:
        check(current["source"] == sha, "Release already belongs to another commit")
        head = git("rev-parse", head + "^")
        current = prior(head)
    plan(current, versions)
    return current


def update_commit(parent, changes, tag):
    tree = ota.entries(parent)
    before = tree.copy()
    for file, data in changes.items():
        check(re.fullmatch("[a-z0-9_-]+[.]json", file), "Unexpected manifest path")
        tree[file] = "100644 blob " + git("hash-object", "-w", "--stdin", data=data)
    if tree == before:
        return parent
    check((prior(parent) or {}).get("release", 0) + 1 == int(tag[1:]), "Existing release differs")
    lines = "".join(f"{attrs}\t{name}\n" for name, attrs in sorted(tree.items()))
    root = git("mktree", data=lines.encode())
    return git("-c", "user.name=github-actions[bot]", "-c",
               "user.email=41898282+github-actions[bot]@users.noreply.github.com",
               "commit-tree", root, "-p", parent, "-m", tag)


def verify_batch(remote, items):
    # Bound concurrent anonymous downloads; propagate every failure before promotion.
    with ThreadPoolExecutor(max_workers=3) as pool:
        checks = [pool.submit(verify_public, remote, info, path, raw_path=raw)
                  for info, path, raw in items]
        for future in checks:
            future.result()


def promote(heads, tag, changes):
    """One fast-forward per mirror, including the entire set of manifests."""
    parent = ota.newest([(head, None) for head in heads])
    for head in heads:
        if head != parent:
            check(set(git("diff", "--name-only", head, parent).splitlines()) <= set(changes),
                  "Unrelated unfinished promotion")
    commit = update_commit(parent, changes, tag)
    for remote, expected in zip(HOSTS, heads):
        check(ref_sha(remote, ota.CHANNEL) == expected, "Concurrent promotion")
        if expected != commit:
            git("push", "--no-follow-tags", remote, f"{commit}:{ota.CHANNEL}", remote=remote)
        check(ref_sha(remote, ota.CHANNEL) == commit, "Cannot confirm OTA head")
        with tempfile.TemporaryDirectory() as temp:
            for name, payload in changes.items():
                f = Path(temp) / name
                f.write_bytes(payload)
            verify_batch(remote, [({}, Path(temp) / name, "updates/" + name) for name in changes])
    return commit


def make_latest(remote, tag, source, title, files):
    get = github_api
    if remote == CNB:
        client = cnb_release.Client(os.environ["CNB_TOKEN"])
        get = client.api
    release = get("releases/tags/" + tag)
    check(source in release["body"] and release["name"] == title and
          not release["draft"] and not release["prerelease"], "Unexpected release")
    check({a["name"]: a["size"] for a in release["assets"]} ==
          {p.name: p.stat().st_size for p in files}, "Release inventory changed")
    path = "releases/" + str(int(release["id"]))
    payload = {"make_latest": "true"}
    if remote == CNB:
        client.request("PATCH", cnb_release.API + path, data=encode(payload), headers={
            "Authorization": "Bearer " + client.token, "Accept": "application/json",
            "Content-Type": "application/json"})
    else:
        github_api(path, method="PATCH", payload=payload)
    check(get("releases/latest")["tag_name"] == tag, "Latest release not visible")


def stage(catalog, inputs, output, previous, head):
    tag = "R" + str(catalog["release"])
    changes = {name: encode(info) for name, info in manifests(catalog).items()}
    check(all(len(x) <= 4096 for x in changes.values()), "Manifest too large")
    files = [output / record["file"] for record in catalog["artifacts"]]
    notice = output / "NVK-NOTICE.md"
    if previous and previous["ports"]["switch"] == catalog["ports"]["switch"] and previous["core"] == catalog["core"]:
        metadata = previous["switchNotice"]
        reuse(metadata, notice)
    else:
        source = inputs / "switch" / notice.name
        check(not source.is_symlink() and 0 < source.stat().st_size <= 1 << 20, "Invalid NVK notice")
        metadata = dict(origin=catalog["release"], size=source.stat().st_size, sha256=digest(source))
        if not notice.exists():
            notice.write_bytes(source.read_bytes())
    check(valid(notice, metadata), "NVK notice differs")
    catalog["switchNotice"] = metadata
    files.append(notice)
    changes["release.json"] = encode(catalog)
    # Preserve the iOS subscription metadata, changing only the validated package URL.
    ios = changes["ios-release.json"]
    if previous and catalog["ports"]["ios"] == previous["ports"]["ios"] and catalog["core"] == previous["core"]:
        alt = prior(head, "altstore.json")
    else:
        alt = json.loads((inputs / "ios/altstore.json").read_bytes())
    entry = alt["apps"][0]["versions"][0]
    info = json.loads(ios)
    check(entry["version"] == info["portVersion"] and entry["size"] == info["size"] and
          str(entry["buildVersion"]) == str(info["versionCode"]), "AltStore metadata mismatch")
    entry["downloadURL"] = url(CNB, tag, info["file"])
    changes["altstore.json"] = encode(alt)
    for name in ("release.json", "altstore.json"):
        file = output / name
        file.write_bytes(changes[name])
        files.append(file)
    sums = output / "SHA256SUMS.txt"
    sums.write_bytes("".join(f"{digest(p)}  {p.name}\n" for p in sorted(files)).encode("ascii"))
    files.append(sums)
    if previous is None:
        # Only R1: older clients have hard-coded per-port tags. Freeze these nine
        # bridges; all following releases update only the new feed names.
        for channel in ota.PORTS:
            index = index_path(inputs, channel)
            data = index.read_bytes()
            legacy = cnb_release.manifest(channel, data)
            unified = json.loads(changes[channel + "-release.json"])
            check(all(legacy.get(k) == unified.get(k) for k in
                      ("coreVersion", "portVersion", "versionCode", "size", "sha256")), "Wrong bridge")
            old = prior(head, channel + ".json")
            check(not old or old == legacy or ota.order(channel, old) < ota.order(channel, legacy),
                  "Not a legacy upgrade")
            changes[channel + ".json"] = data
    return files, changes


def publish(inputs, output, sha, live=False):
    check(git("rev-parse", "HEAD") == sha and not git("status", "--porcelain"), "Expected clean release checkout")
    versions = read_versions()
    tag = "R" + str(versions["release"])
    ref = "refs/tags/" + tag
    heads = get_heads()
    head = ota.newest([(h, None) for h in heads])
    previous = previous_for(head, versions, sha)
    for remote in HOSTS:
        git("fetch", "--no-tags", remote, "refs/heads/main", remote=remote)
        git("merge-base", "--is-ancestor", sha, "FETCH_HEAD")
        check(ref_sha(remote, ref) in (None, sha), "Tag already bound to another commit")
    notes = (VERSIONS / "release-notes.txt").read_text("utf8").strip()
    check(0 < len(notes.encode("utf-16-le")) <= 2400, "Empty or oversized release notes")
    catalog = assemble(previous, versions, sha, inputs, output, notes)
    files, changes = stage(catalog, inputs, output, previous, head)
    for remote in HOSTS:
        title, body = page(remote, catalog)
        print(title, remote, len(files), "files", sum(p.stat().st_size for p in files), "bytes", flush=True)
    if not live:
        return catalog
    if previous is None:
        bridges = []
        for channel in ota.PORTS:
            info = json.loads(changes[channel + ".json"])
            path = inputs / channel / info["file"]
            for remote in HOSTS:
                check(ref_sha(remote, "refs/tags/" + info["tag"]) == sha, "Missing legacy bridge")
            bridges.append((info, path, None))
        for remote in HOSTS:
            verify_batch(remote, bridges)
    for remote in HOSTS:
        title, body = page(remote, catalog)
        if not ref_sha(remote, ref):
            git("push", "--no-follow-tags", remote, f"{sha}:{ref}", remote=remote)
        check(ref_sha(remote, ref) == sha, "Wrong release tag")
        publish_page(remote, sha, tag, title, body, files)
        verify_batch(remote, [({"tag": tag}, file, None) for file in files])
    for remote in HOSTS:
        make_latest(remote, tag, sha, title, files)
    print("Verified OTA commit:", promote(heads, tag, changes))
    return catalog


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sha", required=True)
    parser.add_argument("--inputs", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--publish", action="store_true")
    args = parser.parse_args()
    if not os.getenv("GH_TOKEN"):
        os.environ["GH_TOKEN"] = subprocess.check_output(["gh", "auth", "token"], text=True).strip()
    publish(args.inputs, args.output, args.sha, args.publish)
