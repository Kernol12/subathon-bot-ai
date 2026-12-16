// SPDX-License-Identifier: GPL-3.0-or-later
// The progress page's view of one authoritative MilestoneProgress snapshot. Layouts
// follow scene-bindings-conditions-timeline-v1 (interval, no-origin, empty, final);
// the bar fills only from an exact interval fraction (spec l.273, l.294). Before the
// first completion no fraction exists (milestone-progression-v1, "no numeric origin"),
// so the bar stays empty and shows only the points still needed (451.1 Q5).
import { formatPercent, formatPoints, roundHalfEven } from './format';
import type { ProgressState } from './wire';

export interface ProgressView {
  layout: 'interval' | 'no-origin' | 'empty' | 'final';
  fillPercent: number | null; // bar fill geometry; null means no fill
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
    fillPercent: Number(roundHalfEven(earnedMicro * 100n, spanMicro)),
    percentText: formatPercent(earnedMicro, spanMicro),
    remainingText,
  };
}
