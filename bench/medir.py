#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Mede o perfil dinâmico com a biblioteca de lançamento e uma cena Vulkan local."""

import argparse
import json
import os
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent
LAYER = "VK_LAYER_ZEROFG_frame_generation_decktest"


def summarize(samples):
    """Each sample is a roughly one-second window. Never claim a global frame p95."""
    if not samples:
        raise ValueError("A camada não enviou amostras válidas. Confira a sessão gráfica e o driver Vulkan.")
    # Skip the first two reports (initialization and pipeline compilation).
    steady = samples[2:] if len(samples) >= 4 else samples

    def values(key):
        return [item[key] for item in steady if key in item and (key.endswith("_fps") or item[key] > 0)]

    def median(key):
        data = values(key)
        return round(statistics.median(data), 2) if data else None

    modes = [item["deck_mode"] for item in steady]
    return {
        "janelas": len(steady),
        "modos": {name: modes.count(name) for name in sorted(set(modes))},
        # A median of 60 could hide a stall in the middle of a run.
        "janelas_30_para_60": sum(
            abs(item["real_fps"] - 30) <= 1.5 and abs(item["shown_fps"] - 60) <= 2
            and item.get("submit_p95_ms", 0) > 0 for item in samples[2:]
        ),
        "janelas_com_apresentacao": len(values("display_p95_ms")),
        "janelas_com_retorno": len(values("return_p95_ms")),
        "reais_fps": median("real_fps"),
        "enviados_fps": median("shown_fps"),
        "envio_mediana_p95_ms": median("submit_p95_ms"),
        "envio_maior_p95_ms": max(values("submit_p95_ms"), default=None),
        "retorno_mediana_p95_ms": median("return_p95_ms"),
        "apos_fence_mediana_p95_ms": median("hold_p95_ms"),
        "apresentacao_mediana_p95_ms": median("display_p95_ms"),
        "pulados": sum(item["skipped"] for item in steady),
    }


def compare_30(runs):
    """Compare matched 30/60 windows only, with the order reversed on the second pair."""
    if len(runs) != 4 or [r["previsao"] for r in runs] != [False, True, True, False]:
        return None
    for run in runs:
        data = run["resumo"]
        mode = "predict" if run["previsao"] else "fill"
        if (run["entrada_fps"] != 30 or data["janelas"] < 2 or data["modos"] != {mode: data["janelas"]}
                or data["janelas_30_para_60"] != data["janelas"]
                or abs(data["reais_fps"] - 30) > 1.5 or abs(data["enviados_fps"] - 60) > 2
                or data["envio_mediana_p95_ms"] is None):
            return None

    def difference(key):
        a, b, c, d = (run["resumo"][key] for run in runs)
        if None in (a, b, c, d):
            return None
        return round(((a - b) + (d - c)) / 2, 2)

    display = all(run["resumo"]["janelas_com_apresentacao"] == run["resumo"]["janelas"] for run in runs)
    returned = all(run["resumo"]["janelas_com_retorno"] == run["resumo"]["janelas"] for run in runs)
    return {"reducao_envio_ms": difference("envio_mediana_p95_ms"),
            "reducao_retorno_ms": difference("retorno_mediana_p95_ms") if returned else None,
            "reducao_apresentacao_ms": difference("apresentacao_mediana_p95_ms") if display else None}


