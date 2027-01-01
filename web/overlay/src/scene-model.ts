// SPDX-License-Identifier: GPL-3.0-or-later
// A frozen scene for one observation: resolves every node, style and definition by its exact
// identity and projects what each node shows, as plain data without a document. Anything this
// renderer does not support refuses the whole scene, also in hidden nodes and in branches that
// are not selected (scene-document-v1 §§2–5, overlay scenes §4).
// The caller guarantees: the checked bytes, length, digest and full schemas; every limit of bytes,
// owned sizes and reference totals, each repeated use counted, and the other aggregate limits; a
// direct reference index that agrees with the exact transitive closure; authored ratio literals in
// lowest terms; one coherent admitted observation; checked features, resources, rights and fonts,
// each loaded face under a family name of its own.
import { difference, evaluate, format, observe, radixes, read, refuse } from './scene-values';
import type { Catalogs, Expression, Formatting, Observation, Operand, Ratio } from './scene-values';

// The supported records of schemas/scene/v1. Where several kinds share a type here, a record has
// the members of its own kind only, so the code looks at the kind, family or role first.
export type Ref = { kind: string; version: string; resourceId: string; definitionId: string; revisionId: string; contentKind?: string };
export type Rgba = readonly number[];
export type Box = Record<'x' | 'y' | 'width' | 'height', string>;
export type Frame = Box & Record<'pivotX' | 'pivotY' | 'scaleX' | 'scaleY' | 'rotation', string>;
type Face = { font: Ref; face: number; slant: string; weight: number };
type Alignment = Record<'horizontalAlignment' | 'verticalAlignment' | 'wrapping' | 'overflow', string>;
type FontUse = { primary: Face; fallback: 'none' | Face };
export type Presentation = Alignment & { opacity: string; clipToFrame: boolean; foreground: Rgba; size: string; font: FontUse };
type Stroked = { stroke?: { color: Rgba; width: string }; from: readonly string[]; to: readonly string[] };
export type Shape = Stroked & { primitive: string; fill: 'none' | Rgba; cornerRadius: string };
type Style = { role: string; styleId: string; layout: Ref } & Presentation & Shape;
type Source = { binding: Ref; content: Ref & { text: string }; children: readonly string[]; attachment: Ref; visibility: Ref };
type Node = { family: string; variant?: string; nodeId: string; styleId: string; frame: Frame; animations: readonly unknown[] } & Source;
type Placed = { text: string; box: Box; presentation: Presentation };
type State = { text?: Placed; slots: readonly (Placed & { slot: string; format: Ref; unavailableText?: string })[] };
export type Bar = { box: Box; track: Rgba; fill: Rgba; direction: string; unavailableFill: 'none' | Rgba };
type Announcement = { labels: readonly (Placed & { kind: string; milestoneId: string })[]; unavailableText?: Placed };
type Layout = Record<'interval' | 'noOrigin' | 'empty' | 'final', State> & { kind: string; bar: Bar } & Announcement;
type Identity = Pick<Ref, 'kind' | 'resourceId' | 'definitionId'> & { version?: string; contentKind?: string };
type Payload = { operand: Operand; opacity: Operand; expression: Expression; layout: Layout; localeId: string; unavailableText?: string };
type Definition = Identity & Payload & { format: Ref & Formatting['format'] };
export type Canvas = { width: string; height: string; fit: string; alignX: string; alignY: string; clip: boolean };
type Records = { nodes: readonly Node[]; styles: readonly Style[]; mediaAttachments: readonly unknown[] };
type Lists = Record<'intendedOutputs' | 'requiredFeatures' | 'roots', readonly string[]>;
type Content = { modelVersion: string; canvas: Canvas } & Records & Lists;
export type Scene = { content: Content; bindings: { version: string; definitions: readonly Definition[] } };
// What the caller resolved: the features it admits beyond the plain v1 records, the loaded faces,
// each under the family name of its own FontFace, and the catalogs of the built-in labels.
export type Font = { resourceId: string; revisionId: string; face: number; slant: string; weight: number; family: string };
export type Resources = { features: readonly string[]; fonts: readonly Font[]; catalogs: Catalogs };

export type TextView = { part: string; text: string | null; box: Box; presentation: Presentation; families: string[] };
// `state` is null while the position is unknown, `fraction` is null without a numeric fill.
export type BarView = { state: string | null; fraction: Ratio | null; look: Bar };
// Only `shows` true is drawn; null is an unknown condition. `opacity` belongs to the whole node.
type Drawing = { shape: Shape | null; bar: BarView | null; texts: TextView[]; children: NodeView[] };
export type NodeView = { id: string; frame: Frame; clip: boolean; shows: boolean | null; opacity: Ratio } & Drawing;
export type Projection = { kind: 'unavailable' } | { kind: 'shown'; nodes: NodeView[] };

