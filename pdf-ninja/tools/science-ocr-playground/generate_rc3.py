#!/usr/bin/env python3
"""Benchmark sets for the RC3 selection rules (docs/ADVANCED_OCR_RC3.md): worksheet pages written for this purpose,
independent of any real document.

  rc3dev   tuning set (half of every list below, prose of the training books)
  rc3test  held-out set (the other half, prose of the test books); never used for tuning

Each page mixes the situations the selection rules decide:
  greek      legitimate Greek letters in chemistry (σ-Bindung, β-Carotin, δ⁺, ΔH, μmol, λmax, ρ(H₂O) ...)
  italic     italic sentences and calculations (italic a, p, o and v look like Greek letters)
  check      lines with a check mark at the end (a check mark is not a root sign); the mark is not ground truth
  root       real roots, with the radicand attached or as a separate word
  equation   reaction equations with states of matter and arrows
  calc       calculations with numbers, operators and units
  table      bordered tables of numbers and of ions
  structure  structure-formula drawings (atom letters and bonds; not ground truth)

    python generate_rc3.py --work <dir> [--sets rc3dev,rc3test]

Output: <work>/bench/<set>/page-NNN.{png,pdf,json} and manifest.json, like generate_challenge.py.
"""

from __future__ import annotations

import argparse
import json
import random
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from generate_cases import Page, tags_of  # noqa: E402
from sciocr import corpus, realistic  # noqa: E402
from sciocr.expressions import Sample  # noqa: E402
from sciocr.pdfwrap import write_image_pdf  # noqa: E402
from sciocr.render import CONDITIONS, FONTS, ITALIC_FONTS, TEST_FONTS, degrade, draw_runs, measure, rotate_box, \
    save_png  # noqa: E402
from sciocr.rich import n  # noqa: E402

