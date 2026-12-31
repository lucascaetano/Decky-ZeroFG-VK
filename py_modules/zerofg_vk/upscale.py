# SPDX-License-Identifier: Apache-2.0
"""Gamescope's spatial FSR and Steam input focus. No per-frame polling."""

import asyncio
import contextlib
import re
import subprocess
import threading
import time

from .atomic import write_text
from .refresh import XPROP, clean_environment, detect_refresh, parse_refresh, read_atoms
from .settings import clean_appid

# Gamescope's new filter enum and legacy combined scaling mode use different IDs.
_FILTERS = {"GAMESCOPE_NEW_SCALING_FILTER": 2, "GAMESCOPE_SCALING_FILTER": 3}
_EXTERNAL = "GAMESCOPE_DISPLAY_IS_EXTERNAL"
_GFX = "GAMESCOPE_FOCUSED_APP_GFX"
_FOCUS = "GAMESCOPE_FOCUSED_APP"
_FEEDBACK = "GAMESCOPE_FSR_FEEDBACK"
_EXTRA = (*_FILTERS, _EXTERNAL, _GFX, _FOCUS, _FEEDBACK)
_CARDINAL = re.compile(r"^(GAMESCOPE_\w+)\(CARDINAL\)\s*=\s*([0-9]{1,10})\s*$", re.M)
_STEAM = 769
_CONFIRM_NS, _RENEW_NS, _TTL_NS = 250_000_000, 600_000_000, 1_500_000_000


def _steam_menu(appid, values):
    # Gamescope publishes inputFocusWindow under FOCUSED_APP. The graphics
    # window behind a Steam overlay can remain the running game's window.
    return bool(appid and appid != str(_STEAM) and values.get(_FOCUS) == _STEAM
                and str(values.get(_GFX)) in (appid, str(_STEAM)))


class _MenuSignal:
    """One short lease for one game. There is no timer while playing normally."""

    def __init__(self, cache, appid):
        self.appid = clean_appid(appid)
        self.path = cache / f"menu-{self.appid}.conf"
        self.values = {}
        self.deadline = None
        self.clear()

    def clear(self):
        self.deadline = None
        with contextlib.suppress(OSError):  # the layer ignores an expired lease
            self.path.unlink(missing_ok=True)

    def advance(self, line, now):
        if line is not None:
            match = _CARDINAL.fullmatch(line)
            if match and match[1] in (_FOCUS, _GFX):
                self.values[match[1]] = int(match[2])
            else:
                # Deleted, malformed or ambiguous property. Fail open.
                atom = re.match(r"^(\w+)", line)
                if atom and atom[1] in (_FOCUS, _GFX):
                    self.values.pop(atom[1], None)
                else:
                    self.values.clear()
        if not _steam_menu(self.appid, self.values):
            if self.deadline is not None:
                self.clear()
            return
        if self.deadline is None:
            self.deadline = now + _CONFIRM_NS
        elif now >= self.deadline:
            write_text(self.path, f"menu_until_ns={now + _TTL_NS}\n")
            self.deadline = now + _RENEW_NS


