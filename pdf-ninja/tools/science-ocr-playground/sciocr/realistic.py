"""Realistic secondary-school chemistry notation (first-party list, written for the challenge set of review GPT-01).

Unlike the random expressions of expressions.py these are the formulas, equations and calculations that actually
appear on German school worksheets and examinations. Many of their parts occur in the training lines of the shipped
model (H₂O, Na⁺ …); the challenge set reports this overlap instead of claiming independence.
"""

from __future__ import annotations

from .expressions import _f

FORMULAS = [
    "H_{2}O", "CO_{2}", "O_{2}", "N_{2}", "H_{2}", "Cl_{2}", "NaCl", "KCl", "CaCl_{2}", "MgCl_{2}", "HCl", "NaOH",
    "KOH", "Ca(OH)_{2}", "H_{2}SO_{4}", "HNO_{3}", "H_{3}PO_{4}", "H_{2}CO_{3}", "CH_{3}COOH", "NH_{3}", "CH_{4}",
    "C_{2}H_{6}", "C_{3}H_{8}", "C_{2}H_{5}OH", "C_{6}H_{12}O_{6}", "CaCO_{3}", "Na_{2}CO_{3}", "NaHCO_{3}",
    "BaSO_{4}", "AgCl", "CuSO_{4}", "CuSO_{4} · 5 H_{2}O", "Fe_{2}O_{3}", "Fe_{3}O_{4}", "Al_{2}O_{3}", "MgO", "ZnO",
    "CuO", "SO_{2}", "SO_{3}", "NO_{2}", "KMnO_{4}", "H_{2}O_{2}", "Na_{2}SO_{4}", "MgSO_{4}", "Ca_{3}(PO_{4})_{2}",
    "NH_{4}Cl", "(NH_{4})_{2}SO_{4}", "KNO_{3}", "AgNO_{3}",
]
IONS = [
    "H^{+}", "H_{3}O^{+}", "OH^{-}", "Na^{+}", "K^{+}", "Li^{+}", "Ag^{+}", "NH_{4}^{+}", "Ca^{2+}", "Mg^{2+}",
    "Ba^{2+}", "Cu^{2+}", "Zn^{2+}", "Fe^{2+}", "Fe^{3+}", "Al^{3+}", "Cl^{-}", "Br^{-}", "I^{-}", "F^{-}",
    "NO_{3}^{-}", "HCO_{3}^{-}", "CO_{3}^{2-}", "SO_{4}^{2-}", "HSO_{4}^{-}", "PO_{4}^{3-}", "HPO_{4}^{2-}",
    "H_{2}PO_{4}^{-}", "CH_{3}COO^{-}", "MnO_{4}^{-}", "O^{2-}", "S^{2-}", "[Cu(NH_{3})_{4}]^{2+}",
    "[Fe(CN)_{6}]^{3-}", "Cr_{2}O_{7}^{2-}",
]
EQUATIONS = [
    "2 H_{2} + O_{2} → 2 H_{2}O", "C + O_{2} → CO_{2}", "CH_{4} + 2 O_{2} → CO_{2} + 2 H_{2}O",
    "2 Na + Cl_{2} → 2 NaCl", "Zn + 2 HCl → ZnCl_{2} + H_{2}", "CaCO_{3} → CaO + CO_{2}",
    "NaOH + HCl → NaCl + H_{2}O", "H_{3}O^{+} + OH^{-} → 2 H_{2}O", "HCl + H_{2}O → H_{3}O^{+} + Cl^{-}",
    "NH_{3} + H_{2}O ⇌ NH_{4}^{+} + OH^{-}", "H_{2}CO_{3} + H_{2}O ⇌ HCO_{3}^{-} + H_{3}O^{+}",
    "CH_{3}COOH + H_{2}O ⇌ CH_{3}COO^{-} + H_{3}O^{+}", "N_{2} + 3 H_{2} ⇌ 2 NH_{3}",
    "Ag^{+} + Cl^{-} → AgCl", "Ba^{2+} + SO_{4}^{2-} → BaSO_{4}", "Ca^{2+} + CO_{3}^{2-} → CaCO_{3}",
    "Fe → Fe^{2+} + 2 e^{-}", "Cu^{2+} + 2 e^{-} → Cu", "Zn + Cu^{2+} → Zn^{2+} + Cu",
    "2 H_{2}O → 2 H_{2} + O_{2}", "CaCO_{3} + 2 HCl → CaCl_{2} + H_{2}O + CO_{2}",
    "C_{6}H_{12}O_{6} + 6 O_{2} → 6 CO_{2} + 6 H_{2}O", "2 Mg + O_{2} → 2 MgO", "4 Fe + 3 O_{2} → 2 Fe_{2}O_{3}",
    "CO_{2} + H_{2}O ⇌ H_{2}CO_{3}", "Ca(OH)_{2} + CO_{2} → CaCO_{3} + H_{2}O",
]
CALCULATIONS = [
    "c = n/V", "n = m/M", "M(NaCl) = 58,44 g/mol", "M(H_{2}O) = 18,02 g/mol", "c(HCl) = 0,1 mol/L",
    "c(NaOH) = 0,05 mol/L", "V = 25,0 mL", "n(HCl) = c · V = 0,1 mol/L · 0,025 L = 2,5 · 10^{-3} mol",
    "pH = −lg c(H_{3}O^{+})", "c(H_{3}O^{+}) = 10^{-7} mol/L", "pH = 7", "pH ≤ 7", "pH > 7", "β = m/V",
    "β(Ca^{2+}) = 120 mg/L", "β(Mg^{2+}) = 24,5 mg/L", "β(HCO_{3}^{-}) = 350 mg/L", "c(Na^{+}) = 0,52 mmol/L",
    "ΔT ≈ 25 K", "ΔH = −286 kJ/mol", "ϑ = 25 °C", "T = 298 K", "m = 2,5 g", "V(H_{2}) = 24 L", "1 mol ≙ 6,022 · 10^{23}",
    "w = 0,9 %", "x = 0,25", "10^{-3} mol/L", "1 L = 1000 mL", "1 kg = 1000 g",
]
SENTENCES = [
    "Berechne die Stoffmengenkonzentration c(NaOH) der Lösung.",
    "Formuliere die Reaktionsgleichung für die Neutralisation von Salzsäure mit Natronlauge.",
    "Im Mineralwasser sind {ion} und {ion} gelöst.",
    "Beim Erhitzen von {formula} entsteht {formula}.",
    "Gib die Ionen an, die beim Lösen von {formula} in Wasser entstehen.",
    "Die Lösung enthält {ion}-Ionen; der pH-Wert beträgt 3,2.",
    "Begründe, warum {formula} gut in Wasser löslich ist.",
    "Nach Zugabe von Bariumchlorid-Lösung fällt {formula} aus.",
    "Ordne die Stoffe nach steigender Siedetemperatur: {formula}, {formula}, {formula}.",
    "Aufgabe 2: Berechne die Masse von {formula}, die aus 5,0 g {formula} entsteht. (4 BE)",
    "Erwartungshorizont: korrekte Reaktionsgleichung (2 BE), Berechnung (3 BE).",
]
PROSE_HEADINGS = ["AUFGABE 1", "VERSUCHSBESCHREIBUNG", "AUSWERTUNG", "ERWARTUNGSHORIZONT", "MATERIAL",
                  "HINWEISE ZUR BEARBEITUNG", "KLASSENARBEIT CHEMIE", "BEOBACHTUNG", "ERGEBNIS"]


def runs(text: str):
    return _f(text)
