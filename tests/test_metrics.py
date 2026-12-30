# SPDX-License-Identifier: Apache-2.0
import copy
import json
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "py_modules"))
from zerofg_vk.metrics import MAX_SAMPLES, Window, valid_summary  # noqa: E402


GAME = dict(state="active", fresh=True, width=1152, height=720, real_fps=30.0, shown_fps=60.0,
            deck_mode="predict", deck_pressure="", phase_locked=True, layer_p95_ms=0.052,
            generation_p95_ms=5.215, completion_p95_ms=6.452, display_p95_ms=15.0, target_fps=60.0,
            predicted_frames=29, direct_reals=30, skipped=1, busy_slots=0)
PREFS = dict(enabled=True, deck_60=True, predict_30=True, auto_upscale=True, dxvk_low_latency=True)


class MetricsTest(unittest.TestCase):
    def setUp(self):
        self.window = Window()

    def add(self, **changes):
        return self.window.add({**GAME, **changes}, PREFS, "upscaleActive", 59.94, 16.2)

    def summary(self):
        raw = json.dumps(self.window.summary(), allow_nan=False)
        self.assertLess(len(raw), 5000)
        report = json.loads(raw)
        self.assertTrue(valid_summary(report))
        return report

    def test_sampled_totals_and_percentiles(self):
        for delay in range(1, 21):
            self.assertTrue(self.add(display_p95_ms=delay))
        data = self.summary()
        self.assertEqual(data["samples"], 20)
        self.assertEqual(data["mode"]["predict"], 20)
        self.assertEqual(data["on"]["predict_30"], 20)
        self.assertEqual(data["on"]["phase_locked"], 20)
        self.assertEqual(data["size"]["1152x720"], 20)
        self.assertEqual(data["fsr"]["active"], 20)
        self.assertEqual(data["totals"]["skipped"], 20)
        self.assertEqual(data["totals"]["predicted_frames"], 580)
        self.assertEqual(data["stats"]["display_p95_ms"], {"n": 20, "median": 10.5, "p95": 19})
        self.assertEqual(data["stats"]["refresh_hz"]["median"], 59.94)
        self.assertEqual(data["stats"]["watts"]["median"], 16.2)
        self.assertEqual(data["stats"]["target_fps"]["median"], 60)

    def test_fps_bands_and_missing_display_feedback(self):
        for fps in (27.9, 28, 29.97, 32.9, 33, 40, 50, 59, 60):
            self.assertTrue(self.add(real_fps=fps, shown_fps=0 if fps == 28 else 59.9,
                                     display_p95_ms=0 if fps < 33 else 20))
        report = self.summary()
        bands = report["by_fps"]
        self.assertEqual(len(bands), 6)
        self.assertEqual(bands["28to33"]["real_fps"], {"n": 3, "median": 29.97, "p95": 32.9})
        self.assertEqual(bands["28to33"]["shown_fps"]["n"], 3)
        self.assertEqual(bands["28to33"]["display_p95_ms"]["n"], 0)
        self.assertEqual(report["stats"]["display_p95_ms"]["n"], 5)
        self.assertEqual(bands["59plus"]["real_fps"]["n"], 2)

    def test_native_or_under_pressure(self):
        self.assertTrue(self.add(state="native", deck_mode="busy", deck_pressure="gpu", reduced_flow=True))
        self.assertTrue(self.add(deck_pressure="queue", busy_slots=2))
        self.assertTrue(self.window.add({**GAME, "state": "passthrough"}, {}, "", 60, None))
        report = self.summary()
        self.assertEqual(report["pressure"]["gpu"], 1)
        self.assertEqual(report["pressure"]["queue"], 1)
        self.assertEqual(report["on"]["reduced_flow"], 1)
        self.assertEqual(report["totals"]["busy_slots"], 2)
        self.assertEqual(report["mode"]["busy"], 1)
        self.assertEqual(report["stats"]["watts"]["n"], 2)
        self.assertEqual(report["fsr"]["off"], 1)

    def test_no_identifiers_free_text_unknown_sizes_or_nonfinite_values(self):
        secret = "PRIVATE-VALUE"
        status = dict(GAME, pid=99122, time=1987654321, width=1245, height=701, appid=4225980,
                      name=secret, reason=secret, deck_mode=secret, deck_pressure=[secret],
                      backend=secret, display_p95_ms=float("nan"), direct_reals=True, busy_slots=10**99)
        self.assertTrue(self.window.add(status, dict(PREFS, name=secret), secret, float("inf"), 10**500))
        self.assertTrue(self.add(width=[secret], height=secret, deck_mode={"bad": secret}))
        result = self.summary()
        for key in (secret, "99122", "1987654321", "1245", "4225980", "appid", "reason", "pid"):
            self.assertNotIn(key, json.dumps(result))
        self.assertEqual(result["size"]["other"], 2)
        self.assertEqual(result["stats"]["display_p95_ms"]["n"], 1)
        self.assertEqual(result["totals"]["direct_reals"], 30)
        self.assertEqual(result["totals"]["busy_slots"], 0)
        self.assertEqual(result["fsr"]["other"], 1)

    def test_rejects_invalid_samples_and_stops_at_limit(self):
        for changes in (dict(real_fps=0), dict(fresh=False), dict(state="unsupported"),
                        dict(real_fps="30"), dict(real_fps=float("nan")), dict(shown_fps=[]),
                        dict(real_fps=True), dict(shown_fps=-1), dict(real_fps=10**500)):
            self.assertFalse(self.add(**changes))
        self.assertFalse(self.window.add([], {}, "", 60, None))
        self.assertEqual(self.window.count, 0)
        self.assertFalse(valid_summary(self.window.summary()))
        for i in range(MAX_SAMPLES):
            self.assertTrue(self.add(real_fps=(27, 30, 35, 45, 55, 60)[i % 6], hold_p95_ms=9999.999))
        data = self.summary()
        self.assertFalse(self.add())
        self.assertEqual(self.window.count, MAX_SAMPLES)
        self.assertEqual(self.window.summary(), data)
        data["on"]["enabled"] = 0
        self.assertEqual(self.window.summary()["on"]["enabled"], MAX_SAMPLES)

    def test_revalidate_untrusted_nested_payloads(self):
        self.add()
        clean = self.summary()
        for item in (None, 1, [], {}, {"samples": 1}, "x"):
            self.assertFalse(valid_summary(item))
        for path, bad in (
            ("name", "personal"), ("samples", True), ("samples", MAX_SAMPLES + 1),
            ("mode.predict", 0), ("mode", []), ("fsr.extra", 0), ("size.1280x800", True),
            ("on.hdr", "1"), ("on.dxvk_low_latency", 2), ("totals.skipped", 10001),
            ("totals.busy_slots", -1), ("stats.watts", None), ("stats.watts.p95", 201),
            ("stats.refresh_hz.median", float("inf")), ("stats.display_p95_ms.n", False),
            ("stats.generation_p95_ms.p95", float("nan")), ("stats.display_p95_ms.p95", 14),
            ("stats.layer_p95_ms.median", 0.00001), ("stats.shown_fps.n", 0),
            ("stats.return_p95_ms.p95", 1), ("by_fps", {}), ("by_fps.bad", {}),
            ("by_fps.28to33.real_fps.n", 0), ("by_fps.28to33.layer_p95_ms.appid", 42),
        ):
            with self.subTest(path=path):
                data = copy.deepcopy(clean)
                keys = path.split(".")
                obj = data
                for name in keys[:-1]:
                    obj = obj[name]
                obj[keys[-1]] = bad
                self.assertFalse(valid_summary(data))


if __name__ == "__main__":
    unittest.main()
