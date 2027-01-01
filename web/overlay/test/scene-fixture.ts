// SPDX-License-Identifier: GPL-3.0-or-later
// Closed scenes for the S and G rows (#1395), put together from the shared records
// by their IDs: sd01, sd02, sd15, sd18 and bt07 of the schema cases, and the frozen example.
// Both suites reach the renderer only through this file.
import frozen from '../../../schemas/http/api-v1/examples/scene-frozen.json' with { type: 'json' };
import records from '../../../tests/schema_validation/fixtures/scene/v1/cases.json' with { type: 'json' };
import german from '../../../localization/generated/web/de.json' with { type: 'json' };
import english from '../../../localization/generated/web/en.json' with { type: 'json' };
import type { Observation as Reads, Selected } from '../src/scene-values';
import type { TimerState } from '../src/wire';

export { drawScene } from '../src/pages/scene';
export { projectScene, type NodeView, type Projection } from '../src/scene-model';
// One sample, with the exact reference of the milestone that is presented at this moment.
export type Observation = Reads & { presentation: Selected<string> };

// Authored JSON as it arrives: the rows also write records that no type allows.
type Json = any;
export type Scene = { content: Json; bindings: Json };

const bindingsVersion = 'subathon.scene-bindings-conditions-timeline.v1';
const record = (id: string): Json => structuredClone(records.cases.find((entry) => entry.id === id)?.instance);
const all = record('sd15-all-families');
const library = record('bt07-authored-bindings').definitions;

// The synthetic capability of SD01 (scene-document-v1 §9) and one upright 400 face. Every face has
// a family of its own, and scene-entry.ts loads the face under the name given here.
export const resources = {
  features: ['example.rectangle.v1', 'scene.announcement-binding-r2'],
  fonts: [{ resourceId: '626f6479', revisionId: '7231', face: 0, slant: 'upright', weight: 400, family: 'Scene Body' }],
  catalogs: { en: english, de: german },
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

// One text node for each line, in order, every line with a binding and a formatter of its own.
type Line = { operand: Json; format: Json; localeId?: string; unavailableText?: string; condition?: Json };
export const lines = (...entries: Line[]): Scene =>
  closed(
    entries.map(({ condition }, i) =>
      node('58', { nodeId: `d${i}`, content: ref('TextBinding', `d${i}`), ...(condition && { visibility: ref('Condition', `c${i}`) }) }),
    ),
    {
      definitions: entries.flatMap(({ operand, format, localeId = 'en', condition: expression, ...fallback }, i) => [
        definition('TextBinding', `d${i}`, { operand, format: ref('Formatting', `e${i}`), ...fallback }),
        definition('Formatting', `e${i}`, { localeId, format }),
        definition('Condition', `c${i}`, { expression }),
      ]),
    },
  );
export const label = (field: string, more: Json = {}): Line => ({ operand: { field, ...more }, format: { kind: 'catalog-label' } });
// The same lines with one locale for all their formatters.
export const localized = (localeId: string, ...entries: Line[]): Scene => lines(...entries.map((entry) => ({ ...entry, localeId })));
export const clock = (pattern: string): Line => ({ operand: { field: 'timer.main' }, format: { kind: 'duration', pattern } });
export const amount = (kind: 'points' | 'percent', field: string, precision: number): Line => ({ operand: { field }, format: { kind, precision } });
export const target = (field: 'current' | 'deficit', milestoneId: string, precision = 6): Line => ({
  operand: { field: `target.${field}`, milestoneId },
  format: { kind: 'points', precision },
});
export const description = (milestoneId: string, text: string): Line => ({
  operand: { field: 'milestone.description', milestoneId, text },
  format: { kind: 'literal-text' },
});

// An authored text of an announcement layout at (x, y), in the look of bt07.
const banner = library.find((entry: Json) => entry.resourceId === '62616e6e6572');
export const placed = (text: string, x: number, y: number): Json => {
  const { box, presentation } = structuredClone(banner.layout.labels[1]);
  return { text, box: { ...box, x: String(x), y: String(y) }, presentation };
};
export const milestone = (milestoneId: string, ...text: Parameters<typeof placed>) => ({ kind: 'milestone', milestoneId, ...placed(...text) });
// The announcement area of sd15 at the origin with the typed milestone binding (#831), then `others`.
export function area(labels: Json[], unavailableText?: Json, ...others: Json[]): Scene {
  const typed = { version: 'subathon.scene-announcement-binding.v2', contentKind: 'milestone' };
  const id = '616e6e6f756e63656d656e7473';
  const scene = closed([node('4e', { binding: { ...ref('AnnouncementBinding', id), ...typed } }), ...others], {
    definitions: [
      definition('AnnouncementBinding', id, { ...typed, operand: { field: 'announcement.current' } }),
      { ...banner, layout: { kind: 'announcement', labels, ...(unavailableText && { unavailableText }) } },
    ],
  });
  scene.content.requiredFeatures = ['scene.announcement-binding-r2'];
  return scene;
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
const none = { unavailable: 'absent' } as const;
// One sample: an active unpaused Main timer, no track and no presentation, unless the arguments say more.
export const seen = (state: Partial<TimerState> = {}, track: Observation['track'] = none, presentation: Selected<string> = none): Observation => ({
  timer: { known: { ...timer, ...state } },
  track,
  presentation,
});
// The track of a score and its targets in micro-points, `completed` of them reached. The
// milestones have the references 00, 01 … unless `goals` names them.
export const track = (scoreMicro: bigint, targetsMicro: bigint[], completedCount: number, progress: 'known' | 'unknown' = 'known', goals?: string[]) => ({
  known: { scoreMicro, targetsMicro, completedCount, progress, milestoneRefs: goals ?? targetsMicro.map((_, i) => `0${i}`) },
});
