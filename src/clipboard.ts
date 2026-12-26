// SPDX-License-Identifier: Apache-2.0

/**
 * Puts text on the clipboard. `page` is the document the user is looking at: the plugin's own code runs in a window of Steam's
 * that is never shown, and Chromium refuses the clipboard to a window without focus.
 */
export async function copyText(text: string, page: Document): Promise<boolean> {
  try {
    const clipboard = page.defaultView?.navigator.clipboard;
    if (clipboard) {
      await clipboard.writeText(text);
      return true;
    }
  } catch {
    // Not allowed here either: the old way, with a text field nobody sees.
  }
  const focused = page.activeElement as HTMLElement | null;
  const field = page.createElement("textarea");
  field.value = text;
  field.readOnly = true; // no keyboard on the screen
  Object.assign(field.style, { position: "fixed", top: "0", left: "0", opacity: "0", pointerEvents: "none" });
  page.body.appendChild(field);
  try {
    field.focus({ preventScroll: true });
    field.select();
    return page.execCommand("copy");
  } catch {
    return false;
  } finally {
    field.remove();
    focused?.focus?.({ preventScroll: true });
  }
}
