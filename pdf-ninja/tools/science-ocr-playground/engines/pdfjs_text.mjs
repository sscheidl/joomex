// Text items of page 1 as PDF.js extracts them (level 3 of the benchmark, third extractor besides pdftotext and PDF
// Ninja). Usage: node pdfjs_text.mjs <pdfjs-dist folder> <file.pdf>  -> JSON {items: [{str, x, y, w, h}]} in points,
// origin bottom-left. Development tool only.
import { readFileSync } from "node:fs";
import { pathToFileURL } from "node:url";
import path from "node:path";

const [, , distFolder, file] = process.argv;
const pdfjs = await import(pathToFileURL(path.join(distFolder, "legacy/build/pdf.mjs")).href);
const doc = await pdfjs.getDocument({ data: new Uint8Array(readFileSync(file)), disableFontFace: true,
                                      useSystemFonts: false, isEvalSupported: false }).promise;
const page = await doc.getPage(1);
const content = await page.getTextContent();
const items = content.items.filter((i) => typeof i.str === "string" && i.str.trim())
  .map((i) => ({ str: i.str, x: i.transform[4], y: i.transform[5], w: i.width, h: i.height }));
process.stdout.write(JSON.stringify({ items }));
