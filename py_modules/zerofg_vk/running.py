# SPDX-License-Identifier: Apache-2.0
"""Why a game that runs shows no generated frames, from what its processes have loaded."""

import time
from pathlib import Path

from .files import LIBRARY

PROC = Path("/proc")
PATIENCE_S = 60  # games start through launchers, shader caches and videos

# What inspect() says. The first two are not problems.
WAITING = "waiting"
NOT_STARTED = "not_started"  # without the plugin: it was connected or turned on after the game started
BITS32 = "bits32"
OPENGL = "opengl"
NO_VULKAN = "no_vulkan"
NOT_LOADED = "not_loaded"  # Vulkan is there and did not take the layer
NO_PICTURE = "no_picture"  # the layer is there and the game showed nothing through it
PROBLEMS = (BITS32, OPENGL, NO_VULKAN, NOT_LOADED, NO_PICTURE)


def _environment(process):
    entries = (process / "environ").read_bytes().split(b"\0")
    return dict(entry.split(b"=", 1) for entry in entries if b"=" in entry)


def _libraries(process):
    """The paths of the shared objects a process has mapped."""
    lines = (process / "maps").read_text(encoding="utf-8", errors="replace").splitlines()
    return {fields[5] for fields in (line.split(None, 5) for line in lines) if len(fields) == 6 and ".so" in fields[5]}


def _is_32bit(process, library):
    try:
        with open(process / "root" / library.lstrip("/"), "rb") as file:
            header = file.read(5)
        return header[:4] == b"\x7fELF" and header[4] == 1
    except OSError:
        return "/i386-linux-gnu/" in library or "/lib32/" in library


def inspect(appid, proc=PROC, now=None):
    """One of the words above, for a game that Steam says is running."""
    now = time.time() if now is None else now
    status = f"/status-{appid}.json".encode()
    found, started = False, 0.0
    vulkan = vulkan32 = opengl = layer = False
    for process in proc.iterdir():
        if not process.name.isdigit():
            continue
        try:
            environment = _environment(process)
            if not environment.get(b"ZEROFG_STATUS", b"").endswith(status):
                continue
            found = True
            started = max(started, float(environment.get(b"ZEROFG_STARTED", 0)))
            libraries = _libraries(process)
        except (OSError, ValueError):
            continue  # gone, or another user's
        for library in libraries:
            name = library.rsplit("/", 1)[-1]
            if name.startswith("libvulkan.so"):
                if _is_32bit(process, library):
                    vulkan32 = True
                else:
                    vulkan = True
            elif name.startswith(("libGL.so", "libGLX.so", "libOpenGL.so")):
                opengl = True
            elif name == LIBRARY:
                layer = True
    if not found:
        return NOT_STARTED
    if now - started < PATIENCE_S:
        return WAITING
    if vulkan32:
        return BITS32  # also when a 64-bit helper of the same game has the layer
    if layer:
        return NO_PICTURE
    if vulkan:
        return NOT_LOADED
    return OPENGL if opengl else NO_VULKAN
