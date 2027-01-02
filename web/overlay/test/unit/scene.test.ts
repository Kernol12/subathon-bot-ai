// SPDX-License-Identifier: GPL-3.0-or-later
// Rows S01–S23 and S27–S30 (#1395): what a scene shows for one observation, before any drawing. The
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
// The texts of each node apart, so that an empty text, an omitted one (null) and none all differ.
const words = (scene: f.Scene, seen?: f.Observation) => nodes(shown(scene, seen), (node) => node.texts.map((t) => t.text));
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
  expect(at({ phase: 'grace', mainMs: 0n, graceMs: 2300n, pauseReasons: ['manual'] })).toStrictEqual([true, true, true]);
  expect(at({})).toStrictEqual([false, false, false]);
  // Finished has no phase, also when the reply still names one: all(U, F) = F.
  expect(at({ lifecycle: 'finished', phase: 'grace', mainMs: 0n })).toStrictEqual([null, false, false]);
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

const ready = { lifecycle: 'ready', phase: null, mainMs: null, graceMs: null, observedUtcMs: null } as const;
const reasons = ['Manual', 'Schedule', 'StreamOffline', 'DesignatedClientDisconnected', 'RecoveryReview', 'StreamStatusUnknown'];
const unavailables = ['absent', 'unknown', 'undisclosed', 'null'] as const;

test('S09 lifecycle, phase and confirmation have their labels, the last two only while active', () => {
  const scene = f.lines(f.label('timer.lifecycle'), { ...f.label('timer.phase'), unavailableText: 'wait' }, f.label('timer.awaitingConfirmation'));
  const at = (state: Partial<TimerState>) => words(scene, f.seen(state));
  expect(at(ready)).toStrictEqual([['Ready'], ['wait'], [null]]);
  expect(at({})).toStrictEqual([['Active'], ['Main time'], ['Not awaiting confirmation']]);
  expect(at({ phase: 'grace', mainMs: 0n })).toStrictEqual([['Active'], ['Grace period'], ['Not awaiting confirmation']]);
  expect(at({ mainMs: 0n, awaitingConfirmation: true })).toStrictEqual([['Active'], ['Main time'], ['Awaiting confirmation']]);
  // The reply of a finished timer keeps its last phase.
  expect(at({ lifecycle: 'finished', phase: 'grace', mainMs: 0n })).toStrictEqual([['Finished'], ['wait'], [null]]);
});

test('S10 the pause and each of its six reasons have their own label', () => {
  const scene = f.lines(f.label('pause.active'), ...reasons.map((reason) => f.label('pause.reason', { reason })));
  const at = (...pauseReasons: string[]) => words(scene, f.seen({ pauseReasons }));
  const off = ['Not in effect'];
  expect(at()).toStrictEqual([['Countdown not paused'], off, off, off, off, off, off]);
  const on = ['In effect'];
  expect(at('manual')).toStrictEqual([['Countdown paused'], on, off, off, off, off, off]);
  expect(at('schedule')).toStrictEqual([['Countdown paused'], off, on, off, off, off, off]);
  expect(at('stream_offline')).toStrictEqual([['Countdown paused'], off, off, on, off, off, off]);
  expect(at('designated_client_disconnected')).toStrictEqual([['Countdown paused'], off, off, off, on, off, off]);
  expect(at('recovery_review')).toStrictEqual([['Countdown paused'], off, off, off, off, on, off]);
  expect(at('stream_status_unknown')).toStrictEqual([['Countdown paused'], off, off, off, off, off, on]);
});

test('S11 a reason is known to be off only with complete evidence', () => {
  const manual = f.label('pause.reason', { reason: 'Manual' });
  const scene = f.lines({ ...manual, unavailableText: 'not known' }, manual);
  expect(words(scene)).toStrictEqual([['Not in effect'], ['Not in effect']]);
  for (const unavailable of unavailables) expect(words(scene, { ...f.seen(), timer: { unavailable } })).toStrictEqual([['not known'], [null]]);
});

test('S12 the position comes from the completed prefix, also when the score is below it', () => {
  const at = (targets: bigint[], completed: number) => words(f.lines(f.label('track.position')), f.seen({}, f.track(45n, targets, completed)));
  expect(at([], 0)).toStrictEqual([['No targets']]);
  expect(at([90n], 0)).toStrictEqual([['Before first target']]);
  expect(at([90n, 210n], 1)).toStrictEqual([['Between targets']]);
  expect(at([90n, 210n], 2)).toStrictEqual([['All targets completed']]);
});

