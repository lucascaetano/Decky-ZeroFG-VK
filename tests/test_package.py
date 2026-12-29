# SPDX-License-Identifier: Apache-2.0
"""Release safeguards. No compiler, Decky installation or GPU is needed."""

import json
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
from scripts import package  # noqa: E402
from bench import medir  # noqa: E402


class DeckPackageTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        patch = mock.patch.object(package, "ROOT", self.root)
        patch.start()
        self.addCleanup(patch.stop)
        for name in package.FILES + ["py_modules/sample.py", "LICENSES/sample.txt", "bin/aarch64/old.so"]:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(b"sample\n")
        (self.root / "package.json").write_bytes(b'{"version":"0.5.0-deck.1"}')
        self.lib = self.root / "bin/x86_64/libVkLayer_ZEROFG.so"
        self.header = bytearray(64)
        self.header[:7] = b"\x7fELF\x02\x01\x01"
        self.header[16:20] = b"\x03\x00\x3e\x00"
        self.lib.write_bytes(self.header)

    def test_only_deck_files_with_unix_modes(self):
        with mock.patch("builtins.print"):
            package.main()
        with zipfile.ZipFile(self.root / "out/Decky-ZeroFG-VK-v0.5.0-deck.1.zip") as archive:
            self.assertIsNone(archive.testzip())
            self.assertCountEqual(archive.namelist(), [
                f"Decky-ZeroFG-VK/{name}" for name in package.FILES + ["py_modules/sample.py", "LICENSES/sample.txt"]
            ])
            for entry in archive.infolist():
                self.assertEqual(entry.create_system, 3)
                mode = 0o100755 if entry.filename.endswith("/zerofg-launch") else 0o100644
                self.assertEqual(entry.external_attr >> 16, mode)

    def test_rejects_missing_linux_release(self):
        self.lib.unlink()
        with self.assertRaisesRegex(SystemExit, "missing: bin/x86_64"):
            package.main()

    def test_rejects_wrong_elf(self):
        for label, contents in [
            ("truncated", self.header[:20]),
            ("PE", b"MZ" + self.header[2:]),
            ("i386", self.header[:4] + b"\x01" + self.header[5:]),
            ("ARM64", self.header[:18] + b"\xb7" + self.header[19:]),
            ("ET_EXEC", self.header[:16] + b"\x02" + self.header[17:]),
        ]:
            with self.subTest(label):
                self.lib.write_bytes(contents)
                with self.assertRaisesRegex(SystemExit, "Linux x86-64"):
                    package.main()

    def test_rejects_debug_layer(self):
        for marker in (b"ZEROFG_TEST_TIME_SCALE", b"ZEROFG_DUMP"):
            with self.subTest(marker):
                self.lib.write_bytes(self.header + marker)
                with self.assertRaisesRegex(SystemExit, "test layer"):
                    package.main()

    def test_wrapper_must_have_linux_line_endings(self):
        (self.root / "bin/zerofg-launch").write_bytes(b"#!/bin/bash\r\n")
        with self.assertRaisesRegex(SystemExit, "Windows line ends"):
            package.main()

    def test_separate_explicit_benchmark_uses_the_release_library(self):
        scene = self.root / "scene"
        scene.write_bytes(self.header)
        for name in ("bench/medir.py", "bench/LEIA-ME.md", "LICENSES/LLVM.txt", "LICENSES/ZeroFG.txt"):
            path = self.root / name
            path.parent.mkdir(exist_ok=True)
            path.write_bytes(b"sample")
        manifest = Path(__file__).resolve().parent.parent / "layer/VkLayer_ZEROFG.json.in"
        (self.root / "bin/VkLayer_ZEROFG.json.in").write_bytes(manifest.read_bytes())
        with mock.patch("builtins.print"):
            package.main(scene)
        with zipfile.ZipFile(self.root / "out/DeckFG-Teste-v0.5.0-deck.1.zip") as archive:
            self.assertIsNone(archive.testzip())
            self.assertEqual(archive.read("DeckFG-Teste/camada/libVkLayer_ZEROFG.so"), self.lib.read_bytes())
            layer = json.loads(archive.read("DeckFG-Teste/camada/DeckTest.json"))["layer"]
            self.assertEqual(layer["name"], medir.LAYER)
            self.assertEqual(layer["library_path"], "./libVkLayer_ZEROFG.so")
            self.assertNotIn("enable_environment", layer)
            self.assertNotIn("disable_environment", layer)
            self.assertTrue(archive.getinfo("DeckFG-Teste/scene").external_attr >> 16 & 0o100)
        with zipfile.ZipFile(self.root / "out/Decky-ZeroFG-VK-v0.5.0-deck.1.zip") as plugin:
            self.assertFalse(any(name.endswith(("/scene", "/medir.py")) for name in plugin.namelist()))

    def test_rejects_scaled_scene(self):
        scene = self.root / "scene"
        scene.write_bytes(self.header + b"ZEROFG_TEST_TIME_SCALE")
        with mock.patch("builtins.print"), self.assertRaisesRegex(SystemExit, "unscaled"):
            package.main(scene)


class DeckReportTest(unittest.TestCase):
    def test_excludes_startup_and_distinguishes_missing_samples(self):
        sample = dict(real_fps=30, shown_fps=60, deck_mode="fill", hold_p95_ms=15, skipped=1)
        startup = dict(sample, submit_p95_ms=100, shown_fps=30, skipped=20)
        native = dict(sample, submit_p95_ms=0, real_fps=60, deck_mode="native", skipped=0)
        stats = medir.summarize([startup, startup, native, dict(sample, submit_p95_ms=20),
                                 dict(sample, submit_p95_ms=22)])
        self.assertEqual(stats["janelas"], 3)
        self.assertEqual(stats["modos"], {"native": 1, "fill": 2})
        self.assertEqual(stats["reais_fps"], 30)
        self.assertEqual(stats["enviados_fps"], 60)
        self.assertEqual(stats["pulados"], 2)
        self.assertEqual(stats["envio_mediana_p95_ms"], 21)
        self.assertEqual(stats["envio_maior_p95_ms"], 22)
        self.assertIsNone(stats["apresentacao_mediana_p95_ms"])
        self.assertIsNone(medir.summarize([native])["envio_mediana_p95_ms"])
        self.assertEqual(medir.summarize([dict(native, shown_fps=0)])["enviados_fps"], 0)
        with self.assertRaises(ValueError):
            medir.summarize([])
