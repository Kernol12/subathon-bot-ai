// SPDX-License-Identifier: GPL-3.0-or-later
// Rows C01-C07 (#451 scope report §4, 451.1): the 1 s poll, its request, failed and stale
// polls (Q4), and the fragment input (Q1, Q6). Run on the timer page's read; both pages
// share this poll.
import { afterEach, describe, expect, test, vi } from 'vitest';
import { PROGRESS_READ_PATH, TIMER_READ_PATH } from '../../src/constants';
import { readCredential } from '../../src/poll';
import { parseProgress, parseTimer } from '../../src/wire';
import { credential, fakeServer, fragment, ok, poll, type Answer } from './fake-server';

afterEach(() => vi.useRealTimers());

const L02 =
  '{"lifecycle":"active","phase":"main","main_ms":"3600000","grace_ms":"120000","awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":"1000"}';
const unavailable503 = { status: 503, body: '{"code":"unavailable","correlation_id":null}' };

// Polls the timer read with the scripted answers (request n gets answers[n - 1]).
async function timerPoll(answers: Answer[], hash = fragment) {
  const server = fakeServer((n) => answers[n - 1] ?? 'hang');
  const poller = await poll(TIMER_READ_PATH, parseTimer, (s) => s.observedUtcMs, server.fetch, hash);
  return { server, poller };
}

// The poll state kind after each 1 s step, starting with the state at time 0.
async function kinds(answers: Answer[]) {
  const { poller } = await timerPoll(answers);
  const seen = [poller?.state.kind];
  for (let i = 1; i < answers.length; ++i) {
    await vi.advanceTimersByTimeAsync(1000);
    seen.push(poller?.state.kind);
  }
  return seen;
}

describe('poll', () => {
  test('C01 first GET at once, then exactly one per 1000 ms', async () => {
    const { server } = await timerPoll(Array<Answer>(10).fill(ok(L02)));
    expect(server.calls.length).toBe(1);
    await vi.advanceTimersByTimeAsync(999);
    expect(server.calls.length).toBe(1);
    await vi.advanceTimersByTimeAsync(1);
    expect(server.calls.length).toBe(2);
    await vi.advanceTimersByTimeAsync(3000);
    expect(server.calls.length).toBe(5);
  });

  test('C01 an unanswered request aborts after 1000 ms, before the next one starts', async () => {
    const { server } = await timerPoll(['hang', 'hang']);
    await vi.advanceTimersByTimeAsync(999);
    expect(server.calls.map((c) => c.init.signal?.aborted)).toStrictEqual([false]);
    await vi.advanceTimersByTimeAsync(1);
    expect(server.calls.map((c) => c.init.signal?.aborted)).toStrictEqual([true, false]);
  });

  test.each([
    [TIMER_READ_PATH, '/api/v1/overlay/timer'],
    [PROGRESS_READ_PATH, '/api/v1/overlay/progress-label'],
  ])('C02 GET %s: no body, no query, the credential only in the provisional header', async (path, expected) => {
    const server = fakeServer(() => 'hang');
    await poll(path, parseProgress, () => null, server.fetch);
    expect(server.calls).toStrictEqual([
      {
        path: expected,
        init: {
          method: 'GET',
          headers: { Authorization: `Bearer ${credential}` },
          cache: 'no-store',
          credentials: 'omit',
          redirect: 'manual',
          referrerPolicy: 'no-referrer',
          signal: expect.any(AbortSignal),
        },
      },
    ]);
  });

  test.each([
    ['503/unavailable', unavailable503],
    ['403', { status: 403, body: '{"code":"not_authorized","correlation_id":null}' }],
    ['redirect', 'redirect' as const],
  ])('C03 a %s answer is unavailable at once and hides the last values', async (_name, answer) => {
    expect(await kinds([ok(L02), answer, ok(L02)])).toStrictEqual(['shown', 'unavailable', 'shown']);
  });

  test('C04 one network error or timeout within 3000 ms keeps the values animating', async () => {
    expect(await kinds([ok(L02), 'network-error', ok(L02)])).toStrictEqual(['shown', 'shown', 'shown']);
    expect(await kinds([ok(L02), 'hang', ok(L02)])).toStrictEqual(['shown', 'shown', 'shown']);
  });

  test('C05 network errors for more than 3000 ms since the last 200 are unavailable; the next 200 restores', async () => {
    const errors = Array<Answer>(4).fill('network-error');
    expect(await kinds([ok(L02), ...errors, ok(L02)])).toStrictEqual([
      'shown', 'shown', 'shown', 'shown', 'unavailable', 'shown',
    ]);
  });

  // Q4: the display stays for 3000 ms after the last 200 while every later poll fails in
  // transport, so it is shown up to 3000 ms and unavailable from 3001 ms, between polls
  // too, until the 200 at 5000 ms. A hung request fails when the next tick aborts it.
  test.each(['network-error', 'hang'] as const)('C05 %s: the grace ends at 3000 ms after the last 200, between polls', async (failure) => {
    const { poller } = await timerPoll([ok(L02), ...Array<Answer>(4).fill(failure), ok(L02)]);
    const seen = [];
    for (const t of [1, 1500, 2999, 3000, 3001, 3500, 3999, 4001, 4999, 5000]) {
      await vi.advanceTimersByTimeAsync(t - Date.now());
      seen.push(poller?.state.kind);
    }
    expect(seen).toStrictEqual([
      'shown', 'shown', 'shown', 'shown', 'unavailable', 'unavailable', 'unavailable', 'unavailable', 'unavailable', 'shown',
    ]);
  });

  test.each(['', '#', '#credential', '#credential='])('C06 fragment "%s" is unavailable and sends nothing', async (hash) => {
    const { server, poller } = await timerPoll([ok(L02)], hash);
    await vi.advanceTimersByTimeAsync(5000);
    expect([poller, server.calls.length]).toStrictEqual([null, 0]);
  });

  test('C06 the fragment credential is read whole', () => {
    expect(readCredential(fragment)).toBe(credential);
  });

  test.each([
    '#scene=main',
    '#layout=bar',
    '#resize=fit',
    `${fragment}&scene=main`,
    `${fragment}&${fragment.slice(1)}`,
  ])('C07 fragment "%s" (a cut part or extra key) is unavailable and sends nothing', async (hash) => {
    const { server, poller } = await timerPoll([ok(L02)], hash);
    await vi.advanceTimersByTimeAsync(5000);
    expect([poller, server.calls.length]).toStrictEqual([null, 0]);
  });
});