test('S13 the fifteen English labels, and no scene without every label that it can reach', () => {
  const english = f.resources.catalogs.en;
  const messages: Record<string, { forms: object }> = english.messages;
  const expected = {
    'scene.timer.lifecycle.ready': 'Ready',
    'scene.timer.lifecycle.active': 'Active',
    'scene.timer.lifecycle.finished': 'Finished',
    'scene.timer.phase.main': 'Main time',
    'scene.timer.phase.grace': 'Grace period',
    'scene.timer.awaiting_confirmation.false': 'Not awaiting confirmation',
    'scene.timer.awaiting_confirmation.true': 'Awaiting confirmation',
    'scene.pause.active.false': 'Countdown not paused',
    'scene.pause.active.true': 'Countdown paused',
    'scene.pause.reason.false': 'Not in effect',
    'scene.pause.reason.true': 'In effect',
    'scene.track.position.empty': 'No targets',
    'scene.track.position.before_first': 'Before first target',
    'scene.track.position.between_targets': 'Between targets',
    'scene.track.position.all_completed': 'All targets completed',
  };
  for (const [id, text] of Object.entries(expected)) expect([id, messages[id]?.forms]).toStrictEqual([id, { text }]);

  const visible = f.lines(f.label('timer.lifecycle'));
  const hidden = structuredClone(visible);
  hidden.content.nodes[0].visibility = f.hidden;
  const look = (scene: f.Scene, catalogs: object) => {
    const resources = { ...f.resources, catalogs: catalogs as typeof f.resources.catalogs };
    return nodes(f.projectScene(scene, f.seen(ready), resources), (node) => [node.shows, node.texts.map((t) => t.text)]);
  };
  const changed = (change: object) => ({ en: { ...english, messages: { ...messages, ...change } } });
  const { 'scene.timer.lifecycle.active': _active, ...without } = messages;
  expect(look(visible, { en: english })).toStrictEqual([[true, ['Ready']]]);
  expect(look(hidden, { en: english })).toStrictEqual([[false, ['Ready']]]);
  for (const scene of [visible, hidden])
    for (const catalogs of [{ en: { ...english, messages: without } }, {}]) expect(look(scene, catalogs)).toBe('unavailable');
  expect(look(visible, changed({ 'scene.timer.phase.main': { forms: { text: 'Another' } } }))).toStrictEqual([[true, ['Ready']]]);
});

test('S14 a hidden label has the same checks: its formatter, its locale and its field', () => {
  const scene = (phase: object = {}, lifecycle: object = {}, field = 'timer.phase') => {
    const found = f.lines({ ...f.label('timer.lifecycle'), ...lifecycle }, { ...f.label(field), ...phase });
    found.content.nodes[1].visibility = f.hidden;
    return found;
  };
  // Complete labels under every key, so that only the locale itself can refuse.
  const { en, de: german } = f.resources.catalogs;
  const complete: Record<string, typeof en> = { en, de: german, 'en-US': en, 'de-DE': en, fr: en, DE: en };
  const look = (found: f.Scene, catalogs = complete) =>
    nodes(f.projectScene(found, f.seen(ready), { ...f.resources, catalogs }), (node) => [node.shows, node.texts.map((t) => t.text)]);
  expect(look(scene())).toStrictEqual([[true, ['Ready']], [false, [null]]]);
  expect(look(scene({}, {}, 'pause.active'))).toStrictEqual([[true, ['Ready']], [false, ['Countdown not paused']]]);
  const de = { localeId: 'de' };
  expect(look(scene(de, de))).toStrictEqual([[true, ['Bereit']], [false, [null]]]);
  expect(look(scene(de, de), { en })).toBe('unavailable');
  for (const refusal of [
    scene({ format: { kind: 'points', precision: 2 } }),
    scene(de),
    scene({ localeId: 'en-US' }),
    ...['en-US', 'de-DE', 'fr', 'DE'].map((localeId) => scene({ localeId }, { localeId })),
    scene({}, {}, 'pause.streamUnknownNotice'),
  ])
    expect(look(refusal)).toBe('unavailable');
});

