# SPDX-License-Identifier: Apache-2.0
"""The panel's refresh, from the properties gamescope keeps on its root window."""

import os
import re
import subprocess

XPROP = "/usr/bin/xprop"
_ATOMS = ("GAMESCOPE_DISPLAY_REFRESH_RATE_FEEDBACK", "GAMESCOPE_FPS_LIMIT")
_LINE = re.compile(r"^(\w+)\(\w+\)\s*=\s*(\d+)")


def clean_environment(environment=None):
    """The environment without the libraries Decky's own Python bundles, which break system programs."""
    env = dict(os.environ if environment is None else environment)
    original = env.pop("LD_LIBRARY_PATH_ORIG", None)
    env.pop("LD_LIBRARY_PATH", None)
    if original:
        env["LD_LIBRARY_PATH"] = original
    return env


def parse_refresh(text):
    """The display's refresh in Hz, or 0 when gamescope does not say.

    Steam's own frame limit is left out. On the Odin 3 Portal it said 60 while the display took 120 frames a second from the
    layer; if it does hold a game's frames, the layer measures the lower rate.
    """
    found = {}
    for line in text.splitlines():
        if match := _LINE.match(line):
            found[match[1]] = int(match[2])
    refresh = float(found.get(_ATOMS[0], 0))
    if refresh > 1000:
        refresh /= 1000  # some versions give mHz
    return refresh if 20 <= refresh <= 500 else 0.0


def read_atoms(run=subprocess.run, extra=()):
    """Each X server's answer. Gamescope gives Steam and the games one each, and keeps its properties on Steam's."""
    for display in (":0", ":1"):
        try:
            result = run(
                [XPROP, "-display", display, "-root", *_ATOMS, *extra],
                capture_output=True,
                text=True,
                timeout=3,
                env=clean_environment(),
                check=False,
            )
        except (OSError, subprocess.SubprocessError):
            continue
        yield display, result.stdout or ""


def detect_refresh(run=subprocess.run):
    return next(filter(None, (parse_refresh(text) for _, text in read_atoms(run))), 0.0)


def describe_atoms(run=subprocess.run):
    """The answers in one line, for a problem report."""
    return "; ".join(f"{display} " + ", ".join(text.split("\n")).strip(", ") for display, text in read_atoms(run)) or "no answer"
