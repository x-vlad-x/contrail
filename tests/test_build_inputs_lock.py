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


def _load_call_sounds_module():
    spec = importlib.util.spec_from_file_location("td_call_sounds", ROOT / "tools/td-call-sounds.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class BuildInputsLockTest(unittest.TestCase):
    def setUp(self):
        self.lock = build_inputs_lock.load_lock()

    def _copy_repo(self, dest):
        for rel in (*build_inputs_lock.CONTAINERFILES, *build_inputs_lock.WORKFLOWS,
                    "build-env/build-inputs.lock.json", "packaging/LICENSES.md"):
            target = dest / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(ROOT / rel, target)

    def test_real_repo_verifies_cleanly(self):
        self.assertEqual(build_inputs_lock.verify_repo(ROOT, self.lock), [])

    def test_validate_schema_rejects_short_sha_bad_hash_and_unpinned_image(self):
        bad = copy.deepcopy(self.lock)
        bad["tdlib"]["commit"] = "13dc0eb"
        bad["rnnoise"]["model"]["sha256"] = "not-a-sha256"
        bad["images"]["debian_trixie"]["digest"] = "latest"
        bad["ffmpeg"]["version"] = "7.1.5"
        errors = build_inputs_lock.validate_lock_schema(bad)
        joined = "\n".join(errors)
        self.assertIn("tdlib.commit", joined)
        self.assertIn("rnnoise.model.sha256", joined)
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

    def test_parse_tdesktop_dockerfile_and_dsc(self):
        dockerfile = (
            "FROM builder AS rnnoise\n"
            "git clone -b v0.2 --depth=1 https://github.com/xiph/rnnoise.git\n"
            "git remote add origin https://github.com/desktop-app/tg_owt.git\n"
            "git fetch --depth=1 origin 07fb35bc33b3e79125a1beab7690e830f183f5d8\n"
        )
        parsed = build_inputs_lock.parse_tdesktop_dockerfile(dockerfile)
        self.assertEqual(parsed["rnnoise_tag"], "v0.2")
        self.assertEqual(parsed["tg_owt_commit"], "07fb35bc33b3e79125a1beab7690e830f183f5d8")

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

    def test_call_sounds_verifies_sha256(self):
        mod = _load_call_sounds_module()
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            sounds_dir = root / "sounds"
            sounds_dir.mkdir()
            hashes = {}
            for name in build_inputs_lock.CALL_SOUNDS:
                payload = f"audio-{name}".encode()
                (sounds_dir / name).write_bytes(payload)
                hashes[name] = hashlib.sha256(payload).hexdigest()
            lock_path = root / "lock.json"
            lock_path.write_text(json.dumps({"tdesktop": {"call_sounds": hashes}}), encoding="utf-8")
            header = root / "call_sounds.h"
            self.assertEqual(mod.main([str(sounds_dir), str(header), "--lock", str(lock_path)]), 0)
            self.assertIn("kIncoming[]", header.read_text(encoding="utf-8"))

            (sounds_dir / "call_busy.mp3").write_bytes(b"tampered")
            with self.assertRaisesRegex(SystemExit, "call_busy.mp3 SHA-256 mismatch"):
                mod.main([str(sounds_dir), str(header), "--lock", str(lock_path)])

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
