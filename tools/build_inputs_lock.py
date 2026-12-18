#!/usr/bin/env python3
"""Reads, verifies, and regenerates build-env/build-inputs.lock.json."""
import argparse
import configparser
import difflib
import hashlib
import json
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.parse
import urllib.request

ROOT = Path(__file__).resolve().parents[1]
LOCK_PATH = ROOT / "build-env/build-inputs.lock.json"
CONTAINERFILES = (
    "build-env/Containerfile",
    "build-env/Containerfile.arm64",
    "build-env/Containerfile.desktop",
    "build-env/Containerfile.flatpak",
    "build-env/Containerfile.smoke",
)
WORKFLOWS = (".github/workflows/ci.yml", ".github/workflows/release.yml")
CALL_SOUNDS = ("call_busy.mp3", "call_connect.mp3", "call_end.mp3", "call_incoming.mp3", "call_outgoing.mp3")
HEX40_RE = re.compile(r"^[0-9a-f]{40}$")
HEX64_RE = re.compile(r"^[0-9a-f]{64}$")
DIGEST_RE = re.compile(r"^sha256:[0-9a-f]{64}$")
PIPE_SHELL_RE = re.compile(r"\b(?:curl|wget)\b[^\n|]*\|\s*(?:env\s+)?(?:ba|da|z|k)?sh\b")
USER_AGENT = "contrail-build-inputs-lock/1.0"
MANIFEST_ACCEPT = ", ".join([
    "application/vnd.oci.image.index.v1+json",
    "application/vnd.docker.distribution.manifest.list.v2+json",
    "application/vnd.docker.distribution.manifest.v2+json",
])


def load_lock(path=LOCK_PATH):
    """Loads and parses the JSON lock file."""
    return json.loads(Path(path).read_text(encoding="utf-8"))


def format_lock(data):
    """Serializes the lock file in canonical sorted format."""
    return json.dumps(data, indent=2, sort_keys=True) + "\n"


def get_value(data, dotted_key):
    """Resolves a dotted key path from the lock dictionary."""
    node = data
    for part in dotted_key.split("."):
        if not isinstance(node, dict) or part not in node:
            raise KeyError(f"Missing key in lock file: {dotted_key}")
        node = node[part]
    if isinstance(node, (dict, list)):
        raise TypeError(f"Expected scalar value for {dotted_key}")
    return str(node)


def parse_tdesktop_dockerfile(text):
    """Extracts rnnoise tag and tg_owt commit from tdesktop's centos_env Dockerfile."""
    rnnoise_match = re.search(r"git\s+clone\s+-b\s+(\S+)\b[^\n]*xiph/rnnoise\.git", text)
    if not rnnoise_match:
        raise ValueError("Could not find rnnoise tag in tdesktop Dockerfile")
    tg_owt_match = re.search(
        r"git\s+remote\s+add\s+origin\s+\S*desktop-app/tg_owt\.git.*?git\s+fetch\s+--depth=1\s+origin\s+([0-9a-f]{40})",
        text,
        re.S,
    )
    if not tg_owt_match:
        raise ValueError("Could not find tg_owt commit in tdesktop Dockerfile")
    return {"rnnoise_tag": rnnoise_match.group(1), "tg_owt_commit": tg_owt_match.group(1)}


def parse_dsc_sha256(text):
    """Parses the Checksums-Sha256 stanza from a Debian .dsc file."""
    sums = {}
    in_block = False
    for line in text.splitlines():
        if line == "Checksums-Sha256:":
            in_block = True
            continue
        if not in_block:
            continue
        if not line.startswith(" "):
            break
        parts = line.split()
        if len(parts) == 3:
            sums[parts[2]] = parts[0]
    if not sums:
        raise ValueError("No Checksums-Sha256 entries found in .dsc")
    return sums


def _validate_images(images, errors):
    if not isinstance(images, dict) or not images:
        errors.append("images must be a non-empty object")
        return
    for name, spec in images.items():
        ref = spec.get("ref", "") if isinstance(spec, dict) else ""
        digest = spec.get("digest", "") if isinstance(spec, dict) else ""
        if not ref or ":" not in ref or "@sha256:" in ref:
            errors.append(f"images.{name}.ref must be a repository:tag without digest: {ref!r}")
        if not DIGEST_RE.match(digest):
            errors.append(f"images.{name}.digest must be sha256:<64 hex>: {digest!r}")


