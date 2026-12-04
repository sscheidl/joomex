"""Tests of the publication check's one exception for first-party graphics (issue #34). Standard library only.

Run from the repository root: python -m unittest scripts/test_check_publication.py
The end-to-end cases build a disposable Git repository in a temporary folder and run the real script there.
"""
from __future__ import annotations

import hashlib, importlib.util, json, subprocess, sys, tempfile, unittest, zipfile
from pathlib import Path

SCRIPT = Path(__file__).resolve().parent / 'check_publication.py'
spec = importlib.util.spec_from_file_location('check_publication', SCRIPT)
cp = importlib.util.module_from_spec(spec)
spec.loader.exec_module(cp)

PNG = b'\x89PNG\r\n\x1a\n' + b'\x00\x00\x00\rIHDR' + bytes(40)
WEBP = b'RIFF' + (40).to_bytes(4, 'little') + b'WEBPVP8 ' + bytes(32)
JPEG = b'\xff\xd8\xff\xe0' + bytes(40)
ICO = b'\x00\x00\x01\x00\x01\x00' + bytes(40)
EXE = b'MZ\x90\x00' + bytes(60)
sha = lambda data: hashlib.sha256(data).hexdigest()
MARKUP_MANIFEST = 'markup-ninja/branding-assets.json'
PDF_MANIFEST = 'pdf-ninja/branding-assets.json'


class Units(unittest.TestCase):
    def test_paths(self):
        ok = ['markup-ninja/ui/assets/ninja-hero.webp', 'markup-ninja/ui/assets/a-1.png',
              'markup-ninja/ui/assets/x.jpg', 'markup-ninja/src/win/markup-ninja.ico']
        bad = ['markup-ninja/ui/assets/sub/x.png', 'markup-ninja/ui/assets/../x.png',
               'markup-ninja/ui/assets/Hero.png', 'markup-ninja/ui/assets/x.svg',
               'markup-ninja/ui/assets/x.exe', 'markup-ninja/ui/x.png', 'markup-ninja/src/win/other.ico',
               'html-school-editor/assets/x.png', 'pdf-book/ui/assets/x.png', 'markup-ninja/ui/assets/.png',
               'markup-ninja/ui/assets/x.png.exe', '/markup-ninja/ui/assets/x.png']
        for name in ok:
            self.assertTrue(cp.branding_path_ok(name, MARKUP_MANIFEST), name)
        for name in bad:
            self.assertFalse(cp.branding_path_ok(name, MARKUP_MANIFEST), name)

    def test_signatures(self):
        self.assertEqual(cp.signature_type(PNG), 'png')
        self.assertEqual(cp.signature_type(WEBP), 'webp')
        self.assertEqual(cp.signature_type(JPEG), 'jpeg')
        self.assertEqual(cp.signature_type(ICO), 'ico')
        self.assertIsNone(cp.signature_type(EXE))
        self.assertIsNone(cp.signature_type(b'\x00\x00\x01\x00\x00\x00'))   # an icon directory without images
        self.assertIsNone(cp.signature_type(b'RIFF\x00\x00\x00\x00WAVE'))

    def test_problems(self):
        entry = {'sha256': sha(PNG), 'max_bytes': 1000, 'manifest': MARKUP_MANIFEST}
        self.assertEqual(cp.branding_problem('markup-ninja/ui/assets/a.png', PNG, entry), '')
        self.assertIn('not a png', cp.branding_problem('markup-ninja/ui/assets/a.png', EXE, {'sha256': sha(EXE), 'max_bytes': 1000}))
        self.assertIn('not a png', cp.branding_problem('markup-ninja/ui/assets/a.png', WEBP, {'sha256': sha(WEBP), 'max_bytes': 1000}))
        self.assertIn('SHA-256', cp.branding_problem('markup-ninja/ui/assets/a.png', PNG + b'x', entry))
        self.assertIn('cap', cp.branding_problem('markup-ninja/ui/assets/a.png', PNG, {'sha256': sha(PNG), 'max_bytes': 10}))


