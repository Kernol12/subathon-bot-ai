// SPDX-License-Identifier: GPL-3.0-or-later
// The progress page's view of one authoritative MilestoneProgress snapshot. Layouts
// follow scene-bindings-conditions-timeline-v1 (interval, no-origin, empty, final);
// the bar fills only from an exact interval fraction (spec l.273, l.294). Before the
// first completion no fraction exists (milestone-progression-v1, "no numeric origin"),
// so the bar stays empty and shows only the points still needed (451.1 Q5).
import { formatPercent, formatPoints } from './format';
import type { ProgressState } from './wire';

export interface ProgressView {
  layout: 'interval' | 'no-origin' | 'empty' | 'final';
  fillPercent: string | null; // bar fill width in percent, e.g. '12.5'; null means no fill
  percentText: string | null;
  remainingText: string | null; // whole points still needed for the next milestone
}

export function progressView(state: ProgressState): ProgressView {
  const remainingText = state.remainingMicro === null ? null : formatPoints(state.remainingMicro);
  if (state.milestoneCount === 0)
    return { layout: 'empty', fillPercent: null, percentText: null, remainingText: null };
  if (state.completedCount === state.milestoneCount)
    return { layout: 'final', fillPercent: null, percentText: null, remainingText: null };
  if (state.interval === null)
    return { layout: 'no-origin', fillPercent: null, percentText: null, remainingText };
  const { earnedMicro, spanMicro } = state.interval;
  return {
    layout: 'interval',
    fillPercent: fillWidth(earnedMicro, spanMicro),
    percentText: formatPercent(earnedMicro, spanMicro),
    remainingText,
  };
}

// Decimal places of the fill width in percent: 1e-6 of the bar, far below a pixel.
const FILL_DECIMALS = 4;
const FILL_SCALE = 10n ** BigInt(FILL_DECIMALS);

// The exact fraction earned / span as a CSS percentage without the `%`, truncated to
// FILL_DECIMALS (trailing zeros dropped): 1/8 gives '12.5', 999999/1000000 '99.9999'.
// Truncation never shows more progress than earned, so while earned < span the bar is
// never full. For 0 <= earned < span only; the percentage text rounds separately.
function fillWidth(earned: bigint, span: bigint): string {
  const scaled = (earned * 100n * FILL_SCALE) / span;
  const fraction = String(scaled % FILL_SCALE).padStart(FILL_DECIMALS, '0').replace(/0+$/, '');
  return fraction === '' ? `${scaled / FILL_SCALE}` : `${scaled / FILL_SCALE}.${fraction}`;
}
