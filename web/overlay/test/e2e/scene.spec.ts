// SPDX-License-Identifier: GPL-3.0-or-later
// Rows G01–G14 (#1395): a supplied scene drawn into a live document. The expected positions come
// from tests/fixtures/render/v1 (geometry-timing.md, scene-case-map.json) or are worked out by
// hand. Vite builds scene-entry.ts in memory; no page of output/ is involved and nothing is served.
import { expect, test, type Page } from '@playwright/test';
import { build, type Rolldown } from 'vite';
import * as f from '../scene-fixture';

let code = '';
test.beforeAll(async () => {
  const built = await build({
    configFile: false,
    logLevel: 'error',
    build: { write: false, minify: false, rolldownOptions: { input: 'test/e2e/scene-entry.ts', output: { format: 'iife' } } },
  });
  code = (built as Rolldown.RolldownOutput).output[0].code;
});

// Mounts a document whose scene element still holds an older child. `ask` calls one function
// of scene-entry.ts; `draw` draws a scene and gives 'shown' or 'unavailable'.
async function open(page: Page) {
  const requests: string[] = [];
  page.on('request', (request) => requests.push(request.url()));
  await page.setContent('<!doctype html><div id="scene" style="position: absolute; left: 40px; top: 30px"><p>old</p></div>');
  await page.addScriptTag({ content: code });
  type Api = Window['sceneTest'];
  const ask = <K extends keyof Api>(name: K, ...args: unknown[]) =>
    page.evaluate(([key, values]) => (window.sceneTest[key as keyof Api] as (...a: unknown[]) => unknown)(...values), [name, args] as const);
  expect(await ask('ready')).toBe('loaded');
  const draw = (scene: f.Scene, seen = f.seen(), ...viewport: number[]) => ask('draw', scene, seen, ...viewport);
  return { ask, draw, requests };
}

const red = [255, 0, 0, 255];
const blue = [0, 0, 255, 255];
const at = (score: bigint, progress: 'known' | 'unknown' = 'known') => f.seen({}, f.track(score, [90n, 210n], 1, progress));

test('G01 fit, crop and stretch place and clip the same panel', async ({ page }) => {
  const { ask, draw } = await open(page);
  // scene-case-map.json, resize-*: local (60,10) of the panel is the design point (40,20).
  const sized = (fit: string) => {
    const scene = f.panel();
    Object.assign(scene.content.canvas, { fit, alignX: '0.25', alignY: '0.75' });
    Object.assign(scene.content.nodes[0].frame, { x: '-20', y: '10', width: '60', height: '20' });
    return scene;
  };
  for (const [fit, point, end] of [
    ['aspect-fit', [30, 71.25], 30],
    ['crop', [22.5, 30], 22.5],
    ['stretch', [30, 30], 30],
  ] as const) {
    await draw(sized(fit), f.seen(), 150, 150);
    expect(await ask('at', '41', 60, 10)).toStrictEqual(point);
    const visible = [-0.2, 0.2, end - 0.2, end + 0.2].map((x) => ask('hits', x, point[1]));
    expect(await Promise.all(visible)).toStrictEqual([[], ['41'], ['41'], []]);
  }
  await draw(sized('aspect-fit'), f.seen(), 300, 100);
  expect(await ask('at', '41', 60, 10)).toStrictEqual([65, 20]);
  // The canvas begins at 25 and clips the panel, which begins at 5.
  expect([await ask('hits', 24.8, 20), await ask('hits', 25.2, 20)]).toStrictEqual([[], ['41']]);
});

