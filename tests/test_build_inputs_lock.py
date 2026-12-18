"""Tests for build-env/build-inputs.lock.json verification, parsing, and drift checks."""
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest import mock

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import build_inputs_lock  # noqa: E402


def _load_td_strings_module():
    spec = importlib.util.spec_from_file_location("td_strings", ROOT / "tools/td-strings.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class BuildInputsLockTest(unittest.TestCase):
    def setUp(self):
        self.lock = build_inputs_lock.load_lock()

    def _copy_repo(self, dest):
        rels = (
            *build_inputs_lock.CONTAINERFILES,
            *build_inputs_lock.WORKFLOWS,
            *build_inputs_lock.BUILD_FILES,
            "build-env/build-inputs.lock.json",
            "packaging/LICENSES.md",
            "gtk-ui/td/strings_en.inc",
            "gtk-ui/td/plural_rules.inc",
            "tools/fetch-tgcalls.sh",
        )
        for rel in rels:
            target = dest / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / rel, target)

    def test_real_repo_verifies_cleanly(self):
        self.assertEqual(build_inputs_lock.verify_repo(ROOT, self.lock), [])

    def test_validate_schema_rejects_short_sha_bad_hash_and_unpinned_image(self):
        bad = copy.deepcopy(self.lock)
        bad["tdlib"]["commit"] = "13dc0eb"
        bad["tgcalls"]["commit"] = "short"
        bad["rnnoise"]["model"]["sha256"] = "not-a-sha256"
        bad["lang_strings"]["sha256"] = "bad"
        bad["images"]["debian_trixie"]["digest"] = "latest"
        bad["ffmpeg"]["version"] = "7.1.5"
        errors = build_inputs_lock.validate_lock_schema(bad)
        joined = "\n".join(errors)
        self.assertIn("tdlib.commit", joined)
        self.assertIn("tgcalls.commit", joined)
        self.assertIn("rnnoise.model.sha256", joined)
        self.assertIn("lang_strings.sha256", joined)
        self.assertIn("images.debian_trixie.digest", joined)
        self.assertIn("7.1.6", joined)

    def test_verify_repo_rejects_unpinned_image_verify_peer_and_curl_pipe_sh(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            self._copy_repo(repo)
            (repo / "build-env/Containerfile.flatpak").write_text(
                "FROM docker.io/library/debian:trixie-20261005\n", encoding="utf-8"
            )
            (repo / "build-env/Containerfile").write_text(
                (repo / "build-env/Containerfile").read_text(encoding="utf-8")
                + "\nRUN apt-get -o Acquire::https::Verify-Peer=false update\n",
                encoding="utf-8",
            )
            (repo / "build-env/install-extra.sh").write_text(
                "curl -fsSL https://example.invalid/install.sh | sh\n", encoding="utf-8"
            )
            joined = "\n".join(build_inputs_lock.verify_repo(repo))
            self.assertIn("Containerfile.flatpak", joined)
            self.assertIn("Verify-Peer=false", joined)
            self.assertIn("install-extra.sh", joined)

    def test_verify_repo_rejects_bad_provenance_and_tdesktop_checkout_ref(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            self._copy_repo(repo)
            (repo / "gtk-ui/td/strings_en.inc").write_text("// no provenance\n", encoding="utf-8")
            (repo / "gtk-ui/td/plural_rules.inc").write_text("// no provenance\n", encoding="utf-8")
            (repo / "gtk-ui/call_media.cmake").write_text(
                'set(CONTRAIL_TGCALLS_DIR "${ROOT}/tdesktop/Telegram/ThirdParty/tgcalls")\n',
                encoding="utf-8",
            )
            joined = "\n".join(build_inputs_lock.verify_repo(repo))
            self.assertIn("strings_en.inc", joined)
            self.assertIn("plural_rules.inc", joined)
            self.assertIn("tdesktop/Telegram", joined)

    def test_parse_dsc_sha256(self):
        dsc = (
            "Format: 3.0 (quilt)\n"
            "Checksums-Sha256:\n"
            f" {'a' * 64} 10 ffmpeg_7.1.6.orig.tar.xz\n"
            f" {'b' * 64} 20 ffmpeg_7.1.6-0+deb13u1.debian.tar.xz\n"
            "Files:\n"
        )
        self.assertEqual(
            build_inputs_lock.parse_dsc_sha256(dsc),
            {
                "ffmpeg_7.1.6.orig.tar.xz": "a" * 64,
                "ffmpeg_7.1.6-0+deb13u1.debian.tar.xz": "b" * 64,
            },
        )

    def test_verify_submodules_accepts_clean_and_rejects_dirty_or_mismatch(self):
        expected = {"sub/a": "1" * 40, "sub/b": "2" * 40}
        clean_out = f" {'1' * 40} sub/a (heads/main)\n {'2' * 40} sub/b (v1.0)\n"
        with mock.patch.object(build_inputs_lock, "_git", return_value=clean_out):
            build_inputs_lock.verify_submodules("/tmp/repo", expected)

        dirty_out = f"+{'1' * 40} sub/a\n {'2' * 40} sub/b\n"
        with mock.patch.object(build_inputs_lock, "_git", return_value=dirty_out):
            with self.assertRaisesRegex(RuntimeError, "dirty or mismatched"):
                build_inputs_lock.verify_submodules("/tmp/repo", expected)

        wrong_out = f" {'3' * 40} sub/a\n {'2' * 40} sub/b\n"
        with mock.patch.object(build_inputs_lock, "_git", return_value=wrong_out):
            with self.assertRaisesRegex(RuntimeError, "Submodule mismatch"):
                build_inputs_lock.verify_submodules("/tmp/repo", expected)

    def test_verify_tgcalls_accepts_clean_and_rejects_mismatch_or_missing_files(self):
        commit = self.lock["tgcalls"]["commit"]
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            (repo / "tgcalls").mkdir()
            (repo / "tgcalls/Instance.cpp").write_text("// ok\n", encoding="utf-8")
            (repo / "LICENSE").write_text("LGPL-3.0\n", encoding="utf-8")

            def fake_git(_cwd, *args):
                if args == ("rev-parse", "HEAD"):
                    return commit + "\n"
                if args == ("status", "--porcelain"):
                    return ""
                raise AssertionError(args)

            with mock.patch.object(build_inputs_lock, "_git", side_effect=fake_git):
                build_inputs_lock.verify_tgcalls(repo, self.lock)

            with mock.patch.object(build_inputs_lock, "_git", return_value="0" * 40 + "\n"):
                with self.assertRaisesRegex(RuntimeError, "expected"):
                    build_inputs_lock.verify_tgcalls(repo, self.lock)

            (repo / "LICENSE").unlink()
            with mock.patch.object(build_inputs_lock, "_git", side_effect=fake_git):
                with self.assertRaisesRegex(RuntimeError, "LICENSE is missing"):
                    build_inputs_lock.verify_tgcalls(repo, self.lock)

    def test_td_strings_check_and_provenance_generation(self):
        mod = _load_td_strings_module()
        self.assertEqual(mod.main(["--check"]), 0)
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            gtk_dir = root / "gtk-ui"
            gtk_dir.mkdir()
            (gtk_dir / "sample.cpp").write_text('Tr("lng_hello");\n', encoding="utf-8")
            strings_src = root / "lang.strings"
            payload = b'"lng_hello" = "Hello";\n'
            strings_src.write_bytes(payload)
            lock_data = copy.deepcopy(self.lock)
            lock_data["lang_strings"]["sha256"] = hashlib.sha256(payload).hexdigest()
            lock_path = root / "lock.json"
            lock_path.write_text(json.dumps(lock_data), encoding="utf-8")
            out = root / "strings_en.inc"
            self.assertEqual(
                mod.main([str(strings_src), "--lock", str(lock_path), "--output", str(out), "--gtk-dir", str(gtk_dir)]),
                0,
            )
            generated = out.read_text(encoding="utf-8")
            self.assertIn(lock_data["lang_strings"]["commit"], generated)
            self.assertIn('{"lng_hello", "Hello", nullptr},', generated)

            strings_src.write_bytes(b'"lng_hello" = "Tampered";\n')
            with self.assertRaisesRegex(SystemExit, "SHA-256 mismatch"):
                mod.main([str(strings_src), "--lock", str(lock_path), "--output", str(out), "--gtk-dir", str(gtk_dir)])

    def test_check_lock_detects_drift(self):
        with tempfile.TemporaryDirectory() as tmp:
            repo = Path(tmp)
            self._copy_repo(repo)
            lock_path = repo / "build-env/build-inputs.lock.json"
            with mock.patch.object(build_inputs_lock, "regenerate", return_value=copy.deepcopy(self.lock)):
                ok, msg = build_inputs_lock.check_lock(repo, lock_path)
            self.assertTrue(ok, msg)

            drifted = copy.deepcopy(self.lock)
            drifted["tdlib"]["commit"] = "0" * 40
            with mock.patch.object(build_inputs_lock, "regenerate", return_value=drifted):
                ok, msg = build_inputs_lock.check_lock(repo, lock_path)
            self.assertFalse(ok)
            self.assertIn("Lock file drift detected", msg)


if __name__ == "__main__":
    unittest.main()
