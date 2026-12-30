# SPDX-License-Identifier: Apache-2.0
import copy
import json
import sys
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path[:0] = [str(ROOT), str(ROOT / "py_modules")]
from receiver.analysis import analyze  # noqa: E402
from zerofg_vk.metrics import Window, valid_summary  # noqa: E402

VERSION = "0.6.0-deck.10"


def sample(real=30, shown=60, fsr="upscaleActive", first=True, queue=False, **changes):
    status = dict(real_fps=real, shown_fps=shown, width=1152, height=720, state="active",
                  deck_mode="predict", predicted_frames=29, display_p95_ms=12, generation_p95_ms=5)
    status.update(changes)
    prefs = dict(enabled=True, deck_60=True, predict_30=first, dxvk_low_latency=queue, auto_upscale=bool(fsr))
    return status, prefs, fsr, 60, None


def report(number, rows, version=VERSION):
    window = Window()
    for row in rows:
        if not window.add(*row):
            raise ValueError("invalid fixture")
    data = window.summary()
    if not valid_summary(data):
        raise ValueError("invalid report")
    return {"schema": 1, "id": f"{number:024x}", "version": version, "data": data}


class AnalysisTest(unittest.TestCase):
    def test_empty_and_duplicate_inputs(self):
        self.assertEqual(analyze([]), {"reports": 0, "samples": 0, "duplicates": 0, "versions": {}})
        first = report(1, [sample(), sample()])
        second = report(2, [sample()], "0.6.0-deck.11")
        records = [first, first, second]
        before = copy.deepcopy(records)
        result = analyze(records)
        self.assertEqual(result["samples"], 3)
        self.assertEqual(result["reports"], 2)
        self.assertEqual(result["duplicates"], 1)
        self.assertEqual(result["versions"][VERSION]["samples"], 2)
        self.assertEqual(result["versions"]["0.6.0-deck.11"]["samples"], 1)
        self.assertEqual(records, before)
        self.assertEqual(analyze(reversed(records)), result)
        text = json.dumps(result, allow_nan=False)
        self.assertNotIn(first["id"], text)
        self.assertNotIn(second["id"], text)

    def test_near_30_does_not_inherit_unrelated_pressure(self):
        record = report(3, [sample(real=28), sample(real=32.9), sample(real=33, deck_pressure="gpu",
                           deck_mode="busy", display_p95_ms=90, skipped=3)])
        version = analyze([record])["versions"][VERSION]
        self.assertEqual(version["pressure"], {"none": 2, "gpu": 1})
        self.assertEqual(version["mode"], {"predict": 2, "busy": 1})
        self.assertEqual(version["totals"]["skipped"], 3)
        self.assertEqual(version["stats"]["display_p95_ms"]["max_report_p95"], 90)
        near = version["profiles"][0]["near_30"]
        self.assertEqual(near, version["by_fps"]["28to33"])
        self.assertEqual(near["samples"], 2)
        self.assertEqual(near["stats"]["display_p95_ms"]["max_report_p95"], 12)
        self.assertNotIn("pressure", near)

    def test_report_weighting_and_absent_timing(self):
        reports = [report(4, [sample(display_p95_ms=10)] * 120),
                   report(5, [sample(display_p95_ms=50)]),
                   report(6, [sample(display_p95_ms=0)])]
        stats = analyze(reports)["versions"][VERSION]["stats"]
        self.assertEqual(stats["display_p95_ms"], {"n": 121, "reports": 2,
                                                  "median_of_medians": 30, "max_report_p95": 50})
        self.assertNotIn("watts", stats)
        self.assertNotIn("display_p95_ms", analyze(reports[-1:])["versions"][VERSION]["stats"])

    def test_profiles_distinguish_requested_and_confirmed_states(self):
        reports = [
            report(1, [sample()]), report(2, [sample(fsr="")]), report(3, [sample(first=False)]),
            report(4, [sample(), sample(fsr="upscaleSelected", first=False, width=1280, height=800)]),
            report(5, [sample(queue=True)]), report(6, [sample(fsr="upscaleSelected", real=40)]),
        ]
        rows = analyze(reports)["versions"][VERSION]["profiles"]
        self.assertEqual(len(rows), len(reports))
        self.assertEqual(sum(row["near_30"]["samples"] for row in rows), 6)
        mixed = next(row for row in rows if row["fsr"] == "mixed")
        self.assertEqual(mixed["real_first_requested"], "mixed")
        self.assertEqual(mixed["size"], "mixed")
        self.assertEqual(mixed["near_30"]["samples"], 2)
        selected = next(row for row in rows if row["fsr"] == "selected")
        self.assertEqual(selected["near_30"], {"samples": 0, "reports": 0, "stats": {}})
        self.assertEqual(sum(row["dxvk_short_queue_requested"] == "on" for row in rows), 1)


if __name__ == "__main__":
    unittest.main()