test('G02 nested transforms, sibling order, lines, reflection and zero scale', async ({ page }) => {
  const { ask, draw } = await open(page);
  const child = f.node('41', { attachment: f.plain, frame: { x: '10', y: '20', pivotX: '2', pivotY: '1', scaleX: '2', rotation: '90' } });
  const nested = (frame: object) => f.closed([f.node('47', { attachment: f.plain, frame }), child], { roots: ['47'] });
  for (const [frame, point] of [
    [{}, [12, 23]],
    [{ x: '100', y: '50', scaleX: '2' }, [124, 73]],
    [{ x: '100', y: '50', scaleX: '2', width: '7' }, [124, 73]],
  ]) {
    await draw(nested(frame as object));
    expect(await ask('at', '41', 3, 1)).toStrictEqual(point);
  }
  const shape = (nodeId: string, styleId: string, frame: object) => f.node('41', { nodeId, styleId, attachment: f.plain, frame });
  const paint = f.style('7061696e74');
  const ends = { primitive: 'line', from: ['1', '2'], to: ['5', '8'], stroke: { color: red, width: '1' } };
  const { fill: _fill, cornerRadius: _radius, ...common } = paint;
  await draw(
    f.closed(
      [
        shape('a1', 'b1', { x: '20' }),
        shape('a2', 'b2', { x: '20' }),
        shape('a3', 'b3', {}),
        shape('a4', 'b1', { scaleX: '-1' }),
        shape('a5', 'b1', { scaleX: '0' }),
      ],
      {
        styles: [
          { ...paint, styleId: 'b1', fill: blue },
          { ...common, styleId: 'b2', primitive: 'ellipse', fill: red },
          { ...common, styleId: 'b3', ...ends },
        ],
      },
    ),
  );
  expect(await ask('hits', 70, 20)).toStrictEqual(['a2', 'a1']);
  expect(await ask('hits', 21, 1)).toStrictEqual(['a1']);
  expect([await ask('fill', '[data-node="a2"] > *'), await ask('fill', '[data-node="a1"] > *')]).toStrictEqual(['rgb(255, 0, 0)', 'rgb(0, 0, 255)']);
  // The box spans both endpoints, and the two hits tell its diagonal.
  expect(await ask('box', '[data-node="a3"] > *')).toStrictEqual([1, 2, 4, 6]);
  expect([await ask('hits', 1.4, 2.6), await ask('hits', 4.6, 2.6)]).toStrictEqual([['a3'], []]);
  expect([await ask('at', 'a4', 3, 0), await ask('at', 'a5', 3, 0)]).toStrictEqual([[-3, 0], [0, 0]]);
});

test('G03 the bar and the attached opacity follow the exact fraction', async ({ page }) => {
  const { ask, draw } = await open(page);
  const scene = (fields = {}) => f.closed([f.node('47'), f.node('41'), f.node('50')], { roots: ['47', '50'], definitions: [f.layout(fields)] });
  const look = async () => {
    const boxes = await Promise.all(['track', 'fill', 'unavailable'].map((part) => ask('box', `[data-part="${part}"]`)));
    return [...boxes, await ask('layers', '[data-node="47"]'), await ask('layers', '[data-node="41"]')];
  };
  const whole = [12, 32, 76, 6];
  await draw(scene(), at(130n));
  expect(await look()).toStrictEqual([whole, [12, 32, 25.333, 6], null, [0.333], [0.333, 0.333]]);
  await draw(scene(), at(72n));
  // Chromium gives a bar of length 0 no place of its own, so only its width counts.
  const [track, fill, ...rest] = await look();
  expect([track, (fill as number[])[2], ...rest]).toStrictEqual([whole, 0, null, [0], [0, 0]]);
  await draw(scene(), at(130n, 'unknown'));
  expect(await look()).toStrictEqual([whole, null, whole, [], []]);
  expect(await ask('fill', '[data-part="unavailable"]')).toBe('rgb(142, 144, 160)');
  const { bar } = f.layout({}).layout;
  await draw(scene({ bar: { ...bar, unavailableFill: 'none' } }), at(130n, 'unknown'));
  expect(await look()).toStrictEqual([whole, null, null, [], []]);
});