// Three goals whose references differ only by a leading zero or in their order, two of them reached.
const goals = (score: bigint) => f.seen({}, f.track(score, [90n, 210n, 350n], 2, 'known', ['0041', '42', '41']));

test('S15 the target of a goal is found by its exact reference, reached or not', () => {
  const scene = f.lines(
    f.target('current', '41'),
    f.target('current', '42'),
    f.target('current', '0041'),
    { ...f.target('current', '43'), unavailableText: 'no such goal' },
  );
  expect(words(scene, goals(72n))).toStrictEqual([['0.000350'], ['0.000210'], ['0.000090'], ['no such goal']]);
});

test('S16 each reached goal has its own deficit, never below zero, an unreached one has none', () => {
  const scene = f.lines(f.target('deficit', '0041'), f.target('deficit', '42'), f.target('deficit', '41'));
  expect(words(scene, goals(72n))).toStrictEqual([['0.000018'], ['0.000138'], [null]]);
  expect(words(scene, goals(100n))).toStrictEqual([['0.000000'], ['0.000110'], [null]]);
});

test('S17 targets and deficits are compared exactly, a missing one is unknown', () => {
  const one = (score: bigint, target: bigint, completed: number) => f.seen({}, f.track(score, [target], completed, 'known', ['41']));
  const points = (operator: string, literal: string, milestoneId: string) => f.compare('points', 'target.current', operator, literal, { milestoneId });
  const reached = one(0n, 125000n, 1);
  expect(shows(f.gated(points('gt', '120000', '41'), points('ne', '0', '43')), reached)).toStrictEqual([true, null]);
  expect(words(f.lines(f.target('current', '41', 2)), reached)).toStrictEqual([['0.12']]);

  const deficit = (type: string, operator: string, literal: string) => f.compare(type, 'target.deficit', operator, literal, { milestoneId: '41' });
  const done = f.lines({ ...f.description('41', 'Done'), condition: deficit('point-distance', 'ge', '0') });
  expect(shows(done, one(124999n, 125000n, 0))).toStrictEqual([null]);
  expect([shows(done, one(125000n, 125000n, 1)), words(done, one(125000n, 125000n, 1))]).toStrictEqual([[true], [['Done']]]);

  const widest = one(-(2n ** 63n), 2n ** 63n - 1n, 1);
  expect(words(f.lines(f.target('deficit', '41')), widest)).toStrictEqual([['18446744073709.551615']]);
  expect(shows(f.gated(deficit('point-distance', 'gt', '18446744073709551614')), widest)).toStrictEqual([true]);
  expect(shown(f.gated(deficit('points', 'gt', '18446744073709551614')), widest)).toStrictEqual(refused);
});

test('S18 a description shows its authored text while its goal is on the track', () => {
  const scene = f.lines(
    { ...f.description('41', 'Tor\nzwei'), unavailableText: 'no goal' },
    { ...f.description('41', ''), unavailableText: 'none' },
  );
  const at = (goal: string) => words(scene, f.seen({}, f.track(0n, [90n], 0, 'known', [goal])));
  expect(at('41')).toStrictEqual([['Tor\nzwei'], ['']]);
  expect(at('0041')).toStrictEqual([['no goal'], ['none']]);
});

test('S19 an announcement draws every label of the presented goal in order, else the fallback', () => {
  const labels = [
    f.milestone('41', 'A', 1, 2),
    f.milestone('42', 'B', 7, 9),
    { kind: 'event', presentationVersionId: '42', ...f.placed('event', 3, 4) },
    f.milestone('42', 'C', 5, 6),
  ];
  const at = (scene: f.Scene, presentation: f.Observation['presentation']) =>
    nodes(shown(scene, { ...goals(72n), presentation }), (node) => node.texts.map((t) => [t.text, t.box.x, t.box.y]));
  const scene = f.area(labels, f.placed('soon', 17, 19));
  expect(at(scene, { known: '42' })).toStrictEqual([[['B', '7', '9'], ['C', '5', '6']]]);
  for (const other of [{ known: '43' }, ...unavailables.map((unavailable) => ({ unavailable }))]) {
    expect(at(scene, other)).toStrictEqual([[['soon', '17', '19']]]);
    expect(at(f.area(labels), other)).toStrictEqual([[]]);
  }
});

