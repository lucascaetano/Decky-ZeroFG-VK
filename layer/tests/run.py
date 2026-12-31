#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Runs test_game under the layer, with the Khronos validation layer between it and the driver.

    scripts/build-layer.sh --test
    layer/tests/run.py build/test [--validation DIR] [--icd FILE] [--x11] [--only NAME|deck] [--time-scale N]

DIR holds VkLayer_khronos_validation.json; FILE is a driver's ICD manifest (lavapipe's by default).
"""

import argparse
import csv
import json
import os
import re
import statistics
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

REFRESH = 60.0
VARIABLE_RATES = [37, 44, 52, 34, 30, 47, 60, 39, 30, 41]
VARIABLE_OPTIONS = ["--vary", "--fps", ",".join(map(str, VARIABLE_RATES)), "--srgb", "--present-id"]
VARIABLE_CHECKS = {"ratio": 60 / VARIABLE_RATES[-1], "target": 60, "fps": VARIABLE_RATES[-1],
                   "frames": 144 * len(VARIABLE_RATES), "segments": VARIABLE_RATES, "display": True}

# name, test_game options, layer settings, extra checks. x4 needs more than the pacer's 100 ms latency cap on a software driver.
CASES = [
    ("off", ["--fps", "60"], {"multiplier": 1}, {"state": "passthrough"}),
    ("x2", ["--fps", "30"], {"multiplier": 2}, {"ratio": 2, "motion": True}),
    ("x3", ["--fps", "20"], {"multiplier": 3}, {"ratio": 3}),
    ("x4", ["--fps", "15"], {"multiplier": 4}, {"ratio": 4, "least": 0.6}),
    ("x2-srgb", ["--fps", "30", "--srgb"], {"multiplier": 2}, {"ratio": 2, "motion": True}),
    ("x2-10bit", ["--fps", "30", "--10bit"], {"multiplier": 2}, {"ratio": 2, "motion": True}),
    ("x2-compat", ["--fps", "30"], {"multiplier": 2, "compat": 1}, {"ratio": 2, "motion": True}),
    ("x2-mailbox", ["--fps", "30", "--mailbox"], {"multiplier": 2}, {"ratio": 2}),
    ("x2-worker", ["--fps", "30", "--worker"], {"multiplier": 2}, {"ratio": 2}),
    ("x2-resize", ["--fps", "30", "--resize", "--size", "640x360"], {"multiplier": 2}, {"ratio": 2, "least": 0.6, "settled": False}),
    ("x2-display", ["--fps", "30"], {"multiplier": 2}, {"ratio": 2, "display": True}),
    ("x2-present-id", ["--fps", "30", "--present-id"], {"multiplier": 2}, {"ratio": 2, "display": True}),
    ("x2-present-id2", ["--fps", "30", "--present-id2"], {"multiplier": 2}, {"ratio": 2, "display": True}),
    ("x2-lost", ["--fps", "30", "--present-id2"], {"multiplier": 2}, {"ratio": 2, "least": 0.6, "settled": False, "lost": 90}),
    # What the system says of the refresh is wrong: the layer has to find the display's.
    ("x2-measured", ["--fps", "30", "--present-id2"], {"multiplier": 2, "refresh_hz": 0},
     {"ratio": 2, "display_hz": 90, "system_hz": 60, "refresh": 90, "settled": False, "frames": 210}),
    ("x2-unknown", ["--fps", "30"], {"multiplier": 2, "refresh_hz": 0},
     {"ratio": 2, "display_hz": 60, "refresh": 60, "settled": False, "frames": 210}),
    # The system's number is rounded: the decimals come from the display, while it plays.
    ("x2-decimals", ["--fps", "30", "--present-id2"], {"multiplier": 2, "refresh_hz": 0},
     {"ratio": 2, "display_hz": 59.7, "system_hz": 60, "refresh": 59.7, "exact": 0.05, "settled": False, "frames": 420}),
    # On 90 Hz a game of about 35 fps goes to 30 x3; on 60 Hz one of 60 needs nothing.
    ("auto", ["--fps", "35", "--present-id2"], {"auto": 1, "refresh_hz": 0},
     {"ratio": 3, "least": 0.6, "display_hz": 90, "system_hz": 60, "refresh": 90, "fps": 30, "settled": False, "frames": 330}),
    ("auto-saver", ["--fps", "60"], {"auto": 1, "saver": 1}, {"ratio": 2, "least": 0.6, "fps": 30, "settled": False, "frames": 330}),
    ("auto-native", ["--fps", "60"], {"auto": 1}, {"state": "native", "frames": 700}),
    # Dynamic 60: the panel clock, the real frame rate and the target are three distinct values.
    *((f"deck-cap-{limit}", ["--fps", "0", "--present-id2"],
       {"deck_60": 1, "predict_30": 1, "deck_real_cap": limit, "fps_cap": 24},
       {"ratio": 60 / limit, "target": 60, "fps": limit, "frames": limit * 8, "display": True,
        "mode": "predict", "least": 0.95}) for limit in (30, 40)),
    # A short GPU pass can finish behind other work. 27 ms crosses the
    # next 40 fps real, but remains well inside the two-refresh stall guard.
    *((f"deck-cap-tail-{limit}", ["--fps", "0", "--present-id2"],
       {"deck_60": 1, "predict_30": 1, "deck_real_cap": limit},
       {"ratio": 60 / limit, "target": 60, "fps": limit, "frames": limit * 8, "display": True,
        "mode": "predict", "least": 0.95, "tail_ms": 27}) for limit in (30, 40)),
    ("deck-cap-burst-30", ["--fps", "0", "--present-id2"],
     {"deck_60": 1, "predict_30": 1, "deck_real_cap": 30},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 240, "display": True,
      "mode": "predict", "tail_ms": 27, "tail_burst": True, "least": 0.92}),
    # No second extra to make up for missing inputs. With a source below
    # the cap, 26+26 is the physical ceiling even on a 60 Hz display.
    ("deck-cap-dip-26", ["--fps", "26", "--present-id2"],
     {"deck_60": 1, "predict_30": 1, "deck_real_cap": 30},
     {"ratio": 2, "target": 60, "fps": 26, "frames": 208, "display": True,
      "mode": "predict", "tail_ms": 27, "least": 0.93, "output": 52}),
    ("deck-44-lcd", ["--fps", "44", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 60 / 44, "target": 60, "fps": 44, "frames": 264, "display": True, "tail_ms": 19, "mode": "predict"}),
    ("deck-60-slot", ["--fps", "44", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 60 / 44, "target": 60, "fps": 44, "frames": 264, "display": True, "slot": True, "mode": "predict"}),
    ("deck-44-oled", ["--fps", "44", "--present-id2"], {"deck_60": 1, "predict_30": 1, "refresh_hz": 0},
     {"ratio": 60 / 44, "target": 60, "fps": 44, "frames": 264, "display_hz": 90, "system_hz": 90, "tail_ms": 19,
      "mode": "predict"}),
    ("deck-44-switch", ["--fps", "44,40,48,42,46,44"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 60 / 44, "target": 60, "fps": 44, "frames": 780, "segments": [44, 40, 48, 42, 46, 44],
      "mode": "predict"}),
    *((f"deck-ticks-{rate}", ["--fps", str(rate), "--ticks", "--present-id2"], {"deck_60": 1, "predict_30": 1},
       {"ratio": 60 / rate, "target": 60, "fps": rate, "frames": rate * 8, "display": True, "mode": "predict",
        "least": 0.95}) for rate in (38, 40, 45)),
    ("deck-alternate-40", ["--fps", "40", "--alternate", "--present-id2"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 1.5, "target": 60, "fps": 40, "frames": 320, "display": True, "mode": "predict", "least": 0.95}),
    ("deck-varying", VARIABLE_OPTIONS, {"deck_60": 1, "predict_30": 1}, {**VARIABLE_CHECKS, "mode": "predict"}),
    ("deck-varying-recover", VARIABLE_OPTIONS, {"deck_60": 1, "predict_30": 1},
     {**VARIABLE_CHECKS, "spike": True, "mode": "predict"}),
    ("deck-varying-cost", ["--fps", "37,34,39,36,41", "--vary", "--present-id2"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 60 / 41, "target": 60, "fps": 41, "frames": 800, "segments": [37, 34, 39, 36, 41],
      "display": True, "spike": True, "margin": True, "mode": "predict"}),
    ("deck-recover-44", ["--fps", "44", "--srgb", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 60 / 44, "target": 60, "fps": 44, "frames": 308, "display": True, "spike": True, "mode": "predict",
      "ahead": True}),
    ("deck-predict-35", ["--fps", "35", "--motion-test", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 60 / 35, "target": 60, "fps": 35, "frames": 245, "mode": "predict", "display": True, "reversal": True}),
    ("deck-predict-50", ["--fps", "50", "--worker", "--srgb", "--present-id2"],
     {"deck_60": 1, "predict_30": 1, "compat": 1},
     {"ratio": 1.2, "target": 60, "fps": 50, "frames": 350, "mode": "predict", "display": True, "ahead": True}),
    ("deck-predict-55-oled", ["--fps", "55", "--present-id2"], {"deck_60": 1, "predict_30": 1, "refresh_hz": 90},
     {"ratio": 60 / 55, "target": 60, "fps": 55, "frames": 440, "mode": "predict", "display_hz": 90, "ahead": True}),
    ("deck-predict-59", ["--fps", "59", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 60 / 59, "target": 60, "fps": 59, "frames": 708, "mode": "predict", "display": True}),
    ("deck-predict-native", ["--fps", "60"], {"deck_60": 1, "predict_30": 1},
     {"state": "native", "mode": "native", "target": 60, "fps": 60, "frames": 240}),
    ("deck-no-pipeline-59", ["--fps", "59"], {"deck_60": 1, "predict_30": 1},
     {"state": "native", "mode": "native", "target": 60, "fps": 59, "frames": 354, "no_prediction": True}),
    ("deck-no-pipeline-44", ["--fps", "44"], {"deck_60": 1, "predict_30": 1},
     {"mode": "fill", "ratio": 60 / 44, "target": 60, "fps": 44, "frames": 308, "motion": True, "no_prediction": True}),
    ("deck-recover-30", ["--fps", "30", "--present-id2"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 210, "display": True, "mode": "predict", "spike": True, "ahead": True}),
    ("deck-recover-hud", ["--fps", "30", "--motion-test"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 210, "display_hz": 90, "mode": "predict", "spike": True, "reversal": True}),
    ("deck-lcd", ["--fps", "30"], {"deck_60": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "display": True, "motion": True}),
    ("deck-predict", ["--fps", "30"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "display": True, "mode": "predict", "ahead": True}),
    ("deck-predict-hud", ["--fps", "30", "--motion-test"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "mode": "predict", "reversal": True}),
    ("deck-predict-id", ["--fps", "30", "--present-id", "--worker"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "display": True, "mode": "predict", "ahead": True}),
    ("deck-predict-block", ["--fps", "30", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "display": True, "mode": "predict", "block": True}),
    ("deck-30-acquire", ["--fps", "30", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "display": True, "mode": "predict", "acquire": True}),
    ("deck-predict-hitch", ["--fps", "30", "--hitches"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 210, "mode": "predict", "hitches": 3}),
    ("deck-predict-oled", ["--fps", "30", "--present-id2"], {"deck_60": 1, "predict_30": 1, "refresh_hz": 0},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "display_hz": 90, "system_hz": 90, "refresh": 90,
      "mode": "predict", "ahead": True}),
    ("deck-predict-compat", ["--fps", "30", "--srgb"], {"deck_60": 1, "predict_30": 1, "compat": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "mode": "predict", "ahead": True}),
    ("deck-predict-10bit", ["--fps", "30", "--10bit"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "mode": "predict", "ahead": True}),
    ("deck-predict-lost", ["--fps", "30", "--present-id2"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 210, "mode": "predict", "lost": 90, "display_hz": 60}),
    ("deck-predict-lost-odd", ["--fps", "30", "--present-id"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 210, "mode": "predict", "lost": 91, "display_hz": 60}),
    ("deck-predict-overlay", ["--fps", "30", "--resize"], {"deck_60": 1, "predict_30": 1, "overlay": 2},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 240, "mode": "predict", "overlay": True}),
    ("deck-predict-switch", ["--fps", "30,45,30,60,20,30", "--worker"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 780, "mode": "predict", "segments": [30, 45, 30, 60, 20, 30]}),
    ("deck-predict-toggle", ["--fps", "30", "--present-id", "--worker"], {"deck_60": 1, "predict_30": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 360, "mode": "predict", "display": True, "toggle": True}),
    ("deck-oled", ["--fps", "40", "--present-id2"], {"deck_60": 1, "refresh_hz": 0},
     {"ratio": 1.5, "target": 60, "fps": 40, "frames": 240, "display_hz": 90, "system_hz": 90, "refresh": 90}),
    ("deck-unknown", ["--fps", "45", "--srgb"], {"deck_60": 1, "refresh_hz": 0},
     {"ratio": 4 / 3, "target": 60, "fps": 45, "frames": 270}),
    ("deck-10bit", ["--fps", "30", "--10bit"], {"deck_60": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "motion": True}),
    ("deck-low-hz", ["--fps", "30"], {"deck_60": 1, "refresh_hz": 40},
     {"ratio": 4 / 3, "target": 40, "fps": 30, "frames": 180}),
    ("deck-native", ["--fps", "0"], {"deck_60": 1, "refresh_hz": 90},
     {"state": "native", "mode": "native", "target": 60, "fps": 60, "frames": 240}),
    ("deck-slow", ["--fps", "20"], {"deck_60": 1},
     {"state": "native", "mode": "slow", "target": 60, "fps": 20, "frames": 80}),
    ("deck-switch", ["--fps", "30,40,60,20,45,30", "--worker"], {"deck_60": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 540, "segments": [30, 40, 60, 20, 45, 30]}),
    ("deck-overlay", ["--fps", "30"], {"deck_60": 1, "overlay": 2},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 180, "overlay": True, "motion": True}),
    ("deck-lost", ["--fps", "30", "--present-id2"], {"deck_60": 1},
     {"ratio": 2, "target": 60, "fps": 30, "frames": 210, "lost": 90}),
    ("deck-resize", ["--fps", "40", "--resize", "--size", "640x360"], {"deck_60": 1},
     {"ratio": 1.5, "target": 60, "fps": 40, "frames": 320}),
    # The overlay is on every picture that goes to the display, as it was drawn: the engine did not touch it.
    ("overlay", ["--fps", "30"], {"multiplier": 2, "overlay": 2}, {"ratio": 2, "motion": True, "overlay": True, "settled": False}),
    ("overlay-srgb", ["--fps", "30", "--srgb"], {"multiplier": 2, "overlay": 1}, {"ratio": 2, "overlay": True, "settled": False}),
    ("overlay-x4", ["--fps", "15"], {"multiplier": 4, "overlay": 2}, {"ratio": 4, "least": 0.5, "overlay": True, "settled": False}),
    ("overlay-native", ["--fps", "60"], {"auto": 1, "overlay": 2}, {"state": "native", "frames": 700, "overlay": True}),
    ("overlay-off", ["--fps", "60"], {"multiplier": 1, "overlay": 1}, {"state": "passthrough", "overlay": True}),
    ("x2-cap", ["--fps", "0"], {"multiplier": 2, "fps_cap": 30}, {"ratio": 2, "fps": 30}),
    ("x2-no-refresh", ["--fps", "30"], {"multiplier": 2, "refresh_hz": 0}, {"ratio": 2}),
    ("too-small", ["--fps", "60", "--size", "320x200"], {"multiplier": 2}, {"state": None}),
]

# The same fractional workloads must still work when the user turns
# real-first off, including delayed fences and reduced-flow recovery.
for name, options, settings, checks in list(CASES):
    if name.startswith(("deck-44-", "deck-varying")) or name == "deck-recover-44":
        expected = {**checks, "mode": "fill"}
        if expected.pop("ahead", False):
            expected["motion"] = True
        CASES.append((name + "-interp", options, {**settings, "predict_30": 0}, expected))


def box_edges(path):
    """Both edges of the scene's bright box, or (None, None)."""
    data = path.read_bytes()
    header, pixels = data.split(b"\n", 1)
    width, height = map(int, header.split()[1:3])
    row = height // 3 + 60
    reds = pixels[row * width * 3 : (row + 1) * width * 3 : 3]
    bright = [x for x, red in enumerate(reds) if red > 145]
    return (bright[0], bright[-1]) if bright else (None, None)


