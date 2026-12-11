"""Publication guard for this public repository (see RULES.md). Standard library only.

Checks every file that a commit would contain (tracked files plus untracked files that are not ignored),
and optionally release archives given with --zip. An archive must contain exactly the package files of one project
(as listed by that project's scripts/build.py package_files()), each a regular file byte-identical to its committed
source file; any other, missing, duplicate or changed entry, any directory, symlink or special-file entry, and package
sources that differ from HEAD are findings. Entry count and declared sizes are bounded before anything is read. This does
not depend on the archive's compression. The check imports each project's build.py: run it only on a trusted checkout.

* binary files only under */media/vendor/ and only when the file's SHA-256 matches that project's dependencies.json
* one exception (owner's decisions of 2026-11-27, issue #34, and of 2026-12-03): the first-party branding graphics
  of markup-ninja/ (markup-ninja/branding-assets.json; only ui/assets/<name>.png|webp|jpg|ico and
  src/win/markup-ninja.ico) and of pdf-ninja/ (pdf-ninja/branding-assets.json; only assets/<name>.png|webp|jpg|ico),
  each with its SHA-256, a size cap of at most 1 MiB and a content signature that matches its suffix; the private
  deny-list still scans them
* one exception for a first-party OCR model (owner's decision of 2026-12-11): pdf-ninja/ocr-models/sci.traineddata,
  the science model of PDF Ninja, pinned with its SHA-256 and a size cap of at most 8 MiB in
  pdf-ninja/ocr-models.json; its content must be a Tesseract traineddata file; the private deny-list still scans it
* no file above 1 MiB unless it is such a verified vendor file or the approved OCR model
* no local absolute paths (user profiles, home directories), no e-mail addresses except example/noreply domains
* no credential-like strings (tokens, private keys)
* no legacy-analysis raw data (case files, original source or target trees)
* release archives of PDF Ninja (owner's decision of 2026-12-04): `PDF-Ninja-<version>-corresponding-source.zip` and
  `PDF-Ninja-<version>-licenses.zip` are checked by their own rules (see check_pdf_ninja_source and
  check_pdf_ninja_licenses): the folder pdf-ninja/ byte-identical to the committed files, the Qt archives matching the
  SHA-512 of their vcpkg ports, third-party files text-scanned, the few third-party binaries pinned by SHA-256 in
  pdf-ninja/upstream-binaries.json, and e-mail addresses admitted only in third-party licence and credit texts
* optional private deny-list (--denylist FILE or env JOOMEX_DENYLIST): one term per line, case-insensitive substring;
  lines starting with "re:" are regular expressions. The deny-list must live OUTSIDE the repository, because
  it names the very terms that must not be published.

Exit code 0 = clean, 1 = findings, 2 = usage error.
"""
from __future__ import annotations

import argparse, hashlib, json, os, re, subprocess, sys, zipfile
from collections import Counter
from pathlib import Path

MAX_BYTES = 1024 * 1024
TEXT_SUFFIXES = {'.md', '.txt', '.php', '.xml', '.mjs', '.js', '.css', '.html', '.py', '.json', '.svg', '.yml', '.yaml', '.ini', '.gitignore', ''}
GENERIC = [
    ('local path', re.compile(r'[A-Za-z]:[\\/]+(?:Users|Documents and Settings)[\\/]|\\Users\\[^\\\s]+\\|/Users/[A-Za-z]|/home/[a-z]|AppData[\\/]', re.I)),
    ('e-mail', re.compile(r'\b[A-Za-z0-9._%+-]+@(?![A-Za-z0-9.-]*\b(?:example(?:\.com|\.org|\.net)?|test|invalid|localhost)\b)(?!users\.noreply\.github\.com\b|anthropic\.com\b)[A-Za-z0-9-]+(?:\.[A-Za-z0-9-]+)*\.[A-Za-z]{2,}\b')),
    ('credential', re.compile(r'\b(?:gh[pousr]_[A-Za-z0-9]{20,}|AKIA[0-9A-Z]{16}|xox[baprs]-[A-Za-z0-9-]{10,})|-----BEGIN [A-Z ]*PRIVATE KEY-----')),
]
MAX_ARCHIVE_ENTRIES = 5000
MAX_ARCHIVE_ENTRY = 64 * 1024 * 1024
MAX_ARCHIVE_BYTES = 256 * 1024 * 1024
FORBIDDEN_NAMES = {'case.md', 'l2a-imports.json', 'provenance.md', 'inventory.json'}
FORBIDDEN_DIRS = {'target', 'l2a-cases', '.tools'}


