// Draws the simple pictures of the sample projects and test fixtures (markup-ninja-web). The repository holds no
// picture files; the build makes them from this code, so the same code gives the same bytes. PNG data is compressed
// with the pinned fflate (zlibSync); only the chunk checksum (CRC-32 of the PNG format) is computed here.
import { zlibSync } from '../media/vendor/fflate/browser.js';

const CRC = new Uint32Array(256).map((_, n) => { let c = n; for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1; return c >>> 0; });
function crc32(bytes) { let c = 0xffffffff; for (const b of bytes) c = CRC[(c ^ b) & 0xff] ^ (c >>> 8); return (c ^ 0xffffffff) >>> 0; }

function chunk(type, data) {
  const out = new Uint8Array(12 + data.length), view = new DataView(out.buffer);
  view.setUint32(0, data.length);
  for (let i = 0; i < 4; i++) out[4 + i] = type.charCodeAt(i);
  out.set(data, 8);
  view.setUint32(8 + data.length, crc32(out.subarray(4, 8 + data.length)));
  return out;
}

// An RGB canvas with a few shapes, smoothed by 4x4 samples at the edges.
export function canvas(w, h, bg) {
  const px = new Float32Array(w * h * 3);
  for (let i = 0; i < w * h; i++) px.set(bg, i * 3);
  const blend = (x, y, color, a) => {
    if (x < 0 || y < 0 || x >= w || y >= h || a <= 0) return;
    const i = (y * w + x) * 3;
    for (let k = 0; k < 3; k++) px[i + k] = px[i + k] * (1 - a) + color[k] * a;
  };
  const shape = (inside, color, box, alpha = 1) => {
    const [x0, y0, x1, y1] = box.map((v, i) => Math.max(0, Math.min(i % 2 ? h - 1 : w - 1, Math.floor(v))));
    for (let y = y0; y <= y1 + 1; y++) for (let x = x0; x <= x1 + 1; x++) {
      let hits = 0;
      for (let sy = 0; sy < 4; sy++) for (let sx = 0; sx < 4; sx++) if (inside(x + (sx + 0.5) / 4, y + (sy + 0.5) / 4)) hits++;
      blend(x, y, typeof color === 'function' ? color(x, y) : color, (hits / 16) * alpha);
    }
  };
  const api = {
    circle(cx, cy, r, color, alpha) { shape((x, y) => (x - cx) ** 2 + (y - cy) ** 2 <= r * r, color, [cx - r, cy - r, cx + r, cy + r], alpha); return api; },
    ellipse(cx, cy, rx, ry, color, alpha) { shape((x, y) => ((x - cx) / rx) ** 2 + ((y - cy) / ry) ** 2 <= 1, color, [cx - rx, cy - ry, cx + rx, cy + ry], alpha); return api; },
    rect(x0, y0, x1, y1, color, alpha) { shape((x, y) => x >= x0 && x <= x1 && y >= y0 && y <= y1, color, [x0, y0, x1, y1], alpha); return api; },
    triangle(a, b, c, color, alpha) {
      const s = (p, q, r) => (p[0] - r[0]) * (q[1] - r[1]) - (q[0] - r[0]) * (p[1] - r[1]);
      shape((x, y) => { const p = [x, y], d1 = s(p, a, b), d2 = s(p, b, c), d3 = s(p, c, a); return !((d1 < 0 || d2 < 0 || d3 < 0) && (d1 > 0 || d2 > 0 || d3 > 0)); },
        color, [Math.min(a[0], b[0], c[0]), Math.min(a[1], b[1], c[1]), Math.max(a[0], b[0], c[0]), Math.max(a[1], b[1], c[1])], alpha);
      return api;
    },
    stars(count, seed) {
      let s = seed >>> 0;
      const rnd = () => { s = (s * 1664525 + 1013904223) >>> 0; return s / 4294967296; };
      for (let i = 0; i < count; i++) api.circle(rnd() * w, rnd() * h, 0.6 + rnd() * 1.2, [255, 255, 235], 0.5 + rnd() * 0.5);
      return api;
    },
    png() {
      const raw = new Uint8Array(h * (w * 3 + 1));
      for (let y = 0; y < h; y++) {
        raw[y * (w * 3 + 1)] = 0;
        for (let x = 0; x < w * 3; x++) raw[y * (w * 3 + 1) + 1 + x] = Math.round(Math.max(0, Math.min(255, px[y * w * 3 + x])));
      }
      const ihdr = new Uint8Array(13), v = new DataView(ihdr.buffer);
      v.setUint32(0, w); v.setUint32(4, h); ihdr[8] = 8; ihdr[9] = 2;
      const parts = [Uint8Array.of(0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a), chunk('IHDR', ihdr), chunk('IDAT', zlibSync(raw, { level: 9 })), chunk('IEND', new Uint8Array(0))];
      const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
      let at = 0;
      for (const p of parts) { out.set(p, at); at += p.length; }
      return out;
    },
  };
  return api;
}

