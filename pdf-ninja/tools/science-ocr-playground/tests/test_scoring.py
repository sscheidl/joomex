#!/usr/bin/env python3
"""Regression tests of the benchmark scoring (review findings GPT-02, GPT-03, GPT-05). Standard library + rapidfuzz.

    python -m unittest discover -s tools/science-ocr-playground/tests
"""

import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

import score_results  # noqa: E402
from sciocr.metrics import score  # noqa: E402


def unit(i, text, box, category="prose_de"):
    return {"id": i, "block": 0, "text": text, "flat": text, "category": category, "tags": [], "box": box}


def page(units, name="page-000"):
    return {"page": name, "condition": "clean300", "lines": units}


def word(text, box, seq):
    return {"text": text, "box": box, "seq": seq}


class Gpt02UnassignedText(unittest.TestCase):
    def test_hallucination_outside_any_unit_counts(self):
        gt = page([unit(0, "Wasser", [100, 100, 300, 140])])
        result = {"words": [word("Wasser", [100, 100, 300, 140], 0), word("HALLUZINATION", [100, 600, 500, 640], 1)]}
        report = score([(gt, result)])
        self.assertEqual(report["categories"]["prose_de"]["cer"], 0.0)          # region metric unchanged
        self.assertEqual(report["spuriousChars"], 13)
        self.assertGreater(report["page"]["cerWithSpurious"], 100.0)            # 13 extra on 6 reference characters
        self.assertGreater(report["page"]["orderedCer"], 100.0)
        self.assertEqual(report["page"]["insertions"], 14)                      # 13 letters and a space
        self.assertGreater(report["page"]["spuriousWordRate"], 0)

    def test_false_science_symbol_in_prose(self):
        gt = page([unit(0, "Die Lösung", [100, 100, 400, 140])])
        result = {"words": [word("Die", [100, 100, 180, 140], 0), word("Lösuηg", [200, 100, 400, 140], 1)]}
        report = score([(gt, result)])
        self.assertEqual(report["page"]["falseScienceSymbols"], 1)
        self.assertGreater(report["page"]["falseScienceSymbolsPer1000ProseChars"], 0)


class Gpt03FailClosed(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.work = Path(self.tmp.name)
        bench = self.work / "bench" / "dev"
        bench.mkdir(parents=True)
        (bench / "manifest.json").write_text(json.dumps({"seed": 1, "pages": []}))
        self.dataset = hashlib.sha256((bench / "manifest.json").read_bytes()).hexdigest()
        for i in range(2):
            (bench / f"page-00{i}.json").write_text(json.dumps(page([unit(0, "Wasser", [0, 0, 10, 10])], f"page-00{i}")))
        self.results = self.work / "results" / "run" / "dev"
        self.results.mkdir(parents=True)

    def tearDown(self):
        self.tmp.cleanup()

    def write(self, pages, run_pages=None, status="ok", dataset=None, complete=True):
        for stem in pages:
            (self.results / f"{stem}.json").write_text(json.dumps(
                {"words": [], "status": status, "page": stem, "dataset": dataset or self.dataset}))
        (self.results / "run.json").write_text(json.dumps(
            {"dataset": dataset or self.dataset, "pages": run_pages or pages, "complete": complete,
             "failedPages": [] if complete else pages}))

    def test_complete_run_loads(self):
        self.write(["page-000", "page-001"])
        pages = score_results.load(self.work, "dev", "run", "layer")[0]
        self.assertEqual(len(pages), 2)

    def test_missing_result_is_refused(self):
        self.write(["page-000"])                                  # two expected, one available
        with self.assertRaises(score_results.IncompleteRun):
            score_results.load(self.work, "dev", "run", "layer")

    def test_failed_page_is_refused(self):
        self.write(["page-000", "page-001"], status="failed", complete=False)
        with self.assertRaises(score_results.IncompleteRun):
            score_results.load(self.work, "dev", "run", "layer")

    def test_results_of_another_dataset_are_refused(self):
        self.write(["page-000", "page-001"], dataset="0" * 64)
        with self.assertRaises(score_results.IncompleteRun):
            score_results.load(self.work, "dev", "run", "layer")

    def test_corrupted_result_is_refused(self):
        self.write(["page-000", "page-001"])
        (self.results / "page-001.json").write_text("{not json")
        with self.assertRaises(score_results.IncompleteRun):
            score_results.load(self.work, "dev", "run", "layer")

    def test_old_results_without_run_manifest_are_refused(self):
        self.write(["page-000", "page-001"])
        (self.results / "run.json").unlink()
        with self.assertRaises(score_results.IncompleteRun):
            score_results.load(self.work, "dev", "run", "layer")


class Gpt05Extraction(unittest.TestCase):
    def test_reordered_formulas_are_detected(self):
        report = score_results.extraction_report([{"layer": "H₂O + CO₂", "pdftotext": "CO₂ + H₂O",
                                                    "pdfjs": "H₂O + CO₂", "pdfninja": "H₂O+CO₂"}])
        self.assertEqual(report["pdftotext"]["lostChars"], 0)              # the multiset does not see it
        self.assertGreater(report["pdftotext"]["editDistance"], 0)         # the sequence does
        self.assertEqual(report["pdftotext"]["exactPages"], 0)
        self.assertEqual(report["pdfjs"]["exactPages"], 1)
        self.assertEqual(report["pdfninja"]["exactPages"], 1)

    def test_duplicated_and_missing_characters_are_detected(self):
        report = score_results.extraction_report([{"layer": "Fe³⁺", "pdftotext": "Fe³⁺⁺", "pdfjs": "Fe³",
                                                    "pdfninja": None}])
        self.assertEqual(report["pdftotext"]["insertions"], 1)
        self.assertEqual(report["pdfjs"]["deletions"], 1)
        self.assertEqual(report["pdfninja"], "NOT MEASURED")


if __name__ == "__main__":
    unittest.main()
