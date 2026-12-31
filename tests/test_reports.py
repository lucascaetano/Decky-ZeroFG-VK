# SPDX-License-Identifier: Apache-2.0
import ipaddress
import json
from pathlib import Path
import socket
import ssl
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "py_modules"))
sys.path.insert(0, str(ROOT))
from receiver import client
from zerofg_vk import monitor
from zerofg_vk.metrics import _CAD_RAW, _PACING
from zerofg_vk.transfer import LIMIT, encode, lan, legacy_report, read, persist, report_ok

GAME = "4225980"
STATUS = dict(state="active", fresh=True, width=1152, height=720, real_fps=30.1, shown_fps=60.0,
              deck_mode="predict", deck_pressure="", skipped=1, generation_p95_ms=6.1,
              name="NOT FOR TRANSFER", reason="/home/steam", command="private options")
DETAILS = dict(phase_locked=True, poll_samples=120, finite_samples=0, infinite_samples=30, queue_samples=60,
               synthetic_samples=30, stage_samples=4, feedback_samples=22, recovery_probes=1, recovery_hits=0,
               budget_samples=26, budget_risks=4, budget_late=3, budget_hits=2, acquire_poll_p95_ms=0,
               acquire_finite_p95_ms=0, acquire_infinite_p95_ms=7.5, queue_lock_p95_ms=0.001,
               synthetic_driver_p95_ms=1.25, synthetic_late_p95_ms=0, pyramid_p95_ms=1, search_p95_ms=3.5,
               compose_p95_ms=0.5, return_p95_ms=1.5, submit_p95_ms=0.15, hold_p95_ms=0, display_p95_ms=10)


CADENCE = dict(dict.fromkeys(_CAD_RAW, 0), planned=31, attempted=30, sent=29, repeats=1, lost_history=1,
               useful=60, gaps=60, over25=2, over33=1, gap_p95_us=19000, gap_p99_us=35000, max_gap_us=35000,
               two=27, three=1, four=1, cold=1, gpu_count0=25, gpu_mean_us0=6500, game_ms=1000)


