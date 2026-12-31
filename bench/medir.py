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
VARIABLE_RATES = (37, 44, 52, 34, 30, 47, 55, 59, 60, 39, 30, 41)


def cadence(samples):
    rows = [s["cadence"] for s in samples if s.get("cadence", {}).get("game_ms")]
    if not rows:
        return None
    def total(key):
        return sum(r.get(key, 0) for r in rows)

    def peak(key):
        return max((r[key] for r in rows if r.get(key)), default=None)

    eligible = [r for r in rows if 900 <= r["game_ms"] <= 1100]
    hits = sum(59 * r["game_ms"] <= 1000 * r["useful"] <= 61 * r["game_ms"] for r in eligible)
    at_least_58 = sum(1000 * r["useful"] >= 58 * r["game_ms"] for r in eligible)
    ms = total("game_ms")
    return {
        "envios_uteis_fps": round(1000 * total("useful") / ms, 2),
        "exibicao_fps": None,  # real-only confirmations cannot establish synthetic scanout
        "janelas_de_1s": len(eligible), "janelas_59_a_61": hits,
        "janelas_minimo_58": at_least_58,
        "percentual_minimo_58": round(100 * at_least_58 / len(eligible), 2) if eligible else None,
        "percentual_59_a_61": round(100 * hits / len(eligible), 2) if eligible else None,
        "lacunas_25_por_min": round(60000 * total("over25") / ms, 2),
        "lacunas_33_por_min": round(60000 * total("over33") / ms, 2),
        "maior_sequencia": peak("run") or 0, "maior_lacuna_us": peak("max_gap_us"),
        "maior_p95_us": peak("gap_p95_us"), "maior_p99_us": peak("gap_p99_us"),
        "pausa_ms": total("busy_ms"), "preparo_ms": total("build_ms"),
        "primeiro_extra_ms": peak("first_extra_ms"), "recuperacao_ms": peak("recovery_ms"),
        "recuperacoes": total("recoveries"),
        "decisoes": {k: total(k) for k in ("planned", "attempted", "sent", "repeats", "lost_image",
                                          "lost_queue", "lost_driver", "lost_history", "intentional", "no_extra",
                                          "busy_reals", "gpu_reals", "warming", "two", "three", "four", "cold")},
    }


def summarize(samples, fps=30):
    """Each sample is a roughly one-second window. Never claim a global frame p95."""
    if not samples:
        raise ValueError("A camada não enviou amostras válidas. Confira a sessão gráfica e o driver Vulkan.")
    # Skip the first two reports (initialization and pipeline compilation).
    def playing(s):
        return not (s.get("menu_suspended") or s.get("cadence", {}).get("menu_ms"))
    warm = [s for s in samples[2:] if playing(s)]
    steady = warm if len(samples) >= 4 else [s for s in samples if playing(s)]
    if not steady:
        raise ValueError("Nenhuma janela de jogo completa fora do menu.")

    def values(key):
        # A direct handoff really does have zero post-fence hold.
        return [item[key] for item in steady if key in item and (
            key.endswith("_fps") or item[key] > 0 or (key == "hold_p95_ms" and item.get("submit_p95_ms", 0) > 0)
        )]

    def median(key):
        data = values(key)
        return round(statistics.median(data), 2) if data else None

    modes = [item["deck_mode"] for item in steady]
    pauses = [item.get("deck_pressure") or "unknown" for item in steady if item["deck_mode"] == "busy"]
    def matched(rate):
        return sum(abs(item["real_fps"] - rate) <= 1.5 and abs(item["shown_fps"] - 60) <= 2
                   and item.get("submit_p95_ms", 0) > 0 for item in warm)

    return {
        "janelas": len(steady),
        "cadencia": cadence(steady),
        "menu_ms": sum(s.get("cadence", {}).get("menu_ms", 0) for s in samples),
        "modos": {name: modes.count(name) for name in sorted(set(modes))},
        "janelas_em_pausa": {reason: pauses.count(reason) for reason in sorted(set(pauses))},
        "janelas_fluxo_reduzido": sum(1 for item in steady if item.get("reduced_flow") and item["deck_mode"] in ("fill", "predict")),
        "janelas_com_fase_estavel": sum(1 for item in steady if item.get("phase_locked") and item["deck_mode"] == "predict"),
        # A median of 60 could hide a stall in the middle of a run.
        "janelas_30_para_60": matched(30),
        "janelas_na_meta": matched(fps) if isinstance(fps, int) else None,
        "reais_diretos": sum(item.get("direct_reals", 0) for item in steady),
        "previsoes_enviadas": sum(item.get("predicted_frames", 0) for item in steady),
        "janelas_com_apresentacao": len(values("display_p95_ms")),
        "janelas_com_retorno": len(values("return_p95_ms")),
        "reais_fps": median("real_fps"),
        "enviados_fps": median("shown_fps"),
        "envio_mediana_p95_ms": median("submit_p95_ms"),
        "envio_maior_p95_ms": max(values("submit_p95_ms"), default=None),
        "retorno_mediana_p95_ms": median("return_p95_ms"),
        "camada_mediana_p95_ms": median("layer_p95_ms"),
        "reais_sem_copia_por_fila": sum(item.get("busy_slots", 0) for item in steady),
        "apos_fence_mediana_p95_ms": median("hold_p95_ms"),
        "geracao_gpu_mediana_p95_ms": median("generation_p95_ms"),
        "conclusao_mediana_p95_ms": median("completion_p95_ms"),
        "apresentacao_mediana_p95_ms": median("display_p95_ms"),
        "pulados": sum(item["skipped"] for item in steady),
    }


