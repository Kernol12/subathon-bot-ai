// SPDX-License-Identifier: GPL-3.0-or-later
// Rows S01–S08 (#1395): what a scene shows for one observation, before any drawing. The
// expected values are worked out by hand from scene-document-v1 (D), scene-bindings-conditions-
// timeline-v1 (B) and scene-formatter-locale-v1 (L); captured targets are never an input.
import { expect, test } from 'vitest';
import type { TimerState } from '../../src/wire';
import * as f from '../scene-fixture';

const shown = (scene: f.Scene, seen = f.seen()) => f.projectScene(scene, seen, f.resources);
const refused = { kind: 'unavailable' };
// The nodes of a view, or its refusal, so that a missing view fails at the value it lacks.
function nodes<T>(projection: f.Projection, read: (node: f.NodeView) => T): T[] | string {
  return projection.kind === 'shown' ? projection.nodes.map(read) : projection.kind;
}
const shows = (scene: f.Scene, seen?: f.Observation) => nodes(shown(scene, seen), (node) => node.shows);
const texts = (scene: f.Scene, seen?: f.Observation) => nodes(shown(scene, seen), (node) => node.texts.map((t) => t.text).join('|') || null);
const bar = (scene: f.Scene, seen: f.Observation) =>
  nodes(shown(scene, seen), ({ bar, texts }) => [bar?.state, bar?.fraction, ...texts.map((t) => t.text)]);
type Tree = [string, Tree[]];
const tree = (node: f.NodeView): Tree => [node.id, node.children.map(tree)];

test('S01 an empty scene is shown, one unknown family, feature or version refuses the whole scene', () => {
  expect(shown(f.empty())).toMatchObject({ kind: 'shown', nodes: [] });
  expect(nodes(shown(f.panel()), tree)).toStrictEqual([['41', []]]);
  expect(shown(f.unsupportedPanel())).toStrictEqual(refused);
  const family = f.panel();
  family.content.nodes.push({ ...family.content.nodes[0], nodeId: '42', attachment: f.plain });
  family.content.roots.push('42');
  expect(nodes(shown(family), tree)).toStrictEqual([['41', []], ['42', []]]);
  family.content.nodes[1].family = 'hologram';
  const model = f.panel();
  model.content.modelVersion = 'subathon.scene-document.v2';
  const bindings = f.panel();
  bindings.bindings.version = 'subathon.scene-bindings-conditions-timeline.v2';
  const reference = f.closed([f.node('54')]);
  reference.content.nodes[0].binding.version = 'subathon.scene-bindings-conditions-timeline.v2';
  for (const scene of [family, model, bindings, reference]) expect(shown(scene)).toStrictEqual(refused);
});

test('S02 one ordered ownership forest of at most 64 levels', () => {
  const leaf = (nodeId: string) => f.node('41', { nodeId, attachment: f.plain });
  const group = (nodeId: string, ...children: string[]) => f.node('47', { nodeId, attachment: f.plain, children });
  const forest = (...more: unknown[]) => [group('47', '41', '48'), group('48', '43'), leaf('41'), leaf('42'), leaf('43'), ...more];
  const roots = ['47', '42'];
  expect(nodes(shown(f.closed(forest(), { roots })), tree)).toStrictEqual([['47', [['41', []], ['48', [['43', []]]]]], ['42', []]]);
  const id = (i: number) => `c1${i.toString(16).padStart(2, '0')}`;
  const chain = (depth: number) =>
    f.closed(
      Array.from({ length: depth }, (_, i) => (i + 1 === depth ? leaf(id(i)) : group(id(i), id(i + 1)))),
      { roots: [id(0)] },
    );
  expect(shown(chain(64)).kind).toBe('shown');
  expect(shown(chain(65))).toStrictEqual(refused);
  const attached = (attachment: object) => f.closed([{ ...leaf('41'), attachment }]);
  for (const scene of [
    f.closed(forest(), { roots: ['47', '42', '43'] }),
    f.closed([...forest().slice(1), group('47', '41', '48', '41')], { roots }),
    f.closed(forest(leaf('42')), { roots }),
    f.closed(forest(leaf('44')), { roots }),
    f.closed(forest(group('45', '46'), group('46', '45')), { roots }),
    f.closed([group('47', '47')]),
    f.closed([group('47', '5a')]),
    f.closed([{ ...leaf('41'), styleId: '67726f7570' }]),
    f.closed([{ ...leaf('41'), styleId: '5a' }]),
    attached(f.ref('ElementBindings', '5a')),
    attached({ ...f.ref('ElementBindings', '617070656172616e6365'), definitionId: '7232' }),
    attached(f.ref('Condition', '617070656172616e6365')),
    f.closed([{ ...group('47', '49'), visibility: f.hidden }, { ...f.node('49'), visibility: f.hidden, animations: [] }], { roots: ['47'] }),
  ])
    expect(shown(scene)).toStrictEqual(refused);
});

