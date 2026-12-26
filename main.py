# SPDX-License-Identifier: Apache-2.0
import asyncio
from pathlib import Path

import decky
from zerofg_vk import Files, Settings, describe_atoms, detect_refresh

PLAYING_S, IDLE_S = 2, 15


class Plugin:
    async def _main(self):
        self.files = Files(decky.DECKY_USER_HOME, decky.DECKY_PLUGIN_DIR)
        self.settings = Settings(Path(decky.DECKY_PLUGIN_SETTINGS_DIR) / "settings.json")
        self.refresh_hz = 0.0
        self.error = ""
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
                    self.files.write_refresh(refresh)
                playing = self.files.games_running()
            except OSError as error:
                decky.logger.warning("refresh: %s", error)
                playing = False
            await asyncio.sleep(PLAYING_S if playing else IDLE_S)

    async def _unload(self):
        self.watcher.cancel()

    async def _uninstall(self):
        Files(decky.DECKY_USER_HOME, decky.DECKY_PLUGIN_DIR).uninstall()

    # ---- called by the interface ----

    async def get_state(self, appid=None):
        return {
            "version": decky.DECKY_PLUGIN_VERSION,
            "installed": self.files.installed(),
            "error": self.error,
            "automatic": self.files.armada_runs_wrapper(),
            "launch_wrapper": self.files.launch_wrapper(),
            "refresh_hz": self.refresh_hz,
            "own_profile": str(appid) in self.settings.games,
            "settings": {key: value for key, value in self.settings.for_game(appid).items() if key != "name"},
            "status": self.files.status(appid) if appid else None,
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
        path = self.files.write_diagnostics(decky.DECKY_PLUGIN_VERSION, self.settings, self.refresh_hz, gamescope)
        return path.name
