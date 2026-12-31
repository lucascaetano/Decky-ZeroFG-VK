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

# Schema 2 adds a self-contained extension. The other fields retain their
# schema 1 meaning so a paired .10 collector can still read the base report.
_OBSERVATIONS = {
    "acquire_poll_p95_ms": "poll_samples", "acquire_finite_p95_ms": "finite_samples",
    "acquire_infinite_p95_ms": "infinite_samples", "queue_lock_p95_ms": "queue_samples",
    "synthetic_driver_p95_ms": "synthetic_samples", "synthetic_late_p95_ms": "synthetic_samples",
    "pyramid_p95_ms": "stage_samples", "search_p95_ms": "stage_samples",
    "compose_p95_ms": "stage_samples", "display_p95_ms": "feedback_samples",
    "return_p95_ms": "real_samples", "submit_p95_ms": "real_samples", "hold_p95_ms": "real_samples",
}
_DETAIL_TIMES = dict.fromkeys(_OBSERVATIONS, _TIME)
_DETAIL_COUNTS = ("poll_samples", "finite_samples", "infinite_samples", "queue_samples",
                  "synthetic_samples", "stage_samples", "feedback_samples", "recovery_probes",
                  "recovery_hits", "budget_samples", "budget_risks", "budget_late", "budget_hits")
_COVERAGE = ("windows", "feedback_windows", "phase_windows")
_FOLLOW_COUNTS = ("late_pairs", "late_waits", "ontime_pairs", "ontime_waits", "queue_end_samples",
                  "repeated_frames", "direct_rgba_frames", "medium_frames", "short_frames")
_FOLLOW_TIMES = {"late_submit_p95_ms": "late_pairs", "ontime_submit_p95_ms": "ontime_pairs",
                 "queue_end_p95_ms": "queue_end_samples", "repeat_driver_p95_ms": "repeated_frames",
                 "repeat_gpu_p95_ms": "repeated_frames"}
_MAX_COUNT = 10_000_000  # application polls may be much more frequent than presents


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


def _coherent(counts):
    # A recovery and its probe can be in different windows. In contrast,
    # budget predictions and observed misses are accounted for together.
    return (counts["synthetic_samples"] <= counts["queue_samples"]
            and counts["budget_hits"] <= min(counts["budget_risks"], counts["budget_late"])
            and counts["budget_risks"] + counts["budget_late"] - counts["budget_hits"] <= counts["budget_samples"])


def _paired(counts):
    return (counts["late_waits"] <= counts["late_pairs"] and counts["ontime_waits"] <= counts["ontime_pairs"])


class _Follow:
    def __init__(self):
        self.counts = Counter()
        self.values = {key: [] for key in _FOLLOW_TIMES}

    def add(self, status):
        self.counts.update({key: status[key] for key in _FOLLOW_COUNTS})
        self.counts["windows"] += 1
        for key, source in _FOLLOW_TIMES.items():
            if status[source] and _number(status.get(key), _TIME):
                self.values[key].append(status[key])

    def summary(self):
        return {"counts": dict(self.counts),
                "stats": {key: _stats(values) for key, values in self.values.items()}}


class _Details:
    def __init__(self):
        self.counts = Counter()
        self.values = {key: [] for key in _OBSERVATIONS}

    def add(self, status):
        self.counts.update({key: status[key] for key in _DETAIL_COUNTS})
        self.counts["windows"] += 1
        self.counts["feedback_windows"] += status["feedback_samples"] > 0
        self.counts["phase_windows"] += status["phase_locked"]
        for key, source in _OBSERVATIONS.items():
            n = status["queue_samples"] - status["synthetic_samples"] - status.get("repeated_frames", 0) if source == "real_samples" else status[source]
            value = status.get(key)
            # A measured delay can round to zero. A zero sample count is missing.
            if n and _number(value, _TIME):
                self.values[key].append(value)

    def summary(self):
        return {"counts": dict(self.counts),
                "stats": {key: _stats(values) for key, values in self.values.items()}}


