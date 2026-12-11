"""Assignment of recognized words to ground-truth units and the quality metrics.

No normalization beyond collapsing white space: H₂O and H²O, Fe²⁺ and Fe³⁺, → and ⇌ and =, − and +, ≤ and < stay
different. The flattened ("search") representation is reported separately.
"""

from __future__ import annotations

import re
from collections import defaultdict

from rapidfuzz.distance import Levenshtein

from .rich import ARROWS, GREEK, OPERATORS, SUB_CHARS, SUP_CHARS, flatten

CHARGE = re.compile(r"[⁰¹²³⁴⁵⁶⁷⁸⁹]*[⁺⁻]")
SCIENCE_CATEGORIES = {"formula", "ion", "equation", "math", "symbol", "trap", "table_ion", "label", "inline_de",
                      "inline_en", "chem_sentence"}
EXPRESSION_CATEGORIES = {"formula", "ion", "equation", "math", "symbol", "trap", "table_ion"}
PROSE_CATEGORIES = {"prose_de", "prose_en", "science_de", "science_en", "heading", "caption"}


def norm(text: str) -> str:
    return " ".join(text.split())


def assign(words: list[dict], units: list[dict]) -> tuple[dict[int, list[dict]], list[dict]]:
    """Each word goes to the unit whose box covers most of it (at least 30 % of the word box)."""
    assigned: dict[int, list[dict]] = defaultdict(list)
    unassigned = []
    for word in words:
        x0, y0, x1, y1 = word["box"]
        area = max(1e-6, (x1 - x0) * (y1 - y0))
        best, best_cover = None, 0.0
        for unit in units:
            u0, v0, u1, v1 = unit["box"]
            pad = 0.15 * (v1 - v0)
            ix = min(x1, u1 + pad) - max(x0, u0 - pad)
            iy = min(y1, v1 + pad) - max(y0, v0 - pad)
            if ix <= 0 or iy <= 0:
                continue
            cover = ix * iy / area
            if cover > best_cover:
                best, best_cover = unit, cover
        if best is not None and best_cover >= 0.3:
            assigned[best["id"]].append(word)
        else:
            unassigned.append(word)
    return assigned, unassigned


def unit_text(words: list[dict]) -> str:
    return norm(" ".join(w["text"] for w in sorted(words, key=lambda w: w["seq"])))


def char_hits(gt: str, ocr: str) -> list[bool]:
    """For every character of gt: True when the alignment keeps it unchanged."""
    hits = [False] * len(gt)
    for op in Levenshtein.opcodes(gt, ocr):
        if op.tag == "equal":
            for i in range(op.src_start, op.src_end):
                hits[i] = True
    return hits


class Accumulator:
    def __init__(self):
        self.edits = 0
        self.chars = 0
        self.flat_edits = 0
        self.flat_chars = 0
        self.word_edits = 0
        self.words = 0
        self.units = 0
        self.exact = 0
        self.exact_flat = 0

    def add(self, gt: str, ocr: str) -> None:
        self.units += 1
        self.edits += Levenshtein.distance(gt, ocr)
        self.chars += len(gt)
        fg, fo = flatten(gt), flatten(ocr)
        self.flat_edits += Levenshtein.distance(fg, fo)
        self.flat_chars += len(fg)
        gw, ow = gt.split(), ocr.split()
        self.word_edits += Levenshtein.distance(gw, ow)
        self.words += len(gw)
        self.exact += gt == ocr
        self.exact_flat += fg == fo

    def result(self) -> dict:
        def ratio(a, b):
            return round(100.0 * a / b, 3) if b else None
        return {"units": self.units, "cer": ratio(self.edits, self.chars), "wer": ratio(self.word_edits, self.words),
                "flatCer": ratio(self.flat_edits, self.flat_chars), "exact": ratio(self.exact, self.units),
                "exactFlat": ratio(self.exact_flat, self.units), "chars": self.chars}


class Counter2:
    def __init__(self):
        self.hit = 0
        self.total = 0

    def add(self, hit: bool) -> None:
        self.total += 1
        self.hit += bool(hit)

    def result(self):
        return {"rate": round(100.0 * self.hit / self.total, 3) if self.total else None, "n": self.total}


