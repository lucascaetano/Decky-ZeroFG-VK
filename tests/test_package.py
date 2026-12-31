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
from bench import medir, reference, summarize_fixed  # noqa: E402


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
        self.lib.write_bytes(self.header + b"predict_30 deck_pressure reduced_flow generation_p95_ms completion_p95_ms "
                             b"direct_reals predicted_frames phase_locked layer_p95_ms busy_slots "
                             b"gap_p99_us gpu_count3 first_extra_ms lost_history")
        (self.root / "dist/index.js").write_bytes(
            b"predict_30 deck_pressure reduced_flow vkd3d_low_latency 30 to 59 fps "
            b"lucascaetano/Decky-ZeroFG-VK utilities/install_plugin decky-zerofg-vk-deck-updates-v1")

    def test_useful_windows_omit_menu_and_repeats(self):
        status = dict(deck_mode="predict", shown_fps=60, real_fps=30, skipped=0)
        steady = dict(status, cadence=dict(useful=60, game_ms=1000, gap_p95_us=18000))
        loss = dict(status, cadence=dict(useful=58, game_ms=1000, repeats=2, over25=3))
        menu = dict(status, cadence=dict(useful=1, game_ms=300, menu_ms=700))
        result = medir.summarize([status, status, menu, steady, loss])
        self.assertEqual((result["janelas"], result["menu_ms"]), (2, 700))
        c = result["cadencia"]
        self.assertEqual((c["envios_uteis_fps"], c["percentual_59_a_61"], c["lacunas_25_por_min"]), (59, 50, 90))
        self.assertIsNone(c["exibicao_fps"])
        self.assertEqual(c["decisoes"]["repeats"], 2)
        self.assertIsNone(medir.summarize([status])["cadencia"])
        with self.assertRaises(ValueError):
            medir.summarize([menu] * 5)

    def test_rejects_stale_panel_or_layer(self):
        panel = self.root / "dist/index.js"
        latest = panel.read_bytes()
        for old in (b"deck_60", b"predict_30", b"predict_30 deck_pressure", latest.split(b"30 to 59 fps")[0],
                    latest.split(b"lucascaetano")[0], latest.replace(b"lucascaetano", b"sherkovpt")):
            panel.write_bytes(old)
            with self.assertRaisesRegex(SystemExit, "outdated panel"):
                package.main()
        panel.write_bytes(latest)
        for old in (self.lib.read_bytes()[64:].split(b" layer_p95_ms")[0],
                    self.lib.read_bytes()[64:].split(b" phase_locked")[0],
                    b"deck_60", b"predict_30", b"predict_30 deck_pressure",
                    b"predict_30 deck_pressure reduced_flow generation_p95_ms completion_p95_ms"):
            self.lib.write_bytes(self.header + old)
            with self.assertRaisesRegex(SystemExit, "outdated layer"):
                package.main()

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
    def test_trace_counts_real_and_prediction_once_and_rejects_duplicates(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            path = root / "deck-cap-30-presents.csv"
            state = dict(phase_locked=True, generation_p95_ms=6, repeated_frames=0)
            (root / "deck-cap-30-status.json").write_text(json.dumps(state))
            lines = []
            for i in range(421):
                now = i * 1_000_000_000 // 60
                issue = (i // 2) * 1_000_000_000 // 30
                lines.append(f"{now},0,{1-i%2},{now},{issue},0,1,0\n")
            path.write_text("".join(lines))
            row = summarize_fixed.trace(root, 30)
            self.assertEqual((row["real"], row["predicted"], row["driver"]), (150, 150, 300))
            self.assertEqual((row["over25"], row["low01_fps"]), (0, 60))
            self.assertEqual((row["overlaps"], row["overlap_submit_ms"]), (0, None))
            # The real arrived 2 ms before the previous prediction's fence
            # and was handed to the driver 3 ms after arrival.
            test_lines = lines.copy()
            at = 124 * 1_000_000_000 // 60
            test_lines[123] = f"{at-500000},0,0,{at-450000},{at-33000000},{at-1000000},1,0\n"
            test_lines[124] = f"{at},{at-3000000},1,{at},{at-3000000},0,0,0\n"
            (root / "deck-cap-burst-30-presents.csv").write_text("".join(test_lines))
            (root / "deck-cap-burst-30-status.json").write_text(json.dumps(state))
            burst = summarize_fixed.trace(root, "burst-30")
            self.assertEqual((burst["overlaps"], burst["overlap_submit_ms"]), (1, 3.0))
            self.assertIsNone(row["sim_fifo_cycles"])
            (root / "deck-cap-30-display.csv").write_text("100\n101\n103\n104\n106\n107\n")
            row = summarize_fixed.trace(root, 30)
            self.assertEqual((row["sim_fifo_occupied"], row["sim_fifo_cycles"]), (4, 5))
            lines[124] = lines[122]
            path.write_text("".join(lines))
            with self.assertRaisesRegex(ValueError, "repeated real"):
                summarize_fixed.trace(root, 30)

    def test_odd_reference_changes_only_motion_cycle(self):
        source = (Path(__file__).parents[1] / "layer/tests/test_game.cpp").read_text(encoding="utf-8")
        even, odd = reference.instrument(source), reference.instrument(source, odd_cycle=True)
        self.assertNotEqual(even, odd)
        self.assertEqual(odd.replace("int(frame % 37)", "int(frame % 36)"), even)

    def test_fixed_limit_uses_one_clock_and_counts_useful_sends(self):
        for cap in (30, 40):
            self.assertEqual(medir.scene_args(cap, 12, cap), ["--frames", str(cap * 12), "--fps", "0"])
        rows = [dict(cadence=dict(game_ms=ms, useful=useful)) for ms, useful in
                ((1000, 58), (1000, 57), (1050, 60), (950, 56), (1200, 72))]
        c = medir.cadence(rows)
        self.assertEqual((c["janelas_de_1s"], c["janelas_minimo_58"], c["percentual_minimo_58"]), (4, 2, 50))
        self.assertIsNone(c["exibicao_fps"])

    def test_variable_benchmark_keeps_the_same_swapchain(self):
        rates = medir.VARIABLE_RATES
        self.assertEqual((min(rates), max(rates)), (30, 60))
        self.assertIn(59, rates)
        self.assertEqual(rates.count(30), 2)
        for seconds in (6, 36, 60):
            args = medir.scene_args(rates, seconds)
            self.assertIn("--vary", args)
            self.assertEqual(args[args.index("--fps") + 1], ",".join(map(str, rates)))
            frames = int(args[args.index("--frames") + 1])
            self.assertEqual(frames % len(rates), 0)
            self.assertAlmostEqual(frames / len(rates) * sum(1 / rate for rate in rates), seconds, delta=0.15)
        self.assertEqual(medir.scene_args(30, 9), ["--frames", "270", "--fps", "30"])

    def test_comparison_requires_sustained_modes_and_target(self):
        runs = []
        for prediction, submit in [(False, 19), (True, 3), (True, 2), (False, 20)]:
            sample = dict(real_fps=30, shown_fps=60, deck_mode="predict" if prediction else "fill",
                          direct_reals=30 if prediction else 0, predicted_frames=30 if prediction else 0,
                          submit_p95_ms=submit, return_p95_ms=submit + (5 if prediction else 1), skipped=0)
            runs.append(dict(entrada_fps=30, previsao=prediction, resumo=medir.summarize([sample] * 5)))
        self.assertEqual(medir.compare_30(runs), {"reducao_envio_ms": 17, "reducao_retorno_ms": 13,
                                                 "reducao_apresentacao_ms": None})
        self.assertIsNone(medir.compare_30(runs[:2]))
        for key, value in [("modos", {"predict": 2, "busy": 1}), ("enviados_fps", 45),
                           ("reais_fps", 22), ("envio_mediana_p95_ms", None)]:
            data = runs[1]["resumo"]
            with mock.patch.dict(data, {key: value}):
                self.assertIsNone(medir.compare_30(runs))
        for run in runs:
            run["resumo"]["janelas_com_apresentacao"] = 3
            run["resumo"]["apresentacao_mediana_p95_ms"] = 32 if run["previsao"] else 30
        self.assertEqual(medir.compare_30(runs)["reducao_apresentacao_ms"], -2)
        runs[0]["resumo"]["janelas_com_apresentacao"] = 2
        self.assertIsNone(medir.compare_30(runs)["reducao_apresentacao_ms"])

    def test_no_latency_claim_if_one_window_stalls_or_no_warmup(self):
        for length in (3, 6):
            runs = []
            for i, enabled in enumerate((False, True, True, False)):
                good = dict(real_fps=30, shown_fps=60, deck_mode="predict" if enabled else "fill",
                            direct_reals=30 if enabled else 0, predicted_frames=30 if enabled else 0,
                            submit_p95_ms=1 if enabled else 20, skipped=0)
                samples = [good] * length
                if i == 2 and length == 6:
                    samples[3] = dict(good, shown_fps=41)
                result = medir.summarize(samples)
                self.assertEqual(result["enviados_fps"], 60)
                runs.append(dict(entrada_fps=30, previsao=enabled, resumo=result))
            self.assertIsNone(medir.compare_30(runs))

    def test_fractional_comparison_checks_real_submissions_and_predictions(self):
        for fps in range(30, 60):
            runs = []
            for enabled in (False, True, True, False):
                sample = dict(real_fps=fps, shown_fps=60, deck_mode="predict" if enabled else "fill",
                              direct_reals=fps if enabled else 0, predicted_frames=60 - fps if enabled else 0,
                              submit_p95_ms=0.1 if enabled else 17, hold_p95_ms=0 if enabled else 12, skipped=0)
                # At 59 fps a window with no predictions can alternate with one with two.
                samples = [sample] * 6
                if enabled and fps == 59:
                    samples[3] = dict(sample, shown_fps=59, predicted_frames=0)
                    samples[4] = dict(sample, shown_fps=61, predicted_frames=2)
                data = medir.summarize(samples, fps)
                self.assertEqual(data["apos_fence_mediana_p95_ms"], 0 if enabled else 12)
                runs.append(dict(entrada_fps=fps, previsao=enabled, resumo=data))
            self.assertEqual(medir.compare_runs(runs, fps)["reducao_envio_ms"], 16.9)
            self.assertIsNone(medir.compare_runs(runs, fps + 1))
            for key, value in [("previsoes_enviadas", 0), ("reais_diretos", 0), ("janelas_na_meta", 3)]:
                with mock.patch.dict(runs[1]["resumo"], {key: value}):
                    self.assertIsNone(medir.compare_runs(runs, fps))
            with mock.patch.dict(runs[0]["resumo"], {"modos": {"native": 4}}):
                self.assertIsNone(medir.compare_runs(runs, fps))

    def test_distinguishes_gpu_work_from_slow_completion_and_pause_reasons(self):
        sample = dict(real_fps=44, shown_fps=60, deck_mode="fill", generation_p95_ms=3,
                      completion_p95_ms=19, skipped=0)
        paused = dict(sample, deck_mode="busy", shown_fps=44, generation_p95_ms=0, completion_p95_ms=0)
        stats = medir.summarize([paused, paused, sample, dict(paused, deck_pressure="image"),
                                 dict(paused, deck_pressure="display", reduced_flow=True, phase_locked=True),
                                 dict(sample, deck_mode="predict", reduced_flow=True, phase_locked=True,
                                      layer_p95_ms=0.72, busy_slots=2)])
        self.assertEqual(stats["camada_mediana_p95_ms"], 0.72)
        self.assertEqual(stats["reais_sem_copia_por_fila"], 2)
        self.assertEqual(stats["janelas_com_fase_estavel"], 1)
        self.assertEqual(stats["janelas_em_pausa"], {"display": 1, "image": 1})
        self.assertEqual(stats["geracao_gpu_mediana_p95_ms"], 3)
        self.assertEqual(stats["conclusao_mediana_p95_ms"], 19)
        self.assertEqual(stats["janelas_fluxo_reduzido"], 1)
        self.assertIsNone(medir.summarize([paused])["geracao_gpu_mediana_p95_ms"])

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
