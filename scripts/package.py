#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Makes out/Decky-ZeroFG-VK-v<version>.zip, which Decky installs. Build the layer and the interface first."""

import json
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NAME = "Decky-ZeroFG-VK"
FILES = [
    "plugin.json",
    "package.json",
    "main.py",
    "README.md",
    "LICENSE",
    "THIRD_PARTY_NOTICES.md",
    "dist/index.js",
    "bin/zerofg-launch",
    "bin/VkLayer_ZEROFG.json.in",
    "bin/aarch64/libVkLayer_ZEROFG.so",
    "bin/x86_64/libVkLayer_ZEROFG.so",
]
EXECUTABLE = {"bin/zerofg-launch"}


def main():
    files = FILES + sorted(str(path.relative_to(ROOT).as_posix()) for path in (ROOT / "py_modules").rglob("*.py"))
    files += sorted(str(path.relative_to(ROOT).as_posix()) for path in (ROOT / "LICENSES").glob("*"))
    missing = [name for name in files if not (ROOT / name).is_file()]
    if missing:
        sys.exit(f"missing: {', '.join(missing)}")
    if b"\r" in (ROOT / "bin/zerofg-launch").read_bytes():
        sys.exit("bin/zerofg-launch has Windows line ends: it would not run")
    version = json.loads((ROOT / "package.json").read_text(encoding="utf-8"))["version"]
    target = ROOT / "out" / f"{NAME}-v{version}.zip"
    target.parent.mkdir(exist_ok=True)
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name in files:
            # Fixed dates and modes: the same sources give the same file on any system.
            info = zipfile.ZipInfo(f"{NAME}/{name}", (2026, 1, 1, 0, 0, 0))
            info.create_system = 3
            info.external_attr = (0o100755 if name in EXECUTABLE else 0o100644) << 16
            info.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(info, (ROOT / name).read_bytes())
    print(f"{target} ({target.stat().st_size / 1e6:.1f} MB, {len(files)} files)")


if __name__ == "__main__":
    main()