GREEK = [
    "Die σ-Bindung ist rotationssymmetrisch.", "Die π-Bindung entsteht durch Überlappung von p-Orbitalen.",
    "β-Carotin ist ein Farbstoff der Karotte.", "α-D-Glucose und β-D-Glucose sind Anomere.",
    "Die α-Strahlung besteht aus Heliumkernen.", "γ-Strahlung ist elektromagnetische Strahlung.",
    "β-Strahlung besteht aus schnellen Elektronen.", "Die Reaktionsenthalpie beträgt ΔH = −92 kJ/mol.",
    "Die Temperatur steigt um ΔT = 5,4 K.", "Die Probe enthält 25 μmol Glucose.",
    "Natriumlicht hat die Wellenlänge λ = 589 nm.", "Das Absorptionsmaximum liegt bei λmax = 520 nm.",
    "Die Dichte beträgt ρ(H_{2}O) = 1,00 g/cm^{3}.", "Massenkonzentration: β(Ca^{2+}) = 312 mg/L",
    "Polare Bindung: H^{δ+}–Cl^{δ-}", "Am Sauerstoff-Atom liegt die Partialladung δ− vor.",
    "ω-3-Fettsäuren sind mehrfach ungesättigt.", "Das Protein bildet eine α-Helix und ein β-Faltblatt.",
    "Die Masse beträgt 50 μg.", "Für die Zeit gilt Δt = 30 s.", "Die π-Elektronen sind delokalisiert.",
    "Der Extinktionskoeffizient ε ist stoffspezifisch.", "Der Widerstand beträgt R = 4,7 kΩ.",
    "Die C=O-Bindung ist polar: C^{δ+}=O^{δ-}", "Die Massenkonzentration β(NaCl) beträgt 9 g/L.",
    "Der Bindungswinkel α beträgt 104,5°.", "Die Elektronegativitätsdifferenz ist ΔEN = 0,9.",
    "Im Benzol-Molekül gibt es ein π-Elektronensextett.", "Die Konzentration beträgt 0,5 μmol/L.",
    "β-Glucose ist stabiler als α-Glucose.", "Die Dichte von Ethanol ist ρ = 0,79 g/cm^{3}.",
    "Die Lösungsenthalpie ΔH ist positiv.",
]
ITALIC = [
    "Hinweis: Folgefehler werden bei richtigem Vorgehen berücksichtigt.", "(Zwischenergebnis: n(HCl) = 0,25 mol)",
    "Ersatzwert für Teilaufgabe c): c(KOH) = 0,2 mol/L", "Auch richtig: Angabe mit Zehnerpotenzen.",
    "Ein Reaktionspfeil oder ein Gleichgewichtspfeil wird akzeptiert.", "Angabe der Aggregatzustände nicht gefordert.",
    "Alternative: Berechnung über die Stoffmenge.", "Zusatzaufgabe für schnelle Schülerinnen und Schüler",
    "Die Lösung wird anschließend auf 250 mL aufgefüllt.", "Beobachtung: Die Lösung färbt sich gelb.",
    "Annahme: vollständige Protolyse der Säure", "Ergebnis: pH = 2,3 (gerundet)",
    "Natronlauge ist stark ätzend und wird mit Schutzbrille verwendet.", "(Ersatzergebnis: m(NaCl) = 5,8 g)",
    "Lösung: c(H_{2}SO_{4}) = 0,05 mol/L", "Bewertung: korrekte Formel, korrekte Einheit",
]
ROOTS = [
    "√2 ≈ 1,41", "x = √(a + b)", "a = √(b^{2} + c^{2})", "√ 16 = 4", "v = √(2 · g · h)", "√9 = 3",
    "x = √ 2,25 = 1,5", "c = √(K · c_{0})", "√ 0,04 = 0,2", "s = √(A)", "d = √(x^{2} + y^{2})", "√ 49 = 7",
]
EQUATIONS = [
    "HCl(aq) + NaOH(aq) → NaCl(aq) + H_{2}O(l)", "CaCO_{3}(s) + 2 HCl(aq) → CaCl_{2}(aq) + H_{2}O(l) + CO_{2}(g)",
    "CO_{2}(g) + H_{2}O(l) ⇌ H_{2}CO_{3}(aq)", "NH_{3}(g) + H_{2}O(l) ⇌ NH_{4}^{+}(aq) + OH^{-}(aq)",
    "Zn(s) + 2 HCl(aq) → ZnCl_{2}(aq) + H_{2}(g)", "H_{3}O^{+}(aq) + OH^{-}(aq) → 2 H_{2}O(l)",
    "CH_{3}COOH(aq) + H_{2}O(l) ⇌ CH_{3}COO^{-}(aq) + H_{3}O^{+}(aq)", "Ag^{+}(aq) + Cl^{-}(aq) → AgCl(s)",
    "2 H_{2}(g) + O_{2}(g) → 2 H_{2}O(l)", "Ba^{2+}(aq) + SO_{4}^{2-}(aq) → BaSO_{4}(s)",
    "HSO_{4}^{-}(aq) + H_{2}O(l) ⇌ SO_{4}^{2-}(aq) + H_{3}O^{+}(aq)", "Mg(s) + 2 H^{+}(aq) → Mg^{2+}(aq) + H_{2}(g)",
    "KOH(aq) + HNO_{3}(aq) → KNO_{3}(aq) + H_{2}O(l)", "CaO(s) + H_{2}O(l) → Ca(OH)_{2}(aq)",
    "H_{2}SO_{4}(aq) + 2 H_{2}O(l) → SO_{4}^{2-}(aq) + 2 H_{3}O^{+}(aq)", "Cu^{2+}(aq) + Fe(s) → Cu(s) + Fe^{2+}(aq)",
]
CALCS = [
    "pOH = −lg(10^{-3}) = 3", "pH = 14 − 3 = 11", "n = c · V = 0,1 mol/L · 0,02 L = 0,002 mol",
    "m = n · M = 0,5 mol · 58,44 g/mol = 29,22 g", "c = n : V = 0,75 mol : 1,5 L = 0,5 mol/L",
    "M(KOH) = 39,10 g/mol + 16,00 g/mol + 1,01 g/mol = 56,11 g/mol", "c(H_{3}O^{+}) = 10^{-4} mol/L",
    "pH = −lg(0,001) = 3", "V = 20,0 mL + 5,0 mL = 25,0 mL", "w = 4,5 g : 150 g = 0,03 = 3 %",
    "n(OH^{-}) = 0,2 mol/L · 0,05 L = 0,01 mol", "pH ≈ 8,5", "T = 25 °C + 273 = 298 K", "pOH = 14 − pH = 4",
    "c(NaCl) = 0,154 mol/L ≈ 0,15 mol/L", "M(CaCO_{3}) = 100,09 g/mol",
]
CHECKED = [
    "Formel und Einheit korrekt", "Gleichgewichtspfeil und Aggregatzustände korrekt", "Säure und Base benannt",
    "Ladungen der Ionen korrekt", "Rechenweg vollständig", "Ergebnis mit Einheit", "Elektronenpaare korrekt",
    "Erklärung über die Löslichkeit", "Produkte korrekt benannt", "Koeffizienten korrekt",
]
HEADINGS = ["Aufgabe 1 (6 BE)", "Aufgabe 2 (8 BE)", "Aufgabe 3 (5 BE)", "Erwartungshorizont", "Materialteil",
            "Versuchsauswertung", "Lösungsskizze"]
