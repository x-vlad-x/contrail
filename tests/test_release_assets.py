"""Release metadata and tooling: consistent versions and names, source classification, archive splitting."""
from pathlib import Path
import hashlib
import os
import re
import shutil
import stat
import subprocess
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))

import collect_debian_sources  # noqa: E402
import package  # noqa: E402
import prepare_release  # noqa: E402

APP_ID = "io.github.x_vlad_x.Contrail"
VERSION = (ROOT / "VERSION").read_text().strip()


class MetadataTest(unittest.TestCase):
    def test_version_format_and_debian_ordering(self):
        self.assertRegex(VERSION, r"^\d+\.\d+\.\d+(-(preview|rc)\d+)?$")
        self.assertEqual(package.deb_version("0.1.0-preview1"), "0.1.0~preview1-1")
        self.assertEqual(package.deb_version("0.1.0"), "0.1.0-1")
        # "~" sorts before anything: a preview is older than the final release.
        if not shutil.which("dpkg"):
            self.skipTest("dpkg is not installed")
        result = subprocess.run(["dpkg", "--compare-versions", "0.1.0~preview1-1", "lt", "0.1.0-1"])
        self.assertEqual(result.returncode, 0)

    def test_metainfo_names_this_release(self):
        root = ET.parse(ROOT / f"packaging/{APP_ID}.metainfo.xml").getroot()
        self.assertEqual(root.findtext("id"), APP_ID)
        releases = [r.get("version") for r in root.iter("release")]
        self.assertEqual(releases[0], package.deb_version(VERSION).removesuffix("-1"))
        self.assertIn("Telegram API", "".join(root.find("description").itertext()))

    def test_metainfo_is_valid(self):
        if not shutil.which("appstreamcli"):
            self.skipTest("appstreamcli is not installed")
        # Errors and warnings fail; --pedantic also prints the minor notes. No network: CI must not depend on it.
        result = subprocess.run(["appstreamcli", "validate", "--pedantic", "--no-net", "--explain",
                                 str(ROOT / f"packaging/{APP_ID}.metainfo.xml")], capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)

    def test_desktop_entry_is_relocatable(self):
        entry = (ROOT / f"packaging/{APP_ID}.desktop").read_text()
        self.assertNotIn("@HOME@", entry)
        self.assertIn("\nExec=contrail -- %u\n", entry)
        self.assertIn(f"\nIcon={APP_ID}\n", entry)
        self.assertIn(f"\nStartupWMClass={APP_ID}\n", entry)
        name = re.search(r"^Name=(.*)$", entry, re.M).group(1)
        self.assertNotIn("Telegram", name)  # Telegram API Terms of Service, 2.3

    def test_documents_name_the_real_files(self):
        guide = (ROOT / "packaging/INSTALL.md").read_text()
        notes = (ROOT / "packaging/RELEASE-NOTES.md").read_text()
        for kind in package.FORMATS:
            for arch in package.ARCHES:
                name = package.package_file(kind, arch, VERSION)
                # GitHub rewrites "~" in asset names: the package version's "~" stays inside the package only.
                self.assertNotIn("~", name)
                for text in (guide, notes):
                    self.assertIn(name, text)
        for text in (guide, notes):
            self.assertNotIn("~preview", text)
        self.assertIn(f"# Contrail {VERSION}\n", notes)

    def test_package_names(self):
        self.assertEqual(package.package_file("deb", "aarch64", "0.1.0"), "contrail_0.1.0-1_arm64.deb")
        self.assertEqual(package.package_file("deb", "aarch64", "0.1.0-rc1"), "contrail_0.1.0-rc1-1_arm64.deb")
        self.assertEqual(package.package_file("flatpak", "aarch64", "0.1.0"), "Contrail-0.1.0-aarch64.flatpak")

    def test_arm64_deb_and_flatpak_only(self):
        self.assertEqual(set(package.ARCHES), {"aarch64"})
        self.assertEqual(set(package.FORMATS), {"deb", "flatpak"})
        for kind in ("rpm", "appimage"):
            with self.assertRaises(ValueError):
                package.package_file(kind, "aarch64", "0.1.0")
        self.assertEqual(set(prepare_release.TARGETS), {"arm64"})

    def test_host_libraries_are_the_base_system(self):
        names = {line.split()[0] for line in (ROOT / "packaging/bundle-host-libraries.txt").read_text().splitlines()
                 if line.strip() and not line.startswith("#")}
        for name in ("libc.so.6", "libstdc++.so.6", "libEGL.so.1", "ld-linux-aarch64.so.1"):
            self.assertIn(name, names)
        # GTK, Qt and FFmpeg travel with the packages.
        for name in ("libgtk-4.so.1", "libadwaita-1.so.0", "libQt6Core.so.6", "libglib-2.0.so.0"):
            self.assertNotIn(name, names)

    def test_no_private_files_tracked(self):
        names = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, text=True).stdout.split()
        if not names:
            self.skipTest("not a git checkout")
        for name in names:
            self.assertNotIn(".local.", name)
            self.assertFalse(name.endswith(".env"), name)
            self.assertFalse(name.startswith(("out/", "tdesktop/", "deps-", "build-aarch64", "build-x86_64")), name)


