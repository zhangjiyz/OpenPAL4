import io
import json
from pathlib import Path
import shutil
import tempfile
import unittest
from unittest.mock import Mock, patch

import release_catalog as rc
import publish_release as publish
import desktop_arm64
import release_pipeline
from release_git import CNB, GITHUB


class CatalogTests(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        self.v = self.root / "versions"
        shutil.copytree(rc.VERSIONS, self.v)
        (self.v / "release.txt").write_text("1", encoding="ascii")
        self.original = rc.read_versions(self.v)

    def test_cnb_latest_requests_json_and_checks_inventory(self):
        page = dict(id="123", name="Release", body="a"*40, draft=False, prerelease=False, assets=[])
        with patch.object(publish, "os", Mock(environ={"CNB_TOKEN": "test"})), patch.object(
                publish.cnb_release, "Client") as client:
            server = client.return_value
            server.token = "test"
            server.api.side_effect = [page, {"tag_name": "R1"}, page]
            publish.make_latest(CNB, "R1", "a"*40, "Release", [])
            args, kwargs = server.request.call_args
            self.assertEqual(args, ("PATCH", publish.cnb_release.API + "releases/123"))
            self.assertEqual(kwargs["headers"]["Accept"], "application/json")
            self.assertEqual(json.loads(kwargs["data"]), {"make_latest": "true"})
            with self.assertRaisesRegex(ValueError, "inventory"):
                publish.make_latest(CNB, "R1", "a"*40, "Release", [self.v / "release.txt"])
            server.request.assert_called_once()

    def test_batch_checks_every_file_and_propagates_errors(self):
        items = [({}, self.root / str(i), "updates/" + str(i)) for i in range(5)]
        with patch.object(publish, "verify_public") as verify:
            publish.verify_batch(CNB, items)
            self.assertEqual(verify.call_count, len(items))
            for info, path, raw in items:
                verify.assert_any_call(CNB, info, path, raw_path=raw)
            verify.side_effect = RuntimeError("mismatch")
            with self.assertRaisesRegex(RuntimeError, "mismatch"):
                publish.verify_batch(GITHUB, items)

    def test_port_only_and_core_only(self):
        self.assertEqual(rc.cut(ports=[("windows", "9.0.0")], root=self.v), ["windows"])
        next_version = rc.read_versions(self.v)
        self.assertEqual(next_version["codes"], self.original["codes"])
        self.assertEqual(next_version["core"], self.original["core"])
        self.assertEqual(rc.cut(core="9.0.0", root=self.v), list(rc.PORTS))
        after = rc.read_versions(self.v)
        self.assertEqual(after["ports"], next_version["ports"])
        for port in rc.CODES:
            self.assertEqual(after["codes"][port], self.original["codes"][port]+1)
        self.assertEqual(rc.cut(root=self.v), [])
        self.assertEqual(rc.read_versions(self.v)["release"], 4)

    def test_reject_downgrade_skipped_release_or_unchanged_native_code(self):
        for k, value in (("release", 3), ("release", 1), ("core", "0.0.0"), ("core", "8.0.1")):
            current = dict(self.original, release=2)
            current[k] = value
            with self.assertRaises(ValueError):
                rc.plan(self.original, current)
        with self.assertRaises(ValueError):
            rc.cut(ports=[("linux", "0.0.0")], root=self.v)
        self.assertEqual(self.original, rc.read_versions(self.v))

    def test_automatic_wait_respects_port_selection(self):
        self.assertEqual(release_pipeline.required_workflows(["android"]),
            {".github/workflows/portable-host.yml", ".github/workflows/vk-android.yml"})
        self.assertEqual(release_pipeline.required_workflows(["windows"]),
            {".github/workflows/portable-host.yml", ".github/workflows/vk-windows.yml",
             ".github/workflows/vk-desktop-arm64.yml"})
        self.assertEqual(len(release_pipeline.required_workflows(rc.PORTS)), 9)

    def test_desktop_filter(self):
        for port in ("linux", "windows"):
            self.assertEqual(desktop_arm64.select(["launcher/versions/release.txt",
                "launcher/versions/release-notes.txt", f"launcher/versions/{port}.txt"]), port+"-arm64")
        self.assertEqual(desktop_arm64.select(["launcher/versions/core.txt"]), "both")
        self.assertEqual(desktop_arm64.select(["launcher/versions/windows.txt", "launcher/versions/linux.txt"]), "both")

    def build(self):
        def package(_, target, versions):
            path = self.root / target.filename(versions["core"], versions["ports"][target.port])
            path.write_bytes(path.name.encode())
            return path
        with patch.object(rc, "fresh", side_effect=package):
            return rc.assemble(None, self.original, "a"*40, self.root, self.root / "r1", "测试")

    def test_complete_reuse_and_pages(self):
        prior = self.build()
        rc.cut(ports=[("linux", "9.0.0")], root=self.v)
        current = rc.read_versions(self.v)
        def reuse(record, path):
            shutil.copyfile(self.root / "r1" / record["file"], path)
        binary = self.root / "linux"
        binary.write_bytes(b"linux")
        with patch.object(rc, "fresh", return_value=binary) as new, patch.object(rc, "reuse", side_effect=reuse) as old:
            catalog = rc.assemble(prior, current, "b"*40, self.root, self.root / "r2", "测试")
        self.assertEqual(new.call_count, 2)
        self.assertEqual(old.call_count, 9)
        for item, previous in zip(catalog["artifacts"], prior["artifacts"]):
            if not item["channel"].startswith("linux"):
                self.assertEqual(item, previous)
        self.assertEqual(len({a["file"] for a in catalog["artifacts"]}), 11)
        indexes = rc.manifests(catalog)
        self.assertEqual(len(indexes), 9)
        self.assertTrue(indexes["switch-release.json"]["file"].endswith(".nro"))
        self.assertEqual(indexes["linux-arm64-release.json"]["portVersion"], "9.0.0")
        for info in indexes.values():
            self.assertEqual(info["tag"], "R2")
            self.assertTrue(rc.valid(self.root / "r2" / info["file"], info))
        for remote in (CNB, GITHUB):
            title, text = rc.page(remote, catalog)
            self.assertIn("R2", title)
            self.assertEqual(text.count("沿用 R1"), 9)
            self.assertEqual(text.count("本次更新"), 3)
            for item in catalog["artifacts"]:
                self.assertIn(rc.url(remote, "R2", item["file"]), text)

    def test_reuse_checks_bytes_and_falls_back(self):
        item = self.build()["artifacts"][0]
        original = self.root / "r1" / item["file"]
        path = self.root / "copy" / item["file"]
        path.parent.mkdir()
        fake = Mock()
        fake.open.side_effect = [io.BytesIO(b"x"*item["size"]), io.BytesIO(original.read_bytes())]
        with patch.object(rc.urllib.request, "build_opener", return_value=fake):
            rc.reuse(item, path)
        self.assertEqual(fake.open.call_count, 2)
        self.assertTrue(rc.valid(path, item))
        path.write_bytes(b"corrupt")
        with self.assertRaises(ValueError):
            rc.reuse(item, path)

    def test_atomic_retry(self):
        catalog = self.build()
        fields = {name: publish.encode(value) for name, value in rc.manifests(catalog).items()}
        fields["release.json"] = publish.encode(catalog)
        self.assertTrue(all(json.loads(payload) for payload in fields.values()))
        with patch.object(publish.ota, "entries", return_value={"windows.json": "100644 blob " + "e"*40}), \
             patch.object(publish, "prior", return_value=None), patch.object(publish, "git") as git:
            git.return_value = "f"*40
            publish.update_commit("a"*40, fields, "R1")
        trees = [call.kwargs["data"] for call in git.call_args_list if call.args[0] == "mktree"]
        self.assertEqual(len(trees), 1)
        self.assertIn(b"\twindows.json\n", trees[0])
        self.assertEqual(trees[0].count(b"-release.json\n"), 9)


if __name__ == "__main__":
    unittest.main()
