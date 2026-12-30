// SPDX-License-Identifier: Apache-2.0
import { callable, definePlugin, toaster } from "@decky/api";
import {
  ButtonItem,
  DropdownItem,
  Field,
  ModalRoot,
  PanelSection,
  PanelSectionRow,
  Router,
  SliderField,
  ToggleField,
  showModal,
  staticClasses,
} from "@decky/ui";
import { useCallback, useEffect, useRef, useState } from "react";
import { FaForward } from "react-icons/fa";

import { copyText } from "./clipboard";
import { GamesModal } from "./games";
import { requestResolution, savedResolution } from "./resolution";
import { t } from "./strings";
import { available, check, checking, deckBuild, install, setChecking } from "./update";
import { addWrapper, dropDlo, hasDlo, hasWrapper, removeWrapper, watchLaunchOptions, writeLaunchOptions } from "./launchOptions";

interface LayerStatus {
  state: "active" | "native" | "passthrough" | "unsupported";
  reason: string;
  fresh: boolean;
  width: number;
  height: number;
  real_fps: number;
  shown_fps: number;
  multiplier: number;
  fps_cap: number;
  auto: boolean;
  refresh_hz: number;
  measured: boolean;
  latency_ms: number;
  gpu_ms: number;
  skipped: number;
  target_fps?: number;
  deck_mode?: "native" | "fill" | "predict" | "busy" | "slow" | "warming";
  deck_pressure?: "gpu" | "display" | "image" | "queue" | "";
  reduced_flow?: boolean;
  submit_p95_ms?: number;
}

interface GameSettings {
  enabled: boolean;
  deck_60: boolean;
  predict_30: boolean;
  auto_upscale: boolean;
  auto: boolean;
  saver: boolean;
  multiplier: number;
  fps_cap: number;
  refresh_hz: number;
  compat: boolean;
  overlay: number;
  dxvk_low_latency: boolean;
  vkd3d_low_latency: boolean;
  gamescope_wsi: boolean;
  hdr: boolean;
}

interface State {
  reports?: {
    paired: boolean;
    pairing: boolean;
    ip: string;
    code: string;
    problem: string;
    enabled: boolean;
    samples: number;
    sent: number;
    queued: number;
    dropped: number;
  };
  version: string;
  installed: boolean;
  error: string;
  automatic: boolean;
  launch_wrapper: string;
  /** The plugin Decky Launch Options is installed. */
  launch_options_plugin: boolean;
  refresh_hz: number;
  own_profile: boolean;
  settings: GameSettings;
  upscale?: Extract<Parameters<typeof t>[0], `upscale${string}`> | "";
  status: LayerStatus | null;
  /** Why a running game shows nothing yet, or "". */
  why: string;
  /** What the device takes from the battery, 0 = unknown. */
  watts: number;
}

type AppId = string | null;

const getState = callable<[appid: AppId], State>("get_state");
const setSetting = callable<[appid: AppId, key: string, value: number | boolean], State>("set_setting");
const setProfile = callable<[appid: string, name: string, own: boolean], State>("set_profile");
const reinstall = callable<[appid: AppId], State>("reinstall");
const getLog = callable<[], string>("get_log");
const exportDiagnostics = callable<[], string>("export_diagnostics");
const reportAction = callable<[AppId, string, string], State>("report_action");

const CAPS = [0, 20, 24, 30, 36, 40, 45, 48, 60];
const REFRESHES = [40, 45, 50, 60, 72, 80, 90];
const POLL_MS = 1500;
const CHECK_MS = 60 * 60 * 1000;
const FIRST_CHECK_MS = 30 * 1000;

// Reasons for which the game will not get generated frames, whatever the user waits.
const REASONS: Record<string, Parameters<typeof t>[0]> = {
  bits32: "whyBits32",
  opengl: "whyOpengl",
  no_vulkan: "whyNoVulkan",
  not_loaded: "whyNotLoaded",
  no_picture: "whyNoPicture",
};

interface Game {
  id: AppId;
  name: string;
}

function runningGame(): Game {
  const app = Router.MainRunningApp;
  return app ? { id: String(app.appid), name: app.display_name } : { id: null, name: "" };
}

const pressureHints = {
  gpu: "deckBusyGpu",
  display: "deckBusyDisplay",
  image: "deckBusyImage",
  queue: "deckBusyQueue",
  "": "deckBusy",
} as const;

