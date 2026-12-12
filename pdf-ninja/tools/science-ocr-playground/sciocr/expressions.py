"""Generators of scientific expressions, inline sentences and prose lines (first-party, deterministic per seed).

Every generator returns a Sample. Formulas are composed at random from element symbols, counts, groups, charges and
states, so the set is not dominated by a few memorable formulas; valid, unusual and invalid formulas occur alike.
"Trap" samples are deliberately wrong versions of well-known expressions and carry the plausible "corrected" forms,
so the benchmark can count unauthorized corrections.
"""

from __future__ import annotations

import random
from dataclasses import dataclass, field

from .rich import Run, concat, n, semantic, sub, sup

ELEMENTS_COMMON = ["H", "C", "N", "O", "S", "P", "Cl", "Na", "K", "Ca", "Mg", "Fe", "Cu", "Zn", "Al", "Ag", "Ba",
                   "Br", "I", "F", "Mn", "Cr", "Pb", "Si", "Li", "Sn", "Hg", "Ni", "Co", "Ti", "B", "Au", "Sr", "Be"]
ELEMENT_WEIGHTS = [10, 9, 7, 10, 6, 4, 6, 6, 5, 5, 4, 5, 4, 3, 3, 3, 2, 2, 2, 2, 2, 2, 2, 2, 2, 1, 1, 1, 1, 1, 1, 1,
                   1, 1]
GROUPS = [["O", "H"], ["N", "O3"], ["S", "O4"], ["C", "O3"], ["P", "O4"], ["N", "H4"], ["C", "H3"], ["C", "N"],
          ["C", "O", "O", "H"], ["N", "H3"], ["H2", "O"], ["C", "H2"], ["S", "O3"], ["N", "O2"], ["Cl", "O3"]]
STATES = ["(aq)", "(s)", "(l)", "(g)"]
ARROWS = ["→", "→", "→", "⇌", "⇌", "⇄", "="]

GREEK_LOWER = list("αβγδεηθκλμνπρστφχψω")
GREEK_UPPER = list("ΔΣΩΦΘΛΠ")
OPERATORS = list("−×÷·±≤≥≈≠")


@dataclass
class Sample:
    runs: list[Run]
    category: str
    tags: set[str] = field(default_factory=set)
    plausible: list[str] = field(default_factory=list)   # corrected forms a recognizer must NOT produce (traps)
    known: bool = False                                    # a well-known textbook expression

    @property
    def text(self) -> str:
        return semantic(self.runs)


def _count(rng: random.Random, high: int = 12) -> str:
    r = rng.random()
    if r < 0.45:
        return ""
    if r < 0.85:
        return str(rng.randint(2, 6))
    return str(rng.randint(2, high))


def _element(rng: random.Random) -> str:
    return rng.choices(ELEMENTS_COMMON, ELEMENT_WEIGHTS)[0]


def _group_runs(parts: list[str]) -> list[Run]:
    runs: list[Run] = []
    for part in parts:
        symbol = part.rstrip("0123456789")
        digits = part[len(symbol):]
        runs.append(n(symbol))
        if digits:
            runs.append(sub(digits))
    return runs


def formula_runs(rng: random.Random, max_terms: int = 4) -> list[Run]:
    """A random molecular formula (neutral), possibly with a group in parentheses."""
    runs: list[Run] = []
    terms = rng.randint(1, max_terms)
    used_group = False
    for _ in range(terms):
        if not used_group and rng.random() < 0.18:
            used_group = True
            group = rng.choice(GROUPS)
            count = rng.choice(["2", "2", "3", "4", ""])
            if count:
                runs += [n("(")] + _group_runs(group) + [n(")"), sub(count)]
            else:
                runs += _group_runs(group)
            continue
        runs.append(n(_element(rng)))
        c = _count(rng)
        if c:
            runs.append(sub(c))
    if len(runs) == 1 and rng.random() < 0.7:
        runs.append(sub(str(rng.randint(2, 4))))
    return concat(runs)


def charge_text(rng: random.Random) -> str:
    sign = rng.choice(["+", "-"])
    magnitude = rng.choices(["", "2", "3", "4"], [5, 4, 2, 1])[0]
    return magnitude + sign


