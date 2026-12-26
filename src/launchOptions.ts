// SPDX-License-Identifier: Apache-2.0
// Puts the launch wrapper in a game's launch options, and takes it out, on systems that do not run it by themselves.

const COMMAND = "%command%";
const MARK = "/decky-zerofg-vk/zerofg-launch";
const OURS = /(?:"[^"]*\/decky-zerofg-vk\/zerofg-launch"|'[^']*\/decky-zerofg-vk\/zerofg-launch'|[^\s"']*\/decky-zerofg-vk\/zerofg-launch)[ \t]*/g;
// The launcher of another plugin, Decky Launch Options, which it puts in the games it manages.
const DLO = /(?:~|\/[^\s"']*)\/\.dlo\/run[ \t]+(?=.*%command%)/g;
const ARMADA = /(["']?)\/usr\/libexec\/armada\/armada-game-launch\1(?=\s)/;

export function hasDlo(options: string): boolean {
  return options.search(DLO) >= 0;
}

/** The options without the launcher of Decky Launch Options. Only for when that plugin is gone: nothing else takes it out. */
export function dropDlo(options: string): string {
  const left = options.replace(DLO, "").trim();
  return left === COMMAND ? "" : left;
}

export function hasWrapper(options: string): boolean {
  return options.includes(MARK);
}

/** The options with the wrapper in front of the command, or null when they are too unusual to change safely. */
export function addWrapper(options: string, wrapper: string): string | null {
  if (hasWrapper(options)) return options;
  const command = options.indexOf(COMMAND);
  // Without %command%, Steam gives the options to the game as arguments.
  if (command < 0) return `${wrapper} ${COMMAND} ${options.trim()}`.trim();
  // In front of ArmadaOS's own launcher, as newer versions of the system do it.
  const armada = ARMADA.exec(options.slice(0, command));
  const at = armada ? armada.index : command;
  if (at > 0 && !/\s/.test(options[at - 1])) return null;
  return `${options.slice(0, at)}${wrapper} ${options.slice(at)}`;
}

export function removeWrapper(options: string): string {
  const left = options.replace(OURS, "").trim();
  return left === COMMAND ? "" : left;
}

/** Follows a game's launch options. Gives the function that stops it. */
export function watchLaunchOptions(appid: string, changed: (options: string) => void): () => void {
  const handle = SteamClient.Apps.RegisterForAppDetails(Number(appid), (details) => {
    if (typeof details?.strLaunchOptions === "string") changed(details.strLaunchOptions);
  });
  return () => handle.unregister();
}

export async function writeLaunchOptions(appid: string, options: string): Promise<void> {
  await SteamClient.Apps.SetAppLaunchOptions(Number(appid), options);
}
