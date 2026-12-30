// SPDX-License-Identifier: GPL-3.0-or-later
// The Playwright rows of 451.1: T02 and P01 (one render per built page), C01 (the 1 s
// cadence), C02 (request shape and header), C06 (fragment read) and C08 (no subresource,
// referrer meta), plus C03 for a redirect, which only a real Fetch can show (R451-2),
// and K01–K07 (#455, 455.1, 455.2): a page follows a replaced credential in its fragment.
// V01–V06 (#1661) check the slim bar at 1920 × 1080 and leave pictures of it, and
// B01–B03 (#1795) the name of the next milestone in it.
// Each test serves a tracked output/ page and the fake poll answers on
// one synthetic origin through page.route; page.clock drives time.
import { expect, test, type Page, type Request, type Route } from '@playwright/test';

const origin = 'https://overlay.test';
const fragment = '#credential=overlay-test-credential';
const L02 =
  '{"lifecycle":"active","phase":"main","main_ms":"3600000","grace_ms":"120000","awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":"1000"}';
const M02 =
  '{"track_ref":"74","score_micro_points":"1500000000","milestones":[{"milestone_ref":"61","target_micro_points":"1000000000"},{"milestone_ref":"62","target_micro_points":"2000000000"}],"completed_count":"1","deficit_micro_points":"0","remaining_micro_points":"500000000","next_name":null,"interval":{"earned_micro_points":"500000000","span_micro_points":"1000000000"}}';
const pages = {
  timer: { file: 'output/timer.html', read: '/api/v1/overlay/timer', body: L02 },
  progress: { file: 'output/progress.html', read: '/api/v1/overlay/progress-label', body: M02 },
};

// Opens one built page with the fake clock paused (it moves only through runFor) and
// returns every request the page makes. `answer` answers each poll (default: 200).
async function open(page: Page, name: keyof typeof pages, hash: string, answer?: (route: Route) => Promise<void>) {
  const served = pages[name];
  const requests: Request[] = [];
  page.on('request', (request) => requests.push(request));
  await page.clock.install({ time: 0 });
  await page.clock.pauseAt(1000);
  await page.route(`${origin}/**`, (route) => {
    const url = route.request().url();
    // The fragment never leaves the browser: the document request has none.
    if (url === `${origin}/overlay/${name}`)
      return route.fulfill({ path: served.file, contentType: 'text/html; charset=utf-8' });
    if (url === `${origin}${served.read}`)
      return answer ? answer(route) : route.fulfill({ status: 200, contentType: 'application/json', body: served.body });
    return route.abort();
  });
  await page.goto(`${origin}/overlay/${name}${hash}`);
  const reads = () => requests.filter((r) => r.url() === `${origin}${served.read}`);
  return { requests, reads };
}

test('T02 the timer page renders L02 as Time left 1:00:00', async ({ page }) => {
  await open(page, 'timer', fragment);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await expect(page.locator('#label')).toHaveText('Time left');
  await expect(page.locator('#digits')).toHaveText('1:00:00');
});

test('P01 the progress page renders M02 as a 50% fill', async ({ page }) => {
  await open(page, 'progress', fragment);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await expect(page.locator('#overlay')).toHaveAttribute('data-layout', 'interval');
  await expect(page.locator('#fill')).toHaveAttribute('style', 'width: 50%;');
  await expect(page.locator('#percent')).toHaveText('50%');
  await expect(page.locator('#remaining')).toHaveText('500 points to go');
});

test('C01 first GET at once, then exactly one per 1000 ms', async ({ page }) => {
  const { reads } = await open(page, 'timer', fragment);
  await expect.poll(() => reads().length).toBe(1);
  await page.clock.runFor(999);
  await page.waitForTimeout(200);
  expect(reads().length).toBe(1);
  await page.clock.runFor(1);
  await expect.poll(() => reads().length).toBe(2);
  await page.clock.runFor(2000);
  await expect.poll(() => reads().length).toBe(4);
  await page.waitForTimeout(200);
  expect(reads().length).toBe(4);
});

