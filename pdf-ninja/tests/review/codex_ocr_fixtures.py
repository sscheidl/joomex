# SPDX-License-Identifier: MIT
"""Generate synthetic PDF Ninja OCR fixtures with Pillow and pypdf."""

import argparse
from io import BytesIO
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont
from pypdf import PdfReader, PdfWriter, Transformation
from pypdf.generic import (
    DecodedStreamObject, DictionaryObject, NameObject, NumberObject, RectangleObject,
)


def native_text(writer, page, entries):
    resources = page['/Resources']
    resources[NameObject('/Font')] = DictionaryObject({NameObject('/FixtureFont'): DictionaryObject({
        NameObject('/Type'): NameObject('/Font'), NameObject('/Subtype'): NameObject('/Type1'),
        NameObject('/BaseFont'): NameObject('/Helvetica'),
    })})
    current = page.get_contents()
    data = current.get_data() if current is not None else b''
    stream = DecodedStreamObject()
    stream.set_data(data + b'\n' + '\n'.join(entries).encode('ascii'))
    page[NameObject('/Contents')] = writer._add_object(stream)


def lettering(text, x, y, size=14, mode=0):
    return f'BT /FixtureFont {size} Tf {mode} Tr 1 0 0 1 {x} {y} Tm ({text}) Tj ET'


def scan(output, font, rotation=0, offset=0, unit=1):
    image = Image.new('RGB', (1000, 1000), 'white')
    drawing = ImageDraw.Draw(image)
    drawing.text((125, 380), 'ORCHARD HARVEST', font=font, fill='black')
    drawing.text((125, 490), 'Grüne Äpfel und süße Birnen', font=font, fill='black')
    if rotation:
        image = image.rotate(rotation)
    data = BytesIO()
    image.save(data, format='PDF', dpi=(144, 144))
    data.seek(0)
    page = output.add_page(PdfReader(data).pages[0])
    if offset:
        page.add_transformation(Transformation().translate(offset, offset))
        page.mediabox = RectangleObject((0, 0, 500 + 2 * offset, 500 + 2 * offset))
        page.cropbox = RectangleObject((offset, offset, offset + 500, offset + 500))
    if rotation:
        page.rotate(rotation)
    if unit != 1:
        page[NameObject('/UserUnit')] = NumberObject(unit)
    return page


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('font', type=Path, help='TrueType font with German glyphs, such as Arial')
    parser.add_argument('out', type=Path, help='Output directory outside the repository')
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    font = ImageFont.truetype(str(args.font), 52)

    mixed = PdfWriter()
    mixed.pdf_header = '%PDF-1.6'
    native = mixed.add_blank_page(500, 500)
    native_text(mixed, native, [lettering('MASKBOUNDARY', 100, 345, 29),
                                lettering('ORCHARD HARVEST', 100, 245, 29),
                                lettering('PUBLIC GARDEN REPORT FOR SPRING', 100, 185, 16)])
    scan(mixed, font)
    for count in (39, 40, 41):
        native_text(mixed, scan(mixed, font), [lettering('H' * count, 35, 475, 8)])
    native_text(mixed, scan(mixed, font), [lettering('INDEX', 35, 475, 12, mode=3)])
    for rotation, offset, unit in ((0, 37, 1), (90, 0, 1), (180, 0, 1), (270, 37, 1),
                                   (0, 0, 2), (90, 37, 2)):
        scan(mixed, font, rotation, offset, unit)
    vector = mixed.add_blank_page(500, 500)
    outline = DecodedStreamObject()
    outline.set_data(b'0 G 3 w 40 40 420 420 re S')
    vector[NameObject('/Contents')] = mixed._add_object(outline)
    mixed.write(args.out / 'ocr-mixed-input.pdf')

    single = PdfWriter()
    scan(single, font)
    single_path = args.out / 'ocr-one-input.pdf'
    single.write(single_path)

    performance = PdfWriter()
    page = PdfReader(single_path).pages[0]
    for _ in range(60):
        performance.add_page(page)
    performance.write(args.out / 'ocr-sixty-input.pdf')


if __name__ == '__main__':
    main()
