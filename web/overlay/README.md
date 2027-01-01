# web/overlay

The two MVP browser overlay pages (#451, narrowed by #1303 S4): `/overlay/timer` and
`/overlay/progress`. Each page polls the server once a second and renders the
authoritative state it reads. `src/pages/scene.ts` draws a supplied scene (#1395) and is
tested in Chromium, but no page or URL uses it yet: `/overlay/scene` and its reads are #1404.
All numbers and built-in labels of a scene have one language, `en` or `de`. A scene that mixes
them or uses another one stays blank. The caller supplies the generated catalogs of the labels,
`localization/generated/web/en.json` and for a German scene also `de.json`.
Any page input other than the credential is refused visibly. A changed
fragment stops the poll and reloads the page, so a replaced credential takes effect
without a manual refresh and no read uses the old one after the change (#455).

Both pages show the slim bar (#1661) at fixed places of a transparent page: the timer at
the bottom left and the milestones beside it. In OBS both browser sources need a width of
1920 and a height of 1080.

Read the parent AGENTS.md and the specification first.

- **Node.js only at build and test time.** Use Node.js 26.15.0 (the same exact
  release as CI). The server embeds the tracked `output/*.html` pages at its own
  build and never runs Node.js.
- **Packages:** exactly TypeScript, Vite, Vitest and @playwright/test, pinned in
  `package-lock.json`. Install with `npm ci --ignore-scripts`.
- **Layout:** `src/` holds the page modules and `src/pages/` the two page entries;
  `src/pages/look.css` the shared look and every colour, imported by both pages;
  `test/unit/` the Vitest rows; `test/e2e/` the Playwright rows (Chromium);
  `output/` the built pages, tracked in git.

```sh
npm ci --ignore-scripts
npm run typecheck
npm run test:unit
npm run build          # rewrites output/; it must equal the tracked files
npx --no-install playwright install --only-shell chromium
npm run test:e2e
```
