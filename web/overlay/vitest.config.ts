// SPDX-License-Identifier: GPL-3.0-or-later
// Vitest carries every #451 row (451.1) in the node environment, without a DOM library:
// the page logic is pure modules, and test/unit reads the tracked pages as raw text.
import { defineConfig } from 'vitest/config';

export default defineConfig({
  test: {
    include: ['test/unit/**/*.test.ts'],
    environment: 'node',
  },
});
