# SPDX-License-Identifier: Apache-2.0
"""python3 -m unittest discover tests"""

import asyncio
import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
import types
import unittest
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / "py_modules")]

from zerofg_vk import DEFAULTS, Files, PowerLog, Settings, read_watts, running  # noqa: E402
from zerofg_vk.refresh import clean_environment, describe_atoms, detect_refresh, parse_refresh  # noqa: E402
from zerofg_vk.settings import render  # noqa: E402


class Case(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name) / "home"
        self.home.mkdir()
        # A Deck package must work without the upstream ARM binary.
        self.plugin = Path(temporary.name) / "plugin"
        (self.plugin / "bin/x86_64").mkdir(parents=True)
        (self.plugin / "bin/x86_64/libVkLayer_ZEROFG.so").write_bytes(b"x86_64")
        shutil.copy(ROOT / "layer/VkLayer_ZEROFG.json.in", self.plugin / "bin")
        shutil.copy(ROOT / "bin/zerofg-launch", self.plugin / "bin")
        self.files = Files(self.home, self.plugin)
        self.settings = Settings(self.home / "settings.json")


class SettingsTest(Case):
    def test_a_profile_starts_as_the_common_settings_and_goes_its_own_way(self):
        self.settings.set(None, "multiplier", 3)
        self.settings.set_profile("570", "A game", True)
        self.settings.set("570", "fps_cap", 40)
        self.settings.set("730", "enabled", True)  # no profile: everybody's settings
        again = Settings(self.settings.path)
        self.assertEqual(again.for_game("570"), {"name": "A game", **DEFAULTS, "multiplier": 3, "fps_cap": 40})
        self.assertTrue(again.for_game("730")["enabled"])
        again.set_profile("570", "", False)
        self.assertEqual(again.for_game("570")["fps_cap"], 0)

    def test_wrong_values_are_refused(self):
        for key, value in [("multiplier", 5), ("multiplier", True), ("enabled", 1), ("deck_60", "1"),
                           ("predict_30", 1), ("fps_cap", "40"), ("nothing", 1)]:
            with self.assertRaises(ValueError, msg=f"{key}={value!r}"):
                self.settings.set(None, key, value)
        for appid in ("../x", "", "0", "12345678901"):
            with self.assertRaises(ValueError):
                self.settings.set_profile(appid, "", True)

    def test_a_damaged_file_gives_the_defaults(self):
        for text in ("", "[]", '{"default": {"multiplier": 99, "auto": true}, "games": {"x": {}, "5": 1}}'):
            self.settings.path.write_text(text)
            loaded = Settings(self.settings.path)
            self.assertEqual((loaded.default, loaded.games), (DEFAULTS, {}))

    def test_settings_from_before_the_automatic_mode_stay_manual(self):
        self.settings.path.write_text('{"default": {"enabled": true, "multiplier": 3}, "games": {"5": {"fps_cap": 40}}}')
        loaded = Settings(self.settings.path)
        self.assertEqual((loaded.default["auto"], loaded.for_game("5")["auto"]), (False, False))
        self.assertTrue(DEFAULTS["auto"])
        self.assertFalse(loaded.default["deck_60"] or loaded.for_game("5")["deck_60"])

    def test_deck_mode_is_live_and_preserves_explicit_legacy_choices(self):
        self.assertTrue(DEFAULTS["deck_60"])
        self.assertFalse(DEFAULTS["enabled"])
        self.settings.path.write_text(json.dumps({
            "default": {"auto": True, "saver": False},
            "games": {"1": {"auto": False, "fps_cap": 40}, "2": {"auto": True, "saver": True}},
        }))
        settings = Settings(self.settings.path)
        self.assertTrue(settings.default["deck_60"])
        self.assertFalse(settings.for_game("1")["deck_60"] or settings.for_game("2")["deck_60"])
        settings.set("1", "deck_60", True)
        self.files.write_settings(settings)
        path = self.files.config / "games/1.conf"
        self.assertIn("deck_60=1\n", path.read_text())
        settings.set("1", "deck_60", False)
        self.files.write_settings(settings)
        self.assertIn("deck_60=0\n", path.read_text())
        self.assertEqual(Settings(self.settings.path).for_game("1")["fps_cap"], 40)

    def test_prediction_setting_round_trips_per_game(self):
        self.assertTrue(DEFAULTS["predict_30"])
        self.settings.set_profile("570", "Game", True)
        self.settings.set("570", "predict_30", False)
        saved = Settings(self.settings.path)
        self.assertTrue(saved.default["predict_30"])
        self.assertFalse(saved.for_game("570")["predict_30"])
        self.files.write_settings(saved)
        game = self.files.config / "games/570.conf"
        self.assertIn("predict_30=0\n", game.read_text())
        saved.set("570", "predict_30", True)
        self.files.write_settings(saved)
        self.assertIn("predict_30=1\n", game.read_text())

    def test_deck_real_cap_requires_an_existing_game_profile(self):
        self.settings.set_profile("570", "Game", True)
        before = self.settings.path.read_bytes()
        for appid in (None, "", "730", "0"):
            for cap in (0, 30, 40):
                with self.subTest(appid=appid, cap=cap), self.assertRaises(ValueError):
                    self.settings.set(appid, "deck_real_cap", cap)
        self.assertEqual(self.settings.path.read_bytes(), before)
        self.assertEqual(self.settings.default["deck_real_cap"], 0)
        self.assertEqual(self.settings.for_game("730")["deck_real_cap"], 0)
        self.assertNotIn("730", self.settings.games)

    def test_deck_real_cap_is_strictly_an_integer_choice(self):
        self.settings.set_profile("570", "Game", True)
        self.settings.set("570", "deck_real_cap", 30)
        before = self.settings.path.read_bytes()
        for value in (False, True, None, "40", 0.0, 30.0, 40.1, -1, 1, 35, 60, [], {}):
            with self.subTest(value=value), self.assertRaises(ValueError):
                self.settings.set("570", "deck_real_cap", value)
        self.assertEqual(self.settings.path.read_bytes(), before)
        self.assertEqual(self.settings.for_game("570")["deck_real_cap"], 30)

    def test_deck_real_cap_syncs_only_the_selected_profile_and_clears_on_removal(self):
        self.settings.set(None, "fps_cap", 55)
        self.settings.set_profile("570", "", True)
        self.settings.set_profile("730", "Other", True)
        self.settings.set("570", "fps_cap", 48)
        self.assertEqual(self.settings.for_game("570")["deck_real_cap"], 0)
        game = self.files.config / "games/570.conf"
        for cap in (30, 0, 40):
            self.settings.set("570", "deck_real_cap", cap)
            saved = Settings(self.settings.path)
            data = json.loads(saved.path.read_text(encoding="utf-8"))
            self.assertNotIn("deck_real_cap", data["default"])
            self.assertEqual(data["games"]["570"]["deck_real_cap"], cap)
            self.assertEqual(saved.for_game("570")["deck_real_cap"], cap)
            self.assertEqual(saved.for_game("730")["deck_real_cap"], 0)
            self.assertEqual(saved.for_game("570")["fps_cap"], 48)
            self.assertEqual(saved.default["fps_cap"], 55)
            self.files.write_settings(saved)
            self.assertIn(f"deck_real_cap={cap}\n", game.read_text())
            self.assertIn("fps_cap=48\n", game.read_text())
            self.assertIn("deck_real_cap=0\n", (self.files.config / "games/730.conf").read_text())
            self.assertNotIn("deck_real_cap", (self.files.config / "default.conf").read_text())
        self.settings.set_profile("570", "", False)
        self.files.write_settings(self.settings)
        self.assertNotIn("deck_real_cap", game.read_text())
        self.assertIn("fps_cap=55\n", game.read_text())
        self.settings.set_profile("570", "Back", True)
        self.assertEqual(Settings(self.settings.path).for_game("570")["deck_real_cap"], 0)

    def test_old_or_invalid_deck_real_caps_never_leak_into_other_games(self):
        self.settings.path.write_text(json.dumps({
            "default": {"deck_real_cap": 40, "fps_cap": 30, "auto": True},
            "games": {"1": {"fps_cap": 40}, "2": {"deck_real_cap": "30"},
                      "3": {"deck_real_cap": 30.0}, "4": {"deck_real_cap": 50},
                      "5": {"deck_real_cap": 30}},
        }))
        settings = Settings(self.settings.path)
        settings.set_profile("6", "New", True)
        self.assertEqual(settings.default["deck_real_cap"], 0)
        for appid in ("1", "2", "3", "4", "6"):
            self.assertEqual(settings.for_game(appid)["deck_real_cap"], 0)
        self.assertEqual(settings.for_game("5")["deck_real_cap"], 30)
        self.assertEqual(settings.for_game("1")["fps_cap"], 40)
        self.assertNotIn("deck_real_cap", json.loads(settings.path.read_text())["default"])
        games = self.files.config / "games"
        games.mkdir(parents=True)
        (games / "7.conf").write_text("deck_real_cap=40\n")
        self.files.write_settings(settings)
        self.assertNotIn("deck_real_cap", (games / "7.conf").read_text())
        self.assertIn("deck_real_cap=0\n", (games / "2.conf").read_text())
        self.assertIn("deck_real_cap=30\n", (games / "5.conf").read_text())

    def test_render_leaves_an_automatic_refresh_out(self):
        self.assertNotIn("refresh_hz", render(DEFAULTS))
        self.assertIn("refresh_hz=120\n", render({**DEFAULTS, "refresh_hz": 120}))


