#!/usr/bin/env python3
"""Generates the synthetic test PDFs of PDF Ninja. Standard library only; writes nothing but the given folder.

Every fixture contains only invented markers such as TEST_NAME_9A_XYZ and TEST_GRADE_123 - never real data.
A manifest (fixtures.json) lists, per fixture and page, the boxes of the markers in the default user space of
the page, so the tests can place masks exactly over them.

    python make_fixtures.py <output folder>
"""
from __future__ import annotations

import json
import random
import sys
import zlib
from pathlib import Path

# ---------------------------------------------------------------------------------------------------------------
# A small PDF writer
# ---------------------------------------------------------------------------------------------------------------


def pdf_string(text: str) -> bytes:
    data = text.encode('latin-1')
    return b'(' + data.replace(b'\\', b'\\\\').replace(b'(', b'\\(').replace(b')', b'\\)') + b')'


class PDF:
    def __init__(self) -> None:
        self.objects: dict[int, bytes] = {}
        self.next = 1

    def reserve(self) -> int:
        n = self.next
        self.next += 1
        return n

    def add(self, body: bytes) -> int:
        n = self.reserve()
        self.objects[n] = body
        return n

    def set(self, n: int, body: bytes) -> None:
        self.objects[n] = body

    @staticmethod
    def stream(dictionary: bytes, data: bytes, compress: bool = True) -> bytes:
        if compress:
            data = zlib.compress(data, 9)
            dictionary += b' /Filter /FlateDecode'
        return b'<< ' + dictionary + b' /Length ' + str(len(data)).encode() + b' >>\nstream\n' + data + b'\nendstream'

    def serialize(self, root: int, info: int | None = None, header: bytes = b'%PDF-1.7\n%\xe2\xe3\xcf\xd3\n') -> bytes:
        out = bytearray(header)
        offsets = {}
        for n in sorted(self.objects):
            offsets[n] = len(out)
            out += f'{n} 0 obj\n'.encode() + self.objects[n] + b'\nendobj\n'
        xref = len(out)
        size = max(self.objects) + 1
        out += f'xref\n0 {size}\n0000000000 65535 f \n'.encode()
        for n in range(1, size):
            out += (f'{offsets[n]:010d} 00000 n \n' if n in offsets else '0000000000 00000 f \n').encode()
        trailer = f'<< /Size {size} /Root {root} 0 R'.encode()
        if info:
            trailer += f' /Info {info} 0 R'.encode()
        out += b'trailer\n' + trailer + b' >>\nstartxref\n' + str(xref).encode() + b'\n%%EOF\n'
        return bytes(out)


def incremental_update(base: bytes, objects: dict[int, bytes], root: int, size: int, info: int | None = None) -> bytes:
    """Appends a classic incremental update (ISO 32000-2, 7.5.6) that replaces the given objects."""
    prev = int(base.rsplit(b'startxref', 1)[1].split()[0])
    out = bytearray(base)
    offsets = {}
    for n in sorted(objects):
        offsets[n] = len(out)
        out += f'{n} 0 obj\n'.encode() + objects[n] + b'\nendobj\n'
    xref = len(out)
    out += b'xref\n'
    for n in sorted(objects):
        out += f'{n} 1\n{offsets[n]:010d} 00000 n \n'.encode()
    trailer = f'<< /Size {size} /Root {root} 0 R /Prev {prev}'.encode()
    if info:
        trailer += f' /Info {info} 0 R'.encode()
    out += b'trailer\n' + trailer + b' >>\nstartxref\n' + str(xref).encode() + b'\n%%EOF\n'
    return bytes(out)


# ---------------------------------------------------------------------------------------------------------------
# A tiny bitmap font for markers inside scanned images (5 x 7 pixels per character)
# ---------------------------------------------------------------------------------------------------------------