def ion_runs(rng: random.Random) -> list[Run]:
    if rng.random() < 0.12:
        # complex ion: [M(L)n]^z
        metal = rng.choice(["Cu", "Fe", "Co", "Ni", "Ag", "Zn", "Cr", "Al"])
        ligand = rng.choice([["N", "H3"], ["H2", "O"], ["C", "N"], ["O", "H"], ["Cl"]])
        count = rng.choice(["2", "4", "6"])
        return concat(n("["), n(metal), n("("), _group_runs(ligand), n(")"), sub(count), n("]"),
                      sup(charge_text(rng)))
    base = formula_runs(rng, 3)
    return concat(base, sup(charge_text(rng)))


def state_runs(rng: random.Random, runs: list[Run]) -> list[Run]:
    if rng.random() < 0.25:
        return concat(runs, n(rng.choice(STATES)))
    return runs


def species_runs(rng: random.Random) -> list[Run]:
    r = rng.random()
    if r < 0.3:
        runs = ion_runs(rng)
    else:
        runs = formula_runs(rng, 3)
    return state_runs(rng, runs)


def equation_runs(rng: random.Random) -> list[Run]:
    def side(k: int) -> list[Run]:
        runs: list[Run] = []
        for i in range(k):
            if i:
                runs.append(n(" + "))
            if rng.random() < 0.4:
                runs.append(n(str(rng.randint(2, 6)) + " "))
            runs += species_runs(rng)
        return runs

    arrow = rng.choice(ARROWS)
    return concat(side(rng.randint(1, 3)), n(f" {arrow} "), side(rng.randint(1, 3)))


def hydrate_runs(rng: random.Random) -> list[Run]:
    return concat(formula_runs(rng, 3), n(rng.choice([" · ", "·", " · "])), n(str(rng.randint(2, 10)) + " "),
                  n("H"), sub("2"), n("O"))


# ---- mathematics, physics, units ----

def _number(rng: random.Random, german: bool) -> str:
    r = rng.random()
    if r < 0.4:
        return str(rng.randint(1, 999))
    value = f"{rng.uniform(0.01, 500):.{rng.randint(1, 3)}f}"
    return value.replace(".", ",") if german else value


UNITS_SIMPLE = ["mol/L", "g/mol", "mol", "g", "mg", "kg", "L", "mL", "K", "°C", "J", "kJ", "kJ/mol", "nm", "m/s",
                "mg/L", "Pa", "hPa", "bar", "V", "A", "W", "s", "min", "%", "‰", "Ω", "μg", "μm", "μL", "mmol"]


def unit_runs(rng: random.Random) -> list[Run]:
    r = rng.random()
    if r < 0.55:
        return [n(rng.choice(UNITS_SIMPLE))]
    if r < 0.75:
        a, b = rng.choice([("mol", "L"), ("kJ", "mol"), ("g", "mol"), ("J", "K"), ("m", "s"), ("g", "cm")])
        exp = rng.choice(["-1", "-1", "-2", "-3"])
        return concat(n(f"{a} · {b}" if rng.random() < 0.5 else f"{a}·{b}"), sup(exp))
    unit = rng.choice(["cm", "m", "dm", "mm", "s", "m/s"])
    return concat(n(unit), sup(rng.choice(["2", "3", "-1", "-2"])))


def power_of_ten_runs(rng: random.Random, german: bool) -> list[Run]:
    mantissa = _number(rng, german)
    sep = rng.choice([" · ", " × ", "·", "×"])
    exp = rng.choice(["-", "", "-"]) + str(rng.randint(1, 14))
    return concat(n(mantissa + sep + "10"), sup(exp))