class Reports(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = Path(temp.name)
        self.deck = self.base / "deck"
        self.pc = self.base / "pc"
        self.pc.mkdir()
        self.stamp = self.base / f"status-{GAME}.json"
        self.stamp.touch()
        self.m = monitor.Monitor(self.deck, "0.6.0-deck.10")
        self.addCleanup(self.m.close)

    def sample(self, game=GAME):
        self.m.sample((game, STATUS) if game else None, {"auto_upscale": True, "name": "PRIVATE"},
                      "upscaleActive", 60, 9.2, self.base)

    def offline(self):
        self.m._start = lambda: None
        self.m.change("pair")
        self.m.candidate = "a"*64
        self.m.change("confirm", GAME, self.m.info(GAME)["code"])
        self.m.change("enable", GAME)

    def test_consent_timeout_and_lan(self):
        self.sample()
        self.assertFalse(self.m.path.exists())
        self.assertIsNone(self.m.worker)
        for addr in ["0.0.0.0", "127.0.0.1", "example.com", "192.168.0.1:12", "172.32.0.1",
                     "::1", "1.2.3.4", "169.254.1.2", "100.64.1.1", 3, "192.168.0.1 "]:
            self.assertFalse(lan(addr))
        for addr in ["192.168.1.2", "172.31.0.1", "10.0.1.3"]:
            self.assertTrue(lan(addr))
        self.m._start = lambda: None
        with self.assertRaises(ValueError):
            self.m.change("enable", GAME)
        self.m.change("pair")
        self.m.candidate = "a"*64
        with self.assertRaises(ValueError):
            self.m.change("confirm", GAME, "wrong")
        code = self.m.info(None)["code"]
        self.m.deadline = 0
        with self.assertRaises(ValueError):
            self.m.change("confirm", None, code)
        self.assertFalse(self.m.info(GAME)["paired"])

    def test_window_revoke_and_bounded_queue(self):
        self.offline()
        self.sample("2")
        self.assertEqual(self.m.window.count, 0)
        self.sample()
        self.sample()
        self.assertEqual(self.m.window.count, 1)
        with patch.object(monitor, "MAX_REPORTS", 3):
            for _ in range(5):
                self.sample()
                self.sample(None)
            self.assertEqual(len(self.m.queue), 3)
            self.assertEqual(self.m.dropped, 2)
        self.sample()
        self.m.change("disable", GAME)
        self.assertFalse(self.m.queue or self.m.window.count)
        self.assertEqual(read(self.m.path)["queue"], [])
        self.m.change("forget")
        self.assertFalse(self.m.path.exists() or self.m.pin or self.m.proof)

    def test_queue_reload_and_untrusted_data(self):
        self.offline()
        self.sample()
        self.m.close()
        state = read(self.m.path)
        row = state["queue"][0]
        state["queue"].extend([["2", row[1]], [GAME, {**row[1], "name": "private"}], [GAME, {}]])
        persist(self.m.path, state)
        with patch.object(monitor.Monitor, "_start"):
            other = monitor.Monitor(self.deck, self.m.version)
            self.assertEqual(other.queue, [row])
            self.assertNotIn(other.proof, json.dumps(other.info(GAME)))
            other.close()
            other.close(True)
            self.assertFalse(other.path.exists())

    def test_bad_batch_and_duplicate_delivery(self):
        self.offline()
        self.sample()
        self.sample(None)
        report = self.m.queue[0][1]
        msg = {"proof": self.m.proof, "items": [report]}
        for bad in [{**msg, "proof": "wrong"}, {**msg, "items": [report, {**report, "id": "../outside"}]},
                    {**msg, "items": [{**report, "data": {**report["data"], "extra": "no"}}]}]:
            with self.assertRaises(ValueError):
                client.accept(self.pc, self.m.proof, bad)
        self.assertFalse((self.pc / "relatorios").exists())
        for _ in range(2):
            self.assertEqual(client.accept(self.pc, self.m.proof, msg), [report["id"]])
        self.assertEqual(client.summarize(self.pc)["reports"], 1)
        with patch.object(client, "DAYS", 0):
            self.assertEqual(client.summarize(self.pc)["reports"], 0)

    def test_diagnostics_by_fps_and_legacy_retry(self):
        self.offline()
        self.m.version = "0.6.0-deck.11"
        for fps in (27, 30, 36, 40, 55, 60):
            status = dict(STATUS, **DETAILS, real_fps=fps)
            if fps != 30:
                status.update(phase_locked=False, feedback_samples=0, acquire_infinite_p95_ms=15)
            self.m.game = GAME
            self.m.window.add(status, {}, "", 60, None)
        self.sample(None)
        report = self.m.queue[0][1]
        self.assertEqual(report["schema"], 2)
        self.assertLess(len(encode({"proof": self.m.proof, "items": [report]})), LIMIT)
        self.assertNotIn("NOT FOR TRANSFER", json.dumps(report))
        base = legacy_report(report)
        self.assertTrue(report_ok(base))
        self.assertNotIn("diagnostics", base["data"])
        self.assertFalse(report_ok({**base, "schema": 2}))
        self.assertFalse(report_ok({**report, "schema": 1}))
        for item in (base, report, report):
            msg = {"proof": self.m.proof, "items": [item]}
            self.assertEqual(client.accept(self.pc, self.m.proof, msg), [report["id"]])
        version = client.summarize(self.pc)["versions"][self.m.version]
        near = version["by_fps"]["28to33"]["diagnostics"]
        self.assertEqual(near, version["profiles"][0]["near_30"]["diagnostics"])
        self.assertEqual(near["phase_locked_window_pct"], 100)
        self.assertEqual(near["feedback_window_pct"], 100)
        self.assertEqual(version["diagnostics"]["feedback_window_pct"], 16.67)
        self.assertEqual(near["counts"]["stage_samples"], 4)
        self.assertEqual(near["budget"], {"late_predicted": 2, "false_alarms": 2,
                                         "late_missed": 1, "on_time_predicted": 21})
        self.assertEqual(near["stats"]["acquire_infinite_p95_ms"]["max_report_p95"], 7.5)
        self.assertNotIn("acquire_finite_p95_ms", near["stats"])
        self.assertEqual(near["stats"]["acquire_poll_p95_ms"]["n"], 1)
        self.assertEqual(near["stats"]["synthetic_late_p95_ms"]["median_of_medians"], 0)
        self.assertEqual(version["diagnostics"]["stats"]["display_p95_ms"]["n"], 1)
        for path, value in (("all.stats.search_p95_ms.pid", 1), ("all.counts.name", "PRIVATE"),
                            ("28to33.counts.phase_windows", True), ("all.counts.budget_hits", 999),
                            ("all.counts.budget_late", 0), ("all.counts.recovery_hits", 1),
                            ("all.stats.synthetic_late_p95_ms.n", 0), ("60plus", {}),
                            ("all.stats.acquire_infinite_p95_ms.p95", float("inf"))):
            with self.subTest(path=path):
                obj = json.loads(encode(report))
                field = obj["data"]["diagnostics"]
                keys = path.split(".")
                for name in keys[:-1]:
                    field = field[name]
                field[keys[-1]] = value
                self.assertFalse(report_ok(obj))

    def test_sequence_per_band_and_safe_downgrade(self):
        self.offline()
        self.m.version = "0.6.0-deck.12"
        for fps in (27, 30, 37, 42, 55, 60):
            self.m.game = GAME
            status = dict(STATUS, **DETAILS, real_fps=fps, late_pairs=6, late_waits=3,
                          ontime_pairs=20, ontime_waits=2, queue_end_samples=0, repeated_frames=1,
                          direct_rgba_frames=20, medium_frames=2, short_frames=10, queue_end_p95_ms=0,
                          late_submit_p95_ms=2.5, ontime_submit_p95_ms=0.6,
                          repeat_driver_p95_ms=1.2, repeat_gpu_p95_ms=0.1)
            self.m.window.add(status, {}, "", 60, None)
        self.sample(None)
        item = self.m.queue[0][1]
        self.assertEqual(item["schema"], 3)
        self.assertNotIn("NOT FOR TRANSFER", json.dumps(item))
        self.assertLess(len(encode({"proof": self.m.proof, "items": [item]})), LIMIT)
        for schema in (1, 2, 3):
            msg = legacy_report(item, schema)
            self.assertTrue(report_ok(msg))
            self.assertEqual(msg["schema"], schema)
            self.assertEqual("sequence" in msg["data"], schema == 3)
            client.accept(self.pc, self.m.proof, {"proof": self.m.proof, "items": [msg]})
        v = client.summarize(self.pc)["versions"][self.m.version]
        seq = v["by_fps"]["28to33"]["diagnostics"]["sequence"]
        self.assertEqual(seq["late_wait_pct"], 50)
        self.assertEqual(seq["ontime_wait_pct"], 10)
        self.assertNotIn("queue_end_p95_ms", seq["stats"])
        self.assertFalse(report_ok({**item, "schema": 2}))
        for key, value in (("late_waits", 50), ("short_frames", True), ("unknown", "private")):
            copy = json.loads(encode(item))
            copy["data"]["sequence"]["28to33"]["counts"][key] = value
            self.assertFalse(report_ok(copy))

    def test_cadence_bounded_and_compatible(self):
        self.offline()
        self.m.game = GAME
        self.m.version = "0.6.0-deck.13"
        for menu in (True, False):
            mixed = dict(STATUS, menu_suspended=menu, cadence=dict(CADENCE, menu_ms=502))
            self.assertFalse(self.m.window.add(mixed, {}, "", 60, None))
        for fps in (27, 30, 37, 42, 55, 60):
            self.m.game = GAME
            status = dict(STATUS, **DETAILS, cadence=CADENCE, real_fps=fps, late_pairs=6, late_waits=3,
                          ontime_pairs=20, ontime_waits=2, queue_end_samples=0, repeated_frames=1,
                          direct_rgba_frames=20, medium_frames=2, short_frames=10, queue_end_p95_ms=0,
                          late_submit_p95_ms=2.5, ontime_submit_p95_ms=0.6,
                          repeat_driver_p95_ms=1.2, repeat_gpu_p95_ms=0.1)
            self.m.window.add(status, {}, "", 60, None)
        self.sample(None)
        item = self.m.queue[0][1]
        self.assertEqual(item["schema"], 4)
        self.assertNotIn("NOT FOR TRANSFER", json.dumps(item))
        self.assertLess(len(encode({"proof": self.m.proof, "items": [item]})), LIMIT)
        for schema in (1, 2, 3, 4):
            msg = legacy_report(item, schema)
            self.assertTrue(report_ok(msg))
            self.assertEqual(msg["schema"], schema)
            self.assertEqual("cadence" in msg["data"], schema == 4)
            client.accept(self.pc, self.m.proof, {"proof": self.m.proof, "items": [msg]})
        v = client.summarize(self.pc)["versions"][self.m.version]
        c = v["diagnostics"]["cadence"]
        self.assertEqual((c["windows"], c["menu_ms"], c["useful_fps"], c["target_window_pct"]), (6, 1004, 60, 100))
        self.assertEqual((c["over25_per_min"], c["gap_p99_us"], c["gpu_mean_ms0"]), (120, 35000, 6.5))
        self.assertIsNone(c["display_fps"])
        self.assertEqual(v["by_fps"]["28to33"]["diagnostics"]["cadence"]["two"], 27)
        for key, value in (("planned", 4), ("over33", 15), ("useful", True), ("private", "name"),
                           ("windows", -1), ("eligible", 9), ("gpu_total_us1", 4)):
            copy = json.loads(encode(item))
            copy["data"]["cadence"]["28to33"][key] = value
            self.assertFalse(report_ok(copy))

    def test_pacing_report_and_profile_boundary(self):
        self.offline()
        self.m.version = "0.6.0-deck.17"
        detail = dict(dict.fromkeys(_PACING, 0), fifo=1, drain=2, predictions=29, prepare_us=5800,
                      completion_us=783000, real_extra=29, extra_real=29, real_extra_long=2,
                      real_extra_us=522000, extra_real_us=435000)
        status = dict(STATUS, **DETAILS, cadence=dict(CADENCE, planned=34, intentional=3),
                      pacing=detail, real_cap=30, dxvk_queue=1, vkd3d_queue=2,
                      late_pairs=6, late_waits=3, ontime_pairs=20, ontime_waits=2, queue_end_samples=0,
                      repeated_frames=1, direct_rgba_frames=20, medium_frames=2, short_frames=10)
        for fps in (27, 30, 37, 42, 55, 60):
            self.m.stamp = None
            self.m.sample((GAME, dict(status, real_fps=fps)), {}, "", 60, None, self.base)
        self.m.stamp = None
        self.m.sample((GAME, dict(status, real_cap=40)), {}, "", 60, None, self.base)
        self.assertEqual(self.m.window.count, 1)
        item = self.m.queue[0][1]
        self.assertEqual(item["schema"], 5)
        self.assertLess(len(encode({"proof": self.m.proof, "items": [item]})), LIMIT)
        for schema in range(1, 6):
            msg = legacy_report(item, schema)
            self.assertTrue(report_ok(msg))
            self.assertEqual("pacing" in msg["data"], schema == 5)
            client.accept(self.pc, self.m.proof, {"proof": self.m.proof, "items": [msg]})
        version = client.summarize(self.pc)["versions"][self.m.version]
        profile = version["profiles"][0]
        self.assertEqual((profile["real_cap"], profile["dxvk_launch"], profile["vkd3d_launch"]),
                         (30, "requested", "preserved"))
        p = profile["near_30"]["diagnostics"]["pacing"]
        self.assertEqual((p["drain"], p["real_extra_mean_ms"], p["completion_mean_ms"]), (2, 18, 27))
        self.assertEqual(version["diagnostics"]["pacing"]["fifo"], 6)
        self.assertEqual(version["diagnostics"]["pacing"]["ge58_pct"], 100)
        for key, value in (("private", "name"), ("fifo", 9), ("real_extra_long", 3), ("motion", True),
                           ("ge58", 0), ("ge58", 2)):
            copy = json.loads(encode(item))
            copy["data"]["pacing"]["bands"]["28to33"][key] = value
            self.assertFalse(report_ok(copy))
        for key, value in (("real_cap", 31), ("vkd3d_queue", True), ("dxvk_queue", 4), ("bands", None)):
            copy = json.loads(encode(item))
            copy["data"]["pacing"][key] = value
            self.assertFalse(report_ok(copy))

    def test_retry_pull_on_old_deck_only(self):
        config = {"ip": "192.168.0.1", "proof": "a" * 64}
        with patch.object(client, "exchange", side_effect=[EOFError()] * 4 + [2]) as request:
            self.assertEqual(client.pull(self.pc, None, config), 2)
            self.assertEqual([args[0][2] for args in request.call_args_list], ["pull5", "pull4", "pull3", "pull2", "pull"])
        with patch.object(client, "exchange", side_effect=ValueError()) as request:
            with self.assertRaises(ValueError):
                client.pull(self.pc, None, config)
            self.assertEqual(request.call_count, 1)

    def test_real_tls_pair_and_pull(self):
        # Loopback only. No network discovery, no physical interface, no external firewall rule.
        address = "127.0.0.1"
        with socket.socket() as check:
            check.bind((address, 0))
            port = check.getsockname()[1]
        ctx, code = client.identity(self.pc)
        with (patch.object(monitor, "_link", return_value=(address, ipaddress.ip_network("127.0.0.0/8"))),
              patch.object(monitor, "PORT", port), patch.object(client, "PORT", port),
              patch.object(monitor, "lan", lambda ip: ip == address), patch.object(client, "lan", lambda ip: ip == address)):
            self.m.change("pair")
            for _ in range(100):
                if self.m.info(None)["ip"]:
                    break
                time.sleep(0.02)
            self.assertEqual(client.exchange(ctx, address, "pair"), {"status": "pending"})
            self.assertEqual(self.m.info(None)["code"], code)
            self.m.change("confirm", None, code)
            config = {"ip": address, **client.exchange(ctx, address, "pair")}
            self.m.change("enable", GAME)
            with patch.object(monitor, "MAX_SAMPLES", 1), patch.dict(STATUS, DETAILS):
                self.sample()
            self.assertEqual(len(self.m.queue), 1)
            other, _ = client.identity(self.base)
            with self.assertRaises((EOFError, OSError, ssl.SSLError)):
                client.pull(self.pc, other, config)
            with self.assertRaises(ValueError):
                client.pull(self.pc, ctx, {**config, "proof": "0" * 64})
            self.assertEqual(len(self.m.queue), 1)
            # An unacknowledged .10 reader gets only the projection. Its
            # request must not mutate or dequeue the richer .11 report.
            basic = client.exchange(ctx, address, "pull")
            self.assertEqual(basic["items"], [legacy_report(self.m.queue[0][1])])
            self.assertEqual(self.m.queue[0][1]["schema"], 2)
            self.assertEqual(client.pull(self.pc, ctx, config), 1)
            for _ in range(100):
                if self.m.sent:
                    break
                time.sleep(0.02)
            self.assertEqual(self.m.sent, 1)
            self.assertEqual(self.m.queue, [])
            self.assertEqual(client.summarize(self.pc)["samples"], 1)
            contents = next((self.pc / "relatorios").glob("*.json")).read_text()
            self.assertEqual(json.loads(contents)["schema"], 2)
            for private in (GAME, "NOT FOR TRANSFER", "PRIVATE", "/home/steam", "private options", self.m.proof):
                self.assertNotIn(private, contents)
            # Check all three earlier projections before the .13 collector acknowledges.
            self.m.version = "0.6.0-deck.13"
            self.stamp.write_text("new window")
            self.m.stamp = None
            extra = dict(DETAILS, cadence=CADENCE, late_pairs=4, late_waits=1, ontime_pairs=23, ontime_waits=0,
                         late_submit_p95_ms=1.2, ontime_submit_p95_ms=0.2, short_frames=26,
                         medium_frames=0, direct_rgba_frames=0, repeated_frames=0, queue_end_samples=0)
            with patch.object(monitor, "MAX_SAMPLES", 1), patch.dict(STATUS, extra):
                self.sample()
            item = self.m.queue[0][1]
            self.assertEqual(item["schema"], 4)
            self.assertEqual(client.exchange(ctx, address, "pull3")["items"], [legacy_report(item, 3)])
            self.assertEqual(client.exchange(ctx, address, "pull2")["items"], [legacy_report(item, 2)])
            self.assertEqual(client.exchange(ctx, address, "pull")["items"], [legacy_report(item)])
            self.assertEqual(client.pull(self.pc, ctx, config), 1)
            version = client.summarize(self.pc)["versions"][self.m.version]
            self.assertEqual(version["diagnostics"]["sequence"]["late_wait_pct"], 25)
            self.m.version = "0.6.0-deck.17"
            self.m.stamp = None
            extra.update(real_cap=30, dxvk_queue=3, vkd3d_queue=1, pacing=dict.fromkeys(_PACING, 0))
            with patch.object(monitor, "MAX_SAMPLES", 1), patch.dict(STATUS, extra):
                self.sample()
            item = self.m.queue[-1][1]
            self.assertEqual(item["schema"], 5)
            self.assertEqual(client.exchange(ctx, address, "pull4")["items"], [legacy_report(item, 4)])
            self.assertEqual(client.pull(self.pc, ctx, config), 1)
            self.assertEqual(client.summarize(self.pc)["versions"][self.m.version]["profiles"][0]["real_cap"], 30)
            self.m.close(True)


if __name__ == "__main__":
    unittest.main()