FONT = {
    'A': ['01110', '10001', '10001', '11111', '10001', '10001', '10001'],
    'B': ['11110', '10001', '10001', '11110', '10001', '10001', '11110'],
    'C': ['01111', '10000', '10000', '10000', '10000', '10000', '01111'],
    'D': ['11110', '10001', '10001', '10001', '10001', '10001', '11110'],
    'E': ['11111', '10000', '10000', '11110', '10000', '10000', '11111'],
    'F': ['11111', '10000', '10000', '11110', '10000', '10000', '10000'],
    'H': ['10001', '10001', '10001', '11111', '10001', '10001', '10001'],
    'I': ['01110', '00100', '00100', '00100', '00100', '00100', '01110'],
    'K': ['10001', '10010', '10100', '11000', '10100', '10010', '10001'],
    'U': ['10001', '10001', '10001', '10001', '10001', '10001', '01110'],
    'V': ['10001', '10001', '10001', '10001', '10001', '01010', '00100'],
    'W': ['10001', '10001', '10001', '10101', '10101', '11011', '10001'],
    '4': ['00010', '00110', '01010', '10010', '11111', '00010', '00010'],
    '5': ['11111', '10000', '11110', '00001', '00001', '10001', '01110'],
    '6': ['00110', '01000', '10000', '11110', '10001', '10001', '01110'],
    '8': ['01110', '10001', '10001', '01110', '10001', '10001', '01110'],
    'G': ['01111', '10000', '10000', '10011', '10001', '10001', '01111'],
    'L': ['10000', '10000', '10000', '10000', '10000', '10000', '11111'],
    'M': ['10001', '11011', '10101', '10101', '10001', '10001', '10001'],
    'N': ['10001', '11001', '10101', '10011', '10001', '10001', '10001'],
    'O': ['01110', '10001', '10001', '10001', '10001', '10001', '01110'],
    'P': ['11110', '10001', '10001', '11110', '10000', '10000', '10000'],
    'R': ['11110', '10001', '10001', '11110', '10100', '10010', '10001'],
    'S': ['01111', '10000', '10000', '01110', '00001', '00001', '11110'],
    'T': ['11111', '00100', '00100', '00100', '00100', '00100', '00100'],
    'X': ['10001', '10001', '01010', '00100', '01010', '10001', '10001'],
    'Y': ['10001', '10001', '01010', '00100', '00100', '00100', '00100'],
    'Z': ['11111', '00001', '00010', '00100', '01000', '10000', '11111'],
    '_': ['00000', '00000', '00000', '00000', '00000', '00000', '11111'],
    '0': ['01110', '10001', '10011', '10101', '11001', '10001', '01110'],
    '1': ['00100', '01100', '00100', '00100', '00100', '00100', '01110'],
    '2': ['01110', '10001', '00001', '00010', '00100', '01000', '11111'],
    '3': ['11110', '00001', '00001', '01110', '00001', '00001', '11110'],
    '7': ['11111', '00001', '00010', '00100', '01000', '01000', '01000'],
    '9': ['01110', '10001', '10001', '01111', '00001', '00001', '01110'],
    ' ': ['00000'] * 7,
}


class Gray:
    """8-bit grayscale raster with a paper-like background."""

    def __init__(self, width: int, height: int, background: int = 246) -> None:
        self.w, self.h = width, height
        self.rows = [bytearray([background]) * width for _ in range(height)]

    def rect(self, x: int, y: int, w: int, h: int, value: int) -> None:
        for yy in range(max(0, y), min(self.h, y + h)):
            row = self.rows[yy]
            x0, x1 = max(0, x), min(self.w, x + w)
            row[x0:x1] = bytes([value]) * (x1 - x0)

    def text(self, x: int, y: int, text: str, scale: int, value: int = 20) -> tuple[int, int, int, int]:
        """Draws text, returns the pixel box (x, y, w, h)."""
        cx = x
        for ch in text:
            glyph = FONT[ch]
            for gy, line in enumerate(glyph):
                for gx, bit in enumerate(line):
                    if bit == '1':
                        self.rect(cx + gx * scale, y + gy * scale, scale, scale, value)
            cx += 6 * scale
        return x, y, cx - x - scale, 7 * scale

    def data(self) -> bytes:
        return b''.join(bytes(r) for r in self.rows)


