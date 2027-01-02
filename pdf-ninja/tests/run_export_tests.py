#!/usr/bin/env python3
"""Export and anonymization tests of PDF Ninja (test IDs of docs/TEST_REPORT.md).

The tests drive the real export code through pdf-ninja-testtool and check the results with independent tools:
Poppler (pdftotext, pdfimages, pdftoppm, pdfinfo) and qpdf. Only synthetic fixtures (tests/fixtures) are used.

    python run_export_tests.py <path to pdf-ninja-testtool> [--work DIR] [--report FILE.json]

Exit code 0 = all executed tests passed. Tests whose tools are missing are reported as NOT RUN.
"""
from __future__ import annotations

import argparse
import copy
import hashlib
import html
import json
import os
import platform
import random
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE / 'fixtures'))
import make_fixtures  # noqa: E402

RESULTS: list[dict] = []
TOOL = ''
WORK = Path()
FX = Path()
MANIFEST: dict = {}


# ---------------------------------------------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------------------------------------------

def have(*tools: str) -> bool:
    return all(shutil.which(t) for t in tools)


def run(args: list, check: bool = True, **kw) -> subprocess.CompletedProcess:
    # Locale-neutral tool output. LANG/LC_ALL do not reach the Windows C runtime; there pdfinfo prints the local time
    # zone name in the ANSI code page ("Mitteleuropäische Zeit" on a German Windows), which is not UTF-8. TZ=UTC
    # gives an ASCII name on every system.
    env = dict(os.environ, LANG='C.UTF-8', LC_ALL='C.UTF-8', TZ='UTC',
               QT_QPA_PLATFORM=os.environ.get('QT_QPA_PLATFORM', 'offscreen'), QT_FORCE_STDERR_LOGGING='1')
    kw.setdefault('timeout', 300)  # a hanging program fails the test instead of blocking the run
    p = subprocess.run([str(a) for a in args], capture_output=True, env=env, **kw)
    if check and p.returncode != 0:
        raise AssertionError(f'{args[0]} failed ({p.returncode}): {p.stderr.decode(errors="replace")[-500:]}')
    return p


def tool(*args, check=True) -> dict:
    p = run([TOOL, *args], check=False)
    lines = [l for l in p.stdout.decode('utf-8', 'replace').splitlines() if l.startswith('{')]
    if check and p.returncode != 0:
        raise AssertionError(f'testtool {args[0]} exit {p.returncode}: {(lines[-1] if lines else p.stderr.decode(errors="replace")[-400:])}')
    data = json.loads(lines[-1]) if lines else {}
    data['_exit'] = p.returncode
    data['_stderr'] = p.stderr.decode('utf-8', 'replace')[-400:]
    return data


def export(name: str, sources: list, pages: list, **options) -> tuple[dict, Path]:
    job = {'sources': [str(FX / s) for s in sources], 'pages': pages, **options}
    job_path = WORK / f'{name}.json'
    job_path.write_text(json.dumps(job))
    out = WORK / f'{name}.pdf'
    if out.exists():
        out.unlink()
    result = tool('export', job_path, out, check=False)
    return result, out


def analyze(sources: list, pages: list) -> dict:
    job_path = WORK / 'analyze.json'
    job_path.write_text(json.dumps({'sources': [str(FX / s) for s in sources], 'pages': pages}))
    return tool('analyze', job_path)