function describe(state: State, game: Game, unlinked: boolean): { label: string; detail?: string } {
  const { status, settings } = state;
  if (state.error) return { label: t("problem"), detail: state.error };
  if (!state.installed) return { label: t("problem"), detail: t("notInstalled") };
  if (!game.id) return { label: t("noGame") };
  const watts = state.watts ? t("watts", { watts: state.watts.toFixed(1) }) : "";
  if (status?.fresh) {
    if (status.state === "unsupported") return { label: t("unsupported"), detail: status.reason };
    const skipped = status.skipped === 1 ? t("skipOne") : t("skipCount", { count: status.skipped });
    if (status.target_fps && status.deck_mode) {
      const real = Math.round(status.real_fps);
      const target = Math.round(status.target_fps);
      if (status.state === "native") {
        const hint = status.deck_mode === "busy" ? pressureHints[status.deck_pressure ?? ""] ?? "deckBusy"
          : status.deck_mode === "slow" ? "deckSlow"
          : status.deck_mode === "warming" ? "deckWarming" : "deckNative";
        return { label: t("realOnly", { real }), detail: t(hint, { target }) + watts };
      }
      if (status.state === "active") {
        const ms = status.submit_p95_ms;
        const delay = ms ? t("deckSubmit", {
          ms: ms.toLocaleString(undefined, { maximumFractionDigits: ms < 0.1 ? 2 : ms < 10 ? 1 : 0 }),
        }) : "";
        const mode = status.deck_mode === "predict" ? "deckPredicting" : "deckStatus";
        const quality = status.reduced_flow ? t("deckReducedFlow") : "";
        return {
          label: t("active", { real, shown: Math.round(status.shown_fps) }),
          detail: t(mode, { target, skipped }) + quality + delay + watts,
        };
      }
    }
    if (status.state === "native") {
      return { label: t("native", { real: Math.round(status.real_fps) }), detail: t("nativeDetail") + watts };
    }
    if (status.state === "passthrough") return { label: t("paused", { real: Math.round(status.real_fps) }) + watts };
    const mode = status.auto ? `${t("autoMode", { cap: Math.round(status.fps_cap), multiplier: status.multiplier })} · ` : "";
    return {
      label: t("active", { real: Math.round(status.real_fps), shown: Math.round(status.shown_fps) }),
      detail: mode + t("activeDetail", {
        width: status.width,
        height: status.height,
        gpu: Math.round(status.gpu_ms),
        latency: Math.round(status.latency_ms),
        skipped,
      }) + watts,
    };
  }
  if (!settings.enabled) return { label: t("off") };
  if (unlinked) return { label: t("unlinked"), detail: t("unlinkedDetail") };
  const reason = REASONS[state.why];
  if (reason) return { label: t("noFrames"), detail: t(reason) };
  if (state.why) return { label: t(state.why === "waiting" ? "waiting" : "restart") };
  return { label: t(status ? "waiting" : "restart") };
}

function capDescription(settings: GameSettings, refresh: number): string | undefined {
  if (settings.fps_cap) {
    const fps = settings.fps_cap * settings.multiplier;
    return refresh && fps > refresh * 1.02
      ? t("capTooHigh", { fps, hz: Math.round(refresh) })
      : t("capHint", { fps });
  }
  if (!refresh) return undefined;
  return t("capAdvice", { base: Math.floor(Math.round(refresh) / settings.multiplier), hz: Math.round(refresh) });
}

async function saveDiagnostics() {
  try {
    toaster.toast({ title: "ZeroFG", body: t("exported", { file: await exportDiagnostics() }) });
  } catch (error) {
    toaster.toast({ title: "ZeroFG", body: String(error) });
  }
}

function LogModal({ text, closeModal }: { text: string; closeModal?: () => void }) {
  return (
    <ModalRoot closeModal={closeModal} onCancel={closeModal}>
      <pre style={{ whiteSpace: "pre-wrap", overflowWrap: "anywhere", fontSize: "12px", userSelect: "text" }}>
        {text || t("logEmpty")}
      </pre>
    </ModalRoot>
  );
}

async function copyLaunchOption(wrapper: string, page: Document) {
  const text = `${wrapper} %command%`;
  if (await copyText(text, page)) toaster.toast({ title: "ZeroFG", body: t("copied") });
  else showModal(<LogModal text={`${t("copyFailed")}\n\n${text}`} />);
}