class SourceClassificationTest(unittest.TestCase):
    def package(self, binary, source):
        return dict(binary_package=binary, binary_version="1", source_package=source, source_version="1")

    def test_bundled_ffmpeg_pin(self):
        """The packages' own FFmpeg: one version throughout, every file pinned, not older than the last security fix."""
        script = (ROOT / "build-env/build-deps.sh").read_text()
        version = re.search(r"^FFMPEG_VERSION=(\S+)$", script, re.M).group(1)
        debian = re.search(r"^FFMPEG_DEBIAN=(\S+)$", script, re.M).group(1)
        files = re.search(r"^FFMPEG_FILES=\((.*?)^\)", script, re.M | re.S).group(1)
        pinned = dict(re.findall(r'"(\S+) ([0-9a-f]{64})"', files))
        revision = debian.split(":", 1)[1]
        self.assertTrue(revision.startswith(version + "-"), debian)
        self.assertEqual(set(pinned), {f"ffmpeg_{revision}.dsc", f"ffmpeg_{version}.orig.tar.xz",
                                       f"ffmpeg_{revision}.debian.tar.xz"})
        self.assertNotIn("7.1.5", script)
        # DSA-6684-1: 7.1.6 is the oldest trixie FFmpeg with its fixes.
        self.assertGreaterEqual(tuple(int(part) for part in version.split(".")), (7, 1, 6))
        self.assertIn(f"`ffmpeg` {debian}", (ROOT / "packaging/LICENSES.md").read_text())

    def test_tdlib_notices_are_packaged(self):
        """TDLib's license and its SQLCipher's notice are installed, and a package without one is refused."""
        rules = (ROOT / "packaging/install.cmake").read_text()
        self.assertIn("${CONTRAIL_TD_DIR}/src/LICENSE_1_0.txt DESTINATION share/doc/contrail/tdlib", rules)
        self.assertRegex(rules, r"src/sqlite/sqlite/LICENSE DESTINATION share/doc/contrail/tdlib/sqlcipher\b")
        with tempfile.TemporaryDirectory() as temp:
            doc = Path(temp)
            (doc / "tdlib/sqlcipher").mkdir(parents=True)
            (doc / "tdlib/LICENSE_1_0.txt").write_text("Boost")
            with self.assertRaisesRegex(RuntimeError, "SQLCipher"):
                package.check_tdlib_notices(doc)
            (doc / "tdlib/sqlcipher/LICENSE").write_text("Zetetic")
            package.check_tdlib_notices(doc)
            package.write_copyright(doc)
            copyright = (doc / "copyright").read_text()
            self.assertIn("Files: tdlib/sqlcipher/*", copyright)
            self.assertIn("tdlib/sqlcipher/LICENSE", copyright)

    def test_openal_tries_pulseaudio_first(self):
        """OpenAL Soft reads alsoft.conf beside the program: PulseAudio before PipeWire, which never answers a
        Flatpak's probe without a session manager (FuriOS, #29); the rest kept, null and wave left out."""
        rules = (ROOT / "packaging/install.cmake").read_text()
        self.assertIn("install(FILES ${CONTRAIL_ROOT}/packaging/alsoft.conf DESTINATION libexec/contrail ", rules)
        self.assertIn("install(TARGETS contrail RUNTIME DESTINATION libexec/contrail ", rules)
        settings = (ROOT / "packaging/alsoft.conf").read_text()
        self.assertRegex(settings, r"(?m)^\[general\]\ndrivers = pulse,-null,-wave,$")

    def test_build_inputs(self):
        inventory = dict(
            packages=[self.package("qt6-base-dev:arm64", "qtbase"), self.package("libqt6core6:arm64", "qtbase"),
                      self.package("librange-v3-dev", "range-v3"), self.package("linux-libc-dev:arm64", "linux"),
                      self.package("libgcc-15-dev:arm64", "gcc-15"), self.package("libc6:arm64", "glibc")],
            headers={"qt6-base-dev:arm64": 10, "librange-v3-dev": 5, "linux-libc-dev:arm64": 3},
            static=[dict(file="/usr/lib/gcc/libgcc.a", packages=["libgcc-15-dev:arm64"]),
                    dict(file="/src/deps/libtg_owt.a", origin="built")],
            dynamic={"libQt6Core.so.6": ["libqt6core6:arm64"], "libc.so.6": ["libc6:arm64"]})
        self.assertEqual(collect_debian_sources.needed_sources(inventory), {("range-v3", "1"), ("gcc-15", "1")})

    def test_bundled_packages(self):
        bundled = [dict(self.package("libgtk-4-1", "gtk4"), files=["usr/lib/libgtk-4.so.1"])]
        self.assertEqual(collect_debian_sources.needed_sources(bundled), {("gtk4", "1")})

    def test_dsc_must_match_its_files(self):
        with tempfile.TemporaryDirectory() as directory:
            directory = Path(directory)
            orig = directory / "pkg_1.0.orig.tar.xz"
            orig.write_bytes(b"source")
            digest = hashlib.sha256(b"source").hexdigest()
            (directory / "pkg_1.0-1.dsc").write_text(
                f"Format: 3.0 (quilt)\nSource: pkg\nVersion: 1.0-1\nChecksums-Sha256:\n {digest} 6 {orig.name}\n")
            record = lambda path: dict(name=path.name, size=path.stat().st_size,
                                       sha256=hashlib.sha256(path.read_bytes()).hexdigest())
            source = dict(package="pkg", version="1.0-1",
                          files=[record(directory / "pkg_1.0-1.dsc"), record(orig)])
            collect_debian_sources.verify_dsc(source, directory)
            with self.assertRaises(ValueError):
                collect_debian_sources.verify_dsc(dict(source, version="1.0-2"), directory)
            with self.assertRaises(ValueError):
                collect_debian_sources.verify_dsc(dict(source, files=source["files"][:1]), directory)


