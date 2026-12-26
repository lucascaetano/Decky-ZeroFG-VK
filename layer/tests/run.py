#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Runs test_game under the layer, with the Khronos validation layer between it and the driver.

    scripts/build-layer.sh --test
    layer/tests/run.py build/test [--validation DIR] [--icd FILE] [--x11] [--only NAME]

DIR holds VkLayer_khronos_validation.json; FILE is a driver's ICD manifest (lavapipe's by default).
"""

import argparse
import csv
import json
import os
import statistics
import subprocess
import sys
import tempfile
import time
from collections import Counter
from pathlib import Path

REFRESH = 60.0

# name, test_game options, layer settings, extra checks. x4 needs more than the pacer's 100 ms latency cap on a software driver.
CASES = [
    ("off", ["--fps", "60"], {"multiplier": 1}, {"state": "passthrough"}),
    ("x2", ["--fps", "30"], {"multiplier": 2}, {"ratio": 2, "motion": True}),
    ("x3", ["--fps", "20"], {"multiplier": 3}, {"ratio": 3}),
    ("x4", ["--fps", "15"], {"multiplier": 4}, {"ratio": 4, "least": 0.6}),
    ("x2-srgb", ["--fps", "30", "--srgb"], {"multiplier": 2}, {"ratio": 2, "motion": True}),
    ("x2-10bit", ["--fps", "30", "--10bit"], {"multiplier": 2}, {"ratio": 2}),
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


def box_left(path):
    """The left edge of the scene's bright box in a dumped frame, or None."""
    data = path.read_bytes()
    header, pixels = data.split(b"\n", 1)
    width, height = map(int, header.split()[1:3])
    row = height // 3 + 60
    reds = pixels[row * width * 3 : (row + 1) * width * 3 : 3]
    return next((x for x, red in enumerate(reds) if red > 145), None)


def check_motion(folder):
    """The box moves 8 px per real frame, so half way between two of them it is 4 px off every real position."""
    # The first pairs are irregular (the game starts, the shaders compile).
    files = [folder / f"gen{i}.ppm" for i in range(4, 24)]
    edges = [box_left(file) for file in files if file.exists()]
    if len(edges) < 4 or None in edges:
        return f"no box in the generated frames: {edges}"
    offsets = [(edge - 40) % 8 for edge in edges]
    middle = statistics.median(offsets)
    if not 2 <= middle <= 6:
        return f"the generated box is not between the real ones: {offsets}"
    return None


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


def check_pacing(folder):
    """How evenly the outputs are planned, and how late the present thread is by its own fault, in ms.

    A software driver's vkQueuePresentKHR blocks while its one queue works, so the time since the last one returned is not
    the thread's.
    """
    with open(folder / "presents.csv", newline="") as file:
        rows = [[int(value) / 1e6 for value in row[:4]] for row in csv.reader(file)][30:]
    if len(rows) < 10:
        return "no presents"
    period = 1000 / REFRESH
    gaps = [b[1] - a[1] for a, b in zip(rows, rows[1:])]
    late = [b[0] - max(b[1] - period * 7 / 8, a[3]) for a, b in zip(rows, rows[1:])]
    return {"gap": statistics.median(gaps), "least": min(gaps), "late": sorted(late)[int(len(late) * 0.95)]}