test('S20 only an exact typed milestone area is supported, also when it is hidden', () => {
  const presented = { ...f.seen(), presentation: { known: '42' } } as const;
  const look = (scene: f.Scene, features = f.resources.features) => {
    const view = f.projectScene(scene, presented, { ...f.resources, features });
    return nodes(view, (node) => [node.shows, node.texts.map((t) => t.text)]);
  };
  // `change` gets the node's reference, which the reference index shares, the definition and the layout.
  const scene = (visibility: object, change: (ref: any, binding: any, layout: any, content: any) => void = () => {}) => {
    const found = f.area([f.milestone('42', 'B', 7, 9)], f.placed('soon', 17, 19));
    const [binding, layout] = ['AnnouncementBinding', 'PresentationLayout'].map((kind) => found.bindings.definitions.find((d: any) => d.kind === kind));
    found.content.nodes[0].visibility = visibility;
    change(found.content.nodes[0].binding, binding, layout.layout, found.content);
    return found;
  };
  const v1 = 'subathon.scene-bindings-conditions-timeline.v1';
  for (const visibility of [{ kind: 'static-visible' }, f.hidden]) {
    expect(look(scene(visibility))).toStrictEqual([[visibility !== f.hidden, ['B']]]);
    expect(look(scene(visibility), ['example.rectangle.v1'])).toBe('unavailable');
    for (const refusal of [
      scene(visibility, (_ref, _binding, _layout, content) => (content.requiredFeatures = [])),
      scene(visibility, (ref) => (ref.definitionId = '7232')),
      scene(visibility, (ref) => (ref.version = v1)),
      scene(visibility, (_, binding) => (binding.version = v1)),
      scene(visibility, (ref) => (ref.contentKind = 'event')),
      scene(visibility, (_, binding) => (binding.contentKind = 'event')),
      scene(visibility, (ref, binding) => (ref.contentKind = binding.contentKind = 'event')),
      // The untyped binding of before #831.
      scene(visibility, (ref, binding) => {
        ref.version = v1;
        for (const member of [ref, binding]) delete member.contentKind;
        delete binding.version;
      }),
      scene(visibility, (_ref, _binding, layout) => (layout.unavailableText.presentation.font.primary.weight = 700)),
    ])
      expect(look(refusal)).toBe('unavailable');
  }
});

test('S21 a style that no node uses has the locale of the drawn text too', () => {
  const scene = f.lines(f.label('timer.lifecycle'));
  const [spare, points] = [f.style('626172'), f.formatting('706f696e7473', { kind: 'points', precision: 2 })];
  scene.content.styles.push(spare);
  scene.content.externalReferences.push(spare.layout);
  scene.bindings.definitions.push(f.layout({}), points);
  expect(words(scene, f.seen(ready))).toStrictEqual([['Ready']]);
  points.localeId = 'de';
  expect(words(scene, f.seen(ready))).toBe('unavailable');
});

test('S22 English and German numbers in one scene refuse it', () => {
  const score = { operand: { field: 'track.score' }, format: { kind: 'points', precision: 2 } };
  const at = (...locales: string[]) => words(f.lines(...locales.map((localeId) => ({ ...score, localeId }))), f.seen({}, f.track(125000n, [], 0)));
  expect(at('en', 'en')).toStrictEqual([['0.12'], ['0.12']]);
  for (const mixed of [at('en', 'de'), at('de', 'en')]) expect(mixed).toBe('unavailable');
});

