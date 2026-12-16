// SPDX-License-Identifier: GPL-3.0-or-later
// Rows T01-T10 (#451 scope report §4, 451.1). Bodies follow TimerLifecycleState and its
// examples L01-L05 (http-api-timer-lifecycle-v1 §2, §7); the expected text follows
// H:MM:SS with truncated whole seconds and unwrapped hours (scene-bindings §"Permitted
// text formats") and the labels of spec l.188.
import { afterEach, describe, expect, test, vi } from 'vitest';
import { TIMER_READ_PATH } from '../../src/constants';
import type { Poller } from '../../src/poll';
import { timerView } from '../../src/timer-view';
import { parseTimer, type TimerState } from '../../src/wire';
import { fakeServer, ok, poll } from './fake-server';

afterEach(() => vi.useRealTimers());

const L01 =
  '{"lifecycle":"ready","phase":null,"main_ms":null,"grace_ms":null,"awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":null}';
const active = {
  lifecycle: 'active',
  phase: 'main',
  main_ms: '3600000',
  grace_ms: '120000',
  awaiting_confirmation: false,
  pause_reasons: [] as string[],
  observed_utc_ms: '1000',
};
const body = (fields: Record<string, unknown> = {}) => JSON.stringify({ ...active, ...fields });
const L02 = body();
const L03 = body({ main_ms: '3595000', observed_utc_ms: '6000' });
const L04 = body({ main_ms: '3598000', pause_reasons: ['manual'], observed_utc_ms: '3000' });
const L05 = body({ lifecycle: 'finished', phase: 'grace', main_ms: '0', grace_ms: '0', observed_utc_ms: '9000' });

// A poller whose server answers `answer` to every request.
const pollTimer = (answer: string) =>
  poll(TIMER_READ_PATH, parseTimer, (s) => s.observedUtcMs, fakeServer(() => ok(answer)).fetch);

// What the page shows now: the view, or the poll state when nothing is shown.
function shown(poller: Poller<TimerState> | null) {
  const state = poller?.state;
  if (state?.kind !== 'shown') return state?.kind;
  return timerView(state.value, Date.now() - state.anchorMs);
}

// The display at each listed fake time, advancing the poll between samples.
async function displayAt(poller: Poller<TimerState> | null, times: number[]) {
  const seen = [];
  for (const t of times) {
    await vi.advanceTimersByTimeAsync(t - Date.now());
    seen.push(shown(poller));
  }
  return seen;
}

describe('timer page', () => {
  test('T01 L01 Ready shows the label and no digits', async () => {
    expect(shown(await pollTimer(L01))).toStrictEqual({ label: 'Ready', digits: null });
  });

  test('T02 L02 Running 1:00:00', async () => {
    expect(shown(await pollTimer(L02))).toStrictEqual({ label: 'Running', digits: '1:00:00' });
  });

  test('T03 L03 0:59:55', async () => {
    expect(shown(await pollTimer(L03))).toStrictEqual({ label: 'Running', digits: '0:59:55' });
  });

  test('T04 animates from the first receipt of an observation; repeated polls never jump back', async () => {
    const poller = await pollTimer(L02);
    expect(await displayAt(poller, [0, 500, 1000, 1500, 2000, 2500])).toStrictEqual(
      ['1:00:00', '0:59:59', '0:59:59', '0:59:58', '0:59:58', '0:59:57'].map((digits) => ({
        label: 'Running',
        digits,
      })),
    );
  });

  test('T05 L04 Paused 0:59:58, unchanged 5 s later', async () => {
    const paused = { label: 'Paused', digits: '0:59:58' };
    expect(await displayAt(await pollTimer(L04), [0, 5000])).toStrictEqual([paused, paused]);
  });

  test('T06 Grace period 0:02:00, counting down', async () => {
    const grace = body({ phase: 'grace', main_ms: '0', grace_ms: '120000' });
    expect(await displayAt(await pollTimer(grace), [0, 1000])).toStrictEqual([
      { label: 'Grace period', digits: '0:02:00' },
      { label: 'Grace period', digits: '0:01:59' },
    ]);
  });

  test('T07 L05 Finished 0:00:00', async () => {
    expect(await displayAt(await pollTimer(L05), [0, 3000])).toStrictEqual([
      { label: 'Finished', digits: '0:00:00' },
      { label: 'Finished', digits: '0:00:00' },
    ]);
  });

  test.each([
    ['999', '0:00:00'],
    ['3599999', '0:59:59'],
    ['360000000', '100:00:00'],
    ['9223372036854775807', '2562047788015:12:55'],
  ])('T08 main_ms %s shows %s exactly', (main_ms, digits) => {
    const state = parseTimer(body({ main_ms }));
    expect(state === null ? null : timerView(state, 0)).toStrictEqual({ label: 'Running', digits });
  });

  test('T09 Main stops at 0:00:00 and never switches to Grace locally', async () => {
    const poller = await pollTimer(body({ main_ms: '1000' }));
    const zero = { label: 'Running', digits: '0:00:00' };
    expect(await displayAt(poller, [1000, 3000])).toStrictEqual([zero, zero]);
  });

  test.each([
    ['an extra member', body({ debt_ms: '0' })],
    ['a missing member', JSON.stringify({ ...active, observed_utc_ms: undefined })],
    ['a JSON number for main_ms', body({ main_ms: 3600000 })],
    ['main_ms "01"', body({ main_ms: '01' })],
    ['main_ms "-1"', body({ main_ms: '-1' })],
    ['lifecycle "paused"', body({ lifecycle: 'paused' })],
    ['phase null while active', body({ phase: null })],
    ['a duplicate pause reason', body({ pause_reasons: ['manual', 'manual'] })],
    // TimerLifecycleState §2 lists the reasons in a fixed order; unique is not enough.
    ['pause reasons out of contract order', body({ pause_reasons: ['schedule', 'manual'] })],
  ])('T10 a body with %s is visibly unavailable', async (_name, malformed) => {
    expect(parseTimer(malformed)).toBeNull();
    expect(shown(await pollTimer(malformed))).toBe('unavailable');
  });
});
