// SPDX-License-Identifier: GPL-3.0-or-later
// What the bindings, conditions and formatters of a scene read from one observation
// (scene-bindings-conditions-timeline-v1 §§2–4, scene-formatter-locale-v1 §§2–3). Times, points and
// ratios stay exact (bigint). A field, comparison or formatter outside this set is refused.
import { formatDuration, roundHalfEven } from './format';
import type { TimerState } from './wire';

// A value, or why there is none. Every reason compares as unknown and shows the authored fallback.
export type Selected<T> = { known: T } | { unavailable: 'absent' | 'unknown' | 'undisclosed' | 'null' };
export type Ratio = { n: bigint; d: bigint };
// The milestone track: the score, all current targets in order, the exact reference of each and how
// many are completed. `progress` says whether the fraction between two targets is available.
// The caller guarantees one reference for each target and no reference twice.
type Availability = { progress: 'known' | 'unknown' | 'undisclosed' };
type Goals = { targetsMicro: readonly bigint[]; milestoneRefs: readonly string[]; completedCount: number };
export type TrackState = { scoreMicro: bigint } & Goals & Availability;
// One sample. The timer holds the values of this moment; nothing here counts them down. The
// presentation is the reference of the milestone that is on show now, with 0 ≤ age < duration.
export type Observation = { timer: Selected<TimerState>; track: Selected<TrackState>; presentation: Selected<string> };
// The generated catalogs (localization/generated/web) by their locale.
export type Catalogs = { readonly [locale: string]: { messages: { readonly [id: string]: { forms: { readonly [form: string]: string } } } } };

export type Operand = { field: string; reason?: string; milestoneId?: string; text?: string };
// A record has the members of its own kind only; the caller's schema check has made sure of that.
type Comparison = { operand: Operand; operator: string; literal: boolean | string | { numerator: string; denominator: string } };
export type Expression = { kind: string; children: readonly Expression[]; child: Expression } & Comparison;
export type Formatting = { localeId: string; format: { kind: string; pattern?: string; precision?: number } };
type Value = string | boolean | bigint | Ratio;
// Every supported operand by its field, with the type that its comparisons and formatters need.
export type Values = Map<string, { type: string; value: Selected<Value> }>;

export function refuse(reason: string): never {
  throw new Error(reason);
}

const pauseReasons = ['manual', 'schedule', 'stream_offline', 'designated_client_disconnected', 'recovery_review', 'stream_status_unknown'];
const title = (name: string) => name.replace(/(?:^|_)(.)/g, (_, first: string) => first.toUpperCase());
const positive = (value: bigint) => (value > 0n ? value : 0n);

// The two targets around the score. A score that reaches the next one is no state of the server,
// because the completion is recorded first (milestone-progression-v1 §4).
function around({ scoreMicro: score, targetsMicro: targets, milestoneRefs: refs, completedCount: count }: TrackState) {
  const [previous, next] = [targets[count - 1], targets[count]];
  const ascending = targets.every((target, i) => i === 0 || targets[i - 1]! < target);
  if (!ascending || targets.slice(0, count).length !== count || (next !== undefined && score >= next)) refuse('track');
  if (refs.length !== targets.length || new Set(refs).size !== refs.length) refuse('milestones');
  return { score, previous, next, targets, count };
}

