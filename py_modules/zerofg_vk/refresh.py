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
    """The rate at which gamescope shows a game's frames, in Hz, or 0 when it does not say."""
    found = {}
    for line in text.splitlines():
        if match := _LINE.match(line):
            found[match[1]] = int(match[2])
    refresh = float(found.get(_ATOMS[0], 0))
    if refresh > 1000:
        refresh /= 1000  # some versions give mHz
    # Steam's own frame limit holds every present, the generated ones too.
    limit = found.get(_ATOMS[1], 0)
    if refresh and 0 < limit < refresh:
        refresh = float(limit)
    return refresh if 20 <= refresh <= 500 else 0.0


def detect_refresh(run=subprocess.run):
    # Gamescope gives Steam and the games a server each, and keeps its properties on Steam's.
    for display in (":0", ":1"):
        try:
            result = run(
                [XPROP, "-display", display, "-root", *_ATOMS],
                capture_output=True,
                text=True,
                timeout=3,
                env=clean_environment(),
                check=False,
            )
        except (OSError, subprocess.SubprocessError):
            continue
        if refresh := parse_refresh(result.stdout or ""):
            return refresh
    return 0.0
