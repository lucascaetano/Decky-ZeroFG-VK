#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Live reload and focus test in an extracted DeckFG-Teste directory, Linux/X11 only.
Run the same script against both production libraries. No Steam or installed profiles.
"""
import argparse
import csv
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

STEPS = (("free", 0, False), ("40", 40, False), ("menu", 40, True),
         ("resume", 40, False), ("30", 30, False), ("free-again", 0, False))


def exercise(folder, version, writer):
    with tempfile.TemporaryDirectory(prefix="deck-cap-") as tmp:
        work = Path(tmp)
        config, menu, status = (work / x for x in ("scene.conf", "menu.conf", "status.json"))
        env = {k: v for k, v in os.environ.items() if not k.startswith("ZEROFG_")}
        env.update(VK_LAYER_PATH=str(folder / "camada"), VK_INSTANCE_LAYERS="VK_LAYER_ZEROFG_frame_generation_decktest",
                   ZEROFG_CONFIG=str(config), ZEROFG_MENU=str(menu), ZEROFG_STATUS=str(status))

        def configure(cap):
            new = work / "new.conf"
            new.write_text(f"enabled=1\ndeck_60=1\npredict_30=1\nrefresh_hz=60\noverlay=0\ndeck_real_cap={cap}\n")
            new.replace(config)

        configure(0)
        command = [str(folder / "scene"), "--x11", "--frames", "3000", "--fps", "90", "--size", "480x270"]
        with subprocess.Popen(command, env=env, cwd=work, stdout=subprocess.DEVNULL) as game:
            try:
                last = None
                for stage, cap, paused in STEPS:
                    configure(cap)
                    start = time.monotonic()
                    good = 0
                    while time.monotonic() - start < 6:
                        if game.poll() is not None:
                            raise RuntimeError(f"scene exited during {stage}")
                        deadline = time.monotonic_ns() + 1_500_000_000 if paused else 0
                        new = work / "new.menu"
                        new.write_text(f"menu_until_ns={deadline}\n")
                        new.replace(menu)
                        time.sleep(.15)
                        if not status.exists():
                            continue
                        with status.open() as f:
                            stamp = os.fstat(f.fileno()).st_mtime_ns
                            row = json.load(f)
                        if stamp == last:
                            continue
                        last = stamp
                        elapsed = time.monotonic() - start
                        cadence = row.get("cadence", {})
                        if row["pid"] != game.pid:
                            raise RuntimeError("unexpected status origin")
                        settled = elapsed >= 2
                        writer.writerow([version, stage, round(elapsed, 3), int(settled), row["real_fps"], row["shown_fps"],
                                         row["deck_mode"], int(row["menu_suspended"]), row["predicted_frames"],
                                         cadence.get("repeats"), cadence.get("over25"), cadence.get("over33"),
                                         row.get("submit_p95_ms"), row.get("generation_p95_ms")])
                        if settled:
                            if (row["menu_suspended"] != paused or row["fps_cap"] != (cap or 60)
                                    or (paused and row["predicted_frames"])):
                                raise RuntimeError(f"wrong menu state, cap or prediction during {stage}")
                            good += 1
                    if good < 2:
                        raise RuntimeError(f"too few complete windows during {stage}")
            finally:
                if game.poll() is None:
                    game.terminate()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("folders", type=Path, nargs="+", help="one directory per version, containing scene and camada")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow("version,stage,seconds,settled,real_fps,driver_fps,mode,menu,predictions,repeats,over25,over33,submit_p95_ms,gpu_p95_ms".split(","))
    for folder in args.folders:
        exercise(folder.resolve(), folder.name, writer)
