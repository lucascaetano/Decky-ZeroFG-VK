// SPDX-License-Identifier: Apache-2.0
import { toaster } from "@decky/api";
import { ConfirmModal, DialogButton, Field, Focusable, ModalRoot, ToggleField, showModal } from "@decky/ui";
import { useEffect, useRef, useState } from "react";

import { addWrapper, hasWrapper, removeWrapper } from "./launchOptions";
import { changeLaunchOptions, forEachFew, installedGames, waitForLaunchOptions, type LibraryGame } from "./library";
import { t } from "./strings";

/** Every installed game, with a switch that puts the wrapper in its launch options. */
export function GamesModal({ wrapper, closeModal }: { wrapper: string; closeModal?: () => void }) {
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

  /** Connects or disconnects one game. Gives whether it worked. */
  const connect = async (game: LibraryGame, on: boolean): Promise<boolean> => {
    // The options now, not those of when the list opened: they may have been changed since.
    const before = await waitForLaunchOptions(game.id);
    const next = before === null ? null : on ? addWrapper(before, wrapper) : removeWrapper(before);
    if (before === null || next === null) return false;
    const ok = next === before || (await changeLaunchOptions(game.id, next).catch(() => false));
    note(game.id, ok ? next : await waitForLaunchOptions(game.id));
    return ok;
  };

  const run = async (chosen: LibraryGame[], on: boolean) => {
    setBusy(true);
    const failed: string[] = [];
    await forEachFew(chosen, 1, async (game) => {
      if (!(await connect(game, on))) failed.push(game.name);
    });
    if (open.current) setBusy(false);
    if (failed.length) toaster.toast({ title: "ZeroFG", body: t("gamesFailed", { names: failed.join(", ") }) });
    else if (chosen.length > 1) toaster.toast({ title: "ZeroFG", body: t(on ? "gamesDone" : "gamesUndone", { count: chosen.length }) });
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
