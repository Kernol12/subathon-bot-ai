// SPDX-License-Identifier: GPL-3.0-or-later
// Test helpers: a scripted fake of the server's read route and a poller on fake timers.
// The credential is a readable synthetic literal, never a secret-shaped string.
import { vi } from 'vitest';
import { startPolling, type Fetcher, type Poller } from '../../src/poll';

export const credential = 'overlay-test-credential';
export const fragment = `#credential=${credential}`;

// One scripted answer per request: a status with a body, a network error, no answer
// until the request is aborted, or a 302 redirect elsewhere.
export type Answer = { status: number; body: string } | 'network-error' | 'hang' | 'redirect';
export const ok = (body: string): Answer => ({ status: 200, body });

export interface Call {
  path: string;
  init: RequestInit;
}

export function fakeServer(answer: (request: number) => Answer) {
  const calls: Call[] = [];
  const fetch: Fetcher = (path, init) => {
    calls.push({ path, init });
    const a = answer(calls.length);
    if (a === 'network-error') return Promise.reject(new TypeError('network error'));
    // A redirect as Fetch reports it for the request's redirect mode: `error` rejects
    // like a network error, `manual` resolves to an opaque-redirect response with
    // status 0. Following it would send the credential elsewhere; the fake refuses that.
    if (a === 'redirect') {
      if (init.redirect === 'error') return Promise.reject(new TypeError('redirect'));
      if (init.redirect === 'manual')
        return Promise.resolve({ status: 0, text: () => Promise.resolve('') });
      return Promise.reject(new Error('the poll followed a redirect'));
    }
    if (a === 'hang')
      return new Promise((_, reject) =>
        init.signal?.addEventListener('abort', () => reject(new DOMException('aborted'))),
      );
    return Promise.resolve({ status: a.status, text: () => Promise.resolve(a.body) });
  };
  return { calls, fetch };
}

// Starts a poller at fake time 0; `now` is the fake monotonic clock in milliseconds.
export async function poll<T>(
  path: string,
  parse: (body: string) => T | null,
  anchorKey: (value: T) => string | null,
  fetch: Fetcher,
  hash = fragment,
): Promise<Poller<T> | null> {
  vi.useFakeTimers();
  vi.setSystemTime(0);
  const poller = startPolling(hash, { path, parse, anchorKey, fetch, now: () => Date.now() });
  await vi.advanceTimersByTimeAsync(0);
  return poller;
}
