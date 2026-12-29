// SPDX-License-Identifier: Apache-2.0
// Looks for a newer release on GitHub, and hands it to Decky's own installer, which asks the user first and checks the file.

const REPOSITORY = "sherkovpt/Decky-ZeroFG-VK";
const LATEST = `https://api.github.com/repos/${REPOSITORY}/releases/latest`;
const DOWNLOADS = `https://github.com/${REPOSITORY}/releases/download/`;
const PLUGIN = "Decky-ZeroFG-VK";
const UPDATE = 2; // Decky's InstallType
const EVERY_MS = 24 * 60 * 60 * 1000;
const RETRY_MS = 60 * 60 * 1000;
const KEY = "decky-zerofg-vk-update";

export interface Release {
  version: string;
  url: string;
  sha256: string;
}

interface Saved {
  off?: boolean;
  /** When GitHub was last asked, whatever it said. */
  asked?: number;
  answered?: boolean;
  release?: Release;
  /** The version the user was already told about. */
  told?: string;
}

/** Whether version a is newer than b: both are plain numbers with dots. */
export function newer(a: string, b: string): boolean {
  const [x, y] = [a, b].map((version) => version.split(".").map(Number));
  if ([...x, ...y].some(Number.isNaN)) return false;
  for (let i = 0; i < Math.max(x.length, y.length); ++i) {
    if ((x[i] ?? 0) !== (y[i] ?? 0)) return (x[i] ?? 0) > (y[i] ?? 0);
  }
  return false;
}

/** What GitHub says of the latest release, or null when it is not one this plugin can install safely. */
export function parseRelease(data: unknown): Release | null {
  const release = data as { tag_name?: unknown; assets?: { name?: unknown; browser_download_url?: unknown; digest?: unknown }[] } | null;
  const version = /^v(\d+\.\d+\.\d+)$/.exec(String(release?.tag_name))?.[1];
  if (!version || !Array.isArray(release?.assets)) return null;
  const asset = release.assets.find((one) => one?.name === `${PLUGIN}-v${version}.zip`);
  const url = String(asset?.browser_download_url);
  const sha256 = /^sha256:([0-9a-f]{64})$/.exec(String(asset?.digest))?.[1];
  return sha256 && url.startsWith(DOWNLOADS) ? { version, url, sha256 } : null;
}

function load(): Saved {
  try {
    const saved: unknown = JSON.parse(localStorage.getItem(KEY) ?? "{}");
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
// Upstream release archives replace the Deck build, including its pacing changes.
export const upstreamBuild = (version: string): boolean => /^\d+\.\d+\.\d+$/.test(version);

/** The release to offer to someone who has `version`. */
export function available(version: string): Release | null {
  if (!upstreamBuild(version)) return null;
  const { off, release } = load();
  return !off && release && newer(release.version, version) ? release : null;
}

/** Asks GitHub, once a day at most. Gives a release the user was not told about yet. */
export async function check(version: string, now = Date.now()): Promise<Release | null> {
  if (!upstreamBuild(version)) return null;
  const { off, asked = 0, answered } = load();
  if (off) return null;
  if (Math.abs(now - asked) >= (answered ? EVERY_MS : RETRY_MS)) {
    save({ asked: now, answered: false });
    const response = await fetch(LATEST, { headers: { Accept: "application/vnd.github+json" } });
    if (!response.ok) throw new Error(`GitHub: HTTP ${response.status}`);
    save({ answered: true, release: parseRelease(await response.json()) ?? undefined });
  }
  const release = available(version);
  if (!release || load().told === release.version) return null;
  save({ told: release.version });
  return release;
}

interface Backend {
  call(route: string, ...args: unknown[]): Promise<unknown>;
}

/** Opens Decky's question about installing it. */
export async function install(release: Release): Promise<void> {
  const backend = (window as unknown as { DeckyBackend?: Backend }).DeckyBackend;
  if (!backend) throw new Error("This version of Decky does not offer it");
  await backend.call("utilities/install_plugin", release.url, PLUGIN, release.version, release.sha256, UPDATE);
}
