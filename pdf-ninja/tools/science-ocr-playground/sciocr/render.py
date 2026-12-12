"""Rendering of rich text lines with typographic subscripts and superscripts, page layout and scan degradation."""

from __future__ import annotations

import io
import math
import random
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path

import numpy as np
from fontTools.ttLib import TTFont
from PIL import Image, ImageDraw, ImageFilter, ImageFont

from .rich import SUB, SUP, Run

# Freely licensed fonts (OFL, Apache 2.0, Bitstream Vera, GUST). Paths of the Ubuntu 24.04 packages
# fonts-liberation, fonts-dejavu, fonts-noto-core, fonts-crosextra-carlito/-caladea, fonts-inter, fonts-stix,
# fonts-texgyre. "test_only" fonts never appear in training data.
FONTS = {
    "LiberationSans": ("/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf", "sans", False),
    "LiberationSerif": ("/usr/share/fonts/truetype/liberation/LiberationSerif-Regular.ttf", "serif", False),
    "DejaVuSans": ("/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf", "sans", False),
    "DejaVuSerif": ("/usr/share/fonts/truetype/dejavu/DejaVuSerif.ttf", "serif", False),
    "NotoSans": ("/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf", "sans", False),
    "NotoSerif": ("/usr/share/fonts/truetype/noto/NotoSerif-Regular.ttf", "serif", False),
    "Carlito": ("/usr/share/fonts/truetype/crosextra/Carlito-Regular.ttf", "sans", False),
    "Inter": ("/usr/share/fonts/opentype/inter/Inter-Regular.otf", "sans", False),
    "STIX": ("/usr/share/fonts/opentype/stix-word/STIX-Regular.otf", "serif", False),
    "LiberationSansBold": ("/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf", "sans", False),
    "TeXGyreTermes": ("/usr/share/texmf/fonts/opentype/public/tex-gyre/texgyretermes-regular.otf", "serif", True),
    "Caladea": ("/usr/share/fonts/truetype/crosextra/Caladea-Regular.ttf", "serif", True),
    "TeXGyreAdventor": ("/usr/share/texmf/fonts/opentype/public/tex-gyre/texgyreadventor-regular.otf", "sans", True),
}
FALLBACK = {"sans": "DejaVuSans", "serif": "DejaVuSerif"}
# Italic faces for the RC3 selection set only (generate_rc3.py); not part of FONTS, so the training fonts and the
# earlier benchmark sets stay as they were.
ITALIC_FONTS = {
    "LiberationSansItalic": ("/usr/share/fonts/truetype/liberation/LiberationSans-Italic.ttf", "sans", True),
    "LiberationSerifItalic": ("/usr/share/fonts/truetype/liberation/LiberationSerif-Italic.ttf", "serif", True),
    "NotoSansItalic": ("/usr/share/fonts/truetype/noto/NotoSans-Italic.ttf", "sans", True),
    "CarlitoItalic": ("/usr/share/fonts/truetype/crosextra/Carlito-Italic.ttf", "sans", True),
    "DejaVuSerifItalic": ("/usr/share/fonts/truetype/dejavu/DejaVuSerif-Italic.ttf", "serif", True),
}
ALL_FONTS = {**FONTS, **ITALIC_FONTS}

TRAIN_FONTS = [k for k, v in FONTS.items() if not v[2]]
TEST_FONTS = list(FONTS)


@lru_cache(maxsize=None)
def cmap(font_name: str) -> frozenset[int]:
    font = TTFont(ALL_FONTS[font_name][0], lazy=True)
    return frozenset(font.getBestCmap().keys())


@lru_cache(maxsize=512)
def pil_font(font_name: str, pixels: int) -> ImageFont.FreeTypeFont:
    return ImageFont.truetype(ALL_FONTS[font_name][0], max(4, pixels))


def font_for(font_name: str, char: str) -> str:
    if char.isspace() or ord(char) in cmap(font_name):
        return font_name
    fallback = FALLBACK[ALL_FONTS[font_name][1]]
    return fallback if ord(char) in cmap(fallback) else "DejaVuSans"


@dataclass
class Style:
    font: str
    size_px: float           # em size in pixels
    script_scale: float = 0.65
    sub_shift: float = 0.16  # fraction of em, down
    sup_shift: float = 0.36  # fraction of em, up
    precomposed: bool = False  # draw Unicode sub/sup glyphs instead of scaled characters, where the font has them
    tracking: float = 0.0


def _segments(runs: list[Run], style: Style):
    """Yields (text, font_name, pixels, dy) segments: one font per segment."""
    for text, kind in runs:
        if kind != "n" and style.precomposed:
            mapped = text.translate(SUB if kind == "sub" else SUP)
            if all(ord(c) in cmap(style.font) for c in mapped):
                text, kind = mapped, "n"
        if kind == "n":
            pixels, dy = style.size_px, 0.0
        elif kind == "sub":
            pixels, dy = style.size_px * style.script_scale, style.size_px * style.sub_shift
        else:
            pixels, dy = style.size_px * style.script_scale, -style.size_px * style.sup_shift
        current, current_font = "", None
        for ch in text:
            f = font_for(style.font, ch)
            if current_font is not None and f != current_font:
                yield current, current_font, pixels, dy
                current = ""
            current_font = f
            current += ch
        if current:
            yield current, current_font, pixels, dy


