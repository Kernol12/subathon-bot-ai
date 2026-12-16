// SPDX-License-Identifier: GPL-3.0-or-later
// The Playwright rows of 451.1: T02 and P01 (one render per built page), C01 (the 1 s
// cadence), C02 (request shape and header), C06 (fragment read) and C08 (no subresource,
// referrer meta), plus C03 for a redirect, which only a real Fetch can show (R451-2).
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
  timer: { file: 'output/timer.html', read: '/api/v1/timer', body: L02 },
  progress: { file: 'output/progress.html', read: '/api/v1/milestones/progress', body: M02 },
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
    ['fetch', `${origin}/api/v1/timer`],
    ['fetch', `${origin}/api/v1/timer`],
  ]);
});