for (const name of ['timer', 'progress'] as const) {
  test(`C02 ${name}: GET, no body, no query, the credential only in the header`, async ({ page }) => {
    const { reads } = await open(page, name, fragment);
    await expect.poll(() => reads().length).toBe(1);
    const read = reads()[0]!;
    const headers = await read.allHeaders();
    expect({
      method: read.method(),
      url: read.url(),
      body: read.postData(),
      authorization: headers['authorization'],
      referer: headers['referer'],
      cookie: headers['cookie'],
    }).toStrictEqual({
      method: 'GET',
      url: `${origin}${pages[name].read}`,
      body: null,
      authorization: 'Bearer overlay-test-credential',
      referer: undefined,
      cookie: undefined,
    });
  });
}

for (const hash of ['', '#credential=']) {
  test(`C06 fragment "${hash}" is unavailable and sends no request`, async ({ page }) => {
    const { reads } = await open(page, 'timer', hash);
    await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'unavailable');
    await expect(page.locator('#label')).toHaveText('Unavailable');
    await expect(page.locator('#digits')).toHaveText('');
    await page.clock.runFor(3000);
    await page.waitForTimeout(200);
    expect(reads().length).toBe(0);
  });
}

for (const name of ['timer', 'progress'] as const) {
  test(`C08 ${name}: one document load plus polls, no subresource, no referrer`, async ({ page }) => {
    const { requests, reads } = await open(page, name, fragment);
    await page.clock.runFor(1000);
    await expect.poll(() => reads().length).toBe(2);
    await page.waitForTimeout(200);
    expect(requests.map((r) => [r.resourceType(), r.url()])).toStrictEqual([
      ['document', `${origin}/overlay/${name}`],
      ['fetch', `${origin}${pages[name].read}`],
      ['fetch', `${origin}${pages[name].read}`],
    ]);
    const referrer = page.locator('meta[name="referrer"]');
    await expect(referrer).toHaveCount(1);
    await expect(referrer).toHaveAttribute('content', 'no-referrer');
  });
}

test('C03 a redirect is unavailable at once and is never followed', async ({ page }) => {
  let polls = 0;
  const { requests } = await open(page, 'timer', fragment, (route) =>
    ++polls === 1
      ? route.fulfill({ status: 200, contentType: 'application/json', body: L02 })
      : route.fulfill({ status: 302, headers: { location: `${origin}/elsewhere` } }),
  );
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await page.clock.runFor(1000);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'unavailable');
  await expect(page.locator('#digits')).toHaveText('');
  expect(requests.map((r) => [r.resourceType(), r.url()])).toStrictEqual([
    ['document', `${origin}/overlay/timer`],
    ['fetch', `${origin}/api/v1/overlay/timer`],
    ['fetch', `${origin}/api/v1/overlay/timer`],
  ]);
});

// K01–K06 (#455, 455.1): the owner replaces the credential and the OBS browser source
// gets the new link, which differs only in the fragment. Whether OBS reloads or
// navigates in place is unknown, so the rows change the fragment in place.
const replaced = '#credential=overlay-test-credential-2';

// Changes the fragment in place and returns the requests the page makes from then on.
async function changeFragment(page: Page, requests: Request[], hash: string) {
  const from = requests.length;
  await page.evaluate((next) => {
    location.hash = next;
  }, hash);
  return () => requests.slice(from);
}

for (const name of ['timer', 'progress'] as const) {
  test(`K${name === 'timer' ? '01' : '02'} ${name}: reads follow the replaced credential`, async ({ page }) => {
    const { requests } = await open(page, name, fragment);
    await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
    const after = await changeFragment(page, requests, replaced);
    const readsAfter = () => after().filter((r) => r.url() === `${origin}${pages[name].read}`);
    // At least one read follows at once, before the fake clock moves at all.
    await expect.poll(() => readsAfter().length).toBeGreaterThanOrEqual(1);
    await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
    if (name === 'timer') {
      await expect(page.locator('#label')).toHaveText('Time left');
      await expect(page.locator('#digits')).toHaveText('1:00:00');
    } else {
      await expect(page.locator('#fill')).toHaveAttribute('style', 'width: 50%;');
      await expect(page.locator('#percent')).toHaveText('50%');
      await expect(page.locator('#remaining')).toHaveText('500 points to go');
    }
    const before = readsAfter().length;
    await page.clock.runFor(1000);
    await expect.poll(() => readsAfter().length).toBe(before + 1);
    const authorizations = await Promise.all(readsAfter().map(async (r) => (await r.allHeaders())['authorization']));
    expect(authorizations).toStrictEqual(authorizations.map(() => 'Bearer overlay-test-credential-2'));
  });
}

