# SPDX-License-Identifier: Apache-2.0
"""The files the plugin puts in the user's home, and the ones the layer writes back."""

import json
import platform
import re
import shlex
import shutil
import time
from pathlib import Path

from .atomic import write_bytes, write_text
from .settings import render

ARCHITECTURES = {"x86_64": "_x86_64"}
LIBRARY = "libVkLayer_ZEROFG.so"
ARMADA_FEATURES = Path("/usr/share/armada/plugin-features")
OS_RELEASE = Path("/etc/os-release")
MODELS = (Path("/proc/device-tree/model"), Path("/sys/class/dmi/id/product_name"))
STATUS_FRESH_S = 5


class Files:
    def __init__(self, home, plugin_dir):
        self.home = home = Path(home)
        self.source = Path(plugin_dir) / "bin"
        self.data = home / ".local/share/decky-zerofg-vk"
        self.config = home / ".config/decky-zerofg-vk"
        self.cache = home / ".cache/decky-zerofg-vk"
        self.manifests = home / ".local/share/vulkan/implicit_layer.d"
        self.wrapper = self.data / "zerofg-launch"
        self.log = self.cache / "layer.log"
        self.diagnostics = home / "zerofg-diagnostics.txt"

    # ---- the layer ----

    def manifest(self, arch):
        return self.manifests / f"VkLayer_ZEROFG_frame_generation.{arch}.json"

    def install(self):
        """Puts the layer, its manifests and the launch wrapper in place. Returns what changed."""
        if platform.machine().lower() not in ("x86_64", "amd64"):
            raise OSError("This version is for Steam Deck (x86-64).")
        template = (self.source / "VkLayer_ZEROFG.json.in").read_text(encoding="utf-8")
        changed = []
        for arch, suffix in ARCHITECTURES.items():
            library = self.data / "lib" / arch / LIBRARY
            if write_bytes(library, (self.source / arch / LIBRARY).read_bytes(), 0o755):
                changed.append(library)
            # The template is JSON already: the path goes in as JSON escapes it, without the quotes.
            text = template.replace("@LIBRARY@", json.dumps(str(library))[1:-1]).replace("@SUFFIX@", suffix)
            if write_text(self.manifest(arch), text):
                changed.append(self.manifest(arch))
        if write_bytes(self.wrapper, (self.source / "zerofg-launch").read_bytes(), 0o755):
            changed.append(self.wrapper)
        # On upgrade the upstream ARM manifest would still ask the Vulkan loader
        # to open an incompatible library. Retire only the exact generated file.
        previous = self.manifest("aarch64")
        legacy_path = self.data / "lib/aarch64" / LIBRARY
        legacy = template.replace("@LIBRARY@", json.dumps(str(legacy_path))[1:-1]).replace("@SUFFIX@", "")
        if previous.is_file() and not previous.is_symlink() and previous.read_bytes() == legacy.encode("utf-8"):
            previous.unlink()
        return changed

    def installed(self):
        return self.wrapper.is_file() and all(
            self.manifest(arch).is_file() and (self.data / "lib" / arch / LIBRARY).is_file() for arch in ARCHITECTURES
        )

    def uninstall(self):
        """Removes what the plugin made in the home except the user's settings, which Decky keeps apart.

        Where games start the wrapper from their launch options it stays, as they would not start without it. With no
        settings left it only runs the game.
        """
        for arch in ARCHITECTURES:
            self.manifest(arch).unlink(missing_ok=True)
        folders = [self.config, self.cache, self.data / "lib"]
        if self.armada_runs_wrapper():
            folders.append(self.data)
        for folder in folders:
            shutil.rmtree(folder, ignore_errors=True)

    @staticmethod
    def armada_runs_wrapper(features=ARMADA_FEATURES):
        """Whether this ArmadaOS runs the wrapper by itself, with no launch option."""
        try:
            return "launch.wrapper" in features.read_text(encoding="utf-8").split()
        except OSError:
            return False

    def launch_wrapper(self):
        """The wrapper as launch options need it written."""
        return shlex.quote(str(self.wrapper))

    def launch_options_plugin(self):
        """Whether the plugin Decky Launch Options is installed, so that the ~/.dlo/run it puts in games is of use.

        That script names the plugin's own run.py, and stays in the home when the plugin goes.
        """
        try:
            script = (self.home / ".dlo/run").read_text(encoding="utf-8", errors="replace")
        except OSError:
            return False
        return any(Path(path).is_file() for path in re.findall(r'"(/[^"]*/run\.py)"', script))

    # ---- the settings the layer reads ----

    def write_settings(self, settings):
        write_text(self.config / "default.conf", render(settings.default))
        games = self.config / "games"
        # The wrapper makes a file for every game it starts: those without a profile follow the common settings.
        appids = {path.stem for path in games.glob("*.conf")} | set(settings.games)
        for appid in appids:
            write_text(games / f"{appid}.conf", render(settings.for_game(appid)))

    def write_runtime(self, refresh_hz, watts=0.0):
        """What the plugin finds out for the layer. `watts` is for the overlay."""
        text = f"refresh_hz={refresh_hz:.3f}\n" if refresh_hz else ""
        if watts:
            text += f"watts={watts:.1f}\n"
        write_text(self.cache / "runtime.conf", text)

    # ---- what the layer writes ----

    def status(self, appid, now=None):
        """What the layer last said about the game, or None when it says nothing: not running, or started without it."""
        try:
            path = self.cache / f"status-{appid}.json"
            data = json.loads(path.read_text(encoding="utf-8"))
            age = (time.time() if now is None else now) - path.stat().st_mtime
        except (OSError, ValueError):
            return None
        if not isinstance(data, dict):
            return None
        # A swapchain the layer left alone is reported once, when it is made.
        data["fresh"] = age < STATUS_FRESH_S or data.get("state") == "unsupported"
        return data

    def playing(self, now=None):
        """The id and status of the game that shows a picture right now, or None."""
        now = time.time() if now is None else now
        try:
            times = [(path.stat().st_mtime, path) for path in self.cache.glob("status-*.json")]
        except OSError:
            return None
        if not times or now - max(times)[0] >= STATUS_FRESH_S:
            return None
        appid = max(times)[1].stem.removeprefix("status-")
        status = self.status(appid, now)
        return (appid, status) if status else None

    def games_running(self, now=None):
        now = time.time() if now is None else now
        return any(now - path.stat().st_mtime < 60 for path in self.cache.glob("status-*.json"))

    def write_log(self, text):
        """A line of the plugin's own, among the layer's."""
        self.cache.mkdir(parents=True, exist_ok=True)
        with open(self.log, "a", encoding="utf-8") as file:
            file.write(f"[zerofg-plugin] {time.strftime('%Y-%m-%d %H:%M:%S')} {text}\n")

    def read_log(self, lines=60):
        try:
            return "\n".join(self.log.read_text(encoding="utf-8", errors="replace").splitlines()[-lines:])
        except OSError:
            return ""

    # ---- for a problem report ----

    def write_diagnostics(self, version, settings, refresh_hz, gamescope="", extra=()):
        """Puts all that a problem report needs in one text file in the home. Returns its path."""
        def read(path):
            try:
                return path.read_text(encoding="utf-8", errors="replace").strip("\0\n ")
            except OSError:
                return ""

        system = dict(line.split("=", 1) for line in read(OS_RELEASE).splitlines() if "=" in line)
        parts = [
            f"Decky-ZeroFG-VK {version}, {time.strftime('%Y-%m-%d %H:%M:%S')}",
            f"device: {next(filter(None, map(read, MODELS)), 'unknown')}",
            "system: " + " ".join(system[key].strip('"') for key in ("PRETTY_NAME", "BUILD_ID", "OSTREE_VERSION") if key in system),
            f"kernel: {platform.release()} {platform.machine()}",
            f"installed: {self.installed()}, wrapper run by the system: {self.armada_runs_wrapper()}, refresh: {refresh_hz:.2f} Hz",
            f"gamescope: {gamescope}",
            f"settings: {json.dumps({'default': settings.default, 'games': settings.games})}",
        ]
        parts += extra
        for path in sorted(self.cache.glob("status-*.json")):
            parts.append(f"last status, {path.stem.removeprefix('status-')}: {read(path)}")
        parts += ["", "== layer.log", "\n".join(read(self.log).splitlines()[-2000:]) or "(empty)"]
        write_text(self.diagnostics, "\n".join(parts).replace(str(self.home), "~") + "\n")
        return self.diagnostics
