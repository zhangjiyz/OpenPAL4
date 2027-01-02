"""Two local bare remotes: no credentials, game data or public writes."""
import io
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
from release_assets import PublicDownload, publish, verify_public

PRODUCTION_HOSTS = u.HOSTS


def local_git(*args, remote=None, data=None):
    return subprocess.check_output(["git", *args], input=data, stderr=subprocess.PIPE).decode().strip()


def manifest(port, version, code=0):
    tag = f"{port}-v{version}"
    info = dict(platform=port, tag=tag, versionName=version, sha256="a" * 64, size=10)
    if port == "switch":
        info["file"] = f"OpenPAL4-Switch-{version}.nro"
    elif port == "linux":
        info["file"] = "OpenPAL4-Linux-x86_64.tar.gz"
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

    def test_arm64_channels_are_distinct(self):
        for port, package in (("linux", "OpenPAL4-Linux-arm64.tar.gz"),
                              ("windows", "OpenPAL4-Windows-VK-0.2.5-arm64.zip")):
            arm = port + "-arm64"
            info = dict(manifest(arm, "0.2.5"), file=package)
            self.publish(info)
            self.assertEqual(u.order(arm, info), (0, 2, 5))
            for changes in ({"file": package.replace("arm64", "x64")},
                            {"platform": port}, {"tag": port + "-v0.2.5"}):
                with self.assertRaises(ValueError):
                    u.validate(arm, dict(info, **changes))
            with self.assertRaises(ValueError):
                u.validate(port, dict(info, platform=port, tag=port + "-v0.2.5"))
            self.assertTrue(all(old is None for _, old in self.states(port)))

    def test_linux_desktop_channel(self):
        linux = manifest("linux", "0.1.1")
        u.validate("linux", linux)
        for changes in ({"file": "OpenPAL4.exe"}, {"platform": "switch"}, {"tag": "linux-v0.1.1-c1"}):
            with self.assertRaises(ValueError):
                u.validate("linux", {**linux, **changes})
        self.publish(linux)
        self.assertEqual(self.states("linux")[0][1], linux)
        with self.assertRaises(ValueError):
            self.publish(manifest("linux", "0.1.0"))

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

    def test_no_legacy_alias_push(self):
        self.publish(manifest("switch", "0.1.10"))
        for remote in self.hosts:
            self.assertEqual(local_git("--git-dir", remote, "tag", "-l"), "")

    def test_publication_stops_before_fallback_on_bad_primary(self):
        import hashlib
        asset = Path("OpenPAL4-Switch-0.1.10.nro")
        asset.write_bytes(b"test image")
        info = dict(manifest("switch", "0.1.10"), sha256=hashlib.sha256(asset.read_bytes()).hexdigest())
        with patch.object(u, "git"), patch.object(u, "ref_sha", return_value=None), \
                patch("switch_home_release.home_assets", return_value=[Path("test.nsp"), Path("test.sha256")]), \
                patch("release_assets.publish") as publish, \
                patch.object(u, "verify_public", side_effect=RuntimeError("offline")):
            with self.assertRaisesRegex(RuntimeError, "offline"):
                u.publish_assets("switch", [(None, None)] * 2, "a" * 40, info, [asset])
            publish.assert_called_once_with(self.hosts[0], "a" * 40, info, [asset, Path("test.nsp"), Path("test.sha256")])
        self.assertEqual(self.states("switch"), [(None, None)] * 2)


class PublicEndpoints(unittest.TestCase):
    def test_anonymous_release_and_manifest_urls(self):
        info = manifest("switch", "0.1.4")
        with tempfile.TemporaryDirectory() as temp, patch("release_assets.urllib.request.build_opener") as build, \
                patch("release_assets.time.sleep"), patch("builtins.print"):
            asset = Path(temp, info["file"])
            asset.write_bytes(b"package")
            client = build.return_value
            client.open.side_effect = lambda *_a, **_kw: io.BytesIO(b"package")
            for remote, base, raw in (
                (release_git.CNB, "https://cnb.cool/OpenPAL4/OpenPAL4/-/",
                 "https://cnb.cool/OpenPAL4/OpenPAL4/-/git/raw/"),
                (release_git.GITHUB, "https://github.com/betesla/OpenPAL4/",
                 "https://raw.githubusercontent.com/betesla/OpenPAL4/"),
            ):
                verify_public(remote, info, asset)
                client.open.assert_called_with(f"{base}releases/download/{info['tag']}/{asset.name}", timeout=240)
                verify_public(remote, info, asset, raw_path="updates/switch.json")
                client.open.assert_called_with(raw + "updates/switch.json", timeout=240)

    def test_production_hosts_and_redirects(self):
        self.assertEqual((release_git.CNB, release_git.GITHUB), PRODUCTION_HOSTS)
        handler = PublicDownload(release_git.CNB)
        req = Request("https://cnb.cool/")
        good = "https://asset.cnb.cool/assets/t/xyz?signature=abc"
        self.assertEqual(handler.redirect_request(req, None, 302, "", {}, good).full_url, good)
        for bad in (good.replace("https:", "http:"), good.replace("asset.", "fake."),
                    good.replace("/assets/", "/raw/")):
            with self.assertRaises(ValueError):
                handler.redirect_request(req, None, 302, "", {}, bad)

    def test_reject_other_port_or_redirect(self):
        with self.assertRaises(ValueError):
            u.validate("android", manifest("switch", "0.1.4"))
        for remote in PRODUCTION_HOSTS:
            handler = PublicDownload(remote, raw=True)
            req = Request(remote)
            for url in ("https://asset.cnb.cool/assets/t", "https://release-assets.githubusercontent.com/t"):
                with self.assertRaises(ValueError):
                    handler.redirect_request(req, None, 302, "", {}, url)

    def test_unknown_host_cannot_publish_or_fetch(self):
        other = "https://old.invalid/project.git"
        info = manifest("switch", "0.1.4")
        with patch("release_assets.github_api") as api, patch("release_git.subprocess.check_output") as git, \
                patch("release_assets.urllib.request.build_opener") as opener:
            with self.assertRaises(ValueError):
                publish(other, "a"*40, info, [])
            with self.assertRaises(ValueError):
                verify_public(other, info, Path(info["file"]))
            with self.assertRaises(ValueError):
                release_git.ref_sha(other, "refs/heads/main")
            api.assert_not_called()
            git.assert_not_called()
            opener.assert_not_called()
