// SPDX-License-Identifier: Apache-2.0
import assert from "node:assert/strict";
import { test } from "node:test";
import { describeDeck, type DeckReading } from "../src/deckStatus.ts";
import { t } from "../src/strings.ts";

const native: DeckReading = {
  state: "native", deck_mode: "native", target_fps: 60, real_fps: 40, shown_fps: 40,
};
const show = (change: Partial<DeckReading>) => describeDeck({ ...native, ...change }, t, "0", "");

test("40 fps is not near 60 even if the current instant is native", () => {
  assert.equal(show({})?.detail, t("deckSampling", { target: 60 }));
  assert.equal(show({ real_fps: 59.4 })?.detail, t("deckNative", { target: 60 }));
  assert.equal(show({ deck_mode: "busy", deck_pressure: "gpu" })?.detail, t("deckBusyGpu"));
  assert.equal(show({ deck_mode: "warming" })?.detail, t("deckWarming"));
  assert.equal(show({ target_fps: 0 }), undefined);
});

test("menu suspension distinguishes a saved gameplay reading from the menu itself", () => {
  const menu = { menu_suspended: true, before_menu_real: 38.2, before_menu_shown: 42.9 };
  assert.deepEqual(show(menu), {
    label: t("deckBeforeMenu", { real: 38, shown: 43 }), detail: t("deckMenuPaused"),
  });
  assert.equal(show({ menu_suspended: true })?.label, t("deckSteamMenu"));
  assert.equal(show({ ...menu, before_menu_shown: undefined })?.label, t("deckSteamMenu"));
  assert.equal(show({ ...menu, menu_suspended: false })?.label, t("deckReals", { real: 40 }));
});

test("only attribute repeated shortfalls to observed causes in gameplay", () => {
  const active: Partial<DeckReading> = { state: "active", deck_mode: "predict", real_fps: 38, shown_fps: 43 };
  const cadence = { lost_queue: 2, lost_image: 12, lost_driver: 1 };
  assert.equal(show({ ...active, cadence })?.detail, t("deckImageLoss", { count: 12, target: 60 }));
  assert.equal(show({ ...active, cadence: { ...cadence, menu_ms: 5 } })?.detail, t("deckResuming"));
  assert.equal(show({ ...active, cadence, shown_fps: 59.8 })?.label, t("active", { real: 38, shown: 60 }));
  assert.equal(show({ ...active, cadence: {} })?.detail, t("deckPredicting", { skipped: "0" }));
});
