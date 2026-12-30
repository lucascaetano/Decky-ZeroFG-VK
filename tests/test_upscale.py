# SPDX-License-Identifier: Apache-2.0
import subprocess
import sys
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "py_modules"))
from zerofg_vk.upscale import AutoUpscale  # noqa: E402

FILTER = "GAMESCOPE_NEW_SCALING_FILTER"
LEGACY = "GAMESCOPE_SCALING_FILTER"
FOCUS = "GAMESCOPE_FOCUSED_APP_GFX"
EXTERNAL = "GAMESCOPE_DISPLAY_IS_EXTERNAL"
HZ = "GAMESCOPE_DISPLAY_REFRESH_RATE_FEEDBACK"
GAME = dict(state="active", width=1152, height=720, deck_mode="predict")


class UpscaleTest(unittest.TestCase):
    def setUp(self):
        self.values = {HZ: 60000, FOCUS: 570, EXTERNAL: 0, FILTER: 0}
        self.reads, self.writes = [], []
        self.fail = False
        self.scale = AutoUpscale(self.run_prop)

    def run_prop(self, cmd, **kwargs):
        self.assertEqual(cmd[:2], ["/usr/bin/xprop", "-display"])
        display = cmd[2]
        if "-set" in cmd:
            atom, value = cmd[-2:]
            self.assertEqual(cmd[3:], ["-root", "-f", atom, "32c", "-set", atom, value])
            self.assertIn(atom, (FILTER, LEGACY))
            self.writes.append((display, atom, int(value)))
            if self.fail:
                raise subprocess.TimeoutExpired(cmd, 1)
            self.values[atom] = int(value)
            return types.SimpleNamespace(returncode=0)
        self.reads.append(cmd)
        text = "".join(f"{key}(CARDINAL) = {n}\n" for key, n in self.values.items() if key in cmd)
        return types.SimpleNamespace(stdout=text if display == ":0" else "", returncode=0)

    def poll(self, **status):
        return self.scale.poll("570", {**GAME, **status})[1]

    def test_reuses_refresh_probe_and_waits_for_confirmation(self):
        self.assertEqual(self.scale.poll(None, {}), (60, ""))
        self.assertNotIn(FILTER, self.reads[0])
        self.assertEqual(self.poll(), "upscaleSelected")
        self.assertEqual(self.poll(), "upscaleSelected")
        self.values["GAMESCOPE_FSR_FEEDBACK"] = 1
        self.assertEqual(self.poll(), "upscaleActive")
        self.assertEqual(len(self.reads), 4)
        self.assertEqual(self.writes, [(":0", FILTER, 2)])
        self.scale.poll(None, {})
        self.assertEqual(self.writes[-1], (":0", FILTER, 0))

    def test_never_writes_on_other_panels_or_unfocused_games(self):
        for atom, value in [(HZ, 90), (HZ, 40), (EXTERNAL, 1), (FOCUS, 1234), (EXTERNAL, "0, 1")]:
            with mock.patch.dict(self.values, {atom: value}):
                self.poll()
        self.values.pop(EXTERNAL)
        self.poll()
        self.assertFalse(self.writes)

    def test_both_axes_must_be_smaller_than_native(self):
        for w, h in [(1280, 800), (1280, 720), (1024, 800), (1920, 1080), (0, 720), ("1024", 640)]:
            self.assertEqual(self.poll(width=w, height=h), "upscaleNative")
        self.poll(state="unsupported")
        self.assertFalse(self.writes)
        self.poll(state="native", deck_mode="native")
        self.assertEqual(self.values[FILTER], 2)
        self.poll(width=1280)
        self.assertEqual(self.values[FILTER], 0)

    def test_preserves_existing_steam_choices(self):
        with mock.patch.dict(self.values, {"GAMESCOPE_FSR_FEEDBACK": 1}):
            self.assertEqual(self.poll(), "upscaleActive")
        for value in [1, 2, 3, 4, 5, 999]:
            self.values[FILTER] = value
            self.poll()
        self.scale.close()
        self.assertFalse(self.writes)

    def test_user_override_wins_until_the_option_is_reenabled(self):
        self.poll()
        self.values[FILTER] = 0
        self.assertEqual(self.poll(), "upscaleManual")
        self.assertEqual(self.poll(), "upscaleManual")
        self.assertEqual(len(self.writes), 1)
        self.scale.poll(None, {})
        self.poll()
        self.values[FILTER] = 3
        self.assertTrue(self.scale.close())
        self.assertEqual(self.values[FILTER], 3)
        self.assertEqual(len(self.writes), 2)

    def test_busy_cooldown_restores_and_retries(self):
        with mock.patch("zerofg_vk.upscale.time.monotonic", side_effect=[1, 2, 16, 17]):
            self.poll()
            self.assertEqual(self.poll(deck_pressure="queue"), "upscaleBusy")
            self.assertEqual(self.values[FILTER], 0)
            self.assertEqual(self.poll(), "upscaleBusy")
            self.assertEqual(self.poll(), "upscaleSelected")

    def test_legacy_filter_and_close(self):
        self.values.pop(FILTER)
        self.values[LEGACY] = 0
        self.values["GAMESCOPE_FOCUSED_APP"] = self.values.pop(FOCUS)
        self.poll()
        self.assertTrue(self.scale.close())
        self.poll()
        self.assertEqual(self.writes, [(":0", LEGACY, 3), (":0", LEGACY, 0)])

    def test_no_supported_filter_and_failed_restore(self):
        self.values.pop(FILTER)
        self.assertEqual(self.poll(), "upscaleUnavailable")
        self.assertFalse(self.writes)
        self.values[FILTER] = 0
        self.fail = True
        self.assertEqual(self.poll(), "upscaleUnavailable")
        self.assertIsNone(self.scale.owned)
        self.fail = False
        self.poll()
        self.fail = True
        self.assertFalse(self.scale.close())
        self.fail = False
        self.assertTrue(self.scale.close())
        self.assertEqual(self.values[FILTER], 0)