test('K03 a revoked credential is unavailable, then the replaced one is shown', async ({ page }) => {
  let oldReads = 0;
  const { requests } = await open(page, 'timer', fragment, async (route) => {
    const authorization = await route.request().headerValue('authorization');
    if (authorization === 'Bearer overlay-test-credential-2' || ++oldReads === 1)
      return route.fulfill({ status: 200, contentType: 'application/json', body: L02 });
    return route.fulfill({
      status: 403,
      contentType: 'application/json',
      body: '{"code":"not_authorized","correlation_id":null}',
    });
  });
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await page.clock.runFor(1000);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'unavailable');
  await expect(page.locator('#digits')).toHaveText('');
  await changeFragment(page, requests, replaced);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await expect(page.locator('#label')).toHaveText('Time left');
});

for (const [row, hash] of [
  ['K04', '#credential='],
  ['K05', '#scene=main'],
] as const) {
  test(`${row} a change to fragment "${hash}" is unavailable and sends no read`, async ({ page }) => {
    const { requests } = await open(page, 'timer', fragment);
    await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
    const after = await changeFragment(page, requests, hash);
    await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'unavailable');
    await expect(page.locator('#label')).toHaveText('Unavailable');
    await expect(page.locator('#digits')).toHaveText('');
    await page.clock.runFor(3000);
    await page.waitForTimeout(200);
    expect(after().filter((r) => r.url() === `${origin}/api/v1/overlay/timer`).length).toBe(0);
  });
}

test('K06 after a change no request carries a credential in its URL, referer or cookie', async ({ page }) => {
  const { requests } = await open(page, 'timer', fragment);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  const after = await changeFragment(page, requests, replaced);
  await expect.poll(() => after().filter((r) => r.resourceType() === 'fetch').length).toBeGreaterThanOrEqual(1);
  await page.clock.runFor(1000);
  await expect.poll(() => after().filter((r) => r.resourceType() === 'fetch').length).toBeGreaterThanOrEqual(2);
  // The reload's document request and the reads, each checked whole: no query, no
  // fragment, no referer and no cookie.
  const seen = await Promise.all(
    after().map(async (r) => {
      const headers = await r.allHeaders();
      return { type: r.resourceType(), url: r.url(), referer: headers['referer'], cookie: headers['cookie'] };
    }),
  );
  expect(seen[0]).toStrictEqual({ type: 'document', url: `${origin}/overlay/timer`, referer: undefined, cookie: undefined });
  for (const request of seen.slice(1))
    expect(request).toStrictEqual({ type: 'fetch', url: `${origin}/api/v1/overlay/timer`, referer: undefined, cookie: undefined });
});

