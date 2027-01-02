"""Wait for the exact main build, select rebuilt ports, collect, and publish one edition."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time

from publish_release import get_heads, previous_for, publish
from release_catalog import check, plan, read_versions
from release_git import REPO, GITHUB, git
from promote_update import newest


def required_workflows(ports):
    required = {"portable-host"}
    required.update("vk-" + port for port in ports)
    if {"linux", "windows"}.intersection(ports):
        required.add("vk-desktop-arm64")
    return {f".github/workflows/{name}.yml" for name in required}


def successful(sha, paths, runs):
    by_path = {}
    for r in runs:
        path = r["path"]
        if (path in paths and r["head_branch"] == "main" and r["head_sha"] == sha
                and r["head_repository"]["full_name"] == REPO and r["event"] in ("push", "workflow_dispatch")):
            if path not in by_path or r["id"] > by_path[path]["id"]:
                by_path[path] = r
    for r in by_path.values():
        if r["status"] == "completed" and r["conclusion"] != "success":
            raise RuntimeError(f'{r["html_url"]}: {r["conclusion"]}')
    return set(by_path) == paths and all(r["conclusion"] == "success" for r in by_path.values())


def wait_for_builds(sha, ports):
    paths = required_workflows(ports)
    for _ in range(210):
        result = subprocess.run(["gh", "api", f"repos/{REPO}/actions/runs?head_sha={sha}&per_page=100"],
                                stdout=subprocess.PIPE, timeout=90)
        if not result.returncode and successful(sha, paths, json.loads(result.stdout)["workflow_runs"]):
            return
        time.sleep(60)
    raise RuntimeError("Missing or unfinished main builds")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--sha", required=True)
    ap.add_argument("--work", type=Path)
    ap.add_argument("--wait", action="store_true")
    ap.add_argument("--publish", action="store_true")
    ap.add_argument("--android-apk", type=Path)
    args = ap.parse_args()
    check(git("rev-parse", "HEAD") == args.sha and not git("status", "--porcelain"), "Wrong checkout")
    versions = read_versions()
    if args.work:
        head = newest([(h, None) for h in get_heads()])
    else:
        git("fetch", "--no-tags", GITHUB, "refs/heads/updates", remote=GITHUB)
        head = git("rev-parse", "FETCH_HEAD")
    previous = previous_for(head, versions, args.sha)
    ports = plan(previous, versions)
    print("Rebuild:", *ports, flush=True)
    print("Carry forward:", *sorted(set(versions["ports"]) - set(ports)), flush=True)
    if args.wait:
        wait_for_builds(args.sha, ports)
    if not args.work:
        check(not args.publish, "Missing work directory")
        return
    work = args.work.resolve() / args.sha
    work.mkdir(parents=True, exist_ok=True)
    inputs = work / "inputs"
    if ports and not inputs.exists():
        command = [sys.executable, "-B", "tools/ci/collect_ports.py", "--sha", args.sha,
                   "--output", str(inputs), "--ports", *ports]
        if "android" in ports:
            apk = args.android_apk
            if not apk:
                # Only a trusted signing machine has this executable. No keys go into CI artifacts.
                apk = work / f'OpenPAL4-Android-{versions["ports"]["android"]}-arm64-update.apk'
                if not apk.exists():
                    subprocess.run([os.environ["PAL4_ANDROID_RELEASE_BUILDER"], args.sha, str(apk)], check=True)
            command.extend(["--android-apk", str(apk.resolve())])
        subprocess.run(command, check=True)
    publish(inputs, work / "release", args.sha, args.publish)


if __name__ == "__main__":
    main()
