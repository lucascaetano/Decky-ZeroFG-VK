# SPDX-License-Identifier: Apache-2.0
"""Offline analysis of validated, de-identified schema 1 reports."""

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


def _band(rows):
    return {"reports": len(rows), "samples": sum(row["real_fps"]["n"] for row in rows),
            "stats": _distributions(rows)}


def _profile(row):
    n = row["samples"]

    def unique(key):
        return next((label for label, count in row[key].items() if count == n), "mixed")

    def enabled(key):
        count = row["on"][key]
        return "on" if count == n else "off" if count == 0 else "mixed"

    # Requested settings can differ from the active Vulkan mode and confirmed Gamescope state.
    return unique("fsr"), enabled("predict_30"), unique("size"), enabled("dxvk_low_latency")


def _version(rows):
    result = _snapshot(rows)
    result["stats"] = _distributions(row["stats"] for row in rows)
    bands = defaultdict(list)
    groups = defaultdict(list)
    for row in rows:
        for band, stats in row["by_fps"].items():
            bands[band].append(stats)
        groups[_profile(row)].append(row)
    result["by_fps"] = {name: _band(samples) for name, samples in sorted(bands.items())}
    result["profiles"] = []
    for (fsr, real_first, size, dxvk), group in sorted(groups.items()):
        # Never assign a report's pressure counts to just its 30 fps samples.
        near = [row["by_fps"]["28to33"] for row in group if "28to33" in row["by_fps"]]
        profile = {"fsr": fsr, "real_first_requested": real_first, "size": size,
                   "dxvk_short_queue_requested": dxvk, "near_30": _band(near)}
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