test('S03 phase and pause decide the grace timer, one reason is compared alone', () => {
  const manual = f.compare('boolean', 'pause.reason', 'eq', true, { reason: 'Manual' });
  const scene = f.gated(f.compare('phase', 'timer.phase', 'eq', 'Grace'), f.pausedGrace, manual);
  const at = (state: Partial<TimerState>) => shows(scene, f.seen(state));
  expect(at({ phase: 'grace', graceMs: 2300n, pauseReasons: ['manual'] })).toStrictEqual([true, true, true]);
  expect(at({})).toStrictEqual([false, false, false]);
  // Finished has no phase, also when the reply still names one: all(U, F) = F.
  expect(at({ lifecycle: 'finished', phase: 'grace' })).toStrictEqual([null, false, false]);
});

test('S04 three-valued conditions show only on true, an invalid branch behind true refuses', () => {
  const yes = f.compare('lifecycle', 'timer.lifecycle', 'eq', 'Active');
  const no = f.compare('lifecycle', 'timer.lifecycle', 'ne', 'Active');
  const progress = (operator: string) => f.compare('progress', 'track.progress', operator, { numerator: '0', denominator: '1' });
  const unknown = progress('eq');
  const scene = f.gated(f.every(yes, unknown), f.every(no, unknown), f.some(no, unknown), f.some(yes, unknown), { kind: 'not', child: unknown }, progress('ne'));
  for (const unavailable of ['absent', 'unknown', 'undisclosed', 'null'] as const)
    expect(shows(scene, f.seen({}, { unavailable }))).toStrictEqual([null, false, null, true, null, null]);
  expect(shown(f.gated(f.some(yes, f.compare('lifecycle', 'timer.lifecycle', 'gt', 'Active'))))).toStrictEqual(refused);
});

test('S05 exact durations of Main and of the retained or running Grace', () => {
  const clock = (id: string, field: string, pattern: string, more = {}) => ({
    node: f.node('54', { nodeId: id, binding: f.ref('TimerBinding', id) }),
    definitions: [
      f.definition('TimerBinding', id, { operand: { field }, format: f.ref('Formatting', `${id}ff`), ...more }),
      f.formatting(`${id}ff`, { kind: 'duration', pattern }),
    ],
  });
  const clocks = [
    clock('01', 'timer.main', 'H:MM:SS'),
    clock('02', 'timer.main', 'H:MM:SS.mmm', { unavailableText: 'Soon' }),
    clock('03', 'timer.grace', 'H:MM:SS.mmm'),
  ];
  const scene = f.closed(clocks.map((c) => c.node), { definitions: clocks.flatMap((c) => c.definitions) });
  const at = (state: Partial<TimerState>) => texts(scene, f.seen(state));
  expect(at({})).toStrictEqual(['0:01:00', '0:01:00.000', '0:00:01.251']);
  expect(at({ phase: 'grace', mainMs: 0n, graceMs: 2300n, pauseReasons: ['manual'] })).toStrictEqual(['0:00:00', '0:00:00.000', '0:00:02.300']);
  expect(at({ mainMs: 9223372036854775807n })).toStrictEqual(['2562047788015:12:55', '2562047788015:12:55.807', '0:00:01.251']);
  expect(at({ lifecycle: 'ready', phase: null, mainMs: null, graceMs: null, observedUtcMs: null })).toStrictEqual([null, 'Soon', null]);
});

