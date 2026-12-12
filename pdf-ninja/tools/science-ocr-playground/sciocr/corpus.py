"""Public-domain prose (Project Gutenberg) for prose lines. Downloaded at development time into the work directory,
checked against SHA-256, never committed. Book-level split: test books never appear in training or tuning."""

from __future__ import annotations

import hashlib
import re
import urllib.request
from pathlib import Path

BOOKS = {
    # id: (language, split, sha256 of the downloaded file)
    "22367": ("de", "test", "359d3f5983c812393f4bd7ee49a350ffffc7d476015e58d6b84b6c848dd2b0e9"),   # Kafka, Die Verwandlung
    "2407": ("de", "train", "3642f9c98c1bbca55adf25296f4f623bda69c6d47cff46ed5f423053816a19c4"),    # Goethe, Werther I
    "5323": ("de", "train", "fc2cc841038004b845426452f808e6537045604d66d2878c7007a8909e9240df"),    # Fontane, Effi Briest
    "14474": ("en", "test", "ee17c709443e87dd8d36e2f8d7065e54344bc5182e0dc856c08f058fbd9b013f"),   # Faraday, Candle
    "2591": ("en", "train", "377ebb8ca06cd8bc0b1015ddb54766c44f50dece731c53bb030f1cc00f54092a"),    # Grimm (English)
    "1228": ("en", "train", "362142cb7c6f90850477520cfe2a62fe423ae92ea8eb6d9cd8b30ddb39de60b9"),    # Darwin, Origin
}
URL = "https://www.gutenberg.org/cache/epub/{id}/pg{id}.txt"

# Characters the prose lines may contain; paragraphs with other characters are skipped.
ALLOWED = set("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZäöüÄÖÜß0123456789 .,;:!?'\"()-–—’‘“”„«»&/%")


def fetch(work: Path) -> dict[str, Path]:
    folder = work / "corpus"
    folder.mkdir(parents=True, exist_ok=True)
    paths = {}
    for book, (_, _, digest) in BOOKS.items():
        path = folder / f"pg{book}.txt"
        if not path.exists():
            data = urllib.request.urlopen(URL.format(id=book), timeout=60).read()
            path.write_bytes(data)
        actual = hashlib.sha256(path.read_bytes()).hexdigest()
        if actual != digest:
            raise SystemExit(f"unexpected SHA-256 for {path.name}: {actual}")
        paths[book] = path
    return paths


def paragraphs(path: Path) -> list[str]:
    text = path.read_text(encoding="utf-8-sig")
    start = text.find("*** START")
    end = text.find("*** END")
    body = text[text.find("\n", start) + 1:end]
    out = []
    for para in re.split(r"\n\s*\n", body):
        para = " ".join(para.split())
        para = para.replace("--", "–").replace("_", "")
        if len(para) < 80 or not set(para) <= ALLOWED:
            continue
        if sum(c.isupper() for c in para) > 0.3 * len(para):
            continue
        out.append(para)
    return out


def prose(work: Path, language: str, split: str) -> list[str]:
    """Paragraphs of the books of the language in the split ('train' covers training and tuning)."""
    paths = fetch(work)
    out = []
    for book, (lang, book_split, _) in BOOKS.items():
        if lang == language and book_split == split:
            out += paragraphs(paths[book])
    return out
