"""Deterministic split assignment by the semantic text, so the same expression always lands in the same split."""

from __future__ import annotations

import hashlib

from .expressions import ION_NAMES_DE, KNOWN, TRAPS, _f
from .rich import semantic


def bucket(text: str) -> int:
    return int(hashlib.sha256(" ".join(text.split()).encode("utf-8")).hexdigest(), 16) % 20


def split_of(text: str) -> str:
    b = bucket(text)
    return "train" if b < 14 else ("dev" if b < 16 else "test")


# Fixed test expressions: excluded from training and tuning by exact text.
FIXED_TEST = ({semantic(_f(t)) for t, _ in TRAPS} | {semantic(_f(t)) for t in KNOWN}
              | {semantic(_f(ion)) for _, ion in ION_NAMES_DE})   # the ions of the mineral-water tables (GPT-01)


def paragraph_split(paragraph: str) -> str:
    """Within the training books: one in ten paragraphs is for tuning (dev)."""
    return "dev" if bucket(paragraph) % 10 == 0 else "train"