def _validate_ffmpeg(ffmpeg, errors):
    if not isinstance(ffmpeg, dict):
        errors.append("ffmpeg must be an object")
        return
    version = ffmpeg.get("version", "")
    debian_version = ffmpeg.get("debian_version", "")
    files = ffmpeg.get("files", {})
    if not re.match(r"^\d+\.\d+(\.\d+)?$", version):
        errors.append(f"ffmpeg.version is invalid: {version!r}")
    elif tuple(int(p) for p in version.split(".")) < (7, 1, 6):
        errors.append(f"ffmpeg.version must be >= 7.1.6: {version!r}")
    if ":" not in debian_version:
        errors.append(f"ffmpeg.debian_version missing epoch: {debian_version!r}")
    else:
        revision = debian_version.split(":", 1)[1]
        if not revision.startswith(version + "-"):
            errors.append(f"ffmpeg.debian_version {debian_version!r} does not match {version!r}")
        expected = {
            f"ffmpeg_{revision}.dsc",
            f"ffmpeg_{version}.orig.tar.xz",
            f"ffmpeg_{revision}.debian.tar.xz",
        }
        if not isinstance(files, dict) or set(files) != expected:
            errors.append(
                f"ffmpeg.files keys must be {sorted(expected)}, "
                f"got {sorted(files) if isinstance(files, dict) else files!r}"
            )
    if isinstance(files, dict):
        for fname, sha in files.items():
            if not HEX64_RE.match(str(sha)):
                errors.append(f"ffmpeg.files.{fname} must be 64 hex chars: {sha!r}")


def validate_lock_schema(data):
    """Validates structure and hash/commit formats of the lock dictionary."""
    errors = []
    required = {"images", "tdlib", "tdesktop", "rnnoise", "tg_owt", "ffmpeg"}
    if not isinstance(data, dict) or not required.issubset(data):
        return [f"Missing top-level keys: {sorted(required - set(data or {}))}"]

    _validate_images(data["images"], errors)
    _validate_ffmpeg(data["ffmpeg"], errors)

    commits = {
        "tdlib.commit": data["tdlib"].get("commit", ""),
        "tdesktop.commit": data["tdesktop"].get("commit", ""),
        "tdesktop.tgcalls.commit": data["tdesktop"].get("tgcalls", {}).get("commit", ""),
        "rnnoise.commit": data["rnnoise"].get("commit", ""),
        "tg_owt.commit": data["tg_owt"].get("commit", ""),
    }
    for sub_path, sub_sha in data["tg_owt"].get("submodules", {}).items():
        commits[f"tg_owt.submodules.{sub_path}"] = sub_sha
    for key, val in commits.items():
        if not HEX40_RE.match(str(val)):
            errors.append(f"{key} must be a 40-char commit SHA: {val!r}")

    sounds = data["tdesktop"].get("call_sounds", {})
    if set(sounds) != set(CALL_SOUNDS):
        errors.append(f"tdesktop.call_sounds must have keys {list(CALL_SOUNDS)}")
    hashes = {
        "rnnoise.model.sha256": data["rnnoise"].get("model", {}).get("sha256", ""),
        "tdesktop.lang_strings.sha256": data["tdesktop"].get("lang_strings", {}).get("sha256", ""),
        **{f"tdesktop.call_sounds.{k}": v for k, v in sounds.items()},
    }
    for key, val in hashes.items():
        if not HEX64_RE.match(str(val)):
            errors.append(f"{key} must be a 64-char SHA-256: {val!r}")
    return errors


def _expand_args(expr, args):
    def repl(match):
        name = match.group(1) or match.group(2)
        return args.get(name, match.group(0))
    return re.sub(r"\$\{([A-Za-z_][A-Za-z0-9_]*)\}|\$([A-Za-z_][A-Za-z0-9_]*)", repl, expr)


def _check_containerfile(path, allowed_images):
    errors = []
    args = {}
    stages = set()
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        arg_match = re.match(r"^ARG\s+([A-Za-z_][A-Za-z0-9_]*)=(.+)$", line, re.I)
        if arg_match:
            args[arg_match.group(1)] = arg_match.group(2).strip().strip("\"'")
            continue
        from_match = re.match(r"^FROM\s+(.+)$", line, re.I)
        if not from_match:
            continue
        tokens = from_match.group(1).split()
        while tokens and tokens[0].startswith("--"):
            tokens.pop(0)
        if not tokens:
            errors.append(f"{path}:{lineno}: empty FROM")
            continue
        image = _expand_args(tokens[0], args)
        if len(tokens) >= 3 and tokens[1].upper() == "AS":
            stages.add(tokens[2].lower())
        if image.lower() not in stages and image not in allowed_images:
            errors.append(f"{path}:{lineno}: unpinned or unknown FROM image {image!r}")
    return errors