def tracked_files(root: Path) -> set[str]:
    """Only files committed to the index; archive membership must not come from untracked files (N18-3)."""
    out = subprocess.run(['git', 'ls-files', '-z', '-c'], cwd=root, check=True, capture_output=True).stdout
    return {p.decode('utf-8', 'surrogateescape') for p in out.split(b'\0') if p}


def modified_files(root: Path) -> set[str]:
    """Tracked files whose working-tree content differs from HEAD (staged or not)."""
    out = subprocess.run(['git', 'diff', '--name-only', '-z', 'HEAD'], cwd=root, check=True, capture_output=True).stdout
    return {p.decode('utf-8', 'surrogateescape') for p in out.split(b'\0') if p}


def repo_files(root: Path) -> list[str]:
    out = subprocess.run(['git', 'ls-files', '-z', '-c', '-o', '--exclude-standard'], cwd=root, check=True, capture_output=True).stdout
    return sorted({p.decode('utf-8', 'surrogateescape') for p in out.split(b'\0') if p})


def vendor_hashes(root: Path) -> dict[str, str]:
    allowed = {}
    for lock in root.glob('*/dependencies.json'):
        for name, spec in json.loads(lock.read_text(encoding='utf-8')).items():
            for entry in spec.get('files', []):
                allowed[f'{lock.parent.name}/media/vendor/{name}/{entry.get("shipped_as", entry["path"])}'] = entry['sha256']
    return allowed


def load_denylist(path: str | None, root: Path) -> list[tuple[str, re.Pattern]]:
    path = path or os.environ.get('JOOMEX_DENYLIST')
    if not path:
        return []
    p = Path(path).resolve()
    if root.resolve() in p.parents:
        sys.exit('deny-list must live outside the repository')
    terms = []
    for line in p.read_text(encoding='utf-8').splitlines():
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        rx = re.compile(line[3:], re.I) if line.startswith('re:') else re.compile(re.escape(line), re.I)
        terms.append((f'deny-list #{len(terms) + 1}', rx))   # never print the term itself
    return terms


# ---------------------------------------------------------------- first-party branding graphics (issue #34)
# The one exception to "no binaries outside verified vendor files": the Markup Ninja graphics of the Windows editor.
# Scope, path pattern and file types are fixed here; the manifest only pins the files (path, SHA-256, size cap).
# Manifest -> (folder for plain file names, single approved paths).
BRANDING_SCOPES = {
    'markup-ninja/branding-assets.json': ('markup-ninja/ui/assets/', {'markup-ninja/src/win/markup-ninja.ico'}),
    'pdf-ninja/branding-assets.json': ('pdf-ninja/assets/', set()),   # owner's decision of 2026-12-03
}
BRANDING_TYPES = {'.png': 'png', '.webp': 'webp', '.jpg': 'jpeg', '.jpeg': 'jpeg', '.ico': 'ico'}
BRANDING_NAME = re.compile(r'[a-z0-9][a-z0-9-]{0,63}\.(?:png|webp|jpe?g|ico)')


def branding_path_ok(name: str, manifest: str) -> bool:
    """True only for the approved places of the manifest's scope: a listed single path, or a plain file name directly
    in the scope's folder."""
    folder, singles = BRANDING_SCOPES[manifest]
    if name in singles:
        return True
    return name.startswith(folder) and BRANDING_NAME.fullmatch(name[len(folder):]) is not None


