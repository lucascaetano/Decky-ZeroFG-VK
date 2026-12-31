// SPDX-License-Identifier: Apache-2.0
import assert from "node:assert/strict";
import { beforeEach, test } from "node:test";
import { available, check, checking, deckBuild, install, newer, parseRelease, setChecking } from "../src/update.ts";

const SHA = "ab".repeat(32);
const current = "0.6.0-deck.7";
const next = "0.6.0-deck.8";
const repo = "lucascaetano/Decky-ZeroFG-VK";
const name = (v: string) => `Decky-ZeroFG-VK-v${v}.zip`;
const url = (v: string) => `https://github.com/${repo}/releases/download/v${v}/${name(v)}`;
const item = (v = next, asset: object = {}) => ({
  draft: false, prerelease: true, tag_name: "v" + v,
  assets: [{ name: name(v), browser_download_url: url(v), digest: "sha256:" + SHA, ...asset }],
});
const release = { version: next, url: url(next), sha256: SHA };
const day = 86400000;
const idle = () => false;
let data: unknown, calls: unknown[][], items: Map<string, string>, asked: number, ok: boolean;

beforeEach(() => {
  data = [item()];
  items = new Map();
  calls = [];
  asked = 0;
  ok = true;
  Object.assign(globalThis, {
    localStorage: { getItem: (key: string) => items.get(key) ?? null, setItem: (key: string, value: string) => items.set(key, value) },
    fetch: async (path: string, init: RequestInit) => {
      ++asked;
      assert.equal(path, `https://api.github.com/repos/${repo}/releases?per_page=30`);
      assert.equal(init.credentials, "omit");
      return { ok, status: ok ? 200 : 403, json: async () => data };
    },
    window: { DeckyBackend: { call: async (...args: unknown[]) => void calls.push(args) } },
  });
});

test("numeric Deck sequence, including new base versions, never upstream or dev", () => {
  assert.ok(newer("0.6.0-deck.10", "0.6.0-deck.9") && newer("0.7.0-deck.1", "0.6.0-deck.99"));
  assert.ok(!newer(current, current) && !newer(current, next));
  for (const bad of ["0.6.0", "dev", "0.6.0-deck.09", "0.6.0-beta.2", "0.6.0-deck.9007199254740993"]) {
    assert.ok(!deckBuild(bad) && !newer(bad, current) && !newer(next, bad));
  }
});

for (const [from, to] of [["0.6.0-deck.14", "0.6.0-deck.15"], ["0.6.0-deck.15", "0.6.0-deck.16"],
                          ["0.6.0-deck.16", "0.6.0-deck.17"]]) {
  test(`upgrades ${from} to ${to} through the verified plugin ZIP and Decky confirmation`, async () => {
    const candidate = item(to);
    candidate.assets.unshift({ ...candidate.assets[0], name: `DeckFG-Teste-v${to}.zip` });
    data = [item(from), candidate];
    const selected = await check(from);
    assert.ok(selected && selected.version === to);
    assert.equal(available(to), null);
    assert.deepEqual(calls, []);
    await install(selected, from, idle);
    assert.deepEqual(calls, [["utilities/install_plugin", url(to), "Decky-ZeroFG-VK", to, SHA, 2]]);
  });
}

test("selects the highest valid published Deck release, including prereleases, in any order", async () => {
  const v = "0.6.0-deck.10";
  data = [item(next), item(v), item("1.0.0"), item("0.6.0-deck.20", { digest: null }),
          { ...item("0.7.0-deck.1"), draft: true }, item(current)];
  assert.equal((await check(current))?.version, v);
  assert.equal(available(v), null);
  assert.equal(calls.length, 0);
});

