// SPDX-License-Identifier: GPL-3.0-or-later
// Rows P01-P09 (#451 scope report §4, 451.1). Bodies follow MilestoneProgress and its
// examples M01-M05 (http-api-milestone-progress-v1 §2, §6: track 74, milestones 61 at
// 1000000000 and 62 at 2000000000 micro-points). Percent and points use 0 decimals,
// half-to-even; points are micro-points / 1,000,000 (scene-bindings §"Permitted text
// formats"). Before the first completion there is no fraction (milestone-progression-v1;
// 451.1 Q5).
import { afterEach, describe, expect, test, vi } from 'vitest';
import { PROGRESS_READ_PATH } from '../../src/constants';
import { progressView } from '../../src/progress-view';
import { parseProgress } from '../../src/wire';
import { fakeServer, ok, poll } from './fake-server';

afterEach(() => vi.useRealTimers());

const two = [
  { milestone_ref: '61', target_micro_points: '1000000000' },
  { milestone_ref: '62', target_micro_points: '2000000000' },
];
const M02 = {
  track_ref: '74',
  score_micro_points: '1500000000',
  milestones: two,
  completed_count: '1',
  deficit_micro_points: '0',
  remaining_micro_points: '500000000',
  interval: { earned_micro_points: '500000000', span_micro_points: '1000000000' },
};
const body = (fields: Record<string, unknown> = {}) => JSON.stringify({ ...M02, ...fields });
const M01 = body({ score_micro_points: '250000000', completed_count: '0', remaining_micro_points: '750000000', interval: null });
const M03 = body({ score_micro_points: '2000000000', completed_count: '2', remaining_micro_points: null, interval: null });
const M04 = body({
  score_micro_points: '800000000',
  deficit_micro_points: '200000000',
  remaining_micro_points: '1200000000',
  interval: { earned_micro_points: '0', span_micro_points: '1000000000' },
});
const M05 = body({ score_micro_points: '0', milestones: [], completed_count: '0', remaining_micro_points: null, interval: null });
const interval = (earned: string, span: string) =>
  body({ interval: { earned_micro_points: earned, span_micro_points: span } });

function view(answer: string) {
  const state = parseProgress(answer);
  return state === null ? null : progressView(state);
}

describe('progress page', () => {
  test('P01 M02 fills 50% and shows 50%', () => {
    expect(view(body())).toStrictEqual({ layout: 'interval', fillPercent: '50', percentText: '50%', remainingText: '500' });
  });

  test('P02 M04 after a reversal fills 0 and shows 0%', () => {
    expect(view(M04)).toStrictEqual({ layout: 'interval', fillPercent: '0', percentText: '0%', remainingText: '1200' });
  });

  test('P03 M01 before the first completion: no fill, only the 750 points still needed', () => {
    expect(view(M01)).toStrictEqual({ layout: 'no-origin', fillPercent: null, percentText: null, remainingText: '750' });
  });

  test('P04 M03 all completed: final layout, no percentage', () => {
    expect(view(M03)).toStrictEqual({ layout: 'final', fillPercent: null, percentText: null, remainingText: null });
  });

  test('P05 M05 no milestones: empty layout, no fill', () => {
    expect(view(M05)).toStrictEqual({ layout: 'empty', fillPercent: null, percentText: null, remainingText: null });
  });

  // The fill is the exact fraction earned/span in percent, truncated to 4 decimals, so it
  // is never full before completion; only the text rounds half-to-even to whole percent.
  test.each([
    ['1', '8', '12.5', '12%'],
    ['3', '8', '37.5', '38%'],
    ['999999', '1000000', '99.9999', '100%'],
    ['1', '3', '33.3333', '33%'],
    ['2', '3', '66.6666', '67%'],
    ['999999999', '1000000000', '99.9999', '100%'],
  ])('P06 earned %s / span %s fills %s percent and shows %s', (earned, span, fill, text) => {
    expect(view(interval(earned, span))).toStrictEqual({ layout: 'interval', fillPercent: fill, percentText: text, remainingText: '500' });
  });

  test('P07 exact 64-bit ratio shows 13%', () => {
    expect(view(interval('1152921504606847002', '9223372036854776008'))?.percentText).toBe('13%');
  });

  test('P08 exact remaining points 9007199257', () => {
    const answer = body({ completed_count: '0', remaining_micro_points: '9007199256500001', interval: null });
    expect(view(answer)?.remainingText).toBe('9007199257');
  });

  const sixtyFive = Array.from({ length: 65 }, (_, i) => ({
    milestone_ref: i.toString(16).padStart(2, '0'),
    target_micro_points: String((i + 1) * 1000000),
  }));
  test.each([
    ['count "65"', body({ completed_count: '65' })],
    ['count above the array length', body({ completed_count: '3' })],
    ['span "0"', interval('0', '0')],
    ['an extra member', body({ deficit_text: '0' })],
    ['interval missing', JSON.stringify({ ...M02, interval: undefined })],
    ['65 entries', body({ milestones: sixtyFive })],
    ['remaining true with a next target', body({ remaining_micro_points: true })],
    [
      'remaining false without a next target',
      body({ score_micro_points: '2000000000', completed_count: '2', remaining_micro_points: false, interval: null }),
    ],
  ])('P09 a body with %s is visibly unavailable', async (_name, malformed) => {
    expect(parseProgress(malformed)).toBeNull();
    const poller = await poll(PROGRESS_READ_PATH, parseProgress, () => null, fakeServer(() => ok(malformed)).fetch);
    expect(poller?.state).toStrictEqual({ kind: 'unavailable' });
  });
});