def compare_runs(runs, fps):
    """Compare matched windows only, with the order reversed on the second pair."""
    if not isinstance(fps, int) or not 30 <= fps <= 59:
        return None
    if len(runs) != 4 or [r["previsao"] for r in runs] != [False, True, True, False]:
        return None
    for run in runs:
        data = run["resumo"]
        mode = "predict" if run["previsao"] else "fill"
        if (run["entrada_fps"] != fps or data["janelas"] < 2 or data["modos"] != {mode: data["janelas"]}
                or data["janelas_na_meta"] != data["janelas"]
                or bool(data["reais_diretos"]) != run["previsao"] or bool(data["previsoes_enviadas"]) != run["previsao"]
                or abs(data["reais_fps"] - fps) > 1.5 or abs(data["enviados_fps"] - 60) > 2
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


def compare_30(runs):
    return compare_runs(runs, 30)


def scene_args(fps, seconds, cap=0):
    if cap:
        # No competing sleep in the scene. Only the layer paces the game.
        return ["--frames", str(cap * seconds), "--fps", "0"]
    if isinstance(fps, int):
        return ["--frames", str(fps * seconds), "--fps", str(fps)]
    # The scene uses equal frame counts per segment. A single process keeps
    # the pacing history and any pressure response across transitions.
    per_segment = round(seconds / sum(1 / rate for rate in fps))
    return ["--frames", str(per_segment * len(fps)), "--fps", ",".join(map(str, fps)), "--vary"]


def measure(scene, work, fps, hz, size, seconds, predict, cap=0):
    # A separate explicit layer name and private status file. No changes to
    # installed manifests, game profiles, shell configuration or Steam.
    config = work / "scene.conf"
    status = work / "status.json"
    config.write_text(f"enabled=1\ndeck_60=1\npredict_30={int(predict)}\nrefresh_hz={hz}\noverlay=0\n"
                      f"deck_real_cap={cap}\n", encoding="ascii")
    env = {k: v for k, v in os.environ.items() if not k.startswith("ZEROFG_")}
    env.update(VK_LAYER_PATH=str(ROOT / "camada"), VK_INSTANCE_LAYERS=LAYER,
               ZEROFG_CONFIG=str(config), ZEROFG_STATUS=str(status))
    args = [str(scene), "--x11", "--size", size, *scene_args(fps, seconds, cap)]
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
                            if cap and sample.get("fps_cap") != cap:
                                raise ValueError("O limite solicitado não foi aplicado pela camada.")
                            samples.append(sample)
                            last = key
                            if not isinstance(fps, int):
                                mode = sample["deck_mode"]
                                if sample.get("deck_pressure"):
                                    mode += " (" + sample["deck_pressure"] + ")"
                                if sample.get("reduced_flow"):
                                    mode += " · movimento simplificado"
                                print(f"  {sample['real_fps']} → {sample['shown_fps']} FPS · {mode}", flush=True)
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
    return {"entrada_fps": None if cap else fps, "limite_reais": cap, "previsao": predict,
            "resumo": summarize(samples, fps), "amostras": samples}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--hz", type=int, choices=range(30, 121), metavar="HZ", default=60,
                        help="frequência já configurada na tela (padrão 60)")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--fps", type=int, choices=range(15, 91), nargs="+", metavar="FPS",
                      default=[30, 35, 40, 44, 45, 50, 55, 59, 60], help="taxas da cena, de 15 a 90 FPS")
    mode.add_argument("--comparar", type=int, choices=range(30, 60), metavar="FPS",
                      help="compara quatro rodadas com e sem Real primeiro, de 30 a 59 FPS")
    mode.add_argument("--comparar-30", dest="comparar", action="store_const", const=30,
                      help="atalho para --comparar 30")
    mode.add_argument("--variar", action="store_true",
                      help="alterna entre 30 e 60 FPS na mesma cena, mostrando as mudanças de modo")
    mode.add_argument("--limite", type=int, choices=(30, 40), help="testa o teto do ZeroFG com a cena sem limite")
    parser.add_argument("--segundos", type=int, choices=range(6, 61), metavar="N",
                        help="de 6 a 60 segundos por taxa (padrão 9) ou pela sequência inteira com --variar (padrão 36)")
    parser.add_argument("--size", choices=["1280x800", "1280x720", "1152x720", "960x600", "480x270"], default="1280x800")
    args = parser.parse_args()
    seconds = args.segundos or (36 if args.variar else 9)
    if args.limite and args.hz != 60:
        parser.error("O teste do limitador requer 60 Hz.")
    if args.comparar and args.hz < 60:
        parser.error("A comparação com a meta de 60 FPS precisa de uma tela a pelo menos 60 Hz.")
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
        if args.variar:
            cases = [(VARIABLE_RATES, True)]
        elif args.comparar:
            cases = [(args.comparar, enabled) for enabled in (False, True, True, False)]
        elif args.limite:
            cases = [(args.limite, True)]
        else:
            cases = [(fps, True) for fps in args.fps]
        for i, (fps, predict) in enumerate(cases):
            state = "ligado" if predict else "desligado"
            rates = " → ".join(map(str, fps)) if args.variar else str(fps)
            source = f"Cena livre com teto de {rates}" if args.limite else f"Cena a {rates}"
            print(f"[{i + 1}/{len(cases)}] {source} FPS, Real primeiro {state}", flush=True)
            work = path / str(i)
            work.mkdir()
            result = measure(scene, work, fps, args.hz, args.size, seconds, predict, args.limite or 0)
            runs.append(result)
            data = result["resumo"]
            send = data["envio_mediana_p95_ms"]
            delay = f"{send:.2f} ms" if send is not None else "sem amostras"
            modes = ", ".join(f"{count} {mode}" for mode, count in data["modos"].items())
            print(f"  Medianas de {data['reais_fps']} → {data['enviados_fps']} FPS | envio p95 típico {delay} | {modes}")
            print(f"  {data['reais_diretos']} reais enviados direto e {data['previsoes_enviadas']} previsões enviadas")
            if args.limite and (c := data["cadencia"]):
                print(f"  {c['envios_uteis_fps']} envios úteis/s · {c['janelas_minimo_58']}/{c['janelas_de_1s']} "
                      f"janelas com pelo menos 58/s · {c['lacunas_25_por_min']} lacunas >25 ms/min")
            if data["retorno_mediana_p95_ms"] is not None:
                print(f"  Retorno do driver p95 típico {data['retorno_mediana_p95_ms']:.2f} ms")
            if data["geracao_gpu_mediana_p95_ms"] is not None:
                print(f"  Geração na GPU p95 típico {data['geracao_gpu_mediana_p95_ms']:.2f} ms")
            if data["conclusao_mediana_p95_ms"] is not None:
                print(f"  Até a confirmação de conclusão p95 típico {data['conclusao_mediana_p95_ms']:.2f} ms")
            if data["janelas_em_pausa"]:
                print(f"  Janelas em pausa por motivo {data['janelas_em_pausa']}")
            if data["janelas_fluxo_reduzido"]:
                print(f"  Janelas com movimento simplificado {data['janelas_fluxo_reduzido']}")
            if data["apresentacao_mediana_p95_ms"] is not None:
                print(f"  Apresentação p95 típica {data['apresentacao_mediana_p95_ms']:.1f} ms")
    report = ROOT / f"resultado-deck-{time.strftime('%Y%m%d-%H%M%S')}-{os.getpid()}.json"
    duration = "segundos_da_sequencia" if args.variar else "segundos_por_taxa"
    payload = {"resolucao": args.size, "hz_informados": args.hz, duration: seconds, "testes": runs}
    if args.comparar:
        delta = payload["comparacao"] = compare_runs(runs, args.comparar)
        if delta is None:
            print(f"Comparação inconclusiva. Confira se houve previsão e interpolação a {args.comparar} → 60 FPS "
                  "sem pausas. Perto de 60 FPS, o modo sem previsão pode operar em nativo.")
        else:
            print(f"Redução média no envio p95 com Real primeiro de {delta['reducao_envio_ms']:+.2f} ms.")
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
