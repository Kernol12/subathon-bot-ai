// SPDX-License-Identifier: GPL-3.0-or-later
// The Playwright rows of 451.1: T02 and P01 (one render per built page), C01 (the 1 s
// cadence), C02 (request shape and header), C06 (fragment read) and C08 (no subresource,
// referrer meta), plus C03 for a redirect, which only a real Fetch can show (R451-2),
// and K01–K07 (#455, 455.1, 455.2): a page follows a replaced credential in its fragment.
// Each test serves a tracked output/ page and the fake poll answers on
// one synthetic origin through page.route; page.clock drives time.
import { expect, test, type Page, type Request, type Route } from '@playwright/test';

const origin = 'https://overlay.test';
const fragment = '#credential=overlay-test-credential';
const L02 =
  '{"lifecycle":"active","phase":"main","main_ms":"3600000","grace_ms":"120000","awaiting_confirmation":false,"pause_reasons":[],"observed_utc_ms":"1000"}';
const M02 =
  '{"track_ref":"74","score_micro_points":"1500000000","milestones":[{"milestone_ref":"61","target_micro_points":"1000000000"},{"milestone_ref":"62","target_micro_points":"2000000000"}],"completed_count":"1","deficit_micro_points":"0","remaining_micro_points":"500000000","interval":{"earned_micro_points":"500000000","span_micro_points":"1000000000"}}';
const pages = {
  timer: { file: 'output/timer.html', read: '/api/v1/overlay/timer', body: L02 },
  progress: { file: 'output/progress.html', read: '/api/v1/overlay/progress', body: M02 },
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

test('T02 the timer page renders L02 as Running 1:00:00', async ({ page }) => {
  await open(page, 'timer', fragment);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await expect(page.locator('#label')).toHaveText('Running');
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
      await expect(page.locator('#label')).toHaveText('Running');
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
  await expect(page.locator('#label')).toHaveText('Running');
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
// shows Running and then logs `K07 end`. Console events arrive in order, so every report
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
  await expect(page.locator('#label')).toHaveText('Running');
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
  expect.soft(shown).toStrictEqual(shown.map(() => 'K07 shown Running'));
  // After the release, at least one read beyond every request seen so far, each read
  // whole with credential 2 (R455-6, 455.5).
  const from = after().length;
  release();
  const reads = () => after().slice(from).filter((r) => r.resourceType() === 'fetch');
  await expect.poll(() => reads().length).toBeGreaterThanOrEqual(1);
  await expect(page.locator('#overlay')).toHaveAttribute('data-state', 'shown');
  await expect(page.locator('#label')).toHaveText('Running');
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
  expect.soft(reports).toStrictEqual(reports.map(() => 'K07 shown Running'));
  // Every request from the change to the end, whole: the reload's document request, then
  // only reads with credential 2; none of any URL, method or query with credential 1.
  const all = await Promise.all(ended.map(async (r) => [r.resourceType(), r.method(), r.url(), (await r.allHeaders())['authorization']]));
  expect.soft(all.filter((request) => request[3] === 'Bearer overlay-test-credential')).toStrictEqual([]);
  expect(all).toStrictEqual([
    ['document', 'GET', `${origin}/overlay/timer`, undefined],
    ...all.slice(1).map(() => ['fetch', 'GET', `${origin}/api/v1/overlay/timer`, 'Bearer overlay-test-credential-2']),
  ]);
});
