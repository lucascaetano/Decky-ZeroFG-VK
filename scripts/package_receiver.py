#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Package only the local PC reader and its strict schema. Never copy user data."""

import json
from pathlib import Path
import zipfile

ROOT = Path(__file__).resolve().parent.parent
FILES = {
    "client.py": "receiver/client.py",
    "analysis.py": "receiver/analysis.py",
    "LEIA-ME.md": "receiver/LEIA-ME.md",
    "zerofg_vk/metrics.py": "py_modules/zerofg_vk/metrics.py",
    "zerofg_vk/transfer.py": "py_modules/zerofg_vk/transfer.py",
    "LICENSE": "LICENSE",
}


def package(out):
    version = json.loads((ROOT / "package.json").read_bytes())["version"]
    out.mkdir(exist_ok=True, parents=True)
    target = out / f"ZeroFG-Receptor-PC-v{version}.zip"
    with zipfile.ZipFile(target, "w") as archive:
        for dest, source in FILES.items():
            info = zipfile.ZipInfo("ZeroFG-Receptor/" + dest)
            info.external_attr = 0o100644 << 16
            archive.writestr(info, (ROOT / source).read_bytes(), compress_type=zipfile.ZIP_DEFLATED)
        archive.writestr(zipfile.ZipInfo("ZeroFG-Receptor/zerofg_vk/__init__.py"), b"")
    return target


if __name__ == "__main__":
    print(package(ROOT / "out"))
