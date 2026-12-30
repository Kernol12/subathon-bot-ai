// SPDX-License-Identifier: GPL-3.0-or-later
// Strict parsers of the two contracted read bodies. Each returns null for any body that
// does not match its profile exactly, and the page then shows `unavailable`; nothing
// unknown is turned into a known value. Integers stay exact (bigint): wire-primitives-v1
// §1 strings, never JavaScript numbers.

// TimerLifecycleState, http-api-timer-lifecycle-v1 §2.
export interface TimerState {
  lifecycle: 'ready' | 'active' | 'finished';
  phase: 'main' | 'grace' | null;
  mainMs: bigint | null;
  graceMs: bigint | null;
  awaitingConfirmation: boolean;
  pauseReasons: string[];
  observedUtcMs: string | null;
}

// OverlayProgressLabel, http-api-overlay-reads-v1 §1: MilestoneProgress
// (http-api-milestone-progress-v1 §2) and the next name, reduced to what the bar uses.
export interface ProgressState {
  milestoneCount: number;
  completedCount: number;
  deficitMicro: bigint;
  remainingMicro: bigint | null;
  interval: { earnedMicro: bigint; spanMicro: bigint } | null;
  // Score and first target before the first completion (completed_count 0 with a next
  // target), else null; scoreMicro < targetMicro always holds here.
  beforeFirst: { scoreMicro: bigint; targetMicro: bigint } | null;
  // The exact name of the next milestone; null when it has none or none is left.
  nextName: string | null;
}

const signed64Max = (1n << 63n) - 1n;
const signed64Min = -(1n << 63n);
const unsigned64Max = (1n << 64n) - 1n;
const pauseReasonOrder = [
  'manual',
  'schedule',
  'stream_offline',
  'designated_client_disconnected',
  'recovery_review',
  'stream_status_unknown',
];

type Json = null | boolean | number | string | Json[] | { [key: string]: Json };
type JsonObject = { [key: string]: Json };

function parseJson(body: string): Json | undefined {
  try {
    return JSON.parse(body) as Json;
  } catch {
    return undefined;
  }
}

// An object with exactly these members (closed body; every member required).
function closed(value: Json | undefined, members: string[]): JsonObject | null {
  if (typeof value !== 'object' || value === null || Array.isArray(value)) return null;
  const keys = Object.keys(value);
  if (keys.length !== members.length || !members.every((m) => keys.includes(m))) return null;
  return value;
}

// Canonical integer string within [min, max]: `0` or `-?[1-9][0-9]*`.
function integer(value: Json | undefined, min: bigint, max: bigint): bigint | null {
  if (typeof value !== 'string' || !/^(0|-?[1-9][0-9]*)$/.test(value)) return null;
  const n = BigInt(value);
  return n >= min && n <= max ? n : null;
}
const signed64 = (v: Json | undefined) => integer(v, signed64Min, signed64Max);
const nonnegativeSigned64 = (v: Json | undefined) => integer(v, 0n, signed64Max);
const unsigned64 = (v: Json | undefined) => integer(v, 0n, unsigned64Max);

// OpaqueBytes reference: lowercase hex, two characters per byte, 1..256 bytes.
function reference(value: Json | undefined): boolean {
  return typeof value === 'string' && /^([0-9a-f]{2}){1,256}$/.test(value);
}

// A milestone name as the server file allows it (server_file_configuration.hpp,
// milestones.targets[].name): 1..160 UTF-8 bytes, not only spaces, and no control
// character, line or paragraph separator or unpaired surrogate.
function milestoneName(value: Json | undefined): value is string {
  return (
    typeof value === 'string' &&
    !/^\p{Zs}*$|[\p{Cc}\p{Zl}\p{Zp}\p{Cs}]/u.test(value) &&
    new TextEncoder().encode(value).length <= 160
  );
}

