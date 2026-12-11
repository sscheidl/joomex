# SPDX-License-Identifier: MIT
"""Inventory every PDF stream, including unreferenced streams, and compare pages."""

import argparse
from hashlib import sha256
import json
from pathlib import Path
import re
import subprocess

import pikepdf
import pymupdf


def data_or_raw(stream):
    try:
        return stream.read_bytes()
    except pikepdf.PdfError:
        return stream.read_raw_bytes()


def reachable(obj):
    seen = set()

    def walk(item):
        if not isinstance(item, pikepdf.Object):
            return
        if item.is_indirect:
            if item.objgen in seen:
                return
            seen.add(item.objgen)
        if isinstance(item, pikepdf.Array):
            for value in item:
                walk(value)
        elif isinstance(item, (pikepdf.Dictionary, pikepdf.Stream)):
            for key, value in item.items():
                walk(value)
    walk(obj)
    return seen


def audit(path, qpdf):
    xref = subprocess.check_output([qpdf, "--show-xref", str(path)], text=True)
    keys = [tuple(map(int, pair)) for pair in re.findall(r"(?m)^(\d+)/(\d+): (?:uncompressed|compressed)", xref)]
    with pikepdf.Pdf.open(path) as pdf, pymupdf.open(path) as doc:
        seen = reachable(pdf.trailer)
        streams = {}
        for key in keys:
            stream = pdf.get_object(key)
            if isinstance(stream, pikepdf.Stream):
                data = data_or_raw(stream)
                streams[f"{key[0]}/{key[1]}"] = {
                    "hash": sha256(data).hexdigest(),
                    "raw_hash": sha256(stream.read_raw_bytes()).hexdigest(),
                    "reachable": key in seen,
                    "ocr_content": b"/PDF4QT_OCR" in data and b"3 Tr" in data,
                    "ocr_data": b'"format":"pdf4qt-ocr-layer"' in data,
                }
        pages = []
        for i, page in enumerate(pdf.pages):
            contents = page.obj.get("/Contents", pikepdf.Array())
            contents = contents if isinstance(contents, pikepdf.Array) else [contents]
            meta = page.obj.get("/PieceInfo", {}).get("/PDF4QT_OCR")
            record = {"image": sha256(doc[i].get_pixmap(dpi=72, alpha=False).samples).hexdigest(),
                      "content": [f"{s.objgen[0]}/{s.objgen[1]}" for s in contents],
                      "layers": sum(b"/PDF4QT_OCR" in data_or_raw(s) and b"3 Tr" in data_or_raw(s) for s in contents)}
            text = subprocess.check_output(["pdftotext", "-f", str(i+1), "-l", str(i+1),
                                            "-enc", "UTF-8", str(path), "-"])
            record["words"] = text.decode("utf-8").split()
            record["text_hash"] = sha256(text).hexdigest()
            if meta is not None:
                private = meta.Private
                for field in ("/Contents", "/Data", "/IsolationBegin", "/IsolationEnd"):
                    ref = private.get(field)
                    if isinstance(ref, pikepdf.Stream):
                        record[field] = f"{ref.objgen[0]}/{ref.objgen[1]}"
                declared = private.get("/Data")
                record["data_valid"] = (isinstance(declared, pikepdf.Stream)
                                        and sha256(data_or_raw(declared)).hexdigest() == str(private.get("/DataHash")))
            pages.append(record)
    return {"streams": streams, "pages": pages}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--qpdf", default="qpdf")
    parser.add_argument("--json", type=Path, required=True)
    parser.add_argument("pdf", type=Path, nargs="+")
    args = parser.parse_args()
    reports = {path.name: audit(path, args.qpdf) for path in args.pdf}
    args.json.write_text(json.dumps(reports, ensure_ascii=False, indent=2), encoding="utf-8")
    for name, result in reports.items():
        print(name, len(result["streams"]), "streams", [
            (p["layers"], p.get("/Contents"), p.get("/Data"), p.get("data_valid")) for p in result["pages"]
        ], "orphan OCR:", [n for n, s in result["streams"].items()
                            if not s["reachable"] and (s["ocr_content"] or s["ocr_data"])])


if __name__ == "__main__":
    main()