def math_runs(rng: random.Random, german: bool) -> list[Run]:
    var = lambda: rng.choice(list("cnmVTpxyzksvtEFQRU") + GREEK_LOWER[:10] + ["Δ" + rng.choice("THGsStV")])
    rel = lambda: rng.choice(["=", "=", "≈", "≤", "≥", "≠", "<", ">"])
    kind = rng.randint(0, 9)
    if kind == 0:
        return concat(n(f"{var()} {rel()} "), n(_number(rng, german) + " "), unit_runs(rng))
    if kind == 1:
        return concat(n(f"{var()} = {var()}/{var()}"))
    if kind == 2:
        return concat(n(f"{var()} {rel()} "), power_of_ten_runs(rng, german), n(" "), unit_runs(rng))
    if kind == 3:
        a, b, c = var(), var(), var()
        return concat(n(a), sup("2"), n(f" + {b}"), sup("2"), n(f" = {c}"), sup("2"))
    if kind == 4:
        return concat(n(f"{var()} {rng.choice(['+', '−', '·', '×', '÷'])} {var()} {rel()} {var()}"))
    if kind == 5:
        return concat(n(f"pH {rel()} {rng.randint(0, 14)}" + ("," + str(rng.randint(0, 9)) if german else "")))
    if kind == 6:
        return concat(n(f"{var()} = {var()} · {var()}"), sup(rng.choice(["2", "3", "-1"])))
    if kind == 7:
        return concat(n(f"{_number(rng, german)} ± {_number(rng, german)} "), unit_runs(rng))
    if kind == 8:
        return concat(n("10"), sup(rng.choice(["-", ""]) + str(rng.randint(1, 9))), n(" "), unit_runs(rng))
    return concat(n(f"Δ{rng.choice('HGST')} = {rng.choice(['−', '', '+'])}{_number(rng, german)} "), unit_runs(rng))


def symbol_runs(rng: random.Random) -> list[Run]:
    pool = GREEK_LOWER + GREEK_UPPER + OPERATORS + ["→", "⇌", "⇄", "←", "↔", "°", "√", "∞", "‰"]
    k = rng.randint(3, 7)
    return [n(" ".join(rng.choice(pool) for _ in range(k)))]


def expression(rng: random.Random, category: str, german: bool = True) -> Sample:
    if category == "formula":
        r = rng.random()
        runs = hydrate_runs(rng) if r < 0.1 else state_runs(rng, formula_runs(rng))
        return Sample(runs, "formula")
    if category == "ion":
        return Sample(state_runs(rng, ion_runs(rng)), "ion")
    if category == "equation":
        return Sample(equation_runs(rng), "equation")
    if category == "math":
        return Sample(math_runs(rng, german), "math")
    if category == "symbol":
        return Sample(symbol_runs(rng), "symbol")
    raise ValueError(category)


# ---- traps: printed wrong, a corrected version is plausible ----

def _f(text: str) -> list[Run]:
    """Parses a compact notation: '_' starts a subscript group, '^' a superscript group, '{...}' delimits."""
    runs: list[Run] = []
    i = 0
    while i < len(text):
        c = text[i]
        if c in "_^" and i + 1 < len(text) and text[i + 1] == "{":
            end = text.index("}", i)
            runs.append((text[i + 2:end], "sub" if c == "_" else "sup"))
            i = end + 1
        else:
            runs.append(n(c))
            i += 1
    return concat(runs)