// Reads every operand once. A field that does not apply is absent, an explicit null stays one.
export function observe(seen: Observation): Values {
  const values: Values = new Map();
  const add = <S>(source: Selected<S>, type: string, field: string, pick: (state: S) => Value | null | undefined) => {
    const value = 'known' in source ? pick(source.known) : null;
    const unavailable = !('known' in source) ? source.unavailable : value === null ? 'null' : 'absent';
    values.set(field, { type, value: value == null ? { unavailable } : { known: value } });
  };
  const { timer } = seen;
  add(timer, 'lifecycle', 'timer.lifecycle', (state) => title(state.lifecycle));
  // Phase and confirmation belong to an active timer only.
  add(timer, 'phase', 'timer.phase', (state) => (state.lifecycle === 'active' ? state.phase && title(state.phase) : undefined));
  add(timer, 'boolean', 'timer.awaitingConfirmation', (state) => (state.lifecycle === 'active' ? state.awaitingConfirmation : undefined));
  add(timer, 'duration', 'timer.main', (state) => state.mainMs);
  add(timer, 'duration', 'timer.grace', (state) => state.graceMs);
  add(timer, 'boolean', 'pause.active', (state) => state.pauseReasons.length > 0);
  for (const reason of pauseReasons) add(timer, 'boolean', `pause.reason ${title(reason)}`, (state) => state.pauseReasons.includes(reason));
  const track = 'known' in seen.track ? { known: around(seen.track.known) } : seen.track;
  add(track, 'position', 'track.position', ({ previous, next }) =>
    next === undefined ? (previous === undefined ? 'empty' : 'all_completed') : previous === undefined ? 'before_first' : 'between_targets',
  );
  add(track, 'points', 'track.score', ({ score }) => score);
  add(track, 'points', 'track.previousTarget', ({ previous }) => previous);
  add(track, 'points', 'track.nextTarget', ({ next }) => next);
  // The distances and the fraction of §4; without a previous target the deficit is a known zero.
  add(track, 'point-distance', 'track.deficit', ({ score, previous = score }) => positive(previous - score));
  add(track, 'point-distance', 'track.remaining', ({ score, next }) => (next === undefined ? undefined : next - score));
  add(track, 'progress', 'track.progress', ({ score, previous, next }) =>
    previous === undefined || next === undefined ? undefined : { n: positive(score - previous), d: next - previous },
  );
  // Each goal by its exact reference, the deficit of a completed one only (§4). `*` has the answer
  // for every reference that is not on the track.
  const refs = 'known' in seen.track ? seen.track.known.milestoneRefs : [];
  for (const [place, ref] of ['*', ...refs].entries()) {
    add(track, 'points', `target.current ${ref}`, ({ targets }) => targets[place - 1]);
    add(track, 'point-distance', `target.deficit ${ref}`, ({ score, targets, count }) =>
      place > 0 && place <= count ? positive(targets[place - 1]! - score) : undefined,
    );
    add(track, 'description', `milestone.description ${ref}`, () => place > 0 || undefined);
  }
  const fraction = values.get('track.progress')!;
  const shown = 'known' in seen.track ? seen.track.known.progress : 'known';
  if (shown !== 'known' && 'known' in fraction.value) fraction.value = { unavailable: shown };
  return values;
}

export function read({ field, reason, milestoneId }: Operand, values: Values) {
  if (milestoneId !== undefined) return values.get(`${field} ${milestoneId}`) ?? values.get(`${field} *`) ?? refuse('operand');
  return values.get(reason === undefined ? field : `${field} ${reason}`) ?? refuse('operand');
}

// The formatter of every type. Types with a label have no order and only compare for equality.
const labelled = { lifecycle: 'catalog-label', phase: 'catalog-label', boolean: 'catalog-label', position: 'catalog-label' };
const numeric = { duration: 'duration', points: 'points', 'point-distance': 'points', progress: 'percent' };
const formatters: Record<string, string> = { ...labelled, ...numeric, description: 'literal-text' };
// The closed choice of catalog entries (scene-formatter-locale-v1 §2): the start of the ID for each
// field and its possible ends. The end for a value is that value in lower case.
const flags = ['false', 'true'];
const labels: Record<string, readonly [string, readonly string[]]> = {
  'timer.lifecycle': ['scene.timer.lifecycle', ['ready', 'active', 'finished']],
  'timer.phase': ['scene.timer.phase', ['main', 'grace']],
  'timer.awaitingConfirmation': ['scene.timer.awaiting_confirmation', flags],
  'pause.active': ['scene.pause.active', flags],
  'pause.reason': ['scene.pause.reason', flags],
  'track.position': ['scene.track.position', ['empty', 'before_first', 'between_targets', 'all_completed']],
};
const ratio = (value: unknown): Ratio => (typeof value === 'bigint' ? { n: value, d: 1n } : (value as Ratio));
// left − right by cross products, so only its sign has a meaning; denominators are positive.
export const difference = (left: Ratio, right: Ratio) => left.n * right.d - right.n * left.d;