def _check_safety_scans(root):
    errors = []
    targets = [p for p in (root / "build-env").rglob("*") if p.is_file()]
    targets.extend(p for p in (root / ".github/workflows").rglob("*") if p.is_file())
    for rel in ("tools/fetch-tdesktop.sh", "tools/build-packages.sh"):
        candidate = root / rel
        if candidate.is_file():
            targets.append(candidate)
    for path in sorted(set(targets)):
        text = path.read_text(encoding="utf-8", errors="replace")
        rel = path.relative_to(root).as_posix()
        if re.search(r"verify-peer\s*=\s*false", text, re.I):
            errors.append(f"{rel}: disables TLS peer verification (Verify-Peer=false)")
        if PIPE_SHELL_RE.search(text):
            errors.append(f"{rel}: pipes remote download directly to shell")
    return errors


def verify_repo(root=ROOT, lock=None):
    """Verifies lock schema, Containerfiles, workflows, LICENSES.md, and safety checks offline."""
    root = Path(root)
    lock = load_lock(root / "build-env/build-inputs.lock.json") if lock is None else lock
    errors = validate_lock_schema(lock)
    if errors:
        return errors

    allowed_images = {f"{spec['ref']}@{spec['digest']}" for spec in lock["images"].values()}
    for rel in CONTAINERFILES:
        path = root / rel
        if not path.is_file():
            errors.append(f"Missing Containerfile: {rel}")
        else:
            errors.extend(_check_containerfile(path, allowed_images))

    for rel in WORKFLOWS:
        path = root / rel
        if not path.is_file():
            errors.append(f"Missing workflow: {rel}")
            continue
        for lineno, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            match = re.match(r"^\s*container:\s*(\S+)", line)
            if match:
                image = match.group(1).strip("\"'")
                if image not in allowed_images:
                    errors.append(f"{rel}:{lineno}: unpinned or unknown container {image!r}")

    licenses = root / "packaging/LICENSES.md"
    expected_ffmpeg = f"`ffmpeg` {lock['ffmpeg']['debian_version']}"
    if not licenses.is_file() or expected_ffmpeg not in licenses.read_text(encoding="utf-8"):
        errors.append(f"packaging/LICENSES.md does not reference {expected_ffmpeg}")

    errors.extend(_check_safety_scans(root))
    return errors


def _git(cwd, *args, text=True):
    return subprocess.run(["git", "-C", str(cwd), *args], check=True, capture_output=True, text=text).stdout


def _sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


def _sha256_file(path):
    with Path(path).open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def verify_submodules(repo_dir, expected_submodules):
    """Checks recursive git submodule commits match expected_submodules cleanly."""
    output = _git(repo_dir, "submodule", "status", "--recursive")
    actual = {}
    for line in output.splitlines():
        if not line:
            continue
        if not line.startswith(" "):
            raise RuntimeError(f"Submodule in {repo_dir} is dirty or mismatched: {line}")
        parts = line.strip().split()
        actual[parts[1]] = parts[0]
    if actual != expected_submodules:
        raise RuntimeError(f"Submodule mismatch in {repo_dir}: expected {expected_submodules}, got {actual}")