const bindingsVersion = 'subathon.scene-bindings-conditions-timeline.v1';
// The typed announcement binding and the feature that a scene with one must require (#831).
const announcementVersion = 'subathon.scene-announcement-binding.v2';
const announcementFeature = 'scene.announcement-binding-r2';
// The slots of a progress layout with the operand that each one shows.
const slotFields = new Map([['deficit', 'track.deficit'], ['remaining', 'track.remaining'], ['target', 'track.nextTarget']]);
const states = { empty: 'empty', before_first: 'noOrigin', between_targets: 'interval', all_completed: 'final' } as const;

// An authored decimal as an exact ratio.
function decimal(text: string): Ratio {
  const [whole = '', places = ''] = text.split('.');
  return { n: BigInt(whole + places), d: 10n ** BigInt(places.length) };
}

const key = ({ kind, resourceId, definitionId }: Identity) => `${kind} ${resourceId} ${definitionId}`;
// Entries by identity; more entries than the limit or a repeated identity are refused.
function index<T>(entries: readonly T[], limit: number, identity: (entry: T) => string): Map<string, T> {
  const found = new Map(entries.slice(0, limit).map((entry) => [identity(entry), entry]));
  return found.size === entries.length ? found : refuse('identities');
}

export function projectScene(scene: Scene, seen: Observation, resources: Resources): Projection {
  try {
    return { kind: 'shown', nodes: project(scene, seen, resources) };
  } catch {
    return { kind: 'unavailable' }; // refused, or a record of another shape
  }
}

