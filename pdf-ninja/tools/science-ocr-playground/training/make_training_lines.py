#!/usr/bin/env python3
"""Generates single-line training images with ground truth for fine-tuning a Tesseract LSTM model (tesstrain
layout: <name>.png + <name>.gt.txt).

    python training/make_training_lines.py --work <dir> --count 40000 [--seed 7] [--out <dir>]

Only expressions whose split is "train" are used; the fixed test expressions (traps, known textbook formulas) and the
first-party science sentences of the benchmark are never used. Prose comes only from the training books, without
the paragraphs reserved for tuning. Fonts: the training fonts only (held-out fonts are never rendered here).
The mixture deliberately contains random, invalid and unusual formulas and symbol sequences, so the model learns the
visual form, not chemical plausibility.
"""

from __future__ import annotations

import argparse
import multiprocessing as mp
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from PIL import Image, ImageDraw  # noqa: E402

from sciocr import corpus  # noqa: E402
from sciocr.expressions import (GREEK_LOWER, GREEK_UPPER, ION_NAMES_DE, OPERATORS, Sample, _f, expression,  # noqa: E402
                                species_runs, unit_runs)
from sciocr.render import TRAIN_FONTS, Style, degrade, draw_runs, measure  # noqa: E402
from sciocr.rich import Run, concat, n, semantic, sub, sup  # noqa: E402
from sciocr.splits import FIXED_TEST, paragraph_split, split_of  # noqa: E402

CONDITIONS = ["clean300", "scan300", "scan400", "scan200", "scan150", "degraded300"]
CONDITION_WEIGHTS = [2, 4, 2, 3, 2, 2]

_PROSE: dict[str, list[str]] = {}


def train_expression(rng: random.Random, category: str) -> Sample:
    for _ in range(200):
        sample = expression(rng, category, german=rng.random() < 0.7)
        text = sample.text
        if split_of(text) == "train" and text not in FIXED_TEST:
            return sample
    raise RuntimeError("no training expression")


def train_species(rng: random.Random) -> list[Run]:
    for _ in range(200):
        runs = species_runs(rng)
        text = semantic(runs)
        if split_of(text) == "train" and text not in FIXED_TEST:
            return runs
    raise RuntimeError("no training species")


def prose_fragment(rng: random.Random, language: str, words: tuple[int, int]) -> str:
    paragraphs = _PROSE[language]
    para = rng.choice(paragraphs).split()
    k = rng.randint(*words)
    start = rng.randint(0, max(0, len(para) - k))
    return " ".join(para[start:start + k])


def symbol_soup(rng: random.Random) -> list[Run]:
    pool = (GREEK_LOWER + GREEK_UPPER + OPERATORS + ["→", "⇌", "⇄", "←", "↔", "°", "√", "∞", "‰", "–", "%"] +
            list("0123456789+-=<>()[]/.,;:") + list("ABCDEFGHKLMNOPSTVxyzcnmpst"))
    runs: list[Run] = []
    for _ in range(rng.randint(3, 10)):
        r = rng.random()
        token = "".join(rng.choice(pool) for _ in range(rng.randint(1, 3)))
        if r < 0.15:
            runs.append(sub(rng.choice(["2", "3", "4", "12", "+", "-", "1", "0"])))
        elif r < 0.3:
            runs.append(sup(rng.choice(["2", "3", "+", "-", "2+", "3-", "-1", "-2", "n"])))
        else:
            runs.append(n(token))
        if rng.random() < 0.6:
            runs.append(n(" "))
    return concat(runs)


def table_row(rng: random.Random, german: bool) -> list[Run]:
    name, _ = rng.choice(ION_NAMES_DE)
    # Review GPT-01: the predefined ions of the table list are reserved for the benchmark; training rows always use a
    # generated species that passed the split and the reserved-expression check.
    ion_runs = train_species(rng)
    value = f"{rng.uniform(0.01, 900):.{rng.randint(0, 3)}f}"
    if german:
        value = value.replace(".", ",")
    return concat(n(f"{name} "), ion_runs, n(f" {value} "), unit_runs(rng))


# Shares of the line kinds: expressions, prose with embedded expressions, prose, symbol sequences (rest: table rows).
MIXES = {
    "a": (0.34, 0.22, 0.30, 0.08),
    "prose": (0.25, 0.20, 0.48, 0.03),   # run C: more prose, fewer symbol sequences (case errors in prose with "a")
    "headings": (0.25, 0.20, 0.48, 0.03),  # run D: as "prose", and a sixth of the prose lines in capitals (headings)
}
UPPER = 0.0
MIX = MIXES["a"]


