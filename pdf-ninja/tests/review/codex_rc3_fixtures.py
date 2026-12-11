# SPDX-License-Identifier: MIT
"""Generate scan-only PDFs for PDF Ninja RC3 review. Requires Pillow and pikepdf."""

import argparse
from io import BytesIO
from pathlib import Path

import pikepdf
from PIL import Image, ImageDraw, ImageFont


def page(font_path, rows, columns=None):
    image = Image.new("L", (1800, 2400), 255)
    draw = ImageDraw.Draw(image)
    for x, lines in [(130, rows), (980, columns or [])]:
        for index, item in enumerate(lines):
            text, size = item if isinstance(item, tuple) else (item, 53)
            draw.text((x, 250 + index * 115), text, font=ImageFont.truetype(font_path, size), fill=0)
    return image


def save_pdf(out, pages):
    with pikepdf.Pdf.new() as pdf:
        for image in pages:
            buffer = BytesIO()
            image.save(buffer, "PDF", resolution=300)
            with pikepdf.Pdf.open(buffer) as one:
                pdf.pages.append(one.pages[0])
        pdf.save(out)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("work", type=Path)
    parser.add_argument("--regular", required=True, help="Regular TrueType font with scientific glyphs")
    parser.add_argument("--italic", required=True, help="Matching italic TrueType font")
    args = parser.parse_args()
    args.work.mkdir(parents=True, exist_ok=True)
    save_pdf(args.work / "columns.pdf", [
        page(args.regular, [f"{label} specimen", "Visible control text", "Repeat the observation"],
             ["Independent column", "Record all values", "Check the final result"])
        for label in ("ORCHARD", "HARBOR", "GARDEN")
    ])
    save_pdf(args.work / "redaction.pdf", [
        page(args.regular, ["MASKTARGETZXQ", "VISIBLE FIRST MARBLE"]),
        page(args.regular, ["SECOND PAGE SAPPHIRE", "VISIBLE SECOND CEDAR"]),
    ])
    lines = [
        "λmax und εr sind Materialwerte.",
        "pKα und αKG stehen in der Aufgabe.",
        "nπ* and Hδ+ are defined here.",
        "10² cm³ m² x₁ and 10⁻².",
        "HNO₃ SO₄²⁻ Fe³⁺ ΔT Hδ⁺",
        "H₂O + NaOH → H₂O    pH = 7",
        "M—N    A-B    C − D    A -> B",
        "links _ rechts    X = Y    X ⇌ Y",
        "Der Wert ist ≈ 20 ± 3 · 4.",
        "√(x) · 2 = 4     ✓ geprüft",
    ]
    save_pdf(args.work / "science.pdf", [page(font, lines) for font in (args.regular, args.italic)])
    shape = page(args.regular, ["Linke Seite           Rechte Seite",
                                "Text mit einem langen Gedankenstrich —",
                                "Ein Satz mit einem Trenn-"])
    draw = ImageDraw.Draw(shape)
    for y, shape_type in [(650, "line"), (780, "tee"), (910, "both"), (1040, "double")]:
        draw.text((130, y - 25), f"Zeile {y}", font=ImageFont.truetype(args.regular, 53), fill=0)
        draw.line((480, y, 640, y), fill=0, width=5)
        if shape_type in {"tee", "both"}:
            draw.line((640, y - 16, 640, y + 16), fill=0, width=5)
        if shape_type == "both":
            draw.line((480, y - 16, 480, y + 16), fill=0, width=5)
        if shape_type == "double":
            draw.line((480, y + 15, 640, y + 15), fill=0, width=5)
    save_pdf(args.work / "lines.pdf", [shape])


if __name__ == "__main__":
    main()