def signature_type(data: bytes) -> str | None:
    """The picture type the content really is (by its signature), or None."""
    if data.startswith(b'\x89PNG\r\n\x1a\n'):
        return 'png'
    if len(data) >= 12 and data[:4] == b'RIFF' and data[8:12] == b'WEBP':
        return 'webp'
    if data.startswith(b'\xff\xd8\xff'):
        return 'jpeg'
    if len(data) >= 6 and data[:4] == b'\x00\x00\x01\x00' and int.from_bytes(data[4:6], 'little') > 0:
        return 'ico'
    return None


def load_branding(root: Path, findings: list[str]) -> dict[str, dict]:
    """The approved branding files of all scopes: path -> {sha256, max_bytes, manifest}. Entries outside their scope
    are findings and are not approved."""
    approved = {}
    for manifest_name in BRANDING_SCOPES:
        approved.update(load_branding_scope(root, manifest_name, findings))
    return approved


def load_branding_scope(root: Path, BRANDING_MANIFEST: str, findings: list[str]) -> dict[str, dict]:
    manifest = root / BRANDING_MANIFEST
    if not manifest.is_file():
        return {}
    try:
        entries = json.loads(manifest.read_text(encoding='utf-8'))['files']
        if not isinstance(entries, dict):
            raise ValueError('"files" is not an object')
    except (ValueError, KeyError, TypeError) as error:
        findings.append(f'{BRANDING_MANIFEST}: not readable ({error})')
        return {}
    approved = {}
    for name, entry in entries.items():
        cap = entry.get('max_bytes') if isinstance(entry, dict) else None
        if not branding_path_ok(name, BRANDING_MANIFEST):
            problem = 'path outside the approved branding scope'
        elif not isinstance(entry, dict) or not isinstance(entry.get('sha256'), str) or not re.fullmatch(r'[0-9a-f]{64}', entry['sha256']):
            problem = 'no valid sha256'
        elif not isinstance(cap, int) or isinstance(cap, bool) or not 0 < cap <= MAX_BYTES:
            problem = f'max_bytes must be a whole number from 1 to {MAX_BYTES}'
        else:
            approved[name] = dict(entry, manifest=BRANDING_MANIFEST)
            continue
        findings.append(f'{BRANDING_MANIFEST}: {name}: {problem}')
    return approved


def branding_problem(name: str, data: bytes, entry: dict) -> str:
    """Why an approved branding file is not acceptable as it is, or ''."""
    want = BRANDING_TYPES[Path(name).suffix.lower()]
    if signature_type(data) != want:
        return f'content is not a {want} file'
    if len(data) > entry['max_bytes']:
        return f'larger than its cap of {entry["max_bytes"]} bytes'
    if hashlib.sha256(data).hexdigest() != entry['sha256']:
        return f'does not match its SHA-256 in {entry["manifest"]}'
    return ''


# ---------------------------------------------------------------- first-party OCR model (owner's decision of 2026-12-11)
# The science model of PDF Ninja's profile "Science & Technology" (a fine-tuned tessdata_best model, Apache-2.0). Only
# this one path is possible; the manifest pins its SHA-256 and a size cap.
MODEL_MANIFEST = 'pdf-ninja/ocr-models.json'
MODEL_PATHS = {'pdf-ninja/ocr-models/sci.traineddata'}
MODEL_MAX_BYTES = 8 * 1024 * 1024


def load_models(root: Path, findings: list[str]) -> dict[str, dict]:
    manifest = root / MODEL_MANIFEST
    if not manifest.is_file():
        return {}
    try:
        entries = json.loads(manifest.read_text(encoding='utf-8'))['files']
        if not isinstance(entries, dict):
            raise ValueError('"files" is not an object')
    except (ValueError, KeyError, TypeError) as error:
        findings.append(f'{MODEL_MANIFEST}: not readable ({error})')
        return {}
    approved = {}
    for name, entry in entries.items():
        cap = entry.get('max_bytes') if isinstance(entry, dict) else None
        if name not in MODEL_PATHS:
            problem = 'path outside the approved OCR model scope'
        elif not isinstance(entry, dict) or not isinstance(entry.get('sha256'), str) or not re.fullmatch(r'[0-9a-f]{64}', entry['sha256']):
            problem = 'no valid sha256'
        elif not isinstance(cap, int) or isinstance(cap, bool) or not 0 < cap <= MODEL_MAX_BYTES:
            problem = f'max_bytes must be a whole number from 1 to {MODEL_MAX_BYTES}'
        else:
            approved[name] = dict(entry, manifest=MODEL_MANIFEST)
            continue
        findings.append(f'{MODEL_MANIFEST}: {name}: {problem}')
    return approved


