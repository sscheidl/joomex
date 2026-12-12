"""Rich text runs and their semantic (Unicode) and flattened representations.

A sample is a list of runs (text, style) with style "n" (normal), "sub" or "sup". The text of a sub or sup run is
written with ordinary characters ("2", "+", "-"); the renderer draws it smaller and lowered or raised, like a word
processor does. The ground truth maps such runs to the Unicode subscript and superscript characters.
"""

from __future__ import annotations

SUB = str.maketrans({"0": "₀", "1": "₁", "2": "₂", "3": "₃", "4": "₄", "5": "₅", "6": "₆", "7": "₇", "8": "₈",
                     "9": "₉", "+": "₊", "-": "₋", "−": "₋", "(": "₍", ")": "₎", "=": "₌"})
SUP = str.maketrans({"0": "⁰", "1": "¹", "2": "²", "3": "³", "4": "⁴", "5": "⁵", "6": "⁶", "7": "⁷", "8": "⁸",
                     "9": "⁹", "+": "⁺", "-": "⁻", "−": "⁻", "(": "⁽", ")": "⁾", "=": "⁼", "n": "ⁿ"})

SUB_CHARS = set("₀₁₂₃₄₅₆₇₈₉₊₋₍₎₌")
SUP_CHARS = set("⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻⁽⁾⁼ⁿ")

# Search representation: subscripts and superscripts become ordinary characters. Everything else is kept.
FLATTEN = {ord(s): b for b, s in zip("0123456789+-()=", "₀₁₂₃₄₅₆₇₈₉₊₋₍₎₌")}
FLATTEN.update({ord(s): b for b, s in zip("0123456789+-()=n", "⁰¹²³⁴⁵⁶⁷⁸⁹⁺⁻⁽⁾⁼ⁿ")})

ARROWS = set("→⇌⇄←↔")
GREEK = set("αβγδεηθκλμνπρστφχψωΔΣΩΦΘΛΠ")
OPERATORS = set("−×÷·±≤≥≈≠√∞‰°")
SCIENCE_SYMBOLS = ARROWS | GREEK | OPERATORS

Run = tuple[str, str]


def semantic(runs: list[Run]) -> str:
    out = []
    for text, style in runs:
        if style == "sub":
            out.append(text.translate(SUB))
        elif style == "sup":
            out.append(text.translate(SUP))
        else:
            out.append(text)
    return "".join(out)


def flatten(text: str) -> str:
    return text.translate(FLATTEN)


def n(text: str) -> Run:
    return (text, "n")


def sub(text: str) -> Run:
    return (text, "sub")


def sup(text: str) -> Run:
    return (text, "sup")


def merge(runs: list[Run]) -> list[Run]:
    """Joins neighbouring runs of the same style."""
    out: list[Run] = []
    for text, style in runs:
        if not text:
            continue
        if out and out[-1][1] == style:
            out[-1] = (out[-1][0] + text, style)
        else:
            out.append((text, style))
    return out


def plain(text: str) -> list[Run]:
    return [n(text)]


def concat(*parts: list[Run] | Run | str) -> list[Run]:
    runs: list[Run] = []
    for part in parts:
        if isinstance(part, str):
            runs.append(n(part))
        elif isinstance(part, tuple):
            runs.append(part)
        else:
            runs.extend(part)
    return merge(runs)
