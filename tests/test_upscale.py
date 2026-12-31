# SPDX-License-Identifier: Apache-2.0
import asyncio
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "py_modules"))
from zerofg_vk.upscale import AutoUpscale, MenuWatch, _MenuSignal  # noqa: E402

FILTER = "GAMESCOPE_NEW_SCALING_FILTER"
LEGACY = "GAMESCOPE_SCALING_FILTER"
FOCUS = "GAMESCOPE_FOCUSED_APP_GFX"
INPUT = "GAMESCOPE_FOCUSED_APP"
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
            self.assertEqual(self.poll(deck_pressure="gpu"), "upscaleBusy")
            self.assertEqual(self.values[FILTER], 0)
            self.assertEqual(self.poll(), "upscaleBusy")
            self.assertEqual(self.poll(), "upscaleSelected")

    def test_preserve_fsr_through_isolated_queue_and_image_loss(self):
        with mock.patch("zerofg_vk.upscale.time.monotonic", side_effect=[1, 3, 3.1, 5, 7, 9, 23, 24]):
            self.poll()
            self.assertEqual(self.poll(deck_pressure="queue"), "upscaleSelected")
            self.assertEqual(self.poll(deck_pressure="queue"), "upscaleSelected")
            self.assertEqual(self.poll(), "upscaleSelected")
            self.assertEqual(self.poll(deck_pressure="image"), "upscaleSelected")
            self.assertEqual(len(self.writes), 1)
            self.assertEqual(self.poll(deck_pressure="queue"), "upscaleBusy")
            self.assertEqual(self.values[FILTER], 0)
            self.assertEqual(self.poll(), "upscaleBusy")
            self.assertEqual(self.poll(), "upscaleSelected")

    def test_preexisting_pressure_and_driver_stall(self):
        self.assertEqual(self.poll(deck_pressure="queue"), "upscaleBusy")
        self.assertFalse(self.writes)
        self.scale.poll(None, {})
        self.poll()
        self.assertEqual(self.poll(deck_pressure="display"), "upscaleBusy")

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

    def test_menu_does_not_claim_or_restore_fsr(self):
        self.values[INPUT] = 769
        self.poll()
        self.assertFalse(self.writes)
        self.values[INPUT] = 570
        self.poll()
        for gfx in (570, 769):
            self.values.update({INPUT: 769, FOCUS: gfx})
            self.poll(state="native")
        self.assertEqual(self.writes, [(":0", FILTER, 2)])
        self.assertTrue(self.scale.close())
        self.assertEqual(self.writes[-1], (":0", FILTER, 0))

    def test_menu_without_fsr_uses_one_probe_and_only_the_internal_panel(self):
        self.scale.poll(None, GAME, True)
        self.assertEqual(self.scale.panel, (":0", self.values))
        self.assertEqual(len(self.reads), 1)
        for atom, value in [(HZ, 90), (EXTERNAL, 1), (EXTERNAL, "unknown")]:
            with mock.patch.dict(self.values, {atom: value}):
                self.scale.poll(None, GAME, True)
                self.assertIsNone(self.scale.panel)
        self.assertFalse(self.writes)


