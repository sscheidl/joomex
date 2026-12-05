# SPDX-License-Identifier: MIT
"""Edit page 2 of the synthetic mixed OCR fixture after its first OCR export."""

import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont
from pypdf import PdfWriter
from pypdf.generic import DecodedStreamObject, NameObject, NumberObject


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("searchable", type=Path)
    parser.add_argument("original", type=Path)
    parser.add_argument("font", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--flatten", action="store_true", help="Merge page content streams, keeping visible and invisible text")
    args = parser.parse_args()

    writer = PdfWriter()
    writer.append(args.original, pages=(0, 1))
    writer.append(args.searchable, pages=(1, 2))
    page = writer.pages[1]
    resources = page["/Resources"]["/XObject"]
    image = next(iter(resources.values())).get_object()
    width, height = image["/Width"], image["/Height"]
    replacement = Image.new("L", (width, height), "white")
    draw = ImageDraw.Draw(replacement)
    font = ImageFont.truetype(str(args.font), 52)
    draw.text((125, 380), "GARDENS BLOSSOM", font=font, fill="black")
    draw.text((125, 490), "Grüne Äpfel und süße Birnen", font=font, fill="black")

    # Keep the original image object number and replace its pixels.
    updated = DecodedStreamObject()
    updated.update(image)
    updated.pop(NameObject("/DecodeParms"), None)
    updated.pop(NameObject("/Filter"), None)
    updated.pop(NameObject("/Length"), None)
    updated[NameObject("/ColorSpace")] = NameObject("/DeviceGray")
    updated[NameObject("/BitsPerComponent")] = NumberObject(8)
    updated.set_data(replacement.tobytes())
    writer._replace_object(image.indirect_reference.idnum, updated.flate_encode())

    if args.flatten:
        page[NameObject("/Contents")] = writer._add_object(page.get_contents())
    writer.write(args.output)


if __name__ == "__main__":
    main()
