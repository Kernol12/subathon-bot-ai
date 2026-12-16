// SPDX-License-Identifier: GPL-3.0-or-later
// Rows C08 and C09 on the tracked built pages (#284 D9): one self-contained file each,
// with no subresource, the no-referrer policy, and at most 65536 bytes. CI also rebuilds
// the pages and requires them to equal these tracked files byte for byte.
import { describe, expect, test } from 'vitest';
import progress from '../../output/progress.html?raw';
import timer from '../../output/timer.html?raw';

describe.each([
  ['timer', timer],
  ['progress', progress],
])('tracked output/%s.html', (_name, html) => {
  test('C08 no subresource and the no-referrer policy', () => {
    expect(html.match(/<meta name="referrer" content="[^"]*"/g)).toStrictEqual([
      '<meta name="referrer" content="no-referrer"',
    ]);
    expect(html.match(/<script\b[^>]*>/g)).toStrictEqual(['<script type="module">']);
    expect(html.match(/\b(src|href|srcset|action|poster)\s*=|<link\b|url\(|@import/gi)).toBeNull();
  });

  test('C09 at most 65536 bytes', () => {
    expect(new TextEncoder().encode(html).length).toBeLessThanOrEqual(65536);
  });
});