class MenuTest(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.cache = Path(temporary.name)
        self.path = self.cache / "menu-570.conf"

    def test_twenty_cycles_debounce_and_lease(self):
        signal = _MenuSignal(self.cache, "570")
        for cycle in range(20):
            start = (cycle + 1) * 3_000_000_000
            gfx = 769 if cycle % 2 else 570
            signal.advance(f"{FOCUS}(CARDINAL) = {gfx}", start)
            signal.advance(f"{INPUT}(CARDINAL) = 769", start)
            signal.advance(None, start + 249_999_999)
            self.assertFalse(self.path.exists())
            signal.advance(None, start + 250_000_000)
            expected = f"menu_until_ns={start + 1_750_000_000}\n".encode()
            self.assertEqual(self.path.read_bytes(), expected)
            signal.advance(None, start + 849_999_999)
            self.assertEqual(self.path.read_bytes(), expected)
            signal.advance(None, start + 850_000_000)
            self.assertEqual(self.path.read_bytes(), f"menu_until_ns={start + 2_350_000_000}\n".encode())
            signal.advance(f"{INPUT}(CARDINAL) = 570", start + 900_000_000)
            self.assertFalse(list(self.cache.iterdir()))

    def test_unknown_focus_or_short_overlay_does_not_suspend(self):
        signal = _MenuSignal(self.cache, "570")
        signal.advance(f"{INPUT}(CARDINAL) = 769", 0)
        signal.advance(None, 1_000_000_000)
        self.assertFalse(self.path.exists())
        invalid = [f"{INPUT}: not found.", f"{FOCUS}(CARDINAL) = 0", f"{INPUT}(CARDINAL) = 769, 570",
                   f"{FOCUS}(CARDINAL) = 730", f"{INPUT}(INTEGER) = 769", "unknown"]
        for index, line in enumerate(invalid):
            start = 2_000_000_000 * (1 + index)
            signal.advance(f"{FOCUS}(CARDINAL) = 570", start)
            signal.advance(f"{INPUT}(CARDINAL) = 769", start)
            signal.advance(line, start + 100_000_000)
            signal.advance(None, start + 1_000_000_000)
            self.assertFalse(self.path.exists())

        signal.advance(f"{FOCUS}(CARDINAL) = 570", 20_000_000_000)
        signal.advance(f"{INPUT}(CARDINAL) = 769", 20_000_000_000)
        signal.advance(None, 20_250_000_000)
        self.assertTrue(self.path.exists())
        signal.advance(f"{INPUT}: not found.", 20_300_000_000)
        self.assertFalse(self.path.exists())

    def test_missing_xprop_or_invalid_game(self):
        async def scenario():
            menu = MenuWatch(self.cache)
            panel = (":0", {FOCUS: 570, INPUT: 769})
            with mock.patch("asyncio.create_subprocess_exec", side_effect=FileNotFoundError) as launch:
                await menu.update("../570", panel)
                self.assertIsNone(menu.task)
                self.path.write_bytes(b"menu_until_ns=99999999999\n")
                await menu.update("570", panel)
                await menu.task
                self.assertFalse(self.path.exists())
                await menu.update("570", panel)
                launch.assert_awaited_once()
                await menu.close()

        asyncio.run(scenario())

    def test_one_spy_removed_on_exit_and_eof(self):
        async def scenario():
            menu = MenuWatch(self.cache)
            panel = (":1", {FOCUS: 570, INPUT: 769})
            for eof in (False, True):
                stream = asyncio.StreamReader()
                child = types.SimpleNamespace(stdout=stream, returncode=None, terminate=mock.Mock(),
                                              wait=mock.AsyncMock(return_value=0))
                with mock.patch("asyncio.create_subprocess_exec", return_value=child) as launch:
                    await menu.update("570", panel)
                    stream.feed_data(f"{FOCUS}(CARDINAL) = 570\n{INPUT}(CARDINAL) = 769\n".encode())
                    for _ in range(100):
                        await menu.update("570", panel)
                        if self.path.exists():
                            break
                        await asyncio.sleep(0.01)
                    self.assertTrue(self.path.exists())
                    launch.assert_awaited_once()
                    self.assertEqual(launch.call_args.args, ("/usr/bin/xprop", "-display", ":1", "-root",
                                                             "-spy", FOCUS, INPUT))
                    if eof:
                        stream.feed_eof()
                        await asyncio.wait_for(menu.task, 1)
                        self.assertFalse(self.path.exists())
                        await menu.update("570", panel)
                        launch.assert_awaited_once()  # retry cooldown
                    await menu.update(None, None)
                    child.terminate.assert_called_once()
                    child.wait.assert_awaited_once()
                    self.assertFalse(self.path.exists())
            await menu.close()

        asyncio.run(scenario())