def make_line(rng: random.Random) -> list[Run]:
    expr, inline, prose, soup = MIX
    r = rng.random()
    if r < expr:
        # one to three expressions
        runs: list[Run] = []
        for i in range(rng.choices([1, 2, 3], [5, 3, 1])[0]):
            if i:
                runs.append(n(rng.choice([" ", "  ", ", ", "; ", " und ", " and "])))
            category = rng.choices(["formula", "ion", "equation", "math", "symbol"], [5, 5, 4, 4, 1])[0]
            runs += train_expression(rng, category).runs
        if rng.random() < 0.15:
            runs = concat(n(rng.choice(["a) ", "b) ", "1. ", "2. ", "(3) ", "c) "])), runs)
        return concat(runs)
    if r < expr + inline:
        # prose with embedded expressions (no benchmark templates)
        language = "de" if rng.random() < 0.6 else "en"
        left = prose_fragment(rng, language, (1, 7))
        right = prose_fragment(rng, language, (1, 7))
        middle = train_species(rng) if rng.random() < 0.7 else train_expression(rng, "math").runs
        return concat(n(left + " "), middle, n(" " + right))
    if r < expr + inline + prose:
        language = "de" if rng.random() < 0.6 else "en"
        if rng.random() < UPPER:
            return [n(prose_fragment(rng, language, (1, 6)).upper())]
        return [n(prose_fragment(rng, language, (3, 14)))]
    if r < expr + inline + prose + soup:
        return symbol_soup(rng)
    return table_row(rng, rng.random() < 0.7)


def render_line(runs: list[Run], rng: random.Random) -> Image.Image:
    font = rng.choice(TRAIN_FONTS)
    condition = rng.choices(CONDITIONS, CONDITION_WEIGHTS)[0]
    from sciocr.render import CONDITIONS as CONDS
    dpi = CONDS[condition][0]
    size_pt = rng.uniform(8.5, 14.0) if rng.random() < 0.9 else rng.uniform(14.0, 22.0)  # some headings
    style = Style(font, size_pt * dpi / 72.0, script_scale=rng.uniform(0.56, 0.74), sub_shift=rng.uniform(0.08, 0.25),
                  sup_shift=rng.uniform(0.26, 0.45), precomposed=rng.random() < 0.15)
    width = measure(runs, style)
    pad = round(style.size_px * rng.uniform(0.3, 0.8))
    height = round(style.size_px * 1.7) + 2 * pad
    image = Image.new("L", (round(width) + 2 * pad, height), 255)
    draw = ImageDraw.Draw(image)
    baseline = pad + style.size_px * 1.05
    draw_runs(draw, pad, baseline, runs, style)
    image, _ = degrade(image, condition, random.Random(rng.random()))
    return image


def _init(work: str, mix: str = "a") -> None:
    global MIX, UPPER
    MIX = MIXES[mix]
    UPPER = 1 / 6 if mix == "headings" else 0.0
    for language in ("de", "en"):
        _PROSE[language] = [p for p in corpus.prose(Path(work), language, "train") if paragraph_split(p) == "train"]


def _job(task: tuple[int, int, str]) -> tuple[str, str]:
    index, seed, out = task
    rng = random.Random(f"{seed}-{index}")
    runs = make_line(rng)
    text = " ".join(semantic(runs).split())
    image = render_line(runs, rng)
    stem = Path(out) / f"line-{index:06d}"
    image.save(f"{stem}.png")
    Path(f"{stem}.gt.txt").write_text(text + "\n", encoding="utf-8")
    return str(stem), text


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--count", type=int, default=40000)
    parser.add_argument("--start", type=int, default=0)
    parser.add_argument("--seed", type=int, default=7)
    parser.add_argument("--out", type=Path)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--mix", choices=sorted(MIXES), default="a")
    args = parser.parse_args()
    out = args.out or args.work / "train-lines"
    out.mkdir(parents=True, exist_ok=True)
    corpus.fetch(args.work)
    tasks = [(i, args.seed, str(out)) for i in range(args.start, args.start + args.count)]
    with mp.Pool(args.jobs, initializer=_init, initargs=(str(args.work), args.mix)) as pool:
        for k, _ in enumerate(pool.imap_unordered(_job, tasks, chunksize=64)):
            if k % 5000 == 0:
                print(k, flush=True)
    print(f"{args.count} lines -> {out}")


if __name__ == "__main__":
    main()