def model_problem(data: bytes, entry: dict) -> str:
    """Why the approved model file is not acceptable as it is, or ''. A traineddata file starts with the number of
    its components (24 in Tesseract 5) and their 64-bit offsets."""
    if len(data) < 4 + 24 * 8 or int.from_bytes(data[:4], 'little') != 24:
        return 'content is not a Tesseract traineddata file'
    if len(data) > entry['max_bytes']:
        return f'larger than its cap of {entry["max_bytes"]} bytes'
    if hashlib.sha256(data).hexdigest() != entry['sha256']:
        return f'does not match its SHA-256 in {entry["manifest"]}'
    return ''


def scan_bytes(name: str, data: bytes, rules, findings: list[str]) -> None:
    text = data.decode('utf-8', 'replace')
    for label, rx in rules:
        for m in rx.finditer(text):
            line = text.count('\n', 0, m.start()) + 1
            findings.append(f'{name}:{line}: {label}')
            break


def is_binary(data: bytes) -> bool:
    return b'\0' in data[:8192]


def expected_packages(root: Path, tracked: set[str]) -> dict[str, dict[str, Path]]:
    """Per project with scripts/build.py: archive name -> tracked source file, from the build's own package_files()."""
    import importlib.util
    projects = {}
    for build in sorted(root.glob('*/scripts/build.py')):
        spec = importlib.util.spec_from_file_location(f'_build_{build.parent.parent.name}', build)
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        project = build.parent.parent
        projects[project.name] = {name: path for name, path in module.package_files(project).items()
                                  if path.resolve().relative_to(root.resolve()).as_posix() in tracked}
    return projects


