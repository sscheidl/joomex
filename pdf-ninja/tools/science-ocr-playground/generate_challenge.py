#!/usr/bin/env python3
"""Additional benchmark sets for the corrective review (GPT-01, GPT-06):

  chem   realistic chemistry worksheets (sciocr/realistic.py): formulas, ions, equations, calculations, sentences,
         a mineral-water table; their overlap with training is measured, not assumed away
  prose  prose only: German and English paragraphs of the held-out books, capital headings, several fonts
  fp     false-positive pages: blank pages, diagrams without labels, structure-formula drawings, empty table grids,
         assessment marks, scan noise; only the few real words on them are ground truth

    python generate_challenge.py --work <dir> [--seed 20261212] [--sets chem,prose,fp]

Output: <work>/bench/<set>/page-NNN.{png,pdf,json} and manifest.json, like generate_cases.py.
"""

from __future__ import annotations

import argparse
import json
import math
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from PIL import ImageDraw  # noqa: E402

from generate_cases import Page, tags_of  # noqa: E402
from sciocr import corpus, realistic  # noqa: E402
from sciocr.expressions import Sample, ION_NAMES_DE, _f  # noqa: E402
from sciocr.pdfwrap import write_image_pdf  # noqa: E402
from sciocr.render import CONDITIONS, FONTS, TEST_FONTS, degrade, rotate_box, save_png  # noqa: E402
from sciocr.rich import n  # noqa: E402

PAGES = {"chem": 18, "prose": 12, "fp": 18}


def sample(text: str, category: str) -> Sample:
    return Sample(realistic.runs(text), category, {"known"}, known=True)


def fill(template: str, rng: random.Random) -> str:
    while "{formula}" in template or "{ion}" in template:
        if "{formula}" in template:
            template = template.replace("{formula}", rng.choice(realistic.FORMULAS), 1)
        if "{ion}" in template:
            template = template.replace("{ion}", rng.choice(realistic.IONS), 1)
    return template


def chem_page(page: Page, rng: random.Random) -> None:
    page.line(Sample([n(rng.choice(realistic.PROSE_HEADINGS))], "heading"))
    page.gap()
    blocks = ["sentences", "formulas", "equations", "calculations", "table", "ions"]
    rng.shuffle(blocks)
    for block in blocks:
        if not page.room(3):
            break
        if block == "sentences":
            for _ in range(rng.randint(2, 4)):
                if page.room(1):
                    page.line(sample(fill(rng.choice(realistic.SENTENCES), rng), "chem_sentence"))
        elif block == "table" and page.room(8):
            rows = [[Sample([n(h)], "table_header") for h in ("Inhaltsstoff", "Ion", "β in mg/L")]]
            for name, ion in rng.sample(ION_NAMES_DE, rng.randint(4, 6)):
                value = f"{rng.uniform(0.5, 400):.1f}".replace(".", ",")
                rows.append([Sample([n(name)], "table_text"), Sample(_f(ion), "table_ion", {"known"}, known=True),
                             Sample([n(value)], "table_number")])
            page.table(rows)
        else:
            source = {"formulas": realistic.FORMULAS, "equations": realistic.EQUATIONS,
                      "calculations": realistic.CALCULATIONS, "ions": realistic.IONS}[block]
            category = {"formulas": "formula", "equations": "equation", "calculations": "math", "ions": "ion"}[block]
            for text in rng.sample(source, min(len(source), rng.randint(3, 7))):
                if page.room(1):
                    page.line(sample(text, category), indent=rng.choice([0, 0, page.dpi * 0.3]))
        page.gap()


def prose_page(page: Page, rng: random.Random, paragraphs: dict) -> None:
    while page.room(4):
        if rng.random() < 0.4:
            page.line(Sample([n(rng.choice(realistic.PROSE_HEADINGS))], "heading"))
        language = rng.choice(["de", "de", "en"])
        page.paragraph(paragraphs[language].pop(), f"prose_{language}")
        page.gap()