TABLE_HEADERS = [("Messung", "Volumen in mL", "Temperatur in °C"), ("Probe", "Masse in g", "pH-Wert")]
ION_NAMES = [("Natrium", "Na^{+}"), ("Kalium", "K^{+}"), ("Calcium", "Ca^{2+}"), ("Magnesium", "Mg^{2+}"),
             ("Chlorid", "Cl^{-}"), ("Sulfat", "SO_{4}^{2-}"), ("Nitrat", "NO_{3}^{-}"), ("Hydrogencarbonat", "HCO_{3}^{-}"),
             ("Fluorid", "F^{-}"), ("Eisen(II)", "Fe^{2+}")]

SETS = {"rc3dev": (0, "train", 14), "rc3test": (1, "test", 14)}   # list half, prose books, pages


def half(items: list, parity: int) -> list:
    return [x for i, x in enumerate(items) if i % 2 == parity]


def sample(text: str, category: str) -> Sample:
    return Sample(realistic.runs(text), category, {"known"}, known=True)


def italic_line(page: Page, rng: random.Random, text: str, category: str) -> None:
    regular = page.font
    page.font = rng.choice(list(ITALIC_FONTS))
    try:
        page.line(sample(text, category), indent=rng.choice([0, page.dpi * 0.3]))
    finally:
        page.font = regular


def checked_line(page: Page, rng: random.Random, text: str) -> None:
    """A line with a check mark after a gap; the mark is drawn but is not ground truth."""
    if not page.line(sample(text, "check")):
        return
    entry = page.lines[-1]
    style = page.style()
    x = entry["box"][2] + style.size_px * rng.uniform(0.4, 1.5)
    baseline = entry["box"][1] + style.size_px * 0.8
    draw_runs(page.draw, x, baseline, [n("✓")], style)
    entry["check"] = True


def structure(page: Page, rng: random.Random) -> None:
    """A structure-formula drawing: atom letters joined by bonds, lone pairs as bars. Not ground truth."""
    style = page.style()
    step = style.size_px * 2.2
    if not page.room(6):
        return
    x0 = page.margin + page.dpi * rng.uniform(0.5, 1.5)
    y0 = page.y + step
    lw = max(1, round(page.dpi / 120))
    chain = rng.randint(2, 4)
    for k in range(chain):
        cx = x0 + k * step
        draw_runs(page.draw, cx, y0 + style.size_px * 0.35, [n("C")], style)
        for dy in (-step, step):
            page.draw.line([(cx + style.size_px * 0.3, y0 + dy * 0.25), (cx + style.size_px * 0.3, y0 + dy * 0.7)],
                           fill=0, width=lw)
            draw_runs(page.draw, cx, y0 + dy + style.size_px * 0.35, [n(rng.choice("HHHO"))], style)
        if k:
            page.draw.line([(cx - step + style.size_px * 0.8, y0), (cx - style.size_px * 0.2, y0)], fill=0, width=lw)
    ex = x0 + chain * step
    page.draw.line([(ex - step + style.size_px * 0.8, y0), (ex - style.size_px * 0.2, y0)], fill=0, width=lw)
    draw_runs(page.draw, ex, y0 + style.size_px * 0.35, [n("O")], style)
    page.draw.line([(ex, y0 - style.size_px * 0.9), (ex + style.size_px * 0.7, y0 - style.size_px * 0.9)], fill=0,
                   width=lw)
    page.draw.line([(ex + style.size_px * 0.8, y0), (ex + step - style.size_px * 0.2, y0)], fill=0, width=lw)
    draw_runs(page.draw, ex + step, y0 + style.size_px * 0.35, [n("H")], style)
    page.y = y0 + step * 1.6
    page.block += 1