def check_archive(root: Path, z: Path, tracked: set[str], rules, findings: list[str], changed: set[str] = frozenset()) -> None:
    """A release archive must contain exactly the tracked package files of one project, byte for byte (R3).

    This covers vendor files (their source files are hash-pinned in dependencies.json and checked above), rejects
    binaries and any other file that is not in the source, missing files, duplicate names and unsafe paths, and
    does not depend on how the archive was compressed (R4)."""
    label = z.name
    try:
        archive = zipfile.ZipFile(z)
    except (zipfile.BadZipFile, OSError) as error:
        findings.append(f'{label}: not a readable ZIP archive ({error})')
        return
    with archive:
        infos = archive.infolist()
        # Bounds before anything is read (N18-1): entry count and declared sizes.
        if len(infos) > MAX_ARCHIVE_ENTRIES:
            findings.append(f'{label}: {len(infos)} entries, more than {MAX_ARCHIVE_ENTRIES}')
            return
        if sum(i.file_size for i in infos) > MAX_ARCHIVE_BYTES or any(i.file_size > MAX_ARCHIVE_ENTRY for i in infos):
            findings.append(f'{label}: declared uncompressed size above the limits ({MAX_ARCHIVE_ENTRY} per entry, {MAX_ARCHIVE_BYTES} in total)')
            return
        names = [i.filename for i in infos]
        for n, count in sorted(Counter(names).items()):
            if count > 1:
                findings.append(f'{label}!{n}: duplicate entry')
        for n in names:
            if n.startswith('/') or '..' in n.split('/') or '\\' in n or ':' in n:
                findings.append(f'{label}!{n}: unsafe path')
        for info in infos:
            # The builder writes regular files only: no directory records (also not "./"), symlinks or special files (N18-1, N18-2).
            mode = info.external_attr >> 16
            if info.is_dir() or info.external_attr & 0x10:
                findings.append(f'{label}!{info.filename}: directory entry' + (f' with {info.file_size} bytes of content' if info.file_size else ''))
            elif mode & 0o170000 not in (0, 0o100000):
                findings.append(f'{label}!{info.filename}: not a regular file (mode {oct(mode)})')
        projects = expected_packages(root, tracked)
        best = max(projects, key=lambda p: len(set(names) & set(projects[p])), default=None)
        expected = projects.get(best, {})
        # Check the package roots before visiting surviving files: a deleted tracked
        # source must not disappear from both the worktree inventory and the ZIP (N19-1).
        if best:
            roots = (f'{best}/module/', f'{best}/media/')
            controls = {f'{best}/LICENSE.txt', f'{best}/THIRD-PARTY-NOTICES.md', f'{best}/scripts/build.py'}
            dirty = sorted(p for p in changed if p.startswith(roots) or p in controls)
            if dirty:
                for p in dirty:
                    findings.append(f'{label}: package source differs from HEAD: {p}; commit or restore it before checking an archive')
                return
        if not expected or len(set(names) & set(expected)) < len(expected) / 2:
            findings.append(f'{label}: does not correspond to the package files of any project')
            expected = {}
        for n in sorted(set(expected) - set(names)):
            findings.append(f'{label}!{n}: missing (expected from {best})')
        for n, path in sorted(expected.items()):
            if path.resolve().relative_to(root.resolve()).as_posix() in changed:
                findings.append(f'{label}!{n}: its source file differs from HEAD; commit or restore it before checking an archive')
        for info in infos:
            n = info.filename
            if info.is_dir() or info.external_attr & 0x10:
                continue   # already a finding above
            try:
                data = archive.read(info)
            except (zipfile.BadZipFile, OSError, RuntimeError) as error:
                findings.append(f'{label}!{n}: unreadable entry ({error})')
                continue
            if expected and n in expected and data == expected[n].read_bytes():
                continue   # identical to a tracked source file, which the repository pass above has already checked
            if expected and n not in expected:
                findings.append(f'{label}!{n}: not a package file of {best}' + (' (binary)' if is_binary(data) else ''))
            elif expected:
                findings.append(f'{label}!{n}: differs from the source file')
            if not is_binary(data):
                scan_bytes(f'{label}!{n}', data, rules, findings)


# ---------------------------------------------------------------- PDF Ninja release archives (2026-12-04)
# The corresponding-source archive and the licence archive of a PDF Ninja release are not Joomla packages: they carry
# upstream material (PDF4QT, Qt, vcpkg ports, licence texts of the linked libraries). Their own rules:
#  * structure: regular files only (empty directory records are tolerated), no duplicates, no unsafe paths, the
#    bounds of check_archive;
#  * source archive: top level exactly pdf-ninja/, pdf4qt/, qt/, vcpkg/, SOURCE.txt; pdf-ninja/ is the committed
#    pdf-ninja/ folder plus the workflow as pdf-ninja/ci/, byte for byte; qt/ holds only .tar.xz files whose SHA-512
#    is named by a port.data.cmake of the same archive, and every named archive is there; everything else is text and
#    is scanned, except the third-party binaries listed with their SHA-256 in pdf-ninja/upstream-binaries.json;
#  * licence archive: licences/ only, text only; the texts that exist in the repository are byte-identical to them.
# Third-party licence, credit and change-log texts keep the e-mail addresses of their authors: the e-mail rule is not
# applied to them. Every other rule, the private deny-list included, is.
PDF_NINJA_SOURCE_ARCHIVE = re.compile(r'PDF-Ninja-[0-9A-Za-z.+-]+-corresponding-source\.zip')
PDF_NINJA_LICENSES_ARCHIVE = re.compile(r'PDF-Ninja-[0-9A-Za-z.+-]+-licenses\.zip')
PDF_NINJA_SOURCE_TOPS = {'pdf-ninja', 'pdf4qt', 'qt', 'vcpkg', 'SOURCE.txt'}
PDF_NINJA_WORKFLOW = '.github/workflows/pdf-ninja-windows.yml'
PDF_NINJA_UPSTREAM_BINARIES = 'pdf-ninja/upstream-binaries.json'
THIRD_PARTY_TEXT = re.compile(r'(?:^|/)(?:LICEN[CS]E|COPYING|COPYRIGHT|NOTICE|AUTHORS|CHANGELOG)[^/]*$', re.I)
PDF_NINJA_LICENSE_TWINS = {'licenses/THIRD_PARTY_NOTICES.md': 'pdf-ninja/THIRD_PARTY_NOTICES.md',
                           'licenses/PDF-Ninja-LICENSE.txt': 'pdf-ninja/LICENSE'}


