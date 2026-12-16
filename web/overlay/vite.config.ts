// SPDX-License-Identifier: GPL-3.0-or-later
// Builds ONE overlay page per run: `vite build --mode timer` or `--mode progress`
// (`npm run build` runs both). Each page is one self-contained HTML file with no
// subresource (#284 D9), written to output/, which git tracks and the server embeds.
// Building the pages separately keeps any shared code out of a split-off chunk.
import { defineConfig, type Plugin } from 'vite';

const pages = ['timer', 'progress'];

// Inlines the page's entry script (and any stylesheet) into its HTML and removes
// them from the bundle. Fails the build if any other file would be emitted, so the
// output is always exactly one self-contained HTML file.
function inlineSinglePage(): Plugin {
  return {
    name: 'subathon-inline-single-page',
    apply: 'build',
    enforce: 'post',
    generateBundle(_options, bundle) {
      const htmlNames = Object.keys(bundle).filter((name) => name.endsWith('.html'));
      const htmlName = htmlNames[0];
      const page = htmlName === undefined ? undefined : bundle[htmlName];
      if (htmlNames.length !== 1 || page === undefined || page.type !== 'asset')
        return this.error(`expected exactly one HTML page, found ${htmlNames.length}`);
      let html = String(page.source);
      for (const [name, item] of Object.entries(bundle)) {
        if (name === htmlName) continue;
        const file = name.replace(/[.*+?^${}()|[\]\\]/g, '\\$&');
        if (item.type === 'chunk') {
          const tag = new RegExp(`<script\\b[^>]*\\bsrc="[^"]*${file}"[^>]*></script>`);
          if (!item.isEntry || !tag.test(html)) return this.error(`cannot inline chunk ${name}`);
          if (/<\/script/i.test(item.code)) return this.error(`${name} contains </script`);
          html = html.replace(tag, () => `<script type="module">\n${item.code}</script>`);
        } else if (name.endsWith('.css')) {
          const tag = new RegExp(`<link\\b[^>]*\\bhref="[^"]*${file}"[^>]*>`);
          const css = String(item.source);
          if (!tag.test(html) || /<\/style/i.test(css)) return this.error(`cannot inline ${name}`);
          html = html.replace(tag, () => `<style>\n${css}</style>`);
        } else {
          return this.error(`unexpected subresource ${name}`);
        }
        delete bundle[name];
      }
      page.source = html;
    },
  };
}

export default defineConfig(({ mode }) => {
  if (!pages.includes(mode)) throw new Error(`build with --mode ${pages.join(' or --mode ')}`);
  return {
    root: 'src/pages',
    publicDir: false,
    plugins: [inlineSinglePage()],
    build: {
      outDir: '../../output',
      emptyOutDir: false,
      target: 'es2022',
      minify: false,
      modulePreload: { polyfill: false },
      reportCompressedSize: false,
      rolldownOptions: { input: `src/pages/${mode}.html` },
    },
  };
});