class SplitTest(unittest.TestCase):
    def test_parts_join_back_and_stale_parts_go(self):
        with tempfile.TemporaryDirectory() as directory:
            archive = Path(directory) / "sources.tar"
            content = bytes(range(256)) * 1000
            archive.write_bytes(content)
            (Path(directory) / "sources.tar.part09").write_bytes(b"stale")
            original = prepare_release.PART_SIZE
            prepare_release.PART_SIZE = 100_000
            try:
                parts = prepare_release.split(archive)
            finally:
                prepare_release.PART_SIZE = original
            self.assertEqual([p.name for p in parts], [f"sources.tar.part{i:02}" for i in range(1, 4)])
            self.assertEqual(b"".join(p.read_bytes() for p in parts), content)
            self.assertFalse((Path(directory) / "sources.tar.part09").exists())
            self.assertFalse(archive.exists())

    def test_tar_streams_into_parts(self):
        import io as _io
        import tarfile
        with tempfile.TemporaryDirectory() as directory:
            original = prepare_release.PART_SIZE
            prepare_release.PART_SIZE = 4096
            try:
                writer = prepare_release.PartWriter(Path(directory) / "s.tar")
                with tarfile.open(fileobj=writer, mode="w") as archive:
                    data = bytes(range(256)) * 50
                    info = tarfile.TarInfo("a/b.bin")
                    info.size = len(data)
                    archive.addfile(info, _io.BytesIO(data))
                writer.close()
            finally:
                prepare_release.PART_SIZE = original
            joined = b"".join(p.read_bytes() for p in writer.parts)
            self.assertGreater(len(writer.parts), 1)
            self.assertEqual(hashlib.sha256(joined).hexdigest(), writer.hash.hexdigest())
            with tarfile.open(fileobj=_io.BytesIO(joined)) as archive:
                self.assertEqual(archive.extractfile("a/b.bin").read(), data)