def table(page: Page, rng: random.Random) -> None:
    if rng.random() < 0.5:
        header = rng.choice(TABLE_HEADERS)
        rows = [[Sample([n(h)], "table_header") for h in header]]
        for i in range(rng.randint(3, 5)):
            rows.append([Sample([n(str(i + 1))], "table_number"),
                         Sample([n(f"{rng.uniform(1, 250):.1f}".replace(".", ","))], "table_number"),
                         Sample([n(f"{rng.uniform(5, 45):.1f}".replace(".", ","))], "table_number")])
    else:
        rows = [[Sample([n(h)], "table_header") for h in ("Kationen", "mg/L", "Anionen", "mg/L")]]
        names = rng.sample(ION_NAMES, 6)
        for (a, ia), (b, ib) in zip(names[:3], names[3:]):
            rows.append([sample(f"{a} ({ia})", "table_ion"),
                         Sample([n(f"{rng.uniform(0.5, 400):.1f}".replace(".", ","))], "table_number"),
                         sample(f"{b} ({ib})", "table_ion"),
                         Sample([n(str(rng.randint(5, 1200)))], "table_number")])
    page.table(rows)
    page.gap()


class Cycle:
    """Draws from a list without repetition until it is used up, then starts a new shuffled round."""

    def __init__(self, items: list, rng: random.Random):
        self.items, self.rng, self.queue = list(items), rng, []

    def next(self):
        if not self.queue:
            self.queue = self.rng.sample(self.items, len(self.items))
        return self.queue.pop()


def build_page(page: Page, rng: random.Random, pools: dict, prose: list[str]) -> None:
    page.line(Sample([n(rng.choice(HEADINGS))], "heading"), size_pt=page.size_pt * 1.3)
    page.gap()
    blocks = ["greek", "italic", "check", "root", "equation", "calc", "table", "structure", "prose"]
    rng.shuffle(blocks)
    for block in blocks:
        if not page.room(4):
            break
        if block == "table":
            table(page, rng)
            continue
        if block == "structure":
            structure(page, rng)
            continue
        if block == "prose":
            page.paragraph(prose.pop(), "prose_de")
            page.gap()
            continue
        for _ in range(rng.randint(2, 4)):
            if not page.room(1):
                break
            if block == "italic":
                italic_line(page, rng, pools["italic"].next(), "italic")
            elif block == "check":
                checked_line(page, rng, pools["check"].next())
            else:
                page.line(sample(pools[block].next(), block), indent=rng.choice([0, 0, page.dpi * 0.3]))
        page.gap()


def build(name: str, seed: int, work: Path) -> None:
    parity, books, pages = SETS[name]
    out = work / "bench" / name
    out.mkdir(parents=True, exist_ok=True)
    rng = random.Random(f"{seed}-{name}")
    lists = {"greek": half(GREEK, parity), "italic": half(ITALIC, parity), "root": half(ROOTS, parity),
             "equation": half(EQUATIONS, parity), "calc": half(CALCS, parity)}
    lists["italic"] += lists["greek"][:5] + lists["calc"][:3]
    lists["check"] = half(CHECKED, parity) + lists["equation"][:4] + lists["calc"][:4]
    pools = {k: Cycle(v, rng) for k, v in lists.items()}
    prose = [p for p in corpus.prose(work, "de", books) if 150 < len(p) < 600]
    rng.shuffle(prose)
    conditions = list(CONDITIONS)
    manifest = []
    for page_no in range(pages):
        condition = conditions[page_no % len(conditions)]
        dpi = CONDITIONS[condition][0]
        font = rng.choice(TEST_FONTS)
        page = Page(dpi, font, rng.choice([10, 11, 12, 12]), rng)
        build_page(page, rng, pools, prose)
        image, angle = degrade(page.image, condition, rng)
        for line in page.lines:
            line["box"] = [round(v, 1) for v in rotate_box(line["box"], angle, image.size)]
        stem = f"page-{page_no:03d}"
        save_png(image, out / f"{stem}.png", dpi)
        write_image_pdf([(image, dpi)], out / f"{stem}.pdf")
        meta = {"page": stem, "split": name, "condition": condition, "dpi": dpi, "font": font,
                "testOnlyFont": FONTS[font][2], "sizePt": page.size_pt, "rotation": round(angle, 3), "kind": None,
                "width": image.size[0], "height": image.size[1], "lines": page.lines}
        (out / f"{stem}.json").write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
        manifest.append({k: v for k, v in meta.items() if k != "lines"} | {"lineCount": len(page.lines)})
    (out / "manifest.json").write_text(json.dumps({"seed": seed, "split": name, "pages": manifest}, indent=1),
                                       encoding="utf-8")
    print(f"{name}: {len(manifest)} pages, {sum(p['lineCount'] for p in manifest)} units -> {out}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--work", type=Path, required=True)
    ap.add_argument("--seed", type=int, default=20261220)
    ap.add_argument("--sets", default="rc3dev,rc3test")
    a = ap.parse_args()
    for name in a.sets.split(","):
        build(name, a.seed, a.work)


if __name__ == "__main__":
    main()