def without_email(rules):
    return [rule for rule in rules if rule[0] != 'e-mail']


def open_release_archive(z: Path, findings: list[str]):
    """The archive and its file entries (no directory records), or None. Structure and bounds as in check_archive."""
    label = z.name
    try:
        archive = zipfile.ZipFile(z)
    except (zipfile.BadZipFile, OSError) as error:
        findings.append(f'{label}: not a readable ZIP archive ({error})')
        return None
    infos = archive.infolist()
    if len(infos) > MAX_ARCHIVE_ENTRIES:
        findings.append(f'{label}: {len(infos)} entries, more than {MAX_ARCHIVE_ENTRIES}')
        archive.close()
        return None
    if sum(i.file_size for i in infos) > MAX_ARCHIVE_BYTES or any(i.file_size > MAX_ARCHIVE_ENTRY for i in infos):
        findings.append(f'{label}: declared uncompressed size above the limits ({MAX_ARCHIVE_ENTRY} per entry, {MAX_ARCHIVE_BYTES} in total)')
        archive.close()
        return None
    for n, count in sorted(Counter(i.filename for i in infos).items()):
        if count > 1:
            findings.append(f'{label}!{n}: duplicate entry')
    files = []
    for info in infos:
        n = info.filename
        if n.startswith('/') or '..' in n.split('/') or '\\' in n or ':' in n:
            findings.append(f'{label}!{n}: unsafe path')
        mode = info.external_attr >> 16
        if info.is_dir() or info.external_attr & 0x10:
            if info.file_size:
                findings.append(f'{label}!{n}: directory entry with {info.file_size} bytes of content')
        elif mode & 0o170000 not in (0, 0o100000):
            findings.append(f'{label}!{n}: not a regular file (mode {oct(mode)})')
        else:
            files.append(info)
    return archive, files


def sha512_of_entry(archive: zipfile.ZipFile, info: zipfile.ZipInfo) -> str:
    digest = hashlib.sha512()
    with archive.open(info) as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def read_entry(archive: zipfile.ZipFile, info: zipfile.ZipInfo, label: str, findings: list[str]) -> bytes | None:
    try:
        return archive.read(info)
    except (zipfile.BadZipFile, OSError, RuntimeError) as error:
        findings.append(f'{label}!{info.filename}: unreadable entry ({error})')
        return None


def upstream_binaries(root: Path, findings: list[str]) -> dict[str, str]:
    """Third-party binaries a PDF Ninja source archive may contain: archive path -> SHA-256."""
    manifest = root / PDF_NINJA_UPSTREAM_BINARIES
    if not manifest.is_file():
        return {}
    try:
        entries = json.loads(manifest.read_text(encoding='utf-8'))['files']
        if not isinstance(entries, dict) or not all(isinstance(v, str) and re.fullmatch(r'[0-9a-f]{64}', v) for v in entries.values()):
            raise ValueError('"files" must map paths to SHA-256 values')
        return dict(entries)
    except (ValueError, KeyError, TypeError) as error:
        findings.append(f'{PDF_NINJA_UPSTREAM_BINARIES}: not readable ({error})')
        return {}


def committed_twins(changed: set[str], twins: dict[str, str], label: str, findings: list[str]) -> bool:
    """False (with findings) when a committed source of the archive differs from HEAD: it cannot vouch for the archive."""
    dirty = sorted(set(twins.values()) & changed)
    for p in dirty:
        findings.append(f'{label}: package source differs from HEAD: {p}; commit or restore it before checking an archive')
    return not dirty


