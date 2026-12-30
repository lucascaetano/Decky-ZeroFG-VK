// SPDX-License-Identifier: Apache-2.0
// The Deck editions are GitHub prereleases. Never replace one with the upstream build.
const REPOSITORY = "lucascaetano/Decky-ZeroFG-VK";
const RELEASES = `https://api.github.com/repos/${REPOSITORY}/releases?per_page=30`;
const PLUGIN = "Decky-ZeroFG-VK";
const UPDATE = 2; // Decky's InstallType.UPDATE requests a confirmation dialog.
const EVERY_MS = 24 * 60 * 60 * 1000;
const RETRY_MS = 60 * 60 * 1000;
const KEY = "decky-zerofg-vk-deck-updates-v1";
const LEGACY_KEY = "decky-zerofg-vk-update";

export interface Release {
  version: string;
  url: string;
  sha256: string;
}

interface Saved {
  off?: boolean;
  asked?: number;
  answered?: boolean;
  release?: Release;
  told?: string;
}

function parts(version: string): number[] | null {
  const match = /^(0|[1-9]\d*)\.(0|[1-9]\d*)\.(0|[1-9]\d*)-deck\.(0|[1-9]\d*)$/.exec(version);
  if (!match) return null;
  const numbers = match.slice(1).map(Number);
  return numbers.every(Number.isSafeInteger) ? numbers : null;
}

export const deckBuild = (version: string): boolean => typeof version === "string" && parts(version) !== null;

export function newer(a: string, b: string): boolean {
  const x = parts(a), y = parts(b);
  if (!x || !y) return false;
  for (let i = 0; i < x.length; ++i) {
    if (x[i] !== y[i]) return x[i] > y[i];
  }
  return false;
}

function valid(candidate?: Release): candidate is Release {
  if (!candidate || !deckBuild(candidate.version) || typeof candidate.sha256 !== "string") return false;
  const tag = "v" + candidate.version;
  return /^[0-9a-f]{64}$/.test(candidate.sha256) &&
    candidate.url === `https://github.com/${REPOSITORY}/releases/download/${tag}/${PLUGIN}-${tag}.zip`;
}

export function parseRelease(data: unknown): Release | null {
  const item = data as { draft?: unknown; tag_name?: unknown;
    assets?: { name?: unknown; browser_download_url?: unknown; digest?: unknown }[] } | null;
  if (item?.draft !== false || typeof item.tag_name !== "string" || !item.tag_name.startsWith("v")
    || !Array.isArray(item.assets)) return null;
  const version = item.tag_name.slice(1);
  if (!deckBuild(version)) return null;
  const files = item.assets.filter((asset) => asset?.name === `${PLUGIN}-${item.tag_name}.zip`);
  if (files.length !== 1) return null;
  const { browser_download_url: url, digest } = files[0];
  if (typeof url !== "string" || typeof digest !== "string" || !digest.startsWith("sha256:")) return null;
  const release = { version, url, sha256: digest.slice(7) };
  return valid(release) ? release : null;
}

function load(): Saved {
  try {
    const stored = localStorage.getItem(KEY);
    // Migrate only the opt-out. An old ZIP or notification belongs to another repository.
    if (stored === null) return { off: JSON.parse(localStorage.getItem(LEGACY_KEY) ?? "{}")?.off === true };
    const saved: unknown = JSON.parse(stored);
    return saved && typeof saved === "object" ? saved : {};
  } catch {
    return {};
  }
}

function save(change: Saved): void {
  localStorage.setItem(KEY, JSON.stringify({ ...load(), ...change }));
}

export const checking = (): boolean => !load().off;
export const setChecking = (on: boolean): void => save({ off: !on });

export function available(version: string): Release | null {
  const { off, release } = load();
  return !off && valid(release) && newer(release.version, version) ? release : null;
}

let pending: Promise<Release | null> | undefined;

async function latest(): Promise<Release | null> {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), 12000);
  try {
    const response = await fetch(RELEASES, {
      headers: { Accept: "application/vnd.github+json" },
      credentials: "omit", cache: "no-store", signal: controller.signal,
    });
    if (!response.ok) throw new Error(`GitHub HTTP ${response.status}`);
    const releases: unknown = await response.json();
    if (!Array.isArray(releases)) throw new Error("Invalid GitHub release list");
    let best: Release | null = null;
    for (const item of releases) {
      const next = parseRelease(item);
      if (next && (!best || newer(next.version, best.version))) best = next;
    }
    return best;
  } finally {
    clearTimeout(timer);
  }
}

function refresh(now: number): Promise<Release | null> {
  if (!pending) {
    save({ asked: now, answered: false });
    pending = latest().then((release) => {
      save({ answered: true, release: release ?? undefined });
      return release;
    }).finally(() => { pending = undefined; });
  }
  return pending;
}

// Manual checks bypass the daily timer. Only automatic notifications are deduplicated.
export async function check(version: string, now = Date.now(), manual = false): Promise<Release | null> {
  if (!deckBuild(version)) return null;
  const { off, asked, answered } = load();
  if (off) return null;
  if (manual || pending || typeof asked !== "number" || now < asked ||
      now - asked >= (answered ? EVERY_MS : RETRY_MS)) await refresh(now);
  const release = available(version);
  if (!release || (!manual && load().told === release.version)) return null;
  save({ told: release.version });
  return release;
}

interface Backend {
  call?: (route: string, ...args: unknown[]) => Promise<unknown>;
  callable?: (route: string) => (...args: unknown[]) => Promise<unknown>;
}

// Recheck live metadata before asking Decky. A notification or cached URL
// alone must never authorize a download or silently select a different build.
export async function install(release: Release, version: string, playing: () => boolean): Promise<void> {
  if (!checking() || !valid(release) || !newer(release.version, version) || playing())
    throw new Error("Update unavailable");
  const fresh = await refresh(Date.now());
  if (!checking() || playing() || !fresh || fresh.url !== release.url || fresh.sha256 !== release.sha256)
    throw new Error("Update unavailable");
  const backend = (window as unknown as { DeckyBackend?: Backend }).DeckyBackend;
  const route = "utilities/install_plugin";
  const args = [fresh.url, PLUGIN, fresh.version, fresh.sha256, UPDATE];
  if (backend?.callable) await backend.callable(route)(...args);
  else if (backend?.call) await backend.call(route, ...args);
  else throw new Error("Missing Decky installer");
}