def fp_page(page: Page, rng: random.Random, kind: str) -> None:
    d: ImageDraw.ImageDraw = page.draw
    dpi, w, h, m = page.dpi, page.width, page.height, page.margin
    lw = max(1, round(dpi / 100))
    if kind == "blank":
        return
    if kind == "structures":   # hexagons (benzene rings), zigzag chains, bonds, electron pairs as short bars
        for _ in range(rng.randint(3, 6)):
            cx, cy, r = rng.uniform(m + 200, w - m - 200), rng.uniform(m + 200, h - m - 200), dpi * 0.35
            pts = [(cx + r * math.cos(math.pi / 3 * k + math.pi / 6), cy + r * math.sin(math.pi / 3 * k + math.pi / 6))
                   for k in range(7)]
            d.line(pts, fill=0, width=lw)
            if rng.random() < 0.5:
                d.ellipse([cx - r * 0.6, cy - r * 0.6, cx + r * 0.6, cy + r * 0.6], outline=0, width=lw)
            x, y = pts[0]
            for k in range(rng.randint(2, 5)):     # side chain
                nx, ny = x + dpi * 0.3, y + (dpi * 0.17 if k % 2 == 0 else -dpi * 0.17)
                d.line([(x, y), (nx, ny)], fill=0, width=lw)
                x, y = nx, ny
            for _ in range(rng.randint(0, 3)):     # electron pairs
                ex, ey = x + rng.uniform(-30, 30), y + rng.uniform(-40, 40)
                d.line([(ex, ey), (ex + dpi * 0.06, ey)], fill=0, width=lw)
    elif kind == "diagram":    # axes, ticks, curves, no labels
        x0, y0, x1, y1 = m + 100, m + 200, w - m - 100, m + 200 + dpi * 3
        d.line([(x0, y0), (x0, y1), (x1, y1)], fill=0, width=lw)
        for i in range(1, 10):
            d.line([(x0 + i * (x1 - x0) / 10, y1), (x0 + i * (x1 - x0) / 10, y1 + 12)], fill=0, width=lw)
            d.line([(x0 - 12, y1 - i * (y1 - y0) / 10), (x0, y1 - i * (y1 - y0) / 10)], fill=0, width=lw)
        for _ in range(rng.randint(2, 4)):
            a, p = rng.uniform(0.2, 0.9), rng.uniform(0.5, 2.5)
            d.line([(x0 + t * (x1 - x0) / 60, y1 - a * (y1 - y0) * (t / 60) ** p) for t in range(61)], fill=0, width=lw)
    elif kind == "grid":       # empty table grid
        rows, cols = rng.randint(5, 12), rng.randint(3, 6)
        x0, y0, cw, rh = m, m + 100, (w - 2 * m) / cols, dpi * 0.3
        for r in range(rows + 1):
            d.line([(x0, y0 + r * rh), (x0 + cols * cw, y0 + r * rh)], fill=0, width=lw)
        for c in range(cols + 1):
            d.line([(x0 + c * cw, y0), (x0 + c * cw, y0 + rows * rh)], fill=0, width=lw)
    elif kind == "marks":      # assessment marks: ticks, crosses, strokes, circles in a margin
        for _ in range(rng.randint(8, 20)):
            x, y, s = rng.uniform(m, w - m), rng.uniform(m, h - m), dpi * rng.uniform(0.08, 0.2)
            k = rng.choice(["tick", "cross", "stroke", "circle"])
            if k == "tick":
                d.line([(x, y), (x + s * 0.4, y + s * 0.5), (x + s, y - s * 0.6)], fill=0, width=lw * 2)
            elif k == "cross":
                d.line([(x, y), (x + s, y + s)], fill=0, width=lw * 2)
                d.line([(x + s, y), (x, y + s)], fill=0, width=lw * 2)
            elif k == "stroke":
                d.line([(x, y), (x + s * 2, y + rng.uniform(-s, s))], fill=0, width=lw * 2)
            else:
                d.ellipse([x, y, x + s, y + s], outline=0, width=lw)
    elif kind == "noise":      # dust, specks, a fold shadow
        for _ in range(rng.randint(200, 800)):
            x, y, r = rng.uniform(0, w), rng.uniform(0, h), rng.uniform(1, 4) * dpi / 300
            d.ellipse([x - r, y - r, x + r, y + r], fill=rng.randint(0, 120))
        fx = rng.uniform(w * 0.3, w * 0.7)
        d.rectangle([fx, 0, fx + dpi * 0.05, h], fill=200)
    # a little real text on most pages, as ground truth
    if kind != "noise" and rng.random() < 0.6:
        page.y = h - m - page.size_pt * dpi / 72 * 3
        page.line(Sample([n(rng.choice(["Abbildung 1", "Abb. 2: Versuchsaufbau", "Tabelle 3", "M 4"]))], "caption"))


def build(name: str, seed: int, work: Path) -> None:
    out = work / "bench" / name
    out.mkdir(parents=True, exist_ok=True)
    rng = random.Random(f"{seed}-{name}")
    conditions = list(CONDITIONS)
    paragraphs = {lang: corpus.prose(work, lang, "test") for lang in ("de", "en")}
    for lang in paragraphs:
        rng.shuffle(paragraphs[lang])
    kinds = ["blank", "structures", "diagram", "grid", "marks", "noise"]
    manifest = []
    for page_no in range(PAGES[name]):
        condition = conditions[page_no % len(conditions)]
        dpi = CONDITIONS[condition][0]
        font = rng.choice(TEST_FONTS)
        page = Page(dpi, font, rng.choice([10, 11, 12, 12]), rng)
        kind = None
        if name == "chem":
            chem_page(page, rng)
        elif name == "prose":
            prose_page(page, rng, paragraphs)
        else:
            kind = kinds[page_no % len(kinds)]
            fp_page(page, rng, kind)
        image, angle = degrade(page.image, condition, rng)
        for line in page.lines:
            line["box"] = [round(v, 1) for v in rotate_box(line["box"], angle, image.size)]
        stem = f"page-{page_no:03d}"
        save_png(image, out / f"{stem}.png", dpi)
        write_image_pdf([(image, dpi)], out / f"{stem}.pdf")
        meta = {"page": stem, "split": name, "condition": condition, "dpi": dpi, "font": font,
                "testOnlyFont": FONTS[font][2], "sizePt": page.size_pt, "rotation": round(angle, 3), "kind": kind,
                "width": image.size[0], "height": image.size[1], "lines": page.lines}
        (out / f"{stem}.json").write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
        manifest.append({k: v for k, v in meta.items() if k != "lines"} | {"lineCount": len(page.lines)})
    (out / "manifest.json").write_text(json.dumps({"seed": seed, "split": name, "pages": manifest}, indent=1),
                                       encoding="utf-8")
    print(f"{name}: {len(manifest)} pages, {sum(p['lineCount'] for p in manifest)} units -> {out}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--work", type=Path, required=True)
    ap.add_argument("--seed", type=int, default=20261212)
    ap.add_argument("--sets", default="chem,prose,fp")
    a = ap.parse_args()
    for name in a.sets.split(","):
        build(name, a.seed, a.work)


if __name__ == "__main__":
    main()
