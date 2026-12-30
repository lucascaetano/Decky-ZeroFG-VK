// SPDX-License-Identifier: Apache-2.0
// An explicit per-game request to Steam. Gamescope still decides whether it can scale.
const target = "1152x720";
const allowed = ["Default", "Native", "1280x800"];
const key = (id: string) => "zerofg.resolution." + id;
type Mode = { resolution: string; internal: boolean };
type Result = "saved" | "restored" | "manual" | "failed";
type Backup = Mode & { phase: "applying" | "active" | "restoring" };
let pending = false;

export function savedResolution(id: string): Backup | null {
  try {
    const value = JSON.parse(localStorage.getItem(key(id)) ?? "null");
    if (allowed.includes(value?.resolution) && typeof value.internal === "boolean" &&
        ["applying", "active", "restoring"].includes(value.phase)) return value;
  } catch { /* Steam storage may be unavailable. */ }
  return null;
}

// Never infer the state of a toggle-only control. Some Steam versions omit the field.
function observe(app: number, accept: (mode: Mode) => boolean = () => true): Promise<Mode | null> {
  return new Promise((resolve) => {
    let stop: (() => void) | undefined;
    let done = false;
    const finish = (mode: Mode | null) => {
      if (done) return;
      done = true;
      clearTimeout(timer);
      queueMicrotask(() => { try { stop?.(); } catch { /* Steam client disconnected. */ } });
      resolve(mode);
    };
    const timer = setTimeout(() => finish(null), 2500);
    try {
      const handle = SteamClient.Apps.RegisterForAppDetails(app, (details) => {
        const internal = details?.bOverrideInternalResolution;
        if (details?.unAppID !== app || typeof internal !== "boolean" ||
            typeof details.strResolutionOverride !== "string") return;
        const mode = { resolution: details.strResolutionOverride || "Default", internal };
        if (accept(mode)) finish(mode);
      });
      stop = () => handle.unregister();
    } catch { finish(null); }
  });
}

export async function requestResolution(id: string, restore: boolean, current: () => boolean): Promise<Result> {
  const app = Number(id);
  if (pending || !Number.isInteger(app) || app <= 0 || app > 0xffffffff || !current()) return "failed";
  pending = true;
  try {
    const apps = SteamClient.Apps;
    if (!apps.SetAppResolutionOverride || !apps.ToggleOverrideResolutionForInternalDisplay) return "failed";
    const before = await observe(app);
    if (!before || !current()) return "failed";
    const saved = savedResolution(id);
    if (restore !== !!saved) return "failed";
    if (saved) {
      // A manual Steam change supersedes our request. Only undo our own settings.
      const partialApply = saved.phase === "applying" && before.resolution === target;
      const partialUndo = saved.phase === "restoring" && before.resolution === saved.resolution;
      if (!partialApply && !partialUndo && (before.resolution !== target || !before.internal)) {
        localStorage.removeItem(key(id));
        return "manual";
      }
    } else if (!allowed.includes(before.resolution)) return "manual";
    const backup = saved ?? before;
    localStorage.setItem(key(id), JSON.stringify({ ...backup, phase: saved ? "restoring" : "applying" }));
    if (!savedResolution(id)) return "failed";
    const next = saved ?? { resolution: target, internal: true };
    if (before.resolution !== next.resolution) await apps.SetAppResolutionOverride(app, next.resolution);
    const confirmed = await observe(app, (m) => m.resolution === next.resolution);
    if (!confirmed) return "failed";
    if (confirmed.internal !== next.internal) {
      await apps.ToggleOverrideResolutionForInternalDisplay(app);
      if (!await observe(app, (m) => m.resolution === next.resolution && m.internal === next.internal))
        return "failed";
    }
    if (saved) localStorage.removeItem(key(id));
    else localStorage.setItem(key(id), JSON.stringify({ ...before, phase: "active" }));
    return saved ? "restored" : "saved";
  } catch {
    return "failed";
  } finally {
    pending = false;
  }
}
