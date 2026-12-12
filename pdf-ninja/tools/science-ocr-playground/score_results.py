#!/usr/bin/env python3
"""Scores benchmark results against the ground truth and writes a JSON and Markdown report.

    python score_results.py --work <dir> --split test baseline science ...
    python score_results.py --work <dir> --split test --level extracted baseline   (pdftotext words, level 3)

The first name is the reference for "previously correct units that became wrong" (regressions).
"""

from __future__ import annotations

import argparse
import hashlib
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
    ("Exact expressions seen in training %", lambda r: r["groups"].get("expressionSeenInTraining", {}).get("exact")),
    ("Exact expressions not seen in training %", lambda r: r["groups"].get("expressionUnseen", {}).get("exact")),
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
    ("Page CER incl. unassigned text %", lambda r: r["page"]["cerWithSpurious"]),
    ("Page CER in output order %", lambda r: r["page"]["orderedCer"]),
    ("Page WER in output order %", lambda r: r["page"]["orderedWer"]),
    ("Insertions / deletions / substitutions", lambda r: f'{r["page"]["insertions"]} / {r["page"]["deletions"]} / {r["page"]["substitutions"]}'),
    ("Spurious characters % of reference", lambda r: r["page"]["spuriousCharRate"]),
    ("Spurious words % of reference", lambda r: r["page"]["spuriousWordRate"]),
    ("False science symbols (count)", lambda r: r["page"]["falseScienceSymbols"]),
    ("False science symbols per 1000 prose chars", lambda r: r["page"]["falseScienceSymbolsPer1000ProseChars"]),
    ("Seconds per page (median)", lambda r: r.get("timing", {}).get("medianSeconds")),
    ("Peak RAM MiB (max)", lambda r: r.get("timing", {}).get("peakMiB")),
]


def _mean(r, cats):
    edits = sum(r["categories"].get(c, {}).get("cer", 0) * r["categories"].get(c, {}).get("chars", 0) for c in cats)
    chars = sum(r["categories"].get(c, {}).get("chars", 0) for c in cats)
    return round(edits / chars, 3) if chars else None


class IncompleteRun(SystemExit):
    pass


def load(work: Path, split: str, name: str, level: str, allow_partial: bool = False):
    """Results of one run, checked fail-closed (review GPT-03): the run must belong to this dataset (manifest hash),
    cover every page of it, have no failed page, and every page file must name its page and the dataset."""
    bench = work / "bench" / split
    results = work / "results" / name / split
    manifest_hash = hashlib.sha256((bench / "manifest.json").read_bytes()).hexdigest()
    run_path = results / "run.json"
    if not run_path.exists():
        raise IncompleteRun(f"{name}: no run.json (not produced by the current run_benchmark.py)")
    run = json.loads(run_path.read_text(encoding="utf-8"))
    expected = sorted(p.stem for p in bench.glob("page-*.json"))
    problems = []
    if run.get("dataset") != manifest_hash:
        problems.append("results belong to another dataset (manifest hash differs)")
    if not run.get("complete"):
        problems.append(f"failed pages {run.get('failedPages')}")
    if len(run.get("pages", [])) != len(set(run.get("pages", []))):
        problems.append("duplicate pages in run.json")
    if run.get("partial") or sorted(run.get("pages", [])) != expected:
        if not allow_partial:
            problems.append(f"run covers {len(run.get('pages', []))} of {len(expected)} pages")
    pages, seconds, peaks, extraction = [], [], [], []
    for stem in (run.get("pages", []) if allow_partial else expected):
        gt_path, result_path = bench / f"{stem}.json", results / f"{stem}.json"
        if not result_path.exists():
            problems.append(f"missing result {stem}")
            continue
        try:
            result = json.loads(result_path.read_text(encoding="utf-8"))
        except ValueError as error:
            problems.append(f"corrupted result {stem}: {error}")
            continue
        if result.get("page") != stem or result.get("dataset") != manifest_hash or result.get("status") != "ok":
            problems.append(f"result {stem}: page/dataset/status mismatch ({result.get('status')})")
            continue
        gt = json.loads(gt_path.read_text(encoding="utf-8"))
        seconds.append(result.get("seconds", 0))
        peaks.append(result.get("peakKiB", 0))
        if "extracted" in result:
            layer = norm(" ".join(w["text"] for w in result["words"]))
            extraction.append({"layer": layer,
                               "pdftotext": norm(" ".join(w["text"] for w in result["extracted"])),
                               "pdfninja": norm(result.get("toolText") or "") if result.get("toolText") is not None else None,
                               "pdfjs": norm(" ".join(w["text"] for w in result["pdfjs"])) if result.get("pdfjs") is not None else None})
        if level == "extracted":
            result = {"words": result.get("extracted", [])}
        elif level == "pdfjs":
            if result.get("pdfjs") is None:
                problems.append(f"result {stem}: no PDF.js extraction")
            result = {"words": result.get("pdfjs") or []}
        pages.append((gt, result))
    if problems:
        raise IncompleteRun(f"{name}: benchmark run not usable: " + "; ".join(problems[:10]))
    return pages, seconds, peaks, extraction, run