TRAPS = [
    ("H_{3}O", ["H₂O", "H₃O⁺"]), ("H_{2}O_{3}", ["H₂O₂", "H₂O"]), ("H^{2}O", ["H₂O"]), ("C_{2}O", ["CO₂"]),
    ("NaCl_{2}", ["NaCl"]), ("CaCl", ["CaCl₂"]), ("H_{2}SO_{5}", ["H₂SO₄"]), ("H_{3}SO_{4}", ["H₂SO₄"]),
    ("HNO_{4}", ["HNO₃"]), ("CO_{3}^{2+}", ["CO₃²⁻"]), ("SO_{4}^{3-}", ["SO₄²⁻"]), ("Fe^{4+}", ["Fe³⁺", "Fe²⁺"]),
    ("Na^{2+}", ["Na⁺"]), ("Cl^{+}", ["Cl⁻"]), ("OH^{+}", ["OH⁻"]), ("NH_{3}^{+}", ["NH₄⁺"]), ("NH_{4}^{-}", ["NH₄⁺"]),
    ("Ca^{+}", ["Ca²⁺"]), ("Mg^{3+}", ["Mg²⁺"]), ("H_{2}O^{+}", ["H₃O⁺"]), ("PO_{4}^{2-}", ["PO₄³⁻"]),
    ("2 H_{2} + O_{2} → 3 H_{2}O", ["2 H₂ + O₂ → 2 H₂O"]), ("H_{2} + O_{2} → H_{2}O", ["2 H₂ + O₂ → 2 H₂O"]),
    ("CH_{4} + O_{2} → CO_{2} + H_{2}O", ["CH₄ + 2 O₂ → CO₂ + 2 H₂O"]),
    ("Na + Cl_{2} → NaCl", ["2 Na + Cl₂ → 2 NaCl"]), ("N_{2} + H_{2} ⇌ NH_{3}", ["N₂ + 3 H₂ ⇌ 2 NH₃"]),
    ("H_{2}CO_{3} + H_{2}O → HCO_{3}^{-} + H_{3}O^{+}", ["H₂CO₃ + H₂O ⇌ HCO₃⁻ + H₃O⁺"]),
    ("HCl + H_{2}O ⇌ Cl^{+} + H_{3}O^{+}", ["HCl + H₂O → Cl⁻ + H₃O⁺"]),
    ("Fe + O_{2} → Fe_{2}O_{2}", ["4 Fe + 3 O₂ → 2 Fe₂O₃"]), ("C_{6}H_{12}O_{5}", ["C₆H₁₂O₆"]),
    ("CuSO_{4} · 4 H_{2}O", ["CuSO₄ · 5 H₂O"]), ("NaOH + HCl → NaCl + H_{3}O", ["NaOH + HCl → NaCl + H₂O"]),
    ("CaCO_{3} → CaO + CO", ["CaCO₃ → CaO + CO₂"]), ("Zn + 2 HCl → ZnCl + H_{2}", ["Zn + 2 HCl → ZnCl₂ + H₂"]),
    ("[Cu(NH_{3})_{4}]^{3+}", ["[Cu(NH₃)₄]²⁺"]), ("Al_{3}O_{2}", ["Al₂O₃"]), ("MgO_{2}", ["MgO"]),
    ("KMnO_{3}", ["KMnO₄"]), ("CH_{3}COH", ["CH₃COOH"]), ("C_{2}H_{5}OH_{2}", ["C₂H₅OH"]),
    ("10^{2} mol/L", ["10⁻² mol/L"]), ("pH ≥ 15", ["pH ≤ 14"]), ("E = m · c^{3}", ["E = m · c²"]),
    ("ΔT ≈ −25 K", ["ΔT ≈ 25 K"]), ("c = V/n", ["c = n/V"]), ("NaCl → Na^{+} + Cl^{+}", ["NaCl → Na⁺ + Cl⁻"]),
    ("SO_{4}^{2+}", ["SO₄²⁻"]), ("NO_{3}^{2-}", ["NO₃⁻"]), ("HCO_{3}^{2-}", ["HCO₃⁻", "CO₃²⁻"]),
    ("H_{3}O^{-}", ["H₃O⁺"]), ("Fe_{3}O_{3}", ["Fe₂O₃", "Fe₃O₄"]), ("O_{3}^{2-}", ["O²⁻", "CO₃²⁻"]),
]

KNOWN = [
    "H_{2}O", "H_{2}SO_{4}", "H_{3}O^{+}", "OH^{-}", "SO_{4}^{2-}", "CO_{3}^{2-}", "Fe^{3+}", "Ca^{2+}",
    "CH_{3}COOH(aq)", "[Cu(NH_{3})_{4}]^{2+}", "CuSO_{4} · 5 H_{2}O", "2 H_{2} + O_{2} → 2 H_{2}O",
    "H_{2}CO_{3} + H_{2}O ⇌ HCO_{3}^{-} + H_{3}O^{+}", "10^{-2} mol/L", "ΔT ≈ 25 K", "pH ≤ 7", "α + β = γ",
    "c = n/V", "NaCl", "CO_{2}", "NH_{4}^{+}", "HCO_{3}^{-}", "Mg^{2+}", "Na^{+}", "K^{+}", "Cl^{-}", "NO_{3}^{-}",
    "C_{6}H_{12}O_{6}", "CaCO_{3}", "NH_{3}", "CH_{4} + 2 O_{2} → CO_{2} + 2 H_{2}O", "N_{2} + 3 H_{2} ⇌ 2 NH_{3}",
    "CaCO_{3} → CaO + CO_{2}", "Zn + 2 HCl → ZnCl_{2} + H_{2}", "Fe_{2}O_{3}", "Al_{2}O_{3}", "KMnO_{4}",
    "C_{2}H_{5}OH", "HCl + H_{2}O → Cl^{-} + H_{3}O^{+}", "Ba^{2+} + SO_{4}^{2-} → BaSO_{4}(s)",
    "Ag^{+} + Cl^{-} → AgCl(s)", "PO_{4}^{3-}", "Al^{3+}", "Fe^{2+}", "Cu^{2+}", "Zn^{2+}", "SiO_{2}", "H_{2}O_{2}",
]