function Content() {
  const [game, setGame] = useState<Game>(runningGame);
  const [state, setState] = useState<State | null>(null);
  const [options, setOptions] = useState<string | null>(null);
  const [looks, setLooks] = useState(checking);
  const [resizing, setResizing] = useState(false);
  const [reportBusy, setReportBusy] = useState(false);
  const [forgetting, setForgetting] = useState(false);
  const [request, setRequest] = useState<"check" | "install" | null>(null);
  // Where the panel really is: the document of this code is not the one on the screen.
  const anchor = useRef<HTMLDivElement>(null);
  const copy = (wrapper: string) => copyLaunchOption(wrapper, anchor.current?.ownerDocument ?? document);
  // Answers to polls sent before a change would show the old value for a moment.
  const generation = useRef(0);

  const refresh = useCallback(async () => {
    const now = runningGame();
    const asked = generation.current;
    try {
      const next = await getState(now.id);
      if (asked !== generation.current) return;
      setGame((before) => (before.id === now.id ? before : now));
      setState(next);
    } catch (error) {
      console.error("ZeroFG: get_state", error);
    }
  }, []);

  useEffect(() => {
    void refresh();
    const timer = setInterval(() => void refresh(), POLL_MS);
    return () => {
      ++generation.current;
      clearInterval(timer);
    };
  }, [refresh]);

  // Only where the system does not start the wrapper by itself.
  const manual = state?.automatic === false;
  useEffect(() => {
    setOptions(null);
    if (!manual || !game.id) return undefined;
    return watchLaunchOptions(game.id, setOptions);
  }, [manual, game.id]);

  if (!state) return null;

  const run = async (call: Promise<State>) => {
    const mine = ++generation.current;
    try {
      const next = await call;
      if (mine === generation.current) setState(next);
    } catch (error) {
      toaster.toast({ title: "ZeroFG", body: String(error) });
      void refresh();
    }
  };
  const change = <K extends keyof GameSettings>(key: K, value: GameSettings[K]) => {
    setState({ ...state, settings: { ...state.settings, [key]: value } });
    void run(setSetting(game.id, key, value));
  };

  const link = async (on: boolean) => {
    if (!game.id || options === null) return;
    const clean = state.launch_options_plugin ? options : dropDlo(options);
    const next = on ? addWrapper(clean, state.launch_wrapper) : removeWrapper(clean);
    if (next === null) {
      await copy(state.launch_wrapper);
      return;
    }
    try {
      await writeLaunchOptions(game.id, next);
      setOptions(next);
      toaster.toast({ title: "ZeroFG", body: on ? t("linked") : `${t("unlinkedDone")}.${hasDlo(next) ? t("dloStays") : ""}` });
    } catch (error) {
      toaster.toast({ title: "ZeroFG", body: String(error) });
    }
  };

  const { settings } = state;
  const reports = state.reports;
  const reporting = async (action: string) => {
    if (!reports || reportBusy || game.id !== runningGame().id) return;
    setReportBusy(true);
    setForgetting(false);
    try {
      await run(reportAction(game.id, action, action === "confirm" ? reports.code : ""));
    } finally {
      setReportBusy(false);
    }
  };
  const undoResolution = !!game.id && !!savedResolution(game.id);
  const sourceSize = settings.enabled && settings.auto_upscale && !settings.hdr && state.status?.fresh &&
    state.status.width > 0 && state.status.height > 0 ? `${state.status.width}×${state.status.height} · ` : "";
  const canResize = game.id && settings.enabled && settings.deck_60 && settings.auto_upscale &&
    !settings.hdr && state.upscale === "upscaleNative" && state.status?.fresh &&
    state.status.width === 1280 && state.status.height === 800;
  const changeResolution = async () => {
    if (resizing || !game.id || (!canResize && !undoResolution)) return;
    setResizing(true);
    try {
      const result = await requestResolution(game.id, undoResolution, () => runningGame().id === game.id);
      const messages = {
        saved: "sizeSaved", restored: "sizeRestored", manual: "sizeManual", failed: "sizeFailed",
      } as const;
      toaster.toast({ title: "ZeroFG", body: t(messages[result]) });
    } finally {
      setResizing(false);
    }
  };
  const update = looks ? available(state.version) : null;
  const requestUpdate = async (action: "check" | "install") => {
    const playing = () => runningGame().id !== null;
    if (request || playing()) return;
    setRequest(action);
    try {
      if (action === "install") {
        if (update) await install(update, state.version, playing);
      } else {
        const release = await check(state.version, Date.now(), true);
        if (checking() && !playing())
          toaster.toast({ title: "ZeroFG", body: release ? t("updateNew", { version: release.version }) : t("upToDate") });
      }
    } catch {
      toaster.toast({ title: "ZeroFG", body: t(action === "install" ? "updateFailed" : "checkFailed") });
    } finally {
      setRequest(null);
    }
  };
  const known = manual && game.id !== null && options !== null;
  const linked = known && hasWrapper(options);
  const status = describe(state, game, known && !linked);
  // The layer measures the display while a game runs: that is better than what the system says.
  const measured = state.status?.fresh && state.status.measured ? state.status.refresh_hz : 0;
  const found = measured || state.refresh_hz;
  const refreshHz = settings.refresh_hz || found;
  const rates = REFRESHES.includes(settings.refresh_hz) || !settings.refresh_hz
    ? REFRESHES : [...REFRESHES, settings.refresh_hz].sort((a, b) => a - b);
  const deckHint = refreshHz && refreshHz < 59.5 ? t("deckLowHz", { hz: Math.round(refreshHz) })
    : refreshHz > 60.5 ? t("deckHighHz") : t("deckHint");
  const automatic = found
    ? `${t(measured ? "refreshMeasured" : "refreshAuto")} (${Math.round(found)} Hz)`
    : t("refreshUnknown");

  return (
    <>
      <div ref={anchor} hidden />
      <PanelSection title={game.id ? game.name : t("allGames")}>
        <PanelSectionRow>
          <Field label={status.label} description={status.detail} focusable highlightOnFocus />
        </PanelSectionRow>
        {update && (
          <PanelSectionRow>
            <ButtonItem
              layout="below"
              disabled={game.id !== null || request !== null}
              description={t(game.id ? "updateLater" : "updateHint", { version: state.version })}
              onClick={() => void requestUpdate("install")}
            >
              {request === "install" ? t("openingUpdate") : t("update", { version: update.version })}
            </ButtonItem>
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <ToggleField
            label={t("generate")}
            description={t("generateHint")}
            checked={settings.enabled}
            onChange={(value) => change("enabled", value)}
          />
        </PanelSectionRow>
        {known && !linked && (
          <PanelSectionRow>
            <ButtonItem layout="below" description={t("linkHint")} onClick={() => void link(true)}>
              {t("link")}
            </ButtonItem>
          </PanelSectionRow>
        )}
        {manual && !game.id && (
          <PanelSectionRow>
            <ButtonItem
              layout="below"
              description={t("manualHint")}
              onClick={() => showModal(<GamesModal wrapper={state.launch_wrapper} keepDlo={state.launch_options_plugin} />)}
            >
              {t("manual")}
            </ButtonItem>
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <ToggleField
            label={t("deck60")}
            description={deckHint}
            checked={settings.deck_60}
            disabled={!settings.enabled}
            onChange={(value) => change("deck_60", value)}
          />
        </PanelSectionRow>
        {settings.deck_60 && (
          <PanelSectionRow>
            <ToggleField
              label={t("predict30")}
              description={t("predict30Hint")}
              checked={settings.predict_30}
              disabled={!settings.enabled}
              onChange={(value) => change("predict_30", value)}
            />
          </PanelSectionRow>
        )}
        {settings.deck_60 && (
          <PanelSectionRow>
            <ToggleField
              label={t("autoUpscale")}
              description={sourceSize + t(settings.hdr ? "upscaleHDR" :
                (settings.enabled && settings.auto_upscale && state.upscale) || "upscaleHint")}
              checked={!!settings.auto_upscale}
              disabled={!settings.enabled || settings.hdr}
              onChange={(value) => change("auto_upscale", value)}
            />
          </PanelSectionRow>
        )}
        {(canResize || undoResolution) && (
          <PanelSectionRow>
            <ButtonItem layout="below" disabled={resizing} onClick={() => void changeResolution()}
              description={t(!undoResolution ? "sizeHint" :
                state.upscale === "upscaleNative" ? "sizeRetry" : "sizeUndoHint")}>
              {t(resizing ? "sizeSaving" : undoResolution ? "sizeUndo" : "sizeApply")}
            </ButtonItem>
          </PanelSectionRow>
        )}
        {!settings.deck_60 && (
          <PanelSectionRow>
            <ToggleField
              label={t("auto")}
              description={t("autoHint")}
              checked={settings.auto}
              disabled={!settings.enabled}
              onChange={(value) => change("auto", value)}
            />
          </PanelSectionRow>
        )}
        {!settings.deck_60 && settings.auto && (
          <PanelSectionRow>
            <ToggleField
              label={t("saver")}
              description={t("saverHint")}
              checked={settings.saver}
              disabled={!settings.enabled}
              onChange={(value) => change("saver", value)}
            />
          </PanelSectionRow>
        )}
        {!settings.deck_60 && !settings.auto && (
          <PanelSectionRow>
            <SliderField
              label={t("multiplier")}
              value={settings.multiplier}
              min={2}
              max={4}
              step={1}
              notchCount={3}
              notchTicksVisible
              notchLabels={[2, 3, 4].map((value, index) => ({ notchIndex: index, label: `${value}×`, value }))}
              disabled={!settings.enabled}
              onChange={(value) => change("multiplier", value)}
            />
          </PanelSectionRow>
        )}
        {!settings.deck_60 && !settings.auto && (
          <PanelSectionRow>
            <DropdownItem
              label={t("cap")}
              description={capDescription(settings, refreshHz)}
              rgOptions={CAPS.map((value) => ({ data: value, label: value ? `${value} fps` : t("capNone") }))}
              selectedOption={settings.fps_cap}
              disabled={!settings.enabled}
              onChange={(option) => change("fps_cap", option.data)}
            />
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <DropdownItem
            label={t("overlay")}
            description={t(settings.overlay === 2 ? (settings.deck_60 ? "deckOverlay" : "overlayDetailHint") : "overlayHint")}
            rgOptions={[
              { data: 0, label: t("overlayOff") },
              { data: 1, label: t("overlayFps") },
              { data: 2, label: t("overlayDetails") },
            ]}
            selectedOption={settings.overlay}
            disabled={!settings.enabled}
            onChange={(option) => change("overlay", option.data)}
          />
        </PanelSectionRow>
        {game.id && (
          <PanelSectionRow>
            <ToggleField
              label={t("ownProfile")}
              checked={state.own_profile}
              onChange={(own) => void run(setProfile(game.id as string, game.name, own))}
            />
          </PanelSectionRow>
        )}
      </PanelSection>
      <PanelSection title={t("advanced")}>
        {settings.deck_60 && (
          <PanelSectionRow>
            <ToggleField
              label={t("dxvkQueue")}
              description={t("dxvkQueueHint")}
              checked={settings.dxvk_low_latency}
              onChange={(value) => change("dxvk_low_latency", value)}
            />
          </PanelSectionRow>
        )}
        {settings.deck_60 && (
          <PanelSectionRow>
            <ToggleField
              label={t("vkd3dQueue")}
              description={t("vkd3dQueueHint")}
              checked={settings.vkd3d_low_latency}
              onChange={(value) => change("vkd3d_low_latency", value)}
            />
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <DropdownItem
            label={t("refresh")}
            description={t("refreshHint")}
            rgOptions={[
              { data: 0, label: automatic },
              ...rates.map((value) => ({ data: value, label: `${value} Hz` })),
            ]}
            selectedOption={settings.refresh_hz}
            onChange={(option) => change("refresh_hz", option.data)}
          />
        </PanelSectionRow>
        <PanelSectionRow>
          <ToggleField
            label={t("wsi")}
            description={t("wsiHint")}
            checked={settings.gamescope_wsi}
            onChange={(value) => change("gamescope_wsi", value)}
          />
        </PanelSectionRow>
        <PanelSectionRow>
          <ToggleField
            label={t("hdr")}
            description={t("hdrHint")}
            checked={settings.hdr}
            onChange={(value) => change("hdr", value)}
          />
        </PanelSectionRow>
        <PanelSectionRow>
          <ToggleField
            label={t("compat")}
            description={t("compatHint")}
            checked={settings.compat}
            onChange={(value) => change("compat", value)}
          />
        </PanelSectionRow>
        {manual && game.id && (
          <PanelSectionRow>
            <ButtonItem layout="below" onClick={() => showModal(<GamesModal wrapper={state.launch_wrapper} keepDlo={state.launch_options_plugin} />)}>
              {t("manual")}
            </ButtonItem>
          </PanelSectionRow>
        )}
        {linked && (
          <PanelSectionRow>
            <ButtonItem layout="below" onClick={() => void link(false)}>
              {t("unlink")}
            </ButtonItem>
          </PanelSectionRow>
        )}
        {manual && (
          <PanelSectionRow>
            <ButtonItem
              layout="below"
              description={t("launchOptionHint")}
              onClick={() => void copy(state.launch_wrapper)}
            >
              {t("launchOption")}
            </ButtonItem>
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <ButtonItem
            layout="below"
            onClick={() => void getLog().then((text) => showModal(<LogModal text={text} />))}
          >
            {t("log")}
          </ButtonItem>
        </PanelSectionRow>
        <PanelSectionRow>
          <ButtonItem layout="below" description={t("exportHint")} onClick={() => void saveDiagnostics()}>
            {t("export")}
          </ButtonItem>
        </PanelSectionRow>
        {reports && !reports.paired && (
          <>
            {reports.pairing && reports.code && (
              <PanelSectionRow>
                <ButtonItem layout="below" disabled={reportBusy} description={t("pairCompare", { code: reports.code })}
                  onClick={() => void reporting("confirm")}>
                  {t("pairConfirm")}
                </ButtonItem>
              </PanelSectionRow>
            )}
            <PanelSectionRow>
              <ButtonItem layout="below" disabled={reportBusy}
                description={!reports.pairing ? t("pairHint") : reports.code ? undefined :
                  reports.ip ? t("pairIP", { ip: reports.ip }) : t("pairNetwork")}
                onClick={() => void reporting(reports.pairing ? "cancel" : "pair")}>
                {t(reports.pairing ? "pairCancel" : "pairPC")}
              </ButtonItem>
            </PanelSectionRow>
          </>
        )}
        {reports?.paired && (
          <>
            {game.id && (
              <PanelSectionRow>
                <ToggleField label={t("localReports")} disabled={reportBusy} checked={reports.enabled}
                  description={t(reports.enabled ? "reportsRunning" : "reportsOptIn", { samples: reports.samples })}
                  onChange={(value) => void reporting(value ? "enable" : "disable")} />
              </PanelSectionRow>
            )}
            <PanelSectionRow>
              <Field focusable highlightOnFocus label={t("pairedPC")}
                description={[
                  !game.id && t("reportsStart"),
                  t("reportsStatus", { queued: reports.queued, sent: reports.sent }),
                  reports.dropped > 0 && t("reportsDropped", { count: reports.dropped }),
                  reports.problem === "lan" && t("pairNetwork"),
                  reports.problem === "storage" && t("reportsStorage"),
                ].filter(Boolean).join(" ")} />
            </PanelSectionRow>
            <PanelSectionRow>
              <ButtonItem layout="below" disabled={reportBusy} description={forgetting ? t("forgetHint") : undefined}
                onClick={() => forgetting ? void reporting("forget") : setForgetting(true)}>
                {t(forgetting ? "forgetConfirm" : "forgetPC")}
              </ButtonItem>
            </PanelSectionRow>
            {forgetting && (
              <PanelSectionRow>
                <ButtonItem layout="below" disabled={reportBusy} onClick={() => setForgetting(false)}>
                  {t("pairKeep")}
                </ButtonItem>
              </PanelSectionRow>
            )}
          </>
        )}
        {deckBuild(state.version) && (
          <PanelSectionRow>
            <ToggleField
              label={t("updateCheck")}
              description={t("updateCheckHint")}
              checked={looks}
              onChange={(value) => {
                setChecking(value);
                setLooks(value);
                if (value) void lookForUpdate();
              }}
            />
          </PanelSectionRow>
        )}
        {deckBuild(state.version) && looks && !update && !game.id && (
          <PanelSectionRow>
            <ButtonItem layout="below" disabled={request !== null} onClick={() => void requestUpdate("check")}>
              {request === "check" ? t("checkingNow") : t("checkNow")}
            </ButtonItem>
          </PanelSectionRow>
        )}
        <PanelSectionRow>
          <ButtonItem layout="below" description={`v${state.version}`} onClick={() => void run(reinstall(game.id))}>
            {t("reinstall")}
          </ButtonItem>
        </PanelSectionRow>
      </PanelSection>
    </>
  );
}

async function lookForUpdate() {
  try {
    if (!checking() || runningGame().id !== null) return;
    const release = await check((await getState(null)).version);
    if (release && runningGame().id === null)
      toaster.toast({ title: "ZeroFG", body: t("updateNew", { version: release.version }) });
  } catch (error) {
    console.warn("ZeroFG: no answer about new versions", error);
  }
}

export default definePlugin(() => {
  const first = setTimeout(() => void lookForUpdate(), FIRST_CHECK_MS);
  const timer = setInterval(() => void lookForUpdate(), CHECK_MS);
  return {
    name: "Decky-ZeroFG-VK",
    titleView: <div className={staticClasses.Title}>ZeroFG · Deck</div>,
    content: <Content />,
    icon: <FaForward />,
    onDismount() {
      clearTimeout(first);
      clearInterval(timer);
    },
  };
});
