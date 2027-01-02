"""Offline HOME installer pairing, retry and release gates."""
import hashlib
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

import promote_update as updates
import switch_home_release as home
import switch_release as release


class HomeReleaseTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.nro = self.root / "OpenPAL4-Switch-0.2.3.nro"
        self.nro.write_bytes(b"verified NRO")
        self.info = dict(platform="switch", tag="switch-v0.2.3", versionName="0.2.3",
                         file=self.nro.name, size=self.nro.stat().st_size,
                         sha256=hashlib.sha256(self.nro.read_bytes()).hexdigest())
        settings = patch.object(home, "settings", return_value=(self.root / "cache", None))
        settings.start()
        self.addCleanup(settings.stop)

    def fake_build(self, nro, folder, keys):
        folder.mkdir()
        nsp = folder / "OpenPAL4-HOME-0.2.3.nsp"
        nsp.write_bytes(b"PFS0" + nro.read_bytes())
        digest = hashlib.sha256(nsp.read_bytes()).hexdigest()
        nsp.with_suffix(".sha256").write_text(digest + "  " + nsp.name + "\n")
        proof = dict(roundtrip=True, title_id="01004f50414c6000", package=nsp.name,
                     version="0.2.3", sha256=digest, player_sha256=self.info["sha256"])
        (folder / "verification.json").write_text(json.dumps(proof))
        (folder / "never-publish").touch()

    def test_identical_retry_and_tampering(self):
        with patch.object(home, "build", side_effect=self.fake_build) as build:
            pair = home.home_assets(self.info, self.nro)
            self.assertEqual(pair, home.home_assets(self.info))
            self.assertEqual([p.suffix for p in pair], [".nsp", ".sha256"])
            self.assertEqual(build.call_count, 1)
            for f in [*pair, pair[0].parent / "verification.json"]:
                original = f.read_bytes()
                f.write_bytes(original + b"bad")
                with self.assertRaises(ValueError):
                    home.home_assets(self.info)
                f.write_bytes(original)
            with self.assertRaises(ValueError):
                home.checked_files(pair[0].parent, dict(self.info, sha256="a"*64))
            self.assertEqual(build.call_count, 1)

    def test_no_keys_or_mismatched_input_stops_before_writes(self):
        with patch.object(updates, "git") as git, patch.object(updates, "ref_sha", return_value=None), \
                patch("release_assets.publish") as publish:
            with self.assertRaisesRegex(RuntimeError, "not configured"):
                updates.publish_assets("switch", [(None, None)]*2, "a"*40, self.info, [self.nro])
            self.assertNotIn("push", [c.args[0] for c in git.call_args_list])
            publish.assert_not_called()
        self.nro.write_bytes(b"different")
        with self.assertRaisesRegex(ValueError, "HOME input"):
            home.home_assets(self.info, self.nro)

    def test_bad_existing_index_blocks_repair_before_packaging(self):
        index = self.root / "switch.json"
        index.write_text(json.dumps(self.info))
        with patch.object(home, "ref_sha", return_value="a"*40), patch.object(home, "build") as build, \
                patch.object(home, "publish") as publish, patch.object(home, "verify_public", side_effect=RuntimeError):
            with self.assertRaises(RuntimeError):
                home.repair_home(self.info, index)
            build.assert_not_called()
            publish.assert_not_called()

    def test_both_hosts_receive_same_files(self):
        with patch.object(home, "build", side_effect=self.fake_build) as build, \
                patch.object(updates, "git"), patch.object(updates, "ref_sha", return_value=None), \
                patch("release_assets.publish") as publish, patch.object(updates, "verify_public") as verify:
            updates.publish_assets("switch", [(None, None)]*2, "a"*40, self.info, [self.nro])
            build.assert_called_once()
            self.assertEqual([c.args[0] for c in publish.call_args_list], list(home.HOSTS))
            pair = home.home_assets(self.info)
            for c in publish.call_args_list:
                self.assertEqual(c.args[3], [self.nro, *pair])
            self.assertEqual(verify.call_count, 6)

    def test_same_version_repairs_installers_without_ota_changes(self):
        with patch.object(home, "build", side_effect=self.fake_build):
            home.home_assets(self.info, self.nro)
        with patch.object(release, "github_api"), patch.object(release, "build_sha", return_value="a"*40), \
                patch.object(release, "git", return_value=json.dumps(self.info)), \
                patch.object(release, "source_version", return_value="0.2.3"), \
                patch.object(release, "read_channel", return_value=("b"*40, self.info)), \
                patch.object(release, "verify_public"), patch.object(release, "promote") as promote, \
                patch.object(home, "ref_sha", return_value="a"*40), patch.object(home, "publish") as publish, \
                patch.object(home, "verify_public") as verify:
            release.release("123", self.root)
            self.assertEqual(publish.call_count, 2)
            self.assertEqual(verify.call_count, 6)
            promote.assert_not_called()
        with patch.object(home, "ref_sha", side_effect=["a"*40, "b"*40]), self.assertRaises(ValueError):
            home.repair_home(self.info, self.root / "latest.json")