class FilesTest(Case):
    def test_install_is_complete_and_repeatable(self):
        self.assertFalse(self.files.installed())
        self.assertEqual(len(self.files.install()), 3)
        self.assertTrue(self.files.installed())
        self.assertEqual(self.files.install(), [])
        manifests = [json.loads(path.read_text()) for path in sorted(self.files.manifests.iterdir())]
        self.assertEqual([m["layer"]["name"] for m in manifests], ["VK_LAYER_ZEROFG_frame_generation_x86_64"])
        for manifest in manifests:
            self.assertTrue(Path(manifest["layer"]["library_path"]).is_file())
        if os.name == "posix":
            self.assertTrue(os.access(self.files.wrapper, os.X_OK))

    def test_no_install_on_arm(self):
        with mock.patch("platform.machine", return_value="aarch64"), self.assertRaises(OSError):
            self.files.install()
        self.assertFalse(self.files.installed())

    def test_upgrade_retires_only_the_original_arm_manifest(self):
        old = self.files.manifest("aarch64")
        old.parent.mkdir(parents=True)
        template = (self.files.source / "VkLayer_ZEROFG.json.in").read_text()
        library = self.files.data / "lib/aarch64/libVkLayer_ZEROFG.so"
        original = template.replace("@LIBRARY@", json.dumps(str(library))[1:-1]).replace("@SUFFIX@", "")
        old.write_bytes(original.encode())
        self.files.install()
        self.assertFalse(old.exists())
        old.write_bytes(b"custom settings")
        self.files.install()
        self.assertEqual(old.read_bytes(), b"custom settings")

    def test_uninstall_leaves_other_layers(self):
        self.files.install()
        self.files.write_settings(self.settings)
        self.files.write_runtime(60)
        other = self.files.manifests / "other.json"
        other.write_text("{}")
        # Games may have the wrapper in their launch options: without it they would not start.
        self.files.armada_runs_wrapper = lambda: False
        self.files.uninstall()
        left = {path for path in self.home.rglob("*") if path.is_file()}
        self.assertEqual(left, {other, self.files.wrapper})
        self.files.armada_runs_wrapper = lambda: True
        self.files.uninstall()
        left = [path for path in self.home.rglob("*") if path.is_file()]
        self.assertEqual(left, [other])

    def test_diagnostics_are_complete_and_do_not_name_the_home(self):
        self.files.install()
        self.settings.set("570", "multiplier", 3)
        self.files.cache.mkdir(parents=True)
        self.files.log.write_text(f"a line about {self.home}/file\n")
        (self.files.cache / "status-570.json").write_text('{"state":"active"}\n')
        text = self.files.write_diagnostics("1.2.3", self.settings, 60.0).read_text()
        for part in ("Decky-ZeroFG-VK 1.2.3", '"multiplier": 3', 'last status, 570: {"state":"active"}', "a line about ~/file"):
            self.assertIn(part, text)
        self.assertNotIn(str(self.home), text)

    def test_every_known_game_gets_the_settings_it_should(self):
        self.settings.set_profile("570", "", True)
        games = self.files.config / "games"
        games.mkdir(parents=True)
        (games / "730.conf").write_text("made by the wrapper")
        self.settings.set("570", "multiplier", 4)
        self.settings.set(None, "enabled", True)
        self.files.write_settings(self.settings)
        self.assertIn("multiplier=4\n", (games / "570.conf").read_text())
        self.assertIn("enabled=1\nauto=1\nsaver=0\nmultiplier=2\n", (games / "730.conf").read_text())

    def test_status_gets_old(self):
        self.files.cache.mkdir(parents=True)
        path = self.files.cache / "status-570.json"
        path.write_text('{"state": "active"}')
        written = path.stat().st_mtime
        self.assertTrue(self.files.status("570", written + 1)["fresh"])
        self.assertFalse(self.files.status("570", written + 30)["fresh"])
        self.assertIsNone(self.files.status("1"))
        self.assertTrue(self.files.games_running(written + 1))
        self.assertFalse(self.files.games_running(written + 100))


