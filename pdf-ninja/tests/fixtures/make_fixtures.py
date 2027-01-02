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
import struct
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


OCR_UI_HEADER = 'Gymnasium Musterstadt Arbeitsblatt Biologie 7'   # 41 characters without spaces


def make_ocr_ui(out: Path, manifest: dict) -> None:
    """Scans for the searchable export through the interface (smoke test, interface tests): page 1 holds scanned words
    and a name to redact, page 2 scanned words below a digital header of 41 characters, so OCR leaves page 2 out and
    reports it (review finding M2). The pixel font at scale 3 is read reliably by the bundled models."""
    assert sum(not c.isspace() for c in OCR_UI_HEADER) == 41
    w, h = round(A4[0] / 72 * 150), round(A4[1] / 72 * 150)
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = helvetica(pdf)
    lines = [['BIOLOGIE DER ZELLEN', 'MITOCHONDRIEN UND RIBOSOMEN', 'TEST_NAME_9A_XYZ'],
             ['PHOTOSYNTHESE UND CHLOROPHYLL']]
    kids, entries = [], []
    for page, words in enumerate(lines):
        img = Gray(w, h)
        boxes = {text: px_box_to_user(img.text(150, 300 + 150 * i, text, 3), w, h, *A4) for i, text in enumerate(words)}
        image = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Image /Width {w} /Height {h} /ColorSpace /DeviceGray '
                                   f'/BitsPerComponent 8'.encode(), img.data()))
        content = f'q {A4[0]} 0 0 {A4[1]} 0 0 cm /Im0 Do Q\n'
        if page == 1:
            content += f'BT /F1 8 Tf 40 815 Td {pdf_string(OCR_UI_HEADER).decode("latin-1")} Tj ET\n'
        contents = pdf.add(PDF.stream(b'', content.encode('latin-1')))
        kids.append(pdf.add(f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources << '
                            f'/XObject << /Im0 {image} 0 R >> /Font << /F1 {font} 0 R >> >> /Contents {contents} 0 R >>'
                            .encode()))
        entries.append({'markers': boxes})
    page_tree(pdf, kids, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'ocr-ui.pdf').write_bytes(pdf.serialize(catalog))
    manifest['ocr-ui.pdf'] = {'pages': entries, 'header': OCR_UI_HEADER}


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


# ---------------------------------------------------------------------------------------------------------------
# A1 object matrix of the review of 2026-12-03: one two-page fixture per object class. Page 1 is redacted completely
# by the tests, page 2 is kept. Strings starting with TEST_A1_ belong only to page 1 or to the document level and
# must not survive an anonymizing export; strings starting with KEEP_A1_ belong to the kept page and must stay.
# ---------------------------------------------------------------------------------------------------------------

A1_PAGE = [0, 0, 300, 400]


def a1_start() -> tuple[PDF, int, int, int, list[int]]:
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = helvetica(pdf)
    return pdf, catalog, pages_ref, font, [pdf.reserve(), pdf.reserve()]


def a1_pages(pdf: PDF, pages_ref: int, font: int, refs: list[int], content=(b'', b''), resources=('', ''),
             extra=('', ''), objects: dict | None = None) -> None:
    """The two pages: a visible marker and a line each, plus the given content, resources and page entries.
    With \\p objects the page dictionaries go there instead of into \\p pdf (for object streams)."""
    for i, ref in enumerate(refs):
        marker = 'TEST_A1_VISIBLE_P1' if i == 0 else 'KEEP_A1_VISIBLE_P2'
        body = f'BT /F1 16 Tf 30 340 Td ({marker}) Tj ET\n0 0 1 RG 4 w 30 60 m 270 120 l S\n'.encode() + content[i]
        stream = pdf.add(PDF.stream(b'', body))
        page = (f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 300 400] /Resources << /Font << /F1 {font} 0 R >>'
                f'{resources[i]} >> /Contents {stream} 0 R{extra[i]} >>').encode()
        if objects is None:
            pdf.set(ref, page)
        else:
            objects[ref] = page


