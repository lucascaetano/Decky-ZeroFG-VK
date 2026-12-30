# SPDX-License-Identifier: Apache-2.0
"""Temporarily select Gamescope's spatial FSR. No rendering or per-frame work here."""

import re
import subprocess
import threading
import time

from .refresh import XPROP, clean_environment, detect_refresh, parse_refresh, read_atoms

# Gamescope's new filter enum and legacy combined scaling mode use different IDs.
_FILTERS = {"GAMESCOPE_NEW_SCALING_FILTER": 2, "GAMESCOPE_SCALING_FILTER": 3}
_EXTERNAL = "GAMESCOPE_DISPLAY_IS_EXTERNAL"
_GFX = "GAMESCOPE_FOCUSED_APP_GFX"
_FOCUS = "GAMESCOPE_FOCUSED_APP"
_FEEDBACK = "GAMESCOPE_FSR_FEEDBACK"
_EXTRA = (*_FILTERS, _EXTERNAL, _GFX, _FOCUS, _FEEDBACK)
_CARDINAL = re.compile(r"^(GAMESCOPE_\w+)\(CARDINAL\)\s*=\s*([0-9]{1,10})\s*$", re.M)


class AutoUpscale:
    def __init__(self, run=subprocess.run):
        self.run = run
        self.lock = threading.Lock()
        self.closed = False
        self.owned = None  # (display, filter atom) only when we changed linear to FSR
        self.game = None
        self.manual = False
        self.retry = 0.0

    def _set(self, display, atom, value):
        try:
            result = self.run(
                [XPROP, "-display", display, "-root", "-f", atom, "32c", "-set", atom, str(value)],
                capture_output=True, text=True, timeout=1, env=clean_environment(), check=False,
            )
            return result.returncode == 0
        except (OSError, subprocess.SubprocessError):
            return False

    def poll(self, appid, status):
        """Read the existing refresh probe once. A disabled profile passes no app id."""
        with self.lock:
            if self.closed:
                return 0.0, ""
            if appid != self.game:
                self.game, self.manual, self.retry = appid, False, 0.0
            if not appid and not self.owned:
                return detect_refresh(self.run), ""
            return self._probe(appid, status)

    def _probe(self, appid, status):
        for display, text in read_atoms(self.run, _EXTRA):
            hz = parse_refresh(text)
            if not hz or (self.owned and display != self.owned[0]):
                continue
            values = {key: int(value) for key, value in _CARDINAL.findall(text)}
            return hz, self._update(display, hz, values, appid, status)
        return 0.0, "upscaleUnavailable"

    def _update(self, display, hz, values, appid, status):
        focused = values.get(_GFX, values.get(_FOCUS))
        atom = next((key for key in _FILTERS if key in values), None)
        if self.owned:
            _, old = self.owned
            if old not in values:
                return "upscaleUnavailable"
            if values[old] != _FILTERS[old]:
                # Steam or the user changed it. Do not fight their selection.
                self.owned = None
                self.manual = bool(appid)
        reason = self._reason(appid, status, hz, values.get(_EXTERNAL), focused)
        if self.owned and (reason or self.owned[1] != atom):
            _, old = self.owned
            if not self._set(display, old, 0):
                return "upscaleUnavailable"
            self.owned = None
        if reason:
            return reason
        if not self.owned and values.get(_FEEDBACK) == 1:
            return "upscaleActive"  # already active, possibly enabled outside Steam
        if not atom:
            return "upscaleUnavailable"
        if values[atom] == _FILTERS[atom]:
            return "upscaleActive" if values.get(_FEEDBACK) == 1 else "upscaleSelected"
        if self.manual or values[atom] != 0:
            return "upscaleManual"
        if not self._set(display, atom, _FILTERS[atom]):
            return "upscaleUnavailable"
        self.owned = display, atom
        return "upscaleSelected"

    def _reason(self, appid, status, hz, external, focused):
        if not appid:
            return "upscaleHint"
        if external != 0 or not 59.5 <= hz <= 60.5:
            return "upscalePanel"
        if not focused or str(focused) != appid or status.get("state") not in ("active", "native"):
            return "upscaleHint"
        width, height = status.get("width"), status.get("height")
        if type(width) is not int or type(height) is not int or not (0 < width < 1280 and 0 < height < 800):
            return "upscaleNative"
        now = time.monotonic()
        if status.get("deck_pressure") or status.get("deck_mode") == "busy":
            self.retry = now + 15
        return "upscaleBusy" if now < self.retry else ""

    def close(self):
        # A cancelled asyncio task may still have a poll in a worker thread.
        with self.lock:
            self.closed = True
            if self.owned:
                self._probe(None, {})
            return self.owned is None
