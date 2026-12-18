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
BUILD_FILES = (
    "build-env/build-deps.sh",
    "build-env/td-probes.sh",
    "gtk-ui/CMakeLists.txt",
    "gtk-ui/call_media.cmake",
    "tools/build-packages.sh",
    "tools/ci-local.sh",
    "tools/fetch-tgcalls.sh",
    "tools/package.py",
    "tools/prepare_release.py",
    "tools/td-strings.py",
)
REMOVED_TOOLS = ("tools/fetch-tdesktop.sh", "tools/td-call-sounds.py")
TDESKTOP_REF_RE = re.compile(
    r"tdesktop/Telegram|/src/tdesktop|fetch-tdesktop\.sh|td-call-sounds\.py|verify-tdesktop"
    r"|(?:\$\{ROOT\}\s*/|ROOT\s*/\s*[\"']?)tdesktop\b"
)
GITHUB_REPO_RE = re.compile(r"^https://github\.com/([A-Za-z0-9._-]+)/([A-Za-z0-9._-]+)\Z")
SAFE_TAG_RE = re.compile(r"^[A-Za-z0-9][A-Za-z0-9._/-]*\Z")
HEX40_RE = re.compile(r"^[0-9a-f]{40}\Z")
HEX64_RE = re.compile(r"^[0-9a-f]{64}\Z")
DIGEST_RE = re.compile(r"^sha256:[0-9a-f]{64}\Z")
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
        if not isinstance(ref, str) or not ref or ":" not in ref or "@sha256:" in ref:
            errors.append(f"images.{name}.ref must be a repository:tag without digest: {ref!r}")
        if not isinstance(digest, str) or not DIGEST_RE.match(digest):
            errors.append(f"images.{name}.digest must be sha256:<64 hex>: {digest!r}")


def _validate_ffmpeg(ffmpeg, errors):
    if not isinstance(ffmpeg, dict):
        errors.append("ffmpeg must be an object")
        return
    version = ffmpeg.get("version", "")
    debian_version = ffmpeg.get("debian_version", "")
    files = ffmpeg.get("files", {})
    if not isinstance(version, str) or not re.match(r"^\d+\.\d+(\.\d+)?\Z", version):
        errors.append(f"ffmpeg.version is invalid: {version!r}")
        version = ""
    elif tuple(int(p) for p in version.split(".")) < (7, 1, 6):
        errors.append(f"ffmpeg.version must be >= 7.1.6: {version!r}")
    if not isinstance(debian_version, str) or ":" not in debian_version:
        errors.append(f"ffmpeg.debian_version missing epoch: {debian_version!r}")
    elif version:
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
            if not isinstance(sha, str) or not HEX64_RE.match(sha):
                errors.append(f"ffmpeg.files.{fname} must be 64 hex chars: {sha!r}")


def _is_safe_https_url(value):
    if not isinstance(value, str) or not value or any(ch.isspace() or ord(ch) < 32 for ch in value):
        return False
    parsed = urllib.parse.urlsplit(value)
    return parsed.scheme == "https" and bool(parsed.netloc) and "@" not in parsed.netloc and not parsed.query and not parsed.fragment


def _is_clean_relative_posix_path(value):
    if not isinstance(value, str) or not value or value.startswith("/"):
        return False
    if any(ch.isspace() or ord(ch) < 32 for ch in value):
        return False
    parts = value.split("/")
    return all(part and part not in {".", ".."} for part in parts)


def _is_single_line_text(value):
    return isinstance(value, str) and bool(value.strip()) and "\n" not in value and "\r" not in value