SCIENCE_CHARS = set(SUB_CHARS) | set(SUP_CHARS) | ARROWS | GREEK | OPERATORS


def page_summary(t: dict) -> dict:
    def pct(a, b):
        return round(100.0 * a / b, 3) if b else None
    return {
        # order-independent: unit errors plus every recognized character that belongs to no reference unit
        "cerWithSpurious": pct(t["unitEdits"] + t["unassignedChars"], t["gtChars"]),
        # in output order (includes reading-order effects; tables have a legitimate other order)
        "orderedCer": pct(t["orderedEdits"], t["gtChars"]), "orderedWer": pct(t["orderedWordEdits"], t["gtWords"]),
        "insertions": t["insertions"], "deletions": t["deletions"], "substitutions": t["substitutions"],
        "spuriousCharRate": pct(t["unassignedChars"], t["gtChars"]),
        "spuriousWordRate": pct(t["unassignedWords"], t["gtWords"]),
        "falseScienceSymbols": t["falseScienceSymbols"],
        "falseScienceSymbolsPer1000ProseChars": round(1000.0 * t["falseScienceSymbolsInProse"] / t["proseChars"], 3)
        if t["proseChars"] else None,
        "gtChars": t["gtChars"],
    }


def score(pages: list[tuple[dict, dict]], seen: set | None = None) -> dict:
    """pages: (ground truth page, result page with 'words' [{text, box (px), seq}])."""
    by_category: dict[str, Accumulator] = defaultdict(Accumulator)
    by_group: dict[str, Accumulator] = defaultdict(Accumulator)
    by_condition: dict[str, dict[str, Accumulator]] = defaultdict(lambda: defaultdict(Accumulator))
    by_font_kind: dict[str, dict[str, Accumulator]] = defaultdict(lambda: defaultdict(Accumulator))
    classes = {name: Counter2() for name in ("subscript", "superscript", "charge", "arrow", "greek", "operator")}
    traps = {"units": 0, "corrections": 0, "exact": 0, "examples": []}
    # Review GPT-02: whole-page accounting. Nothing recognized may drop out of the evaluation.
    page_totals = {"gtChars": 0, "gtWords": 0, "orderedEdits": 0, "insertions": 0, "deletions": 0, "substitutions": 0,
                   "orderedWordEdits": 0, "unitEdits": 0, "unassignedChars": 0, "unassignedWords": 0,
                   "falseScienceSymbols": 0, "falseScienceSymbolsInProse": 0, "proseChars": 0}
    known = Accumulator()
    order_pairs = 0
    order_errors = 0
    spurious_chars = 0
    details = []
    clipped = 0
    for gt, result in pages:
        # A unit that extends beyond the page image was never fully visible: excluded and counted (review GPT, 12.2).
        width, height = gt.get("width"), gt.get("height")
        excluded = {u["id"] for u in gt["lines"] if width and not (u["box"][0] >= 0 and u["box"][1] >= 0 and
                                                                   u["box"][2] <= width and u["box"][3] <= height)}
        clipped += len(excluded)
        assigned, unassigned = assign(result.get("words", []), gt["lines"])
        excluded_words = {id(w) for i in excluded for w in assigned.get(i, [])}
        units = [u for u in gt["lines"] if u["id"] not in excluded]
        spurious_chars += sum(len(w["text"]) for w in unassigned)
        unassigned_text = norm(" ".join(w["text"] for w in sorted(unassigned, key=lambda w: w["seq"])))
        page_totals["unassignedChars"] += len(unassigned_text.replace(" ", ""))
        page_totals["unassignedWords"] += len(unassigned_text.split())
        page_totals["falseScienceSymbols"] += sum(c in SCIENCE_CHARS for c in unassigned_text)
        gt_page = norm(" ".join(u["text"] for u in units))
        ocr_page = norm(" ".join(w["text"] for w in sorted(result.get("words", []), key=lambda w: w["seq"])
                                 if id(w) not in excluded_words))
        page_totals["gtChars"] += len(gt_page)
        page_totals["gtWords"] += len(gt_page.split())
        for op in Levenshtein.editops(gt_page, ocr_page):
            key = {"insert": "insertions", "delete": "deletions", "replace": "substitutions"}[op.tag]
            page_totals[key] += 1
            page_totals["orderedEdits"] += 1
        page_totals["orderedWordEdits"] += Levenshtein.distance(gt_page.split(), ocr_page.split())
        first_seq = {}
        for unit in units:
            gt_text = norm(unit["text"])
            ocr = unit_text(assigned.get(unit["id"], []))
            if assigned.get(unit["id"]):
                first_seq[unit["id"]] = min(w["seq"] for w in assigned[unit["id"]])
            category = unit["category"]
            by_category[category].add(gt_text, ocr)
            group = "prose" if category in PROSE_CATEGORIES else (
                "expression" if category in EXPRESSION_CATEGORIES else "other")
            by_group[group].add(gt_text, ocr)
            if category in SCIENCE_CATEGORIES:
                by_group["science"].add(gt_text, ocr)
            if seen is not None and category in EXPRESSION_CATEGORIES:
                # review GPT-01: expressions that also occur in the model's training lines, reported apart
                key = "expressionSeenInTraining" if (gt["page"], unit["id"]) in seen else "expressionUnseen"
                by_group[key].add(gt_text, ocr)
            by_condition[gt["condition"]][group].add(gt_text, ocr)
            by_font_kind["unseenFont" if gt.get("testOnlyFont") else "seenFont"][group].add(gt_text, ocr)
            if unit.get("known"):
                known.add(gt_text, ocr)
            hits = char_hits(gt_text, ocr)
            unit_edits = Levenshtein.distance(gt_text, ocr)
            page_totals["unitEdits"] += unit_edits
            false_science = 0
            for op in Levenshtein.opcodes(gt_text, ocr):
                if op.tag in ("insert", "replace"):
                    false_science += sum(c in SCIENCE_CHARS for c in ocr[op.dest_start:op.dest_end])
            page_totals["falseScienceSymbols"] += false_science
            if category in PROSE_CATEGORIES:
                page_totals["falseScienceSymbolsInProse"] += false_science
                page_totals["proseChars"] += len(gt_text)
            for ch, hit in zip(gt_text, hits):
                if ch in SUB_CHARS:
                    classes["subscript"].add(hit)
                elif ch in SUP_CHARS:
                    classes["superscript"].add(hit)
                if ch in ARROWS:
                    classes["arrow"].add(hit)
                elif ch in GREEK:
                    classes["greek"].add(hit)
                elif ch in OPERATORS:
                    classes["operator"].add(hit)
            for m in CHARGE.finditer(gt_text):
                classes["charge"].add(all(hits[m.start():m.end()]))
            if unit.get("plausible"):
                traps["units"] += 1
                traps["exact"] += ocr == gt_text
                if any(ocr == norm(p) for p in unit["plausible"]):
                    traps["corrections"] += 1
                    traps["examples"].append({"printed": gt_text, "recognized": ocr})
            if gt_text != ocr:
                details.append({"page": gt["page"], "id": unit["id"], "category": category, "gt": gt_text,
                                "ocr": ocr})
        # reading order: neighbouring units of the same block (not table cells, not diagram labels)
        previous = None
        for unit in units:
            if unit.get("table") or unit.get("small"):
                previous = None
                continue
            if previous is not None and previous["block"] == unit["block"] and \
                    previous["id"] in first_seq and unit["id"] in first_seq:
                order_pairs += 1
                order_errors += first_seq[unit["id"]] < first_seq[previous["id"]]
            previous = unit
    return {
        "categories": {k: v.result() for k, v in sorted(by_category.items())},
        "groups": {k: v.result() for k, v in sorted(by_group.items())},
        "conditions": {c: {g: a.result() for g, a in sorted(d.items())} for c, d in sorted(by_condition.items())},
        "fonts": {c: {g: a.result() for g, a in sorted(d.items())} for c, d in sorted(by_font_kind.items())},
        "classes": {k: v.result() for k, v in classes.items()},
        "known": known.result(),
        "traps": traps,
        "readingOrder": {"pairs": order_pairs, "errors": order_errors,
                         "rate": round(100.0 * order_errors / order_pairs, 3) if order_pairs else None},
        "spuriousChars": spurious_chars,
        "clippedUnitsExcluded": clipped,
        "page": page_summary(page_totals),
        "errors": details,
    }
