// Diagnostic: ask Chromium which platform font it actually used for each text
// node, so the native renderer can be pointed at the same face instead of
// guessing from the CSS stack.
//
//   node font_probe_cdp.mjs <bundle-dir> <notetype> [side] [variant]
//
// Requires anki-desktop/node_modules/playwright (resolved from the workspace
// root) and does not start any GUI.

import fs from 'node:fs';
import path from 'node:path';
import http from 'node:http';
import { createRequire } from 'node:module';
import { findWorkspaceRoot } from './workspace.mjs';

const HERE = path.dirname(new URL(import.meta.url).pathname.replace(/^\/([A-Za-z]:)/, '$1'));
const ROOT = findWorkspaceRoot(HERE);
const require = createRequire(path.join(ROOT, 'anki-desktop', 'package.json'));
const { chromium } = require('playwright');

const MIME = {
  '.css': 'text/css; charset=utf-8',
  '.js': 'text/javascript; charset=utf-8',
  '.html': 'text/html; charset=utf-8',
  '.svg': 'image/svg+xml',
  '.png': 'image/png', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg',
  '.webp': 'image/webp', '.gif': 'image/gif',
  '.woff': 'font/woff', '.woff2': 'font/woff2',
  '.otf': 'font/otf', '.ttf': 'font/ttf',
  '.mp3': 'audio/mpeg', '.ogg': 'audio/ogg', '.wav': 'audio/wav',
};

function makeServer(bundle, manifest) {
  return http.createServer((req, res) => {
    const url = new URL(req.url, 'http://127.0.0.1');
    let name = decodeURIComponent(url.pathname.slice(1));
    if (name.includes('?')) name = name.split('?')[0];
    if (!name) {
      const side = url.searchParams.get('side') || 'question';
      name = side === 'answer' ? manifest.answer : manifest.question;
    }
    const file = path.join(bundle, name);
    if (!fs.existsSync(file)) {
      res.writeHead(404);
      res.end('not found');
      return;
    }
    res.writeHead(200, { 'Content-Type': MIME[path.extname(file)] || 'application/octet-stream' });
    res.end(fs.readFileSync(file));
  });
}

const bundleDir = process.argv[2];
const notetype = process.argv[3] || 'JLPT-NEW';
const side = process.argv[4] || 'question';
const variant = process.argv[5] || 'light@800x1';

const manifest = JSON.parse(fs.readFileSync(path.join(bundleDir, 'bundle.json'), 'utf8'));
const server = makeServer(bundleDir, manifest);
await new Promise((r) => server.listen(0, '127.0.0.1', r));
const base = `http://127.0.0.1:${server.address().port}/`;

const browser = await chromium.launch({ headless: true });
try {
  const context = await browser.newContext({
    viewport: { width: 800, height: 1200 },
    deviceScaleFactor: 1,
    colorScheme: variant.startsWith('dark') ? 'dark' : 'light',
  });
  const page = await context.newPage();
  await page.goto(`${base}?side=${side}&variant=${encodeURIComponent(variant)}`, { waitUntil: 'load' });
  await page.evaluate(() => document.fonts.ready);

  const cdp = await context.newCDPSession(page);
  await cdp.send('DOM.enable');
  await cdp.send('CSS.enable');
  const { root } = await cdp.send('DOM.getDocument', { depth: -1, pierce: true });

  const seen = new Map();
  let textNodes = 0;
  // DOM.getDocument already returns the whole tree, so walk it directly.
  const walk = async (node) => {
    if (!node) return;
    if (node.nodeType === 3 && node.nodeValue && node.nodeValue.trim()) {
      textNodes += 1;
      try {
        const fonts = await cdp.send('CSS.getPlatformFontsForNode', { nodeId: node.nodeId });
        for (const f of fonts.fonts || []) {
          const key = `${f.familyName} | glyphs=${f.glyphCount}`;
          if (!seen.has(key)) {
            seen.set(key, node.nodeValue.trim().slice(0, 24));
          }
        }
      } catch (e) {
        /* node has no layout box */
      }
    }
    for (const child of node.children || []) {
      await walk(child);
    }
  };
  await walk(root);

  console.log(`platform fonts for ${notetype} / ${side} / ${variant} (${textNodes} text nodes):`);
  for (const [key, sample] of seen) {
    console.log(`  ${key}   e.g. ${JSON.stringify(sample)}`);
  }
} finally {
  await browser.close();
  server.close();
}
