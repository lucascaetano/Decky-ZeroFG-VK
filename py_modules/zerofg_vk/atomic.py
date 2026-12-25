# SPDX-License-Identifier: Apache-2.0
"""Files replaced in one step: a running game reads some of them and has others mapped."""

import os
from pathlib import Path


def write_bytes(path, data, mode=0o644):
    """Writes the file unless it already has this content. Returns whether it changed."""
    path = Path(path)
    try:
        if path.read_bytes() == data:
            if path.stat().st_mode & 0o777 != mode:
                path.chmod(mode)
            return False
    except OSError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    temporary = path.with_name(f".{path.name}.{os.getpid()}.tmp")
    try:
        temporary.write_bytes(data)
        temporary.chmod(mode)
        os.replace(temporary, path)
    finally:
        temporary.unlink(missing_ok=True)
    return True


def write_text(path, text, mode=0o644):
    return write_bytes(path, text.encode("utf-8"), mode)