// K07 (R455-1, 455.2): until the reload's document arrives, the old page sends no
// request and shows no `Unavailable` from an old-credential read. The clock runs from
// before the change, the document response is held for 1500 ms (a real polling tick)
// and old-credential reads are answered 403. Playwright cannot evaluate in a page whose
// reload is pending, so the old page reports its display through the console.
// One common end of observation (R455-5, 455.3): after the release, the replacement
// shows Time left and then logs `K07 end`. Console events arrive in order, so every report
// of the old page is in by then. The request and report lists are taken together at that
// end and checked whole from the change on: no later snapshot exists for a request or
// report to fall between. Before that end, as at the base, a read must follow the
// requests seen in the held window (R455-6, 455.5).
test('K07 timer: while the reload is held, the old page sends nothing and stays shown', async ({ page }) => {
  let changed = false;
  const { requests } = await open(page, 'timer', fragment, async (route) => {
    const authorization = await route.request().headerValue('authorization');
    if (changed && authorization === 'Bearer overlay-test-credential')
      return route.fulfill({ status: 403, contentType: 'application/json', body: '{"code":"not_authorized","correlation_id":null}' });
    return route.fulfill({ status: 200, contentType: 'application/json', body: L02 });
  });
  await expect(page.locator('#label')).toHaveText('Time left');
  const shown: string[] = [];
  page.on('console', (message) => message.text().startsWith('K07 ') && shown.push(message.text()));
  await page.evaluate(() => {
    const root = document.getElementById('overlay')!;
    const report = () => console.log(`K07 ${root.dataset['state']} ${document.getElementById('label')?.textContent}`);
    new MutationObserver(report).observe(root, { attributes: true, childList: true, characterData: true, subtree: true });
    report();
  });
  let release!: () => void;
  const released = new Promise<void>((resolve) => (release = resolve));
  await page.route(`${origin}/overlay/timer`, async (route) => {
    await released;
    return route.fallback();
  });
  // The first read was at 1000 ms, so the next tick is 1000 ms after the clock resumes.
  await page.clock.resume();
  const start = await page.evaluate(() => Date.now());
  changed = true;
  const after = await changeFragment(page, requests, replaced);
  await page.waitForTimeout(1500);
  // Within the held window, every request since the change: only the reload's document request.
  const sent = await Promise.all(after().map(async (r) => [r.resourceType(), r.method(), r.url(), (await r.allHeaders())['authorization']]));
  expect.soft(sent).toStrictEqual([['document', 'GET', `${origin}/overlay/timer`, undefined]]);
  expect(shown.length).toBeGreaterThanOrEqual(1);
  expect.soft(shown).toStrictEqual(shown.map(() => 'K07 shown Time left'));
  // After the release, at least one read beyond every request seen so far, each read
  // whole with credential 2 (R455-6, 455.5).
  const from = after().length;
  release();
  const reads = () => after().slice(from).filter((r) => r.resourceType() === 'fetch');
  await expect.poll(() => reads().length).toBeGreaterThanOrEqual(1);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await expect(page.locator('#label')).toHaveText('Time left');
  expect((await page.evaluate(() => Date.now())) - start).toBeGreaterThanOrEqual(1500);
  const authorizations = await Promise.all(reads().map(async (r) => [r.url(), (await r.allHeaders())['authorization']]));
  expect(authorizations).toStrictEqual(authorizations.map(() => [`${origin}/api/v1/overlay/timer`, 'Bearer overlay-test-credential-2']));
  // The end of observation: both lists are taken together once the marker is in.
  await page.evaluate(() => console.log('K07 end'));
  await expect.poll(() => shown.at(-1)).toBe('K07 end');
  const ended = after();
  const reports = shown.slice(0, -1);
  // Every report of the old page up to the end: never `Unavailable`.
  expect(reports.length).toBeGreaterThanOrEqual(1);
  expect.soft(reports).toStrictEqual(reports.map(() => 'K07 shown Time left'));
  // Every request from the change to the end, whole: the reload's document request, then
  // only reads with credential 2; none of any URL, method or query with credential 1.
  const all = await Promise.all(ended.map(async (r) => [r.resourceType(), r.method(), r.url(), (await r.allHeaders())['authorization']]));
  expect.soft(all.filter((request) => request[3] === 'Bearer overlay-test-credential')).toStrictEqual([]);
  expect(all).toStrictEqual([
    ['document', 'GET', `${origin}/overlay/timer`, undefined],
    ...all.slice(1).map(() => ['fetch', 'GET', `${origin}/api/v1/overlay/timer`, 'Bearer overlay-test-credential-2']),
  ]);
});