test('G04 four directions, then track, fill, state text and slots from back to front', async ({ page }) => {
  const { ask, draw } = await open(page);
  const { bar, interval } = f.layout({}).layout;
  const scene = (fields: object, styles: object[] = []) => f.closed([f.node('50')], { definitions: [f.layout(fields)], styles });
  for (const [direction, fill] of [
    ['left-to-right', [12, 32, 38, 6]],
    ['right-to-left', [50, 32, 38, 6]],
    ['top-to-bottom', [12, 32, 76, 3]],
    ['bottom-to-top', [12, 35, 76, 3]],
  ]) {
    await draw(scene({ bar: { ...bar, direction } }), at(150n));
    expect(await ask('box', '[data-part="fill"]')).toStrictEqual(fill);
  }
  // The three texts share the box [12,42] × [30,40]; the fill goes on to 50.
  const box = { x: '12', y: '30', width: '30', height: '10' };
  const texts = (clip: object) => {
    const presentation = { ...interval.slots[0].presentation, opacity: '0.5', wrapping: 'none', ...clip };
    const state = { text: { text: 'WWWWWWWW', box, presentation }, slots: [f.slot('remaining', { box, presentation }), f.slot('deficit', { box, presentation })] };
    return scene({ interval: state }, [f.style('626172', { opacity: '0.5' })]);
  };
  // What is painted right of that box, where only text that is not clipped can change it.
  const beside = async () => (await page.screenshot({ clip: { x: 40 + 43, y: 30 + 20, width: 60, height: 30 } })).toString('base64');
  await draw(scene({ interval: { slots: [] } }, [f.style('626172', { opacity: '0.5' })]), at(150n));
  const bare = await beside();
  await draw(texts({ clipToFrame: true, overflow: 'visible' }), at(150n));
  expect(await ask('hits', 20, 35)).toStrictEqual(['deficit', 'remaining', 'text', 'fill', 'track']);
  expect((await beside()) === bare).toBe(true);
  // Opaque ink of one text alone: 0.5 of its own × 0.5 of the node = 0.25.
  for (const part of ['text', 'remaining', 'deficit']) expect(await ask('layers', `[data-part="${part}"]`)).toStrictEqual([0.5, 0.5]);
  expect(await ask('layers', '[data-part="fill"]')).toStrictEqual([0.5]);
  await draw(texts({ clipToFrame: false, overflow: 'visible' }), at(150n));
  expect((await beside()) === bare).toBe(false);
});

test('G05 authored text stays text, hidden nodes are absent and a known zero is shown', async ({ page }) => {
  const { ask, draw, requests } = await open(page);
  const markup = '<img src="https://overlay.test/x.png">';
  const scene = f.closed(
    [
      f.node('58', { content: { kind: 'literal', text: '<b>&' } }),
      f.node('54', { binding: f.ref('TimerBinding', 'aa') }),
      f.node('47', { visibility: f.hidden }),
      f.node('41'),
      f.node('58', { nodeId: '59', content: f.ref('TextBinding', 'ab') }),
    ],
    {
      roots: ['58', '54', '47', '59'],
      definitions: [
        f.definition('TimerBinding', 'aa', { operand: { field: 'timer.main' }, format: f.ref('Formatting', '6475726174696f6e'), unavailableText: markup }),
        f.definition('TextBinding', 'ab', { operand: { field: 'track.score' }, format: f.ref('Formatting', '706f696e7473') }),
      ],
    },
  );
  await draw(scene, f.seen({ lifecycle: 'ready', phase: null, mainMs: null, graceMs: null }, f.track(0n, [], 0)));
  expect(await ask('words')).toStrictEqual(['<b>&', markup, '0.00']);
  expect([await ask('count', 'b, img'), await ask('count', '[data-node="47"], [data-node="41"]'), requests]).toStrictEqual([0, 0, []]);
});

test('G06 the grace timer in its loaded face, and no scene without that face', async ({ page }) => {
  const { ask, draw } = await open(page);
  const scene = f.closed([f.node('54', { visibility: f.ref('Condition', 'ac'), binding: f.ref('TimerBinding', 'aa') })], {
    definitions: [
      f.definition('Condition', 'ac', { expression: f.pausedGrace }),
      f.definition('TimerBinding', 'aa', { operand: { field: 'timer.grace' }, format: f.ref('Formatting', '6475726174696f6e') }),
    ],
  });
  await draw(scene, f.seen({ phase: 'grace', mainMs: 0n, graceMs: 2300n, pauseReasons: ['manual'] }));
  expect(await ask('words')).toStrictEqual(['0:00:02.300']);
  expect(await ask('family')).toStrictEqual(['"Scene Body"']);
  expect(await draw(scene)).toBe('shown');
  expect(await ask('words')).toStrictEqual([]);
  scene.content.styles[0].font.primary.weight = 700;
  expect(await draw(scene)).toBe('unavailable');
  expect(await ask('children')).toStrictEqual([]);
});