class RefreshTest(unittest.TestCase):
    def test_parse(self):
        def atoms(refresh, limit=""):
            text = f"GAMESCOPE_DISPLAY_REFRESH_RATE_FEEDBACK(CARDINAL) = {refresh}\n"
            return text + (f"GAMESCOPE_FPS_LIMIT(CARDINAL) = {limit}\n" if limit != "" else "GAMESCOPE_FPS_LIMIT:  not found.\n")

        self.assertEqual(parse_refresh(atoms(120)), 120)
        self.assertEqual(parse_refresh(atoms(59940, 0)), 59.94)
        self.assertEqual(parse_refresh(atoms(120, 60)), 120)  # Steam's limit
        self.assertEqual(parse_refresh(atoms(60, 60)), 60)
        self.assertEqual(parse_refresh("GAMESCOPE_DISPLAY_REFRESH_RATE_FEEDBACK:  not found.\n"), 0)

    def test_the_second_display_is_tried(self):
        def run(command, **_):
            if ":0" in command:
                raise subprocess.TimeoutExpired(command, 3)
            return types.SimpleNamespace(stdout="GAMESCOPE_DISPLAY_REFRESH_RATE_FEEDBACK(CARDINAL) = 60\n")

        self.assertEqual(detect_refresh(run), 60)
        self.assertEqual(describe_atoms(run), ":1 GAMESCOPE_DISPLAY_REFRESH_RATE_FEEDBACK(CARDINAL) = 60")

    def test_deckys_libraries_are_not_passed_on(self):
        self.assertEqual(clean_environment({"LD_LIBRARY_PATH": "/tmp/_MEI", "A": "1"}), {"A": "1"})
        self.assertEqual(clean_environment({"LD_LIBRARY_PATH": "/tmp/_MEI", "LD_LIBRARY_PATH_ORIG": "/x"}), {"LD_LIBRARY_PATH": "/x"})


