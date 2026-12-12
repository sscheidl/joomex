#!/usr/bin/env python3
"""Checks the German interface texts (src/app/i18n/de.json) against the source code.

Every text passed to tr() / QObject::tr() in src/ (adjacent string literals joined) must have a non-empty German
entry, and every entry must belong to such a text or to the list of Qt texts below. Exit code 0 when complete.

    python tests/check_translations.py            (check)
    python tests/check_translations.py --missing  (print the missing texts as JSON, for editing de.json)
"""

from __future__ import annotations

import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
TABLE = ROOT / "src" / "app" / "i18n" / "de.json"

# Texts of Qt's own dialogs and buttons (contexts QPlatformTheme, QDialogButtonBox, QFileDialog …); the static Qt of
# the portable build has no translation files of its own.
QT_TEXTS = ["OK", "&OK", "Cancel", "&Cancel", "Close", "&Close", "Yes", "&Yes", "No", "&No", "Save", "&Save",
            "Discard", "&Discard", "Don't Save", "Apply", "Reset", "Help", "Open", "&Open", "Yes to &All",
            "N&o to All", "Abort", "Retry", "Ignore", "Restore Defaults", "Close without Saving", "Save All",
            "Show Details...", "Hide Details...", "Copy", "&Copy", "Select All", "&Undo", "&Redo", "Cu&t",
            "&Paste", "Delete"]

CALL = re.compile(r'\btr\(\s*((?:"(?:[^"\\]|\\.)*"\s*)+)')
LITERAL = re.compile(r'"((?:[^"\\]|\\.)*)"')
ESCAPES = {"n": "\n", "t": "\t", '"': '"', "\\": "\\", "'": "'"}


def unescape(text: str) -> str:
    return re.sub(r"\\(.)", lambda m: ESCAPES.get(m.group(1), m.group(0)), text)


def source_texts() -> set[str]:
    texts = set()
    for path in sorted((ROOT / "src").rglob("*.cpp")):
        code = path.read_text(encoding="utf-8")
        for match in CALL.finditer(code):
            texts.add("".join(unescape(m.group(1)) for m in LITERAL.finditer(match.group(1))))
    return texts


def main() -> int:
    texts = source_texts()
    table = json.loads(TABLE.read_text(encoding="utf-8"))
    missing = sorted(t for t in texts if not table.get(t))
    unused = sorted(k for k in table if k not in texts and k not in QT_TEXTS)
    if "--missing" in sys.argv:
        print(json.dumps({t: "" for t in missing}, ensure_ascii=False, indent=1))
        return 0
    for t in missing:
        print(f"missing German text: {t!r}")
    for t in unused:
        print(f"unused entry: {t!r}")
    # Placeholders (%1 …) must survive the translation.
    wrong = [k for k, v in table.items() if sorted(re.findall(r"%\d", k)) != sorted(re.findall(r"%\d", v))]
    for k in wrong:
        print(f"placeholders differ: {k!r}")
    print(f"{len(texts)} texts, {len(missing)} missing, {len(unused)} unused, {len(wrong)} with other placeholders")
    return 1 if missing or unused or wrong else 0


if __name__ == "__main__":
    sys.exit(main())
