# SPDX-License-Identifier: Apache-2.0
"""What the device takes from its battery, for each mode a game was played in."""

from collections import deque
from pathlib import Path

SUPPLIES = Path("/sys/class/power_supply")
SETTLE_S = 15  # the battery's own meter follows a change slowly
RECENT_S = 30
LONGEST_GAP_S = 10


def _read(path):
    try:
        return path.read_text(encoding="ascii", errors="replace").strip()
    except OSError:
        return ""


def read_watts(supplies=SUPPLIES):
    """The device's whole consumption in W, or None while it charges or does not say."""
    try:
        folders = sorted(supplies.iterdir())
    except OSError:
        return None
    for folder in folders:
        # Controllers and headphones have batteries too: their scope is "Device".
        if _read(folder / "type") != "Battery" or _read(folder / "scope") == "Device":
            continue
        if _read(folder / "status") != "Discharging":
            return None
        try:
            watts = abs(int(_read(folder / "power_now"))) / 1e6
        except ValueError:
            try:
                watts = abs(int(_read(folder / "current_now")) * int(_read(folder / "voltage_now"))) / 1e12
            except ValueError:
                continue
        return watts if 0.2 < watts < 200 else None
    return None


def mode_name(status):
    if status.get("target_fps"):
        return f"Dynamic {status['target_fps']:.0f} ({status.get('deck_mode', 'native')})"
    if status.get("state") == "native":
        return "no generated frames"
    if status.get("state") != "active":
        return "off"
    cap = round(float(status.get("fps_cap") or 0))
    return f"{cap or 'no limit'} x{status.get('multiplier')}"


class PowerLog:
    def __init__(self):
        self.modes = {}  # (appid, mode) -> [seconds, joules, real frames, shown frames]
        self.recent = deque()  # (time, W) in the present mode
        self.now_in = None
        self.since = self.last = 0.0

    def add(self, now, appid, status, watts):
        """One sample, taken every few seconds while a game runs. `now` only has to go forward."""
        mode = (str(appid), mode_name(status))
        gap = now - self.last
        self.last = now
        if mode != self.now_in or gap > LONGEST_GAP_S or watts is None:
            self.now_in, self.since = mode, now
            self.recent.clear()
            return
        if now - self.since < SETTLE_S:
            return
        self.recent.append((now, watts))
        while self.recent[0][0] < now - RECENT_S:
            self.recent.popleft()
        total = self.modes.setdefault(mode, [0.0, 0.0, 0.0, 0.0])
        for index, value in enumerate((1, watts, status.get("real_fps") or 0, status.get("shown_fps") or 0)):
            total[index] += gap * value

    def watts(self, now):
        """The mean of the last half a minute in the present mode, or 0 when nothing is known."""
        if not self.recent or now - self.last > LONGEST_GAP_S:
            return 0.0
        return sum(watts for _, watts in self.recent) / len(self.recent)

    def report(self):
        return [
            f"power, {appid}, {mode}: {joules / seconds:.2f} W over {seconds:.0f} s, {real / seconds:.0f} -> {shown / seconds:.0f} fps"
            for (appid, mode), (seconds, joules, real, shown) in self.modes.items()
            if seconds >= RECENT_S
        ]