def _validate_lang_strings(lang, errors):
    if not isinstance(lang, dict):
        errors.append("lang_strings must be an object")
        return
    repo = lang.get("repo", "")
    path = lang.get("path", "")
    ref = lang.get("ref", "")
    license_name = lang.get("license", "")
    commit = lang.get("commit", "")
    url = lang.get("url", "")
    repo_match = GITHUB_REPO_RE.match(repo.rstrip("/")) if isinstance(repo, str) else None
    repo_ok = bool(repo_match and repo_match.group(1) not in {".", ".."} and repo_match.group(2) not in {".", ".."})
    if not repo_ok:
        errors.append(f"lang_strings.repo must be https://github.com/<owner>/<repo>: {repo!r}")
    commit_ok = isinstance(commit, str) and bool(HEX40_RE.match(commit))
    if not commit_ok:
        errors.append(f"lang_strings.commit must be a 40-char commit SHA: {commit!r}")
    path_ok = _is_clean_relative_posix_path(path)
    if not path_ok:
        errors.append(f"lang_strings.path must be a clean relative POSIX path: {path!r}")
    if not _is_single_line_text(ref):
        errors.append("lang_strings.ref must be a non-empty single-line string")
    if not _is_single_line_text(license_name):
        errors.append("lang_strings.license must be a non-empty single-line string")
    if not _is_safe_https_url(url):
        errors.append(f"lang_strings.url must be a safe https:// URL: {url!r}")
    elif repo_ok and commit_ok and path_ok:
        expected_url = (
            f"https://raw.githubusercontent.com/{repo_match.group(1)}/{repo_match.group(2)}/"
            f"{commit}/{path}"
        )
        if url != expected_url:
            errors.append(f"lang_strings.url {url!r} does not match expected {expected_url!r}")


def validate_lock_schema(data):
    """Validates structure and hash/commit formats of the lock dictionary."""
    errors = []
    required = {"images", "tdlib", "tgcalls", "lang_strings", "rnnoise", "tg_owt", "ffmpeg"}
    if not isinstance(data, dict) or not required.issubset(data):
        return [f"Missing top-level keys: {sorted(required - set(data or {}))}"]

    _validate_images(data["images"], errors)
    _validate_ffmpeg(data["ffmpeg"], errors)

    bad_sections = False
    for section in ("tdlib", "tgcalls", "lang_strings", "rnnoise", "tg_owt"):
        if not isinstance(data[section], dict):
            errors.append(f"{section} must be an object")
            bad_sections = True
    if bad_sections:
        return errors

    commits = {
        "tdlib.commit": data["tdlib"].get("commit", ""),
        "tgcalls.commit": data["tgcalls"].get("commit", ""),
        "rnnoise.commit": data["rnnoise"].get("commit", ""),
        "tg_owt.commit": data["tg_owt"].get("commit", ""),
    }
    submodules = data["tg_owt"].get("submodules", {})
    if not isinstance(submodules, dict):
        errors.append("tg_owt.submodules must be an object")
    else:
        for sub_path, sub_sha in submodules.items():
            commits[f"tg_owt.submodules.{sub_path}"] = sub_sha
    for key, val in commits.items():
        if not isinstance(val, str) or not HEX40_RE.match(val):
            errors.append(f"{key} must be a 40-char commit SHA: {val!r}")

    for section in ("tdlib", "tgcalls", "rnnoise", "tg_owt", "ffmpeg"):
        url = data[section].get("url", "")
        if not _is_safe_https_url(url):
            errors.append(f"{section}.url must be a safe https:// URL: {url!r}")

    rnnoise_tag = data["rnnoise"].get("tag", "")
    if not isinstance(rnnoise_tag, str) or not SAFE_TAG_RE.match(rnnoise_tag):
        errors.append(f"rnnoise.tag must be a valid git tag: {rnnoise_tag!r}")

    _validate_lang_strings(data["lang_strings"], errors)

    rnnoise_model = data["rnnoise"].get("model", {})
    if not isinstance(rnnoise_model, dict):
        errors.append("rnnoise.model must be an object")
        rnnoise_sha = ""
    else:
        rnnoise_sha = rnnoise_model.get("sha256", "")
        if not _is_safe_https_url(rnnoise_model.get("url", "")):
            errors.append(f"rnnoise.model.url must be a safe https:// URL: {rnnoise_model.get('url', '')!r}")
        model_name = rnnoise_model.get("name", "")
        if not _is_clean_relative_posix_path(model_name) or "/" in model_name:
            errors.append(f"rnnoise.model.name must be a clean filename: {model_name!r}")
    hashes = {
        "rnnoise.model.sha256": rnnoise_sha,
        "lang_strings.sha256": data["lang_strings"].get("sha256", ""),
    }
    for key, val in hashes.items():
        if not isinstance(val, str) or not HEX64_RE.match(val):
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
    for rel in ("tools/fetch-tgcalls.sh", "tools/build-packages.sh"):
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