def scan_page_image(width: int, height: int, markers: list[tuple[str, int, int, int]], seed: int) -> tuple[bytes, list]:
    """A synthetic 'scan': ruled lines, blocks of fake text and the markers. Returns data and marker pixel boxes."""
    img = Gray(width, height)
    for y in range(80, height - 60, 34):
        img.rect(60, y, width - 120, 1, 200)
    state = seed
    for y in range(120, height - 120, 34):
        x = 80
        while x < width - 200:
            state = (state * 1103515245 + 12345) & 0x7FFFFFFF
            w = 20 + state % 60
            img.rect(x, y - 14, w, 10, 90)
            x += w + 12
    boxes = []
    for text, x, y, scale in markers:
        img.rect(x - 6, y - 6, (len(text) * 6 - 1) * scale + 12, 7 * scale + 12, 255)
        boxes.append((text, img.text(x, y, text, scale)))
    return img.data(), boxes


def px_box_to_user(box, img_w, img_h, page_w, page_h, margin_px=3):
    """Pixel box of an image drawn over the whole page [0 0 page_w page_h] -> user space box [x0 y0 x1 y1]."""
    x, y, w, h = box
    sx, sy = page_w / img_w, page_h / img_h
    x0, x1 = (x - margin_px) * sx, (x + w + margin_px) * sx
    y1, y0 = page_h - (y - margin_px) * sy, page_h - (y + h + margin_px) * sy
    return [round(x0, 3), round(y0, 3), round(x1, 3), round(y1, 3)]


def helvetica(pdf: PDF) -> int:
    return pdf.add(b'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>')


def page_tree(pdf: PDF, kids: list[int], pages_ref: int) -> None:
    pdf.set(pages_ref, f'<< /Type /Pages /Kids [{" ".join(f"{k} 0 R" for k in kids)}] /Count {len(kids)} >>'.encode())


# ---------------------------------------------------------------------------------------------------------------
# Fixtures
# ---------------------------------------------------------------------------------------------------------------

A4 = (595.0, 842.0)
SCAN_DPI = 100
SCAN_W, SCAN_H = round(A4[0] / 72 * SCAN_DPI), round(A4[1] / 72 * SCAN_DPI)


