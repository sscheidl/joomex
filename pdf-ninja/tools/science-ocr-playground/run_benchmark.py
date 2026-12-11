#!/usr/bin/env python3
"""Runs a recognizer over the generated benchmark pages and stores the recognized words per page.

Backends:
  cli       the Tesseract command line program (engine level, for quick parameter sweeps)
            --tesseract <bin> --tessdata <dir> --lang deu+eng --psm 3 [--scale 1.0] [--config key=value ...]
  pdfninja  the PDF Ninja test tool: the real export with OCR (level 2: words handed to the text layer), then the
            text extracted from the written PDF with pdftotext -bbox (level 3), the test tool's own extraction and,
            with --pdfjs, PDF.js
            --testtool <bin> [--profile standard|science] [--pdfjs <node_modules/pdfjs-dist>]

    python run_benchmark.py --work <dir> --split test --name baseline --backend pdfninja --testtool <bin>

Output: <work>/results/<name>/<split>/page-NNN.json with "words" [{text, box (pixels), seq}], timing and peak RAM.
For pdfninja also "extracted" (pdftotext words) and "toolText" (PDF Ninja extraction). Document content stays in
the work directory.
"""

from __future__ import annotations

import argparse
import concurrent.futures as futures
import csv
import io
import json
import os
import hashlib
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def sha256_file(path: Path) -> str:
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()


def rusage_run(cmd: list[str], env=None, timeout=900) -> tuple[subprocess.CompletedProcess, float, int]:
    """Runs cmd under /usr/bin/time -v when available; returns the process, seconds and peak RSS in KiB."""
    start = time.perf_counter()
    timed = ["/usr/bin/time", "-v"] + cmd if Path("/usr/bin/time").exists() else cmd
    proc = subprocess.run(timed, capture_output=True, text=True, env=env, timeout=timeout)
    seconds = time.perf_counter() - start
    peak = 0
    m = re.search(r"Maximum resident set size \(kbytes\): (\d+)", proc.stderr)
    if m:
        peak = int(m.group(1))
    return proc, seconds, peak


def run_cli(page_png: Path, gt: dict, args) -> dict:
    from PIL import Image
    image_path = page_png
    scale = args.scale
    with tempfile.TemporaryDirectory() as tmp:
        if scale != 1.0:
            image = Image.open(page_png)
            image = image.resize((round(image.width * scale), round(image.height * scale)), Image.LANCZOS)
            image_path = Path(tmp) / "scaled.png"
            image.save(image_path, dpi=(round(gt["dpi"] * scale),) * 2)
        cmd = [args.tesseract, str(image_path), "stdout", "--tessdata-dir", args.tessdata, "-l", args.lang,
               "--oem", "1", "--psm", str(args.psm), "--dpi", str(round(gt["dpi"] * scale))]
        for item in args.config or []:
            cmd += ["-c", item]
        cmd += ["-c", "tessedit_create_tsv=1"]
        proc, seconds, peak = rusage_run(cmd)
    if proc.returncode != 0:
        raise RuntimeError(proc.stderr[-2000:])
    words = []
    for row in csv.DictReader(io.StringIO(proc.stdout), delimiter="\t", quoting=csv.QUOTE_NONE):
        if row["level"] != "5" or not row["text"].strip():
            continue
        x, y, w, h = (int(row[k]) / scale for k in ("left", "top", "width", "height"))
        words.append({"text": row["text"].strip(), "box": [x, y, x + w, y + h], "seq": len(words),
                      "conf": float(row["conf"])})
    return {"words": words, "seconds": seconds, "peakKiB": peak}


def pdftotext_words(pdf: Path, page_height_pt: float, dpi: float) -> list[dict]:
    proc = subprocess.run(["pdftotext", "-bbox", "-enc", "UTF-8", str(pdf), "-"], capture_output=True, text=True)
    words = []
    for m in re.finditer(r'<word xMin="([\d.]+)" yMin="([\d.]+)" xMax="([\d.]+)" yMax="([\d.]+)">(.*?)</word>',
                         proc.stdout):
        x0, y0, x1, y1 = (float(m.group(i)) * dpi / 72.0 for i in range(1, 5))
        text = (m.group(5).replace("&amp;", "&").replace("&lt;", "<").replace("&gt;", ">")
                .replace("&quot;", '"').replace("&apos;", "'"))
        words.append({"text": text, "box": [x0, y0, x1, y1], "seq": len(words)})
    return words