@unittest.skipUnless(os.name == "posix", "the wrapper is a Linux script")
class WrapperTest(Case):
    def launch(self, **env):
        """Runs `env` through the wrapper and gives the variables it added."""
        base = {"HOME": str(self.home), "PATH": os.environ["PATH"], **env}
        self.files.install()
        done = subprocess.run([str(self.files.wrapper), "env"], env=base, cwd=self.home, capture_output=True, text=True, check=True)
        self.assertEqual(done.stderr, "")
        after = dict(line.split("=", 1) for line in done.stdout.splitlines())
        for key in ("DXVK_CONFIG", "DXVK_CONFIG_FILE", "VKD3D_SWAPCHAIN_LATENCY_FRAMES"):
            if key in base:
                self.assertEqual(after.get(key), base[key])
        return {key: value for key, value in after.items() if key not in base and key not in ("_", "PWD", "SHLVL")}

    def test_nothing_changes_while_it_is_off_or_not_set_up(self):
        self.assertEqual(self.launch(SteamAppId="570"), {})
        self.files.write_settings(self.settings)
        self.assertEqual(self.launch(SteamAppId="570"), {})
        self.settings.set(None, "enabled", True)
        self.files.write_settings(self.settings)
        self.assertEqual(self.launch(), {})

    def test_an_enabled_game(self):
        self.settings.set(None, "enabled", True)
        self.files.write_settings(self.settings)
        added = self.launch(STEAM_COMPAT_APP_ID="570")
        self.assertEqual(added["ZEROFG_VK"], "1")
        self.assertEqual(added["ENABLE_GAMESCOPE_WSI"], "0")
        self.assertEqual(added["DXVK_HDR"], "0")
        self.assertNotIn("DXVK_CONFIG", added)
        self.assertNotIn("VKD3D_SWAPCHAIN_LATENCY_FRAMES", added)
        self.assertEqual(Path(added["ZEROFG_CONFIG"]).read_text(), render(self.settings.default))
        self.assertTrue(added["ZEROFG_STATUS"].endswith("/status-570.json"))
        self.assertAlmostEqual(int(added["ZEROFG_STARTED"]), time.time(), delta=5)
        self.assertRegex(self.files.read_log(), r"^\[zerofg-launch\] \d{4}-\S+ \S+ game 570: enabled=1 auto=1 saver=0 multiplier=2 ")
        # A profile made while the game runs reaches the file it reads.
        self.settings.set_profile("570", "", True)
        self.settings.set("570", "multiplier", 3)
        self.files.write_settings(self.settings)
        self.assertIn("multiplier=3\n", Path(added["ZEROFG_CONFIG"]).read_text())

    def test_the_profile_decides(self):
        self.settings.set_profile("570", "", True)
        for key in ("enabled", "gamescope_wsi", "hdr"):
            self.settings.set("570", key, True)
        self.files.write_settings(self.settings)
        self.assertEqual(self.launch(SteamAppId="730"), {})
        added = self.launch(SteamAppId="570")
        self.assertIn("ZEROFG_VK", added)
        self.assertNotIn("ENABLE_GAMESCOPE_WSI", added)
        self.assertNotIn("DXVK_HDR", added)

    def test_dxvk_frame_latency_is_opt_in_per_game_and_respects_user_config(self):
        self.settings.set(None, "enabled", True)
        self.settings.set_profile("570", "test", True)
        self.settings.set("570", "dxvk_low_latency", True)
        self.files.write_settings(self.settings)
        self.assertEqual(self.launch(SteamAppId="570")["DXVK_CONFIG"], "dxgi.maxFrameLatency = 1; d3d9.maxFrameLatency = 1")
        self.assertEqual(self.launch(SteamAppId="570")["ZEROFG_DXVK_QUEUE"], "requested")
        self.assertEqual(self.launch(SteamAppId="570", DXVK_CONFIG="")["ZEROFG_DXVK_QUEUE"], "preserved")
        self.assertNotIn("DXVK_CONFIG", self.launch(SteamAppId="730"))
        self.assertNotIn("DXVK_CONFIG", self.launch(SteamAppId="570", DXVK_CONFIG_FILE="/tmp/game.conf"))
        self.assertNotIn("DXVK_CONFIG", self.launch(SteamAppId="570", DXVK_CONFIG="dxgi.maxFrameLatency = 2"))
        self.assertNotIn("DXVK_CONFIG", self.launch(SteamAppId="570", DISABLE_ZEROFG_VK="1"))
        self.settings.set("570", "deck_60", False)
        self.files.write_settings(self.settings)
        self.assertNotIn("DXVK_CONFIG", self.launch(SteamAppId="570"))
        self.settings.set("570", "deck_60", True)
        self.files.write_settings(self.settings)
        (self.home / "dxvk.conf").write_text("dxgi.maxFrameLatency = 2")
        self.assertNotIn("DXVK_CONFIG", self.launch(SteamAppId="570"))

    def test_vkd3d_short_queue_is_per_game_and_never_overrides_the_environment(self):
        key = "VKD3D_SWAPCHAIN_LATENCY_FRAMES"
        self.settings.set(None, "enabled", True)
        self.settings.set_profile("570", "test", True)
        self.settings.set("570", "vkd3d_low_latency", True)
        self.files.write_settings(self.settings)
        active = self.launch(SteamAppId="570")
        self.assertEqual(active[key], "1")
        self.assertEqual(active["ZEROFG_VKD3D_QUEUE"], "requested")
        self.assertEqual(active["ZEROFG_DXVK_QUEUE"], "off")
        self.assertEqual(self.launch(SteamAppId="570", **{key: "2"})["ZEROFG_VKD3D_QUEUE"], "preserved")
        self.assertNotIn("DXVK_CONFIG", active)
        self.assertNotIn(key, self.launch(SteamAppId="730"))
        for override in ("", "2", "3"):
            self.assertNotIn(key, self.launch(SteamAppId="570", **{key: override}))
        self.assertNotIn(key, self.launch(SteamAppId="570", DISABLE_ZEROFG_VK="1"))
        self.settings.set("570", "dxvk_low_latency", True)
        self.files.write_settings(self.settings)
        self.assertEqual(self.launch(SteamAppId="570", DXVK_CONFIG="dxgi.maxFrameLatency = 2")[key], "1")
        self.assertIn("DXVK_CONFIG", self.launch(SteamAppId="570", **{key: "2"}))
        self.settings.set("570", "deck_60", False)
        self.files.write_settings(self.settings)
        self.assertNotIn(key, self.launch(SteamAppId="570"))
        self.settings.set("570", "deck_60", True)
        self.settings.set("570", "enabled", False)
        self.files.write_settings(self.settings)
        self.assertNotIn(key, self.launch(SteamAppId="570"))

    def test_a_shortcut_is_known_by_its_own_id(self):
        self.settings.set(None, "enabled", True)
        self.files.write_settings(self.settings)
        shortcut = 0xF1234567
        added = self.launch(STEAM_COMPAT_APP_ID="0", SteamGameId=str(shortcut << 32 | 0x02000000))
        self.assertTrue(added["ZEROFG_CONFIG"].endswith(f"/{shortcut}.conf"))

    def test_arguments_and_exit_code_pass_through(self):
        self.files.install()
        command = [str(self.files.wrapper), "sh", "-c", 'printf "%s|" "$@"; exit 7', "sh", "a b", "", "*"]
        done = subprocess.run(command, env={"HOME": str(self.home), "PATH": os.environ["PATH"]}, capture_output=True, text=True)
        self.assertEqual((done.stdout, done.returncode), ("a b||*|", 7))