def make_scans(out: Path, name: str, pages: int, ocr: bool, manifest: dict) -> None:
    """Scanned pages (one image per page), optionally with an invisible OCR text layer (Tr 3)."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = helvetica(pdf) if ocr else None
    kids, entries = [], []
    for i in range(pages):
        markers = [(f'TEST_NAME_9A_XYZ', 120, 150, 3), (f'TEST_GRADE_123', 120, 900, 3), (f'PAGE_{i + 1:02d}', 600, 60, 2)]
        data, boxes = scan_page_image(SCAN_W, SCAN_H, markers, seed=i + 1)
        image = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Image /Width {SCAN_W} /Height {SCAN_H} /ColorSpace /DeviceGray /BitsPerComponent 8'.encode(), data))
        content = f'q {A4[0]} 0 0 {A4[1]} 0 0 cm /Im0 Do Q\n'
        user_boxes = {}
        for text, box in boxes:
            ub = px_box_to_user(box, SCAN_W, SCAN_H, *A4)
            user_boxes[text] = ub
            if ocr:
                size = (ub[3] - ub[1]) * 0.8
                content += f'BT 3 Tr /F1 {size:.2f} Tf {ub[0] + 3:.2f} {ub[1] + 4:.2f} Td {pdf_string(text).decode("latin-1")} Tj ET\n'
        contents = pdf.add(PDF.stream(b'', content.encode('latin-1')))
        resources = f'<< /XObject << /Im0 {image} 0 R >>' + (f' /Font << /F1 {font} 0 R >>' if ocr else '') + ' >>'
        kids.append(pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources {resources} /Contents {contents} 0 R >>'.encode()))
        entries.append({'markers': user_boxes})
    page_tree(pdf, kids, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / name).write_bytes(pdf.serialize(catalog))
    manifest[name] = {'pages': entries}


def make_native(out: Path, manifest: dict) -> None:
    """Native PDF: text, vectors, a form XObject, annotations, a form field, outline, named destinations, document
    information, XMP metadata, an embedded file and an older revision (incremental update)."""
    pdf = PDF()
    catalog, pages_ref, info = pdf.reserve(), pdf.reserve(), pdf.reserve()
    font = helvetica(pdf)
    page_refs = [pdf.reserve() for _ in range(3)]
    form_xobject = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Form /BBox [0 0 300 40] /Resources << /Font << /F1 %d 0 R >> >>' % font,
                                      b'BT /F1 12 Tf 5 15 Td (TEST_FORM_XOBJECT_55) Tj ET 0 0 1 RG 2 w 0 0 300 40 re S'))
    contents, entries = [], []
    for i in range(3):
        body = (f'BT /F1 14 Tf 72 760 Td (TEST_NAME_9A_XYZ) Tj ET\n'
                f'BT /F1 14 Tf 72 700 Td (TEST_GRADE_123) Tj ET\n'
                f'BT /F1 12 Tf 72 400 Td (KEEP_TEXT_PAGE_{i + 1}) Tj ET\n'
                f'1 0 0 rg 300 300 120 80 re f 0 0 0 RG 3 w 72 260 m 500 220 l S\n'
                f'q 1 0 0 1 72 600 cm /Fx Do Q\n')
        contents.append(pdf.add(PDF.stream(b'', body.encode())))
        entries.append({'markers': {'TEST_NAME_9A_XYZ': [66, 752, 240, 778], 'TEST_GRADE_123': [66, 692, 200, 718],
                                    'TEST_FORM_XOBJECT_55': [70, 598, 375, 642], f'KEEP_TEXT_PAGE_{i + 1}': [66, 393, 230, 414]}})
    widget = pdf.add(f'<< /Type /Annot /Subtype /Widget /FT /Tx /T (Name) /V (TEST_FIELD_VALUE_66) /Rect [72 500 300 525] /P {page_refs[0]} 0 R /F 4 '
                     f'/AP << /N {pdf.add(PDF.stream(f"/Type /XObject /Subtype /Form /BBox [0 0 228 25] /Resources << /Font << /F1 {font} 0 R >> >>".encode(), b"BT /F1 12 Tf 2 7 Td (TEST_FIELD_VALUE_66) Tj ET"))} 0 R >> >>'.encode())
    note = pdf.add(f'<< /Type /Annot /Subtype /Text /Rect [500 750 520 770] /Contents (TEST_COMMENT_44) /T (TEST_AUTHOR_33) /P {page_refs[0]} 0 R >>'.encode())
    link_to_page1 = pdf.add(f'<< /Type /Annot /Subtype /Link /Rect [72 100 200 120] /Border [0 0 0] /Dest [{page_refs[0]} 0 R /XYZ 0 842 0] >>'.encode())
    annots = {0: [widget, note], 1: [link_to_page1], 2: []}
    # An associated file of the (unmasked) page 2: removed by anonymizing exports, kept by normal exports.
    page_af_file = pdf.add(PDF.stream(b'/Type /EmbeddedFile', b'TEST_PAGE_AF_CONTENT_12'))
    page_af = pdf.add(f'<< /Type /Filespec /F (TEST_PAGE_AF_NAME.txt) /EF << /F {page_af_file} 0 R >> >>'.encode())
    for i, ref in enumerate(page_refs):
        annot_entry = f' /Annots [{" ".join(f"{a} 0 R" for a in annots[i])}]' if annots[i] else ''
        af_entry = f' /AF [{page_af} 0 R]' if i == 1 else ''
        pdf.set(ref, f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources << /Font << /F1 {font} 0 R >> /XObject << /Fx {form_xobject} 0 R >> >> /Contents {contents[i]} 0 R{annot_entry}{af_entry} >>'.encode())
    page_tree(pdf, page_refs, pages_ref)
    outline_item = pdf.reserve()
    outlines = pdf.add(f'<< /Type /Outlines /First {outline_item} 0 R /Last {outline_item} 0 R /Count 1 >>'.encode())
    pdf.set(outline_item, f'<< /Title (TEST_OUTLINE_TITLE_22) /Parent {outlines} 0 R /Dest [{page_refs[0]} 0 R /Fit] >>'.encode())
    dests = pdf.add(f'<< /Names [(TEST_DEST_88) [{page_refs[0]} 0 R /Fit]] >>'.encode())
    embedded = pdf.add(PDF.stream(b'/Type /EmbeddedFile', b'TEST_ATTACHMENT_CONTENT_11'))
    filespec = pdf.add(f'<< /Type /Filespec /F (TEST_ATTACHMENT_NAME.txt) /EF << /F {embedded} 0 R >> >>'.encode())
    efnames = pdf.add(f'<< /Names [(TEST_ATTACHMENT_NAME.txt) {filespec} 0 R] >>'.encode())
    xmp = pdf.add(PDF.stream(b'/Type /Metadata /Subtype /XML', b'<x:xmpmeta xmlns:x="adobe:ns:meta/"><dc:creator>TEST_XMP_AUTHOR_77</dc:creator></x:xmpmeta>', compress=False))
    acroform = pdf.add(f'<< /Fields [{widget} 0 R] >>'.encode())
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R /Outlines {outlines} 0 R /Names << /Dests {dests} 0 R /EmbeddedFiles {efnames} 0 R >> /Metadata {xmp} 0 R /AcroForm {acroform} 0 R /PageLabels << /Nums [0 << /P (TEST_LABEL_) >>] >> >>'.encode())
    pdf.set(info, b'<< /Title (TEST_TITLE_INFO) /Author (TEST_INFO_AUTHOR_99) >>')

    # Revision 1: page 3 also draws an older content stream with TEST_OLD_REVISION_77.
    # Revision 2 (incremental update): page 3 no longer refers to it; the bytes stay in the file.
    old = pdf.add(PDF.stream(b'', b'BT /F1 14 Tf 72 730 Td (TEST_OLD_REVISION_77) Tj ET\n'))
    page3 = f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources << /Font << /F1 {font} 0 R >> /XObject << /Fx {form_xobject} 0 R >> >> /Contents {{}} >>'
    pdf.set(page_refs[2], page3.format(f'[{old} 0 R {contents[2]} 0 R]').encode())
    base = pdf.serialize(catalog, info)
    final = incremental_update(base, {page_refs[2]: page3.format(f'{contents[2]} 0 R').encode()}, catalog, pdf.next, info)
    (out / 'native.pdf').write_bytes(final)
    manifest['native.pdf'] = {'pages': entries, 'secrets': ['TEST_COMMENT_44', 'TEST_AUTHOR_33', 'TEST_FIELD_VALUE_66', 'TEST_OUTLINE_TITLE_22',
                                                              'TEST_DEST_88', 'TEST_ATTACHMENT_CONTENT_11', 'TEST_ATTACHMENT_NAME', 'TEST_XMP_AUTHOR_77',
                                                              'TEST_TITLE_INFO', 'TEST_INFO_AUTHOR_99', 'TEST_OLD_REVISION_77', 'TEST_LABEL_',
                                                              'TEST_PAGE_AF_CONTENT_12', 'TEST_PAGE_AF_NAME']}


def make_geometry(out: Path, manifest: dict) -> None:
    """Pages with CropBox offset, negative MediaBox origin, UserUnit and /Rotate 90/180/270. Each page has a black
    target square (to be masked), a 'red' corner at the top left of the unrotated page and a 'blue' corner at its
    bottom right."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    variants = [
        ('plain', '[0 0 600 800]', None, 0, None),
        ('cropbox', '[0 0 600 800]', '[50 100 550 700]', 0, None),
        ('origin', '[-100 -200 500 600]', None, 0, None),
        ('rotate90', '[0 0 600 800]', '[20 30 580 770]', 90, None),
        ('rotate180', '[0 0 600 800]', None, 180, None),
        ('rotate270', '[-50 -50 550 750]', '[0 0 500 700]', 270, None),
        ('userunit', '[0 0 300 400]', None, 90, 2.0),
    ]
    kids, entries = [], []
    for name, media, crop, rotate, unit in variants:
        mb = [float(v) for v in media.strip('[]').split()]
        vb = [float(v) for v in crop.strip('[]').split()] if crop else mb
        x0, y0, x1, y1 = vb
        w, h = x1 - x0, y1 - y0
        target = [x0 + w * 0.30, y0 + h * 0.55, x0 + w * 0.55, y0 + h * 0.70]
        c = 0.08 * min(w, h)
        body = (f'1 1 1 rg {x0} {y0} {w} {h} re f\n'
                f'0 0 0 rg {target[0]} {target[1]} {target[2] - target[0]} {target[3] - target[1]} re f\n'
                f'1 0 0 rg {x0} {y1 - c} {c} {c} re f\n'
                f'0 0 1 rg {x1 - c} {y0} {c} {c} re f\n'
                f'0 0.6 0 rg {x0 + w * 0.1} {y0 + h * 0.1} {w * 0.1} {h * 0.05} re f\n')
        contents = pdf.add(PDF.stream(b'', body.encode()))
        extra = (f' /CropBox {crop}' if crop else '') + (f' /Rotate {rotate}' if rotate else '') + (f' /UserUnit {unit}' if unit else '')
        kids.append(pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox {media}{extra} /Resources << >> /Contents {contents} 0 R >>'.encode()))
        entries.append({'name': name, 'visible': vb, 'rotate': rotate, 'userUnit': unit or 1.0, 'target': target,
                        'green': [x0 + w * 0.1, y0 + h * 0.1, x0 + w * 0.2, y0 + h * 0.15]})
    page_tree(pdf, kids, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'geometry.pdf').write_bytes(pdf.serialize(catalog))
    manifest['geometry.pdf'] = {'pages': entries}


def make_shared(out: Path, manifest: dict) -> None:
    """Two pages that draw the same image XObject (same object) - e.g. a letterhead - plus own text."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = helvetica(pdf)
    img = Gray(400, 100, 255)
    img.text(10, 30, 'TEST_SHARED_LOGO_31', 4)
    image = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Image /Width 400 /Height 100 /ColorSpace /DeviceGray /BitsPerComponent 8', img.data()))
    kids = []
    for i in range(2):
        body = f'q 300 0 0 75 72 720 cm /Logo Do Q BT /F1 14 Tf 72 600 Td (TEST_NAME_SHARED_{i + 1}) Tj ET\n'
        contents = pdf.add(PDF.stream(b'', body.encode()))
        kids.append(pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources << /XObject << /Logo {image} 0 R >> /Font << /F1 {font} 0 R >> >> /Contents {contents} 0 R >>'.encode()))
    page_tree(pdf, kids, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'shared.pdf').write_bytes(pdf.serialize(catalog))
    manifest['shared.pdf'] = {'pages': [{'markers': {'TEST_SHARED_LOGO_31': [72, 720, 372, 795], 'TEST_NAME_SHARED_1': [66, 592, 260, 618]}},
                                        {'markers': {'TEST_SHARED_LOGO_31': [72, 720, 372, 795], 'TEST_NAME_SHARED_2': [66, 592, 260, 618]}}]}


REVIEW_PIXELS = random.Random(7821).randbytes(64 * 64)   # synthetic gray image data, 64 x 64


def review_image(compress: bool) -> bytes:
    return PDF.stream(b'/Type /XObject /Subtype /Image /Width 64 /Height 64 /ColorSpace /DeviceGray /BitsPerComponent 8',
                      REVIEW_PIXELS, compress)


def make_review(out: Path, manifest: dict) -> None:
    """Cases of the independent review of 2026-12-03 (findings A1-C1, A1-C2, A1-H2) and related cases."""
    # A1-C1: one content stream on two pages; the marker is visible on page 1 and cropped away on page 2.
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = helvetica(pdf)
    common = pdf.add(PDF.stream(b'', b'BT /F1 14 Tf 30 300 Td (TEST_HIDDEN_SHARED_41) Tj ET\n0.4 g 30 40 60 20 re f\n'))
    kids = [pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /Contents {common} 0 R >>'.encode()),
            pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /CropBox [0 0 300 150] /Contents {common} 0 R >>'.encode())]
    pdf.set(pages_ref, f'<< /Type /Pages /Kids [{kids[0]} 0 R {kids[1]} 0 R] /Count 2 /MediaBox [0 0 300 400] /Resources << /Font << /F1 {font} 0 R >> >> >>'.encode())
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'review-shared-content.pdf').write_bytes(pdf.serialize(catalog))
    manifest['review-shared-content.pdf'] = {'pages': [{'markers': {'TEST_HIDDEN_SHARED_41': [15, 280, 290, 330]}}, {}]}

    # A1-C1: an image in the inherited resources of the page tree; only page 1 draws it.
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    image = pdf.add(review_image(False))
    draw = pdf.add(PDF.stream(b'', b'q 128 0 0 128 40 200 cm /Im Do Q\n'))
    gray = pdf.add(PDF.stream(b'', b'0.4 g 30 40 60 20 re f\n'))
    kids = [pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /Contents {draw} 0 R >>'.encode()),
            pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /Contents {gray} 0 R >>'.encode())]
    pdf.set(pages_ref, f'<< /Type /Pages /Kids [{kids[0]} 0 R {kids[1]} 0 R] /Count 2 /MediaBox [0 0 300 400] /Resources << /XObject << /Im {image} 0 R >> >> >>'.encode())
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'review-inherited-image.pdf').write_bytes(pdf.serialize(catalog))
    manifest['review-inherited-image.pdf'] = {'pages': [{'markers': {'IMAGE': [35, 195, 173, 333]}}, {}]}

    # A1-C2: the same image data in two objects with different encodings; page 2 lists its copy but never draws it.
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    plain, packed = pdf.add(review_image(False)), pdf.add(review_image(True))
    draw = pdf.add(PDF.stream(b'', b'q 128 0 0 128 40 200 cm /Im Do Q\n'))
    gray = pdf.add(PDF.stream(b'', b'0.4 g 30 40 60 20 re f\n'))
    kids = [pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 300 400] /Resources << /XObject << /Im {plain} 0 R >> >> /Contents {draw} 0 R >>'.encode()),
            pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 300 400] /Resources << /XObject << /Unused {packed} 0 R >> >> /Contents {gray} 0 R >>'.encode())]
    page_tree(pdf, kids, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'review-different-encoding.pdf').write_bytes(pdf.serialize(catalog))
    manifest['review-different-encoding.pdf'] = {'pages': [{'markers': {'IMAGE': [35, 195, 173, 333]}}, {}]}

    # Scanner layout: one content stream object for all pages, each page with its own image. Must stay allowed.
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    draw = pdf.add(PDF.stream(b'', b'q 200 0 0 200 50 100 cm /Im0 Do Q\n'))
    kids = []
    for i in range(2):
        img = Gray(200, 200, 255)
        img.text(10, 90, f'TEST_SCAN_{i + 1}', 2)
        image = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Image /Width 200 /Height 200 /ColorSpace /DeviceGray /BitsPerComponent 8', img.data()))
        kids.append(pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 300 400] /Resources << /XObject << /Im0 {image} 0 R >> >> /Contents {draw} 0 R >>'.encode()))
    page_tree(pdf, kids, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'scan-shared-content.pdf').write_bytes(pdf.serialize(catalog))
    manifest['scan-shared-content.pdf'] = {'pages': [{'markers': {'TEST_SCAN_1': [45, 95, 255, 305]}}, {}]}

    # A1-H2: a page the engine cannot draw completely (image with damaged compressed data).
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = helvetica(pdf)
    damaged = pdf.add(b'<< /Type /XObject /Subtype /Image /Width 64 /Height 64 /ColorSpace /DeviceGray /BitsPerComponent 8 /Filter /FlateDecode /Length 16 >>\nstream\nTHIS IS NO FLATE\nendstream')
    body = pdf.add(PDF.stream(b'', b'BT /F1 14 Tf 30 300 Td (TEST_RENDER_ERROR_51) Tj ET\nq 100 0 0 100 30 100 cm /Bad Do Q\n'))
    kid = pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 300 400] /Resources << /Font << /F1 {font} 0 R >> /XObject << /Bad {damaged} 0 R >> >> /Contents {body} 0 R >>'.encode())
    page_tree(pdf, [kid], pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'render-error.pdf').write_bytes(pdf.serialize(catalog))
    manifest['render-error.pdf'] = {'pages': [{'markers': {'TEST_RENDER_ERROR_51': [25, 290, 260, 320]}}]}

    # A page less than 16 pixels high at 300 dpi (band height edge case).
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    body = pdf.add(PDF.stream(b'', b'0 g 10 0.5 100 2 re f 0.5 g 200 0.5 50 2 re f\n'))
    kid = pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 300 3] /Contents {body} 0 R >>'.encode())
    page_tree(pdf, [kid], pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'tiny.pdf').write_bytes(pdf.serialize(catalog))
    manifest['tiny.pdf'] = {'pages': [{'markers': {'BLACK': [5, 0, 115, 3]}}]}


def make_signed(out: Path, manifest: dict) -> None:
    """A document with a signature dictionary (/ByteRange); the signature itself is not valid - only for detection."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    sig = pdf.add(b'<< /Type /Sig /Filter /Adobe.PPKLite /SubFilter /adbe.pkcs7.detached /ByteRange [0 0 0 0] /Contents <00> >>')
    page = pdf.reserve()
    field = pdf.add(f'<< /FT /Sig /T (Signature1) /V {sig} 0 R /Type /Annot /Subtype /Widget /Rect [0 0 0 0] /P {page} 0 R >>'.encode())
    contents = pdf.add(PDF.stream(b'', b'0 0 0 rg 100 100 50 50 re f'))
    pdf.set(page, f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 595 842] /Contents {contents} 0 R /Annots [{field} 0 R] >>'.encode())
    page_tree(pdf, [page], pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R /AcroForm << /Fields [{field} 0 R] /SigFlags 3 >> >>'.encode())
    (out / 'signed.pdf').write_bytes(pdf.serialize(catalog))
    manifest['signed.pdf'] = {'pages': [{}]}


def make_broken(out: Path, manifest: dict) -> None:
    (out / 'broken.pdf').write_bytes(b'%PDF-1.7\n1 0 obj << /Type /Catalog /Pages 2 0 R >> endobj\ntrailer << /Root 1 0 R >>\n%%EOF\n')
    (out / 'not-a-pdf.pdf').write_bytes(b'This is a text file with a .pdf name.\n')
    manifest['broken.pdf'] = {'pages': []}
    manifest['not-a-pdf.pdf'] = {'pages': []}


def main() -> int:
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    manifest: dict = {}
    make_scans(out, 'scan.pdf', 3, ocr=False, manifest=manifest)
    make_scans(out, 'scan-ocr.pdf', 2, ocr=True, manifest=manifest)
    make_native(out, manifest)
    make_geometry(out, manifest)
    make_shared(out, manifest)
    make_review(out, manifest)
    make_signed(out, manifest)
    make_broken(out, manifest)
    make_scans(out, 'scan-60.pdf', 60, ocr=True, manifest=manifest)
    (out / 'fixtures.json').write_text(json.dumps(manifest, indent=1))
    return 0


if __name__ == '__main__':
    sys.exit(main())
