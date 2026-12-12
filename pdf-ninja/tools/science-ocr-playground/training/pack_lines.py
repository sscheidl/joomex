#!/usr/bin/env python3
"""Packs line images (<name>.png + <name>.gt.txt) into multi-page TIFF files with line box files and turns each
pack into one .lstmf file with `tesseract <pack>.tif <pack> --psm 13 lstm.train`. One Tesseract start per pack
instead of one per line (the box format is the one of tesstrain's generate_line_box.py, with the page number).

    python training/pack_lines.py <lines dir> <pack dir> [--size 250] [--jobs 4]
"""

from __future__ import annotations

import argparse
import concurrent.futures as futures
import subprocess
import unicodedata
from pathlib import Path

from PIL import Image


def box_lines(text: str, width: int, height: int, page: int) -> list[str]:
    line = unicodedata.normalize("NFC", text.strip())
    out = []
    for i in range(1, len(line)):
        char, prev = line[i], line[i - 1]
        if unicodedata.combining(char):
            out.append(f"{prev + char} 0 0 {width} {height} {page}")
        elif not unicodedata.combining(prev):
            out.append(f"{prev} 0 0 {width} {height} {page}")
    if line and not unicodedata.combining(line[-1]):
        out.append(f"{line[-1]} 0 0 {width} {height} {page}")
    out.append(f"\t 0 0 {width} {height} {page}")
    return out


def pack(index: int, stems: list[Path], out: Path) -> Path:
    base = out / f"pack-{index:05d}"
    lstmf = base.with_suffix(".lstmf")
    if lstmf.exists():
        return lstmf
    images, boxes = [], []
    for page, stem in enumerate(stems):
        image = Image.open(stem.with_suffix(".png")).convert("L")
        text = Path(f"{stem}.gt.txt").read_text(encoding="utf-8").strip()
        images.append(image)
        boxes += box_lines(text, image.width, image.height, page)
    images[0].save(base.with_suffix(".tif"), save_all=True, append_images=images[1:], compression="tiff_deflate",
                   dpi=(300, 300))
    base.with_suffix(".box").write_text("\n".join(boxes) + "\n", encoding="utf-8")
    subprocess.run(["tesseract", str(base.with_suffix(".tif")), str(base), "--psm", "13", "lstm.train"],
                   capture_output=True, check=True)
    base.with_suffix(".tif").unlink()
    return lstmf


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("lines", type=Path)
    parser.add_argument("out", type=Path)
    parser.add_argument("--size", type=int, default=250)
    parser.add_argument("--jobs", type=int, default=4)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    stems = sorted(Path(str(p)[: -len(".gt.txt")]) for p in args.lines.glob("*.gt.txt"))
    groups = [stems[i:i + args.size] for i in range(0, len(stems), args.size)]
    with futures.ThreadPoolExecutor(args.jobs) as pool:
        done = list(pool.map(lambda item: pack(item[0], item[1], args.out), enumerate(groups)))
    print(f"{len(stems)} lines in {len(done)} packs -> {args.out}")


if __name__ == "__main__":
    main()
