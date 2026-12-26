// SPDX-License-Identifier: Apache-2.0
import { toaster } from "@decky/api";
import { ConfirmModal, DialogButton, Field, Focusable, ModalRoot, ToggleField, showModal } from "@decky/ui";
import { useEffect, useRef, useState } from "react";

import { addWrapper, dropDlo, hasDlo, hasWrapper, removeWrapper } from "./launchOptions";
import { changeLaunchOptions, forEachFew, installedGames, waitForLaunchOptions, type LibraryGame } from "./library";
import { t } from "./strings";

/** Every installed game, with a switch that puts the wrapper in its launch options. */
export function GamesModal({ wrapper, keepDlo, closeModal }: {
  wrapper: string;
  /** The plugin Decky Launch Options is installed: its launcher is not a leftover. */
  keepDlo: boolean;
  closeModal?: () => void;
}) {
  const [games] = useState<LibraryGame[]>(installedGames);
  // null: Steam did not say. Missing: still asking.
  const [options, setOptions] = useState<Record<string, string | null>>({});
  const [busy, setBusy] = useState(false);
  const open = useRef(true);

  const note = (id: string, value: string | null) => {
    if (open.current) setOptions((before) => ({ ...before, [id]: value }));
  };

  useEffect(() => {
    open.current = true;
    void forEachFew(games, 4, async ({ id }) => {
      if (open.current) note(id, await waitForLaunchOptions(id));
    });
    return () => {
      open.current = false;
    };
  }, [games]);

  /** Connects or disconnects one game. Gives its new options, or null when it did not work. */
  const connect = async (game: LibraryGame, on: boolean): Promise<string | null> => {
    // The options now, not those of when the list opened: they may have been changed since.
    const before = await waitForLaunchOptions(game.id);
    if (before === null) return null;
    const clean = keepDlo ? before : dropDlo(before);
    const next = on ? addWrapper(clean, wrapper) : removeWrapper(clean);
    if (next === null) return null;
    const ok = next === before || (await changeLaunchOptions(game.id, next).catch(() => false));
    note(game.id, ok ? next : await waitForLaunchOptions(game.id));
    return ok ? next : null;
  };

  const run = async (chosen: LibraryGame[], on: boolean) => {
    setBusy(true);
    const failed: string[] = [];
    let stays = false;
    await forEachFew(chosen, 1, async (game) => {
      const now = await connect(game, on);
      if (now === null) failed.push(game.name);
      else if (!on) stays ||= hasDlo(now);
    });
    if (open.current) setBusy(false);
    if (failed.length) toaster.toast({ title: "ZeroFG", body: t("gamesFailed", { names: failed.join(", ") }) });
    else if (chosen.length > 1 || stays) {
      const done = t(on ? "gamesDone" : "gamesUndone", { count: chosen.length });
      toaster.toast({ title: "ZeroFG", body: done + (stays ? `.${t("dloStays")}` : "") });
    }
  };

  const linked = (id: string) => hasWrapper(options[id] ?? "");
  // Shortcuts can be anything: only one by one.
  const left = games.filter((game) => !game.shortcut && typeof options[game.id] === "string" && !linked(game.id));
  const connected = games.filter((game) => linked(game.id));
  const asking = games.some((game) => options[game.id] === undefined);

  // Asked first: which games were connected is not kept anywhere else.
  const disconnectAll = () =>
    showModal(
      <ConfirmModal
        strTitle={t("disconnectAsk", { count: connected.length })}
        strDescription={t("disconnectHint")}
        strOKButtonText={t("disconnect")}
        onOK={() => void run(connected, false)}
      />,
    );

  return (
    <ModalRoot closeModal={closeModal} onCancel={closeModal}>
      <Field label={t("games")} description={t("gamesHint")} bottomSeparator="none" />
      <Focusable style={{ display: "flex", gap: "8px", marginBottom: "8px" }}>
        <DialogButton disabled={busy || asking || !left.length} onClick={() => void run(left, true)}>
          {left.length || asking ? t("connectAll", { count: left.length }) : t("allConnected")}
        </DialogButton>
        <DialogButton disabled={busy || asking || !connected.length} onClick={disconnectAll}>
          {t("disconnectAll", { count: connected.length })}
        </DialogButton>
        <DialogButton onClick={closeModal}>{t("close")}</DialogButton>
      </Focusable>
      {!games.length && <Field label={t("gamesNone")} focusable />}
      {games.map((game) => (
        <ToggleField
          key={game.id}
          label={game.name}
          description={options[game.id] === null ? t("gamesUnknown") : game.shortcut ? t("gamesShortcut") : undefined}
          checked={linked(game.id)}
          disabled={busy || typeof options[game.id] !== "string"}
          onChange={(on) => void run([game], on)}
        />
      ))}
    </ModalRoot>
  );
}
