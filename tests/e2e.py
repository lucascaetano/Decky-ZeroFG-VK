#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""The whole path on this machine, with the release layer: the plugin's installation in an empty home, the launch wrapper,
the system's Vulkan loader finding the layer by itself, and the settings changing while the game runs.

    scripts/build-layer.sh && scripts/build-layer.sh --test && tests/e2e.py build/test/test_game [--x11]

--overload tests a driver taking between 16.7 and 25 ms to interpolate. The 60 Hz
profile must back off, then recover in the same process when switched to 40 Hz.
--toggle-prediction changes the real-first setting twice while a game is running.
--dynamic-44 verifies sustained fractional generation in the installed release.
"""

import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "py_modules"))

from zerofg_vk import Files, Settings, running  # noqa: E402

APPID = "480"


def main():
    game, options = Path(sys.argv[1]).resolve(), sys.argv[2:]
    overload = "--overload" in options
    toggle = "--toggle-prediction" in options
    fractional = "--dynamic-44" in options
    if overload and (toggle or fractional):
        sys.exit("test overload in a separate run")
    if fractional:
        options.remove("--dynamic-44")
    fps = 44 if fractional else 30
    if overload:
        options.remove("--overload")
    if toggle:
        options.remove("--toggle-prediction")
    with tempfile.TemporaryDirectory(prefix="zerofg home ") as home:
        files, settings = Files(home, ROOT), Settings(Path(home) / "settings.json")
        files.install()
        settings.set(None, "enabled", True)
        files.write_settings(settings)
        files.write_runtime(60.0)
        env = {key: value for key, value in os.environ.items() if not key.startswith(("XDG_DATA", "VK_", "ZEROFG"))}
        env |= {"HOME": home, "SteamAppId": APPID, "VK_DRIVER_FILES": "/usr/share/vulkan/icd.d/lvp_icd.json"}
        command = [str(files.wrapper), str(game), "--size", "480x270", "--fps", str(fps), "--no-catch-up", "--frames",
                   str(fps * (20 if overload or toggle or fractional else 12)), *options]
        process = subprocess.Popen(command, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

        seen = []

        def expect(what, check, seconds=6):
            deadline = time.time() + seconds
            while time.time() < deadline:
                status = files.status(APPID)
                if status and status["fresh"] and check(status):
                    seen.append(f"{what}: {status['state']} {status['real_fps']} -> {status['shown_fps']} fps")
                    return status
                time.sleep(0.1)
            process.kill()
            sys.exit(f"never {what}: {files.status(APPID)}\n{process.communicate()[0]}\n{files.read_log()}")

        if overload:
            expect("overload", lambda s: s["state"] == "native" and s.get("target_fps") == 60
                   and s.get("deck_mode") == "busy" and 28 < s["real_fps"] < 32, seconds=15)
            files.write_runtime(40.0)
        target = 40 if overload else 60

        def generating(mode, seconds=6):
            return expect(mode, lambda s: s["state"] == "active" and s.get("target_fps") == target
                   and s.get("deck_mode") == mode and s.get("submit_p95_ms", 0) > 0
                   and (mode != "predict" or (s.get("direct_reals", 0) > 0 and s.get("predicted_frames", 0) > 0))
                   and s.get("return_p95_ms", 0) >= s["submit_p95_ms"]
                   and abs(s["real_fps"] - fps) < 2 and abs(s["shown_fps"] - target) < 4, seconds)

        # A fresh Mesa cache can spend multiple seconds compiling on first use.
        first = generating("fill" if overload else "predict", seconds=10)
        if fractional:
            # Re-reading the same status does not count as sustained generation.
            last = first["time"]
            for _ in range(2):
                sample = expect("next status", lambda s: s["time"] > last, seconds=3)
                if not (sample["state"] == "active" and sample["deck_mode"] == "predict"
                        and sample["target_fps"] == 60 and sample["deck_pressure"] == ""
                        and sample["direct_reals"] > 0 and sample["predicted_frames"] > 0
                        and sample["completion_p95_ms"] > 0 and sample["generation_p95_ms"] >= 0
                        and abs(sample["real_fps"] - 44) < 2 and abs(sample["shown_fps"] - 60) < 4):
                    sys.exit(f"lost fractional pacing: {sample}\n{files.read_log()}")
                last = sample["time"]
        if toggle:
            settings.set_profile(APPID, "test", True)
            for enabled in (False, True):
                settings.set(APPID, "predict_30", enabled)
                files.write_settings(settings)
                generating("predict" if enabled else "fill")
        # What the plugin would find in this game's processes if no status came, and in one that uses no Vulkan.
        later = time.time() + 2 * running.PATIENCE_S
        found = running.inspect(APPID), running.inspect(APPID, now=later), running.inspect("481")
        if found != (running.WAITING, running.NO_PICTURE, running.NOT_STARTED):
            sys.exit(f"wrong reasons: {found}")
        sleeper = subprocess.Popen([str(files.wrapper), "sleep", "30"], env=env | {"SteamAppId": "482"})
        time.sleep(0.5)
        reason = running.inspect("482", now=later)
        sleeper.kill()
        sleeper.wait()
        if reason != running.NO_VULKAN:
            sys.exit(f"wrong reason without Vulkan: {reason}")
        seen.append("reasons: right")
        settings.set_profile(APPID, "test", True)
        settings.set(APPID, "enabled", False)
        files.write_settings(settings)
        expect("off", lambda s: s["state"] == "passthrough" and s["shown_fps"] < 1.1 * s["real_fps"])
        settings.set(APPID, "enabled", True)
        settings.set(APPID, "deck_60", False)
        settings.set(APPID, "auto", False)
        settings.set(APPID, "fps_cap", 20)
        files.write_runtime(60.0)
        files.write_settings(settings)
        expect("capped", lambda s: s["state"] == "active" and 18 < s["real_fps"] < 22 and s["shown_fps"] > 30)
        settings.set(APPID, "overlay", 2)
        files.write_settings(settings)
        files.write_runtime(60.0, 9.5)
        output = process.communicate()[0]
        if "overlay=2" not in output:
            sys.exit(f"the overlay's setting did not reach the layer\n{output}")
        print("\n".join(seen))
        print(output)
        if process.returncode:
            sys.exit(f"exit code {process.returncode}")


if __name__ == "__main__":
    main()