# Status windows are sampled, not a continuous event stream. The maximum
# window percentile is not the percentile of the entire session.
_CAD_MAX = ("run", "gap_p95_us", "gap_p99_us", "max_gap_us", "first_extra_ms", "recovery_ms")
_CAD_END = ("sent", "repeats", "lost_image", "lost_queue", "lost_driver", "lost_history", "intentional")
_CAD_SUM = ("planned", "attempted", *_CAD_END, "no_extra", "busy_reals", "gpu_reals", "warming",
            "useful", "gaps", "over25", "over33", "busy_ms", "game_ms", "build_ms", "recoveries",
            "two", "three", "four", "cold", *(f"gpu_count{i}" for i in range(4)))
_CAD_MEAN = tuple(f"gpu_mean_us{i}" for i in range(4))
_CAD_TOTAL = tuple(f"gpu_total_us{i}" for i in range(4))
_CAD_RAW = (*_CAD_MAX, *_CAD_SUM, *_CAD_MEAN, "menu_ms")
_CAD_REPORT = (*_CAD_MAX, *_CAD_SUM, *_CAD_TOTAL, "windows", "eligible", "target")


def _coherent_cadence(c):
    return (c["planned"] == sum(c[k] for k in _CAD_END)
            and c["attempted"] <= c["planned"] and c["busy_ms"] <= c["game_ms"]
            and c["gpu_reals"] <= c["busy_reals"] and c["over33"] <= c["over25"] <= c["gaps"]
            and c["gap_p95_us"] <= c["gap_p99_us"]
            and c["two"] + c["three"] + c["four"] <= c["sent"] and c["cold"] <= c["sent"])


def _add_cadence(row, c):
    row.update({k: c[k] for k in _CAD_SUM})
    for k in _CAD_MAX:
        row[k] = max(row[k], c[k])
    for i, key in enumerate(_CAD_TOTAL):
        row[key] += c[_CAD_MEAN[i]] * c[f"gpu_count{i}"]
    row["windows"] += 1
    ms = c["game_ms"]
    eligible = 900 <= ms <= 1100
    row["eligible"] += eligible
    row["target"] += eligible and 59 * ms <= c["useful"] * 1000 <= 61 * ms


def _valid_cadence(rows, follow):
    if type(rows) is not dict or "all" not in rows or not rows.keys() <= follow.keys():
        return False
    for name, row in rows.items():
        if not _keys(row, _CAD_REPORT):
            return False
        n = row["windows"]
        if not _count(n, follow[name]["counts"]["windows"]) or not n:
            return False
        if any(not _count(row[k], _MAX_COUNT * n) for k in _CAD_SUM + _CAD_MAX):
            return False
        if any(not _count(row[k], row[f"gpu_count{i}"] * _MAX_COUNT) for i, k in enumerate(_CAD_TOTAL)):
            return False
        if not (_count(row["eligible"], n) and _count(row["target"], row["eligible"]) and _coherent_cadence(row)):
            return False
    parts = [row for name, row in rows.items() if name != "all"]
    return bool(parts) and all(value == (max if k in _CAD_MAX else sum)(r[k] for r in parts)
                               for k, value in rows["all"].items())


_SKIPS = ("drain", "fifo", "motion", "jitter", "cost", "probe")
_PACING = (*_SKIPS, "inline_late", "predictions", "prepare_us", "completion_us",
           "real_extra", "extra_real", "real_extra_us", "extra_real_us", "real_extra_long", "extra_real_long")


def _launch(status):
    cap = status.get("real_cap")
    dx, vk = status.get("dxvk_queue"), status.get("vkd3d_queue")
    if type(cap) is int and cap in (0, 30, 40) and _count(dx, 3) and _count(vk, 3):
        return cap, dx, vk


def _pacing_ok(row, cadence, n, report=False):
    if not _keys(row, (*_PACING, "ge58") if report else _PACING):
        return False
    if report and (not _count(row["ge58"], cadence["eligible"]) or row["ge58"] < cadence["target"]):
        return False
    if not all(_count(row[k], (100_000_000 if k.endswith("_us") else _MAX_COUNT) * n) for k in _PACING):
        return False
    if sum(row[k] for k in _SKIPS) != cadence["intentional"]:
        return False
    if row["prepare_us"] + row["completion_us"] > row["predictions"] * 1_000_000:
        return False
    for pair in ("real_extra", "extra_real"):
        if row[pair + "_long"] > row[pair] or row[pair + "_us"] > row[pair] * 10_000_000:
            return False
    return (row["real_extra"] + row["extra_real"] <= cadence["gaps"]
            and row["real_extra_long"] + row["extra_real_long"] <= cadence["over25"])


