// SPDX-License-Identifier: GPL-3.0-or-later
// The once-a-second read of one authoritative state, shared by both pages.
//
// - The first GET goes out at once, then one per POLL_INTERVAL_MS. A request still open
//   at the next tick is aborted first, so at most one is ever outstanding.
// - A 200 with a valid body shows its value. A 403, a 503, any other status or a body
//   that does not parse shows `unavailable` at once (451.1 Q4). A redirect is never
//   followed (the credential stays on the intended request): redirect mode `manual`
//   yields an opaque-redirect response with status 0, so it too is `unavailable` at once.
// - A transport failure (network error, abort) keeps the last value until
//   STALE_AFTER_MS after the last 200 and no longer (451.1 Q4): `state` checks the
//   deadline on every read, so it holds between polls too, not only at the next failure.
// - The animation anchor of a value is the monotonic time at which its observation key
//   (the timer's `observed_utc_ms`) was first received (451.1 Q3), so repeated polls of
//   one observation never make the display jump backwards.
import {
  CREDENTIAL_FRAGMENT_KEY,
  CREDENTIAL_HEADER,
  CREDENTIAL_SCHEME,
} from './constants';

export const POLL_INTERVAL_MS = 1000;
export const STALE_AFTER_MS = 3000;

export type Fetcher = (
  path: string,
  init: RequestInit,
) => Promise<{ status: number; text(): Promise<string> }>;

export type PollState<T> =
  | { kind: 'pending' }
  | { kind: 'unavailable' }
  | { kind: 'shown'; value: T; anchorMs: number };

export interface PollOptions<T> {
  path: string;
  parse(body: string): T | null;
  anchorKey(value: T): string | null;
  fetch: Fetcher;
  now(): number; // monotonic milliseconds
  onChange?: () => void; // called after every answer or failure
}

// The credential from a page URL fragment `#credential=<value>` (451.1 Q1, #284 D11).
// Null, so that the page shows `unavailable` and sends nothing, when the fragment is
// absent or empty, carries any other key (cut parts refuse visibly, 451.1 Q6), or the
// value is not printable ASCII that a header can carry.
export function readCredential(hash: string): string | null {
  const text = hash.startsWith('#') ? hash.slice(1) : hash;
  if (text.includes('&')) return null;
  const separator = text.indexOf('=');
  if (separator < 0 || text.slice(0, separator) !== CREDENTIAL_FRAGMENT_KEY) return null;
  let value: string;
  try {
    value = decodeURIComponent(text.slice(separator + 1));
  } catch {
    return null;
  }
  return /^[\x21-\x7e]+$/.test(value) ? value : null;
}

export class Poller<T> {
  #state: PollState<T> = { kind: 'pending' };
  #lastOkMs: number | null = null;
  #anchor: { key: string | null; ms: number } | null = null;
  #inflight: AbortController | null = null;
  #interval: ReturnType<typeof setInterval> | undefined;

  constructor(
    private readonly options: PollOptions<T>,
    private readonly credential: string,
  ) {}

  get state(): PollState<T> {
    // Only transport failures can follow a shown 200 without replacing it, so a shown
    // value older than STALE_AFTER_MS is past its grace.
    if (this.#state.kind === 'shown' && this.#stale()) this.#state = { kind: 'unavailable' };
    return this.#state;
  }

  #stale(): boolean {
    return this.#lastOkMs === null || this.options.now() - this.#lastOkMs > STALE_AFTER_MS;
  }

  start(): void {
    this.#tick();
    this.#interval = setInterval(() => this.#tick(), POLL_INTERVAL_MS);
  }

  stop(): void {
    clearInterval(this.#interval);
    this.#inflight?.abort();
  }

  #tick(): void {
    this.#inflight?.abort();
    const controller = new AbortController();
    this.#inflight = controller;
    void this.#request(controller);
  }

  async #request(controller: AbortController): Promise<void> {
    let status: number;
    let body = '';
    try {
      const response = await this.options.fetch(this.options.path, {
        method: 'GET',
        headers: { [CREDENTIAL_HEADER]: `${CREDENTIAL_SCHEME} ${this.credential}` },
        cache: 'no-store',
        credentials: 'omit',
        redirect: 'manual',
        referrerPolicy: 'no-referrer',
        signal: controller.signal,
      });
      status = response.status;
      if (status === 200) body = await response.text();
      if (controller.signal.aborted) throw new Error('aborted');
    } catch {
      this.#transportFailure();
      return;
    } finally {
      if (this.#inflight === controller) this.#inflight = null;
    }
    this.#answer(status, body);
  }

  #transportFailure(): void {
    if (this.#stale()) this.#state = { kind: 'unavailable' };
    this.options.onChange?.();
  }

  #answer(status: number, body: string): void {
    const value = status === 200 ? this.options.parse(body) : null;
    if (value === null) {
      this.#state = { kind: 'unavailable' };
      this.options.onChange?.();
      return;
    }
    const now = this.options.now();
    const key = this.options.anchorKey(value);
    if (this.#anchor === null || this.#anchor.key !== key) this.#anchor = { key, ms: now };
    this.#lastOkMs = now;
    this.#state = { kind: 'shown', value, anchorMs: this.#anchor.ms };
    this.options.onChange?.();
  }
}

// Starts polling for a page whose URL fragment is `hash`; null (and no request ever)
// when the fragment yields no credential.
export function startPolling<T>(hash: string, options: PollOptions<T>): Poller<T> | null {
  const credential = readCredential(hash);
  if (credential === null) return null;
  const poller = new Poller(options, credential);
  poller.start();
  return poller;
}
