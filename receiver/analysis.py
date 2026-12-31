# SPDX-License-Identifier: Apache-2.0
"""Offline analysis of validated, de-identified reports from all supported schemas."""

from collections import Counter, defaultdict
from statistics import median


def _distributions(rows):
    # Equal weight per report. Its medians and p95s cannot recover the pooled distribution.
    observed = defaultdict(list)
    for row in rows:
        for key, stats in row.items():
            if stats["n"]:
                observed[key].append(stats)
    return {
        key: {
            "n": sum(x["n"] for x in values),
            "reports": len(values),
            "median_of_medians": round(median(x["median"] for x in values), 3),
            "max_report_p95": max(x["p95"] for x in values),
        }
        for key, values in sorted(observed.items())
    }


def _snapshot(rows):
    result = {"reports": len(rows), "samples": sum(row["samples"] for row in rows)}
    for key in ("state", "pressure", "mode", "fsr", "size", "on", "totals"):
        counts = Counter()
        for row in rows:
            counts.update(row[key])
        result[key] = {name: n for name, n in sorted(counts.items()) if n}
    return result


def _diagnostics(rows, name):
    available = [row["diagnostics"][name] for row in rows if name in row.get("diagnostics", {})]
    if not available:
        return {}
    counts = Counter()
    for row in available:
        counts.update(row["counts"])
    # Phase state and display feedback describe sampled windows. A display
    # notification can refer to a submission in an earlier window.
    result = {"counts": dict(counts), "reports": len(available),
              "feedback_window_pct": round(100 * counts["feedback_windows"] / counts["windows"], 2),
              "phase_locked_window_pct": round(100 * counts["phase_windows"] / counts["windows"], 2),
              "stats": _distributions(row["stats"] for row in available)}
    if counts["budget_samples"]:
        hits = counts["budget_hits"]
        result["budget"] = {"late_predicted": hits, "late_missed": counts["budget_late"] - hits,
                            "false_alarms": counts["budget_risks"] - hits,
                            "on_time_predicted": (counts["budget_samples"] - counts["budget_risks"]
                                                  - counts["budget_late"] + hits)}
    paired = [row["sequence"][name] for row in rows if name in row.get("sequence", {})]
    if paired:
        counts = Counter()
        for row in paired:
            counts.update(row["counts"])
        seq = {"counts": dict(counts), "reports": len(paired),
               "stats": _distributions(row["stats"] for row in paired)}
        for cohort in ("late", "ontime"):
            if counts[cohort + "_pairs"]:
                seq[cohort + "_wait_pct"] = round(100 * counts[cohort + "_waits"] / counts[cohort + "_pairs"], 2)
        result["sequence"] = seq
    cadence = [row["cadence"][name] for row in rows if name in row.get("cadence", {})]
    if cadence:
        maximum = ("run", "gap_p95_us", "gap_p99_us", "max_gap_us", "first_extra_ms", "recovery_ms")
        c = {k: (max if k in maximum else sum)(r[k] for r in cadence) for k in cadence[0]}
        if name == "all":
            c["menu_ms"] = sum(row.get("menu_ms", 0) for row in rows)
        if c["game_ms"]:
            c["useful_fps"] = round(c["useful"] * 1000 / c["game_ms"], 2)
            for key in ("over25", "over33"):
                c[key + "_per_min"] = round(c[key] * 60000 / c["game_ms"], 2)
        if c["eligible"]:
            c["target_window_pct"] = round(100 * c["target"] / c["eligible"], 2)
        for i in range(4):
            n = c[f"gpu_count{i}"]
            if n:
                c[f"gpu_mean_ms{i}"] = round(c[f"gpu_total_us{i}"] / (1000 * n), 3)
        c["display_fps"] = None
        result["cadence"] = c
    measured = [row for row in rows if "pacing" in row and name in row["cadence"]]
    if measured:
        p = Counter()
        for row in measured:
            for key, band in row["pacing"]["bands"].items():
                if name in ("all", key):
                    p.update(band)
        detail = dict(p)
        for key, count in (("real_extra", "real_extra"), ("extra_real", "extra_real"),
                           ("prepare", "predictions"), ("completion", "predictions")):
            if p[count]:
                detail[key + "_mean_ms"] = round(p[key + "_us"] / (1000 * p[count]), 3)
        detail["reports"] = len(measured)
        detail["eligible"] = sum(row["cadence"][name]["eligible"] for row in measured)
        if detail["eligible"]:
            detail["ge58_pct"] = round(100 * p["ge58"] / detail["eligible"], 2)
        result["pacing"] = detail
    return {"diagnostics": result}


def _band(rows, name):
    values = [row["by_fps"][name] for row in rows]
    return {"reports": len(rows), "samples": sum(row["real_fps"]["n"] for row in values),
            "stats": _distributions(values), **_diagnostics(rows, name)}


def _profile(row):
    n = row["samples"]

    def unique(key):
        return next((label for label, count in row[key].items() if count == n), "mixed")

    def enabled(key):
        count = row["on"][key]
        return "on" if count == n else "off" if count == 0 else "mixed"

    # Requested settings can differ from the active Vulkan mode and confirmed Gamescope state.
    launch = row.get("pacing", {})
    return (unique("fsr"), enabled("predict_30"), unique("size"), enabled("dxvk_low_latency"),
            enabled("vkd3d_low_latency"), launch.get("real_cap", -1),
            launch.get("dxvk_queue", 0), launch.get("vkd3d_queue", 0))


def _version(rows):
    result = _snapshot(rows)
    result["stats"] = _distributions(row["stats"] for row in rows)
    result.update(_diagnostics(rows, "all"))
    bands = defaultdict(list)
    groups = defaultdict(list)
    for row in rows:
        for band in row["by_fps"]:
            bands[band].append(row)
        groups[_profile(row)].append(row)
    result["by_fps"] = {name: _band(samples, name) for name, samples in sorted(bands.items())}
    result["profiles"] = []
    states = ("unknown", "requested", "preserved", "off")
    for (fsr, real_first, size, dxvk, vkd3d, cap, dx, vk), group in sorted(groups.items()):
        # Never assign a report's pressure counts to just its 30 fps samples.
        near = [row for row in group if "28to33" in row["by_fps"]]
        profile = {"fsr": fsr, "real_first_requested": real_first, "size": size,
                   "dxvk_short_queue_requested": dxvk, "vkd3d_short_queue_requested": vkd3d,
                   "real_cap": cap if cap >= 0 else None, "dxvk_launch": states[dx], "vkd3d_launch": states[vk],
                   "near_30": _band(near, "28to33")}
        profile.update(_diagnostics(group, "all"))
        counts = _snapshot(group)
        profile.update({key: counts[key] for key in ("reports", "samples", "mode", "pressure", "totals")})
        result["profiles"].append(profile)
    return result


def analyze(reports):
    """Summarize already validated reports once by ID, without copying IDs into the result.

    Count fields refer to sampled layer status windows. Timings such as display_p95_ms
    summarize those windows' positive p95 observations. Missing observations are omitted.
    Near 30 covers [28, 33) real fps. A mixed profile has no per-sample attribution.
    """
    versions = defaultdict(list)
    seen = set()
    duplicates = 0
    samples = 0
    for report in reports:
        if report["id"] in seen:
            duplicates += 1
            continue
        seen.add(report["id"])
        versions[report["version"]].append(report["data"])
        samples += report["data"]["samples"]
    return {"reports": len(seen), "duplicates": duplicates, "samples": samples,
            "versions": {version: _version(rows) for version, rows in sorted(versions.items())}}