class LaunchOptionsPluginTest(Case):
    def test_whether_it_is_installed(self):
        files = Files(self.home, self.plugin)
        self.assertFalse(files.launch_options_plugin())
        launcher = self.home / "homebrew/plugins/decky-launch-options/run.py"
        # The script on the Deck always contains a Unix-style absolute path.
        if os.name == "nt":
            # A drive-less /path resolves on the current volume. TEMP may be
            # on a different volume from the project in a Windows build.
            self.addCleanup(os.chdir, Path.cwd())
            os.chdir(self.home)
        linux_path = launcher.as_posix().removeprefix(launcher.drive)
        script = self.home / ".dlo/run"
        script.parent.mkdir()
        script.write_text(
            f'#!/bin/bash\nif command -v python &> /dev/null && [ -f "{linux_path}" ]; then\n    exec python "{linux_path}" "$@"\nelse\n    exec "$@"\nfi\n'
        )
        self.assertFalse(files.launch_options_plugin())
        launcher.parent.mkdir(parents=True)
        launcher.write_text("")
        self.assertTrue(files.launch_options_plugin())
        # What it leaves when it is removed.
        script.write_text('#!/bin/bash\nexec "$@"\n')
        self.assertFalse(files.launch_options_plugin())


class RunningTest(Case):
    def setUp(self):
        super().setUp()
        self.proc = self.home.parent / "proc"
        self.proc.mkdir()

    def process(self, pid, appid="570", started=1000, libraries=(), bits=2):
        folder = self.proc / str(pid)
        folder.mkdir()
        environment = {"HOME": "/home/deck"}
        if appid:
            environment |= {"ZEROFG_STATUS": f"/home/deck/.cache/decky-zerofg-vk/status-{appid}.json", "ZEROFG_STARTED": str(started)}
        (folder / "environ").write_bytes(b"".join(f"{key}={value}\0".encode() for key, value in environment.items()))
        maps = ["55d0c000-55d0d000 r--p 00000000 00:00 0", "7ffc0000-7ffc1000 rw-p 00000000 00:00 0      [stack]"]
        for library in libraries:
            maps.append(f"7f000000-7f001000 r-xp 00000000 08:01 1234      {library}")
            file = folder / "root" / library.lstrip("/")
            file.parent.mkdir(parents=True, exist_ok=True)
            file.write_bytes(b"\x7fELF" + bytes([bits]))
        (folder / "maps").write_text("\n".join(maps) + "\n")

    def why(self, now=2000):
        return running.inspect("570", self.proc, now)

    def test_a_game_without_the_plugin(self):
        (self.proc / "self").mkdir()
        self.process(1, appid=None, libraries=["/usr/lib/libvulkan.so.1"])
        self.process(2, appid="1570", libraries=["/usr/lib/libvulkan.so.1"])
        self.assertEqual(self.why(), running.NOT_STARTED)

    def test_a_game_that_starts_gets_time(self):
        self.process(1, started=1990)
        self.assertEqual(self.why(), running.WAITING)
        self.assertEqual(self.why(now=2100), running.NO_VULKAN)

    def test_the_reasons(self):
        layer, vulkan, opengl = "/home/deck/x y/libVkLayer_ZEROFG.so", "/usr/lib/libvulkan.so.1.4.303", "/usr/lib/libGL.so.1"
        for libraries, reason in (
            ([], running.NO_VULKAN),
            ([opengl], running.OPENGL),
            ([opengl, vulkan], running.NOT_LOADED),
            ([opengl, vulkan, layer], running.NO_PICTURE),
        ):
            with self.subTest(reason):
                self.process(1)
                self.process(2, libraries=libraries)
                self.assertEqual(self.why(), reason)
                for pid in ("1", "2"):
                    shutil.rmtree(self.proc / pid)

    def test_a_32_bit_game_with_a_64_bit_helper(self):
        self.process(1, libraries=["/usr/lib/libvulkan.so.1", "/x/libVkLayer_ZEROFG.so"])
        self.process(2, libraries=["/usr/lib/i386-linux-gnu/libvulkan.so.1"], bits=1)
        self.assertEqual(self.why(), running.BITS32)