def _valid_pacing(data):
    p = data["pacing"]
    if not _keys(p, ("real_cap", "dxvk_queue", "vkd3d_queue", "bands")) or _launch(p) is None:
        return False
    bands = p["bands"]
    expected = data["cadence"].keys() - {"all"}
    return (_keys(bands, expected) and
            all(_pacing_ok(row, data["cadence"][k], data["cadence"][k]["windows"], True)
                for k, row in bands.items()))


class Window:
    """Aggregate up to five minutes of two-second samples for one consenting game."""

    def __init__(self):
        self.count = 0
        self._groups = {key: Counter() for key in _GROUPS}
        self._flags = Counter()
        self._totals = Counter()
        self._series = {key: [] for key in _SERIES}
        self._bands = {}
        self._details = {}
        self._follow = {}
        self._cadence = {}
        self._pacing = {}
        self._profile = None
        self._complete = True
        self._menu_ms = 0

    def boundary(self, status, prefs):
        if (not isinstance(status, dict) or not isinstance(prefs, dict) or not self.count
                or status.get("fresh", True) is not True or status.get("menu_suspended") is True):
            return False
        return self._profile != self.profile(status, prefs)

    @staticmethod
    def profile(status, prefs):
        return (_launch(status), status.get("width"), status.get("height"),
                *(prefs.get(k) is True for k in _FLAGS))

    def add(self, status, prefs, upscale, hz, watts):
        if (self.count >= MAX_SAMPLES or type(status) is not dict or type(prefs) is not dict
                or status.get("fresh", True) is not True or status.get("state") not in _STATES):
            return False
        c = status.get("cadence")
        valid_c = _counts(c, _CAD_RAW, _MAX_COUNT) and _coherent_cadence(c)
        if status.get("menu_suspended") is True or (valid_c and c["menu_ms"]):
            if valid_c:
                self._menu_ms = min(_MAX_COUNT, self._menu_ms + c["menu_ms"])
            return False  # skip mixed windows as well
        real, shown = status.get("real_fps"), status.get("shown_fps")
        if not _number(real, _FPS) or not real or not _number(shown, _FPS):
            return False

        if self.boundary(status, prefs):
            self._complete = False
        self._profile = self.profile(status, prefs)
        self.count += 1
        band = next(name for name, high in _BANDS.items() if real < high)
        if band not in self._bands:
            self._bands[band] = {key: [] for key in _BY_FPS}
        series = self._bands[band]
        if (type(status.get("phase_locked")) is bool
                and all(_count(status.get(key), _MAX_COUNT) for key in _DETAIL_COUNTS) and _coherent(status)
                and _count(status.get("repeated_frames", 0), status["queue_samples"] - status["synthetic_samples"])):
            for group in ("all", band):
                if group not in self._details:
                    self._details[group] = _Details()
                self._details[group].add(status)
                if all(_count(status.get(k), _MAX_COUNT) for k in _FOLLOW_COUNTS) and _paired(status):
                    if group not in self._follow:
                        self._follow[group] = _Follow()
                    self._follow[group].add(status)
                    if valid_c and c["game_ms"]:
                        if group not in self._cadence:
                            self._cadence[group] = Counter()
                        _add_cadence(self._cadence[group], c)
                        if group != "all":
                            detail = status.get("pacing")
                            if _pacing_ok(detail, c, 1):
                                row = self._pacing.setdefault(group, Counter())
                                row.update(detail)
                                ms = c["game_ms"]
                                row["ge58"] += 900 <= ms <= 1100 and c["useful"] * 1000 >= 58 * ms
                            else:
                                self._complete = False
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
        result = {
            "samples": self.count,
            **{key: {name: counts[name] for name in _GROUPS[key]} for key, counts in self._groups.items()},
            "on": {key: self._flags[key] for key in _FLAGS + _OBSERVED},
            "totals": {key: self._totals[key] for key in _TOTALS},
            "stats": {key: _stats(values) for key, values in self._series.items()},
            "by_fps": {band: {key: _stats(values) for key, values in fields.items()}
                       for band, fields in self._bands.items()},
        }
        if self._details:
            result["diagnostics"] = {key: details.summary() for key, details in self._details.items()}
        if self._follow:
            result["sequence"] = {k: v.summary() for k, v in self._follow.items()}
        if self._cadence:
            result["cadence"] = {k: dict(v) for k, v in self._cadence.items()}
            result["menu_ms"] = self._menu_ms
            if self._complete and self._pacing and self._profile[0] is not None:
                cap, dx, vk = self._profile[0]
                result["pacing"] = dict(real_cap=cap, dxvk_queue=dx, vkd3d_queue=vk,
                                        bands={k: dict(v) for k, v in self._pacing.items()})
        return result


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


