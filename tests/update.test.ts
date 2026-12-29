// SPDX-License-Identifier: Apache-2.0
import assert from "node:assert/strict";
import { beforeEach, test } from "node:test";

const { available, check, install, newer, parseRelease, setChecking } = await import("../src/update.ts");

const SHA = "ab".repeat(32);
const DOWNLOAD = "https://github.com/sherkovpt/Decky-ZeroFG-VK/releases/download/v0.4.0/Decky-ZeroFG-VK-v0.4.0.zip";
const answer = (asset: object = {}, release: object = {}) => ({
  tag_name: "v0.4.0",
  assets: [{ name: "Decky-ZeroFG-VK-v0.4.0.zip", browser_download_url: DOWNLOAD, digest: `sha256:${SHA}`, ...asset }],
  ...release,
});
const DAY = 24 * 60 * 60 * 1000;

let asked = 0;
let ok = true;
beforeEach(() => {
  const items = new Map<string, string>();
  asked = 0;
  ok = true;
  Object.assign(globalThis, {
    localStorage: { getItem: (key: string) => items.get(key) ?? null, setItem: (key: string, value: string) => items.set(key, value) },
    fetch: async () => {
      ++asked;
      return { ok, status: ok ? 200 : 403, json: async () => answer() };
    },
    window: globalThis,
  });
});

test("versions are compared as numbers", () => {
  assert.ok(newer("0.10.0", "0.9.9") && newer("1.0.0", "0.99.0") && newer("0.3.1", "0.3"));
  assert.ok(!newer("0.3.0", "0.3.0") && !newer("0.2.9", "0.3.0") && !newer("x", "0.1.0") && !newer("1.0.0", "dev"));
});

test("a Deck build neither queries nor offers an upstream archive, even from cache", async () => {
  const deck = "0.3.0-deck.1";
  assert.equal(await check(deck, 100 * DAY), null);
  assert.equal(asked, 0);
  assert.ok(await check("0.3.0", 100 * DAY));
  assert.equal(available(deck), null);
  assert.equal(await check(deck, 102 * DAY), null);
  assert.equal(asked, 1);
});

test("only this plugin's own file, with its hash, is taken", () => {
  assert.deepEqual(parseRelease(answer()), { version: "0.4.0", url: DOWNLOAD, sha256: SHA });
  assert.equal(parseRelease(answer({ digest: null })), null);
  assert.equal(parseRelease(answer({ browser_download_url: "https://example.com/Decky-ZeroFG-VK-v0.4.0.zip" })), null);
  assert.equal(parseRelease(answer({ name: "other.zip" })), null);
  assert.equal(parseRelease(answer({}, { tag_name: "v0.4.0-beta" })), null);
  assert.equal(parseRelease(null), null);
  assert.equal(parseRelease({ message: "Not Found" }), null);
});

test("GitHub is asked once a day, and the user told once", async () => {
  const now = 100 * DAY;
  assert.equal((await check("0.3.0", now))?.version, "0.4.0");
  assert.equal(await check("0.3.0", now + 1000), null);
  assert.equal(asked, 1);
  assert.equal(available("0.3.0")?.version, "0.4.0");
  assert.equal(available("0.4.0"), null);
  assert.equal(await check("0.3.0", now + DAY), null);
  assert.equal(asked, 2);
});

test("a failure is not repeated at once, and off means no request", async () => {
  const now = 100 * DAY;
  ok = false;
  await assert.rejects(check("0.3.0", now), /403/);
  assert.equal(await check("0.3.0", now + 60_000), null);
  assert.equal(asked, 1);
  ok = true;
  setChecking(false);
  assert.equal(await check("0.3.0", now + DAY), null);
  assert.equal(asked, 1);
  setChecking(true);
  assert.equal((await check("0.3.0", now + DAY))?.version, "0.4.0");
  setChecking(false);
  assert.equal(available("0.3.0"), null);
});

test("Decky's installer gets the file and its hash", async () => {
  const calls: unknown[][] = [];
  Object.assign(globalThis, { DeckyBackend: { call: async (...args: unknown[]) => void calls.push(args) } });
  await install({ version: "0.4.0", url: DOWNLOAD, sha256: SHA });
  assert.deepEqual(calls, [["utilities/install_plugin", DOWNLOAD, "Decky-ZeroFG-VK", "0.4.0", SHA, 2]]);
});