test('S23 a number has a full stop in English and a comma in German, all else is the same', () => {
  const clocks = [f.clock('H:MM:SS'), f.clock('H:MM:SS.mmm')];
  const points = (precision: number, field = 'track.score') => [f.amount('points', field, precision)];
  const percent = (precision: number) => f.amount('percent', 'track.progress', precision);
  const at = (score: bigint, targets: bigint[] = [], completed = 0) => f.seen({}, f.track(score, targets, completed));
  const [low, high] = [-(2n ** 63n), 2n ** 63n - 1n];
  const table: [f.Observation, Parameters<typeof f.lines>, string[], string[]][] = [
    [f.seen({ mainMs: 1251n }), clocks, ['0:00:01', '0:00:01.251'], ['0:00:01', '0:00:01,251']],
    [f.seen({ mainMs: 3603600001n }), clocks, ['1001:00:00', '1001:00:00.001'], ['1001:00:00', '1001:00:00,001']],
    [f.seen({ mainMs: high }), clocks, ['2562047788015:12:55', '2562047788015:12:55.807'], ['2562047788015:12:55', '2562047788015:12:55,807']],
    [at(-135000n), points(2), ['-0.14'], ['-0,14']],
    [at(-1n), points(2), ['0.00'], ['0,00']],
    [at(125000n), points(2), ['0.12'], ['0,12']],
    [at(low), points(6), ['-9223372036854.775808'], ['-9223372036854,775808']],
    [at(high), points(6), ['9223372036854.775807'], ['9223372036854,775807']],
    [at(low, [high], 1), points(6, 'track.deficit'), ['18446744073709.551615'], ['18446744073709,551615']],
    [at(1n, [0n, 8n], 1), [percent(0)], ['12%'], ['12%']],
    // The goals have the references 00 and 01; authored text is not a number.
    [at(130n, [90n, 210n], 1), [percent(2), f.description('00', '1.25')], ['33.33%', '1.25'], ['33,33%', '1.25']],
  ];
  for (const [seen, entries, english, german] of table)
    for (const [localeId, expected] of [['en', english], ['de', german]] as const)
      expect(words(f.localized(localeId, ...entries), seen)).toStrictEqual(expected.map((text) => [text]));
  // Compared exactly, before the rounding for display.
  const above = f.localized('de', { ...points(2)[0]!, condition: f.compare('points', 'track.score', 'gt', '120000') });
  expect([shows(above, at(125000n)), words(above, at(125000n))]).toStrictEqual([[true], [['0,12']]]);
});

test('S27 the fifteen German labels, and no German scene without all it can reach and their English base', () => {
  const { en, de } = f.resources.catalogs;
  const messages: Record<string, { forms: object }> = de.messages;
  const expected = {
    'scene.timer.lifecycle.ready': 'Bereit',
    'scene.timer.lifecycle.active': 'Aktiv',
    'scene.timer.lifecycle.finished': 'Beendet',
    'scene.timer.phase.main': 'Hauptzeit',
    'scene.timer.phase.grace': 'Nachfrist',
    'scene.timer.awaiting_confirmation.false': 'Wartet nicht auf Bestätigung',
    'scene.timer.awaiting_confirmation.true': 'Wartet auf Bestätigung',
    'scene.pause.active.false': 'Countdown nicht pausiert',
    'scene.pause.active.true': 'Countdown pausiert',
    'scene.pause.reason.false': 'Nicht wirksam',
    'scene.pause.reason.true': 'Wirksam',
    'scene.track.position.empty': 'Keine Ziele',
    'scene.track.position.before_first': 'Vor dem ersten Ziel',
    'scene.track.position.between_targets': 'Zwischen zwei Zielen',
    'scene.track.position.all_completed': 'Alle Ziele erreicht',
  };
  for (const [id, text] of Object.entries(expected)) expect([id, messages[id]?.forms]).toStrictEqual([id, { text }]);

  const changed = (catalog: typeof en, change: object) => ({ ...catalog, messages: { ...catalog.messages, ...change } });
  const gone = { 'scene.timer.lifecycle.active': undefined };
  for (const shows of [true, false]) {
    const scene = f.localized('de', f.label('timer.lifecycle'));
    if (!shows) scene.content.nodes[0].visibility = f.hidden;
    const look = (catalogs: object) =>
      nodes(f.projectScene(scene, f.seen(ready), { ...f.resources, catalogs: catalogs as typeof f.resources.catalogs }), (node) => [node.shows, node.texts.map((t) => t.text)]);
    expect(look({ en, de })).toStrictEqual([[shows, ['Bereit']]]);
    for (const catalogs of [{ en, de: changed(de, gone) }, { en }, { en: changed(en, gone), de }, { de }]) expect(look(catalogs)).toBe('unavailable');
    expect(look({ en, de: changed(de, { 'scene.timer.phase.main': { forms: { text: 'Another' } } }) })).toStrictEqual([[shows, ['Bereit']]]);
  }
});

