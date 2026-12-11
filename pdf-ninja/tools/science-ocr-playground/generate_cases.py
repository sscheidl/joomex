#!/usr/bin/env python3
"""Generates the synthetic benchmark pages (dev and held-out test split) with exact ground truth.

    python generate_cases.py --work <dir outside the repository> [--split test|dev] [--seed 20261211]

Output in <work>/bench/<split>/: page-NNN.png (degraded scan), page-NNN.pdf (the image as a PDF page, lossless),
page-NNN.json (ground truth: every line or cell with semantic text, flattened text, category, tags and box in
pixels), and manifest.json. Nothing here is written into the repository.
"""

from __future__ import annotations

import argparse
import json
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from PIL import Image, ImageDraw  # noqa: E402

from sciocr import corpus  # noqa: E402
from sciocr.expressions import (SCIENCE_DE, SCIENCE_EN, Sample, expression, inline_sample, known_samples,  # noqa: E402
                                label_sample, table_rows, trap_samples)
from sciocr.render import CONDITIONS, FONTS, TEST_FONTS, TRAIN_FONTS, Style, degrade, draw_runs, measure  # noqa: E402
from sciocr.render import rotate_box, save_png, wrap_words  # noqa: E402
from sciocr.pdfwrap import write_image_pdf  # noqa: E402
from sciocr.rich import ARROWS, GREEK, OPERATORS, flatten, n  # noqa: E402
from sciocr.splits import FIXED_TEST, paragraph_split, split_of  # noqa: E402

QUOTAS = {
    "test": {"formula": 300, "ion": 250, "equation": 220, "math": 220, "symbol": 60, "inline_de": 110,
             "inline_en": 70, "label": 80, "tables": 10, "prose_de": 260, "prose_en": 260, "science_de": 23,
             "science_en": 17},
    "dev": {"formula": 100, "ion": 80, "equation": 70, "math": 70, "symbol": 20, "inline_de": 35, "inline_en": 25,
            "label": 25, "tables": 3, "prose_de": 90, "prose_en": 90, "science_de": 0, "science_en": 0},
}


def tags_of(sample: Sample) -> list[str]:
    tags = set(sample.tags)
    for text, kind in sample.runs:
        if kind == "sub":
            tags.add("sub")
        if kind == "sup":
            tags.add("sup")
            if text and text[-1] in "+-−":
                tags.add("charge")
    text = sample.text
    if any(c in ARROWS for c in text):
        tags.add("arrow")
    if any(c in GREEK for c in text):
        tags.add("greek")
    if any(c in OPERATORS for c in text):
        tags.add("operator")
    return sorted(tags)


def collect(split: str, seed: int, work: Path) -> dict[str, list]:
    rng = random.Random(f"{seed}-{split}-items")
    quotas = QUOTAS[split]
    items: dict[str, list] = {}
    seen: set[str] = set()

    def take(category: str, make, quota: int):
        out, attempts = [], 0
        while len(out) < quota and attempts < quota * 400:
            attempts += 1
            sample = make()
            text = sample.text
            if text in seen or split_of(text) != split or (split != "test" and text in FIXED_TEST):
                continue
            seen.add(text)
            out.append(sample)
        items[category] = out

    for category in ("formula", "ion", "equation", "math", "symbol"):
        take(category, lambda c=category: expression(rng, c, german=rng.random() < 0.7), quotas[category])
    take("inline_de", lambda: inline_sample(rng, True), quotas["inline_de"])
    take("inline_en", lambda: inline_sample(rng, False), quotas["inline_en"])
    take("label", lambda: label_sample(rng), quotas["label"])
    items["tables"] = [table_rows(rng, rng.random() < 0.7) for _ in range(quotas["tables"])]
    if split == "test":
        items["trap"] = trap_samples()
        items["known"] = known_samples()
        items["science_de"] = [Sample([n(s)], "science_de") for s in SCIENCE_DE]
        items["science_en"] = [Sample([n(s)], "science_en") for s in SCIENCE_EN]
    for language in ("de", "en"):
        if split == "test":
            paragraphs = corpus.prose(work, language, "test")
        else:
            paragraphs = [p for p in corpus.prose(work, language, "train") if paragraph_split(p) == "dev"]
        rng.shuffle(paragraphs)
        items[f"prose_{language}"] = paragraphs
    return items