def verify_tdesktop(tdesktop_dir, lock=None):
    """Verifies tdesktop checkout, tgcalls submodule, call tones, and lang.strings."""
    lock = load_lock() if lock is None else lock
    td = lock["tdesktop"]
    tdesktop_dir = Path(tdesktop_dir)
    head = _git(tdesktop_dir, "rev-parse", "HEAD").strip()
    if head != td["commit"]:
        raise RuntimeError(f"tdesktop HEAD is {head}, expected {td['commit']}")

    tgcalls_rel = td["tgcalls"]["path"]
    sub_line = _git(tdesktop_dir, "submodule", "status", "--", tgcalls_rel).rstrip("\n")
    if not sub_line.startswith(" "):
        raise RuntimeError(f"tgcalls submodule is not cleanly checked out: {sub_line!r}")
    sub_sha = sub_line.strip().split()[0]
    tgcalls_dir = tdesktop_dir / tgcalls_rel
    tgcalls_head = _git(tgcalls_dir, "rev-parse", "HEAD").strip()
    if sub_sha != td["tgcalls"]["commit"] or tgcalls_head != td["tgcalls"]["commit"]:
        raise RuntimeError(f"tgcalls at {tgcalls_head}, expected {td['tgcalls']['commit']}")

    if _git(tdesktop_dir, "status", "--porcelain", "--", ".", ":(exclude)Telegram/ThirdParty").strip():
        raise RuntimeError("tdesktop has local changes")
    if _git(tgcalls_dir, "status", "--porcelain").strip():
        raise RuntimeError("tgcalls has local changes")
    if not (tgcalls_dir / "tgcalls/Instance.cpp").is_file():
        raise RuntimeError("tgcalls/Instance.cpp is missing")

    for name, expected_sha in td["call_sounds"].items():
        path = tdesktop_dir / "Telegram/Resources/sounds" / name
        if not path.is_file() or _sha256_file(path) != expected_sha:
            raise RuntimeError(f"Call sound {path} does not match lock SHA-256 {expected_sha}")

    lang = tdesktop_dir / td["lang_strings"]["path"]
    if not lang.is_file() or _sha256_file(lang) != td["lang_strings"]["sha256"]:
        raise RuntimeError(f"Language file {lang} does not match lock SHA-256 {td['lang_strings']['sha256']}")


def _http_open(url, method="GET", headers=None):
    req_headers = {"User-Agent": USER_AGENT, **(headers or {})}
    for attempt in range(3):
        req = urllib.request.Request(url, method=method, headers=req_headers)
        try:
            return urllib.request.urlopen(req, timeout=60)
        except (urllib.error.URLError, TimeoutError):
            if attempt == 2:
                raise
            time.sleep(2 * (attempt + 1))
    raise AssertionError("unreachable")


def _fetch_bytes(url):
    with _http_open(url) as resp:
        return resp.read()


def _sha256_url(url):
    digest = hashlib.sha256()
    with _http_open(url) as resp:
        while chunk := resp.read(65536):
            digest.update(chunk)
    return digest.hexdigest()


def resolve_image_digest(ref):
    """Queries Docker Hub registry v2 for the OCI manifest list/index digest of ref."""
    if not ref.startswith("docker.io/") or ":" not in ref:
        raise ValueError(f"Unsupported image ref: {ref}")
    repo, tag = ref.removeprefix("docker.io/").rsplit(":", 1)
    token_url = f"https://auth.docker.io/token?service=registry.docker.io&scope=repository:{repo}:pull"
    token = json.loads(_fetch_bytes(token_url))["token"]
    manifest_url = f"https://registry-1.docker.io/v2/{repo}/manifests/{tag}"
    with _http_open(
        manifest_url,
        method="HEAD",
        headers={"Authorization": f"Bearer {token}", "Accept": MANIFEST_ACCEPT},
    ) as resp:
        digest = resp.headers.get("Docker-Content-Digest", "")
    if not DIGEST_RE.match(digest):
        raise RuntimeError(f"Invalid digest returned for {ref}: {digest!r}")
    return digest


def _git_fetch_commit(url, commit, workdir):
    subprocess.run(["git", "init", "-q", str(workdir)], check=True)
    _git(workdir, "remote", "add", "origin", url)
    try:
        _git(workdir, "fetch", "-q", "--depth=1", "--filter=blob:none", "origin", commit)
    except subprocess.CalledProcessError:
        _git(workdir, "fetch", "-q", "--depth=1", "origin", commit)
    head = _git(workdir, "rev-parse", "FETCH_HEAD").strip()
    if head != commit:
        raise RuntimeError(f"Fetched {head} instead of {commit} from {url}")


def _parse_gitmodules(text, base_url):
    parser = configparser.RawConfigParser()
    parser.read_string(text)
    mapping = {}
    for section in parser.sections():
        if section.startswith('submodule "') and parser.has_option(section, "path") and parser.has_option(section, "url"):
            sub_url = parser.get(section, "url").strip()
            if sub_url.startswith(("./", "../")):
                sub_url = urllib.parse.urljoin(base_url.rstrip("/") + "/", sub_url)
            mapping[parser.get(section, "path").strip()] = sub_url
    return mapping