def check_pdf_ninja_source(root: Path, z: Path, tracked: set[str], changed: set[str], rules, findings: list[str]) -> None:
    label = z.name
    opened = open_release_archive(z, findings)
    if not opened:
        return
    archive, files = opened
    with archive:
        names = {i.filename for i in files}
        tops = {n.split('/')[0] for n in names}
        for top in sorted(tops - PDF_NINJA_SOURCE_TOPS):
            findings.append(f'{label}!{top}: not part of a PDF Ninja source archive')
        for top in sorted(PDF_NINJA_SOURCE_TOPS - tops):
            findings.append(f'{label}: {top} is missing')
        expected = {p: root / p for p in tracked if p.startswith('pdf-ninja/') and (root / p).is_file()}
        if PDF_NINJA_WORKFLOW in tracked:
            expected['pdf-ninja/ci/pdf-ninja-windows.yml'] = root / PDF_NINJA_WORKFLOW
        twins = {n: str(path.relative_to(root).as_posix()) for n, path in expected.items()}
        if not committed_twins(changed, twins, label, findings):
            return
        for n in sorted(p for p in expected if p not in names):
            findings.append(f'{label}!{n}: missing (committed file)')
        hashes: set[str] = set()
        pinned = upstream_binaries(root, findings)
        for info in files:
            n = info.filename
            if n.startswith('qt/'):
                continue
            data = read_entry(archive, info, label, findings)
            if data is None:
                continue
            if n.startswith('pdf-ninja/'):
                if n not in expected:
                    findings.append(f'{label}!{n}: not a committed file of pdf-ninja/')
                elif data != expected[n].read_bytes():
                    findings.append(f'{label}!{n}: differs from the committed file')
                continue
            if re.fullmatch(r'vcpkg/ports/[^/]+/port\.data\.cmake', n):
                hashes |= set(re.findall(r'[A-Za-z0-9]+_HASH "([0-9a-f]{128})"', data.decode('utf-8', 'replace')))
            if is_binary(data):
                if pinned.get(n) != hashlib.sha256(data).hexdigest():
                    findings.append(f'{label}!{n}: binary file that is not pinned in {PDF_NINJA_UPSTREAM_BINARIES}')
                continue
            scan_bytes(f'{label}!{n}', data, without_email(rules) if THIRD_PARTY_TEXT.search(n) else rules, findings)
        if not hashes:
            findings.append(f'{label}: no Qt source hash found in the vcpkg ports of the archive')
        found = set()
        for info in (i for i in files if i.filename.startswith('qt/')):
            n = info.filename
            if not re.fullmatch(r'qt/[A-Za-z0-9._-]+\.tar\.xz', n):
                findings.append(f'{label}!{n}: not a Qt source archive (.tar.xz directly in qt/)')
                continue
            digest = sha512_of_entry(archive, info)
            if digest in hashes:
                found.add(digest)
            else:
                findings.append(f'{label}!{n}: its SHA-512 is not the one named by a vcpkg port of the archive')
        for h in sorted(hashes - found):
            findings.append(f'{label}: the Qt source archive with SHA-512 {h[:16]}… is missing')


