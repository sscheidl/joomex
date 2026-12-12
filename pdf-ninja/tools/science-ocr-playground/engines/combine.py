#!/usr/bin/env python3
"""Offline prototype of the profile "Science & Technology" as a combination of two recognitions of the same page.

Words of the standard recognition (deu+eng) and of the science model are grouped by overlapping boxes. A group takes
the science words when one of them contains a character the standard models cannot write (outside their alphabet);
otherwise it keeps the standard words. The decision looks only at characters, never at chemistry.

    python engines/combine.py --work <dir> --split dev --standard cli-fast --science cli-b6k --name comb-b6k \
        --alphabet <deu.lstm-unicharset> <eng.lstm-unicharset>
"""
import argparse
import json
from pathlib import Path


def unicharset(path: Path) -> set[str]:
    lines = path.read_text(encoding="utf-8").split("\n")
    count = int(lines[0])
    return {line.split(" ")[0] for line in lines[1:count + 1] if line}


RULE = "threshold"
PUNCT = False
SCI_FLOOR = 0.0
CONFIDENT = 101.0   # standard words at or above this confidence (0-100) are kept even against special characters


def overlap(a, b) -> bool:
    ix = min(a[2], b[2]) - max(a[0], b[0])
    iy = min(a[3], b[3]) - max(a[1], b[1])
    if ix <= 0 or iy <= 0:
        return False
    area = min((a[2] - a[0]) * (a[3] - a[1]), (b[2] - b[0]) * (b[3] - b[1]))
    return ix * iy >= 0.2 * area


def combine(standard: list[dict], science: list[dict], alphabet: set[str]) -> list[dict]:
    nodes = [("s", i) for i in range(len(standard))] + [("x", i) for i in range(len(science))]
    parent = {n: n for n in nodes}

    def find(n):
        while parent[n] != n:
            parent[n] = parent[parent[n]]
            n = parent[n]
        return n

    for i, w in enumerate(standard):
        for j, v in enumerate(science):
            if overlap(w["box"], v["box"]):
                parent[find(("s", i))] = find(("x", j))
    groups = {}
    for n in nodes:
        groups.setdefault(find(n), []).append(n)
    out = []
    for members in groups.values():
        sci = sorted((science[i] for k, i in members if k == "x"), key=lambda w: w["seq"])
        std = sorted((standard[i] for k, i in members if k == "s"), key=lambda w: w["seq"])
        special = any(ch not in alphabet and not ch.isspace() for w in sci for ch in w["text"])
        confident = bool(std) and all(w.get("conf", 0) >= CONFIDENT for w in std)
        if PUNCT:   # a standard word without letters or digits (">", "—", "<") is no prose to protect
            confident = confident and all(any(c.isalnum() for c in w["text"]) for w in std)
        if RULE == "conf" and std and sci:
            confident = confident or min(w.get("conf", 0) for w in sci) < min(w.get("conf", 0) for w in std)
        doubtful = bool(sci) and min(w.get("conf", 0) for w in sci) < SCI_FLOOR   # the science reading is unsure itself
        chosen = sci if ((special and not confident and not doubtful) or not std) else std
        if std:
            anchor = std[0]["seq"]
        else:   # only the science model saw something here: place it after the nearest standard word
            cx, cy = (sci[0]["box"][0] + sci[0]["box"][2]) / 2, (sci[0]["box"][1] + sci[0]["box"][3]) / 2
            near = min(standard, key=lambda w: abs((w["box"][1] + w["box"][3]) / 2 - cy) * 4 +
                       abs((w["box"][0] + w["box"][2]) / 2 - cx), default=None)
            anchor = near["seq"] + 0.5 if near else 1e9
        for k, w in enumerate(chosen):
            out.append(dict(w, order=(anchor, k)))
    out.sort(key=lambda w: w["order"])
    return out


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--work", type=Path, required=True)
    ap.add_argument("--split", default="dev")
    ap.add_argument("--standard", required=True)
    ap.add_argument("--science", required=True)
    ap.add_argument("--name", required=True)
    ap.add_argument("--alphabet", nargs="+", type=Path, required=True)
    ap.add_argument("--confident", type=float, default=101.0)
    ap.add_argument("--rule", choices=["threshold", "conf"], default="threshold")
    ap.add_argument("--punct", action="store_true")
    ap.add_argument("--sci-floor", type=float, default=0.0)
    a = ap.parse_args()
    global CONFIDENT, RULE, PUNCT
    PUNCT = a.punct
    global SCI_FLOOR
    SCI_FLOOR = a.sci_floor
    CONFIDENT = a.confident
    RULE = a.rule
    alphabet = set().union(*(unicharset(p) for p in a.alphabet))
    src_std = a.work / "results" / a.standard / a.split
    src_sci = a.work / "results" / a.science / a.split
    out = a.work / "results" / a.name / a.split
    out.mkdir(parents=True, exist_ok=True)
    for f in sorted(src_std.glob("page-*.json")):
        std = json.loads(f.read_text())
        sci = json.loads((src_sci / f.name).read_text())
        words = combine(std["words"], sci["words"], alphabet)
        for i, w in enumerate(words):
            w["seq"] = i
        (out / f.name).write_text(json.dumps({"words": words, "seconds": std["seconds"] + sci["seconds"],
                                              "peakKiB": max(std["peakKiB"], sci["peakKiB"])}, ensure_ascii=False))
    print("ok", out)


if __name__ == "__main__":
    main()