def _collect_submodules(url, commit, prefix="", seen=None):
    seen = {} if seen is None else seen
    with tempfile.TemporaryDirectory() as tmp:
        _git_fetch_commit(url, commit, tmp)
        tree = _git(tmp, "ls-tree", "-r", "FETCH_HEAD")
        gitlinks = []
        for line in tree.splitlines():
            meta, path = line.split("\t", 1)
            mode, kind, sha = meta.split()
            if mode == "160000" and kind == "commit":
                gitlinks.append((path, sha))
        if not gitlinks:
            return seen
        modules = _parse_gitmodules(_git(tmp, "show", "FETCH_HEAD:.gitmodules"), url)
    for path, sha in gitlinks:
        full_path = f"{prefix}/{path}" if prefix else path
        seen[full_path] = sha
        _collect_submodules(modules[path], sha, prefix=full_path, seen=seen)
    return seen


def resolve_tdlib(spec):
    with tempfile.TemporaryDirectory() as tmp:
        _git_fetch_commit(spec["url"], spec["commit"], tmp)
    return {"commit": spec["commit"], "url": spec["url"], "version": spec["version"]}


def resolve_tdesktop(spec):
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(
            ["git", "-c", "advice.detachedHead=false", "clone", "-q", "--depth=1", "--filter=blob:none",
             "--no-checkout", "--branch", spec["tag"], spec["url"], tmp],
            check=True,
        )
        commit = _git(tmp, "rev-parse", "HEAD").strip()
        tgcalls_path = spec["tgcalls"]["path"]
        tree_line = _git(tmp, "ls-tree", "HEAD", tgcalls_path).strip()
        tgcalls_commit = tree_line.split("\t", 1)[0].split()[2]
        modules = _parse_gitmodules(_git(tmp, "show", "HEAD:.gitmodules"), spec["url"])
        call_sounds = {
            name: _sha256_bytes(_git(tmp, "show", f"HEAD:Telegram/Resources/sounds/{name}", text=False))
            for name in CALL_SOUNDS
        }
        lang_path = spec["lang_strings"]["path"]
        lang_sha = _sha256_bytes(_git(tmp, "show", f"HEAD:{lang_path}", text=False))
        dockerfile_text = _git(tmp, "show", "HEAD:Telegram/build/docker/centos_env/Dockerfile")
    tdesktop_data = {
        "call_sounds": call_sounds,
        "commit": commit,
        "lang_strings": {"path": lang_path, "sha256": lang_sha},
        "tag": spec["tag"],
        "tgcalls": {"commit": tgcalls_commit, "path": tgcalls_path, "url": modules[tgcalls_path]},
        "url": spec["url"],
    }
    return tdesktop_data, dockerfile_text


def resolve_rnnoise(dockerfile_text, url):
    tag = parse_tdesktop_dockerfile(dockerfile_text)["rnnoise_tag"]
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(
            ["git", "-c", "advice.detachedHead=false", "clone", "-q", "--depth=1", "--filter=blob:none",
             "--no-checkout", "--branch", tag, url, tmp],
            check=True,
        )
        commit = _git(tmp, "rev-parse", "HEAD").strip()
        model_version = _git(tmp, "show", "HEAD:model_version").strip()
        download_script = _git(tmp, "show", "HEAD:download_model.sh")
    if "https://media.xiph.org/rnnoise/models/$model" not in download_script:
        raise RuntimeError("Unexpected rnnoise download_model.sh URL format")
    model_name = f"rnnoise_data-{model_version}.tar.gz"
    model_url = f"https://media.xiph.org/rnnoise/models/{model_name}"
    return {
        "commit": commit,
        "model": {"name": model_name, "sha256": _sha256_url(model_url), "url": model_url, "version": model_version},
        "tag": tag,
        "url": url,
    }


def resolve_tg_owt(dockerfile_text, url):
    commit = parse_tdesktop_dockerfile(dockerfile_text)["tg_owt_commit"]
    submodules = _collect_submodules(url, commit)
    return {"commit": commit, "submodules": dict(sorted(submodules.items())), "url": url}


