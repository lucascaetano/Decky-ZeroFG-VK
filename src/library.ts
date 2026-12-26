// SPDX-License-Identifier: Apache-2.0
// The games on this device, and their launch options read and written one by one.
import { watchLaunchOptions, writeLaunchOptions } from "./launchOptions";

export interface LibraryGame {
  id: string;
  name: string;
  /** Added to Steam by the user: may be anything, an emulator or a Flatpak app too. */
  shortcut: boolean;
}

interface Overview {
  appid: number;
  app_type: number;
  display_name?: string;
  GetPerClientData?: (client: "local") => { installed?: boolean } | undefined;
}

const SHORTCUT = 1073741824;
const GAMES = [1, 2, 8]; // game, application, demo
const ANSWER_MS = 3000;

export function pickGames(apps: Overview[]): LibraryGame[] {
  const games = new Map<string, LibraryGame>();
  for (const app of apps) {
    const shortcut = app.app_type === SHORTCUT;
    if (!shortcut && !GAMES.includes(app.app_type)) continue;
    // Proton and the Steam runtimes are applications too, in some versions of Steam.
    if (/^(Proton|Steam Linux Runtime|Steamworks Common)\b/.test(app.display_name ?? "")) continue;
    if (!shortcut && app.GetPerClientData?.("local")?.installed !== true) continue;
    const id = String(app.appid);
    games.set(id, { id, name: app.display_name || id, shortcut });
  }
  return [...games.values()].sort((a, b) => Number(a.shortcut) - Number(b.shortcut) || a.name.localeCompare(b.name));
}

export function installedGames(): LibraryGame[] {
  const store = (window as unknown as { appStore?: { allApps?: Overview[] } }).appStore;
  return pickGames(Array.isArray(store?.allApps) ? store.allApps : []);
}

/** The first launch options that pass the test, or null when Steam gives none in time. */
export function waitForLaunchOptions(appid: string, test: (options: string) => boolean = () => true): Promise<string | null> {
  return new Promise((resolve) => {
    let stop: (() => void) | undefined;
    let done = false;
    const finish = (options: string | null) => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      // Steam may answer before it returns the handle.
      queueMicrotask(() => stop?.());
      resolve(options);
    };
    const timer = setTimeout(() => finish(null), ANSWER_MS);
    stop = watchLaunchOptions(appid, (options) => {
      if (test(options)) finish(options);
    });
  });
}

/** Writes the options and waits until Steam says they are the game's. */
export async function changeLaunchOptions(appid: string, options: string): Promise<boolean> {
  await writeLaunchOptions(appid, options);
  return (await waitForLaunchOptions(appid, (now) => now.trim() === options.trim())) !== null;
}

/** Runs the job for every item, a few at a time. */
export async function forEachFew<T>(items: T[], few: number, job: (item: T) => Promise<void>): Promise<void> {
  const left = [...items];
  await Promise.all(
    Array.from({ length: few }, async () => {
      for (let item = left.shift(); item !== undefined; item = left.shift()) await job(item);
    }),
  );
}
