// SPDX-License-Identifier: GPL-3.0-or-later
// Playwright carries only the rows that need a real browser (451.1): T02, P01, C01, C02,
// C06 and C08, and K01–K07 (455.1, 455.2: the replaced credential needs a real page reload).
// Chromium only, because OBS browser sources are Chromium (CEF); Firefox and
// WebKit are cut to #451's follow-up. No web server: each test serves the tracked
// output/ page and the fake poll answers through page.route on one synthetic origin.
import { defineConfig, devices } from '@playwright/test';

export default defineConfig({
  testDir: 'test/e2e',
  forbidOnly: true,
  retries: 0,
  workers: 1,
  reporter: 'list',
  projects: [{ name: 'chromium', use: { ...devices['Desktop Chrome'] } }],
});
