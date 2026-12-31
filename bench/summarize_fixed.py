#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Summarize a five-second Vulkan trace or the portable cap tests. Print only aggregates."""

import argparse
import csv
import json
import math
from pathlib import Path
import statistics
import sys


def trace(folder, cap):
    prefix = folder / f"deck-cap-{cap}"
    with Path(f"{prefix}-presents.csv").open(newline="") as f:
        rows = [list(map(int, row)) for row in csv.reader(f)]
    # Use the same window in simulated nanoseconds regardless of the time scale.
    start = rows[0][0] + 2_000_000_000
    end = start + 5_000_000_000
    if rows[-1][0] < end:
        raise ValueError("trace shorter than 7 s")
    kept = [r for r in rows if start <= r[0] < end]
    lags = sorted((r[0] - r[4]) * 1e-6 for r in kept if r[2])
    if not lags or len({r[4] for r in kept if r[2]}) != len(lags):
        raise ValueError("missing or repeated real frames")
    if any(r[7] < 0 for r in kept):
        raise ValueError("driver rejected a submission")
    predicted = sum(bool(r[6]) for r in kept if not r[2])
    # Include the interval ending at the first submission in the window.
    gaps = sorted(((b[0] - a[0]) * 1e-6 for a, b in zip(rows, rows[1:]) if start <= b[0] < end),
                  reverse=True)
    if min(gaps) <= 0:
        raise ValueError("non-monotonic submission times")

    def low(divisor):
        return round(1000 / statistics.mean(gaps[:math.ceil(len(gaps) / divisor)]), 3)

    state = json.loads(Path(f"{prefix}-status.json").read_bytes())
    # Same settled tail as check_display in layer/tests/run.py. The fake
    # display assigns FIFO slots, independent of the five-second send clip.
    display = Path(f"{prefix}-display.csv")
    ticks = list(map(int, display.read_text().split())) if display.exists() else []
    tail = ticks[len(ticks) // 3:]
    if any(b <= a for a, b in zip(tail, tail[1:])):
        raise ValueError("invalid simulated FIFO order")
    overlaps = [after[0] - after[4] for before, after in zip(rows, rows[1:])
                if start <= after[0] < end and before[6] and not before[2]
                and after[2] and after[4] < before[5]]
    return dict(real=len(lags), predicted=predicted, interpolated=len(kept) - len(lags) - predicted,
                driver=len(kept), over25=sum(t > 25 for t in gaps), over33=sum(t > 100 / 3 for t in gaps),
                max_ms=round(max(gaps), 3), rms_ms=round(math.sqrt(statistics.mean((t - 1000 / 60)**2 for t in gaps)), 3),
                low1_fps=low(100), low01_fps=low(1000), submit_p95_ms=round(lags[math.ceil(.95 * len(lags)) - 1], 3),
                overlaps=len(overlaps), overlap_submit_ms=round(statistics.median(overlaps) * 1e-6, 3) if overlaps else None,
                final_phase_locked=int(state["phase_locked"]), final_gpu_p95_ms=state["generation_p95_ms"],
                final_repeats=state["repeated_frames"], sim_fifo_occupied=len(tail) or None,
                sim_fifo_cycles=tail[-1] - tail[0] + 1 if tail else None)


def production(path):
    data = json.loads(path.read_bytes())
    test, = data["testes"]
    if test["limite_reais"] not in (30, 40) or data["hz_informados"] != 60 or not test["previsao"]:
        raise ValueError("expected a 60 Hz real-first cap test")
    s = test["resumo"]
    c = s["cadencia"]
    d = c["decisoes"]
    return dict(size=data["resolucao"], cap=test["limite_reais"], seconds=data["segundos_por_taxa"],
                real_median=s["reais_fps"], real_direct=s["reais_diretos"], predictions=s["previsoes_enviadas"],
                driver_median=s["enviados_fps"], useful_fps=c["envios_uteis_fps"],
                windows_ge58=c["janelas_minimo_58"], windows=c["janelas_de_1s"],
                over25_min=c["lacunas_25_por_min"], over33_min=c["lacunas_33_por_min"],
                max_ms=round(c["maior_lacuna_us"] / 1000, 3) if c["maior_lacuna_us"] else None,
                gpu_med_p95_ms=s["geracao_gpu_mediana_p95_ms"], submit_med_p95_ms=s["envio_mediana_p95_ms"],
                reduced_windows=s["janelas_fluxo_reduzido"], phase_windows=s["janelas_com_fase_estavel"], **d)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("kind", choices=["trace", "production"])
    parser.add_argument("--cap", choices=("30", "40", "tail-30", "tail-40", "burst-30", "dip-26"),
                        help="suffix of one deck-cap-* case in trace mode")
    parser.add_argument("entries", nargs="+", help="VERSION:RUN:DIR for traces, VERSION:JSON for production, in order")
    args = parser.parse_args()
    writer = None
    orders = {}
    for entry in args.entries:
        version, rest = entry.split(":", 1)
        if not version.isdigit():
            parser.error("use a numeric Deck revision")
        if args.kind == "trace":
            run, directory = rest.split(":", 1)
            folder = Path(directory)
            scale = float((folder / "time-scale.txt").read_text().split()[-1])
            records = [dict(version=version, run=run, time_scale=f"{scale:g}", cap=cap, **trace(folder, cap))
                       for cap in ([args.cap] if args.cap else (30, 40))]
        else:
            row = production(Path(rest))
            key = row["size"], row["cap"]
            orders[key] = orders.get(key, 0) + 1
            records = [dict(version=version, order=orders[key], **row)]
        if writer is None:
            writer = csv.DictWriter(sys.stdout, fieldnames=list(records[0]), lineterminator="\n")
            writer.writeheader()
        writer.writerows(records)


if __name__ == "__main__":
    main()