def check_motion(folder):
    """The box moves 8 px per real frame, so half way between two of them it is 4 px off every real position."""
    # The first pairs are irregular (the game starts, the shaders compile).
    files = [path for i in range(4, 24) if (path := folder / f"gen{i}.ppm").exists()]
    edges = [box_edges(file)[0] for file in files]
    if len(edges) < 4 or None in edges:
        return f"no box in the generated frames: {edges}"
    offsets = [(edge - 40) % 8 for edge in edges]
    middle = statistics.median(offsets)
    if not 2 <= middle <= 6:
        return f"the generated box is not between the real ones: {offsets}"
    # The centre stays orange through interpolation. A raw packed copy on
    # only one side of the engine would interchange the red and blue channels.
    for file, left in zip(files, edges):
        header, pixels = file.read_bytes().split(b"\n", 1)
        width, height = map(int, header.split()[1:3])
        at = ((height // 3 + 60) * width + left + 60) * 3
        red, green, blue = pixels[at:at + 3]
        if red < 210 or not 125 <= green <= 245 or blue > 75:
            return f"{file.name} changed the box colour: {(red, green, blue)}"
    return None


def check_prediction(folder):
    """A moving box advances by eight pixels per pair. Require real forward progress, not a repeat."""
    offsets = []
    for i in range(4, 46):
        source = folder / f"source{i}.ppm"
        if not source.exists():
            continue
        current = box_edges(source)
        future = box_edges(folder / f"gen{i}.ppm")
        if None in current or None in future:
            return f"missing predicted box at pair {i}"
        offsets.append(tuple(b - a for a, b in zip(current, future)))
    if len(offsets) < 15 or any(not 2 <= statistics.median(edge) <= 6 for edge in zip(*offsets)):
        return f"prediction did not move past the current frame: {offsets}"
    if sum(1 <= l <= 7 and 1 <= r <= 7 and abs(l - r) <= 2 for l, r in offsets) < 0.7 * len(offsets):
        return f"unstable prediction: {offsets}"


def check_reversal(folder):
    """Test both directions and reject a stale object after a cut or damage to the fixed HUD."""
    motion = {-8: [], 8: []}
    hold = []
    cuts = []
    hud = []
    for i in range(48):
        source = folder / f"source{i}.ppm"
        if not source.exists():
            continue
        # A skipped frame or GPU cooldown breaks continuity between dumps.
        # Use the previous real image actually read by this prediction.
        prior = folder / f"previous{i}.ppm"
        if not prior.exists():
            return f"missing prediction input at pair {i}"
        previous, _ = box_edges(prior)
        predicted = folder / f"gen{i}.ppm"
        left, right = box_edges(source)
        next_left, next_right = box_edges(predicted)
        header, pixels = predicted.read_bytes().split(b"\n", 1)
        width, height = map(int, header.split()[1:3])
        for y in range(height // 3 + 10, height // 3 + 45):
            at = (y * width + 152) * 3
            hud.append(min(pixels[at:at + 6]))
        if left is None:
            cuts.append(next_left is None and max(pixels[:width * 3:3]) < 26)
        elif next_left is None:
            return f"the predicted object disappeared at pair {i}"
        elif previous is not None:
            delta = left - previous
            if delta in motion:
                motion[delta].append((next_left - left, next_right - right))
            elif not delta:
                hold.append(max(abs(next_left - left), abs(next_right - right)))
    for delta, pairs in motion.items():
        if len(pairs) < 5 or any(abs(statistics.median(edge) - delta / 2) > 1 for edge in zip(*pairs)):
            return f"wrong direction after {delta}px motion: {pairs}"
    if len(hold) < 2 or max(hold) > 1 or not cuts or not all(cuts):
        return f"motion while stopped {hold} or ghost after cut {cuts}"
    if min(hud) < 246:
        return f"the stationary HUD moved or faded (minimum channel {min(hud)})"


def check_overlay(folder, generated):
    """The text's box is in the top right corner of the dumped pictures, in its own three colours and no other."""
    # Nothing is drawn before the first second is over.
    kinds = {"shown": sorted(folder.glob("shown*.ppm"))}
    if generated:
        kinds["gen"] = [file for file in (folder / f"gen{i}.ppm" for i in range(36, 48)) if file.exists()]
    margin, height = 4, 13  # dots, of one pixel at this size
    allowed = {(10, 18, 31), (242, 242, 242), (46, 212, 191)}
    for kind, files in kinds.items():
        if len(files) < 4:
            return f"only {len(files)} pictures of the kind {kind!r}"
        for file in files:
            header, pixels = file.read_bytes().split(b"\n", 1)
            width = int(header.split()[1])

            def at(x, y):
                return tuple(pixels[(y * width + x) * 3 : (y * width + x) * 3 + 3])

            left = right = width - margin
            while left and at(left - 1, margin) == (10, 18, 31):
                left -= 1
            if right - left < 6 * 6:
                return f"{file.name}: no box, {at(right - 1, margin)} in the corner"
            colours = Counter(at(x, y) for y in range(margin, margin + height) for x in range(left, right))
            if set(colours) - allowed or colours[242, 242, 242] < 40:
                return f"{file.name}: the box is not as it was drawn: {colours.most_common(6)}"
            if generated and not colours[46, 212, 191]:
                return f"{file.name}: the shown fps are missing"
            if at(right, margin) == (10, 18, 31) or at(right - 1, margin + height) == (10, 18, 31):
                return f"{file.name}: the box is too big"
    return None


def check_pacing(folder, target=None):
    """How evenly the outputs are planned, and how late the present thread is by its own fault, in ms.

    A software driver's vkQueuePresentKHR blocks while its one queue works, so the time since the last one returned is not
    the thread's.
    """
    with open(folder / "presents.csv", newline="") as file:
        rows = [[int(value) / 1e6 for value in row[:4]] for row in csv.reader(file)][30:]
    if len(rows) < 10:
        return "no presents"
    # Deck traces contain submission deadlines. The other profiles plan scanouts.
    if target:
        rows = [row for row in rows if row[1]]
        if len(rows) < 10:
            return "not enough scheduled Deck presents"
    period = 0 if target else 1000 / REFRESH
    gaps = [b[1] - a[1] for a, b in zip(rows, rows[1:])]
    late = [b[0] - max(b[1] - period * 7 / 8, a[3]) for a, b in zip(rows, rows[1:])]
    return {"gap": statistics.median(gaps), "least": min(gaps), "late": sorted(late)[int(len(late) * 0.95)]}


def check_deck_trace(folder, target, segments, output, lost, block=False, hitches=0, predict=False, fps=None,
                     slot=False, cap=0):
    """Independently check the contract at the actual vkQueuePresentKHR call boundary."""
    with open(folder / "presents.csv", newline="") as file:
        rows = [list(map(int, row)) for row in csv.reader(file)]
    if len(rows) < 40:
        return "not enough Deck presents"
    cancelled = {}
    if (folder / "cancelled.csv").exists():
        with open(folder / "cancelled.csv", newline="") as file:
            for issue, late in csv.reader(file):
                if int(issue) in cancelled or late not in ("0", "1"):
                    return "invalid prediction cancellation"
                cancelled[int(issue)] = int(late)
    if block and sum(cancelled.values()) < 2:
        return "a blocked present did not cancel both stale predictions"
    if block and list(cancelled.values()).count(0) < 2:
        return "a missing spare image did not cancel both predictions"
    if len({row[4] for row in rows if row[2]}) != sum(row[2] for row in rows):
        return "a real frame was submitted twice"
    if slot:
        bypass = re.findall(r"deck: bypassed busy slot (\d+)", output)
        if output.count("TEST: injected busy slot") != 1 or len(bypass) != 1:
            return "expected one injected slot timeout and one bypass"
        matches = [i for i, row in enumerate(rows) if row[4] == int(bypass[0])]
        if len(matches) != 1 or matches[0] + 1 >= len(rows):
            return "busy slot lost its real frame or generated a partner"
        i = matches[0]
        current, fresh = rows[i:i + 2]
        if not current[2] or current[1] or current[5] or current[6]:
            return "busy slot did not pass the real frame through"
        if not fresh[2] or fresh[1] != fresh[4] or fresh[5] or fresh[6]:
            return "did not rebuild history with a direct real-only frame"
        if not all(any(row[6] and not row[2] for row in phase) for phase in (rows[:i], rows[i + 2:])):
            return "expected predictions before and after slot recovery"
    if hitches:
        reals = [row for row in rows if row[2]]
        gaps = [i for i in range(1, len(reals) - 1) if 55_000_000 < reals[i][4] - reals[i - 1][4] < 75_000_000]
        if len(gaps) < hitches:
            return "failed to produce the requested game hitches"
        for i in gaps:
            if reals[i][6] or any(not row[2] and row[4] == reals[i][4] for row in rows):
                return "generated across a long frame"
            if not reals[i + 1][6]:
                return "did not recover real-first order on the next stable pair"
    period = round(1e9 / target)
    ages = []
    last_real = 0
    intervals = []
    span = 0
    for i, (sent, due, real, returned, issued, finished, predicted, result) in enumerate(rows):
        if predicted and not predict:
            return "predicted with real-first disabled"
        if real:
            if issued <= last_real:
                return "real frames were reordered"
            prior, span = span, issued - last_real
            if last_real:
                intervals.append(span)
            last_real = issued
            if not finished and due and (due != issued or not predict):
                return "direct handoff without a matching real-first slot"
        if result < 0 and (not lost or result != -1000001004):  # VK_ERROR_OUT_OF_DATE_KHR
            return f"unexpected present result {result}"
        if sent < issued or returned < sent:
            return "inconsistent driver timestamps"
        if sent < finished or sent < due:
            return "frame sent before its fence or planned submission"
        if predicted and real:
            if result < 0:
                if i + 1 < len(rows) and rows[i + 1][4] == issued:
                    return "submitted a prediction after losing the swapchain"
                continue
            if due != issued or finished:
                return "the current frame waited for its prediction or a host fence"
            if issued in cancelled:
                if i + 1 < len(rows) and rows[i + 1][4] == issued:
                    return "a cancelled prediction was still presented"
                if not cancelled.pop(issued) and returned - sent >= period:
                    return "acquired a new image after the deadline"
                continue
            if i + 1 == len(rows) or rows[i + 1][2] or not rows[i + 1][6]:
                return "the real frame lost its predicted partner"
            if rows[i + 1][5] < returned:
                return "prediction finished before the real present returned"
            if not 13_500_000 <= span <= 40_000_000:
                # The 60 Hz exception requires 40 uninterrupted alternating
                # transitions ending on the short interval, never a hitch.
                history = intervals[-41:][::-1]
                if (target != 60 or len(history) != 41 or not 10_000_000 <= span < 13_500_000
                        or not all(10_000_000 <= dt < 17_000_000 for dt in history[::2])
                        or not all(33_000_000 <= dt <= 42_500_000 for dt in history[1::2])
                        or not 24_750_000 <= sum(history[:8]) // 8 <= 27_000_000):
                    return "predicted from an unsafe input interval"
            smooth = 13_500_000 <= prior <= 40_000_000 and abs(prior - span) <= 2_500_000
            delay = min(period, (span + prior) // 4 if smooth else span // 2)
            if target == 60 and cap and len(intervals) >= 8:
                recent = [min(50_000_000, dt) for dt in intervals[-8:]]
                mean = sum(recent) // 8
                if (cap == 30 and mean + 750_000 >= 2 * period and min(recent[-3:]) >= 30_000_000
                        and smooth and max(span, prior) <= 35_500_000):
                    late = max(0, sum(recent[-4:]) - 8 * period)
                    delay = period - min(900_000, late // 2)
                elif (cap == 40 and 24_500_000 <= mean <= 25_500_000
                      and all(22_000_000 <= dt <= 28_000_000 for dt in recent[-3:])):
                    delay = (50_000_000 - span) // 2
                elif cap == 40 and span < 17_000_000 and prior >= 33_000_000 and len(intervals) >= 41:
                    if (all(10_000_000 <= dt < 17_000_000 for dt in intervals[-41::2])
                            and all(33_000_000 <= dt <= 42_500_000 for dt in intervals[-40::2])):
                        delay = period
            deadline = issued + delay + min(sent - issued, delay // 4)
            if rows[i + 1][4] != issued or rows[i + 1][1] != deadline:
                return "wrong prediction deadline"
        elif predicted:
            if i == 0 or not rows[i - 1][2] or not rows[i - 1][6] or rows[i - 1][4] != issued:
                return "prediction before the real frame"
        elif not real:
            if i + 1 == len(rows) or not rows[i + 1][2] or rows[i + 1][4] != issued:
                return "generated frame without its real partner"
            if rows[i + 1][1] - due != period:
                return "generated frame did not reserve one tick for the real"
        elif due > issued + 2 * period:
            return "planned to queue a real frame for more than two ticks"
        if real and i >= len(rows) // 2:
            ages.append((sent - issued) / 1e6)
    if cancelled:
        return "unmatched prediction cancellation"
    if not ages:
        return "no real frames"
    if predict and fps and 30 < fps < 60 and not segments:
        tail = rows[len(rows) // 2:]
        reals = [row for row in tail if row[2]]
        predictions = [row for row in tail if row[6] and not row[2]]
        if not predictions or sum(not r[5] and r[1] == r[4] for r in reals) < 0.90 * len(reals):
            return f"real-first did not cover the fractional cadence at {fps} fps"
        if not any(not r[6] and not r[5] and r[1] == r[4] for r in reals):
            return f"no fast real-only slots at {fps} fps"
    transitions = []
    if segments:
        starts = [(int(line.split()[1]), int(line.split()[2])) for line in output.splitlines() if line.startswith("segment ")]
        if [fps for fps, _ in starts] != [*segments, 0]:
            return f"missing segment timestamps: {starts}"
        for (fps, start), (_, end) in zip(starts, starts[1:]):
            # Exclude the mode-change window, shader warm-up and the last boundary frame.
            low, high = start + (end - start) // 3, end - 20_000_000
            pairs = [row for row in rows if low <= row[4] < high]
            if not 30 <= fps < 60 and any(row[6] for row in pairs):
                return f"predicted outside the real-first band at {fps} fps"
            if fps in (60, 20):
                if any(not row[2] for row in pairs):
                    return f"generated during native segment at {fps} fps"
            else:
                real = sum(row[2] for row in pairs) * 1e9 / (high - low)
                rate = len(pairs) * 1e9 / (high - low)
                if abs(real - fps) > 3 or abs(rate - target) > 5:
                    return f"bad transition at {fps} fps: {real:.1f} -> {rate:.1f}"
                if predict and not any(row[6] and not row[2] for row in pairs):
                    return f"did not predict inside the {fps} fps segment"
                transitions.append(f"{real:.1f}->{rate:.1f}")
    return {"p50": statistics.median(ages), "p95": sorted(ages)[(95 * len(ages) - 1) // 100], "rates": transitions}


def check_display(folder):
    """With the simulated display: the share of its vsyncs that got a frame of their own once the pacing settled."""
    vsyncs = [int(line) for line in (folder / "display.csv").read_text().split()]
    tail = vsyncs[len(vsyncs) // 3 :]
    return len(tail) / (tail[-1] - tail[0] + 1)


def check_overlap(folder, minimum):
    """The next real can arrive before the previous prediction finishes."""
    with open(folder / "presents.csv", newline="") as file:
        rows = [list(map(int, row)) for row in csv.reader(file)]
    overlaps = []
    for before, after in zip(rows, rows[1:]):
        if before[2] or not before[6] or not after[2] or after[4] >= before[5]:
            continue
        if after[0] < before[3]:
            return "real overtook the previous prediction"
        if not after[5] and after[1] == after[4]:
            overlaps.append(after[0] - before[3])
    if len(overlaps) < minimum:
        return f"only {len(overlaps)} ordered real handoffs across outstanding predictions"
    if statistics.median(overlaps) > 2_000_000:
        return "delayed the real after the older prediction returned"


def summary(output):
    """The output with each kind of validation message once."""
    lines, seen = [], Counter()
    for line in output.splitlines():
        if line.startswith("VALIDATION: "):
            kind = line[12:].split(" detected")[0].split(". ")[0][:160]
            seen[kind] += 1
            if seen[kind] == 1:
                lines.append(line[:700])
        elif line.startswith(("[zerofg-vk]", "FAILED", "frames=")):
            lines.append(line)
    return "\n".join("    " + line for line in lines)


def run_toggle(command, env, folder, values, scale):
    """Toggle only prediction while the application, display and worker keep running."""
    status, config = folder / "status.json", folder / "game.conf"
    expected = ["predict", "fill", "predict"]
    observed = []
    last = None
    streak = 0
    with tempfile.TemporaryFile(mode="w+", encoding="utf-8") as log:
        with subprocess.Popen(command, env=env, cwd=folder, stdout=log, stderr=subprocess.STDOUT) as game:
            limit = time.monotonic() + 40 * scale
            try:
                while game.poll() is None and len(observed) < len(expected):
                    if time.monotonic() > limit:
                        raise TimeoutError("prediction toggle timed out")
                    time.sleep(0.05)
                    try:
                        with status.open() as file:
                            modified = os.fstat(file.fileno()).st_mtime_ns
                            if modified == last:
                                continue
                            last = modified
                            sample = json.load(file)
                    except FileNotFoundError:
                        continue
                    wanted = expected[len(observed)]
                    stable = (sample["state"] == "active" and sample["deck_mode"] == wanted
                              and sample["target_fps"] == 60 and abs(sample["real_fps"] - 30) < 2
                              and abs(sample["shown_fps"] - 60) < 4)
                    streak = streak + 1 if stable else 0
                    if streak < 2:
                        continue
                    observed.append(wanted)
                    streak = 0
                    if len(observed) < len(expected):
                        next_values = {**values, "predict_30": int(wanted == "fill")}
                        temporary = config.with_suffix(".tmp")
                        temporary.write_text("".join(f"{k}={v}\n" for k, v in next_values.items()))
                        temporary.replace(config)
                game.wait(timeout=40 * scale)
            finally:
                if game.poll() is None:
                    game.kill()
                    game.wait()
        log.seek(0)
        output = log.read()
    if observed != expected:
        output += f"\nFAILED live prediction transition: {observed}\n"
    return subprocess.CompletedProcess(command, game.returncode or int(observed != expected), output, "")


def run(case, args, game):
    name, options, settings, expect = case
    with tempfile.TemporaryDirectory(prefix="zerofg-") as temporary:
        folder = Path(temporary)
        config = folder / "game.conf"
        values = {"refresh_hz": REFRESH, **settings}
        config.write_text("".join(f"{key}={value}\n" for key, value in values.items()))
        env = {
            **os.environ,
            "VK_IMPLICIT_LAYER_PATH": str(game.parent),
            "VK_DRIVER_FILES": args.icd,
            "VK_ICD_FILENAMES": args.icd,
            "ZEROFG_VK": "1",
            "ZEROFG_CONFIG": str(config),
            "ZEROFG_STATUS": str(folder / "status.json"),
            "ZEROFG_DUMP": str(folder),
        }
        if expect.get("overlay"):
            env["ZEROFG_DUMP_PRESENTED"] = "1"
        if expect.get("no_prediction"):
            env["ZEROFG_TEST_NO_PREDICTION"] = "1"
        else:
            env.pop("ZEROFG_TEST_NO_PREDICTION", None)
        can_predict = values.get("predict_30") and not expect.get("no_prediction")
        if expect.get("ahead") or expect.get("reversal"):
            env["ZEROFG_DUMP_PAIR"] = "1"
        layers, paths = [], [str(game.parent / "explicit")]
        if args.validation:
            layers.append("VK_LAYER_KHRONOS_validation")
            paths.append(args.validation)
            env["VK_LAYER_VALIDATE_SYNC"] = "1"
        if "system_hz" in expect:
            (folder / "runtime.conf").write_text(f"refresh_hz={expect['system_hz']}\n")
            env["ZEROFG_RUNTIME"] = str(folder / "runtime.conf")
        if "display_hz" in expect:
            env["ZEROFG_FAKE_HZ"] = str(expect["display_hz"])
        if expect.get("lost"):
            env["ZEROFG_FAKE_LOST"] = str(expect["lost"])
        if expect.get("tail_ms"):
            env["ZEROFG_FAKE_FENCE_MS"] = str(expect["tail_ms"])
        if expect.get("tail_burst"):
            env["ZEROFG_FAKE_FENCE_BURST"] = "1"
        if expect.get("block"):
            env["ZEROFG_FAKE_BLOCK"] = "1"
        if expect.get("slot"):
            env["ZEROFG_FAKE_BUSY_SLOT"] = "1"
        if expect.get("acquire"):
            env["ZEROFG_FAKE_ACQUIRE"] = "1"
        else:
            env.pop("ZEROFG_FAKE_ACQUIRE", None)
        if expect.get("spike"):
            env["ZEROFG_FAKE_GPU_SPIKE"] = "1"
        if expect.get("margin"):
            env["ZEROFG_FAKE_GPU_MARGIN"] = "1"
            env["ZEROFG_FAKE_FENCE_MS"] = "19"
        if expect.get("display") or expect.get("lost") or "display_hz" in expect:
            layers.append("VK_LAYER_TEST_fake_display")
        env |= {"VK_LAYER_PATH": ":".join(paths), "VK_INSTANCE_LAYERS": ":".join(layers)}
        size = args.cap_size if name.startswith("deck-cap-") else "480x270"
        command = [str(game), "--frames", str(expect.get("frames", args.frames)), "--size", size,
                   *options, *(["--x11"] if args.x11 else [])]
        if expect.get("toggle"):
            done = run_toggle(command, env, folder, values, args.time_scale)
        else:
            done = subprocess.run(command, env=env, cwd=folder, capture_output=True, text=True, timeout=300 * args.time_scale)
        output = done.stdout + done.stderr
        if args.verbose:
            print(output)
        if done.returncode == 77:
            return "skipped", output.strip().splitlines()[-1]
        problems = []
        if expect.get("acquire") and output.count("acquire probe passed:") != 1:
            problems.append(f"did not complete the acquire timeout probe\n{summary(output)}")
        if expect.get("no_prediction") and "ready:" not in output:
            problems.append("did not attempt to start the engine")
        if expect.get("lost") and "remade=1\n" not in output:
            problems.append("the game was not told that the swapchain was lost")
        if done.returncode != 0:
            problems.append(f"exit code {done.returncode}\n{summary(output)}")
        elif "VALIDATION: " in output:
            # The fake display validates game IDs independently of test_game.
            # Its diagnostics cannot change the process exit code.
            problems.append(f"display validation failed\n{summary(output)}")
        status_file = folder / "status.json"
        status = json.loads(status_file.read_text()) if status_file.exists() else {}
        state = expect.get("state", "active")
        if status.get("state") != state:
            problems.append(f"state {status.get('state')!r}, expected {state!r}: {status}\n{summary(output)}")
        note = ""
        if "target" in expect and not problems:
            if values.get("deck_real_cap") and status.get("fps_cap") != values["deck_real_cap"]:
                problems.append(f"wrong limit on real frames: {status}")
            if status.get("target_fps") != expect["target"] or status.get("deck_mode") != expect.get("mode", "fill"):
                problems.append(f"wrong Deck target or mode: {status}")
            if state == "native":
                note = f"{status['real_fps']} fps, {status['deck_mode']}"
                if abs(status["real_fps"] - expect["fps"]) > 2 or status["shown_fps"] != status["real_fps"]:
                    problems.append(f"native cap or frame count: {status}")
                if (folder / "gen0.ppm").exists():
                    problems.append("a native game generated frames")
        if state == "active" and not problems:
            note = f"{status['real_fps']} -> {status['shown_fps']} fps, skipped {status['skipped']}"
            # The validation layer on a software driver is too slow to hold a cadence: it checks correctness, the runs without
            # it check the pacing.
            paced = not args.validation
            if paced and status["shown_fps"] < status["real_fps"] * expect["ratio"] * expect.get("least", 0.75):
                problems.append(f"too few generated frames: {note}")
            if "refresh" in expect and abs(status["refresh_hz"] - expect["refresh"]) > expect.get("exact", 0.5):
                problems.append(f"the refresh is wrong: {status}\n{summary(output)}")
            if paced and "fps" in expect and abs(status["real_fps"] - expect["fps"]) > 2:
                problems.append(f"the cap does not hold: {note}")
            pacing = check_pacing(folder, expect.get("target"))
            if isinstance(pacing, str):
                problems.append(pacing)
            else:
                note += f", planned every {pacing['gap']:.1f} ms, {pacing['late']:.1f} ms late"
                wanted = 1000 / status["real_fps"] / expect["ratio"]
                if paced and not expect.get("target") and values["refresh_hz"] and expect.get("settled", True):
                    if abs(pacing["gap"] - wanted) > 2 or pacing["least"] <= 0 or pacing["late"] > 6:
                        problems.append(f"the pacing is off: {note} {pacing}")
            if "target" in expect:
                timing = check_deck_trace(folder, expect["target"], expect.get("segments"), output,
                                          expect.get("lost"), expect.get("block"), expect.get("hitches", 0),
                                          can_predict, expect.get("fps"), expect.get("slot"), values.get("deck_real_cap"))
                work, elapsed = status.get("generation_p95_ms", 0), status.get("completion_p95_ms", 0)
                note += f", generation p95 {work:.1f} ms, completion p95 {elapsed:.1f} ms"
                if status.get("deck_pressure") != "":
                    problems.append(f"stale pause reason: {status}")
                if expect.get("tail_ms") and (elapsed < expect["tail_ms"] or not 0 < work < elapsed):
                    problems.append(f"failed to separate GPU work from the delayed fence: {status}")
                if expect.get("tail_ms") and "deck: paused" in output:
                    problems.append(f"an earlier pause was hidden by the last window\n{summary(output)}")
                if expect.get("spike"):
                    if not status.get("reduced_flow") or output.count("reduced motion grid active") != 1:
                        problems.append(f"failed to switch motion grids once after overload\n{summary(output)}")
                    if status["width"] != 480 or status["height"] != 270:
                        problems.append(f"changed resolution during recovery: {status}")
                elif expect.get("tail_ms") and status.get("reduced_flow"):
                    problems.append("downgraded the motion grid just for slow fence notification")
                if expect.get("margin"):
                    if abs(work - 18) > 0.1 or elapsed < 19:
                        problems.append(f"failed to deliver the sustained 18 ms workload: {status}")
                    if output.count("deck: paused") != 1:
                        problems.append(f"expected only the initial overload pause\n{summary(output)}")
                if isinstance(timing, str):
                    problems.append(timing)
                else:
                    note += f", real submit p50 {timing['p50']:.1f} ms, p95 {timing['p95']:.1f} ms"
                    if timing["rates"]:
                        note += ", segments " + " ".join(timing["rates"])
                if expect.get("tail_burst") or name == "deck-cap-tail-40":
                    if problem := check_overlap(folder, 3 if expect.get("tail_burst") else 40):
                        problems.append(problem)
                if status.get("submit_p95_ms", 0) <= 0 or status["multiplier"] != 2:
                    problems.append(f"wrong telemetry: {status}")
                if status.get("return_p95_ms", 0) < status.get("submit_p95_ms", 0):
                    problems.append(f"invalid driver return time: {status}")
                if not 0 <= status.get("hold_p95_ms", -1) <= status.get("submit_p95_ms", 0):
                    problems.append(f"invalid post-fence hold: {status}")
                direct, predictions = status.get("direct_reals", -1), status.get("predicted_frames", -1)
                if direct < 0 or predictions < 0 or (not can_predict and (direct or predictions)):
                    problems.append(f"invalid real-first counts: {status}")
                # At 59 fps an entire report may fall between predictions.
                if expect.get("mode") == "predict" and (not direct or (expect.get("fps", 60) <= 50 and not predictions)):
                    problems.append(f"no real-first activity: {status}")
                if paced and abs(status["shown_fps"] - expect.get("output", expect["target"])) > 4:
                    problems.append(f"missed output target: {status}")
                if (expect.get("display") or "display_hz" in expect) and status.get("display_p95_ms", 0) <= 0:
                    problems.append(f"no presentation feedback: {status}")
            if expect.get("display"):
                if "vsync feedback yes" not in output:
                    problems.append(f"the layer does not hear from the display\n{summary(output)}")
                share = check_display(folder)
                note += f", {share:.0%} of the vsyncs"
                if paced and share < 0.85:
                    problems.append(f"the display missed frames: {note}")
            if expect.get("motion") and (problem := check_motion(folder)):
                problems.append(problem)
            if expect.get("ahead") and (problem := check_prediction(folder)):
                problems.append(problem)
            if expect.get("reversal") and (problem := check_reversal(folder)):
                problems.append(problem)
        if expect.get("overlay") and (problem := check_overlay(folder, state == "active")):
            problems.append(problem)
        for kept in ("gen10", "gen40", "shown10", "source10", "source40"):
            if args.keep and (folder / f"{kept}.ppm").exists():
                Path(args.keep).mkdir(parents=True, exist_ok=True)
                (Path(args.keep) / f"{name}-{kept}.ppm").write_bytes((folder / f"{kept}.ppm").read_bytes())
        if args.keep:
            Path(args.keep).mkdir(parents=True, exist_ok=True)
            for trace in ("presents.csv", "display.csv", "cancelled.csv", "status.json"):
                if (folder / trace).exists():
                    (Path(args.keep) / f"{name}-{trace}").write_bytes((folder / trace).read_bytes())
        return ("FAILED", "\n".join(problems)) if problems else ("ok", note)


def run_launcher(args, game):
    """A launcher's window that stays open behind the game: it stops generating, and starts again when the game is gone."""
    with tempfile.TemporaryDirectory(prefix="zerofg-") as temporary:
        folder = Path(temporary)
        (folder / "game.conf").write_text(f"refresh_hz={REFRESH}\nmultiplier=2\n")
        env = {
            **os.environ,
            "VK_IMPLICIT_LAYER_PATH": str(game.parent),
            "VK_DRIVER_FILES": args.icd,
            "ZEROFG_VK": "1",
            "ZEROFG_CONFIG": str(folder / "game.conf"),
            "ZEROFG_STATUS": str(folder / "status.json"),
        }

        def start(size, frames):
            command = [str(game), "--frames", str(frames), "--fps", "30", "--size", size, *(["--x11"] if args.x11 else [])]
            return subprocess.Popen(command, env=env, cwd=folder, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)

        launcher = start("480x270", 390)
        time.sleep(3 * args.time_scale)
        bigger = start("640x360", 150)
        time.sleep(3.5 * args.time_scale)
        widths = set()
        while bigger.poll() is None:
            widths.add(json.loads((folder / "status.json").read_text())["width"])
            time.sleep(0.1)
        said, game_said = launcher.communicate()[0], bigger.communicate()[0]
        last = json.loads((folder / "status.json").read_text())
        problems = []
        if "left to the bigger window" not in said or "left to the bigger" in game_said:
            problems.append("the wrong window generates")
        if widths != {640}:
            problems.append(f"the status is not the game's alone: {widths}")
        if (last["width"], last["state"]) != (480, "active"):
            problems.append(f"the launcher did not start again: {last}")
        if problems:
            return "FAILED", "\n".join([*problems, summary(said), summary(game_said)])
        return "ok", ""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("build", type=Path)
    parser.add_argument("--validation")
    parser.add_argument("--icd", default="/usr/share/vulkan/icd.d/lvp_icd.json")
    parser.add_argument("--x11", action="store_true")
    parser.add_argument("--cap-size", choices=["480x270", "1152x720", "1280x800"], default="480x270",
                        help="scene size for deck-cap-* limiter cases only")
    parser.add_argument("--only", choices=["deck", "launcher", *(c[0] for c in CASES)])
    parser.add_argument("--time-scale", type=int, default=1, choices=range(1, 9),
                        help="wall seconds per simulated second on slow Vulkan drivers (test builds only)")
    parser.add_argument("--frames", type=int, default=120)
    parser.add_argument("--keep", help="copy a few frames, timing traces and status here")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()
    os.environ["ZEROFG_TEST_TIME_SCALE"] = str(args.time_scale)
    if args.time_scale != 1:
        print(f"Simulated time: {args.time_scale} wall seconds per second. All rates and delays below are simulated.", flush=True)
    if args.keep:
        Path(args.keep).mkdir(parents=True, exist_ok=True)
        (Path(args.keep) / "time-scale.txt").write_text(f"Wall seconds per simulated second: {args.time_scale}\n")
    failed = 0
    for case in CASES:
        if args.only and case[0] != args.only and not (args.only == "deck" and case[0].startswith("deck-")):
            continue
        result, note = run(case, args, (args.build / "test_game").resolve())
        failed += result == "FAILED"
        print(f"{result:8}{case[0]:24}{note}", flush=True)
    if args.only in (None, "launcher"):
        result, note = run_launcher(args, (args.build / "test_game").resolve())
        failed += result == "FAILED"
        print(f"{result:8}{'launcher':24}{note}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