class EndToEnd(unittest.TestCase):
    """The real script in a disposable repository."""

    def run_check(self, files: dict[str, bytes], manifest: dict | None, manifest_path: str = MARKUP_MANIFEST) -> tuple[int, str]:
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            subprocess.run(['git', 'init', '-q'], cwd=root, check=True)
            for name, data in files.items():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_bytes(data)
            if manifest is not None:
                path = root / manifest_path
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(json.dumps({'files': manifest}), encoding='utf-8')
            r = subprocess.run([sys.executable, str(SCRIPT)], cwd=root, capture_output=True, text=True)
            return r.returncode, r.stdout

    def test_approved_assets_pass(self):
        files = {'markup-ninja/ui/assets/ninja-hero.webp': WEBP, 'markup-ninja/src/win/markup-ninja.ico': ICO,
                 'markup-ninja/ui/assets/logo.png': PNG, 'markup-ninja/ui/assets/photo.jpg': JPEG}
        manifest = {n: {'sha256': sha(d), 'max_bytes': 1000} for n, d in files.items()}
        code, out = self.run_check(files, manifest)
        self.assertEqual(code, 0, out)
        self.assertIn('findings: 0', out)

    def test_without_manifest_every_binary_is_refused(self):
        code, out = self.run_check({'markup-ninja/ui/assets/logo.png': PNG}, None)
        self.assertEqual(code, 1)
        self.assertIn('binary file outside verified vendor files', out)

    def test_negative_cases(self):
        cases = {
            'modified': ({'markup-ninja/ui/assets/a.png': PNG + b'x'}, {'markup-ninja/ui/assets/a.png': {'sha256': sha(PNG), 'max_bytes': 1000}}, 'SHA-256'),
            'renamed exe': ({'markup-ninja/ui/assets/a.png': EXE}, {'markup-ninja/ui/assets/a.png': {'sha256': sha(EXE), 'max_bytes': 1000}}, 'not a png'),
            'unlisted': ({'markup-ninja/ui/assets/b.png': PNG}, {}, 'binary file outside verified vendor files'),
            'other project': ({'pdf-book/ui/assets/a.png': PNG}, {'pdf-book/ui/assets/a.png': {'sha256': sha(PNG), 'max_bytes': 1000}}, 'outside the approved branding scope'),
            'nested': ({'markup-ninja/ui/assets/sub/a.png': PNG}, {'markup-ninja/ui/assets/sub/a.png': {'sha256': sha(PNG), 'max_bytes': 1000}}, 'outside the approved branding scope'),
            'dot dot': ({}, {'markup-ninja/ui/assets/../../x.png': {'sha256': sha(PNG), 'max_bytes': 1000}}, 'outside the approved branding scope'),
            'cap above 1 MiB': ({'markup-ninja/ui/assets/a.png': PNG}, {'markup-ninja/ui/assets/a.png': {'sha256': sha(PNG), 'max_bytes': 2 * 1024 * 1024}}, 'max_bytes'),
            'too large': ({'markup-ninja/ui/assets/a.png': PNG}, {'markup-ninja/ui/assets/a.png': {'sha256': sha(PNG), 'max_bytes': 8}}, 'cap'),
            'no hash': ({'markup-ninja/ui/assets/a.png': PNG}, {'markup-ninja/ui/assets/a.png': {'max_bytes': 1000}}, 'no valid sha256'),
            'missing': ({}, {'markup-ninja/ui/assets/a.png': {'sha256': sha(PNG), 'max_bytes': 1000}}, 'but missing'),
            'exe next to the icon': ({'markup-ninja/src/win/markup-ninja.exe': EXE}, {}, 'binary file outside verified vendor files'),
        }
        for label, (files, manifest, expected) in cases.items():
            with self.subTest(label):
                code, out = self.run_check(files, manifest)
                self.assertEqual(code, 1, out)
                self.assertIn(expected, out)

    def test_pdf_assets_pass(self):
        files = {'pdf-ninja/assets/logo.png': PNG, 'pdf-ninja/assets/pdf-ninja.ico': ICO}
        manifest = {n: {'sha256': sha(d), 'max_bytes': 1000} for n, d in files.items()}
        code, out = self.run_check(files, manifest, PDF_MANIFEST)
        self.assertEqual(code, 0, out)

    def test_pdf_scope_rejects_bad_paths_and_cross_scope(self):
        for path, scope in [('pdf-ninja/assets/sub/a.png', PDF_MANIFEST),
                            ('pdf-ninja/assets/a.exe', PDF_MANIFEST),
                            ('pdf-ninja/assets/a.png', MARKUP_MANIFEST),
                            ('markup-ninja/ui/assets/a.png', PDF_MANIFEST)]:
            with self.subTest(path=path, scope=scope):
                code, out = self.run_check({path: PNG}, {path: {'sha256': sha(PNG), 'max_bytes': 1000}}, scope)
                self.assertEqual(code, 1, out)
                self.assertIn('outside the approved branding scope', out)

    def test_pdf_tampered_and_unlisted_assets_fail(self):
        path = 'pdf-ninja/assets/a.png'
        for manifest, expected in [({path: {'sha256': sha(PNG), 'max_bytes': 1000}}, 'SHA-256'),
                                   ({}, 'binary file outside verified vendor files')]:
            with self.subTest(expected=expected):
                code, out = self.run_check({path: PNG + b'x'}, manifest, PDF_MANIFEST)
                self.assertEqual(code, 1, out)
                self.assertIn(expected, out)

    def test_text_checks_still_apply(self):
        # an SVG in the asset folder stays a text file with every text check, e.g. no local paths
        local = ('C' + ':/' + 'Users/someone/x').encode()   # built here, so this file holds no local path itself
        code, out = self.run_check({'markup-ninja/ui/assets/logo.svg': b'<svg><!-- ' + local + b' --></svg>'}, {})
        self.assertEqual(code, 1, out)
        self.assertIn('local path', out)