def _valid_details(details, bands, samples):
    if type(details) is not dict or "all" not in details or not details.keys() <= {"all", *bands}:
        return False
    for name, row in details.items():
        limit = samples if name == "all" else bands[name]["real_fps"]["n"]
        if not _keys(row, ("counts", "stats")):
            return False
        counts = row["counts"]
        if not _counts(counts, _DETAIL_COUNTS + _COVERAGE, _MAX_COUNT * limit):
            return False
        n = counts["windows"]
        if (not 1 <= n <= limit or not _coherent(counts) or counts["phase_windows"] > n
                or counts["feedback_windows"] > min(n, counts["feedback_samples"])
                or any(counts[key] > _MAX_COUNT * n for key in _DETAIL_COUNTS)
                or not _valid_stats(row["stats"], _DETAIL_TIMES, n)):
            return False
        for key, source in _OBSERVATIONS.items():
            observed = counts["queue_samples"] - counts["synthetic_samples"] if source == "real_samples" else counts[source]
            if row["stats"][key]["n"] > observed:
                return False
    total = details["all"]
    parts = [row for name, row in details.items() if name != "all"]
    return (all(value == sum(row["counts"][key] for row in parts) for key, value in total["counts"].items())
            and all(stats["n"] == sum(row["stats"][key]["n"] for row in parts)
                    for key, stats in total["stats"].items()))


def _valid_follow(rows, details):
    if type(rows) is not dict or "all" not in rows or not rows.keys() <= details.keys():
        return False
    for name, row in rows.items():
        limit = details[name]["counts"]["windows"]
        if not _keys(row, ("counts", "stats")):
            return False
        c = row["counts"]
        if not _counts(c, (*_FOLLOW_COUNTS, "windows"), limit * _MAX_COUNT):
            return False
        n = c["windows"]
        if not (1 <= n <= limit and _paired(c) and _valid_stats(row["stats"], dict.fromkeys(_FOLLOW_TIMES, _TIME), n)):
            return False
        if any(c[k] > n * _MAX_COUNT for k in _FOLLOW_COUNTS):
            return False
        if any(row["stats"][k]["n"] > c[v] for k, v in _FOLLOW_TIMES.items()):
            return False
        d = details[name]["counts"]
        if c["repeated_frames"] + d["synthetic_samples"] > d["queue_samples"]:
            return False
    parts = [v for k, v in rows.items() if k != "all"]
    return (all(count == sum(v["counts"][k] for v in parts) for k, count in rows["all"]["counts"].items())
            and all(st["n"] == sum(v["stats"][k]["n"] for v in parts) for k, st in rows["all"]["stats"].items()))


def valid_summary(data):
    """Revalidate an untrusted JSON object before upload, including every nested key."""
    keys = ("samples", *_GROUPS, "on", "totals", "stats", "by_fps")
    if not (_keys(data, keys) or _keys(data, (*keys, "diagnostics"))
            or _keys(data, (*keys, "diagnostics", "sequence"))
            or _keys(data, (*keys, "diagnostics", "sequence", "cadence", "menu_ms"))
            or _keys(data, (*keys, "diagnostics", "sequence", "cadence", "menu_ms", "pacing"))):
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
    return (all(sum(series[key]["n"] for series in bands.values()) == data["stats"][key]["n"]
                for key in _BY_FPS)
            and ("diagnostics" not in data or _valid_details(data["diagnostics"], bands, n))
            and ("sequence" not in data or _valid_follow(data["sequence"], data["diagnostics"]))
            and ("cadence" not in data or (_count(data["menu_ms"], _MAX_COUNT)
                                           and _valid_cadence(data["cadence"], data["sequence"])))
            and ("pacing" not in data or _valid_pacing(data)))