export function parseTimer(body: string): TimerState | null {
  const o = closed(parseJson(body), [
    'lifecycle',
    'phase',
    'main_ms',
    'grace_ms',
    'awaiting_confirmation',
    'pause_reasons',
    'observed_utc_ms',
  ]);
  if (o === null) return null;
  const reasons = o['pause_reasons'];
  if (!Array.isArray(reasons) || reasons.length > pauseReasonOrder.length) return null;
  // Unique and in the order TimerLifecycleState §2 lists them: each index above the last.
  const pauseReasons: string[] = [];
  let previous = -1;
  for (const r of reasons) {
    const index = typeof r === 'string' ? pauseReasonOrder.indexOf(r) : -1;
    if (index <= previous) return null;
    previous = index;
    pauseReasons.push(r as string);
  }
  const awaiting = o['awaiting_confirmation'];
  if (typeof awaiting !== 'boolean') return null;
  const lifecycle = o['lifecycle'];
  if (lifecycle === 'ready') {
    const nulls = ['phase', 'main_ms', 'grace_ms', 'observed_utc_ms'].every((m) => o[m] === null);
    if (!nulls || awaiting || pauseReasons.length !== 0) return null;
    return {
      lifecycle,
      phase: null,
      mainMs: null,
      graceMs: null,
      awaitingConfirmation: false,
      pauseReasons,
      observedUtcMs: null,
    };
  }
  if (lifecycle !== 'active' && lifecycle !== 'finished') return null;
  const phase = o['phase'];
  if (phase !== 'main' && phase !== 'grace') return null;
  const mainMs = nonnegativeSigned64(o['main_ms']);
  const graceMs = nonnegativeSigned64(o['grace_ms']);
  const observed = o['observed_utc_ms'];
  if (mainMs === null || graceMs === null || signed64(observed) === null) return null;
  return {
    lifecycle,
    phase,
    mainMs,
    graceMs,
    awaitingConfirmation: awaiting,
    pauseReasons,
    observedUtcMs: observed as string,
  };
}

export function parseProgress(body: string): ProgressState | null {
  const o = closed(parseJson(body), [
    'track_ref',
    'score_micro_points',
    'milestones',
    'completed_count',
    'deficit_micro_points',
    'remaining_micro_points',
    'next_name',
    'interval',
  ]);
  if (o === null || !reference(o['track_ref'])) return null;
  const scoreMicro = signed64(o['score_micro_points']);
  if (scoreMicro === null) return null;
  const milestones = o['milestones'];
  if (!Array.isArray(milestones) || milestones.length > 64) return null;
  const targets: bigint[] = [];
  for (const m of milestones) {
    const entry = closed(m, ['milestone_ref', 'target_micro_points']);
    if (entry === null || !reference(entry['milestone_ref'])) return null;
    const target = signed64(entry['target_micro_points']);
    if (target === null) return null;
    targets.push(target);
  }
  const count = integer(o['completed_count'], 0n, BigInt(milestones.length));
  const deficitMicro = unsigned64(o['deficit_micro_points']);
  if (count === null || deficitMicro === null) return null;
  const completedCount = Number(count);
  const hasNext = completedCount < milestones.length;
  const remainingRaw = o['remaining_micro_points'];
  const remainingMicro = remainingRaw === null ? null : unsigned64(remainingRaw);
  // remaining is Unsigned64 or null, and null exactly when no next target exists.
  if (remainingRaw !== null && remainingMicro === null) return null;
  if (hasNext !== (remainingMicro !== null)) return null;
  // A name only for a next target; null with a next target means that it has no name.
  const nextName = o['next_name'];
  if (nextName !== null && !(hasNext && milestoneName(nextName))) return null;
  // interval is present exactly when a previous and a next target both exist.
  const rawInterval = o['interval'];
  let interval: ProgressState['interval'] = null;
  if (rawInterval !== null) {
    const iv = closed(rawInterval, ['earned_micro_points', 'span_micro_points']);
    const earnedMicro = iv === null ? null : unsigned64(iv['earned_micro_points']);
    const spanMicro = iv === null ? null : unsigned64(iv['span_micro_points']);
    // After progression 0 <= earned < span (milestone-progression-v1 §"Previous/next").
    if (earnedMicro === null || spanMicro === null || earnedMicro >= spanMicro) return null;
    interval = { earnedMicro, spanMicro };
  }
  if ((completedCount > 0 && hasNext) !== (interval !== null)) return null;
  // Before the first completion S < T: a valid state records the achievement first
  // (milestone-progression-v1 §4, 451.4), so S >= T is refused like earned >= span.
  let beforeFirst: ProgressState['beforeFirst'] = null;
  const firstTarget = targets[0];
  if (completedCount === 0 && firstTarget !== undefined) {
    if (scoreMicro >= firstTarget) return null;
    beforeFirst = { scoreMicro, targetMicro: firstTarget };
  }
  return {
    milestoneCount: milestones.length,
    completedCount,
    deficitMicro,
    remainingMicro,
    interval,
    beforeFirst,
    nextName,
  };
}