function project({ content, bindings }: Scene, seen: Observation, { features, fonts, catalogs }: Resources): NodeView[] {
  if (content.modelVersion !== 'subathon.scene-document.v1' || bindings.version !== bindingsVersion) refuse('version');
  if (!content.intendedOutputs.includes('browser') || content.mediaAttachments.length > 0) refuse('output');
  if (content.requiredFeatures.length > 256 || !content.requiredFeatures.every((id) => features.includes(id))) refuse('feature');
  const nodes = index(content.nodes, 4096, (node) => node.nodeId);
  const styles = index(content.styles, 4096, (style) => style.styleId);
  const definitions = index(bindings.definitions, 32768, key);
  // One supported locale for all formatters, also where nothing is drawn (scene-formatter-locale-v1 §1).
  const locales = new Set(bindings.definitions.filter(({ kind }) => kind === 'Formatting').map(({ localeId }) => localeId));
  if (locales.size > 1 || ![...locales].every((localeId) => radixes.has(localeId))) refuse('locale');
  const values = observe(seen);

  // Each condition is evaluated once, however many nodes use it.
  const total = { nodes: 0 };
  const expressions = bindings.definitions.filter(({ kind }) => kind === 'Condition');
  const conditions = new Map(expressions.map((found) => [found, evaluate(found.expression, values, { nodes: 0, total })]));

  const resolve = (ref: Ref, kind: string) =>
    (ref.kind === kind && ref.version === bindingsVersion && definitions.get(key(ref))) || refuse('reference');
  const family = ({ font, ...face }: Face) => {
    const wanted = { ...face, resourceId: font.resourceId, revisionId: font.revisionId };
    if (font.kind !== 'Font' || font.version !== 'subathon.scene-assets-packages.v1') refuse('font');
    return (fonts.find((known) => Object.entries(wanted).every(([name, value]) => known[name as keyof Font] === value)) ?? refuse('font')).family;
  };
  const place = (part: string, text: string | null, box: Box, presentation: Presentation): TextView => {
    const { primary, fallback } = presentation.font;
    return { part, text, box, presentation, families: [primary, ...(fallback === 'none' ? [] : [fallback])].map(family) };
  };
  const bound = (operand: Operand, { format: ref, unavailableText = null }: { format: Ref; unavailableText?: string | null }) =>
    format(operand, resolve(ref, 'Formatting'), values, catalogs) ?? unavailableText;

  // The state text, then the slots in array order (README of schemas/scene, 1395.16), each at most once.
  const layoutTexts = ({ text, slots }: State) => {
    index(slots, slotFields.size, ({ slot }) => slot);
    const placed = slots.map((slot) => place(slot.slot, bound({ field: slotFields.get(slot.slot) ?? refuse('slot') }, slot), slot.box, slot.presentation));
    return text ? [place('text', text.text, text.box, text.presentation), ...placed] : placed;
  };
  const progressBar = (layout: Layout) => {
    if (layout.kind !== 'progress') refuse('layout');
    const texts = new Map(Object.values(states).map((state) => [state, layoutTexts(layout[state])]));
    const [position, progress] = ['track.position', 'track.progress'].map((field) => read({ field }, values).value);
    const state = 'known' in position! ? states[position.known as keyof typeof states] : null;
    const fraction = 'known' in progress! ? (progress.known as Ratio) : null;
    return { bar: { state, fraction, look: layout.bar }, texts: (state && texts.get(state)) ?? [] };
  };

  // The labels of the milestone that is on show, in array order so that a later one covers an
  // earlier one, or else the authored fallback. Each layout is resolved once, with every face in it.
  const presented = 'known' in seen.presentation ? seen.presentation.known : null;
  const announcement = ({ labels, unavailableText }: Layout) => {
    const view = ({ text, box, presentation }: Placed) => place('text', text, box, presentation);
    const fallback = unavailableText ? [view(unavailableText)] : [];
    const placed = labels.map((label) => ({ current: label.kind === 'milestone' && label.milestoneId === presented, text: view(label) }));
    const current = placed.filter((label) => label.current).map(({ text }) => text);
    return current.length > 0 ? current : fallback;
  };
  const layouts = bindings.definitions.filter(({ kind }) => kind === 'PresentationLayout').map(({ layout }) => layout);
  const announcements = new Map(layouts.filter(({ kind }) => kind === 'announcement').map((layout) => [layout, announcement(layout)]));
  // Both sides of the binding must be typed for milestones; the untyped one of v1 is refused.
  const typed = ({ kind, version, contentKind }: Identity) =>
    kind === 'AnnouncementBinding' && version === announcementVersion && contentKind === 'milestone';
  const announced = (binding: Ref) => {
    const found = definitions.get(key(binding)) ?? refuse('reference');
    return typed(binding) && typed(found) && found.operand.field === 'announcement.current' && content.requiredFeatures.includes(announcementFeature);
  };

  // What a node draws itself. The style must have the role of its family.
  function own(node: Node, style: Style, depth: number): Partial<Drawing> {
    const { family, variant, binding, content, frame } = node;
    if ((family === 'timer' || family === 'text') && style.role === 'text') {
      const literal = family === 'text' && content.kind === 'literal';
      const source = literal ? null : family === 'timer' ? resolve(binding, 'TimerBinding') : resolve(content, 'TextBinding');
      const text = source ? bound(source.operand, source) : content.text;
      // The opacity of the style belongs to the node.
      return { texts: [place('text', text, { ...frame, x: '0', y: '0' }, { ...style, opacity: '1' })] };
    }
    if (family === 'progress-bar' && style.role === family && resolve(binding, 'ProgressBinding'))
      return progressBar(resolve(style.layout, 'PresentationLayout').layout);
    if (family === 'announcement-area' && style.role === family && announced(binding))
      return { texts: announcements.get(resolve(style.layout, 'PresentationLayout').layout) ?? refuse('layout') };
    if (family !== 'shape-group' || style.role !== variant) return refuse('family');
    if (variant === 'group') return { children: walk(node.children, depth + 1) };
    // A corner radius is at most half of the smaller extent and is never made to fit.
    const { n, d } = decimal(style.primitive === 'rectangle' ? style.cornerRadius : '0');
    const fits = [frame.width, frame.height].every((extent) => difference({ n: 2n * n, d }, decimal(extent)) <= 0n);
    return fits ? { shape: style } : refuse('radius');
  }

  const placed = new Set<string>();
  function walk(ids: readonly string[], depth: number): NodeView[] {
    return ids.map((id) => {
      const node = nodes.get(id) ?? refuse('node');
      const { styleId, visibility, attachment, animations } = node;
      const style = styles.get(styleId) ?? refuse('style');
      if (placed.has(id) || depth > 64 || animations.length > 0) refuse('placement');
      placed.add(id);
      const fixed = visibility.kind.startsWith('static-');
      const shows = fixed ? visibility.kind === 'static-visible' : conditions.get(resolve(visibility, 'Condition'))!;
      const attached = attachment.kind !== 'none' && read(resolve(attachment, 'ElementBindings').opacity, values).value;
      const opacity = attached && 'known' in attached ? (attached.known as Ratio) : decimal(style.opacity);
      const base = { id, frame: node.frame, clip: style.clipToFrame, shows, opacity, shape: null, bar: null, texts: [], children: [] };
      return { ...base, ...own(node, style, depth) };
    });
  }
  const views = walk(content.roots, 1);
  return placed.size === nodes.size ? views : refuse('orphan');
}