def measure(runs: list[Run], style: Style) -> float:
    width = 0.0
    for text, font, pixels, _ in _segments(runs, style):
        width += pil_font(font, round(pixels)).getlength(text) + style.tracking * len(text)
    return width


def draw_runs(draw: ImageDraw.ImageDraw, x: float, baseline: float, runs: list[Run], style: Style,
              fill: int = 0) -> tuple[float, float, float, float]:
    """Draws the runs with the baseline at y = baseline. Returns the ink-independent box (x0, top, x1, bottom)."""
    top, bottom = baseline - style.size_px * 0.8, baseline + style.size_px * 0.25
    x0 = x
    for text, font, pixels, dy in _segments(runs, style):
        f = pil_font(font, round(pixels))
        if style.tracking:
            for ch in text:
                draw.text((x, baseline + dy), ch, font=f, fill=fill, anchor="ls")
                x += f.getlength(ch) + style.tracking
        else:
            draw.text((x, baseline + dy), text, font=f, fill=fill, anchor="ls")
            x += f.getlength(text)
        top = min(top, baseline + dy - pixels * 0.75)
        bottom = max(bottom, baseline + dy + pixels * 0.22)
    return x0, top, x, bottom


def wrap_words(words: list[str], width: float, style: Style) -> list[str]:
    lines, current = [], ""
    for word in words:
        candidate = word if not current else current + " " + word
        if measure([(candidate, "n")], style) <= width or not current:
            current = candidate
        else:
            lines.append(current)
            current = word
    if current:
        lines.append(current)
    return lines


# ---- scan degradation ----

CONDITIONS = {
    # name: (dpi, blur sigma at 300 dpi, noise std, contrast (ink level, paper level), jpeg quality, max rotation deg)
    "clean300": (300, 0.0, 0.0, (0, 255), None, 0.0),
    "scan300": (300, 0.6, 6.0, (30, 240), 75, 0.4),
    "scan400": (400, 0.6, 6.0, (30, 240), 80, 0.4),
    "scan200": (200, 0.5, 6.0, (30, 240), 75, 0.4),
    "scan150": (150, 0.4, 5.0, (35, 235), 70, 0.4),
    "degraded300": (300, 1.0, 12.0, (70, 215), 45, 0.9),
}


def degrade(image: Image.Image, condition: str, rng: random.Random) -> tuple[Image.Image, float]:
    """Applies the scan condition. Returns the image and the rotation in degrees (counter-clockwise)."""
    dpi, blur, noise, (ink, paper), jpeg, max_rotation = CONDITIONS[condition]
    angle = rng.uniform(-max_rotation, max_rotation) if max_rotation else 0.0
    img = image
    if angle:
        img = img.rotate(angle, resample=Image.BICUBIC, expand=False, fillcolor=255)
    if blur:
        img = img.filter(ImageFilter.GaussianBlur(blur * dpi / 300.0))
    a = np.asarray(img, dtype=np.float32)
    a = ink + (paper - ink) * (a / 255.0)
    if condition.startswith("scan") or condition.startswith("degraded"):
        h, w = a.shape
        gy = np.linspace(0, 1, h)[:, None]
        gx = np.linspace(0, 1, w)[None, :]
        shade = rng.uniform(4, 14 if condition.startswith("degraded") else 8)
        a = a - shade * (gx * rng.random() + gy * rng.random())
    if noise:
        nprng = np.random.default_rng(rng.randrange(1 << 30))
        a = a + nprng.normal(0, noise, a.shape)
    img = Image.fromarray(np.clip(a, 0, 255).astype(np.uint8), "L")
    if jpeg:
        buffer = io.BytesIO()
        img.save(buffer, "JPEG", quality=jpeg)
        img = Image.open(io.BytesIO(buffer.getvalue())).convert("L")
    return img, angle


def rotate_box(box, angle_deg: float, size: tuple[int, int]):
    """Axis-aligned box of a rectangle after PIL's rotation about the image centre."""
    if not angle_deg:
        return box
    cx, cy = size[0] / 2.0, size[1] / 2.0
    a = math.radians(angle_deg)
    cos_a, sin_a = math.cos(a), math.sin(a)
    xs, ys = [], []
    for x, y in ((box[0], box[1]), (box[2], box[1]), (box[2], box[3]), (box[0], box[3])):
        dx, dy = x - cx, y - cy
        # PIL rotates counter-clockwise on screen (y down): x' = cos*dx + sin*dy, y' = -sin*dx + cos*dy
        xs.append(cx + cos_a * dx + sin_a * dy)
        ys.append(cy - sin_a * dx + cos_a * dy)
    return min(xs), min(ys), max(xs), max(ys)


def save_png(image: Image.Image, path: Path, dpi: int) -> None:
    image.save(path, "PNG", dpi=(dpi, dpi))