class PdfNinjaArchives(unittest.TestCase):
    """Release archives of PDF Ninja (2026-12-04): a disposable repository with a commit, archives built next to it."""

    MAIL = ('someone' + '@' + 'upstream-lib.de').encode()   # built here, so this file holds no address itself
    FONT = b'\x00\x01\x00\x00' + bytes(60)
    FONT_PATH = 'pdf4qt/Pdf4QtLibCore/liberation-fonts-ttf/Font.ttf'
    QT = b'\xfd7zXZ\x00' + bytes(50)

    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name) / 'repo'
        self.root.mkdir()
        self.out = Path(self.tmp.name) / 'out'
        self.out.mkdir()
        self.repo_files = {
            'pdf-ninja/README.md': b'# PDF Ninja\n',
            'pdf-ninja/LICENSE': b'MIT\n',
            'pdf-ninja/THIRD_PARTY_NOTICES.md': b'notices\n',
            'pdf-ninja/licenses/LGPL-3.0.txt': b'LGPL text\n',
            'pdf-ninja/upstream-binaries.json': json.dumps({'files': {self.FONT_PATH: sha(self.FONT)}}).encode(),
            '.github/workflows/pdf-ninja-windows.yml': b'name: PDF Ninja\n',
        }
        for name, data in self.repo_files.items():
            (self.root / name).parent.mkdir(parents=True, exist_ok=True)
            (self.root / name).write_bytes(data)
        self.git('init', '-q')
        self.git('add', '-A')
        self.git('-c', 'user.name=t', '-c', 'user.email=t@example.com', 'commit', '-q', '-m', 'x')

    def tearDown(self):
        self.tmp.cleanup()

    def git(self, *args):
        subprocess.run(['git', *args], cwd=self.root, check=True, capture_output=True)

    def source_entries(self) -> dict[str, bytes]:
        h = hashlib.sha512(self.QT).hexdigest()
        entries = {n: d for n, d in self.repo_files.items() if n.startswith('pdf-ninja/')}
        entries['pdf-ninja/ci/pdf-ninja-windows.yml'] = self.repo_files['.github/workflows/pdf-ninja-windows.yml']
        entries.update({
            'pdf4qt/LICENSE': b'MIT, 2018 Someone <' + self.MAIL + b'>\n',
            'pdf4qt/Pdf4QtLibCore/src.cpp': b'int main() {}\n',
            self.FONT_PATH: self.FONT,
            'qt/qtbase-everywhere-src-6.11.3.tar.xz': self.QT,
            'vcpkg/ports/qtbase/port.data.cmake': f'qtbase_HASH "{h}"\n'.encode(),
            'SOURCE.txt': b'PDF Ninja corresponding source\n',
        })
        return entries

    def archive(self, name: str, entries: dict[str, bytes], directories: tuple[str, ...] = ()) -> Path:
        path = self.out / name
        with zipfile.ZipFile(path, 'w') as z:
            for d in directories:
                z.writestr(zipfile.ZipInfo(d), b'')
            for n, d in entries.items():
                z.writestr(n, d)
        return path

    def check(self, *archives: Path, denylist: str | None = None) -> tuple[int, str]:
        args = [sys.executable, str(SCRIPT)]
        if denylist is not None:
            deny = self.out / 'deny.txt'
            deny.write_text(denylist, encoding='utf-8')
            args += ['--denylist', str(deny)]
        for a in archives:
            args += ['--zip', str(a)]
        r = subprocess.run(args, cwd=self.root, capture_output=True, text=True)
        return r.returncode, r.stdout

    def source(self, entries=None, **kwargs) -> Path:
        return self.archive('PDF-Ninja-1.0.0-corresponding-source.zip', self.source_entries() if entries is None else entries, **kwargs)

    def test_good_source_archive_passes(self):
        code, out = self.check(self.source(directories=('pdf4qt/', 'qt/')))
        self.assertEqual(code, 0, out)

    def test_licenses_archive(self):
        entries = {'licenses/LGPL-3.0.txt': b'LGPL text\n', 'licenses/THIRD_PARTY_NOTICES.md': b'notices\n',
                   'licenses/PDF-Ninja-LICENSE.txt': b'MIT\n',
                   'licenses/vcpkg-zlib.txt': b'Copyright Someone <' + self.MAIL + b'>\n'}
        archive = self.archive('PDF-Ninja-1.0.0-licenses.zip', entries)
        code, out = self.check(archive)
        self.assertEqual(code, 0, out)
        bad = dict(entries, **{'licenses/LGPL-3.0.txt': b'changed\n', 'licenses/x.bin': b'\0\1', 'other.txt': b'x'})
        del bad['licenses/PDF-Ninja-LICENSE.txt']
        code, out = self.check(self.archive('PDF-Ninja-1.0.1-licenses.zip', bad))
        self.assertEqual(code, 1, out)
        for expected in ('differs from the committed', 'binary file', 'not directly in licenses/', 'PDF-Ninja-LICENSE.txt: missing'):
            self.assertIn(expected, out)

    def test_unexpected_content_is_found(self):
        base = self.source_entries()
        cases = {
            'unexpected top level': (dict(base, **{'extra/x.txt': b'x'}), 'not part of a PDF Ninja source archive'),
            'missing top level': ({k: v for k, v in base.items() if k != 'SOURCE.txt'}, 'SOURCE.txt is missing'),
            'changed own file': (dict(base, **{'pdf-ninja/README.md': b'changed\n'}), 'differs from the committed file'),
            'extra own file': (dict(base, **{'pdf-ninja/new.txt': b'x'}), 'not a committed file of pdf-ninja/'),
            'missing own file': ({k: v for k, v in base.items() if k != 'pdf-ninja/LICENSE'}, 'pdf-ninja/LICENSE: missing'),
            'unpinned binary': (dict(base, **{'pdf4qt/icon.png': b'\x89PNG\0'}), 'not pinned'),
            'changed pinned binary': (dict(base, **{self.FONT_PATH: self.FONT + b'x'}), 'not pinned'),
            'wrong Qt archive': (dict(base, **{'qt/qtbase-everywhere-src-6.11.3.tar.xz': self.QT + b'x'}), 'SHA-512 is not the one'),
            'Qt archive missing': ({k: v for k, v in base.items() if not k.startswith('qt/')}, 'is missing'),
            'stray file in qt': (dict(base, **{'qt/notes.txt': b'x'}), 'not a Qt source archive'),
            'e-mail in source': (dict(base, **{'pdf4qt/Pdf4QtLibCore/src.cpp': b'// ' + self.MAIL + b'\n'}), 'e-mail'),
            'local path': (dict(base, **{'vcpkg/x.txt': ('C' + ':/' + 'Users/x/y').encode()}), 'local path'),
        }
        for label, (entries, expected) in cases.items():
            with self.subTest(label):
                code, out = self.check(self.source(entries))
                self.assertEqual(code, 1, out)
                self.assertIn(expected, out)

    def test_deny_list_applies_to_third_party_text_and_licence_texts(self):
        entries = dict(self.source_entries(), **{'pdf4qt/LICENSE': b'MIT forbiddenterm\n'})
        code, out = self.check(self.source(entries), denylist='forbiddenterm\n')
        self.assertEqual(code, 1, out)
        self.assertIn('deny-list #1', out)
        self.assertNotIn('forbiddenterm', out)
        archive = self.archive('PDF-Ninja-1.0.0-licenses.zip', {'licenses/vcpkg-x.txt': b'forbiddenterm\n'})
        code, out = self.check(archive, denylist='forbiddenterm\n')
        self.assertIn('deny-list #1', out)

    def test_uncommitted_change_cannot_vouch_for_an_archive(self):
        (self.root / 'pdf-ninja/README.md').write_bytes(b'changed\n')
        code, out = self.check(self.source(dict(self.source_entries(), **{'pdf-ninja/README.md': b'changed\n'})))
        self.assertEqual(code, 1, out)
        self.assertIn('package source differs from HEAD', out)

    def test_structure(self):
        base = self.source_entries()
        archive = self.source(base, directories=('pdf4qt/',))
        with zipfile.ZipFile(archive, 'a') as z:
            z.writestr('pdf4qt/Pdf4QtLibCore/src.cpp', b'again')   # duplicate
            z.writestr('../escape.txt', b'x')
        code, out = self.check(archive)
        self.assertEqual(code, 1, out)
        self.assertIn('duplicate entry', out)
        self.assertIn('unsafe path', out)
        code, out = self.check(self.source(base, directories=('pdf4qt/', 'qt/')))   # empty directory records are tolerated
        self.assertEqual(code, 0, out)


if __name__ == '__main__':
    unittest.main()