test('G07 each drawing replaces the last one whole, a refusal leaves nothing', async ({ page }) => {
  const { ask, draw } = await open(page);
  await draw(f.empty());
  expect([await ask('children'), await ask('count', '[data-node]')]).toStrictEqual([['svg'], 0]);
  expect(await draw(f.panel())).toBe('shown');
  expect([await ask('children'), await ask('box', '[data-node="41"] > *')]).toStrictEqual([['svg'], [0, 0, 100, 40]]);
  const mixed = f.closed([f.node('41', { attachment: f.plain }), f.node('49', { visibility: { kind: 'static-visible' }, animations: [] })]);
  expect(await draw(mixed)).toBe('unavailable');
  expect(await ask('children')).toStrictEqual([]);
});

test('G08 a catalog label follows the timer, a description stays authored text', async ({ page }) => {
  const { ask, draw, requests } = await open(page);
  const scene = f.lines(f.label('timer.phase'), f.description('41', 'Grüße <b>&'));
  for (const [phase, text] of [['main', 'Main time'], ['grace', 'Grace period']] as const) {
    await draw(scene, f.seen({ phase, mainMs: phase === 'main' ? 60000n : 0n }, f.track(0n, [90n], 0, 'known', ['41'])));
    expect(await ask('words')).toStrictEqual([text, 'Grüße <b>&']);
    expect([await ask('count', 'b'), requests]).toStrictEqual([0, []]);
  }
});

test('G09 an announcement at its place, its fallback in the gap, and nothing of an unsupported area', async ({ page }) => {
  const { ask, draw } = await open(page);
  const panel = f.node('41', { attachment: f.plain, frame: { x: '100' } });
  const area = (fallback?: object) => f.area([f.milestone('42', 'B', 7, 9)], fallback, panel);
  const [now, gap] = [f.seen({}, undefined, { known: '42' }), f.seen()];
  // The words, the place of their box and how many panels are drawn.
  const look = async () => {
    const box = (await ask('box', '[data-part="text"] div')) as number[] | null;
    return [await ask('words'), box?.slice(0, 2), await ask('count', '[data-node="41"]')];
  };
  const markup = area(f.placed('<i>&', 17, 19));
  await draw(markup, now);
  expect(await look()).toStrictEqual([['B'], [7, 9], 1]);
  await draw(markup, gap);
  expect([...(await look()), await ask('count', 'i')]).toStrictEqual([['<i>&'], [17, 19], 1, 0]);
  await draw(area(), gap);
  expect(await look()).toStrictEqual([[], undefined, 1]);
  const event = area();
  event.content.nodes[0].visibility = f.hidden;
  expect(await draw(event, now)).toBe('shown');
  expect(await look()).toStrictEqual([[], undefined, 1]);
  await draw(area(), now);
  expect(await look()).toStrictEqual([['B'], [7, 9], 1]);
  event.content.nodes[0].binding.contentKind = 'event';
  expect(await draw(event, now)).toBe('unavailable');
  expect(await ask('children')).toStrictEqual([]);
});

test('G10 one scene in English, in German and in English again, and nothing of a mixture', async ({ page }) => {
  const { ask, draw, requests } = await open(page);
  const scene = (localeId: string) =>
    f.localized(localeId, f.label('timer.lifecycle'), f.clock('H:MM:SS.mmm'), f.amount('points', 'track.score', 2), f.description('41', '<b>1.25'));
  const seen = f.seen({ mainMs: 1251n }, f.track(1234500000n, [90n], 1, 'known', ['41']));
  const [english, german] = [['Active', '0:00:01.251', '1234.50', '<b>1.25'], ['Aktiv', '0:00:01,251', '1234,50', '<b>1.25']];
  for (const [localeId, expected] of [['en', english], ['de', german], ['en', english]] as const) {
    await draw(scene(localeId), seen);
    expect(await ask('words')).toStrictEqual(expected);
    expect([await ask('count', 'b'), requests]).toStrictEqual([0, []]);
  }
  const mixture = scene('en');
  mixture.bindings.definitions.find((d: { kind: string }) => d.kind === 'Formatting').localeId = 'de';
  expect(await draw(mixture, seen)).toBe('unavailable');
  expect(await ask('children')).toStrictEqual([]);
});

