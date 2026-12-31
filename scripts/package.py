#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Build the Decky ZIP. Optional --benchmark SCENE also builds a separate on-device test ZIP."""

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
    "bin/x86_64/libVkLayer_ZEROFG.so",
]
EXECUTABLE = {"bin/zerofg-launch"}


def archive_file(archive, name, contents, executable=False):
    # Fixed metadata, including Unix modes when packaging on Windows.
    info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0))
    info.create_system = 3
    info.external_attr = (0o100755 if executable else 0o100644) << 16
    info.compress_type = zipfile.ZIP_DEFLATED
    archive.writestr(info, contents)


def deck_elf(data):
    return len(data) >= 64 and data[:7] == b"\x7fELF\x02\x01\x01" and data[18:20] == b"\x3e\x00"


def benchmark(scene, library, version):
    program = Path(scene).read_bytes()
    if (not deck_elf(program) or program[16:18] not in (b"\x02\x00", b"\x03\x00")
            or b"ZEROFG_TEST_TIME_SCALE" in program):
        sys.exit("need the unscaled x86-64 scene from scripts/build-layer.sh --benchmark")
    # The benchmark is loaded explicitly by this process only. It can coexist
    # with a Decky installation without enabling the installed implicit layer.
    manifest = json.loads((ROOT / "bin/VkLayer_ZEROFG.json.in").read_text(encoding="utf-8"))
    layer = manifest["layer"]
    layer["name"] = "VK_LAYER_ZEROFG_frame_generation_decktest"
    layer["library_path"] = "./libVkLayer_ZEROFG.so"
    layer.pop("enable_environment", None)
    layer.pop("disable_environment", None)
    files = {
        "scene": program,
        "camada/libVkLayer_ZEROFG.so": library,
        "camada/DeckTest.json": json.dumps(manifest, indent=2).encode("utf-8"),
        "medir.py": (ROOT / "bench/medir.py").read_bytes(),
        "LEIA-ME.md": (ROOT / "bench/LEIA-ME.md").read_bytes(),
    }
    for name in ("LICENSE", "THIRD_PARTY_NOTICES.md", "LICENSES/LLVM.txt", "LICENSES/ZeroFG.txt"):
        files[name] = (ROOT / name).read_bytes()
    target = ROOT / "out" / f"DeckFG-Teste-v{version}.zip"
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name, contents in files.items():
            archive_file(archive, f"DeckFG-Teste/{name}", contents, name in ("scene", "medir.py"))
    print(f"{target} ({target.stat().st_size / 1e6:.1f} MB, {len(files)} files)")


def main(scene=None):
    files = FILES + sorted(str(path.relative_to(ROOT).as_posix()) for path in (ROOT / "py_modules").rglob("*.py"))
    files += sorted(str(path.relative_to(ROOT).as_posix()) for path in (ROOT / "LICENSES").glob("*"))
    missing = [name for name in files if not (ROOT / name).is_file()]
    if missing:
        sys.exit(f"missing: {', '.join(missing)}")
    if b"\r" in (ROOT / "bin/zerofg-launch").read_bytes():
        sys.exit("bin/zerofg-launch has Windows line ends: it would not run")
    # ELF64, little-endian, ET_DYN, EM_X86_64. Refuse an old ARM build copied into
    # the wrong directory or a debug build with the test clock and frame dumps.
    library = (ROOT / "bin/x86_64/libVkLayer_ZEROFG.so").read_bytes()
    if not deck_elf(library) or library[16:18] != b"\x03\x00":
        sys.exit("Steam Deck requires a Linux x86-64 Vulkan shared library")
    if b"ZEROFG_TEST_TIME_SCALE" in library or b"ZEROFG_DUMP" in library:
        sys.exit("test layer cannot be packaged as a release")
    # Require both the dynamic real-first layer and its matching panel.
    if not all(key in library for key in (b"predict_30", b"deck_pressure", b"reduced_flow",
                                          b"generation_p95_ms", b"completion_p95_ms",
                                          b"direct_reals", b"predicted_frames", b"phase_locked",
                                          b"layer_p95_ms", b"busy_slots", b"gap_p99_us", b"gpu_count3",
                                          b"first_extra_ms", b"lost_history")):
        sys.exit("outdated layer: rebuild with scripts/build-layer.sh")
    panel = (ROOT / "dist/index.js").read_bytes()
    if not all(key in panel for key in (b"predict_30", b"deck_pressure", b"reduced_flow",
                                       b"vkd3d_low_latency", b"30 to 59 fps",
                                       b"lucascaetano/Decky-ZeroFG-VK", b"utilities/install_plugin",
                                       b"decky-zerofg-vk-deck-updates-v1")):
        sys.exit("outdated panel: rebuild with npm run build")
    version = json.loads((ROOT / "package.json").read_text(encoding="utf-8"))["version"]
    target = ROOT / "out" / f"{NAME}-v{version}.zip"
    target.parent.mkdir(exist_ok=True)
    with zipfile.ZipFile(target, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as archive:
        for name in files:
            archive_file(archive, f"{NAME}/{name}", (ROOT / name).read_bytes(), name in EXECUTABLE)
    print(f"{target} ({target.stat().st_size / 1e6:.1f} MB, {len(files)} files)")
    if scene is not None:
        benchmark(scene, library, version)


if __name__ == "__main__":
    if len(sys.argv) == 3 and sys.argv[1] == "--benchmark":
        main(sys.argv[2])
    elif len(sys.argv) == 1:
        main()
    else:
        sys.exit("usage: python3 scripts/package.py [--benchmark build/benchmark/scene]")