class MenuWatch:
    """One supervised xprop process per active game/display. No input or window data is logged."""

    def __init__(self, cache):
        self.cache = cache
        self.target = self.task = self.signal = None
        self.retry = 0.0
        self.stopping = False

    async def update(self, appid, panel):
        target = (appid, panel[0]) if appid and panel else None
        if self.target != target:
            await self.close()
        if not target:
            return
        if self.task and not self.task.done():
            # The existing refresh probe can also revoke a stale stream.
            if self.signal.deadline is not None and not _steam_menu(appid, panel[1]):
                self.signal.values = {key: panel[1][key] for key in (_GFX, _FOCUS) if key in panel[1]}
                self.signal.clear()
            return
        if time.monotonic() < self.retry:
            return
        try:
            self.signal = _MenuSignal(self.cache, appid)
        except ValueError:
            return
        self.target = target
        self.stopping = False
        self.task = asyncio.create_task(self._watch(self.signal, panel[0]))

    async def _watch(self, signal, display):
        child = None
        try:
            child = await asyncio.create_subprocess_exec(
                XPROP, "-display", display, "-root", "-spy", _GFX, _FOCUS,
                stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
                env=clean_environment(), limit=4096,
            )
            while child.returncode is None:
                timeout = None if signal.deadline is None else max(0, signal.deadline - time.monotonic_ns()) / 1e9
                try:
                    raw = await asyncio.wait_for(child.stdout.readline(), timeout)
                    if not raw:
                        break
                    line = raw.decode("ascii").strip()
                except asyncio.TimeoutError:
                    line = None
                signal.advance(line, time.monotonic_ns())
        except (OSError, ValueError, NotImplementedError):
            pass  # optional feature, e.g. xprop missing or X server gone
        finally:
            self.stopping = True
            signal.clear()
            self.retry = time.monotonic() + 15
            if child is not None and child.returncode is None:
                with contextlib.suppress(ProcessLookupError):
                    child.terminate()
                try:
                    await asyncio.wait_for(child.wait(), 1)
                except asyncio.TimeoutError:
                    with contextlib.suppress(ProcessLookupError):
                        child.kill()
                    await child.wait()

    async def close(self):
        if self.task:
            # An unload can interrupt a game switch. Never cancel the child's
            # reaping once it has started, even when close is called twice.
            if not self.stopping:
                self.stopping = True
                self.task.cancel()
            await asyncio.shield(asyncio.gather(self.task, return_exceptions=True))
        self.target = self.task = self.signal = None
        self.retry = 0.0


class AutoUpscale:
    def __init__(self, run=subprocess.run):
        self.run = run
        self.lock = threading.Lock()
        self.closed = False
        self.owned = None  # (display, filter atom) only when we changed linear to FSR
        self.game = None
        self.panel = None
        self.manual = False
        self.retry = 0.0
        self.soft_since = None

    def _set(self, display, atom, value):
        try:
            result = self.run(
                [XPROP, "-display", display, "-root", "-f", atom, "32c", "-set", atom, str(value)],
                capture_output=True, text=True, timeout=1, env=clean_environment(), check=False,
            )
            return result.returncode == 0
        except (OSError, subprocess.SubprocessError):
            return False

    def poll(self, appid, status, watch_menu=False):
        """Read the existing refresh probe once. A disabled profile passes no app id."""
        with self.lock:
            self.panel = None
            if self.closed:
                return 0.0, ""
            if appid != self.game:
                self.game, self.manual, self.retry = appid, False, 0.0
                self.soft_since = None
            if not appid and not self.owned and not watch_menu:
                return detect_refresh(self.run), ""
            return self._probe(appid, status)

    def _probe(self, appid, status):
        for display, text in read_atoms(self.run, _EXTRA):
            hz = parse_refresh(text)
            if not hz or (self.owned and display != self.owned[0]):
                continue
            values = {key: int(value) for key, value in _CARDINAL.findall(text)}
            if values.get(_EXTERNAL) == 0 and 59.5 <= hz <= 60.5:
                self.panel = display, values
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
        # Do not acquire or relinquish a filter just because Steam took input.
        # Explicit opt-out, panel changes and game exit still restore it.
        if (self.panel and status.get("state") in ("active", "native")
                and _steam_menu(appid, values)):
            if self.owned:
                return "upscaleActive" if values.get(_FEEDBACK) == 1 else "upscaleSelected"
            return "upscaleHint"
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
        # A lost swapchain image or a short queue drain is not evidence
        # that FSR stressed the GPU. Avoid two filter flips for one incident.
        pressure = status.get("deck_pressure")
        if self.owned and pressure in ("image", "queue") and now >= self.retry:
            if self.soft_since is None:
                self.soft_since = now
            if now - self.soft_since < 2:
                return ""
        self.soft_since = None
        if pressure or status.get("deck_mode") == "busy":
            self.retry = now + 15
        return "upscaleBusy" if now < self.retry else ""

    def close(self):
        # A cancelled asyncio task may still have a poll in a worker thread.
        with self.lock:
            self.closed = True
            if self.owned:
                self._probe(None, {})
            return self.owned is None