def run_pdfninja(page_pdf: Path, gt: dict, args) -> dict:
    env = dict(os.environ, QT_QPA_PLATFORM="offscreen")
    with tempfile.TemporaryDirectory() as tmp:
        job = {"sources": [str(page_pdf)], "pages": [{"source": 0, "page": 0}], "ocr": True}
        if args.profile:
            job["ocrProfile"] = args.profile
        job_path = Path(tmp) / "job.json"
        job_path.write_text(json.dumps(job))
        out_pdf = Path(tmp) / "out.pdf"
        proc, seconds, peak = rusage_run([args.testtool, "export", str(job_path), str(out_pdf)], env=env)
        lines = [l for l in proc.stdout.splitlines() if l.startswith("{")]
        if proc.returncode != 0 or not lines:
            raise RuntimeError(proc.stdout[-1000:] + proc.stderr[-2000:])
        report = json.loads(lines[-1])
        dpi = gt["dpi"]
        height_pt = gt["height"] * 72.0 / dpi
        words = []
        for word in report.get("ocrWords", {}).get("0", []):
            q = word["quad"]
            xs, ys = q[0::2], q[1::2]
            words.append({"text": word["text"], "seq": len(words),
                          "box": [min(xs) * dpi / 72, (height_pt - max(ys)) * dpi / 72,
                                  max(xs) * dpi / 72, (height_pt - min(ys)) * dpi / 72]})
        extracted = pdftotext_words(out_pdf, height_pt, dpi)
        pdfjs_items = None
        if args.pdfjs:
            js = subprocess.run(["node", str(Path(__file__).parent / "engines" / "pdfjs_text.mjs"), args.pdfjs,
                                 str(out_pdf)], capture_output=True, text=True)
            if js.returncode == 0:
                pdfjs_items = []
                for item in json.loads(js.stdout)["items"]:
                    x0, y1 = item["x"] * dpi / 72, (height_pt - item["y"]) * dpi / 72
                    pdfjs_items.append({"text": item["str"], "seq": len(pdfjs_items),
                                        "box": [x0, y1 - max(item["h"], 1) * dpi / 72, x0 + item["w"] * dpi / 72, y1]})
        tool = subprocess.run([args.testtool, "text", str(out_pdf), "0"], capture_output=True, text=True, env=env)
        tool_text = json.loads(tool.stdout.strip().splitlines()[-1]).get("text", "") if tool.returncode == 0 else None
        if args.keep_pdf:
            target = Path(args.keep_pdf_dir) / (page_pdf.stem + ".pdf")
            target.write_bytes(out_pdf.read_bytes())
    return {"words": words, "extracted": extracted, "pdfjs": pdfjs_items, "toolText": tool_text, "seconds": seconds, "peakKiB": peak,
            "ocrMilliseconds": report.get("ocrMilliseconds"), "fileSize": report.get("fileSize")}


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--work", required=True, type=Path)
    parser.add_argument("--split", default="test")
    parser.add_argument("--name", required=True)
    parser.add_argument("--backend", choices=["cli", "pdfninja"], required=True)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--pages", type=int, help="only the first N pages")
    parser.add_argument("--tesseract", default="tesseract")
    parser.add_argument("--tessdata")
    parser.add_argument("--lang", default="deu+eng")
    parser.add_argument("--psm", type=int, default=3)
    parser.add_argument("--scale", type=float, default=1.0)
    parser.add_argument("--config", action="append")
    parser.add_argument("--testtool")
    parser.add_argument("--profile")
    parser.add_argument("--keep-pdf", action="store_true")
    parser.add_argument("--pdfjs", help="pdfjs-dist folder (node_modules/pdfjs-dist) for a third extraction")
    args = parser.parse_args()

    bench = args.work / "bench" / args.split
    out = args.work / "results" / args.name / args.split
    # No stale results: the folder of this run is emptied first (review GPT-03).
    if out.exists():
        shutil.rmtree(out)
    out.mkdir(parents=True)
    args.keep_pdf_dir = str(out)
    manifest_path = bench / "manifest.json"
    dataset = sha256_file(manifest_path)
    pages = sorted(bench.glob("page-*.json"))[: args.pages]
    identity = {
        "dataset": dataset, "split": args.split, "seed": json.loads(manifest_path.read_text())["seed"],
        "pages": [p.stem for p in pages], "partial": args.pages is not None, "backend": args.backend,
        "profile": args.profile, "lang": args.lang if args.backend == "cli" else None,
        "engine": sha256_file(Path(args.testtool)) if args.backend == "pdfninja" else sha256_file(Path(shutil.which(args.tesseract) or args.tesseract)),
        "models": {p.name: sha256_file(p) for p in sorted(Path(args.tessdata).glob("*.traineddata"))} if args.tessdata else None,
        "settings": {k: v for k, v in vars(args).items() if k not in ("work", "keep_pdf_dir")},
    }

    def one(gt_path: Path):
        gt = json.loads(gt_path.read_text(encoding="utf-8"))
        try:
            if args.backend == "cli":
                result = run_cli(gt_path.with_suffix(".png"), gt, args)
            else:
                result = run_pdfninja(gt_path.with_suffix(".pdf"), gt, args)
            result["status"] = "ok"
        except Exception as error:  # a failed page is recorded as failed, never left out
            result = {"status": "failed", "error": str(error)[-2000:], "words": [], "seconds": 0, "peakKiB": 0}
        result["page"] = gt_path.stem
        result["dataset"] = dataset
        (out / gt_path.name).write_text(json.dumps(result, ensure_ascii=False), encoding="utf-8")
        return gt_path.stem, result

    start = time.perf_counter()
    failed = []
    with futures.ThreadPoolExecutor(args.jobs) as pool:
        for stem, result in pool.map(one, pages):
            print(f"{stem} {result['status']} {result['seconds']:.1f}s", flush=True)
            if result["status"] != "ok":
                failed.append(stem)
    identity["failedPages"] = failed
    identity["complete"] = not failed
    (out / "run.json").write_text(json.dumps(identity, indent=1, default=str), encoding="utf-8")
    print(f"{len(pages)} pages in {time.perf_counter() - start:.0f}s -> {out}" + (f"; FAILED: {failed}" if failed else ""))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