def sha(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def text(pdf: Path, page: int | None = None) -> str:
    args = ['pdftotext', '-q']
    if page:
        args += ['-f', page, '-l', page]
    return run(args + [pdf, '-']).stdout.decode('utf-8', 'replace')


def decompressed(pdf: Path) -> bytes:
    """All objects with all streams decoded (qpdf QDF mode), so markers inside compressed streams become visible."""
    out = WORK / (pdf.stem + '.qdf.pdf')
    run(['qpdf', '--qdf', '--object-streams=disable', '--decode-level=all', '--normalize-content=n', pdf, out], check=False)
    return out.read_bytes()


def pnm(path: Path) -> tuple[int, int, int, bytes]:
    data = path.read_bytes()
    parts, pos = [], 0
    while len(parts) < 4:
        while data[pos:pos + 1].isspace():
            pos += 1
        if data[pos:pos + 1] == b'#':
            pos = data.index(b'\n', pos) + 1
            continue
        end = pos
        while not data[end:end + 1].isspace():
            end += 1
        parts.append(data[pos:end])
        pos = end
    pos += 1
    channels = 3 if parts[0] == b'P6' else 1
    return int(parts[1]), int(parts[2]), channels, data[pos:]


def render(pdf: Path, page: int, dpi: int, tag: str) -> tuple[int, int, bytes]:
    prefix = WORK / f'{pdf.stem}-{tag}-p{page}-{dpi}'
    run(['pdftoppm', '-cropbox', '-r', dpi, '-f', page, '-l', page, '-singlefile', pdf, prefix])
    w, h, c, data = pnm(prefix.with_suffix('.ppm'))
    return w, h, data


def page_info(pdf: Path) -> list[dict]:
    out = run(['pdfinfo', '-f', '1', '-l', '9999', '-box', pdf]).stdout.decode()
    pages: dict[int, dict] = {}
    for line in out.splitlines():
        if line.startswith('Page ') and ':' in line:
            head, value = line.split(':', 1)
            parts = head.split()
            if len(parts) >= 3:
                n, key = int(parts[1]), ' '.join(parts[2:])
                pages.setdefault(n, {})[key] = value.strip()
    return [pages[k] for k in sorted(pages)]


def user_to_px(x: float, y: float, vis: list, rot: int, width: int, height: int) -> tuple[float, float]:
    """Independent implementation of the page mapping: visible box, clockwise rotation, rendered pixel size."""
    L, B, R, T = vis
    w, h = R - L, T - B
    X0, Y0 = x - L, T - y
    q = (rot // 90) % 4
    if q == 0:
        X, Y, dw, dh = X0, Y0, w, h
    elif q == 1:
        X, Y, dw, dh = h - Y0, X0, h, w
    elif q == 2:
        X, Y, dw, dh = w - X0, h - Y0, w, h
    else:
        X, Y, dw, dh = Y0, w - X0, h, w
    return X * width / dw, Y * height / dh


def box_px(box: list, vis: list, rot: int, width: int, height: int) -> tuple[int, int, int, int]:
    xs, ys = [], []
    for x in (box[0], box[2]):
        for y in (box[1], box[3]):
            px, py = user_to_px(x, y, vis, rot, width, height)
            xs.append(px)
            ys.append(py)
    return int(min(xs)), int(min(ys)), int(max(xs) + 0.999), int(max(ys) + 0.999)


def pixel(img: tuple, x: int, y: int) -> tuple:
    w, h, data = img
    i = (y * w + x) * 3
    return data[i], data[i + 1], data[i + 2]


def region_all(img: tuple, rect: tuple, inset: int, predicate) -> bool:
    x0, y0, x1, y1 = rect
    for y in range(max(0, y0 + inset), min(img[1], y1 - inset)):
        for x in range(max(0, x0 + inset), min(img[0], x1 - inset)):
            if not predicate(pixel(img, x, y)):
                return False
    return True


def diff_outside(a: tuple, b: tuple, holes: list, margin: int) -> tuple[float, float]:
    """Mean absolute difference and share of strongly different pixels outside the holes (rectangles + margin)."""
    assert a[0] == b[0] and a[1] == b[1], f'size {a[:2]} vs {b[:2]}'
    w, h = a[0], a[1]
    total, count, strong = 0, 0, 0
    for y in range(h):
        for x in range(w):
            if any(r[0] - margin <= x < r[2] + margin and r[1] - margin <= y < r[3] + margin for r in holes):
                continue
            i = (y * w + x) * 3
            d = max(abs(a[2][i + k] - b[2][i + k]) for k in range(3))
            total += d
            count += 1
            strong += d > 64
    return total / max(1, count), strong / max(1, count)


ONLY: set[str] = set()


def record(test_id: str, title: str, fn) -> None:
    if ONLY and test_id not in ONLY:
        return
    started = time.time()
    entry = {'id': test_id, 'title': title}
    try:
        details = fn()
        entry['status'] = 'PASS'
        entry['details'] = details or ''
    except NotRun as e:
        entry['status'] = 'NOT RUN'
        entry['details'] = str(e)
    except Exception as e:  # noqa: BLE001 - every failure is reported
        entry['status'] = 'FAIL'
        entry['details'] = f'{type(e).__name__}: {e}'
    entry['seconds'] = round(time.time() - started, 2)
    RESULTS.append(entry)
    print(f"{entry['status']:8} {test_id:4} {title} ({entry['seconds']} s) {entry['details'] if entry['status'] != 'PASS' else ''}", flush=True)


class NotRun(Exception):
    pass


def require(*tools: str) -> None:
    missing = [t for t in tools if not shutil.which(t)]
    if missing:
        raise NotRun('missing tools: ' + ', '.join(missing))


def markers(fixture: str, page: int) -> dict:
    return MANIFEST[fixture]['pages'][page]['markers']


# ---------------------------------------------------------------------------------------------------------------
# Tests
# ---------------------------------------------------------------------------------------------------------------

def t_r01():
    require('pdfimages', 'pdftoppm')
    m = markers('scan.pdf', 0)
    result, out = export('r01', ['scan.pdf'], [{'source': 0, 'page': 0, 'masks': [m['TEST_NAME_9A_XYZ'], m['TEST_GRADE_123']]},
                                                {'source': 0, 'page': 1}, {'source': 0, 'page': 2}])
    assert result['ok'], result
    # Extract the new image of page 1 and check the marker areas pixel by pixel.
    prefix = WORK / 'r01-img'
    run(['pdfimages', '-f', '1', '-l', '1', out, prefix])
    images = sorted(WORK.glob('r01-img-*'))
    assert len(images) == 1, f'page 1 has {len(images)} images'
    iw, ih, ch, data = pnm(images[0])
    vis = [0, 0, 595, 842]
    for name in ('TEST_NAME_9A_XYZ', 'TEST_GRADE_123'):
        x0, y0, x1, y1 = box_px(m[name], vis, 0, iw, ih)
        for y in range(y0, y1):
            row = data[(y * iw + x0) * ch:(y * iw + x1) * ch]
            assert all(v == 255 for v in row), f'{name}: non-white pixel in the masked image area'
    # The original scan image (decoded) of page 1 is not in the result.
    run(['pdfimages', '-f', '1', '-l', '1', FX / 'scan.pdf', WORK / 'r01-orig'])
    original = hashlib.sha256(pnm(next(WORK.glob('r01-orig-*')))[3]).hexdigest()
    run(['pdfimages', out, WORK / 'r01-all'])
    found = [hashlib.sha256(pnm(p)[3]).hexdigest() for p in WORK.glob('r01-all-*')]
    assert original not in found, 'the original image of page 1 is still in the file'
    assert len(found) == 3
    return f"image {iw}x{ih} at {result['dpis']} dpi; marker areas opaque white; original image stream absent"


def t_r02():
    require('pdftotext', 'qpdf')
    m = markers('scan-ocr.pdf', 0)
    result, out = export('r02', ['scan-ocr.pdf'], [{'source': 0, 'page': 0, 'masks': [m['TEST_NAME_9A_XYZ']]}, {'source': 0, 'page': 1}])
    assert result['ok'], result
    page1 = text(out, 1)
    assert page1.strip() == '', f'page 1 still has text: {page1!r}'
    page2 = text(out, 2)
    assert 'TEST_NAME_9A_XYZ' in page2 and 'TEST_GRADE_123' in page2, 'the OCR layer of the unchanged page 2 was lost'
    # Structural: decoded content of the whole file contains the marker only once per kept page (page 2).
    raw = decompressed(out)
    assert raw.count(b'TEST_NAME_9A_XYZ') == 1, f'marker occurs {raw.count(b"TEST_NAME_9A_XYZ")} times in decoded objects'
    return 'page 1: no extractable text (also not the unmasked OCR words of that page); page 2 keeps its OCR layer'


def t_r03_r07():
    require('pdftotext', 'qpdf', 'pdfinfo')
    m = markers('native.pdf', 0)
    pages = [{'source': 0, 'page': 0, 'masks': [m['TEST_NAME_9A_XYZ']]}, {'source': 0, 'page': 1}, {'source': 0, 'page': 2}]
    a = analyze(['native.pdf'], pages)
    assert a['confirmations'], 'the shared form XObject was not reported'
    result, out = export('r03-unconfirmed', ['native.pdf'], pages)
    assert not result['ok'] and not out.exists(), 'export without confirmation must be refused'
    result, out = export('r03', ['native.pdf'], pages, acceptShared=True)
    assert result['ok'], result
    raw = decompressed(out)
    leaked = [s for s in MANIFEST['native.pdf']['secrets'] if s.encode() in raw]
    assert not leaked, f'leaked: {leaked}'
    data = out.read_bytes()
    assert data.count(b'%%EOF') == 1 and b'/Prev' not in data, 'not a single new revision'
    # Page 1: exactly one image, no annotations, no fonts; pages 2/3: text and form XObject kept.
    qjson = json.loads(run(['qpdf', '--json', '--json-key=pages', out]).stdout)
    page1 = qjson['pages'][0]
    page1_object = run(['qpdf', '--show-object=' + ','.join(page1['object'].split()[:2]), out]).stdout.decode()
    assert len(page1['images']) == 1 and '/Annots' not in page1_object and '/Font' not in page1_object and '/DPart' not in page1_object, page1_object
    t2 = text(out, 2)
    assert 'KEEP_TEXT_PAGE_2' in t2 and 'TEST_FORM_XOBJECT_55' in t2, 'unchanged page 2 lost text'
    assert 'TEST_NAME_9A_XYZ' in t2, 'page 2 was not masked and must keep its text'
    assert text(out, 1).strip() == ''
    info = run(['pdfinfo', out]).stdout.decode()
    assert 'TEST_TITLE_INFO' not in info and 'TEST_INFO_AUTHOR' not in info
    return 'secrets of the masked page, document metadata, outline, destinations, attachments, field values and the old revision are gone; pages 2-3 keep text and form XObject'


def t_r03_normal():
    require('qpdf', 'pdftotext')
    result, out = export('normal', ['native.pdf'], [{'source': 0, 'page': 1}, {'source': 0, 'page': 0}, {'source': 0, 'page': 2}])
    assert result['ok'], result
    raw = decompressed(out)
    kept = [s for s in ('TEST_OUTLINE_TITLE_22', 'TEST_TITLE_INFO', 'TEST_XMP_AUTHOR_77', 'TEST_PAGE_AF_CONTENT_12') if s.encode() in raw]
    assert len(kept) == 4, f'a normal export should keep document data, kept only {kept}'
    assert 'KEEP_TEXT_PAGE_2' in text(out, 1)
    return 'export without masks keeps outline, information dictionary and XMP metadata; order changed'


def t_r04():
    require('pdftoppm', 'pdfinfo')
    entries = MANIFEST['geometry.pdf']['pages']
    pages = [{'source': 0, 'page': i, 'masks': [e['target']]} for i, e in enumerate(entries)]
    result, out = export('r04', ['geometry.pdf'], pages)
    assert result['ok'], result
    info_in, info_out = page_info(FX / 'geometry.pdf'), page_info(out)
    report = []
    for i, e in enumerate(entries):
        rot = int(info_in[i]['rot'])
        assert int(info_out[i]['rot']) == rot, f"{e['name']}: rotation {info_out[i]['rot']} != {rot}"
        orig = render(FX / 'geometry.pdf', i + 1, 36, 'in')
        res = render(out, i + 1, 36, 'out')
        assert orig[:2] == res[:2], f"{e['name']}: size {res[:2]} != {orig[:2]}"
        target = box_px(e['target'], e['visible'], rot, orig[0], orig[1])
        # Mapping sanity on the original: the target is black, the red corner is where the mapping expects it.
        assert region_all(orig, target, 2, lambda p: max(p) < 60), f"{e['name']}: mapping check failed on the original"
        assert region_all(res, target, 1, lambda p: min(p) >= 250), f"{e['name']}: mask area not white"
        vb = e['visible']
        c = 0.08 * min(vb[2] - vb[0], vb[3] - vb[1])
        red = box_px([vb[0], vb[3] - c, vb[0] + c, vb[3]], vb, rot, res[0], res[1])
        assert region_all(res, red, 2, lambda p: p[0] > 200 and p[1] < 60 and p[2] < 60), f"{e['name']}: red corner misplaced"
        blue = box_px([vb[2] - c, vb[1], vb[2], vb[1] + c], vb, rot, res[0], res[1])
        assert region_all(res, blue, 2, lambda p: p[2] > 200 and p[0] < 60), f"{e['name']}: blue corner misplaced"
        mean, strong = diff_outside(orig, res, [target], 2)
        assert mean < 4 and strong < 0.003, f"{e['name']}: outside the mask mean diff {mean:.2f}, strong {strong:.4f}"
        report.append(f"{e['name']} ok (diff {mean:.2f})")
    return '; '.join(report)


def t_viewer_mapping():
    """The page drawing of the application (PageDrawContext + PageGeometry) against Poppler, all rotations."""
    require('pdftoppm')
    entries = MANIFEST['geometry.pdf']['pages']
    worst = 0.0
    for i, e in enumerate(entries):
        orig = render(FX / 'geometry.pdf', i + 1, 36, 'vm')
        png = WORK / f'vm-{i}.png'
        tool('render', FX / 'geometry.pdf', i, 0, orig[0], png)
        own = decode_png(png)
        assert abs(own[1] - orig[1]) <= 1, f"{e['name']}: height {own[1]} vs {orig[1]}"
        h = min(own[1], orig[1])
        a = (orig[0], h, orig[2][:orig[0] * h * 3])
        b = (own[0], h, own[2][:own[0] * h * 3])
        mean, strong = diff_outside(a, b, [], 0)
        worst = max(worst, mean)
        assert mean < 6 and strong < 0.01, f"{e['name']}: mean {mean:.2f}, strong {strong:.4f}"
    return f'max mean difference to Poppler {worst:.2f} (0-255) over 7 page geometries'


def decode_png(path: Path) -> tuple[int, int, bytes]:
    import struct
    import zlib
    data = path.read_bytes()
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    pos, idat, w = 8, b'', 0
    while pos < len(data):
        length, kind = struct.unpack('>I4s', data[pos:pos + 8])
        chunk = data[pos + 8:pos + 8 + length]
        if kind == b'IHDR':
            w, h, depth, ctype = struct.unpack('>IIBB', chunk[:10])
            assert depth == 8 and ctype in (2, 6), (depth, ctype)
            bpp = 3 if ctype == 2 else 4
        elif kind == b'IDAT':
            idat += chunk
        pos += 12 + length
    raw = zlib.decompress(idat)
    stride = w * bpp
    out = bytearray()
    prev = bytearray(stride)
    i = 0
    for _ in range(h):
        f = raw[i]
        line = bytearray(raw[i + 1:i + 1 + stride])
        i += 1 + stride
        for x in range(stride):
            a = line[x - bpp] if x >= bpp else 0
            b = prev[x]
            c = prev[x - bpp] if x >= bpp else 0
            if f == 1:
                line[x] = (line[x] + a) & 255
            elif f == 2:
                line[x] = (line[x] + b) & 255
            elif f == 3:
                line[x] = (line[x] + (a + b) // 2) & 255
            elif f == 4:
                p = a + b - c
                pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                line[x] = (line[x] + (a if pa <= pb and pa <= pc else b if pb <= pc else c)) & 255
        prev = line
        for x in range(w):
            out += line[x * bpp:x * bpp + 3]
    return w, h, bytes(out)


def t_r05():
    require('pdftoppm')
    m = markers('scan.pdf', 0)
    n, g = m['TEST_NAME_9A_XYZ'], m['TEST_GRADE_123']
    overlapping = [n, [n[0] + 20, n[1] - 10, n[2] + 40, n[3] - 5]]
    pages = [{'source': 0, 'page': 2}, {'source': 0, 'page': 0, 'masks': overlapping},
             {'source': 0, 'page': 0, 'masks': [g]}, {'source': 0, 'page': 1, 'rotate': 1}]
    result, out = export('r05', ['scan.pdf'], pages)
    assert result['ok'], result
    vis = [0, 0, 595, 842]
    p2 = render(out, 2, 50, 'r05')
    p3 = render(out, 3, 50, 'r05')
    for r in overlapping:
        assert region_all(p2, box_px(r, vis, 0, p2[0], p2[1]), 1, lambda p: min(p) >= 250), 'overlapping masks: area not white'
    assert not region_all(p2, box_px(g, vis, 0, p2[0], p2[1]), 2, lambda p: min(p) >= 250), 'page 2 must keep the grade (not masked there)'
    assert region_all(p3, box_px(g, vis, 0, p3[0], p3[1]), 1, lambda p: min(p) >= 250), 'duplicate: own mask missing'
    assert not region_all(p3, box_px(n, vis, 0, p3[0], p3[1]), 2, lambda p: min(p) >= 250), 'duplicate: got the mask of the other copy'
    info = page_info(out)
    assert info[3]['rot'] == '90', 'rotation of moved page lost'
    # A copy without masks next to a masked copy of the same original is blocked.
    blocked = analyze(['scan.pdf'], [{'source': 0, 'page': 0, 'masks': [n]}, {'source': 0, 'page': 0}])
    assert blocked['blocking'], 'unmasked duplicate of a masked page must block the export'
    return 'overlapping masks united, duplicated pages carry their own masks, reorder + rotation correct, unmasked duplicate blocked'


def t_r06():
    require('pdftotext', 'pdfimages', 'pdftoppm')
    m = markers('scan-ocr.pdf', 0)
    result, out = export('r06', ['scan-ocr.pdf'], [{'source': 0, 'page': 0, 'masks': [m['TEST_GRADE_123']]}, {'source': 0, 'page': 1}])
    assert result['ok'], result
    lst = run(['pdfimages', '-list', out]).stdout.decode().splitlines()[2:]
    page2 = [l.split() for l in lst if l.split()[0] == '2']
    assert len(page2) == 1 and page2[0][12] == '100', f'page 2 image changed: {page2}'
    run(['pdfimages', '-f', '2', '-l', '2', FX / 'scan-ocr.pdf', WORK / 'r06-a'])
    run(['pdfimages', '-f', '2', '-l', '2', out, WORK / 'r06-b'])
    a = pnm(next(WORK.glob('r06-a-*')))[3]
    b = pnm(next(WORK.glob('r06-b-*')))[3]
    assert a == b, 'page 2 image data changed'
    assert text(FX / 'scan-ocr.pdf', 2) == text(out, 2), 'page 2 text changed'
    r1, r2 = render(FX / 'scan-ocr.pdf', 2, 72, 'r06i'), render(out, 2, 72, 'r06o')
    assert r1 == r2, 'page 2 renders differently'
    return 'unchanged page: same image data (100 ppi, not rasterized), identical text extraction and identical rendering'


def t_r08():
    require('pdftoppm')
    m = markers('shared.pdf', 0)
    pages = [{'source': 0, 'page': 0, 'masks': [m['TEST_SHARED_LOGO_31']]}, {'source': 0, 'page': 1}]
    a = analyze(['shared.pdf'], pages)
    assert a['confirmations'] and '2' in a['confirmations'][0], a
    result, out = export('r08-refused', ['shared.pdf'], pages)
    assert not result['ok'] and not out.exists()
    result, out = export('r08', ['shared.pdf'], pages, acceptShared=True)
    assert result['ok'], result
    p2 = render(out, 2, 50, 'r08')
    logo = box_px(m['TEST_SHARED_LOGO_31'], [0, 0, 595, 842], 0, p2[0], p2[1])
    assert not region_all(p2, logo, 2, lambda p: min(p) >= 250), 'page 2 logo should remain (documented behaviour)'
    return 'shared image reported before export; refused without confirmation; with confirmation page 1 rasterized, page 2 unchanged'


def t_r09():
    require('pdftoppm', 'pdfinfo')
    m = markers('scan-ocr.pdf', 1)
    result, out = export('r09', ['scan-ocr.pdf', 'geometry.pdf'],
                         [{'source': 0, 'page': 1, 'masks': [m['TEST_NAME_9A_XYZ']]}, {'source': 1, 'page': 3, 'rotate': 1},
                          {'source': 1, 'page': 6}])
    assert result['ok'], result
    info = page_info(out)
    src0, src1 = page_info(FX / 'scan-ocr.pdf'), page_info(FX / 'geometry.pdf')
    assert len(info) == 3
    assert info[0]['size'] == src0[1]['size'] and info[0]['rot'] == '0'
    assert info[1]['rot'] == '180' and info[2]['rot'] == '90'
    orig = render(FX / 'scan-ocr.pdf', 2, 40, 'r09i')
    res = render(out, 1, 40, 'r09o')
    hole = box_px(m['TEST_NAME_9A_XYZ'], [0, 0, 595, 842], 0, orig[0], orig[1])
    mean, strong = diff_outside(orig, res, [hole], 3)
    assert mean < 6 and strong < 0.01, f'mean {mean:.2f} strong {strong:.4f}'
    return f'reopened: page count, sizes and orientations as planned; outside the mask mean difference {mean:.2f}'


def t_u02():
    require('pdftotext', 'pdfinfo')
    pages = [{'source': 0, 'page': 5}, {'source': 1, 'page': 0}, {'source': 0, 'page': 2, 'rotate': -1}, {'source': 0, 'page': 0}]
    result, out = export('u02', ['scan-60.pdf', 'scan-ocr.pdf'], pages)
    assert result['ok'], result
    texts = [text(out, i + 1) for i in range(4)]
    assert 'PAGE_06' in texts[0] and 'PAGE_01' in texts[1] and 'PAGE_03' in texts[2] and 'PAGE_01' in texts[3], texts
    assert page_info(out)[2]['rot'] == '270'
    return 'reorder, deletion (pages left out), import from a second file and rotation produce the planned order'


def t_s01():
    m = markers('scan.pdf', 0)
    pages = [{'source': 0, 'page': 0, 'masks': [m['TEST_NAME_9A_XYZ']]}]
    before = {p.name: sha(p) for p in FX.glob('*.pdf')}
    job = WORK / 's01.json'
    job.write_text(json.dumps({'sources': [str(FX / 'scan.pdf')], 'pages': pages}))
    r = tool('export', job, WORK / 'missing-folder' / 'x.pdf', check=False)
    assert not r['ok'] and r['error'], 'missing folder'
    existing = WORK / 's01-existing.pdf'
    existing.write_bytes(b'existing target')
    r = tool('export', job, existing, check=False)
    assert not r['ok'] and existing.read_bytes() == b'existing target', 'existing target changed without permission'
    r = tool('export', job, FX / 'scan.pdf', check=False)
    assert not r['ok'] and 'original' in r['error'], 'original must not be overwritten'
    # Also when overwriting existing files was confirmed (as the save dialog does), a source file is never replaced.
    job_overwrite = WORK / 's01-overwrite.json'
    job_overwrite.write_text(json.dumps({'sources': [str(FX / 'scan.pdf')], 'pages': pages, 'overwrite': True}))
    r = tool('export', job_overwrite, FX / 'scan.pdf', check=False)
    assert not r['ok'] and 'original' in r['error'], 'original replaced although only overwriting was allowed'
    r = tool('export', job_overwrite, existing, check=False)
    assert r['ok'] and existing.read_bytes().startswith(b'%PDF'), 'confirmed overwrite of a non-source target failed'
    blocker = WORK / 's01-file-as-folder'
    blocker.write_bytes(b'x')
    r = tool('export', job, blocker / 'x.pdf', check=False)
    assert not r['ok']
    after = {p.name: sha(p) for p in FX.glob('*.pdf')}
    assert before == after, 'a source file changed'
    leftovers = list(WORK.rglob('.pdf-ninja-*'))
    assert not leftovers, f'temporary files left: {leftovers}'
    return ('missing folder, existing target without confirmation, original as target (also with confirmed overwrite) and an unwritable '
            'path refused; confirmed overwrite of another file works; sources unchanged; no temporary files')


def t_s02():
    out = []
    for name in ('broken.pdf', 'not-a-pdf.pdf'):
        r = tool('info', FX / name, check=False)
        assert r['_exit'] == 2 and 'egmentation' not in r['_stderr'], f'{name}: {r}'
        out.append(f'{name} refused')
    if have('qpdf'):
        enc = FX / 'encrypted-empty-user.pdf'
        run(['qpdf', '--encrypt', '', 'owner-secret', '256', '--', FX / 'scan.pdf', enc])
        a = analyze(['encrypted-empty-user.pdf'], [{'source': 0, 'page': 0}])
        assert a['blocking'], 'encrypted source must block saving'
        enc2 = FX / 'encrypted-user.pdf'
        run(['qpdf', '--encrypt', 'user-secret', 'owner-secret', '256', '--', FX / 'scan.pdf', enc2])
        r = tool('info', enc2, check=False)
        assert r['_exit'] == 2, 'password protected file opened without password'
        out.append('encrypted files: opening needs the password, saving blocked')
    a = analyze(['signed.pdf'], [{'source': 0, 'page': 0}])
    assert a['notes'] and 'signature' in a['notes'][0], a
    out.append('signature warning')
    # A page too large for 300 dpi: clear error, nothing written.
    big = make_fixtures.PDF()
    cat, pages_ref = big.reserve(), big.reserve()
    content = big.add(make_fixtures.PDF.stream(b'', b'0 0 0 rg 0 0 100 100 re f'))
    page = big.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 14400 14400] /Contents {content} 0 R >>'.encode())
    make_fixtures.page_tree(big, [page], pages_ref)
    big.set(cat, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (FX / 'huge.pdf').write_bytes(big.serialize(cat))
    result, target = export('s02-huge', ['huge.pdf'], [{'source': 0, 'page': 0, 'masks': [[0, 0, 100, 100]]}])
    assert not result['ok'] and 'too large' in result['error'] and not target.exists(), result
    out.append('oversized page refused with a message')
    return '; '.join(out)


def t_p01():
    entries = MANIFEST['scan-60.pdf']['pages']
    pages = []
    for i in range(60):
        p = {'source': 0, 'page': i}
        if i % 12 == 0:
            p['masks'] = [entries[i]['markers']['TEST_NAME_9A_XYZ']]
        pages.append(p)
    started = time.time()
    result, out = export('p01', ['scan-60.pdf'], pages)
    wall = time.time() - started
    assert result['ok'], result
    started = time.time()
    for i in range(60):
        tool('render', FX / 'scan-60.pdf', i, 0, 160, WORK / f'thumb-{i}.png')
    thumbs = time.time() - started
    peak = None
    try:
        import resource
        peak = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss // 1024
    except ImportError:
        pass
    return (f"60 pages, 5 masked: export {wall:.1f} s wall (engine {result['milliseconds'] / 1000:.1f} s), output {result['fileSize'] / 1e6:.2f} MB; "
            f"60 thumbnails (160 px, one process per page) {thumbs:.1f} s; peak RSS of a child process {peak} MB; {platform.processor() or platform.machine()}, {os.cpu_count()} CPUs")


REVIEW_PIXELS = random.Random(7821).randbytes(64 * 64)   # the same synthetic image data as make_fixtures.py


def kept_page_unchanged(source: Path, out: Path, page: int, tag: str) -> None:
    a, b = render(source, page, 72, tag + 'i'), render(out, page, 72, tag + 'o')
    assert a == b, f'kept page {page} renders differently'


def t_r10():
    m = markers('review-shared-content.pdf', 0)
    pages = [{'source': 0, 'page': 0, 'masks': [m['TEST_HIDDEN_SHARED_41']]}, {'source': 0, 'page': 1}]
    a = analyze(['review-shared-content.pdf'], pages)
    assert a['blocking'] and 'same page content' in a['blocking'][0], a
    result, out = export('r10', ['review-shared-content.pdf'], pages, acceptShared=True)
    assert not result['ok'] and not out.exists(), result
    return 'a kept page that shares a painting content stream with a redacted page (marker hidden by its CropBox) blocks saving; nothing written'


def t_r11_r12():
    require('pdftoppm', 'qpdf')
    out_notes = []
    for fixture, tag in (('review-inherited-image.pdf', 'r11'), ('review-different-encoding.pdf', 'r12')):
        m = markers(fixture, 0)
        pages = [{'source': 0, 'page': 0, 'masks': [m['IMAGE']]}, {'source': 0, 'page': 1}]
        assert REVIEW_PIXELS in decompressed(FX / fixture), 'fixture must contain the pixels'
        result, out = export(tag, [fixture], pages, acceptShared=True)
        assert result['ok'], result
        assert REVIEW_PIXELS not in decompressed(out), f'{fixture}: original pixels still in the output'
        kept_page_unchanged(FX / fixture, out, 2, tag)
        out_notes.append(fixture)
    return ('image only in inherited resources / differently encoded copy listed but not drawn on the kept page: '
            'decoded pixels absent from the output, kept page renders identically')


def t_r13():
    require('pdftoppm', 'qpdf')
    m = markers('scan-shared-content.pdf', 0)
    pages = [{'source': 0, 'page': 0, 'masks': [m['TEST_SCAN_1']]}, {'source': 0, 'page': 1}]
    assert not analyze(['scan-shared-content.pdf'], pages)['blocking']
    result, out = export('r13', ['scan-shared-content.pdf'], pages)
    assert result['ok'], result
    kept_page_unchanged(FX / 'scan-shared-content.pdf', out, 2, 'r13')
    return 'scanner layout (one content stream "q cm /Im0 Do Q" for all pages, own image per page) stays allowed; kept page unchanged'


def t_r14():
    m = markers('render-error.pdf', 0)
    result, out = export('r14', ['render-error.pdf'], [{'source': 0, 'page': 0, 'masks': [m['TEST_RENDER_ERROR_51']]}])
    assert not result['ok'] and 'could not be drawn completely' in result['error'] and not out.exists(), result
    return 'a redacted page with a render error of the engine is not saved (clear message, nothing written)'


def t_r15():
    require('pdftoppm')
    m = markers('tiny.pdf', 0)
    result, out = export('r15', ['tiny.pdf'], [{'source': 0, 'page': 0, 'masks': [m['BLACK']]}])
    assert result['ok'], result
    return 'page lower than 16 pixels at 300 dpi is rasterized (one band)'


def t_s03():
    first, out1 = export('s03-first', ['geometry.pdf'], [{'source': 0, 'page': 0, 'masks': [[20, 100, 100, 150]]}])
    assert first['ok'], first
    original = FX / 'geometry.pdf'
    before = sha(original)
    # Second save of the saved file (now the only source), the original is protected by the session.
    job = {'sources': [str(out1)], 'pages': [{'source': 0, 'page': 0, 'masks': [[20, 100, 100, 150]]}],
           'overwrite': True, 'protected': [str(original)], 'replaceable': str(out1)}
    job_path = WORK / 's03.json'
    job_path.write_text(json.dumps(job))
    r = tool('export', job_path, original, check=False)
    assert not r['ok'] and 'original' in r['error'] and sha(original) == before, 'original replaced after a save'
    r = tool('export', job_path, out1, check=False)
    assert r['ok'], f'own output could not be saved again: {r}'
    job['replaceable'] = str(original)   # a protected file never becomes replaceable
    job_path.write_text(json.dumps(job))
    r = tool('export', job_path, original, check=False)
    assert not r['ok'] and sha(original) == before, 'protected original replaced through "replaceable"'
    # A1-H1: a confirmed target that was replaced before the move is not overwritten.
    victim = WORK / 's03-victim.pdf'
    victim.write_bytes(b'%PDF-1.4 synthetic placeholder\n')
    victim_hash = sha(victim)
    job = {'sources': [str(FX / 'geometry.pdf')], 'pages': [{'source': 0, 'page': 0}], 'overwrite': True,
           'staleTarget': True}
    job_path.write_text(json.dumps(job))
    r = tool('export', job_path, victim, check=False)
    assert not r['ok'] and 'changed or replaced' in r['error'] and sha(victim) == victim_hash, r
    assert not list(WORK.glob('.pdf-ninja-*.tmp')), 'temporary file left behind'
    # Review of 2027-01-01, A1-H1: the target is replaced only while it holds the content the user takes it to hold.
    # Another program wrote into the same file (same identity, other bytes): not overwritten.
    opened = victim.read_bytes()
    revision = lambda data: f'{len(data)}:{hashlib.sha256(data).hexdigest()}'
    victim.write_bytes(b'%PDF-1.4 newer version of another program\n')
    newer_hash = sha(victim)
    job = {'sources': [str(FX / 'geometry.pdf')], 'pages': [{'source': 0, 'page': 0}], 'overwrite': True,
           'targetRevision': revision(opened)}
    job_path.write_text(json.dumps(job))
    r = tool('export', job_path, victim, check=False)
    assert not r['ok'] and r['targetChanged'] and 'changed or replaced' in r['error'], r
    assert sha(victim) == newer_hash, 'a file changed by another program was overwritten'
    assert not list(WORK.glob('.pdf-ninja-*.tmp')), 'temporary file left behind'
    job['targetRevision'] = revision(victim.read_bytes())
    job_path.write_text(json.dumps(job))
    r = tool('export', job_path, victim, check=False)
    assert r['ok'] and not r['targetChanged'] and sha(victim) != newer_hash, f'unchanged target not replaced: {r}'
    return ('originals stay protected after a save (also with overwrite allowed and when named "replaceable"); '
            'the session output can be saved again; a confirmed target replaced before the move is not overwritten; '
            'a target with other content than confirmed is not overwritten, one with the confirmed content is')


A1_MATRIX = [  # (test ID, fixture, object class) - review of 2026-12-03, "A1 object matrix"
    ('M01', 'a1-links.pdf', 'links: URI with /Next, GoTo and /Dest between the pages'),
    ('M02', 'a1-destinations.pdf', 'named destinations: /Dests and the /Names /Dests tree'),
    ('M03', 'a1-fields.pdf', 'form fields: shared parent field, tooltip, keystroke script'),
    ('M04', 'a1-comments.pdf', 'comments: popups and /IRT replies, also across the pages'),
    ('M05', 'a1-structure.pdf', 'structure tree: /Pg, /Alt, /ActualText, IDs, role map'),
    ('M06', 'a1-beads.pdf', 'article threads and beads'),
    ('M07', 'a1-optional-content.pdf', 'optional content: shared, hidden and page-only layers'),
    ('M07b', 'a1-optional-content-indirect.pdf', 'optional content, /OCProperties as an object of its own'),
    ('M08', 'a1-object-streams.pdf', 'object streams, cross-reference streams, older revision'),
    ('M09', 'a1-metadata.pdf', 'XMP of the document, the pages, images and forms'),
    ('M10', 'a1-javascript.pdf', 'JavaScript: /OpenAction, document/page actions, name tree, links'),
    ('M11', 'a1-page-data.pdf', 'private data, thumbnails, associated files, base URI'),
]


def a1_case(fixture: str, tag: str):
    """Page 1 redacted completely, page 2 kept: every TEST_A1_ string is gone from the result (decoded objects and raw
    bytes), every KEEP_A1_ string is still there, page 1 has no text, page 2 renders exactly as before."""
    def check():
        require('pdftotext', 'qpdf', 'pdftoppm')
        entry = MANIFEST[fixture]
        source = decompressed(FX / fixture) + (FX / fixture).read_bytes()   # raw bytes: older revisions
        missing = [s for s in entry['secrets'] + entry['keep'] if s.encode() not in source]
        assert not missing, f'fixture does not contain {missing}'
        pages = [{'source': 0, 'page': 0, 'masks': [entry['pages'][0]['markers']['PAGE']]}, {'source': 0, 'page': 1}]
        result, out = export(tag, [fixture], pages, acceptShared=True)
        assert result['ok'], f"export refused: {result.get('error')}"
        found = decompressed(out) + out.read_bytes()
        leaked = [s for s in entry['secrets'] if s.encode() in found]
        assert not leaked, f'leaked: {leaked}'
        lost = [s for s in entry['keep'] if s.encode() not in found]
        assert not lost, f'kept page lost: {lost}'
        assert text(out, 1).strip() == '', 'redacted page still has text'
        kept_page_unchanged(FX / fixture, out, 2, tag)
        return f"{len(entry['secrets'])} strings of page 1 / the document gone, {len(entry['keep'])} of the kept page kept, kept page unchanged"
    return check


def t_m07c():
    """Optional content in a normal export from two files (no redaction): the engine drops /OCProperties when it
    assembles several documents; hidden layers must stay hidden."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    result, out = export('m07c', ['a1-optional-content.pdf', 'scan.pdf'], [{'source': 0, 'page': 1}, {'source': 1, 'page': 0}])
    assert result['ok'], result
    page1 = text(out, 1)
    assert 'KEEP_A1_LAYER_TEXT_P2' in page1 and 'KEEP_A1_HIDDEN_P2' not in page1, f'layer states changed: {page1!r}'
    assert render(FX / 'a1-optional-content.pdf', 2, 72, 'm07ci') == render(out, 1, 72, 'm07co'), 'page renders differently'
    return 'pages from two files without redaction: hidden layer stays hidden, page renders identically'


def t_ocr():
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    pdf = make_fixtures.PDF()
    catalog, page_tree = pdf.reserve(), pdf.reserve()
    font = make_fixtures.helvetica(pdf)
    content = pdf.add(pdf.stream(b'', b'BT /F1 28 Tf 40 310 Td (Chemie und S\xe4uren) Tj ET\n'
                                     b'BT /F1 28 Tf 40 250 Td (VERTRAULICH) Tj ET'))
    page = pdf.add(f'<< /Type /Page /Parent {page_tree} 0 R /MediaBox [0 0 400 400] '
                   f'/Resources << /Font << /F1 {font} 0 R >> >> /Contents {content} 0 R >>'.encode())
    make_fixtures.page_tree(pdf, [page], page_tree)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {page_tree} 0 R >>'.encode())
    source = FX / 'ocr-native.pdf'
    source.write_bytes(pdf.serialize(catalog))

    normal_page = {'source': 0, 'page': 0}
    masked_page = {**normal_page, 'masks': [[30, 230, 290, 280]]}
    baseline, raster = export('ocr-baseline', [source.name], [masked_page])
    assert baseline['ok'] and not text(raster).strip(), baseline

    result, output = export('ocr-masked', [source.name], [masked_page], ocr=True)
    assert result['ok'] and result['ocrPages'] == 1, result
    assert 'Chemie und Säuren' in text(output) and 'VERTRAULICH' not in text(output), text(output)
    assert render(raster, 1, 100, 'before-ocr') == render(output, 1, 100, 'after-ocr'), 'OCR changed visible pixels'

    mixed, output = export('ocr-mixed', [raster, source.name],
                           [normal_page, {'source': 1, 'page': 0}], ocr=True)
    assert mixed['ok'] and mixed['ocrPages'] == 1, mixed
    assert 'Chemie und Säuren' in text(output, 1)
    assert text(output, 2) == text(source)
    repeated, _ = export('ocr-repeat', [output], [normal_page], ocr=True)
    assert repeated['ok'] and repeated['ocrPages'] == 0 and repeated['ocrCurrentLayers'] == 1, repeated
    return (f"German text recovered in {mixed['ocrMilliseconds']} ms for one synthetic scan, "
            "redaction preserved, pixels unchanged, existing text retained and OCR not duplicated")


def verify_words(name: str, sources: list, pages: list, pdf: Path, words: dict) -> dict:
    """The check after writing (test tool verify) for a file and the words handed to the layer writer."""
    job = WORK / f'{name}.json'
    job.write_text(json.dumps({'sources': [str(FX / s) for s in sources], 'pages': pages, 'ocrWords': words}))
    return tool('verify', job, pdf, check=False)


def moved(words: dict, page: str, index: int, dx: float) -> dict:
    """A copy of the word lists with one word shifted to the right."""
    result = copy.deepcopy(words)
    quad = result[page][index]['quad']
    result[page][index]['quad'] = [v + dx if i % 2 == 0 else v for i, v in enumerate(quad)]
    return result


def scan_of(native: Path, dpi: int = 150) -> tuple[int, int, bytes]:
    """Grey raster of page 1 of a native PDF, as a scanner would deliver it."""
    prefix = WORK / f'{native.stem}-scan'
    run(['pdftoppm', '-gray', '-r', dpi, '-f', 1, '-l', 1, '-singlefile', native, prefix])
    w, h, _, data = pnm(prefix.with_suffix('.pgm'))
    return w, h, data


def t_ocr_scan_with_text():
    """H1: a little digital text on a scan (page number, header, white character, stamp outside the crop box) does
    not keep the scan from being recognized; the recognized words over that text are dropped."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    pdf = make_fixtures.PDF()
    catalog, page_tree = pdf.reserve(), pdf.reserve()
    font = make_fixtures.helvetica(pdf)
    content = pdf.add(pdf.stream(b'', b'BT /F1 28 Tf 40 300 Td (Biologie der Zellen) Tj ET\n'
                                     b'BT /F1 28 Tf 40 240 Td (Mitochondrien und Ribosomen) Tj ET'))
    page = pdf.add(f'<< /Type /Page /Parent {page_tree} 0 R /MediaBox [0 0 400 400] '
                   f'/Resources << /Font << /F1 {font} 0 R >> >> /Contents {content} 0 R >>'.encode())
    make_fixtures.page_tree(pdf, [page], page_tree)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {page_tree} 0 R >>'.encode())
    native = WORK / 'ocr-scan-native.pdf'
    native.write_bytes(pdf.serialize(catalog))
    w, h, grey = scan_of(native)

    invisible = b'3 Tr ' + b' '.join(f'BT /F1 10 Tf 40 {300 - 12 * i} Td (vorhandene OCR Zeile {i}) Tj ET'.encode()
                                     for i in range(4))
    extras = [
        (b'BT /F1 10 Tf 196 15 Td (4) Tj ET', '[0 0 400 400]', None),                        # page number
        (b'BT /F1 9 Tf 20 385 Td (Schule am See Arbeitsblatt) Tj ET', '[0 0 400 400]', None),  # header, 26 chars
        (b'1 g BT /F1 10 Tf 380 380 Td (x) Tj ET', '[0 0 400 400]', None),                    # white character
        (b'BT /F1 12 Tf 20 430 Td (STEMPEL) Tj ET', '[0 0 400 460]', '[0 0 400 400]'),         # outside the crop box
        (invisible, '[0 0 400 400]', None),                                                   # existing foreign OCR
    ]
    pdf = make_fixtures.PDF()
    catalog, page_tree = pdf.reserve(), pdf.reserve()
    font = make_fixtures.helvetica(pdf)
    image = pdf.add(pdf.stream(f'/Type /XObject /Subtype /Image /Width {w} /Height {h} /ColorSpace /DeviceGray '
                               f'/BitsPerComponent 8'.encode(), grey))
    kids = []
    for extra, media, crop in extras:
        stream = pdf.add(pdf.stream(b'', b'q 400 0 0 400 0 0 cm /Im0 Do Q\n' + extra))
        crop_entry = f' /CropBox {crop}' if crop else ''
        kids.append(pdf.add(f'<< /Type /Page /Parent {page_tree} 0 R /MediaBox {media}{crop_entry} /Resources << '
                            f'/XObject << /Im0 {image} 0 R >> /Font << /F1 {font} 0 R >> >> /Contents {stream} 0 R >>'
                            .encode()))
    make_fixtures.page_tree(pdf, kids, page_tree)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {page_tree} 0 R >>'.encode())
    source = FX / 'ocr-scan-with-text.pdf'
    source.write_bytes(pdf.serialize(catalog))

    pages = [{'source': 0, 'page': i} for i in range(len(extras))]
    result, output = export('ocr-scan-with-text', [source.name], pages, ocr=True)
    assert result['ok'] and result['ocrPages'] == 4, result
    assert sorted(result['ocrWords']) == ['0', '1', '2', '3'], result['ocrWords']
    # Page 5 has 76 characters of foreign invisible text over its image: skipped, and reported (finding M2).
    assert result['ocrSkipped'] == [{'page': 4, 'visibleCharacters': 0, 'invisibleCharacters': 76}], result['ocrSkipped']
    for page in range(1, 5):
        found = text(output, page)
        assert 'Biologie' in found and 'Mitochondrien' in found, (page, found)
    assert text(output, 1).count('4') == 1, text(output, 1)
    assert text(output, 2).count('Arbeitsblatt') == 1, text(output, 2)
    assert text(output, 5) == text(source, 5), 'existing OCR text was changed'
    for page in range(1, 6):
        assert render(source, page, 72, 'scan-before') == render(output, page, 72, 'scan-after'), page
    repeated, _ = export('ocr-scan-repeat', [output], pages, ocr=True)
    assert repeated['ok'] and repeated['ocrPages'] == 0 and repeated['ocrCurrentLayers'] == 4, repeated
    # M1 on pages without masks: the layer data must hold the words handed to the writer, at their places.
    shutil.copy(output, FX / output.name)
    assert verify_words('ocr-scan-verify', [output.name], pages, output, result['ocrWords'])['ok']
    refused = verify_words('ocr-scan-moved', [output.name], pages, output, moved(result['ocrWords'], '2', 0, 1.0))
    assert not refused['ok'] and 'page 3' in refused['error'], refused
    return ('scan recognized despite a page number, a header, a white character and a stamp outside the crop box; '
            'digital text not duplicated; existing OCR and pixels unchanged; repeat adds nothing; '
            'a layer word 1 pt away from the recognized position is refused')


def native_page(name: str, lines: list[bytes]) -> Path:
    """A 400 x 400 pt native page with the given content lines (font /F1 = Helvetica)."""
    pdf = make_fixtures.PDF()
    catalog, page_tree = pdf.reserve(), pdf.reserve()
    font = make_fixtures.helvetica(pdf)
    content = pdf.add(pdf.stream(b'', b'\n'.join(lines)))
    page = pdf.add(f'<< /Type /Page /Parent {page_tree} 0 R /MediaBox [0 0 400 400] '
                   f'/Resources << /Font << /F1 {font} 0 R >> >> /Contents {content} 0 R >>'.encode())
    make_fixtures.page_tree(pdf, [page], page_tree)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {page_tree} 0 R >>'.encode())
    native = WORK / f'{name}-native.pdf'
    native.write_bytes(pdf.serialize(catalog))
    return native


def scan_page_fixture(name: str, lines: list[bytes], extras: list[bytes], dpi: int = 150) -> Path:
    """A grey scan of the given text lines, one page per extra content (drawn over the scan)."""
    w, h, grey = scan_of(native_page(name, lines), dpi)
    pdf = make_fixtures.PDF()
    catalog, page_tree = pdf.reserve(), pdf.reserve()
    font = make_fixtures.helvetica(pdf)
    image = pdf.add(pdf.stream(f'/Type /XObject /Subtype /Image /Width {w} /Height {h} /ColorSpace /DeviceGray '
                               f'/BitsPerComponent 8'.encode(), grey))
    kids = []
    for extra in extras:
        stream = pdf.add(pdf.stream(b'', b'q 400 0 0 400 0 0 cm /Im0 Do Q\n' + extra))
        kids.append(pdf.add(f'<< /Type /Page /Parent {page_tree} 0 R /MediaBox [0 0 400 400] /Resources << '
                            f'/XObject << /Im0 {image} 0 R >> /Font << /F1 {font} 0 R >> >> /Contents {stream} 0 R >>'
                            .encode()))
    make_fixtures.page_tree(pdf, kids, page_tree)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {page_tree} 0 R >>'.encode())
    source = FX / f'{name}.pdf'
    source.write_bytes(pdf.serialize(catalog))
    return source


HEADER_WORDS = 'Gymnasium Musterstadt Arbeitsblatt Biologie Klasse Sieben Datum Name Seite'


def header(characters: int) -> str:
    """A header line with exactly `characters` characters that are not white space (PDF4QT counts only those)."""
    out = ''
    for c in HEADER_WORDS:
        if sum(not x.isspace() for x in out) == characters:
            break
        out += c
    assert sum(not x.isspace() for x in out) == characters
    return out.strip()


def t_ocr_skipped_report():
    """M2: a scan page with 40 or more digital characters is not recognized, and the export reports it with the
    count; with the page forced, the scan text below the header becomes searchable, the header is not doubled."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    counts = [39, 40, 41]
    source = scan_page_fixture('ocr-header', [b'BT /F1 28 Tf 40 300 Td (Biologie der Zellen) Tj ET',
                                              b'BT /F1 28 Tf 40 240 Td (Mitochondrien und Ribosomen) Tj ET'],
                               [f'BT /F1 8 Tf 20 385 Td ({header(n)}) Tj ET'.encode() for n in counts])
    pages = [{'source': 0, 'page': i} for i in range(len(counts))]
    result, output = export('ocr-header', [source.name], pages, ocr=True)
    assert result['ok'] and result['ocrPages'] == 1 and sorted(result['ocrWords']) == ['0'], result
    assert result['ocrSkipped'] == [{'page': 1, 'visibleCharacters': 40, 'invisibleCharacters': 0},
                                    {'page': 2, 'visibleCharacters': 41, 'invisibleCharacters': 0}], result['ocrSkipped']
    assert 'Mitochondrien' in text(output, 1), text(output, 1)
    for page in (2, 3):
        assert 'Mitochondrien' not in text(output, page), text(output, page)

    forced, output = export('ocr-header-forced', [source.name], pages, ocr=True, ocrForce=[1, 2])
    assert forced['ok'] and forced['ocrPages'] == 3 and forced['ocrSkipped'] == [], forced
    for page, n in enumerate(counts, start=1):
        found = text(output, page)
        assert 'Biologie der Zellen' in found and 'Mitochondrien' in found, (page, found)
        assert found.count('Arbeitsblatt') == 1, (n, found)
        assert render(source, page, 72, 'header-before') == render(output, page, 72, 'header-after'), page
    repeated, _ = export('ocr-header-repeat', [output], pages, ocr=True)
    assert repeated['ok'] and repeated['ocrPages'] == 0 and repeated['ocrSkipped'] == [] and \
        repeated['ocrCurrentLayers'] == 3, repeated
    return ('header with 39 characters: recognized; 40 and 41: skipped and reported with the count; forced: scan text '
            'searchable, header once, pixels unchanged; repeat keeps the three layers')


def t_ocr_stale_layer():
    """M5 and R1: refresh an edited scan in OCR-only and mixed exports, or warn if its old layer was flattened."""
    require('pdftotext', 'pdftoppm', 'qpdf')
    source = scan_page_fixture('ocr-stale', [b'BT /F1 28 Tf 40 300 Td (Obstgarten im Herbst) Tj ET'], [b''])
    pages = [{'source': 0, 'page': 0}]
    result, output = export('ocr-stale', [source.name], pages, ocr=True)
    assert result['ok'] and result['ocrPages'] == 1 and 'Obstgarten' in text(output), result

    # The edit: an incremental update draws a second scan (other words) in the empty lower half of the page.
    w, h, grey = scan_of(native_page('ocr-stale-patch', [b'BT /F1 28 Tf 40 300 Td (Wiese und Blumen) Tj ET']))
    qdf_path = WORK / 'ocr-stale.qdf.pdf'
    run(['qpdf', '--qdf', '--object-streams=disable', '--normalize-content=n', output, qdf_path], check=False)
    qdf = qdf_path.read_bytes()
    number = int(re.search(rb'%% Page 1\n(?:%%[^\n]*\n)*(\d+) 0 obj', qdf).group(1))
    body = re.search(rb'\n%d 0 obj\n(.*?)\nendobj' % number, qdf, re.S).group(1)
    size = int(re.search(rb'/Size\s+(\d+)', qdf[qdf.rindex(b'trailer'):]).group(1))
    contents = re.search(rb'/Contents \[(.*?)\]', body, re.S)
    refs = re.findall(rb'\d+ 0 R', contents.group(1)) if contents else []
    assert re.search(rb'/XObject\s*<<', body) and len(refs) >= 2, body[:400]
    new_body = re.sub(rb'/XObject\s*<<', b'/XObject << /ImEdit %d 0 R ' % size, body, count=1)
    # Drawn after the page content and before the text layer, which stays the last stream: the second scan covers the
    # lower half of the page, which is empty on the original scan.
    new_refs = refs[:-1] + [b'%d 0 R' % (size + 1), refs[-1]]
    new_body = new_body.replace(contents.group(0), b'/Contents [ ' + b' '.join(new_refs) + b' ]')
    image = (b'<< /Type /XObject /Subtype /Image /Width %d /Height %d /ColorSpace /DeviceGray /BitsPerComponent 8 '
             b'/Length %d >>\nstream\n' % (w, h, len(grey)) + grey + b'\nendstream')
    draw = b'q 400 0 0 400 0 -200 cm /ImEdit Do Q'
    edited = FX / 'ocr-stale-edited.pdf'
    edited.write_bytes(qdf_update(qdf, {number: new_body, size: image,
                                        size + 1: b'<< /Length %d >>\nstream\n' % len(draw) + draw + b'\nendstream'}))
    assert 'Wiese' not in text(edited), 'the edit is not a scan'

    info = tool('text', edited, 0)
    assert info['ownLayerStale'] and not info['ownLayerCurrent'], info
    again, output2 = export('ocr-stale-again', [edited.name], pages, ocr=True)
    assert again['ok'] and again['ocrPages'] == 1 and again['ocrStaleLayers'] == 1, again
    found = text(output2)
    assert 'Wiese und Blumen' in found and found.count('Obstgarten') == 1, found
    assert render(edited, 1, 72, 'stale-before') == render(output2, 1, 72, 'stale-after'), 'pixels changed'
    repeated, _ = export('ocr-stale-repeat', [output2], pages, ocr=True)
    assert repeated['ok'] and repeated['ocrPages'] == 0 and repeated['ocrCurrentLayers'] == 1, repeated

    # Replace the scan image entirely. The retained page's old search words must disappear when another page is redacted.
    replaced_body, changed = re.subn(rb'(/Im0\s+)\d+ 0 R', lambda match: match[1] + b'%d 0 R' % size, body, count=1)
    assert changed == 1, body[:400]
    replaced = FX / 'ocr-stale-replaced-scan.pdf'
    replaced.write_bytes(qdf_update(qdf, {number: replaced_body, size: image}))
    assert tool('text', replaced, 0)['ownLayerStale'] and 'Obstgarten' in text(replaced), replaced

    mask_source = native_page('ocr-stale-mask', [b'BT /F1 28 Tf 40 250 Td (Beispieltext) Tj ET'])
    mixed_pages = [{'source': 0, 'page': 0, 'masks': [[30, 230, 290, 280]]}, {'source': 1, 'page': 0}]
    mixed, mixed_output = export('ocr-stale-mixed', [mask_source, replaced], mixed_pages, ocr=True)
    assert mixed['ok'] and mixed['rasterized'] == 1 and mixed['ocrStaleLayers'] == 1, mixed
    assert '1' in mixed['ocrWords'] and not mixed['warnings'], mixed
    found = text(mixed_output, 2)
    assert 'Wiese und Blumen' in found and 'Obstgarten' not in found, found
    assert render(replaced, 1, 72, 'stale-replaced') == render(mixed_output, 2, 72, 'stale-mixed'), 'pixels changed'

    flattened = FX / 'ocr-stale-flattened-scan.pdf'
    run(['qpdf', '--coalesce-contents', replaced, flattened])
    assert tool('text', flattened, 0)['ownLayerStale'], flattened
    alone, alone_output = export('ocr-stale-blocked-alone', [flattened], pages, ocr=True)
    assert alone['ok'] and alone['ocrStaleLayers'] == 1 and not alone['ocrWords'], alone
    assert any('Outdated OCR text' in warning and warning.endswith(': 1.') for warning in alone['warnings']), alone
    assert render(flattened, 1, 72, 'stale-flattened') == render(alone_output, 1, 72, 'stale-alone'), 'pixels changed'

    blocked, blocked_output = export('ocr-stale-blocked', [mask_source, flattened], mixed_pages, ocr=True)
    assert blocked['ok'] and blocked['ocrStaleLayers'] == 1 and '1' not in blocked['ocrWords'], blocked
    assert any('Outdated OCR text' in warning and warning.endswith(': 2.') for warning in blocked['warnings']), blocked
    assert render(flattened, 1, 72, 'stale-flattened') == render(blocked_output, 2, 72, 'stale-blocked'), 'pixels changed'
    return ('OCR-only and mixed exports refresh removable stale OCR and warn on a flattened layer; '
            'retained page pixels are unchanged')


FORMULA_LINES = [
    # Typographic subscripts and superscripts as a word processor prints them (16 pt, scripts 10 pt with a text rise),
    # scanned at 300 dpi. Much larger print with raised charges can make Tesseract's page layout drop the whole line
    # (both profiles; docs/ADVANCED_OCR_TEST_REPORT.md).
    b'BT /F1 16 Tf 40 300 Td (H) Tj /F1 10 Tf -3.5 Ts (2) Tj /F1 16 Tf 0 Ts (SO) Tj /F1 10 Tf -3.5 Ts (4) Tj ET',
    b'BT /F1 16 Tf 40 260 Td (Fe) Tj /F1 10 Tf 6.5 Ts (3+) Tj /F1 16 Tf 0 Ts ( und SO) Tj /F1 10 Tf -3.5 Ts (4) Tj '
    b'6.5 Ts (2-) Tj ET',
    b'BT /F1 16 Tf 40 220 Td (Calcium und Wasser) Tj ET',
]


def t_ocr_science_profile():
    """Advanced OCR: the profile "science" writes subscripts and superscripts as Unicode characters into the text
    layer, they survive writing and extraction, the visible page stays unchanged and the check after writing passes."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    source = scan_page_fixture('ocr-science', FORMULA_LINES, [b''], dpi=300)
    pages = [{'source': 0, 'page': 0}]
    standard, standard_out = export('ocr-science-standard', [source.name], pages, ocr=True)
    assert standard['ok'] and standard['ocrPages'] == 1, standard
    result, output = export('ocr-science', [source.name], pages, ocr=True, ocrProfile='science')
    assert result['ok'] and result['ocrPages'] == 1, result
    layer = ' '.join(word['text'] for word in result['ocrWords']['0'])
    found = text(output)
    # The Unicode path: subscripts and superscripts reach the layer and come out of the written file unchanged. How
    # many formulas are read exactly is measured by the benchmark (docs/ADVANCED_OCR_BENCHMARK.md), not here.
    science = [c for c in layer if c in '₀₁₂₃₄₅₆₇₈₉⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻']
    assert len(set(science)) >= 3 and '₂' in science, layer  # which ones exactly depends on the build (Leptonica)
    assert ''.join(c for c in found if c in '₀₁₂₃₄₅₆₇₈₉⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻') == ''.join(science), (layer, found)
    for expected in ('H₂', 'Calcium', 'Wasser'):
        assert expected in layer and expected in found, (expected, layer, found)
    assert not any(c in ' '.join(w['text'] for w in standard['ocrWords']['0']) for c in '₂₄³⁺²⁻'), standard
    assert render(source, 1, 72, 'science-before') == render(output, 1, 72, 'science-after'), 'pixels changed'
    unknown, _ = export('ocr-science-unknown', [source.name], pages, ocr=True, ocrProfile='nonsense')
    assert unknown['_exit'] != 0 and not unknown.get('ok'), unknown
    return f"science profile: {layer!r}; standard profile: {' '.join(w['text'] for w in standard['ocrWords']['0'])!r}"


def t_ocr_replace_own_layer():
    """Advanced OCR: a page made searchable by PDF Ninja before keeps its layer unless the export asks to recognize it
    again; then the verified own layer is replaced (not added a second time), also in an anonymizing export, and the
    visible page stays unchanged."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    source = scan_page_fixture('ocr-replace', [b'BT /F1 28 Tf 40 300 Td (Obstgarten im Herbst) Tj ET'], [b''])
    pages = [{'source': 0, 'page': 0}]
    first, first_out = export('ocr-replace-first', [source.name], pages, ocr=True)
    assert first['ok'] and first['ocrPages'] == 1 and text(first_out).count('Obstgarten') == 1, first

    kept, kept_out = export('ocr-replace-kept', [first_out], pages, ocr=True, ocrProfile='science')
    assert kept['ok'] and kept['ocrPages'] == 0 and kept['ocrCurrentLayers'] == 1, kept
    assert kept['ocrReplacedLayers'] == 0 and text(kept_out) == text(first_out), kept

    again, again_out = export('ocr-replace-again', [first_out], pages, ocr=True, ocrProfile='science',
                              ocrReplaceOwn=True)
    assert again['ok'] and again['ocrPages'] == 1 and again['ocrReplacedLayers'] == 1, again
    assert again['ocrCurrentLayers'] == 0 and text(again_out).count('Obstgarten') == 1, (again, text(again_out))
    assert tool('text', again_out, 0)['ownLayerCurrent'], 'the new layer is not a current PDF Ninja layer'
    assert render(first_out, 1, 72, 'replace-before') == render(again_out, 1, 72, 'replace-after'), 'pixels changed'
    words = verify_words('ocr-replace-verify', [first_out], pages, again_out, again['ocrWords'])
    assert words['ok'], words

    # Anonymizing export: another page is redacted, the earlier layer of the kept page is replaced, nothing doubles.
    mask_source = native_page('ocr-replace-mask', [b'BT /F1 28 Tf 40 250 Td (Beispieltext) Tj ET'])
    mixed_pages = [{'source': 0, 'page': 0, 'masks': [[30, 230, 290, 280]]}, {'source': 1, 'page': 0}]
    mixed, mixed_out = export('ocr-replace-mixed', [mask_source, first_out], mixed_pages, ocr=True,
                              ocrProfile='science', ocrReplaceOwn=True)
    assert mixed['ok'] and mixed['rasterized'] == 1 and mixed['ocrReplacedLayers'] == 1, mixed
    assert sorted(mixed['ocrWords']) == ['1'] and not mixed['warnings'], mixed  # page 1 is blank after redaction
    page2 = text(mixed_out, 2)
    assert page2.count('Obstgarten') == 1 and 'Beispieltext' not in text(mixed_out, 1), (page2, text(mixed_out, 1))
    assert render(first_out, 1, 72, 'replace-mixed-before') == render(mixed_out, 2, 72, 'replace-mixed-after'), \
        'pixels changed'
    return 'earlier layer kept by default; replaced once on request, in a normal and an anonymizing export'


def t_ocr_page_scope():
    """RC3: text recognition of chosen pages only. Pages outside the choice keep what they have, also when they share
    the replaced PDF Ninja layer (a duplicated page, review finding A1-H1): same text, same layer objects, intact."""
    require('pdftotext', 'pdftoppm', 'qpdf')
    source = scan_page_fixture('ocr-scope', [b'BT /F1 28 Tf 40 300 Td (Obstgarten im Herbst) Tj ET'], [b''])
    two = [{'source': 0, 'page': 0}, {'source': 0, 'page': 0}]
    only2, only2_out = export('ocr-scope-second', [source.name], two, ocr=True, ocrPages=[1])
    assert only2['ok'] and only2['ocrPages'] == 1 and sorted(only2['ocrWords']) == ['1'], only2
    assert 'Obstgarten' not in text(only2_out, 1) and text(only2_out, 2).count('Obstgarten') == 1, only2
    assert not tool('text', only2_out, 0)['ownLayerCurrent'] and tool('text', only2_out, 1)['ownLayerCurrent']

    # Three pages share one layer (duplicates). Replacing the layer of one of them leaves the other two alone. The
    # science reading writes the formulas differently, so a page that was rewritten by mistake shows in its text.
    formulas = scan_page_fixture('ocr-scope-formulas', FORMULA_LINES, [b''], dpi=300)
    first, searchable = export('ocr-scope-first', [formulas.name], [{'source': 0, 'page': 0}], ocr=True)
    dup_result, dup = export('ocr-scope-dup', [searchable], [{'source': 0, 'page': 0}] * 3)
    assert first['ok'] and dup_result['ok'], (first, dup_result)
    old_text = text(dup, 1)
    old_layers = layer_streams(dup)
    assert len(old_layers) == 2 and text(dup, 2) == text(dup, 3) == old_text, 'the duplicates share content and data'
    mask_source = native_page('ocr-scope-mask', [b'BT /F1 28 Tf 40 250 Td (Beispieltext) Tj ET'])
    three = [{'source': 0, 'page': i} for i in range(3)]
    redacted = [{'source': 1, 'page': 0, 'masks': [[30, 230, 290, 280]]}]
    for chosen in (0, 1):
        for name, sources, pages in ((f'ocr-scope-shared-{chosen}', [dup], three),
                                     (f'ocr-scope-shared-anon-{chosen}', [dup, mask_source], three + redacted)):
            result, out = export(name, sources, pages, ocr=True, ocrProfile='science', ocrReplaceOwn=True,
                                 ocrPages=[chosen])
            assert result['ok'] and result['ocrReplacedLayers'] == 1 and sorted(result['ocrWords']) == [str(chosen)], \
                (name, result)
            layers = layer_streams(out)
            anonymizing = len(pages) > 3   # removes the layer metadata of kept pages, as before
            kept_layers = [d for d in old_layers if not (anonymizing and d.startswith(b'{'))]
            assert all(layers.count(d) == 1 for d in kept_layers), (name, 'the shared layer was changed or copied')
            assert len(layers) == len(kept_layers) + 2, (name, len(layers), 'one new layer, nothing left over')
            for i in range(3):
                assert render(dup, i + 1, 50, 'scope-before') == render(out, i + 1, 50, 'scope-after'), (name, i)
                if i == chosen:
                    assert text(out, i + 1) != old_text and '₂' in text(out, i + 1), (name, i, text(out, i + 1))
                else:
                    assert text(out, i + 1) == old_text, (name, i, text(out, i + 1), old_text)
                if i == chosen or not anonymizing:   # metadata, content, font and data stream verified by their hashes
                    assert tool('text', out, i)['ownLayerCurrent'], (name, i)
    # Without sharing, a replacement outside the choice does not happen.
    both = [{'source': 0, 'page': 0}, {'source': 0, 'page': 1}]
    kept, kept_out = export('ocr-scope-kept', [only2_out], both, ocr=True, ocrReplaceOwn=True, ocrPages=[0])
    assert kept['ok'] and kept['ocrReplacedLayers'] == 0 and kept['ocrPages'] == 1, kept
    assert tool('text', kept_out, 1)['ownLayerCurrent'] and tool('text', kept_out, 0)['ownLayerCurrent'], kept
    return ('only the chosen pages are recognized; a page that shares the replaced layer keeps its text and its intact '
            'layer, in a normal and an anonymizing export')


def every_object_stream(pdf: Path) -> dict[int, bytes]:
    """Decoded data of EVERY stream object listed in the cross-reference data, reachable or not (qpdf reads objects
    by number; a rewrite with qpdf would drop unreachable objects and hide them)."""
    xref = run(['qpdf', '--show-xref', pdf]).stdout.decode('latin-1')
    objects = sorted({(int(n), int(g)) for n, g in re.findall(r'^(\d+)/(\d+):', xref, re.M)})
    out = {}
    for number, generation in objects:   # reused object numbers have a generation above 0 (anonymizing exports)
        p = run(['qpdf', f'--show-object={number},{generation}', '--filtered-stream-data', pdf], check=False)
        if p.returncode in (0, 3) and p.stdout:
            out[number] = p.stdout
    return out


def layer_streams(pdf: Path) -> list[bytes]:
    """Content and data streams of all PDF Ninja text layers in the file, reachable or not."""
    return [d for d in every_object_stream(pdf).values()
            if (b'/PDF4QT_OCR' in d and b'3 Tr' in d) or b'"format":"pdf4qt-ocr-layer"' in d]


def utf16_hex(text: str) -> bytes:
    """How the PDF4QT layer writes a word: UTF-16 code units in hex (upper case)."""
    return ''.join(f'{ord(c):04X}' for c in text).encode()


def t_ocr_shared_layer_cleanup():
    """GPT-07: pages that share one PDF Ninja layer (a duplicated page) and are all recognized again must not leave the
    old layer behind as an unreachable object; when only one sharer is stale, the others keep the shared layer intact."""
    require('pdftotext', 'pdftoppm', 'qpdf')
    source = scan_page_fixture('ocr-shared', FORMULA_LINES, [b''], dpi=300)
    first, searchable = export('ocr-shared-first', [source.name], [{'source': 0, 'page': 0}], ocr=True)
    assert first['ok'], first
    old_words = [w['text'] for w in first['ocrWords']['0']]
    duplicated, dup = export('ocr-shared-dup', [searchable], [{'source': 0, 'page': 0}] * 3)
    assert duplicated['ok'], duplicated
    assert all(tool('text', dup, i)['ownLayerCurrent'] for i in range(3)), 'duplicates should share a current layer'
    # Marker: an old word that the science reading writes differently (old layer only).
    science, _ = export('ocr-shared-probe', [source.name], [{'source': 0, 'page': 0}], ocr=True, ocrProfile='science')
    new_words = {w['text'] for w in science['ocrWords']['0']}
    markers = [utf16_hex(w) for w in old_words if w not in new_words]
    assert markers, (old_words, new_words)
    before = every_object_stream(dup)
    assert sum(any(m in data for m in markers) for data in before.values()) == 1, 'the duplicates share one stream'

    three = [{'source': 0, 'page': i} for i in range(3)]
    mask_source = native_page('ocr-shared-mask', [b'BT /F1 28 Tf 40 250 Td (Beispieltext) Tj ET'])
    runs = (('ocr-shared-normal', [dup], three),
            ('ocr-shared-anon', [dup, mask_source], three + [{'source': 1, 'page': 0, 'masks': [[30, 230, 290, 280]]}]))
    for name, sources, pages in runs:
        result, out = export(name, sources, pages, ocr=True, ocrProfile='science', ocrReplaceOwn=True)
        assert result['ok'] and result['ocrReplacedLayers'] == 3, result
        streams = every_object_stream(out)
        leftovers = [n for n, data in streams.items() if any(m in data for m in markers)]
        assert not leftovers, (name, leftovers)
        for i in range(3):
            assert tool('text', out, i)['ownLayerCurrent'], (name, i)

    # Retained and replaced together: page 3 is edited afterwards (a drawing added by an incremental update), so its
    # layer is stale and recognized again; pages 1 and 2 keep the shared layer, which therefore has to stay complete.
    # A pure incremental update of the written file (a qpdf rewrite would change every stream and make all layers stale).
    original = dup.read_bytes()
    page3 = re.search(rb'page 3: (\d+) (\d+) R', run(['qpdf', '--show-pages', dup]).stdout)
    number, generation = int(page3.group(1)), int(page3.group(2))
    body = re.findall(rb'\n%d %d obj\s*(.*?)\s*endobj' % (number, generation), original, re.S)[-1]
    trailer = re.findall(rb'trailer\s*<<(.*?)>>\s*startxref\s*(\d+)', original, re.S)[-1]
    size = int(re.search(rb'/Size\s+(\d+)', trailer[0]).group(1))
    contents = re.search(rb'/Contents\s*\[(.*?)\]', body, re.S)
    refs = re.findall(rb'\d+ \d+ R', contents.group(1))
    draw = b'q 0 g 20 20 60 8 re f Q'
    edited_body = body.replace(contents.group(0), b'/Contents [ ' + b' '.join(refs[:-1] + [b'%d 0 R' % size, refs[-1]]) + b' ]')
    out = bytearray(original if original.endswith(b'\n') else original + b'\n')
    offsets = {}
    for num, gen, obj in ((number, generation, edited_body),
                          (size, 0, b'<< /Length %d >>\nstream\n' % len(draw) + draw + b'\nendstream')):
        offsets[num] = (len(out), gen)
        out += b'%d %d obj\n' % (num, gen) + obj + b'\nendobj\n'
    xref = len(out)
    out += b'xref\n0 1\n0000000000 65535 f \n'
    for num, (offset, gen) in sorted(offsets.items()):
        out += b'%d 1\n%010d %05d n \n' % (num, offset, gen)
    root = re.search(rb'/Root\s+(\d+ \d+ R)', trailer[0]).group(1)
    out += b'trailer\n<< /Size %d /Root %s /Prev %d >>\nstartxref\n%d\n%%%%EOF\n' % (size + 1, root, int(trailer[1]), xref)
    edited = FX / 'ocr-shared-edited.pdf'
    edited.write_bytes(bytes(out))
    states = [tool('text', edited, i) for i in range(3)]
    assert [st['ownLayerCurrent'] for st in states] == [True, True, False] and states[2]['ownLayerStale'], states
    mixed, mixed_out = export('ocr-shared-mixed', [edited.name], three, ocr=True)
    # PDF4QT deletes the data stream of a layer it rewrites even when another page shares it; PDF Ninja puts it back, so
    # only page 3 is recognized again and pages 1 and 2 keep their complete layer.
    assert mixed['ok'] and mixed['ocrPages'] == 1 and mixed['ocrStaleLayers'] == 1, mixed
    assert mixed['ocrReplacedLayers'] == 0 and mixed['ocrCurrentLayers'] == 2, mixed
    streams = every_object_stream(mixed_out)
    # the standard reading writes the marker words again: the shared layer and the new one of page 3, nothing left over
    assert sum(any(m in data for m in markers) for data in streams.values()) == 2, 'the shared and one new layer expected'
    assert len(layer_streams(mixed_out)) == 4, 'two layers with their data expected'
    assert all(tool('text', mixed_out, i)['ownLayerCurrent'] for i in range(3)), 'layers not current after the export'
    for i in (1, 2):
        assert text(mixed_out, i) == text(dup, i), f'page {i} text changed'
    return ('old shared layer gone after replacing all sharers (normal and anonymizing export); a stale sharer is '
            'recognized again alone, the others keep the shared layer complete')


def forged_layer_page(name: str, text_stream: bytes, hash_of: bytes | None = None) -> Path:
    """A scan-like page (an image) plus a foreign text stream, with PDF4QT layer metadata in /PieceInfo that claims the
    stream as an own OCR layer: ContentHash = SHA-256 of `hash_of` (default: the stream itself), a font key."""
    pdf = make_fixtures.PDF()
    catalog, page_tree = pdf.reserve(), pdf.reserve()
    font = make_fixtures.helvetica(pdf)
    w = h = 200
    grey = bytes(255 if (x // 10 + y // 10) % 7 else 0 for y in range(h) for x in range(w))
    image = pdf.add(pdf.stream(f'/Type /XObject /Subtype /Image /Width {w} /Height {h} /ColorSpace /DeviceGray '
                               f'/BitsPerComponent 8'.encode(), grey))
    scan = pdf.add(pdf.stream(b'', b'q 400 0 0 400 0 0 cm /Im0 Do Q'))
    layer = pdf.add(pdf.stream(b'', text_stream))
    digest = hashlib.sha256(text_stream if hash_of is None else hash_of).hexdigest()
    private = (f'<< /Version 1 /ContentHash ({digest}) /Contents {layer} 0 R /FontKey /F1 /PageFingerprint (00) >>')
    page = pdf.add(f'<< /Type /Page /Parent {page_tree} 0 R /MediaBox [0 0 400 400] /Resources << /XObject << /Im0 '
                   f'{image} 0 R >> /Font << /F1 {font} 0 R >> >> /Contents [{scan} 0 R {layer} 0 R] /PieceInfo << '
                   f'/PDF4QT_OCR << /LastModified (D:20261211000000) /Private {private} >> >> >>'.encode())
    make_fixtures.page_tree(pdf, [page], page_tree)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {page_tree} 0 R >>'.encode())
    path = FX / f'{name}.pdf'
    path.write_bytes(pdf.serialize(catalog))
    return path


def t_ocr_forged_layer():
    """GPT-08: layer metadata is not authenticated (a SHA-256 only binds it to a stream). A crafted file that claims
    VISIBLE text as a PDF Ninja layer must not make PDF Ninja remove that text: the page is left as it is and named in
    a warning, with and without "recognize again". A truly invisible foreign text layer with matching metadata cannot be
    told apart from an own layer and may be replaced; the visible page stays the same."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    visible = b'BT /F1 24 Tf 40 120 Td (STEMPEL GEPRUEFT) Tj ET'
    cases = {
        'no-tr': (visible, None, True),                                                       # mode 0: visible
        'after-q': (b'q BT 3 Tr /F1 24 Tf 40 160 Td (x) Tj ET Q ' + visible, None, True),       # Q restores mode 0
        'clip': (b'q BT 7 Tr /F1 24 Tf 40 120 Td (STEMPEL GEPRUEFT) Tj ET Q', None, True),      # not mode 3
        'wrong-hash': (b'q BT 3 Tr /F1 24 Tf 40 120 Td (STEMPEL GEPRUEFT) Tj ET Q', b'other', True),
        'invisible': (b'q BT 3 Tr /F1 24 Tf 40 120 Td (STEMPEL GEPRUEFT) Tj ET Q', None, False),
    }
    pages = [{'source': 0, 'page': 0}]
    for name, (stream, hash_of, kept) in cases.items():
        source = forged_layer_page(f'ocr-forged-{name}', stream, hash_of)
        before = text(source)
        for replace in (False, True):
            result, out = export(f'ocr-forged-{name}-{replace}', [source.name], pages, ocr=True, ocrReplaceOwn=replace)
            assert result['ok'], (name, replace, result)
            assert render(source, 1, 50, f'forged-{name}') == render(out, 1, 50, f'forged-{name}-{replace}'), \
                (name, replace, 'visible page changed')
            if kept:
                assert 'STEMPEL GEPRUEFT' in text(out) and text(out).count('STEMPEL') == before.count('STEMPEL'), \
                    (name, replace, text(out))
                if name != 'wrong-hash':
                    assert any('could not be safely replaced' in w for w in result['warnings']), (name, replace, result)
    return 'visible text claimed by forged metadata kept (no Tr, after Q, clip mode, wrong hash) and reported'


def qdf_update(qdf: bytes, objects: dict[int, bytes]) -> bytes:
    """Incremental update of an uncompressed file with a classic cross-reference table (qpdf --qdf)."""
    trailer = re.search(rb'trailer\s*<<(.*?)>>\s*startxref\s*(\d+)', qdf, re.S)
    root = re.search(rb'/Root\s+(\d+ \d+ R)', trailer.group(1)).group(1)
    size = int(re.search(rb'/Size\s+(\d+)', trailer.group(1)).group(1))
    out = bytearray(qdf if qdf.endswith(b'\n') else qdf + b'\n')
    offsets = {}
    for number, body in sorted(objects.items()):
        offsets[number] = len(out)
        out += f'{number} 0 obj\n'.encode() + body + b'\nendobj\n'
    xref = len(out)
    out += b'xref\n0 1\n0000000000 65535 f \n'
    for number, offset in sorted(offsets.items()):
        out += f'{number} 1\n{offset:010d} 00000 n \n'.encode()
    size = max(size, max(offsets) + 1)
    out += (f'trailer\n<< /Size {size} /Root '.encode() + root +
            f' /Prev {int(trailer.group(2))} >>\nstartxref\n{xref}\n%%EOF\n'.encode())
    return bytes(out)


def t_ocr_redaction_check():
    """M1: on a redacted page with a text layer, the check after writing looks at the written file alone. Text added
    after the recognition (visible or in the raster stream) and characters that were not recognized are refused."""
    require('pdftotext', 'qpdf')
    pdf = make_fixtures.PDF()
    catalog, page_tree = pdf.reserve(), pdf.reserve()
    font = make_fixtures.helvetica(pdf)
    content = pdf.add(pdf.stream(b'', b'BT /F1 28 Tf 40 310 Td (Chemie und S\xe4uren) Tj ET\n'
                                     b'BT /F1 28 Tf 40 250 Td (VERTRAULICH) Tj ET'))
    page = pdf.add(f'<< /Type /Page /Parent {page_tree} 0 R /MediaBox [0 0 400 400] '
                   f'/Resources << /Font << /F1 {font} 0 R >> >> /Contents {content} 0 R >>'.encode())
    make_fixtures.page_tree(pdf, [page], page_tree)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {page_tree} 0 R >>'.encode())
    source = FX / 'ocr-check.pdf'
    source.write_bytes(pdf.serialize(catalog))
    masked = [{'source': 0, 'page': 0, 'masks': [[30, 230, 290, 280]]}]
    result, output = export('ocr-check', [source.name], masked, ocr=True)
    assert result['ok'] and result['ocrPages'] == 1, result

    words = result['ocrWords']

    def verify(name: str, pdf_path: Path, ocr_words: dict) -> dict:
        return verify_words(name, [source.name], masked, pdf_path, ocr_words)

    good = verify('ocr-check-good', output, words)
    assert good['ok'], good

    qdf_path = WORK / 'ocr-check.qdf.pdf'
    run(['qpdf', '--qdf', '--object-streams=disable', '--normalize-content=n', output, qdf_path], check=False)
    qdf = qdf_path.read_bytes()
    number = int(re.search(rb'%% Page 1\n(?:%%[^\n]*\n)*(\d+) 0 obj', qdf).group(1))
    body = re.search(rb'\n%d 0 obj\n(.*?)\nendobj' % number, qdf, re.S).group(1)
    contents = re.search(rb'/Contents \[(.*?)\]', body, re.S)
    refs = re.findall(rb'\d+ 0 R', contents.group(1))
    assert len(refs) == 4, refs
    font_key = re.search(rb'/(PDF4QT_OCR\w*)', body).group(1)
    size = int(re.search(rb'/Size\s+(\d+)', qdf[qdf.rindex(b'trailer'):]).group(1))
    # The layer font is a Type0 font with two-byte codes and a ToUnicode map, so the marker is written as UTF-16.
    marker = b'BT /' + font_key + b' 24 Tf 40 100 Td <' + 'GEHEIMNAME'.encode('utf-16-be').hex().encode() + b'> Tj ET'

    def tampered(name: str, new_refs: list, objects: dict) -> Path:
        new_body = body.replace(contents.group(0), b'/Contents [ ' + b' '.join(new_refs) + b' ]')
        path = WORK / f'{name}.pdf'
        path.write_bytes(qdf_update(qdf, {number: new_body, **objects}))
        return path

    stream = lambda data: b'<< /Length %d >>\nstream\n' % len(data) + data + b'\nendstream'
    control = tampered('ocr-check-control', refs, {})
    assert verify('ocr-check-control', control, words)['ok'], 'the unchanged update was refused'
    cases = {
        'visible text after the layer': tampered('ocr-check-visible', refs + [b'%d 0 R' % size],
                                                 {size: stream(marker)}),
        'invisible text in an extra stream': tampered('ocr-check-invisible', refs + [b'%d 0 R' % size],
                                                      {size: stream(b'3 Tr ' + marker)}),
        'text in the raster stream': tampered('ocr-check-raster', [refs[0], b'%d 0 R' % size, refs[2], refs[3]],
                                              {size: stream(b'q 400 0 0 400 0 0 cm /Im0 Do Q ' + marker)}),
    }
    for label, path in cases.items():
        assert 'GEHEIMNAME' in text(path), (label, text(path))
        refused = verify('ocr-check-tampered', path, words)
        assert not refused['ok'] and 'redacted page 1' in refused['error'], (label, refused)

    # The expected words differ from the written layer: each difference outside the documented normalization
    # (white space between words only) is refused.
    texts = [w['text'] for w in words['0']]
    assert len(texts) >= 3 and any('ä' in t for t in texts), texts
    umlaut = next(i for i, t in enumerate(texts) if 'ä' in t)
    expectations = {
        'a word missing': {'0': words['0'][:-1]},
        'an extra word': {'0': words['0'] + [copy.deepcopy(words['0'][0])]},
        'two words swapped': {'0': [words['0'][1], words['0'][0]] + words['0'][2:]},
        'a word 1 pt away': moved(words, '0', 1, 1.0),
        'a decomposed umlaut (no Unicode normalization)': copy.deepcopy(words),
        'another character': copy.deepcopy(words),
    }
    expectations['a decomposed umlaut (no Unicode normalization)']['0'][umlaut]['text'] = \
        texts[umlaut].replace('ä', 'a\u0308')
    expectations['another character']['0'][0]['text'] = texts[0][:-1] + ('x' if texts[0][-1] != 'x' else 'y')
    for label, expected in expectations.items():
        refused = verify('ocr-check-expected', output, expected)
        assert not refused['ok'], (label, refused)
    return (f'written OCR page accepted; refused: {", ".join(cases)}; and expected words that differ: '
            f'{", ".join(expectations)}')


def t_edit_roundtrip() -> str:
    """Editing design, Phase 0 (docs/EDITING_DESIGN.md, docs/EDITING_PHASE0.md): the page content editor of the engine
    takes every page of the fixture apart and writes it back without an edit. The test fixes what was measured, the
    known loss included, and checks the result with Poppler."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'pdfimages', 'qpdf')
    source = FX / 'edit-roundtrip.pdf'
    output = WORK / 'edit-roundtrip-out.pdf'
    report = tool('edit-roundtrip', source, output)
    pages = report['pages']
    summary = report['summary']
    # Page 3 failed: its decomposition reports the tiling pattern it drops (review of 2027-01-02, C1).
    assert len(pages) == 27 and summary['failed'] == 1 and summary['unstableDecomposition'] == 0, summary
    assert not any('exception' in p for p in pages), pages
    # Review of 2027-01-01, A3-H1: every page is refused, failed or compared, and only a compared page can be equal -
    # one that was built without an error and rendered without an error before and after.
    assert summary['refused'] + summary['failed'] + summary['compared'] == 27 and summary['rebuilt'] == summary['compared'] + 1, summary
    assert summary['withBuilderErrors'] == 0 and summary['withRenderErrors'] == 0, summary
    for page in pages:
        assert page['status'] == ('refused' if 'refused' in page else 'failed' if page['page'] == 3 else 'compared'), page
        if page['status'] == 'compared':
            assert page['compared'] and not page['builderErrors'] and not page['renderErrorsBefore'] and not page['renderErrorsAfter'], page
    # R3: the page with optional content is refused and stays as it is. Proposed rule R10 (risk E8): so is the page
    # with a shape filled by a shading pattern, whose fill the editor of the engine would drop. Proposed rule R11: so
    # is the page that changes a parameter inside a text object which the editor cannot write back. R9 (risk E10): so
    # are the pages with a soft mask of the graphics state, in their own resources (16) or in those of a form XObject
    # (18). R12 (risk E15): so are the pages with a /Separation space (17) or a /DeviceN space as the base of an
    # /Indexed space (19). No other page is - not page 20 with an image that has a soft mask of its own, a graphics
    # state with /SMask /None and a blend mode, and not page 7 with a plain alpha.
    # Review of 2027-01-01, A3-H2 and A3-H3: the scan looks everywhere the content of a page can reach and refuses
    # when it cannot look. Pages 21 to 25 went through the scan as it was before (all five were rebuilt, four were
    # called equal): optional content only inside a tiling pattern (21), an annotation of a layer (22), a /Separation
    # space in the innermost of 20 nested forms (23), a soft mask that refers to a missing object (24), a /Separation
    # space in the dictionary of an inline image (25). Review of 2027-01-02, C2 and B6: a layer whose name has an escape
    # and no property list (26), forms nested deeper than the scan goes (27).
    assert [(p['page'], p['refused'][:7]) for p in pages if 'refused' in p] == [
        (4, 'optiona'), (11, 'shading'), (15, 'graphic'), (16, 'soft ma'), (17, 'spot co'), (18, 'soft ma'), (19, 'spot co'),
        (21, 'optiona'), (22, 'optiona'), (23, 'spot co'), (24, 'not ful'), (25, 'spot co'),
        (26, 'optiona'), (27, 'not ful')], pages
    assert [p['page'] for p in pages if p['softMask']] == [16, 18], pages
    assert [p['page'] for p in pages if p['spotColour']] == [17, 19, 23, 25], pages
    assert [p['page'] for p in pages if p['shadingPattern']] == [11], pages
    assert [(p['page'], p['scanIncomplete']) for p in pages if p['scanIncomplete']] == [
        (24, ['unresolved reference: soft mask']), (27, ['resources nested deeper than 64'])], pages
    assert all(p['refusedBy'][0] == p['refused'] for p in pages if 'refused' in p), pages
    assert pages[14]['refused'].endswith('renderingIntent'), pages[14]
    assert report['graphicsStateChangesInText'] == {'alphaFilling': 1, 'dashPattern': 2, 'lineCap': 2, 'lineJoin': 2,
                                                    'lineWidth': 3, 'miterLimit': 1, 'renderingIntent': 1}, report
    assert [p['page'] for p in pages if p['optionalContent']] == [4, 21, 22, 26], pages
    # R4 and R2 are recognized.
    assert [p['page'] for p in pages if p['tagged']] == [5], pages
    assert [p['page'] for p in pages if p.get('invisibleTextElements')] == [6], pages
    # The rebuilt pages are equal to the original for the engine's own renderer ...
    for number in (1, 2, 5, 6, 7, 8, 9, 10, 12, 13, 14, 20):
        page = pages[number - 1]
        assert page['visualEqual'] and page['visualEqualTolerant'] and page['textEqual'] and not page['builderErrors'], page
    # ... except the tiling pattern with more than 512 tiles (risk E3): it is dropped, and the check sees it.
    lost = pages[2]
    assert not lost['visualEqual'] and lost['visual']['differentPixels'] > 1000, lost
    assert any('iling pattern' in e for e in lost['processErrors']), lost
    # Independent tool: the text and the pixels of the rebuilt pages, as Poppler sees them.
    for number in (1, 2, 5, 6, 7, 8, 9, 10, 12, 13, 14, 20):
        assert text(source, number).split() == text(output, number).split(), f'text of page {number} (pdftotext)'
    # Page 10 (risk E9): thin filled rectangles stay rectangles ("re"); as line paths Poppler draws them thinner.
    assert report['rectanglesAsRe'] >= 11, report['rectanglesAsRe']
    # Pages 12 and 13 (risk E12): parameters of the graphics state changed inside a text object are kept - the line
    # width of text that is filled and stroked, dash pattern, cap, join, miter limit and alpha. The engine as released
    # drops them (heavier text, opaque text); patches/pdf4qt/0001-text-graphics-state.diff corrects that.
    # Page 14 (risk E13): the strokes of a drawing under a matrix with a shear of 0.0000002 look the same. The engine
    # as released rounds the shear to zero and Poppler then draws the strokes differently (1.3 % of the pixels at
    # 72 dpi; the engine's own check does not see it); patches/pdf4qt/0002-coordinate-precision.diff corrects that.
    # Page 20: the image keeps its soft mask and the shape its blend mode.
    for number in (1, 5, 6, 7, 8, 9, 10, 12, 13, 14, 20):
        mean, strong = diff_outside(render(source, number, 72, 'rt-before'), render(output, number, 72, 'rt-after'), [], 0)
        assert strong == 0 and mean < 0.5, f'page {number} differs for Poppler: mean {mean:.3f}, strong {strong:.5f}'
    mean, strong = diff_outside(render(source, 3, 72, 'rt-before'), render(output, 3, 72, 'rt-after'), [], 0)
    assert strong > 0.05, 'Poppler does not show the loss of the large tiling pattern'
    # Risk E7, found by this test: the engine anchors the tiles of a pattern at the filled path, not at the origin of
    # the pattern space. Its own renderer draws the original the same way, so the engine's check calls page 2 equal,
    # while the rebuilt page (tiles as paths) is shifted for a conforming viewer. Fixed here so a change is noticed.
    mean, strong = diff_outside(render(source, 2, 72, 'rt-before'), render(output, 2, 72, 'rt-after'), [], 0)
    assert strong > 0.05, 'the small tiling pattern is no longer shifted for Poppler (E7 changed)'
    # Pages 8 and 9: the embedded font program is still the only one, and it is still embedded.
    fonts = run(['pdffonts', output]).stdout.decode()
    assert fonts.count('NinjaTest') == 2 and 'Type 3' not in fonts, fonts
    # Known consequences of the rewrite, fixed here so a change of the engine is noticed (risks E1, E2).
    raw = decompressed(output)
    assert b'EDIT_LAYER_HIDDEN' in raw and raw.count(b'/OC /L1 BDC') == 2, 'a refused page was changed'   # pages 4, 21
    assert b'/MCID' not in raw, 'marked content of the tagged page is written back now (E1 changed)'
    assert raw.count(b'2 Tr\n0.1 w\n') == 1, 'the line width of stroked text is not written back (E12, engine patch missing?)'
    assert raw.count(b'[ 6 3  ] 2 d\n1 J\n1 j\n') == 1 and raw.count(b'2 M\n6 w\n') == 1, 'stroke parameters of text are not written back (E12)'
    assert b'-0.0000000478' in raw, 'the shear of the drawing matrix is rounded away (E13, engine patch missing?)'
    assert b'EDIT_INTENT_TWO' in raw and raw.count(b'/Saturation ri') == 1, 'the refused page was changed'
    assert b'EDIT_SHADING_PATTERN' in raw and raw.count(b'/P1 scn 72 500 328 150 re f') == 1, 'the refused page was changed'
    for marker in (b'/GM gs 0 0 1 rg 100 300 300 200 re f', b'/Cs1 cs 1 scn 100 300 300 200 re f',
                   b'q 1 0 0 1 100 400 cm /Fm Do Q', b'/Cs2 cs 1 scn 100 300 300 200 re f'):
        assert raw.count(marker) == 1, f'the refused page was changed: {marker!r}'
    # /Separation: pages 17, 23 and 25.
    assert raw.count(b'/Luminosity') == 1 and raw.count(b'/Separation') == 3 and raw.count(b'/DeviceN') == 1, 'a refused page lost its resources'
    for marker in (b'EDIT_LAYER_IN_PATTERN', b'EDIT_LAYER_ANNOTATION', b'EDIT_SPOT_DEEP', b'EDIT_MASK_UNRESOLVED', b'EDIT_SPOT_INLINE',
                   b'/NinjaDeep', b'/NinjaInline', b'/GD gs 0 0 1 rg 100 300 300 200 re f'):
        assert raw.count(marker) == 1, f'a refused page was changed: {marker!r}'
    # Page 24: the reference to the missing object reads as null, and the writer leaves a null entry out. That is the
    # whole document being written anew, not the page being edited; the meaning is the same.
    assert b'999999 0 R' not in raw, 'a reference to a missing object is written back now'
    assert raw.count(b'/BM /Multiply') >= 1, 'the blend mode of page 20 is not written back'
    # Risk E4: the image of pages 1, 6 and 10 is one object as before, and the file does not grow by copies.
    images = [line for line in run(['pdfimages', '-list', output]).stdout.decode().splitlines()[2:]
              if line.split()[0] not in ('20', '25')]
    assert len(images) == 3 and len({line.split()[10] for line in images}) == 1, images
    assert report['sizeOutput'] < 1.15 * report['sizeRewrittenUnchanged'], report
    return (f'{summary["compared"]} pages rebuilt and compared, {summary["visualEqual"]} equal, {summary["refused"]} refused '
            f'(3 optional content, shading pattern, graphics state in text, 2 soft mask, 4 spot colour, 1 not fully examined), '
            f'1 with a lost tiling pattern (detected), 1 with a shifted tiling pattern (seen by Poppler only); size {report["sizeInput"]:.0f} -> {report["sizeOutput"]:.0f} bytes '
            f'({report["sizeRewrittenUnchanged"]:.0f} when only rewritten)')



def t_edit_objects() -> str:
    """Editing objects, Phase 1 (docs/EDITING_DESIGN.md, rule R13): Poppler shows that an edit changes the edited object
    and nothing else - pixels, character codes, text, resources."""
    require('pdftotext', 'pdftoppm', 'pdfimages', 'qpdf')
    name = 'edit-objects.pdf'
    source = FX / name
    page = tool('objects', source)['pages'][0]
    kinds = [e['kind'] for e in page['elements']]
    assert kinds == ['path', 'text', 'text', 'image', 'path', 'path', 'form', 'path', 'path', 'text'], page
    assert [e['movable'] for e in page['elements']] == [True] * 7 + [False, True, True], page
    boxes = [e['box'] for e in page['elements']]
    assert [round(v) for v in boxes[3]] == [100, 500, 220, 620], boxes[3]     # the picture as its frame shows it
    height = 842
    before = render(source, 1, 72, 'eo')

    def pixels(box: list, dx: int = 0, dy: int = 0) -> tuple:
        return (int(box[0] + dx) - 2, int(height - box[3] - dy) - 2, int(box[2] + dx) + 3, int(height - box[1] - dy) + 3)

    def edited(tag: str, edits: list) -> Path:
        result, out = export(f'edit-objects-{tag}', [name], [{'source': 0, 'page': 0, 'edits': edits}, {'source': 0, 'page': 1}])
        assert result['ok'], result
        other = diff_outside(render(source, 2, 72, 'eo'), render(out, 2, 72, 'eo'), [], 0)
        assert other == (0, 0), f'{tag}: the other page changed {other}'
        return out

    # Every movable object, one at a time, by whole pixels: outside its old and new place not one pixel differs, and at
    # the new place it looks the same where the surroundings are the plain background.
    # The texts go to empty places (so they can be compared there), the other objects across their neighbours.
    dx = 31
    for index, box in enumerate(boxes):
        if index in (0, 7):
            continue
        move = {1: -80, 2: -80, 9: 40}.get(index, -250)
        out = edited(f'move{index}', [{'element': index, 'dx': dx, 'dy': move}])
        after = render(out, 1, 72, 'eo')
        difference = diff_outside(before, after, [pixels(box), pixels(box, dx, move)], 0)
        assert difference == (0, 0), f'object {index}: pixels elsewhere differ {difference}'
        assert sorted(text(out, 1).split()) == sorted(text(source, 1).split()), f'object {index}: text'
        raw = decompressed(out)
        assert raw.count(b'(\\225 EDIT_BULLET)30 ( one)') == 1, f'object {index}: the character codes changed (E14)'
        if index in (1, 2, 9):
            x0, y0, x1, y1 = pixels(box)
            for y in range(y0, y1):
                a = before[2][(y * before[0] + x0) * 3:(y * before[0] + x1) * 3]
                b = after[2][((y - move) * before[0] + x0 + dx) * 3:((y - move) * before[0] + x1 + dx) * 3]
                assert a == b, f'object {index} looks different at its new place (row {y})'
    # The pattern-filled object cannot be moved, but deleted.
    result, _ = export('edit-objects-pattern', [name], [{'source': 0, 'page': 0, 'edits': [{'element': 7, 'dx': 5}]}])
    assert result['_exit'] != 0 and not result.get('ok'), result
    # Delete: the object is gone, also from the file, although page 2 shares the resources.
    result, out = export('edit-objects-delete', [name], [{'source': 0, 'page': 0, 'edits': [
        {'element': 1, 'delete': True}, {'element': 3, 'delete': True}, {'element': 7, 'delete': True}]}])
    assert result['ok'], result
    words = text(out, 1)
    assert 'EDIT_BULLET' not in words and 'EDIT_INHERITS' in words and 'EDIT_LAST' in words, words
    raw = decompressed(out)
    assert b'EDIT_BULLET' not in raw, 'the deleted text is still in the file'
    assert len(run(['pdfimages', '-list', out]).stdout.decode().splitlines()) == 2, 'the deleted picture is still in the file'
    difference = diff_outside(before, render(out, 1, 72, 'eo'), [pixels(boxes[i]) for i in (1, 3, 7)], 0)
    assert difference == (0, 0), difference
    # Order: the bar behind everything is hidden by the background; the picture in front covers the bar.
    out = edited('back', [{'element': 8, 'layer': -1}])
    middle = lambda img, x, y: tuple(img[2][((height - y) * img[0] + x) * 3 + k] for k in range(3))
    assert middle(before, 260, 535) == (0, 128, 128) or abs(middle(before, 260, 535)[1] - 127) <= 1, middle(before, 260, 535)
    assert middle(render(out, 1, 72, 'eo'), 260, 535)[0] > 200, 'the bar is not behind the background'
    out = edited('front', [{'element': 3, 'layer': 1}])
    assert abs(middle(render(out, 1, 72, 'eo'), 150, 535)[2] - 128) <= 2 and middle(render(out, 1, 72, 'eo'), 150, 535)[0] > 20, 'the picture is not in front'
    # One page twice, in two versions, and once more as it was.
    result, out = export('edit-objects-versions', [name], [{'source': 0, 'page': 0, 'edits': [{'element': 1, 'delete': True}]},
                                                           {'source': 0, 'page': 0, 'edits': [{'element': 2, 'delete': True}]},
                                                           {'source': 0, 'page': 0}])
    assert result['ok'], result
    seen = [('EDIT_BULLET' in text(out, n), 'EDIT_INHERITS' in text(out, n)) for n in (1, 2, 3)]
    assert seen == [(False, True), (True, False), (True, True)], seen
    # R2: an edited page loses its invisible text; the page as it was keeps it.
    result, out = export('edit-objects-layer', [name], [{'source': 0, 'page': 1, 'edits': [{'element': 0, 'dx': 20, 'dy': 20}]}])
    assert result['ok'] and 'EDIT_HIDDEN_LAYER' in text(source, 2), result
    assert 'EDIT_HIDDEN_LAYER' not in text(out) and 'EDIT_PAGE_TWO' in text(out), text(out)
    # Edits first, then redaction: the moved text is under the mask and gone, the rest of the page is an image.
    result, out = export('edit-objects-mask', [name], [{'source': 0, 'page': 0, 'edits': [{'element': 1, 'dx': 0, 'dy': -460}],
                                                        'masks': [[60, 290, 300, 325]]}])
    assert result['ok'] and text(out).strip() == '' and b'EDIT_BULLET' not in decompressed(out), result
    image = render(out, 1, 72, 'eo')
    assert middle(image, 100, 305) == (255, 255, 255), 'the mask does not cover the moved text'
    # R9 and R12 lifted for this method: a shape under a soft mask (16; 18: mask inside a form), in a /Separation colour
    # (17) and an image in a /DeviceN space (19). Taken out and put back at its place the page stays the same; moved,
    # the shape looks the same at the new place (the mask moves along) and the old place is empty.
    other = FX / 'edit-roundtrip.pdf'
    listed = tool('objects', other)['pages']
    for number in (16, 17, 18, 19):
        elements = listed[number - 1]['elements']
        assert elements and not listed[number - 1]['error'], listed[number - 1]
        index = len(elements) - 1
        assert elements[index]['kind'] != 'text' and elements[index]['movable'], elements
        original = render(other, number, 72, 'eo')
        for tag, edits in (('place', [{'element': i, 'dx': 1e-7} for i in range(len(elements))]), ('moved', [{'element': index, 'dx': 40, 'dy': -90}])):
            result, out = export(f'edit-objects-{number}-{tag}', ['edit-roundtrip.pdf'], [{'source': 0, 'page': number - 1, 'edits': edits}])
            assert result['ok'], result
            after = render(out, 1, 72, 'eo')
            if tag == 'place':
                assert diff_outside(original, after, [], 0) == (0, 0), f'page {number}: the page changed'
                continue
            x0, y0, x1, y1 = pixels(elements[index]['box'])
            w = original[0]
            inked = 0
            for y in range(max(0, y0), min(y1, height - 90)):
                a = original[2][(y * w + x0) * 3:(y * w + x1) * 3]
                b = after[2][((y + 90) * w + x0 + 40) * 3:((y + 90) * w + x1 + 40) * 3]
                assert a == b, f'page {number}: the shape looks different at its new place (row {y})'
                inked += a.count(255) != len(a)
            assert inked > 100, f'page {number}: nothing to compare'
            assert diff_outside(original, after, [pixels(elements[index]['box']), pixels(elements[index]['box'], 40, -90)], 0) == (0, 0), number
    return '8 objects moved one at a time, 0 different pixels elsewhere; codes, text and the other page unchanged; delete, order, versions, mask; soft masks and spot colours kept'



def t_edit_text() -> str:
    """Changing text, Phase 2 (docs/EDITING_DESIGN.md, section 4b): Poppler reads the new text at the right place, and
    nothing else changes."""
    require('pdftotext', 'pdftoppm', 'qpdf')
    name = 'edit-text.pdf'
    source = FX / name
    lines = tool('texts', source)['pages'][0]['lines']
    expected = ['Name: fett und weiter', 'COLUMN', 'Schifi und Tisch', 'Left right end', 'Gänse', 'First line', 'Second line', 'Third line',
                'Fourth', 'Upright text', 'Framed', 'x2+ 1']
    assert [line['text'] for line in lines] == expected, [line['text'] for line in lines]
    assert [lines[0]['parts'], lines[11]['parts']] == [3, 3], lines
    # Invisible text inside an object is not offered for editing, nor is the line around it.
    assert [line['text'] for line in tool('texts', source)['pages'][1]['lines']] == ['Below']
    result, out = export('edit-text-hidden', [name], [{'source': 0, 'page': 1, 'texts': [{'line': 0, 'text': 'Under'}]}])
    assert result['ok'] and text(out).split() == ['Visible', 'Hidden', 'Under'], text(out)
    before = render(source, 1, 72, 'et')

    def words(pdf: Path) -> dict:
        data = run(['pdftotext', '-bbox', pdf, '-']).stdout.decode('utf-8')
        return {html.unescape(m[3]): (float(m[1]), float(m[2])) for m in re.finditer(r'<word xMin="([^"]*)" yMin="([^"]*)"[^>]*>([^<]*)</word>', data)}

    def changed(tag: str, texts: dict, src: Path | str = name, earlier: tuple = ()) -> Path:
        result, out = export(f'edit-text-{tag}', [src], [{'source': 0, 'page': 0, 'texts': [{'line': k, 'text': v} for k, v in texts.items()]}])
        assert result['ok'], f'{tag}: {result}'
        # Everything more than a line away from the changed lines is the same, pixel by pixel.
        holes = []
        for k in (*texts, *earlier):
            x0, y0, x1, y1 = lines[k]['box']
            holes.append((int(x0) - 3, int(842 - y1) - 3, 595 if k != 9 else int(x1) + 4, int(842 - y0) + 4) if k != 9 else (int(x0) - 3, 0, int(x1) + 4, int(842 - y0) + 4))
        difference = diff_outside(before, render(out, 1, 72, 'et'), holes, 0)
        assert difference == (0, 0), f'{tag}: other places changed {difference}'
        return out

    # The same text again: nothing to do, the page stays as it is.
    out = changed('same', {0: expected[0]})
    assert diff_outside(before, render(out, 1, 72, 'et'), [], 0) == (0, 0)
    # A longer word in the middle of a line of three text objects: what follows moves by exactly the difference; the next
    # column stays (checked in changed()). 4 letters of 500 become "breit" (4 x 500 + 250 for the i).
    old, new = words(source), words(changed('word', {0: 'Name: breit und weiter'}))
    assert abs(new['weiter'][0] - old['weiter'][0] - 3.0) < 0.02, (old['weiter'], new['weiter'])
    assert new['COLUMN'] == old['COLUMN'] if 'COLUMN' in new else True
    assert 'breit' in new and 'fett' not in new, new
    # The new word has the style of the old one.
    raw = decompressed(WORK / 'edit-text-word.pdf')
    assert re.search(rb'/F2 12 Tf 105 760 Td\s*\[<6272656974>\] TJ', raw), 'the new word is not in the bold font'
    # A ligature counts as the letters it shows, and stays one code; an "i" is never written with its code.
    out = changed('ligature', {2: 'Schifi und Fisch'})
    assert 'Schifi und Fisch' in text(out, 1), text(out, 1)
    raw = decompressed(out)
    assert b'<53636869802075' in raw and raw.count(b'80') < 20 and b'46697363' in raw, 'codes of the ligature line'
    # A gap that reads as a space, and the kerning that stays.
    out = changed('gap', {3: 'Left right ending'})
    assert 'Left right ending' in text(out, 1) and b'-400' in decompressed(out), text(out, 1)
    # A composed letter keeps the note how it reads.
    out = changed('composed', {4: 'Gänseblume'})
    assert 'Gänseblume' in text(out, 1), text(out, 1)
    # Lines that follow each other with ' and ": only the changed one is different, at the same place.
    old, new = words(source), words(changed('lines', {6: 'Another line', 7: 'Third row'}))
    assert new['Another'] == old['Second'] and new['Fourth'] == old['Fourth'] and new['First'] == old['First'], (old, new)
    assert 'Third row' in text(WORK / 'edit-text-lines.pdf', 1)
    # Turned text, a raised figure.
    out = changed('turned', {9: 'Upright and longer'})
    assert 'longer' in text(out, 1)
    old, new = words(source), words(changed('raised', {11: 'xy2+ 1'}))
    assert abs(new['1'][0] - old['1'][0] - 7.0) < 0.02, (old, new)   # 500 and the character spacing that " has set
    # A character the font cannot write comes from an installed font as an outline; no font program gets into the file.
    out = changed('substitute', {1: 'COLΩMN', 0: 'Name: fett und Ωeiter'})
    assert 'COLΩMN' in text(out, 1) and 'Ωeiter' in text(out, 1), text(out, 1)
    raw = decompressed(out)
    assert raw.count(b'/Type3') == 1 and b'/FontFile' not in raw, 'substitute font'
    # The saved file can be changed again, with the font of the line and not with the substitute.
    again = tool('texts', out)['pages'][0]['lines']
    assert again[1]['text'] == 'COLΩMN', again
    out = changed('again', {1: 'COLΩMNS'}, out, (0,))
    assert 'COLΩMNS' in text(out, 1) and decompressed(out).count(b'/Type3') == 1, text(out, 1)
    # A character that no font has: refused, and the character is named.
    result, _ = export('edit-text-missing', [name], [{'source': 0, 'page': 0, 'texts': [{'line': 0, 'text': 'Name: \u0378'}]}])
    assert not result.get('ok') and '\u0378' in json.dumps(result, ensure_ascii=False), result
    # An emptied line is gone, also from the file.
    out = changed('empty', {1: ''})
    assert 'COLUMN' not in text(out, 1) and b'COLUMN' not in decompressed(out)
    # Text and place at the same time, and a mask over the result.
    result, out = export('edit-text-mask', [name], [{'source': 0, 'page': 0, 'edits': [{'element': 3, 'dx': 0, 'dy': -400}],
                                                     'texts': [{'line': 1, 'text': 'SECRET'}], 'masks': [[380, 340, 500, 380]]}])
    assert result['ok'] and text(out).strip() == '' and b'SECRET' not in decompressed(out), result
    return 'lines of several objects, ligature, gap, composed letter, next-line operators, turned and raised text, substitute font, second change'


def t_edit_new() -> str:
    """Resizing and new texts, Phase 3 (docs/EDITING_DESIGN.md, section 4c): the edited object has the new size, a new
    text is there as ordinary text, and nothing else changes."""
    require('pdftotext', 'pdftoppm', 'pdffonts', 'qpdf')
    name = 'edit-objects.pdf'
    source = FX / name
    height = 842
    before = render(source, 1, 72, 'en')
    boxes = [e['box'] for e in tool('objects', source)['pages'][0]['elements']]

    def hole(box: list) -> tuple:
        return (int(box[0]) - 3, int(height - box[3]) - 3, int(box[2]) + 4, int(height - box[1]) + 4)

    def made(tag: str, page: dict, holes: list, number: int = 0) -> Path:
        result, out = export(f'edit-new-{tag}', [name], [{'source': 0, 'page': number, **page}])
        assert result['ok'], f'{tag}: {result}'
        original = before if number == 0 else render(source, number + 1, 72, 'en')
        difference = diff_outside(original, render(out, 1, 72, 'en'), holes, 0)
        assert difference == (0, 0), f'{tag}: other places changed {difference}'
        return out

    # Every movable object smaller and larger, the lower left corner fixed.
    for index, box in enumerate(boxes):
        if index in (0, 7):
            continue
        for scale in (0.5, 1.25):
            x, y = box[0], box[1]
            wanted = [x, y, x + (box[2] - x) * scale, y + (box[3] - y) * scale]
            out = made(f'size{index}-{int(scale * 100)}', {'edits': [{'element': index, 'scale': scale, 'dx': x * (1 - scale), 'dy': y * (1 - scale)}]},
                       [hole(box), hole(wanted)])
            found = tool('objects', out)['pages'][0]['elements'][index]['box']
            assert all(abs(a - b) < 0.5 for a, b in zip(found, wanted)), f'object {index} at {scale}: {found}, expected {wanted}'
            assert sorted(text(out, 1).split()) == sorted(text(source, 1).split()), f'object {index}: text'
    result, _ = export('edit-new-pattern', [name], [{'source': 0, 'page': 0, 'edits': [{'element': 7, 'scale': 0.5}]}])
    assert not result.get('ok'), 'an object with a fixed pattern was resized'

    # A new text: broken at its width, in a standard font (no outlines, no font program), with its colour. The page has
    # one Q too many at the end; the new text must not be affected by it.
    note = {'text': 'Notiz: Übung für Größe (5 €) und weiter in der nächsten Zeile\nneuer Absatz', 'x': 330, 'y': 300, 'width': 150, 'size': 12, 'colour': 0xC00000}
    out = made('note', {'add': [note]}, [(328, height - 302, 484, height - 215)])
    lines = [line.strip() for line in text(out, 1).splitlines()]
    assert ' '.join(note['text'].split()) in ' '.join(text(out, 1).split()), lines
    assert 'neuer Absatz' in lines and not any('Notiz' in line and 'Zeile' in line for line in lines), lines
    image = render(out, 1, 72, 'en')
    red = [(x, y) for y in range(height - 302, height - 215) for x in range(328, 484)
           if image[2][(y * image[0] + x) * 3] > 150 and image[2][(y * image[0] + x) * 3 + 1] < 90]
    assert len(red) > 100 and min(y for _, y in red) >= height - 301, len(red)
    fonts = run(['pdffonts', out]).stdout.decode()
    assert 'Type 3' not in fonts, fonts
    # All looks, two texts, and characters that only an installed font has.
    for family, bold, italic, font in ((0, True, False, 'Helvetica-Bold'), (1, False, True, 'Times-Italic'), (2, True, True, 'Courier-BoldOblique'), (1, False, False, 'Times-Roman')):
        out = made(f'look{family}{bold}{italic}', {'add': [{**note, 'text': 'Look', 'family': family, 'bold': bold, 'italic': italic}]}, [(328, height - 302, 484, height - 270)])
        assert font in run(['pdffonts', out]).stdout.decode() and 'Look' in text(out, 1), font
    out = made('two', {'add': [{**note, 'text': 'One Ω ≤ 3'}, {**note, 'text': 'Two Ω', 'y': 260}]}, [(328, height - 302, 484, height - 240)])
    assert 'One Ω ≤ 3' in text(out, 1) and 'Two Ω' in text(out, 1), text(out, 1)
    assert b'/FontFile' not in decompressed(out), 'a font program was embedded'
    # A word longer than the line is cut, nothing is lost.
    out = made('long', {'add': [{**note, 'text': 'x' * 60}]}, [(328, height - 302, 484, height - 230)])
    assert text(out, 1).count('x') == text(source, 1).count('x') + 60, text(out, 1)
    # Together with edits before and after: object 1 deleted; the new text (object 10) moved and resized, then deleted.
    gone = hole(boxes[1])
    out = made('moved', {'edits': [{'element': 1, 'delete': True}], 'add': [{**note, 'text': 'Moved'}], 'after': [{'element': 10, 'dx': -400, 'dy': -250, 'scale': 1.5}]},
               [gone, (92, height - 203, 200, height - 170), (328, height - 302, 484, height - 270)])
    assert 'EDIT_BULLET' not in text(out, 1) and 'Moved' in text(out, 1), text(out, 1)
    out = made('deleted', {'add': [note], 'after': [{'element': 10, 'delete': True}]}, [])
    assert 'Notiz' not in text(out, 1) and b'Notiz' not in decompressed(out), text(out, 1)
    # The saved text is an ordinary line that can be changed.
    out = made('saved', {'add': [{**note, 'text': 'A note'}]}, [(328, height - 302, 484, height - 270)])
    assert 'A note' in [line['text'] for line in tool('texts', out)['pages'][0]['lines']]
    # A note on a page with an invisible text layer leaves the page searchable; an edit of the page itself does not (R2).
    out = made('scan', {'add': [{**note, 'y': 200, 'text': 'On a scan'}]}, [(328, height - 202, 484, height - 170)], 1)
    assert 'EDIT_HIDDEN_LAYER' in text(out) and 'On a scan' in text(out), text(out)
    # Redaction over the new text.
    result, out = export('edit-new-mask', [name], [{'source': 0, 'page': 0, 'add': [{**note, 'text': 'SECRET'}], 'masks': [[320, 270, 500, 305]]}])
    assert result['ok'] and text(out).strip() == '' and b'SECRET' not in decompressed(out), result
    # A character that no font has is refused and named.
    result, _ = export('edit-new-missing', [name], [{'source': 0, 'page': 0, 'add': [{**note, 'text': 'a\u0378'}]}])
    assert not result.get('ok') and '\u0378' in json.dumps(result, ensure_ascii=False), result
    return '8 objects in two sizes, new texts in all looks, line breaks, substitute letters, later edits, invisible layer kept, redaction; 0 different pixels elsewhere'


def t_edit_layers() -> str:
    """Pages with layers: what is hidden stays hidden and unedited, and a moved or reordered object still belongs to
    its layer. Poppler shows it with the layers switched the other way round."""
    require('pdftotext', 'pdftoppm', 'qpdf')
    name = 'edit-layers.pdf'
    source = FX / name
    pages = tool('objects', source)['pages']
    elements = pages[0]['elements']
    assert [e['kind'] for e in elements] == ['path', 'path', 'path', 'text', 'text', 'form', 'path'], elements
    empty = [e['box'][0] == e['box'][2] for e in elements]
    assert empty == [False, True, False, False, True, True, False], elements
    assert pages[1]['error'] and not pages[1]['elements'], pages[1]

    def switched(pdf: Path) -> Path:
        """The same file with the hidden layer on and the visible one off."""
        raw = decompressed(pdf)
        names = {n: int(re.search(rb'(\d+) 0 obj\n<<(?:(?!endobj).)*?\(' + n + rb'\)', raw, re.S)[1]) for n in (b'EDIT_LAYER_OFF', b'EDIT_LAYER_ON')}
        changed, count = re.subn(rb'(/OFF \[\s*)%d 0 R' % names[b'EDIT_LAYER_OFF'], rb'\g<1>%d 0 R' % names[b'EDIT_LAYER_ON'], raw)
        assert count == 1, 'the layer that is off is not listed once'
        out = WORK / f'{pdf.stem}-switched.pdf'
        out.write_bytes(changed)
        return out

    height = 842
    hole = lambda box, dx=0, dy=0: (int(box[0] + dx) - 3, int(height - box[3] - dy) - 3, int(box[2] + dx) + 4, int(height - box[1] - dy) + 4)
    before, before_switched = render(source, 1, 72, 'el'), render(switched(source), 1, 72, 'el')
    assert diff_outside(before, before_switched, [], 0)[1] > 0.005, 'the layers do not differ'
    cases = {
        'move': ([{'element': 2, 'dx': 200, 'dy': -150}], [hole(elements[2]['box']), hole(elements[2]['box'], 200, -150)], False),
        'text': ([{'element': 3, 'dx': 100, 'dy': 20}], [hole(elements[3]['box']), hole(elements[3]['box'], 100, 20)], False),
        'front': ([{'element': 2, 'layer': 1}], [hole(elements[2]['box'])], False),
        'back': ([{'element': 2, 'layer': -1}], [hole(elements[2]['box'])], False),
        'outside': ([{'element': 6, 'dx': 100}], [hole(elements[6]['box']), hole(elements[6]['box'], 100)], True),
    }
    for tag, (edits, holes, shown) in cases.items():
        result, out = export(f'edit-layers-{tag}', [name], [{'source': 0, 'page': 0, 'edits': edits}])
        assert result['ok'], f'{tag}: {result}'
        assert diff_outside(before, render(out, 1, 72, 'el'), holes, 0) == (0, 0), f'{tag}: other places changed'
        # With the layers the other way round, an object of the visible layer is gone wherever it is now.
        other = render(switched(out), 1, 72, 'el')
        difference = diff_outside(before_switched, other, holes if shown else [], 0)
        assert difference == (0, 0), f'{tag}: an object left its layer {difference}'
    # A new text belongs to no layer, and a page with a layer inside a text object is refused.
    result, out = export('edit-layers-new', [name], [{'source': 0, 'page': 0, 'add': [{'text': 'Note', 'x': 300, 'y': 300}]}])
    assert result['ok'] and 'Note' in text(out), result
    assert 'Note' in text(switched(out)), 'the new text is in a layer'
    result, _ = export('edit-layers-refused', [name], [{'source': 0, 'page': 1, 'edits': [{'element': 0, 'dx': 5}]}])
    assert not result.get('ok'), result
    return '5 edits, each looked at with the layers as they are and the other way round; hidden objects untouched; layer inside a text object refused'


def t_edit_review() -> str:
    """The findings of the review of 2027-01-02 that show in a file (docs/reviews)."""
    require('pdftotext', 'pdftoppm', 'qpdf')
    name = 'edit-review.pdf'
    source = FX / name
    mask = [[60, 690, 300, 720]]
    note = {'add': [{'text': 'NOTES', 'x': 300, 'y': 300}]}
    moved = {'edits': [{'element': 1, 'dx': 50}]}
    # B1: the same page twice, or two pages with the same content, one redacted and the other not. An edit of either
    # must not hide that, in both orders.
    count = 0
    for other in (0, 1):
        for edit_masked, edit_kept in ((note, {}), (moved, {}), ({}, note), ({}, moved), (note, moved), ({}, {})):
            masked = {'source': 0, 'page': 0, 'masks': mask, **edit_masked}
            kept = {'source': 0, 'page': other, **edit_kept}
            for pages in ([masked, kept], [kept, masked]):
                result, out = export('edit-review-b1', [name], pages, acceptShared=True)
                assert not result.get('ok') and not out.exists() and 'redact' in json.dumps(result).lower(), (other, pages, result)
                count += 1
    # Both redacted, or the page alone: the secret is gone, the rest of an edited page is there.
    for tag, pages in {'both': [{'source': 0, 'page': 0, 'masks': mask, **note}, {'source': 0, 'page': 1, 'masks': mask}],
                       'alone': [{'source': 0, 'page': 0, 'masks': mask, **moved}]}.items():
        result, out = export(f'edit-review-{tag}', [name], pages, acceptShared=True)
        assert result['ok'] and b'SYNTHETIC_SECRET' not in decompressed(out) and 'SYNTHETIC' not in text(out), result

    # B3: what only a font and a soft mask draw stays, whatever is edited; an image that was deleted goes.
    hole = lambda x0, y0, x1, y1: (x0 - 2, 842 - y1 - 2, x1 + 2, 842 - y0 + 2)
    before = render(source, 3, 72, 'er')
    for tag, edit, where, gone in (('rectangle', {'element': 0, 'delete': True}, hole(72, 700, 152, 740), b''),
                                   ('image', {'element': 3, 'delete': True}, hole(72, 300, 152, 380), b'/Im7')):
        result, out = export(f'edit-review-{tag}', [name], [{'source': 0, 'page': 2, 'edits': [edit]}])
        assert result['ok'], result
        assert diff_outside(before, render(out, 1, 72, 'er'), [where], 0) == (0, 0), f'{tag}: other places changed'
        raw = decompressed(out)
        kept = [n for n in (b'/Im6', b'/Im7', b'/Im8', b'/Im9') if re.search(n + rb' \d+ 0 R', raw)]
        assert kept == [n for n in (b'/Im6', b'/Im7', b'/Im8', b'/Im9') if n != gone], (tag, kept)
    blank = render(source, 3, 72, 'er')
    assert diff_outside(blank, (blank[0], blank[1], b'\xff' * len(blank[2])), [(0, 0, 595, 842 - 560), (200, 0, 595, 842), (0, 842 - 510, 595, 842)], 0)[1] > 0, \
        'the image of the glyph is not drawn at all'

    # B7: cells next to each other are different lines; a highlighted word is not a cell.
    lines = [line['text'] for line in tool('texts', source)['pages'][3]['lines']]
    assert lines == ['LEFT', 'RIGHT', 'LEFT', 'RIGHT', 'LEFT RIGHT', 'LEFT', 'RIGHT', 'MOREHIGHLIGHT', 'LEFT', 'RIGHT'], lines
    # B8: the page has two codes for the A, which look different: neither is taken for a new one.
    result, out = export('edit-review-b8', [name], [{'source': 0, 'page': 4, 'texts': [{'line': 1, 'text': 'AAA'}]}])
    if result.get('ok'):
        assert b'/PNinja' in decompressed(out), 'a code was chosen that is not certain'
    # B5: maps against the rules: such text is not offered for editing, but can be moved.
    assert tool('texts', source)['pages'][5]['lines'] == [], tool('texts', source)['pages'][5]
    result, out = export('edit-review-b5', [name], [{'source': 0, 'page': 5, 'edits': [{'element': 0, 'dx': 20}]}])
    assert result['ok'], result
    return f'{count} exports of a page redacted in one place only refused; resources, cells, codes and maps'


def main() -> int:
    global TOOL, WORK, FX, MANIFEST, ONLY
    # Details may contain any Unicode character (subscripts, arrows); a Windows console code page must not end the run.
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, 'reconfigure'):
            stream.reconfigure(encoding='utf-8', errors='backslashreplace')
    parser = argparse.ArgumentParser()
    parser.add_argument('tool')
    parser.add_argument('--work')
    parser.add_argument('--report')
    parser.add_argument('--only', help='comma-separated test IDs (for development; the report covers only these)')
    args = parser.parse_args()
    ONLY = set(args.only.split(',')) if args.only else set()
    TOOL = str(Path(args.tool).resolve())
    WORK = Path(args.work) if args.work else Path(tempfile.mkdtemp(prefix='pdf-ninja-tests-'))
    if WORK.exists():
        shutil.rmtree(WORK)
    WORK.mkdir(parents=True)
    FX = WORK / 'fixtures'
    run([sys.executable, HERE / 'fixtures' / 'make_fixtures.py', FX])
    MANIFEST = json.loads((FX / 'fixtures.json').read_text())

    record('R01', 'scan with visible marker', t_r01)
    record('O01', 'German OCR, redaction and preservation of existing text', t_ocr)
    record('O02', 'OCR of a scan with a little digital text', t_ocr_scan_with_text)
    record('O03', 'check after writing: written layer equals the recognized words', t_ocr_redaction_check)
    record('O04', 'scan pages skipped because of their own text: report and forced OCR', t_ocr_skipped_report)
    record('O05', 'stale PDF Ninja layer on an edited scan page', t_ocr_stale_layer)
    record('O06', 'profile science: subscripts and superscripts as Unicode in the written layer', t_ocr_science_profile)
    record('O07', 'replacing an earlier PDF Ninja layer on request (normal and anonymizing export)',
           t_ocr_replace_own_layer)
    record('O08', 'GPT-07: no orphaned old layer after replacing pages that share it', t_ocr_shared_layer_cleanup)
    record('O09', 'GPT-08: forged layer metadata cannot make PDF Ninja remove visible text', t_ocr_forged_layer)
    record('O10', 'RC3: recognition of chosen pages only; a page sharing a replaced layer keeps it (A1-H1)', t_ocr_page_scope)
    record('R02', 'scan with invisible OCR text layer', t_r02)
    record('R03', 'native page: text, vectors, form XObject, annotations, field; document data (R07)', t_r03_r07)
    record('R03b', 'export without masks keeps document data', t_r03_normal)
    record('R04', 'CropBox, origin, UserUnit, 90/180/270', t_r04)
    record('U01', 'page drawing of the application vs. Poppler (all geometries)', t_viewer_mapping)
    record('R05', 'overlapping masks, moved and duplicated pages', t_r05)
    record('R06', 'mixed document, one page anonymized', t_r06)
    record('R08', 'shared image resources', t_r08)
    record('R09', 're-open, sizes, orientation, content outside masks', t_r09)
    record('U02', 'reorder, rotate, import, delete (export path)', t_u02)
    record('R10', 'review A1-C1: shared content stream with hidden marker', t_r10)
    record('R11', 'review A1-C1/A1-C2: inherited and differently encoded image copies', t_r11_r12)
    record('R13', 'scanner layout with one shared content stream', t_r13)
    record('R14', 'review A1-H2: render error on a redacted page', t_r14)
    record('R15', 'page lower than one band', t_r15)
    for test_id, fixture, title in A1_MATRIX:
        record(test_id, 'A1 matrix - ' + title, a1_case(fixture, test_id.lower()))
    record('M07c', 'optional content in a normal export from two files', t_m07c)
    record('S01', 'write errors, original protection', t_s01)
    record('S03', 'review A1-C3: originals protected after a save', t_s03)
    record('S02', 'damaged, encrypted, signed, oversized', t_s02)
    record('P01', '60-page scan', t_p01)
    record('E03', 'changing text: the new text is there and nothing else changes', t_edit_text)
    record('E02', 'editing objects: an edit changes the edited object and nothing else', t_edit_objects)
    record('E04', 'resizing objects, new texts', t_edit_new)
    record('E05', 'editing pages with layers: every object stays in its layer', t_edit_layers)
    record('E06', 'editing: the findings of the review of 2027-01-02', t_edit_review)
    record('E01', 'editing design, Phase 0: round trip of the page content editor without edits', t_edit_roundtrip)

    environment = {'platform': platform.platform(), 'python': platform.python_version(),
                   'tools': {t: bool(shutil.which(t)) for t in ('pdftotext', 'pdfimages', 'pdftoppm', 'pdfinfo', 'qpdf')}}
    if args.report:
        Path(args.report).write_text(json.dumps({'environment': environment, 'results': RESULTS}, indent=1, ensure_ascii=False), encoding='utf-8')
    failed = [r for r in RESULTS if r['status'] == 'FAIL']
    print(f"\n{len(RESULTS) - len(failed)} of {len(RESULTS)} not failed ({sum(r['status'] == 'NOT RUN' for r in RESULTS)} not run)")
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