// A text for each track operand, with its formatter at `precision` places.
const trackTexts = (precision: number, ...fields: string[]) =>
  f.closed(
    fields.map((_, i) => f.node('58', { nodeId: `d${i}`, content: f.ref('TextBinding', `d${i}`) })),
    {
      definitions: fields.flatMap((field, i) => [
        f.definition('TextBinding', `d${i}`, { operand: { field }, format: f.ref('Formatting', `e${i}`) }),
        f.formatting(`e${i}`, { kind: field === 'track.progress' ? 'percent' : 'points', precision }),
      ]),
    },
  );
const six = { format: f.ref('Formatting', 'ee') };
const { box, presentation } = f.slot('text');
// The same slots in every state, each below a text of its own.
const state = (text: string) => ({
  text: { text, box, presentation },
  slots: [f.slot('deficit', six), f.slot('remaining', { ...six, unavailableText: 'none left' })],
});
const interval = f.closed([f.node('50')], {
  definitions: [
    f.layout({ interval: state('on the way'), noOrigin: state('first ahead'), empty: state('no goals'), final: state('all done') }),
    f.formatting('ee', { kind: 'points', precision: 6 }),
  ],
});

test('S06 the interval 90 to 210 µpt at score 130 and after the reversal to 72', () => {
  const at = (score: bigint) => f.seen({}, f.track(score, [90n, 210n], 1));
  expect(bar(interval, at(130n))).toStrictEqual([['interval', { n: 40n, d: 120n }, 'on the way', '0.000000', '0.000080']]);
  expect(bar(interval, at(72n))).toStrictEqual([['interval', { n: 0n, d: 120n }, 'on the way', '0.000018', '0.000138']]);
  const percent = trackTexts(2, 'track.progress');
  expect([texts(percent, at(130n)), texts(percent, at(72n))]).toStrictEqual([['33.33%'], ['0.00%']]);
  expect(texts(trackTexts(6, 'track.previousTarget', 'track.score', 'track.nextTarget'), at(130n))).toStrictEqual(['0.000090', '0.000130', '0.000210']);
});

test('S07 the four layout states, and no interval whose score reaches the next target', () => {
  const at = (score: bigint, targets: bigint[], completed: number) => f.seen({}, f.track(score, targets, completed));
  expect(bar(interval, at(23n, [], 0))).toStrictEqual([['empty', null, 'no goals', '0.000000', 'none left']]);
  expect(bar(interval, at(45n, [90n], 0))).toStrictEqual([['noOrigin', null, 'first ahead', '0.000000', '0.000045']]);
  expect(bar(interval, at(200n, [210n], 1))).toStrictEqual([['final', null, 'all done', '0.000010', 'none left']]);
  expect(bar(interval, at(210n, [210n, 250n], 1))).toStrictEqual([['interval', { n: 0n, d: 40n }, 'on the way', '0.000000', '0.000040']]);
  expect(bar(interval, at(230n, [210n, 250n], 1))).toStrictEqual([['interval', { n: 20n, d: 40n }, 'on the way', '0.000000', '0.000020']]);
  // Earned 40 of 40 and 60 of 40.
  for (const score of [250n, 270n]) expect(shown(interval, at(score, [210n, 250n], 1))).toStrictEqual(refused);
});

test('S08 64-bit ratios and points are compared exactly and rounded half to even only for display', () => {
  const half = (operator: string) => f.compare('progress', 'track.progress', operator, { numerator: '1', denominator: '2' });
  const widest = f.seen({}, f.track(0n, [-(2n ** 63n), 2n ** 63n - 1n], 1));
  expect(shows(f.gated(half('gt'), half('eq'), half('le')), widest)).toStrictEqual([true, false, false]);
  expect(bar(f.closed([f.node('50')], { definitions: [f.layout({ interval: { slots: [] } })] }), widest)).toStrictEqual([
    ['interval', { n: 9223372036854775808n, d: 18446744073709551615n }],
  ]);
  const points = (score: bigint) => texts(trackTexts(2, 'track.score'), f.seen({}, f.track(score, [], 0)));
  expect([points(125000n), points(135000n), points(-1n)]).toStrictEqual([['0.12'], ['0.14'], ['0.00']]);
  expect(shows(f.gated(f.compare('points', 'track.score', 'gt', '120000')), f.seen({}, f.track(125000n, [], 0)))).toStrictEqual([true]);
});