test('S28 the target slot shows the next goal, and after the last one its own text', () => {
  const scene = (localeId: string, last = f.slot('remaining')) => {
    const one = (unavailableText: string) => ({ slots: [f.slot('target', { unavailableText })] });
    const interval = { slots: [f.slot('deficit'), f.slot('target'), last] };
    const found = f.closed([f.node('50')], { definitions: [f.layout({ interval, noOrigin: one('wait'), final: one('<b>1.25'), empty: one('none') })] });
    found.bindings.definitions.find((d: { kind: string }) => d.kind === 'Formatting').localeId = localeId;
    return found;
  };
  // After a reversal the score is below every goal, also below the completed ones.
  const at = (completed: number, targets = [1000000n, 2125000n, 4000000n]) => f.seen({}, f.track(750000n, targets, completed));
  for (const [localeId, expected] of [['en', ['0.25', '2.12', '1.38']], ['de', ['0,25', '2,12', '1,38']]] as const)
    expect(bar(scene(localeId), at(1))).toStrictEqual([['interval', { n: 0n, d: 1125000n }, ...expected]]);
  expect(bar(scene('de'), at(0))).toStrictEqual([['noOrigin', null, '1,00']]);
  expect(bar(scene('de'), at(3))).toStrictEqual([['final', null, '<b>1.25']]);
  expect(bar(scene('de'), at(0, []))).toStrictEqual([['empty', null, 'none']]);
  // A second target or an unknown slot in place of `remaining` refuses the scene.
  for (const last of [f.slot('target', { unavailableText: 'other' }), f.slot('score')]) expect(shown(scene('en', last), at(1))).toStrictEqual(refused);
});

test('S29 the other typed conditions at their bounds, each unknown before the Start', () => {
  const third = (operator: string, numerator: string, denominator: string) => f.compare('progress', 'track.progress', operator, { numerator, denominator });
  const scene = f.gated(
    f.compare('duration', 'timer.main', 'lt', '60000'),
    f.compare('duration', 'timer.grace', 'eq', '1251'),
    { kind: 'not', child: f.compare('boolean', 'timer.awaitingConfirmation', 'ne', true) },
    f.compare('position', 'track.position', 'eq', 'between_targets'),
    f.compare('points', 'track.previousTarget', 'le', '90'),
    f.compare('points', 'track.nextTarget', 'gt', '209'),
    f.compare('point-distance', 'track.deficit', 'eq', '0'),
    f.compare('point-distance', 'track.remaining', 'ge', '80'),
    f.every(third('ge', '1', '3'), third('lt', '1', '1')),
  );
  const [T, F, U] = [true, false, null];
  expect(shows(scene, f.seen({}, f.track(130n, [90n, 210n], 1)))).toStrictEqual([F, T, F, T, T, T, T, T, T]);
  expect(shows(scene, f.seen(ready))).toStrictEqual([U, U, U, U, U, U, U, U, U]);
  // Before the first target there is no previous one and no fraction, but a known deficit of zero.
  const waiting = f.seen({ mainMs: 0n, awaitingConfirmation: true }, f.track(45n, [90n], 0));
  expect(shows(scene, waiting)).toStrictEqual([T, T, T, F, U, F, T, F, U]);
});

test('S30 Grace, the remaining points and the progress as texts, with a fallback face or not at all', () => {
  const grace = { ...f.clock('H:MM:SS.mmm'), operand: { field: 'timer.grace' } };
  const scene = f.lines(grace, f.amount('points', 'track.remaining', 6), f.amount('percent', 'track.progress', 6));
  // One micro-point is left: 99.9999999 percent, rounded to six places.
  const seen = f.seen({}, f.track(999999999n, [0n, 1000000000n], 1));
  const expected = ['0:00:01.251', '0.000001', '100.000000%'];
  expect(words(scene, seen)).toStrictEqual(expected.map((text) => [text]));

  const reserve = { ...f.resources.fonts[0]!, resourceId: '72657365727665', family: 'Reserve' };
  const { font } = scene.content.styles[0];
  font.fallback = { ...font.primary, font: { ...font.primary.font, resourceId: reserve.resourceId } };
  scene.content.externalReferences.push(font.fallback.font);
  const look = (...more: (typeof reserve)[]) =>
    nodes(f.projectScene(scene, seen, { ...f.resources, fonts: [...f.resources.fonts, ...more] }), (node) => node.texts.map((t) => [t.text, t.families]));
  expect(look(reserve)).toStrictEqual(expected.map((text) => [[text, ['Scene Body', 'Reserve']]]));
  expect(look()).toBe('unavailable');
});
