# SPDX-License-Identifier: Apache-2.0
"""Bounded, in-memory summaries of sampled Vulkan status windows. No raw events."""

from collections import Counter
from statistics import median


MAX_SAMPLES = 150
_FPS = 1000
_TIME = 10000
_BANDS = {"lt28": 28, "28to33": 33, "33to40": 40, "40to50": 50, "50to59": 59, "59plus": _FPS + 1}
_STATES = ("active", "native", "passthrough")
_MODES = ("predict", "fill", "warming", "busy", "slow", "native", "other")
_PRESSURE = ("gpu", "queue", "display", "image", "none", "other")
_SIZES = {(1280, 800): "1280x800", (1152, 720): "1152x720", (1024, 640): "1024x640",
          (1280, 720): "1280x720", (960, 600): "960x600", (800, 500): "800x500"}
_FSR = {"upscale" + state.capitalize(): state for state in
        ("active", "selected", "busy", "native", "manual", "panel", "hint", "unavailable")}
_GROUPS = {"state": _STATES, "mode": _MODES, "pressure": _PRESSURE,
           "size": (*_SIZES.values(), "other"), "fsr": (*_FSR.values(), "off", "other")}
_FLAGS = ("enabled", "deck_60", "predict_30", "auto_upscale", "dxvk_low_latency",
          "vkd3d_low_latency", "gamescope_wsi", "hdr")
_OBSERVED = ("phase_locked", "reduced_flow")
_TOTALS = ("direct_reals", "predicted_frames", "busy_slots", "skipped")
_TIMES = ("submit_p95_ms", "return_p95_ms", "hold_p95_ms", "display_p95_ms",
          "layer_p95_ms", "generation_p95_ms", "completion_p95_ms")
_SERIES = {**dict.fromkeys(_TIMES, _TIME), "refresh_hz": 500, "watts": 200,
           "target_fps": _FPS, "real_fps": _FPS, "shown_fps": _FPS}
_BY_FPS = {"real_fps": _FPS, "shown_fps": _FPS, "display_p95_ms": _TIME,
           "generation_p95_ms": _TIME, "layer_p95_ms": _TIME}


def _number(value, limit):
    # Strict types exclude booleans. The bounded comparison also excludes NaN and infinities.
    return type(value) in (int, float) and 0 <= value <= limit


def _count(value, limit):
    return type(value) is int and 0 <= value <= limit


def _stats(values):
    if not values:
        return {"n": 0, "median": 0, "p95": 0}
    ordered = sorted(values)
    return {"n": len(values), "median": round(median(ordered), 3),
            "p95": round(ordered[(95 * len(values) - 1) // 100], 3)}


class Window:
    """Aggregate up to five minutes of two-second samples for one consenting game."""

    def __init__(self):
        self.count = 0
        self._groups = {key: Counter() for key in _GROUPS}
        self._flags = Counter()
        self._totals = Counter()
        self._series = {key: [] for key in _SERIES}
        self._bands = {}

    def add(self, status, prefs, upscale, hz, watts):
        if (self.count >= MAX_SAMPLES or type(status) is not dict or type(prefs) is not dict
                or status.get("fresh", True) is not True or status.get("state") not in _STATES):
            return False
        real, shown = status.get("real_fps"), status.get("shown_fps")
        if not _number(real, _FPS) or not real or not _number(shown, _FPS):
            return False

        self.count += 1
        band = next(name for name, high in _BANDS.items() if real < high)
        if band not in self._bands:
            self._bands[band] = {key: [] for key in _BY_FPS}
        series = self._bands[band]
        size = status.get("width"), status.get("height")
        resolution = _SIZES.get(size, "other") if all(type(x) is int for x in size) else "other"
        pressure = status.get("deck_pressure", "")
        fsr = _FSR.get(upscale, "other") if type(upscale) is str else "other"
        labels = {"state": status["state"], "mode": status.get("deck_mode"),
                  "pressure": "none" if pressure == "" else pressure, "size": resolution,
                  "fsr": fsr if prefs.get("auto_upscale") is True else "off"}
        for key, label in labels.items():
            self._groups[key][label if label in _GROUPS[key] else "other"] += 1
        for key in _FLAGS:
            self._flags[key] += prefs.get(key) is True
        for key in _OBSERVED:
            self._flags[key] += status.get(key) is True
        for key in _TOTALS:
            if _count(status.get(key), 10000):
                self._totals[key] += status[key]
        for key, limit in _SERIES.items():
            value = status.get(key)
            if key == "watts":
                value = watts
            elif key == "refresh_hz" and not (_number(value, limit) and value):
                value = hz
            # The layer uses zero for absent observations, including missing display feedback.
            if _number(value, limit) and (value > 0 or key == "shown_fps"):
                self._series[key].append(value)
                if key in series:
                    series[key].append(value)
        return True

    def summary(self):
        return {
            "samples": self.count,
            **{key: {name: counts[name] for name in _GROUPS[key]} for key, counts in self._groups.items()},
            "on": {key: self._flags[key] for key in _FLAGS + _OBSERVED},
            "totals": {key: self._totals[key] for key in _TOTALS},
            "stats": {key: _stats(values) for key, values in self._series.items()},
            "by_fps": {band: {key: _stats(values) for key, values in fields.items()}
                       for band, fields in self._bands.items()},
        }


def _keys(obj, expected):
    return type(obj) is dict and obj.keys() == set(expected)


def _counts(obj, keys, limit):
    return _keys(obj, keys) and all(_count(n, limit) for n in obj.values())


def _valid_stats(obj, keys, samples):
    if not _keys(obj, keys):
        return False
    for key, limit in keys.items():
        stats = obj[key]
        if not _keys(stats, ("n", "median", "p95")) or not _count(stats["n"], samples):
            return False
        for value in (stats["median"], stats["p95"]):
            if not _number(value, limit) or value != round(value, 3) or (not stats["n"] and value):
                return False
        if stats["median"] > stats["p95"]:
            return False
    return True


def valid_summary(data):
    """Revalidate an untrusted JSON object before upload, including every nested key."""
    if not _keys(data, ("samples", *_GROUPS, "on", "totals", "stats", "by_fps")):
        return False
    n = data["samples"]
    if not _count(n, MAX_SAMPLES) or not n:
        return False
    for key, names in _GROUPS.items():
        if not _counts(data[key], names, n) or sum(data[key].values()) != n:
            return False
    if (not _counts(data["on"], _FLAGS + _OBSERVED, n)
            or not _counts(data["totals"], _TOTALS, 10000 * n)
            or not _valid_stats(data["stats"], _SERIES, n)):
        return False
    if any(data["stats"][key]["n"] != n for key in ("real_fps", "shown_fps")):
        return False
    bands = data["by_fps"]
    if type(bands) is not dict or not bands.keys() <= _BANDS.keys():
        return False
    for series in bands.values():
        if not _valid_stats(series, _BY_FPS, n):
            return False
        count = series["real_fps"]["n"]
        if not count or series["shown_fps"]["n"] != count or any(s["n"] > count for s in series.values()):
            return False
    return all(sum(series[key]["n"] for series in bands.values()) == data["stats"][key]["n"]
               for key in _BY_FPS)
