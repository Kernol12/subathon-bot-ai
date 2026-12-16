// SPDX-License-Identifier: GPL-3.0-or-later
// The timer page's view of one authoritative TimerLifecycleState snapshot.
// The page animates locally from the snapshot (spec l.190): an unpaused active timer
// counts its phase's remaining value down by the time elapsed since the snapshot's
// anchor (451.1 Q3) and stops at 0:00:00. The server owns every transition, so the page
// never switches phase or lifecycle itself (contract §2). Labels follow spec l.188.
import { formatDuration } from './format';
import type { TimerState } from './wire';

export interface TimerView {
  label: string;
  digits: string | null; // null when the state has no value (Ready)
}

// elapsedMs: monotonic milliseconds since the anchor of this snapshot's observation.
export function timerView(state: TimerState, elapsedMs: number): TimerView {
  if (state.lifecycle === 'ready') return { label: 'Ready', digits: null };
  const remaining = (state.phase === 'grace' ? state.graceMs : state.mainMs) ?? 0n;
  if (state.lifecycle === 'finished') return { label: 'Finished', digits: formatDuration(remaining) };
  if (state.pauseReasons.length > 0) return { label: 'Paused', digits: formatDuration(remaining) };
  // Round elapsed up so that the shown whole seconds truncate the exact remaining time.
  const elapsed = BigInt(Math.ceil(Math.max(elapsedMs, 0)));
  const left = remaining > elapsed ? remaining - elapsed : 0n;
  return {
    label: state.phase === 'grace' ? 'Grace period' : 'Running',
    digits: formatDuration(left),
  };
}