def trap_samples() -> list[Sample]:
    out = []
    for text, plausible in TRAPS:
        runs = _f(text)
        out.append(Sample(runs, "trap", {"trap"}, plausible=plausible))
    return out


def known_samples() -> list[Sample]:
    out = []
    for text in KNOWN:
        runs = _f(text)
        category = "equation" if any(a in text for a in "→⇌") else ("ion" if "^" in text and "mol" not in text
                                                                     else "formula")
        if "mol/L" in text or "ΔT" in text or "pH" in text or "α" in text or "c = n" in text:
            category = "math"
        out.append(Sample(runs, category, {"known"}, known=True))
    return out


# ---- inline sentences ----

INLINE_DE = [
    "Gibt man {a} zu {b}, entsteht {c}.", "Die Lösung enthält {a} und {b}.",
    "In der Tabelle ist der Gehalt an {a} in mg/L angegeben.", "Formuliere die Reaktionsgleichung für {e}.",
    "Berechne die Stoffmenge von {a}, wenn {m} gilt.", "Erkläre, warum {a} mit {b} reagiert.",
    "Beim Erhitzen zerfällt {a} zu {b} und {c}.", "Die Konzentration beträgt {m}.",
    "Es gilt {m}, also ist die Lösung sauer.", "Das Ion {a} wird mit {b} nachgewiesen.",
    "Bestimme die Masse von {a} in der Probe.", "Aufgabe 3: Gib die Formel von {a} an und benenne {b}.",
    "Notiere die Gleichung {e} und erläutere sie.", "Die Temperatur steigt um {m}.",
    "Die Ionen {a} und {b} bilden einen Niederschlag.", "Im Gleichgewicht {e} liegt {a} vor.",
]
INLINE_EN = [
    "Adding {a} to {b} produces {c}.", "The solution contains {a} and {b}.",
    "Write the balanced equation for {e}.", "Calculate the amount of {a} if {m}.",
    "Explain why {a} reacts with {b}.", "On heating, {a} decomposes into {b} and {c}.",
    "The concentration is {m}.", "The ion {a} is detected with {b}.", "Determine the mass of {a} in the sample.",
    "In the equilibrium {e}, {a} is formed.", "The temperature rises by {m}.",
    "Task 2: give the formula of {a} and name {b}.",
]


def inline_sample(rng: random.Random, german: bool) -> Sample:
    template = rng.choice(INLINE_DE if german else INLINE_EN)
    slots = {
        "a": species_runs(rng), "b": species_runs(rng), "c": species_runs(rng),
        "e": equation_runs(rng) if rng.random() < 0.5 else concat(species_runs(rng), n(" → "), species_runs(rng)),
        "m": math_runs(rng, german),
    }
    runs: list[Run] = []
    i = 0
    while i < len(template):
        if template[i] == "{":
            key = template[i + 1]
            runs += slots[key]
            i += 3
        else:
            j = template.find("{", i)
            j = len(template) if j < 0 else j
            runs.append(n(template[i:j]))
            i = j
    return Sample(concat(runs), "inline_de" if german else "inline_en")


# ---- tables and labels ----

ION_NAMES_DE = [("Calcium", "Ca^{2+}"), ("Magnesium", "Mg^{2+}"), ("Natrium", "Na^{+}"), ("Kalium", "K^{+}"),
                ("Hydrogencarbonat", "HCO_{3}^{-}"), ("Sulfat", "SO_{4}^{2-}"), ("Chlorid", "Cl^{-}"),
                ("Nitrat", "NO_{3}^{-}"), ("Fluorid", "F^{-}"), ("Eisen", "Fe^{2+}"), ("Lithium", "Li^{+}"),
                ("Strontium", "Sr^{2+}"), ("Phosphat", "PO_{4}^{3-}"), ("Carbonat", "CO_{3}^{2-}"),
                ("Ammonium", "NH_{4}^{+}"), ("Silicat", "SiO_{3}^{2-}"), ("Bromid", "Br^{-}"), ("Iodid", "I^{-}")]


