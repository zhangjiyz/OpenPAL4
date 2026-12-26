"""Two local bare remotes: no credentials, game data or public writes."""
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch
from urllib.request import Request

import promote_update as u
import release_git
from release_assets import PublicDownload
from release_git import GITEE, REPO


def local_git(*args, remote=None, data=None):
    return subprocess.check_output(["git", *args], input=data, stderr=subprocess.PIPE).decode().strip()


def manifest(port, version, code=0):
    tag = f"{port}-v{version}"
    info = dict(platform=port, tag=tag, versionName=version, sha256="a" * 64, size=10)
    if port == "switch":
        info["file"] = f"OpenPAL4-Switch-{version}.nro"
    elif port == "android":
        info.update(file=f"OpenPAL4-Android-{version}-arm64-update.apk",
                    versionCode=code, tag=tag + f"-c{code}")
    return info


class Updates(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.addCleanup(os.chdir, os.getcwd())
        os.chdir(temp.name)
        self.hosts = tuple(str(Path(temp.name, x)) for x in ("a.git", "b.git"))
        for name in self.hosts:
            local_git("init", "-q", "--bare", name)
        local_git("init", "-q", "work")
        os.chdir("work")
        for module, key, arg in [(u, "HOSTS", self.hosts), (u, "git", local_git), (release_git, "git", local_git),
                                 (u, "verify_public", self.readback)]:
            operation = patch.object(module, key, arg)
            operation.start()
            self.addCleanup(operation.stop)
        self.index = Path("latest.json")

    def readback(self, remote, info, path, *, raw_path):
        ref, name = raw_path.split("/")
        result = subprocess.check_output(["git", "--git-dir", remote, "show", ref + ":" + name])
        self.assertEqual(result, path.read_bytes())

    def states(self, port):
        return [u.read_channel(remote, port) for remote in self.hosts]

    def publish(self, info, states=None):
        port = info["platform"]
        self.index.write_bytes(json.dumps(info).encode())
        u.promote(port, states or self.states(port), info, self.index)

    def test_separate_files_race_and_no_rollback(self):
        android = manifest("android", "0.1.28", 29)
        self.publish(android)
        stale = self.states("switch")
        self.publish(manifest("android", "0.1.29", 30))
        switch = manifest("switch", "0.1.4")
        with self.assertRaises(RuntimeError):
            self.publish(switch, stale)
        self.publish(switch)
        both = self.states("switch")
        self.assertEqual(both[0], both[1])
        self.assertEqual(self.states("android")[1][1]["versionCode"], 30)
        self.assertEqual(set(u.entries(both[0][0])), {"android.json", "switch.json"})
        self.publish(switch)
        self.assertEqual(self.states("switch"), both)
        for bad in (dict(switch, sha256="b"*64), android, manifest("switch", "0.1.3")):
            with self.assertRaises(ValueError):
                self.publish(bad)
        self.assertEqual(self.states("switch"), both)

    def test_failed_readback_stops_before_live_push_then_repairs(self):
        self.publish(manifest("android", "0.1.28", 29))
        switch = manifest("switch", "0.1.4")
        with patch.object(u, "verify_public", side_effect=RuntimeError("offline")), self.assertRaises(RuntimeError):
            self.publish(switch)
        first, second = self.states("switch")
        self.assertEqual(first[1], switch)
        self.assertIsNone(second[1])
        with self.assertRaisesRegex(RuntimeError, "other channel"):
            self.publish(manifest("android", "0.1.29", 30))
        self.publish(switch)
        self.assertEqual(self.states("switch"), [first, first])

    def test_legacy_android_skips_removed_releases_and_repairs_missing_alias(self):
        old = manifest("android", "0.1.28", 29)
        self.publish(old)
        head = u.commit_index(None, "latest.json", self.index.read_bytes(), "old")
        for remote in self.hosts:
            local_git("push", remote, head + ":refs/tags/android-update")
        first = manifest("android", "0.1.29", 30)
        self.publish(first)
        local_git("push", self.hosts[1], ":refs/tags/android-update")
        latest = manifest("android", "0.1.32", 34)
        self.publish(latest)
        self.publish(latest)
        for remote in self.hosts:
            data = local_git("--git-dir", remote, "show", "refs/tags/android-update:latest.json")
            self.assertEqual(json.loads(data), latest)
            self.assertEqual(local_git("--git-dir", remote, "branch", "--format=%(refname:short)"), "updates")
        with self.assertRaisesRegex(ValueError, "compatibility"):
            u.bridge("android", first, self.index)

    def test_switch_alias_stops_at_first_bridge(self):
        self.publish(manifest("switch", "0.1.4"))
        head = u.commit_index(None, "latest.json", self.index.read_bytes(), "old")
        for remote in self.hosts:
            local_git("push", remote, head + ":refs/tags/switch-update")
        first = manifest("switch", "0.1.5")
        self.publish(first)
        self.publish(manifest("switch", "0.1.6"))
        for remote in self.hosts:
            data = local_git("--git-dir", remote, "show", "refs/tags/switch-update:latest.json")
            self.assertEqual(json.loads(data), first)

    def test_reject_other_port_or_redirect(self):
        with self.assertRaises(ValueError):
            u.validate("android", manifest("switch", "0.1.4"))
        handler = PublicDownload(GITEE, "latest.json", "updates/switch.json")
        req = Request("https://gitee.com/")
        url = f"https://raw.giteeusercontent.com/{REPO}/raw/updates/switch.json"
        self.assertEqual(handler.redirect_request(req, None, 302, "", {}, url).full_url, url)
        for bad in (url.replace("switch", "android"), url.replace("https:", "http:"),
                    url.replace("/updates/switch.json", "/switch-update/latest.json")):
            with self.assertRaises(ValueError):
                handler.redirect_request(req, None, 302, "", {}, bad)
