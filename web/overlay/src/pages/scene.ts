// SPDX-License-Identifier: GPL-3.0-or-later
// Draws a supplied scene into an element as one SVG. No page uses it yet: the page /overlay/scene
// with its reads is #1404. Only coordinates, sizes and paint become floating point here.
import { projectScene } from '../scene-model';
import type { BarView, Box, Canvas, NodeView, Projection, Resources, Rgba, Scene, Shape, TextView } from '../scene-model';
import type { Observation } from '../scene-values';

type Size = { width: number; height: number };

// Draws `scene` for one observation in place of everything in `root`. Call it again when an input
// changes. A scene that cannot be shown whole, or a face that is not loaded, empties `root`.
export function drawScene(root: Element, scene: Scene, seen: Observation, resources: Resources, viewport: Size): Projection {
  const loaded = [...document.fonts].filter((face) => face.status === 'loaded').map((face) => face.family);
  const ready = resources.fonts.every(({ family }) => loaded.includes(family));
  const bounded = [viewport.width, viewport.height].every((extent) => extent > 0 && extent < Infinity);
  const view: Projection = ready && bounded ? projectScene(scene, seen, resources) : { kind: 'unavailable' };
  root.replaceChildren(...(view.kind === 'shown' ? [surface(scene.content.canvas, view.nodes, viewport)] : []));
  return view;
}

function svg(name: string, attributes: Record<string, string | number>, children: readonly Element[] = []): SVGElement {
  const element = document.createElementNS('http://www.w3.org/2000/svg', name);
  for (const [key, value] of Object.entries(attributes)) element.setAttribute(key, String(value));
  element.append(...children);
  return element;
}
const colour = (rgba: Rgba) => `#${rgba.map((channel) => channel.toString(16).padStart(2, '0')).join('')}`;
// Clips to a rectangle at the local origin. An extent of zero clips everything.
const clipped = (width: string | number, height: string | number, children: readonly Element[]) =>
  svg('svg', { width, height, overflow: 'hidden' }, children);

// The canvas in its viewport (scene-document-v1 §3): one scale for fit and crop, two for stretch.
// The outer box is snapped to whole pixels, so the viewport is clipped exactly inside it.
function surface({ fit, clip, alignX, alignY, ...canvas }: Canvas, nodes: readonly NodeView[], { width, height }: Size): SVGElement {
  const ratios = [width / Number(canvas.width), height / Number(canvas.height)] as const;
  const one = fit === 'crop' ? Math.max(...ratios) : Math.min(...ratios);
  const [x, y] = fit === 'stretch' ? ratios : [one, one];
  const [left, top] = [(width - Number(canvas.width) * x) * Number(alignX), (height - Number(canvas.height) * y) * Number(alignY)];
  const drawn = nodes.flatMap(drawNode);
  const transform = `translate(${left} ${top}) scale(${x} ${y})`;
  const output = clipped(width, height, [
    clipped(width, height, [svg('g', { transform }, clip ? [clipped(canvas.width, canvas.height, drawn)] : drawn)]),
  ]);
  output.style.display = 'block';
  return output;
}

// A node with its subtree: its own clip first, then its opacity on the whole.
function drawNode({ id, frame, clip, shows, opacity, shape, bar, texts, children }: NodeView): SVGElement[] {
  if (shows !== true) return [];
  const own = [...(shape ? [drawShape(shape, frame)] : []), ...(bar ? drawBar(bar) : []), ...texts.flatMap(drawText)];
  const parts = [...own, ...children.flatMap(drawNode)];
  const { x, y, pivotX, pivotY, rotation, scaleX, scaleY } = frame;
  const transform = `translate(${x} ${y}) translate(${pivotX} ${pivotY}) rotate(${rotation}) scale(${scaleX} ${scaleY})
    translate(${-Number(pivotX)} ${-Number(pivotY)})`;
  const attributes = { 'data-node': id, transform, opacity: Number(opacity.n) / Number(opacity.d) };
  return [svg('g', attributes, clip ? [clipped(frame.width, frame.height, parts)] : parts)];
}

function drawShape({ primitive, fill, stroke, cornerRadius, from, to }: Shape, { width, height }: Box): SVGElement {
  const line = stroke ? { stroke: colour(stroke.color), 'stroke-width': stroke.width } : {};
  if (primitive === 'line') return svg('line', { x1: from[0]!, y1: from[1]!, x2: to[0]!, y2: to[1]!, ...line });
  const paint = { fill: fill === 'none' ? fill : colour(fill), ...line };
  if (primitive === 'rectangle') return svg('rect', { width, height, rx: cornerRadius, ry: cornerRadius, ...paint });
  const [x, y] = [Number(width) / 2, Number(height) / 2];
  return svg('ellipse', { cx: x, cy: y, rx: x, ry: y, ...paint });
}

// The track, then the exact fraction of its box. Only an interval without a fraction, or an unknown
// position, has the authored paint for unavailable data; the other states have the track alone.
function drawBar({ state, fraction, look: { box, track, fill, direction, unavailableFill } }: BarView): SVGElement[] {
  const part = (name: string, area: Record<string, string | number>, paint: Rgba) =>
    svg('rect', { 'data-part': name, ...area, fill: colour(paint) });
  const drawn = [part('track', box, track)];
  const unavailable = unavailableFill !== 'none' && (state === null || state === 'interval');
  if (fraction === null) return unavailable ? [...drawn, part('unavailable', box, unavailableFill)] : drawn;
  const [start, extent] = direction.includes('left') ? (['x', 'width'] as const) : (['y', 'height'] as const);
  const length = (Number(box[extent]) * Number(fraction.n)) / Number(fraction.d);
  const offset = Number(box[start]) + (/^(right|bottom)/.test(direction) ? Number(box[extent]) - length : 0);
  return [...drawn, part('fill', { ...box, [start]: offset, [extent]: length }, fill)];
}

// Plain text in its box with its own opacity and clip. The HTML box brings word wrapping; its SVG
// frame is only a place, because one without an extent would hide text that may overflow.
function drawText({ part, text, box, presentation: look, families }: TextView): SVGElement[] {
  if (text === null) return [];
  const { slant, weight } = look.font.primary;
  const area = document.createElement('div');
  area.textContent = text;
  area.style.cssText = `display: flex; flex-direction: column; width: ${Number(box.width)}px; height: ${Number(box.height)}px;
    justify-content: ${{ top: 'flex-start', bottom: 'flex-end' }[look.verticalAlignment] ?? 'center'}; text-align: ${look.horizontalAlignment};
    white-space: ${look.wrapping === 'word' ? 'pre-wrap' : 'pre'}; overflow: ${look.clipToFrame ? 'clip' : look.overflow}; color: ${colour(look.foreground)};
    font: ${slant === 'upright' ? 'normal' : slant} ${weight} ${Number(look.size)}px ${families.map((name) => JSON.stringify(name)).join()};
    font-synthesis: none;`;
  const place = svg('foreignObject', { x: box.x, y: box.y, width: 1, height: 1 }, [area]);
  place.style.overflow = 'visible';
  return [svg('g', { 'data-part': part, opacity: look.opacity }, [place])];
}
