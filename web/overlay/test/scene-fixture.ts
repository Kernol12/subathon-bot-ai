// SPDX-License-Identifier: GPL-3.0-or-later
// Closed scenes for the rows S01–S08 and G01–G07 (#1395), put together from the shared records
// by their IDs: sd01, sd02, sd15, sd18 and bt07 of the schema cases, and the frozen example.
// Both suites reach the renderer only through this file.
import frozen from '../../../schemas/http/api-v1/examples/scene-frozen.json' with { type: 'json' };
import records from '../../../tests/schema_validation/fixtures/scene/v1/cases.json' with { type: 'json' };
import type { TimerState } from '../src/wire';

// The renderer does not exist yet: it gives no view and leaves the document as it is.
type Ratio = { n: bigint; d: bigint };
type NodeView = { id: string; shows: boolean | null; opacity: Ratio; texts: { text: string | null }[]; children: NodeView[]; bar: { state: string | null; fraction: Ratio | null } | null };
type Projection = { kind: 'unavailable' } | { kind: 'shown'; nodes: NodeView[] };
type Selected<T> = { known: T } | { unavailable: 'absent' | 'unknown' | 'undisclosed' | 'null' };
type TrackState = { scoreMicro: bigint; targetsMicro: readonly bigint[]; completedCount: number; progress: 'known' | 'unknown' };
type Observation = { timer: Selected<TimerState>; track: Selected<TrackState> };
const projectScene = (_scene: Scene, _seen: Observation, _resources: object): Projection => ({ kind: 'unavailable' });
const drawScene = (_root: Element, _scene: Scene, _seen: Observation, _resources: object, _viewport: object): Projection => ({ kind: 'unavailable' });
export { drawScene, projectScene };
export type { NodeView, Observation, Projection };

// Authored JSON as it arrives: the rows also write records that no type allows.
type Json = any;
export type Scene = { content: Json; bindings: Json };

const bindingsVersion = 'subathon.scene-bindings-conditions-timeline.v1';
const record = (id: string): Json => structuredClone(records.cases.find((entry) => entry.id === id)?.instance);
const all = record('sd15-all-families');
const library = record('bt07-authored-bindings').definitions;

// The synthetic capability of SD01 (scene-document-v1 §9) and one loaded upright 400 face.
export const resources = {
  features: ['example.rectangle.v1'],
  fonts: [{ resourceId: '626f6479', revisionId: '7231', face: 0, slant: 'upright', weight: 400, family: 'Scene Body' }],
};

export const empty = (): Scene => structuredClone({ content: frozen.content, bindings: frozen.bindings });
export const panel = (): Scene => ({ content: record('sd01-shape'), bindings: { version: bindingsVersion, definitions: [] } });
export const unsupportedPanel = (): Scene => {
  const scene = panel();
  const change = records.cases.find((entry) => entry.id === 'sd18-unknown-feature')?.changes?.[0];
  return { ...scene, content: { ...scene.content, requiredFeatures: change?.value } };
};

// Nodes of sd15 by NodeId: 47 group, 41 its panel, 54 timer, 58 text, 50 progress, 49 image.
export const node = (id: string, fields: Json = {}): Json => {
  const found = structuredClone(all.nodes.find((entry: Json) => entry.nodeId === id));
  return { ...found, ...fields, frame: { ...found.frame, ...fields.frame } };
};
export const style = (styleId: string, fields: Json = {}): Json => ({
  ...structuredClone(all.styles.find((entry: Json) => entry.styleId === styleId)),
  ...fields,
});
export const plain = { kind: 'none' };
export const hidden = { kind: 'static-hidden' };
export const ref = (kind: string, resourceId: string) => ({ version: bindingsVersion, kind, resourceId, definitionId: '7231' });
export const definition = (kind: string, resourceId: string, fields: Json) => ({ kind, resourceId, definitionId: '7231', ...fields });
export const formatting = (resourceId: string, format: Json) => definition('Formatting', resourceId, { localeId: 'en', format });
// The progress layout of bt07 with `fields` in place of its own.
export const layout = (fields: Json): Json => {
  const found = structuredClone(library.find((entry: Json) => entry.resourceId === '626172'));
  return { ...found, layout: { ...found.layout, ...fields } };
};
// The remaining slot of bt07, renamed: box, text and format stay unless `fields` gives others.
export const slot = (name: string, fields: Json = {}): Json => ({ ...layout({}).layout.interval.slots[0], slot: name, ...fields });

const references = (value: Json): Json[] =>
  value === null || typeof value !== 'object'
    ? []
    : [...('version' in value && 'resourceId' in value ? [value] : []), ...Object.values(value).flatMap(references)];

// A closed scene: the roots, all nodes under them, and only the styles and definitions they
// use. `definitions` and `styles` come before the records with the same identity.
export function closed(nodes: Json[], { roots = nodes.map((n) => n.nodeId), definitions = [], styles = [], canvas = {} }: Json = {}): Scene {
  const content = record('sd02-empty');
  Object.assign(content.canvas, canvas);
  const known = [...styles, ...all.styles].filter((entry, i, list) => list.findIndex((s) => s.styleId === entry.styleId) === i);
  Object.assign(content, { roots, nodes, styles: known.filter((entry) => nodes.some((n) => n.styleId === entry.styleId)) });
  const direct = references([content.nodes, content.styles]);
  const used = new Map<string, Json>();
  const add = (wanted: Json[]) => {
    for (const { kind, resourceId } of wanted) {
      const found = [...definitions, ...library].find((d) => d.kind === kind && d.resourceId === resourceId);
      if (found === undefined || used.has(kind + resourceId)) continue;
      used.set(kind + resourceId, found);
      add(references(found));
    }
  };
  add(direct);
  const distinct = new Map(direct.map((entry) => [JSON.stringify(entry), entry]));
  content.externalReferences = [...distinct.values()];
  return structuredClone({ content, bindings: { version: bindingsVersion, definitions: [...used.values()] } });
}

// One panel for each condition, in order.
export const gated = (...expressions: Json[]): Scene =>
  closed(
    expressions.map((_, i) => node('41', { nodeId: `a${i}`, attachment: plain, visibility: ref('Condition', `b${i}`) })),
    { definitions: expressions.map((expression, i) => definition('Condition', `b${i}`, { expression })) },
  );
export const compare = (type: string, field: string, operator: string, literal: Json, more: Json = {}): Json => ({
  kind: `comparison-${type}`,
  operand: { field, ...more },
  operator,
  literal,
});
export const every = (...children: Json[]): Json => ({ kind: 'all', children });
export const some = (...children: Json[]): Json => ({ kind: 'any', children });
// scene-case-map.json, paused-grace-condition.
export const pausedGrace = every(compare('phase', 'timer.phase', 'eq', 'Grace'), compare('boolean', 'pause.active', 'eq', true));

const timer: TimerState = { lifecycle: 'active', phase: 'main', mainMs: 60000n, graceMs: 1251n, awaitingConfirmation: false, pauseReasons: [], observedUtcMs: '0' };
// One sample: an active unpaused Main timer and no track, unless `state` and `track` say more.
export const seen = (state: Partial<TimerState> = {}, track: Observation['track'] = { unavailable: 'absent' }): Observation => ({
  timer: { known: { ...timer, ...state } },
  track,
});
// The track of a score and its targets in micro-points, `completed` of them reached.
export const track = (scoreMicro: bigint, targetsMicro: bigint[], completedCount: number, progress: 'known' | 'unknown' = 'known') => ({
  known: { scoreMicro, targetsMicro, completedCount, progress },
});