test('G11 the target slot follows a changed next goal and is gone with it', async ({ page }) => {
  const { ask, draw, requests } = await open(page);
  const state = { slots: [f.slot('target')] };
  const scene = f.closed([f.node('50')], { definitions: [f.layout({ interval: state, final: state })] });
  const draws: [bigint[], string[]][] = [
    [[1000000n, 2000000n], ['2.00']],
    [[1000000n, 3250000n], ['3.25']],
    [[1000000n], []],
  ];
  for (const [targets, expected] of draws) {
    expect(await draw(scene, f.seen({}, f.track(1500000n, targets, 1)))).toBe('shown');
    expect(await page.locator('#scene [data-part="target"]').allTextContents()).toStrictEqual(expected);
    expect([await ask('count', '[data-part="track"]'), requests]).toStrictEqual([1, []]);
  }
});

test('G12 a rounded border under a narrow group, three text styles, and no radius above the half', async ({ page }) => {
  const { ask, draw } = await open(page);
  const scene = (clipToFrame = false, cornerRadius = '20', look = {}) =>
    f.closed(
      [
        f.node('47', { attachment: f.plain, frame: { width: '50' } }),
        f.node('41', { attachment: f.plain }),
        f.node('58', { content: { kind: 'literal', text: 'Label' }, frame: { y: '50' } }),
      ],
      {
        roots: ['47', '58'],
        styles: [
          f.style('67726f7570', { clipToFrame }),
          f.style('7061696e74', { fill: 'none', stroke: { color: red, width: '2' }, cornerRadius }),
          f.style('74657874', { size: '18', foreground: blue, ...look }),
        ],
      },
    );
  // On the left border, in the cut corner, inside without a fill, and on the top border beyond the group.
  const border = async () => {
    const found = await Promise.all([[0.5, 20], [1, 1], [25, 20], [75, 0.5]].map(([x, y]) => ask('hits', x, y)));
    return found.map((hits) => (hits as string[]).includes('41'));
  };
  await draw(scene());
  expect(await border()).toStrictEqual([true, false, false, true]);
  const paint = page.locator('#scene [data-node="41"] > *').evaluate((rect) => [getComputedStyle(rect).stroke, getComputedStyle(rect).fill]);
  expect(await paint).toStrictEqual(['rgb(255, 0, 0)', 'none']);
  await draw(scene(true));
  expect(await border()).toStrictEqual([true, false, false, false]);
  for (const [horizontalAlignment, verticalAlignment, wrapping, overflow, ...expected] of [
    ['start', 'top', 'word', 'clip', 'start', 'flex-start', 'pre-wrap', 'clip'],
    ['center', 'center', 'none', 'visible', 'center', 'center', 'pre', 'visible'],
    ['end', 'bottom', 'word', 'clip', 'end', 'flex-end', 'pre-wrap', 'clip'],
  ]) {
    await draw(scene(false, '20', { horizontalAlignment, verticalAlignment, wrapping, overflow }));
    const css = await ask('css', '[data-node="58"] div', 'text-align', 'justify-content', 'white-space', 'overflow', 'font-size', 'color');
    expect(css).toStrictEqual([...expected, '18px', 'rgb(0, 0, 255)']);
  }
  expect(await draw(scene(false, '20.1'))).toBe('unavailable');
  expect(await ask('children')).toStrictEqual([]);
  // An unknown position draws nothing, a known empty track does.
  const empty = f.gated(f.compare('position', 'track.position', 'eq', 'empty'));
  for (const [track, panels] of [[undefined, 0], [f.track(0n, [], 0), 1]] as const) {
    expect(await draw(empty, f.seen({}, track))).toBe('shown');
    expect(await ask('count', '[data-node]')).toBe(panels);
  }
});

test('G13 a bar without progress has its track alone and the opacity of its style', async ({ page }) => {
  const { ask, draw } = await open(page);
  const bar = f.node('50', { attachment: f.node('41').attachment });
  const scene = f.closed([bar], { styles: [f.style('626172', { opacity: '0.6' })], definitions: [f.layout({})] });
  const look = async (track: f.Observation['track']) => {
    await draw(scene, f.seen({}, track));
    const parts = await page.locator('#scene [data-part]').evaluateAll((found) => found.map((part) => part.getAttribute('data-part')));
    return [parts, await ask('layers', '[data-node="50"]')];
  };
  const width = async () => ((await ask('box', '[data-part="fill"]')) as number[])[2];
  const interval = (score: bigint) => f.track(score, [90n, 210n], 1);
  const filled = ['track', 'fill', 'remaining'];
  expect([await look(interval(130n)), await width()]).toStrictEqual([[filled, [0.333]], 25.333]);
  expect([await look(interval(72n)), await width()]).toStrictEqual([[filled, [0]], 0]);
  const withheld = { known: { ...interval(130n).known, progress: 'undisclosed' } } as const;
  expect(await look(withheld)).toStrictEqual([['track', 'unavailable', 'remaining'], [0.6]]);
  expect(await look({ unavailable: 'unknown' })).toStrictEqual([['track', 'unavailable'], [0.6]]);
  // No goal at all, none reached yet, and all of them reached.
  for (const track of [f.track(23n, [], 0), f.track(45n, [90n], 0), f.track(200n, [210n], 1)])
    expect(await look(track)).toStrictEqual([['track'], [0.6]]);
});

