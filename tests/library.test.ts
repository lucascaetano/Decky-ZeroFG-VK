// SPDX-License-Identifier: Apache-2.0
import assert from "node:assert/strict";
import { registerHooks } from "node:module";
import { test } from "node:test";

// The sources import each other without the extension, as the bundler wants it.
registerHooks({
  resolve: (name, context, next) => next(name.startsWith("./") && !name.endsWith(".ts") ? `${name}.ts` : name, context),
});
const { changeLaunchOptions, forEachFew, pickGames, waitForLaunchOptions } = await import("../src/library.ts");

const installed = (yes: boolean) => () => ({ installed: yes });

test("only what can be played on this device is listed, shortcuts last", () => {
  const games = pickGames([
    { appid: 4000000000, app_type: 1073741824, display_name: "An emulator" },
    { appid: 12210, app_type: 1, display_name: "Grand Theft Auto IV", GetPerClientData: installed(true) },
    { appid: 1, app_type: 1, display_name: "Not installed", GetPerClientData: installed(false) },
    { appid: 2, app_type: 1, display_name: "Unknown" },
    { appid: 3, app_type: 2, display_name: "Proton 11.0", GetPerClientData: installed(true) },
    { appid: 4, app_type: 4, display_name: "A tool", GetPerClientData: installed(true) },
    { appid: 5, app_type: 8, display_name: "A demo", GetPerClientData: installed(true) },
  ]);
  assert.deepEqual(games.map((game) => game.name), ["A demo", "Grand Theft Auto IV", "An emulator"]);
  assert.deepEqual(games.map((game) => game.shortcut), [false, false, true]);
});

/** Steam's part: answers each registration at once, and again after a change. */
function fakeSteam(options: Map<number, string>, keeps = true) {
  const listeners = new Map<object, [number, (details: unknown) => void]>();
  (globalThis as Record<string, unknown>).SteamClient = {
    Apps: {
      RegisterForAppDetails(id: number, callback: (details: unknown) => void) {
        const handle = { unregister: () => void listeners.delete(handle) };
        listeners.set(handle, [id, callback]);
        if (options.has(id)) callback({ strLaunchOptions: options.get(id) });
        return handle;
      },
      SetAppLaunchOptions(id: number, value: string) {
        if (!keeps) return;
        setTimeout(() => {
          options.set(id, value);
          for (const [game, callback] of [...listeners.values()]) if (game === id) callback({ strLaunchOptions: value });
        }, 10);
      },
    },
  };
  return listeners;
}

test("options are read and written, and nothing keeps listening", async () => {
  const options = new Map([[7, "-novid"]]);
  const listeners = fakeSteam(options);
  assert.equal(await waitForLaunchOptions("7"), "-novid");
  assert.equal(await changeLaunchOptions("7", "x %command%"), true);
  assert.equal(options.get(7), "x %command%");
  assert.equal(await waitForLaunchOptions("8"), null);
  await Promise.resolve();
  assert.equal(listeners.size, 0);
});

test("a change that Steam does not take is noticed", async () => {
  fakeSteam(new Map([[7, "-novid"]]), false);
  assert.equal(await changeLaunchOptions("7", "x %command%"), false);
});

test("a few at a time, and each once", async () => {
  let now = 0;
  let most = 0;
  const seen: number[] = [];
  await forEachFew([...Array(20).keys()], 4, async (item) => {
    most = Math.max(most, ++now);
    await new Promise((resolve) => setTimeout(resolve, 1));
    seen.push(item);
    --now;
  });
  assert.equal(most, 4);
  assert.deepEqual(seen.sort((a, b) => a - b), [...Array(20).keys()]);
});