class Page:
    def __init__(self, dpi: int, font: str, size_pt: float, rng: random.Random):
        self.dpi, self.font, self.rng = dpi, font, rng
        self.width, self.height = round(8.27 * dpi), round(11.69 * dpi)
        self.image = Image.new("L", (self.width, self.height), 255)
        self.draw = ImageDraw.Draw(self.image)
        self.margin = round(0.8 * dpi)
        self.y = self.margin
        self.size_pt = size_pt
        self.lines: list[dict] = []
        self.block = 0

    def style(self, size_pt: float | None = None) -> Style:
        size = (size_pt or self.size_pt) * self.dpi / 72.0
        rng = self.rng
        return Style(self.font, size, script_scale=rng.uniform(0.58, 0.72), sub_shift=rng.uniform(0.1, 0.22),
                     sup_shift=rng.uniform(0.28, 0.42), precomposed=rng.random() < 0.15)

    def room(self, lines: int, size_pt: float | None = None) -> bool:
        size = (size_pt or self.size_pt) * self.dpi / 72.0
        return self.y + lines * size * 1.5 < self.height - self.margin

    def record(self, sample: Sample | None, text: str, box, category: str, tags: list[str], extra=None):
        entry = {"id": len(self.lines), "block": self.block, "text": text, "flat": flatten(text),
                 "category": category, "tags": tags, "box": [round(v, 1) for v in box]}
        if sample is not None and sample.plausible:
            entry["plausible"] = sample.plausible
        if sample is not None and sample.known:
            entry["known"] = True
        if extra:
            entry.update(extra)
        self.lines.append(entry)

    def line(self, sample: Sample, indent: float = 0.0, size_pt: float | None = None) -> bool:
        style = self.style(size_pt)
        x = self.margin + indent
        if x + measure(sample.runs, style) > self.width - self.margin * 0.5:
            return False   # would be clipped at the page edge (review GPT, 12.2): not rendered, not ground truth
        baseline = self.y + style.size_px
        box = draw_runs(self.draw, x, baseline, sample.runs, style)
        self.record(sample, sample.text, box, sample.category, tags_of(sample),
                    {"precomposed": style.precomposed})
        self.y += style.size_px * self.rng.uniform(1.45, 1.75)
        return True

    def gap(self) -> None:
        self.y += self.size_pt * self.dpi / 72.0 * self.rng.uniform(0.6, 1.2)
        self.block += 1

    def paragraph(self, text: str, category: str) -> int:
        style = self.style()
        width = self.width - 2 * self.margin
        lines = wrap_words(text.split(), width, style)
        count = 0
        for line_text in lines:
            if not self.room(1):
                break
            baseline = self.y + style.size_px
            box = draw_runs(self.draw, self.margin, baseline, [(line_text, "n")], style)
            self.record(None, line_text, box, category, [])
            self.y += style.size_px * 1.45
            count += 1
        return count

    def table(self, rows: list[list[Sample]]) -> bool:
        size_pt = self.size_pt * 0.92
        style = self.style(size_pt)
        row_h = style.size_px * 1.9
        if self.y + row_h * len(rows) > self.height - self.margin:
            return False
        widths = [max(measure(rows[r][c].runs, style) for r in range(len(rows))) + style.size_px * 1.2
                  for c in range(len(rows[0]))]
        x0, y0 = self.margin, self.y
        line_w = max(1, round(self.dpi / 150))
        for r, row in enumerate(rows):
            x = x0
            for c, cell in enumerate(row):
                baseline = y0 + r * row_h + row_h * 0.68
                box = draw_runs(self.draw, x + style.size_px * 0.5, baseline, cell.runs, style)
                self.record(cell, cell.text, box, cell.category, tags_of(cell), {"table": True})
                x += widths[c]
        total_w = sum(widths)
        for r in range(len(rows) + 1):
            self.draw.line([(x0, y0 + r * row_h), (x0 + total_w, y0 + r * row_h)], fill=0, width=line_w)
        x = x0
        for c in range(len(widths) + 1):
            self.draw.line([(x, y0), (x, y0 + len(rows) * row_h)], fill=0, width=line_w)
            if c < len(widths):
                x += widths[c]
        self.y = y0 + len(rows) * row_h + style.size_px
        return True

    def diagram(self, labels: list[Sample]) -> int:
        """A diagram with axes, curves and small labels (like a solubility diagram)."""
        size_pt = self.rng.uniform(6.5, 8.5)
        style = self.style(size_pt)
        h = round(self.dpi * 2.3)
        if self.y + h > self.height - self.margin:
            return 0
        x0, y0 = self.margin + round(self.dpi * 0.6), self.y
        w = round(self.dpi * 4.2)
        line_w = max(1, round(self.dpi / 120))
        self.draw.line([(x0, y0), (x0, y0 + h), (x0 + w, y0 + h)], fill=0, width=line_w)
        for i in range(1, 6):  # ticks
            self.draw.line([(x0 + i * w / 6, y0 + h), (x0 + i * w / 6, y0 + h + 8)], fill=0, width=line_w)
        used = 0
        slots = [(x0 + w * 0.25, y0 + h + style.size_px * 2.2), (x0 - style.size_px * 0.5, y0 - style.size_px * 0.4)]
        for k in range(min(len(labels), 5)):
            # a curve and its label
            ys = self.rng.uniform(0.1, 0.8)
            pts = [(x0 + t * w / 20, y0 + h * (1 - ys * (t / 20) ** self.rng.uniform(0.5, 2.0)) - 4) for t in range(21)]
            self.draw.line(pts, fill=0, width=line_w)
            slots.append((x0 + w + style.size_px * 0.6, pts[-1][1] + style.size_px * 0.3))
        for (x, baseline), sample in zip(slots, labels):
            if x == x0 - style.size_px * 0.5:
                x = self.margin
            box = draw_runs(self.draw, x, baseline, sample.runs, style)
            self.record(sample, sample.text, box, "label", tags_of(sample), {"small": True})
            used += 1
        self.y = y0 + h + style.size_px * 4
        return used