def _check_provenance(root, lock, errors):
    lang = lock["lang_strings"]
    strings_inc = root / "gtk-ui/td/strings_en.inc"
    if not strings_inc.is_file():
        errors.append("Missing gtk-ui/td/strings_en.inc")
    else:
        header = "\n".join(strings_inc.read_text(encoding="utf-8").splitlines()[:10])
        for token in (lang["repo"], lang["path"], lang["ref"], lang["commit"], lang["sha256"], lang["license"]):
            if token not in header:
                errors.append(f"gtk-ui/td/strings_en.inc header missing provenance token: {token}")

    plural_inc = root / "gtk-ui/td/plural_rules.inc"
    if not plural_inc.is_file():
        errors.append("Missing gtk-ui/td/plural_rules.inc")
    else:
        header = "\n".join(plural_inc.read_text(encoding="utf-8").splitlines()[:10])
        if not re.search(r"^// Provenance:\s*https://\S+$", header, re.M):
            errors.append("gtk-ui/td/plural_rules.inc header missing Provenance: URL")
        if not re.search(r"^//\s+ref:\s+\S+\s+\([0-9a-f]{40}\)$", header, re.M):
            errors.append("gtk-ui/td/plural_rules.inc header missing ref/40-char commit SHA")
        if not re.search(r"^//\s+sha256:\s+[0-9a-f]{64}$", header, re.M):
            errors.append("gtk-ui/td/plural_rules.inc header missing 64-char sha256")
        if not re.search(r"^//\s+license:\s+\S+", header, re.M):
            errors.append("gtk-ui/td/plural_rules.inc header missing license:")


def _check_no_tdesktop_checkout_refs(root, errors):
    for rel in REMOVED_TOOLS:
        if (root / rel).exists():
            errors.append(f"Legacy tdesktop tool still exists: {rel}")
    for rel in (*BUILD_FILES, *CONTAINERFILES, *WORKFLOWS):
        path = root / rel
        if not path.is_file():
            errors.append(f"Missing build file: {rel}")
            continue
        text = path.read_text(encoding="utf-8", errors="replace")
        match = TDESKTOP_REF_RE.search(text)
        if match:
            errors.append(f"{rel}: still references tdesktop checkout ({match.group(0)})")


def verify_repo(root=ROOT, lock=None):
    """Verifies lock schema, Containerfiles, workflows, LICENSES.md, provenance, and safety checks offline."""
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

    _check_provenance(root, lock, errors)
    _check_no_tdesktop_checkout_refs(root, errors)
    errors.extend(_check_safety_scans(root))
    return errors


def _git(cwd, *args, text=True):
    return subprocess.run(["git", "-C", str(cwd), *args], check=True, capture_output=True, text=text).stdout


def _sha256_bytes(data):
    return hashlib.sha256(data).hexdigest()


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


