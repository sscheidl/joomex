#!/usr/bin/env python3
"""Scores benchmark results against the ground truth and writes a JSON and Markdown report.

    python score_results.py --work <dir> --split test baseline science ...
    python score_results.py --work <dir> --split test --level extracted baseline   (pdftotext words, level 3)

The first name is the reference for "previously correct units that became wrong" (regressions).
"""

from __future__ import annotations

import argparse
import json
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from rapidfuzz.distance import Levenshtein  # noqa: E402

from sciocr.metrics import norm, score  # noqa: E402

ROWS = [
    ("Prose CER %", lambda r: r["groups"].get("prose", {}).get("cer")),
    ("Prose WER %", lambda r: r["groups"].get("prose", {}).get("wer")),
    ("Science CER %", lambda r: r["groups"].get("science", {}).get("cer")),
    ("Science flattened CER %", lambda r: r["groups"].get("science", {}).get("flatCer")),
    ("Exact molecular formulas %", lambda r: r["categories"].get("formula", {}).get("exact")),
    ("Exact ions %", lambda r: r["categories"].get("ion", {}).get("exact")),
    ("Exact reaction equations %", lambda r: r["categories"].get("equation", {}).get("exact")),
    ("Exact math/units %", lambda r: r["categories"].get("math", {}).get("exact")),
    ("Exact expressions (all) %", lambda r: r["groups"].get("expression", {}).get("exact")),
    ("Exact known textbook expressions %", lambda r: r["known"].get("exact")),
    ("Ionic charges %", lambda r: r["classes"]["charge"]["rate"]),
    ("Subscript characters %", lambda r: r["classes"]["subscript"]["rate"]),
    ("Superscript characters %", lambda r: r["classes"]["superscript"]["rate"]),
    ("Reaction arrows %", lambda r: r["classes"]["arrow"]["rate"]),
    ("Greek letters %", lambda r: r["classes"]["greek"]["rate"]),
    ("Operators %", lambda r: r["classes"]["operator"]["rate"]),
    ("Inline sentences CER %", lambda r: _mean(r, ["inline_de", "inline_en"])),
    ("Table ion cells exact %", lambda r: r["categories"].get("table_ion", {}).get("exact")),
    ("Diagram labels CER %", lambda r: r["categories"].get("label", {}).get("cer")),
    ("Unauthorized corrections (traps)", lambda r: f'{r["traps"]["corrections"]} / {r["traps"]["units"]}'),
    ("Reading order errors %", lambda r: r["readingOrder"]["rate"]),
    ("Spurious characters", lambda r: r["spuriousChars"]),
    ("Seconds per page (median)", lambda r: r.get("timing", {}).get("medianSeconds")),
    ("Peak RAM MiB (max)", lambda r: r.get("timing", {}).get("peakMiB")),
]


def _mean(r, cats):
    edits = sum(r["categories"].get(c, {}).get("cer", 0) * r["categories"].get(c, {}).get("chars", 0) for c in cats)
    chars = sum(r["categories"].get(c, {}).get("chars", 0) for c in cats)
    return round(edits / chars, 3) if chars else None


def load(work: Path, split: str, name: str, level: str):
    bench = work / "bench" / split
    results = work / "results" / name / split
    pages, seconds, peaks, extraction = [], [], [], []
    for gt_path in sorted(bench.glob("page-*.json")):
        result_path = results / gt_path.name
        if not result_path.exists():
            continue
        gt = json.loads(gt_path.read_text(encoding="utf-8"))
        result = json.loads(result_path.read_text(encoding="utf-8"))
        seconds.append(result.get("seconds", 0))
        peaks.append(result.get("peakKiB", 0))
        if "extracted" in result:
            layer = norm(" ".join(w["text"] for w in result["words"]))
            extracted = norm(" ".join(w["text"] for w in result["extracted"]))
            tool = norm(result.get("toolText") or "")
            pdfjs = norm(" ".join(w["text"] for w in result.get("pdfjs") or [])) if result.get("pdfjs") is not None else None
            extraction.append((layer, extracted, tool, pdfjs))
        if level == "extracted":
            result = {"words": result.get("extracted", [])}
        elif level == "pdfjs":
            result = {"words": result.get("pdfjs") or []}
        pages.append((gt, result))
    return pages, seconds, peaks, extraction