test("only the exact matching asset with SHA-256 can be offered", () => {
  assert.deepEqual(parseRelease(item()), release);
  for (const asset of [
    { digest: null }, { digest: "sha256:dead" }, { digest: "sha1:" + SHA },
    { browser_download_url: url(current) }, { browser_download_url: url(next).replace("lucascaetano", "sherkovpt") },
    { browser_download_url: url(next) + "?other" }, { name: "DeckFG-Teste-v" + next + ".zip" },
  ]) assert.equal(parseRelease(item(next, asset)), null);
  for (const invalid of [null, {}, { ...item(), assets: [...item().assets, ...item().assets] }, item("0.6.0")])
    assert.equal(parseRelease(invalid), null);
});

test("automatic checks run daily, one toast per version, manual check on demand", async () => {
  const results = await Promise.all([check(current, day), check(current, day)]);
  assert.equal(results.filter(Boolean).length, 1);
  assert.equal(await check(current, day + 60000), null);
  assert.equal(asked, 1);
  assert.deepEqual(available(current), release);
  assert.equal(await check(current, 2 * day), null);
  assert.equal(asked, 2);
  assert.deepEqual(await check(current, 2 * day + 1, true), release);
  assert.equal(asked, 3);
  assert.equal(await check("0.6.0", 3 * day), null);
  assert.equal(asked, 3);
  assert.deepEqual(calls, []);
});

test("legacy opt-out is respected, legacy caches are not reused", async () => {
  items.set("decky-zerofg-vk-update", JSON.stringify({ off: true, release, told: next }));
  assert.equal(checking(), false);
  assert.equal(await check(current), null);
  assert.equal(asked, 0);
  setChecking(true);
  assert.equal(available(current), null);
  assert.deepEqual(await check(current), release);
  setChecking(false);
  assert.equal(available(current), null);
  assert.equal(await check(current, Date.now(), true), null);
  await assert.rejects(install(release, current, idle));
  assert.equal(asked, 1);
});

test("bad responses back off for an hour and a later success clears a withdrawn update", async () => {
  await check(current, day);
  ok = false;
  await assert.rejects(check(current, 2 * day), /403/);
  assert.equal(await check(current, 2 * day + 60_000), null);
  assert.equal(asked, 2);
  ok = true;
  data = {};
  await assert.rejects(check(current, 2 * day + 3600000));
  data = [item(current)];
  assert.equal(await check(current, 2 * day + 7200000), null);
  assert.equal(available(current), null);
});

test("rejects a tampered URL, a downgrade and a replaced or withdrawn asset", async () => {
  await check(current, day);
  const bad = { ...release, url: "https://example.org/untrusted.zip" };
  items.set("decky-zerofg-vk-deck-updates-v1", JSON.stringify({ release: bad }));
  assert.equal(available(current), null);
  await assert.rejects(install(bad, current, idle));
  await assert.rejects(install(release, next, idle));
  assert.equal(asked, 1);
  for (const changed of [[item(next, { digest: "sha256:" + "01".repeat(32) })], [item("0.6.0-deck.9")], []]) {
    data = changed;
    await assert.rejects(install(release, current, idle));
  }
  assert.deepEqual(calls, []);
});

test("never opens the installer during play, including a launch during the live check", async () => {
  await assert.rejects(install(release, current, () => true));
  assert.equal(asked, 0);
  let playing = false;
  const action = install(release, current, () => playing);
  playing = true;
  await assert.rejects(action);
  assert.deepEqual(calls, []);
});

test("only requests the Decky confirmation prompt on both bridge variants", async () => {
  const expected = ["utilities/install_plugin", url(next), "Decky-ZeroFG-VK", next, SHA, 2];
  await install(release, current, idle);
  Object.assign(window, { DeckyBackend: {
    callable: (route: string) => async (...args: unknown[]) => void calls.push([route, ...args]),
  } });
  await install(release, current, idle);
  assert.deepEqual(calls, [expected, expected]);
  assert.equal(asked, 2);
  Object.assign(window, { DeckyBackend: undefined });
  await assert.rejects(install(release, current, idle), /Decky/);
});