// V01–V06 (#1661): the slim bar as drawn in design/overlay-plain/slim-bar. The expected
// numbers and colours come from that drawing, the bodies from the L and M unit rows.
test.describe('slim bar', () => {
  test.use({ viewport: { width: 1920, height: 1080 } });

  const timer = (fields: object) => JSON.stringify({ ...JSON.parse(L02), ...fields });
  const progress = (fields: object) => JSON.stringify({ ...JSON.parse(M02), ...fields });
  const interval = (earned: string, span: string) => ({ earned_micro_points: earned, span_micro_points: span });
  const answer = (body: string, status = 200) => (route: Route) =>
    route.fulfill({ status, contentType: 'application/json', body });
  const inState = (page: Page, state: string) => expect(page.locator('#overlay')).toHaveAttribute('data-state', state);

  // Pictures of the page on a bright and on a dark background, for a person to look at.
  async function pictures(page: Page, name = '') {
    for (const [ground, a, b] of [['bright', '#ffffff', '#c9d3dc'], ['dark', '#0c0d0f', '#2c2f36']]) {
      const tiles = `repeating-conic-gradient(${a} 0 25%, ${b} 0 50%) 0 0 / 140px 140px`;
      await page.addStyleTag({ content: `body { background: ${tiles}; }` });
      await page.screenshot({ path: test.info().outputPath(`${name}${ground}.png`) });
    }
  }

  // What a state changes, read in one step. `bar`: the widths of the milestone box and of
  // its fill (0 while the fill is not shown); empty on the timer page.
  const look = (page: Page) =>
    page.evaluate(() => {
      const width = (id: string) => document.getElementById(id)!.getBoundingClientRect().width;
      const box = document.getElementById('overlay')!;
      const { borderTopColor, backgroundImage } = getComputedStyle(box);
      const sign = box.querySelector('i')!.id;
      return {
        text: [...box.querySelectorAll('span, b')].map((part) => part.textContent),
        sign: width(sign) > 0 ? sign : '',
        outline: borderTopColor === 'rgba(0, 0, 0, 0)' ? backgroundImage.replace(/^.*?\)\), /, '') : borderTopColor,
        bar: sign === 'check' ? [width('overlay'), width('fill')] : [],
      };
    });

  // Nothing at all before the first answer, then a value, then a 503.
  async function loseData(page: Page, name: keyof typeof pages) {
    let release!: () => void;
    const released = new Promise<void>((resolve) => (release = resolve));
    let polls = 0;
    await open(page, name, fragment, async (route) => {
      await released;
      return ++polls === 1
        ? answer(pages[name].body)(route)
        : answer('{"code":"unavailable","correlation_id":null}', 503)(route);
    });
    await inState(page, 'pending');
    await expect(page.locator('#overlay')).toBeHidden();
    release();
    await inState(page, 'shown');
    await page.clock.runFor(1000);
    await inState(page, 'unavailable');
  }

  const grey = 'rgb(133, 139, 150)';
  const coloured = 'linear-gradient(90deg, rgb(43, 191, 230), rgb(184, 96, 200))';
  const ready = timer({ lifecycle: 'ready', phase: null, main_ms: null, grace_ms: null, observed_utc_ms: null });
  const finished = timer({ lifecycle: 'finished', phase: 'grace', main_ms: '0', grace_ms: '0' });
  for (const [state, body, text, sign, outline] of [
    ['not started', ready, ['Not started', ''], '', grey],
    ['running', L02, ['Time left', '1:00:00'], '', coloured],
    ['grace period', timer({ phase: 'grace', main_ms: '0' }), ['Grace period', '0:02:00'], '', coloured],
    ['paused', timer({ main_ms: '3598000', pause_reasons: ['manual'] }), ['Paused', '0:59:58'], 'pause', grey],
    ['finished', finished, ['Finished', '0:00:00'], '', grey],
    ['no data', null, ['Unavailable', ''], '', grey],
  ] as const) {
    test(`V01 timer: ${state}`, async ({ page }) => {
      await (body === null ? loseData(page, 'timer') : open(page, 'timer', fragment, answer(body)));
      await inState(page, body === null ? 'unavailable' : 'shown');
      expect(await look(page)).toStrictEqual({ text, sign, outline, bar: [] });
      await pictures(page);
    });
  }

  const zero = progress({ remaining_micro_points: '1200000000', interval: interval('0', '1000000000') });
  const noOrigin = progress({
    score_micro_points: '-250000000',
    milestones: [{ milestone_ref: '61', target_micro_points: '0' }],
    completed_count: '0',
    remaining_micro_points: '250000000',
    interval: null,
  });
  const none = { remaining_micro_points: null, interval: null };
  for (const [state, body, text, sign, bar] of [
    ['on the way', M02, ['Milestone 2', '500 points to go', '50%'], '', [1408, 704]],
    ['at 0%', zero, ['Milestone 2', '1,200 points to go', '0%'], '', [1408, 0]],
    ['first target 0', noOrigin, ['Milestone 1', '250 points to go', ''], '', [1408, 0]],
    ['no more', progress({ completed_count: '2', ...none }), ['All milestones reached', '', ''], 'check', [1408, 1408]],
    ['none set up', progress({ milestones: [], completed_count: '0', ...none }), ['No milestones', '', ''], '', [400, 0]],
    ['no data', null, ['Unavailable', '', ''], '', [400, 0]],
  ] as const) {
    test(`V02 milestones: ${state}`, async ({ page }) => {
      await (body === null ? loseData(page, 'progress') : open(page, 'progress', fragment, answer(body)));
      await inState(page, body === null ? 'unavailable' : 'shown');
      expect(await look(page)).toStrictEqual({ text, sign, outline: grey, bar });
      await pictures(page);
    });
  }

  for (const [name, places] of [
    ['timer', { overlay: { x: 48, y: 960, width: 400, height: 72 } }],
    ['progress', { overlay: { x: 464, y: 960, width: 1408, height: 72 }, fill: { x: 464, y: 960, width: 704, height: 72 } }],
  ] as const) {
    test(`V03 ${name}: drawn place and size on a transparent page`, async ({ page }) => {
      await open(page, name, fragment);
      await inState(page, 'shown');
      for (const [id, place] of Object.entries(places))
        expect(await page.locator(`#${id}`).boundingBox()).toStrictEqual(place);
      for (const element of ['html', 'body']) {
        await expect(page.locator(element)).toHaveCSS('background-color', 'rgba(0, 0, 0, 0)');
        await expect(page.locator(element)).toHaveCSS('background-image', 'none');
      }
    });
  }

  test('V04 the fill takes 1 s to its new width, and no time with reduced motion', async ({ page }) => {
    await open(page, 'progress', fragment);
    await inState(page, 'shown');
    await expect(page.locator('#fill')).toHaveCSS('transition', 'width 1s ease-out');
    await page.emulateMedia({ reducedMotion: 'reduce' });
    await expect(page.locator('#fill')).toHaveCSS('transition-duration', '0s');
  });

  // Each body has its own observation, so the time does not move between two answers.
  const hundred = { main_ms: '360000000', observed_utc_ms: '2000' };
  const longest = progress({ remaining_micro_points: '18446744073709551615', interval: interval('999999999', '1000000000') });
  for (const [name, values] of [
    ['timer', [
      ['Time left 100:00:00', timer(hundred)],
      ['Paused 100:00:00', timer({ ...hundred, pause_reasons: ['manual'] })],
      ['Grace period 0:02:00', timer({ phase: 'grace', main_ms: '0', observed_utc_ms: '3000' })],
      ['Time left 9999:00:00', timer({ main_ms: '35996400000', observed_utc_ms: '4000' })],
    ]],
    ['progress', [['Milestone 218,446,744,073,710 points to go100%', longest]]],
  ] as const) {
    test(`V05 ${name}: the longest values stay apart and inside the box`, async ({ page }) => {
      let polls = 0;
      await open(page, name, fragment, (route) => answer(values[polls++]![1])(route));
      for (const [index, [text]] of values.entries()) {
        if (index > 0) await page.clock.runFor(1000);
        await expect(page.locator('#overlay')).toHaveText(text);
        // Every edge from the left of the page to its right, and from its top down.
        const [across, down] = await page.evaluate(() => {
          const rect = (element: Element) => element.getBoundingClientRect();
          const box = rect(document.getElementById('overlay')!);
          const parts = [...document.querySelectorAll('#overlay :is(i, span, b)')].map(rect).filter((part) => part.width > 0);
          const [top, bottom] = [Math.min(...parts.map((part) => part.top)), Math.max(...parts.map((part) => part.bottom))];
          return [
            [0, box.left, ...parts.flatMap((part) => [part.left, part.right]), box.right, innerWidth],
            [0, box.top, top, bottom, box.bottom, innerHeight],
          ] as const;
        });
        expect(across).toStrictEqual([...across].sort((a, b) => a - b));
        expect(down).toStrictEqual([...down].sort((a, b) => a - b));
        await pictures(page, `${index + 1}-`);
      }
    });
  }

  test('V06 all text has a contrast of 4.5 on the opaque box and along the fill', async ({ context }) => {
    for (const [name, counts] of [['timer', [2, 1]], ['progress', [3, 2]]] as const) {
      const page = await context.newPage();
      await open(page, name, fragment);
      await inState(page, 'shown');
      const [texts, grounds] = await page.evaluate(() => {
        const styles = (selector: string) => [...document.querySelectorAll(selector)].map((e) => getComputedStyle(e));
        return [
          styles('#overlay :is(span, b)').map((style) => style.color),
          // The uppermost layer under the text: the first gradient, else the plain colour.
          styles('#overlay, #fill').map((style) => (style.backgroundImage === 'none' ? style.backgroundColor : style.backgroundImage)),
        ] as const;
      });
      expect([texts.length, grounds.length]).toStrictEqual(counts);
      const colours = (css: string) => css.match(/rgba?\([^)]*\)/g)!.slice(0, 2);
      // `rgb(` without an alpha value: opaque.
      for (const colour of [...texts, ...grounds].flatMap(colours)) expect(colour).toMatch(/^rgb\(\d+, \d+, \d+\)$/);
      const channels = (colour: string) => colour.match(/\d+/g)!.map(Number);
      const luminance = (colour: number[]) => {
        const [r, g, b] = colour.map((c) => (c / 255 <= 0.04045 ? c / 255 / 12.92 : ((c / 255 + 0.055) / 1.055) ** 2.4));
        return 0.2126 * r! + 0.7152 * g! + 0.0722 * b!;
      };
      for (const text of texts)
        for (const ground of grounds.map(colours)) {
          const [from, to] = [channels(ground[0]!), channels(ground.at(-1)!)];
          const ratios = Array.from({ length: 1001 }, (_, step) => {
            const under = luminance(from.map((c, i) => c + ((to[i]! - c) * step) / 1000));
            const own = luminance(channels(text));
            return (Math.max(own, under) + 0.05) / (Math.min(own, under) + 0.05);
          });
          expect(Math.min(...ratios)).toBeGreaterThanOrEqual(4.5);
        }
    }
  });

  // The whole display while a next milestone exists, and without data.
  const shows = (label: string, points: string, percent: string, fill: number) => ({
    text: [label, `${points} points to go`, percent], sign: '', outline: grey, bar: [1408, fill],
  });
  const noData = { text: ['Unavailable', '', ''], sign: '', outline: grey, bar: [400, 0] };

  test('B01 the name is plain text, and the next poll without a name shows the number', async ({ page }) => {
    const milestones = ['1000000000', '2000000000', '3000000000'].map((target, i) => ({ milestone_ref: `6${i + 1}`, target_micro_points: target }));
    const bodies = [
      progress({ milestones, next_name: '<em>🎤</em>' }),
      progress({
        milestones,
        score_micro_points: '2250000000',
        completed_count: '2',
        remaining_micro_points: '750000000',
        interval: interval('250000000', '1000000000'),
      }),
    ];
    let polls = 0;
    await page.emulateMedia({ reducedMotion: 'reduce' }); // the fill takes its new width at once
    await open(page, 'progress', fragment, (route) => answer(bodies[polls++]!)(route));
    await inState(page, 'shown');
    expect(await look(page)).toStrictEqual(shows('<em>🎤</em>', '500', '50%', 704));
    await expect(page.locator('#label > *')).toHaveCount(0);
    await page.clock.runFor(1000);
    await expect(page.locator('#percent')).toHaveText('25%');
    expect(await look(page)).toStrictEqual(shows('Milestone 3', '750', '25%', 352));
  });

  test('B02 a long name ends in an ellipsis, and points and percentage stay readable', async ({ page }) => {
    const longName = `${'W'.repeat(152)}\u202e🎤Z`;
    const first = {
      score_micro_points: '-9223372036854775808',
      milestones: [{ milestone_ref: '61', target_micro_points: '9223372036854775807' }],
      completed_count: '0',
      remaining_micro_points: '18446744073709551615',
      interval: null,
    };
    let polls = 0;
    await open(page, 'progress', fragment, (route) =>
      answer(progress({ ...first, next_name: ++polls === 1 ? longName : 'Ågjpqy_' }))(route),
    );
    await inState(page, 'shown');
    expect(await look(page)).toStrictEqual(shows(longName, '18,446,744,073,710', '0%', 0));
    expect(await page.locator('#overlay').boundingBox()).toStrictEqual({ x: 464, y: 960, width: 1408, height: 72 });
    const label = page.locator('#label');
    await expect(label).toHaveCSS('overflow-x', 'hidden');
    await expect(label).toHaveCSS('text-overflow', 'ellipsis');
    await expect(label).toHaveCSS('unicode-bidi', 'isolate');
    const seen = await page.evaluate(() => {
      const parts = ['label', 'remaining', 'percent'].map((id) => document.getElementById(id)!);
      const rects = parts.map((part) => part.getBoundingClientRect());
      // The place of each character of a part, in the order of its text.
      const characters = (part: HTMLElement) =>
        [...part.textContent].map((_, i) => {
          const range = document.createRange();
          range.setStart(part.firstChild!, i);
          range.setEnd(part.firstChild!, i + 1);
          return range.getBoundingClientRect();
        });
      const line = document.createRange();
      line.selectNodeContents(parts[0]!);
      const lines = [...line.getClientRects()];
      return {
        width: parts[0]!.clientWidth,
        overflows: [document.getElementById('text')!, ...parts].map((part) => part.scrollWidth > part.clientWidth),
        oneLine: Math.max(...lines.map((r) => r.top)) < Math.min(...lines.map((r) => r.bottom)),
        across: rects.flatMap((r) => [r.left, r.right]),
        down: [Math.min(...rects.map((r) => r.top)), Math.max(...rects.map((r) => r.bottom))],
        lefts: parts.slice(1).map((part) => characters(part).map((r) => r.left)),
      };
    });
    expect(seen.width).toBeGreaterThan(0);
    expect(seen.overflows).toStrictEqual([false, true, false, false]);
    expect(seen.oneLine).toBe(true);
    for (const edges of [[464, ...seen.across, 1872], [960, ...seen.down, 1032], ...seen.lefts])
      expect(edges).toStrictEqual([...edges].sort((a, b) => a - b));
    await pictures(page, '1-');
    // For the pictures: the clipping cuts neither the ring nor the descenders.
    await page.clock.runFor(1000);
    await expect(label).toHaveText('Ågjpqy_');
    await pictures(page, '2-');
  });

  test('B03 the name follows the numbers through a lost connection and a refusal', async ({ page }) => {
    const first = { score_micro_points: '250000000', completed_count: '0', remaining_micro_points: '750000000', interval: null };
    const lost = (route: Route) => route.abort();
    const answers = [
      answer(progress({ next_name: 'Karaoke' })),
      lost, lost, lost,
      answer(progress({ ...first, next_name: 'New' })),
      answer('{"code":"unavailable","correlation_id":null}', 503),
    ];
    let polls = 0;
    const { reads } = await open(page, 'progress', fragment, (route) => answers[polls++]!(route));
    await inState(page, 'shown');
    expect(await look(page)).toStrictEqual(shows('Karaoke', '500', '50%', 704));
    for (const failed of [1, 2, 3]) {
      await page.clock.runFor(1000);
      await expect.poll(() => reads().filter((read) => read.failure() !== null).length).toBe(failed);
      expect(await look(page)).toStrictEqual(shows('Karaoke', '500', '50%', 704));
    }
    // One frame of the fake clock takes 16 ms: the first one beyond 3000 ms.
    await page.clock.runFor(16);
    expect(await look(page)).toStrictEqual(noData);
    await page.clock.runFor(984);
    await inState(page, 'shown');
    expect(await look(page)).toStrictEqual(shows('New', '750', '25%', 352));
    await page.clock.runFor(1000);
    await inState(page, 'unavailable');
    expect(await look(page)).toStrictEqual(noData);
  });
});