def extraction_report(extraction):
    if not extraction:
        return None
    from collections import Counter

    def lost(layer: str, other: str | None) -> int | None:
        """Characters of the layer (without white space) that the extraction does not contain (multiset)."""
        if other is None:
            return None
        missing = Counter(c for c in layer if not c.isspace()) - Counter(c for c in other if not c.isspace())
        return sum(missing.values())

    def total(index: int):
        values = [lost(item[0], item[index]) for item in extraction]
        return None if any(v is None for v in values) else sum(values)

    return {"layerChars": sum(len(item[0]) for item in extraction),
            "pdftotextEditsVsLayer": sum(Levenshtein.distance(item[0], item[1]) for item in extraction),
            "pdftotextLostChars": total(1), "pdfninjaLostChars": total(2), "pdfjsLostChars": total(3)}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--split", default="test")
    parser.add_argument("--level", choices=["layer", "extracted", "pdfjs"], default="layer")
    parser.add_argument("--out", type=Path)
    parser.add_argument("names", nargs="+")
    args = parser.parse_args()

    reports = {}
    unit_ok = {}
    for name in args.names:
        pages, seconds, peaks, extraction = load(args.work, args.split, name, args.level)
        report = score(pages)
        report["pages"] = len(pages)
        report["timing"] = {"medianSeconds": round(statistics.median(seconds), 2) if seconds else None,
                            "peakMiB": round(max(peaks) / 1024, 1) if peaks and max(peaks) else None}
        report["extraction"] = extraction_report(extraction)
        reports[name] = report
        unit_ok[name] = {(e["page"], e["id"]) for e in report["errors"]}
    reference = args.names[0]
    for name in args.names[1:]:
        # units correct in the reference but wrong here
        reports[name]["regressionsVsReference"] = len(unit_ok[name] - unit_ok[reference])
        reports[name]["fixesVsReference"] = len(unit_ok[reference] - unit_ok[name])

    out = args.out or (args.work / "reports" / f"{args.split}-{args.level}-{'-'.join(args.names)}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.with_suffix(".json").write_text(json.dumps(reports, ensure_ascii=False, indent=1), encoding="utf-8")
    lines = [f"Split: {args.split}, level: {args.level}, pages: {reports[reference]['pages']}", "",
             "| Metric | " + " | ".join(args.names) + " |", "|---|" + "---:|" * len(args.names)]
    for label, get in ROWS:
        values = []
        for name in args.names:
            try:
                v = get(reports[name])
            except (KeyError, TypeError):
                v = None
            values.append("NOT MEASURED" if v is None else str(v))
        lines.append(f"| {label} | " + " | ".join(values) + " |")
    for name in args.names[1:]:
        lines.append(f"\n{name}: regressions vs {reference}: {reports[name]['regressionsVsReference']}, "
                     f"fixes: {reports[name]['fixesVsReference']}")
    for name in args.names:
        if reports[name]["extraction"]:
            lines.append(f"\n{name} extraction (layer vs written PDF): {reports[name]['extraction']}")
    lines.append("\nBy scan condition (expression exact % / prose CER %):")
    for name in args.names:
        cond = reports[name]["conditions"]
        lines.append(f"- {name}: " + ", ".join(
            f"{c}: {d.get('expression', {}).get('exact')} / {d.get('prose', {}).get('cer')}" for c, d in cond.items()))
    lines.append("\nSeen vs unseen fonts (expression exact % / prose CER %):")
    for name in args.names:
        fonts = reports[name]["fonts"]
        lines.append(f"- {name}: " + ", ".join(
            f"{c}: {d.get('expression', {}).get('exact')} / {d.get('prose', {}).get('cer')}" for c, d in fonts.items()))
    text = "\n".join(lines) + "\n"
    out.with_suffix(".md").write_text(text, encoding="utf-8")
    print(text)


if __name__ == "__main__":
    main()
