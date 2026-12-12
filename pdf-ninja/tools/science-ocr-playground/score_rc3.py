#!/usr/bin/env python3
"""Scores runs on the RC3 sets (generate_rc3.py) with the measures the selection rules are about.

    python score_rc3.py --work <dir> --split rc3dev rc2std rc2sci rc3sci

Measures (no normalization beyond white space; ⇌ and ⇄ and → stay different):
  CER per category, exact units per category,
  Greek kept       Greek letters of the ground truth that the output keeps (alignment),
  false Greek      Greek letters in the output that the ground truth does not have there (plus unassigned words),
  roots kept / false roots (√ where the ground truth has none, e.g. for a check mark),
  arrows kept / false arrows (arrows of reaction equations; arrows where the ground truth has none),
  sub/superscripts kept, exact table numbers, words outside any ground-truth unit (spurious, and those with
  science characters).
"""

from __future__ import annotations

import argparse
import json
import sys
from collections import defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from rapidfuzz.distance import Levenshtein  # noqa: E402

from sciocr.metrics import assign, char_hits, norm, unit_text  # noqa: E402
from sciocr.rich import ARROWS, GREEK, SUB_CHARS, SUP_CHARS  # noqa: E402

GREEK_ALL = GREEK | set("αβγδεζηθικλμνξοπρστυφχψωΓΔΘΛΞΠΣΦΨΩ")
SCIENCE = GREEK_ALL | ARROWS | SUB_CHARS | SUP_CHARS | set("−√≈≠≤≥±·×")


def score(work: Path, split: str, name: str) -> dict:
    bench = work / "bench" / split
    results = work / "results" / name / split
    cats = defaultdict(lambda: {"units": 0, "exact": 0, "chars": 0, "dist": 0})
    c = defaultdict(int)
    for gt_path in sorted(bench.glob("page-*.json")):
        gt = json.loads(gt_path.read_text(encoding="utf-8"))
        res = json.loads((results / gt_path.name).read_text(encoding="utf-8"))
        units = gt["lines"]
        assigned, unassigned = assign(res["words"], units)
        for u in units:
            ref = norm(u["text"])
            out = unit_text(assigned.get(u["id"], []))
            cat = u["category"]
            k = cats[cat]
            k["units"] += 1
            k["exact"] += ref == out
            k["chars"] += len(ref)
            k["dist"] += Levenshtein.distance(ref, out)
            hits = char_hits(ref, out)
            kept = defaultdict(int)
            for ch, hit in zip(ref, hits):
                for cls, members in (("greek", GREEK_ALL), ("root", {"√"}), ("arrow", ARROWS),
                                     ("subsup", SUB_CHARS | SUP_CHARS)):
                    if ch in members:
                        c[f"{cls}Total"] += 1
                        c[f"{cls}Kept"] += hit
                        kept[cls] += hit
            for cls, members in (("greek", GREEK_ALL), ("root", {"√"}), ("arrow", ARROWS)):
                c[f"{cls}False"] += max(0, sum(ch in members for ch in out) - kept[cls])
            if cat == "table_number":
                c["numbersTotal"] += 1
                c["numbersExact"] += ref == out
            if u.get("check"):
                c["checkLines"] += 1
                c["checkRoots"] += out.count("√")
        for w in unassigned:
            c["spurious"] += 1
            c["spuriousScience"] += any(ch in SCIENCE for ch in w["text"])
            c["greekFalse"] += sum(ch in GREEK_ALL for ch in w["text"])
            c["rootFalse"] += w["text"].count("√")
            c["arrowFalse"] += sum(ch in ARROWS for ch in w["text"])
    total = {"units": 0, "exact": 0, "chars": 0, "dist": 0}
    for k in cats.values():
        for key in total:
            total[key] += k[key]
    out = {"categories": {}, "counts": dict(c)}
    for cat, k in sorted(cats.items()):
        out["categories"][cat] = {"units": k["units"], "exact": round(100 * k["exact"] / k["units"], 1),
                                  "cer": round(100 * k["dist"] / max(1, k["chars"]), 2)}
    out["all"] = {"units": total["units"], "exact": round(100 * total["exact"] / total["units"], 1),
                  "cer": round(100 * total["dist"] / max(1, total["chars"]), 2)}
    return out


def pct(a, b):
    return f"{100 * a / b:.1f}" if b else "–"


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--work", type=Path, required=True)
    ap.add_argument("--split", required=True)
    ap.add_argument("--json", type=Path)
    ap.add_argument("names", nargs="+")
    a = ap.parse_args()
    runs = {n: score(a.work, a.split, n) for n in a.names}
    cats = sorted({c for r in runs.values() for c in r["categories"]})
    print(f"| {a.split} | " + " | ".join(a.names) + " |")
    print("|---|" + "---:|" * len(a.names))

    def row(label, f):
        print(f"| {label} | " + " | ".join(f(runs[n]) for n in a.names) + " |")

    row("CER all %", lambda r: f'{r["all"]["cer"]:.2f}')
    row("Exact units all %", lambda r: f'{r["all"]["exact"]:.1f}')
    for cat in cats:
        row(f"CER {cat} %", lambda r, cat=cat: f'{r["categories"].get(cat, {}).get("cer", float("nan")):.2f}')
        row(f"Exact {cat} %", lambda r, cat=cat: f'{r["categories"].get(cat, {}).get("exact", float("nan")):.1f}')
    g = lambda r, k: r["counts"].get(k, 0)  # noqa: E731
    row("Greek kept %", lambda r: pct(g(r, "greekKept"), g(r, "greekTotal")))
    row("False Greek letters", lambda r: str(g(r, "greekFalse")))
    row("Roots kept %", lambda r: pct(g(r, "rootKept"), g(r, "rootTotal")))
    row("False roots (incl. check marks)", lambda r: str(g(r, "rootFalse")))
    row("Arrows kept %", lambda r: pct(g(r, "arrowKept"), g(r, "arrowTotal")))
    row("False arrows", lambda r: str(g(r, "arrowFalse")))
    row("Sub-/superscripts kept %", lambda r: pct(g(r, "subsupKept"), g(r, "subsupTotal")))
    row("Exact table numbers %", lambda r: pct(g(r, "numbersExact"), g(r, "numbersTotal")))
    row("Spurious words", lambda r: str(g(r, "spurious")))
    row("Spurious words with science characters", lambda r: str(g(r, "spuriousScience")))
    if a.json:
        a.json.write_text(json.dumps(runs, ensure_ascii=False, indent=1), encoding="utf-8")


if __name__ == "__main__":
    main()