def check_display(folder):
    """With the simulated display: the share of its vsyncs that got a frame of their own once the pacing settled."""
    vsyncs = [int(line) for line in (folder / "display.csv").read_text().split()]
    tail = vsyncs[len(vsyncs) // 3 :]
    return len(tail) / (tail[-1] - tail[0] + 1)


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
        if expect.get("display") or expect.get("lost") or "display_hz" in expect:
            layers.append("VK_LAYER_TEST_fake_display")
        env |= {"VK_LAYER_PATH": ":".join(paths), "VK_INSTANCE_LAYERS": ":".join(layers)}
        command = [str(game), "--frames", str(expect.get("frames", args.frames)), "--size", "480x270", *options, *(["--x11"] if args.x11 else [])]
        done = subprocess.run(command, env=env, cwd=folder, capture_output=True, text=True, timeout=300)
        output = done.stdout + done.stderr
        if args.verbose:
            print(output)
        if done.returncode == 77:
            return "skipped", output.strip().splitlines()[-1]
        problems = []
        if expect.get("lost") and "remade=1\n" not in output:
            problems.append("the game was not told that the swapchain was lost")
        if done.returncode != 0:
            problems.append(f"exit code {done.returncode}\n{summary(output)}")
        status_file = folder / "status.json"
        status = json.loads(status_file.read_text()) if status_file.exists() else {}
        state = expect.get("state", "active")
        if status.get("state") != state:
            problems.append(f"state {status.get('state')!r}, expected {state!r}: {status}\n{summary(output)}")
        note = ""
        if state == "active" and not problems:
            note = f"{status['real_fps']} -> {status['shown_fps']} fps, {status['gpu_ms']} ms, skipped {status['skipped']}"
            # The validation layer on a software driver is too slow to hold a cadence: it checks correctness, the runs without
            # it check the pacing.
            paced = not args.validation
            if paced and status["shown_fps"] < status["real_fps"] * expect["ratio"] * expect.get("least", 0.75):
                problems.append(f"too few generated frames: {note}")
            if "refresh" in expect and abs(status["refresh_hz"] - expect["refresh"]) > expect.get("exact", 0.5):
                problems.append(f"the refresh is wrong: {status}\n{summary(output)}")
            if paced and "fps" in expect and abs(status["real_fps"] - expect["fps"]) > 2:
                problems.append(f"the cap does not hold: {note}")
            pacing = check_pacing(folder)
            if isinstance(pacing, str):
                problems.append(pacing)
            else:
                note += f", planned every {pacing['gap']:.1f} ms, {pacing['late']:.1f} ms late"
                wanted = 1000 / status["real_fps"] / expect["ratio"]
                if paced and values["refresh_hz"] and expect.get("settled", True):
                    if abs(pacing["gap"] - wanted) > 2 or pacing["least"] <= 0 or pacing["late"] > 6:
                        problems.append(f"the pacing is off: {note} {pacing}")
            if expect.get("display"):
                if "vsync feedback yes" not in output:
                    problems.append(f"the layer does not hear from the display\n{summary(output)}")
                share = check_display(folder)
                note += f", {share:.0%} of the vsyncs"
                if paced and share < 0.85:
                    problems.append(f"the display missed frames: {note}")
            if expect.get("motion") and (problem := check_motion(folder)):
                problems.append(problem)
        if expect.get("overlay") and (problem := check_overlay(folder, state == "active")):
            problems.append(problem)
        for kept in ("gen10", "gen40", "shown10"):
            if args.keep and (folder / f"{kept}.ppm").exists():
                Path(args.keep).mkdir(parents=True, exist_ok=True)
                (Path(args.keep) / f"{name}-{kept}.ppm").write_bytes((folder / f"{kept}.ppm").read_bytes())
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
        time.sleep(3)
        bigger = start("640x360", 150)
        time.sleep(3.5)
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
    parser.add_argument("--only")
    parser.add_argument("--frames", type=int, default=120)
    parser.add_argument("--keep", help="copy one generated frame of each case here")
    parser.add_argument("--verbose", action="store_true")
    args = parser.parse_args()
    failed = 0
    for case in CASES:
        if args.only and case[0] != args.only:
            continue
        result, note = run(case, args, (args.build / "test_game").resolve())
        failed += result == "FAILED"
        print(f"{result:8}{case[0]:16}{note}", flush=True)
    if args.only in (None, "launcher"):
        result, note = run_launcher(args, (args.build / "test_game").resolve())
        failed += result == "FAILED"
        print(f"{result:8}{'launcher':16}{note}", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