def verify_tgcalls(tgcalls_dir, lock=None):
    """Verifies standalone tgcalls checkout against lock file."""
    lock = load_lock() if lock is None else lock
    expected = lock["tgcalls"]["commit"]
    tgcalls_dir = Path(tgcalls_dir)
    if not tgcalls_dir.is_dir():
        raise RuntimeError(f"tgcalls directory is missing: {tgcalls_dir}")
    head = _git(tgcalls_dir, "rev-parse", "HEAD").strip()
    if head != expected:
        raise RuntimeError(f"tgcalls at {head}, expected {expected}")
    if _git(tgcalls_dir, "status", "--porcelain").strip():
        raise RuntimeError("tgcalls has local changes")
    tgcalls_subdir = tgcalls_dir / "tgcalls"
    instance_cpp = tgcalls_subdir / "Instance.cpp"
    if tgcalls_subdir.is_symlink() or instance_cpp.is_symlink() or not instance_cpp.is_file():
        raise RuntimeError("tgcalls/Instance.cpp is missing")
    license_file = tgcalls_dir / "LICENSE"
    if license_file.is_symlink() or not license_file.is_file():
        raise RuntimeError("tgcalls LICENSE is missing")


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
    if not _is_safe_https_url(url):
        raise RuntimeError(f"Unsafe git URL: {url!r}")
    subprocess.run(["git", "init", "-q", "--", str(workdir)], check=True)
    _git(workdir, "remote", "add", "origin", "--", url)
    try:
        _git(workdir, "fetch", "-q", "--depth=1", "--filter=blob:none", "origin", "--", commit)
    except subprocess.CalledProcessError:
        _git(workdir, "fetch", "-q", "--depth=1", "origin", "--", commit)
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


def resolve_tgcalls(spec):
    with tempfile.TemporaryDirectory() as tmp:
        _git_fetch_commit(spec["url"], spec["commit"], tmp)
        _git(tmp, "cat-file", "-e", "FETCH_HEAD:tgcalls/Instance.cpp")
        _git(tmp, "cat-file", "-e", "FETCH_HEAD:LICENSE")
        for line in _git(tmp, "ls-tree", "-r", "FETCH_HEAD").splitlines():
            if line.startswith("160000 commit "):
                raise RuntimeError(f"Unexpected submodule in tgcalls: {line}")
    return {"commit": spec["commit"], "url": spec["url"]}


def resolve_lang_strings(spec):
    lang_errors = []
    _validate_lang_strings(spec, lang_errors)
    if lang_errors:
        raise RuntimeError("; ".join(lang_errors))
    return {
        "commit": spec["commit"],
        "license": spec["license"],
        "path": spec["path"],
        "ref": spec["ref"],
        "repo": spec["repo"],
        "sha256": _sha256_url(spec["url"]),
        "url": spec["url"],
    }


def resolve_rnnoise(spec):
    tag, url = spec["tag"], spec["url"]
    if not _is_safe_https_url(url) or not isinstance(tag, str) or not SAFE_TAG_RE.match(tag):
        raise RuntimeError(f"Invalid rnnoise spec: tag={tag!r}, url={url!r}")
    with tempfile.TemporaryDirectory() as tmp:
        subprocess.run(
            ["git", "-c", "advice.detachedHead=false", "clone", "-q", "--depth=1", "--filter=blob:none",
             "--no-checkout", f"--branch={tag}", "--", url, tmp],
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


def resolve_tg_owt(spec):
    submodules = _collect_submodules(spec["url"], spec["commit"])
    return {"commit": spec["commit"], "submodules": dict(sorted(submodules.items())), "url": spec["url"]}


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
    tgcalls = resolve_tgcalls(current_lock["tgcalls"])
    lang_strings = resolve_lang_strings(current_lock["lang_strings"])
    rnnoise = resolve_rnnoise(current_lock["rnnoise"])
    tg_owt = resolve_tg_owt(current_lock["tg_owt"])
    ffmpeg = resolve_ffmpeg(current_lock["ffmpeg"])
    return {
        "ffmpeg": ffmpeg,
        "images": images,
        "lang_strings": lang_strings,
        "rnnoise": rnnoise,
        "tdlib": tdlib,
        "tg_owt": tg_owt,
        "tgcalls": tgcalls,
    }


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
    p_tg = sub.add_parser("verify-tgcalls", help="Verify standalone tgcalls checkout against lock file")
    p_tg.add_argument("tgcalls_dir")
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
    elif args.command == "verify-tgcalls":
        verify_tgcalls(args.tgcalls_dir)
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