const SPACE = [12, 18, 46];

export const PICTURES = {
  weltraum: {
    'bilder/erde.png': () => canvas(320, 240, SPACE).stars(70, 1).circle(160, 120, 92, [40, 98, 196])
      .ellipse(128, 92, 34, 22, [62, 150, 74]).ellipse(196, 150, 40, 26, [62, 150, 74]).ellipse(150, 168, 22, 12, [62, 150, 74])
      .ellipse(178, 70, 30, 8, [240, 244, 250], 0.85).ellipse(120, 150, 26, 7, [240, 244, 250], 0.8).png(),
    'bilder/sonne.png': () => canvas(240, 240, SPACE).circle(120, 120, 112, [255, 170, 40], 0.25).circle(120, 120, 96, [255, 190, 40], 0.45)
      .circle(120, 120, 80, [255, 214, 64]).circle(98, 100, 16, [255, 236, 140], 0.7).png(),
    'bilder/mond.png': () => canvas(240, 240, SPACE).stars(40, 7).circle(120, 120, 88, [196, 198, 204])
      .circle(92, 96, 16, [158, 160, 168]).circle(150, 140, 22, [158, 160, 168]).circle(110, 160, 10, [158, 160, 168]).circle(156, 84, 9, [170, 172, 180]).png(),
    'bilder/rakete.png': () => canvas(160, 240, SPACE).stars(25, 3)
      .triangle([80, 20], [56, 70], [104, 70], [214, 48, 49]).rect(56, 70, 104, 170, [236, 238, 242]).circle(80, 104, 12, [76, 154, 255])
      .triangle([56, 130], [30, 186], [56, 170], [214, 48, 49]).triangle([104, 130], [130, 186], [104, 170], [214, 48, 49])
      .triangle([62, 172], [98, 172], [80, 230], [255, 170, 40]).triangle([70, 172], [90, 172], [80, 208], [255, 236, 140]).png(),
  },
  schulgarten: {
    'bilder/kürbis.png': () => canvas(240, 180, [233, 244, 222]).rect(0, 140, 240, 180, [120, 92, 60])
      .ellipse(120, 112, 86, 54, [234, 120, 24]).ellipse(120, 112, 30, 52, [214, 100, 14]).rect(114, 46, 126, 66, [80, 120, 40]).png(),
    'bilder/sonnen blume.png': () => {
      const c = canvas(200, 240, [222, 238, 252]).rect(96, 110, 104, 240, [72, 140, 52]).ellipse(76, 170, 24, 10, [72, 140, 52]);
      for (let i = 0; i < 12; i++) { const a = (i / 12) * Math.PI * 2; c.ellipse(100 + Math.cos(a) * 38, 90 + Math.sin(a) * 38, 16, 16, [250, 204, 21]); }
      return c.circle(100, 90, 30, [120, 72, 24]).png();
    },
  },
};
