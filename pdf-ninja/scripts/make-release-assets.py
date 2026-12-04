"""Assemble the files of a PDF Ninja GitHub release from the artifacts of one green CI run. Standard library only.

    python scripts/make-release-assets.py --version 1.0.0 --exe <PDF-Ninja.exe> --source <corresponding-source.zip>
        --reports <folder of the reports artifact: build-manifest.json, SHA256SUMS.txt, licenses/> --out <folder>

Checks that the EXE is the one the build manifest and the CI checksum file name, and that the manifest has the version.
Writes into <folder>:
  PDF-Ninja.exe, PDF-Ninja-<version>-corresponding-source.zip   copies
  PDF-Ninja-<version>-licenses.zip   the licence texts of the reports artifact as licenses/<name> (fixed time stamps)
  build-manifest.json                copy
  SHA256SUMS.txt                     the SHA-256 of the four files above
The release is then checked with scripts/check_publication.py --zip on the two archives (RULES.md).
"""
from __future__ import annotations

import argparse, hashlib, json, shutil, sys, zipfile
from pathlib import Path


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open('rb') as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b''):
            digest.update(chunk)
    return digest.hexdigest()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument('--version', required=True)
    ap.add_argument('--exe', required=True, type=Path)
    ap.add_argument('--source', required=True, type=Path)
    ap.add_argument('--reports', required=True, type=Path)
    ap.add_argument('--out', required=True, type=Path)
    args = ap.parse_args()

    source_name = f'PDF-Ninja-{args.version}-corresponding-source.zip'
    if args.source.name != source_name:
        sys.exit(f'the source archive must be named {source_name}, not {args.source.name}')
    manifest_path = args.reports / 'build-manifest.json'
    manifest = json.loads(manifest_path.read_text(encoding='utf-8-sig'))
    exe_hash = sha256(args.exe)
    if manifest.get('version') != args.version:
        sys.exit(f'build manifest has version {manifest.get("version")}, expected {args.version}')
    if manifest['exe']['sha256'] != exe_hash:
        sys.exit('the EXE does not match the SHA-256 in build-manifest.json')
    listed = {line.split()[1]: line.split()[0] for line in (args.reports / 'SHA256SUMS.txt').read_text(encoding='ascii').splitlines() if line.strip()}
    if listed.get('PDF-Ninja.exe') != exe_hash:
        sys.exit('the EXE does not match the SHA-256 in the CI SHA256SUMS.txt')
    if manifest.get('checks', {}).get('failures'):
        sys.exit(f'the build manifest lists failures: {manifest["checks"]["failures"]}')
    if source_name in listed and listed[source_name] != sha256(args.source):
        sys.exit('the source archive does not match the SHA-256 in the CI SHA256SUMS.txt')

    licenses = sorted(p for p in (args.reports / 'licenses').iterdir() if p.is_file())
    if not licenses:
        sys.exit('no licence texts found in the reports artifact')
    args.out.mkdir(parents=True, exist_ok=True)
    licenses_name = f'PDF-Ninja-{args.version}-licenses.zip'
    with zipfile.ZipFile(args.out / licenses_name, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for path in licenses:
            info = zipfile.ZipInfo(f'licenses/{path.name}', date_time=(1980, 1, 1, 0, 0, 0))
            info.compress_type = zipfile.ZIP_DEFLATED
            info.external_attr = 0o100644 << 16
            z.writestr(info, path.read_bytes())
    shutil.copyfile(args.exe, args.out / 'PDF-Ninja.exe')
    shutil.copyfile(args.source, args.out / source_name)
    shutil.copyfile(manifest_path, args.out / 'build-manifest.json')
    names = ['PDF-Ninja.exe', source_name, licenses_name, 'build-manifest.json']
    lines = [f'{sha256(args.out / n)}  {n}' for n in names]
    (args.out / 'SHA256SUMS.txt').write_text('\n'.join(lines) + '\n', encoding='ascii')
    print('\n'.join(lines))
    return 0


if __name__ == '__main__':
    sys.exit(main())