def a1_finish(pdf: PDF, out: Path, name: str, manifest: dict, catalog: int, pages_ref: int, refs: list[int],
              catalog_extra: str, secrets: list[str], keep: list[str], info: int | None = None) -> None:
    page_tree(pdf, refs, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R{catalog_extra} >>'.encode())
    (out / name).write_bytes(pdf.serialize(catalog, info))
    a1_manifest(manifest, name, secrets, keep)


def a1_manifest(manifest: dict, name: str, secrets: list[str], keep: list[str]) -> None:
    manifest[name] = {'pages': [{'markers': {'PAGE': A1_PAGE}}, {}], 'secrets': ['TEST_A1_VISIBLE_P1', *secrets],
                      'keep': ['KEEP_A1_VISIBLE_P2', *keep]}


def a1_text(text: str, y: int = 300) -> bytes:
    return f'BT /F1 12 Tf 30 {y} Td ({text}) Tj ET\n'.encode()


def a1_links(out: Path, manifest: dict) -> None:
    """Links: URI with a /Next chain on page 1, GoTo from page 1 to page 2, /Dest and GoTo from page 2 to page 1."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    chained = pdf.add(b'<< /S /URI /URI (https://example.invalid/TEST_A1_LINK_NEXT_P1) >>')
    link = '<< /Type /Annot /Subtype /Link /Border [0 0 0] /Rect [30 {} 150 {}] {} >>'
    annots1 = [pdf.add(link.format(200, 220, f'/A << /S /URI /URI (https://example.invalid/TEST_A1_LINK_URI_P1) /Next {chained} 0 R >>').encode()),
               pdf.add(link.format(170, 190, f'/A << /S /GoTo /D [{p2} 0 R /Fit] >>').encode())]
    annots2 = [pdf.add(link.format(200, 220, f'/Dest [{p1} 0 R /XYZ 0 400 0]').encode()),
               pdf.add(link.format(170, 190, f'/A << /S /GoTo /D [{p1} 0 R /Fit] >>').encode()),
               pdf.add(link.format(140, 160, '/A << /S /URI /URI (https://example.invalid/KEEP_A1_LINK_URI_P2) >>').encode())]
    a1_pages(pdf, pages_ref, font, [p1, p2],
             extra=tuple(f' /Annots [{" ".join(f"{a} 0 R" for a in annots)}]' for annots in (annots1, annots2)))
    a1_finish(pdf, out, 'a1-links.pdf', manifest, catalog, pages_ref, [p1, p2], '',
              ['TEST_A1_LINK_URI_P1', 'TEST_A1_LINK_NEXT_P1'], ['KEEP_A1_LINK_URI_P2'])


def a1_destinations(out: Path, manifest: dict) -> None:
    """Named destinations: the old /Dests dictionary and the /Names /Dests tree, used by links of both pages."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    link = '<< /Type /Annot /Subtype /Link /Border [0 0 0] /Rect [30 200 150 220] /A << /S /GoTo /D {} >> >>'
    l1 = pdf.add(link.format('(TEST_A1_DEST_NAME_P1)').encode())
    l2 = pdf.add(link.format('(KEEP_A1_DEST_REF_P2)').encode())
    tree = pdf.add(f'<< /Names [(KEEP_A1_DEST_REF_P2) [{p2} 0 R /Fit] (TEST_A1_DEST_NAME_P1) [{p1} 0 R /Fit]] >>'.encode())
    old = pdf.add(f'<< /TEST_A1_DEST_OLD_P1 [{p1} 0 R /Fit] >>'.encode())
    a1_pages(pdf, pages_ref, font, [p1, p2], extra=(f' /Annots [{l1} 0 R]', f' /Annots [{l2} 0 R]'))
    # The string of the kept page's own link stays; the trees themselves are document data and go.
    a1_finish(pdf, out, 'a1-destinations.pdf', manifest, catalog, pages_ref, [p1, p2], f' /Dests {old} 0 R /Names << /Dests {tree} 0 R >>',
              ['TEST_A1_DEST_NAME_P1', 'TEST_A1_DEST_OLD_P1'], ['KEEP_A1_DEST_REF_P2'])


def a1_fields(out: Path, manifest: dict) -> None:
    """Form fields: a parent field with one widget per page (the kept widget shows its own appearance), and a field
    of page 1 only with a tooltip and a keystroke script."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    parent = pdf.reserve()

    def appearance(text: str) -> int:
        return pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 240 25] /Resources << /Font << /F1 {font} 0 R >> >>'.encode(),
                                  f'BT /F1 12 Tf 2 7 Td ({text}) Tj ET'.encode()))
    w1 = pdf.add(f'<< /Type /Annot /Subtype /Widget /Parent {parent} 0 R /Rect [30 200 270 225] /P {p1} 0 R /F 4 /AP << /N {appearance("TEST_A1_FIELD_VALUE")} 0 R >> >>'.encode())
    w2 = pdf.add(f'<< /Type /Annot /Subtype /Widget /Parent {parent} 0 R /Rect [30 200 270 225] /P {p2} 0 R /F 4 /AP << /N {appearance("KEEP_A1_FIELD_AP_P2")} 0 R >> >>'.encode())
    pdf.set(parent, f'<< /FT /Tx /T (TEST_A1_FIELD_NAME) /TU (TEST_A1_FIELD_TOOLTIP) /V (TEST_A1_FIELD_VALUE) /Kids [{w1} 0 R {w2} 0 R] >>'.encode())
    only = pdf.add(f'<< /Type /Annot /Subtype /Widget /FT /Tx /T (TEST_A1_FIELD_P1_ONLY) /V (TEST_A1_FIELD_P1_VALUE) /Rect [30 150 270 175] '
                   f'/P {p1} 0 R /F 4 /AA << /K << /S /JavaScript /JS (TEST_A1_FIELD_SCRIPT) >> >> /AP << /N {appearance("TEST_A1_FIELD_P1_VALUE")} 0 R >> >>'.encode())
    acroform = pdf.add(f'<< /Fields [{parent} 0 R {only} 0 R] /DA (/F1 0 Tf 0 g) /DR << /Font << /F1 {font} 0 R >> >> >>'.encode())
    a1_pages(pdf, pages_ref, font, [p1, p2], extra=(f' /Annots [{w1} 0 R {only} 0 R]', f' /Annots [{w2} 0 R]'))
    a1_finish(pdf, out, 'a1-fields.pdf', manifest, catalog, pages_ref, [p1, p2], f' /AcroForm {acroform} 0 R',
              ['TEST_A1_FIELD_NAME', 'TEST_A1_FIELD_TOOLTIP', 'TEST_A1_FIELD_VALUE', 'TEST_A1_FIELD_P1_ONLY',
               'TEST_A1_FIELD_P1_VALUE', 'TEST_A1_FIELD_SCRIPT'], ['KEEP_A1_FIELD_AP_P2'])


def a1_comments(out: Path, manifest: dict) -> None:
    """Comment chains: a note with popup and a reply (/IRT) on page 1; on page 2 a note with popup and a reply to the
    note of page 1."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    note1, note2 = pdf.reserve(), pdf.reserve()
    note = '<< /Type /Annot /Subtype /Text /Rect [250 360 270 380] /Contents ({}) /T ({}) /P {} 0 R /Popup {} 0 R >>'
    popup = '<< /Type /Annot /Subtype /Popup /Rect [150 250 290 330] /Parent {} 0 R /P {} 0 R >>'
    reply = '<< /Type /Annot /Subtype /Text /Rect [250 330 270 350] /Contents ({}) /IRT {} 0 R /RT /R /P {} 0 R >>'
    pop1, pop2 = pdf.add(popup.format(note1, p1).encode()), pdf.add(popup.format(note2, p2).encode())
    pdf.set(note1, note.format('TEST_A1_COMMENT_P1', 'TEST_A1_AUTHOR_P1', p1, pop1).encode())
    pdf.set(note2, note.format('KEEP_A1_COMMENT_P2', 'KEEP_A1_AUTHOR_P2', p2, pop2).encode())
    r1 = pdf.add(reply.format('TEST_A1_REPLY_P1', note1, p1).encode())
    r2 = pdf.add(reply.format('KEEP_A1_REPLY_P2', note1, p2).encode())
    a1_pages(pdf, pages_ref, font, [p1, p2], extra=(f' /Annots [{note1} 0 R {pop1} 0 R {r1} 0 R]', f' /Annots [{note2} 0 R {pop2} 0 R {r2} 0 R]'))
    a1_finish(pdf, out, 'a1-comments.pdf', manifest, catalog, pages_ref, [p1, p2], '',
              ['TEST_A1_COMMENT_P1', 'TEST_A1_AUTHOR_P1', 'TEST_A1_REPLY_P1'], ['KEEP_A1_COMMENT_P2', 'KEEP_A1_AUTHOR_P2', 'KEEP_A1_REPLY_P2'])


def a1_structure(out: Path, manifest: dict) -> None:
    """Tagged PDF: structure tree with /Pg, /Alt, /ActualText, IDs and a role map; marked content with /ActualText."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    root, doc = pdf.reserve(), pdf.reserve()
    s1 = pdf.add(f'<< /Type /StructElem /S /P /P {doc} 0 R /Pg {p1} 0 R /K 0 /Alt (TEST_A1_STRUCT_ALT_P1) /ActualText (TEST_A1_STRUCT_ACTUAL_P1) /ID (TEST_A1_STRUCT_ID_P1) >>'.encode())
    s2 = pdf.add(f'<< /Type /StructElem /S /TEST_A1_ROLE /P {doc} 0 R /Pg {p2} 0 R /K 0 /Alt (TEST_A1_STRUCT_ALT_P2) >>'.encode())
    pdf.set(doc, f'<< /Type /StructElem /S /Document /P {root} 0 R /K [{s1} 0 R {s2} 0 R] /T (TEST_A1_STRUCT_TITLE) >>'.encode())
    parents = pdf.add(f'<< /Nums [0 [{s1} 0 R] 1 [{s2} 0 R]] >>'.encode())
    ids = pdf.add(f'<< /Names [(TEST_A1_STRUCT_ID_P1) {s1} 0 R] >>'.encode())
    pdf.set(root, f'<< /Type /StructTreeRoot /K {doc} 0 R /ParentTree {parents} 0 R /ParentTreeNextKey 2 /IDTree {ids} 0 R /RoleMap << /TEST_A1_ROLE /P >> >>'.encode())
    marked = '/P << /MCID 0 >> BDC {} EMC /Span << /ActualText ({}) >> BDC {} EMC\n'
    c1 = marked.format(a1_text('TEST_A1_MARKED_P1').decode(), 'TEST_A1_ACTUALTEXT_P1', a1_text('X', 260).decode()).encode()
    c2 = marked.format(a1_text('KEEP_A1_MARKED_P2').decode(), 'KEEP_A1_ACTUALTEXT_P2', a1_text('Y', 260).decode()).encode()
    a1_pages(pdf, pages_ref, font, [p1, p2], content=(c1, c2), extra=(' /StructParents 0', ' /StructParents 1'))
    a1_finish(pdf, out, 'a1-structure.pdf', manifest, catalog, pages_ref, [p1, p2], f' /StructTreeRoot {root} 0 R /MarkInfo << /Marked true >>',
              ['TEST_A1_MARKED_P1', 'TEST_A1_ACTUALTEXT_P1', 'TEST_A1_STRUCT_ALT_P1', 'TEST_A1_STRUCT_ACTUAL_P1', 'TEST_A1_STRUCT_ID_P1',
               'TEST_A1_STRUCT_ALT_P2', 'TEST_A1_STRUCT_TITLE', 'TEST_A1_ROLE'], ['KEEP_A1_MARKED_P2', 'KEEP_A1_ACTUALTEXT_P2'])


def a1_beads(out: Path, manifest: dict) -> None:
    """An article thread with one bead on each page."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    thread, b1, b2 = pdf.reserve(), pdf.reserve(), pdf.reserve()
    pdf.set(thread, f'<< /Type /Thread /F {b1} 0 R /I << /Title (TEST_A1_THREAD_TITLE) /Author (TEST_A1_THREAD_AUTHOR) >> >>'.encode())
    pdf.set(b1, f'<< /Type /Bead /T {thread} 0 R /N {b2} 0 R /V {b2} 0 R /P {p1} 0 R /R [20 20 280 380] >>'.encode())
    pdf.set(b2, f'<< /Type /Bead /N {b1} 0 R /V {b1} 0 R /P {p2} 0 R /R [20 20 280 380] >>'.encode())
    a1_pages(pdf, pages_ref, font, [p1, p2], extra=(f' /B [{b1} 0 R]', f' /B [{b2} 0 R]'))
    a1_finish(pdf, out, 'a1-beads.pdf', manifest, catalog, pages_ref, [p1, p2], f' /Threads [{thread} 0 R]',
              ['TEST_A1_THREAD_TITLE', 'TEST_A1_THREAD_AUTHOR'], [])


def a1_optional_content(out: Path, manifest: dict, indirect: bool = False) -> None:
    """Optional content: a layer on both pages, a hidden layer only on page 1 and a hidden layer only on page 2.
    Hidden content of the kept page stays hidden. /OCProperties directly in the catalog or (\\p indirect) as an
    object of its own."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    shared = pdf.add(b'<< /Type /OCG /Name (KEEP_A1_LAYER_SHARED) >>')
    only1 = pdf.add(b'<< /Type /OCG /Name (TEST_A1_LAYER_ONLY_P1) >>')
    only2 = pdf.add(b'<< /Type /OCG /Name (KEEP_A1_LAYER_ONLY_P2) >>')
    oc = '/OC /{} BDC {} EMC\n'
    c1 = (oc.format('L0', a1_text('TEST_A1_LAYER_TEXT_P1').decode()) + oc.format('L1', a1_text('TEST_A1_HIDDEN_P1', 260).decode())).encode()
    c2 = (oc.format('L0', a1_text('KEEP_A1_LAYER_TEXT_P2').decode()) + oc.format('L2', a1_text('KEEP_A1_HIDDEN_P2', 260).decode())).encode()
    properties = pdf.add(f'<< /Type /OCMD /OCGs [{shared} 0 R] >>'.encode())  # an unused membership dictionary of page 1
    a1_pages(pdf, pages_ref, font, [p1, p2], content=(c1, c2),
             resources=(f' /Properties << /L0 {shared} 0 R /L1 {only1} 0 R /M1 {properties} 0 R >>', f' /Properties << /L0 {shared} 0 R /L2 {only2} 0 R >>'))
    ocprops = f'<< /OCGs [{shared} 0 R {only1} 0 R {only2} 0 R] /D << /Order [{shared} 0 R {only1} 0 R {only2} 0 R] /OFF [{only1} 0 R {only2} 0 R] >> >>'
    if indirect:
        ocprops = f'{pdf.add(ocprops.encode())} 0 R'
    name = 'a1-optional-content-indirect.pdf' if indirect else 'a1-optional-content.pdf'
    a1_finish(pdf, out, name, manifest, catalog, pages_ref, [p1, p2], ' /OCProperties ' + ocprops,
              ['TEST_A1_LAYER_TEXT_P1', 'TEST_A1_HIDDEN_P1', 'TEST_A1_LAYER_ONLY_P1'],
              ['KEEP_A1_LAYER_SHARED', 'KEEP_A1_LAYER_TEXT_P2', 'KEEP_A1_HIDDEN_P2', 'KEEP_A1_LAYER_ONLY_P2'])


def write_xref_stream(base: bytes, objects: dict[int, bytes], packed: set[int], root: int, size: int,
                      info: int | None = None) -> tuple[bytes, int]:
    """Writes the objects with a cross-reference stream (ISO 32000-2, 7.5.8); the objects in \\p packed go into one
    object stream (7.5.7). With \\p base the result is an incremental update of it. Returns the bytes and the new size."""
    out = bytearray(base or b'%PDF-1.7\n%\xe2\xe3\xcf\xd3\n')
    entries: dict[int, tuple[int, int, int]] = {} if base else {0: (0, 0, 65535)}
    for n in sorted(objects):
        if n not in packed:
            entries[n] = (1, len(out), 0)
            out += f'{n} 0 obj\n'.encode() + objects[n] + b'\nendobj\n'
    inside = [n for n in sorted(objects) if n in packed]
    if inside:
        stm, size = size, size + 1
        offsets, body = [], b''
        for i, n in enumerate(inside):
            offsets.append(f'{n} {len(body)}')
            body += objects[n] + b'\n'
            entries[n] = (2, stm, i)
        head = (' '.join(offsets) + '\n').encode()
        entries[stm] = (1, len(out), 0)
        out += f'{stm} 0 obj\n'.encode() + PDF.stream(f'/Type /ObjStm /N {len(inside)} /First {len(head)}'.encode(), head + body) + b'\nendobj\n'
    xref, size = size, size + 1
    entries[xref] = (1, len(out), 0)
    rows = b''.join(bytes([t]) + a.to_bytes(4, 'big') + b.to_bytes(2, 'big') for _, (t, a, b) in sorted(entries.items()))
    index = ' '.join(f'{n} 1' for n in sorted(entries))
    dictionary = f'/Type /XRef /Size {size} /W [1 4 2] /Index [{index}] /Root {root} 0 R'
    if info:
        dictionary += f' /Info {info} 0 R'
    if base:
        dictionary += f' /Prev {int(base.rsplit(b"startxref", 1)[1].split()[0])}'
    out += f'{xref} 0 obj\n'.encode() + PDF.stream(dictionary.encode(), rows) + b'\nendobj\n'
    out += b'startxref\n' + str(entries[xref][1]).encode() + b'\n%%EOF\n'
    return bytes(out), size


def a1_object_streams(out: Path, manifest: dict) -> None:
    """PDF 1.5 structure: page dictionaries, annotations and the information dictionary inside object streams,
    cross-reference streams, and an older revision in which the kept page drew more text."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()
    info = pdf.reserve()
    a1 = pdf.add(f'<< /Type /Annot /Subtype /Text /Rect [250 360 270 380] /Contents (TEST_A1_PACKED_COMMENT_P1) /P {p1} 0 R >>'.encode())
    a2 = pdf.add(f'<< /Type /Annot /Subtype /Text /Rect [250 360 270 380] /Contents (KEEP_A1_PACKED_COMMENT_P2) /P {p2} 0 R >>'.encode())
    old = pdf.add(PDF.stream(b'', a1_text('TEST_A1_OLD_REVISION_P2', 200), compress=False))  # readable in the raw file
    pages: dict[int, bytes] = {}
    a1_pages(pdf, pages_ref, font, [p1, p2], extra=(f' /Annots [{a1} 0 R]', f' /Annots [{a2} 0 R]'), objects=pages)
    contents2 = int(pages[p2].split(b'/Contents ')[1].split()[0])
    first = dict(pages)
    first[p2] = pages[p2].replace(f'/Contents {contents2} 0 R'.encode(), f'/Contents [{old} 0 R {contents2} 0 R]'.encode())
    page_tree(pdf, [p1, p2], pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    pdf.set(info, b'<< /Title (TEST_A1_PACKED_INFO) >>')
    objects = {**pdf.objects, **first}
    packed = {n for n, body in objects.items() if b'stream\n' not in body}
    base, size = write_xref_stream(b'', objects, packed, catalog, pdf.next, info)
    final, _ = write_xref_stream(base, {p2: pages[p2]}, {p2}, catalog, size, info)
    (out / 'a1-object-streams.pdf').write_bytes(final)
    a1_manifest(manifest, 'a1-object-streams.pdf', ['TEST_A1_PACKED_COMMENT_P1', 'TEST_A1_PACKED_INFO', 'TEST_A1_OLD_REVISION_P2'],
                ['KEEP_A1_PACKED_COMMENT_P2'])


def a1_metadata(out: Path, manifest: dict) -> None:
    """XMP metadata of the document, of both pages, of an image on each page and of a form on page 2."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()

    def xmp(text: str) -> int:
        return pdf.add(PDF.stream(b'/Type /Metadata /Subtype /XML',
                                  f'<x:xmpmeta xmlns:x="adobe:ns:meta/"><dc:creator>{text}</dc:creator></x:xmpmeta>'.encode(), compress=False))

    def image(value: int, meta: str) -> int:
        return pdf.add(PDF.stream(f'/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceGray /BitsPerComponent 8 /Metadata {xmp(meta)} 0 R'.encode(),
                                  bytes([value]) * 256))
    form = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 100 20] /Metadata {xmp("TEST_A1_XMP_FORM_P2")} 0 R'.encode(), b'0.5 g 0 0 100 20 re f'))
    draw = b'q 60 0 0 60 200 200 cm /Im Do Q\n'
    a1_pages(pdf, pages_ref, font, [p1, p2], content=(draw, draw + b'q 1 0 0 1 30 150 cm /Fm Do Q\n'),
             resources=(f' /XObject << /Im {image(80, "TEST_A1_XMP_IMAGE_P1")} 0 R >>', f' /XObject << /Im {image(160, "TEST_A1_XMP_IMAGE_P2")} 0 R /Fm {form} 0 R >>'),
             extra=(f' /Metadata {xmp("TEST_A1_XMP_PAGE_P1")} 0 R', f' /Metadata {xmp("TEST_A1_XMP_PAGE_P2")} 0 R'))
    a1_finish(pdf, out, 'a1-metadata.pdf', manifest, catalog, pages_ref, [p1, p2], f' /Metadata {xmp("TEST_A1_XMP_DOCUMENT")} 0 R',
              ['TEST_A1_XMP_DOCUMENT', 'TEST_A1_XMP_PAGE_P1', 'TEST_A1_XMP_PAGE_P2', 'TEST_A1_XMP_IMAGE_P1', 'TEST_A1_XMP_IMAGE_P2',
               'TEST_A1_XMP_FORM_P2'], [])


def a1_javascript(out: Path, manifest: dict) -> None:
    """Scripts and actions: /OpenAction, document and page actions, the /Names /JavaScript tree and link scripts on
    both pages."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()

    def js(text: str) -> str:
        return f'<< /S /JavaScript /JS (app.alert\\("{text}"\\);) >>'
    script = pdf.add(PDF.stream(b'', b'app.alert("TEST_A1_JS_NAMED");'))
    names = pdf.add(f'<< /Names [(TEST_A1_JS_NAME) << /S /JavaScript /JS {script} 0 R >>] >>'.encode())
    link = '<< /Type /Annot /Subtype /Link /Border [0 0 0] /Rect [30 200 150 220] /A {} >>'
    l1 = pdf.add(link.format(js('TEST_A1_JS_LINK_P1')).encode())
    l2 = pdf.add(link.format(js('TEST_A1_JS_LINK_P2')).encode())
    a1_pages(pdf, pages_ref, font, [p1, p2],
             extra=(f' /Annots [{l1} 0 R] /AA << /O {js("TEST_A1_JS_PAGE_P1")} >>', f' /Annots [{l2} 0 R] /AA << /C {js("TEST_A1_JS_PAGE_P2")} >>'))
    a1_finish(pdf, out, 'a1-javascript.pdf', manifest, catalog, pages_ref, [p1, p2],
              f' /OpenAction {js("TEST_A1_JS_OPEN")} /AA << /WC {js("TEST_A1_JS_CLOSE")} >> /Names << /JavaScript {names} 0 R >>',
              ['TEST_A1_JS_OPEN', 'TEST_A1_JS_CLOSE', 'TEST_A1_JS_NAME', 'TEST_A1_JS_NAMED', 'TEST_A1_JS_PAGE_P1', 'TEST_A1_JS_PAGE_P2',
               'TEST_A1_JS_LINK_P1', 'TEST_A1_JS_LINK_P2'], [])


def a1_page_data(out: Path, manifest: dict) -> None:
    """Private application data (/PieceInfo), thumbnails, associated files and a base URI."""
    pdf, catalog, pages_ref, font, (p1, p2) = a1_start()

    def thumb(text: str) -> int:
        return pdf.add(PDF.stream(f'/Width {len(text)} /Height 1 /ColorSpace /DeviceGray /BitsPerComponent 8'.encode(), text.encode()))

    def piece(text: str) -> str:
        return f'<< /TEST_A1_APP << /LastModified (D:20261203120000Z) /Private ({text}) >> >>'

    def attached(name: str) -> int:
        data = pdf.add(PDF.stream(b'/Type /EmbeddedFile', f'{name}_CONTENT'.encode()))
        return pdf.add(f'<< /Type /Filespec /F ({name}.txt) /AFRelationship /Data /EF << /F {data} 0 R >> >>'.encode())
    a1_pages(pdf, pages_ref, font, [p1, p2],
             extra=(f' /Thumb {thumb("TEST_A1_THUMB_P1")} 0 R /PieceInfo {piece("TEST_A1_PIECE_P1")} /AF [{attached("TEST_A1_AF_P1")} 0 R]',
                    f' /Thumb {thumb("TEST_A1_THUMB_P2")} 0 R /PieceInfo {piece("TEST_A1_PIECE_P2")}'))
    a1_finish(pdf, out, 'a1-page-data.pdf', manifest, catalog, pages_ref, [p1, p2],
              f' /PieceInfo {piece("TEST_A1_PIECE_DOCUMENT")} /AF [{attached("TEST_A1_AF_DOCUMENT")} 0 R] /URI << /Base (https://example.invalid/TEST_A1_BASE_URI/) >>',
              ['TEST_A1_THUMB_P1', 'TEST_A1_THUMB_P2', 'TEST_A1_PIECE_P1', 'TEST_A1_PIECE_P2', 'TEST_A1_PIECE_DOCUMENT', 'TEST_A1_APP',
               'TEST_A1_AF_P1', 'TEST_A1_AF_DOCUMENT', 'TEST_A1_BASE_URI'], [])


A1_FIXTURES = (a1_links, a1_destinations, a1_fields, a1_comments, a1_structure, a1_beads, a1_optional_content,
               lambda out, manifest: a1_optional_content(out, manifest, indirect=True),
               a1_object_streams, a1_metadata, a1_javascript, a1_page_data)


EDIT_FONT_CHARS = ' 0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ_abcdefghijklmnopqrstuvwxyz'


def synthetic_truetype(chars: str = EDIT_FONT_CHARS) -> tuple[bytes, dict[str, int]]:
    """A small TrueType font made here (no font file in the repository): glyph 0 is .notdef, then one glyph per
    character of \\p chars in the given (ascending) order. Every glyph is one rectangle whose size depends on the
    character, the space is empty; all advances are 600/1000 em. Returns the font and the glyph index of each
    character. Tables: cmap (Windows Unicode, format 4), glyf, head, hhea, hmtx, loca, maxp, name, post."""
    assert list(chars) == sorted(chars)
    gids = {c: i + 1 for i, c in enumerate(chars)}
    boxes = [(50, 0, 550, 700)] + [None if c == ' ' else (60, 0, 60 + 200 + (ord(c) % 5) * 60, 250 + (ord(c) % 7) * 70) for c in chars]
    glyf, loca = b'', [0]
    for box in boxes:
        if box:
            x0, y0, x1, y1 = box
            points = [(x0, y0), (x0, y1), (x1, y1), (x1, y0)]
            data = struct.pack('>hhhhh', 1, x0, y0, x1, y1) + struct.pack('>HH', 3, 0) + bytes([1, 1, 1, 1])
            previous = (0, 0)
            xs, ys = b'', b''
            for point in points:
                xs += struct.pack('>h', point[0] - previous[0])
                ys += struct.pack('>h', point[1] - previous[1])
                previous = point
            data += xs + ys
            glyf += data + b'\0' * (-len(data) % 4)
        loca.append(len(glyf))
    count = len(boxes)
    present = [b for b in boxes if b]
    bbox = (min(b[0] for b in present), 0, max(b[2] for b in present), max(b[3] for b in present))
    head = struct.pack('>IIIIHHQQhhhhHHhhh', 0x00010000, 0x00010000, 0, 0x5F0F3CF5, 0x000B, 1000, 0, 0, *bbox, 0, 8, 2, 0, 0)
    hhea = struct.pack('>IhhhHhhhhhhhhhhhH', 0x00010000, 800, -200, 0, 600, 50, 50, bbox[2], 1, 0, 0, 0, 0, 0, 0, 0, count)
    maxp = struct.pack('>IHHHHHHHHHHHHHH', 0x00010000, count, 4, 1, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0, 0)
    hmtx = b''.join(struct.pack('>Hh', 600, b[0] if b else 0) for b in boxes)
    loca_table = b''.join(struct.pack('>H', offset // 2) for offset in loca)
    post = struct.pack('>IIhhIIIII', 0x00030000, 0, -100, 50, 1, 0, 0, 0, 0)
    name = struct.pack('>HHH', 0, 0, 6)
    runs: list[list[int]] = []
    for c in chars:
        code = ord(c)
        if runs and runs[-1][1] == code - 1:
            runs[-1][1] = code
        else:
            runs.append([code, code, gids[c]])
    segments = [(start, end, (gid - start) % 65536) for start, end, gid in runs] + [(0xFFFF, 0xFFFF, 1)]
    n = len(segments)
    search = 2 * (1 << (n.bit_length() - 1))
    subtable = (struct.pack('>HHHH', n * 2, search, n.bit_length() - 1, n * 2 - search)
                + b''.join(struct.pack('>H', e) for _, e, _ in segments) + b'\0\0'
                + b''.join(struct.pack('>H', st) for st, _, _ in segments)
                + b''.join(struct.pack('>H', d) for _, _, d in segments) + b'\0\0' * n)
    cmap = struct.pack('>HHHHI', 0, 1, 3, 1, 12) + struct.pack('>HHH', 4, len(subtable) + 6, 0) + subtable
    tables = {b'cmap': cmap, b'glyf': glyf, b'head': head, b'hhea': hhea, b'hmtx': hmtx, b'loca': loca_table,
              b'maxp': maxp, b'name': name, b'post': post}

    def checksum(data: bytes) -> int:
        data += b'\0' * (-len(data) % 4)
        return sum(struct.unpack(f'>{len(data) // 4}I', data)) & 0xFFFFFFFF

    k = len(tables)
    search = 16 * (1 << (k.bit_length() - 1))
    directory = struct.pack('>IHHHH', 0x00010000, k, search, k.bit_length() - 1, k * 16 - search)
    offset = 12 + 16 * k
    body = b''
    for tag in sorted(tables):
        data = tables[tag]
        directory += tag + struct.pack('>III', checksum(data), offset + len(body), len(data))
        body += data + b'\0' * (-len(data) % 4)
    return directory + body, gids


def make_edit_roundtrip(out: Path, manifest: dict) -> None:
    """Editing design, Phase 0 (docs/EDITING_DESIGN.md): one page per kind of content the page content editor of the
    engine has to take apart and write back. 1: text in a standard font, vectors, a clip path, an image, a form
    XObject; 2: a tiling pattern with few tiles; 3: a tiling pattern with more than 512 tiles (risk E3); 4: optional
    content (rule R3: refused); 5: a tagged page with marked content (rule R4); 6: an image with invisible text over
    it, like a scan with an OCR layer (rule R2); 7: an axial shading and a transparent shape; 8: an embedded TrueType
    font as a simple font (WinAnsiEncoding), as word processors write it; 9: the same font program as a composite font
    (Type 0, Identity-H, /ToUnicode); 10: a table drawn the way Word does it, with rules that are thin filled
    rectangles (risk E9), and the image of page 1 again; 11: a shape filled with a shading pattern (risk E8: refused);
    12: text made bold the way Word does it for a font without a bold cut, filled and stroked with a line width set
    inside the text object (risk E12); 13: the other parameters of the graphics state changed inside a text object
    (dash pattern, cap, join, miter limit, alpha; risk E12); 14: a drawing as a form XObject under a matrix with the
    small shear Word writes, with thin horizontal and vertical strokes (risk E13); 15: a rendering intent changed
    inside a text object, which the editor cannot write back (proposed rule R11: refused); 16: a shape painted under a
    luminosity soft mask of the graphics state (risk E10, rule R9: refused); 17: a shape in a /Separation colour
    (risk E15, rule R12: refused); 18: the soft mask only in the resources of a form XObject (R9: refused); 19: a
    /DeviceN space only as the base of an /Indexed space (R12: refused); 20: what the two rules leave alone - an image
    with a soft mask of its own, a graphics state with /SMask /None and a blend mode. Pages 21 to 25 are refused only
    by a scan that looks everywhere and refuses when in doubt (review of 2027-01-01, A3-H2 and A3-H3): 21: optional
    content only inside a tiling pattern; 22: an annotation that belongs to a layer; 23: a /Separation space only in
    the innermost of 20 nested form XObjects; 24: a graphics state whose /SMask refers to an object that does not
    exist; 25: a /Separation space written in the dictionary of an inline image."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = helvetica(pdf)
    bold = pdf.add(b'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica-Bold /Encoding /WinAnsiEncoding >>')
    pixels = bytes(v for y in range(16) for x in range(16) for v in ((x * 16) % 256, (y * 16) % 256, 128))
    image = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8', pixels))
    form = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Form /BBox [0 0 300 40] /Resources << /Font << /F1 %d 0 R >> >>' % font,
                              b'BT /F1 12 Tf 5 15 Td (EDIT_FORM_TEXT) Tj ET 0 0 1 RG 2 w 0 0 300 40 re S'))

    def tiling(step: int) -> int:
        return pdf.add(PDF.stream(f'/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 {step} {step}] '
                                  f'/XStep {step} /YStep {step} /Resources << >>'.encode(),
                                  f'0.2 0.5 0.8 rg 0 0 {step / 2} {step / 2} re f'.encode()))

    shading = pdf.add(b'<< /ShadingType 2 /ColorSpace /DeviceRGB /Coords [72 0 400 0] '
                      b'/Function << /FunctionType 2 /Domain [0 1] /C0 [1 0.9 0.2] /C1 [0.1 0.3 0.8] /N 1 >> /Extend [true true] >>')
    shading_pattern = pdf.add(f'<< /Type /Pattern /PatternType 2 /Shading {shading} 0 R >>'.encode())
    half = pdf.add(b'<< /Type /ExtGState /ca 0.5 /CA 0.5 >>')
    light = pdf.add(b'<< /Type /ExtGState /ca 0.3 >>')
    drawing = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Form /BBox [0 0 282.96 196.7] /Matrix [0.25445 0 0 0.36605 0 0]',
                                 b'0.39472 w 0 G 1 j\n' + b''.join(b'30 %.3f m 250 %.3f l S\n' % (y, y) for y in
                                                                     (20.123, 41.377, 62.611, 83.859, 105.093, 126.341, 147.577, 168.829))
                                 + b''.join(b'%.3f 10 m %.3f 190 l S\n' % (x, x) for x in
                                            (40.131, 71.373, 102.617, 133.851, 165.099, 196.337, 227.583))))
    layer = pdf.add(b'<< /Type /OCG /Name (EDIT_HIDDEN_LAYER) >>')
    mask_group = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Form /BBox [0 0 595 842] /Group << /S /Transparency /CS /DeviceGray >>',
                                    b'0.25 g 0 0 595 842 re f 1 g 150 350 200 100 re f'))
    masked = pdf.add(f'<< /Type /ExtGState /SMask << /Type /Mask /S /Luminosity /G {mask_group} 0 R >> >>'.encode())
    masked_form = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 300 200] /Resources << /ExtGState << /GM {masked} 0 R >> >>'.encode(),
                                     b'/GM gs 1 0 0 rg 0 0 300 200 re f'))
    # A spot colour the way layout programs write it: the alternate space is /Lab, the tint transform a sampled function.
    lab_tint = pdf.add(PDF.stream(b'/FunctionType 0 /Domain [0 1] /Range [0 100 -128 127 -128 127] /Size [2] /BitsPerSample 8',
                                  bytes((255, 128, 128, 217, 88, 178))))
    spot = pdf.add(f'[/Separation /NinjaSpot [/Lab << /WhitePoint [0.9637 1 0.8241] /Range [-128 127 -128 127] >>] {lab_tint} 0 R]'.encode())
    tint = pdf.add(PDF.stream(b'/FunctionType 4 /Domain [0 1 0 1] /Range [0 1 0 1 0 1]', b'{ exch pop dup dup }'))
    indexed_spot = pdf.add(f'[/Indexed [/DeviceN [/NinjaA /NinjaB] /DeviceRGB {tint} 0 R] 1 <00FFFF00>]'.encode())
    alpha = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceGray /BitsPerComponent 8',
                               bytes((x * 16) % 256 for y in range(16) for x in range(16))))
    faded_image = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8 '
                                     f'/SMask {alpha} 0 R'.encode(), pixels))
    unmasked = pdf.add(b'<< /Type /ExtGState /SMask /None >>')
    multiply = pdf.add(b'<< /Type /ExtGState /BM /Multiply >>')
    fonts = f'/Font << /F1 {font} 0 R /F2 {bold} 0 R >>'
    # Pages 21 to 25: what only a complete scan finds.
    layered_pattern = pdf.add(PDF.stream(f'/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 40 40] /XStep 40 /YStep 40 '
                                         f'/Resources << /Properties << /L1 {layer} 0 R >> >>'.encode(),
                                         b'0.2 0.5 0.8 rg 0 0 20 20 re f /OC /L1 BDC 1 0 0 rg 20 20 20 20 re f EMC'))
    layered_annotation = pdf.add(f'<< /Type /Annot /Subtype /Square /Rect [100 300 300 400] /C [1 0 0] /OC {layer} 0 R >>'.encode())
    plain_tint = '<< /FunctionType 2 /Domain [0 1] /C0 [1 1 1] /C1 [0.9 0.2 0.1] /N 1 >>'
    nested = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 300 200] '
                                f'/Resources << /ColorSpace << /CsDeep [/Separation /NinjaDeep /DeviceRGB {plain_tint}] >> >>'.encode(),
                                b'/CsDeep cs 1 scn 0 0 300 200 re f'))
    for _ in range(19):
        nested = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 300 200] /Resources << /XObject << /Fn {nested} 0 R >> >>'.encode(),
                                    b'/Fn Do'))
    # Pages 26 and 27: a layer whose name is written with an escape and has no property list; more forms in each other
    # than are examined.
    escaped_layer = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Form /BBox [0 0 50 50]', b'/O#43 /L9 BDC 1 0 0 rg 0 0 50 50 re f EMC'))
    chain = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Form /BBox [0 0 50 50]', b'0 0 1 rg 0 0 50 50 re f'))
    for _ in range(80):
        chain = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 50 50] /Resources << /XObject << /Fn {chain} 0 R >> >>'.encode(),
                                   b'/Fn Do'))
    dangling = pdf.add(b'<< /Type /ExtGState /SMask 999999 0 R >>')
    inline_image = (f'BI /W 2 /H 2 /BPC 8 /CS [/Separation /NinjaInline /DeviceRGB {plain_tint}] ID '.encode()
                    + bytes((0, 85, 170, 255)) + b' EI')
    program, gids = synthetic_truetype()
    font_file = pdf.add(PDF.stream(f'/Length1 {len(program)}'.encode(), program))

    def descriptor(name: str, flags: int) -> int:
        return pdf.add(f'<< /Type /FontDescriptor /FontName /{name} /Flags {flags} /FontBBox [50 0 550 700] /ItalicAngle 0 '
                       f'/Ascent 800 /Descent -200 /CapHeight 700 /StemV 80 /FontFile2 {font_file} 0 R >>'.encode())

    simple = pdf.add(f'<< /Type /Font /Subtype /TrueType /BaseFont /AAAAAA+NinjaTest /FirstChar 32 /LastChar 122 '
                     f'/Widths [{" ".join(["600"] * 91)}] /Encoding /WinAnsiEncoding '
                     f'/FontDescriptor {descriptor("AAAAAA+NinjaTest", 32)} 0 R >>'.encode())
    to_unicode = ('/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CMapName /NinjaTest def /CMapType 2 def\n'
                  '1 begincodespacerange <0000> <FFFF> endcodespacerange\n'
                  f'{len(gids)} beginbfchar\n' + ''.join(f'<{g:04X}> <{ord(c):04X}>\n' for c, g in gids.items())
                  + 'endbfchar endcmap CMapName currentdict /CMap defineresource pop end end\n')
    descendant = pdf.add(f'<< /Type /Font /Subtype /CIDFontType2 /BaseFont /AAAAAB+NinjaTest /CIDToGIDMap /Identity /DW 600 '
                         f'/CIDSystemInfo << /Registry (Adobe) /Ordering (Identity) /Supplement 0 >> '
                         f'/FontDescriptor {descriptor("AAAAAB+NinjaTest", 4)} 0 R >>'.encode())
    composite = pdf.add(f'<< /Type /Font /Subtype /Type0 /BaseFont /AAAAAB+NinjaTest /Encoding /Identity-H '
                        f'/DescendantFonts [{descendant} 0 R] /ToUnicode {pdf.add(PDF.stream(b"", to_unicode.encode()))} 0 R >>'.encode())

    def cid_text(text: str) -> str:
        return '<' + ''.join(f'{gids[c]:04X}' for c in text) + '>'

    pattern_page = 'BT /F1 14 Tf 72 760 Td (EDIT_PATTERN_{}) Tj ET\n/Pattern cs /P1 scn 72 300 400 400 re f\n'
    bodies = [
        ('BT /F1 14 Tf 72 760 Td (EDIT_TEXT_ONE) Tj 0 -24 Td /F2 14 Tf (EDIT_TEXT_BOLD) Tj ET\n'
         'BT /F1 11 Tf 72 700 Td [(EDIT_KERNED) -250 (WORDS)] TJ ET\n'
         '1 0 0 rg 300 300 120 80 re f 0 0 0 RG 3 w [6 3] 0 d 72 260 m 500 220 l S [] 0 d\n'
         '0 0.6 0 rg 100 150 m 160 230 220 70 280 150 c f\n'
         'q 72 440 100 100 re W n 0.9 0.9 0.2 rg 60 430 200 60 re f Q\n'
         'q 96 0 0 96 400 560 cm /Im1 Do Q\n'
         'q 1 0 0 1 72 600 cm /Fx Do Q\n',
         f'{fonts} /XObject << /Im1 {image} 0 R /Fx {form} 0 R >>', ''),
        (pattern_page.format('FEW'), f'{fonts} /Pattern << /P1 {tiling(40)} 0 R >>', ''),
        (pattern_page.format('MANY'), f'{fonts} /Pattern << /P1 {tiling(8)} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_LAYER_VISIBLE) Tj ET\n/OC /L1 BDC BT /F1 14 Tf 72 700 Td (EDIT_LAYER_HIDDEN) Tj ET EMC\n',
         f'{fonts} /Properties << /L1 {layer} 0 R >>', ''),
        ('/P << /MCID 0 >> BDC BT /F1 14 Tf 72 760 Td (EDIT_TAGGED_PARAGRAPH) Tj ET EMC\n', fonts, ' /StructParents 0'),
        ('q 451 0 0 451 72 300 cm /Im1 Do Q\nBT 3 Tr /F1 20 Tf 80 500 Td (EDIT_INVISIBLE_LAYER) Tj ET\n',
         f'{fonts} /XObject << /Im1 {image} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_SHADING) Tj ET\nq 72 500 328 150 re W n /Sh1 sh Q\n'
         '0 0 1 rg 100 200 200 150 re f /G1 gs 1 0 0 rg 200 150 200 150 re f\n',
         f'{fonts} /Shading << /Sh1 {shading} 0 R >> /ExtGState << /G1 {half} 0 R >>', ''),
        ('BT /T1 14 Tf 72 760 Td (EDIT_SIMPLE_FONT Wort 123) Tj 0 -24 Td [(Kerned) -300 (words)] TJ ET\n',
         f'/Font << /T1 {simple} 0 R >>', ''),
        (f'BT /T2 14 Tf 72 760 Td {cid_text("EDIT_CID_FONT Wort 456")} Tj 0 -24 Td {cid_text("second line")} Tj ET\n',
         f'/Font << /T2 {composite} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_TABLE_RULES) Tj ET\n0 g\n'
         + ''.join(f'72 {700 - 24 * row} 400 0.48 re f*\n' for row in range(6))
         + ''.join(f'{72 + 100 * column} 580 0.48 120.48 re f*\n' for column in range(5))
         + 'q 96 0 0 96 400 400 cm /Im1 Do Q\n',
         f'{fonts} /XObject << /Im1 {image} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_SHADING_PATTERN) Tj ET\n/Pattern cs /P1 scn 72 500 328 150 re f\n',
         f'{fonts} /Pattern << /P1 {shading_pattern} 0 R >>', ''),
        ('BT /F1 40 Tf 72 700 Td 2 Tr 0.1 w 0 g 0 G (EDIT_FAKE_BOLD) Tj ET\n', fonts, ''),
        ('BT /F1 60 Tf 72 700 Td 1 Tr 0 G 3 w [6 3] 2 d 1 J 1 j (EDIT_DASH) Tj\n'
         '0 -90 Td [] 0 d 0 J 0 j 2 M 6 w (EDIT_MITER) Tj\n'
         '0 -90 Td 0 Tr 0 0 1 rg /G2 gs (EDIT_ALPHA) Tj ET\n',
         f'{fonts} /ExtGState << /G2 {light} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_DRAWING_MATRIX) Tj ET\n'
         'q 88.85 117.99 435.3 302.74 re W* n 6.0458 -0.000000188 -0.000000094 4.2047 88.85 117.99 cm /Dr Do Q\n',
         f'{fonts} /XObject << /Dr {drawing} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_INTENT_ONE) Tj /Saturation ri 0 -24 Td (EDIT_INTENT_TWO) Tj ET\n', fonts, ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_SOFT_MASK) Tj ET\nq /GM gs 0 0 1 rg 100 300 300 200 re f Q\n',
         f'{fonts} /ExtGState << /GM {masked} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_SPOT_COLOUR) Tj ET\n/Cs1 cs 1 scn 100 300 300 200 re f\n',
         f'{fonts} /ColorSpace << /Cs1 {spot} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_SOFT_MASK_IN_FORM) Tj ET\nq 1 0 0 1 100 400 cm /Fm Do Q\n',
         f'{fonts} /XObject << /Fm {masked_form} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_SPOT_INDEXED) Tj ET\n/Cs2 cs 1 scn 100 300 300 200 re f\n',
         f'{fonts} /ColorSpace << /Cs2 {indexed_spot} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_NOT_REFUSED) Tj ET\n0.9 0.8 0.2 rg 72 300 400 300 re f\n'
         'q 192 0 0 192 100 380 cm /Im2 Do Q\n'
         'q /GN gs 0 0.5 1 rg 320 330 120 90 re f Q\n'
         'q /GB gs 1 0.4 0.4 rg 300 450 150 120 re f Q\n',
         f'{fonts} /XObject << /Im2 {faded_image} 0 R >> /ExtGState << /GN {unmasked} 0 R /GB {multiply} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_LAYER_IN_PATTERN) Tj ET\n/Pattern cs /P1 scn 72 300 400 400 re f\n',
         f'{fonts} /Pattern << /P1 {layered_pattern} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_LAYER_ANNOTATION) Tj ET\n', fonts, f' /Annots [{layered_annotation} 0 R]'),
        ('BT /F1 14 Tf 72 760 Td (EDIT_SPOT_DEEP) Tj ET\nq 1 0 0 1 100 400 cm /Fd Do Q\n',
         f'{fonts} /XObject << /Fd {nested} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_MASK_UNRESOLVED) Tj ET\nq /GD gs 0 0 1 rg 100 300 300 200 re f Q\n',
         f'{fonts} /ExtGState << /GD {dangling} 0 R >>', ''),
        (b'BT /F1 14 Tf 72 760 Td (EDIT_SPOT_INLINE) Tj ET\nq 100 0 0 100 100 400 cm ' + inline_image + b' Q\n', fonts, ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_LAYER_ESCAPED) Tj ET\nq 1 0 0 1 100 400 cm /Fe Do Q\n',
         f'{fonts} /XObject << /Fe {escaped_layer} 0 R >>', ''),
        ('BT /F1 14 Tf 72 760 Td (EDIT_NESTED_FORMS) Tj ET\nq 1 0 0 1 100 400 cm /Fc Do Q\n',
         f'{fonts} /XObject << /Fc {chain} 0 R >>', ''),
    ]
    refs = [pdf.reserve() for _ in bodies]
    for ref, (body, resources, extra) in zip(refs, bodies):
        content = pdf.add(PDF.stream(b'', body if isinstance(body, bytes) else body.encode()))
        pdf.set(ref, f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources << {resources} >> '
                     f'/Contents {content} 0 R{extra} >>'.encode())
    page_tree(pdf, refs, pages_ref)
    element = pdf.reserve()
    struct = pdf.add(f'<< /Type /StructTreeRoot /K [{element} 0 R] /ParentTree << /Nums [0 [{element} 0 R]] >> >>'.encode())
    pdf.set(element, f'<< /Type /StructElem /S /P /P {struct} 0 R /Pg {refs[4]} 0 R /K 0 >>'.encode())
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R /MarkInfo << /Marked true >> /StructTreeRoot {struct} 0 R '
                     f'/OCProperties << /OCGs [{layer} 0 R] /D << /OFF [{layer} 0 R] >> >> >>'.encode())
    (out / 'edit-roundtrip.pdf').write_bytes(pdf.serialize(catalog))
    manifest['edit-roundtrip.pdf'] = {'pages': [{'markers': {}} for _ in bodies], 'secrets': []}


def make_edit_objects(out: Path, manifest: dict) -> None:
    """Editing the objects of a page (rule R13): what an edit must not touch. Page 1: a font whose /Widths differ
    for two codes of the same character (bullet 0x95, and 0x7F without a width; risk E14), an image inside a clip
    frame, a drawing inside nested q/cm, text whose state is set in an earlier text object, a tiling pattern, one Q
    too many at the end. Page 2: the same picture and an invisible text layer. Both pages share their resources."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    widths = [500] * 224
    widths[0x95 - 32] = 350
    widths[0x7F - 32] = 0
    font = pdf.add(f'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding /FirstChar 32 /LastChar 255 '
                   f'/Widths [{" ".join(map(str, widths))}] >>'.encode())
    pixels = bytes((x * 16 if c == 0 else y * 16 if c == 1 else 128) for y in range(16) for x in range(16) for c in range(3))
    image = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceRGB /BitsPerComponent 8', pixels))
    form = pdf.add(PDF.stream(b'/Type /XObject /Subtype /Form /BBox [0 0 60 40]', b'0 0.4 0 rg 0 0 60 40 re f 1 1 1 rg 10 10 20 20 re f'))
    pattern = pdf.add(PDF.stream(b'/Type /Pattern /PatternType 1 /PaintType 1 /TilingType 1 /BBox [0 0 10 10] /XStep 10 /YStep 10 /Resources << >>',
                                 b'0.8 0.4 0 rg 0 0 5 5 re f'))
    resources = pdf.add(f'<< /Font << /F1 {font} 0 R >> /XObject << /Im1 {image} 0 R /Fm1 {form} 0 R >> /Pattern << /P1 {pattern} 0 R >> >>'.encode())
    first = (b'0.95 0.95 1 rg 36 36 523 770 re f\n'                                            # 0 background
             b'BT /F1 14 Tf 0 g 72 760 Td [(\\225 EDIT_BULLET)30 ( one)] TJ ET\n'                # 1 bullet with its own width
             b'BT 72 740 Td (EDIT_INHERITS) Tj ET\n'                                              # 2 font from object 1
             b'q 100 500 120 120 re W n q 160 0 0 160 80 480 cm /Im1 Do Q Q\n'                     # 3 image in a clip frame
             b'q 2 0 0 2 300 500 cm 0.7 0 0 rg q 1 0 0 1 10 10 cm 0 0 40 30 re f Q 0 0 1 RG 3 w 5 5 m 55 45 l S Q\n'   # 4, 5
             b'q 1 0 0 1 100 400 cm /Fm1 Do Q\n'                                                   # 6 form
             b'/Pattern cs /P1 scn 300 380 80 60 re f\n'                                           # 7 tiling pattern
             b'0 0.5 0.5 rg 120 520 200 30 re f\n'                                                 # 8 bar over image and drawing
             b'Q\nBT /F1 12 Tf 0 g 72 60 Td (EDIT_LAST) Tj ET\n')                                 # 9 after one Q too many
    second = (b'q 200 0 0 200 100 500 cm /Im1 Do Q BT 3 Tr /F1 12 Tf 100 600 Td (EDIT_HIDDEN_LAYER) Tj ET '
              b'BT 0 Tr /F1 12 Tf 72 400 Td (EDIT_PAGE_TWO) Tj ET')
    refs = [pdf.reserve(), pdf.reserve()]
    for ref, body in zip(refs, (first, second)):
        half = body.index(b'\n', len(body) // 2) if ref == refs[0] else None
        parts = [body] if half is None else [body[:half], body[half:]]
        contents = ' '.join(f'{pdf.add(PDF.stream(b"", part))} 0 R' for part in parts)
        pdf.set(ref, f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources {resources} 0 R /Contents [{contents}] >>'.encode())
    page_tree(pdf, refs, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'edit-objects.pdf').write_bytes(pdf.serialize(catalog))
    manifest['edit-objects.pdf'] = {'pages': [{'markers': {}}, {'markers': {}}], 'secrets': []}


def make_edit_text(out: Path, manifest: dict) -> None:
    """Changing text (docs/EDITING_DESIGN.md, section 4b). Every line shows one way in which programs write text."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    widths = [500] * 224
    widths[0] = 250
    widths[ord('W') - 32] = 900
    widths[ord('i') - 32] = 250
    numbers = ' '.join(map(str, widths)).encode()
    descriptor = lambda name, flags, weight: pdf.add(b'<< /Type /FontDescriptor /FontName /' + name + b' /Flags %d /FontWeight %d /ItalicAngle 0 /Ascent 718 '
                                                     b'/Descent -207 /CapHeight 718 /StemV 88 /FontBBox [-166 -225 1000 931] >>' % (flags, weight))
    font = lambda name, weight, extra: pdf.add(b'<< /Type /Font /Subtype /Type1 /BaseFont /' + name + b' /FirstChar 32 /LastChar 255 /Widths [' + numbers +
                                               b'] /FontDescriptor %d 0 R ' % descriptor(name, 32, weight) + extra + b' >>')
    regular = font(b'Helvetica', 400, b'/Encoding /WinAnsiEncoding')
    bold = font(b'Helvetica-Bold', 700, b'/Encoding /WinAnsiEncoding')
    # One code that reads as two letters: 0x80 = "fi" (the engine keeps one character per code and reads it as "i").
    cmap = (b'/CIDInit /ProcSet findresource begin 12 dict begin begincmap /CMapType 2 def 1 begincodespacerange <00> <FF> endcodespacerange '
            b'1 beginbfrange <20> <7E> <0020> endbfrange 1 beginbfchar <80> <00660069> endbfchar endcmap end end')
    ligature = font(b'Helvetica', 400, b'/Encoding << /Type /Encoding /BaseEncoding /WinAnsiEncoding /Differences [128 /fi] >> /ToUnicode %d 0 R' %
                    pdf.add(PDF.stream(b'', cmap)))
    resources = pdf.add(f'<< /Font << /F1 {regular} 0 R /F2 {bold} 0 R /F3 {ligature} 0 R >> >>'.encode())
    first = (b'BT /F1 12 Tf 72 760 Td (Name: ) Tj ET BT /F2 12 Tf 105 760 Td (fett) Tj ET BT /F1 12 Tf 129 760 Td ( und weiter) Tj ET\n'   # 0
             b'BT /F1 12 Tf 400 760 Td (COLUMN) Tj ET\n'                                          # 1: the next cell, stays
             b'BT /F3 12 Tf 72 730 Td (Schi\\200 und Tisch) Tj ET\n'                              # 2: ligature
             b'BT /F1 12 Tf 72 700 Td [(Left)-400(right)30( end)] TJ ET\n'                        # 3: a gap instead of a space
             b'BT /F1 12 Tf 72 670 Td (G) Tj /Span << /ActualText <FEFF00E4> >> BDC [(a)500(\\250)] TJ EMC (nse) Tj ET\n'   # 4: composed letter
             b'BT /F1 12 Tf 20 TL 72 640 Td (First line) Tj (Second line) \' 2 1 (Third line) " T* (Fourth) Tj ET\n'         # 5 to 8
             b'q 1 0 0 1 300 600 cm 0 1 -1 0 0 0 cm BT /F1 12 Tf (Upright text) Tj ET Q\n'        # 9: turned by 90 degrees
             b'q 72 490 100 30 re W n BT /F1 12 Tf 75 500 Td (Framed) Tj ET Q\n'                  # 10: in a narrow frame
             b'BT /F1 12 Tf 72 460 Td (x) Tj /F1 8 Tf 6 5 Td (2) Tj /F1 12 Tf 4 -5 Td (+ 1) Tj ET\n')                        # 11: raised figure
    # Page 2: invisible text between visible text of one object, and a text layer of its own.
    second = (b'BT /F1 12 Tf 72 740 Td (Visible ) Tj 3 Tr (Hidden) Tj 0 Tr 0 -20 Td (Below) Tj ET\n'
              b'BT 3 Tr /F1 12 Tf 72 600 Td (Recognized) Tj ET\n')
    refs = [pdf.reserve(), pdf.reserve()]
    for page, body in zip(refs, (first, second)):
        pdf.set(page, f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources {resources} 0 R '
                      f'/Contents {pdf.add(PDF.stream(b"", body))} 0 R >>'.encode())
    page_tree(pdf, refs, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'edit-text.pdf').write_bytes(pdf.serialize(catalog))
    manifest['edit-text.pdf'] = {'pages': [{'markers': {}}, {'markers': {}}], 'secrets': []}


def make_edit_layers(out: Path, manifest: dict) -> None:
    """Editing pages with layers (rule R3 as lifted, docs/EDITING_DESIGN.md, section 4c). /L1 is off, /L2 is on.
    Page 2: a layer begins inside a text object, which cannot be taken apart."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    font = pdf.add(b'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding >>')
    off = pdf.add(b'<< /Type /OCG /Name (EDIT_LAYER_OFF) >>')
    on = pdf.add(b'<< /Type /OCG /Name (EDIT_LAYER_ON) >>')
    form = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 60 40] /OC {off} 0 R'.encode(), b'0 0.6 0 rg 0 0 60 40 re f'))
    resources = pdf.add(f'<< /Font << /F1 {font} 0 R >> /XObject << /Fm1 {form} 0 R >> /Properties << /L1 {off} 0 R /L2 {on} 0 R >> >>'.encode())
    first = (b'0.9 0.9 0.6 rg 60 200 400 500 re f\n'                                            # 0
             b'/OC /L1 BDC 1 0 0 rg 100 600 80 40 re f EMC\n'                                    # 1: hidden
             b'% a comment (/OC\n/O#43 % and one more\n /L2 BDC 0 0 1 rg 100 500 80 40 re f\n'    # 2: in the visible layer
             b'/Span << /Lang (en) >> BDC BT 0 g /F1 14 Tf 72 740 Td (EDIT_IN_LAYER) Tj ET EMC\n'  # 3: also in it
             b'/OC /L1 BDC BT 0 g /F1 14 Tf 72 720 Td (EDIT_NESTED_OFF) Tj ET EMC EMC\n'         # 4: hidden, nested
             b'q 1 0 0 1 300 600 cm /Fm1 Do Q\n'                                                 # 5: hidden form
             b'0 0.5 0.5 rg 140 520 80 40 re f\n')                                               # 6: no layer, over 2
    second = b'BT /F1 14 Tf 72 740 Td (EDIT_BEFORE) Tj /OC /L2 BDC 0 -20 Td (EDIT_INSIDE) Tj EMC ET\n'
    refs = [pdf.reserve(), pdf.reserve()]
    for ref, body in zip(refs, (first, second)):
        pdf.set(ref, f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {A4[0]} {A4[1]}] /Resources {resources} 0 R '
                     f'/Contents {pdf.add(PDF.stream(b"", body))} 0 R >>'.encode())
    page_tree(pdf, refs, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R '
                     f'/OCProperties << /OCGs [{off} 0 R {on} 0 R] /D << /OFF [{off} 0 R] >> >> >>'.encode())
    (out / 'edit-layers.pdf').write_bytes(pdf.serialize(catalog))
    manifest['edit-layers.pdf'] = {'pages': [{'markers': {}}, {'markers': {}}], 'secrets': []}


def make_edit_review(out: Path, manifest: dict) -> None:
    """The cases of the review of 2027-01-02. Pages 1 and 2 share one content stream (B1). Page 3: images that only a
    Type 3 font and a soft mask draw, both without resources of their own (B3). Page 4: cells of tables (B7). Page 5: a
    character with two codes that look different (B8). Page 6: /ToUnicode maps against the rules (B5). Page 7: a page
    whose unit is two points (B9)."""
    pdf = PDF()
    catalog, pages_ref = pdf.reserve(), pdf.reserve()
    helvetica = lambda extra: pdf.add(b'<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica /Encoding /WinAnsiEncoding /FirstChar 32 /LastChar 255 '
                                      b'/Widths [' + b'500 ' * 224 + b'] ' + extra + b' >>')
    font = helvetica(b'')
    image = lambda seed: pdf.add(PDF.stream(b'/Type /XObject /Subtype /Image /Width 16 /Height 16 /ColorSpace /DeviceGray /BitsPerComponent 8',
                                            bytes((x * 15 + y * seed) % 256 for y in range(16) for x in range(16))))
    glyph = pdf.add(PDF.stream(b'', b'1000 0 d0 40 w 0 0 1000 1000 re S q 600 0 0 600 200 200 cm /Im9 Do Q'))
    drawn_font = pdf.add(f'<< /Type /Font /Subtype /Type3 /FontBBox [0 0 1000 1000] /FontMatrix [0.001 0 0 0.001 0 0] /FirstChar 97 /LastChar 97 '
                         f'/Widths [1000] /Encoding << /Type /Encoding /Differences [97 /a] >> /CharProcs << /a {glyph} 0 R >> >>'.encode())
    group = pdf.add(PDF.stream(f'/Type /XObject /Subtype /Form /BBox [0 0 {A4[0]} {A4[1]}] /Group << /S /Transparency /CS /DeviceGray >>'.encode(),
                               b'q 100 0 0 100 300 500 cm /Im8 Do Q'))
    masked = pdf.add(f'<< /Type /ExtGState /SMask << /Type /Mask /S /Luminosity /G {group} 0 R >> >>'.encode())
    wide = pdf.add(PDF.stream(b'', b'900 0 d0 0 0 800 700 re f'))
    narrow = pdf.add(PDF.stream(b'', b'400 0 d0 0 0 200 700 re f'))
    both_a = pdf.add(PDF.stream(b'', b'begincmap 1 begincodespacerange <00> <FF> endcodespacerange 2 beginbfchar <61> <0041> <62> <0041> endbfchar endcmap'))
    two_codes = pdf.add(f'<< /Type /Font /Subtype /Type3 /FontBBox [0 0 1000 1000] /FontMatrix [0.001 0 0 0.001 0 0] /FirstChar 97 /LastChar 98 '
                        f'/Widths [900 400] /Encoding << /Type /Encoding /Differences [97 /a /b] >> /CharProcs << /a {wide} 0 R /b {narrow} 0 R >> '
                        f'/ToUnicode {both_a} 0 R >>'.encode())
    bad_map = lambda body: helvetica(b'/ToUnicode %d 0 R' % pdf.add(PDF.stream(b'', b'begincmap ' + body + b' endcmap')))
    too_wide = bad_map(b'1 beginbfrange <0000000041> <000000005A> <0041> endbfrange')
    too_many = bad_map(b'100 beginbfrange ' + b''.join(b'<%08X> <%08X> <0041> ' % (i << 16, (i << 16) + 65535) for i in range(100)) + b'endbfrange')
    shared = pdf.add(PDF.stream(b'', b'BT /F1 14 Tf 72 700 Td (SYNTHETIC_SECRET) Tj ET\nBT /F1 14 Tf 72 500 Td (SAMPLE) Tj ET\n'))
    cell = lambda x, y, word: f'BT /F1 12 Tf {x} {y} Td ({word}) Tj ET\n'
    cells = (cell(72, 700, 'LEFT') + cell(100, 700, 'RIGHT') + '97.5 695 0.5 20 re f\n'                                   # a rule between them
             + 'q 72 650 26 20 re W n ' + cell(72, 655, 'LEFT') + 'Q q 99 650 60 20 re W n ' + cell(100, 655, 'RIGHT') + 'Q\n'   # clip paths
             + cell(72, 610, 'LEFT') + cell(100, 610, 'RIGHT')                                                            # nothing: one line
             + '70 555 28 20 re S 98 555 60 20 re S\n' + cell(72, 560, 'LEFT') + cell(100, 560, 'RIGHT')                  # frames
             + '1 1 0 rg 96 505 24 16 re f 0 g\n' + cell(72, 510, 'MORE') + cell(96, 510, 'HIGH') + cell(120, 510, 'LIGHT')   # highlighted word
             + 'q 0 1 -1 0 400 100 cm ' + cell(0, 0, 'LEFT') + cell(28, 0, 'RIGHT') + '25.5 -5 0.5 20 re f Q\n')           # turned
    bodies = [
        (shared, f'/Font << /F1 {font} 0 R >>', A4, ''),
        (shared, f'/Font << /F1 {font} 0 R >>', A4, ''),
        ('0.8 0.9 1 rg 72 700 80 40 re f\nBT 0 g /T3 60 Tf 72 500 Td (a) Tj ET\nq /GM gs 0 0 1 rg 300 500 100 100 re f Q\n'
         'q 80 0 0 80 72 300 cm /Im7 Do Q\n',
         f'/Font << /T3 {drawn_font} 0 R >> /ExtGState << /GM {masked} 0 R >> '
         f'/XObject << /Im6 {image(3)} 0 R /Im7 {image(5)} 0 R /Im8 {image(7)} 0 R /Im9 {image(11)} 0 R >>', A4, ''),
        (cells, f'/Font << /F1 {font} 0 R >>', A4, ''),
        ('BT /TA 20 Tf 72 700 Td (a) Tj ET\nBT /TA 20 Tf 72 650 Td (bb) Tj ET\n', f'/Font << /TA {two_codes} 0 R >>', A4, ''),
        ('BT /F5 12 Tf 72 700 Td (WIDE) Tj ET\nBT /F6 12 Tf 72 650 Td (MANY) Tj ET\n', f'/Font << /F5 {too_wide} 0 R /F6 {too_many} 0 R >>', A4, ''),
        ('BT /F1 12 Tf 20 300 Td (UNIT) Tj ET\n', f'/Font << /F1 {font} 0 R >>', (298, 421), ' /UserUnit 2'),
    ]
    refs = [pdf.reserve() for _ in bodies]
    for ref, (body, resources, size, extra) in zip(refs, bodies):
        content = body if isinstance(body, int) else pdf.add(PDF.stream(b'', body.encode()))
        pdf.set(ref, f'<< /Type /Page /Parent {pages_ref} 0 R /MediaBox [0 0 {size[0]} {size[1]}] /Resources << {resources} >> '
                     f'/Contents {content} 0 R{extra} >>'.encode())
    page_tree(pdf, refs, pages_ref)
    pdf.set(catalog, f'<< /Type /Catalog /Pages {pages_ref} 0 R >>'.encode())
    (out / 'edit-review.pdf').write_bytes(pdf.serialize(catalog))
    manifest['edit-review.pdf'] = {'pages': [{'markers': {}} for _ in bodies], 'secrets': []}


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
    make_ocr_ui(out, manifest)
    make_geometry(out, manifest)
    make_shared(out, manifest)
    make_review(out, manifest)
    for make in A1_FIXTURES:
        make(out, manifest)
    make_signed(out, manifest)
    make_broken(out, manifest)
    make_edit_roundtrip(out, manifest)
    make_edit_objects(out, manifest)
    make_edit_text(out, manifest)
    make_edit_layers(out, manifest)
    make_edit_review(out, manifest)
    make_scans(out, 'scan-60.pdf', 60, ocr=True, manifest=manifest)
    (out / 'fixtures.json').write_text(json.dumps(manifest, indent=1))
    return 0


if __name__ == '__main__':
    sys.exit(main())
