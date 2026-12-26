# SPDX-License-Identifier: Apache-2.0
"""python3 -m unittest discover tests"""

import asyncio
import json
import os
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT), str(ROOT / "py_modules")]

from zerofg_vk import DEFAULTS, Files, Settings  # noqa: E402
from zerofg_vk.refresh import clean_environment, describe_atoms, detect_refresh, parse_refresh  # noqa: E402
from zerofg_vk.settings import render  # noqa: E402


class Case(unittest.TestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.home = Path(temporary.name) / "home"
        self.home.mkdir()
        # A plugin folder with small stand-ins for the libraries.
        self.plugin = Path(temporary.name) / "plugin"
        for arch in ("aarch64", "x86_64"):
            (self.plugin / "bin" / arch).mkdir(parents=True)
            (self.plugin / "bin" / arch / "libVkLayer_ZEROFG.so").write_bytes(arch.encode())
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
        for key, value in [("multiplier", 5), ("multiplier", True), ("enabled", 1), ("fps_cap", "40"), ("nothing", 1)]:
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

    def test_render_leaves_an_automatic_refresh_out(self):
        self.assertNotIn("refresh_hz", render(DEFAULTS))
        self.assertIn("refresh_hz=120\n", render({**DEFAULTS, "refresh_hz": 120}))


class FilesTest(Case):
    def test_install_is_complete_and_repeatable(self):
        self.assertFalse(self.files.installed())
        self.assertEqual(len(self.files.install()), 5)
        self.assertTrue(self.files.installed())
        self.assertEqual(self.files.install(), [])
        manifests = [json.loads(path.read_text()) for path in sorted(self.files.manifests.iterdir())]
        self.assertEqual(len({m["layer"]["name"] for m in manifests}), 2)
        for manifest in manifests:
            self.assertTrue(Path(manifest["layer"]["library_path"]).is_file())
        if os.name == "posix":
            self.assertTrue(os.access(self.files.wrapper, os.X_OK))

    def test_uninstall_leaves_other_layers(self):
        self.files.install()
        self.files.write_settings(self.settings)
        self.files.write_refresh(60)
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
        self.assertIn("enabled=1\nauto=1\nmultiplier=2\n", (games / "730.conf").read_text())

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
        done = subprocess.run([str(self.files.wrapper), "env"], env=base, capture_output=True, text=True, check=True)
        self.assertEqual(done.stderr, "")
        after = dict(line.split("=", 1) for line in done.stdout.splitlines())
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
        self.assertEqual(Path(added["ZEROFG_CONFIG"]).read_text(), render(self.settings.default))
        self.assertTrue(added["ZEROFG_STATUS"].endswith("/status-570.json"))
        self.assertRegex(self.files.read_log(), r"^\[zerofg-launch\] \d{4}-\S+ \S+ game 570: enabled=1 auto=1 multiplier=2 ")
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


class PluginTest(Case):
    def test_the_calls_of_the_interface(self):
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

        async def scenario():
            plugin = Plugin()
            await plugin._main()
            state = await plugin.get_state("570")
            self.assertTrue(state["installed"])
            self.assertFalse(state["own_profile"] or state["settings"]["enabled"])
            await plugin.set_profile("570", "A game", True)
            state = await plugin.set_setting("570", "enabled", True)
            self.assertTrue(state["own_profile"] and state["settings"]["enabled"])
            self.assertNotIn("name", state["settings"])
            self.assertFalse((await plugin.get_state(None))["settings"]["enabled"])
            json.dumps(state)
            self.assertTrue((self.home / await plugin.export_diagnostics()).is_file())
            await plugin._unload()
            await plugin._uninstall()

        asyncio.run(scenario())


if __name__ == "__main__":
    unittest.main()
