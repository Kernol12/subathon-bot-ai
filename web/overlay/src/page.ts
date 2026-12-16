// SPDX-License-Identifier: GPL-3.0-or-later
// DOM glue shared by both pages: reads the fragment, starts the poll and redraws on
// every poll answer and every animation frame; a changed fragment stops the poll and
// reloads the page.
// The page element `#overlay` carries
// `data-state`: `pending` before the first answer, `shown`, or `unavailable` (values
// hidden).
import { startPolling, type PollOptions } from './poll';

export type Shown<V> = { kind: 'shown'; view: V } | { kind: 'pending' } | { kind: 'unavailable' };

export interface PageOptions<T, V> {
  path: string;
  parse(body: string): T | null;
  anchorKey(value: T): string | null;
  view(value: T, elapsedMs: number): V;
  render(root: HTMLElement, shown: Shown<V>): void;
}

// Sets an element's text only when it changes, so a steady frame does no DOM work.
export function setText(root: HTMLElement, selector: string, text: string): void {
  const element = root.querySelector(selector);
  if (element !== null && element.textContent !== text) element.textContent = text;
}

export function runPage<T, V>(page: PageOptions<T, V>): void {
  const root = document.getElementById('overlay');
  if (root === null) return;
  const options: PollOptions<T> = {
    path: page.path,
    parse: page.parse,
    anchorKey: page.anchorKey,
    fetch: (path, init) => fetch(path, init),
    now: () => performance.now(),
    onChange: () => draw(),
  };
  const poller = startPolling(location.hash, options);
  // A replaced credential arrives as a new fragment, which a browser may apply without
  // loading the page again (455.1 Q2). Stop the poller first, so that the old page sends
  // no read with the old credential while the reload is pending (R455-1, 455.2), then
  // reload, so that the new fragment is read on the load path like any other.
  addEventListener('hashchange', () => {
    poller?.stop();
    location.reload();
  });
  const draw = () => {
    const state = poller === null ? ({ kind: 'unavailable' } as const) : poller.state;
    const shown: Shown<V> =
      state.kind === 'shown'
        ? { kind: 'shown', view: page.view(state.value, performance.now() - state.anchorMs) }
        : state;
    if (root.dataset['state'] !== shown.kind) root.dataset['state'] = shown.kind;
    page.render(root, shown);
  };
  const frame = () => {
    draw();
    requestAnimationFrame(frame);
  };
  if (poller === null) draw();
  else frame();
}