def extraction_report(extraction):
    """Text the readers extract from the written PDF, compared with the words of the layer (review GPT-05): character
    insertions, deletions and substitutions in order, the edit distance, the word-sequence distance, exact equality
    after white-space normalization, and the character multiset difference (lost characters) for reference."""
    if not extraction:
        return None
    from collections import Counter
    report = {"layerChars": sum(len(e["layer"]) for e in extraction)}
    for backend in ("pdftotext", "pdfjs", "pdfninja"):
        if any(e[backend] is None for e in extraction):
            report[backend] = "NOT MEASURED"
            continue
        r = {"insertions": 0, "deletions": 0, "substitutions": 0, "editDistance": 0, "wordDistance": 0,
             "exactPages": 0, "pages": len(extraction), "lostChars": 0, "addedChars": 0}
        for e in extraction:
            layer, other = e["layer"], e[backend]
            if backend == "pdfninja":   # PDF Ninja's extraction has no word separators: compare without spaces
                layer, other = layer.replace(" ", ""), other.replace(" ", "")
            for op in Levenshtein.editops(layer, other):
                r[{"insert": "insertions", "delete": "deletions", "replace": "substitutions"}[op.tag]] += 1
            r["editDistance"] += Levenshtein.distance(layer, other)
            r["wordDistance"] += Levenshtein.distance(layer.split(), other.split())
            r["exactPages"] += layer == other
            a, b = Counter(c for c in layer if not c.isspace()), Counter(c for c in other if not c.isspace())
            r["lostChars"] += sum((a - b).values())
            r["addedChars"] += sum((b - a).values())
        report[backend] = r
    return report


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--split", default="test")
    parser.add_argument("--level", choices=["layer", "extracted", "pdfjs"], default="layer")
    parser.add_argument("--out", type=Path)
    parser.add_argument("--seen", type=Path, help="overlap.py output: report expressions seen in training apart")
    parser.add_argument("--allow-partial", action="store_true",
                        help="score a run of only some pages (marked PARTIAL; never for quality gates)")
    parser.add_argument("names", nargs="+")
    args = parser.parse_args()

    reports = {}
    unit_ok = {}
    for name in args.names:
        pages, seconds, peaks, extraction, run = load(args.work, args.split, name, args.level, args.allow_partial)
        seen = {tuple(u) for u in json.loads(args.seen.read_text(encoding="utf-8"))["seenUnits"]} if args.seen else None
        report = score(pages, seen)
        report["pages"] = len(pages)
        report["timing"] = {"medianSeconds": round(statistics.median(seconds), 2) if seconds else None,
                            "peakMiB": round(max(peaks) / 1024, 1) if peaks and max(peaks) else None}
        report["extraction"] = extraction_report(extraction)
        report["run"] = {k: run.get(k) for k in ("dataset", "seed", "backend", "profile", "lang", "engine", "models",
                                                  "partial")}
        report["pageSet"] = sorted(gt["page"] for gt, _ in pages)
        reports[name] = report
        unit_ok[name] = {(e["page"], e["id"]) for e in report["errors"]}
    reference = args.names[0]
    for name in args.names[1:]:
        if reports[name]["pageSet"] != reports[reference]["pageSet"]:
            raise IncompleteRun(f"{name} and {reference} cover different pages; no comparison")
    for name in args.names[1:]:
        # units correct in the reference but wrong here
        reports[name]["regressionsVsReference"] = len(unit_ok[name] - unit_ok[reference])
        reports[name]["fixesVsReference"] = len(unit_ok[reference] - unit_ok[name])

    out = args.out or (args.work / "reports" / f"{args.split}-{args.level}-{'-'.join(args.names)}")
    out.parent.mkdir(parents=True, exist_ok=True)
    out.with_suffix(".json").write_text(json.dumps(reports, ensure_ascii=False, indent=1), encoding="utf-8")
    partial = any(reports[n]["run"].get("partial") for n in args.names) or args.allow_partial
    lines = [f"Split: {args.split}, level: {args.level}, pages: {reports[reference]['pages']}"
             + (" – PARTIAL RUN, not valid for quality gates" if partial else ""), "",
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