class PowerTest(Case):
    def supply(self, name, **values):
        folder = self.home / "supplies" / name
        folder.mkdir(parents=True, exist_ok=True)
        for key, value in values.items():
            (folder / key).write_text(f"{value}\n")

    def watts(self):
        return read_watts(self.home / "supplies")

    def test_the_devices_battery_is_read(self):
        self.assertIsNone(self.watts())
        self.supply("AC", type="Mains", online=0)
        self.supply("a-controller", type="Battery", scope="Device", status="Discharging", power_now=1000000)
        self.assertIsNone(self.watts())
        self.supply("bat", type="Battery", status="Discharging", current_now=-1500000, voltage_now=8000000)
        self.assertAlmostEqual(self.watts(), 12)
        self.supply("bat", power_now=9500000)
        self.assertAlmostEqual(self.watts(), 9.5)
        self.supply("bat", status="Charging")
        self.assertIsNone(self.watts())

    def test_each_mode_has_its_mean(self):
        log = PowerLog()
        fast = {"state": "active", "multiplier": 2, "fps_cap": 59.8, "real_fps": 60, "shown_fps": 120}
        saver = {"state": "active", "multiplier": 4, "fps_cap": 29.9, "real_fps": 30, "shown_fps": 118}
        for second in range(0, 100, 2):
            log.add(second, "570", fast, 12.0)
        self.assertAlmostEqual(log.watts(99), 12)
        for second in range(100, 200, 2):
            # What the meter says right after the change still belongs to the mode before.
            log.add(second, "570", saver, 12.0 if second < 110 else 8.0)
        self.assertAlmostEqual(log.watts(199), 8)
        self.assertEqual(log.watts(300), 0)
        self.assertEqual(
            [line.split(" over ")[0] for line in log.report()], ["power, 570, 60 x2: 12.00 W", "power, 570, 30 x4: 8.00 W"]
        )
        self.assertTrue(log.report()[1].endswith("30 -> 118 fps"))
        log.add(200, "570", saver, None)
        self.assertEqual(log.watts(200), 0)


