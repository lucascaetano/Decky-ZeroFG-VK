# SPDX-License-Identifier: Apache-2.0
"""What the plugin does outside Steam's interface. Nothing here imports Decky, so tests/ runs it anywhere."""

from .files import Files
from .refresh import describe_atoms, detect_refresh
from .settings import DEFAULTS, Settings

__all__ = ["DEFAULTS", "Files", "Settings", "describe_atoms", "detect_refresh"]
