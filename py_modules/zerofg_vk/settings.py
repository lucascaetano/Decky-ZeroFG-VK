# SPDX-License-Identifier: Apache-2.0
"""The user's settings: one set for every game, and a profile of its own for the games that have one."""

import json
from pathlib import Path

from .atomic import write_text

DEFAULTS = {
    # Off until the user asks: turning it on changes how a game presents.
    "enabled": False,
    # The layer picks the multiplier and the cap as the game needs. The two below are for when it does not.
    "auto": True,
    "saver": False,  # it then picks for the battery
    "multiplier": 2,
    "fps_cap": 0,  # cap on the frames the game renders, 0 = none
    "deck_60": True,  # prefer real frames, interpolate only the missing ticks up to 60
    "deck_real_cap": 0,  # exposed as off without a profile, persisted only for individual games
    "predict_30": True,  # keep the existing profile key for real-first scheduling from 30 to 59 fps
    "auto_upscale": False,  # opt in to Gamescope's FSR for sub-native game surfaces
    "refresh_hz": 0,  # 0 = read from gamescope
    "compat": False,  # ZeroFG's portable backend
    "overlay": 0,  # on the picture: 1 = fps, 2 = with the mode, the delay and the consumption
    # Read by the launch wrapper: they take effect the next time the game starts.
    "dxvk_low_latency": False,  # optional one-frame queue for DXVK games
    "vkd3d_low_latency": False,  # independent override for VKD3D-Proton (D3D12)
    "gamescope_wsi": False,
    "hdr": False,
}

_RANGES = {"multiplier": (2, 4), "fps_cap": (0, 240), "refresh_hz": (0, 500), "overlay": (0, 2)}


def clean_value(key, value):
    """The value as the type its key has, or ValueError."""
    if key not in DEFAULTS:
        raise ValueError(f"unknown setting {key!r}")
    if key == "deck_real_cap":
        if type(value) is not int or value not in (0, 30, 40):
            raise ValueError("deck_real_cap must be 0, 30 or 40")
        return value
    if isinstance(DEFAULTS[key], bool):
        if not isinstance(value, bool):
            raise ValueError(f"{key} is on or off")
        return value
    low, high = _RANGES[key]
    if isinstance(value, bool) or not isinstance(value, (int, float)) or not low <= value <= high:
        raise ValueError(f"{key} goes from {low} to {high}")
    return int(value)


def clean_appid(appid):
    text = str(appid)
    if not (text.isascii() and text.isdigit()) or text == "0" or len(text) > 10:
        raise ValueError(f"not an app id: {appid!r}")
    return text


class Settings:
    def __init__(self, path):
        self.path = Path(path)
        self.default = dict(DEFAULTS)
        self.games = {}  # appid -> {"name": str, **settings}
        self._load()

    def _load(self):
        try:
            data = json.loads(self.path.read_text(encoding="utf-8"))
        except (OSError, ValueError):
            return
        if not isinstance(data, dict):
            return
        default = data.get("default")
        self.default = self._clean(default, DEFAULTS)
        # A stray global cap must never propagate to games or new profiles.
        self.default["deck_real_cap"] = 0
        if isinstance(default, dict) and "auto" not in default:
            # From before the automatic mode: what the user picked goes on.
            self.default["auto"] = False
        games = data.get("games")
        for appid, profile in (games if isinstance(games, dict) else {}).items():
            try:
                appid = clean_appid(appid)
            except ValueError:
                continue
            if isinstance(profile, dict):
                self.games[appid] = {"name": str(profile.get("name", "")), **self._clean(profile, self.default)}

    @staticmethod
    def _clean(values, fallback):
        """Every setting, with the fallback's value for what is missing or wrong in the file."""
        result = {key: fallback[key] for key in DEFAULTS}
        for key in DEFAULTS:
            if isinstance(values, dict) and key in values:
                try:
                    result[key] = clean_value(key, values[key])
                except ValueError:
                    pass
        # Keep explicit manual/battery choices from the upstream plugin. A stored
        # Deck preference always wins, including a per-game opt-out.
        if isinstance(values, dict) and "deck_60" not in values and (
            "auto" not in values or not result["auto"] or result["saver"]
        ):
            result["deck_60"] = False
        return result

    def save(self):
        common = {key: value for key, value in self.default.items() if key != "deck_real_cap"}
        write_text(self.path, json.dumps({"default": common, "games": self.games}, indent=2, ensure_ascii=False) + "\n")

    def for_game(self, appid):
        """The settings a game runs with: its profile's, or everybody's."""
        return self.games.get(str(appid), self.default)

    def set(self, appid, key, value):
        """Changes a game's profile when it has one (or is given), else the settings of every game."""
        value = clean_value(key, value)
        target = self.games.get(str(appid)) if appid is not None else None
        if key == "deck_real_cap" and target is None:
            raise ValueError("deck_real_cap requires a game profile")
        (self.default if target is None else target)[key] = value
        self.save()

    def set_profile(self, appid, name, own):
        appid = clean_appid(appid)
        if own:
            self.games.setdefault(appid, {"name": str(name)[:200], **self.default})
        else:
            self.games.pop(appid, None)
        self.save()


def render(values):
    """The "key=value" file that the layer and the wrapper read."""
    lines = ["# Written by Decky-ZeroFG-VK: change the settings in the plugin."]
    for key in DEFAULTS:
        if key == "auto_upscale":
            continue  # controller only, never part of the layer or launch wrapper config
        if key == "deck_real_cap" and "name" not in values:
            continue  # only profiles have a name, including profiles with an empty title
        if key == "refresh_hz" and not values[key]:
            continue  # the layer then uses the one the plugin reads from gamescope
        lines.append(f"{key}={int(values[key])}")
    return "\n".join(lines) + "\n"
