// SPDX-License-Identifier: Apache-2.0
import assert from "node:assert/strict";
import { test } from "node:test";
import { requestResolution, savedResolution } from "../src/resolution.ts";

const id = "4225980";
function setup(resolution = "Default", internal = false) {
  const memory = new Map();
  const writes: string[] = [];
  const details = { unAppID: Number(id), strResolutionOverride: resolution, bOverrideInternalResolution: internal };
  let observers = 0;
  const apps = {
    RegisterForAppDetails(app: number, notify: Function) {
      assert.equal(app, Number(id));
      ++observers;
      notify({ ...details, unAppID: app + 1 });
      notify({ ...details });
      return { unregister() { --observers; } };
    },
    SetAppResolutionOverride(app: number, next: string) {
      assert.equal(app, Number(id));
      writes.push(next);
      details.strResolutionOverride = next;
    },
    ToggleOverrideResolutionForInternalDisplay(app: number) {
      assert.equal(app, Number(id));
      writes.push("toggle");
      details.bOverrideInternalResolution = !details.bOverrideInternalResolution;
    },
  };
  globalThis.SteamClient = { Apps: apps };
  Object.defineProperty(globalThis, "localStorage", { configurable: true, value: {
    getItem: (k: string) => memory.get(k) ?? null,
    setItem: (k: string, v: string) => memory.set(k, v),
    removeItem: (k: string) => memory.delete(k),
  } });
  return { apps, details, writes, observers: () => observers };
}
const request = (undo = false) => requestResolution(id, undo, () => true);

test("native mode changes only on request, reads back both Steam settings and restores them", async () => {
  for (const resolution of ["Native", "Default", "", "1280x800"]) {
    for (const internal of [true, false]) {
      const steam = setup(resolution, internal);
      assert.equal(await request(), "saved");
      assert.equal(steam.details.strResolutionOverride, "1152x720");
      assert.equal(steam.details.bOverrideInternalResolution, true);
      assert.equal(savedResolution("1"), null);
      assert.equal(await request(true), "restored");
      assert.equal(steam.details.strResolutionOverride, resolution || "Default");
      assert.equal(steam.details.bOverrideInternalResolution, internal);
      assert.equal(steam.writes.filter(x => x === "toggle").length, internal ? 0 : 2);
      assert.equal(steam.observers(), 0);
      assert.equal(savedResolution(id), null);
    }
  }
});

test("custom resolution, manual changes, stale game and concurrent taps are respected", async () => {
  for (const custom of ["1024x640", "1152x720", "1920x1080"]) {
    const steam = setup(custom);
    assert.equal(await request(), "manual");
    assert.deepEqual(steam.writes, []);
  }
  const steam = setup();
  let checks = 0;
  assert.equal(await requestResolution(id, false, () => ++checks === 1), "failed");
  assert.deepEqual(steam.writes, []);
  assert.deepEqual(await Promise.all([request(), request()]), ["saved", "failed"]);
  steam.details.strResolutionOverride = "1280x720";
  assert.equal(await request(true), "manual");
  assert.deepEqual(steam.writes, ["1152x720", "toggle"]);
  assert.equal(savedResolution(id), null);
});

test("Steam failures leave a partial request reversible, even after a partial restore", async () => {
  const steam = setup();
  const toggle = steam.apps.ToggleOverrideResolutionForInternalDisplay;
  steam.apps.ToggleOverrideResolutionForInternalDisplay = () => { throw Error("disconnected"); };
  assert.equal(await request(), "failed");
  assert.equal(await request(true), "restored");
  assert.equal(steam.details.strResolutionOverride, "Default");
  steam.apps.ToggleOverrideResolutionForInternalDisplay = toggle;
  assert.equal(await request(), "saved");
  steam.apps.ToggleOverrideResolutionForInternalDisplay = () => { throw Error("disconnected"); };
  assert.equal(await request(true), "failed");
  steam.apps.ToggleOverrideResolutionForInternalDisplay = toggle;
  assert.equal(await request(true), "restored");
  assert.equal(steam.details.bOverrideInternalResolution, false);
  assert.equal(steam.observers(), 0);
});

test("no writes without storage, matching app or internal display state", async (t) => {
  const steam = setup();
  localStorage.setItem = () => { throw Error("blocked"); };
  assert.equal(await request(), "failed");
  assert.deepEqual(steam.writes, []);
  const old = setup();
  delete old.details.bOverrideInternalResolution;
  t.mock.timers.enable({ apis: ["setTimeout"] });
  const response = request();
  t.mock.timers.tick(2600);
  assert.equal(await response, "failed");
  assert.deepEqual(old.writes, []);
  assert.equal(old.observers(), 0);
});