def build(split: str, seed: int, work: Path, limit_pages: int | None = None) -> None:
    out = work / "bench" / split
    out.mkdir(parents=True, exist_ok=True)
    items = collect(split, seed, work)
    rng = random.Random(f"{seed}-{split}-layout")
    fonts = TEST_FONTS if split == "test" else TRAIN_FONTS
    conditions = list(CONDITIONS)
    queues = {k: list(v) for k, v in items.items()}
    prose_lines = {"prose_de": QUOTAS[split]["prose_de"], "prose_en": QUOTAS[split]["prose_en"]}
    manifest = []
    page_no = 0

    def remaining() -> bool:
        return any(queues[k] for k in queues if not k.startswith("prose")) or any(v > 0 for v in prose_lines.values())

    while remaining() and (limit_pages is None or page_no < limit_pages):
        condition = conditions[page_no % len(conditions)]
        dpi = CONDITIONS[condition][0]
        font = rng.choice(fonts)
        size_pt = rng.choice([10, 11, 11, 12, 12, 13]) if condition != "scan150" else rng.choice([11, 12, 12, 13])
        page = Page(dpi, font, size_pt, rng)
        blocks = ["expr", "prose", "inline", "expr", "table", "diagram", "expr", "prose", "inline", "known"]
        rng.shuffle(blocks)
        for block in blocks + ["expr", "expr", "prose"]:
            if not page.room(3):
                break
            if block == "prose":
                key = rng.choice(["prose_de", "prose_en"])
                if prose_lines[key] <= 0 or not queues[key]:
                    continue
                used = page.paragraph(queues[key].pop(), key)
                prose_lines[key] -= used
            elif block == "table" and queues["tables"]:
                if not page.table(queues["tables"][-1]):
                    continue
                queues["tables"].pop()
            elif block == "diagram" and queues["label"]:
                used = page.diagram(queues["label"][-5:])
                del queues["label"][len(queues["label"]) - used:]
            elif block == "inline":
                keys = [k for k in ("inline_de", "inline_en", "science_de", "science_en") if queues.get(k)]
                for _ in range(rng.randint(2, 5)):
                    keys = [k for k in keys if queues.get(k)]
                    if not keys or not page.room(1):
                        break
                    page.line(queues[rng.choice(keys)].pop())
            elif block in ("expr", "known"):
                keys = [k for k in ("formula", "ion", "equation", "math", "symbol") if queues.get(k)]
                if block == "known":
                    keys = [k for k in ("trap", "known") if queues.get(k)] or keys
                for _ in range(rng.randint(4, 10)):
                    keys = [k for k in keys if queues.get(k)]
                    if not keys or not page.room(1):
                        break
                    page.line(queues[rng.choice(keys)].pop(), indent=rng.choice([0, 0, page.dpi * 0.3]))
            page.gap()
        if not page.lines:
            continue
        image, angle = degrade(page.image, condition, rng)
        for line in page.lines:
            line["box"] = [round(v, 1) for v in rotate_box(line["box"], angle, image.size)]
        stem = f"page-{page_no:03d}"
        save_png(image, out / f"{stem}.png", dpi)
        write_image_pdf([(image, dpi)], out / f"{stem}.pdf")
        meta = {"page": stem, "split": split, "condition": condition, "dpi": dpi, "font": font,
                "testOnlyFont": FONTS[font][2], "sizePt": size_pt, "rotation": round(angle, 3),
                "width": image.size[0], "height": image.size[1], "lines": page.lines}
        (out / f"{stem}.json").write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
        manifest.append({k: v for k, v in meta.items() if k != "lines"} | {"lineCount": len(page.lines)})
        page_no += 1
    (out / "manifest.json").write_text(json.dumps({"seed": seed, "split": split, "pages": manifest}, indent=1),
                                       encoding="utf-8")
    print(f"{split}: {page_no} pages, {sum(p['lineCount'] for p in manifest)} ground-truth units -> {out}")


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--split", choices=["test", "dev", "all"], default="all")
    parser.add_argument("--seed", type=int, default=20261211)
    parser.add_argument("--limit-pages", type=int)
    args = parser.parse_args()
    for split in (["dev", "test"] if args.split == "all" else [args.split]):
        build(split, args.seed, args.work, args.limit_pages)


if __name__ == "__main__":
    main()