// true, false or null for unknown (§3). Every branch is checked, also behind a decisive one.
// `count` adds up the nodes of one condition and of all: 4096, 65536 and 64 levels are the limits.
type Count = { nodes: number; total: { nodes: number } };
export function evaluate(expression: Expression, values: Values, count: Count, depth = 1): boolean | null {
  if (++count.nodes > 4096 || ++count.total.nodes > 65536 || depth > 64) refuse('condition limit');
  const { kind, children, child, operand, operator, literal } = expression;
  if (kind === 'not') {
    const result = evaluate(child, values, count, depth + 1);
    return result === null ? null : !result;
  }
  if (kind === 'all' || kind === 'any') {
    const results = children.map((entry) => evaluate(entry, values, count, depth + 1));
    const decisive = kind === 'any';
    return results.includes(decisive) ? decisive : results.includes(null) ? null : !decisive;
  }
  const { type, value } = read(operand, values);
  if (kind !== `comparison-${type}`) refuse('comparison');
  if (type in labelled) {
    if (operator !== 'eq' && operator !== 'ne') refuse('operator');
    return 'known' in value ? (value.known === literal) === (operator === 'eq') : null;
  }
  const { numerator, denominator } = typeof literal === 'object' ? literal : { numerator: literal, denominator: '1' };
  const limit = { n: BigInt(numerator), d: BigInt(denominator) };
  if (type === 'progress' && limit.n > limit.d) refuse('literal'); // a fraction is in [0,1]
  if (!('known' in value)) return null;
  const d = difference(ratio(value.known), limit);
  return { eq: d === 0n, ne: d !== 0n, lt: d < 0n, le: d <= 0n, gt: d > 0n, ge: d >= 0n }[operator] ?? refuse('operator');
}

// The closed registry of scene locales with their decimal separators (scene-formatter-locale-v1 §1).
export const radixes: ReadonlyMap<string, string> = new Map([['en', '.'], ['de', ',']]);

// n / d at a fixed number of places, rounded half to even by magnitude; a rounded zero has no sign.
function fixed(n: bigint, d: bigint, places: number, radix: string): string {
  const scaled = roundHalfEven((n < 0n ? -n : n) * 10n ** BigInt(places), d);
  const digits = String(scaled).padStart(places + 1, '0');
  const point = digits.length - places;
  return `${n < 0n && scaled > 0n ? '-' : ''}${digits.slice(0, point)}${places > 0 ? radix : ''}${digits.slice(point)}`;
}

// The text of an operand in the locale of the scene, which projectScene has checked, or null
// without a value. The formatter must fit the operand. The catalogs of that locale and of English,
// the base, must have every label that the operand can reach, also when there is no value to show.
export function format(operand: Operand, { localeId, format: { kind, pattern, precision = 0 } }: Formatting, values: Values, catalogs: Catalogs) {
  const { type, value } = read(operand, values);
  if (kind !== formatters[type]) refuse('formatter');
  const [id, ends] = kind === 'catalog-label' ? (labels[operand.field] ?? refuse('label')) : ['', []];
  const [texts = []] = [localeId, 'en'].map((locale) => ends.map((end) => catalogs[locale]?.messages[`${id}.${end}`]?.forms['text'] ?? refuse('catalog')));
  if (!('known' in value)) return null;
  if (kind === 'catalog-label') return texts[ends.indexOf(String(value.known).toLowerCase())] ?? refuse('label');
  if (kind === 'literal-text') return operand.text ?? refuse('text');
  const { n, d } = ratio(value.known);
  const radix = radixes.get(localeId)!;
  if (kind === 'points') return fixed(n, 1_000_000n, precision, radix);
  if (kind === 'percent') return `${fixed(n * 100n, d, precision, radix)}%`;
  return formatDuration(n) + (pattern === 'H:MM:SS.mmm' ? `${radix}${String(n % 1000n).padStart(3, '0')}` : '');
}