def check_pdf_ninja_licenses(root: Path, z: Path, tracked: set[str], changed: set[str], rules, findings: list[str]) -> None:
    label = z.name
    opened = open_release_archive(z, findings)
    if not opened:
        return
    archive, files = opened
    with archive:
        twins = dict(PDF_NINJA_LICENSE_TWINS)
        twins.update({f'licenses/{p[len("pdf-ninja/licenses/"):]}': p for p in tracked if p.startswith('pdf-ninja/licenses/')})
        twins = {n: p for n, p in twins.items() if p in tracked}
        if not committed_twins(changed, twins, label, findings):
            return
        names = {i.filename for i in files}
        for n in sorted(set(twins) - names):
            findings.append(f'{label}!{n}: missing (committed licence text)')
        for info in files:
            n = info.filename
            if not n.startswith('licenses/') or n.count('/') != 1:
                findings.append(f'{label}!{n}: not directly in licenses/')
            data = read_entry(archive, info, label, findings)
            if data is None:
                continue
            if is_binary(data):
                findings.append(f'{label}!{n}: binary file')
                continue
            if len(data) > MAX_BYTES:
                findings.append(f'{label}!{n}: larger than {MAX_BYTES} bytes')
            if n in twins and data != (root / twins[n]).read_bytes():
                findings.append(f'{label}!{n}: differs from the committed {twins[n]}')
            scan_bytes(f'{label}!{n}', data, without_email(rules), findings)


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--denylist')
    ap.add_argument('--zip', action='append', default=[], help='also scan a release archive')
    args = ap.parse_args()
    root = Path(subprocess.run(['git', 'rev-parse', '--show-toplevel'], check=True, capture_output=True, text=True).stdout.strip())
    rules = GENERIC + load_denylist(args.denylist, root)
    vendor = vendor_hashes(root)
    findings: list[str] = []
    branding = load_branding(root, findings)
    models = load_models(root, findings)
    files = repo_files(root)
    files = [name for name in files if (root / name).is_file()]   # tracked files deleted in the working tree are not published
    for name in files:
        parts = name.split('/')
        if parts[-1] in FORBIDDEN_NAMES or FORBIDDEN_DIRS & set(parts[:-1]):
            findings.append(f'{name}: analysis raw data or local tooling must stay local')
        data = (root / name).read_bytes()
        verified = vendor.get(name) == hashlib.sha256(data).hexdigest()
        if name in vendor and not verified:
            findings.append(f'{name}: vendor file does not match dependencies.json')
        approved = False
        if name in branding:
            problem = branding_problem(name, data, branding[name])
            if problem:
                findings.append(f'{name}: approved branding asset: {problem}')
            approved = not problem
        if name in models:
            problem = model_problem(data, models[name])
            if problem:
                findings.append(f'{name}: approved OCR model: {problem}')
            approved = not problem
        if is_binary(data) and not verified and not approved:
            findings.append(f'{name}: binary file outside verified vendor files')
        if len(data) > MAX_BYTES and not verified and not (approved and name in models):
            findings.append(f'{name}: larger than {MAX_BYTES} bytes')
        if approved and is_binary(data):     # first-party graphics and model: the private deny-list still applies
            scan_bytes(name, data, rules[len(GENERIC):], findings)
        elif not (verified and is_binary(data)):   # hash-pinned third-party binaries are not text-scanned
            scan_bytes(name, data, rules if not verified else rules[len(GENERIC):], findings)
    for name in sorted(set(branding) - set(files)):
        findings.append(f'{name}: listed in {branding[name]["manifest"]} but missing')
    for name in sorted(set(models) - set(files)):
        findings.append(f'{name}: listed in {MODEL_MANIFEST} but missing')
    if args.zip:
        # Archive membership comes from committed files only, and a package source that differs from HEAD cannot
        # vouch for an archive's identity (N18-3).
        tracked = tracked_files(root)
        changed = modified_files(root)
        for z in args.zip:
            kind = Path(z).name
            if PDF_NINJA_SOURCE_ARCHIVE.fullmatch(kind):
                check_pdf_ninja_source(root, Path(z), tracked, changed, rules, findings)
            elif PDF_NINJA_LICENSES_ARCHIVE.fullmatch(kind):
                check_pdf_ninja_licenses(root, Path(z), tracked, changed, rules, findings)
            else:
                check_archive(root, Path(z), tracked, rules, findings, changed)
    for f in findings:
        print('FAIL', f)
    print(f'checked {len(files)} files' + (f' and {len(args.zip)} archive(s)' if args.zip else '') +
          f'; deny-list terms: {len(rules) - len(GENERIC)}; findings: {len(findings)}')
    return 1 if findings else 0


if __name__ == '__main__':
    sys.exit(main())