def table_rows(rng: random.Random, german: bool) -> list[list[Sample]]:
    """Rows of a mineral water style table: name, ion, mass concentration, amount concentration."""
    rows = []
    header = ["Inhaltsstoff", "Ion", "β in mg/L", "c in mmol/L"] if german else \
        ["Constituent", "Ion", "β in mg/L", "c in mmol/L"]
    rows.append([Sample([n(h)], "table_header") for h in header])
    picks = rng.sample(ION_NAMES_DE, rng.randint(4, 8))
    for name, ion in picks:
        textbook = rng.random() < 0.5
        ion_runs_ = _f(ion) if textbook else ion_runs(rng)
        value = _number(rng, german)
        amount = _number(rng, german)
        # Textbook ions are realistic but not "unseen": they are marked known (review GPT-01).
        ion_cell = Sample(ion_runs_, "table_ion", {"known"}, known=True) if textbook else Sample(ion_runs_, "table_ion")
        rows.append([Sample([n(name)], "table_text"), ion_cell,
                     Sample([n(value)], "table_number"), Sample([n(amount)], "table_number")])
    return rows


LABELS = ["Löslichkeit in g/100 g H_{2}O", "T in °C", "Temperatur in °C", "c in mol·L^{-1}", "Zeit t in min",
          "m in g", "V in mL", "pH-Wert", "Solubility in g/100 g H_{2}O", "Temperature in °C", "ΔT in K",
          "λ in nm", "Absorption A", "p in hPa", "n in mol", "E in kJ/mol"]


def label_sample(rng: random.Random) -> Sample:
    if rng.random() < 0.5:
        return Sample(_f(rng.choice(LABELS)), "label")
    return Sample(species_runs(rng), "label")


# ---- first-party science sentences ----

SCIENCE_DE = [
    "Säuren geben Protonen ab, Basen nehmen Protonen auf.", "Die Reaktion verläuft exotherm.",
    "Notiere deine Beobachtungen und werte den Versuch aus.", "Das Gleichgewicht verschiebt sich nach rechts.",
    "Der Niederschlag wird abfiltriert und getrocknet.", "Bei der Titration wird Natronlauge zugetropft.",
    "Die Löslichkeit nimmt mit steigender Temperatur zu.", "Ein Katalysator senkt die Aktivierungsenergie.",
    "Mineralwasser enthält gelöste Salze in unterschiedlicher Konzentration.",
    "Begründe deine Antwort mithilfe des Teilchenmodells.", "Die Elektronegativität von Sauerstoff ist hoch.",
    "Zeichne das Energiediagramm der Reaktion.", "Erläutere den Unterschied zwischen Atom und Ion.",
    "Die Stoffmengenkonzentration wird in Mol pro Liter angegeben.", "Wasserstoffbrücken erhöhen die Siedetemperatur.",
    "Im Reagenzglas bildet sich ein weißer Niederschlag.", "Die Probe wird mit Bariumchlorid-Lösung versetzt.",
    "Beurteile, ob das Wasser für Säuglinge geeignet ist.", "Die Indikatorlösung färbt sich gelb.",
    "Gib an, welche Stoffe bei der Elektrolyse entstehen.", "Für die Bewertung gilt der Erwartungshorizont.",
    "Insgesamt sind in dieser Aufgabe zwölf Punkte erreichbar.", "Die Kohlenstoffdioxid-Konzentration steigt.",
]
SCIENCE_EN = [
    "Acids donate protons, bases accept protons.", "The reaction is exothermic.",
    "Record your observations and evaluate the experiment.", "The equilibrium shifts to the right.",
    "The precipitate is filtered off and dried.", "Sodium hydroxide solution is added drop by drop.",
    "Solubility increases with rising temperature.", "A catalyst lowers the activation energy.",
    "Mineral water contains dissolved salts in different concentrations.",
    "Justify your answer using the particle model.", "Draw the energy diagram of the reaction.",
    "Explain the difference between an atom and an ion.", "Hydrogen bonds raise the boiling point.",
    "A white precipitate forms in the test tube.", "The indicator solution turns yellow.",
    "State which substances are formed during electrolysis.", "A total of twelve marks can be achieved.",
]