def measure(scene, work, fps, hz, size, seconds, predict):
    # A separate explicit layer name and private status file. No changes to
    # installed manifests, game profiles, shell configuration or Steam.
    config = work / "scene.conf"
    status = work / "status.json"
    config.write_text(f"enabled=1\ndeck_60=1\npredict_30={int(predict)}\nrefresh_hz={hz}\noverlay=0\n", encoding="ascii")
    env = {k: v for k, v in os.environ.items() if not k.startswith("ZEROFG_")}
    env.update(VK_LAYER_PATH=str(ROOT / "camada"), VK_INSTANCE_LAYERS=LAYER,
               ZEROFG_CONFIG=str(config), ZEROFG_STATUS=str(status))
    args = [str(scene), "--x11", "--size", size, "--frames", str(fps * seconds), "--fps", str(fps)]
    samples = []
    last = None
    with (work / "scene.log").open("w+b") as log:
        process = subprocess.Popen(args, cwd=work, env=env, stdout=log, stderr=subprocess.STDOUT)
        deadline = time.monotonic() + 2 * seconds + 30
        try:
            while True:
                finished = process.poll() is not None
                try:
                    with status.open(encoding="utf-8") as file:
                        stat = os.fstat(file.fileno())
                        key = (stat.st_ino, stat.st_mtime_ns)
                        if last != key:
                            sample = json.load(file)
                            if sample.get("pid") != process.pid or sample.get("target_fps") != min(60, hz):
                                raise ValueError(sample.get("reason") or "O perfil de 60 FPS não está ativo.")
                            if sample["state"] == "unsupported":
                                raise ValueError(sample["reason"])
                            samples.append(sample)
                            last = key
                except FileNotFoundError:
                    pass
                if finished:
                    break
                if time.monotonic() >= deadline:
                    raise TimeoutError("A cena excedeu o tempo previsto.")
                time.sleep(0.1)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
        if process.returncode or not samples:
            log.seek(0)
            detail = log.read().decode("utf-8", "replace").strip()[-600:]
            raise RuntimeError(f"A cena não concluiu a medição (código {process.returncode}).\n{detail}")
    return {"entrada_fps": fps, "previsao": predict, "resumo": summarize(samples), "amostras": samples}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--hz", type=int, choices=range(30, 121), metavar="HZ", default=60,
                        help="frequência já configurada na tela (padrão 60)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--fps", type=int, choices=range(15, 91), nargs="+", metavar="FPS",
                      default=[30, 40, 45, 50, 60], help="taxas da cena, de 15 a 90 FPS")
    mode.add_argument("--comparar-30", action="store_true",
                      help="compara quatro rodadas a 30 FPS com e sem resposta rápida")
    parser.add_argument("--segundos", type=int, choices=range(6, 61), metavar="N", default=9,
                        help="segundos por taxa, de 6 a 60")
    parser.add_argument("--size", choices=["1280x800", "1280x720", "960x600", "480x270"], default="1280x800")
    args = parser.parse_args()
    if args.comparar_30 and args.hz < 60:
        parser.error("A comparação de 30 para 60 FPS precisa de uma tela a pelo menos 60 Hz.")
    if sys.platform != "linux" or platform.machine() != "x86_64" or not os.environ.get("DISPLAY"):
        parser.error("Execute no modo Desktop do Steam Deck, em um terminal com X11 ou XWayland.")
    print("Cena sintética. Os tempos de envio não medem o atraso entre o botão e a tela.")
    runs = []
    with tempfile.TemporaryDirectory(prefix="deckfg-") as tmp:
        path = Path(tmp)
        scene = ROOT / "scene"
        if not os.access(scene, os.X_OK):
            # Some extractors drop the executable bit. Leave the original intact.
            scene = path / "scene"
            shutil.copyfile(ROOT / "scene", scene)
            scene.chmod(0o700)
        cases = ([(30, enabled) for enabled in (False, True, True, False)] if args.comparar_30
                 else [(fps, True) for fps in args.fps])
        for i, (fps, predict) in enumerate(cases):
            state = "ligada" if predict else "desligada"
            print(f"[{i + 1}/{len(cases)}] Cena a {fps} FPS, resposta rápida {state}", flush=True)
            work = path / str(i)
            work.mkdir()
            result = measure(scene, work, fps, args.hz, args.size, args.segundos, predict)
            runs.append(result)
            data = result["resumo"]
            send = data["envio_mediana_p95_ms"]
            delay = f"{send:.2f} ms" if send is not None else "sem amostras"
            modes = ", ".join(f"{count} {mode}" for mode, count in data["modos"].items())
            print(f"  {data['reais_fps']} → {data['enviados_fps']} FPS | envio p95 típico {delay} | {modes}")
            if data["retorno_mediana_p95_ms"] is not None:
                print(f"  Retorno do driver p95 típico {data['retorno_mediana_p95_ms']:.2f} ms")
            if data["apresentacao_mediana_p95_ms"] is not None:
                print(f"  Apresentação p95 típica {data['apresentacao_mediana_p95_ms']:.1f} ms")
    report = ROOT / f"resultado-deck-{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}.json"
    payload = {"resolucao": args.size, "hz_informados": args.hz, "segundos_por_taxa": args.segundos, "testes": runs}
    if args.comparar_30:
        delta = payload["comparacao"] = compare_30(runs)
        if delta is None:
            print("Comparação inconclusiva. Confira se os dois modos mantiveram 30 → 60 FPS sem pausas.")
        else:
            print(f"Redução média no envio p95 com resposta rápida de {delta['reducao_envio_ms']:+.2f} ms.")
            if delta["reducao_retorno_ms"] is not None:
                print(f"Redução média até o retorno do driver p95 de {delta['reducao_retorno_ms']:+.2f} ms.")
            if delta["reducao_apresentacao_ms"] is not None:
                print(f"Redução média na apresentação p95 de {delta['reducao_apresentacao_ms']:+.2f} ms.")
            print("Valores negativos indicam aumento do tempo. O teste não mede a resposta física do controle.")
    with report.open("x", encoding="utf-8") as file:
        json.dump(payload, file, ensure_ascii=False, indent=2)
    print(f"Resultado salvo em {report}")


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit("Teste interrompido.")
    except (OSError, RuntimeError, ValueError) as error:
        sys.exit(f"Falha no teste. {error}")
