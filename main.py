# SPDX-License-Identifier: Apache-2.0
import asyncio
import time
from pathlib import Path

import decky
from zerofg_vk import Files, PowerLog, Settings, describe_atoms, detect_refresh, read_watts, running

PLAYING_S, IDLE_S = 2, 15
INSPECT_S = 5


class Plugin:
    async def _main(self):
        self.files = Files(decky.DECKY_USER_HOME, decky.DECKY_PLUGIN_DIR)
        self.settings = Settings(Path(decky.DECKY_PLUGIN_SETTINGS_DIR) / "settings.json")
        self.refresh_hz = 0.0
        self.error = ""
        self.power = PowerLog()
        self.inspected = (None, 0.0, "")  # the game, when, and what was found
        self.told = None
        self._install()
        self.watcher = asyncio.create_task(self._watch_refresh())

    def _install(self):
        try:
            for path in self.files.install():
                decky.logger.info("installed %s", path)
            self.files.write_settings(self.settings)
            self.error = ""
        except OSError as error:
            decky.logger.exception("installation failed")
            self.error = str(error)

    async def _watch_refresh(self):
        """Keeps the panel's refresh where the layer reads it: it changes with the game's profile and the power mode."""
        while True:
            try:
                refresh = await asyncio.to_thread(detect_refresh)
                if refresh:
                    if refresh != self.refresh_hz:
                        decky.logger.info("refresh %.3f Hz", refresh)
                    self.refresh_hz = refresh
                playing = self.files.games_running()
                watts = 0.0  # written only for an overlay that shows it: it changes all the time
                if now_playing := self.files.playing():
                    self.power.add(time.monotonic(), *now_playing, await asyncio.to_thread(read_watts))
                    if self.settings.for_game(now_playing[0])["overlay"] == 2:
                        watts = self.power.watts(time.monotonic())
                if self.refresh_hz or watts:
                    self.files.write_runtime(self.refresh_hz, watts)
            except OSError as error:
                decky.logger.warning("refresh: %s", error)
                playing = False
            await asyncio.sleep(PLAYING_S if playing else IDLE_S)

    async def _why(self, appid, status):
        """Why a running game shows no generated frames yet: one of the words of zerofg_vk.running, or ""."""
        if not appid or (status and status["fresh"]) or not self.settings.for_game(appid)["enabled"]:
            return ""
        game, when, found = self.inspected
        if game != appid or time.monotonic() - when > INSPECT_S:
            try:
                found = await asyncio.to_thread(running.inspect, appid)
            except OSError as error:
                decky.logger.warning("inspect: %s", error)
                found = ""
            if status and found in (running.OPENGL, running.NO_VULKAN, running.NOT_LOADED, running.NO_PICTURE):
                found = running.WAITING  # it did show a picture before
            self.inspected = (appid, time.monotonic(), found)
            if found in running.PROBLEMS and self.told != (appid, found):
                self.told = (appid, found)
                self.files.write_log(f"game {appid} runs without generated frames: {found}")
        return found

    async def _unload(self):
        self.watcher.cancel()

    async def _uninstall(self):
        Files(decky.DECKY_USER_HOME, decky.DECKY_PLUGIN_DIR).uninstall()

    # ---- called by the interface ----

    async def get_state(self, appid=None):
        status = self.files.status(appid) if appid else None
        return {
            "version": decky.DECKY_PLUGIN_VERSION,
            "installed": self.files.installed(),
            "error": self.error,
            "automatic": self.files.armada_runs_wrapper(),
            "launch_wrapper": self.files.launch_wrapper(),
            "launch_options_plugin": self.files.launch_options_plugin(),
            "refresh_hz": self.refresh_hz,
            "own_profile": str(appid) in self.settings.games,
            "settings": {key: value for key, value in self.settings.for_game(appid).items() if key != "name"},
            "status": status,
            "why": await self._why(appid, status),
            "watts": self.power.watts(time.monotonic()) if appid else 0.0,
        }

    async def set_setting(self, appid, key, value):
        self.settings.set(appid, key, value)
        self.files.write_settings(self.settings)
        return await self.get_state(appid)

    async def set_profile(self, appid, name, own):
        self.settings.set_profile(appid, name, own)
        self.files.write_settings(self.settings)
        return await self.get_state(appid)

    async def reinstall(self, appid=None):
        self._install()
        return await self.get_state(appid)

    async def get_log(self):
        return self.files.read_log()

    async def export_diagnostics(self):
        gamescope = await asyncio.to_thread(describe_atoms)
        path = self.files.write_diagnostics(decky.DECKY_PLUGIN_VERSION, self.settings, self.refresh_hz, gamescope, self.power.report())
        return path.name