test('G14 another size moves every part together, and a new scene leaves nothing of the older one', async ({ page }) => {
  const { ask, draw, requests } = await open(page);
  await page.addStyleTag({ content: 'body { margin: 0; overflow: hidden } #scene { left: 0 !important; top: 0 !important }' });
  const scene = (revisionId: string, fit: string, height: string) => {
    const panel = f.node('41', { attachment: f.plain, frame: { x: '-20', y: '10', width: '60', height: '20' } });
    const timer = f.node('54', { frame: { y: '40', width: '200' } });
    const found = f.area([f.milestone('41', 'A', 100, 0), f.milestone('42', 'B', 100, 0)], undefined, panel, f.node('50'), timer);
    Object.assign(found.content, { revisionId });
    Object.assign(found.content.canvas, { height, fit, alignX: '0.25', alignY: '0.75', clip: true });
    return found;
  };
  const at = (observedUtcMs: string, mainMs: bigint, score: bigint, presentation?: f.Observation['presentation']) => {
    const track = f.track(score, [1000000n, 2000000n, 3000000n, 5000000n], 3, 'known', ['41', '42', '43', '44']);
    return f.seen({ mainMs, observedUtcMs, pauseReasons: ['manual'] }, track, presentation);
  };
  // The drawing at a window of that size: its children and box, the point (40,20), the words, what remains.
  const look = async (drawn: f.Scene, seen: f.Observation, width: number, height: number) => {
    await page.setViewportSize({ width, height });
    expect(await draw(drawn, seen, width, height)).toBe('shown');
    const remaining = await page.locator('#scene [data-part="remaining"]').allTextContents();
    return [await ask('children'), await ask('box', 'svg'), await ask('at', '41', 60, 10), await ask('words'), remaining];
  };
  const fill = async () => ((await ask('box', '[data-part="fill"]')) as number[])[2];
  for (const [i, [fit, point, [top, bottom], newPoint, newFill]] of ([
    ['aspect-fit', [30, 71.25], [63.75, 78.75], [62.5, 25], 47.5],
    ['crop', [22.5, 30], [15, 45], [60, 15], 57],
    ['stretch', [30, 30], [15, 45], [60, 25], 57],
  ] as const).entries()) {
    const [older, newer] = [scene(`72${i}1`, fit, '100'), scene(`72${i}2`, fit, '80')];
    const first = at('1000', 60000n, 3500000n, { known: '41' });
    const before = [['A', '0:01:00.000'], ['1.50']];
    expect(await look(older, first, 200, 100)).toStrictEqual([['svg'], [0, 0, 200, 100], [40, 20], ...before]);
    expect(await fill()).toBe(19);
    expect(await look(older, first, 150, 150)).toStrictEqual([['svg'], [0, 0, 150, 150], point, ...before]);
    const edges = await Promise.all([top - 0.2, top + 0.2, bottom - 0.2, bottom + 0.2].map((y) => ask('hits', 10, y)));
    expect(edges.map((hits) => (hits as string[]).includes('41'))).toStrictEqual([false, true, true, false]);
    const size = [['svg'], [0, 0, 300, 100], newPoint];
    expect(await look(newer, at('4000', 63000n, 4000000n, { known: '42' }), 300, 100)).toStrictEqual([...size, ['B', '0:01:03.000'], ['1.00']]);
    expect(await fill()).toBe(newFill);
    expect(await look(newer, at('5000', 63000n, 4000000n), 300, 100)).toStrictEqual([...size, ['0:01:03.000'], ['1.00']]);
    expect(await fill()).toBe(newFill);
  }
  expect(requests).toStrictEqual([]);
});