def resolve_ffmpeg(spec):
    version, debian_version, url = spec["version"], spec["debian_version"], spec["url"]
    revision = debian_version.split(":", 1)[1]
    dsc_name = f"ffmpeg_{revision}.dsc"
    orig_name = f"ffmpeg_{version}.orig.tar.xz"
    debian_name = f"ffmpeg_{revision}.debian.tar.xz"
    dsc_bytes = _fetch_bytes(f"{url}/{urllib.parse.quote(dsc_name, safe='')}")
    dsc_sums = parse_dsc_sha256(dsc_bytes.decode("utf-8"))
    files = {dsc_name: _sha256_bytes(dsc_bytes)}
    for name in (orig_name, debian_name):
        sha = _sha256_url(f"{url}/{urllib.parse.quote(name, safe='')}")
        if dsc_sums.get(name) != sha:
            raise RuntimeError(f"FFmpeg checksum mismatch for {name}: .dsc has {dsc_sums.get(name)}, fetched {sha}")
        files[name] = sha
    return {"debian_version": debian_version, "files": files, "url": url, "version": version}


def regenerate(current_lock):
    """Regenerates the lock dictionary from upstream sources."""
    images = {name: {"digest": resolve_image_digest(spec["ref"]), "ref": spec["ref"]}
              for name, spec in current_lock["images"].items()}
    tdlib = resolve_tdlib(current_lock["tdlib"])
    tdesktop, dockerfile_text = resolve_tdesktop(current_lock["tdesktop"])
    rnnoise = resolve_rnnoise(dockerfile_text, current_lock["rnnoise"]["url"])
    tg_owt = resolve_tg_owt(dockerfile_text, current_lock["tg_owt"]["url"])
    ffmpeg = resolve_ffmpeg(current_lock["ffmpeg"])
    return {"ffmpeg": ffmpeg, "images": images, "rnnoise": rnnoise, "tdesktop": tdesktop, "tdlib": tdlib, "tg_owt": tg_owt}


def check_lock(root=ROOT, lock_path=LOCK_PATH):
    """Runs offline repo verification and upstream lock regeneration drift check."""
    current = load_lock(lock_path)
    errors = verify_repo(root, current)
    if errors:
        return False, "\n".join(errors)
    expected_text = Path(lock_path).read_text(encoding="utf-8")
    actual_text = format_lock(regenerate(current))
    if expected_text != actual_text:
        diff = "".join(difflib.unified_diff(
            expected_text.splitlines(True),
            actual_text.splitlines(True),
            fromfile=str(lock_path),
            tofile="regenerated",
        ))
        return False, f"Lock file drift detected:\n{diff}"
    return True, "Build inputs lock file is up to date and verified."


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)
    p_get = sub.add_parser("get", help="Print a scalar value by dotted key")
    p_get.add_argument("key")
    sub.add_parser("ffmpeg-files", help="Print '<filename> <sha256>' lines for FFmpeg")
    sub.add_parser("verify-repo", help="Verify repo files against the lock file offline")
    p_sub = sub.add_parser("verify-submodules", help="Verify git submodules against lock section")
    p_sub.add_argument("repo_dir")
    p_sub.add_argument("section")
    p_td = sub.add_parser("verify-tdesktop", help="Verify tdesktop checkout and assets against lock file")
    p_td.add_argument("tdesktop_dir")
    sub.add_parser("check", help="Verify repo and check lock file against upstream for drift")
    sub.add_parser("write", help="Regenerate and write build-env/build-inputs.lock.json")
    args = parser.parse_args(argv)

    if args.command == "get":
        print(get_value(load_lock(), args.key))
    elif args.command == "ffmpeg-files":
        for name, sha in sorted(load_lock()["ffmpeg"]["files"].items()):
            print(f"{name} {sha}")
    elif args.command == "verify-repo":
        errors = verify_repo()
        if errors:
            for err in errors:
                print(f"ERROR: {err}", file=sys.stderr)
            return 1
    elif args.command == "verify-submodules":
        verify_submodules(args.repo_dir, load_lock()[args.section]["submodules"])
    elif args.command == "verify-tdesktop":
        verify_tdesktop(args.tdesktop_dir)
    elif args.command == "check":
        ok, message = check_lock()
        print(message, file=sys.stdout if ok else sys.stderr)
        return 0 if ok else 1
    elif args.command == "write":
        updated = regenerate(load_lock())
        LOCK_PATH.write_text(format_lock(updated), encoding="utf-8")
        errors = verify_repo(ROOT, updated)
        if errors:
            for err in errors:
                print(f"ERROR: {err}", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
