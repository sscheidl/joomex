#!/usr/bin/env python3
"""Review GPT-01: how many benchmark units also occur in the training lines of a model.

    python analysis/overlap.py --work <dir> --split test --lines <training lines dir> [--out overlap.json]

Per category: units whose exact text is a whole training line; units that occur inside a training line as a
whole-token sequence; and, for expressions, how many of their formula tokens (space-separated parts with a letter)
occur anywhere in the training text. Reserved test expressions (traps, textbook list) are listed with counts.
"""
import argparse
import json
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from sciocr.splits import FIXED_TEST  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", type=Path, required=True)
    ap.add_argument("--split", default="test")
    ap.add_argument("--lines", type=Path, required=True)
    ap.add_argument("--out", type=Path)
    a = ap.parse_args()
    lines = [" ".join(p.read_text(encoding="utf-8").split()) for p in sorted(a.lines.glob("*.gt.txt"))]
    whole = set(lines)
    corpus = "\n" + "\n".join(lines) + "\n"
    tokens = Counter(t for line in lines for t in line.split())
    stats = defaultdict(Counter)
    seen_units = []
    for f in sorted((a.work / "bench" / a.split).glob("page-*.json")):
        for u in json.loads(f.read_text(encoding="utf-8"))["lines"]:
            text = " ".join(u["text"].split())
            c = stats[u["category"]]
            c["units"] += 1
            seen = False
            if text in whole:
                c["wholeLine"] += 1
                seen = True
            if re.search(r"(?:^|[\s(])" + re.escape(text) + r"(?=$|[\s,.;:)])", corpus, re.M):
                c["insideLine"] += 1
                seen = True
            if seen:
                seen_units.append([f.stem, u["id"]])
            parts = [t for t in text.split() if any(ch.isalpha() for ch in t)]
            if parts:
                c["tokens"] += len(parts)
                c["tokensSeen"] += sum(t in tokens for t in parts)
    fixed = {t: sum(line.count(t) for line in lines if t in line) for t in sorted(FIXED_TEST)}
    report = {"trainingLines": len(lines), "categories": {k: dict(v) for k, v in sorted(stats.items())},
              "reservedExpressionsInTraining": {t: n for t, n in fixed.items() if n},
              "seenUnits": seen_units}
    text = json.dumps(report, ensure_ascii=False, indent=1)
    (a.out.write_text(text, encoding="utf-8") if a.out else None)
    print(json.dumps({k: v for k, v in report.items() if k != "seenUnits"}, ensure_ascii=False, indent=1))


if __name__ == "__main__":
    main()
