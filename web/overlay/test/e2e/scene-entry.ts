// SPDX-License-Identifier: GPL-3.0-or-later
// The browser side of every G row (#1395), built in memory by scene.spec.ts only. It loads
// the built-in font from its local bytes, draws into #scene and reads the live document back.
// Positions are output pixels from the top left of #scene.
import font from '../../../../assets/fonts/noto-sans/NotoSans-Regular.ttf?inline';
import { drawScene, resources, type Observation, type Scene } from '../scene-fixture';

const face = new FontFace(resources.fonts[0]!.family, Uint8Array.from(atob(font.slice(font.indexOf(',') + 1)), (c) => c.charCodeAt(0)));
document.fonts.add(face);

const root = document.getElementById('scene')!;
const find = (selector: string) => root.querySelector<SVGGraphicsElement>(selector);
const round = (value: number) => Math.round(value * 1000) / 1000;
const origin = () => root.getBoundingClientRect();

const sceneTest = {
  ready: () => face.load().then(() => face.status),
  draw: (scene: Scene, seen: Observation, width = 200, height = 100) => drawScene(root, scene, seen, resources, { width, height }).kind,
  // Where a local point of a node is drawn.
  at(id: string, x: number, y: number) {
    const matrix = find(`[data-node="${id}"]`)?.getScreenCTM();
    if (!matrix) return null;
    const point = new DOMPoint(x, y).matrixTransform(matrix);
    return [round(point.x - origin().x), round(point.y - origin().y)];
  },
  // x, y, width and height of a part, before any clipping.
  box(selector: string) {
    const rect = find(selector)?.getBoundingClientRect();
    return rect ? [rect.x - origin().x, rect.y - origin().y, rect.width, rect.height].map(round) : null;
  },
  // The parts and nodes that are visible at a point, the topmost first.
  hits: (x: number, y: number) =>
    document.elementsFromPoint(origin().x + x, origin().y + y).flatMap((element) => {
      const found = element.closest<SVGElement>('[data-part], [data-node]');
      return found ? [found.dataset['part'] ?? found.dataset['node']] : [];
    }),
  fill: (selector: string) => (find(selector) ? getComputedStyle(find(selector)!).fill : null),
  // Authored CSS from the element's own style: computed values have other names in some browsers.
  css: (selector: string, ...names: string[]) => names.map((name) => find(selector)!.style.getPropertyValue(name)),
  // The opacity layers other than 1 from the scene down to an element.
  layers(selector: string) {
    const found: number[] = [];
    for (let e: Element | null = find(selector); e && e !== root; e = e.parentElement) found.unshift(round(Number(getComputedStyle(e).opacity)));
    return find(selector) ? found.filter((value) => value !== 1) : null;
  },
  words: () => [...root.querySelectorAll('[data-part="text"]')].map((element) => element.textContent),
  family: () => [...root.querySelectorAll('[data-part="text"] div')].map((element) => getComputedStyle(element).fontFamily),
  count: (selector: string) => root.querySelectorAll(selector).length,
  children: () => [...root.children].map((element) => element.localName),
};

declare global {
  interface Window {
    sceneTest: typeof sceneTest;
  }
}
window.sceneTest = sceneTest;
