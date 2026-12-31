// SPDX-License-Identifier: Apache-2.0
import type { t as translate } from "./strings";

export interface DeckReading {
  state: "active" | "native" | "passthrough" | "unsupported";
  real_fps: number;
  shown_fps: number;
  target_fps?: number;
  deck_mode?: "native" | "fill" | "predict" | "busy" | "slow" | "warming";
  deck_pressure?: "gpu" | "display" | "image" | "queue" | "";
  reduced_flow?: boolean;
  submit_p95_ms?: number;
  menu_suspended?: boolean;
  before_menu_real?: number;
  before_menu_shown?: number;
  cadence?: Partial<Record<"menu_ms" | "lost_image" | "lost_driver" | "lost_queue" | "lost_history" | "intentional", number>>;
}

const pressureHints = {
  gpu: "deckBusyGpu",
  display: "deckBusyDisplay",
  image: "deckBusyImage",
  queue: "deckBusyQueue",
  "": "deckBusy",
} as const;

export function describeDeck(status: DeckReading, t: typeof translate, skipped: string, watts: string) {
  if (!status.target_fps || !status.deck_mode) return;
  const real = Math.round(status.real_fps);
  const shown = Math.round(status.shown_fps);
  const target = Math.round(status.target_fps);
  if (status.menu_suspended) {
    const prior = status.before_menu_real;
    const output = status.before_menu_shown;
    const known = typeof prior === "number" && prior > 0 && typeof output === "number" && output >= 0;
    return {
      label: known ? t("deckBeforeMenu", { real: Math.round(prior), shown: Math.round(output) }) : t("deckSteamMenu"),
      detail: t("deckMenuPaused") + watts,
    };
  }
  if (status.state === "native") {
    const hint = status.deck_mode === "busy" ? pressureHints[status.deck_pressure ?? ""] ?? "deckBusy"
      : status.deck_mode === "slow" ? "deckSlow"
      : status.deck_mode === "warming" ? "deckWarming"
      : real >= target - 1 ? "deckNative" : "deckSampling";
    return { label: t(hint === "deckSampling" ? "deckReals" : "realOnly", { real }), detail: t(hint, { target }) + watts };
  }
  if (status.state !== "active") return;
  const ms = status.submit_p95_ms;
  const delay = ms ? t("deckSubmit", {
    ms: ms.toLocaleString(undefined, { maximumFractionDigits: ms < 0.1 ? 2 : ms < 10 ? 1 : 0 }),
  }) : "";
  const label = t("active", { real, shown });
  const c = status.cadence;
  if (c?.menu_ms) return { label, detail: t("deckResuming") + watts };
  if (shown < target - 2 && c) {
    // Show a measured loss, never infer GPU load from a missing image.
    const losses = [
      ["deckImageLoss", c.lost_image ?? 0], ["deckQueueLoss", c.lost_queue ?? 0],
      ["deckDriverLoss", c.lost_driver ?? 0], ["deckTimingLoss", c.intentional ?? 0],
      ["deckHistoryLoss", c.lost_history ?? 0],
    ] as const;
    const [key, count] = losses.reduce((best, item) => item[1] > best[1] ? item : best);
    if (count >= 2) return { label, detail: t(key, { count, target }) + delay + watts };
  }
  const mode = status.deck_mode === "predict" ? "deckPredicting" : "deckStatus";
  const quality = status.reduced_flow ? t("deckReducedFlow") : "";
  return { label, detail: t(mode, { target, skipped }) + quality + delay + watts };
}