class PluginTest(Case):
    def plugin_class(self):
        import logging

        sys.modules["decky"] = types.SimpleNamespace(
            DECKY_USER_HOME=str(self.home),
            DECKY_PLUGIN_DIR=str(self.plugin),
            DECKY_PLUGIN_SETTINGS_DIR=str(self.home / "settings"),
            DECKY_PLUGIN_VERSION="0",
            logger=logging.getLogger("test"),
        )
        self.addCleanup(sys.modules.pop, "decky")
        self.addCleanup(sys.modules.pop, "main", None)
        from main import Plugin

        return Plugin

    def test_the_overlay_gets_the_consumption(self):
        plugin_class = self.plugin_class()
        import main

        status = {"state": "active", "multiplier": 2, "fps_cap": 45, "real_fps": 45, "shown_fps": 90}
        now = [1000.0]

        async def scenario():
            plugin = plugin_class()
            await plugin._main()
            runtime = plugin.files.cache / "runtime.conf"
            for overlay, expected in ((1, "refresh_hz=90.000\n"), (2, "refresh_hz=90.000\nwatts=9.5\n"), (0, "refresh_hz=90.000\n")):
                await plugin.set_setting(None, "overlay", overlay)
                write_status = plugin.files.cache / "status-570.json"
                write_status.parent.mkdir(parents=True, exist_ok=True)
                write_status.write_text(json.dumps(status))
                for _ in range(15):
                    now[0] += 2
                    await asyncio.sleep(0.02)
                self.assertEqual(runtime.read_text(), expected)
            with self.assertRaises(ValueError):
                await plugin.set_setting(None, "overlay", 3)
            await plugin._unload()

        with (
            mock.patch.object(main, "detect_refresh", lambda: 90.0),
            mock.patch.object(main, "read_watts", lambda: 9.5),
            mock.patch.object(main, "PLAYING_S", 0.005),
            mock.patch.object(main, "time", types.SimpleNamespace(monotonic=lambda: now[0])),
        ):
            asyncio.run(scenario())

    def test_the_calls_of_the_interface(self):
        plugin_class = self.plugin_class()

        async def scenario():
            plugin = plugin_class()
            await plugin._main()
            state = await plugin.get_state("570")
            self.assertTrue(state["installed"])
            self.assertFalse(state["own_profile"] or state["settings"]["enabled"])
            await plugin.set_profile("570", "A game", True)
            state = await plugin.set_setting("570", "enabled", True)
            self.assertTrue(state["own_profile"] and state["settings"]["enabled"])
            self.assertFalse(state["settings"]["auto_upscale"])
            state = await plugin.set_setting("570", "auto_upscale", True)
            self.assertTrue(state["settings"]["auto_upscale"])
            self.assertFalse((await plugin.get_state(None))["settings"]["auto_upscale"])
            self.assertNotIn("auto_upscale", render(state["settings"]))
            self.assertTrue(Settings(plugin.settings.path).for_game("570")["auto_upscale"])
            self.assertNotIn("name", state["settings"])
            self.assertFalse((await plugin.get_state(None))["settings"]["enabled"])
            json.dumps(state)
            self.assertIn(state["why"], ("", running.NOT_STARTED))
            self.assertEqual(state["watts"], 0)
            self.assertTrue((self.home / await plugin.export_diagnostics()).is_file())
            await plugin._unload()
            await plugin._uninstall()

        asyncio.run(scenario())


if __name__ == "__main__":
    unittest.main()