class PackageModesTest(unittest.TestCase):
    """The packages' modes don't depend on the umask of whoever builds them."""

    def setUp(self):
        self.addCleanup(os.umask, os.umask(0o077))
        self.temp = Path(tempfile.mkdtemp())
        self.addCleanup(shutil.rmtree, self.temp)

    def tree(self, name):
        root = self.temp / name
        (root / "DEBIAN").mkdir(parents=True)
        (root / "DEBIAN/control").write_text("Package: modes-test\nVersion: 1\nArchitecture: all\n"
                                             "Maintainer: Test <test@example.org>\nDescription: test\n")
        (root / "usr/bin").mkdir(parents=True)
        (root / "usr/bin/tool").write_text("#!/bin/sh\n")
        (root / "usr/bin/tool").chmod(0o700)
        (root / "usr/bin/link").symlink_to("tool")
        (root / "usr/share/doc/modes-test").mkdir(parents=True)
        (root / "usr/share/doc/modes-test/copyright").write_text("test\n")
        return root

    def build(self, root):
        if not shutil.which("dpkg-deb"):
            self.skipTest("dpkg-deb is not installed")
        deb = root.with_suffix(".deb")
        subprocess.run(["dpkg-deb", "--root-owner-group", "-Zxz", "--build", root, deb], check=True, capture_output=True)
        return deb

    def test_normalize_modes(self):
        root = self.tree("root")
        package.normalize_modes(root)
        modes = {path.relative_to(root).as_posix(): stat.S_IMODE(path.stat().st_mode)
                 for path in (root, *root.rglob("*")) if not path.is_symlink()}
        files = {"DEBIAN/control": 0o644, "usr/bin/tool": 0o755, "usr/share/doc/modes-test/copyright": 0o644}
        self.assertEqual(modes, {**{name: 0o755 for name in modes if name not in files}, **files})
        self.assertEqual(len(modes), 10)

    def test_check_deb_modes(self):
        root = self.tree("good")
        package.normalize_modes(root)
        package.check_deb_modes(self.build(root))
        root = self.tree("bad")
        package.normalize_modes(root)
        (root / "usr/share/doc/modes-test/copyright").chmod(0o600)
        with self.assertRaisesRegex(RuntimeError, r"data\.tar\.\w+: \./usr/share/doc/modes-test/copyright 0600"):
            package.check_deb_modes(self.build(root))


@unittest.skipUnless(os.environ.get("CONTRAIL_RELEASE_KIT"), "CONTRAIL_RELEASE_KIT names no release kit")
class ReleaseKitTest(unittest.TestCase):
    """A kit made by tools/prepare_release.py (the release workflow checks the one it built): the files every
    release has had since 0.4.0, each in SHA256SUMS with its checksum, and the sources in whole parts."""

    def test_kit(self):
        kit = Path(os.environ["CONTRAIL_RELEASE_KIT"])
        names = {path.name for path in kit.iterdir()}
        expected = {"SHA256SUMS", "SOURCES.md", "README.md", "RELEASE-NOTES.md", "LICENSES.md",
                    f"Contrail-{VERSION}-sources.tar.gz", "build-environment-arm64.txt", "build-inputs-arm64.json",
                    "bundled-packages-arm64.json", "bundled-packages-flatpak-arm64.json",
                    *(package.package_file(kind, "aarch64", VERSION) for kind in package.FORMATS)}
        self.assertEqual(expected - names, set())
        prefix = f"Contrail-{VERSION}-corresponding-sources.tar.part"
        parts = sorted(name for name in names if name.startswith(prefix))
        self.assertTrue(parts)
        self.assertEqual(parts, [f"{prefix}{i:02}" for i in range(1, len(parts) + 1)])
        for name in parts[:-1]:
            self.assertEqual((kit / name).stat().st_size, prepare_release.PART_SIZE, name)
        # A kit made with --validation (CONTRAIL_RELEASE_VALIDATION=1) has one more file, marking it not for release.
        marked = {"NOT-FOR-RELEASE.txt"} if os.environ.get("CONTRAIL_RELEASE_VALIDATION") == "1" else set()
        self.assertEqual(names - expected - set(parts), marked)
        listed = {}
        for line in (kit / "SHA256SUMS").read_text().splitlines():
            checksum, name = line.split("  ", 1)
            listed[name] = checksum
        self.assertEqual(set(listed), names - {"SHA256SUMS"})
        for name, checksum in listed.items():
            self.assertEqual(prepare_release.digest(kit / name), checksum, name)


if __name__ == "__main__":
    unittest.main()
